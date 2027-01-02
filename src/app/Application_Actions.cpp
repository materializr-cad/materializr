// Actions: what a toolbar button, a menu entry or a keyboard shortcut does.
// Part of the Application class; the rest is in the other Application*.cpp files.

#include "gl_common.h"
#include "app/Application.h"
#include "android_platform.h"
#include "ui/ToolDialog.h"
#include "../core/SketchSignature.h"
#include "app/DeferredTasks.h"
#include "app/DrawThrottle.h"
#include "app/Window.h"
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
#include "ui/BugReportDialog.h"
#include "ui/LandingPage.h"
#include "ui/LengthField.h"   // trFormat
#include "app/ProjectSession.h"
#include "ui_layout_bridge.h"
#include "ui/ShortcutsPanel.h"
#include "ui/HelpPanel.h"
#include "ui/MeasureTool.h"
#include "ui/UpdateChecker.h"
#include "modeling/Sketch.h"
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
#include "modeling/DuplicateSketchOp.h"
#include "modeling/DeleteSketchOp.h"
#include "modeling/DeleteConstructionOp.h"
#include "modeling/ConstructionAxisOp.h"
#include "modeling/TransformOp.h"
#include "core/Units.h"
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
#include "core/EventBus.h"
#include "core/UiKeepAlive.h"
#include "plugin/PluginContext.h"
#include "plugin/PluginRegistry.h"
#include "core/MeshParams.h"
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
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

namespace materializr {

namespace {
// Tapping the tool that is ALREADY active puts it down - back to Select/Move -
// instead of re-arming the same tool. Every sketch tool button used to call
// setMode() unconditionally, so a drawing tool could only be left by explicitly
// reaching for Select; on a tablet, where the reflex is to tap the lit button
// again, that reads as the tool being stuck (#71).
//
// setMode() already cancels any in-progress shape and clears the placement
// state, so a second tap on a half-drawn shape abandons it - the same outcome
// as Escape, which is what that reflex expects.
void toggleSketchMode(SketchTool* tool, SketchToolMode mode) {
    if (!tool) return;
    tool->setMode(tool->getMode() == mode ? SketchToolMode::Select : mode);
}
} // namespace

void Application::undoWithCascade() {
    if (deferHeavyUndoRedo(false)) return;
    auto trackBodies = trackBodyChanges();
    m_history->undo(*m_document);
    const int idx = m_history->lastUndoneStep();
    const int activeSketchId = (m_inSketchMode && m_activeSketch) ? m_activeSketchId : -1;
    materializr::dispatchUndoRedoCascade(idx, m_history->getStep(idx), *m_document,
        activeSketchId, [&](int sid) { requestSketchCascade(sid); });
}

void Application::redoWithCascade() {
    if (deferHeavyUndoRedo(true)) return;
    auto trackBodies = trackBodyChanges();
    m_history->redo(*m_document);
    const int idx = m_history->lastRedoneStep();
    const int activeSketchId = (m_inSketchMode && m_activeSketch) ? m_activeSketchId : -1;
    materializr::dispatchUndoRedoCascade(idx, m_history->getStep(idx), *m_document,
        activeSketchId, [&](int sid) { requestSketchCascade(sid); });
}



void Application::handleToolAction(int action) {
    ToolAction a = static_cast<ToolAction>(action);
    // These start without beginIop, which cancels a live operation first. Under
    // a live one, its Cancel would take their sketch, plane or step out again.
    switch (a) {
        case ToolAction::StartSketch:
        case ToolAction::StartSketchXY:
        case ToolAction::StartSketchXZ:
        case ToolAction::StartSketchYZ:
        case ToolAction::SketchOnFace:
        case ToolAction::Mirror:
        case ToolAction::Revolve:
        case ToolAction::AddPlane:
        case ToolAction::MergeFaces:
            cancelAllInteractivePreviews();
            break;
        default: break;
    }
    switch (a) {
        case ToolAction::StartSketch: enterSketchMode(); break;
        // Each plane is built so that alignCameraToActiveSketch (camera at +normal,
        // up = plane YDirection) reproduces the matching ViewCube view exactly, in
        // this Y-up world: XY = Top, XZ = Front, YZ = Right. gp_Ax3(origin, normal,
        // xDir); YDirection (the camera up) = normal × xDir.
        // For the explicit base-plane buttons we prime the camera with the
        // canonical Top / Front / Right "up" first - without it, alignCamera
        // ToActiveSketch's continuity-preservation logic snaps the up vector
        // to whichever in-plane axis happened to project from the previous
        // view (e.g. world +X), making XY / XZ visually indistinguishable
        // with an empty viewport. Setting the canonical up here makes each
        // plane land on its CAD-traditional orientation.
        case ToolAction::StartSketchXY: // Top: camera +Y; the sketch's +Y (= screen-up once aligned) is world -Z, the user's +Y
            if (m_viewport) m_viewport->getCamera().setUp({0.0f, 0.0f, 1.0f});
            enterSketchOnPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0)))); break;
        case ToolAction::StartSketchXZ: // Front: camera +Z, screen-up = world +Y (user +Z)
            if (m_viewport) m_viewport->getCamera().setUp({0.0f, 1.0f, 0.0f});
            enterSketchOnPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)))); break;
        case ToolAction::StartSketchYZ: // Right: camera +X, screen-up = world +Y (user +Z)
            if (m_viewport) m_viewport->getCamera().setUp({0.0f, 1.0f, 0.0f});
            enterSketchOnPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0), gp_Dir(0, 0, -1)))); break;
        case ToolAction::SketchOnFace: {
            const auto& sel = m_selection->getSelection();
            for (const auto& entry : sel) {
                if (entry.type == SelectionType::Face && !entry.shape.IsNull()) {
                    enterSketchOnFace(TopoDS::Face(entry.shape), entry.bodyId);
                    break;
                }
                // Sketch on a construction plane: same enter-sketch path the
                // XY/XZ/YZ start-sketch toolbar actions use, just with the
                // plane's stored gp_Pln rather than a canonical one.
                if (entry.type == SelectionType::Plane && entry.planeId >= 0) {
                    const auto* p = m_document->getPlane(entry.planeId);
                    if (p) enterSketchOnPlane(p->plane);
                    break;
                }
            }
            break;
        }
        case ToolAction::ExitSketchDiscard: {
            // Rewind history to where the user entered this sketch, then
            // leave sketch mode. Drops every line / circle / arc / etc. the
            // user drew, plus any in-progress placement state.
            if (m_inSketchMode && m_history && m_sketchTool) {
                auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
                m_sketchTool->onCancel(); // clear m_isPlacing etc.
                while (m_history->currentStep() > m_sketchEntryHistoryStep &&
                       m_history->canUndo()) {
                    m_history->undo(*m_document);
                }
                m_sketchEntryHistoryStep = -1;
                // After undo'ing everything we did since entry, also remove
                // the sketch from the document if it ended up empty.
                if (m_activeSketch && m_activeSketch->elementCount() == 0 &&
                    m_activeSketchId >= 0) {
                    m_document->removeSketch(m_activeSketchId);
                }
            }
            // Use the same exit path the close-without-saving flow uses -
            // leaves the camera where it is and clears sketch state.
            if (m_inSketchMode) {
                exitSketchMode();
                m_sketchDraftHold.drop();   // thrown away on purpose: don't offer it back
            }
            break;
        }
        case ToolAction::FinishSketch: {
            if (m_inSketchMode) {
                recordSketchMutation([&]{ m_sketchTool->onConfirm(); });
                exitSketchMode();
            }
            break;
        }
        case ToolAction::EditSketch: {
            const auto& sel = m_selection->getSelection();
            // Accept a selected whole sketch OR a selected sketch region (edit the
            // region's parent sketch) so "Edit Sketch" works from the region tools.
            for (const auto& entry : sel) {
                if ((entry.type == SelectionType::Sketch ||
                     entry.type == SelectionType::SketchRegion) && entry.sketchId >= 0) {
                    editSketch(entry.sketchId);
                    break;
                }
            }
            break;
        }
        case ToolAction::ExtrudeSketch: {
            // "Extrude From" - always creates a new body (Push/Pull is the
            // modify-in-place tool). Priority: selected region(s) > whole
            // sketch(es) > face silhouette. The region branch is what makes a
            // single letter of a text sketch (or the circle inside a
            // rectangle) extrudable on its own - clicking a region selects
            // it, so the explicit pick must win over the whole profile.
            // Every selected region / sketch counts, across sketches too.
            const auto& sel = m_selection->getSelection();
            bool started = extrudeSelectedProfiles(ExtrudeMode::NewBody);
            if (!started) {
                for (const auto& entry : sel) {
                    if (entry.type == SelectionType::Face && !entry.shape.IsNull()) {
                        beginInteractiveExtrude(entry.shape,
                                                ExtrudeMode::NewBody,
                                                /*targetBody=*/-1);
                        started = true;
                        break;
                    }
                }
            }
            if (!started)
                showToast(materializr::tr("Select a sketch or a face to extrude first."));
            break;
        }

        case ToolAction::SubtractSketch: {
            // Clicking a sketch in the viewport selects a region, so those come
            // first; a whole-sketch selection (from the Items panel) is the
            // fallback. All of them cut together, like Push/Pull.
            const bool started = extrudeSelectedProfiles(ExtrudeMode::Subtract);
            if (!started)
                showToast(materializr::tr("Select a sketch (or a region of one) to cut with first."));
            break;
        }
        case ToolAction::PushPull: {
            beginPushPull();
            break;
        }
        case ToolAction::MoveFace: {
            beginMoveFace();
            break;
        }
        case ToolAction::LookAtSketch: {
            alignCameraToActiveSketch();
            break;
        }
        case ToolAction::SelectSketch:
            if (m_inSketchMode) m_sketchTool->setMode(SketchToolMode::Select);
            break;
        case ToolAction::SketchPoint:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Point);
            break;
        case ToolAction::Line:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Line);
            break;
        case ToolAction::Circle:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Circle);
            break;
        case ToolAction::Rectangle:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Rectangle);
            break;
        case ToolAction::Arc:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Arc);
            break;
        case ToolAction::Spline:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Spline);
            break;
        case ToolAction::Polygon:
            if (m_inSketchMode) {
                // Side count comes from the toolbar's Polygon popout.
                m_sketchTool->setPolygonSides(m_toolbar->getRequestedPolygonSides());
                toggleSketchMode(m_sketchTool.get(), SketchToolMode::Polygon);
            }
            break;
        case ToolAction::Trim:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Trim);
            break;
        case ToolAction::SketchOffset:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Offset);
            break;
        case ToolAction::SketchReference:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Reference);
            break;
        case ToolAction::SketchCorner:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Corner);
            break;
        case ToolAction::SketchFill:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Fill);
            break;
        case ToolAction::SketchDimension:
            if (m_inSketchMode) toggleSketchMode(m_sketchTool.get(), SketchToolMode::Dimension);
            break;
        case ToolAction::SketchText:
            if (m_inSketchMode) {
                // First activation: default to the UI font (always bundled).
                if (m_sketchTool->getTextFontPath().empty()) {
                    m_sketchTool->setTextFontPath(
                        resolveBundledFont("JetBrainsMono-Regular.ttf"));
                }
                seedUprightPlacementAngle();
                m_sketchTool->setMode(SketchToolMode::Text);
            }
            break;

        case ToolAction::SketchAirfoil:
            if (m_inSketchMode) {
                // Filter by CONTENT, not extension: .dat is one of the most
                // generic extensions there is, and airfoil files also ship as
                // .txt or .air. The parser is what decides -- it refuses
                // anything that is not chord-normalised, with a reason.
                materializr::FileDialogs::openFile(
                    "Import Airfoil Section",
                    {{"Airfoil coordinates", "*.dat *.txt *.air *.DAT *.TXT"}},
                    [this](const std::string& path) {
                        if (path.empty() || !m_sketchTool) return;
                        materializr::AirfoilProfile prof;
                        std::string err;
                        if (!materializr::AirfoilImport::load(path, prof, &err)) {
                            showToast(materializr::trFormat("Not an airfoil file: %s",
                                                            materializr::tr(err.c_str())));
                            return;
                        }
                        // A published section is typically 60-200 points per
                        // surface; that many spline control points is slow to
                        // solve and to walk for regions, and buys nothing at
                        // model scale. The panel can raise it.
                        materializr::AirfoilImport::simplify(prof, 40);
                        m_airfoilPointBudget = 40;
                        m_airfoilSource = path;
                        m_sketchTool->setAirfoil(std::move(prof));
                        seedUprightPlacementAngle();
                        m_sketchTool->setMode(SketchToolMode::Airfoil);
                    });
            }
            break;

        case ToolAction::SketchSvg:
            if (m_inSketchMode) {
                materializr::FileDialogs::openFile(
                    "Import SVG", {{"SVG Files", "*.svg *.SVG"}},
                    [this](const std::string& path) {
                        if (path.empty() || !m_sketchTool) return;
                        materializr::SvgPaths svg;
                        if (!materializr::SvgImport::load(path, svg)) return;
                        m_sketchTool->setSvgPaths(std::move(svg));
                        seedUprightPlacementAngle();
                        m_sketchTool->setMode(SketchToolMode::Svg);
                    });
            }
            break;

        // --- Sketch constraints (opt-in only; nothing autoConstrains) ---
        case ToolAction::SketchConstrainCoincident:
            applySketchConstraint(ConstraintType::Coincident); break;
        case ToolAction::SketchConstrainHorizontal:
            applySketchConstraint(ConstraintType::Horizontal); break;
        case ToolAction::SketchConstrainVertical:
            applySketchConstraint(ConstraintType::Vertical); break;
        case ToolAction::SketchConstrainParallel:
            applySketchConstraint(ConstraintType::Parallel); break;
        case ToolAction::SketchConstrainPerpendicular:
            applySketchConstraint(ConstraintType::Perpendicular); break;
        case ToolAction::SketchConstrainEqual:
            applySketchConstraint(ConstraintType::Equal); break;
        case ToolAction::SketchConstrainFixed:
            applySketchConstraint(ConstraintType::Fixed); break;
        case ToolAction::SketchDimDistance:
            applySketchConstraint(ConstraintType::Distance); break;
        case ToolAction::SketchDimAngle:
            applySketchConstraint(ConstraintType::Angle); break;
        case ToolAction::SketchDimRadius:
            applySketchConstraint(ConstraintType::Radius); break;
        case ToolAction::SketchConstrainTangent:
            applySketchConstraint(ConstraintType::Tangent); break;
        case ToolAction::SketchConstrainConcentric:
            applySketchConstraint(ConstraintType::Concentric); break;

        // --- Sketch element transforms (operate on the Select-mode selection) ---
        // Rotate is handled by the sketch gizmo's ring handle (see Application_
        // Viewport.cpp), not as a toolbar action.
        case ToolAction::SketchMirror: {
            // Interactive mirror: arm a draggable/rotatable mirror line with a
            // live preview; the dialog's "Mirror" button commits (see
            // Application_Dialogs.cpp + Application_Viewport.cpp).
            if (!m_inSketchMode || !m_activeSketch || !m_sketchTool) break;
            if (!m_sketchTool->beginMirror())
                std::fprintf(stdout, "Mirror: nothing to mirror\n");
            break;
        }
        case ToolAction::SketchCopy: {
            if (!m_inSketchMode || !m_activeSketch || !m_sketchTool) break;

            // Operate on the current sketch-element selection, or - if nothing
            // is selected (the common case when the user hasn't switched into
            // Select mode yet) - on the whole sketch.
            Sketch::ElementIds src;
            if (m_sketchTool->hasElementSelection()) {
                src.points  = m_sketchTool->getSelectedPoints();
                src.lines   = m_sketchTool->getSelectedLines();
                src.circles = m_sketchTool->getSelectedCircles();
                src.arcs    = m_sketchTool->getSelectedArcs();
                src.splines = m_sketchTool->getSelectedSplines();
            } else {
                src = m_activeSketch->allElementIds();   // no selection -> entire sketch
            }
            if (src.empty()) break;

            // Copy: duplicate everything selected - lines, circles, arcs and
            // splines as well as points (it used to copy only points and lines,
            // #182) - OFFSET by a couple grid steps so the copy is visibly
            // distinct from the original (landing them exactly on top read as
            // "nothing happened"), then SELECT the copies and switch to Select
            // mode so the move gizmo arms over them.
            float gstep = m_sketchTool->getGridStep();
            float off = (gstep > 0.0f) ? gstep * 2.0f : 5.0f;
            auto before = std::make_shared<Sketch>(*m_activeSketch);
            const Sketch::ElementIds made = m_activeSketch->copyElements(src, glm::vec2(off, off));
            // Record + select the duplicates. setMode FIRST, then select, so the
            // mode switch can't clear the selection - that leaves the copies
            // selected in Select mode, which auto-shows the move gizmo over them
            // so the user can drag them straight off the originals.
            m_sketchTool->setMode(SketchToolMode::Select);
            m_sketchTool->setSelectionFull(made.points, made.lines, made.circles,
                                           made.arcs, made.splines);

            auto after = std::make_shared<Sketch>(*m_activeSketch);
            if (before->getPoints().size() != after->getPoints().size()) {
                auto op = std::make_unique<SketchEditOp>(m_activeSketch, before, after);
                m_history->pushExecuted(std::move(op), *m_document);
                if (m_activeSketchId >= 0) requestSketchCascade(m_activeSketchId);
            }
            break;
        }

        case ToolAction::SketchLinearPattern:
            beginSketchPattern(PatternKind::Linear);
            break;
        case ToolAction::SketchRadialPattern:
            beginSketchPattern(PatternKind::Radial);
            break;
        case ToolAction::SketchCycleInference:
            if (m_sketchTool) {
                using IL = SketchTool::InferenceLevel;
                IL cur = m_sketchTool->getInferenceLevel();
                // Cycle strongest -> weakest, wrapping: Max -> Full -> Reduced -> Off -> Max.
                IL next = cur == IL::Max     ? IL::Full
                        : cur == IL::Full    ? IL::Reduced
                        : cur == IL::Reduced ? IL::Off
                                             : IL::Max;
                m_sketchTool->setInferenceLevel(next);
                // Persist immediately. The settings combo saves on change, but
                // this toolbar button didn't - so a level picked here was lost on
                // restart (Android kills the process on swipe-away, so there's no
                // exit-save to fall back on). inferenceLevel is a saved setting.
                saveAppSettings();
            }
            break;
        case ToolAction::SketchToggleDrawOrigin:
            if (m_sketchTool) {
                using RM = SketchTool::RectMode;
                using CM = SketchTool::CircleMode;
                if (m_sketchTool->getMode() == SketchToolMode::Rectangle)
                    m_sketchTool->setRectMode(
                        m_sketchTool->getRectMode() == RM::Corner ? RM::Center : RM::Corner);
                else if (m_sketchTool->getMode() == SketchToolMode::Circle)
                    m_sketchTool->setCircleMode(
                        m_sketchTool->getCircleMode() == CM::Center ? CM::TwoPoint : CM::Center);
            }
            break;

        case ToolAction::SketchConstruction:
            if (m_inSketchMode && m_sketchTool && m_activeSketch) {
                // Elements picked in Select mode: flip them. Otherwise the
                // button is the "draw as construction" mode for the tools.
                std::vector<int> ids;
                if (m_sketchTool->getMode() == SketchToolMode::Select) {
                    for (int id : m_sketchTool->getSelectedLines())   ids.push_back(id);
                    for (int id : m_sketchTool->getSelectedCircles()) ids.push_back(id);
                    for (int id : m_sketchTool->getSelectedArcs())    ids.push_back(id);
                    for (int id : m_sketchTool->getSelectedSplines()) ids.push_back(id);
                }
                if (!ids.empty()) {
                    // All construction already -> make them real again; any
                    // mix or all real -> make them construction.
                    bool allConstruction = true;
                    for (int id : ids)
                        if (!m_activeSketch->isConstructionElement(id)) { allConstruction = false; break; }
                    recordSketchMutation([&]{
                        for (int id : ids)
                            m_activeSketch->setElementConstruction(id, !allConstruction);
                    });
                    markDirty();
                } else {
                    m_sketchTool->setConstructionDraw(!m_sketchTool->getConstructionDraw());
                }
            }
            break;

        case ToolAction::ResetCamera: m_viewport->getCamera().reset(); break;
        case ToolAction::Measure:
            if (m_measureTool) {
                // Activating the tool drops the user at the mode picker. The
                // panel renders three mode buttons (Object / Edge / Point-to-
                // Point) and waits for them to pick one.
                m_measureTool->setMode(MeasureMode::PickMode);
            }
            break;

        case ToolAction::Move: {
            // A selected face turns Move into Move Face - same verb to the user,
            // the selection picks body-vs-face. Trigger whenever a face is in the
            // selection (even if a hole edge / wall is the *primary* pick - those
            // refine hole behavior), so the edge doesn't route us to body-move.
            bool moveFaceSel = false;
            for (const auto& e : m_selection->getSelection())
                if (e.type == SelectionType::Face && !e.shape.IsNull()) { moveFaceSel = true; break; }
            if (moveFaceSel) {
                beginMoveFace();
                break;
            }
            // Edges that form one hole's rim: the selection picks the verb
            // (tilt / reshape / slide). Same button, as with faces.
            if (beginMoveHoleFromEdges()) break;
            // Bodies / standalone sketches / construction planes all get the
            // Move gizmo - the viewport gizmo-visibility block handles whichever
            // selection type is active. SketchRegion picks count as the parent
            // sketch. For sketches the click "arms" the gizmo for the current
            // sketch id; selection-change clears the arm so the next sketch
            // selection again shows just the toolbar options.
            const bool isPlane =
                m_selection->primaryType() == SelectionType::Plane;
            const bool isAxis  =
                m_selection->primaryType() == SelectionType::Axis;
            if (!m_selection->hasSelectedBodies() &&
                !m_selection->hasSelectedSketches() &&
                !m_selection->hasSelectedSketchRegions() &&
                !isPlane && !isAxis) break;
            m_gizmo->setMode(GizmoMode::Translate);
            m_selection->setNavigationOnly(false);
            for (const auto& e : m_selection->getSelection()) {
                if ((e.type == SelectionType::Sketch ||
                     e.type == SelectionType::SketchRegion) && e.sketchId >= 0) {
                    m_sketchGizmoArmed = true;
                    m_sketchGizmoArmedFor = e.sketchId;
                    break;
                }
                if (e.type == SelectionType::Plane && e.planeId >= 0) {
                    m_planeGizmoArmed = true;
                    m_planeGizmoArmedFor = e.planeId;
                    break;
                }
                if (e.type == SelectionType::Axis && e.axisId >= 0) {
                    m_axisGizmoArmed = true;
                    m_axisGizmoArmedFor = e.axisId;
                    break;
                }
            }
            break;
        }
        case ToolAction::Rotate: {
            // A selected face turns Rotate into a face TILT (the loft engine
            // with a rotation about the face centre - same mechanic as Move).
            {
                bool faceSel = false;
                for (const auto& e : m_selection->getSelection())
                    if (e.type == SelectionType::Face && !e.shape.IsNull()) { faceSel = true; break; }
                if (faceSel) { beginMoveFace(FaceXform::Rotate); break; }
            }
            // Axis doesn't get Rotate - an infinite line has no meaningful
            // rotation handle. Rotate is body / sketch / plane only.
            const bool isPlane =
                m_selection->primaryType() == SelectionType::Plane;
            if (!m_selection->hasSelectedBodies() &&
                !m_selection->hasSelectedSketches() &&
                !m_selection->hasSelectedSketchRegions() &&
                !isPlane) break;
            m_gizmo->setMode(GizmoMode::Rotate);
            m_selection->setNavigationOnly(false);
            for (const auto& e : m_selection->getSelection()) {
                if ((e.type == SelectionType::Sketch ||
                     e.type == SelectionType::SketchRegion) && e.sketchId >= 0) {
                    m_sketchGizmoArmed = true;
                    m_sketchGizmoArmedFor = e.sketchId;
                    break;
                }
                if (e.type == SelectionType::Plane && e.planeId >= 0) {
                    m_planeGizmoArmed = true;
                    m_planeGizmoArmedFor = e.planeId;
                    break;
                }
            }
            break;
        }
        case ToolAction::Scale: {
            // A selected face routes to Scale Face - the ONE face-scale tool.
            // This used to run MoveFaceOp::Scale as a separate thing, on the
            // theory that scaling the face and re-sloping the walls toward a
            // scaled copy were different operations. Measured, they are not:
            // a 20mm box top scaled to 50% gives the identical 4666.667
            // frustum either way, because MoveFaceOp::Scale IS ScaleFaceOp
            // with the blend length at the full depth - which is already what
            // ScaleFaceController defaults to. The face rails no longer offer
            // a Scale button at all; classic's shared Transform row still
            // shows one, and this is what keeps it honest.
            //
            // MoveFaceOp::Kind::Scale stays in the op layer: saved projects
            // recorded it and must replay and edit exactly as before.
            {
                bool faceSel = false;
                for (const auto& e : m_selection->getSelection())
                    if (e.type == SelectionType::Face && !e.shape.IsNull()) { faceSel = true; break; }
                if (faceSel) { beginIop(m_scaleFaceCtl); break; }
            }
            // Scale-on-sketch is a no-op (the plane is 2D-infinite), so we
            // keep this body-only.
            if (!m_selection->hasSelectedBodies()) break;
            m_gizmo->setMode(GizmoMode::Scale);
            m_selection->setNavigationOnly(false);
            break;
        }
        case ToolAction::Split: {
            beginIop(m_splitCtl);
            break;
        }

        case ToolAction::Mirror: {
            const auto& sel = m_selection->getSelection();
            if (!sel.empty() && sel[0].bodyId >= 0) {
                m_mirrorBodyId = sel[0].bodyId;
                // Every selected body is mirrored, not just the first.
                m_mirrorBodyIds.clear();
                for (const auto& e : sel)
                    if (e.bodyId >= 0 && std::find(m_mirrorBodyIds.begin(),
                                                   m_mirrorBodyIds.end(), e.bodyId) == m_mirrorBodyIds.end())
                        m_mirrorBodyIds.push_back(e.bodyId);
                m_mirrorPickFace = false;
                m_showMirrorPopup = true;
            }
            break;
        }

        case ToolAction::Revolve:
            // (kept in the enum for stability with older bindings; the
            //  Toolbar entry was removed in the RevolvePlugin refactor.
            //  Dispatch is handled by the requestInteractiveOp path now.)
            beginRevolve();
            break;

        case ToolAction::Fillet: {
            if (m_selection->selectedEdgeCount() == 0) selectEdgesAroundSelectedFaces();
            if (m_selection->selectedEdgeCount() >= 1)
                beginInteractiveEdgeOp(EdgeOpType::Fillet);
            break;
        }

        case ToolAction::Chamfer: {
            if (m_selection->selectedEdgeCount() == 0) selectEdgesAroundSelectedFaces();
            if (m_selection->selectedEdgeCount() >= 1)
                beginInteractiveEdgeOp(EdgeOpType::Chamfer);
            break;
        }

        case ToolAction::EditDiameter: {
            beginIop(m_resizeCylCtl);   // resolves its own pick from the selection
            break;
        }
        case ToolAction::Thread: {
            // Same detector as Edit Diameter, and now the same VALUE - Thread
            // used to read the resize state's members as its input.
            const auto pick = detectCylindricalResizeCandidate();
            if (pick.ok) beginThread(pick);
            break;
        }

        case ToolAction::Shell: {
            beginIop(m_shellCtl);
            break;
        }

        case ToolAction::Taper: {
            beginIop(m_taperCtl);
            break;
        }

        case ToolAction::ScaleFace: {
            beginIop(m_scaleFaceCtl);
            break;
        }

        case ToolAction::ProjectSketch: {
            beginIop(m_projectSketchCtl);
            break;
        }

        case ToolAction::RemoveFace: {
            beginIop(m_defeatureCtl);
            break;
        }
        case ToolAction::OffsetFace: {
            beginIop(m_offsetFaceCtl);
            break;
        }
        case ToolAction::SculptFace: {
            beginIop(m_sculptFaceCtl);
            break;
        }
        case ToolAction::ExtendSurface: {
            beginIop(m_extendSurfCtl);
            break;
        }
        case ToolAction::OffsetSurface: {
            beginIop(m_offsetSurfCtl);
            break;
        }
        case ToolAction::TrimSurface: {
            beginIop(m_trimSurfCtl);
            break;
        }
        case ToolAction::SurfaceExtrude: {
            int sketchId = -1;
            int curveId = -1;
            for (const auto& entry : m_selection->getSelection()) {
                if ((entry.type == SelectionType::Sketch ||
                     entry.type == SelectionType::SketchRegion ||
                     entry.type == SelectionType::SketchCurve) &&
                    entry.sketchId >= 0) {
                    sketchId = entry.sketchId;
                    curveId = (entry.type == SelectionType::SketchCurve)
                        ? entry.subShapeIndex : -1;
                    break;
                }
            }
            if (sketchId < 0) {
                showToast(materializr::tr("Select a sketch or curve to extrude as a surface first."));
                break;
            }
            cancelAllInteractivePreviews();
            m_extrudeCtl.beginSurfaceExtrude(iopContext(), sketchId, curveId);
            break;
        }
        case ToolAction::PlaneFromCurve: {
            int sketchId = -1, curveId = -1;
            for (const auto& entry : m_selection->getSelection()) {
                if (entry.type == SelectionType::SketchCurve &&
                    entry.sketchId >= 0 && entry.subShapeIndex >= 0) {
                    sketchId = entry.sketchId;
                    curveId = entry.subShapeIndex;
                    break;
                }
            }
            if (sketchId < 0 || curveId < 0) {
                showToast(materializr::tr("Select a sketch curve first."));
                break;
            }
            m_curvePlaneOpen = true;
            m_curvePlaneSketchId = sketchId;
            m_curvePlaneCurveId = curveId;
            m_curvePlaneMode = 0;
            m_curvePlaneAnchor = 0;
            m_curvePlaneOffset = 0.0;
            break;
        }
        case ToolAction::AxisFromCurve: {
            int sketchId = -1, curveId = -1;
            for (const auto& entry : m_selection->getSelection()) {
                if (entry.type == SelectionType::SketchCurve &&
                    entry.sketchId >= 0 && entry.subShapeIndex >= 0) {
                    sketchId = entry.sketchId;
                    curveId = entry.subShapeIndex;
                    break;
                }
            }
            auto sk = (sketchId >= 0 && m_document) ? m_document->getSketch(sketchId) : nullptr;
            if (!sk || curveId < 0) {
                showToast(materializr::tr("Select a straight sketch line first."));
                break;
            }
            const Sketch::CurveFrame cf = sk->curveFrame(curveId);
            if (!cf.valid || !cf.isStraight) {
                showToast(materializr::tr("Axis from curve needs a straight sketch line."));
                break;
            }
            auto op = std::make_unique<ConstructionAxisOp>();
            op->setType(AxisCreationType::AlongEdge);
            op->setOrigin(cf.mid);
            op->setDirection(cf.tangent);
            op->setName("Axis (Curve)");
            if (m_history && m_history->pushOperation(std::move(op), *m_document)) {
                markDirty();
                showToast(materializr::tr("Created construction axis along line."), 2.5);
            }
            break;
        }

        case ToolAction::AddPlane: {
            beginConstructionPlane();   // picks parallel-to-face / tangent from the selection
            break;
        }

        case ToolAction::MergeFaces: {
            auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
            // The repair half of #81, for geometry that was ALREADY split when
            // it arrived (imported STEP) or was edited before the ops started
            // preventing new seams.
            //
            // Picked faces beat picked bodies. A face selection is the user
            // saying "these two are one face", which bounds the merge to those
            // faces and lets the op try a much looser tolerance than is ever
            // safe body-wide - the seams left on a real imported part are
            // near-coplanar, not exactly coplanar. With no faces picked it is
            // the conservative whole-body pass.
            if (refuseMeshSelection("Merge Faces")) break;
            int merged = 0, attempted = 0;
            if (m_selection->selectedFaceCount() >= 2) {
                std::map<int, std::vector<TopoDS_Shape>> byBody;
                for (const auto& e : m_selection->getSelection())
                    if (e.type == SelectionType::Face && !e.shape.IsNull() &&
                        e.bodyId >= 0)
                        byBody[e.bodyId].push_back(e.shape);
                MergeFacesOp::Refusal why = MergeFacesOp::Refusal::None;
                for (auto& [id, faces] : byBody) {
                    if (faces.size() < 2) continue;   // one face alone can't merge
                    ++attempted;
                    auto op = std::make_unique<MergeFacesOp>();
                    op->setBody(id);
                    op->setFaces(faces);
                    MergeFacesOp::resetLastRefusal();
                    if (m_history->pushOperation(std::move(op), *m_document)) ++merged;
                    // pushOperation took the op by value and has destroyed it;
                    // the reason is parked on the class. Read it now.
                    else if (why == MergeFacesOp::Refusal::None)
                        why = MergeFacesOp::lastRefusal();
                }
                if (merged == 0) {
                    // Say which failure it was. The old text named a tolerance
                    // problem for every refusal, including the two that no
                    // tolerance can fix, which sends people hunting for a
                    // setting instead of looking at the faces they picked.
                    const char* msg = nullptr;
                    switch (why) {
                        case MergeFacesOp::Refusal::OppositeNormals:
                            msg = "Those faces point in opposite directions - they "
                                  "lie in the same plane, but the material is on opposite "
                                  "sides, so they are different surfaces of the part rather "
                                  "than two halves of one. Merging can't join them, and "
                                  "wouldn't add material to either.";
                            break;
                        case MergeFacesOp::Refusal::NotAdjacent:
                            msg = "Those faces don't touch - merging dissolves the "
                                  "edge between two faces, and there isn't one. If a small "
                                  "step separates them, level it first, then merge.";
                            break;
                        case MergeFacesOp::Refusal::Unsafe:
                            msg = "That merge would have moved material, so it was refused "
                                  "- the faces are one surface, but joining them "
                                  "would reshape the part rather than tidy it.";
                            break;
                        case MergeFacesOp::Refusal::FacesNotFound:
                            msg = "Couldn't find those faces on the body any more - "
                                  "they may already have been merged.";
                            break;
                        default: break;   // NotSameSurface and friends: the tolerance text below is right
                    }
                    showToast(materializr::tr(attempted == 0
                        ? "Pick two or more faces on the SAME body to merge them."
                        : (msg ? msg
                               : "Couldn't merge those - they aren't close enough "
                                 "to one surface, or the merge wouldn't hold together.")));
                }
            } else {
                const std::vector<int> bodies = materializr::selectedBodyIds(*m_selection);
                if (bodies.empty()) break;
                for (int id : bodies) {
                    auto op = std::make_unique<MergeFacesOp>();
                    op->setBody(id);
                    if (m_history->pushOperation(std::move(op), *m_document)) ++merged;
                }
                // The whole-body pass only takes exactly-coplanar faces. Point
                // the user at the face-picking route rather than implying the
                // part is as merged as it can get.
                if (merged == 0)
                    showToast(materializr::tr("Nothing exactly coplanar left to merge - pick "
                                              "the faces either side of a seam and try again."));
            }
            // The picked faces are gone - they were replaced by the face they
            // merged into. Holding on to them would leave the highlight drawing
            // shapes the body no longer has, and hand the next op dead
            // references.
            if (merged > 0) m_selection->clear();
            break;
        }

        case ToolAction::Unfold: {
            beginUnfoldDialog();
            break;
        }

        case ToolAction::EditFilletChamfer: {
            // Find the FilletOp / ChamferOp in history that owns the picked face,
            // then re-open it for editing with the existing radius / distance.
            TopoDS_Shape pickedFace;
            int pickedBodyId = -1;
            for (const auto& e : m_selection->getSelection()) {
                if (e.type == SelectionType::Face && !e.shape.IsNull()) {
                    pickedFace = e.shape; pickedBodyId = e.bodyId; break;
                }
            }
            if (pickedFace.IsNull()) break;
            // Remember which body's face was clicked - the edit path uses it to
            // detect a baked feature (clicked body doesn't change after edit).
            m_edgeOpPickedBodyId = pickedBodyId;
            // Edit the op that BEST owns the picked face - highest
            // ownsFaceScore (exact IsSame beats the geometric fallback), latest
            // on ties. The old first-match loop opened an earlier fuzzy
            // over-matching fillet instead of the actual chamfer under the
            // cursor (#49); the Toolbar's button uses the same rule.
            const auto& ops = m_history->operations();
            int bestI = -1, bestScore = 0;
            for (int i = 0; i < static_cast<int>(ops.size()); ++i) {
                const auto& op = ops[i];
                if (!op || !op->isEnabled()) continue;
                if (op->kind() != Operation::Kind::Fillet &&
                    op->kind() != Operation::Kind::Chamfer) continue;
                int sc = op->ownsFaceScore(pickedFace);
                if (sc > 0 && sc >= bestScore) { bestScore = sc; bestI = i; }
            }
            if (bestI >= 0) beginInteractiveEdgeOpEdit(bestI);
            break;
        }

        default: break;
    }
}

bool Application::keyPressed(KeyAction a, bool repeat) const {
    const KeyChord& c = m_keyBindings.chord(a);
    if (!c.bound()) return false;
    const ImGuiIO& io = ImGui::GetIO();
    const bool ctrl = Window::isCtrlDown() || io.KeyCtrl;
    if (!m_keyBindings.matches(a, c.key, ctrl, io.KeyShift, io.KeyAlt)) return false;
    // A chord without Ctrl or Alt is a typing key (D, F, Delete...): leave it to
    // the text field that has focus.
    if (!c.ctrl && !c.alt && io.WantTextInput) return false;
    return ImGui::IsKeyPressed(static_cast<ImGuiKey>(c.key), repeat);
}

std::string Application::keyLabel(KeyAction a) const {
    return KeyBindings::format(m_keyBindings.chord(a), /*localized=*/true);
}

void Application::handleShortcuts() {
    // While a shortcut is being captured ImGui's own keyboard navigation must
    // not see the keys: Home / End / PageUp scroll the Settings dialog out from
    // under the user, arrows and Tab move the focus ring, and Space / Enter
    // would "click" the armed button. Switched off exactly for the capture and
    // switched back the frame it ends (or is abandoned - see below).
    {
        ImGuiIO& nio = ImGui::GetIO();
        const bool capturing = m_keyCapture != KeyAction::COUNT;
        if (capturing && !m_keyCaptureNavOff) {
            nio.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
            m_keyCaptureNavOff = true;
        } else if (!capturing && m_keyCaptureNavOff) {
            nio.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            m_keyCaptureNavOff = false;
        }
    }

    // A threaded thread-cut compute is in flight (its modal popup is up). Suppress
    // shortcuts until it resolves: undo/redo/delete would mutate the document - and
    // the worker's target body - out from under the in-flight op, whose result is
    // pushed on the main thread when the future lands.
    if (m_threadComputing) {
#if defined(__ANDROID__)
        (void)materializr::androidPollBackGesture();
#endif
        return;
    }

    // A capture only lives while the list is on screen: switching to another
    // Settings tab or closing the dialog would otherwise leave every shortcut
    // dead until the user came back to cancel it.
    if (m_keyCapture != KeyAction::COUNT &&
        m_keyCaptureSeenFrame != ImGui::GetFrameCount())
        m_keyCapture = KeyAction::COUNT;
    // A shortcut is being re-bound (Settings > Navigation > Keyboard
    // shortcuts): the key just pressed is the new binding, not a command. The
    // capture ends in the frame it is satisfied - which is this frame, since
    // the Settings dialog renders before this runs - so the end frame is
    // blocked too, or Esc (cancel) would also leave the sketch.
    if (m_keyCapture != KeyAction::COUNT ||
        m_keyCaptureEndFrame == ImGui::GetFrameCount())
        return;

    ImGuiIO& io = ImGui::GetIO();

    // Every rebindable shortcut goes through keyPressed(), which reads the
    // user's current binding (Settings > Navigation) - the key named in each
    // comment below is only the default.
    // Undo/Redo - Ctrl is polled from the hardware as well as ImGui so the
    // chord works even when ImGui has text input focus.
    if (keyPressed(KeyAction::Undo, false)) {
        // Also blocked while a confirmed operation is still QUEUED. A
        // deferred commit runs between frames, and cleanup() has already
        // cleared active() by then, so without this an undo in the same frame
        // as Confirm pops the PREVIOUS history step and the queued operation
        // then executes against that altered document. The window is one
        // frame, and Confirm-then-Ctrl+Z is exactly the sequence a user
        // hammering undo produces.
        if (!m_edgeCtl.active() && !m_extrudeCtl.active() && !m_ppCtl.active() &&
            m_deferredHeavy.empty()) {
            auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
            // Mid-placement Ctrl+Z cancels the IN-PROGRESS shape first (the
            // editor convention - and Steve's muscle memory); the next
            // Ctrl+Z then undoes committed elements as usual.
            if (m_inSketchMode && m_sketchTool && m_sketchTool->isPlacing()) {
                m_sketchTool->onCancel();
            } else if (m_history->canUndo() && !m_inSketchMode && deferHeavyUndoRedo(false)) {
                // queued: runs between frames behind the progress card
            } else if (m_history->canUndo() &&
                       // In sketch mode, NEVER undo past the sketch's own edits
                       // into the host body - rolling the body back while the
                       // sketch is live (and rendering against it) crashed.
                       (!m_inSketchMode ||
                        m_history->currentStep() > m_sketchUndoFloorStep)) {
                m_history->undo(*m_document);
                const int idx = m_history->lastUndoneStep();
                const Operation* undone = m_history->getStep(idx);
                if (idx >= 0 && m_inSketchMode && m_activeSketch)
                    m_activeSketch->pruneOrphanPoints();
                if (!m_inSketchMode) {
                    m_selection->clear();
                    m_hoveredBodyId = -1;
                }
                const int activeSketchId = (m_inSketchMode && m_activeSketch) ? m_activeSketchId : -1;
                materializr::dispatchUndoRedoCascade(idx, undone, *m_document, activeSketchId,
                    [&](int sid) { requestSketchCascade(sid); });
                // The undo can remove/renumber the very entities the
                // Dimension tool has picked or is mid-pick on - stale ids
                // referencing geometry that may no longer exist. Drop them
                // rather than let the next click resolve against ghosts.
                if (m_inSketchMode && m_sketchTool &&
                    m_sketchTool->getMode() == SketchToolMode::Dimension) {
                    m_sketchTool->clearDimState();
                }
            }
        }
    }
#if defined(__ANDROID__)
    // Android "Back" (right-edge swipe / back key) = touch Undo, one step per gesture.
    for (int n = materializr::androidPollBackGesture(); n > 0; --n) {
        if (m_edgeCtl.active() || m_extrudeCtl.active() || m_ppCtl.active() ||
            !m_deferredHeavy.empty())
            break;
        if (m_inSketchMode && m_sketchTool &&
            m_sketchTool->getMode() == SketchToolMode::Spline &&
            !m_sketchTool->splinePointsInProgress().empty()) {
            recordSketchMutation([&] { m_sketchTool->removeLastSplinePoint(); });
        } else if (touchCanUndo()) {
            touchUndo();
        }
    }
#endif
    if (keyPressed(KeyAction::Redo, false)) {
        // Also blocked while a confirmed operation is still QUEUED. A
        // deferred commit runs between frames, and cleanup() has already
        // cleared active() by then, so without this an undo in the same frame
        // as Confirm pops the PREVIOUS history step and the queued operation
        // then executes against that altered document. The window is one
        // frame, and Confirm-then-Ctrl+Z is exactly the sequence a user
        // hammering undo produces.
        if (!m_edgeCtl.active() && !m_extrudeCtl.active() && !m_ppCtl.active() &&
            m_deferredHeavy.empty()) {
            if (m_history->canRedo() && !m_inSketchMode && deferHeavyUndoRedo(true)) {
                // queued: runs between frames behind the progress card
            } else if (m_history->canRedo()) {
                auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
                m_history->redo(*m_document);
                const int idx = m_history->lastRedoneStep();
                const Operation* redone = m_history->getStep(idx);
                if (!m_inSketchMode) {
                    m_selection->clear();
                    m_hoveredBodyId = -1;
                }
                const int activeSketchId = (m_inSketchMode && m_activeSketch) ? m_activeSketchId : -1;
                materializr::dispatchUndoRedoCascade(idx, redone, *m_document, activeSketchId,
                    [&](int sid) { requestSketchCascade(sid); });
                // Same stale-pick hazard as the undo path above.
                if (m_inSketchMode && m_sketchTool &&
                    m_sketchTool->getMode() == SketchToolMode::Dimension) {
                    m_sketchTool->clearDimState();
                }
            }
        }
    }
    // Ctrl+A: context-aware select-all. Skipped when ImGui has text-input focus
    // so the standard "select all text" behaviour in input fields still works.
    if (keyPressed(KeyAction::SelectAll, false) && !io.WantTextInput) {
        if (m_inSketchMode && m_activeSketch && m_sketchTool) {
            // In a sketch: hand off to the sketch tool's selectAll (also wired
            // to the double-click shortcut).
            m_sketchTool->setMode(SketchToolMode::Select);
            m_sketchTool->selectAll();
        } else if (m_selection && m_selection->hasSelection() &&
                   (m_selection->primaryType() == SelectionType::Edge ||
                    m_selection->primaryType() == SelectionType::Face)) {
            // Extend an edge/face selection to every edge/face on the same
            // body (or bodies) that already contributes to the selection.
            SelectionType targetType = m_selection->primaryType();
            std::set<int> bodyIds;
            for (const auto& entry : m_selection->getSelection()) {
                if (entry.type == targetType && entry.bodyId >= 0) {
                    bodyIds.insert(entry.bodyId);
                }
            }
            for (int bodyId : bodyIds) {
                try {
                    const TopoDS_Shape& shape = m_document->getBody(bodyId);
                    TopAbs_ShapeEnum kind = (targetType == SelectionType::Edge)
                                                ? TopAbs_EDGE : TopAbs_FACE;
                    int idx = 0;
                    for (TopExp_Explorer it(shape, kind); it.More(); it.Next(), ++idx) {
                        SelectionEntry e;
                        e.type = targetType;
                        e.bodyId = bodyId;
                        // subShapeIndex isn't strictly needed for findEntry -
                        // it falls back to IsSame(shape) - but populating it
                        // for faces matches what the picker does.
                        if (targetType == SelectionType::Face) e.subShapeIndex = idx;
                        e.shape = it.Current();
                        m_selection->addToSelection(e);
                    }
                } catch (...) {}
            }
        } else if (m_document) {
            // No useful sub-shape context: select every visible body.
            m_selection->clear();
            for (int bodyId : m_document->getAllBodyIds()) {
                if (!m_document->isBodyVisible(bodyId)) continue;
                SelectionEntry e;
                e.type = SelectionType::Body;
                e.bodyId = bodyId;
                try { e.shape = m_document->getBody(bodyId); } catch (...) {}
                m_selection->addToSelection(e);
            }
        }
    }
    // Import, Duplicate and Delete below stay off while a live operation is open,
    // as their menu entries do.
    const bool historyLocked = anyInteractivePreviewActive();
    if (!historyLocked && keyPressed(KeyAction::ImportStep)) {
        importStepFile();
    }
    if (keyPressed(KeyAction::ExportStep)) {
        exportStepFile();
    }
    // Ctrl+S = SAVE, matching what the File menu has always advertised next to
    // "Save Project". It used to call saveProject() - the Save-As picker - so
    // the shortcut popped a file dialog for a project that already had a file,
    // while the menu item it was printed beside saved in place (Steve,
    // 2026-07-28). saveProjectQuick falls back to the picker on its own when
    // the project has never been saved.
    if (keyPressed(KeyAction::Save)) {
        saveProjectQuick();
    }
    if (keyPressed(KeyAction::Open)) {
        loadProject();
    }
    // Ctrl+Tab cycles the open tabs (Shift reverses). No-op with one tab, and
    // inert while the landing page owns the screen - switching the session
    // behind a full-screen page changes nothing visible but leaves the next
    // click acting on a tab the user can't see (Steve, 2026-07-28).
    {
        const bool nextTab = keyPressed(KeyAction::NextTab);
        const bool prevTab = keyPressed(KeyAction::PrevTab);
        if ((nextTab || prevTab) && m_sessions.size() > 1 && !landingPageUp()) {
            const size_t n = m_sessions.size();
            switchToSession(prevTab ? (m_activeSession + n - 1) % n
                                    : (m_activeSession + 1) % n);
        }
    }
    // Ctrl+T / Ctrl+W: new tab / close this tab, as in a browser (#192). Inert while
    // the Home Screen covers the window, like Ctrl+Tab.
    if (!landingPageUp()) {
        if (keyPressed(KeyAction::NewTab)) openNewTab();
        if (keyPressed(KeyAction::CloseTab)) requestCloseTab(m_activeSession);
    }
    // Plain D - Dimension tool in sketch mode (Onshape-style). Ctrl+D stays
    // Duplicate (handled below); text-input focus swallows the key.
    if (m_inSketchMode && m_sketchTool && keyPressed(KeyAction::DimensionTool, false)) {
        m_sketchTool->setMode(SketchToolMode::Dimension);
    }
    // Plain X - Construction: flips the selected elements to / from construction,
    // or toggles "draw as construction" for the next shapes (the toolbar button).
    if (m_inSketchMode && m_sketchTool && keyPressed(KeyAction::ConstructionTool, false)) {
        handleToolAction(static_cast<int>(ToolAction::SketchConstruction));
    }
    // Ctrl+D - Duplicate in place. Branches on selection type:
    //   Body   → CopyOp (full history support, undoable via Ctrl+Z)
    //   Axis   → Document::addAxis with the source's origin/direction
    //   Plane  → Document::addPlane with the source's gp_Pln
    //   Sketch → deep-clone (points + lines + circles + arcs); constraints
    //            skipped for now (id remapping is non-trivial)
    //   Face   → no-op; duplicating a face has no clean semantic.
    // After the duplicate lands the SELECTION is replaced with the new
    // entity so the user immediately operates on the fresh copy. Skipped
    // when a text field has focus so it doesn't fire while typing.
    if (!historyLocked && keyPressed(KeyAction::Duplicate) &&
        !ImGui::IsAnyItemActive() && m_selection) {
        const auto& sel = m_selection->getSelection();
        if (!sel.empty()) {
            const auto& first = sel[0];
            if (first.type == SelectionType::Body && first.bodyId >= 0) {
                auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
                int srcFolder = m_document->getBodyFolder(first.bodyId);
                auto op = std::make_unique<CopyOp>();
                op->setSourceBodyId(first.bodyId);
                op->setOffset(0.0, 0.0, 0.0);
                CopyOp* opPtr = op.get();
                if (m_history->pushOperation(std::move(op), *m_document)) {
                    int newId = opPtr->getCreatedBodyId();
                    if (newId >= 0) {
                        if (srcFolder >= 0)
                            m_document->setBodyFolder(newId, srcFolder);
                        SelectionEntry e;
                        e.type = SelectionType::Body;
                        e.bodyId = newId;
                        try { e.shape = m_document->getBody(newId); } catch (...) {}
                        m_selection->select(e);
                    }
                }
            } else if (first.type == SelectionType::Axis && first.axisId >= 0) {
                if (const auto* a = m_document->getAxis(first.axisId)) {
                    int newId = m_document->addAxis(a->origin, a->direction,
                                                     a->name + " copy");
                    if (newId >= 0) {
                        SelectionEntry e;
                        e.type = SelectionType::Axis;
                        e.axisId = newId;
                        m_selection->select(e);
                    }
                    markDirty();
                }
            } else if (first.type == SelectionType::Plane && first.planeId >= 0) {
                if (const auto* p = m_document->getPlane(first.planeId)) {
                    int newId = m_document->addPlane(p->plane,
                                                      p->name + " copy");
                    if (newId >= 0) {
                        SelectionEntry e;
                        e.type = SelectionType::Plane;
                        e.planeId = newId;
                        m_selection->select(e);
                    }
                    markDirty();
                }
            } else if ((first.type == SelectionType::Sketch ||
                        first.type == SelectionType::SketchRegion) &&
                       first.sketchId >= 0) {
                auto src = m_document->getSketch(first.sketchId);
                if (src) {
                    auto dst = std::make_shared<materializr::Sketch>();
                    dst->setPlane(src->getPlane());
                    dst->setSourceBody(src->getSourceBody());
                    if (!src->getSourceFace().IsNull())
                        dst->setSourceFace(src->getSourceFace());
                    // Re-add points first, build an id remap so derived
                    // elements (lines / circles / arcs) can reference the
                    // new point ids. Constraints carry point/line ids
                    // too - skipped for now; deferred until id remapping
                    // for constraints lands.
                    std::map<int, int> pmap;
                    for (const auto& p : src->getPoints())
                        pmap[p.id] = dst->addPoint(p.pos);
                    for (const auto& l : src->getLines()) {
                        auto a = pmap.find(l.startPointId);
                        auto b = pmap.find(l.endPointId);
                        if (a != pmap.end() && b != pmap.end()) {
                            const int nl = dst->addLine(a->second, b->second);
                            if (l.isConstruction) dst->setElementConstruction(nl, true);
                        }
                    }
                    for (const auto& c : src->getCircles()) {
                        auto cp = pmap.find(c.centerPointId);
                        if (cp != pmap.end()) {
                            const int nc = dst->addCircle(cp->second, c.radius);
                            if (c.isConstruction) dst->setElementConstruction(nc, true);
                        }
                    }
                    for (const auto& arc : src->getArcs()) {
                        auto cp = pmap.find(arc.centerPointId);
                        auto sp = pmap.find(arc.startPointId);
                        auto ep = pmap.find(arc.endPointId);
                        if (cp != pmap.end() && sp != pmap.end() && ep != pmap.end()) {
                            const int na = dst->addArc(cp->second, sp->second, ep->second, arc.radius);
                            if (arc.isConstruction) dst->setElementConstruction(na, true);
                        }
                    }
                    int newId = m_document->addSketch(dst,
                                  m_document->getSketchName(first.sketchId) + " copy");
                    if (newId >= 0) {
                        SelectionEntry e;
                        e.type = SelectionType::Sketch;
                        e.sketchId = newId;
                        m_selection->select(e);
                    }
                    markDirty();
                }
            }
            // Face / Edge / etc.: no-op intentionally - duplicating a
            // face / edge has no clean standalone interpretation.
        }
    }
    // Backspace during spline placement removes the last control point -
    // the natural "oops, one back" while clicking out a curve.
    if (m_inSketchMode && m_sketchTool &&
        m_sketchTool->getMode() == SketchToolMode::Spline &&
        !m_sketchTool->splinePointsInProgress().empty() &&
        !ImGui::GetIO().WantTextInput &&
        ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
        recordSketchMutation([&] { m_sketchTool->removeLastSplinePoint(); });
    }
    // Backspace while the Text / SVG / Airfoil tool is active removes the
    // WHOLE last stamp - re-place a misjudged logo or section without leaving
    // the tool. (The panels all advertise Backspace, so every stamp mode has
    // to honour it.)
    if (m_inSketchMode && m_sketchTool &&
        (m_sketchTool->getMode() == SketchToolMode::Text ||
         m_sketchTool->getMode() == SketchToolMode::Svg ||
         m_sketchTool->getMode() == SketchToolMode::Airfoil) &&
        m_sketchTool->hasLastStamp() &&
        !ImGui::GetIO().WantTextInput &&
        ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
        recordSketchMutation([&] { m_sketchTool->undoLastStamp(); });
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        if (m_sketchGizmoHandle != SketchGizmoHandle::None) {
            // Revert each involved point to its drag-start position and exit
            // the gizmo drag (or popup adjust) without pushing a history op.
            revertSketchGizmo();
            m_sketchGizmoHandle = SketchGizmoHandle::None;
            m_sketchGizmoBefore.reset();
            m_sketchGizmoOriginals.clear();
            m_sketchGizmoRotateAdjusting = false;
        } else if (m_mirrorPickFace) {
            m_mirrorPickFace = false; // cancel "mirror across a face" mode
        } else if (m_gizmoDragging) {
            cancelGizmoDrag();
        } else if (anyIopActive()) {   // push/pull included - it's in m_iops now
            for (auto* c : m_iops)
                if (c->active()) { c->cancel(iopContext()); break; }
        } else if (false) {
        } else if (false) {   // edge ops ride the generic m_iops chain now
        } else if (m_extrudeCtl.active()) {
            cancelInteractiveExtrude();
        } else if (m_inSketchMode) {
            // Two-step Escape inside sketch mode:
            //   1st press while a shape placement is in progress → cancel
            //      just that placement (Line mid-stroke, Circle awaiting
            //      its radius click, Polygon awaiting its second click,
            //      Spline mid-stream, etc.). The sketch stays active so
            //      the user can resume drawing.
            //   2nd press (or 1st press when nothing is in progress) →
            //      back to the Select tool if another tool is active;
            //   next press (Select already active) → exit sketch mode
            //      entirely (same as Finish Sketch but without a click).
            // Dimension mode is picking entities, not "placing" a shape -
            // isPlacing() never goes true for it, so without this branch
            // Escape here always fell straight through to exitSketchMode()
            // and SketchTool::onCancel's Dimension branch (clear picks /
            // fall back to Select) was unreachable from the keyboard. Route
            // Dimension explicitly first; onCancel() implements both halves
            // itself (mid-pick -> clear picks, stay in Dimension; idle ->
            // Select mode), so a SECOND Escape lands here again with the
            // mode now Select, isPlacing() still false, and exits the sketch
            // as usual.
            //
            // The ##DimEdit value-entry popup (Application_Viewport.cpp)
            // ALSO wants Escape (to dismiss itself and keep the measured
            // value, staying in Dimension/idle-picking, per spec). It runs
            // during renderViewport(), which happens before this shortcut
            // handler each frame, and it clears m_dimEditingId as part of
            // closing - so by the time we get here a naive check can no
            // longer tell the popup was even open. m_dimPopupConsumedEsc is
            // set by that render pass on any Escape seen while the popup was
            // up; consume it here and do NOTHING else, so this press closes
            // ONLY the popup. The mode-level step above happens on the NEXT
            // Escape, once the popup is actually gone.
            if (m_dimPopupConsumedEsc) {
                m_dimPopupConsumedEsc = false;
            } else if (m_sketchTool && m_sketchTool->getMode() == SketchToolMode::Dimension) {
                m_sketchTool->onCancel();
            } else if (m_sketchTool && m_sketchTool->getMode() == SketchToolMode::Spline &&
                       m_sketchTool->splinePointsInProgress().size() >= 2) {
                // A line chain keeps the segments already laid down and drops only
                // the unfinished one; a spline's points are committed as it grows,
                // so the matching behaviour is to finish it as-is rather than wipe
                // the lot (discard with Backspace/Back/Cancel or Undo instead).
                recordSketchMutation([&] { m_sketchTool->onConfirm(); });
            } else if (m_sketchTool && m_sketchTool->isPlacing()) {
                m_sketchTool->onCancel();
            } else if (m_sketchTool && m_sketchTool->getMode() != SketchToolMode::Select) {
                // Idle drawing tool: the first Esc puts it down (back to
                // Select), the second finishes the sketch - the convention
                // from other CAD packages (#159).
                m_sketchTool->setMode(SketchToolMode::Select);
            } else {
                exitSketchMode();
            }
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) && m_edgeCtl.active()) {
        m_edgeCtl.confirmFromKey(iopContext());
    }
    // Extrude has no scaffold panel (which is where the other iops catch
    // Enter), so its Enter-to-confirm lives here - same as Move Face's.
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) && m_extrudeCtl.active()) {
        m_extrudeCtl.confirmFromKey(iopContext());
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) && m_ppCtl.active()) {
        m_ppCtl.confirmFromKey(iopContext());
    }
    // Move Face has no scaffold panel (which is where the other iops catch
    // Enter), so its Enter-to-confirm lives here.
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) && m_moveFaceCtl.active()) {
        commitMoveFace();
    }
    if (keyPressed(KeyAction::ResetCamera)) {
        m_viewport->getCamera().reset();
    }
    // F9 = collapse/restore BOTH docked side columns (max-viewport toggle).
    // Guarded against text fields so it doesn't fire mid-typing.
    if (keyPressed(KeyAction::TogglePanels)) {
        bool hide = !(m_leftPanelHidden && m_rightPanelHidden);
        m_leftPanelHidden = m_rightPanelHidden = hide;
        saveAppSettings();
    }
    // F = Frame: zoom-fit to the current selection, or to visible bodies if
    // nothing's selected. The whole point is the user can hide everything
    // they don't care about, hit F, and have the camera snap onto the
    // remaining part - no more pan-zoom-tilt dance to reach a small off-
    // origin object. Suppressed in sketch mode + while a text field has
    // focus so it doesn't fire while typing constraint values.
    if (!m_inSketchMode && !ImGui::IsAnyItemActive() &&
        keyPressed(KeyAction::FrameSelection)) {
        frameSelection();
    }
    // Delete: while in sketch mode, restrict to sketch-element deletion so the
    // host body (which stays selected to keep its face highlighted, per the
    // Ctrl+Z fix) doesn't get nuked under the user's nose. Outside sketch mode
    // Delete still removes selected bodies / sketches through history.
    if (!historyLocked && keyPressed(KeyAction::Delete)) {
        if (m_inSketchMode && m_activeSketch && m_sketchTool) {
            // Delete the sketch-element selection only - the host body (which
            // stays selected to keep its face highlighted) must not get nuked.
            deleteSelectedSketchElements();
        } else if (m_selection->hasSelection()) {
            auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
            const auto& sel = m_selection->getSelection();
            std::vector<int> bodiesToDelete;
            std::vector<int> sketchesToDelete;
            std::vector<int> planesToDelete;
            std::vector<int> axesToDelete;
            for (const auto& entry : sel) {
                // A selected sketch (or sketch region) deletes the whole
                // sketch; a body/face/edge selection deletes its body;
                // planes and axes delete directly (same as the Items
                // panel's right-click - the Delete key used to silently
                // ignore them).
                if (entry.type == SelectionType::Sketch || entry.type == SelectionType::SketchRegion) {
                    if (entry.sketchId >= 0) {
                        bool already = false;
                        for (int s : sketchesToDelete) { if (s == entry.sketchId) { already = true; break; } }
                        if (!already) sketchesToDelete.push_back(entry.sketchId);
                    }
                } else if (entry.type == SelectionType::Plane) {
                    if (entry.planeId >= 0) planesToDelete.push_back(entry.planeId);
                } else if (entry.type == SelectionType::Axis) {
                    if (entry.axisId >= 0) axesToDelete.push_back(entry.axisId);
                } else if (entry.bodyId >= 0) {
                    bool already = false;
                    for (int b : bodiesToDelete) { if (b == entry.bodyId) { already = true; break; } }
                    if (!already) bodiesToDelete.push_back(entry.bodyId);
                }
            }
            for (int pid : planesToDelete) { deleteConstructionEntity(m_history, *m_document, false, pid); markDirty(); }
            for (int aid : axesToDelete)   { deleteConstructionEntity(m_history, *m_document, true,  aid); markDirty(); }
            if (!planesToDelete.empty() || !axesToDelete.empty())
                m_selection->clear();
            for (int bodyId : bodiesToDelete) {
                auto op = std::make_unique<DeleteOp>();
                op->setBodyId(bodyId);
                m_history->pushOperation(std::move(op), *m_document);
            }
            for (int sketchId : sketchesToDelete) deleteSketch(sketchId);
            m_selection->clear();
            m_hoveredBodyId = -1;
        }
    }
    // Gizmo mode switching. keyPressed() ignores a plain key while an InputText
    // (rename field, dimension input, etc.) has focus - letting W/E/R fire there
    // both switches gizmo mode AND inserts the character, which is rude.
    if (!m_inSketchMode) {
        bool changed = false;
        // The toolbar's Move / Rotate buttons "arm" the gizmo for a selected sketch,
        // construction plane or axis (the viewport only draws, and only applies typed
        // values through, an armed gizmo). W / E / R must do the same, or they change the
        // mode of a gizmo that never shows for anything but a body (#238).
        auto armGizmoForSelection = [this](bool allowAxis) {
            for (const auto& e : m_selection->getSelection()) {
                if ((e.type == SelectionType::Sketch ||
                     e.type == SelectionType::SketchRegion) && e.sketchId >= 0) {
                    m_sketchGizmoArmed = true;
                    m_sketchGizmoArmedFor = e.sketchId;
                    return;
                }
                if (e.type == SelectionType::Plane && e.planeId >= 0) {
                    m_planeGizmoArmed = true;
                    m_planeGizmoArmedFor = e.planeId;
                    return;
                }
                if (allowAxis && e.type == SelectionType::Axis && e.axisId >= 0) {
                    m_axisGizmoArmed = true;
                    m_axisGizmoArmedFor = e.axisId;
                    return;
                }
            }
        };
        if (keyPressed(KeyAction::GizmoTranslate)) {
            m_gizmo->setMode(GizmoMode::Translate); changed = true;
            armGizmoForSelection(/*allowAxis=*/true);
        }
        if (keyPressed(KeyAction::GizmoRotate)) {
            m_gizmo->setMode(GizmoMode::Rotate); changed = true;
            armGizmoForSelection(/*allowAxis=*/false);   // an infinite axis has no rotate handle
        }
        if (keyPressed(KeyAction::GizmoScale)) {
            m_gizmo->setMode(GizmoMode::Scale); changed = true;
        }
        // Explicit ask for a gizmo: drop any navigation-only suppression.
        if (changed) m_selection->setNavigationOnly(false);
    }
}

} // namespace materializr
