#include "ui/LengthField.h"
#include "core/Units.h"
#include "../core/NumFormat.h"
#include "../core/UiKeepAlive.h"
#include "../core/OpProgress.h"
#include <functional>
#include "ExtrudeOp.h"
#include <BRepTools.hxx>
#include <TopTools_FormatVersion.hxx>
#include <BRep_Builder.hxx>
#include <sstream>
#include "Sketch.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp_Face.hxx>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <TopTools_ListOfShape.hxx>
#include <ctime>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeShape.hxx>
#include <GProp_GProps.hxx>
#include <BRepGProp.hxx>
#include <TopoDS_Compound.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include "UnifyTolerance.h"
#include <BRepCheck_Analyzer.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Vec.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <TopoDS.hxx>
#include <imgui.h>
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

ExtrudeOp::ExtrudeOp() = default;

void ExtrudeOp::setProfile(const TopoDS_Shape& wire) {
    m_profile = wire;
    // A freshly handed profile has no known plane frame until the sketch
    // path fills one (see m_profileFrame / profileStorable).
    m_hasProfileFrame = false;
    m_profileIsPicked = true;
    m_pickRebuilt.Nullify();
}

// Rebuild m_profile from the currently-live source sketch, using the same
// even-odd island construction the interactive extrude uses (see
// Sketch::buildProfileShape) so the cascade reproduces the original shape.

#include <BRepClass_FaceClassifier.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <TopoDS_Wire.hxx>
#include <BRepTools.hxx>
#include <gp_Pln.hxx>
#include <ElSLib.hxx>
#include <TopExp_Explorer.hxx>
#include "../ui/NumField.h"
#include "../i18n.h"
#include "../i18n.h"
#include "../i18n.h"
#include "ParamParse.h"
#include "BoolArgs.h"

namespace {
// Interior points of `face`, up to `maxPts`, spread over a UV grid. MANY
// points per original region on purpose (#53): if later-drawn sketch
// geometry SUBDIVIDED that region, each fragment holds some of the points,
// so region selection picks every fragment - reproducing the original
// sweep. One point would pick a single fragment (a fraction of the body).
int pointsInsideFace(const TopoDS_Face& face, std::vector<gp_Pnt>& out,
                     int maxPts = 12) {
    int added = 0;
    try {
        Standard_Real u0, u1, v0, v1;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        Handle(Geom_Surface) surf = BRep_Tool::Surface(face);
        if (surf.IsNull()) return 0;
        const double fr[5] = {0.5, 0.25, 0.75, 0.125, 0.875};
        for (double a : fr) {
            for (double b : fr) {
                if (added >= maxPts) return added;
                double u = u0 + (u1 - u0) * a, v = v0 + (v1 - v0) * b;
                gp_Pnt p = surf->Value(u, v);
                BRepClass_FaceClassifier cls(face, p, 1e-6);
                if (cls.State() == TopAbs_IN) { out.push_back(p); ++added; }
            }
        }
    } catch (...) {}
    return added;
}

GProp_GProps areaProps(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    return g;
}

// Footprint of `shape` on (or parallel to) the sketch plane, as 2D points.
// Parallel planar faces are grouped by their distance from the plane; the
// nearest group wins - a both-ways extrude has caps at ±distance and no
// face ON the plane at all (#53). Interior points project along the normal.
// The min-offset group of planar faces parallel to `pln`, TRANSLATED onto
// it (a both-ways extrude's caps sit at ±distance, never on the plane).
// Caps on both sides with the same area and centre are one outline twice: only
// one side is used, or a sweep of the result would have double the volume.
std::vector<TopoDS_Face> footprintFacesOnPlane(const TopoDS_Shape& shape,
                                               const gp_Pln& pln) {
    struct Cand { double off; bool above; TopoDS_Face f; };
    std::vector<Cand> cands;
    for (TopExp_Explorer fx(shape, TopAbs_FACE); fx.More(); fx.Next()) {
        const TopoDS_Face& f = TopoDS::Face(fx.Current());
        try {
            BRepAdaptor_Surface bs(f);
            if (bs.GetType() != GeomAbs_Plane) continue;
            gp_Pln fp = bs.Plane();
            if (!fp.Axis().Direction().IsParallel(pln.Axis().Direction(), 1e-4))
                continue;
            const double s = gp_Vec(pln.Location(), fp.Location())
                                 .Dot(gp_Vec(pln.Axis().Direction()));
            cands.push_back({std::abs(s), s > 0.0, f});
        } catch (...) {}
    }
    std::vector<TopoDS_Face> out;
    if (cands.empty()) return out;
    double best = 1e100;
    for (const auto& c : cands) best = std::min(best, c.off);
    const bool offPlane = best > 1e-4;
    bool sameOutlineTwice = false;
    if (offPlane) {
        GProp_GProps above, below;
        for (const auto& c : cands)
            if (c.off <= best + 1e-4) (c.above ? above : below).Add(areaProps(c.f));
        const double a = above.Mass(), b = below.Mass();
        if (a > 1e-9 && b > 1e-9 && std::abs(a - b) <= 1e-3 * a) {
            const gp_Vec between(below.CentreOfMass(), above.CentreOfMass());
            const gp_Vec n(pln.Axis().Direction());
            sameOutlineTwice = (between - n * between.Dot(n)).Magnitude() <= 1e-3 * std::sqrt(a);
        }
    }
    for (const auto& c : cands) {
        if (c.off > best + 1e-4) continue;
        if (sameOutlineTwice && !c.above) continue;
        TopoDS_Face f = c.f;
        if (best > 1e-6) {
            try {
                BRepAdaptor_Surface bs(f);
                gp_Pnt onFace = bs.Plane().Location();
                // Signed offset along the sketch normal.
                gp_Vec d(pln.Axis().Direction());
                double s = gp_Vec(pln.Location(), onFace).Dot(d);
                gp_Trsf tr;
                tr.SetTranslation(d.Multiplied(-s));
                f = TopoDS::Face(BRepBuilderAPI_Transform(f, tr, true).Shape());
            } catch (...) { continue; }
        }
        out.push_back(f);
    }
    return out;
}

// Merge coplanar fragments of a recovered footprint back into whole region
// faces - sweeping the raw fragment compound leaves internal seam walls in
// the body (face-count divergence downstream, and chamfer walks fail at the
// fragment boundaries).
TopoDS_Shape unifyProfile(const TopoDS_Shape& comp) {
    return materializr::unifySameDomain(comp, "Extrude profile");
}

std::vector<std::pair<double,double>> footprintPoints(
        const std::vector<TopoDS_Face>& faces, const gp_Pln& pln) {
    std::vector<std::pair<double,double>> pts;
    for (const auto& f : faces) {
        std::vector<gp_Pnt> ps;
        if (pointsInsideFace(f, ps) == 0) continue;
        for (const gp_Pnt& p : ps) {
            Standard_Real u, v;
            ElSLib::Parameters(pln, p, u, v);
            pts.push_back({u, v});
        }
    }
    return pts;
}

// True when part of `old`'s outer boundary still runs along `now`'s boundary.
// That is what a MERGE looks like (a dividing line was deleted: the region keeps
// its other sides and swallows its neighbour). A RESIZE replaces the whole
// boundary (a hole going from 8 to 10 mm leaves no part of the old circle), so
// there nothing is shared and the sketch's face is the answer.
bool sharesBoundary(const TopoDS_Face& old, const TopoDS_Face& now) {
    try {
        const TopoDS_Wire ow = BRepTools::OuterWire(old);
        const TopoDS_Wire nw = BRepTools::OuterWire(now);
        if (ow.IsNull() || nw.IsNull()) return false;
        int total = 0, onNew = 0;
        for (TopExp_Explorer ex(ow, TopAbs_EDGE); ex.More(); ex.Next()) {
            BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
            for (int i = 0; i <= 8; ++i) {
                gp_Pnt p = c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * (i / 8.0));
                BRepExtrema_DistShapeShape d(BRepBuilderAPI_MakeVertex(p).Vertex(), nw);
                ++total;
                if (d.IsDone() && d.Value() < 1e-3) ++onNew;
            }
        }
        return total > 0 && onNew >= std::max(2, total / 8);
    } catch (...) {
        return true;   // can't tell: keep the old, conservative behaviour
    }
}
} // namespace

namespace {
// The faces of a recovered footprint come off the saved body's BASE, whose outward normal
// points away from the extrusion - against the sketch plane's normal. An extrude sweeps
// along its profile face's normal, so such a profile went the wrong way: a body made at
// the wrong side of the sketch, on which everything built afterwards failed. Turn each
// face to agree with the plane.
TopoDS_Shape faceToPlane(const TopoDS_Shape& shape, const gp_Pln& pln) {
    if (shape.IsNull()) return shape;
    BRep_Builder bb;
    TopoDS_Compound out;
    bb.MakeCompound(out);
    int n = 0;
    for (TopExp_Explorer fx(shape, TopAbs_FACE); fx.More(); fx.Next()) {
        TopoDS_Face f = TopoDS::Face(fx.Current());
        try {
            BRepAdaptor_Surface bs(f);
            if (bs.GetType() == GeomAbs_Plane) {
                gp_Dir nd = bs.Plane().Axis().Direction();
                if (f.Orientation() == TopAbs_REVERSED) nd.Reverse();
                if (nd.Dot(pln.Axis().Direction()) < 0.0) f.Reverse();
            }
        } catch (...) {}
        bb.Add(out, f);
        ++n;
    }
    if (n == 0) return shape;
    if (n == 1) return TopExp_Explorer(out, TopAbs_FACE).Current();
    return out;
}
} // namespace

// The saved footprint, carried along with the sketch plane since it was laid on it.
TopoDS_Shape ExtrudeOp::recoveredOnSketch(const gp_Pln& now) const {
    if (m_recoveredProfile.IsNull()) return m_recoveredProfile;
    if (!m_hasRecoveredFrame) return faceToPlane(m_recoveredProfile, now);
    const gp_Ax3 to = now.Position();
    const gp_Ax3& from = m_recoveredFrame;
    if (from.Location().Distance(to.Location()) < 1e-9 &&
        from.Direction().IsEqual(to.Direction(), 1e-9) &&
        from.XDirection().IsEqual(to.XDirection(), 1e-9))
        return faceToPlane(m_recoveredProfile, now);
    try {
        gp_Trsf toLocal, fromLocal;
        toLocal.SetTransformation(from);       // world -> the frame it was laid on
        fromLocal.SetTransformation(to);       // world -> the frame the sketch is on now
        const gp_Trsf carry = fromLocal.Inverted().Multiplied(toLocal);
        return faceToPlane(BRepBuilderAPI_Transform(m_recoveredProfile, carry, true).Shape(), now);
    } catch (...) {
        return faceToPlane(m_recoveredProfile, now);
    }
}

void ExtrudeOp::rememberElements(const materializr::Sketch& sketch,
                                 const std::vector<TopoDS_Face>& all,
                                 const std::vector<TopoDS_Face>& used) {
    m_outlineElements.clear();
    std::vector<std::vector<int>> around;
    for (const TopoDS_Face& f : all) around.push_back(sketch.faceElements(f));
    std::vector<std::vector<int>> mine;
    for (const TopoDS_Face& f : used) {
        std::vector<int> ids = sketch.faceElements(f);
        if (ids.empty() || std::count(around.begin(), around.end(), ids) != 1) return;
        mine.push_back(std::move(ids));
    }
    m_outlineElements = std::move(mine);

    m_knownElements.clear();
    if (m_knownPts.empty()) return;
    materializr::Sketch drawnOnly(sketch);
    drawnOnly.setSourceFace(TopoDS_Face());
    const auto regions = drawnOnly.buildRegions();
    std::vector<glm::vec2> known;
    for (const auto& p : m_knownPts)
        known.emplace_back(static_cast<float>(p.first), static_cast<float>(p.second));
    const std::vector<int> fresh = drawnOnly.regionsMissingFrom(regions, known);
    for (int idx : drawnOnly.drawnRegions(regions)) {
        if (std::find(fresh.begin(), fresh.end(), idx) != fresh.end()) continue;
        std::vector<int> ids = drawnOnly.faceElements(regions[idx].face);
        if (!ids.empty()) m_knownElements.push_back(std::move(ids));
    }
}

bool ExtrudeOp::followMovedContours(const materializr::Sketch& sketch,
                                    const TopoDS_Shape& drawn) {
    if (m_regionPts.empty() || drawn.IsNull()) return false;
    const gp_Pln pln = sketch.getPlane();
    std::vector<TopoDS_Face> all;
    for (TopExp_Explorer fx(drawn, TopAbs_FACE); fx.More(); fx.Next())
        all.push_back(TopoDS::Face(fx.Current()));
    const bool inside = std::all_of(m_regionPts.begin(), m_regionPts.end(), [&](const auto& pt) {
        const gp_Pnt p = ElSLib::Value(pt.first, pt.second, pln);
        return std::any_of(all.begin(), all.end(), [&](const TopoDS_Face& f) {
            return BRepClass_FaceClassifier(f, p, 1e-4).State() == TopAbs_IN;
        });
    });
    if (inside) return false;
    const std::vector<TopoDS_Face> moved = findMovedOutline(sketch, all, recoveredOnSketch(pln));
    std::vector<std::pair<double, double>> pts = footprintPoints(moved, pln);
    if (moved.empty() || pts.empty()) return false;
    m_regionPts = std::move(pts);

    if (!m_knownPts.empty()) {
        materializr::Sketch drawnOnly(sketch);
        drawnOnly.setSourceFace(TopoDS_Face());
        auto regions = drawnOnly.buildRegions();
        bool allFound = true;
        if (!m_outlineElements.empty()) {   // else just loaded: nothing was drawn since
            std::vector<materializr::Sketch::Region> seen;
            size_t found = 0;
            for (auto& r : regions)
                if (std::find(m_knownElements.begin(), m_knownElements.end(),
                              drawnOnly.faceElements(r.face)) != m_knownElements.end()) {
                    seen.push_back(r);
                    ++found;
                }
            allFound = found >= m_knownElements.size();
            regions = std::move(seen);
        }
        if (allFound) m_knownPts.clear();   // else keep those of a deleted one, for Undo
        for (const glm::vec2& q : drawnOnly.drawnRegionSamples(regions))
            m_knownPts.push_back({q.x, q.y});
    }
    if (!m_recoveredProfile.IsNull()) {
        TopoDS_Compound outline;
        BRep_Builder bb;
        bb.MakeCompound(outline);
        for (const TopoDS_Face& f : moved) bb.Add(outline, f);
        m_recoveredProfile = moved.size() == 1 ? TopoDS_Shape(moved[0]) : TopoDS_Shape(outline);
        m_recoveredFrame = pln.Position();
        m_hasRecoveredFrame = true;
    }
    return true;
}

std::vector<TopoDS_Face> ExtrudeOp::findMovedOutline(const materializr::Sketch& sketch,
                                                     const std::vector<TopoDS_Face>& all,
                                                     const TopoDS_Shape& saved) const {
    std::vector<TopoDS_Face> found;
    if (!m_outlineElements.empty()) {
        std::vector<std::vector<int>> around;
        for (const TopoDS_Face& f : all) around.push_back(sketch.faceElements(f));
        for (const std::vector<int>& ids : m_outlineElements) {
            if (std::count(around.begin(), around.end(), ids) != 1) return {};
            found.push_back(all[std::find(around.begin(), around.end(), ids) - around.begin()]);
        }
        return found;
    }
    // Right after loading: the points in the file can be older than the last edits, the
    // outline in it cannot.
    if (saved.IsNull()) return found;
    for (TopExp_Explorer ex(saved, TopAbs_FACE); ex.More(); ex.Next()) {
        const GProp_GProps was = areaProps(ex.Current());
        const double size = std::sqrt(std::max(was.Mass(), 0.0));
        const TopoDS_Face* same = nullptr;
        for (const TopoDS_Face& f : all) {
            const GProp_GProps now = areaProps(f);
            if (std::abs(now.Mass() - was.Mass()) > 1e-3 * was.Mass() ||
                now.CentreOfMass().Distance(was.CentreOfMass()) > 1e-3 * size)
                continue;
            if (same) return {};
            same = &f;
        }
        if (!same) return {};
        found.push_back(*same);
    }
    return found;
}

bool ExtrudeOp::rebuildProfileFromSketch(Document& doc, bool adoptNewRegions, bool isLatest) {
    m_matchedOutline = false;
    if (m_sketchId < 0) return false;
    auto sk = doc.getSketch(m_sketchId);
    if (!sk) return false;

    TopoDS_Shape profile = sk->buildProfileShape();
    if (profile.IsNull()) return false;

    // Every successful exit below sets m_profile AND the plane frame it lies
    // on through this one lambda, so the two can never drift apart (the saved
    // outline record pairs them - see serializeStepText / profileStorable).
    const gp_Ax3 planeFrame = sk->getPlane().Position();
    auto commitProfile = [&](const TopoDS_Shape& p) {
        m_profile = p;
        m_profileFrame = planeFrame;
        m_hasProfileFrame = true;
        m_profileIsPicked = false;
        m_pickRebuilt.Nullify();
    };

    // Contours drawn since this extrude was made are part of the feature now: it
    // sweeps every region that held one of its recorded points PLUS every region
    // holding none of the points recorded at the start. Worked out per REGION,
    // not per profile island: a circle added around the extruded one leaves the
    // original a hole in the sketch's even-odd profile, but the disc is still the
    // region that was extruded.
    //
    // Which of those it takes depends on what it was applied to (SketchScope.h):
    // a Whole-scoped feature takes all of them, but only when it is the sketch's
    // latest feature (several taking the same contour would build it several
    // times); a Contours-scoped one takes only the ones that are COPIES of the
    // contours it used - a circle drawn separately is none of its business.
    const bool contoursScope = m_scope == SketchScope::Contours;
    if (adoptNewRegions && (contoursScope || isLatest) && !m_regionPts.empty() &&
        !m_knownPts.empty() && (!contoursScope || !m_usedSigs.empty())) {
        std::vector<glm::vec2> known;
        known.reserve(m_knownPts.size());
        for (const auto& p : m_knownPts)
            known.emplace_back(static_cast<float>(p.first), static_cast<float>(p.second));
        // Regions of what was DRAWN, never of the face the sketch sits on. A
        // sketch started on a body face also carries that face's own outline
        // and holes as region boundaries, and they move with the body: once the
        // extrude had cut a hole through the face, the face carried that hole,
        // so a drawn circle later made bigger was split into a ring around the
        // OLD hole. The ring plus the face's leftover were "contours drawn since"
        // and the cut left the old hole's disc standing - a pancake in the middle
        // of the enlarged hole, and the new circles ignored (1.8.0-beta.5 tester
        // list). The normal path below already works from the drawn profile only.
        materializr::Sketch drawnOnly(*sk);
        drawnOnly.setSourceFace(TopoDS_Face());
        const auto regions = drawnOnly.buildRegions();
        std::vector<int> fresh = drawnOnly.regionsMissingFrom(regions, known);
        if (contoursScope && !fresh.empty()) {
            fresh.erase(std::remove_if(fresh.begin(), fresh.end(), [&](int idx) {
                const std::vector<int> sig = drawnOnly.faceRootSignature(regions[idx].face);
                return sig.empty() ||
                       std::find(m_usedSigs.begin(), m_usedSigs.end(), sig) == m_usedSigs.end();
            }), fresh.end());
        }
        // A contour that was moved looks like one drawn since, too.
        if (!fresh.empty() && followMovedContours(*sk, profile))
            return rebuildProfileFromSketch(doc, adoptNewRegions, isLatest);
        if (!fresh.empty()) {
            BRep_Builder bb;
            TopoDS_Compound all;
            bb.MakeCompound(all);
            int usedRegions = 0, taken = 0;
            for (int idx : drawnOnly.drawnRegions(regions)) {
                if (regions[idx].face.IsNull()) continue;
                bool wanted = std::find(fresh.begin(), fresh.end(), idx) != fresh.end();
                bool used = false;
                for (const auto& p : m_regionPts)
                    if (drawnOnly.isPointInRegion(regions[idx],
                                            glm::vec2(static_cast<float>(p.first),
                                                      static_cast<float>(p.second)))) {
                        used = true;
                        break;
                    }
                if (used) ++usedRegions;
                if (used || wanted) { bb.Add(all, regions[idx].face); ++taken; }
            }
            if (usedRegions > 0 && taken > 0) {
                std::fprintf(stderr, "[Extrude] adopted %zu contour(s) drawn since the "
                             "extrude\n", fresh.size());
                commitProfile(taken == 1 ? TopoDS_Shape(TopExp_Explorer(all, TopAbs_FACE).Current())
                                         : unifyProfile(all));
                return true;
            }
        }
    }

    // Select only the regions this extrude ORIGINALLY used (#53). Without
    // recorded points, keep the whole profile (old behaviour / old files
    // whose footprint couldn't be derived).
    if (!m_regionPts.empty()) {
        const gp_Pln pln = sk->getPlane();
        const TopoDS_Shape recovered = recoveredOnSketch(pln);
        BRep_Builder bb;
        TopoDS_Compound keep;
        bb.MakeCompound(keep);
        int kept = 0;
        // Track how many of the RECORDED points found a home: a partial match
        // means part of the original area is gone from the sketch - selecting
        // just the surviving fragments would silently shrink the body, so the
        // historically-exact recovered profile wins instead (below).
        std::vector<bool> hit(m_regionPts.size(), false);
        std::vector<std::vector<size_t>> faceHits;   // per KEPT face: recorded points inside it
        std::vector<TopoDS_Face> keptFaces, all;
        for (TopExp_Explorer fx(profile, TopAbs_FACE); fx.More(); fx.Next()) {
            const TopoDS_Face& f = TopoDS::Face(fx.Current());
            all.push_back(f);
            std::vector<size_t> mineIdx;
            for (size_t pi = 0; pi < m_regionPts.size(); ++pi) {
                gp_Pnt p = ElSLib::Value(m_regionPts[pi].first,
                                         m_regionPts[pi].second, pln);
                BRepClass_FaceClassifier cls(f, p, 1e-4);
                if (cls.State() == TopAbs_IN) { mineIdx.push_back(pi); hit[pi] = true; }
            }
            if (!mineIdx.empty()) {
                bb.Add(keep, f); ++kept;
                keptFaces.push_back(f);
                faceHits.push_back(std::move(mineIdx));
            }
        }
        size_t matched = 0;
        for (bool h : hit) if (h) ++matched;
        // Not every point is inside a contour any more. A contour that was moved leaves
        // its points behind (and may leave them in another one), but the lines around it
        // are the same. Its old outline, the last resort below, kept a hole where it was
        // while the sketch showed it somewhere else.
        if (matched < m_regionPts.size() && followMovedContours(*sk, profile))
            return rebuildProfileFromSketch(doc, adoptNewRegions, isLatest);
        // Area sanity: if a region's boundary lines were later deleted, its
        // area gets absorbed into a bigger region - its recorded points still
        // match, but the selected face is far larger than what was extruded.
        // Judged PER FACE against the saved footprint faces that share its
        // recorded points, and only where the footprint covers it: a cut
        // through a curved body leaves a footprint on the sketch plane for
        // only SOME of its regions (a ring of holes through a dome: just the
        // one on the flat top), so comparing the whole selection to the
        // footprint's total made every other hole look like ballooning and
        // swapped them all out for the one.
        // Only for a file whose sketch and body ALREADY differed when it was
        // loaded. If they agreed then (m_sketchAgreedOnLoad), a bigger region is
        // an edit the user made since, and is followed as in a project that was
        // never closed.
        if (kept > 0 && !recovered.IsNull()) {
            GProp_GProps nowCovered, outline;     // compared as a whole, below
            std::vector<TopoDS_Face> counted;     // one outline face can lie under two regions
            for (size_t k = 0; k < keptFaces.size(); ++k) {
                double aOrig = 0.0;
                std::vector<TopoDS_Face> sharedFaces;
                for (TopExp_Explorer ox(recovered, TopAbs_FACE); ox.More(); ox.Next()) {
                    const TopoDS_Face& of = TopoDS::Face(ox.Current());
                    bool shares = false;
                    for (size_t pi : faceHits[k]) {
                        gp_Pnt p = ElSLib::Value(m_regionPts[pi].first,
                                                 m_regionPts[pi].second, pln);
                        BRepClass_FaceClassifier cls(of, p, 1e-4);
                        if (cls.State() == TopAbs_IN) { shares = true; break; }
                    }
                    if (!shares) continue;
                    const GProp_GProps g = areaProps(of);
                    aOrig += g.Mass();
                    sharedFaces.push_back(of);
                    if (std::none_of(counted.begin(), counted.end(),
                                     [&](const TopoDS_Face& c) { return c.IsSame(of); })) {
                        counted.push_back(of);
                        outline.Add(g);
                    }
                }
                const GProp_GProps nowProps = areaProps(keptFaces[k]);
                const double aNow = nowProps.Mass();
                if (!sharedFaces.empty()) nowCovered.Add(nowProps);
                // A bigger face only counts as ballooning when it still shares
                // part of the old boundary (see sharesBoundary): a hole resized
                // from 8 to 10 mm is 1.56x the area and must be FOLLOWED.
                bool merged = false;
                if (!m_sketchAgreedOnLoad && aOrig > 1e-9 && aNow > aOrig * 1.5)
                    for (const auto& of : sharedFaces)
                        if (sharesBoundary(of, keptFaces[k])) { merged = true; break; }
                if (merged) {
                    std::fprintf(stderr, "[Extrude] matched region area %.0f far "
                                 "exceeds the original footprint %.0f - using the "
                                 "saved footprint profile\n", aNow, aOrig);
                    commitProfile(recovered);
                    return true;
                }
            }
            // Same area AND same centre: a region that was moved, or changed on
            // two sides, can keep its area.
            const double a = outline.Mass();
            m_matchedOutline = a > 1e-9 && std::abs(nowCovered.Mass() - a) <= 1e-3 * a &&
                nowCovered.CentreOfMass().Distance(outline.CentreOfMass()) <= 1e-3 * std::sqrt(a);
        }
        if (kept > 0 && matched == m_regionPts.size()) rememberElements(*sk, all, keptFaces);
        // A PARTIAL match (some recorded points no longer inside any face) is
        // followed, not refused: the surviving faces ARE the sketch's answer.
        // This used to fall back to the saved footprint, but the recorded
        // points are a grid sampled over the original regions - shrink a hole
        // from 8 mm to 6 mm and the samples between the two radii no longer
        // land anywhere, so the cut kept its OLD 8 mm hole while the sketch
        // showed 6 (and deleting one of several holes likewise left it
        // standing). Only when NOTHING matches (the region moved away or was
        // deleted wholesale, below) does the footprint stand in.
        if (kept > 0 && matched < m_regionPts.size())
            std::fprintf(stderr, "[Extrude] %zu/%zu recorded region points "
                         "still inside the sketch - following its current "
                         "regions\n", matched, m_regionPts.size());
        if (kept > 0) {
            commitProfile(kept == 1 ? TopoDS_Shape(TopExp_Explorer(keep, TopAbs_FACE).Current())
                                    : TopoDS_Shape(keep));
            return true;
        }
        if (!recovered.IsNull()) {
            // The recorded regions are GONE from the sketch (later deleted /
            // moved). Sweep the historically-correct footprint instead of
            // every region the sketch now has.
            std::fprintf(stderr, "[Extrude] recorded regions missing from the "
                         "sketch - using the saved footprint profile\n");
            commitProfile(recovered);
            return true;
        }
        std::fprintf(stderr, "[Extrude] recorded regions not found in the "
                     "sketch's current shape - falling back to ALL regions\n");
    } else if (!m_recoveredProfile.IsNull()) {
        const TopoDS_Shape recovered = recoveredOnSketch(sk->getPlane());
        // No recorded points at all (old file whose footprint faces were
        // recovered but couldn't be point-sampled) - the recovered faces are
        // still the exact historical profile; sweep them, never ALL regions.
        commitProfile(recovered);
        std::fprintf(stderr, "[Extrude] no region points - using the saved "
                     "footprint profile directly\n");
        return true;
    }
    commitProfile(profile);
    return true;
}

void ExtrudeOp::setDistance(double distance) {
    m_distance = distance;
}

void ExtrudeOp::setDirection(ExtrudeDirection dir) {
    m_direction = dir;
}

void ExtrudeOp::setMode(ExtrudeMode mode) {
    m_mode = mode;
}

void ExtrudeOp::setTargetBody(int bodyId) {
    m_targetBodyId = bodyId;
}

void ExtrudeOp::setDraftAngle(double degrees) {
    m_draftAngle = degrees;
}


// Time-boxed boolean build, mirroring BooleanOp. An extrude-subtract against a
// body with tolerance-inflated seams was measured grinding indefinitely -- and
// these cuts RE-RUN at project load, so one bad step made the file unopenable:
// the app sat at 98% CPU forever before the window ever appeared.
namespace {
// The 45 s abandon budget and the UI keep-alive, on top of OpProgressBridge so
// a commit run behind the progress window (ExtrudeController::
// wantsDeferredCommit) also gets a live bar and a Cancel that lands inside the
// boolean. With no sink the bridge reports nothing and this is the keep-alive
// and time box alone, exactly as before.
struct ExtrudeTimeBox : public materializr::OpProgressBridge {
    DEFINE_STANDARD_RTTI_INLINE(ExtrudeTimeBox, materializr::OpProgressBridge)
    std::clock_t start; double limit;
    ExtrudeTimeBox(double seconds, std::function<bool(float, const char*)> sink,
                   const char* label)
        : materializr::OpProgressBridge(std::move(sink), label),
          start(std::clock()), limit(seconds) {}
    Standard_Boolean UserBreak() override {
        // These two overrides are the ONLY points where control comes back to
        // us during a multi-second Build(). Pump the UI here or the window
        // cannot answer the compositor's ping and gets flagged unresponsive --
        // four of these booleans re-run back to back on every project load.
        // uiKeepAlive() self-throttles and no-ops off the main thread.
        materializr::uiKeepAlive();
        return materializr::OpProgressBridge::UserBreak() ||
               double(std::clock() - start) / CLOCKS_PER_SEC > limit;
    }
    bool timedOut() const {
        return double(std::clock() - start) / CLOCKS_PER_SEC > limit;
    }
protected:
    void Show(const Message_ProgressScope& s, const Standard_Boolean f) override {
        materializr::OpProgressBridge::Show(s, f);
        materializr::uiKeepAlive();
    }
};
template <class OP>
bool timedBooleanBuild(OP& op, const TopoDS_Shape& a, const TopTools_ListOfShape& tools,
                       const char* what,
                       std::function<bool(float, const char*)> sink = {}) {
    TopTools_ListOfShape la;
    la.Append(a);
    op.SetArguments(la);
    op.SetTools(tools);
    materializr::keepOperands(op);
    op.SetRunParallel(Standard_True);
    Handle(ExtrudeTimeBox) tb = new ExtrudeTimeBox(45.0, std::move(sink),
                                                   materializr::tr("Extrude"));
    op.Build(tb->Start());
    if (tb->cancelled()) return false;   // user cancel: a clean no-op
    if (tb->timedOut()) {
        std::fprintf(stderr, "[Extrude] %s abandoned after 45 s -- the target "
                     "body's geometry is too degenerate for this boolean.\n", what);
        return false;
    }
    return op.IsDone();
}

TopTools_ListOfShape oneTool(const TopoDS_Shape& shape) {
    TopTools_ListOfShape tools;
    tools.Append(shape);
    return tools;
}

// The solids of a sweep as separate boolean tools, in the order of the sweep. A
// boolean compares its tools with each other but never the parts INSIDE one
// tool, so regions that touch without a shared edge (Sketch::buildProfileShape
// makes each region on its own) gave an invalid result as one compound.
TopTools_ListOfShape sweptTools(const TopoDS_Shape& swept) {
    TopTools_ListOfShape solids;
    for (TopExp_Explorer ex(swept, TopAbs_SOLID); ex.More(); ex.Next())
        solids.Append(ex.Current());
    if (solids.Extent() < 2) return oneTool(swept);
    if (TopExp_Explorer(swept, TopAbs_FACE, TopAbs_SOLID).More()) {
        // Taking only the solids would drop this part without a word.
        std::fprintf(stderr, "[Extrude] the sweep has a face outside its solids - "
                     "using it as one tool\n");
        return oneTool(swept);
    }
    return solids;
}

// One face of a profile, as sameProfileFaces compares it.
struct ProfileFace {
    TopoDS_Face face;
    gp_Pnt centre;
    gp_Vec normal;
    double area = 0.0;

    explicit ProfileFace(const TopoDS_Face& f) : face(f) {
        const GProp_GProps g = areaProps(f);
        area = std::abs(g.Mass());
        centre = g.CentreOfMass();
        BRepGProp_Face prop(f);
        double u0, u1, v0, v1;
        gp_Pnt at;
        prop.Bounds(u0, u1, v0, v1);
        prop.Normal((u0 + u1) * 0.5, (v0 + v1) * 0.5, at, normal);
        normal.Normalize();
    }
};

// True when every picked face has a rebuilt face of its own that covers the same
// area. Face by face, never by totals: of three circles in each other, the
// innermost disc and the ring around the middle one can have the same area and
// the same centre. The tolerances follow the 0.001 mm Sketch::buildRegions
// works with.
bool sameProfileFaces(const TopoDS_Shape& picked, const TopoDS_Shape& rebuilt) {
    std::vector<ProfileFace> want, have;
    for (TopExp_Explorer ex(picked, TopAbs_FACE); ex.More(); ex.Next())
        want.emplace_back(TopoDS::Face(ex.Current()));
    for (TopExp_Explorer ex(rebuilt, TopAbs_FACE); ex.More(); ex.Next())
        have.emplace_back(TopoDS::Face(ex.Current()));
    if (want.empty() || want.size() != have.size()) return false;

    std::vector<bool> taken(have.size(), false);
    for (const ProfileFace& w : want) {
        std::vector<gp_Pnt> inside;
        if (pointsInsideFace(w.face, inside) == 0) return false;
        GProp_GProps outline;
        BRepGProp::LinearProperties(w.face, outline);
        const double areaTol = 1e-3 * outline.Mass();
        bool found = false;
        for (size_t i = 0; i < have.size() && !found; ++i) {
            const ProfileFace& h = have[i];
            if (taken[i] || std::abs(h.area - w.area) > areaTol ||
                h.centre.Distance(w.centre) > 2e-3 || h.normal.Dot(w.normal) < 0.999)
                continue;
            found = std::all_of(inside.begin(), inside.end(), [&](const gp_Pnt& p) {
                return BRepClass_FaceClassifier(h.face, p, 1e-4).State() == TopAbs_IN;
            });
            if (found) taken[i] = true;
        }
        if (!found) return false;
    }
    return true;
}
} // namespace

// The picked regions and the profile a rebuild makes hold the same faces in
// another order, and only the picked ones share edges. Sweeping the pick now and
// a rebuild at the next sketch edit moved the face ids (a fillet jumped to
// another edge) and lost the draft, which fails on solids that share a wall. So a
// join or a cut sweeps the rebuilt form from its first run, unless it is not the
// same area: a ring picked with the disc inside it, or a profile that is not on
// the sketch plane.
TopoDS_Shape ExtrudeOp::profileToSweep(Document& doc) {
    if (!m_profileIsPicked || m_sketchId < 0 ||
        (m_mode != ExtrudeMode::Union && m_mode != ExtrudeMode::Subtract))
        return m_profile;
    if (!m_pickRebuilt.IsNull()) return m_pickRebuilt;

    const TopoDS_Shape picked = m_profile;
    const gp_Ax3 pickedFrame = m_profileFrame;
    const bool pickedHasFrame = m_hasProfileFrame;
    TopoDS_Shape rebuilt;
    try {
        if (rebuildProfileFromSketch(doc) && sameProfileFaces(picked, m_profile))
            rebuilt = m_profile;
    } catch (...) {}
    m_profile = picked;
    m_profileFrame = pickedFrame;
    m_hasProfileFrame = pickedHasFrame;
    m_profileIsPicked = true;
    m_pickRebuilt = rebuilt;
    if (!rebuilt.IsNull()) return rebuilt;
    std::fprintf(stderr, "[Extrude] the sketch does not give the picked regions again - "
                 "using them as picked\n");
    return picked;
}

bool ExtrudeOp::execute(Document& doc) {
    if (m_pendingMode >= 0) {
        const ExtrudeMode nm = static_cast<ExtrudeMode>(m_pendingMode);
        if (m_mode == ExtrudeMode::NewBody && nm != ExtrudeMode::NewBody &&
            m_createdBodyId >= 0)
            m_savedCreatedId = m_createdBodyId;
        if (nm == ExtrudeMode::NewBody && m_createdBodyId < 0)
            m_createdBodyId = m_savedCreatedId;
        m_mode = nm;
        m_targetBodyId = (nm == ExtrudeMode::NewBody) ? -1 : m_pendingTarget;
        m_pendingMode = -1;
    }
    // Emptied BEFORE any early return: a step can fail and stay enabled, and
    // a later rollback calls its undo() - an old record would then write an
    // old shape into a body this run never touched.
    m_record.clear();
    if (m_profile.IsNull()) {
        return false;
    }
    // A zero-length prism of a curved profile "succeeds" with a degenerate
    // solid that then takes ~40 s to mesh (a typed leading "0" lands here).
    // Refuse it cleanly, as a rectangular profile already does.
    if (!(std::abs(m_distance) >= 1e-4)) {
        return false;
    }

    try {
        // The sketch plane frame the present profile lies on, filled ONCE.
        // Never re-read from the live sketch at each execute: after a Move
        // Sketch a replay undoes the move before this step runs, so the live
        // sketch holds the OLD plane while m_profile already holds the new
        // one - re-reading here would pair them wrongly.
        if (!m_hasProfileFrame && m_sketchId >= 0) {
            if (auto sk = doc.getSketch(m_sketchId)) {
                m_profileFrame = sk->getPlane().Position();
                m_hasProfileFrame = true;
            }
        }

        // Record WHICH regions this extrude uses (#53): one interior point
        // per profile face, in sketch-2D. Captured once from the picked
        // profile; refreshed only if the face count changed (a re-derive
        // through rebuildProfileFromSketch keeps the same regions).
        if (m_sketchId >= 0) {
            if (m_regionPts.empty()) {
                std::vector<std::pair<double,double>> pts;
                if (auto sk = doc.getSketch(m_sketchId)) {
                    const gp_Pln pln = sk->getPlane();
                    for (TopExp_Explorer fx(m_profile, TopAbs_FACE);
                         fx.More(); fx.Next()) {
                        std::vector<gp_Pnt> ps;
                        if (pointsInsideFace(TopoDS::Face(fx.Current()), ps) == 0)
                            { pts.clear(); break; }
                        for (const gp_Pnt& p : ps) {
                            Standard_Real u, v;
                            ElSLib::Parameters(pln, p, u, v);
                            pts.push_back({u, v});
                        }
                    }
                }
                if (!pts.empty()) {
                    m_regionPts = std::move(pts);
                    // ... and what else the sketch held, so a contour drawn
                    // later can be told from one deliberately left out.
                    m_knownPts.clear();
                    if (auto sk = doc.getSketch(m_sketchId))
                    {
                        // Same drawn-only view the rebuild compares against.
                        materializr::Sketch drawnOnly(*sk);
                        drawnOnly.setSourceFace(TopoDS_Face());
                        for (const glm::vec2& q : drawnOnly.drawnRegionSamples(drawnOnly.buildRegions()))
                            m_knownPts.push_back({q.x, q.y});
                        std::vector<TopoDS_Face> all, used;
                        const TopoDS_Shape drawn = sk->buildProfileShape();
                        if (!drawn.IsNull())
                            for (TopExp_Explorer fx(drawn, TopAbs_FACE); fx.More(); fx.Next())
                                all.push_back(TopoDS::Face(fx.Current()));
                        for (TopExp_Explorer fx(m_profile, TopAbs_FACE); fx.More(); fx.Next())
                            used.push_back(TopoDS::Face(fx.Current()));
                        rememberElements(*sk, all, used);
                    }
                }
            }
        }

        // A contour-scoped extrude remembers WHICH contours it used by what they
        // are bounded by (see SketchScope.h), so copies of them can be told from
        // everything else drawn in the sketch later.
        if (m_sketchId >= 0 && m_scope == SketchScope::Contours && m_usedSigs.empty()) {
            if (auto sk = doc.getSketch(m_sketchId)) {
                for (TopExp_Explorer fx(m_profile, TopAbs_FACE); fx.More(); fx.Next()) {
                    auto sig = sk->faceRootSignature(TopoDS::Face(fx.Current()));
                    if (!sig.empty() &&
                        std::find(m_usedSigs.begin(), m_usedSigs.end(), sig) == m_usedSigs.end())
                        m_usedSigs.push_back(std::move(sig));
                }
            }
        }

        const TopoDS_Shape profile = profileToSweep(doc);
        TopoDS_Shape extrudedShape;

        // Compute extrude direction from the profile face's normal. A
        // compound profile (multi-island extrude) uses its first face -
        // all islands of one sketch are coplanar. Falling through to the
        // old default-Z here swept sketches whose plane contains Z along
        // their own plane: flat "2D projection" bodies.
        gp_Vec faceNormal(0, 0, 1); // default Z
        gp_Pnt onProfile(0, 0, 0);
        TopoDS_Shape normShape = profile;
        if (normShape.ShapeType() != TopAbs_FACE) {
            TopExp_Explorer fx(normShape, TopAbs_FACE);
            if (fx.More()) normShape = fx.Current();
        }
        if (normShape.ShapeType() == TopAbs_FACE) {
            BRepGProp_Face prop(TopoDS::Face(normShape));
            gp_Pnt center;
            gp_Vec norm;
            double u1, u2, v1, v2;
            prop.Bounds(u1, u2, v1, v2);
            prop.Normal((u1+u2)*0.5, (v1+v2)*0.5, center, norm);
            if (norm.Magnitude() > 1e-10) {
                faceNormal = norm.Normalized();
                onProfile = center;
            }
        }

        // Own TShapes for this extrusion - same TShape-sharing hazard as
        // PushPullOp (see comment there).
        TopoDS_Shape ownProfile = BRepBuilderAPI_Copy(profile).Shape();

        if (m_direction == ExtrudeDirection::Symmetric) {
            double halfDist = m_distance / 2.0;
            gp_Vec vecUp = faceNormal * halfDist;
            gp_Vec vecDown = faceNormal * (-halfDist);

            BRepPrimAPI_MakePrism prismUp(ownProfile, vecUp);
            prismUp.Build();
            if (!prismUp.IsDone()) return false;

            BRepPrimAPI_MakePrism prismDown(ownProfile, vecDown);
            prismDown.Build();
            if (!prismDown.IsDone()) return false;

            BRepAlgoAPI_Fuse fuse;
            materializr::setBooleanShapes(fuse, prismUp.Shape(), prismDown.Shape());
            fuse.Build();
            if (!fuse.IsDone()) return false;
            extrudedShape = fuse.Shape();
            extrudedShape = materializr::unifySameDomain(extrudedShape, "Extrude");
        } else {
            gp_Vec direction = faceNormal * m_distance;
            BRepPrimAPI_MakePrism prism(ownProfile, direction);
            prism.Build();
            if (!prism.IsDone()) {
                return false;
            }
            // Result copy: see PushPullOp - prism caps share a TShape
            // otherwise, ghosting the selection highlight.
            extrudedShape = BRepBuilderAPI_Copy(prism.Shape()).Shape();

            // Apply draft angle to lateral faces if specified
            if (std::abs(m_draftAngle) > 0.01) {
                try {
                    double angleRad = m_draftAngle * M_PI / 180.0;
                    // The outline keeps its size where it was drawn, and the sides lean
                    // from there on, in the direction of the extrusion. Measured from the
                    // world's origin, a sketch 50 mm up lost 4 mm on every side at 5
                    // degrees, and a part that was turned got another shape.
                    const gp_Dir pullDir(m_distance > 0 ? faceNormal : faceNormal.Reversed());
                    const gp_Pln neutralPlane(onProfile, pullDir);

                    BRepOffsetAPI_DraftAngle drafter(extrudedShape);
                    for (TopExp_Explorer exp(extrudedShape, TopAbs_FACE); exp.More(); exp.Next()) {
                        TopoDS_Face face = TopoDS::Face(exp.Current());
                        // Only draft lateral faces (skip top/bottom)
                        BRepAdaptor_Surface surf(face);
                        if (surf.GetType() == GeomAbs_Plane) {
                            gp_Pln facePln = surf.Plane();
                            double dot = std::abs(facePln.Axis().Direction().Dot(pullDir));
                            if (dot < 0.9) {
                                drafter.Add(face, pullDir, angleRad, neutralPlane);
                            }
                        }
                    }
                    drafter.Build();
                    if (drafter.IsDone()) {
                        extrudedShape = drafter.Shape();
                    }
                } catch (...) {
                    // Draft failed - keep the undrafted shape
                }
            }
        }

        // Boolean-mode face lineage: capture the target's map, record the
        // builder's Generated/Modified against BOTH inputs, propagate onto
        // the result, and complete with STABLE minted ids (reused across
        // re-executes while the uncovered count matches). Published after
        // updateBody in each boolean case below.
        auto publishBoolLineage = [&](BRepBuilderAPI_MakeShape& bld,
                                      const TopoDS_Shape& toolShape,
                                      const TopoDS_Shape& result) {
            m_boolLedger.capture(bld, m_record.before, TopAbs_FACE);
            m_boolLedger.captureAdd(bld, toolShape, TopAbs_FACE);
            doc.setBodyLedger(m_targetBodyId, &m_boolLedger);
            materializr::topo::FaceIdMap next = materializr::topo::propagate(
                {{&m_record.faceIds, m_record.before}}, m_boolLedger,
                result);
            std::vector<TopoDS_Shape> uncovered;
            for (TopExp_Explorer ex(result, TopAbs_FACE); ex.More(); ex.Next())
                if (!materializr::topo::idsFor(next, ex.Current()))
                    uncovered.push_back(ex.Current());
            if (m_mintedIds.size() != uncovered.size()) {
                m_mintedIds.clear();
                for (size_t i = 0; i < uncovered.size(); ++i)
                    m_mintedIds.push_back(doc.mintFaceId());
            }
            for (size_t i = 0; i < uncovered.size(); ++i)
                materializr::topo::addId(next, uncovered[i], m_mintedIds[i]);
            doc.setBodyFaceIds(m_targetBodyId, std::move(next));
        };

        // For a join and a cut. A symmetric sweep is already one fused shape, and
        // an intersection never refused touching regions.
        auto booleanTools = [&] {
            return m_direction == ExtrudeDirection::Symmetric ? oneTool(extrudedShape)
                                                              : sweptTools(extrudedShape);
        };

        // Validate-or-refuse (same gate as BooleanOp/FilletOp/ShellOp): OCCT
        // booleans can report IsDone() yet hand back a null, empty, or
        // topologically invalid shape (a subtract that consumed the whole
        // body, a self-intersecting fuse). Committing one crashes later
        // tessellation/boolean/save, so refuse it here instead.
        auto commitGuard = [](const TopoDS_Shape& s) {
            if (s.IsNull()) return false;
            GProp_GProps gp;
            BRepGProp::VolumeProperties(s, gp);
            if (gp.Mass() < 1e-6) return false;
            return BRepCheck_Analyzer(s).IsValid() == Standard_True;
        };

        // Apply boolean mode
        switch (m_mode) {
            case ExtrudeMode::NewBody: {
                // addOrPutBody: on redo (m_createdBodyId already set from a
                // prior execute), reuses the same id so the body's folderId /
                // colour / visibility / name are restored from the tombstone
                // that undo() left behind.
                doc.addOrPutBody(m_createdBodyId, extrudedShape, "Extrude");
                m_record.madeBody(m_createdBodyId);
                break;
            }
            case ExtrudeMode::Union: {
                if (m_targetBodyId < 0) {
                    return false;
                }
                m_record.willChange(doc, m_targetBodyId);
                BRepAlgoAPI_Fuse fuse;
                if (!timedBooleanBuild(fuse, m_record.before, booleanTools(),
                                       "fuse", progressSink())) return false;
                TopoDS_Shape fused = fuse.Shape();
                fused = materializr::unifySameDomain(fused, "Extrude fuse");
                if (!commitGuard(fused)) {
                    return false;
                }
                doc.updateBody(m_targetBodyId, fused);
                m_record.changed();
                publishBoolLineage(fuse, extrudedShape, fused);
                m_createdBodyId = -1;
                break;
            }
            case ExtrudeMode::Subtract: {
                if (m_targetBodyId < 0) {
                    return false;
                }
                m_record.willChange(doc, m_targetBodyId);
                BRepAlgoAPI_Cut cut;
                if (!timedBooleanBuild(cut, m_record.before, booleanTools(),
                                       "cut", progressSink())) return false;
                if (!commitGuard(cut.Shape())) {
                    return false;
                }
                doc.updateBody(m_targetBodyId, cut.Shape());
                m_record.changed();
                publishBoolLineage(cut, extrudedShape, doc.getBody(m_targetBodyId));
                m_createdBodyId = -1;
                break;
            }
            case ExtrudeMode::Intersect: {
                if (m_targetBodyId < 0) {
                    return false;
                }
                m_record.willChange(doc, m_targetBodyId);
                BRepAlgoAPI_Common common;
                materializr::setBooleanShapes(common, m_record.before, extrudedShape);
                common.Build();
                if (!common.IsDone()) {
                    return false;
                }
                if (!commitGuard(common.Shape())) {
                    return false;
                }
                doc.updateBody(m_targetBodyId, common.Shape());
                m_record.changed();
                publishBoolLineage(common, extrudedShape, doc.getBody(m_targetBodyId));
                m_createdBodyId = -1;
                break;
            }
        }

        // Outline of THIS successful execute, for the fp/fpf records of a save
        // (see serializeStepText). A NewBody step has nothing to
        // carry - its reload path derives the footprint from the created
        // body itself. Failures above returned early and never got here, so
        // a failed execute leaves the previous record untouched.
        if (m_mode == ExtrudeMode::NewBody || !profileStorable(profile)) {
            m_executed = ExecutedOutline{};
        } else {
            m_executed.shape = profile;
            m_executed.frame = m_profileFrame;
        }

        return true;
    } catch (...) {
        return false;
    }
}

bool ExtrudeOp::undo(Document& doc) {
    try {
        // What THIS run did, not what the panel shows now: an unapplied mode
        // or target change must not redirect the undo at another body. True
        // even with nothing to undo - a refused-or-never-run step is done.
        m_record.undo(doc);
        return true;
    } catch (...) {
        return false;
    }
}

// Storable as the saved outline (see m_executed): sketch-sourced, frame set,
// region points present, at least one face, and EVERY face planar with its
// oriented normal equal to the frame direction (1e-4 rad) and its plane
// within 1e-4 mm of the frame plane. Anything else (a curved face, a tilted
// or offset plane) cannot stand as fp/fpf, so the save writes what
// serializeParams() would and the reload recovers the old way.
bool ExtrudeOp::profileStorable(const TopoDS_Shape& profile) const {
    if (m_sketchId < 0 || !m_hasProfileFrame) return false;
    if (m_regionPts.empty()) return false;
    if (profile.IsNull()) return false;
    const gp_Pln pln(m_profileFrame);
    bool any = false;
    for (TopExp_Explorer fx(profile, TopAbs_FACE); fx.More(); fx.Next()) {
        const TopoDS_Face& f = TopoDS::Face(fx.Current());
        try {
            BRepAdaptor_Surface bs(f);
            if (bs.GetType() != GeomAbs_Plane) return false;
            const gp_Pln fp = bs.Plane();
            gp_Dir nd = fp.Axis().Direction();
            if (f.Orientation() == TopAbs_REVERSED) nd.Reverse();
            // IsEqual, not IsParallel: a load turns every stored face to agree
            // with the plane (faceToPlane), so a profile facing the other way
            // would come back sweeping in the opposite direction.
            if (!nd.IsEqual(pln.Axis().Direction(), 1e-4)) return false;
            if (pln.Distance(fp.Location()) > 1e-4) return false;
            any = true;
        } catch (...) {
            return false;
        }
    }
    return any;
}

std::string ExtrudeOp::serializeParams() const {
    return serializeStepText(false);
}

// The project-file text. fromExecuted=true (save) lets the fp/fpf records
// come from the last successful execute's outline - written WITHOUT display
// triangulation/normals, the overload used by ProjectIO's body blocks - so a
// reload skips the recovery boolean. Live-step text (fromExecuted=false)
// keeps the old recovered-footprint records byte-for-byte as before.
std::string ExtrudeOp::serializeStepText(bool fromExecuted) const {
    // Sketch-sourced profiles are re-derived from the sketch on reload. A
    // face-driven extrude has no sketch to rebuild from, so its picked
    // profile persists as an ASCII BREP blob (length-prefixed, LAST - the
    // PARAMS_LEN container is binary-safe) so the step still reloads
    // editable instead of freezing the project.
    char buf[160];
    std::snprintf(buf, sizeof(buf),
        "sketch=%d;dist=%.6f;dir=%d;mode=%d;target=%d;draft=%.6f",
        m_sketchId, m_distance, static_cast<int>(m_direction),
        static_cast<int>(m_mode), m_targetBodyId, m_draftAngle);
    std::string blob = buf;
    if (!m_regionPts.empty()) {
        blob += ";regions=";
        char pb[64];
        for (size_t i = 0; i < m_regionPts.size(); ++i) {
            std::snprintf(pb, sizeof(pb), "%s%.6f:%.6f", i ? "," : "",
                          m_regionPts[i].first, m_regionPts[i].second);
            blob += pb;
        }
    }
    if (m_scope == SketchScope::Contours) {
        blob += ";scope=1";
        if (!m_usedSigs.empty()) blob += ";sigs=" + sketchSigsToString(m_usedSigs);
    }
    if (!m_knownPts.empty()) {
        blob += ";known=";
        char pb[64];
        for (size_t i = 0; i < m_knownPts.size(); ++i) {
            std::snprintf(pb, sizeof(pb), "%s%.4f:%.4f", i ? "," : "",
                          m_knownPts[i].first, m_knownPts[i].second);
            blob += pb;
        }
    }
    // The footprint a boolean-mode reload recovers with a full cut between the
    // step's before/after bodies. It only depends on saved data, so save the
    // OUTCOME and the next load skips the cut: the profile when it worked, an
    // empty record when it didn't. The failure is the case that mattered - on
    // autumn.mzr's two holes the cut never finishes, and each load spent its
    // whole 45 s CPU budget (4 s wall on 32 cores, far longer on a laptop)
    // just to arrive at no profile again. Length-prefixed, ahead of any brep
    // blob; deserializeParams lifts it out before parsing the rest.
    //
    // On save the outline of the last SUCCESSFUL execute carries these records
    // instead (already in hand - no recovery cut needed at all); with no such
    // outline the result equals serializeParams().
    const bool useExecuted = fromExecuted && !m_executed.shape.IsNull();
    const TopoDS_Shape& outline = useExecuted ? m_executed.shape : m_recoveredProfile;
    if (m_sketchId >= 0 && (useExecuted || m_recoveryTried || !m_recoveredProfile.IsNull())) {
        std::string fp;
        if (!outline.IsNull()) {
            std::ostringstream os;
            if (useExecuted) {
                BRepTools::Write(outline, os, Standard_False, Standard_False,
                                 TopTools_FormatVersion_CURRENT);
            } else {
                BRepTools::Write(outline, os);
            }
            fp = os.str();
        }
        blob += ";fp=" + std::to_string(fp.size()) + ":" + fp;
        const gp_Ax3& frame = useExecuted ? m_executed.frame : m_recoveredFrame;
        if (useExecuted || m_hasRecoveredFrame) {
            const gp_Pnt o = frame.Location();
            const gp_Dir n = frame.Direction(), x = frame.XDirection();
            char fb[256];
            std::snprintf(fb, sizeof(fb), ";fpf=%.12g,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g,%.12g;",
                          o.X(), o.Y(), o.Z(), n.X(), n.Y(), n.Z(), x.X(), x.Y(), x.Z());
            blob += fb;
        }
    }
    if (m_sketchId < 0 && !m_profile.IsNull()) {
        std::ostringstream os;
        BRepTools::Write(m_profile, os);
        const std::string brep = os.str();
        blob += ";brep=" + std::to_string(brep.size()) + ":" + brep;
    }
    return blob;
}

std::string ExtrudeOp::serializeForSave() const {
    return serializeStepText(true);
}

// Transactional edit-state rollback (see Operation::snapshotEditState): a
// doomed replay may have overwritten the saved-outline record before failing,
// and execute() empties the body record at its start - both go back here.
void ExtrudeOp::snapshotEditState() {
    m_editSnap.executed = m_executed;
    m_editSnap.record = m_record;
    m_editSnap.createdBodyId = m_createdBodyId;
    m_editSnap.savedCreatedId = m_savedCreatedId;
    m_editSnap.mode = m_mode;
    m_editSnap.targetBodyId = m_targetBodyId;
    m_editSnap.mintedIds = m_mintedIds;
    m_editSnap.valid = true;
}

void ExtrudeOp::restoreEditState() {
    // The snapshot stays: a drag takes one and restores after every refused
    // frame, so restore copies and never consumes it (SplitBodyOp does the
    // same).
    if (!m_editSnap.valid) return;
    m_executed = m_editSnap.executed;
    m_record = m_editSnap.record;
    m_createdBodyId = m_editSnap.createdBodyId;
    m_savedCreatedId = m_editSnap.savedCreatedId;
    m_mode = m_editSnap.mode;
    m_targetBodyId = m_editSnap.targetBodyId;
    m_pendingMode = -1;
    m_mintedIds = m_editSnap.mintedIds;
}

bool ExtrudeOp::deserializeParams(const std::string& rawBlob) {
    bool any = false;
    size_t pos = 0;
    // Saved recovered footprint (see serializeParams): read it, then cut the
    // whole record out so the scalar and brep parsing below never see it.
    std::string blob = rawBlob;
    const size_t fkey = blob.find(";fp=");
    if (fkey != std::string::npos) {
        const size_t colon = blob.find(':', fkey + 4);
        size_t n = 0, payload = 0;
        if (colon != std::string::npos &&
            materializr::readLenPrefix(blob, fkey + 4, colon, n, payload)) {
            if (n > 0) {
                std::istringstream is(blob.substr(payload, n));
                BRep_Builder bb;
                TopoDS_Shape fp;
                try { BRepTools::Read(fp, is, bb); } catch (...) { fp.Nullify(); }
                if (!fp.IsNull()) m_recoveredProfile = fp;
            }
            m_recoveryTried = true;   // either way, the answer is known
            blob = blob.substr(0, fkey) + blob.substr(payload + n);
        }
    }
    // The frame that footprint was laid on (see m_recoveredFrame): ";fpf=<9 numbers>;".
    {
        const size_t k = blob.find(";fpf=");
        if (k != std::string::npos) {
            const size_t e = blob.find(';', k + 5);
            if (e != std::string::npos) {
                double v[9] = {0, 0, 0, 0, 0, 1, 1, 0, 0};
                if (std::sscanf(blob.substr(k + 5, e - k - 5).c_str(),
                                "%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf",
                                &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]) == 9) {
                    try {
                        m_recoveredFrame = gp_Ax3(gp_Pnt(v[0], v[1], v[2]), gp_Dir(v[3], v[4], v[5]),
                                                  gp_Dir(v[6], v[7], v[8]));
                        m_hasRecoveredFrame = true;
                    } catch (...) {}
                }
                blob = blob.substr(0, k) + blob.substr(e);
            }
        }
    }
    // Optional trailing BREP blob (face-driven profile): "brep=<len>:<raw>".
    size_t bkey = blob.find(";brep=");
    std::string scalars = blob;
    if (bkey != std::string::npos) {
        size_t colon = blob.find(':', bkey + 6);
        if (colon != std::string::npos) {
            // Checked length, bounded by subtraction (ParamParse.h).
            size_t n = 0, payload = 0;
            if (materializr::readLenPrefix(blob, bkey + 6, colon, n, payload)) {
                std::istringstream is(blob.substr(payload, n));
                BRep_Builder bb;
                try { BRepTools::Read(m_profile, is, bb); } catch (...) {}
            }
        }
        scalars = blob.substr(0, bkey);
    }
    while (pos < scalars.size()) {
        size_t eq = scalars.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = scalars.find(';', eq);
        if (end == std::string::npos) end = scalars.size();
        std::string key = scalars.substr(pos, eq - pos);
        std::string val = scalars.substr(eq + 1, end - eq - 1);
        double d = std::atof(val.c_str());
        int    i = std::atoi(val.c_str());
        if      (key == "sketch") { m_sketchId = i; any = true; }
        else if (key == "dist")   { m_distance = d; any = true; }
        else if (key == "dir")    { m_direction = static_cast<ExtrudeDirection>(i); any = true; }
        else if (key == "mode")   { m_mode = static_cast<ExtrudeMode>(i); any = true; }
        else if (key == "target") { m_targetBodyId = i; any = true; }
        else if (key == "draft")  { m_draftAngle = d; any = true; }
        else if (key == "scope")  { m_scope = i == 1 ? SketchScope::Contours : SketchScope::Whole; any = true; }
        else if (key == "sigs")   { m_usedSigs = sketchSigsFromString(val); any = true; }
        else if (key == "known") {
            m_knownPts.clear();
            size_t q = 0;
            while (q < val.size() && m_knownPts.size() < 4096) {
                size_t c = val.find(',', q);
                std::string tokp = val.substr(q, c == std::string::npos
                                                     ? std::string::npos : c - q);
                size_t col = tokp.find(':');
                if (col != std::string::npos)
                    m_knownPts.push_back({std::atof(tokp.c_str()),
                                          std::atof(tokp.c_str() + col + 1)});
                if (c == std::string::npos) break;
                q = c + 1;
            }
            any = true;
        }
        else if (key == "regions") {
            m_regionPts.clear();
            size_t q = 0;
            while (q < val.size()) {
                size_t c = val.find(',', q);
                std::string tokp = val.substr(q, c == std::string::npos
                                                     ? std::string::npos : c - q);
                size_t col = tokp.find(':');
                if (col != std::string::npos)
                    m_regionPts.push_back({std::atof(tokp.c_str()),
                                           std::atof(tokp.c_str() + col + 1)});
                if (c == std::string::npos) break;
                q = c + 1;
            }
            any = true;
        }
        pos = end + 1;
    }
    return any;
}

bool ExtrudeOp::rehydrateFromReload(const ReloadState& state, Document& doc) {
    // Re-derive the profile from the persistent source sketch; a face-driven
    // extrude instead reloads the picked profile from its params BREP blob
    // (a geometric snapshot - editable scalars, replayable, though it won't
    // follow an upstream edit of the source face).
    // (Profile re-derivation happens at the END of this function - the
    // old-file footprint recovery below must set m_regionPts FIRST, or the
    // rebuild grabs every region of the sketch's final state, #53.)
    if (m_sketchId < 0 && m_profile.IsNull()) return false; // pre-fix save: no blob

    // Boolean modes: the target's shape before this step (see the record
    // written at the end) - also feeds the footprint-recovery delta cut.
    TopoDS_Shape reloadBefore;

    if (m_mode == ExtrudeMode::NewBody) {
        // The body this step created is the extruded solid; adopt its id so
        // undo()/redo() and a distance edit recreate it under the same id
        // (addOrPutBody reuses it, restoring tombstoned folder/colour/name).
        if (state.created.empty() && !state.stepIsOff) return false;
        if (!state.created.empty()) m_createdBodyId = state.created.front();

        // Footprint recovery from the SAVED result body - its planar faces
        // lying ON the sketch plane are exactly the regions this extrude
        // swept. ALWAYS recover the profile (not just for pre-regions saves):
        // it is the historically-exact fallback when the stored region seeds
        // fail to re-match on replay. Without it, a seed miss drops to the
        // #53 catastrophe (sweep EVERY region of the sketch's current state),
        // which corrupts the body and breaks every downstream fillet/chamfer.
        // For old files that carry no seeds, derive them here too so the
        // replay stops grabbing every region.
        if (m_sketchId >= 0 && !m_recoveredProfile.IsNull() && !m_hasRecoveredFrame) {
            if (auto skf = doc.getSketch(m_sketchId)) {
                m_recoveredFrame = skf->getPlane().Position();   // a file from before the frame was kept
                m_hasRecoveredFrame = true;
            }
        }
        if (m_sketchId >= 0 && !state.createdAfter.empty()) {
            auto sk = doc.getSketch(m_sketchId);
            const TopoDS_Shape& made = state.createdAfter.front().second;
            if (sk && !made.IsNull()) {
                const gp_Pln pln = sk->getPlane();
                auto faces = footprintFacesOnPlane(made, pln);
                // On EVERY load, over what the file holds: that text is from
                // the load before, so it misses an edit made in between. Not for
                // a drafted body: its end face can be tapered already, and would
                // be tapered again.
                if (!faces.empty() &&
                    (m_recoveredProfile.IsNull() || std::abs(m_draftAngle) < 1e-9)) {
                    BRep_Builder rb;
                    TopoDS_Compound rc;
                    rb.MakeCompound(rc);
                    for (const auto& f : faces) rb.Add(rc, f);
                    m_recoveredProfile = unifyProfile(rc);
                    m_recoveredFrame = pln.Position();
                    m_hasRecoveredFrame = true;
                }
                if (m_regionPts.empty()) {
                    std::vector<std::pair<double,double>> pts =
                        footprintPoints(faces, pln);
                    if (!pts.empty()) {
                        m_regionPts = std::move(pts);
                        std::fprintf(stderr, "[Extrude] derived %zu region "
                                     "point(s) from the saved body's "
                                     "footprint\n", m_regionPts.size());
                    }
                }
            }
        }
    } else {
        // Boolean mode mutates the target in place; restore its pre-step shape
        // so undo() reverts and editStep can recompute from it.
        for (const auto& [id, shp] : state.modifiedBefore) {
            if (id == m_targetBodyId) { reloadBefore = shp; break; }
        }
        if (reloadBefore.IsNull()) return false;

        // Footprint recovery, boolean modes: the swept material is the
        // before/after DELTA - added for Union, removed for Subtract/Intersect.
        // Its planar faces on the sketch plane are the regions this extrude
        // used. ALWAYS recover the profile (the historically-exact fallback
        // when stored seeds fail to re-match - see the NewBody note above);
        // derive seeds only for old files that lack them. Skipped when a save
        // already recorded how this went (see serializeParams).
        if (m_sketchId >= 0 && !m_recoveryTried && !state.stepIsOff) {
            m_recoveryTried = true;
            TopoDS_Shape after;
            for (const auto& [id, shp] : state.modifiedAfter)
                if (id == m_targetBodyId) { after = shp; break; }
            auto sk = doc.getSketch(m_sketchId);
            if (sk && !after.IsNull()) {
                try {
                    // This delta cut is pure RECOVERY -- it derives a fallback
                    // footprint, it does not build the model -- but it is a
                    // full boolean between two whole body snapshots and it runs
                    // for EVERY boolean-mode extrude on EVERY load. Measured on
                    // a 4-core i7-6650U: ~6 s each, four of them, 24 s of a
                    // 24.4 s project open, single-threaded and with no way for
                    // the UI to draw breath -- the compositor spent most of the
                    // load offering to force-quit us. It is the one boolean in
                    // this file that was never given the treatment the others
                    // have, so give it the same one: parallel, time-boxed, and
                    // pumping the UI from its progress callback. A cut that
                    // cannot finish inside the budget leaves `delta` null and
                    // costs us only the fallback profile.
                    const bool isUnion = (m_mode == ExtrudeMode::Union);
                    BRepAlgoAPI_Cut deltaCut;
                    TopoDS_Shape delta;
                    if (timedBooleanBuild(deltaCut,
                                          isUnion ? after : reloadBefore,
                                          oneTool(isUnion ? reloadBefore : after),
                                          "footprint-recovery cut"))
                        delta = deltaCut.Shape();
                    const gp_Pln pln = sk->getPlane();
                    auto faces = footprintFacesOnPlane(delta, pln);
                    if (!faces.empty() && m_recoveredProfile.IsNull()) {
                        BRep_Builder rb;
                        TopoDS_Compound rc;
                        rb.MakeCompound(rc);
                        for (const auto& f : faces) rb.Add(rc, f);
                        m_recoveredProfile = unifyProfile(rc);
                    m_recoveredFrame = pln.Position();
                    m_hasRecoveredFrame = true;
                    }
                    if (m_regionPts.empty()) {
                        std::vector<std::pair<double,double>> pts =
                            footprintPoints(faces, pln);
                        if (!pts.empty()) {
                            m_regionPts = std::move(pts);
                            std::fprintf(stderr, "[Extrude] derived %zu region "
                                         "point(s) from the boolean delta "
                                         "footprint\n", m_regionPts.size());
                        }
                    }
                } catch (...) {}
            }
        }
    }
    if (m_sketchId >= 0) {
        m_sketchAgreedOnLoad = false;
        if (!rebuildProfileFromSketch(doc)) return false;
        m_sketchAgreedOnLoad = m_matchedOutline;
    }
    // A reloaded step is a run the file already holds: fill the record from
    // the bodies ReloadState carried, so undo()/captureDiff() answer for IT
    // whatever the panel does to the settings afterwards. Every refusal
    // above returned early and left the record as it was.
    if (state.stepIsOff) m_record.clear();
    else if (m_mode == ExtrudeMode::NewBody) m_record.madeBody(m_createdBodyId);
    else m_record.reloadedChange(m_targetBodyId, reloadBefore);
    return true;
}

std::string ExtrudeOp::description() const {
    std::string desc = "Extrude " + materializr::fmtLength(m_distance);
    switch (m_mode) {
        case ExtrudeMode::NewBody:   desc += " (New Body)"; break;
        case ExtrudeMode::Union:     desc += " (Union)"; break;
        case ExtrudeMode::Subtract:  desc += " (Subtract)"; break;
        case ExtrudeMode::Intersect: desc += " (Intersect)"; break;
    }
    return desc;
}

void ExtrudeOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Extrude"));
    ImGui::Separator();

    materializr::lengthField(materializr::tr("Distance"), &m_distance);

    const char* modeItems[] = { materializr::tr("New Body"), materializr::tr("Union"),
                                materializr::tr("Subtract"), materializr::tr("Intersect") };
    int modeIndex = static_cast<int>(m_mode);
    if (ImGui::Combo(materializr::tr("Mode"), &modeIndex, modeItems, 4)) {
        m_mode = static_cast<ExtrudeMode>(modeIndex);
    }

    const char* dirItems[] = { materializr::tr("Normal"), materializr::tr("Symmetric"),
                               materializr::tr("Custom") };
    int dirIndex = static_cast<int>(m_direction);
    if (ImGui::Combo(materializr::tr("Direction"), &dirIndex, dirItems, 3)) {
        m_direction = static_cast<ExtrudeDirection>(dirIndex);
    }

    materializr::inputNumber(materializr::tr("Draft Angle"), &m_draftAngle, 0.1, 1.0, "%.1f");

    if (m_mode != ExtrudeMode::NewBody) {
        materializr::inputNumberInt("Target Body ID", &m_targetBodyId);
    }
}

OperationDiff ExtrudeOp::captureDiff() const {
    // What THIS run changed - not what the settings say now (see BodyRecord.h).
    return m_record.diff();
}
