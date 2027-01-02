#include "gl_common.h"
#include "platform_sdl.h"   // platformTicksNs for the speed log

#include <cstdio>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "app/Application.h"
#include "viewport/Viewport.h"
#include "viewport/Camera.h"
#include "viewport/ShapeRenderer.h"
#include "core/Document.h"
#include "core/LengthEdit.h"
#include "core/MeshGuard.h"
#include "core/PlaneAxes.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "core/SelectionManager.h"

#include "modeling/Sketch.h"
#include "modeling/SketchRegionWorker.h"
#include "modeling/SketchEditOp.h"
#include "modeling/SketchTool.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/SweepOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/MoveFaceOp.h"
#include "modeling/MoveHoleOp.h"
#include "modeling/FilletOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/ShellOp.h"
#include "modeling/TaperOp.h"
#include "modeling/ScaleFaceOp.h"
#include "modeling/PrimitiveOp.h"
#include "app/UserAxes.h"
#include "app/SketchPickTie.h"
#include "modeling/ResizeCylindricalOp.h"
#include "modeling/ThreadOp.h"
#include <BRepMesh_IncrementalMesh.hxx>
#include "core/MeshParams.h"
#include <future>
#include "modeling/PatternOp.h"
#include "modeling/LoftOp.h"
#include "modeling/GuidedLoftOp.h"
#include "modeling/BoundaryFillOp.h"
#include "modeling/PatchOp.h"
#include "modeling/SewOp.h"
#include "modeling/ConstructionPlaneOp.h"
#include "modeling/PlaneTransformOp.h"
#include "io/FileDialogs.h"
#include "modeling/SvgImport.h"
#include "plugin/PluginRegistry.h"
#include "plugin/PluginContext.h"
#include "i18n.h"
#include <algorithm>
#include <optional>
#include <cctype>
#include <filesystem>
#include "modeling/ConstructionAxisOp.h"
#include <Geom_Plane.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_BezierSurface.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_BezierCurve.hxx>
#include <Geom_Surface.hxx>

#include <BRep_Tool.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <TopoDS_Wire.hxx>
#include <TopoDS_Edge.hxx>
#include <BRepBndLib.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepGProp.hxx>
#include "../i18n.h"
#include "../ui/LengthField.h"   // trFormat
#include <GProp_GProps.hxx>
#include <Bnd_Box.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <GeomAbs_CurveType.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopExp_Explorer.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <BRep_Builder.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>
#include <gp_Lin.hxx>
#include <gp_Vec.hxx>
#include <Geom_Curve.hxx>
#include <IntAna_QuadQuadGeo.hxx>
#include <Precision.hxx>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// Implementations split out of Application.cpp - every interactive operation
// (Fillet / Chamfer / Edit Fillet-Chamfer, Edit Diameter, Shell, Extrude,
// Push/Pull) lives here. The shared pattern is begin → update (per-frame live
// preview) → commit (push to history) → cancel (rollback). The corresponding
// popup panels stay in Application_Dialogs.cpp; the on-viewport overlays
// (drag handles, arrows, measurement readouts) stay in Application_Viewport.cpp.
namespace materializr {

bool Application::refuseMeshSelection(const char* opName) {
    if (!m_document || !m_selection) return false;
    const std::vector<int> bodies = materializr::selectedBodyIds(*m_selection);
    if (bodies.empty()) return false;
    const std::vector<int> meshes = materializr::meshBodiesAmong(*m_document, bodies);
    if (meshes.empty()) return false;
    showToast(materializr::meshRefusalMessage(opName, meshes.size(), bodies.size()), 6.0);
    return true;
}


// ─── Edit Diameter (resize cylindrical / conical face) ──────────────────────
//
// Accepts a face pick (edits both end edges → stays a cylinder) or a single
// circular edge pick (edits just that end → makes a cone). The detection
// gathers axis + height + radii + hole-or-solid; the begin/update/commit path
// drives a ResizeCylindricalOp whose execute builds a ring solid and
// fuses/cuts it into the body.

materializr::CylindricalPick Application::detectCylindricalResizeCandidate() const {
    if (!m_selection || !m_document) return {};
    return materializr::detectCylindricalPick(*m_document, *m_selection);
}


// ─── Thread (helical screw thread) ──────────────────────────────────────────
//
// The Toolbar's Thread button dispatches through the same cylindrical-face
// detector as Edit Diameter; beginThread copies its m_resizeCyl* output and
// opens the popup. No live preview: a helical sweep + boolean per frame is a
// multi-second operation, so the thread computes once on Apply.

void Application::beginThread(const materializr::CylindricalPick& p) {
    if (refuseMeshSelection("Thread")) return;
    cancelActiveIops();
    if (!p.ok) return;
    // Threads need a true cylinder - a cone's helix would leave the surface.
    if (std::abs(p.bottomR - p.topR) > 1e-5) {
        std::fprintf(stderr, "[Thread] picked face is conical - thread needs "
                             "a cylinder\n");
        return;
    }
    m_threadBodyId  = p.bodyId;
    m_threadIsHole  = p.isHole;
    m_threadRadius  = p.bottomR;
    m_threadLength  = p.height;
    m_threadAxis[0] = p.axis.Location().X();
    m_threadAxis[1] = p.axis.Location().Y();
    m_threadAxis[2] = p.axis.Location().Z();
    m_threadAxis[3] = p.axis.Direction().X();
    m_threadAxis[4] = p.axis.Direction().Y();
    m_threadAxis[5] = p.axis.Direction().Z();
    m_threadAxis[6] = p.axis.XDirection().X();
    m_threadAxis[7] = p.axis.XDirection().Y();
    m_threadAxis[8] = p.axis.XDirection().Z();

    // ISO metric coarse defaults: nearest standard pitch for this diameter
    // (M10 → 1.5, M6 → 1.0, …), thread depth at the ISO ratio 0.6134·P.
    // Gives a recognisable "standard coarse bolt" out of the box instead of
    // a hairline scratch.
    static const struct { double d, p; } kIsoCoarse[] = {
        {1.6, 0.35}, {2.0, 0.4}, {2.5, 0.45}, {3.0, 0.5}, {4.0, 0.7},
        {5.0, 0.8},  {6.0, 1.0}, {8.0, 1.25}, {10.0, 1.5}, {12.0, 1.75},
        {16.0, 2.0}, {20.0, 2.5}, {24.0, 3.0}, {30.0, 3.5}, {36.0, 4.0},
        {42.0, 4.5}, {48.0, 5.0},
    };
    double dia = m_threadRadius * 2.0;
    double pitch = kIsoCoarse[0].p;
    double bestDelta = 1e9;
    for (const auto& e : kIsoCoarse) {
        double delta = std::abs(e.d - dia);
        if (delta < bestDelta) { bestDelta = delta; pitch = e.p; }
    }
    m_threadPitch = static_cast<float>(pitch);
    m_threadDepth = static_cast<float>(0.6134 * pitch);
    m_threadRightHanded = true;
    // A standard coarse bolt is single-start; a lingering starts=3 from the
    // last cap would silently lose the sweep fast path (and its geometry).
    m_threadStarts = 1;
    // Likewise a groove width from the last part would silently override the
    // ISO proportions this dialog just computed.
    m_threadGrooveWidth = 0.0f;
    materializr::formatLengthDigits(m_threadPitchBuf, sizeof(m_threadPitchBuf), m_threadPitch);
    materializr::formatLengthDigits(m_threadDepthBuf, sizeof(m_threadDepthBuf), m_threadDepth);

    // Name the picked cylinder face topologically so the committed thread
    // FOLLOWS an upstream edit (the cylinder moving or its diameter changing)
    // instead of floating at its original absolute axis. Best-effort - an
    // unnameable face (imported/primitive cylinder with no sketch) leaves the
    // ref empty and the thread keeps today's absolute-param behaviour.
    m_threadFaceRef = materializr::topo::Ref{};
    if (m_selection && m_document) {
        for (const auto& e : m_selection->getSelection()) {
            if (e.type != SelectionType::Face || e.shape.IsNull() ||
                e.shape.ShapeType() != TopAbs_FACE)
                continue;
            try {
                materializr::topo::Context ctx;
                ctx.doc = m_document;
                ctx.shape = m_document->getBody(m_threadBodyId);
                ctx.type = TopAbs_FACE;
                m_threadFaceRef = materializr::topo::mint(TopoDS::Face(e.shape), ctx);
            } catch (...) {}
            break;
        }
    }

    m_threadActive = true;
}

// Build a ThreadOp from the popup's current state. Shared by the async
// commit (worker computes, main thread pushes) so both ops are identical.
std::unique_ptr<ThreadOp> Application::makeThreadOpFromState() const {
    auto op = std::make_unique<ThreadOp>();
    op->setBody(m_threadBodyId);
    op->setAxis(gp_Ax2(gp_Pnt(m_threadAxis[0], m_threadAxis[1], m_threadAxis[2]),
                       gp_Dir(m_threadAxis[3], m_threadAxis[4], m_threadAxis[5]),
                       gp_Dir(m_threadAxis[6], m_threadAxis[7], m_threadAxis[8])));
    op->setRadius(m_threadRadius);
    op->setLength(m_threadLength);
    op->setPitch(static_cast<double>(m_threadPitch));
    op->setDepth(static_cast<double>(m_threadDepth));
    op->setIsHole(m_threadIsHole);
    op->setRightHanded(m_threadRightHanded);
    op->setProfile(static_cast<ThreadProfile>(m_threadProfile));
    op->setClearance(static_cast<double>(m_threadClearance));
    op->setStarts(m_threadStarts);
    op->setGrooveWidth(static_cast<double>(m_threadGrooveWidth));
    op->setTargetFaceRef(m_threadFaceRef);
    return op;
}

void Application::commitThread() {
    if (m_threadBodyId < 0) { cancelThread(); return; }
    if (m_threadComputing) {
        // Assigning a new std::async future while the old one is in flight
        // BLOCKS until it finishes - exactly the "app frozen and punishing
        // the CPU" failure. One compute at a time.
        std::fprintf(stderr, "[Thread] Apply ignored - still computing\n");
        return;
    }
    std::fprintf(stderr, "[Thread] Apply: launching worker\n");
    // Kick the multi-second sweep + boolean onto a worker thread. renderThreadPanel
    // polls the future and pushes the real op - with the precomputed result - when
    // it lands.
    //
    // DEEP-COPY the shape into the worker. A bare TopoDS_Shape handle copy is
    // refcount-shared with the live document's TShape, whose lazy OCCT caches
    // (triangulation, bounding box, surface adaptors) the RENDER thread populates
    // and reads every frame - concurrent read/write on the same TShape is a data
    // race (UB → intermittent crash/corruption). BRepBuilderAPI_Copy gives the
    // worker an independent TShape, so the two threads share nothing.
    TopoDS_Shape live;
    try { live = m_document->getBody(m_threadBodyId); } catch (...) {}
    if (live.IsNull()) { cancelThread(); return; }
    TopoDS_Shape body = BRepBuilderAPI_Copy(live).Shape();
    if (body.IsNull()) { cancelThread(); return; }
    auto worker = std::make_shared<ThreadOp>();
    {
        auto cfg = makeThreadOpFromState();
        *worker = *cfg; // same params; worker only calls const buildResult()
    }
    // Fresh cancel token: the modal's Cancel button signals it and the
    // worker aborts (between turns + OCCT user-break mid-boolean).
    m_threadApplyCancel = std::make_shared<std::atomic<bool>>(false);
    worker->setCancelToken(m_threadApplyCancel);
    // Pre-mesh on the worker at the CURRENT quality so the renderer's
    // tessellate() reuses the cache - meshing the swept rod's helicoid faces
    // on the main thread froze the app ~10s after the popup closed. Finer
    // angular pass (helicoids show 0.3 rad facets); linear must match the
    // app's exactly for the cache check.
    float mdefl, mang;
    meshQualityParams(mdefl, mang);
    const float meshAng = std::min(mang, 0.15f);
    m_threadPreMeshDefl = mdefl;
    m_threadPreMeshAng = mang;
    m_threadFuture = std::async(std::launch::async,
        [worker, body, mdefl, meshAng]() {
            TopoDS_Shape r = worker->buildResult(body);
            if (!r.IsNull()) {
                try {
                    materializr::meshWithFallback(r, mdefl, meshAng, true);
                } catch (...) {}
            }
            return r;
        });
    m_threadComputing = true;
    // Speed log: a background edit's clock starts at the confirmation, not
    // at the tap that opened the panel.
    m_perfLog.editConfirmed(platformTicksNs());
    // Popup stays up (disabled) so the modal has an anchor; state is cleared
    // when the future resolves.
}

void Application::cancelThread() {
    m_threadActive = false;
    m_threadBodyId = -1;
}





// ─── Interactive Shell ──────────────────────────────────────────────────────
//
// User picks a face on a body, clicks Shell, the popup pops with a thickness
// field defaulting to 1.0 mm. Typing rebuilds via ShellOp::execute against
// the snapshot for a live preview; Apply commits, Esc reverts.

// ─── Interactive Extrude (drag-to-distance) ─────────────────────────────────

// Interactive Extrude now lives in ExtrudeController (the first user of the
// base's LiveOp preview model - see InteractiveOpController.h). What used to
// be four methods of history churn here is a delegate each; the controller
// keeps ONE ExtrudeOp instance and toggles it undo/execute, so the preview
// body keeps its id and History stays untouched until commit.

void Application::beginInteractiveExtrude(const TopoDS_Shape& profile,
                                          ExtrudeMode mode, int targetBody,
                                          int sourceSketchId, SketchScope scope) {
    cancelAllInteractivePreviews();
    m_extrudeCtl.beginExtrude(iopContext(), profile, mode, targetBody,
                              sourceSketchId, scope);
}

void Application::updateInteractiveExtrude(bool applySnap) {
    m_extrudeCtl.updateExtrude(iopContext(), applySnap);
}

void Application::commitInteractiveExtrude() {
    m_extrudeCtl.commit(iopContext());
    markDirty();
}

void Application::cancelInteractiveExtrude() {
    m_extrudeCtl.cancel(iopContext());
}

// ─── Sketch region picking ──────────────────────────────────────────────────
//
// Ray-cast a screen point against every visible sketch's regions. Feeds both
// hover highlighting and the click that produces a SketchRegion selection -
// which is in turn what Push/Pull (PushPullController) reads at begin.

Application::SketchRegionHit Application::pickSketchRegion(float screenX, float screenY,
                                                           float vpW, float vpH,
                                                           bool buildIfCold,
                                                           int onlySketchId) const {
    SketchRegionHit hit;
    if (!m_document || !m_viewport) return hit;

    const Camera& cam = m_viewport->getCamera();
    glm::mat4 view = cam.getViewMatrix();
    glm::mat4 proj = cam.getProjectionMatrix();
    glm::mat4 invVP = glm::inverse(proj * view);

    // Build a world-space ray through a given pixel.
    auto rayAt = [&](float sx, float sy, glm::vec3& origin, glm::vec3& dir) {
        float ndcx = (sx / vpW) * 2.0f - 1.0f;
        float ndcy = 1.0f - (sy / vpH) * 2.0f;
        glm::vec4 n = invVP * glm::vec4(ndcx, ndcy, -1.0f, 1.0f);
        glm::vec4 f = invVP * glm::vec4(ndcx, ndcy, 1.0f, 1.0f);
        n /= n.w; f /= f.w;
        origin = glm::vec3(n);
        dir = glm::normalize(glm::vec3(f) - glm::vec3(n));
    };

    glm::vec3 rayOrigin, rayDir;
    rayAt(screenX, screenY, rayOrigin, rayDir);

    float bestT = std::numeric_limits<float>::infinity();

    auto testSketch = [&](int sketchId, const Sketch& sketch) {
        const gp_Pln& pln = sketch.getPlane();
        const gp_Ax3& ax = pln.Position();
        glm::vec3 planeOrigin(ax.Location().X(), ax.Location().Y(), ax.Location().Z());
        glm::vec3 planeNormal(ax.Direction().X(), ax.Direction().Y(), ax.Direction().Z());
        glm::vec3 planeX(ax.XDirection().X(), ax.XDirection().Y(), ax.XDirection().Z());
        glm::vec3 planeY(ax.YDirection().X(), ax.YDirection().Y(), ax.YDirection().Z());

        auto projectToPlane = [&](glm::vec3 o, glm::vec3 d, float& tOut, glm::vec2& p2dOut) -> bool {
            float denom = glm::dot(d, planeNormal);
            if (std::abs(denom) < 1e-8f) return false;
            float t = glm::dot(planeOrigin - o, planeNormal) / denom;
            if (t <= 0.0f) return false;
            glm::vec3 local = (o + d * t) - planeOrigin;
            tOut = t;
            p2dOut = glm::vec2(glm::dot(local, planeX), glm::dot(local, planeY));
            return true;
        };

        float t;
        glm::vec2 p2d;
        if (!projectToPlane(rayOrigin, rayDir, t, p2d)) return;
        if (!materializr::sketchHitReplaces(
                t, bestT, hit.sketchId >= 0 && hit.sketchId == m_activeSketchId))
            return;

        // Cold region cache: building it runs the OCCT general fuse - seconds
        // on text or an SVG import, minutes on a tablet when the sketch lies
        // along a B-spline host face's edges (#130). It never runs here: the
        // region worker builds it off-thread. Hover only asks for the build;
        // a click also waits a moment for it, so a light sketch still selects
        // its region on the very click. Until the regions land, a click falls
        // through to edge picking (whole-sketch hit).
        //
        // A heavy sketch (long traced spline: minutes of fuse, 179 s measured)
        // is never built implicitly at all, not even off-thread - it keeps the
        // whole-sketch selection unless something explicitly asks for regions.
        const bool heavyCold = sketch.regionBuildIsHeavy() && !sketch.regionsCached();
        bool ready = sketch.regionsCached();
        if (!ready && !heavyCold && m_regionWorker) {
            constexpr int kClickWaitMs = 150;
            ready = buildIfCold ? m_regionWorker->ensureWithin(sketch, kClickWaitMs)
                                : m_regionWorker->ensure(sketch);
        }
        // Not ready: no regions to match, but edge picking below still works.
        // That matters on touch, where the selecting tap-LIFT frame is a
        // hover frame (buildIfCold false), not the press frame that waited.

        // Screen-space pick tolerance: how far ~6px maps to on this plane, so the
        // boundary catch area is a consistent, comfortable width at any zoom.
        float tol = 0.0f;
        glm::vec3 o2, d2; float t2; glm::vec2 p2d2;
        rayAt(screenX + 6.0f, screenY, o2, d2);
        if (projectToPlane(o2, d2, t2, p2d2)) tol = glm::length(p2d2 - p2d);

        // Still building: say so when the point is over this sketch at all,
        // so the click can explain why nothing region-sized got selected.
        if (!ready && !heavyCold) {
            bool any = false;
            glm::vec2 lo(0.0f), hi(0.0f);
            auto grow = [&](glm::vec2 q, float r) {
                if (!any) { lo = q - r; hi = q + r; any = true; return; }
                lo = glm::min(lo, q - r);
                hi = glm::max(hi, q + r);
            };
            for (const auto& pt : sketch.getPoints()) grow(pt.pos, 0.0f);
            for (const auto& c : sketch.getCircles())
                if (const SketchPoint* ctr = sketch.getPoint(c.centerPointId))
                    grow(ctr->pos, static_cast<float>(c.radius));
            if (any && p2d.x >= lo.x - tol && p2d.x <= hi.x + tol &&
                p2d.y >= lo.y - tol && p2d.y <= hi.y + tol)
                hit.regionsPending = true;
        }

        auto regions = ready ? sketch.buildRegions() : std::vector<Sketch::Region>{};
        // Resolve overlapping candidates by two ranked rules instead of
        // first-match (BOP region order is arbitrary):
        //   1. STRICT containment beats near-boundary proximity. A click
        //      inside a letter is also within `tol` of the surrounding
        //      region's hole edge; first-match let the big region steal
        //      every click that wasn't dead-centre in the stroke.
        //   2. Among matches of equal rank, the SMALLEST region wins -
        //      clicking inside a nested shape picks the shape, not the
        //      sea it sits in.
        int bestIdx = -1;
        bool bestInside = false;
        double bestArea = 0.0;
        for (size_t i = 0; i < regions.size(); ++i) {
            bool inside = sketch.isPointInRegion(regions[i], p2d);
            if (!inside &&
                !sketch.isPointInOrNearRegion(regions[i], p2d, tol))
                continue;
            double area = 0.0;
            try {
                GProp_GProps props;
                BRepGProp::SurfaceProperties(regions[i].face, props);
                area = std::abs(props.Mass());
            } catch (...) {}
            bool better =
                bestIdx < 0 ||
                (inside && !bestInside) ||
                (inside == bestInside && area < bestArea);
            if (better) {
                bestIdx = static_cast<int>(i);
                bestInside = inside;
                bestArea = area;
            }
        }
        if (bestIdx >= 0) {
            bestT = t;
            hit.sketchId = sketchId;
            hit.regionIndex = bestIdx;
            hit.curveId = sketch.pickCurve2D(p2d, tol);
            hit.worldPoint = rayOrigin + rayDir * t;
            return;
        }

        // Fallback: edge picking. Open profiles (an arc, an unclosed polyline,
        // a spline used as a loft rib, …) have no closed region, so the loop
        // above misses them entirely - which used to make such sketches
        // unselectable from the viewport. Test 2D distance from the click
        // point to each primitive; if it lands within `tol` of any line /
        // circle / arc / spline / polygon edge, treat that as a whole-
        // sketch hit (regionIndex stays -1) so the viewport input handler
        // can emit a SelectionType::Sketch.
        auto getPoint2D = [&](int ptId) -> glm::vec2 {
            const SketchPoint* sp = sketch.getPoint(ptId);
            return sp ? sp->pos : glm::vec2(0.0f);
        };
        auto distPointToSegment = [](glm::vec2 p, glm::vec2 a, glm::vec2 b) -> float {
            glm::vec2 ab = b - a;
            float len2 = glm::dot(ab, ab);
            if (len2 < 1e-12f) return glm::length(p - a);
            float u = glm::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
            return glm::length(p - (a + u * ab));
        };

        const int hitCurve = sketch.pickCurve2D(p2d, tol);
        bool nearEdge = (hitCurve >= 0);
        for (const auto& ln : sketch.getLines()) {
            if (distPointToSegment(p2d, getPoint2D(ln.startPointId),
                                        getPoint2D(ln.endPointId)) <= tol) {
                nearEdge = true; break;
            }
        }
        if (!nearEdge) {
            for (const auto& c : sketch.getCircles()) {
                glm::vec2 ctr = getPoint2D(c.centerPointId);
                float r = static_cast<float>(c.radius);
                float d = std::abs(glm::length(p2d - ctr) - r);
                if (d <= tol) { nearEdge = true; break; }
            }
        }
        if (!nearEdge) {
            for (const auto& a : sketch.getArcs()) {
                glm::vec2 ctr = getPoint2D(a.centerPointId);
                float r = static_cast<float>(a.radius);
                glm::vec2 s = getPoint2D(a.startPointId);
                glm::vec2 e = getPoint2D(a.endPointId);
                float d = std::abs(glm::length(p2d - ctr) - r);
                if (d > tol) continue;
                // Angle-in-arc test: only count if p2d's angle from centre
                // falls within the CCW sweep from start to end.
                float a0 = std::atan2(s.y - ctr.y, s.x - ctr.x);
                float a1 = std::atan2(e.y - ctr.y, e.x - ctr.x);
                float ap = std::atan2(p2d.y - ctr.y, p2d.x - ctr.x);
                auto norm = [](float x) {
                    while (x < 0) x += 2.0f * static_cast<float>(M_PI);
                    while (x >= 2.0f * static_cast<float>(M_PI)) x -= 2.0f * static_cast<float>(M_PI);
                    return x;
                };
                float span = norm(a1 - a0);
                float here = norm(ap - a0);
                if (here <= span) { nearEdge = true; break; }
            }
        }
        if (!nearEdge) {
            // Splines + polygons: approximate by walking the control / vertex
            // chain as a polyline. Good enough for picking; the renderer
            // tessellates the same control sequence anyway.
            for (const auto& sp : sketch.getSplines()) {
                const auto& ids = sp.controlPointIds;
                for (size_t i = 1; i < ids.size(); ++i) {
                    if (distPointToSegment(p2d, getPoint2D(ids[i-1]),
                                                getPoint2D(ids[i])) <= tol) {
                        nearEdge = true; break;
                    }
                }
                if (nearEdge) break;
            }
        }
        if (!nearEdge) {
            for (const auto& poly : sketch.getPolygons()) {
                const auto& ids = poly.vertexPointIds;
                for (size_t i = 0; i < ids.size(); ++i) {
                    glm::vec2 a = getPoint2D(ids[i]);
                    glm::vec2 b = getPoint2D(ids[(i + 1) % ids.size()]);
                    if (distPointToSegment(p2d, a, b) <= tol) {
                        nearEdge = true; break;
                    }
                }
                if (nearEdge) break;
            }
        }

        // An edge-only hit never displaces a region hit it merely ties with.
        if (nearEdge && (hit.regionIndex < 0 || t < bestT)) {
            bestT = t;
            hit.sketchId = sketchId;
            hit.regionIndex = -1; // edge-only hit; caller emits SketchCurve or Sketch
            hit.curveId = hitCurve;
            hit.worldPoint = rayOrigin + rayDir * t;
        }
    };

    // Test the active sketch first (most relevant when in sketch mode)
    if (m_activeSketch && (onlySketchId < 0 || onlySketchId == m_activeSketchId))
        testSketch(m_activeSketchId, *m_activeSketch);
    // Then all stored sketches
    for (int sid : m_document->getAllSketchIds()) {
        if (!m_document->isSketchVisible(sid)) continue;
        if (sid == m_activeSketchId) continue;
        if (onlySketchId >= 0 && sid != onlySketchId) continue;
        auto sk = m_document->getSketch(sid);
        if (sk) testSketch(sid, *sk);
    }

    return hit;
}

void Application::toggleSketchFillAt(float localX, float localY, float vpW, float vpH) {
    if (!m_inSketchMode || !m_activeSketch || m_activeSketchId < 0) return;
    // A click is an explicit request, so a heavy sketch's regions get built
    // too (off-thread, like every other build) - the click just can't wait
    // for it and says so.
    if (!m_activeSketch->regionsCached() && m_regionWorker &&
        !m_regionWorker->ensureWithin(*m_activeSketch, 150)) {
        showToast(materializr::tr(
            "Still working out this sketch's regions - they become "
            "selectable as soon as that finishes."));
        return;
    }
    const SketchRegionHit hit = pickSketchRegion(localX, localY, vpW, vpH,
                                                 /*buildIfCold=*/false, m_activeSketchId);
    if (hit.sketchId != m_activeSketchId || hit.regionIndex < 0) {
        showToast(materializr::tr("Fill needs a closed region - click inside a closed shape."),
                  2.5);
        return;
    }
    const auto regions = m_activeSketch->buildRegions();   // cache hit (checked above)
    recordSketchMutation([&] { m_activeSketch->toggleFill(regions, hit.regionIndex); });
    markDirty();
}


// ─── Move Face (in-plane slide → whole-body shear) ──────────────────────────



// Restore the on-face sketches to their snapshot planes, then slide them by
// `v` (so the live preview never compounds). v = (0,0,0) just restores.



// Bake the just-released ring drag into the accumulated tilt (so the next ring
// drag stacks on top), then reset the live angle.

// Configure an op with the current gesture (Move / Rotate / Scale) + hole flags.





// ─── User Z-up axis convention helpers ─────────────────────────────────────
//
// The world stays Y-up internally (camera, transforms, viewcube), but the
// user-facing axis radios in tools like Pattern and Split read with 3D-
// printer convention: X = left/right, Y = forward/back, Z = up. So when
// the user picks "Z" we drive the rotation around the world Y axis, etc.
// Keeping the mapping in one place means the toolbar can label its radios
// in user terms while the modeling ops keep getting world-space vectors.

glm::vec3 Application::userAxisToWorldVec(int userIdx) {
    return materializr::userAxisToWorldVec(userIdx); // shared: UserAxes.h
}

int Application::userAxisToWorldIdx(int userIdx) {
    return materializr::userAxisToWorldIdx(userIdx);
}

// ─── Interactive Pattern (Linear / Radial) ─────────────────────────────────
//
// User clicks Linear Pattern or Radial Pattern in the toolbar (PatternPlugin
// fires a requestInteractiveOp via PluginContext, which the main frame loop
// picks up and dispatches to beginPattern). The popup lets the user adjust
// axis / count / spacing (linear) or axis / count / angle / origin (radial)
// with a live preview. Each parameter change re-pushes a PatternOp onto
// history via updatePattern; commit leaves the op there, cancel undoes it.

void Application::beginPattern(PatternKind kind) {
    cancelActiveIops();
    // Every selected body is a source: PatternOp lays a run of copies for each.
    std::vector<int> bodyIds;
    if (m_selection) {
        for (const auto& e : m_selection->getSelection()) {
            if (e.type != SelectionType::Body || e.bodyId < 0) continue;
            if (std::find(bodyIds.begin(), bodyIds.end(), e.bodyId) == bodyIds.end())
                bodyIds.push_back(e.bodyId);
        }
    }
    if (bodyIds.empty()) return;
    const int bodyId = bodyIds.front();
    m_patternBodyIds = bodyIds;

    m_patternKind   = kind;
    m_patternBodyId = bodyId;
    m_patternAxisIdx = (kind == PatternKind::Linear) ? 0 : 2; // default X for linear, Z for radial
    m_patternAxisId = -1; // start on a world axis; user can pick a construction axis
    m_patternCount    = (kind == PatternKind::Linear) ? 3   : 6;
    m_patternDistance = 5.0f;
    m_patternAngle    = 360.0f;
    // Default radial origin = body's bbox centre - that puts the rotation
    // axis through the body the first time so the user sees a sensible
    // ring immediately and can re-pick the origin via the viewport.
    m_patternOriginX = m_patternOriginY = m_patternOriginZ = 0.0f;
    try {
        // Union box of every source, so the default rotation axis runs through
        // the middle of the whole selection rather than the first body.
        Bnd_Box bb;
        for (int id : bodyIds) {
            try { BRepBndLib::Add(m_document->getBody(id), bb); } catch (...) {}
        }
        if (!bb.IsVoid()) {
            double x0,y0,z0,x1,y1,z1; bb.Get(x0,y0,z0,x1,y1,z1);
            m_patternOriginX = static_cast<float>((x0 + x1) * 0.5);
            m_patternOriginY = static_cast<float>((y0 + y1) * 0.5);
            m_patternOriginZ = static_cast<float>((z0 + z1) * 0.5);
        }
    } catch (...) {}
    m_patternPickingOrigin = false;
    m_patternPreview.clear(*m_document);
    m_patternInputFocus    = true;
    std::snprintf(m_patternCountBuf,    sizeof(m_patternCountBuf),    "%d", m_patternCount);
    materializr::formatLengthDigits(m_patternDistanceBuf, sizeof(m_patternDistanceBuf), m_patternDistance);
    std::snprintf(m_patternAngleBuf,    sizeof(m_patternAngleBuf),    "%.1f", m_patternAngle);
    m_patternActive = true;

    updatePattern(); // initial preview
}

long Application::patternCopyCount() const {
    const long sources = m_patternBodyIds.empty() ? 1L : static_cast<long>(m_patternBodyIds.size());
    return std::max(0, m_patternCount - 1) * sources;
}

// From this many copies the preview takes long enough (each is a body to
// tessellate and upload) that the window looked frozen; below it the card would
// only flash.
static constexpr long kHeavyPatternCopies = 150;

void Application::updatePattern() {
    if (!m_patternActive || m_patternBodyId < 0) return;
    if (patternCopyCount() < kHeavyPatternCopies) { updatePatternNow(); return; }
    // Big: rebuild it between frames behind the progress card. One queued
    // rebuild covers a burst of edits - it reads the values current when it runs.
    if (m_patternUpdateQueued) return;
    m_patternUpdateQueued = true;
    m_deferredHeavy.queue([this]() {
        m_patternUpdateQueued = false;
        if (!m_patternActive || m_patternBodyId < 0 || !m_document) return;
        if (patternCopyCount() < kHeavyPatternCopies) { updatePatternNow(); return; }
        const bool cancelled = runWithMeshProgress(
            materializr::tr("Creating copies\xE2\x80\xA6"), [this]() { updatePatternNow(); });
        // Cancel on the card = cancel the pattern, same as the popup's Cancel.
        if (cancelled && m_patternActive) cancelPattern();
    });
}

void Application::runHeavyPluginTask(std::string label,
                                     std::function<void(const std::function<bool(float, const char*)>&)> task) {
    m_deferredHeavy.queue([this, label = std::move(label), task = std::move(task)]() {
        if (!m_document) return;
        m_progressCancelled = false;
        const auto before = materializr::snapshotBodies(*m_document);
        const auto t0 = std::chrono::steady_clock::now();
        // No card for work that finishes at once: the reporter only draws after
        // 300 ms. (It keeps answering Cancel either way.)
        task([this, t0, label](float f, const char* l) {
            if (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(300))
                return m_progressCancelled;
            // The task may name the step it is on ("Boolean 2 / 5"); without one the
            // card says what the user asked for.
            return renderProgressFrame(f, (l && *l) ? l : label.c_str());
        });
        for (int id : materializr::changedBodies(before, *m_document)) markBodyDirty(id);
        markDirty();
    });
}

bool Application::runWithMeshProgress(const char* label, const std::function<void()>& apply) {
    if (!m_document) return false;
    m_progressCancelled = false;              // -1 below does not reset the latch itself
    renderProgressFrame(-1.0f, label);
    struct PumpGuard {
        bool& flag;
        bool previous;
        ~PumpGuard() { flag = previous; }
    } guard{m_pumpMeshProgress, m_pumpMeshProgress};
    m_pumpMeshProgress = true;
    // Cancel here means "undo what you just did" (the callers do), so it may cut
    // the mesh work short instead of grinding through the whole batch.
    struct AbortGuard {
        bool& flag; bool previous;
        ~AbortGuard() { flag = previous; }
    } abortGuard{m_meshProgressAbortable, m_meshProgressAbortable};
    m_meshProgressAbortable = true;
    // Tessellate only what this edit added: bodies that already existed may
    // carry a mesh the pool's plain path must not touch (see queueHeavyImport).
    const auto before = m_document->getAllBodyIds();
    const std::set<int> beforeIds(before.begin(), before.end());
    apply();
    const bool cancelled = prewarmMeshPool([this, beforeIds]() {
        std::vector<int> ids;
        for (int id : m_document->getAllBodyIds())
            if (!beforeIds.count(id)) ids.push_back(id);
        return ids;
    }, label, "heavy-parmesh");
    // Cancelled: the caller takes the new bodies straight back out, so skip meshing
    // them and the rebuild that would follow (the freeze after Cancel).
    if (cancelled || m_progressCancelled) return true;
    rebuildMeshes();   // pool-meshed shapes are cheap here; the rest are pumped under the card
    m_meshesDirty = false;
    return m_progressCancelled;
}

void Application::updatePatternNow() {
    if (!m_patternActive || m_patternBodyId < 0) return;
    auto trackBodies = trackBodyChanges(); // marks what this edit changed

    // Retract the applied preview so the new parameters land on a clean
    // document. NOT a history undo: the preview never reaches History (see
    // LiveOpPreview for the three bugs that came of doing it that way), and
    // the SAME PatternOp instance is re-used, so its id-reuse pool keeps every
    // copy's body id stable across the whole gesture.
    m_patternPreview.retract(*m_document);
    if (m_patternCount < 2) {
        // Nothing to preview at count=1 (a pattern of 1 is just the source).
        return;
    }
    if (!m_patternPreview.op())
        m_patternPreview.hold(std::make_unique<PatternOp>(), *m_document);
    auto* op = static_cast<PatternOp*>(m_patternPreview.op());
    op->setBodies(m_patternBodyIds.empty() ? std::vector<int>{m_patternBodyId} : m_patternBodyIds);

    // Axis direction comes from the chosen world axis, or - when the user
    // picked a construction axis from the dropdown - from that axis's own
    // direction (and, for radial, its origin too, since the axis defines the
    // full rotation line).
    glm::vec3 axisDir = userAxisToWorldVec(m_patternAxisIdx);
    float originX = m_patternOriginX, originY = m_patternOriginY, originZ = m_patternOriginZ;
    if (m_patternAxisId >= 0) {
        if (const auto* a = m_document->getAxis(m_patternAxisId)) {
            axisDir = glm::vec3((float)a->direction.X(),
                                (float)a->direction.Y(),
                                (float)a->direction.Z());
            originX = (float)a->origin.X();
            originY = (float)a->origin.Y();
            originZ = (float)a->origin.Z();
        }
    }

    if (m_patternKind == PatternKind::Linear) {
        op->setType(PatternType::Linear);
        op->setCount(m_patternCount);
        op->setLinearSpacing(axisDir.x * m_patternDistance,
                             axisDir.y * m_patternDistance,
                             axisDir.z * m_patternDistance);
    } else {
        op->setType(PatternType::Radial);
        op->setCount(m_patternCount);
        op->setRadialAxis(axisDir.x, axisDir.y, axisDir.z);
        op->setRadialOrigin(originX, originY, originZ);
        op->setTotalAngle(m_patternAngle);
    }
    m_patternPreview.apply(*m_document);
}

void Application::commitPattern() {
    // A big preview rebuild still waiting for its turn must land before the op
    // is recorded, or the committed copy would be the previous parameters'.
    if (m_patternUpdateQueued) { m_patternUpdateQueued = false; updatePatternNow(); }
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    // The previewed instance IS the final op - record it without re-running
    // it. (It used to already BE a history step by this point, which is what
    // made the preview undoable mid-gesture.)
    m_patternPreview.commit(*m_history, *m_document);
    m_patternActive        = false;
    m_patternPickingOrigin = false;
    m_patternBodyId        = -1;
    m_patternBodyIds.clear();
}

void Application::cancelPattern() {
    m_patternUpdateQueued = false;   // a queued rebuild of a cancelled pattern does nothing
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    m_patternPreview.clear(*m_document);
    m_patternActive        = false;
    m_patternPickingOrigin = false;
    m_patternBodyId        = -1;
    m_patternBodyIds.clear();
}

// ─── Loft (interactive popup) ──────────────────────────────────────────────
//
// LoftPlugin walks the selection and, when 2+ distinct sketches are present,
// fires requestInteractiveOp(InteractiveOp::Loft). The main frame loop dispatches that to
// beginLoft(), which snapshots one profile section per selected sketch (the
// outer wire of each sketch's outermost region, in click order - that order
// is the skinning order) and opens the popup. updateLoft re-pushes a preview
// LoftOp each frame the user changes a toggle / flips / reorders a section,
// commitLoft leaves the final op on history, cancelLoft undoes the preview.

// The outermost closed region of a sketch (largest outer-wire bbox) plus its
// hole wires - shared by Loft and Boundary Fill. Concentric profiles decompose
// into multiple regions; taking the outermost keeps the holes as channels
// instead of grabbing the inner disk.
static TopoDS_Wire outermostRegionWire(materializr::Sketch* sk,
                                       std::vector<TopoDS_Wire>& holesOut,
                                       bool* fromRegionOut = nullptr) {
    return LoftOp::sectionFromSketch(sk, holesOut, fromRegionOut);
}

// The outer boundary of a face, as a loft section.
//
// A face already carries a real closed loop with real edges and real vertices,
// so this sidesteps the sketch region builder entirely. That matters: a section
// synthesised from spline-heavy sketch geometry can come out with corners that
// do not correspond between sections, which lofts into a self-intersecting
// solid (issue #83). Picking two faces gives ThruSections two clean loops.
//
// Inner wires come along as holes, so lofting between two ring-shaped faces
// still produces a tube.
static TopoDS_Wire faceSectionWire(const TopoDS_Shape& faceShape,
                                   std::vector<TopoDS_Wire>& holesOut) {
    holesOut.clear();
    if (faceShape.IsNull() || faceShape.ShapeType() != TopAbs_FACE) return {};
    const TopoDS_Face f = TopoDS::Face(faceShape);
    TopoDS_Wire outer;
    try {
        outer = BRepTools::OuterWire(f);
    } catch (...) { return {}; }
    if (outer.IsNull()) return {};
    for (TopExp_Explorer ex(f, TopAbs_WIRE); ex.More(); ex.Next()) {
        const TopoDS_Wire w = TopoDS::Wire(ex.Current());
        if (!w.IsSame(outer)) holesOut.push_back(w);
    }
    return outer;
}

void Application::beginLoft() {
    if (refuseMeshSelection("Loft")) return;
    if (!m_selection || !m_document) return;

    // Snapshot every distinct selected sketch, in click order - with three
    // ribs the loft runs first→last, so the order the user picked them in IS
    // the loft order (reorderable later in the panel).
    std::vector<int> sketchIds;
    auto addId = [&](int id) {
        if (id < 0) return;
        for (int x : sketchIds) if (x == id) return;
        sketchIds.push_back(id);
    };
    // Selected FACES are sections too, in click order alongside sketches.
    // Selected SketchCurves are guide/rail candidates (single edges from any sketch).
    std::vector<TopoDS_Shape> faceShapes;
    std::vector<int> faceBodyIds;
    std::vector<std::pair<int, int>> pickedCurves;
    for (const auto& e : m_selection->getSelection()) {
        if ((e.type == SelectionType::Sketch ||
             e.type == SelectionType::SketchRegion) && e.sketchId >= 0) {
            addId(e.sketchId);
        } else if (e.type == SelectionType::SketchCurve &&
                   e.sketchId >= 0 && e.subShapeIndex >= 0) {
            bool dup = false;
            for (const auto& c : pickedCurves)
                if (c.first == e.sketchId && c.second == e.subShapeIndex) { dup = true; break; }
            if (!dup) pickedCurves.push_back({e.sketchId, e.subShapeIndex});
        } else if (e.type == SelectionType::Face && !e.shape.IsNull() &&
                   e.shape.ShapeType() == TopAbs_FACE) {
            bool dup = false;
            for (const auto& f : faceShapes) if (f.IsSame(e.shape)) { dup = true; break; }
            if (!dup) { faceShapes.push_back(e.shape); faceBodyIds.push_back(e.bodyId); }
        }
    }
    {
        // What the selection actually held when Loft was pressed. Without this
        // a face selection that quietly fails is indistinguishable from one
        // that was never seen.
        int nSketch=0, nRegion=0, nCurve=0, nFace=0, nBody=0, nEdge=0, nOther=0;
        for (const auto& e : m_selection->getSelection()) {
            switch (e.type) {
                case SelectionType::Sketch:       ++nSketch; break;
                case SelectionType::SketchRegion: ++nRegion; break;
                case SelectionType::SketchCurve:  ++nCurve;  break;
                case SelectionType::Face:         ++nFace;   break;
                case SelectionType::Body:         ++nBody;   break;
                case SelectionType::Edge:         ++nEdge;   break;
                default:                          ++nOther;  break;
            }
        }
        std::fprintf(stderr,
            "[Loft] beginLoft: selection has %d sketch, %d region, %d curve, %d face, "
            "%d body, %d edge, %d other -> %zu sketch id(s), %zu curve(s), %zu face shape(s)\n",
            nSketch, nRegion, nCurve, nFace, nBody, nEdge, nOther,
            sketchIds.size(), pickedCurves.size(), faceShapes.size());
    }
    if (sketchIds.size() + faceShapes.size() + pickedCurves.size() < 2) {
        std::fprintf(stderr, "[Loft] beginLoft: fewer than 2 sections/curves, giving up.\n");
        return;
    }


    // Classify each sketch: a closed region = a SECTION; no closed region but
    // an open wire = a RAIL candidate (a side-silhouette curve). One section +
    // 1–2 rails = guided loft (base swept along the rails - the "pyramid with
    // rounded sides" shape a section stack can't express). Anything else =
    // plain N-section loft.
    m_loftSections.clear();
    m_loftRails.clear();
    m_loftRailsMode = false;
    int unusable = 0;
    // All sections faces of ONE body -> the loft can bridge into that body
    // (consume the faces, sew, one solid) instead of adding a separate body
    // that can never be unioned. See LoftOp::setBridge.
    m_loftBridgeBodyId = -1;
    m_loftBridgeFaces.clear();
    if (sketchIds.empty() && faceShapes.size() >= 2 && !faceBodyIds.empty()) {
        bool sameBody = faceBodyIds[0] >= 0;
        for (int id : faceBodyIds) if (id != faceBodyIds[0]) { sameBody = false; break; }
        if (sameBody) {
            m_loftBridgeBodyId = faceBodyIds[0];
            m_loftBridgeFaces = faceShapes;
        }
    }
    for (const TopoDS_Shape& fs : faceShapes) {
        LoftSection sec;
        sec.sketchId = -1;                  // a face section has no sketch
        sec.outer = faceSectionWire(fs, sec.holes);
        if (sec.outer.IsNull()) {
            std::fprintf(stderr, "[Loft] a selected face has no usable outer wire.\n");
            ++unusable;
            continue;
        }
        int n = 0;
        for (TopExp_Explorer ex(sec.outer, TopAbs_EDGE); ex.More(); ex.Next()) ++n;
        std::fprintf(stderr, "[Loft] face section: %d edges, %zu hole(s).\n",
                     n, sec.holes.size());
        m_loftSections.push_back(std::move(sec));
    }
    for (int id : sketchIds) {
        LoftSection sec;
        sec.sketchId = id;
        bool fromRegion = false;
        {
            auto sk = m_document->getSketch(id);
            sec.outer = outermostRegionWire(sk.get(), sec.holes, &fromRegion);
        }
        // "Closed" = the sketch produced a REGION. (Never trust TopoDS's
        // Closed() flag - it's builder-advisory and the region walker doesn't
        // set it, which mis-filed plain circles as open and refused the loft.)
        if (!sec.outer.IsNull() && fromRegion) {
            m_loftSections.push_back(std::move(sec));
            continue;
        }
        // No closed region - take the sketch's longest OPEN chain as a rail.
        // (buildWires() can't serve here: it prunes every non-cycle edge.)
        if (auto sk = m_document->getSketch(id)) {
            TopoDS_Wire open = sk->buildOpenWire();
            if (!open.IsNull()) {
                m_loftRails.push_back({id, -1, open});
                continue;
            }
        }
        std::fprintf(stderr, "[Loft] sketch %d has no usable geometry.\n", id);
        ++unusable;
    }
    for (const auto& [sid, cid] : pickedCurves) {
        if (auto sk = m_document->getSketch(sid)) {
            TopoDS_Wire cw = sk->buildCurveWire(cid);
            if (!cw.IsNull()) {
                m_loftRails.push_back({sid, cid, cw});
                continue;
            }
        }
        std::fprintf(stderr, "[Loft] sketch %d curve %d has no usable geometry.\n", sid, cid);
        ++unusable;
    }

    if (m_loftSections.size() == 1 && !m_loftRails.empty() &&
        m_loftRails.size() <= 2) {
        // Guided mode: the single closed profile is the base, the open
        // sketches / picked curves are its rails.
        if (auto sk = m_document->getSketch(m_loftSections[0].sketchId))
            m_loftBasePlane = sk->getPlane();
        m_loftRailsMode = true;
    } else if (m_loftSections.size() == 2 && !m_loftRails.empty()) {
        // 2-section loft guided by 1-2 open curves or picked sketch edges.
        if (m_loftRails.size() > 2) {
            showToast(materializr::tr("Using the first 2 guide curves (at most 2 guides supported)."));
            m_loftRails.resize(2);
        }
    } else if (m_loftSections.size() >= 2) {
        // Plain N-section loft (3+ sections do not use guide curves).
        if (!m_loftRails.empty())
            showToast(materializr::trFormat(
                "%d guide curve(s) ignored - guides apply to 1-profile or 2-profile lofts.",
                static_cast<int>(m_loftRails.size())));
        m_loftRails.clear();
    } else {
        const bool tooManyRails =
            m_loftSections.size() == 1 && m_loftRails.size() > 2;
        const int nClosed = static_cast<int>(m_loftSections.size());
        const int nOpen   = static_cast<int>(m_loftRails.size());
        m_loftSections.clear();
        m_loftRails.clear();
        showToast(tooManyRails
            ? std::string(materializr::tr("Guided loft takes at most two rail curves - "
                                          "deselect the extras."))
            : materializr::trFormat("Selected %d closed profile(s) + %d open curve(s). "
                                    "Loft needs 2+ closed profiles (sections), or 1-2 "
                                    "closed profiles + 1-2 guide curves.", nClosed, nOpen));
        return;
    }
    if (unusable > 0)
        showToast(materializr::trFormat("%d empty sketch(es) skipped.", static_cast<int>(unusable)));

    m_loftSolid = true;
    m_loftRuled = false;
    m_loftPickGuide = false;
    m_loftFailure.clear();
    m_loftPreview.clear(*m_document);
    m_loftActive = true;

    updateLoft();
}

void Application::updateLoft() {
    if (!m_loftActive || !m_history || !m_document) return;
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    if (m_loftRailsMode ? m_loftSections.empty() : m_loftSections.size() < 2)
        return;

    // Retract the applied preview so the new parameters land on a clean
    // document. NOT a history undo - the preview never reaches History, and
    // holding ONE instance keeps the lofted body's id stable while the user
    // flips and reorders sections (see LiveOpPreview).
    m_loftPreview.retract(*m_document);

    if (m_loftRailsMode) {
        // Rails mode is a DIFFERENT op class, so switching into it swaps the
        // held instance rather than re-syncing it.
        auto* held = dynamic_cast<GuidedLoftOp*>(m_loftPreview.op());
        if (!held) {
            m_loftPreview.hold(std::make_unique<GuidedLoftOp>(), *m_document);
            held = static_cast<GuidedLoftOp*>(m_loftPreview.op());
        }
        held->setBase(m_loftSections[0].outer, m_loftBasePlane);
        held->clearRails();
        for (const LoftRail& r : m_loftRails) held->addRail(r.wire, r.sketchId, r.curveId);
        held->setBaseSketch(m_loftSections[0].sketchId);
        held->setSolid(m_loftSolid);
        if (!m_loftPreview.apply(*m_document))
            showToast(materializr::tr("Guided loft failed - rails must rise away from the "
                                      "base profile's plane."));
        return;
    }

    auto* held = dynamic_cast<LoftOp*>(m_loftPreview.op());
    if (!held) {
        m_loftPreview.hold(std::make_unique<LoftOp>(), *m_document);
        held = static_cast<LoftOp*>(m_loftPreview.op());
    }
    LoftOp* op = held;
    op->clearProfiles();
    op->clearGuides();
    for (const LoftSection& sec : m_loftSections) {
        // Flip reverses the wire's vertex order so it pairs differently
        // against its neighbours - the standard remedy for the "apex pinch /
        // twist" output when start vertices are misaligned. Holes reverse
        // with it, so inner channels pair consistently.
        if (sec.reverse) {
            std::vector<TopoDS_Wire> holes;
            holes.reserve(sec.holes.size());
            for (const auto& h : sec.holes)
                holes.push_back(TopoDS::Wire(h.Reversed()));
            op->addProfile(TopoDS::Wire(sec.outer.Reversed()), holes, sec.sketchId, true);
        } else {
            op->addProfile(sec.outer, sec.holes, sec.sketchId, false);
        }
    }
    if (m_loftSections.size() == 2) {
        for (const LoftRail& r : m_loftRails)
            op->addGuide(r.wire, r.sketchId, r.curveId);
    }
    op->setSolid(m_loftSolid);
    op->setRuled(m_loftRuled);
    if (m_loftBridgeBodyId >= 0 && m_loftRails.empty())
        op->setBridge(m_loftBridgeBodyId, m_loftBridgeFaces);
    if (!m_loftPreview.apply(*m_document)) {
        m_loftFailure = m_loftRails.empty()
            ? materializr::tr("Loft failed - try flipping a section or toggling Ruled.")
            : materializr::tr("Guided loft failed - make sure guide curves connect the two end profiles.");
    } else {
        m_loftFailure.clear();
    }
}

void Application::commitLoft() {
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    // Record the already-applied instance without re-running it.
    m_loftPreview.commit(*m_history, *m_document);
    m_loftActive = false;
    m_loftSections.clear();
    m_loftRails.clear();
    m_loftRailsMode = false;
    m_loftPickGuide = false;
    m_loftFailure.clear();
}

// ─── Sweep (interactive popup) ──────────────────────────────────────────────
//
// SweepPlugin (in LoftPlugin.cpp) fires requestInteractiveOp(Sweep). beginSweep
// sorts the selected sketches into a closed PROFILE and a PATH: the closed one is
// the profile and the open one the path; with two closed sketches the first
// picked is the profile (Swap in the panel flips them). One SweepOp is then
// toggled against the document as the live preview, committed on Apply.

void Application::beginSweep() {
    if (refuseMeshSelection("Sweep")) return;
    if (!m_selection || !m_document) return;

    std::vector<std::pair<int, int>> sketchPicks; // (sketchId, curveId or -1)
    for (const auto& e : m_selection->getSelection()) {
        if ((e.type == SelectionType::Sketch ||
             e.type == SelectionType::SketchRegion ||
             e.type == SelectionType::SketchCurve) && e.sketchId >= 0) {
            const int cid = (e.type == SelectionType::SketchCurve) ? e.subShapeIndex : -1;
            const auto key = std::make_pair(e.sketchId, cid);
            if (std::find(sketchPicks.begin(), sketchPicks.end(), key) == sketchPicks.end())
                sketchPicks.push_back(key);
        }
    }
    if (sketchPicks.size() != 2) {
        showToast(materializr::tr("Sweep needs two sketches or curves: a profile and the "
                                  "path it follows. Ctrl-click both, then click Sweep."), 6.0);
        return;
    }
    // Closed = it has a region to sweep (or a closed curve wire); open = a wire path.
    auto isClosed = [&](const std::pair<int, int>& p) {
        auto sk = m_document->getSketch(p.first);
        if (!sk) return false;
        if (p.second >= 0) {
            const TopoDS_Wire w = sk->buildCurveWire(p.second);
            return !w.IsNull() && w.Closed() == Standard_True;
        }
        return !RevolveOp::profileFromSketch(*sk).IsNull();
    };
    auto isOpen = [&](const std::pair<int, int>& p) {
        auto sk = m_document->getSketch(p.first);
        if (!sk) return false;
        if (p.second >= 0) return !sk->buildCurveWire(p.second).IsNull();
        return !sk->buildOpenWire(true).IsNull();
    };
    auto profile = sketchPicks[0], path = sketchPicks[1];
    const bool c0 = isClosed(sketchPicks[0]), c1 = isClosed(sketchPicks[1]);
    if (c0 && !c1 && isOpen(sketchPicks[1])) { profile = sketchPicks[0]; path = sketchPicks[1]; }
    else if (c1 && !c0 && isOpen(sketchPicks[0])) { profile = sketchPicks[1]; path = sketchPicks[0]; }
    else if (!c0 && !c1 && (!isOpen(sketchPicks[0]) || !isOpen(sketchPicks[1]))) {
        showToast(materializr::tr("Sweep needs a closed profile or an open curve profile and a path."), 6.0);
        return;
    }
    m_sweepProfileSketch = profile.first;
    m_sweepProfileCurve = profile.second;
    m_sweepPathSketch = path.first;
    m_sweepPathCurve = path.second;
    m_sweepPerpendicular = true;
    m_sweepFailure.clear();
    m_sweepPreview.clear(*m_document);
    m_sweepActive = true;
    updateSweep();
}

void Application::updateSweep() {
    if (!m_sweepActive || !m_history || !m_document) return;
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    // Retract the applied preview so the new parameters land on a clean document.
    m_sweepPreview.retract(*m_document);
    auto* held = dynamic_cast<SweepOp*>(m_sweepPreview.op());
    if (!held) {
        m_sweepPreview.hold(std::make_unique<SweepOp>(), *m_document);
        held = static_cast<SweepOp*>(m_sweepPreview.op());
    }
    held->setSketchSources(m_sweepProfileSketch, m_sweepPathSketch,
                           m_sweepProfileCurve, m_sweepPathCurve);
    held->setKeepPerpendicular(m_sweepPerpendicular);
    if (!held->rebuildFromSketches(*m_document)) {
        m_sweepFailure = materializr::tr("The first sketch has to be a closed shape and the "
                                         "second an open curve (or another closed shape).");
        return;
    }
    if (m_sweepPreview.apply(*m_document)) m_sweepFailure.clear();
    else m_sweepFailure = held->lastFailure();
}

void Application::commitSweep() {
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    m_sweepPreview.commit(*m_history, *m_document);
    m_sweepActive = false;
    markDirty();
}

void Application::cancelSweep() {
    auto trackBodies = trackBodyChanges();
    m_sweepPreview.clear(*m_document);
    m_sweepActive = false;
    m_sweepFailure.clear();
}

// ─── Cascade: re-execute Extrudes that consumed a just-edited sketch ───────
//
// Triggered by SketchEditedEvent. Walks the live history forward and, for
// every enabled ExtrudeOp whose source sketch matches, rebuilds the profile
// from the current sketch state and re-runs execute() - which uses
// addOrPutBody under the hood, so the resulting body keeps the same id and
// the user sees its shape morph in place.
//
// Extrude, Push/Pull and Lathe steps are the ones re-derived from their sketch
// (rederiveSketchDrivenOps). Downstream ops (Fillet, Chamfer, Pattern,
// Mirror) reference faces / edges of the extruded body - when
// the body's topology shifts, those references go stale (the toponaming
// problem). Re-running them blindly would produce wrong-edge fillets or
// outright crashes. For the user's "edit a dimension and watch the prism
// follow" workflow this trade-off is fine: simple chains just work; chained
// workflows leave the downstream ops on the stale body and the user
// manually re-runs them.
const std::map<int, std::set<int>>& Application::sketchBodyLinks() const {
    // Memoized on the history revision - the Properties panel reads the link
    // hint every frame a body/sketch is selected, and this walk (dynamic_cast
    // + captureDiff per step, fresh map/set nodes) was running per frame.
    if (m_history && m_linkMapRevision == m_history->revision())
        return m_linkMapCache;
    if (!m_history) { m_linkMapCache.clear(); return m_linkMapCache; }
    m_linkMapRevision = m_history->revision();
    m_linkMapCache = materializr::computeSketchBodyLinks(*m_history);
    return m_linkMapCache;
}

bool Application::bodySafelyRederivable(int bodyId, int viaSketchId) const {
    if (!m_history) return false;
    int n = m_history->stepCount();
    for (int i = 0; i < n; ++i) {
        const Operation* op = m_history->getStep(i);
        if (!op || !op->isEnabled()) continue;
        OperationDiff d = op->captureDiff();
        bool touches = false;
        for (int c : d.created) if (c == bodyId) { touches = true; break; }
        if (!touches)
            for (const auto& [id, _] : d.modifiedBefore)
                if (id == bodyId) { touches = true; break; }
        if (!touches) continue;
        // The only op allowed to touch this body is its own sketch's extrude /
        // push-pull. Anything else (fillet, chamfer, boolean, a second feature,
        // a transform) means re-deriving at a new position would break - not safe.
        if (auto* ext = dynamic_cast<const ExtrudeOp*>(op)) {
            if (ext->getSketchId() == viaSketchId) continue;
        } else if (auto* pp = dynamic_cast<const PushPullOp*>(op)) {
            bool fromSketch = false;
            for (int t = 0; t < pp->targetCount(); ++t)
                if (pp->getSketchIdAt(t) == viaSketchId) { fromSketch = true; break; }
            if (fromSketch) continue;
        }
        return false;
    }
    return true;
}

void Application::relinkSketch(bool isBody, int id) {
    if (!m_document) return;
    std::vector<int> sketches;
    if (isBody) {
        const auto& links = sketchBodyLinks();
        for (const auto& [sid, bodies] : links)
            if (bodies.count(id)) sketches.push_back(sid);
    } else {
        sketches.push_back(id);
    }
    bool changed = false;
    for (int sid : sketches)
        if (auto sk = m_document->getSketch(sid); sk && sk->isDetachedFromBody()) {
            sk->setDetachedFromBody(false);
            changed = true;
        }
    if (changed) {
        markDirty();
        showToast(materializr::tr("Sketch re-linked - editing it will drive the body again."));
    }
}

std::string Application::linkHintFor(bool isBody, int id) const {
    if (!m_document) return "";
    const auto& links = sketchBodyLinks();
    auto nameList = [&](const std::set<int>& ids, bool bodies) {
        std::string s;
        for (int v : ids) {
            if (!s.empty()) s += ", ";
            s += bodies ? m_document->getBodyName(v) : m_document->getSketchName(v);
        }
        return s;
    };
    if (isBody) {
        std::set<int> live, detached;
        for (const auto& [sid, bodyIds] : links) {
            if (!bodyIds.count(id)) continue;
            auto sk = m_document->getSketch(sid);
            (sk && sk->isDetachedFromBody() ? detached : live).insert(sid);
        }
        if (live.empty() && detached.empty()) return "";
        if (!live.empty())
            return std::string(materializr::tr("Built from ")) + nameList(live, false) +
                   materializr::tr(" - editing it updates this body.");
        return std::string(materializr::tr("Detached from ")) + nameList(detached, false) +
               materializr::tr(" - moved independently; sketch edits won't update this body.");
    }
    // Sketch: what body it drives + whether it's detached.
    auto it = links.find(id);
    if (it == links.end() || it->second.empty()) return "";
    auto sk = m_document->getSketch(id);
    std::string bodies = nameList(it->second, true);
    if (sk && sk->isDetachedFromBody())
        return std::string(materializr::tr("Detached - moved independently; edits won't update ")) +
               bodies + ".";
    return std::string(materializr::tr("Drives ")) + bodies +
           materializr::tr(" - editing this sketch updates it.");
}

// A completed cascade (nothing deferred, nothing rolled back for being over budget)
// means the model now matches the active sketch as it stands.
bool Application::cascadeFromSketchEdit(int sketchId, double budgetMs, bool resync) {
    std::optional<History::FollowGuard> follows;   // the sketch edit is the change, not this
    if (m_history) follows.emplace(*m_history);
    const bool done = cascadeFromSketchEditImpl(sketchId, budgetMs, resync);
    if (done && m_inSketchMode && m_activeSketch && sketchId == m_activeSketchId)
        markSketchSynced();
    return done;
}

// Dragging every line of Sketch 1 to a new place rebuilds the body there, but a
// sketch drawn on that body (Sketch 2, with a pocket cut from it) used to stay
// put: its features then missed, failed to follow and were switched off. When the
// step just recorded was a rigid move of the whole sketch, the sketches on its
// body take the same motion, stored on the step itself so Undo / Redo and any
// replay carry them with it. Anything else (a resize, one dragged point, a new
// line) leaves them alone - there is no obvious place for them to go.
void Application::carryHostedSketchesWithEdit(int sketchId) {
    if (sketchId < 0 || !m_history || !m_document) return;
    const int top = m_history->currentStep();
    if (top < 0) return;
    auto* se = dynamic_cast<SketchEditOp*>(const_cast<Operation*>(m_history->getStep(top)));
    if (!se || se->followersAnalyzed()) return;
    se->setFollowersAnalyzed(true);
    if (materializr::sketchIdForCascade(se, *m_document) != sketchId) return;
    auto sk = m_document->getSketch(sketchId);
    if (!sk || sk->isDetachedFromBody()) return;
    if (!se->getBeforeSnapshot() || !se->getAfterSnapshot()) return;
    gp_Trsf world;
    if (!materializr::sketchRigidMotion(*se->getBeforeSnapshot(), *se->getAfterSnapshot(), world))
        return;
    for (int f : materializr::hostedFollowerSketches(sketchBodyLinks(), *m_history,
                                                     *m_document, sketchId)) {
        auto fs = m_document->getSketch(f);
        if (!fs) continue;
        gp_Pln moved = fs->getPlane();
        moved.Transform(world);
        se->addFollowerMove(f, fs->getPlane(), moved);
        fs->setPlane(moved);
    }
    if (!se->followerMoves().empty()) markDirty();
}

bool Application::cascadeFromSketchEditImpl(int sketchId, double budgetMs, bool resync) {
    if (sketchId < 0 || !m_history || !m_document) return true;
    // A detached sketch has been deliberately broken out of unison with its
    // body (moved on its own in 3D) - editing it must NOT retro-drive the body.
    if (auto sk = m_document->getSketch(sketchId); sk && sk->isDetachedFromBody())
        return true;
    const auto cascadeStart = std::chrono::steady_clock::now();
    // Re-derive the profile of every APPLIED sketch-sourced extrude / push-pull
    // that references the edited sketch, and remember the EARLIEST such step.
    // We do NOT execute them in isolation here - that used to overwrite the body
    // with just the bare extrude, discarding everything downstream (hollows,
    // fillets) and leaving a "cube with N holes". Instead we replay the whole
    // chain from the earliest affected step below. Steps above the undo tip are
    // excluded (see rederiveSketchDrivenOps): replaying "from" one would roll
    // the tip forward through everything just undone.
    //
    // Steps an earlier cascade switched off (it couldn't follow a sketch edit)
    // get another chance first: the edit that broke them may since have been
    // undone or corrected. They ride along as "reviving" - enabled but not
    // applied yet - and go back to suspended if they still can't follow.
    //
    // Sketches drawn on a body this sketch drives ride in the same replay: they
    // travel with it when it is moved (SketchTransformOp followers), so the
    // features built from THEM have to re-read their sketches too - replaying
    // them with the profile of the old position cut the wrong place, failed,
    // and got switched off (issue #185). Rebuilding a profile from an untouched
    // sketch is a no-op, so an ordinary edit of the host sketch pays nothing.
    std::vector<int> group{sketchId};
    for (int f : materializr::hostedFollowerSketches(sketchBodyLinks(), *m_history, *m_document, sketchId))
        group.push_back(f);
    std::vector<int> reviving;
    for (int sid : group)
        for (int i : materializr::reviveSuspendedFor(*m_history, sid)) reviving.push_back(i);
    std::sort(reviving.begin(), reviving.end());
    reviving.erase(std::unique(reviving.begin(), reviving.end()), reviving.end());
    int matched = 0;
    int earliest = -1;
    for (int sid : group) {
        int m = 0;
        const int e = materializr::rederiveSketchDrivenOps(*m_history, *m_document, sid, &m);
        matched += m;
        if (e >= 0 && (earliest < 0 || e < earliest)) earliest = e;
    }
    if (!reviving.empty() && (earliest < 0 || reviving.front() < earliest))
        earliest = reviving.front();
    if (earliest < 0) {
        std::fprintf(stderr, "[Cascade] sketchId=%d: %d matched, none re-derivable\n",
                     sketchId, matched);
        if (matched > 0 && !resync) {
            // A body IS driven by this sketch, but its profile couldn't be
            // re-derived from the new geometry - tell the user instead of
            // silently leaving the sketch changed and the body stale.
            showToast(materializr::tr("Updated the sketch, but the body built from it couldn't "
                                      "rebuild from the new shape - the model is unchanged."));
        }
        // matched == 0: nothing in the model is built from this sketch (e.g.
        // editing a freshly-duplicated sketch before it's extruded). That's the
        // normal case while sketching - stay silent, just refresh.
        return true;
    }

    // Replay the chain from the earliest re-derived op forward, TRANSACTIONALLY:
    // the new profiles take effect and ALL downstream ops re-run on the updated
    // geometry. If any can't follow (e.g. a fillet whose edge no longer exists
    // after the change), the entire model is restored - never half-built.
    //
    // Snapshot every body's shape BEFORE the replay so we can re-tessellate
    // ONLY the bodies it actually changes - not the whole scene. On a multi-
    // body project a sketch edit touching one body would otherwise re-mesh
    // every body, which is the dominant cost on a tablet. A re-executed op
    // hands its bodies a fresh TShape, so IsEqual cleanly separates changed
    // bodies from untouched ones; created/removed ids are covered below.
    std::map<int, TopoDS_Shape> beforeBodies;
    for (int id : m_document->getAllBodyIds())
        beforeBodies[id] = m_document->getBody(id);

    // Pin the edited sketch's FINAL state for the replay: re-executing the
    // chain rolls the live sketch back through its SketchEditOp snapshots, so
    // mid-replay it holds a STALE state - while the extrude below was rebuilt
    // from the final one. A fillet/chamfer re-finding its edges from "the
    // sketch the user just edited" (generative anchors) must read the final
    // state or it looks for the old geometry and fails every time.
    // (Pinned again before each try below: a move of the body carries them along.)
    const auto replay = [&](const std::set<int>* skip) {
        materializr::pinSketchesForReplay(*m_history, *m_document, group, earliest);
        return m_history->editStep(earliest, *m_document, /*transactional=*/true, skip);
    };

    // In-sketch budget: History checks it between replayed steps, and the ops
    // that run long booleans (push/pull, lathe) poll it from inside the kernel
    // through their progress reporter, so one slow cut can't hold the window
    // for its whole run either. Over budget, the replay rolls back untouched.
    std::vector<std::pair<Operation*, std::function<bool(float, const char*)>>> budgeted;
    if (budgetMs > 0.0) {
        auto over = [cascadeStart, budgetMs]() {
            return std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - cascadeStart).count() > budgetMs;
        };
        m_history->setEditAbort(over);
        for (int i = earliest; i <= m_history->currentStep(); ++i) {
            Operation* op = const_cast<Operation*>(m_history->getStep(i));
            if (!op || !op->isEnabled()) continue;
            budgeted.emplace_back(op, op->progressReporter());
            op->setProgressReporter([over](float, const char*) { return over(); });
        }
    }
    auto endBudget = [&]() {
        if (budgetMs <= 0.0) return;
        m_history->setEditAbort({});
        for (auto& [op, prev] : budgeted) op->setProgressReporter(std::move(prev));
    };

    bool ok = replay(nullptr);
    if (!ok && m_history->lastEditAborted()) {
        endBudget();
        m_document->clearCascadeSketchOverrides();
        materializr::settleRevived(*m_history, reviving, false);
        std::fprintf(stderr, "[Cascade] sketchId=%d replay from step %d: over the %.0f ms "
                     "budget - deferred to sketch Finish\n", sketchId, earliest, budgetMs);
        // Rolled back: no body changed, nothing to remesh.
        return false;
    }
    // A step that can't follow the change (its geometry no longer exists on
    // the re-derived body) used to revert the WHOLE edit behind a message
    // that guessed at the culprit. Instead: skip the failing step during the
    // transactional replay retry and commit its disabled flag only once a
    // retry succeeds (#53, #257). Never call setStepEnabled() live inside the
    // retry loop: that runs non-transactional replays over the document and
    // leaks duplicate bodies if a later retry fails or aborts over budget.
    // Bounded - if several steps fail we stop rather than gut the history.
    std::vector<int> disabledSteps;
    std::set<int> skipSteps;
    while (!ok && !resync && m_history->lastEditFailStep() >= 0 &&
           disabledSteps.size() < 8) {
        const int bad = m_history->lastEditFailStep();
        Operation* op = const_cast<Operation*>(m_history->getStep(bad));
        if (!op) break;
        if (op->isReviving()) {
            // A retry that still can't follow: it was never applied, so just
            // put it back to suspended - quietly, the user was told already.
            std::fprintf(stderr, "[Cascade] step %d (%s) still can't follow; staying "
                         "suspended\n", bad, op->name().c_str());
            op->setReviving(false);
            op->setEnabled(false);
        } else {
            if (!skipSteps.insert(bad).second) break;
            std::fprintf(stderr, "[Cascade] disabling step %d (%s) and retrying\n",
                         bad, op->name().c_str());
            disabledSteps.push_back(bad);
        }
        ok = replay(&skipSteps);
    }
    endBudget();
    if (!ok && m_history->lastEditAborted()) {
        m_document->clearCascadeSketchOverrides();
        materializr::settleRevived(*m_history, reviving, false);
        std::fprintf(stderr, "[Cascade] sketchId=%d replay from step %d: over the %.0f ms "
                     "budget during retry - deferred to sketch Finish\n", sketchId, earliest, budgetMs);
        return false;
    }
    // Before committing skipped steps below: steps still reviving were never
    // applied, so they must be off again when the replay failed.
    const int revivedCount = materializr::settleRevived(*m_history, reviving, ok);
    if (ok) {
        // The winning replay already undid these steps in rollback and skipped
        // them on forward replay - now commit their disabled + suspended flags.
        for (int i : disabledSteps) {
            if (Operation* op = const_cast<Operation*>(m_history->getStep(i))) {
                op->setEnabled(false);
                op->setCascadeSuspended(true);
            }
        }
    } else {
        // Still failing - editStep already rolled back cleanly to the exact
        // pre-cascade document and op state; nothing was disabled.
        disabledSteps.clear();
    }
    m_document->clearCascadeSketchOverrides();
    std::fprintf(stderr, "[Cascade] sketchId=%d replay from step %d: %s\n",
                 sketchId, earliest, ok ? "applied" : "reverted");
    if (resync) {
        // Silent: the caller compares the bodies and reports.
    } else if (!ok) {
        const Operation* culprit = m_history->lastEditFailStep() >= 0
            ? m_history->getStep(m_history->lastEditFailStep()) : nullptr;
        showToast(culprit
            ? materializr::trFormat("Couldn't update the model for that sketch change - a "
                                    "downstream feature (step %d: %s) couldn't follow it, so "
                                    "the model was left unchanged.",
                                    m_history->lastEditFailStep() + 1, culprit->description())
            : std::string(materializr::tr("Couldn't update the model for that sketch change - a "
                                          "downstream feature couldn't follow it, so "
                                          "the model was left unchanged.")));
    } else if (revivedCount > 0 && disabledSteps.empty()) {
        showToast(materializr::tr("Restored the features an earlier sketch change had "
                                  "switched off."), 6.0);
    } else if (!disabledSteps.empty()) {
        std::string names;
        for (size_t i = 0; i < disabledSteps.size(); ++i) {
            const Operation* op = m_history->getStep(disabledSteps[i]);
            names += (i ? ", " : "") +
                     materializr::trFormat("step %d", static_cast<int>(disabledSteps[i] + 1)) +
                     (op ? " (" + op->description() + ")" : "");
        }
        showToast(materializr::trFormat(
            "Model updated - but %s couldn't follow the change and was DISABLED. Its "
            "edge/face picks no longer exist on the new shape - delete it and re-apply "
            "the feature (re-enabling would retry the old picks).", names), 9.0);
    }

    // Partial remesh: mark only bodies whose shape changed, plus any that were
    // created or removed. On a failed (reverted) replay every body is restored
    // to its snapshot TShape, so nothing is marked - no needless remesh at all.
    std::set<int> nowIds;
    for (int id : m_document->getAllBodyIds()) {
        nowIds.insert(id);
        auto it = beforeBodies.find(id);
        if (it == beforeBodies.end() ||
            !it->second.IsEqual(m_document->getBody(id)))
            m_dirtyBodyIds.insert(id);            // changed or newly created
    }
    for (const auto& [id, shp] : beforeBodies)
        if (!nowIds.count(id)) m_dirtyBodyIds.insert(id); // removed → mesh cleared
    m_lastCascadeMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - cascadeStart).count();
    return true;
}

void Application::resyncModelToSketches(bool manual) {
    if (!m_document || !m_history) return;
    std::vector<int> sketches;
    for (const auto& [sid, bodies] : sketchBodyLinks())
        if (!bodies.empty() && m_document->getSketch(sid)) sketches.push_back(sid);
    if (sketches.empty()) {
        if (manual)
            showToast(materializr::tr("No feature is built from a sketch, so there is nothing to update."), 4.0);
        return;
    }
    Document* doc = m_document;
    m_deferredHeavy.queue([this, doc, sketches = std::move(sketches), manual]() {
        if (doc != m_document) return;   // the user moved to another tab first
        renderProgressFrame(-1.0f, materializr::tr("Updating the model..."));
        auto volumeOf = [](const TopoDS_Shape& s) {
            try { GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }
            catch (...) { return 0.0; }
        };
        std::map<int, double> before;
        for (int id : m_document->getAllBodyIds()) before[id] = volumeOf(m_document->getBody(id));
        for (int sid : sketches)
            if (m_document->getSketch(sid)) cascadeFromSketchEdit(sid, -1.0, /*resync=*/true);
        // A replay hands every body a fresh shape, so shapes cannot say whether
        // anything changed; volumes can.
        int changed = 0;
        std::set<int> now;
        for (int id : m_document->getAllBodyIds()) {
            now.insert(id);
            auto it = before.find(id);
            if (it == before.end()) { ++changed; continue; }
            const double v = volumeOf(m_document->getBody(id));
            if (std::abs(v - it->second) > 1e-6 * std::max(1.0, std::abs(it->second))) ++changed;
        }
        for (const auto& [id, v] : before) if (!now.count(id)) ++changed;
        if (changed > 0) {
            markDirty();
            showToast(materializr::trFormat("Updated %d body(ies) to match their sketches - this "
                                            "project was saved while they were out of step.", changed), 9.0);
        } else if (manual) {
            showToast(materializr::tr("The model already matches its sketches."), 4.0);
        }
    });
}

void Application::cancelLoft() {
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    m_loftPreview.clear(*m_document);
    m_loftActive = false;
    m_loftSections.clear();
    m_loftRails.clear();
    m_loftRailsMode = false;
    m_loftPickGuide = false;
    m_loftFailure.clear();
}


// ─── Boundary Fill (interactive popup) ──────────────────────────────────────
//
// BoundaryFillPlugin fires requestInteractiveOp(InteractiveOp::BoundaryFill) with 2+
// closed sketches selected. Same live-preview scaffolding as Loft: one
// BoundaryFillOp is pushed as the preview, re-pushed on toggle, committed on
// Apply, undone on Cancel.

void Application::beginBoundaryFill() {
    if (refuseMeshSelection("Boundary Fill")) return;
    if (!m_selection || !m_document) return;

    std::vector<int> sketchIds;
    auto addId = [&](int id) {
        if (id < 0) return;
        for (int x : sketchIds) if (x == id) return;
        sketchIds.push_back(id);
    };
    for (const auto& e : m_selection->getSelection()) {
        if ((e.type == SelectionType::Sketch ||
             e.type == SelectionType::SketchRegion) && e.sketchId >= 0) {
            addId(e.sketchId);
        }
    }

    m_bfillProfiles.clear();
    for (int id : sketchIds) {
        auto sk = m_document->getSketch(id);
        if (!sk) continue;
        BFillProfile prof;
        prof.sketchId = id;
        bool fromRegion = false;
        prof.outer = outermostRegionWire(sk.get(), prof.holes, &fromRegion);
        if (prof.outer.IsNull() || !fromRegion) {
            std::fprintf(stderr,
                "[BoundaryFill] sketch %d has no closed region - skipped.\n", id);
            continue;
        }
        prof.plane = sk->getPlane();
        m_bfillProfiles.push_back(std::move(prof));
    }
    if (m_bfillProfiles.size() < 2) {
        m_bfillProfiles.clear();
        showToast(materializr::tr("Boundary Fill needs at least two sketches with a closed "
                                  "region (e.g. top + front + side silhouettes)."));
        return;
    }

    m_bfillPreview.clear(*m_document);
    m_bfillActive = true;
    updateBoundaryFill();
}

void Application::updateBoundaryFill() {
    if (!m_bfillActive || !m_history || !m_document) return;
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    if (m_bfillProfiles.size() < 2) return;

    // Retract the applied preview, re-sync the SAME instance, re-execute.
    // History sees nothing until commit - see LiveOpPreview for the three
    // bugs the old push-a-real-step-per-frame version carried.
    m_bfillPreview.retract(*m_document);
    if (!m_bfillPreview.op())
        m_bfillPreview.hold(std::make_unique<BoundaryFillOp>(), *m_document);
    auto* op = static_cast<BoundaryFillOp*>(m_bfillPreview.op());
    op->clearProfiles();
    for (const BFillProfile& p : m_bfillProfiles)
        op->addProfile(p.outer, p.holes, p.plane);
    if (!m_bfillPreview.apply(*m_document))
        showToast(materializr::tr("Boundary Fill: the silhouettes don't enclose a common "
                                  "volume - make sure they overlap in space."));
}

void Application::commitBoundaryFill() {
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    m_bfillPreview.commit(*m_history, *m_document);   // record the applied instance as-is
    m_bfillActive = false;
    m_bfillProfiles.clear();
}

void Application::cancelBoundaryFill() {
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    m_bfillPreview.clear(*m_document);
    m_bfillActive = false;
    m_bfillProfiles.clear();
}

// ─── Patch (interactive popup) ──────────────────────────────────────────────
//
// PatchPlugin fires requestInteractiveOp(InteractiveOp::Patch) with edges
// selected. Same live-preview scaffolding as Loft and Boundary Fill: one
// PatchOp is held against the document, re-synced on every parameter change,
// committed on Apply, undone on Cancel.
//
// The op wants a body id so it can find each boundary edge's neighbouring face
// (the thing tangency is measured against) and so it can sew the finished patch
// back in. Edges from two different bodies have no single such body, so the
// patch is fitted as a standalone surface instead - which is the honest answer
// for geometry that bridges a gap rather than filling one.

void Application::beginPatch() {
    if (refuseMeshSelection("Patch")) return;
    if (!m_selection || !m_document) return;

    m_patchEdges.clear();
    m_patchSupports.clear();
    m_patchBodyId = -1;

    bool oneBody = true;
    for (const auto& e : m_selection->getSelection()) {
        if (e.shape.IsNull()) continue;
        if (e.type == SelectionType::Edge && e.shape.ShapeType() == TopAbs_EDGE) {
            bool dup = false;
            for (const auto& have : m_patchEdges)
                if (have.IsSame(e.shape)) { dup = true; break; }
            if (dup) continue;
            m_patchEdges.push_back(TopoDS::Edge(e.shape));
            if (e.bodyId >= 0) {
                if (m_patchBodyId < 0) m_patchBodyId = e.bodyId;
                else if (m_patchBodyId != e.bodyId) oneBody = false;
            }
        } else if (e.type == SelectionType::Face &&
                   e.shape.ShapeType() == TopAbs_FACE) {
            m_patchSupports.push_back(TopoDS::Face(e.shape));
        }
    }

    if (m_patchEdges.empty()) {
        showToast(materializr::tr("Patch needs the edges around the opening - Ctrl-click each "
                                  "one, then click Patch."));
        return;
    }
    // Edges spanning two bodies: keep them, drop the heal target. The fit still
    // works; it just can't sew into a body that only owns half the boundary.
    if (!oneBody) m_patchBodyId = -1;

    m_patchPreview.clear(*m_document);
    m_patchParams = PatchParams{};
    m_patchShowAdvanced = false;
    m_patchActive = true;
    updatePatch();
}

void Application::updatePatch() {
    if (!m_patchActive || !m_history || !m_document) return;
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    if (m_patchEdges.empty()) return;

    // Retract the applied preview, re-sync the SAME instance, re-execute -
    // History sees nothing until commit. See LiveOpPreview.
    m_patchPreview.retract(*m_document);
    if (!m_patchPreview.op())
        m_patchPreview.hold(std::make_unique<PatchOp>(), *m_document);
    auto* op = static_cast<PatchOp*>(m_patchPreview.op());

    op->setBody(m_patchBodyId);
    op->setEdges(m_patchEdges);
    op->setSupportFaces(m_patchSupports);
    op->setContinuity(static_cast<PatchOp::Continuity>(m_patchParams.continuity));

    PatchOp::Solver s;
    s.degree      = m_patchParams.degree;
    s.nbPtsOnCur  = m_patchParams.nbPtsOnCur;
    s.nbIter      = m_patchParams.nbIter;
    s.anisotropic = m_patchParams.anisotropic;
    s.tol3d       = m_patchParams.tol3d;
    s.tolAng      = m_patchParams.tolAng;
    s.tolCurv     = m_patchParams.tolCurv;
    s.maxDeg      = m_patchParams.maxDeg;
    s.maxSegments = m_patchParams.maxSegments;
    op->setSolver(s);

    if (!m_patchPreview.apply(*m_document))
        showToast(materializr::tr("Patch: no surface fits these edges. They need to form one "
                                  "closed ring around the opening."));
}

void Application::commitPatch() {
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    m_patchPreview.commit(*m_history, *m_document);   // record the applied instance as-is
    m_patchActive = false;
    m_patchEdges.clear();
    m_patchSupports.clear();
}

void Application::cancelPatch() {
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    m_patchPreview.clear(*m_document);
    m_patchActive = false;
    m_patchEdges.clear();
    m_patchSupports.clear();
}

// ─── Sew (one-shot) ─────────────────────────────────────────────────────────

void Application::beginSew() {
    if (refuseMeshSelection("Sew")) return;
    if (!m_selection || !m_document || !m_history) return;
    auto trackBodies = trackBodyChanges(); // marks what this edit changed

    std::vector<int> ids;
    for (const auto& e : m_selection->getSelection()) {
        if (e.bodyId < 0) continue;
        bool dup = false;
        for (int x : ids) if (x == e.bodyId) { dup = true; break; }
        if (!dup) ids.push_back(e.bodyId);
    }
    if (ids.empty()) {
        showToast(materializr::tr("Sew needs the surfaces selected - pick the bodies to stitch "
                                  "together, then click Sew."));
        return;
    }

    auto op = std::make_unique<SewOp>();
    op->setBodies(ids);
    SewOp* raw = op.get();
    if (!m_history->pushOperation(std::move(op), *m_document)) {
        showToast(materializr::tr("Sew: those surfaces wouldn't join - they may not touch "
                                  "anywhere, or there was nothing to stitch."));
        return;
    }

    // Report what it managed, not that it ran. "Closed" and "still open" are
    // different outcomes and the second one is actionable - the edge count is
    // how many gaps are left to patch.
    if (raw->madeSolid()) {
        showToast(materializr::trFormat("Sewed %d faces into a solid.", raw->facesSewn()));
    } else {
        showToast(materializr::trFormat(
            "Sewed %d faces, but %d edge(s) are still open - it isn't a solid yet.",
            raw->facesSewn(), raw->freeEdgesLeft()));
    }
    // The consumed bodies are gone; a selection naming them would resolve to
    // nothing.
    m_selection->clear();
}

// ─── Construction Plane (interactive popup) ────────────────────────────────
//
// Same architecture as Loft: ConstructionPlanePlugin fires a plain
// requestInteractiveOp(InteractiveOp::ConstructionPlane). Application reads the current
// selection (a planar face unlocks the "Parallel to face" option), opens a
// live-previewed popup with XY/XZ/YZ + offset, then commits a single
// ConstructionPlaneOp on Apply or undoes the preview on Cancel.

void Application::beginConstructionPlane() {
    if (!m_history || !m_document) return;

    m_planeOpHaveFace = false;
    if (m_selection) {
        for (const auto& e : m_selection->getSelection()) {
            if (e.type == SelectionType::Face && !e.shape.IsNull() &&
                e.shape.ShapeType() == TopAbs_FACE) {
                try {
                    TopoDS_Face f = TopoDS::Face(e.shape);
                    Handle(Geom_Surface) surf = BRep_Tool::Surface(f);
                    if (!surf.IsNull() && surf->IsKind(STANDARD_TYPE(Geom_Plane))) {
                        m_planeOpBaseFace = Handle(Geom_Plane)::DownCast(surf)->Pln();
                        m_planeOpHaveFace = true;
                        break;
                    }
                } catch (...) {}
            }
        }
    }

    // Gather inputs for the derived modes (Midplane / Normal-to-Axis /
    // Tangent-to-Cylinder) from the selection in one pass.
    m_planeOpHaveTwoPlanes = false;
    m_planeOpHaveAxis = false;
    m_planeOpHaveCylinder = false;
    m_planeOpHavePoint = false;
    {
        std::vector<gp_Pln> planarPlanes;        // planar faces + construction planes
        std::vector<gp_Ax1> axes;                // construction axes + straight edges
        struct CylInfo { gp_Ax1 axis; double radius; };
        std::vector<CylInfo> cylinders;
        std::vector<gp_Pnt> vertices;
        if (m_selection) {
            for (const auto& e : m_selection->getSelection()) {
                if (e.type == SelectionType::Plane && e.planeId >= 0) {
                    if (const auto* pe = m_document->getPlane(e.planeId))
                        planarPlanes.push_back(pe->plane);
                    continue;
                }
                if (e.type == SelectionType::Axis && e.axisId >= 0) {
                    if (const auto* a = m_document->getAxis(e.axisId))
                        axes.emplace_back(a->origin, a->direction);
                    continue;
                }
                if (e.shape.IsNull()) continue;
                try {
                    if (e.type == SelectionType::Face && e.shape.ShapeType() == TopAbs_FACE) {
                        Handle(Geom_Surface) s = BRep_Tool::Surface(TopoDS::Face(e.shape));
                        if (!s.IsNull() && s->IsKind(STANDARD_TYPE(Geom_Plane))) {
                            planarPlanes.push_back(Handle(Geom_Plane)::DownCast(s)->Pln());
                        } else {
                            Handle(Geom_CylindricalSurface) cyl =
                                Handle(Geom_CylindricalSurface)::DownCast(s);
                            if (!cyl.IsNull())
                                cylinders.push_back({gp_Ax1(cyl->Cylinder().Position().Location(),
                                                            cyl->Cylinder().Position().Direction()),
                                                     cyl->Cylinder().Radius()});
                        }
                    } else if (e.type == SelectionType::Edge) {
                        BRepAdaptor_Curve adaptor(TopoDS::Edge(e.shape));
                        if (adaptor.GetType() == GeomAbs_Line)
                            axes.push_back(adaptor.Line().Position());
                    } else if (e.type == SelectionType::Vertex) {
                        vertices.push_back(BRep_Tool::Pnt(TopoDS::Vertex(e.shape)));
                    }
                } catch (...) {}
            }
        }

        if (!vertices.empty()) {
            m_planeOpHavePoint = true;
            m_planeOpPoint = vertices[0];
        }
        if (planarPlanes.size() >= 2) {
            m_planeOpHaveTwoPlanes = true;
            m_planeOpPlaneA = planarPlanes[0];
            m_planeOpPlaneB = planarPlanes[1];
        }
        if (!axes.empty()) {
            m_planeOpHaveAxis = true;
            m_planeOpAxis = axes[0];
            m_planeOpAxisPoint = vertices.empty() ? axes[0].Location() : vertices[0];
        }
        if (!cylinders.empty()) {
            m_planeOpHaveCylinder = true;
            m_planeOpCylAxis = cylinders[0].axis;
            m_planeOpCylRadius = cylinders[0].radius;
            // Side reference for the tangent: radial toward a selected vertex,
            // else a second plane's normal, else world +X.
            if (!vertices.empty()) {
                gp_Vec v(m_planeOpCylAxis.Location(), vertices[0]);
                m_planeOpCylRefDir = (v.Magnitude() > 1e-9) ? gp_Dir(v) : gp_Dir(1, 0, 0);
            } else if (!planarPlanes.empty()) {
                m_planeOpCylRefDir = planarPlanes[0].Axis().Direction();
            } else {
                m_planeOpCylRefDir = gp_Dir(1, 0, 0);
            }
        }
    }

    // A cylindrical face also yields an axis (its centreline), so the
    // Normal-to-Axis mode can build a cross-section plane perpendicular to
    // the cylinder without a separate construction axis. Only fill it in when
    // no explicit axis/edge was selected.
    if (!m_planeOpHaveAxis && m_planeOpHaveCylinder) {
        m_planeOpHaveAxis = true;
        m_planeOpAxis = m_planeOpCylAxis;
        m_planeOpAxisPoint = m_planeOpCylAxis.Location();
    }

    // Pick the most likely mode from what's selected so the common "select
    // geometry, click the button" flow lands ready-to-go: two planes →
    // Midplane; a planar face → Parallel-to-face; a cylinder → Tangent;
    // an axis/edge → Normal-to-axis; nothing relevant → XY.
    if      (m_planeOpHaveTwoPlanes) m_planeOpKindIdx = 4;  // 2 faces → midplane intent
    else if (m_planeOpHaveFace)      m_planeOpKindIdx = 3;
    else if (m_planeOpHaveCylinder)  m_planeOpKindIdx = 6;  // cylinder → tangent default
    else if (m_planeOpHaveAxis)      m_planeOpKindIdx = 5;
    else                             m_planeOpKindIdx = 0;
    m_planeOpOffset = 0.0;
    materializr::formatLengthDigits(m_planeOpOffsetBuf, sizeof(m_planeOpOffsetBuf), m_planeOpOffset);
    m_planeOpPreview.clear(*m_document);
    m_planeOpHasGizmoDelta = false;
    m_planeOpActive = true;

    updateConstructionPlane();
}

void Application::beginConstructionPlaneMode(int kindIdx) {
    // Open the plane popup (captures selection, pushes a default preview) then
    // force the explicitly-requested mode. The sidebar only offers a mode when
    // its inputs are present, so the override is always valid.
    beginConstructionPlane();
    if (!m_planeOpActive) return;
    m_planeOpKindIdx = kindIdx;
    updateConstructionPlane();
}

void Application::updateConstructionPlane() {
    if (!m_planeOpActive || !m_history || !m_document) return;

    // Retract the applied preview before building the next one. The op is
    // rebuilt per frame (its parameters vary by kind, not by setter), but it
    // never reaches History until commit - see LiveOpPreview.
    m_planeOpPreview.retract(*m_document);

    auto op = std::make_unique<ConstructionPlaneOp>();
    switch (m_planeOpKindIdx) {
        case 0: op->setType(PlaneCreationType::XY);
                op->setOffset(m_planeOpOffset);
                op->setName("XY Plane"); break;
        case 1: op->setType(PlaneCreationType::XZ);
                op->setOffset(planeOffsetSign() * m_planeOpOffset);
                op->setName("XZ Plane"); break;
        case 2: op->setType(PlaneCreationType::YZ);
                op->setOffset(m_planeOpOffset);
                op->setName("YZ Plane"); break;
        case 3:
            if (m_planeOpHaveFace) {
                // ParallelToFace places the plane at p1 with the base plane's
                // normal - push p1 along that normal by the offset so the
                // slider drives it away from the face like the user expects.
                gp_Dir n = m_planeOpBaseFace.Axis().Direction();
                gp_Pnt o = m_planeOpBaseFace.Axis().Location();
                gp_Pnt p(o.X() + n.X() * m_planeOpOffset,
                         o.Y() + n.Y() * m_planeOpOffset,
                         o.Z() + n.Z() * m_planeOpOffset);
                op->setBasePlane(m_planeOpBaseFace);
                op->setPoints(p, gp_Pnt(0,0,0), gp_Pnt(0,0,0));
                op->setType(PlaneCreationType::ParallelToFace);
                op->setName("Face Plane");
            } else {
                op->setType(PlaneCreationType::XY);
                op->setName("XY Plane");
            }
            break;
        case 4:   // Midplane
        case 5:   // Normal to axis / edge
        case 6:   // Tangent to cylinder
        case 7: { // Through (containing) the cylinder axis
            gp_Dir N; gp_Pnt P0;
            if (computeDerivedPlaneNP(m_planeOpKindIdx, N, P0)) {
                // Push the through-point along N by the offset so the slider
                // shifts the result off the derived position, reusing the
                // ParallelToFace (normal + point) form.
                gp_Pnt p(P0.X() + N.X() * m_planeOpOffset,
                         P0.Y() + N.Y() * m_planeOpOffset,
                         P0.Z() + N.Z() * m_planeOpOffset);
                op->setBasePlane(gp_Pln(P0, N));
                op->setPoints(p, gp_Pnt(0, 0, 0), gp_Pnt(0, 0, 0));
                if (m_planeOpKindIdx == 4) {
                    op->setType(PlaneCreationType::Midplane);     op->setName("Midplane");
                } else if (m_planeOpKindIdx == 5) {
                    op->setType(PlaneCreationType::NormalToAxis); op->setName("Normal-to-Axis Plane");
                } else if (m_planeOpKindIdx == 6) {
                    op->setType(PlaneCreationType::TangentToCylinder); op->setName("Tangent Plane");
                } else {
                    op->setType(PlaneCreationType::ThroughAxis);  op->setName("Through-Axis Plane");
                }
            } else {
                op->setType(PlaneCreationType::XY);
                op->setName("XY Plane");
            }
            break;
        }
    }
    m_planeOpPreview.hold(std::move(op), *m_document);
    if (m_planeOpPreview.apply(*m_document)) {
        // Auto-select the freshly-previewed plane so the move/rotate gizmo
        // appears on it. ConstructionPlaneOp::execute push_backs to
        // Document, so the just-added id is the back of getAllPlaneIds().
        auto ids = m_document->getAllPlaneIds();
        if (!ids.empty()) {
            SelectionEntry e;
            e.type = SelectionType::Plane;
            e.planeId = ids.back();
            m_selection->select(e);
        }
    }
    // The preview plane is a NEW plane every time, so both the pending image
    // and the rotation have to follow it -- otherwise the photo vanished and
    // the tilt silently reset the moment the user changed the alignment or
    // nudged the offset.
    {
        const auto ids = m_document->getAllPlaneIds();
        if (!ids.empty())
            if (const auto* pe = m_document->getPlane(ids.back()))
                m_planeOpBasePose = pe->plane;
    }
    applyPlaneOpRotation();
    applyPlaneOpGizmoDelta();
    reattachPlaneOpRefImage();
    // Datums draw from the document every frame and the picker keys on them
    // directly: no body changed, so no mesh rebuild.
}

// Re-apply the ABSOLUTE rotation to the freshly rebuilt preview plane. Applied
// X, then Y, then Z about the plane's own origin, so the three fields describe
// one orientation rather than a history of nudges.
void Application::applyPlaneOpRotation() {
    if (!m_document) return;
    if (std::abs(m_planeOpRotX) <= 1e-4f && std::abs(m_planeOpRotY) <= 1e-4f &&
        std::abs(m_planeOpRotZ) <= 1e-4f)
        return;
    const auto ids = m_document->getAllPlaneIds();
    if (ids.empty()) return;
    const int pid = ids.back();
    const auto* entry = m_document->getPlane(pid);
    if (!entry) return;
    gp_Pln pln = entry->plane;
    const gp_Pnt o = pln.Position().Location();
    // User Z-up display convention: user Y = world -Z, user Z = world Y --
    // the same mapping the Origin / Normal readouts use.
    const std::pair<gp_Dir, float> spins[3] = {
        { gp_Dir(1, 0, 0), m_planeOpRotX },
        { gp_Dir(0, 0, -1), m_planeOpRotY },
        { gp_Dir(0, 1, 0), m_planeOpRotZ },
    };
    for (const auto& [axis, deg] : spins) {
        if (std::abs(deg) <= 1e-4f) continue;
        gp_Trsf t;
        t.SetRotation(gp_Ax1(o, axis), deg * M_PI / 180.0);
        pln.Transform(t);
    }
    m_document->setPlane(pid, pln);
}

// Re-apply the gizmo move/rotate the user made on the preview plane, so
// changing the alignment or offset afterwards keeps it.
void Application::applyPlaneOpGizmoDelta() {
    if (!m_planeOpHasGizmoDelta || !m_document) return;
    const auto ids = m_document->getAllPlaneIds();
    if (ids.empty()) return;
    const int pid = ids.back();
    const auto* entry = m_document->getPlane(pid);
    if (!entry) return;
    gp_Pln pln = entry->plane;
    pln.Transform(m_planeOpGizmoDelta);
    m_document->setPlane(pid, pln);
}

// The motion that takes pose `before` to pose `after`, composed onto any
// earlier gizmo motion (the new one acts on the already-moved plane).
void Application::notePlaneOpGizmoMove(const gp_Pln& before, const gp_Pln& after) {
    gp_Trsf toLocal, fromLocal;
    toLocal.SetTransformation(before.Position());
    fromLocal.SetTransformation(after.Position());
    gp_Trsf step = fromLocal.Inverted().Multiplied(toLocal);
    m_planeOpGizmoDelta = m_planeOpHasGizmoDelta
                              ? step.Multiplied(m_planeOpGizmoDelta) : step;
    m_planeOpHasGizmoDelta = true;
}

// Put the pending image on whatever plane the preview currently is.
void Application::reattachPlaneOpRefImage() {
    if (!m_planeOpHasPendingImage || !m_document) return;
    const auto ids = m_document->getAllPlaneIds();
    if (ids.empty()) return;
    m_document->setRefImage(ids.back(), m_planeOpPendingImage);
}

// Choose the file for a plane being created. Attaching immediately is the
// point: the photo renders on the live preview plane, so alignment, offset and
// calibration all happen with it visible rather than after the fact.
void Application::pickPlaneOpRefImage() {
    materializr::FileDialogs::openFile(
        "Reference Image",
        {{"Images", "*.png *.jpg *.jpeg *.bmp *.PNG *.JPG *.JPEG *.BMP"}},
        [this](const std::string& path) {
            RefImageEntry e;
            std::string base;
            if (!loadRefImageFile(path, e, base)) {
                m_planeOpWantRefImage = false;   // nothing loaded; untick
                return;
            }
            m_planeOpPendingImage = std::move(e);
            m_planeOpHasPendingImage = true;
            reattachPlaneOpRefImage();
        });
}

void Application::commitConstructionPlane() {
    // The image is already on the preview plane (re-attached after every
    // apply), so commit just keeps it and clears the staging state.
    m_planeOpWantRefImage = false;
    m_planeOpHasPendingImage = false;
    m_planeOpPendingImage = RefImageEntry{};
    m_planeOpRotX = m_planeOpRotY = m_planeOpRotZ = 0.0f;
    m_planeOpHasGizmoDelta = false;
    // The pose the user left the preview in (typed tilt, gizmo drag). The op
    // being committed only knows its own un-tilted plane, so without this a
    // save/reload or undo/redo puts the plane back where it was born.
    int pid = -1;
    gp_Pln livePose;
    if (const auto ids = m_document->getAllPlaneIds(); !ids.empty())
        if (const auto* pe = m_document->getPlane(ids.back())) {
            pid = ids.back();
            livePose = pe->plane;
        }
    const bool landed = m_planeOpPreview.commit(*m_history, *m_document);
    m_planeOpActive = false;
    if (landed && pid >= 0) {
        const gp_Pln& base = m_planeOpBasePose;
        const bool moved =
            livePose.Location().Distance(base.Location()) > 1e-6 ||
            !livePose.Axis().Direction().IsEqual(base.Axis().Direction(), 1e-9) ||
            !livePose.XAxis().Direction().IsEqual(base.XAxis().Direction(), 1e-9);
        if (moved) {
            std::vector<PlaneTransformOp::Entry> entries{{pid, base, livePose}};
            m_history->pushExecuted(
                std::make_unique<PlaneTransformOp>("Move Plane", std::move(entries)));
        }
    }

    // The plane now exists and previewApply auto-selected it, so the id is the
    // most recent one. Attaching here (rather than inside the op) keeps the
    // image bytes out of the history step while still letting ANY plane type
    // carry one.
}

void Application::cancelConstructionPlane() {
    m_planeOpHasGizmoDelta = false;
    m_planeOpRotX = m_planeOpRotY = m_planeOpRotZ = 0.0f;
    m_planeOpWantRefImage = false;
    m_planeOpHasPendingImage = false;
    m_planeOpPendingImage = RefImageEntry{};
    m_planeOpPreview.clear(*m_document);
    m_planeOpActive = false;
}

void Application::beginPrimitivePopup(int kindIdx) {
    cancelAllInteractivePreviews();
    m_primitivePopupActive = true;
    m_primitivePopupKind   = kindIdx;
    // Per-kind defaults so opening a fresh popup always starts at a sensible
    // size (kindIdx switches via the toolbar buttons; we re-seed the kind-
    // specific fields without touching the others, which keeps any custom
    // origin / extents the user last typed when they reopen the same kind).
    m_primitivePopupOrigin[0] = 0.0;
    m_primitivePopupOrigin[1] = 0.0;
    m_primitivePopupOrigin[2] = 0.0;
    switch (kindIdx) {
    case 0: // Box
        m_primitivePopupExtents[0] = 10.0;
        m_primitivePopupExtents[1] = 10.0;
        m_primitivePopupExtents[2] = 10.0;
        break;
    case 1: // Cylinder
        m_primitivePopupRadius = 5.0;
        m_primitivePopupHeight = 10.0;
        break;
    case 2: // Sphere
        m_primitivePopupRadius = 5.0;
        break;
    case 3: // Cone
        m_primitivePopupRadius      = 5.0;
        m_primitivePopupTopRadius   = 0.0;
        m_primitivePopupHeight      = 10.0;
        break;
    case 4: // Torus
        m_primitivePopupRadius      = 5.0;
        m_primitivePopupMinorRadius = 2.0;
        break;
    }
}

void Application::commitPrimitivePopup() {
    auto trackBodies = trackBodyChanges(); // marks what this edit changed
    using K = materializr::PrimitiveOp::Kind;
    auto op = std::make_unique<materializr::PrimitiveOp>();
    K kind = K::Box;
    switch (m_primitivePopupKind) {
        case 0: kind = K::Box;      break;
        case 1: kind = K::Cylinder; break;
        case 2: kind = K::Sphere;   break;
        case 3: kind = K::Cone;     break;
        case 4: kind = K::Torus;    break;
    }
    op->setKind(kind);
    op->setBoxExtents(m_primitivePopupExtents[0],
                      m_primitivePopupExtents[1],
                      m_primitivePopupExtents[2]);
    op->setUserOrigin(m_primitivePopupOrigin[0],   // after the size (see there)
                      m_primitivePopupOrigin[1],
                      m_primitivePopupOrigin[2]);
    op->setRadius(m_primitivePopupRadius);
    op->setHeight(m_primitivePopupHeight);
    op->setTopRadius(m_primitivePopupTopRadius);
    op->setMinorRadius(m_primitivePopupMinorRadius);
    if (m_history->pushOperation(std::move(op), *m_document)) {
        auto ids = m_document->getAllBodyIds();
        if (!ids.empty()) {
            SelectionEntry e;
            e.type = SelectionType::Body;
            e.bodyId = ids.back();
            m_selection->select(e);
        }
        // Bring the new solid into frame. Left where it was, a primitive is
        // routinely far too big or too small for the current view and the user
        // has to rescale by hand every time. Everything visible is fitted (so
        // adding a part next to others keeps them all in view); the viewing
        // direction is kept, only the distance and centre change.
        Bnd_Box all;
        for (int id : m_document->getAllBodyIds()) {
            if (!m_document->isBodyVisible(id)) continue;
            try { BRepBndLib::Add(m_document->getBody(id), all); } catch (...) {}
        }
        if (!all.IsVoid() && m_viewport) {
            double x0, y0, z0, x1, y1, z1;
            all.Get(x0, y0, z0, x1, y1, z1);
            // Glide there rather than cut: a primitive can change the framing
            // completely and the jump loses where everything went.
            m_viewport->getCamera().animateToFit(
                glm::vec3(static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(z0)),
                glm::vec3(static_cast<float>(x1), static_cast<float>(y1), static_cast<float>(z1)));
        }
    }
    m_primitivePopupActive = false;
}

void Application::cancelPrimitivePopup() {
    m_primitivePopupActive = false;
}

bool Application::computeDerivedPlaneNP(int kindIdx, gp_Dir& outNormal,
                                        gp_Pnt& outPoint) const {
    if (kindIdx == 4) { // Midplane - centred between the two captured planes
        if (!m_planeOpHaveTwoPlanes) return false;
        gp_Dir nA = m_planeOpPlaneA.Axis().Direction();
        gp_Dir nB = m_planeOpPlaneB.Axis().Direction();
        // Align B's normal with A before averaging so two faces pointing at
        // each other (antiparallel) don't cancel to a zero vector.
        gp_Vec sum(nA);
        if (nA.Dot(nB) < 0.0) sum -= gp_Vec(nB); else sum += gp_Vec(nB);
        if (sum.Magnitude() < 1e-9) return false;
        outNormal = gp_Dir(sum);
        gp_Pnt a = m_planeOpPlaneA.Axis().Location();
        gp_Pnt b = m_planeOpPlaneB.Axis().Location();
        // Midpoint of the two plane origins sits exactly on the perpendicular
        // midplane (its component along N is the average of the two offsets);
        // the in-plane component is irrelevant to the resulting plane.
        outPoint = gp_Pnt((a.X() + b.X()) * 0.5,
                          (a.Y() + b.Y()) * 0.5,
                          (a.Z() + b.Z()) * 0.5);
        return true;
    }
    if (kindIdx == 5) { // Normal to axis/edge through the captured point
        if (!m_planeOpHaveAxis) return false;
        outNormal = m_planeOpAxis.Direction();
        outPoint  = m_planeOpAxisPoint;
        return true;
    }
    if (kindIdx == 6) { // Tangent to cylinder, on the reference-direction side
        if (!m_planeOpHaveCylinder) return false;
        gp_Vec axv(m_planeOpCylAxis.Direction());
        gp_Vec ref(m_planeOpCylRefDir);
        gp_Vec radial = ref - axv * ref.Dot(axv);   // perp-to-axis component
        if (radial.Magnitude() < 1e-9) {
            // Reference is parallel to the axis - fall back to any perpendicular.
            gp_Ax2 tmp(m_planeOpCylAxis.Location(), m_planeOpCylAxis.Direction());
            radial = gp_Vec(tmp.XDirection());
        }
        outNormal = gp_Dir(radial);
        gp_Pnt c = m_planeOpCylAxis.Location();
        outPoint = gp_Pnt(c.X() + outNormal.X() * m_planeOpCylRadius,
                          c.Y() + outNormal.Y() * m_planeOpCylRadius,
                          c.Z() + outNormal.Z() * m_planeOpCylRadius);
        return true;
    }
    if (kindIdx == 7) { // Plane CONTAINING the cylinder axis (longitudinal)
        if (!m_planeOpHaveCylinder) return false;
        gp_Vec axv(m_planeOpCylAxis.Direction());
        gp_Vec ref(m_planeOpCylRefDir);
        gp_Vec radial = ref - axv * ref.Dot(axv);     // perp-to-axis component
        if (radial.Magnitude() < 1e-9) {
            gp_Ax2 tmp(m_planeOpCylAxis.Location(), m_planeOpCylAxis.Direction());
            radial = gp_Vec(tmp.XDirection());
        }
        // The plane contains both the axis and the radial reference, so its
        // normal is perpendicular to both. Offset (applied by the caller along
        // this normal) slides it to a parallel chord cut.
        gp_Vec nrm = axv.Crossed(radial);
        if (nrm.Magnitude() < 1e-9) return false;
        outNormal = gp_Dir(nrm);
        outPoint  = m_planeOpCylAxis.Location();
        return true;
    }
    return false;
}

// ─── Construction Axis interactive popup ───────────────────────────────────
//
// Same skeleton as the plane popup: begin seeds defaults, update rebuilds
// the ConstructionAxisOp on every radio/value change (preview-undo first),
// commit leaves the last preview in place, cancel undoes the preview.
// Auto-selects the just-pushed axis so the user can immediately pivot to
// the Move gizmo / Revolve later.

void Application::beginConstructionAxis() {
    if (m_axisOpActive) return; // already open
    m_axisOpActive = true;
    m_axisOpOrigin[0] = m_axisOpOrigin[1] = m_axisOpOrigin[2] = 0.0;
    for (int i = 0; i < 3; ++i) {
        materializr::formatLengthDigits(m_axisOpOriginBuf[i], sizeof(m_axisOpOriginBuf[i]), m_axisOpOrigin[i]);
    }

    // Gather selection-derived inputs (cylinder centreline, straight edge,
    // two vertices, a planar face's normal, two planes' intersection).
    m_axisOpHaveCylinder = m_axisOpHaveEdge = m_axisOpHaveTwoVerts = false;
    m_axisOpHaveFaceNormal = m_axisOpHaveTwoPlanes = false;
    m_axisOpExtraEdges.clear();
    {
        std::vector<gp_Pln> planarPlanes;
        std::vector<gp_Pnt> vertices;
        if (m_selection) {
            for (const auto& e : m_selection->getSelection()) {
                if (e.type == SelectionType::Plane && e.planeId >= 0) {
                    if (const auto* pe = m_document->getPlane(e.planeId))
                        planarPlanes.push_back(pe->plane);
                    continue;
                }
                if (e.shape.IsNull()) continue;
                try {
                    if (e.type == SelectionType::Face && e.shape.ShapeType() == TopAbs_FACE) {
                        Handle(Geom_Surface) s = BRep_Tool::Surface(TopoDS::Face(e.shape));
                        if (s.IsNull()) continue;
                        Handle(Geom_CylindricalSurface) cyl =
                            Handle(Geom_CylindricalSurface)::DownCast(s);
                        if (!cyl.IsNull()) {
                            if (!m_axisOpHaveCylinder) {
                                m_axisOpCylAxis = gp_Ax1(cyl->Cylinder().Position().Location(),
                                                         cyl->Cylinder().Position().Direction());
                                m_axisOpHaveCylinder = true;
                            }
                        } else if (s->IsKind(STANDARD_TYPE(Geom_Plane))) {
                            gp_Pln pln = Handle(Geom_Plane)::DownCast(s)->Pln();
                            planarPlanes.push_back(pln);
                            if (!m_axisOpHaveFaceNormal) {
                                // Anchor at the FACE CENTROID - the plane's
                                // parametric origin is wherever the surface
                                // happens to start, often a corner ("axis on
                                // lower corner instead of straight out of
                                // the face").
                                gp_Pnt anchor = pln.Axis().Location();
                                try {
                                    GProp_GProps pr;
                                    BRepGProp::SurfaceProperties(
                                        TopoDS::Face(e.shape), pr);
                                    anchor = pr.CentreOfMass();
                                } catch (...) {}
                                m_axisOpFacePt = anchor;
                                m_axisOpFaceNormal = pln.Axis().Direction();
                                m_axisOpHaveFaceNormal = true;
                            }
                        }
                    } else if (e.type == SelectionType::Edge) {
                        BRepAdaptor_Curve ad(TopoDS::Edge(e.shape));
                        if (ad.GetType() == GeomAbs_Line) {
                            if (!m_axisOpHaveEdge) {
                                m_axisOpEdgeAxis = ad.Line().Position();
                                m_axisOpHaveEdge = true;
                            } else {
                                m_axisOpExtraEdges.push_back(ad.Line().Position());
                            }
                        }
                    } else if (e.type == SelectionType::Vertex) {
                        vertices.push_back(BRep_Tool::Pnt(TopoDS::Vertex(e.shape)));
                    }
                } catch (...) {}
            }
        }
        if (vertices.size() >= 2) {
            m_axisOpHaveTwoVerts = true;
            m_axisOpV1 = vertices[0]; m_axisOpV2 = vertices[1];
        }
        if (planarPlanes.size() >= 2) {
            m_axisOpHaveTwoPlanes = true;
            m_axisOpPlaneA = planarPlanes[0]; m_axisOpPlaneB = planarPlanes[1];
        }
    }

    // Default to the most likely mode for the selection; else user-Z (up).
    if      (m_axisOpHaveCylinder)   m_axisOpKindIdx = 3;
    else if (m_axisOpHaveEdge)       m_axisOpKindIdx = 4;
    else if (m_axisOpHaveTwoVerts)   m_axisOpKindIdx = 5;
    else if (m_axisOpHaveTwoPlanes)  m_axisOpKindIdx = 7;
    else if (m_axisOpHaveFaceNormal) m_axisOpKindIdx = 6;
    else                             m_axisOpKindIdx = 2;

    m_axisOpPreview.clear(*m_document);
    updateConstructionAxis();
}

void Application::beginConstructionAxisMode(int kindIdx) {
    beginConstructionAxis();
    if (!m_axisOpActive) return;
    m_axisOpKindIdx = kindIdx;   // override the auto-default
    updateConstructionAxis();
}

bool Application::computeDerivedAxisOD(int kindIdx, gp_Pnt& outOrigin,
                                       gp_Dir& outDir) const {
    switch (kindIdx) {
        case 3: // cylinder centreline
            if (!m_axisOpHaveCylinder) return false;
            outOrigin = m_axisOpCylAxis.Location();
            outDir    = m_axisOpCylAxis.Direction();
            return true;
        case 4: // along straight edge
            if (!m_axisOpHaveEdge) return false;
            outOrigin = m_axisOpEdgeAxis.Location();
            outDir    = m_axisOpEdgeAxis.Direction();
            return true;
        case 5: { // through two vertices
            if (!m_axisOpHaveTwoVerts) return false;
            gp_Vec v(m_axisOpV1, m_axisOpV2);
            if (v.Magnitude() < 1e-9) return false;
            outOrigin = m_axisOpV1;
            outDir    = gp_Dir(v);
            return true;
        }
        case 6: // normal to a planar face, through its point
            if (!m_axisOpHaveFaceNormal) return false;
            outOrigin = m_axisOpFacePt;
            outDir    = m_axisOpFaceNormal;
            return true;
        case 7: { // intersection line of two planes
            if (!m_axisOpHaveTwoPlanes) return false;
            IntAna_QuadQuadGeo inter(m_axisOpPlaneA, m_axisOpPlaneB,
                                     Precision::Angular(), Precision::Confusion());
            if (!inter.IsDone() || inter.NbSolutions() < 1) return false;
            gp_Lin line = inter.Line(1);
            outOrigin = line.Location();
            outDir    = line.Direction();
            return true;
        }
        default: return false;
    }
}

void Application::updateConstructionAxis() {
    if (!m_axisOpActive || !m_history || !m_document) return;

    // Undo the previous preview so we don't stack axes on every radio /
    // origin tweak (same dance the plane popup uses).
    m_axisOpPreview.retract(*m_document);

    auto op = std::make_unique<ConstructionAxisOp>();
    if (m_axisOpKindIdx <= 2) {
        // World axes through a typed origin. User-Z-up remap (same as the
        // plane popup): the popup's X / Y / Z labels are in the user's Z-up
        // convention, so user-Y → world -Z (depth) and user-Z → world-Y (up).
        AxisCreationType kind = AxisCreationType::WorldY;
        const char* nm = "Axis";
        switch (m_axisOpKindIdx) {
            case 0: kind = AxisCreationType::WorldX; nm = "X Axis"; break;
            case 1: kind = AxisCreationType::WorldNegZ; nm = "Y Axis"; break;
            case 2: kind = AxisCreationType::WorldY; nm = "Z Axis"; break;
        }
        op->setType(kind);
        // Typed in user axes (app/UserAxes.h).
        op->setOrigin(gp_Pnt(m_axisOpOrigin[0], m_axisOpOrigin[2], -m_axisOpOrigin[1]));
        op->setName(nm);
    } else if (m_axisOpKindIdx == 5) {
        // Two points → TwoPoints (its computeAxis derives direction from p1→p2).
        if (m_axisOpHaveTwoVerts) {
            op->setPoints(m_axisOpV1, m_axisOpV2);
            op->setType(AxisCreationType::TwoPoints);
            op->setName("Axis (2 points)");
        } else {
            op->setType(AxisCreationType::WorldY); op->setName("Z Axis");
        }
    } else {
        // Derived (cylinder / edge / face-normal / plane-intersection): the
        // host resolves (origin, direction); the op passes them through.
        gp_Pnt o; gp_Dir d;
        if (computeDerivedAxisOD(m_axisOpKindIdx, o, d)) {
            op->setOrigin(o);
            op->setDirection(d);
            switch (m_axisOpKindIdx) {
                case 3: op->setType(AxisCreationType::FromCylinderAxis);
                        op->setName("Cylinder Axis"); break;
                case 4: op->setType(AxisCreationType::AlongEdge);
                        op->setName("Edge Axis"); break;
                case 6: op->setType(AxisCreationType::ThroughFaceNormal);
                        op->setName("Face-Normal Axis"); break;
                case 7: op->setType(AxisCreationType::TwoPlanesIntersection);
                        op->setName("Plane-Intersection Axis"); break;
            }
        } else {
            op->setType(AxisCreationType::WorldY); op->setName("Z Axis");
        }
    }

    m_axisOpPreview.hold(std::move(op), *m_document);
    if (m_axisOpPreview.apply(*m_document)) {
        // Auto-select the freshly-previewed axis so click-Move workflows pick
        // it up immediately. Mirrors the construction-plane popup.
        auto ids = m_document->getAllAxisIds();
        if (!ids.empty()) {
            SelectionEntry e;
            e.type = SelectionType::Axis;
            e.axisId = ids.back();
            m_selection->select(e);
        }
    }
    // Datums draw from the document every frame: no body changed, so no
    // mesh rebuild.
}

void Application::commitConstructionAxis() {
    const bool committed = m_axisOpPreview.commit(*m_history, *m_document);
    // Along-edge with several straight edges selected: one axis per edge, each
    // its own history step like the first (#198).
    if (committed && m_axisOpKindIdx == 4 && m_history && m_document) {
        for (const gp_Ax1& ax : m_axisOpExtraEdges) {
            auto op = std::make_unique<ConstructionAxisOp>();
            op->setType(AxisCreationType::AlongEdge);
            op->setOrigin(ax.Location());
            op->setDirection(ax.Direction());
            op->setName("Edge Axis");
            materializr::LiveOpPreview extra;
            extra.hold(std::move(op), *m_document);
            if (extra.apply(*m_document)) extra.commit(*m_history, *m_document);
        }
    }
    m_axisOpExtraEdges.clear();
    m_axisOpActive = false;
}

void Application::cancelConstructionAxis() {
    m_axisOpPreview.clear(*m_document);
    m_axisOpExtraEdges.clear();
    m_axisOpActive = false;
}

// ─── Sketch-mode Pattern (Linear / Radial) ─────────────────────────────────
//
// Simpler than body patterns: no live preview, just a modal popup that takes
// count + spacing (linear) or count + angle + origin (radial), then runs an
// inline geometry copy similar to SketchCopy and pushes a SketchEditOp.

void Application::beginSketchPattern(PatternKind kind) {
    if (!m_inSketchMode || !m_activeSketch || !m_sketchTool) return;
    m_sketchPatternKind = kind;
    m_sketchPatternCount    = 3;
    m_sketchPatternDistance = 5.0f;
    m_sketchPatternDirL = m_sketchPatternDirU = m_sketchPatternDirD = false;
    m_sketchPatternDirR = true;
    m_sketchPatternRows     = 3;
    m_sketchPatternDistanceY = 5.0f;
    m_sketchPatternAngle    = 360.0f;
    m_sketchPatternOriginX  = 0.0f;
    m_sketchPatternOriginY  = 0.0f;
    std::snprintf(m_sketchPatternCountBuf,    sizeof(m_sketchPatternCountBuf),    "%d", m_sketchPatternCount);
    materializr::formatLengthDigits(m_sketchPatternDistanceBuf, sizeof(m_sketchPatternDistanceBuf), m_sketchPatternDistance);
    std::snprintf(m_sketchPatternRowsBuf, sizeof(m_sketchPatternRowsBuf), "%d", m_sketchPatternRows);
    materializr::formatLengthDigits(m_sketchPatternDistanceYBuf, sizeof(m_sketchPatternDistanceYBuf), m_sketchPatternDistanceY);
    std::snprintf(m_sketchPatternAngleBuf,    sizeof(m_sketchPatternAngleBuf),    "%.1f", m_sketchPatternAngle);
    std::snprintf(m_sketchPatternOXBuf, sizeof(m_sketchPatternOXBuf), "%.2f", m_sketchPatternOriginX);
    std::snprintf(m_sketchPatternOYBuf, sizeof(m_sketchPatternOYBuf), "%.2f", m_sketchPatternOriginY);
    m_sketchPatternFocusInput = true;
    m_sketchPatternActive = true;

    // Left / Right / Up / Down mean the screen, not the sketch axes: the XY
    // sketch opens with +X pointing screen-left, so "Right" used to copy to
    // the left. Project the camera's right and up onto the sketch plane
    // (same basis as seedUprightPlacementAngle) and snap to +-X / +-Y so the
    // grid stays square to the sketch. Up only takes its sign from the view,
    // so the two can never land on the same axis.
    m_sketchPatternScreenR = glm::vec2(1.0f, 0.0f);
    m_sketchPatternScreenU = glm::vec2(0.0f, 1.0f);
    if (m_viewport) {
        const gp_Ax3& ax = m_activeSketch->getPlane().Position();
        glm::vec3 xd(ax.XDirection().X(), ax.XDirection().Y(), ax.XDirection().Z());
        glm::vec3 yd(ax.YDirection().X(), ax.YDirection().Y(), ax.YDirection().Z());
        const Camera& cam = m_viewport->getCamera();
        glm::vec3 fwd = glm::normalize(cam.getTarget() - cam.getPosition());
        glm::vec3 right = glm::normalize(glm::cross(fwd, cam.getUp()));
        glm::vec3 up = glm::cross(right, fwd);
        glm::vec2 r(glm::dot(right, xd), glm::dot(right, yd));
        glm::vec2 u(glm::dot(up, xd), glm::dot(up, yd));
        if (glm::length(r) > 1e-4f) {
            m_sketchPatternScreenR = std::abs(r.x) >= std::abs(r.y)
                ? glm::vec2(r.x < 0.0f ? -1.0f : 1.0f, 0.0f)
                : glm::vec2(0.0f, r.y < 0.0f ? -1.0f : 1.0f);
            glm::vec2 perp(-m_sketchPatternScreenR.y, m_sketchPatternScreenR.x);
            m_sketchPatternScreenU = glm::dot(perp, u) < 0.0f ? -perp : perp;
        }
    }

    // Capture the selection model NOW (before previewing). On each preview
    // frame we restore from `before` and re-transform these ids; if we
    // re-read the selection from SketchTool after restoring, ids would
    // reference (now-vanished) preview copies.
    m_sketchPatternPts.clear();
    m_sketchPatternLines.clear();
    m_sketchPatternCircles.clear();
    m_sketchPatternArcs.clear();
    m_sketchPatternSplines.clear();
    m_sketchPatternSelectAll = !m_sketchTool->hasElementSelection();
    if (!m_sketchPatternSelectAll) {
        m_sketchPatternPts.insert(m_sketchTool->getSelectedPoints().begin(),
                                  m_sketchTool->getSelectedPoints().end());
        m_sketchPatternLines = m_sketchTool->getSelectedLines();
        for (int lid : m_sketchPatternLines) {
            for (const auto& l : m_activeSketch->getLines()) {
                if (l.id == lid) {
                    m_sketchPatternPts.insert(l.startPointId);
                    m_sketchPatternPts.insert(l.endPointId);
                    break;
                }
            }
        }
        m_sketchPatternCircles = m_sketchTool->getSelectedCircles();
        for (int cid : m_sketchPatternCircles) {
            for (const auto& c : m_activeSketch->getCircles()) {
                if (c.id == cid) {
                    m_sketchPatternPts.insert(c.centerPointId);
                    break;
                }
            }
        }
        m_sketchPatternArcs = m_sketchTool->getSelectedArcs();
        for (int aid : m_sketchPatternArcs) {
            for (const auto& a : m_activeSketch->getArcs()) {
                if (a.id == aid) {
                    m_sketchPatternPts.insert(a.centerPointId);
                    m_sketchPatternPts.insert(a.startPointId);
                    m_sketchPatternPts.insert(a.endPointId);
                    break;
                }
            }
        }
        m_sketchPatternSplines = m_sketchTool->getSelectedSplines();
        for (int sid : m_sketchPatternSplines) {
            for (const auto& sp : m_activeSketch->getSplines()) {
                if (sp.id == sid) {
                    for (int cp : sp.controlPointIds) m_sketchPatternPts.insert(cp);
                    break;
                }
            }
        }
    } else {
        for (const auto& p : m_activeSketch->getPoints()) m_sketchPatternPts.insert(p.id);
        for (const auto& l : m_activeSketch->getLines())  m_sketchPatternLines.insert(l.id);
        for (const auto& c : m_activeSketch->getCircles()) {
            m_sketchPatternPts.insert(c.centerPointId);
            m_sketchPatternCircles.insert(c.id);
        }
        for (const auto& a : m_activeSketch->getArcs()) {
            m_sketchPatternPts.insert(a.centerPointId);
            m_sketchPatternPts.insert(a.startPointId);
            m_sketchPatternPts.insert(a.endPointId);
            m_sketchPatternArcs.insert(a.id);
        }
        for (const auto& sp : m_activeSketch->getSplines()) {
            for (int cp : sp.controlPointIds) m_sketchPatternPts.insert(cp);
            m_sketchPatternSplines.insert(sp.id);
        }
    }

    // Snapshot the sketch for preview rollback / commit diff.
    m_sketchPatternBefore = std::make_shared<materializr::Sketch>(*m_activeSketch);
    updateSketchPattern();
}

void Application::updateSketchPattern() {
    if (!m_sketchPatternActive || !m_activeSketch || !m_sketchPatternBefore) return;
    // Restore the pre-preview state, then re-apply the transform from
    // current parameters. This is how every preview frame stays clean -
    // no leftover copies from earlier preview iterations.
    *m_activeSketch = *m_sketchPatternBefore;
    // Linear: every copy is an offset from the original. Horizontal steps are
    // 0 plus +i (Right) and -i (Left); vertical steps likewise (+j is Up).
    // The offsets are their cross product minus the origin, so one direction
    // is a line of copies and two or more make a grid. Each step runs along
    // the sketch axis that looks right / up on screen (beginSketchPattern).
    std::vector<glm::vec2> offsets;
    if (m_sketchPatternKind == PatternKind::Linear) {
        const bool both = (m_sketchPatternDirL || m_sketchPatternDirR) &&
                          (m_sketchPatternDirU || m_sketchPatternDirD);
        const int cap = both ? 30 : 1000;  // bound the grid's copy count
        const int hn = std::min(cap, m_sketchPatternCount) - 1;
        const int vn = std::min(cap, m_sketchPatternRows) - 1;
        std::vector<int> hs{0}, vs{0};
        for (int i = 1; i <= hn; ++i) {
            if (m_sketchPatternDirR) hs.push_back(i);
            if (m_sketchPatternDirL) hs.push_back(-i);
        }
        for (int j = 1; j <= vn; ++j) {
            if (m_sketchPatternDirU) vs.push_back(j);
            if (m_sketchPatternDirD) vs.push_back(-j);
        }
        for (int v : vs)
            for (int h : hs)
                if (h != 0 || v != 0)
                    offsets.push_back(m_sketchPatternScreenR * (m_sketchPatternDistance * h) +
                                      m_sketchPatternScreenU * (m_sketchPatternDistanceY * v));
        if (offsets.empty()) return;
    } else if (m_sketchPatternCount < 2) {
        return;
    }
    if (m_sketchPatternPts.empty()) return;

    // Resolve a circle-or-arc id (SketchPoint::onCurveId's namespace covers
    // both) to its centre + radius, so a patterned copy of a point riding a
    // rim can be re-projected exactly onto it below.
    auto curveCenterRadius = [&](int curveId, glm::vec2& center, double& radius) -> bool {
        for (const auto& c : m_activeSketch->getCircles()) {
            if (c.id != curveId) continue;
            const auto* cp = m_activeSketch->getPoint(c.centerPointId);
            if (!cp) return false;
            center = cp->pos; radius = c.radius; return true;
        }
        for (const auto& a : m_activeSketch->getArcs()) {
            if (a.id != curveId) continue;
            const auto* cp = m_activeSketch->getPoint(a.centerPointId);
            if (!cp) return false;
            center = cp->pos; radius = a.radius; return true;
        }
        return false;
    };

    const int steps = (m_sketchPatternKind == PatternKind::Linear)
                          ? int(offsets.size()) + 1 : m_sketchPatternCount;
    // Region building connects lines only through SHARED point ids, so a
    // copy whose line endpoint lands on an existing endpoint (a tiled mesh,
    // spokes meeting at a hub) must reuse that point, not add a coincident
    // twin: twins leave every joint open and the grid never closes into a
    // region. Spatial hash so a big grid doesn't go quadratic.
    constexpr float kWeldTol = 1e-2f; // same as the region builder's on-line tolerance
    std::unordered_map<long long, std::vector<int>> pointGrid;
    auto cellOf = [&](glm::vec2 q, int dx, int dy) {
        return (static_cast<long long>(std::floor(q.x / kWeldTol)) + dx) * 4000003LL +
               (static_cast<long long>(std::floor(q.y / kWeldTol)) + dy);
    };
    for (const auto& pt : m_activeSketch->getPoints())
        pointGrid[cellOf(pt.pos, 0, 0)].push_back(pt.id);
    auto findWeld = [&](glm::vec2 q) -> int {
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) {
                auto it = pointGrid.find(cellOf(q, dx, dy));
                if (it == pointGrid.end()) continue;
                for (int id : it->second) {
                    const auto* c = m_activeSketch->getPoint(id);
                    if (c && glm::length(c->pos - q) < kWeldTol) return id;
                }
            }
        return -1;
    };
    std::set<int> lineEndPts;
    for (const auto& l : m_activeSketch->getLines())
        if (m_sketchPatternLines.count(l.id)) { lineEndPts.insert(l.startPointId); lineEndPts.insert(l.endPointId); }
    std::set<std::pair<int,int>> lineKeys;
    for (const auto& l : m_activeSketch->getLines())
        lineKeys.insert(std::minmax(l.startPointId, l.endPointId));

    // The polygons the pattern carries whole (read once: *m_activeSketch grows as
    // copies are added, but only the originals are repeated).
    const std::vector<materializr::SketchPolygon> patternPolygons =
        m_activeSketch->polygonsMadeOf(m_sketchPatternLines);

    for (int step = 1; step < steps; ++step) {
        std::unordered_map<int,int> remap;
        auto xform = [&](glm::vec2 p) -> glm::vec2 {
            if (m_sketchPatternKind == PatternKind::Linear) {
                return p + offsets[step - 1];
            }
            // Double precision throughout: a spoke/rib pattern often has its
            // endpoints anchored to a shared concentric ring (onCurveId), and
            // every copy needs to land at EXACTLY that ring's radius - not
            // just "close" - or the rotated copy leaves a hairline gap off
            // the ring that BRepMesh reads as real, disconnected geometry
            // once extruded (turns one pixel-invisible sketch mismatch into
            // dozens of non-manifold edges after a boolean or two).
            const double stepDeg = double(m_sketchPatternAngle) / m_sketchPatternCount;
            const double angRad = (stepDeg * step) * M_PI / 180.0;
            const double dx = double(p.x) - m_sketchPatternOriginX;
            const double dy = double(p.y) - m_sketchPatternOriginY;
            const double ca = std::cos(angRad), sa = std::sin(angRad);
            return glm::vec2(float(m_sketchPatternOriginX + dx * ca - dy * sa),
                             float(m_sketchPatternOriginY + dx * sa + dy * ca));
        };
        for (int oldId : m_sketchPatternPts) {
            auto* p = m_activeSketch->getPoint(oldId);
            if (!p) continue;
            glm::vec2 newPos = xform(p->pos);
            // p rides a circle/arc rim: rotation alone can't be trusted to
            // land exactly back on it (the original point may itself only
            // be approximately on-curve), so re-derive the copy's position
            // from the curve's own centre + radius at the rotated angle -
            // same idea the live sticky-rim drag already uses, just applied
            // to a freshly patterned point instead of a dragged one.
            if (p->onCurveId >= 0) {
                glm::vec2 center; double radius;
                if (curveCenterRadius(p->onCurveId, center, radius)) {
                    glm::vec2 v = newPos - center;
                    double d = glm::length(v);
                    if (d > 1e-9) newPos = center + glm::vec2(v / float(d)) * float(radius);
                }
            }
            if (p->onCurveId < 0 && lineEndPts.count(oldId)) {
                const int weld = findWeld(newPos);
                if (weld >= 0) { remap[oldId] = weld; continue; }
            }
            const int newId = m_activeSketch->addPoint(newPos);
            pointGrid[cellOf(newPos, 0, 0)].push_back(newId);
            if (p->onCurveId >= 0) m_activeSketch->setPointOnCurve(newId, p->onCurveId);
            remap[oldId] = newId;
        }
        for (int lid : m_sketchPatternLines) {
            for (const auto& l : m_activeSketch->getLines()) {
                if (l.id != lid) continue;
                auto sIt = remap.find(l.startPointId);
                auto eIt = remap.find(l.endPointId);
                if (sIt != remap.end() && eIt != remap.end() &&
                    sIt->second != eIt->second &&
                    lineKeys.insert(std::minmax(sIt->second, eIt->second)).second) {
                    // A copy of construction stays construction. Read before
                    // addLine, which can reallocate the vector `l` lives in.
                    const bool cons = l.isConstruction;
                    const int nl = m_activeSketch->addLine(sIt->second, eIt->second);
                    m_activeSketch->setElementOrigin(nl, lid);
                    if (cons) m_activeSketch->setElementConstruction(nl, true);
                }
                break;
            }
        }
        auto circles = m_activeSketch->getCircles();
        for (const auto& c : circles) {
            if (!m_sketchPatternCircles.count(c.id)) continue;
            auto it = remap.find(c.centerPointId);
            if (it != remap.end()) {
                const int nc = m_activeSketch->addCircle(it->second, c.radius);
                m_activeSketch->setElementOrigin(nc, c.id);
                if (c.isConstruction) m_activeSketch->setElementConstruction(nc, true);
            }
        }
        auto arcs = m_activeSketch->getArcs();
        for (const auto& a : arcs) {
            if (!m_sketchPatternArcs.count(a.id)) continue;
            auto ic = remap.find(a.centerPointId);
            auto is = remap.find(a.startPointId);
            auto ie = remap.find(a.endPointId);
            if (ic != remap.end() && is != remap.end() && ie != remap.end()) {
                const int na = m_activeSketch->addArc(ic->second, is->second, ie->second, a.radius);
                m_activeSketch->setElementOrigin(na, a.id);
                if (a.isConstruction) m_activeSketch->setElementConstruction(na, true);
            }
        }
        // Splines: the copy's control points are the remapped ones. (They were
        // left out, so a patterned spline vanished from the copies - #182.)
        auto splines = m_activeSketch->getSplines();
        for (const auto& sp : splines) {
            if (!m_sketchPatternSplines.count(sp.id)) continue;
            std::vector<int> cps;
            for (int cp : sp.controlPointIds) {
                auto it = remap.find(cp);
                if (it != remap.end()) cps.push_back(it->second);
            }
            if (cps.size() < 2 || cps.size() != sp.controlPointIds.size()) continue;
            const int ns = m_activeSketch->addSpline(cps);
            m_activeSketch->setElementOrigin(ns, sp.id);
            if (sp.isConstruction) m_activeSketch->setElementConstruction(ns, true);
        }
        // Polygons: each copy of a whole polygon is a polygon again (not just its
        // edges), over the same remapped / welded vertices. The centre point is not
        // always part of the pattern, so it is placed by the same transform.
        m_activeSketch->copyPolygonRecords(patternPolygons, [&](int oldId) -> int {
            auto it = remap.find(oldId);
            if (it != remap.end()) return it->second;
            const auto* p = m_activeSketch->getPoint(oldId);
            if (!p) return -1;
            const glm::vec2 np = xform(p->pos);
            const int nid = m_activeSketch->addPoint(np);
            pointGrid[cellOf(np, 0, 0)].push_back(nid);
            remap[oldId] = nid;
            return nid;
        });
    }
}

void Application::commitSketchPattern() {
    if (!m_sketchPatternActive) return;
    updateSketchPattern(); // make sure the in-doc state reflects current params
    auto after = std::make_shared<materializr::Sketch>(*m_activeSketch);
    if (m_sketchPatternBefore &&
        (m_sketchPatternBefore->getPoints().size()  != after->getPoints().size() ||
         m_sketchPatternBefore->getLines().size()   != after->getLines().size() ||
         m_sketchPatternBefore->getCircles().size() != after->getCircles().size() ||
         m_sketchPatternBefore->getArcs().size()    != after->getArcs().size())) {
        auto op = std::make_unique<SketchEditOp>(m_activeSketch,
                                                  m_sketchPatternBefore, after);
        m_history->pushExecuted(std::move(op), *m_document);
        // The pattern's new contours belong to whatever was built from this sketch.
        // (It used to push the step and stop here: the body kept its old shape.)
        if (m_activeSketchId >= 0) requestSketchCascade(m_activeSketchId);
    }
    m_sketchPatternActive = false;
    m_sketchPatternPickingOrigin = false;
    m_sketchPatternBefore.reset();
    m_sketchPatternPts.clear();
    m_sketchPatternLines.clear();
    m_sketchPatternCircles.clear();
    m_sketchPatternArcs.clear();
    m_sketchPatternSplines.clear();
}

void Application::cancelSketchPattern() {
    if (m_sketchPatternBefore && m_activeSketch) {
        *m_activeSketch = *m_sketchPatternBefore;
    }
    m_sketchPatternActive = false;
    m_sketchPatternPickingOrigin = false;
    m_sketchPatternBefore.reset();
    m_sketchPatternPts.clear();
    m_sketchPatternLines.clear();
    m_sketchPatternCircles.clear();
    m_sketchPatternArcs.clear();
    m_sketchPatternSplines.clear();
}

// ── Rotate Plane About Axis ─────────────────────────────────────────────
// Build the list of candidate hinge lines for the target plane and open the
// popup. Each entry is a gp_Ax1 resolved up-front (transient - we never touch
// the document's axis list). Order: the plane's own U / V axes (tilt in
// place), then every construction axis, then a selected straight edge / a
// selected cylindrical face's centreline if either is in the selection.
void Application::beginRotatePlaneAboutAxis(int planeId) {
    if (!m_document) return;
    const auto* pe = m_document->getPlane(planeId);
    if (!pe) return;

    m_rotPlaneId = planeId;
    m_rotPlaneOriginal = pe->plane;
    m_rotPlaneAngle = 0.0f;
    std::snprintf(m_rotPlaneAngleBuf, sizeof(m_rotPlaneAngleBuf), "0.0");
    m_rotPlaneHinges.clear();
    m_rotPlaneHingeLabels.clear();

    // Tilt-in-place options: the plane's own X / Y directions through its
    // centre, so rotation reorients without translating the plane.
    const gp_Ax3& ax = m_rotPlaneOriginal.Position();
    gp_Pnt center = ax.Location();
    m_rotPlaneHinges.emplace_back(center, ax.XDirection());
    m_rotPlaneHingeLabels.emplace_back("Tilt about plane U (in-plane X)");
    m_rotPlaneHinges.emplace_back(center, ax.YDirection());
    m_rotPlaneHingeLabels.emplace_back("Tilt about plane V (in-plane Y)");

    int defaultIdx = 0;

    // Every construction axis in the document.
    for (int aid : m_document->getAllAxisIds()) {
        const auto* a = m_document->getAxis(aid);
        if (!a) continue;
        m_rotPlaneHinges.emplace_back(a->origin, a->direction);
        m_rotPlaneHingeLabels.emplace_back("Axis: " + a->name);
    }

    // Hinge about real geometry: a co-selected straight edge or cylindrical
    // face. Default to it when present - a co-selected hinge is almost
    // certainly why the user opened this rather than an in-place tilt.
    if (m_selection) {
        for (const auto& e : m_selection->getSelection()) {
            if (e.shape.IsNull()) continue;
            if (e.type == SelectionType::Edge) {
                BRepAdaptor_Curve adaptor(TopoDS::Edge(e.shape));
                if (adaptor.GetType() == GeomAbs_Line) {
                    defaultIdx = static_cast<int>(m_rotPlaneHinges.size());
                    m_rotPlaneHinges.push_back(adaptor.Line().Position());
                    m_rotPlaneHingeLabels.emplace_back("Selected edge");
                }
            } else if (e.type == SelectionType::Face) {
                Handle(Geom_CylindricalSurface) cyl =
                    Handle(Geom_CylindricalSurface)::DownCast(
                        BRep_Tool::Surface(TopoDS::Face(e.shape)));
                if (!cyl.IsNull()) {
                    defaultIdx = static_cast<int>(m_rotPlaneHinges.size());
                    m_rotPlaneHinges.emplace_back(
                        cyl->Cylinder().Position().Location(),
                        cyl->Cylinder().Position().Direction());
                    m_rotPlaneHingeLabels.emplace_back("Selected face centreline");
                }
            }
        }
    }

    m_rotPlaneHingeIdx = defaultIdx;
    m_rotPlaneActive = true;
}

// Live preview / commit core: rotate the snapshot plane about the chosen
// hinge by the current angle and write it through Document::setPlane. Always
// re-bases from m_rotPlaneOriginal so dragging the angle doesn't accumulate.
void Application::applyRotatePlanePreview() {
    if (!m_document || m_rotPlaneId < 0) return;
    if (m_rotPlaneHingeIdx < 0 ||
        m_rotPlaneHingeIdx >= static_cast<int>(m_rotPlaneHinges.size())) return;
    gp_Trsf t;
    t.SetRotation(m_rotPlaneHinges[m_rotPlaneHingeIdx],
                  m_rotPlaneAngle * M_PI / 180.0);
    gp_Pln rotated = m_rotPlaneOriginal;
    rotated.Transform(t);
    m_document->setPlane(m_rotPlaneId, rotated);
}

void Application::cancelRotatePlaneAboutAxis() {
    if (m_document && m_rotPlaneId >= 0)
        m_document->setPlane(m_rotPlaneId, m_rotPlaneOriginal);
    m_rotPlaneActive = false;
    m_rotPlaneId = -1;
    m_rotPlaneHinges.clear();
    m_rotPlaneHingeLabels.clear();
}

// ─── Async thread re-cut (cascade/editStep recompute path) ──────────────────
// A sketch edit cascading through a Thread step used to re-run the multi-
// second helix sweep + boolean synchronously on the UI thread ("not
// responding"). ThreadOp::execute now hands the recompute here: the body is
// left at its pre-thread state (visually unthreaded for a moment) and the
// re-cut runs on a worker; pollThreadRecuts applies the result when it lands.

bool Application::launchThreadRecut(ThreadOp& op, int attempts) {
    if (!m_document) return false;
    TopoDS_Shape live;
    try { live = m_document->getBody(op.getBodyId()); } catch (...) {}
    if (live.IsNull()) return false;
    // DEEP-COPY for the worker (same reasoning as commitThread: the live
    // TShape's lazy caches are touched by the render thread every frame).
    TopoDS_Shape body = BRepBuilderAPI_Copy(live).Shape();
    if (body.IsNull()) return false;
    auto worker = std::make_shared<ThreadOp>(op); // params copy; buildResult const
    PendingThreadRecut p;
    p.op = &op;
    p.bodyId = op.getBodyId();
    p.launchedFrom = live;
    p.attempts = attempts;
    p.revision = m_history->revision();
    p.cancel = std::make_shared<std::atomic<bool>>(false);
    worker->setCancelToken(p.cancel);
    // Pre-mesh at the CURRENT quality so the renderer reuses the cache
    // instead of freezing the main thread on the helicoid faces; finer
    // angular pass (0.3 rad shows facets on threads).
    float rdefl, rang;
    meshQualityParams(rdefl, rang);
    const float recutAng = std::min(rang, 0.15f);
    p.meshDefl = rdefl;
    p.meshAng = rang;
    p.fut = std::async(std::launch::async,
                       [worker, body, rdefl, recutAng]() {
                           std::fprintf(stderr, "[Thread] recut worker "
                                                "started\n");
                           const auto t0 = std::chrono::steady_clock::now();
                           TopoDS_Shape r = worker->buildResult(body);
                           if (!r.IsNull()) {
                               try {
                                   materializr::meshWithFallback(r, rdefl, recutAng, true);
                               } catch (...) {}
                           }
                           const double secs =
                               std::chrono::duration<double>(
                                   std::chrono::steady_clock::now() - t0)
                                   .count();
                           std::fprintf(stderr, "[Thread] recut worker done "
                                                "in %.1fs (%s)\n", secs,
                                        r.IsNull() ? "failed" : "ok");
                           return r;
                       });
    m_threadRecuts.push_back(std::move(p));
    return true;
}

void Application::installThreadRecutHook() {
    ThreadOp::setAsyncRecutHook([this](ThreadOp& op, Document& doc) -> bool {
        // Only the live document (headless/temp docs keep the sync path).
        if (!m_document || &doc != m_document) return false;
        // Single-flight per op: a request while one is pending stays pending -
        // the landing check sees the body changed since launch and RELAUNCHES
        // against the current state, so the newest edit always wins.
        for (auto& p : m_threadRecuts)
            if (p.op == &op) { p.attempts = 1; return true; } // re-arm budget
        if (!launchThreadRecut(op, 1)) return false;
        // No toast: renderThreadPanel draws the blocking re-cut modal (with
        // Cancel) while m_threadRecuts is non-empty - the app was effectively
        // unusable during a re-cut anyway, so the modal says so honestly.
        return true;
    });
}

void Application::pollThreadRecuts() {
    // Reap abandoned (cancelled) workers: std::async futures BLOCK in their
    // destructor, so they park in m_threadZombies until actually done.
    for (size_t i = 0; i < m_threadZombies.size();) {
        if (m_threadZombies[i].wait_for(std::chrono::milliseconds(0)) ==
            std::future_status::ready) {
            m_threadZombies[i].get(); // discard
            m_threadZombies.erase(m_threadZombies.begin() + i);
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < m_threadRecuts.size();) {
        auto& p = m_threadRecuts[i];
        if (p.fut.wait_for(std::chrono::milliseconds(0)) !=
            std::future_status::ready) { ++i; continue; }
        TopoDS_Shape result = p.fut.get();

        // The op must still be an applied history step.
        int stepIdx = -1;
        for (int k = 0; k <= m_history->currentStep(); ++k)
            if (m_history->getStep(k) == p.op) { stepIdx = k; break; }
        TopoDS_Shape cur;
        try { cur = m_document->getBody(p.bodyId); } catch (...) {}

        if (stepIdx < 0 || cur.IsNull()) {
            // Step deleted / body gone - drop.
            m_threadRecuts.erase(m_threadRecuts.begin() + i);
            continue;
        }
        if (!cur.IsSame(p.launchedFrom)) {
            // The body changed while the worker ran (a second cascade re-ran
            // the chain and committed a NEW TShape - e.g. the sketch edit
            // fired two cascades). This result is stale: RELAUNCH against the
            // current body instead of silently dropping it, or the thread
            // never lands ("it said background but nothing happened").
            ThreadOp* op = p.op;
            int attempts = p.attempts;
            m_threadRecuts.erase(m_threadRecuts.begin() + i);
            if (attempts < 3) launchThreadRecut(*op, attempts + 1);
            else std::fprintf(stderr, "[Thread] recut gave up after %d stale "
                                      "attempts\n", attempts);
            continue;
        }
        if (result.IsNull()) {
            // New geometry can't take the thread - suspend the step with the
            // standard explainer banner instead of silently no-opping.
            m_history->suspendStep(stepIdx);
            m_perfLog.interrupt(platformTicksNs());   // not a finished edit
            showToast(materializr::tr("Thread couldn't re-cut on the new geometry - "
                                      "check the Thread step."));
        } else {
            std::fprintf(stderr, "[Thread] recut landed - applying to body "
                                 "%d\n", p.bodyId);
            if (m_shapeRenderer)
                m_shapeRenderer->notePreMeshed(result, p.meshDefl, p.meshAng);
            m_document->updateBody(p.bodyId, result);
            markBodyDirty(p.bodyId);
        }
        m_threadRecuts.erase(m_threadRecuts.begin() + i);
    }
}

void Application::cancelThreadRecuts() {
    if (m_threadRecuts.empty()) return;
    // Nothing to invalidate: this signals the workers and suspends the Thread
    // step (which only records an index - so with more than one re-cut in
    // flight, only the last one gets the explainer banner). The bodies are
    // already sitting at their pre-thread shapes, put there by whoever
    // started the re-cut.
    for (auto& p : m_threadRecuts) {
        // The body is sitting at its pre-thread state with the Thread step
        // still claiming to be applied - suspend it (same explainer banner
        // as a failed re-cut) so the history stays honest.
        int stepIdx = -1;
        for (int k = 0; k <= m_history->currentStep(); ++k)
            if (m_history->getStep(k) == p.op) { stepIdx = k; break; }
        if (stepIdx >= 0) m_history->suspendStep(stepIdx);
    }
    dropThreadRecuts();   // signal every worker and park its future
    m_perfLog.interrupt(platformTicksNs());   // not a finished edit
    showToast(materializr::tr("Thread re-cut cancelled - the Thread step is "
                              "suspended; re-enable it in History to re-cut."));
}

void Application::dropThreadRecuts(unsigned sinceRevision) {
    // Stop the pending re-cuts (all of them by default) leaving the history untouched: no suspension
    // (the Thread steps are not marked), no toast, no perf-log interrupt -
    // for callers that put the model back where it was cut from themselves,
    // which makes everything the suspension would explain moot.
    for (size_t i = 0; i < m_threadRecuts.size();) {
        auto& p = m_threadRecuts[i];
        if (p.revision < sinceRevision) { ++i; continue; }
        if (p.cancel) p.cancel->store(true);
        // A std::async future BLOCKS in its destructor, so it cannot just
        // die here: park it to be reaped once the worker actually exits.
        m_threadZombies.push_back(std::move(p.fut));
        m_threadRecuts.erase(m_threadRecuts.begin() + i);
    }
}

void Application::flushThreadRecuts() {
    // Save path: a snapshot taken mid-recut would bake the unthreaded body
    // under a Thread step. Block the (rare, few-second) remainder instead.
    while (!m_threadRecuts.empty()) {
        m_threadRecuts.front().fut.wait();
        pollThreadRecuts();
    }
}

// ─── Drag-and-drop import (desktop) ─────────────────────────────────────────
//
// Each dropped file is routed by extension to the same path its menu entry
// uses: projects open automatically in their own tab (never replacing the
// current one; pulling parts out of a project stays a deliberate File >
// Import > From Project), STL through its options dialog, images as reference images, and
// everything else through the plugin IOFormat registry - importFn with a
// non-empty path skips the picker. Imports are additive, like File > Import.
void Application::handleDroppedFiles(const std::vector<std::string>& paths) {
    if (paths.empty()) return;

    // A modal dialog or live preview owns the document right now; importing
    // underneath it is how the single-flight preview rules get violated.
    if (anyInteractivePreviewActive() || m_stlDialogActive) {
        showToast(materializr::tr("Finish or cancel the current operation before dropping files."));
        return;
    }

    int imported = 0, skipped = 0;
    std::string firstSkipped;
    for (const std::string& path : paths) {
        std::string ext = std::filesystem::path(path).extension().string();
        if (!ext.empty() && ext.front() == '.') ext.erase(0, 1);
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });

        // Sketch mode: an SVG arms the sketch tool's placement mode (same as
        // the toolbar's Import SVG); anything else would add bodies under an
        // open sketch, so decline it.
        if (m_inSketchMode) {
            if (ext == "svg" && m_sketchTool) {
                materializr::SvgPaths svg;
                if (materializr::SvgImport::load(path, svg)) {
                    m_sketchTool->setSvgPaths(std::move(svg));
                    seedUprightPlacementAngle();
                    m_sketchTool->setMode(SketchToolMode::Svg);
                    ++imported;
                } else {
                    ++skipped;
                    if (firstSkipped.empty()) firstSkipped = path;
                }
            } else {
                showToast(materializr::tr("Finish the sketch before dropping files (only SVG can be dropped into a sketch)."));
                return;
            }
            continue;
        }

        if (ext == "mzr" || ext == "materializr") {
            openProjectInNewTab(path);
            ++imported;
        } else if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp") {
            importRefImageAt(path);
            ++imported;
        } else if (ext == "stl") {
            beginStlImportDialog();
            m_stlDialogPath = path;   // dialog opens pre-filled; accuracy still the user's call
            ++imported;
        } else {
            const IOFormatContribution* fmt = nullptr;
            for (const auto& f : PluginRegistry::instance().ioFormats()) {
                if (!f.canImport || !f.importFn) continue;
                if (std::find(f.extensions.begin(), f.extensions.end(), ext) != f.extensions.end()) {
                    fmt = &f; break;
                }
            }
            if (fmt && m_pluginContext) {
                fmt->importFn(*m_pluginContext, path);
                ++imported;
            } else {
                ++skipped;
                if (firstSkipped.empty()) firstSkipped = path;
            }
        }
    }
    if (skipped > 0) {
        showToast(materializr::trFormat("Can't import %s - unsupported file type.",
                      std::filesystem::path(firstSkipped).filename().string()));
    }
}

} // namespace materializr
