#include "ui/LengthField.h"
#include "core/Units.h"
#include "PushPullOp.h"
#include "SubShapeIndex.h"
#include "Sketch.h"
#include <cstdio>
#include <cstdlib>

#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepBndLib.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRepTools.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <gp_Pnt2d.hxx>
#include <Bnd_Box.hxx>
#include <BRep_Tool.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>

#include "UnifyTolerance.h"
#include <BRepTools_History.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS_Compound.hxx>
#include <BRep_Builder.hxx>
#include <map>
#include <set>
#include <TopTools_ListIteratorOfListOfShape.hxx>
#include <TopAbs.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>
#include <imgui.h>
#include <cmath>
#include <unordered_set>
#include "../ui/NumField.h"
#include "../i18n.h"
#include "../i18n.h"
#include "ParamParse.h"
#include "BoolArgs.h"
#include <algorithm>
#include "core/OpProgress.h"
#include <Message_ProgressRange.hxx>
#include <Message_ProgressScope.hxx>

// A point that genuinely lies on the face's MATERIAL. Returns `center` when it's
// already inside the trimmed face; otherwise samples a UV grid (rejecting points
// in holes via the face classifier) - so a holed/annular face whose parametric
// centre falls in a hole still yields a usable probe point. False if none found.
static bool faceMaterialPoint(const TopoDS_Face& face, const gp_Pnt& center,
                              gp_Pnt& out) {
    if (face.IsNull()) return false;
    Handle(Geom_Surface) s = BRep_Tool::Surface(face);
    if (s.IsNull()) return false;
    double u1, u2, v1, v2;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    BRepTopAdaptor_FClass2d cls(face, 1e-7);
    // Prefer the supplied centre if it projects onto material.
    GeomAPI_ProjectPointOnSurf proj(center, s, u1, u2, v1, v2);
    if (proj.NbPoints() > 0) {
        double pu, pv; proj.LowerDistanceParameters(pu, pv);
        if (proj.LowerDistance() < 1e-6 &&
            cls.Perform(gp_Pnt2d(pu, pv)) == TopAbs_IN) { out = center; return true; }
    }
    const int N = 9;
    for (int i = 1; i < N; ++i)
        for (int j = 1; j < N; ++j) {
            double u = u1 + (u2 - u1) * i / N;
            double v = v1 + (v2 - v1) * j / N;
            if (cls.Perform(gp_Pnt2d(u, v)) == TopAbs_IN) {
                out = s->Value(u, v);
                return true;
            }
        }
    return false;
}

gp_Vec correctedOutwardNormal(const TopoDS_Shape& solid, const TopoDS_Face& face,
                              const gp_Pnt& center, const gp_Vec& normal) {
    if (solid.IsNull() || normal.Magnitude() < 1e-10) return normal;
    try {
        // Probe distance scaled to the body so a fixed absolute ε can't
        // overshoot a thin feature (the misfire that broke a prior classifier
        // fix). Floor/ceiling keep it sane across unit scales.
        double eps = 0.05;
        Bnd_Box box;
        BRepBndLib::Add(solid, box);
        if (!box.IsVoid()) {
            double xmin, ymin, zmin, xmax, ymax, zmax;
            box.Get(xmin, ymin, zmin, xmax, ymax, zmax);
            double diag = gp_Vec(xmax - xmin, ymax - ymin, zmax - zmin).Magnitude();
            eps = std::min(0.05, std::max(1e-4, diag * 5e-4));
        }
        // Probe from a point ON the face material - NOT the parametric centre,
        // which for a holed/annular face lands in a hole and makes both ±ε
        // probes read OUTSIDE (ambiguous → a reversed face stays inverted).
        gp_Pnt probe = center;
        faceMaterialPoint(face, center, probe);
        gp_Vec u = normal.Normalized();
        BRepClass3d_SolidClassifier cPlus (solid, probe.Translated(u *  eps), 1e-7);
        BRepClass3d_SolidClassifier cMinus(solid, probe.Translated(u * -eps), 1e-7);
        // Unambiguous inverted pair: +normal lands INSIDE material, -normal
        // OUTSIDE. Only then is the trusted normal genuinely backwards.
        if (cPlus.State() == TopAbs_IN && cMinus.State() == TopAbs_OUT) {
            gp_Vec flipped = normal;
            flipped.Reverse();
            return flipped;
        }
        // Empty hole region inside a coplanar face of `solid` (#348): both
        // probes read OUT, so raw sketch normal would flip sign relative to
        // before the hole was cut (and disagree with the surrounding solid
        // face). Borrow the outward normal of the tightest coplanar host face
        // that contains this region inside one of its inner wires.
        if (cPlus.State() == TopAbs_OUT && cMinus.State() == TopAbs_OUT) {
            Bnd_Box faceBox;
            BRepBndLib::Add(face, faceBox);
            if (!faceBox.IsVoid()) {
                double fx0, fy0, fz0, fx1, fy1, fz1;
                faceBox.Get(fx0, fy0, fz0, fx1, fy1, fz1);
                const double pad = 1e-3;
                double bestArea = 1e300;
                int verdict = 0; // +1 keep normal, -1 flip normal, 2 ambiguous
                for (TopExp_Explorer fx(solid, TopAbs_FACE); fx.More(); fx.Next()) {
                    TopoDS_Face hf = TopoDS::Face(fx.Current());
                    Handle(Geom_Surface) hs = BRep_Tool::Surface(hf);
                    Handle(Geom_Plane) hpln = Handle(Geom_Plane)::DownCast(hs);
                    if (hpln.IsNull()) continue;
                    // Must have at least one inner wire (a hole).
                    int wireCount = 0;
                    for (TopExp_Explorer wx(hf, TopAbs_WIRE); wx.More(); wx.Next())
                        if (++wireCount > 1) break;
                    if (wireCount <= 1) continue;
                    const gp_Pln pln = hpln->Pln();
                    gp_Vec hDir(pln.Axis().Direction());
                    if (std::abs(hDir.Dot(u)) < 1.0 - 1e-4) continue;
                    if (pln.Distance(probe) > 1e-3) continue;
                    // Host face bbox must enclose `face`'s bbox (excludes outer
                    // rings drawn around a smaller host face, e.g. #253).
                    Bnd_Box hb;
                    BRepBndLib::Add(hf, hb);
                    if (hb.IsVoid()) continue;
                    double hx0, hy0, hz0, hx1, hy1, hz1;
                    hb.Get(hx0, hy0, hz0, hx1, hy1, hz1);
                    if (fx0 < hx0 - pad || fx1 > hx1 + pad ||
                        fy0 < hy0 - pad || fy1 > hy1 + pad ||
                        fz0 < hz0 - pad || fz1 > hz1 + pad) continue;
                    // `probe` must be outside `hf`'s material (inside a hole)
                    // and inside `hf`'s outer boundary wire.
                    TopoDS_Wire outerW = BRepTools::OuterWire(hf);
                    if (outerW.IsNull()) continue;
                    double hu1, hu2, hv1, hv2;
                    BRepTools::UVBounds(hf, hu1, hu2, hv1, hv2);
                    GeomAPI_ProjectPointOnSurf hproj(probe, hs, hu1, hu2, hv1, hv2);
                    if (hproj.NbPoints() <= 0 || hproj.LowerDistance() > 1e-3) continue;
                    double pu, pv;
                    hproj.LowerDistanceParameters(pu, pv);
                    BRepTopAdaptor_FClass2d hfCls(hf, 1e-7);
                    if (hfCls.Perform(gp_Pnt2d(pu, pv)) != TopAbs_OUT) continue;
                    BRepBuilderAPI_MakeFace mkOuter(pln, outerW, true);
                    if (!mkOuter.IsDone()) continue;
                    TopoDS_Face outerFace = mkOuter.Face();
                    double ou1, ou2, ov1, ov2;
                    BRepTools::UVBounds(outerFace, ou1, ou2, ov1, ov2);
                    BRepTopAdaptor_FClass2d outCls(outerFace, 1e-7);
                    GeomAPI_ProjectPointOnSurf oproj(probe, BRep_Tool::Surface(outerFace),
                                                     ou1, ou2, ov1, ov2);
                    if (oproj.NbPoints() <= 0) continue;
                    double opu, opv;
                    oproj.LowerDistanceParameters(opu, opv);
                    if (outCls.Perform(gp_Pnt2d(opu, opv)) != TopAbs_IN) continue;
                    // Verify face material vertices stay inside/on the outer wire.
                    bool allIn = true;
                    for (TopExp_Explorer vx(face, TopAbs_VERTEX); vx.More(); vx.Next()) {
                        gp_Pnt vp = BRep_Tool::Pnt(TopoDS::Vertex(vx.Current()));
                        GeomAPI_ProjectPointOnSurf vpProj(vp, BRep_Tool::Surface(outerFace),
                                                          ou1, ou2, ov1, ov2);
                        if (vpProj.NbPoints() <= 0) { allIn = false; break; }
                        double vu, vv;
                        vpProj.LowerDistanceParameters(vu, vv);
                        if (outCls.Perform(gp_Pnt2d(vu, vv)) == TopAbs_OUT) {
                            allIn = false;
                            break;
                        }
                    }
                    if (!allIn) continue;
                    // Probe a material point of `hf` for its true outward direction.
                    gp_Pnt hMat;
                    if (!faceMaterialPoint(hf, hproj.NearestPoint(), hMat)) continue;
                    BRepClass3d_SolidClassifier hcP(solid, hMat.Translated(u *  eps), 1e-7);
                    BRepClass3d_SolidClassifier hcM(solid, hMat.Translated(u * -eps), 1e-7);
                    int v = 0;
                    if (hcP.State() == TopAbs_OUT && hcM.State() == TopAbs_IN) v = 1;
                    else if (hcP.State() == TopAbs_IN && hcM.State() == TopAbs_OUT) v = -1;
                    if (v == 0) continue;
                    GProp_GProps hp;
                    BRepGProp::SurfaceProperties(hf, hp);
                    const double hArea = hp.Mass();
                    if (hArea < bestArea - 1e-6) {
                        bestArea = hArea;
                        verdict = v;
                    } else if (std::abs(hArea - bestArea) <= 1e-6 && verdict != v) {
                        verdict = 2;
                    }
                }
                if (verdict == -1) {
                    gp_Vec flipped = normal;
                    flipped.Reverse();
                    return flipped;
                }
            }
        }
    } catch (...) {}
    return normal; // correct pair / ambiguous / ON / throw → trust BRepGProp
}

PushPullOp::PushPullOp() = default;

void PushPullOp::setTargets(std::vector<Target> targets) {
    m_targets = std::move(targets);
    // Keep the cascade-source arrays sized in lockstep with m_targets. -1
    // entries mean "no sketch source" - face-driven push/pulls stay opaque
    // to the cascade walker.
    m_sketchSourceIds.assign(m_targets.size(), -1);
    m_sketchSourceRegions.assign(m_targets.size(), -1);
    m_sketchSourceAnchors.assign(m_targets.size(), glm::vec2(0.0f));
    m_hasAnchor.assign(m_targets.size(), 0);
}

void PushPullOp::setPrecomputed(Precomputed p) {
    m_precomputed = std::move(p);
    m_hasPrecomputed = true;
}

void PushPullOp::setDistance(double d) {
    m_distance = d;
}

void PushPullOp::setSketchSource(int targetIndex, int sketchId, int regionIndex) {
    if (targetIndex < 0 ||
        targetIndex >= static_cast<int>(m_sketchSourceIds.size())) return;
    m_sketchSourceIds[targetIndex]     = sketchId;
    m_sketchSourceRegions[targetIndex] = regionIndex;
}

void PushPullOp::setSketchSource(int targetIndex, int sketchId, int regionIndex,
                                 glm::vec2 anchor) {
    setSketchSource(targetIndex, sketchId, regionIndex);
    if (targetIndex < 0 || targetIndex >= static_cast<int>(m_hasAnchor.size())) return;
    m_sketchSourceAnchors[targetIndex] = anchor;
    m_hasAnchor[targetIndex] = 1;
}

bool PushPullOp::hasAnySketchSource() const {
    for (int id : m_sketchSourceIds) if (id >= 0) return true;
    return false;
}

int PushPullOp::getSketchIdAt(int targetIndex) const {
    if (targetIndex < 0 ||
        targetIndex >= static_cast<int>(m_sketchSourceIds.size())) return -1;
    return m_sketchSourceIds[targetIndex];
}

// Rebuild any target.profile that was originally produced by the given
// sketch. Used by the cascade walker after a constraint commit. Returns
// true if at least one profile was rebuilt - caller should then re-execute
// the op so the body shape catches up.
void PushPullOp::setSketchScope(int sketchId, SketchScope s) {
    if (sketchId < 0) return;
    if (s == SketchScope::Contours) m_contourSketches.insert(sketchId);
    else { m_contourSketches.erase(sketchId); m_usedSigs.erase(sketchId); }
}

bool PushPullOp::rebuildProfileFromSketch(Document& doc, int sketchId, bool adoptNewRegions,
                                          bool isLatest) {
    if (sketchId < 0) return false;
    auto sk = doc.getSketch(sketchId);
    if (!sk) return false;
    auto regions = sk->buildRegions();
    if (regions.empty()) return false;
    // Region count at the previous rebuild from this sketch (-1: none yet this
    // session). Unchanged means the regions were reshaped, not added/removed,
    // so an index still names the region it did.
    const auto lastIt = m_lastRegionCount.find(sketchId);
    const int lastCount = lastIt != m_lastRegionCount.end() ? lastIt->second : -1;
    const int count = static_cast<int>(regions.size());
    m_lastRegionCount[sketchId] = count;

    // Which target each region went to in THIS pass: by-point hits first, so a
    // fallback index can never steal a region another target positively owns.
    std::vector<int> owner(regions.size(), -1);
    std::vector<int> byPoint(m_targets.size(), -1);
    for (size_t i = 0; i < m_targets.size(); ++i) {
        if (i >= m_sketchSourceIds.size() || m_sketchSourceIds[i] != sketchId) continue;
        if (i >= m_hasAnchor.size() || !m_hasAnchor[i]) continue;
        byPoint[i] = sk->regionAtAnchor(regions, m_sketchSourceAnchors[i]);
        if (byPoint[i] >= 0 && owner[byPoint[i]] < 0) owner[byPoint[i]] = static_cast<int>(i);
    }

    bool any = false;
    for (size_t i = 0; i < m_targets.size(); ++i) {
        if (i >= m_sketchSourceIds.size() ||
            m_sketchSourceIds[i] != sketchId) continue;
        int idx = (i < m_sketchSourceRegions.size())
                      ? m_sketchSourceRegions[i] : -1;
        const bool anchored = i < m_hasAnchor.size() && m_hasAnchor[i];
        // The saved point finds the region whatever the numbering did since.
        bool trusted = !anchored || byPoint[i] >= 0;
        if (anchored && byPoint[i] >= 0) {
            idx = byPoint[i];
        } else if (anchored) {
            // The point lands in no region. Dragged off it (same region count)
            // the index still names it. Otherwise the region was DELETED and
            // the index now names a neighbour: following it cut that neighbour
            // a second time, left the deleted circle's hole filled in, and
            // overwrote the point - so Redo restoring the circle never got its
            // hole back. Count unknown: follow the index only into a region no
            // other target owns, and leave the point alone.
            if (lastCount >= 0 && lastCount != count) idx = -1;
            trusted = lastCount == count;
        }
        if (idx >= count) idx = -1;
        if (idx < 0 && !anchored && count > 0) idx = 0;   // pre-anchor files
        // One region, one prism: a second target landing on a region already
        // taken (two anchors collapsed onto one by the old fallback) is dropped.
        if (idx >= 0 && owner[idx] >= 0 && owner[idx] != static_cast<int>(i)) idx = -1;
        if (idx >= 0 && regions[idx].face.IsNull()) continue;
        if (idx < 0) {
            // Region gone: no prism this build. Keep the saved identity, so an
            // undo / redo that brings the region back brings the target back.
            if (!m_targets[i].profile.IsNull()) {
                m_targets[i].profile = TopoDS_Face();
                any = true;
            }
            continue;
        }
        owner[idx] = static_cast<int>(i);
        m_targets[i].profile = regions[idx].face;
        // Keep the identity current, so a file saved from here carries the
        // point even if it was loaded from one that only had the index.
        if (trusted) {
            if (i < m_sketchSourceRegions.size()) m_sketchSourceRegions[i] = idx;
            if (i < m_hasAnchor.size()) {
                m_sketchSourceAnchors[i] = regions[idx].representativePoint;
                m_hasAnchor[i] = 1;
            }
        }
        any = true;
    }

    // Contours drawn since this op was made: the push/pull is a feature of the
    // sketch, so a new closed shape in it gets the same distance and host. Only
    // regions NO target claims, and none of the points recorded at the start
    // fall in.
    const bool contoursScope = m_contourSketches.count(sketchId) != 0;
    if (adoptNewRegions && (contoursScope || isLatest)) {
        const auto kit = m_knownPts.find(sketchId);
        const auto sigIt = m_usedSigs.find(sketchId);
        int tmpl = -1;
        for (size_t i = 0; i < m_targets.size() && tmpl < 0; ++i)
            if (i < m_sketchSourceIds.size() && m_sketchSourceIds[i] == sketchId) tmpl = static_cast<int>(i);
        if (kit != m_knownPts.end() && !kit->second.empty() && tmpl >= 0 &&
            (!contoursScope || (sigIt != m_usedSigs.end() && !sigIt->second.empty()))) {
            const int host = m_targets[tmpl].sourceBodyId;
            for (int idx : sk->regionsMissingFrom(regions, kit->second)) {
                if (owner[idx] >= 0 || regions[idx].face.IsNull()) continue;
                if (contoursScope) {
                    // Only a copy of a contour this op used (same bounding
                    // elements, traced back to the originals).
                    const std::vector<int> sig = sk->faceRootSignature(regions[idx].face);
                    if (sig.empty() ||
                        std::find(sigIt->second.begin(), sigIt->second.end(), sig) ==
                            sigIt->second.end())
                        continue;
                }
                Target t;
                t.profile = regions[idx].face;
                t.sourceBodyId = host;
                m_targets.push_back(std::move(t));
                m_sketchSourceIds.push_back(sketchId);
                m_sketchSourceRegions.push_back(idx);
                m_sketchSourceAnchors.push_back(regions[idx].representativePoint);
                m_hasAnchor.push_back(1);
                if (m_faceIndices.size() + 1 == m_targets.size()) m_faceIndices.push_back(0);
                if (m_targetRefs.size() + 1 == m_targets.size()) m_targetRefs.emplace_back();
                owner[idx] = static_cast<int>(m_targets.size()) - 1;
                std::fprintf(stderr, "[PushPull] adopted a contour drawn since the push "
                             "(sketch %d, region %d)\n", sketchId, idx);
                any = true;
            }
        }
    }
    return any;
}

void PushPullOp::refreshFaceTargets(Document& doc) {
    if (m_targetRefs.size() != m_targets.size())
        m_targetRefs.resize(m_targets.size());
    m_profileOf.resize(m_targets.size());
    for (size_t i = 0; i < m_targets.size(); ++i) {
        Target& t = m_targets[i];
        if (t.sourceBodyId < 0) continue;            // free-floating
        // SKETCH-sourced target on a body: the profile is a sketch-region
        // face, which is NEVER a face of the source body - the liveness scan
        // below always fails and resolve() swaps in the closest BODY face
        // (the host face), silently replacing the drawn region with the whole
        // face ("push a hole" moved the face and ignored the sketch). Sketch
        // profiles rebuild via rebuildProfileFromSketch instead; only pure
        // face-driven targets belong to this ref machinery.
        if (i < m_sketchSourceIds.size() && m_sketchSourceIds[i] >= 0)
            continue;
        TopoDS_Shape src;
        try { src = doc.getBody(t.sourceBodyId); } catch (...) { continue; }
        if (src.IsNull()) continue;
        // Mint once while the profile is still a valid face of the source body.
        if (m_targetRefs[i].empty() && !t.profile.IsNull()) {
            materializr::topo::Context mc;
            mc.doc = &doc; mc.shape = src; mc.type = TopAbs_FACE;
            m_targetRefs[i] = materializr::topo::mint(t.profile, mc);
        }
        // Re-resolve if the stored handle is no longer live on the source body
        // (an upstream edit rebuilt it and MOVED the face).
        bool live = false;
        if (!t.profile.IsNull())
            for (TopExp_Explorer ex(src, TopAbs_FACE); ex.More(); ex.Next())
                if (ex.Current().IsSame(t.profile)) { live = true; break; }
        if (!live && !m_targetRefs[i].empty()) {
            materializr::topo::Context rc;
            rc.doc = &doc; rc.shape = src; rc.type = TopAbs_FACE;
            rc.crossRebuild = true;   // source body was rebuilt upstream
            rc.was = m_profileOf[i];
            rc.picks = {t.profile};
            TopoDS_Shape f;
            if (materializr::topo::resolve(m_targetRefs[i], rc, f) &&
                !f.IsNull() && f.ShapeType() == TopAbs_FACE) {
                t.profile = TopoDS::Face(f);
                live = true;
            }
        }
        // The name can point at the wrong thing: the end of a lathe part lies on the
        // sketch line that touches the axis, until the profile is moved away from it.
        // Without this the outline of the old face was pushed, into the new body.
        if (!live && !t.profile.IsNull()) {
            std::vector<TopoDS_Shape> face{t.profile};
            if (SubShapeIndex::rebindFaces(m_profileOf[i], src, face)) {
                t.profile = TopoDS::Face(face[0]);
                live = true;
            }
        }
        if (live) m_profileOf[i] = src;
    }
}

// A boolean result that keeps the document renderable: at least one real
// solid with non-trivial volume. A cut deeper than its body returns an empty
// (or solid-less) compound - storing that made the body untessellatable and
// it vanished on commit (the pull-through-body bug, PR #13).
static bool keepsASolid(const TopoDS_Shape& s) {
    if (s.IsNull()) return false;
    if (!TopExp_Explorer(s, TopAbs_SOLID).More()) return false;
    try {
        GProp_GProps gp;
        BRepGProp::VolumeProperties(s, gp);
        return gp.Mass() > 1e-7;
    } catch (...) { return false; }
}

// ---- Face-lineage propagation (see PushPullOp.h) -------------------------

void PushPullOp::snapshotLineage(Document& doc, int bodyId) {
    materializr::topo::FaceIdMap m;
    if (const auto* im = doc.bodyFaceIds(bodyId)) m = *im;
    m_prevFaceIds[bodyId] = std::move(m);
}

void PushPullOp::captureLedger(int bodyId, const TopoDS_Shape& before,
                               BRepBuilderAPI_MakeShape& op) {
    materializr::topo::GenerationLedger& led = m_ledgers[bodyId];
    led = materializr::topo::GenerationLedger{};
    try { led.capture(op, before, TopAbs_FACE); } catch (...) {}
}

void PushPullOp::publishLineage(Document& doc, int bodyId,
                                const TopoDS_Shape& before,
                                const TopoDS_Shape& rawResult,
                                const Handle(BRepTools_History)& unifyHist,
                                const TopoDS_Shape& result) {
    auto lit = m_ledgers.find(bodyId);
    if (lit == m_ledgers.end() || result.IsNull()) return;

    // The body's ancestry before this rebuild (snapshotLineage stored it while
    // the doc's map was still populated - updateBody has since cleared it).
    materializr::topo::FaceIdMap inMap;
    if (auto pit = m_prevFaceIds.find(bodyId); pit != m_prevFaceIds.end())
        inMap = pit->second;

    // Stage 1 - propagate ancestry through the BOOLEAN onto its PRE-unify
    // result (the ledger names those faces), then give every pre-unify face an
    // id: inherited where possible, else a STABLE minted one (reused while the
    // uncovered count is unchanged, so a downstream fillet's captured pairs
    // survive the next re-execute - see BooleanOp).
    materializr::topo::FaceIdMap mid = materializr::topo::propagate(
        {{&inMap, before}}, lit->second, rawResult);
    std::vector<TopoDS_Shape> uncovered;
    for (TopExp_Explorer ex(rawResult, TopAbs_FACE); ex.More(); ex.Next())
        if (!materializr::topo::idsFor(mid, ex.Current()))
            uncovered.push_back(ex.Current());
    auto& minted = m_mintedIds[bodyId];
    if (minted.size() != uncovered.size()) {
        minted.clear();
        for (size_t i = 0; i < uncovered.size(); ++i)
            minted.push_back(doc.mintFaceId());
    }
    for (size_t i = 0; i < uncovered.size(); ++i)
        materializr::topo::addId(mid, uncovered[i], minted[i]);

    // Stage 2 - carry that complete map through the UnifySameDomain merge onto
    // the final faces (a no-op when nothing was unified).
    materializr::topo::FaceIdMap next =
        result.IsEqual(rawResult)
            ? std::move(mid)
            : materializr::topo::carryThrough(mid, unifyHist, result);
    materializr::topo::complete(next, result,
                                [&doc]() { return doc.mintFaceId(); });

    doc.setBodyLedger(bodyId, &lit->second);
    doc.setBodyFaceIds(bodyId, std::move(next));
}

bool PushPullOp::execute(Document& doc) {
    // Direct re-execute support (e.g. cascade after a sketch constraint
    // edit): m_outputIds is KEPT, so addOrPutBody re-uses the same ids and
    // updates the existing bodies in place. Without this each re-execute would
    // allocate fresh body ids and pile up duplicate bodies at the same place.
    m_previousBodies.clear();
    m_createdBodyIds.clear();
    // Fresh undo snapshot each execute (m_mintedIds is KEPT - reusing it gives
    // the prism's new faces stable ids across re-executes). m_ledgers is NOT
    // cleared: Document::setBodyLedger holds pointers into it for bodies this
    // op touched, and clearing would free those nodes (dangling for any body a
    // later re-execute no longer touches). captureLedger overwrites per body.
    m_prevFaceIds.clear();
    if (m_targets.empty() || std::abs(m_distance) < 1e-6) return false;

    // What the source sketch(es) held when this op first ran - so a contour
    // drawn later can be told from the ones that were already there.
    for (size_t i = 0; i < m_sketchSourceIds.size(); ++i) {
        const int sid = m_sketchSourceIds[i];
        if (sid < 0 || m_knownPts.count(sid)) continue;
        if (auto sk = doc.getSketch(sid))
            m_knownPts[sid] = sk->drawnRegionSamples(sk->buildRegions());
    }
    // Contour-scoped: what bounds each contour used, so its copies can be found.
    std::set<int> sigsKnown;   // taken once, when the op was made - not re-taken as it adopts
    for (const auto& [sid, sigs] : m_usedSigs)
        if (!sigs.empty()) sigsKnown.insert(sid);
    for (size_t i = 0; i < m_sketchSourceIds.size() && i < m_targets.size(); ++i) {
        const int sid = m_sketchSourceIds[i];
        if (sid < 0 || !m_contourSketches.count(sid) || sigsKnown.count(sid) ||
            m_targets[i].profile.IsNull()) continue;
        auto sk = doc.getSketch(sid);
        if (!sk) continue;
        auto sig = sk->faceRootSignature(m_targets[i].profile);
        auto& sigs = m_usedSigs[sid];
        if (!sig.empty() && std::find(sigs.begin(), sigs.end(), sig) == sigs.end())
            sigs.push_back(std::move(sig));
    }

    // A result the preview worker computed on copies of these bodies: apply
    // it as-is (see setPrecomputed). Bodies the op may touch but the worker
    // left unchanged are simply not in the list.
    m_usedPrecomputed = false;
    if (m_hasPrecomputed) {
        m_hasPrecomputed = false;
        m_usedPrecomputed = true;
        bool any = false;
        for (const auto& [id, shape] : m_precomputed.bodies) {
            TopoDS_Shape current;
            try { current = doc.getBody(id); } catch (...) { continue; }
            m_previousBodies.emplace_back(id, current);
            // updateBody drops the body's face lineage; keep it for undo(),
            // as the boolean path does, or a landed-then-cancelled preview
            // would strip the host of its ancestry for good.
            snapshotLineage(doc, id);
            doc.updateBody(id, shape);
            any = true;
        }
        const std::vector<size_t> free = freeTargets();
        size_t k = 0;
        for (const TopoDS_Shape& shape : m_precomputed.created) {
            const bool keyed = k < free.size();
            const auto had = keyed ? m_outputIds.find(free[k]) : m_outputIds.end();
            int id = had != m_outputIds.end() ? had->second : -1;
            doc.addOrPutBody(id, shape, m_distance > 0 ? "Push" : "Pull");
            m_createdBodyIds.push_back(id);
            if (keyed) m_outputIds[free[k]] = id;
            ++k;
            any = true;
        }
        m_precomputed = Precomputed{};
        return any;
    }

    // Follow upstream edits: re-resolve any face-driven target whose profile
    // handle has gone stale on a rebuilt source body (sketch targets rebuild
    // separately via rebuildProfilesFromSketch).
    refreshFaceTargets(doc);

    bool anyChange = false;

    // The commit runs between frames behind a progress window (see
    // PushPullController::wantsDeferredCommit). Handing the kernel a range
    // keeps that window painting and makes Cancel land inside the boolean:
    // on the 300-hole plate a cut polls UserBreak 172940 times and aborts
    // within about 10 ms of the click, leaving IsDone() false. Null when no
    // reporter is set, which is every headless and preview-worker call.
    Handle(materializr::OpProgressBridge) progress;
    if (m_progress)
        progress = new materializr::OpProgressBridge(
            [this](float f, const char* l) { return reportProgress(f, l); },
            materializr::tr("Push / Pull"));
    // One step per target. A target opens its own three-step scope, which is
    // what the longest path actually spends: the cut, the fill that replaces
    // it when the cut only grazed, and then the through-model cut across every
    // other visible body. Under-declaring is not cosmetic - an over-consumed
    // Next() returns an INACTIVE range, and a scope built from one has no
    // indicator, so UserBreak beneath it is dead and that last cut (often the
    // heaviest step of the commit) would run with no progress and no Cancel.
    Message_ProgressScope targets(
        progress.IsNull() ? Message_ProgressRange() : progress->Start(),
        nullptr, static_cast<int>(m_targets.size()) + 1);
    // Asked of the bridge itself rather than tracked in a flag: an aborted
    // boolean leaves the loop through `continue`, which would step over any
    // check written at the end of the loop body.
    auto cancelled = [&] { return !progress.IsNull() && progress->cancelled(); };

    std::unordered_set<int> savedBodies;

    // Subtract `prism` from every VISIBLE body it intersects, except `excludeId`
    // (the source body, already handled by the normal path). Each body cut
    // separately; hidden bodies skipped; invalid or no-overlap results skipped.
    // Returns how many bodies were actually cut. This is what makes a push/pull
    // cut go THROUGH everything in its path, not just the sketch's source body.
    auto cutVisibleBodies = [&](const TopoDS_Shape& prism, int excludeId,
                                Message_ProgressRange range) -> int {
        int n = 0;
        // One step per candidate body, so the bar advances across a cut that
        // runs through the whole model rather than sitting at one value.
        Message_ProgressScope bodies(range, nullptr,
                                     static_cast<int>(doc.getAllBodyIds().size()));
        Bnd_Box prismBox; BRepBndLib::Add(prism, prismBox);
        // The tool prism's own volume sets the scale for "a real cut". A prism
        // that only GRAZES a body - or lands coincident with a hole the same
        // sketch already cut - removes a numerically-negligible sliver (a
        // BRepAlgoAPI_Cut of coincident faces yields ~1e-3 mm³ of noise). Such
        // a result is valid but tessellates as garbage, and committing it is
        // never what the user meant. Require the removed volume to be a real
        // fraction (0.1%) of the tool volume before a cut counts, so a graze
        // no-ops instead of imploding the body.
        double prismVol = 0.0;
        try { GProp_GProps gp; BRepGProp::VolumeProperties(prism, gp);
              prismVol = gp.Mass(); } catch (...) {}
        const double minRemoved = std::max(1e-6, prismVol * 1e-3);
        for (int bid : doc.getAllBodyIds()) {
            // Taken per candidate, before the cheap rejects below, so the bar
            // tracks the sweep rather than only the bodies actually cut.
            Message_ProgressRange bodyRange = bodies.Next();
            if (bid == excludeId) continue;
            if (!doc.isBodyVisible(bid)) continue;          // respect hidden
            if (doc.isBodyMesh(bid)) continue;              // reference-only, never a cut target
            TopoDS_Shape body;
            try { body = doc.getBody(bid); } catch (...) { continue; }
            if (body.IsNull()) continue;
            Bnd_Box bbox; BRepBndLib::Add(body, bbox);
            if (prismBox.IsOut(bbox)) continue;             // cheap disjoint reject
            try {
                BRepAlgoAPI_Cut cut;
                materializr::setBooleanShapes(cut, body, prism);
                cut.Build(bodyRange);
                if (!cut.IsDone()) continue;
                TopoDS_Shape result = cut.Shape();
                if (result.IsNull() || !BRepCheck_Analyzer(result).IsValid()) continue;
                if (!keepsASolid(result)) {
                    std::fprintf(stderr, "Push/Pull declined for body %d: the "
                                 "cut would remove the entire body\n", bid);
                    continue;
                }
                GProp_GProps gb; BRepGProp::VolumeProperties(body, gb);
                GProp_GProps gr; BRepGProp::VolumeProperties(result, gr);
                if (gb.Mass() - gr.Mass() < minRemoved) continue; // graze / coincident no-op
                // Face lineage: capture the cut's face derivation while the op
                // is alive; propagate on the PRE-unify result then carry the
                // map through the merge (below).
                captureLedger(bid, body, cut);
                TopoDS_Shape rawResult = result;
                Handle(BRepTools_History) unifyHist;
                result = materializr::unifySameDomain(result, "Push/Pull cut",
                                                      /*concatBSplines=*/true,
                                                      &unifyHist);
                if (!savedBodies.count(bid)) {
                    m_previousBodies.emplace_back(bid, body);
                    savedBodies.insert(bid);
                }
                snapshotLineage(doc, bid);
                doc.updateBody(bid, result);
                publishLineage(doc, bid, body, rawResult, unifyHist, result);
                ++n;
            } catch (...) { continue; }
        }
        return n;
    };

    // Cut or fuse ONE prism into its host body: the boolean, the graze-to-fill
    // fallback, UnifySameDomain and the lineage publish. Used per target, and
    // as the fallback when the batched cut below is unusable. Returns true when
    // the prism was left out only because it does not join the body as it is now:
    // once another prism has landed it may, so the caller can offer it again.
    auto applyAttached = [&](int sourceBodyId, const TopoDS_Shape& prism,
                             Message_ProgressScope& tgtScope) -> bool {
        // Save original (once per body)
        if (!savedBodies.count(sourceBodyId)) {
            try {
                m_previousBodies.emplace_back(sourceBodyId,
                                              doc.getBody(sourceBodyId));
                savedBodies.insert(sourceBodyId);
            } catch (...) { return false; }
        }

        TopoDS_Shape current = doc.getBody(sourceBodyId);
        TopoDS_Shape result;
        try {
            if (m_distance > 0) {
                BRepAlgoAPI_Fuse fuse;
                materializr::setBooleanShapes(fuse, current, prism);
                fuse.Build(tgtScope.Next());
                if (!fuse.IsDone()) return false;
                result = fuse.Shape();
                captureLedger(sourceBodyId, current, fuse);
            } else {
                BRepAlgoAPI_Cut cut;
                materializr::setBooleanShapes(cut, current, prism);
                cut.Build(tgtScope.Next());
                if (!cut.IsDone()) return false;
                result = cut.Shape();
                captureLedger(sourceBodyId, current, cut);
                // CUT vs ADD: when the inward sweep passes through space
                // the body doesn't own (an existing hole), the cut removes
                // ~nothing - the gesture is a FILL, not a cut. The margin
                // is relative to the tool volume: coincident-face booleans
                // leave ~1e-3 mm³ slivers, and the plug/hole pair can
                // mismatch by that much noise, so an absolute epsilon
                // can't tell "grazed" from "cut". Fuse instead - but only
                // accept a result that welds into ONE solid; a prism that
                // merely missed the body entirely must stay a no-op, not
                // graft a disjoint lump onto it.
                double removed = 0.0, toolVol = 0.0;
                try {
                    GProp_GProps gc, gr, gt;
                    BRepGProp::VolumeProperties(current, gc);
                    BRepGProp::VolumeProperties(result, gr);
                    BRepGProp::VolumeProperties(prism, gt);
                    removed = gc.Mass() - gr.Mass();
                    toolVol = gt.Mass();
                } catch (...) {}
                if (removed < std::max(1e-6, toolVol * 1e-3)) {
                    BRepAlgoAPI_Fuse fill;
                    materializr::setBooleanShapes(fill, current, prism);
                    fill.Build(tgtScope.Next());
                    if (!fill.IsDone()) return false;
                    TopoDS_Shape fused = fill.Shape();
                    int nSolids = 0;
                    for (TopExp_Explorer sx(fused, TopAbs_SOLID);
                         sx.More(); sx.Next()) ++nSolids;
                    if (nSolids != 1) return true;
                    if (!BRepCheck_Analyzer(fused).IsValid()) return false;
                    result = fused;
                    captureLedger(sourceBodyId, current, fill);
                }
            }
            if (m_distance < 0 && !keepsASolid(result)) {
                std::fprintf(stderr, "Push/Pull declined for body %d: the "
                             "cut would remove the entire body\n",
                             sourceBodyId);
                return false;
            }
            TopoDS_Shape rawResult = result;
            Handle(BRepTools_History) unifyHist;
            result = materializr::unifySameDomain(result, "Push/Pull",
                                                  /*concatBSplines=*/true,
                                                  &unifyHist);
            snapshotLineage(doc, sourceBodyId);
            doc.updateBody(sourceBodyId, result);
            publishLineage(doc, sourceBodyId, current, rawResult,
                           unifyHist, result);
            anyChange = true;
        } catch (...) { return false; }
        return false;
    };

    // A cut with several attached targets is ONE boolean per body with every
    // prism as a tool, not one boolean + unify per prism. Cutting 150 grille
    // slots one at a time took ~7 minutes and left an invalid, multi-solid
    // body (each cut re-booleans the ever-more-complex result, and the
    // graze-to-fill fallback fuses plugs back in); a single cut is ~1.5 s.
    int attachedTargets = 0;
    for (const auto& t : m_targets)
        if (t.sourceBodyId >= 0 && !t.profile.IsNull()) ++attachedTargets;
    const bool batchCut = m_distance < 0.0 && attachedTargets > 1;
    std::map<int, std::vector<TopoDS_Shape>> pendingCuts; // host body -> prisms

    // One sketch, one direction (#253). Each target's direction is worked out
    // on its own below, against the host body AS IT IS by then - after the
    // earlier targets have changed it - and a region over the host is turned
    // to point out of it. A whole XY sketch, an inner square under a block and
    // a ring round it: the square was turned down, out of the block, and once
    // it had landed the ring read the grown body as ambiguous and kept the
    // sketch normal, up. One push sent the contours two ways. The arrow shows
    // the first target's direction, so every later target from the same sketch
    // takes that one (flipped to it when parallel and opposite).
    std::map<int, gp_Vec> sketchDirection; // sketch id -> direction of its first target

    for (size_t ti = 0; ti < m_targets.size(); ++ti) {
        const Target& tgt = m_targets[ti];
        if (cancelled()) break;
        // Consume the step even when skipping, or the bar sits at 0 through
        // the next (possibly heavy) target and then jumps.
        if (tgt.profile.IsNull()) { targets.Next(); continue; }
        Message_ProgressScope tgtScope(targets.Next(), nullptr, 3);

        // Compute push/pull direction. For a flat face this is the face's
        // outward normal at its UV midpoint. For a CURVED face (chamfer cone,
        // fillet torus, cylinder side, etc.) that UV-midpoint normal is the
        // surface tangent perpendicular at one specific point - sloped and
        // dependent on where you happened to click. The user expects a stable
        // axis-aligned direction instead, so we use the surface's natural
        // rotation axis for chamfers/fillets/cylinders/revolves. Sign-correct
        // so positive distance still pushes outward.
        // (Must mirror the logic in Application::beginPushPull so the live
        // arrow and the executed extrusion agree on direction.)
        gp_Vec faceNormal(0, 0, 1);
        try {
            BRepGProp_Face prop(tgt.profile);
            double u1, u2, v1, v2;
            prop.Bounds(u1, u2, v1, v2);
            gp_Pnt center;
            gp_Vec n;
            prop.Normal((u1 + u2) * 0.5, (v1 + v2) * 0.5, center, n);
            if (n.Magnitude() > 1e-10) {
                faceNormal = n.Normalized();
                // NO outward correction: BRepGProp_Face::Normal() already
                // applies the face's topological orientation, so this IS
                // the outward normal - verified against the solid
                // classifier on every face of a pocketed box (REVERSED
                // cavity walls included). Two generations of "fixes" here
                // each broke a case by distrusting it: a classifier probe
                // (misfired on thin bodies), then a bbox-centre heuristic
                // (flipped cavity walls of hollow bodies), then an
                // orientation-flag flip (double-applied what BRepGProp had
                // already done, inverting pocket faces).
                Handle(Geom_Surface) surf = BRep_Tool::Surface(tgt.profile);
                gp_Dir axis; bool hasAxis = false;
                if (auto cone = Handle(Geom_ConicalSurface)::DownCast(surf);
                        !cone.IsNull()) { axis = cone->Axis().Direction(); hasAxis = true; }
                else if (auto tor = Handle(Geom_ToroidalSurface)::DownCast(surf);
                        !tor.IsNull()) { axis = tor->Axis().Direction(); hasAxis = true; }
                else if (auto cyl = Handle(Geom_CylindricalSurface)::DownCast(surf);
                        !cyl.IsNull()) { axis = cyl->Axis().Direction(); hasAxis = true; }
                else if (auto rev = Handle(Geom_SurfaceOfRevolution)::DownCast(surf);
                        !rev.IsNull()) { axis = rev->Axis().Direction(); hasAxis = true; }
                if (hasAxis) {
                    gp_Vec axisVec(axis);
                    if (axisVec.Dot(faceNormal) < 0) axisVec.Reverse();
                    faceNormal = axisVec.Normalized();
                } else if (tgt.sourceBodyId >= 0) {
                    // Planar face: correct a genuinely-inverted orientation
                    // (bug #5 - BRepGProp_Face::Normal pointed INTO the solid)
                    // via the unambiguous antipodal classifier test. Pockets,
                    // cavity walls and thin bodies don't produce that reading,
                    // so they're left exactly as the war story requires.
                    faceNormal = correctedOutwardNormal(
                        doc.getBody(tgt.sourceBodyId), tgt.profile, center, faceNormal);
                }
            }
        } catch (...) {
            // The normal could not be read. The old (0,0,1) default is IN the
            // plane of any sketch standing on an XZ / YZ plane, so the prism came
            // out flat in the sketch's own plane (1.8.0.b2_4). A planar profile
            // knows its own normal.
            try {
                BRepAdaptor_Surface bs(tgt.profile);
                if (bs.GetType() == GeomAbs_Plane) {
                    gp_Dir pn = bs.Plane().Axis().Direction();
                    if (tgt.profile.Orientation() == TopAbs_REVERSED) pn.Reverse();
                    faceNormal = gp_Vec(pn);
                }
            } catch (...) {}
        }

        const int srcSketch = ti < m_sketchSourceIds.size() ? m_sketchSourceIds[ti] : -1;
        if (srcSketch >= 0) {
            auto it = sketchDirection.find(srcSketch);
            if (it == sketchDirection.end()) {
                sketchDirection.emplace(srcSketch, faceNormal);
            } else if (faceNormal.Magnitude() > 1e-10 && it->second.Magnitude() > 1e-10) {
                const double c = faceNormal.Normalized().Dot(it->second.Normalized());
                if (c < -0.9999) faceNormal.Reverse();
            }
        }

        // Sign of distance determines prism direction & boolean mode
        double dir = m_distance >= 0.0 ? 1.0 : -1.0;
        gp_Vec prismVec = faceNormal * (std::abs(m_distance) * dir);

        TopoDS_Shape prism;
        try {
            // Deep-copy the profile so this prism gets its OWN TShapes.
            // MakePrism INSTANCES the profile face as the prism's caps, so
            // two pulls from the same cached region face produced bodies
            // SHARING face TShapes (with each other AND the sketch region)
            // - which scrambled every TShape-keyed subsystem (selection
            // highlight, face context, hover): clicks selected correctly
            // but looked dead.
            TopoDS_Shape ownProfile = BRepBuilderAPI_Copy(tgt.profile).Shape();
            if (m_symmetric) {
                // One prism spanning BOTH sides: start the sweep a full
                // |distance| behind the plane and sweep 2x forward.
                gp_Trsf back;
                back.SetTranslation(prismVec * -1.0);
                ownProfile =
                    BRepBuilderAPI_Transform(ownProfile, back).Shape();
                prismVec *= 2.0;
            }
            BRepPrimAPI_MakePrism mk(ownProfile, prismVec);
            mk.Build();
            if (!mk.IsDone()) continue;
            // Deep-copy the RESULT too: MakePrism instances the profile
            // TShape as BOTH caps, so even with a copied profile the
            // front and back cap of one prism share a face object - and
            // the TShape-keyed selection highlight then draws the back
            // cap's highlight on the front instance (invisible from
            // behind: "selection doesn't register"). Copying the prism
            // makes every face unique.
            prism = BRepBuilderAPI_Copy(mk.Shape()).Shape();
        } catch (...) { continue; }

        if (tgt.sourceBodyId >= 0) {
            if (batchCut) {
                // Collected here, cut together after the loop (which also
                // does the through-model cut for the whole set).
                pendingCuts[tgt.sourceBodyId].push_back(prism);
                continue;
            }
            applyAttached(tgt.sourceBodyId, prism, tgtScope);
        } else {
            // Free-floating prism. Cut-intersecting subtracts it from every
            // visible body it overlaps; if it hits nothing it falls back to a
            // new body (the "free-space sketch that runs into a body cuts it"
            // feature).
            //
            // BUT a REPLAY must reproduce what was saved. If this op previously
            // created a body for this output (a reuse id is queued - set on redo,
            // or on reload from the saved diff's created-id), it was a NEW-BODY
            // extrude, not a cut. It must recreate that body even though its
            // prism now overlaps an upstream body it didn't overlap at author
            // time. Without this guard a reloaded additive extrude (e.g. a lid
            // built from a duplicated sketch) silently cuts the overlapping box
            // instead of creating its body - and the downstream boolean that
            // consumes the missing body then hard-fails, stranding the whole
            // replay (the "editing the box deletes its floor" bug).
            const auto had = m_outputIds.find(ti);
            const bool willReuse = had != m_outputIds.end();
            bool cutAny = m_cutIntersecting && !willReuse &&
                          (cutVisibleBodies(prism, -1, tgtScope.Next()) > 0);
            if (cutAny) anyChange = true;
            if (!cutAny) {
                // Free-floating: create a new body. On redo, m_outputIds holds
                // the id from the previous execute so addOrPutBody picks the
                // same one back up (Document's tombstone restore then brings the
                // folder/colour/visibility/name back).
                int id = willReuse ? had->second : -1;
                doc.addOrPutBody(id, prism, m_distance > 0 ? "Push" : "Pull");
                m_createdBodyIds.push_back(id);
                m_outputIds[ti] = id;
                anyChange = true;
            }
        }

        // Attached CUT that runs through the model: after the source body was
        // cut above, also remove the prism from every OTHER visible body in its
        // path (hidden bodies skipped). Only for cut direction - an extrude
        // (add) still only affects its source body.
        if (m_cutIntersecting && tgt.sourceBodyId >= 0 && m_distance < 0.0)
            if (cutVisibleBodies(prism, tgt.sourceBodyId, tgtScope.Next()) > 0)
                anyChange = true;
    }

    // The batched cuts collected in the loop: one boolean per host body.
    for (auto& [bid, prisms] : pendingCuts) {
        if (cancelled()) break;
        Message_ProgressScope batchScope(targets.Next(), nullptr, 3);
        TopoDS_Shape current;
        try { current = doc.getBody(bid); } catch (...) { continue; }
        if (current.IsNull()) continue;

        bool applied = false;
        try {
            TopTools_ListOfShape args, tools;
            args.Append(current);
            for (const auto& pr : prisms) tools.Append(pr);
            BRepAlgoAPI_Cut cut;
            cut.SetArguments(args);
            cut.SetTools(tools);
            materializr::keepOperands(cut);
            cut.SetRunParallel(true);
             cut.Build(batchScope.Next()); 
            if (cut.IsDone()) {
                TopoDS_Shape result = cut.Shape();
                double removed = 0.0, toolVol = 0.0;
                if (!result.IsNull() && keepsASolid(result) &&
                    BRepCheck_Analyzer(result).IsValid()) {
                    GProp_GProps gc, gr;
                    BRepGProp::VolumeProperties(current, gc);
                    BRepGProp::VolumeProperties(result, gr);
                    removed = gc.Mass() - gr.Mass();
                    for (const auto& pr : prisms) {
                        GProp_GProps gt;
                        BRepGProp::VolumeProperties(pr, gt);
                        toolVol += gt.Mass();
                    }
                    // Same graze test as the single-target path: a cut that
                    // removed next to nothing is not a cut (every prism sat in
                    // an existing hole) - let the per-target path decide.
                    if (removed >= std::max(1e-6, toolVol * 1e-3)) {
                        if (!savedBodies.count(bid)) {
                            m_previousBodies.emplace_back(bid, current);
                            savedBodies.insert(bid);
                        }
                        captureLedger(bid, current, cut);
                        TopoDS_Shape rawResult = result;
                        Handle(BRepTools_History) unifyHist;
                        result = materializr::unifySameDomain(
                            result, "Push/Pull", /*concatBSplines=*/true, &unifyHist);
                        snapshotLineage(doc, bid);
                        doc.updateBody(bid, result);
                        publishLineage(doc, bid, current, rawResult, unifyHist, result);
                        anyChange = true;
                        applied = true;
                    }
                }
            }
        } catch (...) {}

        if (applied) {
            // Through-model cut across every other visible body, once for the set.
            if (m_cutIntersecting) {
                TopoDS_Compound all;
                BRep_Builder bb;
                bb.MakeCompound(all);
                for (const auto& pr : prisms) bb.Add(all, pr);
                if (cutVisibleBodies(all, bid, batchScope.Next()) > 0)
                    anyChange = true;
            }
            continue;
        }

        // The batch was refused or invalid: do it the slow way, one target at a time.
        // A prism that does not join the body yet goes round again after the others:
        // a ring under a block's outline only meets the block along an edge until the
        // middle has been filled in, and used to be dropped when it was picked first
        // (#253). Stops when a whole round adds nothing.
        std::vector<TopoDS_Shape> left = prisms;
        for (bool firstRound = true; !left.empty() && !cancelled(); firstRound = false) {
            std::vector<TopoDS_Shape> again;
            for (const auto& pr : left) {
                if (cancelled()) break;
                Message_ProgressScope one(Message_ProgressRange(), nullptr, 3);
                if (applyAttached(bid, pr, one)) again.push_back(pr);
                if (firstRound && m_cutIntersecting &&
                    cutVisibleBodies(pr, bid, Message_ProgressRange()) > 0)
                    anyChange = true;
            }
            if (again.size() == left.size()) break;
            left = std::move(again);
        }
    }

    // A cancel must leave nothing behind. History::pushOperation does not
    // restore the document when execute() returns false - it only declines to
    // record the step - so a multi-target gesture cancelled after its first
    // target landed would otherwise mutate the body with no history entry to
    // undo. Roll the applied targets back here, which is the clean no-op the
    // controller's Cancel promises.
    if (cancelled()) {
        // Roll back ONLY the bodies this run actually changed. A target whose
        // boolean was aborted was snapshotted (the shape is saved before the
        // boolean) but never updated, and pushing it through undo() would send
        // its unchanged shape back through Document::updateBody, which erases
        // the face-id map and the generation ledger by design. That would
        // strip the lineage off a body the operation never touched, with no
        // history entry behind the change. The bodies that DID change kept
        // their pre-op lineage in m_prevFaceIds, snapshotted just before their
        // update, so undo() can restore those properly.
        m_previousBodies.erase(
            std::remove_if(m_previousBodies.begin(), m_previousBodies.end(),
                           [&doc](const std::pair<int, TopoDS_Shape>& prev) {
                               try {
                                   return doc.getBody(prev.first)
                                       .IsSame(prev.second);
                               } catch (...) {
                                   return true;   // gone; nothing to restore
                               }
                           }),
            m_previousBodies.end());
        if (!undo(doc))
            std::fprintf(stderr, "Push/Pull: rolling back the cancelled "
                                 "operation failed; bodies may be left as the "
                                 "partial result\n");
        return false;
    }

    // Refused/no-op targets leave saved snapshots behind; only a real
    // mutation makes the op a success - History::pushOperation rejects the
    // rest instead of committing a step that did nothing.
    return anyChange;
}

bool PushPullOp::undo(Document& doc) {
    try {
        // Remove created bodies first
        for (int id : m_createdBodyIds) {
            doc.removeBody(id);
        }
        // m_outputIds stays, so the next execute (redo) reinserts each
        // free-floating result under the same id with its tombstoned metadata.
        m_createdBodyIds.clear();
        // Restore mutated bodies - and their pre-op face lineage, so a partial
        // replay that rolls back to here still has ancestry for the ops it
        // re-runs (updateBody clears the map; the minters never re-run).
        for (const auto& [id, shape] : m_previousBodies) {
            doc.updateBody(id, shape);
            if (auto it = m_prevFaceIds.find(id);
                it != m_prevFaceIds.end() && !it->second.empty())
                doc.setBodyFaceIds(id, it->second);
        }
        m_previousBodies.clear();
        return true;
    } catch (...) {
        return false;
    }
}

std::vector<size_t> PushPullOp::freeTargets() const {
    std::vector<size_t> out;
    for (size_t i = 0; i < m_targets.size(); ++i)
        if (m_targets[i].sourceBodyId < 0 && !m_targets[i].profile.IsNull()) out.push_back(i);
    return out;
}

void PushPullOp::snapshotEditState() {
    m_editSnap.targets        = m_targets;
    m_editSnap.previousBodies = m_previousBodies;
    m_editSnap.createdBodyIds = m_createdBodyIds;
    m_editSnap.outputIds      = m_outputIds;
    m_editSnap.prevFaceIds    = m_prevFaceIds;
    m_editSnap.mintedIds      = m_mintedIds;
    m_editSnap.targetRefs     = m_targetRefs;
    m_editSnap.knownPts       = m_knownPts;
    m_editSnap.usedSigs       = m_usedSigs;
    m_editSnap.valid          = true;
}

void PushPullOp::restoreEditState() {
    if (!m_editSnap.valid) return;
    m_targets        = m_editSnap.targets;
    m_previousBodies = m_editSnap.previousBodies;
    m_createdBodyIds = m_editSnap.createdBodyIds;
    m_outputIds      = m_editSnap.outputIds;
    m_prevFaceIds    = m_editSnap.prevFaceIds;
    m_mintedIds      = m_editSnap.mintedIds;
    m_targetRefs     = m_editSnap.targetRefs;
    m_knownPts       = m_editSnap.knownPts;
    m_usedSigs       = m_editSnap.usedSigs;
}

std::string PushPullOp::description() const {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "Push/Pull %s (%zu region%s)", materializr::fmtLength(m_distance).c_str(), m_targets.size(), m_targets.size() == 1 ? "" : "s");
    return buf;
}

void PushPullOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Push/Pull"));
    ImGui::Separator();
    materializr::lengthField(materializr::tr("Distance"), &m_distance);
    ImGui::Text(materializr::tr("Regions: %zu"), m_targets.size());
}

OperationDiff PushPullOp::captureDiff() const {
    OperationDiff d;
    for (const auto& [id, shape] : m_previousBodies)
        if (id >= 0 && !shape.IsNull()) d.modifiedBefore.push_back({id, shape});
    for (int id : m_createdBodyIds)
        if (id >= 0) d.created.push_back(id);
    return d;
}

std::string PushPullOp::serializeParams() const {
    // Profiles are NOT stored - each sketch-sourced target re-derives its face
    // from (sketch id, region index) on reload. Targets without a sketch
    // source (a push/pull on a bare body face) still serialise their scalars,
    // but rehydrateFromReload declines them - the face reference needs
    // persistent topological naming to survive a reload.
    std::string blob;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "dist=%.6f;sym=%d;cut=%d;count=%d",
                  m_distance, m_symmetric ? 1 : 0, m_cutIntersecting ? 1 : 0,
                  static_cast<int>(m_targets.size()));
    blob += buf;
    for (size_t i = 0; i < m_targets.size(); ++i) {
        int sk = (i < m_sketchSourceIds.size())     ? m_sketchSourceIds[i]     : -1;
        int rg = (i < m_sketchSourceRegions.size()) ? m_sketchSourceRegions[i] : -1;
        std::snprintf(buf, sizeof(buf), ";s%zu=%d;r%zu=%d;b%zu=%d",
                      i, sk, i, rg, i, m_targets[i].sourceBodyId);
        blob += buf;
        if (sk >= 0 && i < m_hasAnchor.size() && m_hasAnchor[i]) {
            std::snprintf(buf, sizeof(buf), ";a%zu=%.6f:%.6f", i,
                          m_sketchSourceAnchors[i].x, m_sketchSourceAnchors[i].y);
            blob += buf;
        }
        // The body this target made. Only one that exists: an old id may be given out again.
        if (const auto it = m_outputIds.find(i);
            it != m_outputIds.end() &&
            std::find(m_createdBodyIds.begin(), m_createdBodyIds.end(), it->second) !=
                m_createdBodyIds.end())
            blob += ";o" + std::to_string(i) + "=" + std::to_string(it->second);
        // Face-driven target (no sketch source): persist the profile face as
        // an ordinal index into the source body's PRE-OP shape (the face was
        // picked off the body before this op mutated it).
        if (sk < 0 && m_targets[i].sourceBodyId >= 0 &&
            !m_targets[i].profile.IsNull()) {
            int fIdx = 0;
            for (const auto& [id, shape] : m_previousBodies) {
                if (id != m_targets[i].sourceBodyId) continue;
                fIdx = SubShapeIndex::indexOf(shape, m_targets[i].profile, TopAbs_FACE);
                break;
            }
            // A step that is off has given its bodies back.
            if (fIdx <= 0 && i < m_profileOf.size())
                fIdx = SubShapeIndex::indexOf(m_profileOf[i], m_targets[i].profile, TopAbs_FACE);
            if (fIdx > 0) {
                std::snprintf(buf, sizeof(buf), ";f%zu=%d", i, fIdx);
                blob += buf;
            }
        }
        // Topological name of the profile face (additive, robust to a moving
        // edit). The ref blob is delimiter-free (no ';' or '='), so it round-
        // trips through the per-target key parser.
        if (i < m_targetRefs.size() && !m_targetRefs[i].empty()) {
            blob += ";tr" + std::to_string(i) + "=" + m_targetRefs[i].serialize();
        }
    }
    for (int sid : m_contourSketches) {
        blob += ";cn" + std::to_string(sid) + "=1";
        const auto it = m_usedSigs.find(sid);
        if (it != m_usedSigs.end() && !it->second.empty())
            blob += ";ug" + std::to_string(sid) + "=" + sketchSigsToString(it->second);
    }
    // Points inside every drawn region when the op first ran, per sketch.
    for (const auto& [sid, pts] : m_knownPts) {
        if (pts.empty()) continue;
        blob += ";kp" + std::to_string(sid) + "=";
        for (size_t i = 0; i < pts.size(); ++i) {
            std::snprintf(buf, sizeof(buf), "%s%.4f:%.4f", i ? "," : "", pts[i].x, pts[i].y);
            blob += buf;
        }
    }
    return blob;
}

bool PushPullOp::deserializeParams(const std::string& blob) {
    bool any = false;
    int count = 0;
    // First pass: scalars + target count, so the vectors can be sized before
    // the per-target keys land.
    size_t pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        std::string key = blob.substr(pos, eq - pos);
        std::string val = blob.substr(eq + 1, end - eq - 1);
        if      (key == "dist")  { m_distance = std::atof(val.c_str()); any = true; }
        else if (key == "sym")   { m_symmetric = std::atoi(val.c_str()) != 0; any = true; }
        else if (key == "cut")   { m_cutIntersecting = std::atoi(val.c_str()) != 0; any = true; }
        else if (key == "count") { count = std::atoi(val.c_str()); any = true; }
        pos = end + 1;
    }
    // `count` is supplied by the file and is the SIZE of the five allocations
    // below - the indexed writes further down are bounds-checked against it, but
    // that happens far too late: "count=2000000000" allocates first. Bound it here.
    if (count <= 0) return any;
    if (count > materializr::kMaxProfiles) return false;
    // A step in use (a refused edit puts its old values back this way) keeps
    // WHAT it pushes: the profile faces are not in the text, and nothing
    // rebuilds them after this call. The text can also be older than the last
    // sketch edit.
    if (!m_targets.empty()) return any;
    m_targets.assign(count, Target{});          // profiles rebuilt on rehydrate
    m_sketchSourceIds.assign(count, -1);
    m_sketchSourceRegions.assign(count, -1);
    m_sketchSourceAnchors.assign(count, glm::vec2(0.0f));
    m_hasAnchor.assign(count, 0);
    m_faceIndices.assign(count, 0);
    m_targetRefs.assign(count, materializr::topo::Ref{});
    pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        std::string key = blob.substr(pos, eq - pos);
        std::string val = blob.substr(eq + 1, end - eq - 1);
        if (key.size() >= 3 && key[0] == 'c' && key[1] == 'n') {
            m_contourSketches.insert(std::atoi(key.c_str() + 2));
            any = true;
        }
        else if (key.size() >= 3 && key[0] == 'u' && key[1] == 'g') {
            m_usedSigs[std::atoi(key.c_str() + 2)] = sketchSigsFromString(val);
            any = true;
        }
        else if (key.size() >= 3 && key[0] == 'k' && key[1] == 'p') {
            const int sid = std::atoi(key.c_str() + 2);
            auto& pts = m_knownPts[sid];
            pts.clear();
            size_t q = 0;
            while (q < val.size() && pts.size() < 4096) {
                const size_t c2 = val.find(',', q);
                const std::string tok = val.substr(q, c2 == std::string::npos ? std::string::npos : c2 - q);
                const size_t col = tok.find(':');
                if (col != std::string::npos)
                    pts.emplace_back(static_cast<float>(std::atof(tok.c_str())),
                                     static_cast<float>(std::atof(tok.c_str() + col + 1)));
                if (c2 == std::string::npos) break;
                q = c2 + 1;
            }
            any = true;
        }
        else if (key.size() >= 3 && key[0] == 't' && key[1] == 'r') {
            int idx = std::atoi(key.c_str() + 2);
            if (idx >= 0 && idx < count)
                m_targetRefs[idx] = materializr::topo::Ref::parse(val);
            any = true;
        }
        else if (key.size() >= 2 && key[0] == 'a') {
            // Region anchor: "<x>:<y>" in sketch-plane mm.
            int idx = std::atoi(key.c_str() + 1);
            const size_t colon = val.find(':');
            if (idx >= 0 && idx < count && colon != std::string::npos) {
                m_sketchSourceAnchors[idx] = glm::vec2(
                    static_cast<float>(std::atof(val.c_str())),
                    static_cast<float>(std::atof(val.c_str() + colon + 1)));
                m_hasAnchor[idx] = 1;
                any = true;
            }
        }
        else if (key.size() >= 2 && key[0] == 'o') {
            const int idx = std::atoi(key.c_str() + 1);
            if (idx >= 0 && idx < count) m_outputIds[idx] = std::atoi(val.c_str());
        }
        else if (key.size() >= 2 && (key[0] == 's' || key[0] == 'r' ||
                                key[0] == 'b' || key[0] == 'f')) {
            int idx = std::atoi(key.c_str() + 1);
            int v   = std::atoi(val.c_str());
            if (idx >= 0 && idx < count) {
                if      (key[0] == 's') m_sketchSourceIds[idx]      = v;
                else if (key[0] == 'r') m_sketchSourceRegions[idx]  = v;
                else if (key[0] == 'f') m_faceIndices[idx]          = v;
                else                    m_targets[idx].sourceBodyId = v;
                any = true;
            }
        }
        pos = end + 1;
    }
    return any;
}

std::vector<std::pair<int, TopoDS_Shape>> PushPullOp::pickedOn() const {
    std::vector<std::pair<int, TopoDS_Shape>> out;
    for (size_t i = 0; i < m_targets.size() && i < m_profileOf.size(); ++i)
        if (m_targets[i].sourceBodyId >= 0 && !m_profileOf[i].IsNull() &&
            (i >= m_sketchSourceIds.size() || m_sketchSourceIds[i] < 0))
            out.push_back({m_targets[i].sourceBodyId, m_profileOf[i]});
    return out;
}

bool PushPullOp::rehydrateFromReload(const ReloadState& state, Document& doc) {
    if (m_targets.empty()) return false;
    // Each target re-derives its profile one of two ways:
    //   - sketch-sourced: rebuild the region face from the persistent sketch
    //   - face-driven: resolve the saved ordinal face index against the
    //     source body's PRE-OP shape from the reload state
    // Any target that can do neither poisons the whole op → ReplayOp.
    for (size_t i = 0; i < m_targets.size(); ++i) {
        bool sketchSourced = i < m_sketchSourceIds.size() && m_sketchSourceIds[i] >= 0;
        bool faceIndexed   = i < m_faceIndices.size() && m_faceIndices[i] > 0 &&
                             m_targets[i].sourceBodyId >= 0;
        if (!sketchSourced && !faceIndexed) return false;
    }
    // Sketch-sourced targets: rebuild each distinct source sketch's targets
    // (the helper fills every target bound to that sketch in one call).
    std::set<int> rebuiltSketches;
    for (size_t i = 0; i < m_targets.size(); ++i) {
        if (m_sketchSourceIds[i] < 0) continue;
        if (!rebuiltSketches.insert(m_sketchSourceIds[i]).second) continue;
        if (!rebuildProfileFromSketch(doc, m_sketchSourceIds[i])) return false;
    }
    // Face-driven targets: resolve against the source body's before-shape.
    for (size_t i = 0; i < m_targets.size(); ++i) {
        if (m_sketchSourceIds[i] >= 0) continue;
        const TopoDS_Shape* before = nullptr;
        for (const auto& [id, shp] : state.modifiedBefore) {
            if (id == m_targets[i].sourceBodyId) { before = &shp; break; }
        }
        if (!before) return false;
        TopoDS_Shape f = SubShapeIndex::at(*before, m_faceIndices[i], TopAbs_FACE);
        if (f.IsNull() || f.ShapeType() != TopAbs_FACE) return false;
        m_targets[i].profile = TopoDS::Face(f);
        m_profileOf.resize(m_targets.size());
        m_profileOf[i] = *before;
    }
    // A sketch target may legitimately come back empty (its region is gone, or
    // it duplicated another target's region - see rebuildProfileFromSketch);
    // execute skips it. The op still needs something to push.
    bool anyProfile = false;
    for (const auto& t : m_targets) {
        if (!t.profile.IsNull()) anyProfile = true;
    }
    if (!anyProfile) return false;
    if (state.stepIsOff) return true;
    // A push/pull must have created or mutated SOMETHING; both sets empty
    // means the step's diff is missing from the file - decline so undo
    // doesn't silently no-op.
    if (state.created.empty() && state.modifiedBefore.empty()) {
        std::fprintf(stderr,
            "[pushpull] rehydrateFromReload DECLINED: state.created and "
            "state.modifiedBefore are BOTH EMPTY (dist=%.3f). This step has "
            "NO body-tracking data in the file - will fall back to ReplayOp.\n",
            m_distance);
        return false;
    }
    // Post-execution bookkeeping from the saved step's body delta, so undo()
    // removes/restores exactly the right bodies and a distance edit re-executes
    // under the same ids (tombstone metadata included).
    m_createdBodyIds = state.created;
    m_previousBodies = state.modifiedBefore;
    std::set<int> unclaimed(m_createdBodyIds.begin(), m_createdBodyIds.end());
    for (auto it = m_outputIds.begin(); it != m_outputIds.end();) {
        const bool made = unclaimed.erase(it->second) > 0;   // one target per body
        it = made ? std::next(it) : m_outputIds.erase(it);
    }
    if (m_outputIds.empty()) {   // a file from before the key: by order
        const std::vector<size_t> free = freeTargets();
        for (size_t k = 0; k < free.size() && k < m_createdBodyIds.size(); ++k)
            m_outputIds[free[k]] = m_createdBodyIds[k];
    }
    return true;
}
