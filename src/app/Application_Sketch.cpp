// Sketches: entering and leaving sketch mode, constraints and dimensions, sketch edits and
// the rebuilds they start, sketch-driven extrudes, draft recovery.
// Part of the Application class; the rest is in the other Application*.cpp files.

#include "gl_common.h"
#include "app/Application.h"
#include "ui/UiTheme.h"
#include "ui/ToolDialog.h"
#include "platform_sdl.h"
#include "../core/SketchSignature.h"
#include "app/DeferredTasks.h"
#include "app/DrawThrottle.h"
#include "ui_scale.h"
#include "touch_mode.h"
#include "viewport/Viewport.h"
#include "viewport/Grid.h"
#include "viewport/ShapeRenderer.h"
#include "viewport/SketchRenderer.h"
#include "viewport/ViewCube.h"
#include "viewport/Picker.h"
#include "viewport/MeshWorker.h"
#include "modeling/SketchRegionWorker.h"
#include "viewport/ParallelMesh.h"
#include "viewport/Gizmo.h"
#include "viewport/SelectionHighlight.h"
#include "viewport/SectionView.h"
#include "viewport/EdgeRenderer.h"
#include "viewport/BackgroundRenderer.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "core/ModelDiagnostics.h"
#include "core/SelectionManager.h"
#include "ui/Toolbar.h"
#include "ui/TouchTheme.h"
#include "ui/HistoryPanel.h"
#include "ui/ItemsPanel.h"
#include "ui/StatusBar.h"
#include "ui/ThemeManager.h"
#include "ui/PropertiesPanel.h"
#include "ui/AboutDialog.h"
#include "ui/BugReportDialog.h"
#include "ui/WelcomeScreen.h"
#include "ui/LandingPage.h"
#include "ui/LengthField.h"   // trFormat
#include "app/ProjectSession.h"
#include "ui_layout_bridge.h"
#include "ios_storekit.h"
#include "ui/ShortcutsPanel.h"
#include "ui/HelpPanel.h"
#include "ui/MeasureTool.h"
#include "ui/UpdateChecker.h"
#include "modeling/Sketch.h"
#include "viewport/GridScale.h"
#include "modeling/ThreadOp.h"
#include "modeling/CopyOp.h"
#include "modeling/SketchSolver.h"
#include "modeling/SketchConstraints.h"
#include "modeling/SketchTool.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/MergeFacesOp.h"
#include "modeling/SketchPlaneAxis.h"
#include "core/MeshGuard.h"
#include "modeling/ReplayOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/PushPullOp.h"
#include "modeling/CombineSketchesOp.h"
#include "modeling/DuplicateSketchOp.h"
#include "modeling/DeleteSketchOp.h"
#include "modeling/DeleteConstructionOp.h"
#include "modeling/TransformOp.h"
#include "core/Units.h"
#include "core/LengthEdit.h"
#include "modeling/FilletProbe.h"
#include "modeling/MirrorOp.h"
#include "modeling/FilletOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/ShellOp.h"
#include "modeling/DeleteOp.h"
#include "modeling/SketchEditOp.h"
#include "modeling/MoveHoleOp.h"
#include "modeling/SketchTransformOp.h"
#include "modeling/ResizeCylindricalOp.h"
#include "io/StepIO.h"
#include "io/StlExport.h"
#include "io/MeshDiskCache.h"
#include "io/SvgExport.h"
#include "io/DxfExport.h"
#include "io/FileDialogs.h"
#include "modeling/SvgImport.h"
#include "modeling/AirfoilImport.h"
#include "io/ProjectIO.h"
#include "io/SketchRecovery.h"
#include "io/ProjectRecovery.h"
#include "io/Settings.h"
#include "mobile_files.h" // mobileLastDocUri/Name + mobileOpenUri (Open Recent via persisted refs)
#include "ios_platform.h" // iosInBackground (inline false off-iOS)
#include "core/EventBus.h"
#include "core/Verbose.h"
#include "core/UiKeepAlive.h"
#include "plugin/PluginContext.h"
#include "plugin/PluginRegistry.h"
#include "core/MeshParams.h"
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <gp_Ax3.hxx>
#include <BRep_Tool.hxx>
#include <BRepTools.hxx>
#include <Geom_Plane.hxx>
#include <GeomLib_IsPlanarSurface.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>
#include <gp_Pln.hxx>
#include <Poly_Triangulation.hxx>
#include <TopLoc_Location.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_MapOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <gp_XYZ.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <BRep_Builder.hxx>
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <fstream>
#include <imgui.h>
#include <imgui_internal.h> // dock-node tab-bar policy (per-node LocalFlags)
#include <imgui_impl_opengl3.h>
#include <cstring>
#include <stdexcept>
#include <cstdio>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace materializr {

// Queue off-thread region builds for every visible sketch, so the first click
// finds them ready (#130): on the tablet that click used to run a minutes-long
// general fuse on the main thread. Waits out a load's meshing and any heavy
// task, so it never competes with them for cores, and is throttled - each
// pass hashes every visible sketch. Skipped during a live preview, which can
// rebuild a host body every frame (each rebuild is a new cache key). Heavy
// sketches are left alone, as they are by picking.
void Application::prewarmSketchRegions() {
    if (!m_regionWorker || !m_document || m_inSketchMode) return;
    if (!m_deferredHeavy.empty() || m_meshDispatch.anyPending() ||
        anyInteractivePreviewActive())
        return;
    const uint32_t now = platformTicksMs();
    if (now - m_regionPrewarmMs < 250u) return;
    m_regionPrewarmMs = now;
    for (int sid : m_document->getAllSketchIds()) {
        if (!m_document->isSketchVisible(sid)) continue;
        auto sk = m_document->getSketch(sid);
        if (!sk || sk->regionBuildIsHeavy()) continue;
        m_regionWorker->ensure(*sk);
    }
}

// A save taken while a sketch is being drawn must not lose that sketch.
//
// m_activeSketch is a live shared_ptr the Document does not know about until
// sketch mode ENDS (the registration in exitSketchMode). Saving straight from
// sketch mode therefore serialised SKETCH_COUNT 0 - the geometry was simply
// absent from the file - and the accompanying SketchEditOp step serialised with
// no params, because SketchEditOp::serializeWithDocument resolves its target via
// Document::findSketchId, which cannot resolve an unregistered pointer. The
// result reloaded as a frozen ReplayOp that reproduces nothing. Drawing a circle
// and pressing Ctrl+S was enough to lose it.
//
// Registering here rather than force-finishing the sketch is deliberate: a save
// should never change what the user is editing, and they stay in sketch mode.
// exitSketchMode stays correct afterwards - its add is guarded on
// m_activeSketchId < 0, so it will not add the same sketch twice, and its
// "existing sketch emptied during this edit" branch still removes it.
void Application::flushActiveSketchToDocument() {
    if (!m_document || !m_activeSketch) return;
    if (m_activeSketchId >= 0) return;                // already in the Document
    if (m_activeSketch->elementCount() == 0) return;  // nothing worth keeping
    m_activeSketchId = m_document->addSketch(m_activeSketch);
    markDirty();
}

// Call ONLY after ProjectIO::save() reports success. The crash-recovery draft
// is a promise "if we crash, restore this" - clearing it here, not inside
// flushActiveSketchToDocument(), means a failed/interrupted disk write still
// leaves the draft in place to recover from. Clearing it right after the
// in-memory Document registration (the original shape of this fix) deleted
// the sole recovery copy before the sketch was durably on disk at all.
void Application::acknowledgeSketchDraftCommitted() {
    if (!m_inSketchMode || !m_activeSketch || m_activeSketchId < 0) return;
    m_sketchDraftHold.drop();
    m_lastDraftElemCount = -1;
}

void Application::ensureSketchSourceFace(int sketchId) {
    auto sk = m_document->getSketch(sketchId);
    if (!sk) return;
    if (!sk->getSourceFace().IsNull()) return; // already set; nothing to do
    // A detached sketch is independent of its former host: don't rebind its
    // face (the geometric match below would fail anyway once moved, but a
    // detached-in-place sketch could still match and inherit the host's
    // hole wires into its regions).
    if (sk->isDetachedFromBody()) return;
    int bid = sk->getSourceBody();
    if (bid < 0) {
        // Severed link (a pick that failed body attribution saved
        // sourceBody=-1): try to re-adopt - the body owning a planar face
        // coplanar with the sketch plane is the host. Heals old files.
        bid = findBodyUnderRegionlessPlane(sk->getPlane());
        if (bid < 0) return;
        sk->setSourceBody(bid);
        std::fprintf(stderr, "[Sketch] re-adopted severed body link -> %d\n",
                     bid);
    }
    TopoDS_Shape body;
    try { body = m_document->getBody(bid); } catch (...) { return; }
    if (body.IsNull()) return;

    const gp_Pln& sketchPln = sk->getPlane();
    gp_Pnt sO = sketchPln.Location();
    gp_Dir sN = sketchPln.Axis().Direction();

    // Two passes - first prefer faces that have inner wires (i.e., faces with
    // holes) since those are usually what the user sketched on; second pass
    // accepts the first geometric match. Tolerances loose enough to survive
    // a save/load + history-replay round trip without being so loose that
    // unrelated parallel faces match.
    auto matchPass = [&](bool requireHoles) -> TopoDS_Face {
        TopoDS_Face hit;
        for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
            TopoDS_Face f = TopoDS::Face(ex.Current());
            Handle(Geom_Surface) surf = BRep_Tool::Surface(f);
            if (surf.IsNull()) continue;
            Handle(Geom_Plane) gpln = Handle(Geom_Plane)::DownCast(surf);
            if (gpln.IsNull()) continue;
            gp_Pln fPln = gpln->Pln();
            gp_Dir fN = fPln.Axis().Direction();
            // Normals parallel (either direction). Tolerance ~0.6° of slack.
            if (std::abs(sN.Dot(fN)) < 0.9999) continue;
            // Sketch origin should lie on the face's plane within 0.05 mm.
            gp_Pnt fO = fPln.Location();
            gp_Vec d(fO, sO);
            double dist = std::abs(d.Dot(gp_Vec(fN)));
            if (dist > 0.05) continue;
            if (requireHoles) {
                // Walk wires - need at least one beyond the outer wire to
                // qualify as a face-with-hole.
                TopoDS_Wire outer = BRepTools::OuterWire(f);
                int wireCount = 0;
                for (TopExp_Explorer we(f, TopAbs_WIRE); we.More(); we.Next()) {
                    ++wireCount;
                }
                if (wireCount < 2 || outer.IsNull()) continue;
            }
            hit = f;
            break;
        }
        return hit;
    };
    TopoDS_Face f = matchPass(/*requireHoles=*/true);
    if (f.IsNull()) f = matchPass(/*requireHoles=*/false);
    if (!f.IsNull()) sk->setSourceFace(f);
}

void Application::refreshHostFaces(const std::set<int>* onlyBodies) {
    if (!m_document) return;
    std::map<int, TopTools_IndexedMapOfShape> faceMaps;   // per host body, built once
    for (int sid : m_document->getAllSketchIds()) {
        auto sk = m_document->getSketch(sid);
        if (!sk || sk->getSourceFace().IsNull() || sk->isDetachedFromBody()) continue;
        const int bid = sk->getSourceBody();
        if (bid < 0) continue;
        if (onlyBodies && !onlyBodies->count(bid)) continue;
        auto it = faceMaps.find(bid);
        if (it == faceMaps.end()) {
            TopTools_IndexedMapOfShape faces;
            try {
                const TopoDS_Shape body = m_document->getBody(bid);
                if (!body.IsNull()) TopExp::MapShapes(body, TopAbs_FACE, faces);
            } catch (...) {}
            it = faceMaps.emplace(bid, std::move(faces)).first;
        }
        if (it->second.Extent() == 0 || it->second.Contains(sk->getSourceFace())) continue;
        sk->setSourceFace(TopoDS_Face());
        ensureSketchSourceFace(sid);
        if (materializr::isVerbose())
            std::fprintf(stderr, "[Sketch] sketch %d: its host body %d changed - face re-derived (%s)\n",
                         sid, bid, sk->getSourceFace().IsNull() ? "none found" : "found");
    }
}

// The body owning a planar face coplanar with `pln` (normals parallel,
// origin on the face plane within 0.05 mm). Used to re-adopt a sketch whose
// body link was severed. First match wins - coplanar-face ambiguity across
// bodies is rare and any match beats a dead link.
int Application::findBodyUnderRegionlessPlane(const gp_Pln& pln) const {
    if (!m_document) return -1;
    const gp_Dir sN = pln.Axis().Direction();
    const gp_Pnt sO = pln.Location();
    for (int bid : m_document->getAllBodyIds()) {
        if (m_document->isBodyMesh(bid)) continue; // reference-only, never a sketch host
        TopoDS_Shape body;
        try { body = m_document->getBody(bid); } catch (...) { continue; }
        if (body.IsNull()) continue;
        for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
            Handle(Geom_Plane) gpln = Handle(Geom_Plane)::DownCast(
                BRep_Tool::Surface(TopoDS::Face(ex.Current())));
            if (gpln.IsNull()) continue;
            const gp_Pln fPln = gpln->Pln();
            if (std::abs(sN.Dot(fPln.Axis().Direction())) < 0.9999) continue;
            gp_Vec d(fPln.Location(), sO);
            if (std::abs(d.Dot(gp_Vec(fPln.Axis().Direction()))) > 0.05)
                continue;
            return bid;
        }
    }
    return -1;
}

int Application::findBodyUnderRegion(const TopoDS_Face& region,
                                     const gp_Pln& plane) const {
    if (region.IsNull()) return -1;
    const gp_Dir sN = plane.Axis().Direction();
    const gp_Pnt sO = plane.Location();
    // 2D-in-plane extent of the region (its footprint), used to confirm the
    // sketch actually sits OVER the candidate face rather than merely sharing
    // its infinite plane. A bounding-box overlap is robust to the region being
    // centred on an existing hole (a centroid/point-in-face test would fail
    // there, since the hole's centre is empty space - which is exactly the
    // "fill the hole" case we must support).
    Bnd_Box regionBox;
    try { BRepBndLib::Add(region, regionBox); } catch (...) { return -1; }
    if (regionBox.IsVoid()) return -1;

    for (int bid : m_document->getAllBodyIds()) {
        if (!m_document->isBodyVisible(bid)) continue;
        if (m_document->isBodyMesh(bid)) continue; // reference-only, never a sketch host
        TopoDS_Shape body;
        try { body = m_document->getBody(bid); } catch (...) { continue; }
        if (body.IsNull()) continue;
        for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
            TopoDS_Face bf = TopoDS::Face(ex.Current());
            Handle(Geom_Surface) surf = BRep_Tool::Surface(bf);
            Handle(Geom_Plane) gpln = Handle(Geom_Plane)::DownCast(surf);
            if (gpln.IsNull()) continue;
            const gp_Pln fPln = gpln->Pln();
            const gp_Dir fN = fPln.Axis().Direction();
            // Coplanar: normals parallel (either sense) and the sketch origin
            // on the face's plane. Same tolerances as ensureSketchSourceFace.
            if (std::abs(sN.Dot(fN)) < 0.9999) continue;
            gp_Vec d(fPln.Location(), sO);
            if (std::abs(d.Dot(gp_Vec(fN))) > 0.05) continue;
            // The region's footprint must overlap this face's footprint -
            // otherwise it's a coplanar sketch sitting off to the side of the
            // body, which should stay free-floating.
            Bnd_Box faceBox;
            try { BRepBndLib::Add(bf, faceBox); } catch (...) { continue; }
            if (faceBox.IsVoid() || faceBox.IsOut(regionBox)) continue;
            return bid;
        }
    }
    return -1;
}

void Application::combineSketches(const std::vector<int>& ids) {
    if (ids.size() < 2 || !m_document) return;
    auto target = m_document->getSketch(ids.front());
    if (!target) return;

    // Keep only the others that are COPLANAR with the target (parallel plane +
    // lying on it). Combining non-coplanar sketches has no meaning.
    const gp_Pln& tp = target->getPlane();
    gp_Vec tN(tp.Axis().Direction());
    gp_Pnt tO = tp.Location();
    std::vector<int> coplanar;
    for (size_t i = 1; i < ids.size(); ++i) {
        auto sk = m_document->getSketch(ids[i]);
        if (!sk) continue;
        const gp_Pln& sp = sk->getPlane();
        gp_Vec sN(sp.Axis().Direction());
        if (std::abs(sN.Dot(tN)) < 0.999) continue;
        gp_Vec d(sp.Location().X() - tO.X(), sp.Location().Y() - tO.Y(),
                 sp.Location().Z() - tO.Z());
        if (std::abs(d.Dot(tN)) > 0.05) continue;
        coplanar.push_back(ids[i]);
    }
    if (coplanar.empty()) {
        showToast(materializr::tr("Combine needs sketches that share a plane."));
        return;
    }

    auto op = std::make_unique<CombineSketchesOp>();
    op->setTarget(ids.front(), *target);
    for (int oid : coplanar) {
        auto sk = m_document->getSketch(oid);
        if (sk) op->addOther(oid, *sk, m_document->getSketchName(oid),
                             m_document->isSketchVisible(oid));
    }
    if (m_history->pushOperation(std::move(op), *m_document)) {
        m_selection->clear();
        markDirty();
        std::fprintf(stdout, "Combined %d sketch(es) into %d\n",
                     static_cast<int>(coplanar.size()), ids.front());
    }
}

void Application::duplicateSketch(int sketchId) {
    if (!m_document || !m_history) return;
    auto src = m_document->getSketch(sketchId);
    if (!src) return;

    // Independent deep copy: geometry, constraints and plane come along. The
    // deep copy also carries the source's body/face link, but
    // DuplicateSketchOp::execute severs it (issue #21) so the copy is a
    // standalone sketch with its own id - editing, push/pull or extrude never
    // touches the original or the body built from it, and instead makes a new one.
    auto copy = std::make_shared<Sketch>(*src);

    std::string base = m_document->getSketchName(sketchId);
    if (base.empty()) base = "Sketch";
    const std::string name = base + " copy";

    auto op = std::make_unique<DuplicateSketchOp>();
    op->setCopy(copy, sketchId, name);
    DuplicateSketchOp* raw = op.get();  // valid while History owns the op
    if (m_history->pushOperation(std::move(op), *m_document)) {
        markDirty();
        std::fprintf(stdout, "Duplicated sketch %d -> %d\n",
                     sketchId, raw->newSketchId());
        showToast(materializr::trFormat("Duplicated \"%s\" - edit the copy freely "
                                        "(e.g. resize holes); the original is untouched.", base));
    }
}

// Bodies that an applied extrude / push-pull / lathe built from this sketch
// CREATED and that still exist. Bodies such steps only modified (a Subtract
// cutting into a bigger part) are deliberately not included.
std::vector<int> Application::bodiesCreatedFromSketch(int sketchId) const {
    std::vector<int> out;
    if (!m_history || !m_document) return out;
    const std::vector<int> alive = m_document->getAllBodyIds();
    for (int i = 0; i <= m_history->currentStep() && i < m_history->stepCount(); ++i) {
        const Operation* op = m_history->getStep(i);
        if (!op || !op->isEnabled() || !materializr::opBuiltFromSketch(op, sketchId)) continue;
        for (int id : op->captureDiff().created)
            if (std::find(alive.begin(), alive.end(), id) != alive.end() &&
                std::find(out.begin(), out.end(), id) == out.end())
                out.push_back(id);
    }
    return out;
}

void Application::deleteSketch(int sketchId) {
    if (!m_document || !m_history) return;
    auto op = std::make_unique<DeleteSketchOp>();
    op->setSketchId(sketchId);
    // The bodies go in the same step, so one Undo restores the sketch and
    // everything built from it.
    if (m_deleteSketchRemovesBodies) {
        const std::vector<int> made = bodiesCreatedFromSketch(sketchId);
        for (int bodyId : made)
            op->addBodyDelete(bodyId);
        // A step built from the sketch that only CUT into (or stamped onto) an
        // existing body has no body of its own to delete: it is switched off in
        // this same step, so the body it shaped is rebuilt without it.
        for (int i = 0; i <= m_history->currentStep() && i < m_history->stepCount(); ++i) {
            Operation* step = const_cast<Operation*>(m_history->getStep(i));
            if (!step || !step->isEnabled() || !materializr::opBuiltFromSketch(step, sketchId))
                continue;
            const OperationDiff d = step->captureDiff();
            bool madeBody = false;
            for (int c : d.created)
                if (std::find(made.begin(), made.end(), c) != made.end()) madeBody = true;
            if (!madeBody && !d.modifiedBefore.empty()) op->addSuppressedStep(step);
        }
    }
    if (m_history->pushOperation(std::move(op), *m_document)) {
        if (m_selection) m_selection->clear();
        markDirty();
    }
}

void Application::enterSketchMode() {
    // If a planar face is selected, route through enterSketchOnFace for consistency
    if (m_selection && m_selection->hasSelectedFaces()) {
        const auto& sel = m_selection->getSelection();
        for (const auto& entry : sel) {
            if (entry.type == SelectionType::Face && !entry.shape.IsNull()) {
                enterSketchOnFace(TopoDS::Face(entry.shape), entry.bodyId);
                return;
            }
        }
    }

    m_activeSketch = std::make_shared<Sketch>();
    m_sketchSolver = std::make_unique<SketchSolver>();
    m_activeSketchId = -1;

    m_sketchTool->setSketch(m_activeSketch.get());
    m_sketchTool->setSolver(m_sketchSolver.get());
    m_sketchSolver->setSketch(m_activeSketch.get());
    m_sketchTool->setMode(SketchToolMode::Line);
    m_inSketchMode = true;
    m_sketchEntryHistoryStep = m_history ? m_history->currentStep() : -1;
    m_sketchUndoFloorStep = m_sketchEntryHistoryStep;
    if (m_history) m_history->setUndoFloor(m_sketchUndoFloorStep);  // no undo past sketch entry
    markSketchSynced();   // the model matches the sketch as it is on entry
    refreshCoplanarReferences();
    m_toolbar->setSketchMode(true);
    // Fresh sketch session: drop any stale Dimension edit-popup state left
    // over from a previous session (e.g. Esc/undo left m_dimEditingId set
    // without the popup ever closing) so it can't reopen against a
    // constraint id from a different sketch.
    m_dimOpenEditRequested = false;
    m_dimEditingId = -1;
    m_dimPopupConsumedEsc = false;
    alignCameraToActiveSketch();
}

void Application::enterSketchOnPlane(const gp_Pln& plane) {
    // Start a fresh, freestanding sketch on a world base plane (no source face),
    // so the user can model from scratch with no existing body. Drawing tools,
    // the adjustable grid and the ortho camera all come from the shared sketch
    // path via alignCameraToActiveSketch() / renderSketchTools().
    m_activeSketch = std::make_shared<Sketch>();
    m_sketchSolver = std::make_unique<SketchSolver>();
    m_activeSketchId = -1;

    m_activeSketch->setPlane(plane);

    m_sketchTool->setSketch(m_activeSketch.get());
    m_sketchTool->setSolver(m_sketchSolver.get());
    m_sketchSolver->setSketch(m_activeSketch.get());
    m_sketchTool->setMode(SketchToolMode::Line);
    m_inSketchMode = true;
    m_sketchEntryHistoryStep = m_history ? m_history->currentStep() : -1;
    m_sketchUndoFloorStep = m_sketchEntryHistoryStep;
    if (m_history) m_history->setUndoFloor(m_sketchUndoFloorStep);  // no undo past sketch entry
    markSketchSynced();   // the model matches the sketch as it is on entry
    refreshCoplanarReferences();
    m_toolbar->setSketchMode(true);
    // Fresh sketch session: drop any stale Dimension edit-popup state left
    // over from a previous session (e.g. Esc/undo left m_dimEditingId set
    // without the popup ever closing) so it can't reopen against a
    // constraint id from a different sketch.
    m_dimOpenEditRequested = false;
    m_dimEditingId = -1;
    m_dimPopupConsumedEsc = false;
    alignCameraToActiveSketch();
}

bool Application::faceIsPlanar(const TopoDS_Face& face) const {
    Handle(Geom_Surface) s = BRep_Tool::Surface(face);
    if (s.IsNull()) return false;
    if (s->IsKind(STANDARD_TYPE(Geom_Plane))) return true;
    GeomLib_IsPlanarSurface tester(s, 1.0e-7);
    return tester.IsPlanar();
}

void Application::enterSketchOnFace(const TopoDS_Face& face, int sourceBodyId) {
    // A pick that failed body attribution (bodyId -1) severs the sketch-body
    // link for the sketch's whole life: sourceFace can't rebind after
    // reload, the centroid/centre snaps die, and Subtract loses its target
    // (Steve's cap sketch saved with sourceBody=-1 - every centre fix was
    // inert on it). Recover the link: the body CONTAINING the picked face
    // is the source.
    if (sourceBodyId < 0 && m_document) {
        for (int id : m_document->getAllBodyIds()) {
            TopoDS_Shape b;
            try { b = m_document->getBody(id); } catch (...) { continue; }
            if (b.IsNull()) continue;
            for (TopExp_Explorer fx(b, TopAbs_FACE); fx.More(); fx.Next()) {
                if (fx.Current().IsSame(face)) { sourceBodyId = id; break; }
            }
            if (sourceBodyId >= 0) break;
        }
        std::fprintf(stderr, "[Sketch] on-face pick had no body id - "
                             "recovered body=%d\n", sourceBodyId);
    }
    // Sketching needs a FLAT face. A curved face (cylinder / sphere / fillet)
    // has no single plane - we'd otherwise drop the sketch onto a tangent plane
    // at an arbitrary point on the curve, which isn't useful and a construction
    // plane (Add Plane…) covers properly. Refuse with guidance.
    //
    // Detect planarity GEOMETRICALLY, not by surface type: a face can be flat
    // while backed by a non-Geom_Plane surface - e.g. a slanted side face
    // produced by scaling a box's top into a frustum is a planar trapezoid on a
    // ruled/BSpline surface. A literal Geom_Plane type-check called those
    // "curved" by mistake. GeomLib_IsPlanarSurface accepts the flat ones (and
    // recovers their plane) while still rejecting genuinely warped faces.
    gp_Pln pln;
    {
        Handle(Geom_Surface) s = BRep_Tool::Surface(face);
        bool planar = false;
        if (!s.IsNull()) {
            if (s->IsKind(STANDARD_TYPE(Geom_Plane))) {
                pln = Handle(Geom_Plane)::DownCast(s)->Pln();
                planar = true;
            } else {
                GeomLib_IsPlanarSurface tester(s, 1.0e-7);
                if (tester.IsPlanar()) { pln = tester.Plan(); planar = true; }
            }
        }
        if (!planar) {
            showToast(materializr::tr("Can't sketch on a curved face - use Add "
                                      "Plane\xE2\x80\xA6 to place a construction plane."));
            return;
        }
    }

    // For an imported MESH face, the recovered plane is an arbitrary seed
    // triangle's plane (UnifySameDomain keeps a seed, it doesn't best-fit), which
    // at low import accuracy can be visibly tilted from the flat you picked. Best-
    // fit the plane to the face's actual triangulation - an area-weighted normal +
    // centroid - so the sketch lands on the region's true average plane. This is
    // what makes "sketch on a flat-ish face" reliable regardless of import accuracy.
    if (sourceBodyId >= 0 && m_document && m_document->isBodyMesh(sourceBodyId)) {
        TopLoc_Location loc;
        Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull()) {
            materializr::meshWithFallback(face, 0.1, 0.5, false);
            tri = BRep_Tool::Triangulation(face, loc);
        }
        if (!tri.IsNull() && tri->NbTriangles() > 0) {
            const gp_Trsf& trsf = loc.Transformation();
            const bool hasX = !loc.IsIdentity();
            gp_Vec nSum(0.0, 0.0, 0.0);
            gp_XYZ cSum(0.0, 0.0, 0.0);
            double aSum = 0.0;
            for (int i = 1; i <= tri->NbTriangles(); ++i) {
                int a, b, c;
                tri->Triangle(i).Get(a, b, c);
                gp_Pnt p1 = tri->Node(a), p2 = tri->Node(b), p3 = tri->Node(c);
                if (hasX) { p1.Transform(trsf); p2.Transform(trsf); p3.Transform(trsf); }
                const gp_Vec cross = gp_Vec(p1, p2).Crossed(gp_Vec(p1, p3)); // 2·area·n̂
                const double area = cross.Magnitude();
                nSum += cross;
                cSum += (p1.XYZ() + p2.XYZ() + p3.XYZ()) * (area / 3.0);
                aSum += area;
            }
            if (nSum.Magnitude() > 1e-12 && aSum > 1e-12) {
                pln = gp_Pln(gp_Pnt(cSum / aSum), gp_Dir(nSum));
            }
        }
    }

    // Align the sketch plane's X axis to the face's own geometry. The plane
    // recovered from the surface uses the surface's intrinsic parametric X,
    // which a boolean or a loft can leave rotated any which way.
    //
    // The rule lives in modeling/SketchPlaneAxis.h so it can be tested - ctest
    // cannot see src/app, and this heuristic has now misfired twice: once on a
    // lofted cap (fixed by following the longest edge) and once on a symmetric
    // taper, whose two LONGEST edges are its diagonals, so the grid rotated to
    // a diagonal on a part built symmetric about a world axis.
    {
        const gp_Ax3& cur = pln.Position();
        const gp_Dir x = materializr::sketchPlaneXDirection(
            face, cur.Direction(), cur.XDirection());
        pln = gp_Pln(gp_Ax3(cur.Location(), cur.Direction(), x));
    }

    // Whether the plane origin below ends up on the face's true centre -
    // the refs builder then adds (0,0) as a snappable point so the centre
    // is directly clickable.
    bool faceCenterAnchored = false;

    // THREADED body cap: the Thread step in history knows the TRUE axis
    // (kept accurate through resize/move/cascade by the face-ref and
    // coaxial re-resolution), so anchor there DIRECTLY - it outranks any
    // geometric fitting. Fitting is unreliable on threaded caps: a cap cut
    // inside the groove span has NO crest arc on its boundary, and the
    // only exact circle left is the sweep's construction arc, centred at
    // the surface's parametric origin ~0.3 mm off-axis - the fitted anchor
    // adopted it and the true centre stopped snapping (2026-07-21
    // regression, Steve's second poke).
    {
        glm::vec2 c2;
        if (threadAxisCenter2d(sourceBodyId, pln, c2)) {
            const gp_Ax3& ax = pln.Position();
            const gp_Pnt& O = ax.Location();
            const gp_Dir Xd = ax.XDirection();
            const gp_Dir Yd = ax.YDirection();
            gp_Pnt p(O.X() + Xd.X() * c2.x + Yd.X() * c2.y,
                     O.Y() + Xd.Y() * c2.x + Yd.Y() * c2.y,
                     O.Z() + Xd.Z() * c2.x + Yd.Z() * c2.y);
            pln = gp_Pln(gp_Ax3(p, ax.Direction(), Xd));
            faceCenterAnchored = true;
        }
    }

    // Re-anchor the plane ORIGIN to the face's natural centre. A boolean-
    // generated plane's origin is arbitrary, and everything hangs off it:
    // typed coordinates, the snap-to-grid lattice, the drawn face grid. If
    // the face boundary is dominated by concentric circular edges (a rod
    // cap - including a threaded one, whose crest arcs survive the groove
    // runout - or an annulus), their shared centre is the body axis: put
    // (0,0) there. Faces without a dominant circle keep the surface origin.
    if (!faceCenterAnchored) {
        const gp_Ax3& ax = pln.Position();
        const gp_Dir n = ax.Direction();
        struct Cluster { gp_Pnt center; double sweep = 0.0; };
        std::vector<Cluster> clusters;
        for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
            BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
            if (c.GetType() != GeomAbs_Circle) continue;
            gp_Circ circ = c.Circle();
            // In-plane circles only: axis parallel to the sketch normal and
            // centre on the plane.
            if (std::abs(circ.Axis().Direction().Dot(n)) < 0.9999) continue;
            gp_Pnt cc = circ.Location();
            gp_Vec toC(ax.Location(), cc);
            if (std::abs(toC.Dot(gp_Vec(n))) > 1e-3) continue;
            double sweep = std::abs(c.LastParameter() - c.FirstParameter());
            bool merged = false;
            for (auto& cl : clusters) {
                if (cl.center.Distance(cc) < 1e-4) {
                    cl.sweep += sweep;
                    merged = true;
                    break;
                }
            }
            if (!merged) clusters.push_back({cc, sweep});
        }
        const Cluster* best = nullptr;
        for (const auto& cl : clusters)
            if (!best || cl.sweep > best->sweep) best = &cl;
        if (best && best->sweep >= M_PI) {
            pln = gp_Pln(gp_Ax3(best->center, n, ax.XDirection()));
            faceCenterAnchored = true;
        }

        // Swept / lofted caps defeat the analytic scan: every boundary edge
        // is a BSPLINE even when geometrically circular (probe_capface: a
        // swept-thread rod's top face is 4 BSplines with the plane origin
        // 0.64 mm off-axis). Fit a circle to the OUTER wire instead, then
        // TRIM to the outermost band - the crest arcs lie exactly on the
        // body radius while the groove runout dips inward, so the trimmed
        // refit converges on the true axis.
        if (!faceCenterAnchored) {
            const gp_Pnt O = ax.Location();
            const gp_Dir Xd = ax.XDirection();
            const gp_Dir Yd = ax.YDirection();
            std::vector<std::pair<double, double>> pts;
            try {
                TopoDS_Wire ow = BRepTools::OuterWire(face);
                if (!ow.IsNull()) {
                    for (TopExp_Explorer ex(ow, TopAbs_EDGE); ex.More();
                         ex.Next()) {
                        BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
                        const int N = 40;
                        for (int i = 0; i <= N; ++i) {
                            double u = c.FirstParameter() +
                                       (c.LastParameter() -
                                        c.FirstParameter()) * i / N;
                            gp_Pnt p = c.Value(u);
                            gp_Vec v(O, p);
                            pts.emplace_back(v.Dot(gp_Vec(Xd)),
                                             v.Dot(gp_Vec(Yd)));
                        }
                    }
                }
            } catch (...) { pts.clear(); }
            // Algebraic (Kasa) circle fit: x²+y² = 2ax + 2by + c.
            auto fit = [](const std::vector<std::pair<double, double>>& q,
                          double& a, double& b, double& r) -> bool {
                if (q.size() < 8) return false;
                double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
                double sz = 0, sxz = 0, syz = 0;
                const double m = static_cast<double>(q.size());
                for (const auto& p : q) {
                    const double x = p.first, y = p.second;
                    const double z = x * x + y * y;
                    sx += x; sy += y; sxx += x * x; syy += y * y;
                    sxy += x * y; sz += z; sxz += x * z; syz += y * z;
                }
                // Solve [sxx sxy sx; sxy syy sy; sx sy m]·[A B C]ᵀ =
                // [sxz syz sz]ᵀ with A=2a, B=2b, C=r²−a²−b².
                const double d = sxx * (syy * m - sy * sy) -
                                 sxy * (sxy * m - sy * sx) +
                                 sx * (sxy * sy - syy * sx);
                if (std::abs(d) < 1e-12) return false;
                const double A = (sxz * (syy * m - sy * sy) -
                                  sxy * (syz * m - sy * sz) +
                                  sx * (syz * sy - syy * sz)) / d;
                const double B = (sxx * (syz * m - sz * sy) -
                                  sxz * (sxy * m - sy * sx) +
                                  sx * (sxy * sz - syz * sx)) / d;
                const double C = (sxx * (syy * sz - sy * syz) -
                                  sxy * (sxy * sz - sx * syz) +
                                  sxz * (sxy * sy - syy * sx)) / d;
                a = A * 0.5; b = B * 0.5;
                const double r2 = C + a * a + b * b;
                if (r2 <= 0.0) return false;
                r = std::sqrt(r2);
                return true;
            };
            // RANSAC over LOCAL sample triples. Least-squares-then-trim
            // converges to the wrong centre here (verified in simulation:
            // the one-sided groove dip biases the initial fit, and trimming
            // then keeps the wrong band, landing 0.6 mm off with a
            // plausible residual). But the boundary CONTAINS exact circular
            // arcs - the crest flat crosses the top plane as a true arc of
            // the body radius (and the root flat as a concentric one) - so
            // circles through nearby sample triples hit the axis exactly.
            // Best-inlier circle wins at a TIGHT tolerance (the samples are
            // exact BRep evaluations); Kasa-refit the inliers. Straight
            // edges produce near-infinite radii - capped against the
            // boundary size - and sloppy fits die on the tight RMS gate.
            const size_t np = pts.size();
            if (np >= 24) {
                double xLo = 1e300, xHi = -1e300, yLo = 1e300, yHi = -1e300;
                for (const auto& p : pts) {
                    xLo = std::min(xLo, p.first);  xHi = std::max(xHi, p.first);
                    yLo = std::min(yLo, p.second); yHi = std::max(yHi, p.second);
                }
                const double diag = std::hypot(xHi - xLo, yHi - yLo);
                const double tol = 1e-3;
                size_t bestInl = 0;
                double bx = 0, by = 0, br = 0;
                for (size_t k : {size_t(2), size_t(5), size_t(10)}) {
                    for (size_t i = 0; i < np; ++i) {
                        const auto& p1 = pts[i];
                        const auto& p2 = pts[(i + k) % np];
                        const auto& p3 = pts[(i + 2 * k) % np];
                        const double d =
                            2.0 * (p1.first * (p2.second - p3.second) +
                                   p2.first * (p3.second - p1.second) +
                                   p3.first * (p1.second - p2.second));
                        if (std::abs(d) < 1e-12) continue;
                        const double z1 = p1.first * p1.first +
                                          p1.second * p1.second;
                        const double z2 = p2.first * p2.first +
                                          p2.second * p2.second;
                        const double z3 = p3.first * p3.first +
                                          p3.second * p3.second;
                        const double ux = (z1 * (p2.second - p3.second) +
                                           z2 * (p3.second - p1.second) +
                                           z3 * (p1.second - p2.second)) / d;
                        const double uy = (z1 * (p3.first - p2.first) +
                                           z2 * (p1.first - p3.first) +
                                           z3 * (p2.first - p1.first)) / d;
                        const double r = std::hypot(p1.first - ux,
                                                    p1.second - uy);
                        if (r < 0.1 || r > 2.0 * diag) continue;
                        // Only ENCLOSING circles qualify - no boundary
                        // sample may lie outside. Steve's real cap carries
                        // TWO exact arcs: the crest arc on the true axis
                        // AND a sweep-construction arc (r 7.38, centred
                        // 0.64 mm off-axis at the surface origin) that WON
                        // by 44 inliers to 43, anchoring the grid off-
                        // kilter. The crest circle encloses every sample;
                        // the impostor leaves the whole crest band outside.
                        size_t inl = 0;
                        bool enclosing = true;
                        for (const auto& p : pts) {
                            const double d2 = std::hypot(p.first - ux,
                                                         p.second - uy);
                            if (std::abs(d2 - r) < tol) ++inl;
                            if (d2 > r + 0.02) { enclosing = false; break; }
                        }
                        if (!enclosing) continue;
                        if (inl > bestInl) {
                            bestInl = inl; bx = ux; by = uy; br = r;
                        }
                    }
                }
                // The winning circle must be a DOMINANT boundary feature,
                // not an incidental one - a rounded-rectangle face's corner
                // fillet is a perfect exact arc (12% of samples) whose
                // centre is NOT where anyone wants the origin. The threaded
                // cap's crest arc carries ~26% of samples; a plain circular
                // boundary carries ~all of them.
                if (bestInl >= 16 && bestInl * 5 >= np) {
                    std::vector<std::pair<double, double>> inliers;
                    for (const auto& p : pts)
                        if (std::abs(std::hypot(p.first - bx,
                                                p.second - by) - br) < tol)
                            inliers.push_back(p);
                    double fa, fb, fr;
                    if (fit(inliers, fa, fb, fr)) {
                        double rms = 0.0;
                        for (const auto& p : inliers) {
                            const double dr = std::hypot(p.first - fa,
                                                         p.second - fb) - fr;
                            rms += dr * dr;
                        }
                        rms = std::sqrt(rms / inliers.size());
                        if (rms <= 1e-3) {
                            gp_Pnt c3d(O.X() + Xd.X() * fa + Yd.X() * fb,
                                       O.Y() + Xd.Y() * fa + Yd.Y() * fb,
                                       O.Z() + Xd.Z() * fa + Yd.Z() * fb);
                            pln = gp_Pln(gp_Ax3(c3d, n, Xd));
                            faceCenterAnchored = true;
                        }
                    }
                }
            }
        }
    }

    m_activeSketch = std::make_shared<Sketch>();
    m_sketchSolver = std::make_unique<SketchSolver>();
    m_activeSketchId = -1;

    // Remember which body this face belongs to so a later Subtract (and other
    // body-relative ops) know what to cut from. Every face-sketch entry point
    // routes through here, so setting it here keeps the source body consistent.
    //
    // EXCEPT on a mesh body, which is a REFERENCE body: an imported STL is a
    // tessellation, not a modelled solid. You sketch on it to trace and snap
    // against real geometry - that still works, the face references gathered
    // below are what provide it - but it is not a modelling host. It has no
    // analytic topology to cut into, and it can never be re-derived, so a
    // parametric link to it is a promise we cannot keep.
    //
    // Binding to it made every body-relative op aim at the mesh: drawing a
    // profile on an STL face and extruding it pushed/pulled INTO the STL
    // instead of making a new body (Steve, 2026-08-03). Left free-floating, the
    // extrude takes the targetBody < 0 path and creates a new body, which is
    // what tracing a reference part is for.
    const bool meshHost = sourceBodyId >= 0 && m_document &&
                          m_document->isBodyMesh(sourceBodyId);
    m_activeSketch->setSourceBody(meshHost ? -1 : sourceBodyId);

    {
        // `pln` was computed above and already handles planar faces whose surface
        // isn't a literal Geom_Plane (scaled-frustum side faces, lofted flats,
        // etc.). Align `pln` to the face's true topological normal via
        // BRepGProp_Face rather than assuming GeomLib_IsPlanarSurface::Plan()
        // matches dS/du x dS/dv (it picks an arbitrary sign, so flipping on
        // TopAbs_REVERSED alone left half of flat B-spline faces pointing in).
        gp_Pnt pOnFace = pln.Location();
        bool haveFacePoint = false;
        try {
            BRepGProp_Face gf(face);
            double u1, u2, v1, v2;
            gf.Bounds(u1, u2, v1, v2);
            gp_Vec nv;
            gf.Normal(0.5 * (u1 + u2), 0.5 * (v1 + v2), pOnFace, nv);
            if (nv.Magnitude() > 1e-9) {
                haveFacePoint = true;
                if (nv.Dot(gp_Vec(pln.Position().Direction())) < 0.0) {
                    gp_Ax3 ax = pln.Position();
                    ax.ZReverse();
                    pln = gp_Pln(ax);
                }
            }
        } catch (...) {
            if (face.Orientation() == TopAbs_REVERSED) {
                gp_Ax3 ax = pln.Position();
                ax.ZReverse();
                pln = gp_Pln(ax);
            }
        }

        // Verify solid outward direction using the solid classifier from a real
        // point on the face with an adaptive offset (thin parts like a 0.8 mm
        // wing were pierced straight through by a fixed 1.0 mm probe, and bbox
        // centres can land outside curved faces). For open surface/shell bodies
        // (or if solid classification is inconclusive), orient toward the side
        // of the face the camera is viewing so sketching never spins it away.
        bool isSolidHost = false;
        bool solidSideConfirmed = false;
        if (sourceBodyId >= 0 && m_document) {
            try {
                const TopoDS_Shape& body = m_document->getBody(sourceBodyId);
                if (!body.IsNull() && TopExp_Explorer(body, TopAbs_SOLID).More()) {
                    isSolidHost = true;
                    Bnd_Box bb;
                    BRepBndLib::Add(body, bb);
                    double eps = 0.05;
                    if (!bb.IsVoid()) {
                        double xmin, ymin, zmin, xmax, ymax, zmax;
                        bb.Get(xmin, ymin, zmin, xmax, ymax, zmax);
                        const double minDim = std::min({xmax - xmin, ymax - ymin, zmax - zmin});
                        eps = std::clamp(0.05 * minDim, 1e-3, 0.5);
                        if (!haveFacePoint) {
                            Bnd_Box fbb;
                            BRepBndLib::Add(face, fbb);
                            if (!fbb.IsVoid()) {
                                fbb.Get(xmin, ymin, zmin, xmax, ymax, zmax);
                                pOnFace = gp_Pnt((xmin + xmax) * 0.5,
                                                 (ymin + ymax) * 0.5,
                                                 (zmin + zmax) * 0.5);
                            }
                        }
                    }
                    gp_Dir nd = pln.Position().Direction();
                    gp_Pnt fwd(pOnFace.X() + nd.X() * eps,
                               pOnFace.Y() + nd.Y() * eps,
                               pOnFace.Z() + nd.Z() * eps);
                    gp_Pnt back(pOnFace.X() - nd.X() * eps,
                                pOnFace.Y() - nd.Y() * eps,
                                pOnFace.Z() - nd.Z() * eps);
                    BRepClass3d_SolidClassifier fwdCls(body, fwd,  1e-6);
                    BRepClass3d_SolidClassifier backCls(body, back, 1e-6);
                    bool fwdIsIn  = (fwdCls.State()  == TopAbs_IN);
                    bool backIsIn = (backCls.State() == TopAbs_IN);
                    if (fwdIsIn != backIsIn) {
                        solidSideConfirmed = true;
                        if (fwdIsIn) {
                            gp_Ax3 ax = pln.Position();
                            ax.ZReverse();
                            pln = gp_Pln(ax);
                        }
                    }
                }
            } catch (...) {}
        }
        if ((!isSolidHost || !solidSideConfirmed) && m_viewport) {
            const Camera& cam = m_viewport->getCamera();
            const glm::vec3 toCam = cam.isOrthographic()
                ? (cam.getPosition() - cam.getTarget())
                : (cam.getPosition() - glm::vec3(static_cast<float>(pOnFace.X()),
                                                 static_cast<float>(pOnFace.Y()),
                                                 static_cast<float>(pOnFace.Z())));
            const gp_Dir nd = pln.Position().Direction();
            const double viewDot =
                toCam.x * nd.X() + toCam.y * nd.Y() + toCam.z * nd.Z();
            if (viewDot < 0.0) {
                gp_Ax3 ax = pln.Position();
                ax.ZReverse();
                pln = gp_Pln(ax);
            }
        }
        m_activeSketch->setPlane(pln);
        m_activeSketch->setSourceFace(face);
        // The plane origin IS the true centre when anchored - publish it as
        // the sketch's centre snap (outranks + suppresses the area
        // centroid; see SketchTool).
        if (faceCenterAnchored)
            m_activeSketch->setCenterPoint(glm::vec2(0.0f));
        std::fprintf(stderr, "[Sketch] on-face: body=%d anchored=%d "
                             "origin=(%.4f, %.4f, %.4f)\n",
                     sourceBodyId, faceCenterAnchored ? 1 : 0,
                     pln.Location().X(), pln.Location().Y(),
                     pln.Location().Z());

        // Walk the face's vertices and edges, project them onto the sketch
        // plane in 2D, and stash them on the Sketch as reference geometry.
        // The inference snap reads these so the cursor can land on the host
        // face's existing corners / edge midpoints / straight edges even
        // before any sketch elements are drawn.
        {
            Sketch::FaceReference refs;
            const gp_Ax3& ax3 = pln.Position();
            gp_Pnt O = ax3.Location();
            gp_Dir Xd = ax3.XDirection();
            gp_Dir Yd = ax3.YDirection();
            gp_Dir Nd = ax3.Direction();
            auto project = [&](const gp_Pnt& p) -> glm::vec2 {
                double dx = p.X() - O.X();
                double dy = p.Y() - O.Y();
                double dz = p.Z() - O.Z();
                double u = dx * Xd.X() + dy * Xd.Y() + dz * Xd.Z();
                double v = dx * Yd.X() + dy * Yd.Y() + dz * Yd.Z();
                return glm::vec2(static_cast<float>(u), static_cast<float>(v));
            };
            // Signed distance of a 3D point from the sketch plane (along normal).
            auto planeDist = [&](const gp_Pnt& p) -> double {
                return (p.X() - O.X()) * Nd.X() + (p.Y() - O.Y()) * Nd.Y() +
                       (p.Z() - O.Z()) * Nd.Z();
            };
            auto dedup = [](std::vector<glm::vec2>& v, glm::vec2 p) {
                for (const auto& q : v) {
                    if (glm::length(q - p) < 1e-4f) return;
                }
                v.push_back(p);
            };
            auto dedupLine = [](std::vector<std::pair<glm::vec2, glm::vec2>>& v,
                                glm::vec2 a, glm::vec2 b) {
                for (const auto& q : v) {
                    if ((glm::length(q.first - a) < 1e-4f && glm::length(q.second - b) < 1e-4f) ||
                        (glm::length(q.first - b) < 1e-4f && glm::length(q.second - a) < 1e-4f))
                        return;
                }
                v.emplace_back(a, b);
            };
            auto dedupCircle = [](std::vector<Sketch::FaceReference::Circle>& v,
                                  const Sketch::FaceReference::Circle& c) {
                for (const auto& q : v) {
                    if (glm::length(q.center - c.center) < 1e-4f &&
                        std::abs(q.radius - c.radius) < 1e-4f)
                        return;
                }
                v.push_back(c);
            };

            // Project one face's vertices and edges into the sketch plane and
            // append them to the reference set. Reused for the host face and
            // each neighbouring face so the cursor can snap to the body's
            // nearby corners / edges (Fusion-style projected geometry).
            auto processFace = [&](const TopoDS_Face& f3d) {
                // Vertices - the face's corner points. IN-PLANE ONLY: a
                // neighbouring face's out-of-plane vertex (e.g. where two
                // fillets meet ABOVE the sketch face) projected straight down
                // becomes an invisible magnet inside the sketch area - it
                // hover-charges and pulls clicks off the grid even though the
                // cursor never went near the real 3D edge (Steve's report).
                const double kPlaneTol = 1e-3;
                for (TopExp_Explorer ex(f3d, TopAbs_VERTEX); ex.More(); ex.Next()) {
                    gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(ex.Current()));
                    if (std::abs(planeDist(p)) > kPlaneTol) continue;
                    dedup(refs.points, project(p));
                }
                // Edges - straight edges become reference lines (+ midpoint);
                // in-plane circles become true circle refs for continuous
                // perimeter snapping; everything else is sampled to points.
                for (TopExp_Explorer ex(f3d, TopAbs_EDGE); ex.More(); ex.Next()) {
                    TopoDS_Edge edge = TopoDS::Edge(ex.Current());
                    BRepAdaptor_Curve curve(edge);
                    double f = curve.FirstParameter();
                    double l = curve.LastParameter();
                    gp_Pnt pStart, pEnd, pMid;
                    curve.D0(f, pStart);
                    curve.D0(l, pEnd);
                    curve.D0(0.5 * (f + l), pMid);
                    // IN-PLANE ONLY (see the vertex gate above): out-of-plane
                    // neighbour edges (walls, fillets rising off the face)
                    // projected down are phantom snap geometry, not something
                    // the user can see or aim at. Shared edges, the host
                    // perimeter and in-plane rims all pass untouched.
                    if (std::abs(planeDist(pStart)) > kPlaneTol ||
                        std::abs(planeDist(pEnd))   > kPlaneTol ||
                        std::abs(planeDist(pMid))   > kPlaneTol)
                        continue;
                    glm::vec2 a = project(pStart);
                    glm::vec2 b = project(pEnd);
                    if (curve.GetType() == GeomAbs_Line) {
                        dedupLine(refs.lines, a, b);
                        dedup(refs.points, 0.5f * (a + b)); // midpoint
                    } else if (curve.GetType() == GeomAbs_Circle) {
                        gp_Circ circ = curve.Circle();
                        dedup(refs.points, project(circ.Location()));
                        // A circle lies *in* the sketch plane when its axis is
                        // parallel to the plane normal and its centre sits on
                        // the plane. Only then does it project to a true circle
                        // we can snap to continuously; otherwise it foreshortens
                        // to an ellipse, so we fall back to sampled points.
                        bool inPlane =
                            std::abs(circ.Axis().Direction().Dot(Nd)) > 0.999 &&
                            std::abs(planeDist(circ.Location())) < 1e-4;
                        if (inPlane) {
                            Sketch::FaceReference::Circle fc;
                            fc.center = project(circ.Location());
                            fc.radius = static_cast<float>(circ.Radius());
                            const float TWO_PI = 2.0f * static_cast<float>(M_PI);
                            if (std::abs((l - f) - 2.0 * M_PI) < 1e-6) {
                                fc.startAngle = 0.0f;
                                fc.sweep = TWO_PI;
                            } else {
                                // Build the CCW span (in projected 2D) bounded by
                                // the edge's start/end and verified to pass
                                // through its midpoint param.
                                gp_Pnt pm;
                                curve.D0(0.5 * (f + l), pm);
                                glm::vec2 m2 = project(pm);
                                float a0 = std::atan2(a.y - fc.center.y, a.x - fc.center.x);
                                float a1 = std::atan2(b.y - fc.center.y, b.x - fc.center.x);
                                float am = std::atan2(m2.y - fc.center.y, m2.x - fc.center.x);
                                auto ccw = [&](float from, float to) {
                                    float d = to - from;
                                    while (d < 0.0f) d += TWO_PI;
                                    while (d >= TWO_PI) d -= TWO_PI;
                                    return d;
                                };
                                if (ccw(a0, am) <= ccw(a0, a1)) {
                                    fc.startAngle = a0;
                                    fc.sweep = ccw(a0, a1);
                                } else {
                                    fc.startAngle = a1;
                                    fc.sweep = ccw(a1, a0);
                                }
                            }
                            dedupCircle(refs.circles, fc);
                        } else {
                            const int samples = 8;
                            for (int i = 1; i < samples; ++i) {
                                double t = f + (l - f) * (double(i) / samples);
                                gp_Pnt p;
                                curve.D0(t, p);
                                dedup(refs.points, project(p));
                            }
                        }
                    } else if (curve.GetType() == GeomAbs_Ellipse) {
                        // Ellipse also has a centre; treat it as a snap target.
                        gp_Elips el = curve.Ellipse();
                        dedup(refs.points, project(el.Location()));
                        const int samples = 8;
                        for (int i = 1; i < samples; ++i) {
                            double t = f + (l - f) * (double(i) / samples);
                            gp_Pnt p;
                            curve.D0(t, p);
                            dedup(refs.points, project(p));
                        }
                    } else {
                        // Splines / hyperbolas / etc. - just sample perimeter
                        // points so something snappable exists along the curve.
                        const int samples = 8;
                        for (int i = 1; i < samples; ++i) {
                            double t = f + (l - f) * (double(i) / samples);
                            gp_Pnt p;
                            curve.D0(t, p);
                            dedup(refs.points, project(p));
                        }
                    }
                }
            };

            // The originating face.
            processFace(face);

            // The re-anchored plane origin IS the face's true centre (the
            // circular-boundary axis) - make it a snappable point so
            // "start the circle at the centre" is one click.
            if (faceCenterAnchored) dedup(refs.points, glm::vec2(0.0f));

            // Neighbouring faces: any face sharing one of the host face's edges.
            // Their projected geometry (side-wall edges, bordering faces) becomes
            // snappable too. One-time walk on sketch entry, so cost is fine.
            if (sourceBodyId >= 0) {
                try {
                    const TopoDS_Shape& body = m_document->getBody(sourceBodyId);
                    if (!body.IsNull()) {
                        TopTools_IndexedDataMapOfShapeListOfShape edgeFaceMap;
                        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE,
                                                      TopAbs_FACE, edgeFaceMap);
                        TopTools_MapOfShape seenFaces;
                        for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
                            const TopoDS_Shape& he = ex.Current();
                            if (!edgeFaceMap.Contains(he)) continue;
                            // Range-based loop instead of
                            // TopTools_ListIteratorOfListOfShape - vcpkg OCCT
                            // drops that standalone iterator header on Windows.
                            for (const TopoDS_Shape& nf : edgeFaceMap.FindFromKey(he)) {
                                if (nf.IsSame(face)) continue;
                                if (!seenFaces.Add(nf)) continue; // already projected
                                processFace(TopoDS::Face(nf));
                            }
                        }
                    }
                } catch (...) {}
            }

            m_activeSketch->setFaceReferences(std::move(refs));
        }
    }

    m_sketchTool->setSketch(m_activeSketch.get());
    m_sketchTool->setSolver(m_sketchSolver.get());
    m_sketchSolver->setSketch(m_activeSketch.get());
    m_sketchTool->setMode(SketchToolMode::Line);
    m_inSketchMode = true;
    m_sketchEntryHistoryStep = m_history ? m_history->currentStep() : -1;
    m_sketchUndoFloorStep = m_sketchEntryHistoryStep;
    if (m_history) m_history->setUndoFloor(m_sketchUndoFloorStep);  // no undo past sketch entry
    markSketchSynced();   // the model matches the sketch as it is on entry
    refreshCoplanarReferences();
    m_toolbar->setSketchMode(true);
    // Fresh sketch session: drop any stale Dimension edit-popup state left
    // over from a previous session (e.g. Esc/undo left m_dimEditingId set
    // without the popup ever closing) so it can't reopen against a
    // constraint id from a different sketch.
    m_dimOpenEditRequested = false;
    m_dimEditingId = -1;
    m_dimPopupConsumedEsc = false;
    alignCameraToActiveSketch();
}

void Application::applySketchConstraint(ConstraintType type) {
    if (!m_inSketchMode || !m_activeSketch || !m_sketchTool || !m_sketchSolver) return;

    const auto& selPts = m_sketchTool->getSelectedPoints();
    const auto& selLns = m_sketchTool->getSelectedLines();

    auto pushConstraint = [&](ConstraintType t, int a, int b = -1,
                              double v = 0.0, double vy = 0.0) {
        Constraint c;
        c.id = 0; // sketch assigns
        c.type = t;
        c.entityA = a;
        c.entityB = b;
        c.value = v;
        c.valueY = vy;
        c.isSatisfied = false;
        m_activeSketch->addConstraint(c);
    };

    int added = 0;
    // Wrap the whole mutation in recordSketchMutation so the constraint add
    // (+ subsequent solver pass) becomes a single SketchEditOp on the history
    // stack. Ctrl+Z removes the constraint(s) just added. Description is
    // specialised by SketchEditOp::description() reading the constraint diff.
    recordSketchMutation([&]{
    switch (type) {
        case ConstraintType::Horizontal:
        case ConstraintType::Vertical: {
            // Apply to every selected line independently.
            for (int lid : selLns) {
                pushConstraint(type, lid);
                ++added;
            }
            break;
        }
        case ConstraintType::Coincident: {
            // Chain pairs: (p0,p1), (p0,p2), ... so any number of points fuse
            // to the same spot. (Pairwise from the first is cheaper than full
            // mesh and the solver converges to the same result.)
            std::vector<int> v(selPts.begin(), selPts.end());
            for (size_t i = 1; i < v.size(); ++i) {
                pushConstraint(ConstraintType::Coincident, v[0], v[i]);
                ++added;
            }
            break;
        }
        case ConstraintType::Parallel:
        case ConstraintType::Perpendicular: {
            // Each subsequent line gets bound to the first.
            std::vector<int> v(selLns.begin(), selLns.end());
            for (size_t i = 1; i < v.size(); ++i) {
                pushConstraint(type, v[0], v[i]);
                ++added;
            }
            break;
        }
        case ConstraintType::Equal: {
            // Equal binds LINES (equal length) or CIRCLES/ARCS (equal radius),
            // whichever the selection holds - each subsequent entity bound to
            // the first of its kind. A mixed selection constrains lines to
            // lines and curves to curves independently.
            std::vector<int> lns(selLns.begin(), selLns.end());
            for (size_t i = 1; i < lns.size(); ++i) {
                pushConstraint(ConstraintType::Equal, lns[0], lns[i]);
                ++added;
            }
            std::vector<int> curves;
            for (int id : m_sketchTool->getSelectedCircles()) curves.push_back(id);
            for (int id : m_sketchTool->getSelectedArcs())    curves.push_back(id);
            for (size_t i = 1; i < curves.size(); ++i) {
                pushConstraint(ConstraintType::Equal, curves[0], curves[i]);
                ++added;
            }
            break;
        }
        case ConstraintType::Fixed: {
            // Pin each selected point at its CURRENT position.
            for (int pid : selPts) {
                const SketchPoint* pp = m_activeSketch->getPoint(pid);
                if (!pp) continue;
                pushConstraint(ConstraintType::Fixed, pid, -1,
                               static_cast<double>(pp->pos.x),
                               static_cast<double>(pp->pos.y));
                ++added;
            }
            break;
        }
        case ConstraintType::Distance: {
            // Pairwise from the first selected point - initial value is the
            // geometry's current distance, so the constraint isn't immediately
            // destructive (it just locks the present distance in place).
            std::vector<int> v(selPts.begin(), selPts.end());
            for (size_t i = 1; i < v.size(); ++i) {
                const SketchPoint* p0 = m_activeSketch->getPoint(v[0]);
                const SketchPoint* pi = m_activeSketch->getPoint(v[i]);
                if (!p0 || !pi) continue;
                double dist = static_cast<double>(glm::length(p0->pos - pi->pos));
                pushConstraint(ConstraintType::Distance, v[0], v[i], dist);
                ++added;
            }
            break;
        }
        case ConstraintType::Angle: {
            // Each subsequent line bound to the first; initial value is the
            // signed angle the geometry currently makes.
            std::vector<int> v(selLns.begin(), selLns.end());
            if (v.size() < 2) break;
            const auto& lines = m_activeSketch->getLines();
            auto lineDir = [&](int id) {
                for (const auto& l : lines) {
                    if (l.id != id) continue;
                    const SketchPoint* s = m_activeSketch->getPoint(l.startPointId);
                    const SketchPoint* e = m_activeSketch->getPoint(l.endPointId);
                    if (s && e) return e->pos - s->pos;
                    break;
                }
                return glm::vec2(0.0f);
            };
            glm::vec2 dirA = lineDir(v[0]);
            if (glm::length(dirA) < 1e-6f) break;
            float angA = std::atan2(dirA.y, dirA.x);
            for (size_t i = 1; i < v.size(); ++i) {
                glm::vec2 dirB = lineDir(v[i]);
                if (glm::length(dirB) < 1e-6f) continue;
                float angB = std::atan2(dirB.y, dirB.x);
                double signedAngle = static_cast<double>(angB - angA);
                const double TWO_PI = 2.0 * M_PI;
                while (signedAngle >  M_PI) signedAngle -= TWO_PI;
                while (signedAngle < -M_PI) signedAngle += TWO_PI;
                pushConstraint(ConstraintType::Angle, v[0], v[i], signedAngle);
                ++added;
            }
            break;
        }
        case ConstraintType::Radius: {
            // Lock each selected circle / arc at its current radius. Adding
            // the constraint is non-destructive; user edits the value later.
            const auto& selC = m_sketchTool->getSelectedCircles();
            const auto& selA = m_sketchTool->getSelectedArcs();
            for (int cid : selC) {
                for (const auto& circ : m_activeSketch->getCircles()) {
                    if (circ.id == cid) {
                        pushConstraint(ConstraintType::Radius, cid, -1, circ.radius);
                        ++added;
                        break;
                    }
                }
            }
            for (int aid : selA) {
                for (const auto& arc : m_activeSketch->getArcs()) {
                    if (arc.id == aid) {
                        pushConstraint(ConstraintType::Radius, aid, -1, arc.radius);
                        ++added;
                        break;
                    }
                }
            }
            break;
        }
        case ConstraintType::Tangent: {
            // Tangent constraint takes one arc/circle (entityA) and one line
            // (entityB). Pair every selected curve with every selected line.
            const auto& selC = m_sketchTool->getSelectedCircles();
            const auto& selA = m_sketchTool->getSelectedArcs();
            for (int lid : selLns) {
                for (int cid : selC) {
                    pushConstraint(ConstraintType::Tangent, cid, lid);
                    ++added;
                }
                for (int aid : selA) {
                    pushConstraint(ConstraintType::Tangent, aid, lid);
                    ++added;
                }
            }
            break;
        }
        case ConstraintType::Concentric: {
            // Two circles / arcs share a centre. Build a flat list of selected
            // curves and pair the first with each subsequent.
            std::vector<int> curves;
            for (int cid : m_sketchTool->getSelectedCircles()) curves.push_back(cid);
            for (int aid : m_sketchTool->getSelectedArcs())    curves.push_back(aid);
            for (size_t i = 1; i < curves.size(); ++i) {
                pushConstraint(ConstraintType::Concentric, curves[0], curves[i]);
                ++added;
            }
            break;
        }
        default:
            break;
    }

    if (added > 0) {
        m_sketchSolver->setSketch(m_activeSketch.get());
        m_sketchSolver->solve(*m_activeSketch);
    }
    }); // end recordSketchMutation
    if (added > 0) markDirty();
}

void Application::applyPendingDimension() {
    if (!m_inSketchMode || !m_activeSketch || !m_sketchTool) return;
    // Value copy: clearDimState() below resets the tool's live m_dimPending
    // to defaults, so a reference here would read back type=Distance,
    // measured=0.0 by the time the prefill code runs.
    const PendingDimension pd = m_sketchTool->getPendingDimension();
    if (!pd.valid || !m_sketchTool->dimReadyToCommit()) return;

    // Label offset = placed position minus the auto anchor the renderer uses.
    // The renderer resolves anchor per type; store the raw placed position
    // relative to the dimension's geometric anchor (computed the same way the
    // label pass does - see dimensionAutoAnchor in Application_Viewport.cpp).
    glm::vec2 anchor = dimensionAutoAnchor(pd);
    // No placement click (the normal two-click flow): store a ZERO offset.
    // The renderer reads zero as auto-placed - the label hugs the geometry
    // with no leader and keeps tracking edits. Dragging the committed label
    // stores a real offset instead. A placed drop goes through dimLabelOffset
    // so landing exactly on the anchor nudges instead of collapsing into
    // that same sentinel - the guard the live drag path already uses.
    glm::vec2 off{0.0f, 0.0f};
    if (m_sketchTool->dimLabelPlaced()) {
        const glm::vec2 pos = m_sketchTool->getDimLabelPos();
        double ox = 0.0, oy = 0.0;
        materializr::dimLabelOffset(pos.x, pos.y, anchor.x, anchor.y, ox, oy);
        off = glm::vec2(static_cast<float>(ox), static_cast<float>(oy));
    } else if (pd.type == ConstraintType::DistancePointLine &&
               (pd.station.x != 0.0f || pd.station.y != 0.0f)) {
        // Click-station anchoring for line-line gap dims (user-locked:
        // "start the dimension where I clicked, run straight across to the
        // second line, no snapping to ends or middle"). The label goes to
        // the gap midpoint at the first click's station; because the
        // renderer derives the drawn dimension line's station FROM the
        // label position, this one offset stations the whole annotation at
        // the click - no renderer or file-format change. Zero station
        // (programmatic resolves, tests) keeps auto placement.
        const SketchLine* cl = nullptr;
        for (const auto& l : m_activeSketch->getLines())
            if (l.id == pd.entityB) { cl = &l; break; }
        const SketchPoint* cs = cl ? m_activeSketch->getPoint(cl->startPointId)
                                   : nullptr;
        const SketchPoint* ce = cl ? m_activeSketch->getPoint(cl->endPointId)
                                   : nullptr;
        const SketchPoint* dp = m_activeSketch->getPoint(pd.entityA);
        if (cs && ce && dp) {
            const glm::vec2 labelPos = materializr::dimGapStationLabel(
                cs->pos, ce->pos, dp->pos, pd.station);
            double ox = 0.0, oy = 0.0;
            materializr::dimLabelOffset(labelPos.x, labelPos.y,
                                        anchor.x, anchor.y, ox, oy);
            off = glm::vec2(static_cast<float>(ox), static_cast<float>(oy));
        }
    }

    int editId = -1;
    // Popup prefill value: the new-add path prefills from the freshly
    // measured geometry (pd.measured). A dedup MATCH instead keeps whatever
    // value the constraint already carried (see the loop below) - so
    // re-picking an existing dimension just to move its label doesn't
    // clobber a value the user hand-typed earlier - EXCEPT a reversed-order
    // Angle match, which must renegotiate the value for correctness (see
    // the angleSwapped comment below); that path prefills from the fresh
    // pd.measured like a new add.
    double prefillValue = pd.measured;
    recordSketchMutation([&] {
        // Dedup: same type on the same (unordered) entity pair replaces the
        // label placement instead of stacking a duplicate constraint -
        // matches applyDimension's policy. Deliberately does NOT overwrite
        // c.value with pd.measured on a match: pd.measured is a live
        // re-measurement of the CURRENT geometry, which can differ from a
        // value the user already typed into the edit popup, and clobbering
        // it here would silently discard that typed value with no undo step
        // to recover it (bitwise-equal values skip recordSketchMutation's
        // history push). The one exception is angleSwapped below, where
        // keeping the old value would be actively wrong, not just imprecise.
        bool replaced = false;
        // Mirrored DistancePointLine pair-identity: a line-line parallel
        // pick resolves to (point = second line's start endpoint, line =
        // first line). Picking the SAME two lines in the opposite order
        // resolves to the mirror pair (point = first line's start endpoint,
        // line = second line) - a different (point,line) id pair driving
        // the geometrically same gap between the two lines. Recognise that
        // as the same dimension so re-picking in reversed order updates the
        // existing constraint instead of stacking a duplicate.
        auto isMirroredDPL = [&](const Constraint& c) -> bool {
            if (c.type != ConstraintType::DistancePointLine ||
                pd.type != ConstraintType::DistancePointLine) return false;
            const SketchLine* cLine = nullptr;   // line carrying c (c.entityB)
            const SketchLine* pdLine = nullptr;  // line carrying pd (pd.entityB)
            for (const auto& l : m_activeSketch->getLines()) {
                if (l.id == c.entityB) cLine = &l;
                if (l.id == pd.entityB) pdLine = &l;
            }
            if (!cLine || !pdLine) return false;
            bool pdPointOnCLine = (pd.entityA == cLine->startPointId ||
                                    pd.entityA == cLine->endPointId);
            bool cPointOnPdLine = (c.entityA == pdLine->startPointId ||
                                    c.entityA == pdLine->endPointId);
            if (!(pdPointOnCLine && cPointOnPdLine)) return false;
            // Endpoint cross-membership alone isn't enough: a triangle
            // altitude dimensioned from each of two non-parallel sides in
            // turn (P-on-L2 then P-on-L1, sharing no special relationship
            // beyond "each point happens to be an endpoint of the other
            // line") satisfies the membership check above but is NOT the
            // same physical gap - treating it as a match would silently
            // overwrite the first dimension's constraint with the second
            // pick's entity ids while keeping the first's stale value.
            // Mirrored derivation is only actually the same measurement
            // when the two lines are parallel. Under the contact rule a
            // fresh pick on SEPARATED lines commits a gap distance whatever
            // their tilt, so reversed-order re-picks of genuinely angled
            // pairs do NOT match here and stack as two measurements -
            // deliberate: along non-parallel carriers the two orders anchor
            // at different ends and read different numbers. Parallel pairs
            // still dedup via this gate. The outer tier stays the right
            // question here: it asks whether the stored shapes read as
            // parallel, not what a new pick would create.
            return SketchTool::linesParallelWithinDimTol(*m_activeSketch, cLine->id, pdLine->id);
        };
        // Same-carrier DistancePointLine identity: under click-aware
        // anchoring a re-pick of the SAME parallel pair can land near the
        // other end and pin that end, so c and pd differ only in WHICH
        // endpoint of the second line is pinned. Same carrier line + both
        // pinned points on one common line that reads parallel to it = the
        // same physical gap: replace in place (adopting the new pick's ids)
        // instead of stacking a duplicate. Non-parallel carriers still stack
        // deliberately - along angled lines the two ends read different gaps
        // (same philosophy as the mirrored gate above).
        auto sameCarrierDPL = [&](const Constraint& c) -> bool {
            if (c.type != ConstraintType::DistancePointLine ||
                pd.type != ConstraintType::DistancePointLine) return false;
            if (c.entityB != pd.entityB) return false; // same carrier line
            for (const auto& l : m_activeSketch->getLines()) {
                if (l.id == c.entityB) continue; // not its own counterpart
                const bool pOnC  = (c.entityA  == l.startPointId ||
                                    c.entityA  == l.endPointId);
                const bool pOnPd = (pd.entityA == l.startPointId ||
                                    pd.entityA == l.endPointId);
                if (pOnC && pOnPd)
                    return SketchTool::linesParallelWithinDimTol(*m_activeSketch,
                                                                 l.id, c.entityB);
            }
            return false;
        };
        // Cross-type line-pair identity (the Shift toggle): the SAME two
        // lines dimensioned as an Angle in the file but re-picked as a gap
        // distance (or the reverse) is ONE dimension changing interpretation,
        // not two dimensions stacking - replace it in place. Only Angle <->
        // DistancePointLine qualifies: those are the two types
        // resolveDimension's line-line branch emits for one pair.
        auto linePairOf = [&](const auto& x, int& l1, int& l2) -> bool {
            if (x.type == ConstraintType::Angle) {
                l1 = x.entityA; l2 = x.entityB; return true;
            }
            if (x.type == ConstraintType::DistancePointLine) {
                l2 = x.entityB; // the carrier line
                for (const auto& l : m_activeSketch->getLines())
                    if (l.startPointId == x.entityA || l.endPointId == x.entityA) {
                        l1 = l.id; return true; // the line owning the pinned point
                    }
            }
            return false;
        };
        for (auto& c : m_activeSketch->getMutableConstraints()) {
            bool crossTypePair = false;
            if ((c.type == ConstraintType::Angle && pd.type == ConstraintType::DistancePointLine) ||
                (c.type == ConstraintType::DistancePointLine && pd.type == ConstraintType::Angle)) {
                int ca = -1, cb = -1, pa = -1, pb = -1;
                crossTypePair = linePairOf(c, ca, cb) && linePairOf(pd, pa, pb) &&
                                ca != cb && ((ca == pa || ca == pb) && (cb == pa || cb == pb));
            }
            if (crossTypePair) {
                // Replace in place: the interpretation changed, so type,
                // entities AND value all change together - the old number
                // described the other type and must not survive. The recorded
                // orientation described the old ordering too: clear it and let
                // the solver re-record from geometry. isDriving is kept:
                // whatever enforcement state the user set carries over to the
                // new type.
                c.type = pd.type;
                c.entityA = pd.entityA;
                c.entityB = pd.entityB;
                c.value = pd.measured;
                c.orientX = 0.0;
                c.orientY = 0.0;
                c.labelOffX = off.x;
                c.labelOffY = off.y;
                editId = c.id;
                prefillValue = pd.measured; // popup shows the NEW measurement
                replaced = true;
                break;
            }
            if (c.type != pd.type) continue;
            bool same = (c.entityA == pd.entityA && c.entityB == pd.entityB);
            bool distSwapped = (c.type == ConstraintType::Distance &&
                                 c.entityA == pd.entityB && c.entityB == pd.entityA);
            bool angleSwapped = (c.type == ConstraintType::Angle &&
                                  c.entityA == pd.entityB && c.entityB == pd.entityA);
            // CircleGap is symmetric in its two circles - a reversed re-pick
            // of the same pair is the same dimension.
            bool gapSwapped = (c.type == ConstraintType::CircleGap &&
                                c.entityA == pd.entityB && c.entityB == pd.entityA);
            // Two ways one physical gap re-picks as a different
            // (point,line) id pair: reversed order across the two lines
            // (mirrored), or the same carrier with the click landing near
            // the other end (same-carrier). Both adopt the new pick's ids.
            const bool dplRePick = !same && !distSwapped && !angleSwapped &&
                                   (isMirroredDPL(c) || sameCarrierDPL(c));
            if (same || distSwapped || angleSwapped || gapSwapped || dplRePick) {
                // Reversed-order / re-anchored matches (Angle swap, mirrored
                // DistancePointLine, same-carrier DistancePointLine) adopt
                // the NEW pick's entity order/ids so the constraint stays
                // consistent with how it was just re-picked.
                if (distSwapped || angleSwapped || gapSwapped || dplRePick) {
                    c.entityA = pd.entityA;
                    c.entityB = pd.entityB;
                    // The recorded orientation describes the OLD ordering: a
                    // Distance hint runs entityA->entityB, and a mirrored
                    // DistancePointLine's side is measured against the old
                    // line's direction. Both are backwards once the entities
                    // swap, so clear them and let the solver re-record from
                    // the geometry as it now stands.
                    c.orientX = 0.0;
                    c.orientY = 0.0;
                }
                // Value: left untouched everywhere the stored number stays
                // geometrically correct under the (possibly new) entity
                // order - same-order matches, a swapped Distance/mirrored
                // DPL (both are order-independent magnitudes: a distance or
                // a perpendicular gap reads the same regardless of which
                // point/line ended up as entityA/entityB). Angle is NOT
                // order-independent: c.value is defined as "entityB's angle
                // relative to entityA's", so swapping which line is which
                // without renegotiating the number would have the solver
                // enforce the NEGATED relative angle against the wrong
                // reference line - a silent geometry flip, not just a label
                // move. pd.measured was freshly computed for the NEW order,
                // so it's the only value consistent with the swapped roles.
                if (angleSwapped) c.value = pd.measured;
                c.labelOffX = off.x;
                c.labelOffY = off.y;
                editId = c.id;
                prefillValue = c.value;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            Constraint c{};
            c.type = pd.type;
            c.entityA = pd.entityA;
            c.entityB = pd.entityB;
            c.value = pd.measured;
            c.labelOffX = off.x;
            c.labelOffY = off.y;
            // Dimensions are REFERENCE by default: placing one measures the
            // geometry without moving it. The solver skips it and it costs no
            // degree of freedom, so annotating a sketch can never drag it out
            // of shape or flip it to Over-constrained. The label's edit popup
            // has a "Driving" checkbox to promote it when the user actually
            // wants the number to control the geometry.
            //
            // Only here - Constraint::isDriving defaults to true, so the
            // right-click Add Constraint menu and every geometric constraint
            // are unaffected.
            c.isDriving = false;
            editId = m_activeSketch->addConstraint(c);
        }
        if (m_sketchSolver) {
            m_sketchSolver->setSketch(m_activeSketch.get());
            m_sketchSolver->solve(*m_activeSketch);
        }
    });
    m_sketchTool->clearDimState();

    // Open the existing edit popup, prefilled from prefillValue - the
    // freshly measured geometry for a new dimension, or the KEPT existing
    // value for a dedup match (see the comment above; a match never writes
    // pd.measured into c.value, so the popup must prefill from what's
    // actually stored, not from the re-measurement). Enter drives the
    // geometry, Esc keeps the prefilled value.
    if (editId >= 0) {
        m_dimEditingId = editId;
        // Seed through the SAME helper the click-to-edit path uses. These three
        // lines wrote raw millimetres: placing a dimension under any non-mm unit
        // showed the millimetre number in the popup while the label beside it
        // read the display unit - 29.70 in the field against "O 2.970 cm".
        const auto dimKind = pd.type == ConstraintType::Angle  ? materializr::DimKind::Angle
                           : pd.type == ConstraintType::Radius ? materializr::DimKind::Radius
                                                               : materializr::DimKind::Length;
        bool dimIsArc = false;
        if (dimKind == materializr::DimKind::Radius && m_activeSketch)
            for (const auto& c : m_activeSketch->getConstraints())
                if (c.id == editId) {
                    dimIsArc = materializr::constraintIsArcRadius(*m_activeSketch, c);
                    break;
                }
        materializr::seedDimensionText(m_dimEditingBuf, sizeof(m_dimEditingBuf),
                                       dimKind, dimIsArc, prefillValue);
        m_dimEditingFocus = true;
        m_dimOpenEditRequested = true; // viewport calls OpenPopup("##DimEdit") next frame
        // Nothing to invalidate here: for a new dimension pd.measured is the
        // geometry's CURRENT value (resolveDimension reads it off the live
        // picks) so this commit never moves anything for the solver to
        // re-tessellate - same as applySketchConstraint's Distance/Angle
        // path just above. For a dedup match the value is untouched
        // entirely. Neither does the ##DimEdit popup's own commit handler:
        // it edits sketch geometry, which no body mesh depends on.
        markDirty();
    }
}

void Application::recordSketchMutation(const std::function<void()>& mutator) {
    if (!m_activeSketch) { mutator(); return; }
    // Signature includes counts AND element IDs so that swaps (trim line→line,
    // trim circle→arc) register as a mutation even though counts may be equal.
    auto signature = [](const Sketch& s) { return sketchGeometrySignature(s); };
    size_t beforeSig = signature(*m_activeSketch);
    auto before = std::make_shared<Sketch>(*m_activeSketch);
    // Fold a deferred anchor snapshot (from the first click of a line chain) in
    // as the "before", so the anchor + first segment undo as ONE step. Drop it
    // if it belongs to a different sketch (stale).
    if (m_deferredSketchBefore) {
        if (m_deferredSketchOwner == m_activeSketch.get()) {
            before = m_deferredSketchBefore;
            beforeSig = m_deferredSketchBeforeSig;
        } else {
            m_deferredSketchBefore.reset();
            m_deferredSketchOwner = nullptr;
        }
    }
    mutator();
    // A line-chain anchor click (only the start point placed) shouldn't be its
    // own undo step: hold its before-snapshot and let the first segment absorb
    // it. Esc (onCancel removes the anchor) and Enter (leaves an orphan) fall
    // through the paths below and resolve correctly.
    if (m_sketchTool && m_sketchTool->isChainAnchorPending()) {
        if (!m_deferredSketchBefore) {
            m_deferredSketchBefore = before;
            m_deferredSketchBeforeSig = beforeSig;
            m_deferredSketchOwner = m_activeSketch.get();
        }
        return;
    }
    m_deferredSketchBefore.reset();
    m_deferredSketchOwner = nullptr;
    size_t afterSig = signature(*m_activeSketch);
    if (afterSig == beforeSig) return; // nothing structural changed → no history step
    auto after = std::make_shared<Sketch>(*m_activeSketch);
    auto op = std::make_unique<SketchEditOp>(m_activeSketch, std::move(before), std::move(after));
    // Stamp the sketch id now, while m_activeSketch is definitively in the
    // document - so a save later can serialise the snapshots even if the live
    // pointer has since been replaced (which silently froze delete steps).
    op->setSketchId(m_document->findSketchId(m_activeSketch.get()));
    const bool onlyFills = op->onlyFillsChanged();
    m_history->pushExecuted(std::move(op), *m_document);
    // Every edit made through here changes what a body built from this sketch
    // (extrude, push/pull, lathe) is derived from - a new circle, a typed
    // dimension, a trim, an offset, a mirror. Only the gizmo / drag / panel
    // paths used to publish that, so the rest left the body showing the sketch
    // as it was until an Undo-Redo happened to re-run the cascade (and a file
    // saved in that state reopened with the stale body). A Fill-tool step moves
    // no geometry, so it has nothing to push.
    if (!onlyFills && m_activeSketchId >= 0)
        requestSketchCascade(m_activeSketchId);
}

void Application::sketchChainBack() {
    if (!m_inSketchMode || !m_sketchTool) return;
    SketchToolMode m = m_sketchTool->getMode();
    if (m == SketchToolMode::Line) {
        if (m_sketchTool->lineSegmentCount() < 1) return;
        // dropLineChainTail removes EXACTLY the tracked last segment; wrapping
        // it makes the removal one undoable step. (Don't prune here - backing
        // to the lone start vertex should KEEP it as the chain's live anchor.)
        recordSketchMutation([&]{ m_sketchTool->dropLineChainTail(); });
    } else if (m == SketchToolMode::Spline) {
        // Spline control points live in the tool until Confirm (no per-point
        // history step), so just pop the last one.
        m_sketchTool->removeLastSplinePoint();
    } else {
        return;
    }
}

void Application::sketchChainCancel() {
    if (!m_inSketchMode || !m_sketchTool) return;
    if (m_sketchTool->getMode() == SketchToolMode::Line) {
        // Peel every segment of THIS chain in one undo step (each dropLineChainTail
        // removes the current tail; it returns false once only the start is left).
        recordSketchMutation([&]{ while (m_sketchTool->dropLineChainTail()) {} });
    }
    // Reset placement (drops the spline points / the lone start vertex). Any
    // now-disconnected start vertex is swept below.
    m_sketchTool->onCancel();
    if (m_activeSketch) m_activeSketch->pruneOrphanPoints();
}

void Application::deleteSelectedSketchElements() {
    if (!m_inSketchMode || !m_activeSketch || !m_sketchTool) return;
    // Delete the SketchTool's element selection (points, lines, circles, arcs,
    // splines) if any, wrapped in recordSketchMutation so Ctrl+Z / Undo brings
    // them back. Clicking a circle/arc rim selects the curve itself, not its
    // centre point, so the curve ids have to be in the batch too.
    const auto pts = m_sketchTool->getSelectedPoints();
    const auto lns = m_sketchTool->getSelectedLines();
    const auto crc = m_sketchTool->getSelectedCircles();
    const auto arcs = m_sketchTool->getSelectedArcs();
    const auto spl = m_sketchTool->getSelectedSplines();
    if (pts.empty() && lns.empty() && crc.empty() && arcs.empty() && spl.empty())
        return;
    recordSketchMutation([&]{
        // One combined-batch call, not separate per-category loops:
        // removeElements resolves polygon ownership across the WHOLE
        // selection against pre-mutation state, so a selection spanning more
        // than one piece of the same polygon (an edge plus a shared vertex,
        // two shared vertices, ...) can't have a later id lose its
        // owning-polygon protection because an earlier id already cascaded
        // that polygon away.
        // A point where two lines meet is DELETED without taking the lines with it:
        // they become one line between their far ends (#190). Not when one of
        // those lines is selected too - that selection means "delete the line".
        std::vector<int> pointIds;
        for (int pid : pts) {
            bool lineAlsoSelected = false;
            for (const auto& ln : m_activeSketch->getLines())
                if ((ln.startPointId == pid || ln.endPointId == pid) && lns.count(ln.id)) {
                    lineAlsoSelected = true;
                    break;
                }
            if (!lineAlsoSelected && m_activeSketch->joinLinesAt(pid)) continue;
            pointIds.push_back(pid);
        }
        std::vector<int> ids(pointIds.begin(), pointIds.end());
        ids.insert(ids.end(), lns.begin(), lns.end());
        ids.insert(ids.end(), crc.begin(), crc.end());
        ids.insert(ids.end(), arcs.begin(), arcs.end());
        ids.insert(ids.end(), spl.begin(), spl.end());
        m_activeSketch->removeElements(ids);
        // Deleting a line leaves its two endpoints behind (they weren't in
        // the selection) - sweep up the now-unreferenced points so no orphan
        // vertices linger.
        m_activeSketch->pruneOrphanPoints();
    });
    m_sketchTool->clearElementSelection();
    // The body built from this sketch follows the delete through the cascade
    // recordSketchMutation requests.
    markDirty();
}

void Application::editSketch(int sketchId) {
    cancelAllInteractivePreviews();   // called straight from the Items list
    auto sketch = m_document->getSketch(sketchId);
    if (!sketch) return;

    // For sketches loaded from a previous session, sourceFace isn't part of
    // the project file - re-bind it from the host body before the user
    // starts editing / using sketch regions.
    ensureSketchSourceFace(sketchId);

    m_activeSketch = sketch; // shared ownership - edits go straight to the stored sketch
    m_sketchSolver = std::make_unique<SketchSolver>();
    m_activeSketchId = sketchId;

    // Recompute the host body's TRUE-centre snap for this session. The
    // centre marker (and face references) aren't serialized, so a RE-EDITED
    // sketch otherwise only offers the area-centroid snap - off-axis on a
    // threaded cap, and immune to every fresh-sketch fix ("nothing changed
    // at all": Steve was re-editing an existing sketch). The stored plane
    // must NOT be re-anchored (geometry lives in it); the centre lands at
    // its true 2D coordinates instead of (0,0).
    sketch->clearCenterPoint();
    {
        glm::vec2 c2;
        // sourceBody may legitimately be -1 (severed link, e.g. a pick
        // that failed body attribution) - threadAxisCenter2d then matches
        // any thread axis piercing the plane.
        if (threadAxisCenter2d(sketch->getSourceBody(), sketch->getPlane(),
                               c2)) {
            sketch->setCenterPoint(c2);
            std::fprintf(stderr, "[Sketch] edit %d: body=%d true centre at "
                                 "(%.4f, %.4f)\n",
                         sketchId, sketch->getSourceBody(), c2.x, c2.y);
        } else {
            std::fprintf(stderr, "[Sketch] edit %d: body=%d no thread-axis "
                                 "centre (centroid snap stays)\n",
                         sketchId, sketch->getSourceBody());
        }
    }

    m_sketchTool->setSketch(m_activeSketch.get());
    m_sketchTool->setSolver(m_sketchSolver.get());
    m_sketchSolver->setSketch(m_activeSketch.get());
    // When re-entering an existing sketch the user is much more likely to want
    // to tweak it than draw fresh geometry; start in Select/Move mode so they
    // can immediately click & drag points/lines.
    m_sketchTool->setMode(SketchToolMode::Select);
    m_inSketchMode = true;
    m_sketchEntryHistoryStep = m_history ? m_history->currentStep() : -1;
    // Discard still rewinds to the entry step; Ctrl+Z, though, reaches back
    // through this sketch's own earlier edits (see sketchUndoFloor).
    m_sketchUndoFloorStep = (m_history && m_document)
        ? materializr::sketchUndoFloor(*m_history, *m_document, sketchId)
        : m_sketchEntryHistoryStep;
    if (m_history) m_history->setUndoFloor(m_sketchUndoFloorStep);  // no undo past this
    refreshCoplanarReferences();
    m_toolbar->setSketchMode(true);
    // Fresh sketch session: drop any stale Dimension edit-popup state left
    // over from a previous session (e.g. Esc/undo left m_dimEditingId set
    // without the popup ever closing) so it can't reopen against a
    // constraint id from a different sketch.
    m_dimOpenEditRequested = false;
    m_dimEditingId = -1;
    m_dimPopupConsumedEsc = false;
    m_selection->clear();
    alignCameraToActiveSketch();
}

void Application::flagOpenEnds(int sketchId, double seconds) {
    m_openEndMarks.clear();
    auto sk = m_document ? m_document->getSketch(sketchId) : nullptr;
    if (!sk) return;
    // A point is a free end when exactly ONE profile edge reaches it. Circles
    // are closed on their own; an arc's centre is not on the outline; a spline
    // meets the rest only by its two end control points. Construction
    // geometry never takes part in a profile.
    std::map<int, int> degree;
    for (const auto& l : sk->getLines()) {
        if (l.isConstruction) continue;
        ++degree[l.startPointId]; ++degree[l.endPointId];
    }
    for (const auto& a : sk->getArcs()) {
        if (a.isConstruction) continue;
        ++degree[a.startPointId]; ++degree[a.endPointId];
    }
    for (const auto& s : sk->getSplines()) {
        if (s.isConstruction || s.controlPointIds.size() < 2) continue;
        ++degree[s.controlPointIds.front()]; ++degree[s.controlPointIds.back()];
    }
    const gp_Ax3& ax = sk->getPlane().Position();
    const glm::vec3 O(ax.Location().X(), ax.Location().Y(), ax.Location().Z());
    const glm::vec3 X(ax.XDirection().X(), ax.XDirection().Y(), ax.XDirection().Z());
    const glm::vec3 Y(ax.YDirection().X(), ax.YDirection().Y(), ax.YDirection().Z());
    for (const auto& [pid, d] : degree) {
        if (d != 1) continue;
        if (const SketchPoint* p = sk->getPoint(pid))
            m_openEndMarks.push_back(O + X * p->pos.x + Y * p->pos.y);
    }
    m_openEndMarksUntil = ImGui::GetTime() + seconds;
    m_wakeFrames = std::max(m_wakeFrames, 2);
}

void Application::extrudeSketchById(int sketchId, ExtrudeMode mode) {
    auto sketch = m_document->getSketch(sketchId);
    if (!sketch) return;
    // Even-odd island compound - multi-shape sketches (SVG, text) extrude
    // every island with its proper holes instead of feeding OCCT one face
    // with disjoint "holes" (which came out non-manifold).
    TopoDS_Shape profile = sketch->buildProfileShape();
    if (profile.IsNull()) {
        std::fprintf(stderr, "Sketch has no closed profile to extrude\n");
        showToast(materializr::tr("This sketch has no closed contour to extrude - "
                                  "close its open ends first."), 6.0);
        flagOpenEnds(sketchId);
        return;
    }

    // A Subtract PREFERS the sketch's host body, but no longer requires one: a
    // free-floating sketch (construction plane, origin plane) or a detached one
    // cuts whichever body the swept profile actually runs into, resolved from
    // the tool volume at commit. This used to bail here with a stderr line, so
    // the Subtract button was a silent no-op on every unattached sketch.
    // Detached sketches deliberately pass -1: the former host is no longer the
    // preferred answer, only a candidate like any other.
    int targetBody = -1;
    if (mode == ExtrudeMode::Subtract && !sketch->isDetachedFromBody())
        targetBody = sketch->getSourceBody();
    beginInteractiveExtrude(profile, mode, targetBody, sketchId);
}

bool Application::extrudeSelectedProfiles(ExtrudeMode mode) {
    if (!m_selection || !m_document) return false;
    const auto& sel = m_selection->getSelection();

    // Faces to sweep, in selection order, plus the sketches they came from.
    std::vector<TopoDS_Face> faces;
    std::vector<int> sketchOrder;           // distinct, in first-seen order
    auto noteSketch = [&](int sid) {
        if (std::find(sketchOrder.begin(), sketchOrder.end(), sid) == sketchOrder.end())
            sketchOrder.push_back(sid);
    };

    // 1. Picked regions, from any number of sketches.
    {
        std::map<int, std::vector<Sketch::Region>> regionsOf;
        for (const auto& e : sel) {
            if (e.type != SelectionType::SketchRegion || e.sketchId < 0) continue;
            auto it = regionsOf.find(e.sketchId);
            if (it == regionsOf.end()) {
                auto sk = m_document->getSketch(e.sketchId);
                if (!sk) continue;
                it = regionsOf.emplace(e.sketchId, sk->buildRegions()).first;
            }
            const auto& regs = it->second;
            if (e.subShapeIndex < 0 || e.subShapeIndex >= static_cast<int>(regs.size())) continue;
            if (regs[e.subShapeIndex].face.IsNull()) continue;
            faces.push_back(regs[e.subShapeIndex].face);
            noteSketch(e.sketchId);
        }
    }
    // 2. Otherwise every selected sketch's whole profile (even-odd islands, so a
    //    text / SVG sketch keeps its holes). That is the sketch AS A WHOLE, which
    //    is what decides how the feature treats contours added to it later
    //    (SketchScope.h); regions picked above are specific contours.
    bool wholeSketch = false;
    if (faces.empty()) {
        wholeSketch = true;
        for (const auto& e : sel) {
            if (e.type != SelectionType::Sketch || e.sketchId < 0) continue;
            auto sk = m_document->getSketch(e.sketchId);
            if (!sk) continue;
            TopoDS_Shape prof = sk->buildProfileShape();
            if (prof.IsNull()) {
                showToast(materializr::tr("This sketch has no closed contour to extrude - "
                                          "close its open ends first."), 6.0);
                flagOpenEnds(e.sketchId);
                continue;
            }
            for (TopExp_Explorer fx(prof, TopAbs_FACE); fx.More(); fx.Next())
                faces.push_back(TopoDS::Face(fx.Current()));
            noteSketch(e.sketchId);
        }
    }
    if (faces.empty()) return false;

    // One sweep has one direction, so only faces on the first face's plane can
    // go together. Sketches on other planes are left for another pass, and the
    // user is told rather than left wondering why they were skipped.
    bool planar = true;
    gp_Pln basePln;
    try {
        BRepAdaptor_Surface s0(faces.front());
        if (s0.GetType() == GeomAbs_Plane) basePln = s0.Plane(); else planar = false;
    } catch (...) { planar = false; }
    size_t dropped = 0;
    if (planar && faces.size() > 1) {
        std::vector<TopoDS_Face> same;
        for (const auto& f : faces) {
            bool ok = false;
            try {
                BRepAdaptor_Surface sf(f);
                if (sf.GetType() == GeomAbs_Plane) {
                    const gp_Pln p = sf.Plane();
                    ok = p.Axis().Direction().IsParallel(basePln.Axis().Direction(), 1e-6) &&
                         std::abs(basePln.Distance(p.Location())) < 1e-4;
                }
            } catch (...) {}
            if (ok) same.push_back(f); else ++dropped;
        }
        faces.swap(same);
    }
    if (dropped > 0)
        showToast(materializr::trFormat("%d selected contour(s) lie on a different plane and were left out; "
                                        "extrude them separately.", static_cast<int>(dropped)));

    // Sketch lineage and the cut's preferred host only make sense for ONE sketch.
    // With several the profile is a fixed shape (no re-derive on a sketch edit).
    int srcSketch = -1, targetBody = -1;
    if (sketchOrder.size() == 1) {
        srcSketch = sketchOrder.front();
        if (mode == ExtrudeMode::Subtract)
            if (auto sk = m_document->getSketch(srcSketch))
                if (!sk->isDetachedFromBody()) targetBody = sk->getSourceBody();
    }

    TopoDS_Shape profile;
    if (faces.size() == 1) {
        profile = faces.front();
    } else {
        TopoDS_Compound comp;
        BRep_Builder bb;
        bb.MakeCompound(comp);
        for (const auto& f : faces) bb.Add(comp, f);
        profile = comp;
    }
    beginInteractiveExtrude(profile, mode, targetBody, srcSketch,
                            wholeSketch ? SketchScope::Whole : SketchScope::Contours);
    return true;
}

void Application::subtractSketchRegion(int sketchId, int regionIndex) {
    auto sketch = m_document->getSketch(sketchId);
    if (!sketch) return;

    // Preferred host only - see extrudeSketchById: with no attachment the cut
    // target comes from the swept volume at commit, not from the sketch's
    // provenance, and a detached sketch's former host gets no special claim.
    const int targetBody = sketch->isDetachedFromBody() ? -1
                                                       : sketch->getSourceBody();

    auto regions = sketch->buildRegions();
    if (regionIndex < 0 || regionIndex >= static_cast<int>(regions.size())) return;
    const TopoDS_Face& profile = regions[regionIndex].face;
    if (profile.IsNull()) {
        std::fprintf(stderr, "Sketch region has no profile face to subtract\n");
        showToast(materializr::tr("That region has no closed contour to cut with."), 6.0);
        return;
    }
    beginInteractiveExtrude(profile, ExtrudeMode::Subtract, targetBody, sketchId,
                            SketchScope::Contours);
}

void Application::alignCameraToActiveSketch() {
    if (!m_activeSketch || !m_viewport) return;

    const gp_Pln& pln = m_activeSketch->getPlane();
    const gp_Ax3& ax = pln.Position();
    gp_Pnt o = ax.Location();
    gp_Dir n = ax.Direction();
    gp_Dir y = ax.YDirection();

    glm::vec3 planeOrigin(static_cast<float>(o.X()), static_cast<float>(o.Y()), static_cast<float>(o.Z()));
    glm::vec3 normal(static_cast<float>(n.X()), static_cast<float>(n.Y()), static_cast<float>(n.Z()));
    glm::vec3 up(static_cast<float>(y.X()), static_cast<float>(y.Y()), static_cast<float>(y.Z()));

    // Frame the drawn content: union the host face's bbox (when present, for
    // context) with the sketch geometry's own world bounds, then target that
    // union's centre and size the ortho box to its diagonal. Framing the face
    // alone left off-face or off-origin drawings shoved into a corner; framing
    // the plane origin (the no-source-face case) was worse - the origin sits
    // at a corner of the drawing, so the whole sketch landed in one quadrant.
    // Frame a sensible number of DISPLAY UNITS, not a fixed number of
    // millimetres. 40 mm is a reasonable first view in millimetres and an
    // absurd one in feet, where it makes the whole visible sketch 0.13 ft and
    // every number on screen a fraction. Reported from testing: a line most of
    // the way across the screen measured 0.24 ft.
    //
    // Only the FRAMING is unit-aware here. The BASE step is left alone: the
    // tolerance decoupling this comment used to defer has since happened -
    // SketchTool takes the zoom-scaled step for SNAPPING (setGridStep) and the
    // base for TOLERANCES (setToleranceStep) - but the base is still the value
    // the user chose, and framing has no business rewriting it.
    // Bounded - see openingSketchSpanMm. 40 of a large unit is a twelve-metre
    // opening view, which is how geometry ended up drawn metres from the plane
    // origin and floating above the ground grid on exit.
    const float unitSpan = static_cast<float>(materializr::toMm(40.0));
    float orthoSize = materializr::openingSketchSpanMm(
        unitSpan, m_sketchGridStep, 20.0f, kOpeningSketchSpanCapMm);
    glm::vec3 lookAt = planeOrigin;
    {
        glm::vec3 bmin( std::numeric_limits<float>::max());
        glm::vec3 bmax(-std::numeric_limits<float>::max());
        bool haveBounds = false;
        if (!m_activeSketch->getSourceFace().IsNull()) {
            try {
                Bnd_Box bb;
                BRepBndLib::Add(m_activeSketch->getSourceFace(), bb);
                if (!bb.IsVoid()) {
                    double x0, y0, z0, x1, y1, z1;
                    bb.Get(x0, y0, z0, x1, y1, z1);
                    bmin = glm::min(bmin, glm::vec3((float)x0, (float)y0, (float)z0));
                    bmax = glm::max(bmax, glm::vec3((float)x1, (float)y1, (float)z1));
                    haveBounds = true;
                }
            } catch (...) {}
        }
        glm::vec3 smin, smax;
        if (m_activeSketch->getWorldBounds(smin, smax)) {
            bmin = glm::min(bmin, smin);
            bmax = glm::max(bmax, smax);
            haveBounds = true;
        }
        if (haveBounds) {
            float diag = 0.5f * glm::length(bmax - bmin);
            if (diag > 1e-3f) orthoSize = diag * 1.2f;
            lookAt = (bmin + bmax) * 0.5f;
        }
    }

    // Snap the look-at point onto the SNAP LATTICE, so the grid drawn in the
    // viewport passes through the positions clicks actually land on. The
    // rounding has to happen in the sketch plane's own (u,v) frame, because
    // that is the frame both halves are defined in: SketchTool::snap() rounds
    // sketch coordinates - measured from the PLANE ORIGIN along XDirection /
    // YDirection - to multiples of the step, and the grid shader lays its
    // lines at multiples of the step measured from this anchor.
    //
    // Rounding world XYZ and projecting onto the plane (what this did) is not
    // the same thing: the projection of a world lattice point is not a lattice
    // point in-plane, so the drawn grid ended up offset from the snap lattice
    // by (plane origin mod step) - an arbitrary fraction of a cell, since a
    // face's plane origin sits at whatever world coords the geometry put it.
    // Measured offsets were 10–50% of a cell. At a 1 mm grid that reads as
    // slightly-fat lines; at 0.1 mm it is most of a cell, i.e. "I can't draw a
    // line on the snap grid" (Steve, 2026-07-31).
    //
    // The anchor doubles as the camera target, and staying on the lattice
    // keeps that just as stable - it moves by at most half a cell.
    {
        gp_Pnt a = Sketch::latticeAnchor(
            pln, gp_Pnt(lookAt.x, lookAt.y, lookAt.z),
            static_cast<double>(std::max(m_sketchGridStep, 0.01f)));
        lookAt = glm::vec3(static_cast<float>(a.X()), static_cast<float>(a.Y()),
                           static_cast<float>(a.Z()));
    }
    m_sketchSnappedAnchor = lookAt;

    Camera& cam = m_viewport->getCamera();
    float standoff = std::max(orthoSize * 4.0f, 10.0f);

    // Pick an "up" direction that keeps the apparent orientation as close to
    // the user's previous view as possible.
    //
    // First try projecting the camera's current up onto the sketch plane;
    // works for vertical / tilted faces where the previous up has a useful
    // component in-plane. For HORIZONTAL faces (top / bottom), the camera's
    // up axis is parallel to the plane normal so the projection is zero -
    // fall back to projecting the camera's horizontal FORWARD direction
    // instead. That preserves turntable continuity: whichever way the user
    // was facing before clicking the face ends up at the top of the new
    // sketch view, instead of jumping to the face's arbitrary internal Y
    // direction (which causes the random 90° rotations on top / bottom).
    glm::vec3 chosenUp = up; // ultimate fallback: face's own Y
    glm::vec3 prevUp = cam.getUp();
    glm::vec3 projUp = prevUp - normal * glm::dot(prevUp, normal);
    if (glm::length(projUp) > 0.1f) {
        chosenUp = glm::normalize(projUp);
    } else {
        glm::vec3 fwd = cam.getTarget() - cam.getPosition();
        glm::vec3 projFwd = fwd - normal * glm::dot(fwd, normal);
        if (glm::length(projFwd) > 0.1f) {
            chosenUp = glm::normalize(projFwd);
        }
    }
    // Snap the chosen up to the nearest 90° of the face's natural axes so the
    // view always lands axis-aligned. Without this the up vector inherits any
    // arbitrary yaw the user had before clicking the face - the sketch comes
    // out "cocked" at whatever orbit angle they happened to be in.
    glm::vec3 faceY = up;
    glm::vec3 faceX = glm::cross(faceY, normal); // in-plane, perpendicular to faceY
    if (glm::length(faceX) > 1e-4f) faceX = glm::normalize(faceX);
    float dY = glm::dot(chosenUp, faceY);
    float dX = glm::dot(chosenUp, faceX);
    if (std::abs(dY) >= std::abs(dX)) {
        chosenUp = (dY >= 0.0f) ? faceY : -faceY;
    } else {
        chosenUp = (dX >= 0.0f) ? faceX : -faceX;
    }

    // Stand off on the face's visible/outward side. For a closed solid body,
    // verify against BRepGProp_Face::Normal (so older sketches saved with a
    // pre-fix plane normal still land outside), unless the solid classifier
    // shows BRepGProp_Face itself points inward. For open surface/shell bodies,
    // trust the sketch plane's normal (which enterSketchOnFace oriented toward
    // the camera) instead of flipping to an arbitrary shell normal.
    glm::vec3 standDir = normal;
    if (!m_activeSketch->getSourceFace().IsNull()) {
        bool solidHost = true;
        TopoDS_Shape hostBody;
        const int sbid = m_activeSketch->getSourceBody();
        if (sbid >= 0 && m_document) {
            try {
                hostBody = m_document->getBody(sbid);
                if (!hostBody.IsNull())
                    solidHost = TopExp_Explorer(hostBody, TopAbs_SOLID).More();
            } catch (...) {}
        }
        if (solidHost) {
            try {
                BRepGProp_Face gpFace(TopoDS::Face(m_activeSketch->getSourceFace()));
                double u1, u2, v1, v2;
                gpFace.Bounds(u1, u2, v1, v2);
                gp_Pnt p;
                gp_Vec nv;
                gpFace.Normal(0.5 * (u1 + u2), 0.5 * (v1 + v2), p, nv);
                if (nv.Magnitude() > 1e-9) {
                    glm::vec3 outward(static_cast<float>(nv.X()),
                                      static_cast<float>(nv.Y()),
                                      static_cast<float>(nv.Z()));
                    if (glm::dot(outward, normal) < 0.0f) {
                        bool outwardIsInside = false;
                        if (!hostBody.IsNull()) {
                            nv.Normalize();
                            Bnd_Box bb;
                            BRepBndLib::Add(hostBody, bb);
                            double eps = 0.05;
                            if (!bb.IsVoid()) {
                                double x0, y0, z0, x1, y1, z1;
                                bb.Get(x0, y0, z0, x1, y1, z1);
                                eps = std::clamp(0.05 * std::min({x1 - x0, y1 - y0, z1 - z0}), 1e-3, 0.5);
                            }
                            gp_Pnt pOut(p.X() + nv.X() * eps, p.Y() + nv.Y() * eps, p.Z() + nv.Z() * eps);
                            gp_Pnt pIn(p.X() - nv.X() * eps, p.Y() - nv.Y() * eps, p.Z() - nv.Z() * eps);
                            BRepClass3d_SolidClassifier cOut(hostBody, pOut, 1e-6);
                            BRepClass3d_SolidClassifier cIn(hostBody, pIn, 1e-6);
                            if (cOut.State() == TopAbs_IN && cIn.State() != TopAbs_IN)
                                outwardIsInside = true;
                        }
                        if (!outwardIsInside) standDir = -normal;
                    }
                }
            } catch (...) {}
        }
    }

    if (m_animateCamera) {
        cam.animateTo(lookAt + standDir * standoff, lookAt, chosenUp,
                      /*orthographic=*/true, orthoSize, 0.35f);
        return;
    }
    cam.setTarget(lookAt);
    cam.setPosition(lookAt + standDir * standoff);
    cam.setUp(chosenUp);
    cam.setOrthoSize(orthoSize);
    cam.setOrthographic(true);
}

TopoDS_Face Application::buildSketchProfileFace(const Sketch& sketch) const {
    auto wires = sketch.buildWires();
    if (wires.empty()) return TopoDS_Face();

    // Pick the wire with the largest 3D bbox diagonal as the outer; the rest are holes.
    // This produces a single face with holes so a prism over a "ring" sketch becomes a tube.
    int outerIdx = 0;
    double bestExtent = -1.0;
    std::vector<double> extents(wires.size(), 0.0);
    for (size_t i = 0; i < wires.size(); ++i) {
        Bnd_Box bb;
        BRepBndLib::Add(wires[i], bb);
        if (bb.IsVoid()) continue;
        double xmin, ymin, zmin, xmax, ymax, zmax;
        bb.Get(xmin, ymin, zmin, xmax, ymax, zmax);
        double dx = xmax - xmin, dy = ymax - ymin, dz = zmax - zmin;
        double diag = dx*dx + dy*dy + dz*dz;
        extents[i] = diag;
        if (diag > bestExtent) {
            bestExtent = diag;
            outerIdx = static_cast<int>(i);
        }
    }

    BRepBuilderAPI_MakeFace faceMaker(sketch.getPlane(), wires[outerIdx]);
    if (!faceMaker.IsDone()) return TopoDS_Face();

    for (size_t i = 0; i < wires.size(); ++i) {
        if (static_cast<int>(i) == outerIdx) continue;
        // Reverse inner wire orientation so it acts as a hole
        TopoDS_Wire inner = TopoDS::Wire(wires[i].Reversed());
        faceMaker.Add(inner);
    }
    faceMaker.Build();
    if (!faceMaker.IsDone()) return TopoDS_Face();
    return faceMaker.Face();
}

glm::vec2 Application::screenToSketch(float sx, float sy, float vpW, float vpH) {
    Camera& cam = m_viewport->getCamera();
    glm::mat4 view = cam.getViewMatrix();
    glm::mat4 proj = cam.getProjectionMatrix();
    glm::mat4 invVP = glm::inverse(proj * view);

    // Normalize to [-1,1]
    float nx = (sx / vpW) * 2.0f - 1.0f;
    float ny = 1.0f - (sy / vpH) * 2.0f;

    // Unproject near and far points
    glm::vec4 nearPt = invVP * glm::vec4(nx, ny, -1.0f, 1.0f);
    glm::vec4 farPt = invVP * glm::vec4(nx, ny, 1.0f, 1.0f);
    nearPt /= nearPt.w;
    farPt /= farPt.w;

    glm::vec3 rayOrigin(nearPt);
    glm::vec3 rayDir = glm::normalize(glm::vec3(farPt) - glm::vec3(nearPt));

    // Intersect ray with sketch plane
    const gp_Pln& pln = m_activeSketch->getPlane();
    const gp_Ax3& ax = pln.Position();
    glm::vec3 planeOrigin(ax.Location().X(), ax.Location().Y(), ax.Location().Z());
    glm::vec3 planeNormal(ax.Direction().X(), ax.Direction().Y(), ax.Direction().Z());
    glm::vec3 planeX(ax.XDirection().X(), ax.XDirection().Y(), ax.XDirection().Z());
    glm::vec3 planeY(ax.YDirection().X(), ax.YDirection().Y(), ax.YDirection().Z());

    float denom = glm::dot(rayDir, planeNormal);
    if (std::abs(denom) < 1e-8f) return glm::vec2(0);

    float t = glm::dot(planeOrigin - rayOrigin, planeNormal) / denom;
    glm::vec3 hitPoint = rayOrigin + rayDir * t;

    // Project hit point onto sketch plane's 2D coordinate system
    glm::vec3 local = hitPoint - planeOrigin;
    return glm::vec2(glm::dot(local, planeX), glm::dot(local, planeY));
}


void Application::exitSketchMode() {
    // Saving or discarding the sketch can add or remove one, and on the
    // discard path the caller has already rolled history back; only a body
    // that actually moved needs a new mesh. The flag this replaced
    // re-tessellated every visible body to refresh sketch rendering, which
    // does not read it at all.
    auto trackBodies = trackBodyChanges();
    m_inSketchMode = false;
    if (m_history) m_history->clearUndoFloor();  // undo is unrestricted again
    m_toolbar->setSketchMode(false);
    m_sketchTool->setMode(SketchToolMode::None);
    // "Draw as construction" is a per-sketch-session choice: it must not carry
    // into the next sketch, where the next line would come out dashed unasked.
    m_sketchTool->setConstructionDraw(false);
    m_sketchTool->setSketch(nullptr);
    m_sketchTool->setSolver(nullptr);
    // Drop any stale Dimension edit-popup state so it can't reopen (with a
    // now-dangling constraint id) on the next sketch session.
    m_dimOpenEditRequested = false;
    m_dimEditingId = -1;
    m_dimPopupConsumedEsc = false;

    // Persist the sketch into the document if it has any geometry. New sketches get added;
    // edits to existing sketches are already reflected via the shared_ptr.
    if (m_activeSketch && m_activeSketch->elementCount() > 0) {
        if (m_activeSketchId < 0) {
            m_activeSketchId = m_document->addSketch(m_activeSketch);
            markDirty();
            std::fprintf(stdout, "Sketch saved (id %d)\n", m_activeSketchId);
        }
    } else if (m_activeSketchId < 0) {
        std::fprintf(stdout, "Sketch discarded (empty)\n");
    } else if (m_activeSketch) {
        // An EXISTING sketch the user emptied during this edit: drop it rather
        // than leaving a blank entry in the Items panel - as an ordinary Delete
        // Sketch, so it follows the same rules (what was built from it goes or
        // is rebuilt) and one Undo brings it back.
        std::fprintf(stdout, "Sketch %d removed (emptied)\n", m_activeSketchId);
        deleteSketch(m_activeSketchId);
        if (m_document->getSketch(m_activeSketchId)) m_document->removeSketch(m_activeSketchId);
        markDirty();
    }

    // Safety net: whatever edited the sketch, make sure the bodies built from it
    // are rebuilt from what it is NOW. Each edit path is meant to ask for the
    // cascade itself, but several did not (a circular / linear pattern, Duplicate,
    // a gizmo rotate), and the body then kept the OLD shape until the project was
    // saved and reopened. If the sketch no longer matches the last state the model
    // was rebuilt from, queue it for the Finish-time rebuild below.
    if (m_activeSketch && m_activeSketchId >= 0 && m_sketchSyncedSigValid &&
        m_activeSketch->elementCount() > 0 &&
        materializr::sketchGeometrySignature(*m_activeSketch) != m_sketchSyncedSig &&
        !m_pendingSketchCascades.count(m_activeSketchId))
        m_pendingSketchCascades.insert(m_activeSketchId);
    m_sketchSyncedSigValid = false;

    const bool leftEmpty = !m_activeSketch || m_activeSketch->elementCount() == 0;
    m_activeSketch.reset();
    m_sketchSolver.reset();
    m_activeSketchId = -1;

    // The sketch is resolved (committed to the document or discarded), so the
    // crash-recovery draft is no longer "unfinished" - but the committed sketch
    // lives only in memory until a project snapshot captures it, and the
    // debounced snapshot waits ~5 s (and is blocked while re-entering sketch
    // mode). Force one now and only drop the draft once it has landed, so a
    // freeze right after Finish can't lose the sketch. When it can't be written
    // now (there is something to redo), the draft waits for this tab's next
    // save or snapshot - see SketchDraftHold. An emptied sketch needs no copy.
    const bool onDisk = writeSessionRecoveryNow();
    m_sketchDraftHold.sketchEnded(&currentSession(), onDisk || leftEmpty);
    m_lastDraftElemCount = -1;

    flushPendingSketchCascades();

    // Stay where the user is - don't yank them back to the pre-sketch camera.
    // Exiting sketch should feel like leaving ortho-snap mode: the area being
    // looked at remains framed, only the sketch grid disappears. Any orbit
    // they do drops ortho mode and returns to perspective with a level
    // horizon (handled in Camera::orbitLevel).
}

// Remember that the model has been rebuilt from the active sketch as it is right now.
void Application::markSketchSynced() {
    m_sketchSyncedSigValid = m_activeSketch != nullptr;
    m_sketchSyncedSig = m_activeSketch ? materializr::sketchGeometrySignature(*m_activeSketch) : 0;
}

void Application::requestSketchCascade(int sketchId) {
    carryHostedSketchesWithEdit(sketchId);   // before any cascade reads them
    if (!m_inSketchMode) { cascadeFromSketchEdit(sketchId); return; }
    // MZR_CASCADE_DEFER_MS overrides the "this model is heavy" cut-off
    // (a negative value defers every in-sketch edit - for testing).
    static const double deferAboveMs = []() {
        const char* v = std::getenv("MZR_CASCADE_DEFER_MS");
        return v ? std::atof(v) : 2000.0;
    }();
    auto defer = [&]() {
        if (m_pendingSketchCascades.insert(sketchId).second &&
            m_pendingSketchCascades.size() == 1)
            showToast(materializr::tr("Big model: the body updates when you finish "
                                      "the sketch."), 4.0);
    };
    // Already slow, or one is already waiting for Finish (running a later one
    // now would rebuild the body against a sketch whose earlier edits never
    // reached it, then rebuild it again at Finish anyway).
    if (m_lastCascadeMs > deferAboveMs || !m_pendingSketchCascades.empty()) {
        defer();
        return;
    }
    // Unknown cost: try it, but stop at the cut-off instead of freezing for the
    // whole replay. The edit that runs over is the first deferred one.
    if (!cascadeFromSketchEdit(sketchId, deferAboveMs)) defer();
}

// A save made while edits were still waiting for Finish would write bodies that
// do not match their sketches - and the pending list is not in the file, so
// reopening it showed the stale body for good (1.8.0-beta.5 tester: "the file
// shows the body wrongly resized after changing sketch 2"; a later Move of the
// sketch cascaded and corrected it). Bring the model up to date first.
void Application::flushPendingCascadesBeforeSave() {
    if (m_pendingSketchCascades.empty() || !m_document || !m_history) return;
    std::vector<int> ids(m_pendingSketchCascades.begin(), m_pendingSketchCascades.end());
    m_pendingSketchCascades.clear();
    for (int sid : ids)
        if (m_document->getSketch(sid)) cascadeFromSketchEdit(sid);
}

// Rebuild the bodies of sketches edited while the model was too heavy to follow
// every edit. Runs between frames behind the progress card, like any other
// slow commit, so the one long replay is visible and the window stays alive.
void Application::flushPendingSketchCascades() {
    if (m_pendingSketchCascades.empty()) return;
    std::vector<int> ids(m_pendingSketchCascades.begin(), m_pendingSketchCascades.end());
    m_pendingSketchCascades.clear();
    m_deferredHeavy.queue([this, ids = std::move(ids)]() {
        renderProgressFrame(-1.0f, materializr::tr("Updating the model..."));
        for (int sid : ids)
            if (m_document && m_document->getSketch(sid)) cascadeFromSketchEdit(sid);
        markDirty();
    });
}

void Application::writeSketchDraftIfDue() {
    // Periodically persist the in-progress sketch so a crash / kill doesn't lose
    // it. Cheap (sketches are tiny); throttled to ~2 s and skipped when nothing
    // changed since the last write.
    if (!m_inSketchMode || !m_activeSketch) return;
    int elems = m_activeSketch->elementCount();
    if (elems == 0) return; // nothing worth recovering yet
    // A sketch that is only looked at, or was just saved, is in the project file
    // as it is: a draft of it came back as an "unfinished" second copy. A shape
    // still being placed is not in the history yet, so it doesn't count as clean.
    if (m_activeSketchId >= 0 && !isDirty() &&
        !(m_sketchTool && m_sketchTool->isPlacing()))
        return;
    double now = ImGui::GetTime();
    if (elems == m_lastDraftElemCount && now - m_lastDraftWrite < 2.0) return;
    if (now - m_lastDraftWrite < 0.75) return; // hard floor against thrashing
    materializr::writeSketchDraft(*m_activeSketch,
                                  m_activeSketch->getSourceBody(),
                                  m_currentProjectPath);
    m_sketchDraftHold.draftWritten();
    m_lastDraftWrite = now;
    m_lastDraftElemCount = elems;
}

void Application::renderSketchRecoveryPrompt() {
    if (!m_pendingSketchRecovery) return;
    // Wait for the Welcome screen: opening a second popup at the same stack
    // level while it is up makes the two close each other every frame (see
    // the Welcome render site in run()). Fires the frame Welcome closes.
    if (m_welcomeScreen && m_welcomeScreen->isVisible()) return;
    ImGui::OpenPopup("Recover Sketch?");
    // Pin centered EVERY frame (not Appearing): on Android the popup can
    // first appear on a frame where the surface size isn't final yet, and an
    // Appearing-anchored centre computed from that degenerate viewport
    // strands the dialog in the top-left corner for good.
    ImVec2 c = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(c, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    // NoSavedSettings: this window's geometry is meaningless across launches
    // (it's re-centred every frame above), so never let a degenerate Pos/Size
    // - e.g. from some future popup-stack collision like the update-popup one
    // this class of bug already caused once - get written to imgui.ini and
    // self-perpetuate as the window's starting size on the next launch.
    if (ImGui::BeginPopupModal("Recover Sketch?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextUnformatted(
            materializr::tr("An unfinished sketch from your last session was found."));
        ImGui::TextDisabled("%s", materializr::tr("It wasn't committed before the app closed (a crash, or a restart)."));
        ImGui::Spacing();
        if (ImGui::Button(materializr::tr("Restore it"), materializr::uiSz(140, 0))) {
            restoreSketchDraftNow();
            m_pendingSketchRecovery = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Discard"), materializr::uiSz(140, 0))) {
            // ALL leftovers, not just the one offered: every launch that ended
            // mid-sketch leaves its own, and clearing one at a time made the
            // prompt come back once per leftover.
            materializr::clearAllOrphanSketchDrafts();
            m_pendingSketchRecovery = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Application::restoreSketchDraftNow() {
    Sketch draft;
    materializr::SketchDraftMeta meta;
    if (!materializr::readSketchDraft(draft, meta) || !meta.valid) {
        // Unreadable: drop the ORPHAN we were offered (not our own live draft
        // path, which after the per-instance split is a different file), so a
        // corrupt leftover isn't re-offered at every launch.
        materializr::clearSketchDraftAt(materializr::sketchDraftRestorePath());
        return;
    }
    // Put it back in the TAB it came from before restoring anything. Without
    // this the draft was grafted onto whatever session happened to be active,
    // which after project recovery is always tab 0 - so a sketch begun in an
    // untitled tab reappeared on top of an unrelated restored project (Steve,
    // 2026-09-04). sketchDraftTargetSession holds the whole decision.
    std::vector<std::string> paths;
    paths.reserve(m_sessions.size());
    for (size_t i = 0; i < m_sessions.size(); ++i)
        paths.push_back(i == m_activeSession ? m_currentProjectPath
                                             : m_sessions[i]->projectPath);
    const size_t want = materializr::sketchDraftTargetSession(
        meta.projectPath, paths, m_activeSession, activeSessionIsScratch());
    size_t target = want;
    bool madeTab = false;
    if (want >= m_sessions.size()) {
        target = createSession();            // its own tab, as it had been in
        madeTab = true;
    }
    if (target != m_activeSession && !switchToSession(target)) {
        // Refused (mid-sketch / thread re-cut). Can't happen at startup, but
        // keep the draft rather than restore it into the wrong project - it
        // will be offered again next launch.
        if (madeTab) closeSession(target);
        showToast(materializr::tr("Couldn't reopen the unfinished sketch's tab; it's still saved."));
        return;
    }

    // Re-enter sketch mode on the draft's plane (empty sketch; sets the undo
    // boundary here), then graft the geometry in AS A RECORDED MUTATION so the
    // restore is one undoable history step. Without this the restored geometry
    // had no history behind it, so Ctrl+Z couldn't touch it (the per-stroke
    // history from before the crash isn't in the draft - only the final shape).
    // (Face sketches re-bind their host face at Finish via ensureSketchSourceFace;
    // here we just restore the drawing on its plane so no work is lost.)
    enterSketchOnPlane(draft.getPlane());
    recordSketchMutation([&]{
        *m_activeSketch = draft;             // copy geometry + ids + constraints
        m_activeSketch->setSourceBody(meta.sourceBodyId);
    });
    m_sketchSolver->setSketch(m_activeSketch.get());
    m_sketchTool->setSketch(m_activeSketch.get());
    alignCameraToActiveSketch();
    m_meshesDirty = true;
    m_lastDraftElemCount = -1; // force a fresh draft write going forward
    // Consumed. The orphan lives in the DEAD instance's slot; from here we
    // autosave into our own, so leaving it would re-offer this sketch at every
    // future launch.
    materializr::clearSketchDraftAt(materializr::sketchDraftRestorePath());
    std::fprintf(stdout, "[Recovery] restored in-progress sketch (%d elements)"
                         " into tab %zu%s\n",
                 m_activeSketch->elementCount(), m_activeSession,
                 madeTab ? " (new)" : "");
}

} // namespace materializr
