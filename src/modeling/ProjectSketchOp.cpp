#include "ui/LengthField.h"
#include "core/Units.h"
#include "ProjectSketchOp.h"
#include "Sketch.h"
#include "SubShapeIndex.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string>
#include <vector>
#include <BRepProj_Projection.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepLib.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom2d_Line.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Dir2d.hxx>
#include <gp_Vec2d.hxx>
#include <gp_Ax3.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>
#include "../core/SketchSignature.h"
#include <algorithm>
#include <limits>
#include <utility>
#include <vector>
#include <cmath>
#include <thread>
#include <atomic>
#include <chrono>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <TopExp_Explorer.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <ShapeFix_Face.hxx>
#include <TopTools_ListOfShape.hxx>
// The TopTools_ListIteratorOfListOfShape typedef is provided by
// TopTools_ListOfShape.hxx; the standalone shim header was dropped in OCCT 8.0.
#include <TopoDS.hxx>
#include <gp_Pln.hxx>
#include <imgui.h>
#include "../ui/NumField.h"
#include "../i18n.h"
#include "../i18n.h"
#include "ParamParse.h"

namespace {

double shapeVolume(const TopoDS_Shape& s) {
    GProp_GProps g;
    // The plain integration on purpose: asked for a set accuracy, this one comes
    // out 2 to 70 mm^3 off on a lathed body while reporting almost no error.
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

double faceArea(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    return g.Mass();
}

// The face's outward normal at the middle of its parameter range (BRepGProp_Face
// carries the face's orientation in the solid). False if it can't be had.
bool outwardNormal(const TopoDS_Face& f, gp_Vec& n) {
    try {
        BRepGProp_Face p(f);
        double u1, u2, v1, v2;
        p.Bounds(u1, u2, v1, v2);
        gp_Pnt c;
        p.Normal((u1 + u2) * 0.5, (v1 + v2) * 0.5, c, n);
        return n.Magnitude() > 1e-9;
    } catch (...) { return false; }
}

// Project one sketch wire onto the target face; of the closed candidates
// (a full cylindrical face yields a near AND a far wire), keep the one
// nearest the sketch plane along the projection direction.
TopoDS_Wire projectNearest(const TopoDS_Wire& w, const TopoDS_Face& f,
                           const gp_Dir& dir, const gp_Pnt& sketchOrigin) {
    TopoDS_Wire best;
    int total = 0, closedCount = 0;
    try {
        BRepProj_Projection proj(w, f, dir);
        double bestD = 1e100;
        for (; proj.More(); proj.Next()) {
            TopoDS_Wire c = proj.Current();
            ++total;
            if (!BRep_Tool::IsClosed(c)) continue;
            ++closedCount;
            GProp_GProps g;
            BRepGProp::LinearProperties(c, g);
            gp_Vec d(sketchOrigin, g.CentreOfMass());
            double t = d.Dot(gp_Vec(dir));
            if (t < bestD) { bestD = t; best = c; }
        }
    } catch (...) {}
    if (best.IsNull()) {
        std::fprintf(stderr,
            "[ProjectSketch]   projection produced %d wire(s), %d closed "
            "- need at least one closed wire to stamp.\n",
            total, closedCount);
    }
    return best;
}

// One projected wire as an oriented face ON the target's surface.
// ShapeFix_Face supplies pcurves / natural-bound trimming on periodic
// surfaces; a clockwise-wound wire shows up as negative area, in which
// case one reversed retry fixes it.
TopoDS_Face singleWireFace(const Handle(Geom_Surface)& surf, TopoDS_Wire w) {
    // On a PERIODIC surface (cylinder) a closed wire bounds two faces: the small
    // region AND its giant complement (the rest of the wrap-around). "First
    // valid" can grab the complement - fine for the outer, fatal for a hole
    // (the cut then removes everything-but-the-hole). So on periodic surfaces
    // keep the SMALLER of the two valid faces. The wrapped wires are clean
    // (no projection slivers), so smallest-area is safe here. Planar faces are
    // bounded - no complement - so they keep the original first-valid behaviour.
    const bool periodic = surf->IsUPeriodic() || surf->IsVPeriodic();
    TopoDS_Face best;
    double bestArea = 1e300;
    for (int attempt = 0; attempt < 2; ++attempt) {
        BRepBuilderAPI_MakeFace mf(surf, w);
        if (mf.IsDone()) {
            ShapeFix_Face fix(mf.Face());
            fix.FixOrientationMode() = 1;
            fix.FixWireMode() = 1;
            fix.Perform();
            TopoDS_Face cand = fix.Face();
            double a = faceArea(cand);
            if (a > 0.0 && BRepCheck_Analyzer(cand).IsValid()) {
                if (!periodic) return cand;
                if (a < bestArea) { bestArea = a; best = cand; }
            }
        }
        w.Reverse();
    }
    return best;
}

// Wrap a sketch wire onto a CYLINDER, label-style: the flat horizontal maps to
// arc-angle (u), the axial position to height (v). The loop is built directly in
// the surface's (u,v) parameter space with CONTINUOUS u (no wrap into [0,2π]),
// so it never splits at the silhouette or seam the way ray-projection does -
// a wide logo wraps cleanly all the way around. `uO` is the angle of the front
// (where the sketch faces), so the sketch origin lands centred there.
//
// `buildOn` (default: `cyl` itself) is the surface the loop is drawn on. The (u,v)
// numbers always come from `cyl`'s radius, so a concentric cylinder of another
// radius gets the SAME loop in angle and height - the radial stamp's two ends.
TopoDS_Wire wrapWireOnCylinder(const TopoDS_Wire& w,
                               const Handle(Geom_CylindricalSurface)& cyl,
                               const gp_Pnt& O, const gp_Dir& sketchX,
                               const gp_Dir& sketchY, double uO,
                               Handle(Geom_CylindricalSurface) buildOn = nullptr) {
    if (buildOn.IsNull()) buildOn = cyl;
    const gp_Ax3& ax = cyl->Position();
    const gp_Pnt P = ax.Location();
    const gp_Dir Z = ax.Direction();
    const double r = cyl->Radius();
    if (r < 1e-9) return TopoDS_Wire();

    // Sample the wire into an ordered point list.
    std::vector<gp_Pnt> pts;
    try {
        for (BRepTools_WireExplorer ex(w); ex.More(); ex.Next()) {
            BRepAdaptor_Curve c(ex.Current());
            GCPnts_QuasiUniformDeflection d(c, 0.05);
            if (!d.IsDone() || d.NbPoints() < 2) continue;
            std::vector<gp_Pnt> seg;
            for (int i = 1; i <= d.NbPoints(); ++i) seg.push_back(d.Value(i));
            if (ex.Current().Orientation() == TopAbs_REVERSED)
                std::reverse(seg.begin(), seg.end());
            for (size_t i = pts.empty() ? 0 : 1; i < seg.size(); ++i)
                pts.push_back(seg[i]);
        }
    } catch (...) { return TopoDS_Wire(); }
    if (pts.size() < 3) return TopoDS_Wire();

    // Which way u must run along the sketch's X so the wrap reads the same from
    // outside as the sketch does from its front (not mirrored). The wrap maps
    // sketch (s, t) -> (u, h); from outside it keeps handedness when
    // d(u)/d(s) and d(h)/d(t) have the same sign relative to the surface's own
    // (u, v) frame. That frame is NOT a constant: it depends on whether the
    // cylinder's axis points along or against the sketch's Y (a Cylinder
    // primitive stands up, a revolved one may point either way) and on the
    // handedness of its Ax3. A fixed sign mirrored the text on the first.
    double uSign = -1.0;
    {
        const gp_Vec X(ax.XDirection()), Y(ax.YDirection());
        const gp_Vec Tu = X.Multiplied(-std::sin(uO)) + Y.Multiplied(std::cos(uO));
        const gp_Vec Rf = X.Multiplied(std::cos(uO)) + Y.Multiplied(std::sin(uO));
        const double q = Tu.Crossed(gp_Vec(Z)).Dot(Rf) >= 0.0 ? 1.0 : -1.0;
        const double eh = gp_Vec(Z).Dot(gp_Vec(sketchY)) >= 0.0 ? 1.0 : -1.0;
        uSign = q * eh;
    }

    // Map to (u, v): u = uO + horizontal/r (continuous), v = axial height.
    std::vector<gp_Pnt2d> uv;
    uv.reserve(pts.size() + 1);
    for (const auto& pt : pts) {
        double s = gp_Vec(O, pt).Dot(gp_Vec(sketchX));
        double h = gp_Vec(P, pt).Dot(gp_Vec(Z));
        uv.emplace_back(uO + uSign * s / r, h);
    }
    if (uv.front().Distance(uv.back()) > 1e-9) uv.push_back(uv.front());

    // Build pcurve line segments on the cylinder, assemble into a wire.
    try {
        BRepBuilderAPI_MakeWire mw;
        for (size_t i = 0; i + 1 < uv.size(); ++i) {
            const gp_Pnt2d& a = uv[i];
            const gp_Pnt2d& b = uv[i + 1];
            double len = a.Distance(b);
            if (len < 1e-12) continue;
            Handle(Geom2d_Line) ln = new Geom2d_Line(a, gp_Dir2d(gp_Vec2d(a, b)));
            TopoDS_Edge e = BRepBuilderAPI_MakeEdge(ln, buildOn, 0.0, len);
            BRepLib::BuildCurve3d(e);
            mw.Add(e);
        }
        if (mw.IsDone()) return mw.Wire();
    } catch (...) {}
    return TopoDS_Wire();
}

// Region face on the target surface: outer wire face MINUS hole wire
// faces, via a boolean cut. Building outer+holes into one MakeFace needs
// every wire's winding coordinated - with several projected holes the
// orientation search chased its tail (a six-bladed aperture logo failed
// both flip attempts). Single-wire faces orient reliably, and the cut
// needs no orientation reasoning at all.
TopoDS_Shape faceOnSurface(const Handle(Geom_Surface)& surf, TopoDS_Wire outer,
                           const std::vector<TopoDS_Wire>& holes) {
    TopoDS_Face outerF = singleWireFace(surf, outer);
    if (outerF.IsNull()) return TopoDS_Shape();
    if (holes.empty()) return outerF;

    TopTools_ListOfShape holeFaces;
    for (const auto& h : holes) {
        TopoDS_Face hf = singleWireFace(surf, h);
        if (hf.IsNull()) return TopoDS_Shape();
        holeFaces.Append(hf);
    }
    try {
        BRepAlgoAPI_Cut cut;
        TopTools_ListOfShape args;
        args.Append(outerF);
        cut.SetArguments(args);
        cut.SetTools(holeFaces);
        cut.Build();
        if (!cut.IsDone()) return TopoDS_Shape();
        TopoDS_Shape res = cut.Shape();
        if (res.IsNull() || faceArea(res) <= 0.0) return TopoDS_Shape();
        return res;
    } catch (...) { return TopoDS_Shape(); }
}

// The RADIAL stamp for a wrapped mark: the region on the cylinder of radius rA and
// the same region on the concentric cylinder of radius rB, joined by walls that run
// along the radius (ruled between the two loops, which differ only in radius) -
// so a wide mark keeps square edges all the way round instead of cutting in along
// the sketch's normal. Null when the pieces will not close into a solid.
TopoDS_Shape radialStamp(const TopoDS_Wire& outerA, const std::vector<TopoDS_Wire>& holesA,
                         const Handle(Geom_CylindricalSurface)& surfA,
                         const TopoDS_Wire& outerB, const std::vector<TopoDS_Wire>& holesB,
                         const Handle(Geom_CylindricalSurface)& surfB) {
    try {
        TopoDS_Shape fa = faceOnSurface(surfA, outerA, holesA);
        TopoDS_Shape fb = faceOnSurface(surfB, outerB, holesB);
        if (fa.IsNull() || fb.IsNull()) return TopoDS_Shape();
        BRepBuilderAPI_Sewing sew(1e-3);
        sew.Add(fa);
        sew.Add(fb);
        auto wall = [&](const TopoDS_Wire& a, const TopoDS_Wire& b) {
            BRepOffsetAPI_ThruSections ts(Standard_False, Standard_True);
            ts.AddWire(a);
            ts.AddWire(b);
            ts.Build();
            if (!ts.IsDone()) return false;
            sew.Add(ts.Shape());
            return true;
        };
        if (!wall(outerA, outerB)) return TopoDS_Shape();
        for (size_t i = 0; i < holesA.size() && i < holesB.size(); ++i)
            if (!wall(holesA[i], holesB[i])) return TopoDS_Shape();
        sew.Perform();
        TopoDS_Shape sewn = sew.SewedShape();
        TopoDS_Shell shell;
        for (TopExp_Explorer ex(sewn, TopAbs_SHELL); ex.More(); ex.Next()) {
            shell = TopoDS::Shell(ex.Current());
            break;
        }
        if (shell.IsNull()) return TopoDS_Shape();
        BRepBuilderAPI_MakeSolid ms(shell);
        if (!ms.IsDone()) return TopoDS_Shape();
        TopoDS_Solid solid = ms.Solid();
        BRepLib::OrientClosedSolid(solid);
        if (!BRepCheck_Analyzer(solid).IsValid()) return TopoDS_Shape();
        return solid;
    } catch (...) { return TopoDS_Shape(); }
}

} // namespace

ProjectSketchOp::ProjectSketchOp() = default;

void ProjectSketchOp::setBody(int id) { m_bodyId = id; }
void ProjectSketchOp::setTargetFace(const TopoDS_Face& f) { m_targetFace = f; }
void ProjectSketchOp::setSketchId(int id) { m_sketchId = id; }
void ProjectSketchOp::setRegionFilter(std::vector<int> indices) {
    m_regionFilter = std::move(indices);
    m_regionAnchors.clear();
}
void ProjectSketchOp::setRegionFilter(std::vector<int> indices,
                                      std::vector<glm::vec2> anchors) {
    m_regionFilter = std::move(indices);
    m_regionAnchors = anchors.size() == m_regionFilter.size() ? std::move(anchors)
                                                              : std::vector<glm::vec2>{};
}
void ProjectSketchOp::setDepth(double d) { m_depth = d; }
void ProjectSketchOp::setMode(Mode m) { m_mode = m; }

bool ProjectSketchOp::rebuildFromSketch(Document& doc) {
    const auto sketch = doc.getSketch(m_sketchId);
    if (!sketch) return false;
    m_builtFrom = std::make_shared<materializr::Sketch>(*sketch);
    m_asSaved = {};   // the user changed the sketch: this one it is
    return true;
}

void ProjectSketchOp::settleDrawing(const materializr::Sketch& asAtThisStep) {
    const AsSaved saved = std::exchange(m_asSaved, {});
    if (saved.before.IsNull() || saved.after.IsNull() || !m_builtFrom) return;
    const gp_Ax3 here = asAtThisStep.getPlane().Position(),
                 now = m_builtFrom->getPlane().Position();
    if (materializr::sketchGeometrySignature(asAtThisStep) ==
            materializr::sketchGeometrySignature(*m_builtFrom) &&
        here.Location().IsEqual(now.Location(), 1e-7) &&
        here.Direction().IsEqual(now.Direction(), 1e-9) &&
        here.XDirection().IsEqual(now.XDirection(), 1e-9))
        return;   // nearly every file: nothing was changed after the step

    // How far the step, made with this drawing and the values in the file, is from what it
    // had made.
    const double made = shapeVolume(saved.after);
    const auto off = [&](const materializr::Sketch& drawing) {
        std::vector<TopoDS_Shape> face;
        if (!SubShapeIndex::resolveAll(saved.before, m_faceIndices, TopAbs_FACE, face) || face.empty())
            return std::numeric_limits<double>::max();
        Document doc;
        ProjectSketchOp op;
        op.setBody(doc.addBody(saved.before, "before"));
        op.setSketchId(doc.addSketch(std::make_shared<materializr::Sketch>(drawing)));
        op.setTargetFace(TopoDS::Face(face.front()));
        op.setRegionFilter(m_regionFilter, m_regionAnchors);
        op.setDepth(saved.depth);
        op.setMode(saved.mode);
        op.setMirror(saved.mirror);
        op.setRadial(saved.radial);
        if (!op.execute(doc)) return std::numeric_limits<double>::max();
        // The volume alone cannot tell a drawing from the same one at another place.
        const TopoDS_Shape result = doc.getBody(op.getBodyId());
        GProp_GProps a, b;
        BRepGProp::VolumeProperties(result, a);
        BRepGProp::VolumeProperties(saved.after, b);
        return std::abs(shapeVolume(result) - made) +
               made * a.CentreOfMass().Distance(b.CentreOfMass());
    };
    if (off(asAtThisStep) < off(*m_builtFrom)) {
        m_builtFrom = std::make_shared<materializr::Sketch>(asAtThisStep);
        sawTarget(asAtThisStep);
    }
}

void ProjectSketchOp::sawTarget(const materializr::Sketch& sketch) {
    m_targetSeenFrom = sketch.getPlane().Position();
    m_haveSeenFrom = true;
}

bool ProjectSketchOp::execute(Document& doc) {
    if (m_bodyId < 0 || m_sketchId < 0 || m_targetFace.IsNull() ||
        m_depth < static_cast<double>(kMinProjectDepthMm)) {
        return false;
    }
    // The cascade's pinned FINAL sketch when one is set: a history replay rolls
    // the live sketch back to how it stood at this step, so reading it here
    // stamped the projection from before the sketch's later edits and moves.
    auto sketch = doc.cascadeSketchOverride(m_sketchId);
    if (!sketch) sketch = doc.getSketch(m_sketchId);
    // A replay without a pinned sketch is about something else (the height of the body, a
    // step switched off). The live sketch is rolled back in it just the same, so the stamp
    // fell back to the outline from before the sketch's later edits: use the one of the
    // last run, as the steps that keep their outline do.
    if (sketch && m_builtFrom && doc.isReplaying() && !doc.cascadeSketchOverride(m_sketchId)) {
        settleDrawing(*sketch);
        sketch = m_builtFrom;
    }
    if (!sketch) {
        std::fprintf(stderr, "[ProjectSketch] sketch %d not found\n",
                     m_sketchId);
        return false;
    }
    try {
        m_previousShape = doc.getBody(m_bodyId);

        // Re-resolve the target face against the (possibly rebuilt) body.
        // Mint the topo name on the first run; when the stored handle is no
        // longer a live sub-shape (an upstream edit moved/rebuilt the face),
        // resolve the name instead - a stale handle's plane still reads, so
        // without this the stamp lands at the OLD surface, buried or floating.
        {
            if (m_targetRef.empty()) {
                materializr::topo::Context mc;
                mc.doc = &doc; mc.shape = m_previousShape;
                mc.type = TopAbs_FACE;
                m_targetRef = materializr::topo::mint(m_targetFace, mc);
            }
            bool live = false;
            for (TopExp_Explorer ex(m_previousShape, TopAbs_FACE); ex.More();
                 ex.Next())
                if (ex.Current().IsSame(m_targetFace)) { live = true; break; }
            if (!live && !m_targetRef.empty()) {
                materializr::topo::Context rc;
                rc.doc = &doc; rc.shape = m_previousShape;
                rc.type = TopAbs_FACE;
                rc.crossRebuild = true;
                rc.was = m_targetOf;
                rc.picks = {m_targetFace};
                TopoDS_Shape f;
                if (materializr::topo::resolve(m_targetRef, rc, f) &&
                    !f.IsNull() && f.ShapeType() == TopAbs_FACE) {
                    // Orientation sanity guard (see MoveFaceOp): a resolution
                    // that flips the face normal is a mis-resolve - keep the
                    // stale handle's behaviour rather than stamp a wrong wall.
                    // A part that is turned takes its sketches along, so the face
                    // looks another way by just as much as this sketch does.
                    gp_Vec nOld, nNew;
                    const auto sameWay = [&] {
                        if (!outwardNormal(m_targetFace, nOld) ||
                            !outwardNormal(TopoDS::Face(f), nNew))
                            return false;
                        if (nOld.Normalized().Dot(nNew.Normalized()) > 0.7) return true;
                        if (!m_haveSeenFrom) return false;
                        gp_Trsf turned;
                        turned.SetDisplacement(m_targetSeenFrom, sketch->getPlane().Position());
                        return nOld.Transformed(turned).Normalized().Dot(nNew.Normalized()) > 0.7;
                    };
                    if (sameWay()) {
                        m_targetFace = TopoDS::Face(f);
                        live = true;
                    }
                }
            }
            if (live) {
                m_targetOf = m_previousShape;
                sawTarget(*sketch);
            }
        }

        // With nothing picked ("All regions"), the regions are the shapes drawn in
        // the sketch. A sketch drawn on a face also lists that face, less the
        // shapes on it, as a region of its own so the area around them can be
        // picked - projecting that too stamped the whole face. And the sketch keeps
        // its host face where it was when the sketch is moved off it, so after a
        // move the whole old face was stamped (#252: the box's top 5 mm cut away).
        // Extrude works from the drawn shapes alone for the same reason.
        std::vector<materializr::Sketch::Region> regions;
        if (m_regionFilter.empty() && !sketch->getSourceFace().IsNull()) {
            materializr::Sketch drawnOnly(*sketch);
            drawnOnly.setSourceFace(TopoDS_Face());
            regions = drawnOnly.buildRegions();
        } else {
            regions = sketch->buildRegions();
        }
        if (regions.empty()) {
            std::fprintf(stderr,
                         "[ProjectSketch] sketch has no closed regions\n");
            return false;
        }

        // Projection direction: along the sketch-plane normal, signed so that an
        // engrave goes into the body and an emboss out of the face.
        const gp_Pln& pln = sketch->getPlane();
        gp_Pnt org = pln.Location();
        gp_Dir dir = pln.Axis().Direction();
        gp_Vec faceNormal;
        const bool haveNormal = outwardNormal(m_targetFace, faceNormal);
        bool flat = false;
        try {
            flat = BRepAdaptor_Surface(m_targetFace).GetType() == GeomAbs_Plane;
        } catch (...) {}
        if (flat && haveNormal &&
            std::abs(faceNormal.Normalized().Dot(gp_Vec(dir))) > 1e-6) {
            // A flat face: into the body is against its outward normal, wherever
            // the sketch sits. "Toward the face from the sketch" only agrees when
            // the sketch is in front of it: from behind (the base plane under a
            // box, projected onto its top) it pointed out of the body, so an
            // engrave cut a 0.05 mm sliver and an emboss sank into the solid. A
            // plane takes the same projection along either sign of its normal.
            if (faceNormal.Dot(gp_Vec(dir)) > 0.0) dir.Reverse();
        } else {
            // Curved faces: toward the face's centre of mass from the sketch.
            GProp_GProps fg;
            BRepGProp::SurfaceProperties(m_targetFace, fg);
            gp_Vec toFace(org, fg.CentreOfMass());
            const double towardFace = toFace.Dot(gp_Vec(dir));
            if (std::abs(towardFace) > 1e-4) {
                if (towardFace < 0.0) dir.Reverse();
            } else if (haveNormal && faceNormal.Dot(gp_Vec(dir)) > 0.0) {
                // The sketch's plane runs through the face's centre (#252):
                // "toward the face" says nothing and a rounding error picked
                // the way. Go into the body, against the outward normal.
                dir.Reverse();
            }
        }

        // If the target is a CYLINDER, wrap the sketch around it (label-style)
        // rather than ray-projecting: ray projection can't reach past the
        // silhouette, so wide logos lost their edge regions. Flat / other faces
        // keep the ray projection.
        Handle(Geom_Surface) tsurf = BRep_Tool::Surface(m_targetFace);
        Handle(Geom_CylindricalSurface) cyl =
            Handle(Geom_CylindricalSurface)::DownCast(tsurf);
        const gp_Dir sketchX = pln.XAxis().Direction();
        const gp_Dir sketchY = pln.YAxis().Direction();
        double uO = 0.0;
        if (!cyl.IsNull()) {
            const gp_Ax3& cax = cyl->Position();
            // Front = where the outward normal faces the sketch (equals -dir),
            // in the cylinder's cross-section basis.
            double nx = -gp_Vec(dir).Dot(gp_Vec(cax.XDirection()));
            double ny = -gp_Vec(dir).Dot(gp_Vec(cax.YDirection()));
            uO = std::atan2(ny, nx);
        }
        // Mirrored: the whole selection is reflected about its own centre line
        // (the plane through the middle of the chosen regions, normal to the
        // sketch's X axis) before it is projected, so it lands where it was
        // drawn but reads the other way round.
        std::vector<int> wantedRegions;
        for (size_t k = 0; k < m_regionFilter.size(); ++k) {
            int idx = m_regionFilter[k];
            if (k < m_regionAnchors.size()) {
                const int byPoint = sketch->regionAtAnchor(regions, m_regionAnchors[k]);
                if (byPoint >= 0) idx = byPoint;
            }
            wantedRegions.push_back(idx);
        }
        gp_Trsf mirrorTrsf;
        if (m_mirror) {
            double lo = 1e300, hi = -1e300;
            for (size_t ri = 0; ri < regions.size(); ++ri) {
                if (!wantedRegions.empty() &&
                    std::find(wantedRegions.begin(), wantedRegions.end(),
                              static_cast<int>(ri)) == wantedRegions.end())
                    continue;
                for (TopExp_Explorer ex(regions[ri].outerWire, TopAbs_EDGE); ex.More(); ex.Next()) {
                    BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
                    const double a = c.FirstParameter(), b = c.LastParameter();
                    for (int i = 0; i <= 16; ++i) {
                        const double s = gp_Vec(org, c.Value(a + (b - a) * i / 16.0)).Dot(gp_Vec(sketchX));
                        lo = std::min(lo, s); hi = std::max(hi, s);
                    }
                }
            }
            if (hi >= lo) {
                const gp_Pnt centre = org.Translated(gp_Vec(sketchX) * (0.5 * (lo + hi)));
                mirrorTrsf.SetMirror(gp_Ax2(centre, sketchX));
            }
        }
        const bool doMirror = m_mirror && mirrorTrsf.Form() != gp_Identity;
        auto projectWire = [&](const TopoDS_Wire& wir0,
                               const Handle(Geom_CylindricalSurface)& on = nullptr) -> TopoDS_Wire {
            TopoDS_Wire wir = wir0;
            if (doMirror) {
                try {
                    wir = TopoDS::Wire(BRepBuilderAPI_Transform(wir0, mirrorTrsf, Standard_True).Shape());
                } catch (...) { return TopoDS_Wire(); }
            }
            return cyl.IsNull()
                ? projectNearest(wir, m_targetFace, dir, org)
                : wrapWireOnCylinder(wir, cyl, org, sketchX, sketchY, uO, on);
        };

        // One stamp tool per region: project outer + hole wires, rebuild as
        // a face on the target surface, sweep along the projection direction
        // with a small overlap past the surface so the boolean never sees a
        // tangent contact.
        const double eps = 0.05;
        const gp_Vec dv(dir);

        // Radial walls (cylinders only): the stamp runs between two concentric
        // cylinders - rA just clear of the surface, rB at the full depth - and its
        // walls follow the radius, instead of the straight push along the sketch's
        // normal. "Out" is away from the material: larger radius on an outside
        // wall, smaller inside a bore.
        const bool radial = m_radial && !cyl.IsNull();
        Handle(Geom_CylindricalSurface) surfA, surfB;
        if (radial) {
            double outSign = 1.0;
            try {
                BRepGProp_Face gf(m_targetFace);
                double u1, u2, v1, v2;
                gf.Bounds(u1, u2, v1, v2);
                gp_Pnt pc;
                gp_Vec nv;
                gf.Normal(0.5 * (u1 + u2), 0.5 * (v1 + v2), pc, nv);
                const gp_Ax3& cax = cyl->Position();
                gp_Vec rad(cax.Location(), pc);
                rad -= gp_Vec(cax.Direction()) * rad.Dot(gp_Vec(cax.Direction()));
                if (nv.Dot(rad) < 0.0) outSign = -1.0;
            } catch (...) {}
            const double r = cyl->Radius();
            const bool eng = m_mode == Mode::Engrave;
            const double rA = r + outSign * (eng ? eps : -eps);
            const double rB = r - outSign * (eng ? m_depth : -m_depth);
            if (rA < 1e-3 || rB < 1e-3) {
                std::fprintf(stderr,
                    "[ProjectSketch] depth reaches the axis of the cylinder\n");
                return false;
            }
            surfA = new Geom_CylindricalSurface(cyl->Position(), rA);
            surfB = new Geom_CylindricalSurface(cyl->Position(), rB);
        }
        TopTools_ListOfShape tools;
        double toolVolume = 0.0;
        int skipped = 0;
        reportProgress(0.0f, "Projecting sketch onto face\xE2\x80\xA6");
        for (size_t ri = 0; ri < regions.size(); ++ri) {
            if (!m_regionFilter.empty()) {
                bool wanted = false;
                for (int idx : wantedRegions)
                    if (idx == static_cast<int>(ri)) { wanted = true; break; }
                if (!wanted) continue;
            }
            // 0..0.9 over the regions; the final boolean owns the last tenth.
            if (reportProgress(0.9f * static_cast<float>(ri) / regions.size(),
                               "Projecting sketch onto face\xE2\x80\xA6"))
                return false; // user cancelled
            const auto& reg = regions[ri];
            std::fprintf(stderr,
                "[ProjectSketch] region %zu: projecting outer wire onto face.\n",
                ri);
            if (radial) {
                TopoDS_Wire oA = projectWire(reg.outerWire, surfA);
                TopoDS_Wire oB = projectWire(reg.outerWire, surfB);
                if (oA.IsNull() || oB.IsNull()) { skipped++; continue; }
                std::vector<TopoDS_Wire> hA, hB;
                bool ok = true;
                for (const auto& hw : reg.holeWires) {
                    TopoDS_Wire a = projectWire(hw, surfA), b = projectWire(hw, surfB);
                    if (a.IsNull() || b.IsNull()) { ok = false; break; }
                    hA.push_back(a);
                    hB.push_back(b);
                }
                TopoDS_Shape stamp = ok ? radialStamp(oA, hA, surfA, oB, hB, surfB)
                                        : TopoDS_Shape();
                if (stamp.IsNull()) { skipped++; continue; }
                toolVolume += std::abs(shapeVolume(stamp));
                tools.Append(stamp);
                continue;
            }
            TopoDS_Wire outer = projectWire(reg.outerWire);
            if (outer.IsNull()) { skipped++; continue; }
            std::vector<TopoDS_Wire> holes;
            bool holesOk = true;
            for (const auto& hw : reg.holeWires) {
                TopoDS_Wire ph = projectWire(hw);
                if (ph.IsNull()) { holesOk = false; break; }
                holes.push_back(ph);
            }
            if (!holesOk) { skipped++; continue; }
            TopoDS_Shape sub = faceOnSurface(tsurf, outer, holes);
            if (sub.IsNull()) { skipped++; continue; }

            gp_Trsf shift;
            TopoDS_Shape tool;
            if (m_mode == Mode::Engrave) {
                // start a hair OUTSIDE the surface, dig in along dir
                shift.SetTranslation(dv * (-eps));
                TopoDS_Shape start =
                    BRepBuilderAPI_Transform(sub, shift).Shape();
                tool = BRepPrimAPI_MakePrism(start, dv * (m_depth + eps))
                           .Shape();
            } else {
                // start a hair INSIDE the body, raise out against dir
                shift.SetTranslation(dv * eps);
                TopoDS_Shape start =
                    BRepBuilderAPI_Transform(sub, shift).Shape();
                tool = BRepPrimAPI_MakePrism(start, dv * (-(m_depth + eps)))
                           .Shape();
            }
            if (tool.IsNull()) { skipped++; continue; }
            toolVolume += std::abs(shapeVolume(tool));
            tools.Append(tool);
        }
        if (tools.IsEmpty()) {
            std::fprintf(stderr,
                         "[ProjectSketch] no region projected cleanly onto "
                         "the face - the sketch must land fully inside it\n");
            return false;
        }
        if (skipped > 0) {
            std::fprintf(stderr,
                         "[ProjectSketch] %d region(s) skipped (projected "
                         "off the face)\n", skipped);
        }
        // The final boolean is one monolithic OCCT call (can't report mid-call);
        // base ± a list of tools, returning the validated result or a null
        // shape on failure.
        // Non-destructive: by default a boolean widens tolerances on the shapes it is
        // given, so an attempt that went wrong spoiled the body and the tools for
        // the retry (and the body for the next preview).
        auto applyTools = [&](const TopoDS_Shape& base,
                              const TopTools_ListOfShape& tls,
                              double fuzzy = 0.0) -> TopoDS_Shape {
            TopTools_ListOfShape a;
            a.Append(base);
            TopoDS_Shape r;
            try {
                if (m_mode == Mode::Engrave) {
                    BRepAlgoAPI_Cut op;
                    op.SetArguments(a); op.SetTools(tls);
                    op.SetNonDestructive(Standard_True);
                    if (fuzzy > 0.0) op.SetFuzzyValue(fuzzy);
                    op.SetRunParallel(Standard_True); op.Build();
                    if (op.IsDone()) r = op.Shape();
                } else {
                    BRepAlgoAPI_Fuse op;
                    op.SetArguments(a); op.SetTools(tls);
                    op.SetNonDestructive(Standard_True);
                    if (fuzzy > 0.0) op.SetFuzzyValue(fuzzy);
                    op.SetRunParallel(Standard_True); op.Build();
                    if (op.IsDone()) r = op.Shape();
                }
            } catch (...) {}
            if (r.IsNull() || !BRepCheck_Analyzer(r).IsValid()) return TopoDS_Shape();
            return r;
        };

        // Run the boolean(s) on a WORKER thread - the combined cut is one
        // monolithic OCCT call that can't report mid-run, so running it on the
        // main thread froze the UI ("not responding"). The main thread pumps an
        // INDETERMINATE bar + events while the worker computes. The worker has
        // its own FPU state too, so the main thread's GL can't corrupt the
        // boolean. No reportProgress inside the worker - rendering is main-only.
        TopoDS_Shape result;
        const double v0 = shapeVolume(m_previousShape);
        // The accuracy shapeVolume asks for, on a body this size: a difference
        // smaller than this says nothing either way.
        const double noise = 1.0e-5 * std::abs(v0);
        // What a stamp of volume `t` takes off (or adds) when all of it but the
        // overlap past the surface meets the body.
        const auto expected = [&](double t) { return t * m_depth / (m_depth + eps); };
        const auto moved = [&](double before, double after) {
            return m_mode == Mode::Engrave ? before - after : after - before;
        };
        std::atomic<bool> done{false};
        std::thread worker([&]() {
            try {
                // One boolean first - cleanest and fastest when every tool's good.
                result = applyTools(m_previousShape, tools);
                const double got = result.IsNull() ? -1.0 - noise : moved(v0, shapeVolume(result));
                const bool wrong = got < -noise || got > toolVolume * 1.05 + noise;
                if (wrong || got < 0.9 * expected(toolVolume) - noise) {
                    // One bad tool sinks the combined boolean - or, worse, it comes
                    // back valid with a good stamp left out: two shapes drawn a hair
                    // over each other make a sliver region 0.02 mm wide, and cutting
                    // it together with its neighbour dropped the neighbour. So go in
                    // batches, then tool by tool, checking what each one moved, and
                    // keep whichever result did more. (A stamp that runs out through
                    // a thin wall falls short honestly; then the two agree.)
                    std::fprintf(stderr,
                        "[ProjectSketch] combined boolean moved %.3f of %.3f - "
                        "batching\n", got, expected(toolVolume));
                    std::vector<std::pair<double, TopoDS_Shape>> tv;
                    for (TopTools_ListIteratorOfListOfShape it(tools); it.More(); it.Next())
                        tv.push_back({std::abs(shapeVolume(it.Value())), it.Value()});
                    // Largest first: a sliver that will not go in is then the last
                    // to be tried, not the one that spoils the body for the rest.
                    std::stable_sort(tv.begin(), tv.end(),
                        [](const auto& x, const auto& y) { return x.first > y.first; });
                    TopoDS_Shape acc = m_previousShape;
                    double accVol = v0;
                    size_t applied = 0;
                    const size_t kBatch = 8;
                    const auto tryTools = [&](size_t from, size_t to, double floor) {
                        TopTools_ListOfShape some;
                        double vol = 0.0;
                        for (size_t k = from; k < to; ++k) {
                            some.Append(tv[k].second);
                            vol += tv[k].first;
                        }
                        TopoDS_Shape next = applyTools(acc, some);
                        if (next.IsNull()) return false;
                        const double nextVol = shapeVolume(next);
                        const double d = moved(accVol, nextVol);
                        if (d < floor * expected(vol) - noise || d > vol * 1.05 + noise)
                            return false;
                        acc = next;
                        accVol = nextVol;
                        applied += to - from;
                        return true;
                    };
                    for (size_t s = 0; s < tv.size(); s += kBatch) {
                        const size_t e = std::min(s + kBatch, tv.size());
                        if (tv.size() > kBatch && tryTools(s, e, 0.9)) continue;
                        for (size_t k = s; k < e; ++k) {
                            // No fuzzy retry: a fuzzy-tolerance boolean "rescued"
                            // a sliver region but silently merged/omitted faces on
                            // its neighbours and left the body invalid. Cleanly
                            // dropping the one bad tool beats corrupting adjacent
                            // ones.
                            if (!tryTools(k, k + 1, 0.0))
                                std::fprintf(stderr,
                                    "[ProjectSketch] tool of %.4f mm3 dropped "
                                    "(degenerate)\n", tv[k].first);
                        }
                    }
                    if (applied > 0 && (wrong || moved(v0, accVol) > got + noise))
                        result = acc;
                }
            } catch (...) {}
            done.store(true);
        });
        bool cancelled = false;
        while (!done.load()) {
            if (reportProgress(-1.0f, "Applying to body\xE2\x80\xA6")) cancelled = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        worker.join();
        if (cancelled) return false;
        if (result.IsNull()) {
            std::fprintf(stderr, "[ProjectSketch] nothing applied\n");
            return false;
        }

        // The volume must move the right way, by no more than the tools.
        double v1 = shapeVolume(result);
        double delta = (m_mode == Mode::Engrave) ? (v0 - v1) : (v1 - v0);
        if (delta < -noise - 1e-6 || delta > toolVolume * 1.5 + noise + 1e-6) {
            std::fprintf(stderr,
                         "[ProjectSketch] boolean produced a suspicious "
                         "volume change (%.3f of %.3f tool) - refusing\n",
                         delta, toolVolume);
            return false;
        }

        doc.updateBody(m_bodyId, result);
        if (sketch != m_builtFrom) m_builtFrom = std::make_shared<materializr::Sketch>(*sketch);
        return true;
    } catch (...) {
        std::fprintf(stderr, "[ProjectSketch] execute threw\n");
        return false;
    }
}

bool ProjectSketchOp::undo(Document& doc) {
    if (m_bodyId < 0 || m_previousShape.IsNull()) return false;
    try {
        doc.updateBody(m_bodyId, m_previousShape);
        return true;
    } catch (...) { return false; }
}

std::string ProjectSketchOp::description() const {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s sketch %s", m_mode == Mode::Engrave ? "Engrave" : "Emboss", materializr::fmtLength(m_depth).c_str());
    return buf;
}

void ProjectSketchOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Projection"));
    ImGui::Separator();
    ImGui::Text(materializr::tr("Mode: %s"),
                m_mode == Mode::Engrave ? "Engrave" : "Emboss");
    materializr::lengthField(materializr::trFormat("Depth (%s)", materializr::unitSuffix()).c_str(), &m_depth);
    ImGui::Text(materializr::tr("Sketch ID: %d"), m_sketchId);
    ImGui::Text(materializr::tr("Body ID: %d"), m_bodyId);
}

std::string ProjectSketchOp::serializeParams() const {
    std::string blob;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "body=%d;sketch=%d;depth=%.6f;mode=%d",
                  m_bodyId, m_sketchId, m_depth, static_cast<int>(m_mode));
    blob += buf;
    if (m_mirror) blob += ";mirror=1";
    if (m_radial) blob += ";radial=1";
    if (!m_regionFilter.empty()) {
        blob += ";regions=";
        for (size_t i = 0; i < m_regionFilter.size(); ++i) {
            if (i) blob += ',';
            blob += std::to_string(m_regionFilter[i]);
        }
        if (m_regionAnchors.size() == m_regionFilter.size()) {
            blob += ";ranch=";
            char pb[64];
            for (size_t i = 0; i < m_regionAnchors.size(); ++i) {
                std::snprintf(pb, sizeof(pb), "%s%.6f:%.6f", i ? "," : "",
                              m_regionAnchors[i].x, m_regionAnchors[i].y);
                blob += pb;
            }
        }
    }
    if (!m_previousShape.IsNull() && !m_targetFace.IsNull()) {
        std::string idx = SubShapeIndex::serialize(
            m_previousShape, {m_targetFace}, TopAbs_FACE);
        if (!idx.empty()) blob += ";face=" + idx;
    }
    // Topological face name (see MoveFaceOp); a single length-prefixed opaque
    // blob written LAST - read to end-of-string. Absent in old files.
    if (!m_targetRef.empty()) {
        std::string b = m_targetRef.serialize();
        blob += ";faceref=" + std::to_string(b.size()) + ":" + b;
    }
    return blob;
}

bool ProjectSketchOp::deserializeParams(const std::string& blob) {
    bool any = false;
    size_t pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        std::string key = blob.substr(pos, eq - pos);
        // faceref is a length-prefixed opaque blob written last - read to end.
        if (key == "faceref") {
            std::string rest = blob.substr(eq + 1);
            size_t c = rest.find(':');
            if (c != std::string::npos) {
                // Checked length, bounded by subtraction (ParamParse.h).
                size_t n = 0, payload = 0;
                if (materializr::readLenPrefix(rest, 0, c, n, payload))
                    m_targetRef = materializr::topo::Ref::parse(rest.substr(payload, n));
            }
            any = true;
            break;
        }
        std::string val = blob.substr(eq + 1, end - eq - 1);
        if      (key == "body")   { m_bodyId = std::atoi(val.c_str()); any = true; }
        else if (key == "sketch") { m_sketchId = std::atoi(val.c_str()); any = true; }
        else if (key == "depth")  { m_depth = std::atof(val.c_str()); any = true; }
        else if (key == "mode") {
            m_mode = std::atoi(val.c_str()) == 1 ? Mode::Emboss
                                                 : Mode::Engrave;
            any = true;
        }
        else if (key == "mirror") { m_mirror = std::atoi(val.c_str()) != 0; any = true; }
        else if (key == "radial") { m_radial = std::atoi(val.c_str()) != 0; any = true; }
        else if (key == "regions") {
            m_regionFilter.clear();
            size_t p = 0;
            while (p < val.size()) {
                size_t c = val.find(',', p);
                if (c == std::string::npos) c = val.size();
                m_regionFilter.push_back(
                    std::atoi(val.substr(p, c - p).c_str()));
                p = c + 1;
            }
            any = true;
        }
        else if (key == "ranch") {
            m_regionAnchors.clear();
            size_t p = 0;
            while (p < val.size()) {
                size_t c = val.find(',', p);
                if (c == std::string::npos) c = val.size();
                const std::string pair = val.substr(p, c - p);
                const size_t colon = pair.find(':');
                if (colon != std::string::npos)
                    m_regionAnchors.emplace_back(
                        static_cast<float>(std::atof(pair.c_str())),
                        static_cast<float>(std::atof(pair.c_str() + colon + 1)));
                p = c + 1;
            }
            any = true;
        }
        else if (key == "face") {
            m_faceIndices = SubShapeIndex::parse(val);
            any = true;
        }
        pos = end + 1;
    }
    return any;
}

bool ProjectSketchOp::rehydrateFromReload(const ReloadState& state,
                                          Document& doc) {
    if (m_bodyId < 0 || m_faceIndices.empty()) return false;

    m_previousShape.Nullify();
    for (const auto& [id, shp] : state.modifiedBefore)
        if (id == m_bodyId) { m_previousShape = shp; break; }
    if (m_previousShape.IsNull()) return false;

    std::vector<TopoDS_Shape> resolved;
    if (!SubShapeIndex::resolveAll(m_previousShape, m_faceIndices,
                                   TopAbs_FACE, resolved) ||
        resolved.empty()) {
        return false;
    }
    m_targetFace = TopoDS::Face(resolved.front());
    m_targetOf = m_previousShape;
    if (const auto sketch = doc.getSketch(m_sketchId)) sawTarget(*sketch);
    if (rebuildFromSketch(doc)) {
        m_asSaved = {m_previousShape, {}, m_depth, m_mode, m_mirror, m_radial};
        for (const auto& [id, shp] : state.modifiedAfter)
            if (id == m_bodyId) { m_asSaved.after = shp; break; }
    }
    return true;
}

OperationDiff ProjectSketchOp::captureDiff() const {
    OperationDiff d;
    if (m_bodyId >= 0 && !m_previousShape.IsNull())
        d.modifiedBefore.push_back({m_bodyId, m_previousShape});
    return d;
}
