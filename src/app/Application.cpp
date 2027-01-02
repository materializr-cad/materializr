#include "ui/UiTheme.h"
#include "ui/ToolDialog.h"
#include "ui/WindowOrder.h"
#include "gl_common.h"
#include "platform_sdl.h"

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <GeomAbs_SurfaceType.hxx>
#include <BRepAdaptor_Surface.hxx>

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#include <pmmintrin.h>
#define MZR_HAS_SSE 1
#endif

namespace {
// OCCT's boolean/intersection math assumes the default FPU mode (round-to-
// nearest, denormals kept). GL drivers flip the SSE flush-to-zero / denormals-
// are-zero flags during rendering, after which an OCCT boolean that ran clean
// can silently degenerate. Call this after any GL work that precedes OCCT (the
// deferred-op progress frames) to put the FPU back the way OCCT expects.
inline void resetFpuForOcct() {
#ifdef MZR_HAS_SSE
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_OFF);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_OFF);
#endif
}
} // namespace

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include "app/Application.h"
#include "../core/SketchSignature.h"
#include "app/DeferredTasks.h"
#include "app/DrawThrottle.h"
#include "i18n.h"
#include "app/Window.h"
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
#include "viewport/BoxSelect.h"
#include "viewport/SectionView.h"
#include "viewport/EdgeRenderer.h"
#include "viewport/BackgroundRenderer.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/ProcessMemory.h"
#include "core/SketchCascadeTarget.h"
#include "core/ModelDiagnostics.h"
#include "core/SelectionManager.h"
#include "ui/Toolbar.h"
#include "ui/TouchIcons.h"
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
#include <fstream>
#include "ios_storekit.h"
#include "ui/ShortcutsPanel.h"
#include "ui/HelpPanel.h"
#include "ui/MeasureTool.h"
#include "ui/UpdateChecker.h"
#include "modeling/Sketch.h"
#include "modeling/PlaneReferences.h"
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
#include "core/Material.h"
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
#include "android_platform.h" // androidScreenEdges (0 off-Android)
#include "core/EventBus.h"
#include "core/Events.h"
#include "core/Verbose.h"
#include "core/UiKeepAlive.h"
#include "core/ThrowTrace.h"
#include "core/NumParse.h"
#include "plugin/PluginContext.h"
#include "plugin/PluginRegistry.h"

namespace materializr { namespace force_link { void linkAll(); } }

#include <imgui.h>
#include <imgui_internal.h> // dock-node tab-bar policy (per-node LocalFlags)
#include <imgui_impl_opengl3.h>

#include "app/Window.h"
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <gp_Ax3.hxx>
#include <BRep_Tool.hxx>
#include <BRepTools.hxx>
#include <Geom_Plane.hxx>
#include <GeomLib_IsPlanarSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <GeomAbs_CurveType.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>
#include <cstring>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <Poly_Triangulation.hxx>
#include <Poly_Triangle.hxx>
#include <TopLoc_Location.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include "core/MeshParams.h"
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopTools_MapOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Mat.hxx>
#include <gp_XYZ.hxx>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <BRep_Builder.hxx>
#include <stdexcept>
#include <cstdio>
#ifdef _WIN32
#include <windows.h> // GetModuleFileNameA for exe dir (font path lookup)
#elif defined(__APPLE__)
#include <mach-o/dyld.h> // _NSGetExecutablePath for exe dir (no /proc on macOS)
#elif defined(__FreeBSD__)
#include <sys/types.h>
#include <sys/sysctl.h> // sysctl(KERN_PROC_PATHNAME) for exe dir (no /proc by default on FreeBSD)
#else
#include <unistd.h>  // readlink for resolving /proc/self/exe → exe dir (font path lookup)
#endif

namespace materializr {

Application::Application(bool safeMode, float uiScaleOverride)
    : m_safeMode(safeMode), m_cliUiScale(uiScaleOverride > 0.0f ? uiScaleOverride : 0.0f) {
#ifdef MZR_PARALLEL_MESH_TESTING
    // The load integration test supplies GL sinks and never opens a window.
    m_sessions.push_back(std::make_unique<ProjectSession>());
    m_document = m_sessions[0]->document.get();
    m_history = m_sessions[0]->history.get();
    m_selection = m_sessions[0]->selection.get();
    m_shapeRenderer = std::make_unique<ShapeRenderer>();
    m_edgeRenderer = std::make_unique<EdgeRenderer>();
    m_viewport = std::make_unique<Viewport>();
    return;
#endif
    // The CLI scale has to reach the constructor: the INITIAL window size is
    // scaled by it, and setUiScaleOverride() below runs too late for that.
    m_window = std::make_unique<Window>(1600, 900, "Materializr", m_cliUiScale);
    m_viewport = std::make_unique<Viewport>();
    m_grid = std::make_unique<Grid>();
    m_shapeRenderer = std::make_unique<ShapeRenderer>();
    m_sketchRenderer = std::make_unique<SketchRenderer>();
    m_edgeRenderer = std::make_unique<EdgeRenderer>();
    // PlaneRenderer ownership moved to ConstructionPlanePlugin (registered
    // as a plugin render pass). Application no longer touches it directly.
    m_backgroundRenderer = std::make_unique<BackgroundRenderer>();
    // First project session ("tab"). The session owns document/history/
    // selection; m_document & co are mirrors into it (see Application.h).
    m_sessions.push_back(std::make_unique<ProjectSession>());
    m_activeSession = 0;
    m_document = m_sessions[0]->document.get();
    m_history = m_sessions[0]->history.get();
    m_selection = m_sessions[0]->selection.get();
    m_eventBus = std::make_unique<EventBus>();

    // Cascade: when a SketchEditOp commits via a user-driven path that
    // identifies the sketch (Properties → Constraints panel today), re-run
    // every enabled ExtrudeOp downstream of that sketch so its body follows.
    m_eventBus->subscribe<SketchEditedEvent>(
        [this](const SketchEditedEvent& e) {
            requestSketchCascade(e.sketchId);
        });

    // A refused edit put the model back, threads included. The re-cuts it started
    // would now cut a body that already has its thread, or switch the step off.
    m_eventBus->subscribe<materializr::EditRolledBackEvent>(
        [this](const materializr::EditRolledBackEvent& e) {
            dropThreadRecuts(e.revision);
        });

    // Transient status/error messages from non-UI code (plugins, ops).
    m_eventBus->subscribe<materializr::ToastEvent>(
        [this](const materializr::ToastEvent& e) { showToast(e.text, e.seconds); });

    // Document body lifecycle → renderer slot lifecycle. Without this, a
    // PushPullOp::undo (firing on every preview frame during a drag) deletes
    // the body from Document but the renderer keeps drawing its stale mesh
    // - the "banding" effect of N overlapping preview prisms accumulating
    // during a drag. We drop the slot immediately rather than waiting for
    // someone to put the id in m_dirtyBodyIds (nothing does, today).
    m_eventBus->subscribe<materializr::BodyRemovedEvent>(
        [this](const materializr::BodyRemovedEvent& e) {
            if (e.bodyId < 0) return;
            if (m_shapeRenderer) m_shapeRenderer->removeBody(e.bodyId);
            if (m_edgeRenderer)  m_edgeRenderer->removeBody(e.bodyId);
            // KEEP the id dirty rather than clearing it. "The body is gone,
            // no point revisiting" is wrong when it comes back: a history
            // replay removes a body and re-adds it with the IDENTICAL shape
            // (ReplayOp::applyDelta), and there is no added-body event to
            // re-adopt it - BodyRemovedEvent is the only body lifecycle event
            // there is. A BodyChangeScope around that action sees the same
            // shape before and after and marks nothing, so the slot dropped
            // above would never come back and the body would be invisible
            // until the next full rebuild. The partial rebuild handles both
            // outcomes: it removes an id whose body is really gone, and
            // re-meshes one that returned.
            markBodyDirty(e.bodyId);
        });

    // Construction-plane lifecycle is handled by ConstructionPlanePlugin -
    // it owns the PlaneRenderer, subscribes to PlaneAdded/Removed/Changed
    // events, and registers a render pass. Application is hands-off.

    // NOTE: we explicitly do NOT cascade off generic HistoryStepEvents. That
    // event also fires for in-flight push/pull preview undos (every drag
    // frame), and those undo-landings on a SketchEditOp would otherwise
    // re-cascade every frame - piling up duplicate bodies. The cascade is
    // driven solely by the explicit SketchEditedEvent above, published by
    // PropertiesPanel (live constraint editor) and HistoryPanel's Apply
    // Changes button. Other history mutators stay out of it.
    m_pluginContext = std::make_unique<PluginContext>();

    m_toolbar = std::make_unique<Toolbar>();
    m_historyPanel = std::make_unique<HistoryPanel>();
    m_itemsPanel = std::make_unique<ItemsPanel>();

    m_sketchTool = std::make_unique<SketchTool>();
    m_viewCube = std::make_unique<ViewCube>();
    m_picker = std::make_unique<Picker>();
    m_meshWorker = std::make_unique<MeshWorker>();
    m_regionWorker = std::make_unique<SketchRegionWorker>();
    m_gizmo = std::make_unique<Gizmo>();
    m_selectionHighlight = std::make_unique<SelectionHighlight>();
    m_boxSelect = std::make_unique<BoxSelect>();
    m_sectionView = std::make_unique<SectionView>();
    m_statusBar = std::make_unique<StatusBar>();
    m_themeManager = std::make_unique<ThemeManager>();
    m_propertiesPanel = std::make_unique<PropertiesPanel>();
    m_aboutDialog = std::make_unique<AboutDialog>();
    m_bugReportDialog = std::make_unique<BugReportDialog>();
    {
        BugReportDialog::Hooks h;
        h.layoutName = [this]() -> std::string {
            return m_uiLayout == UiLayout::Modern  ? "Modern"
                 : m_uiLayout == UiLayout::ImTouch ? "ImTouch" : "Classic";
        };
        // Same capture a Save does (live sketch flushed, previews cancelled),
        // written to the report folder instead of the project path - the
        // current project's path, dirty flag and recovery state are untouched.
        h.saveProjectCopy = [this](const std::string& path) {
            if (!m_document) return false;
            flushActiveSketchToDocument();
            ProjectHistory hist = captureProjectHistory();
            return ProjectIO::save(path, *m_document, &hist, nullptr).success;
        };
        h.modelDiagnostics = [this]() -> std::string {
            if (!m_document) return {};
            return modelDiagnostics(*m_document, m_history, m_projectSavedBy, m_resyncedAtLoad);
        };
        h.projectName = [this]() -> std::string { return projectDisplayName(); };
        h.toast = [this](const std::string& t) { showToast(t); };
        m_bugReportDialog->setHooks(std::move(h));
    }
    m_welcomeScreen = std::make_unique<WelcomeScreen>();
    m_landingPage = std::make_unique<LandingPage>();
#if defined(MZ_IOS)
    // StoreKit observer must attach at launch (Apple requirement) so a
    // Supporter purchase interrupted in a previous run is redelivered; the
    // main loop consumes the entitlement next to the Welcome screen render.
    iosStoreInit();
#endif
    m_shortcutsPanel = std::make_unique<ShortcutsPanel>();
    m_shortcutsPanel->setBindings(&m_keyBindings);
    m_helpPanel = std::make_unique<HelpPanel>();
    m_measureTool = std::make_unique<MeasureTool>();

    // Wire up references. Everything that consumes the ACTIVE SESSION's
    // document/history/selection is wired in wireDocumentConsumers() (called
    // below, and again on every tab switch); only session-independent wiring
    // stays inline here.
    m_toolbar->setPluginContext(m_pluginContext.get());
    // Touch mode gates the UI scale and the whole input/UX model, and it must be
    // known before fonts and widget sizes are baked below. Resolve it from the
    // saved settings up front (loadAppSettings() re-reads everything once the
    // ImGui context exists); falls back to the platform default if there's no
    // settings file yet.
    {
        AppSettings early = SettingsIO::load(SettingsIO::defaultPath());
        materializr::setTouchMode(early.touchMode);
        // The language decides which Chinese face initImGui() merges first.
        // loadAppSettings() sets it again (and for real) later.
        m_language = early.language;
        // Desktop UI scale must be known before the font atlas is baked in
        // initImGui() below - it's applied at the window level so uiScale()
        // (which fonts + style read) returns it.
        //
        // Linux HiDPI is DETECTED now, not asked (Window::uiScale);
        // the old Low/High setting and its first-run picker are gone. Only
        // --ui-scale / --hidpi still overrides, as the escape hatch for a
        // display whose DPI is reported wrongly.
        if (m_window) {
            if (m_cliUiScale > 0.0f) m_window->setUiScaleOverride(m_cliUiScale);
            m_uiScaleUser = m_uiScaleApplied = early.uiScaleUser;
            m_window->setUiScaleUser(early.uiScaleUser);
            // Cursor size rides the same answer, and must be set before
            // initImGui() creates ImGui's system cursors.
            m_window->applyCursorScale();
        }
    }
    // Scale the Tools-panel button heights to match the HiDPI font (touch mode),
    // otherwise 30px buttons under a 2x font overlap. 1.0 in desktop mode.
    if (m_window) {
        m_toolbar->setUiScale(m_window->uiScale());
        // Global scale for fixed-size dialogs/popups (uiSz/uiW), so their
        // hard-coded pixel widths grow with the font instead of clipping.
        materializr::setUiScale(m_window->uiScale());
    }
    // The recut hook reads m_document dynamically ([this] capture), so it is
    // tab-safe installed once; the per-History callbacks live in
    // wireDocumentConsumers().
    installThreadRecutHook();
    m_itemsPanel->setDirtyCallback([this]() { markDirty(); });
    m_itemsPanel->setExportStlCallback([this](int bodyId) { exportBodyAsStl(bodyId); });
    // The Export submenu's format list comes straight from the registry, so a
    // new export plugin appears there without touching ItemsPanel.
    m_itemsPanel->setExportFormatsProvider([]() {
        std::vector<std::string> names;
        for (const auto& f : PluginRegistry::instance().ioFormats())
            if (f.canExport && f.exportDocFn) names.push_back(f.name);
        return names;
    });
    m_itemsPanel->setExportBodiesCallback(
        [this](const std::vector<int>& ids, const std::string& fmt) {
            exportBodiesAs(ids, fmt);
        });
    m_itemsPanel->setExportToProjectCallback(
        [this](const std::vector<int>& ids) { exportBodiesToNewProject(ids); });
    // "Send to Open Project" submenu: the other open tabs, asked fresh each
    // time the menu opens (not captured once) since tabs come and go.
    m_itemsPanel->setOpenTabsProvider([this]() {
        std::vector<std::pair<size_t, std::string>> tabs;
        for (size_t i = 0; i < m_sessions.size(); ++i) {
            if (i == m_activeSession) continue;
            tabs.push_back({i, sessionDisplayLabel(i)});
        }
        return tabs;
    });
    m_itemsPanel->setSendToTabCallback(
        [this](const std::vector<int>& ids, size_t idx) { sendBodiesToTab(ids, idx); });
    m_itemsPanel->setEditSketchCallback([this](int sketchId) { editSketch(sketchId); });
    m_itemsPanel->setExportSketchSvgCallback([this](int sketchId) { requestSketchExport(sketchId, false); });
    m_itemsPanel->setExportSketchDxfCallback([this](int sketchId) { requestSketchExport(sketchId, true); });
    m_itemsPanel->setDeleteSketchCallback([this](int sketchId) { deleteSketch(sketchId); });
    m_itemsPanel->setDuplicateSketchCallback([this](int sketchId) { duplicateSketch(sketchId); });
    m_itemsPanel->setExportSketchToProjectCallback(
        [this](const std::vector<int>& ids) { exportSketchesToNewProject(ids); });
    m_itemsPanel->setSendSketchToTabCallback(
        [this](const std::vector<int>& ids, size_t idx) { sendSketchesToTab(ids, idx); });
    m_itemsPanel->setCombineSketchesCallback(
        [this](const std::vector<int>& ids) { combineSketches(ids); });
    m_itemsPanel->setRotatePlaneCallback([this](int planeId) { beginRotatePlaneAboutAxis(planeId); });
    m_itemsPanel->setMovePlaneCallback([this](int) { handleToolAction(static_cast<int>(ToolAction::Move)); });
    m_itemsPanel->setMeshTraceCallback([this](int bodyId) { beginMeshTraceSetup(bodyId); });
    m_propertiesPanel->setRotatePlaneCallback([this](int planeId) { beginRotatePlaneAboutAxis(planeId); });
    m_propertiesPanel->setAttachRefImageCallback(
        [this](int planeId) { attachRefImageToPlane(planeId); });
    m_propertiesPanel->setDirtyCallback([this]() { markDirty(); });
    m_itemsPanel->setBodyDirtyCallback([this](int id) { markBodyDirty(id); });
    m_historyPanel->setBodyDirtyCallback([this](int id) { markBodyDirty(id); });
    m_propertiesPanel->setBodyDirtyCallback([this](int id) { markBodyDirty(id); });
    m_propertiesPanel->setLinkInfoCallback(
        [this](bool isBody, int id) { return linkHintFor(isBody, id); });
    m_propertiesPanel->setRelinkCallback(
        [this](bool isBody, int id) { relinkSketch(isBody, id); });
    // Element-size edits from the Properties panel while sketching: snapshot +
    // re-solve inside recordSketchMutation (so it's one undoable SketchEditOp),
    // then cascade to any body built from the sketch.
    m_propertiesPanel->setSketchMutateCallback(
        [this](const std::function<void()>& mut) {
            recordSketchMutation([&]() {
                mut();
                if (m_activeSketch) {
                    SketchSolver solver;
                    solver.solve(*m_activeSketch);
                }
            });
            // The bodies this sketch drives are re-derived (and marked) by the
            // cascade recordSketchMutation requests; no full rebuild.
            markDirty();
        });
    // If no system file-dialog helper exists, Open/Save/Export would otherwise
    // do nothing at all - surface that instead of failing silently.
    FileDialogs::setUnavailableNotifier([this]() {
        showToast(materializr::tr("No file-dialog program found - install 'zenity' "
                                  "(GNOME) or 'kdialog' (KDE) to Open / Save / Export."), 8.0);
    });

    initImGui();
    renderSplashFrame("Loading settings & last project");
    loadAppSettings(); // restore persisted preferences before the theme is applied
    renderSplashFrame("Preparing renderers");
    m_themeManager->apply();
    initRenderers();
    renderSplashFrame("Almost there");
    setupCommands();

    // Session-dependent wiring: panels, event-bus binds, plugin context.
    wireDocumentConsumers();
    materializr::force_link::linkAll();
    PluginRegistry::instance().initAll(*m_pluginContext);
}

void Application::wireDocumentConsumers() {
    // Everything that caches a Document/History/SelectionManager pointer.
    // Re-run in full on every adoptSession - a consumer missing from this
    // list keeps operating on the PREVIOUS tab's project, which is the
    // defining bug class of the tabs design. Guards allow the ctor to call
    // this before every panel exists.
    if (m_sectionView) m_sectionView->setDocument(m_document);
    if (m_measureTool) {
        m_measureTool->setDocument(m_document);
        m_measureTool->setSelectionManager(m_selection);
    }
    if (m_toolbar) {
        m_toolbar->setSelectionManager(m_selection);
        m_toolbar->setHistory(m_history);
    }
    if (m_historyPanel) {
        m_historyPanel->setHistory(m_history);
        m_historyPanel->setDocument(m_document);
        m_historyPanel->setEventBus(m_eventBus.get());
    }
    if (m_itemsPanel) {
        m_itemsPanel->setDocument(m_document);
        m_itemsPanel->setSelectionManager(m_selection);
        m_itemsPanel->setHistory(m_history);
    }
    if (m_statusBar) {
        m_statusBar->setDocument(m_document);
        m_statusBar->setSelectionManager(m_selection);
    }
    if (m_propertiesPanel) {
        m_propertiesPanel->setHistory(m_history);
        m_propertiesPanel->setDocument(m_document);
        m_propertiesPanel->setSelectionManager(m_selection);
        m_propertiesPanel->setEventBus(m_eventBus.get());
        m_propertiesPanel->setPluginContext(m_pluginContext.get());
    }
    // Core services of THIS session bind to the app-wide event bus, and the
    // per-History callbacks are re-applied (they are instance state, not
    // type state - a fresh session's History has none).
    m_document->setEventBus(m_eventBus.get());
    m_history->setEventBus(m_eventBus.get());
    m_selection->setEventBus(m_eventBus.get());
    m_history->setThreadsLastDeclineCallback([this]{ showThreadsLastToast(); });
    if (m_pluginContext && m_viewport) {
        m_pluginContext->_bind(m_document, m_history, m_selection,
                               m_eventBus.get(), &m_viewport->getCamera(),
                               &m_meshesDirty, &m_inSketchMode,
                               &m_aiSettings,
                               [this]{ markDirty(); },
                               [this](std::vector<uint8_t>& out) {
                                   return captureViewportPng(out);
                               });
    }
    // No viewport/camera dependency (unlike _bind above), so it doesn't need
    // to wait on m_viewport - keeping it separate avoids a silent no-op if
    // that invariant ever changes.
    if (m_pluginContext) {
        m_pluginContext->_bindHeavyImport(
            [this](std::string message, std::function<bool()> importFn) {
                queueHeavyImport(std::move(message), std::move(importFn));
            });
    }
    if (m_pluginContext) {
        m_pluginContext->_bindHeavyTask(
            [this](std::string label,
                   std::function<void(const PluginContext::HeavyProgress&)> task) {
                runHeavyPluginTask(std::move(label), std::move(task));
            });
    }
    // Tell everything that caches DOCUMENT-DERIVED state to rebuild. The
    // setters above only reach consumers Application knows by name; plugins
    // own their render caches in file-local statics this function cannot
    // see, and no Plane/Axis/Body event fires on a tab switch (nothing about
    // either document changed - the ACTIVE one did). Publishing here means a
    // future plugin gets the invalidation for free by subscribing.
    if (m_eventBus) m_eventBus->publish(ActiveDocumentChangedEvent{});
}

void Application::runPendingHeavyTasks() {
    // Deferred tasks normally run at the top of the next frame. When the
    // session that owns them is about to be swapped out or destroyed they
    // have to run HERE instead: dropping one discards an operation the user
    // confirmed, and letting one outlive its session would apply it to the
    // wrong project or to a destroyed one. Each is taken out of the queue
    // before it runs, so a throwing task costs only itself.
    // Deliberately NOT touching the heavy-task counters or the progress label:
    // the watchdog reads them only when m_heavyRanThisIter is set, which this
    // runner never sets, and zeroing them mid-iteration made it report a
    // main-loop task that HAD pumped as "0 UI pumps" - an invented stall.
    while (auto task = m_deferredHeavy.takeNext()) {
        // Per task, exactly as the main-loop runner does it. A frame of GL
        // leaves SSE flush-to-zero set and an OCCT boolean run that way can
        // silently degenerate; this runner is reached after a full frame of
        // GL, the progress reporter's own restore is suppressed on the
        // mid-frame path, and an earlier task that throws mid-paint skips
        // that restore entirely - so resetting once above the loop would
        // leave the second task exposed.
        resetFpuForOcct();
        // A stale cancel latch must not make this task give up before it
        // starts; the main-loop runner resets it per task for the same reason.
        m_progressCancelled = false;
        // Whether a frame was ALREADY open decides who owns one that is open
        // after a throw. Drained mid-frame (a commit queued by a panel, then a
        // tab click in the same frame) the open frame belongs to the layout
        // code still running above this call, and ending it here would tear
        // the frame out from under it. Drained between frames - a session
        // restore - the progress reporter opens a frame of its own, and a
        // throw would strand both it and the flag, silencing the progress
        // window for every heavy task afterwards.
        const bool frameWasOpen = m_imguiFrameOpen;
        auto unwindOwnFrame = [this, frameWasOpen]() {
            if (frameWasOpen || !m_imguiFrameOpen) return;   // not ours to end
            if (ImGuiContext* g = ImGui::GetCurrentContext()) {
                if (g->WithinFrameScope) {
                    try { ImGui::EndFrame(); } catch (...) {}
                }
            }
            m_imguiFrameOpen = false;
        };
        try {
            task();
        } catch (const std::exception& e) {
            std::fprintf(stderr, "[Session] a confirmed operation failed while "
                                 "draining before a tab switch: %s\n", e.what());
            unwindOwnFrame();
        } catch (...) {
            std::fprintf(stderr, "[Session] a confirmed operation failed while "
                                 "draining before a tab switch.\n");
            unwindOwnFrame();
        }
    }
}

Application::~Application() {
    // The testing constructor's early return (above) never calls initAll(),
    // but m_plugins itself is populated by static registration regardless -
    // shutdownAll() would still call every plugin's shutdown() with no
    // matching init(). Guarded the same way shutdownImGui() below already
    // is for the same reason.
#ifndef MZR_PARALLEL_MESH_TESTING
    PluginRegistry::instance().shutdownAll();
#endif
    m_backgroundRenderer.reset();
    m_edgeRenderer.reset();
    m_sketchRenderer.reset();
    m_shapeRenderer.reset();
    m_grid.reset();
    m_viewport.reset();
#ifndef MZR_PARALLEL_MESH_TESTING
    shutdownImGui();
#endif
}

static const char* s_defaultLayout = R"([Window][WindowOverViewport_11111111]
Pos=0,19
Size=1600,881
Collapsed=0

[Window][Debug##Default]
Pos=60,60
Size=400,400
Collapsed=0

[Window][Viewport]
Pos=177,19
Size=1122,881
Collapsed=0
DockId=0x00000001,0

[Window][Tools]
Pos=0,19
Size=175,881
Collapsed=0
DockId=0x00000003,0

[Window][Interactions]
Pos=1301,19
Size=299,175
Collapsed=0
DockId=0x00000007,0

[Window][Items]
Pos=1301,197
Size=299,339
Collapsed=0
DockId=0x00000008,0

[Window][History]
Pos=1301,538
Size=299,362
Collapsed=0
DockId=0x00000006,1

[Window][Properties]
Pos=1301,538
Size=299,362
Collapsed=0
DockId=0x00000006,0

[Docking][Data]
DockSpace       ID=0x08BD597D Window=0x1BBC0F80 Pos=0,19 Size=1600,881 Split=X
  DockNode      ID=0x00000003 Parent=0x08BD597D SizeRef=175,900 Selected=0x18A5FDB9
  DockNode      ID=0x00000004 Parent=0x08BD597D SizeRef=1423,900 Split=X
    DockNode    ID=0x00000001 Parent=0x00000004 SizeRef=1122,900 CentralNode=1 Selected=0xC450F867
    DockNode    ID=0x00000002 Parent=0x00000004 SizeRef=299,900 Split=Y Selected=0x933ECD57
      DockNode  ID=0x00000005 Parent=0x00000002 SizeRef=148,528 Split=Y Selected=0x933ECD57
        DockNode ID=0x00000007 Parent=0x00000005 SizeRef=148,175 HiddenTabBar=1
        DockNode ID=0x00000008 Parent=0x00000005 SizeRef=148,348 Selected=0x933ECD57
      DockNode  ID=0x00000006 Parent=0x00000002 SizeRef=148,370 Selected=0x8C72BEA8
)";

// Build the default dock layout, scaling the side-panel WIDTHS by the desktop
// UI scale so on HiDPI (issue #26) the Tools column and right panels stay wide
// enough for the enlarged text instead of truncating it. Only the horizontal
// splits grow (the central viewport shrinks to compensate); heights and the
// 1600×881 canvas are unchanged. At scale ≤ 1 this returns s_defaultLayout
// verbatim. Panel growth is capped at 2× so an extreme --ui-scale can't squash
// the viewport. Note: only applied when writing a FRESH layout (no imgui.ini) -
// an existing saved layout keeps its widths.
static std::string defaultLayoutScaled(float scale) {
    if (scale <= 1.01f) return s_defaultLayout;
    const float ps = scale > 2.0f ? 2.0f : scale;   // cap panel growth
    const int toolsW  = static_cast<int>(std::lround(175.0f * ps));
    const int rightW  = static_cast<int>(std::lround(299.0f * ps));
    const int central = 1600 - toolsW - rightW;      // viewport (≥652 at 2×)
    const int restW   = 1600 - toolsW;               // central + right column
    const int rightX  = 1600 - rightW;               // right column start x
    const int vpX     = toolsW + 2;                  // viewport start x
    char buf[2200];
    std::snprintf(buf, sizeof(buf),
"[Window][WindowOverViewport_11111111]\nPos=0,19\nSize=1600,881\nCollapsed=0\n\n"
"[Window][Debug##Default]\nPos=60,60\nSize=400,400\nCollapsed=0\n\n"
"[Window][Viewport]\nPos=%d,19\nSize=%d,881\nCollapsed=0\nDockId=0x00000001,0\n\n"
"[Window][Tools]\nPos=0,19\nSize=%d,881\nCollapsed=0\nDockId=0x00000003,0\n\n"
"[Window][Interactions]\nPos=%d,19\nSize=%d,175\nCollapsed=0\nDockId=0x00000007,0\n\n"
"[Window][Items]\nPos=%d,197\nSize=%d,339\nCollapsed=0\nDockId=0x00000008,0\n\n"
"[Window][History]\nPos=%d,538\nSize=%d,362\nCollapsed=0\nDockId=0x00000006,1\n\n"
"[Window][Properties]\nPos=%d,538\nSize=%d,362\nCollapsed=0\nDockId=0x00000006,0\n\n"
"[Docking][Data]\n"
"DockSpace       ID=0x08BD597D Window=0x1BBC0F80 Pos=0,19 Size=1600,881 Split=X\n"
"  DockNode      ID=0x00000003 Parent=0x08BD597D SizeRef=%d,900 Selected=0x18A5FDB9\n"
"  DockNode      ID=0x00000004 Parent=0x08BD597D SizeRef=%d,900 Split=X\n"
"    DockNode    ID=0x00000001 Parent=0x00000004 SizeRef=%d,900 CentralNode=1 Selected=0xC450F867\n"
"    DockNode    ID=0x00000002 Parent=0x00000004 SizeRef=%d,900 Split=Y Selected=0x933ECD57\n"
"      DockNode  ID=0x00000005 Parent=0x00000002 SizeRef=148,528 Split=Y Selected=0x933ECD57\n"
"        DockNode ID=0x00000007 Parent=0x00000005 SizeRef=148,175 HiddenTabBar=1\n"
"        DockNode ID=0x00000008 Parent=0x00000005 SizeRef=148,348 Selected=0x933ECD57\n"
"      DockNode  ID=0x00000006 Parent=0x00000002 SizeRef=148,370 Selected=0x8C72BEA8\n",
        vpX, central, toolsW, rightX, rightW, rightX, rightW, rightX, rightW,
        rightX, rightW, toolsW, restW, central, rightW);
    return std::string(buf);
}

void Application::resetLayout() {
    // Restore the default panel arrangement live (no restart) - the recovery
    // for a panel dragged off-screen or a docking mess, and it re-applies the
    // DPI-scaled widths so a scale change takes proper effect too. Loading a
    // full ini string into ImGui rebuilds every window's dock assignment; we
    // also flush it to disk so it survives a crash.
    std::string layout = defaultLayoutScaled(m_window ? m_window->uiScale() : 1.0f);
    ImGui::LoadIniSettingsFromMemory(layout.c_str(), layout.size());
    if (const char* p = ImGui::GetIO().IniFilename)
        ImGui::SaveIniSettingsToDisk(p);
}

// Where to read/write imgui.ini. On Linux and macOS it lives in the per-user
// config folder next to settings.cfg (XDG_CONFIG_HOME, else ~/.config/materializr)
// instead of wherever the program happened to be launched from (#191); a layout
// already sitting in the old place is copied across once. On Windows the exe usually launches from Program Files,
// which is read-only without admin - the write would silently fail and ImGui
// would fall back to its tiny "everything stacked at (0,0)" defaults. Anchor
// the file under %APPDATA% there so it's both writable and per-user.
static std::string s_imguiIniPath;
static const char* computeImguiIniPath() {
#ifdef _WIN32
    std::string base;
    if (const char* appdata = std::getenv("APPDATA"); appdata && *appdata) {
        base = std::string(appdata) + "\\materializr";
    } else if (const char* up = std::getenv("USERPROFILE"); up && *up) {
        base = std::string(up) + "\\materializr";
    } else {
        s_imguiIniPath = "imgui.ini";
        return s_imguiIniPath.c_str();
    }
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    s_imguiIniPath = base + "\\imgui.ini";
#elif defined(MZ_IOS)
    // cwd is the read-only .app bundle (iosInitRuntime chdirs there for the
    // asset lookups) - a relative path would silently never save the layout.
    // Anchor next to the settings ($HOME -> <container>/Library, see
    // ios_platform.mm).
    if (const char* home = std::getenv("HOME"); home && *home) {
        std::string base = std::string(home) + "/.config/materializr";
        std::error_code ec;
        std::filesystem::create_directories(base, ec);
        s_imguiIniPath = base + "/imgui.ini";
    } else {
        s_imguiIniPath = "imgui.ini";
    }
#elif (defined(__linux__) && !defined(__ANDROID__)) || (defined(__APPLE__) && !defined(MZ_IOS))
    {
        std::string dir = SettingsIO::defaultPath();   // <config>/materializr/settings.cfg
        const auto slash = dir.find_last_of('/');
        s_imguiIniPath = "imgui.ini";                  // last resort: the old behaviour
        if (slash != std::string::npos) {
            dir.resize(slash);
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            const std::string target = dir + "/imgui.ini";
            if (!ec) {
                // First run after the move: carry the old layout over, leaving
                // the original file where it was.
                if (!std::filesystem::exists(target, ec) &&
                    std::filesystem::exists("imgui.ini", ec)) {
                    std::filesystem::copy_file("imgui.ini", target, ec);
                }
                s_imguiIniPath = target;
            }
        }
    }
#else
    s_imguiIniPath = "imgui.ini";
#endif
    return s_imguiIniPath.c_str();
}

// Resolve a TTF shipped in assets/fonts against the layouts we run from:
//   1. <exe>/../share/materializr/fonts/  (AppImage)
//   2. <exe>/../Resources/assets/fonts/   (macOS .app bundle)
//   3. <exe>/../assets/fonts/             (dev: binary in build/)
//   4. <exe>/assets/fonts/                (Windows portable zip: assets next to exe)
//   5. <cwd>/assets/fonts/                (dev: launched from repo root)
// Returns "" when the font isn't found anywhere - callers degrade gracefully.
std::string Application::resolveBundledFont(const std::string& fname) const {
    char exePath[4096];
    std::string exeDir;
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(nullptr, exePath, sizeof(exePath) - 1);
    if (n > 0) {
        exePath[n] = '\0';
        std::string p(exePath);
        auto slash = p.find_last_of("\\/");
        if (slash != std::string::npos) exeDir = p.substr(0, slash);
    }
#elif defined(__APPLE__)
    // No /proc on macOS - ask dyld for the executable path. The buffer is sized
    // generously; _NSGetExecutablePath fills it and NUL-terminates on success.
    uint32_t n = sizeof(exePath);
    if (_NSGetExecutablePath(exePath, &n) == 0) {
        std::string p(exePath);
        auto slash = p.find_last_of('/');
        if (slash != std::string::npos) exeDir = p.substr(0, slash);
    }
#elif defined(__FreeBSD__)
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    size_t len = sizeof(exePath);
    if (sysctl(mib, 4, exePath, &len, nullptr, 0) == 0) {
        std::string p(exePath);
        auto slash = p.find_last_of('/');
        if (slash != std::string::npos) exeDir = p.substr(0, slash);
    }
#else
    ssize_t n = readlink("/proc/self/exe", exePath, sizeof(exePath) - 1);
    if (n > 0) {
        exePath[n] = '\0';
        std::string p(exePath);
        auto slash = p.find_last_of('/');
        if (slash != std::string::npos) exeDir = p.substr(0, slash);
    }
#endif
    const std::string candidates[] = {
        exeDir + "/../share/materializr/fonts/" + fname,
        exeDir + "/../Resources/assets/fonts/" + fname,
        exeDir + "/../assets/fonts/" + fname,
        exeDir + "/assets/fonts/" + fname,
        "assets/fonts/" + fname,
    };
    for (const auto& path : candidates) {
        if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
            std::fclose(f);
            return path;
        }
    }
    return std::string();
}

static int detectSystemLanguage();   // below, with applyAppSettings

void Application::initImGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    // Write the default layout when imgui.ini is missing, or migrate a layout
    // saved before the Interactions panel existed (detected by its window name)
    // so the panel actually appears docked above Items rather than not at all.
    const char* iniPath = computeImguiIniPath();
    {
        bool needDefault = true;
        if (std::FILE* f = std::fopen(iniPath, "r")) {
            std::string ini;
            char buf[4096];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) ini.append(buf, n);
            std::fclose(f);
            if (ini.find("[Window][Interactions]") != std::string::npos) needDefault = false;
        }
        if (needDefault) {
            if (std::FILE* f = std::fopen(iniPath, "w")) {
                // Scale the side-panel widths to the desktop UI scale so HiDPI
                // panels aren't too narrow for the enlarged text (issue #26).
                std::string layout = defaultLayoutScaled(
                    m_window ? m_window->uiScale() : 1.0f);
                std::fputs(layout.c_str(), f);
                std::fclose(f);
            }
        }
    }

    ImGuiIO& io = ImGui::GetIO();
    // Point ImGui at the chosen ini path BEFORE the first NewFrame so it loads
    // the default layout we just wrote. The string is owned by s_imguiIniPath
    // and stays alive for the program's lifetime.
    io.IniFilename = iniPath;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Ctrl+Tab belongs to the PROJECT TABS (see handleShortcuts). ImGui binds
    // the same chord to its window-cycling overlay by default, so both fired
    // on one press: the project switched AND the dock-window ring came up.
    // Claim the key by clearing ImGui's binding rather than leaving two
    // handlers racing - panel focus is a click away, project tabs are not.
    if (ImGuiContext* gc = ImGui::GetCurrentContext()) {
        gc->ConfigNavWindowingKeyNext = ImGuiKey_None;
        gc->ConfigNavWindowingKeyPrev = ImGuiKey_None;
    }
    // loadAppSettings() ran before the ImGui context existed, so its
    // applyAppSettings couldn't reach io yet - push the loaded double-click
    // window now that there's a context.
    io.MouseDoubleClickTime = m_doubleClickTime;

    ImGui::StyleColorsDark();

    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 4.0f;
    style.FrameRounding = 2.0f;
    style.GrabRounding = 2.0f;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.12f, 0.12f, 0.14f, 1.0f);
    style.Colors[ImGuiCol_TitleBg] = ImVec4(0.08f, 0.08f, 0.10f, 1.0f);
    style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.14f, 0.14f, 0.18f, 1.0f);

    // HiDPI / touch scaling. 1.0 on desktop (no change); on a tablet this scales
    // all padding/spacing/widget sizes so buttons are finger-sized. The font is
    // loaded at the matching size below so text stays crisp (not just upscaled).
    const float uiScale = m_window ? m_window->uiScale() : 1.0f;
    if (uiScale != 1.0f) style.ScaleAllSizes(uiScale);  // scales padding/spacing/scrollbar/grab
    if (materializr::touchMode()) {
        // Touch has no hover; a tooltip can only appear while a finger is held on
        // a widget. Drop the stationary gate (a fingertip is already stationary)
        // and shorten the delays so a brief press-and-hold reveals it.
        style.HoverStationaryDelay = 0.0f;
        style.HoverDelayShort = 0.15f;
        style.HoverDelayNormal = 0.30f;
        // Fatten resize hit targets for fingers. The dock splitter the panels
        // resize against is only a couple px wide (even ×uiScale), so grabbing
        // it on a touchscreen is a near-miss; widen it and add a general touch
        // hit-padding so window borders / grips are reachable too. (Kept modest
        // - TouchExtraPadding grows ALL reactive boxes, so overgrowing it makes
        // overlapping widgets fight for the touch.)
        style.DockingSeparatorSize = 12.0f;
        style.TouchExtraPadding = ImVec2(8.0f, 8.0f);
        // By default ImGui lets a window be dragged from any empty spot in its
        // body, not just the title bar. On a touchscreen that means a natural
        // drag-to-scroll over a panel's empty space sets g.MovingWindow and the
        // whole window slides around instead of scrolling (very visible in
        // Settings). Restrict moves to the title bar so body drags fall through
        // to the drag-to-scroll latch in Window.cpp.
        io.ConfigWindowsMoveFromTitleBarOnly = true;
        // ...and no resizing from window EDGES. With the touch hit padding above,
        // the top edge's grab zone swallows the title bar: dragging a floating
        // window (Measure, say) by its title resized it from the top instead, so
        // it ballooned to the height of the screen and could not be shrunk or
        // closed again (#171). Windows still resize from the bottom-right grip.
        io.ConfigWindowsResizeFromEdges = false;
    }

    // Swap ImGui's default ProggyClean for JetBrains Mono - slashed zero,
    // distinct 0/8/B/6, designed for engineering UIs. resolveBundledFont() tries
    // the AppImage, macOS .app Resources/, dev-build, and cwd layouts (see its
    // candidate list). Falls through to the bundled default if the TTF isn't
    // present, so a font miss never bricks the UI.
    {
        std::string path = resolveBundledFont("JetBrainsMono-Regular.ttf");
        ImFont* fnt = nullptr;
        if (!path.empty()) {
            // No explicit glyph range: ImGui 1.92 loads glyphs ON DEMAND and
            // marks ImFontConfig::GlyphRanges as legacy. That is why the em
            // dash and ellipsis already used in English render fine even though
            // they sit above the old 0x00FF default -- and why the translated
            // accents need nothing here either.
            fnt = io.Fonts->AddFontFromFileTTF(path.c_str(), 15.0f * uiScale);
            if (fnt) std::fprintf(stderr, "Loaded font: %s\n", path.c_str());
        }
        // If nothing loaded, ImGui will lazily fall back to its baked-in default.

        // Merge the Iconoir glyphs (PUA E000..) into the text font so any
        // string can inline an ICON_IC_* / MZ_ICON_* macro (im-touch shell
        // chrome; later the tool catalogue). Merging only works onto an
        // already-added font, so skip when JetBrains Mono itself is missing -
        // icons then render as '?' rather than bricking the atlas.
        std::string icons = resolveBundledFont(FONT_ICON_FILE_NAME_IC);
        if (fnt && !icons.empty()) {
            static const ImWchar kIconRange[] = { ICON_MIN_IC, ICON_MAX_IC, 0 };
            ImFontConfig cfg;
            cfg.MergeMode = true;
            cfg.GlyphOffset.y = 2.0f * uiScale; // optical baseline alignment
            if (io.Fonts->AddFontFromFileTTF(icons.c_str(), 15.0f * uiScale,
                                             &cfg, kIconRange))
                std::fprintf(stderr, "Loaded font: %s (icon merge)\n", icons.c_str());
        }

        // Merge a CJK-capable face so the Simplified Chinese catalogue renders
        // (and any Chinese typed into the Text tool). JetBrains Mono has no
        // ideographs; without this the whole Chinese UI would be boxes. ImGui
        // 1.92 loads glyphs on demand, so the merged face costs atlas space only
        // for characters actually drawn. The bundled file is a 1.6 MB subset of
        // Noto Sans SC (GB2312 level-1 hanzi, symbols and every character the
        // UI strings use), so common Chinese typed into the Text tool has a glyph.
        //
        // Traditional Chinese needs its own face: 353 of the characters its
        // catalogue uses are not in the Simplified subset, and the shared ones
        // are drawn in Taiwan's standard shapes. Both are merged, so either
        // language can be picked live; the first merged face wins a character
        // both have, so the one the user reads goes first.
        const int fontLang = (m_language >= 0) ? m_language : detectSystemLanguage();
        const bool traditional = fontLang ==
            static_cast<int>(materializr::Lang::TraditionalChinese);
        const char* cjkFiles[2] = { "NotoSansSC.ttf", "NotoSansTC.ttf" };
        if (traditional) std::swap(cjkFiles[0], cjkFiles[1]);
        for (const char* file : cjkFiles) {
            std::string cjk = resolveBundledFont(file);
            if (!fnt || cjk.empty()) continue;
            ImFontConfig cfg;
            cfg.MergeMode = true;
            if (io.Fonts->AddFontFromFileTTF(cjk.c_str(), 15.0f * uiScale, &cfg))
                std::fprintf(stderr, "Loaded font: %s (CJK merge)\n", cjk.c_str());
        }
    }

    m_window->initImGuiBackend();
#if defined(MZ_GLES)
    ImGui_ImplOpenGL3_Init("#version 300 es");
#else
    ImGui_ImplOpenGL3_Init("#version 330");
#endif
}

void Application::shutdownImGui() {
    ImGui_ImplOpenGL3_Shutdown();
    m_window->shutdownImGuiBackend();
    ImGui::DestroyContext();
}

void Application::initRenderers() {
    if (!m_grid->initialize()) {
        std::fprintf(stderr, "Failed to initialize grid renderer\n");
        return;
    }
    if (!m_shapeRenderer->initialize()) {
        std::fprintf(stderr, "Failed to initialize shape renderer\n");
        return;
    }
    if (!m_sketchRenderer->initialize()) {
        std::fprintf(stderr, "Failed to initialize sketch renderer\n");
        return;
    }

    if (!m_backgroundRenderer->initialize()) {
        std::fprintf(stderr, "Failed to initialize background renderer\n");
    }
    if (!m_selectionHighlight->initialize()) {
        std::fprintf(stderr, "Failed to initialize selection highlight\n");
    }
    if (!m_boxSelect->initialize()) {
        std::fprintf(stderr, "Failed to initialize box select\n");
    }
    if (!m_gizmo->initialize()) {
        std::fprintf(stderr, "Failed to initialize gizmo\n");
    }
    if (!m_edgeRenderer->initialize()) {
        std::fprintf(stderr, "Failed to initialize edge renderer\n");
    }
    if (!m_sectionView->initialize()) {
        std::fprintf(stderr, "Failed to initialize section view\n");
    }
    // Plugin-provided render passes (e.g. ConstructionPlanePlugin's plane
    // renderer). Each pass declares its own initialize() callback - run them
    // on the GL thread now, before the first frame, so the plugin can compile
    // shaders / allocate GL resources.
    for (auto& pass : materializr::PluginRegistry::instance().renderPasses()) {
        if (pass.initialize && !pass.initialize()) {
            std::fprintf(stderr, "Failed to initialize render pass: %s\n",
                         pass.name.c_str());
        }
    }

    // No demo body on launch. It used to drop a 20 mm "Demo Box" in here, but
    // project restore is deferred, so the document was ALWAYS still empty at
    // this point: the startup tab counted as occupied (activeSessionIsScratch),
    // and opening a project from the home screen left that cube tab behind to be
    // closed by hand on every launch.

    // Frame whatever the document holds so nothing is clipped by the default
    // camera distance.
    try {
        Bnd_Box bbox;
        for (int id : m_document->getAllBodyIds()) {
            try { BRepBndLib::Add(m_document->getBody(id), bbox); } catch (...) {}
        }
        if (!bbox.IsVoid()) {
            double x0, y0, z0, x1, y1, z1;
            bbox.Get(x0, y0, z0, x1, y1, z1);
            m_viewport->getCamera().zoomToFit(
                glm::vec3(static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(z0)),
                glm::vec3(static_cast<float>(x1), static_cast<float>(y1), static_cast<float>(z1)));
        }
    } catch (...) {}

    m_renderersReady = true;
}

void Application::setupCommands() {
    // Commands are now registered by plugins via PluginRegistry.
}

void Application::showThreadsLastToast() {
    // Fallback only: the normal path REFLOWS the op beneath the Thread step
    // (History::pushOperation) - this fires when that reflow can't land.
    m_toastText = "Couldn't reorder this change beneath the Thread step. "
                  "Delete the Thread step, make the change, then re-thread.";
    m_toastDuration = 5.0;
    m_toastExpiry = -1.0;   // armed on first draw, see showToast
}

void Application::showToast(const std::string& text, double seconds) {
    m_toastText = text;
    // Don't stamp the expiry here. ImGui::GetTime() is the time at the START of
    // the current frame, and a toast is very often raised right after a long
    // main-thread block (a failed boolean stalls ~8 s before it reports). The
    // next frame's clock then jumps past a 5 s expiry that was measured from
    // the pre-stall time, so the message was drawn for a single frame and
    // could not be read. renderTransientToast arms it when it first draws.
    m_toastDuration = seconds;
    m_toastExpiry = -1.0;
}

void Application::renderTransientToast() {
    if (m_toastText.empty()) return;
    if (m_toastExpiry < 0.0) m_toastExpiry = ImGui::GetTime() + m_toastDuration;
    if (ImGui::GetTime() > m_toastExpiry) { m_toastText.clear(); return; }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    // 80px clears classic's menu bar and modern's tab strip. im-touch floats
    // taller chrome over the viewport and scales it by uiScale, so on a tablet
    // the fixed offset is not guaranteed to clear it - take whichever is lower.
    const float y = std::max(vp->WorkPos.y + 80.0f,
                             materializr::viewportTopChromeBottom() + 12.0f);
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, y),
        ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.35f, 0.18f, 0.10f, 1.0f));
    if (ImGui::Begin("##toast", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoInputs)) {
        ImGui::PushTextWrapPos(420.0f);
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.6f, 1.0f), "%s",
                           m_toastText.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

// Renderer-only slot for a controller's ghost preview (Push/Pull's tinted tool
// volume). Negative and far outside any real body id - there is no Document
// body behind it, and nothing else may claim it.
static constexpr int kGhostPreviewId = -7777;

materializr::IopContext Application::iopContext() {
    return materializr::IopContext{
        *m_document, *m_history, *m_selection,
        [this] { m_meshesDirty = true; },
        [this](float f, const char* l) { return renderProgressFrame(f, l); },
        // Commits are APPENDED to the queue: dropping an already-queued one
        // would lose an operation the user confirmed. (The startup auto-open
        // and session-restore paths call replaceAll instead, because only one
        // of them owns the startup load.)
        [this](std::function<void()> t) { m_deferredHeavy.queue(std::move(t)); },
        // im-touch hosts the Confirm/Cancel as corner FABs - the scaffold
        // then skips its in-panel buttons (Enter/Esc still work).
        // NOTE: aggregate init, so this list must stay in DECLARATION order -
        // cornerCommitUi sits before toast/refuseMesh in IopContext.
        imTouchLayout() && !m_inSketchMode,
        [this](const char* m) { showToast(m); },
        [this](const char* op) { return refuseMeshSelection(op); },
        m_snapToGrid, m_sketchGridStep,
        materializr::IopPanelPlace{uiScale(), imTouchLayout(),
                                   m_actionAnchorValid, m_actionAnchorX,
                                   m_actionAnchorY},
        [this](int sid) { ensureSketchSourceFace(sid); },
        [this](const TopoDS_Face& f, const gp_Pln& p) {
            return findBodyUnderRegion(f, p);
        },
        [this](int bid) { markBodyDirty(bid); },
        [this](int bid) {
            return m_shapeRenderer && m_shapeRenderer->findSlotByBody(bid) >= 0;
        },
        [this](const TopoDS_Shape& tool, bool cut) {
            if (!m_shapeRenderer) return;
            // The ghost is a translucent tint rebuilt every drag frame: mesh
            // it with a coarse angular deflection. On a 300-hole profile the
            // default 0.2 rad took 46 ms per frame, 0.5 rad takes 26.
            int slot = m_shapeRenderer->setBodyMesh(kGhostPreviewId, tool, 0.1f, 0.5f);
            if (slot < 0) return;
            m_shapeRenderer->setSubtractPreview(slot, cut);
            m_shapeRenderer->setColor(slot, glm::vec3(0.55f, 0.75f, 1.0f));
        },
        [this] { if (m_shapeRenderer) m_shapeRenderer->removeBody(kGhostPreviewId); },
        [this](int bid) {
            for (const auto& [sid, bodies] : sketchBodyLinks())
                if (bodies.count(bid)) return sid;
            return -1;
        },
        [this](const std::vector<float>& verts, bool cut) {
            if (!m_shapeRenderer) return;
            int slot = m_shapeRenderer->setBodyVertices(kGhostPreviewId, verts);
            if (slot < 0) return;
            m_shapeRenderer->setSubtractPreview(slot, cut);
            m_shapeRenderer->setColor(slot, glm::vec3(0.55f, 0.75f, 1.0f));
        },
        // Last in DECLARATION order: stop thread re-cuts without the suspend /
        // toast / perf-log interrupt (a drag Cancel restores the model itself).
        [this]() { dropThreadRecuts(); }};
}

// Seed the placement rotation (shared by the Text and SVG tools) so the
// artwork reads upright in the CURRENT view - some sketch planes have
// their 2D axes pointing away from the camera's right/up, and unrotated
// placements came out sideways or upside-down. Projects the camera's
// right vector into sketch space and snaps to the nearest 90°.
void Application::seedUprightPlacementAngle() {
    if (!m_activeSketch || !m_viewport || !m_sketchTool) return;
    const gp_Ax3& ax = m_activeSketch->getPlane().Position();
    glm::vec3 xd(ax.XDirection().X(), ax.XDirection().Y(),
                 ax.XDirection().Z());
    glm::vec3 yd(ax.YDirection().X(), ax.YDirection().Y(),
                 ax.YDirection().Z());
    const Camera& cam = m_viewport->getCamera();
    glm::vec3 fwd = glm::normalize(cam.getTarget() - cam.getPosition());
    glm::vec3 right = glm::normalize(glm::cross(fwd, cam.getUp()));
    glm::vec2 d(glm::dot(right, xd), glm::dot(right, yd));
    if (glm::length(d) > 1e-4f) {
        float aDeg = glm::degrees(std::atan2(d.y, d.x));
        m_sketchTool->setTextAngle(
            static_cast<int>(std::round(aDeg / 90.0f)) * 90);
    }
}

void Application::cancelActiveIops() {
    auto ctx = iopContext();
    for (auto* c : m_iops)
        if (c->active()) c->cancel(ctx);
}

bool Application::anyInteractivePreviewActive() const {
    return anyIopActive() || m_extrudeCtl.active() || m_ppCtl.active() ||
           m_patternActive || m_threadActive;
}

void Application::cancelGizmoDrag() {
    if (!m_gizmoDragging) return;
    // The live preview is GPU-only (model matrices on the mesh slots - the document
    // never moved), so reverting the bodies is just resetting the matrices: no doc
    // write, no remesh. Sketch planes / construction planes / axes WERE live-written
    // during the drag, so restore those from their captured before-poses.
    gizmoPreviewReset();
    try {
        for (auto& [sid, plnBefore] : m_sketchGizmoDragSketches) {
            auto sk = m_document->getSketch(sid);
            if (sk) sk->setPlane(plnBefore);
        }
        for (auto& [pid, plnBefore] : m_planeGizmoDrag)
            m_document->setPlane(pid, plnBefore);
        for (auto& a : m_axisGizmoDrag)
            m_document->setAxis(a.id, a.origin, a.direction);
    } catch (...) {}
    m_gizmo->cancelDrag();
    m_gizmoDragging = false;
    m_gizmoAngleExact = false;
    m_gizmoDragOriginalShape.Nullify();
    m_gizmoDragBodyId = -1;
    m_gizmoTotalDelta = glm::vec3(0.0f);
    m_gizmoDragOriginals.clear();
    m_sketchGizmoDragSketches.clear();
    m_planeGizmoDrag.clear();
    m_axisGizmoDrag.clear();
}

void Application::cancelAllInteractivePreviews() {
    // A drag that is still held: a sketch or plane is already at the new place, and
    // nothing ends the drag once another tab or tool has taken the gizmo away.
    cancelGizmoDrag();
    cancelActiveIops();
    // Legacy history-replay previews write the document every frame; a
    // controller preview running beside one corrupts both restore paths.
    if (m_extrudeCtl.active()) cancelInteractiveExtrude();
    if (m_ppCtl.active()) cancelPushPull();
    if (m_patternActive) cancelPattern();
    if (m_threadActive) cancelThread();
    // Fillet / chamfer preview - was missing from this list, so switching
    // tools mid-fillet left the previewed body stuck (the new op then
    // snapshotted it as its "pre-state" and Cancel restored the preview,
    // not the original). (Steve: "switching tools, the action that was
    // never committed gets a weird half-cancel I can't undo".)
    if (m_edgeCtl.active()) cancelInteractiveEdgeOp();
}

// im-touch corner-hosted action commit UI - see Application.h. The EdgeOp
// preview isn't in anyInteractivePreviewActive(), so it's listed explicitly
// here (same set cancelAllInteractivePreviews covers).
bool Application::imTouchActionCorner() const {
    return imTouchLayout() && !m_inSketchMode &&
           (anyInteractivePreviewActive() || m_edgeCtl.active());
}

void Application::confirmActiveAction() {
    if (m_extrudeCtl.active())       { commitInteractiveExtrude(); return; }
    if (m_ppCtl.active())  { commitPushPull(); return; }
    if (m_patternActive)   { commitPattern(); return; }
    if (m_threadActive) {
        // Same guard as the thread panel's Apply: refuse absurd turn counts
        // (the compute would run for minutes) instead of bypassing it.
        if (m_threadLength / std::max(0.1f, m_threadPitch) <= 300.0)
            commitThread();
        return;
    }
    if (m_edgeCtl.active())    { commitInteractiveEdgeOp(); return; }
    auto ctx = iopContext();
    for (auto* c : m_iops)
        if (c->active()) { c->commit(ctx); return; }
}

void Application::cancelActiveAction() {
    if (m_extrudeCtl.active())       { cancelInteractiveExtrude(); return; }
    if (m_ppCtl.active())  { cancelPushPull(); return; }
    if (m_patternActive)   { cancelPattern(); return; }
    if (m_threadActive)    { cancelThread(); return; }
    if (m_edgeCtl.active())    { cancelInteractiveEdgeOp(); return; }
    auto ctx = iopContext();
    for (auto* c : m_iops)
        if (c->active()) { c->cancel(ctx); return; }
}

void Application::beginIop(materializr::InteractiveOpController& ctl) {
    cancelAllInteractivePreviews();
    ctl.begin(iopContext());
}

void Application::beginFrame() {
    // A frame is open from here until endFrame. renderProgressFrame reads this
    // to refuse to nest one (see its comment): a heavy task drained mid-frame
    // by runPendingHeavyTasks would otherwise open a second frame inside this
    // one.
    m_imguiFrameOpen = true;
    ImGui_ImplOpenGL3_NewFrame();
    m_window->newImGuiFrame();
    // Touch tooltip timeout. A finger lift leaves io.MousePos parked on the last
    // tapped widget, so its tooltip hangs forever (no hover-out on touch). If the
    // pointer hasn't moved for 15 s with no button down, blank MousePos for this
    // frame so nothing is hovered and the tip clears; the next touch restores it.
    if (materializr::touchMode()) {
        ImGuiIO& io = ImGui::GetIO();
        bool buttonDown = io.MouseDown[0] || io.MouseDown[1] || io.MouseDown[2];
        bool moved = std::abs(io.MousePos.x - m_tipLastMouseX) > 0.5f ||
                     std::abs(io.MousePos.y - m_tipLastMouseY) > 0.5f;
        if (moved || buttonDown) {
            m_tipLastMouseX = io.MousePos.x;
            m_tipLastMouseY = io.MousePos.y;
            m_tipStationarySince = ImGui::GetTime();
        } else if (ImGui::GetTime() - m_tipStationarySince > 15.0) {
            io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX); // ImGui "no mouse" sentinel
        }
    }
    ImGui::NewFrame();
#if defined(MZ_IOS)
    // Shrink the root work rect by the device safe areas (status bar, rounded
    // corners, home indicator) so the menu bar / dockspace / status bar all
    // clear the system UI. WorkOffset* are re-derived inside NewFrame every
    // frame, so this must re-apply here, before any window is positioned.
    {
        float t = 0, l = 0, b = 0, r = 0;
        materializr::iosSafeAreaInsets(t, l, b, r);
        if (t > 0 || l > 0 || b > 0 || r > 0) {
            // Claim the safe areas from the BUILD inset accumulator, the same
            // way BeginViewportSideBar claims the menu bar's strip: the main
            // menu bar positions itself from GetBuildWorkRect() this frame,
            // and WorkPos/WorkSize (dockspace, status bar) pick it up next
            // frame - ImGui's normal one-frame work-rect latency.
            ImGuiViewportP* vp = static_cast<ImGuiViewportP*>(ImGui::GetMainViewport());
            vp->BuildWorkInsetMin.x += l;
            vp->BuildWorkInsetMin.y += t;
            vp->BuildWorkInsetMax.x += r;  // insets are positive on all four sides
            vp->BuildWorkInsetMax.y += b;
        }
    }
#elif defined(__ANDROID__)
    // Keep everything clear of the status bar / freeform caption bar when the
    // surface runs edge-to-edge underneath it (always on Android 15+), and of a
    // phone's camera cutout and rounded corners (#343). Same way as on iOS above.
    materializr::androidSetFullscreen(m_androidFullscreen);
    {
        const materializr::ScreenEdges e = materializr::androidScreenEdges();
        ImGuiViewportP* vp = static_cast<ImGuiViewportP*>(ImGui::GetMainViewport());
        vp->BuildWorkInsetMin.x += e.left;
        vp->BuildWorkInsetMin.y += e.top;
        vp->BuildWorkInsetMax.x += e.right;
        vp->BuildWorkInsetMax.y += e.bottom;
        materializr::keptScreenEdges() = e;
        materializr::fillScreenEdges(ImGui::GetBackgroundDrawList(),
                                     ImGui::GetColorU32(materializr::touchui::chromeBg()));
    }
#endif
}

void Application::endFrame() {
    // Long-press feedback ring: a circle that fills as a stationary one-finger
    // press approaches the context-menu threshold, so the gesture is discoverable
    // and the user knows when to lift. Drawn over everything via the foreground
    // list; vanishes the moment the press moves (it became a drag) or lifts.
    if (materializr::touchMode() && m_window) {
        float hx = 0.0f, hy = 0.0f;
        float hp = m_window->holdProgress(hx, hy);
        if (hp > 0.0f) {
            float s = m_window->uiScale();
            float r = 16.0f * s;
            auto* dl = ImGui::GetForegroundDrawList();
            dl->AddCircle(ImVec2(hx, hy), r, IM_COL32(255, 255, 255, 60), 0, 2.0f * s);
            const float a0 = -1.5707963f;                 // start at 12 o'clock
            dl->PathArcTo(ImVec2(hx, hy), r, a0, a0 + hp * 6.2831853f, 48);
            dl->PathStroke(IM_COL32(120, 180, 255, 235), 0, 3.0f * s);
            if (hp >= 1.0f)
                dl->AddCircleFilled(ImVec2(hx, hy), 4.0f * s, IM_COL32(120, 180, 255, 235));
        }
    }
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    // Raise/dismiss the soft keyboard to match the focused text field. The
    // retap pulse: a tap this frame with a field STILL focused afterwards
    // (a defocusing tap would have dropped WantTextInput by now) re-raises a
    // keyboard the OS dismissed behind the latch's back - see updateTextInput.
    if (m_window) {
        ImGuiIO& kio = ImGui::GetIO();
        const bool want = kio.WantTextInput || m_softKeyboardForced;
        m_window->updateTextInput(want,
                                  kio.MouseClicked[0] && kio.WantTextInput);
    }
    m_imguiFrameOpen = false;
}

// Fold the stretch since the previous pump into the heavy task's worst gap.
void Application::noteHeavyPumpGap() {
    const auto now = std::chrono::steady_clock::now();
    const int gap = static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            now - m_lastHeavyPump).count());
    if (gap > m_heavyWorstGapMs) m_heavyWorstGapMs = gap;
    m_lastHeavyPump = now;
}

void Application::renderSplashFrame(const char* status) {
    // One self-contained frame shown while startup blocks (auto-opening a
    // big project takes ~10 s on slower machines - this used to be a blank
    // window). Polls events so the WM doesn't flag us unresponsive.
    if (!m_window) return;

    auto drawOnce = [&]() {
        m_window->pollEvents();
        int fbw = 0, fbh = 0;
        m_window->framebufferSize(fbw, fbh);
        glViewport(0, 0, fbw, fbh);
        glClearColor(0.075f, 0.082f, 0.11f, 1.0f); // matches the app background
        glClear(GL_COLOR_BUFFER_BIT);

        beginFrame();
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
        ImGui::Begin("##splash", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoSavedSettings);

        const char* title = "M A T E R I A L I Z R";
        char ver[48];
        std::snprintf(ver, sizeof(ver), "version %s", MATERIALIZR_VERSION);

        ImGui::SetWindowFontScale(2.2f);
        ImVec2 ts = ImGui::CalcTextSize(title);
        ImGui::SetCursorPos(ImVec2((vp->WorkSize.x - ts.x) * 0.5f,
                                   vp->WorkSize.y * 0.40f));
        ImGui::TextColored(materializr::accentText(), "%s", title);
        ImGui::SetWindowFontScale(1.0f);

        ImVec2 vs = ImGui::CalcTextSize(ver);
        ImGui::SetCursorPos(ImVec2((vp->WorkSize.x - vs.x) * 0.5f,
                                   vp->WorkSize.y * 0.40f + ts.y * 2.2f + 8.0f));
        ImGui::TextDisabled("%s", ver);

        // Status line with a marching-dots heartbeat.
        int dots = static_cast<int>(ImGui::GetTime() * 3.0) % 4;
        char line[128];
        std::snprintf(line, sizeof(line), "%s%.*s", status, dots, "...");
        ImVec2 ls = ImGui::CalcTextSize(line);
        ImGui::SetCursorPos(ImVec2((vp->WorkSize.x - ls.x) * 0.5f,
                                   vp->WorkSize.y * 0.40f + ts.y * 2.2f + 40.0f));
        ImGui::Text("%s", line);

        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        endFrame();
        m_window->swapBuffers();
    };

    // Render the FIRST splash frame to both buffers in the double-buffered swap
    // chain. The back buffer is undefined until the first swap; if the WM
    // presents the window in that gap you get an intermittent black flash before
    // the text. Priming both removes it. Later calls already have defined
    // content behind them, so a single pass is enough.
    drawOnce();
    if (!m_splashPrimed) {
        drawOnce();
        m_splashPrimed = true;
    }
}

void Application::captureProgressBackdrop() {
    // Called after a frame's ImGui pass, before the swap, only when a heavy task
    // is queued to run at the top of the next iteration: the progress window
    // then has the frame the user was just looking at to paint behind its card.
    // The back buffer is undefined after a swap, so this is the only moment it
    // can be had. Read from g_windowFramebuffer, not whatever happens to be
    // bound: on iOS the screen is an FBO, not 0. Android's default framebuffer
    // is single-sample (the viewport resolves into it), so the copy is legal
    // in GL ES too.
    if (!m_window) return;
    int fbw = 0, fbh = 0;
    m_window->framebufferSize(fbw, fbh);
    if (fbw <= 0 || fbh <= 0) return;
    GLint prevTex = 0, prevReadFbo = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_windowFramebuffer);
    while (glGetError() != GL_NO_ERROR) {}   // an earlier stray error must not veto the copy
    if (!m_progressBackdropTex) {
        glGenTextures(1, &m_progressBackdropTex);
        glBindTexture(GL_TEXTURE_2D, m_progressBackdropTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        glBindTexture(GL_TEXTURE_2D, m_progressBackdropTex);
    }
    if (fbw == m_progressBackdropW && fbh == m_progressBackdropH)
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, fbw, fbh);
    else
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, fbw, fbh, 0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevReadFbo));
    m_progressBackdropW = fbw;
    m_progressBackdropH = fbh;
    m_progressBackdropValid = glGetError() == GL_NO_ERROR;
}

void Application::drawIndeterminateBar() {
    // A segment sweeping left → right (marquee), not a bouncing fill. Used for
    // work with no readable progress (the projection boolean, a thread sweep).
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float fullW = std::max(ImGui::GetContentRegionAvail().x, 260.0f);
    float barH = ImGui::GetFrameHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + fullW, p0.y + barH),
                      ImGui::GetColorU32(ImGuiCol_FrameBg), 3.0f);
    float t = static_cast<float>(ImGui::GetTime());
    float segW = fullW * 0.28f;
    float x = std::fmod(t * fullW * 0.7f, fullW + segW) - segW; // wraps L→R
    float xa = std::max(0.0f, x);
    float xb = std::min(fullW, x + segW);
    if (xb > xa)
        dl->AddRectFilled(ImVec2(p0.x + xa, p0.y), ImVec2(p0.x + xb, p0.y + barH),
                          ImGui::GetColorU32(ImGuiCol_PlotHistogram), 3.0f);
    ImGui::Dummy(ImVec2(fullW, barH));
}

bool Application::renderProgressFrame(float fraction, const char* label) {
    // Called from inside a long op's execute() via the progress reporter. Must
    // run BETWEEN main frames (the op is deferred to m_deferredHeavy), so a
    // fresh ImGui frame here is safe. fraction==0 marks a new op → reset the
    // cancel latch so a prior cancel doesn't carry over. (fraction<0 is the
    // indeterminate spinner and must NOT reset it.)
    //
    // The exception is a task drained mid-frame by runPendingHeavyTasks (a
    // commit queued by a panel, then a tab click in the same frame): a frame
    // is already open, and beginFrame() below would nest one. The op runs
    // without a window there; returning false says "not cancelled" so it
    // still completes. Keyed on the frame, not on the drain, because
    // restoreSessionTabs drains BETWEEN frames, where a window is wanted.
    // The same predicate the load loop consults (progressFrameWouldDraw), read
    // before the reset below so the two can never disagree about a draw.
    const bool would = progressFrameWouldDraw(fraction);
    if (m_imguiFrameOpen) return false;
    if (fraction == 0.0f) m_progressCancelled = false;
    if (!would) return m_progressCancelled;

    // What the task last said is what the keep-alive pump repeats between its own
    // reports. It used to repaint an unlabelled spinner, so a Boolean's "Boolean 11 / 29"
    // bar flipped to a bare sweeping one and back (#181).
    m_heavyProgressFrac = fraction;
    m_heavyProgressLabel = label ? label : "";

    pollWindow();
    int fbw = 0, fbh = 0;
    m_window->framebufferSize(fbw, fbh);   // SDL backend (upstream used glfw here)
    glViewport(0, 0, fbw, fbh);
    glClearColor(0.075f, 0.082f, 0.11f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    beginFrame();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    // The frame the user was looking at, frozen behind the card - not a blank
    // window that reads as the whole app vanishing. Falls back to the cleared
    // window when no frame was kept (startup, a resize since, mobile).
    if (m_progressBackdropValid && m_progressBackdropTex &&
        m_progressBackdropW == fbw && m_progressBackdropH == fbh) {
        ImGui::GetBackgroundDrawList()->AddImage(
            static_cast<ImTextureID>(m_progressBackdropTex),
            vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
            ImVec2(0, 1), ImVec2(1, 0));
    }
    const float boxW = 440.0f;
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + (vp->WorkSize.x - boxW) * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.42f));
    ImGui::SetNextWindowSize(ImVec2(boxW, 0));
    ImGui::Begin("##progress", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Working\xE2\x80\xA6"));
    ImGui::Spacing();
    if (label && label[0]) ImGui::TextWrapped("%s", label);
    ImGui::Spacing();
    if (fraction < 0.0f) {
        drawIndeterminateBar();
    } else {
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(fraction * 100.0f + 0.5f));
        ImGui::ProgressBar(fraction, ImVec2(-1, 0), pct);
    }
    ImGui::Spacing();
    // Out of keyboard navigation: the card appears under whatever the user was
    // typing in, and the Enter that confirms a field (a pattern's copy count)
    // landed on a focused Cancel and cancelled the operation. A click or
    // Escape still cancels.
    if (!m_progressNoCancel) {
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        const bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(110, 0));
        ImGui::PopItemFlag();
        if (cancelClicked || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            m_progressCancelled = true;
        }
    }
    ImGui::End();
    endFrame();
    m_window->swapBuffers();
    // GL just ran - restore the FPU mode before control returns to the OCCT op.
    resetFpuForOcct();
    return m_progressCancelled;
}

bool Application::progressFrameWouldDraw(float fraction) const {
    // Mirrors the early returns above. One side effect differs, headlessly
    // only: without a window the reporter would still clear the latch at
    // fraction 0, whereas the loop skips the call; loadProjectWithProgress
    // clears the latch itself before the first frame, so nothing depends on it.
    return materializr::progressFrameWouldDraw(m_imguiFrameOpen, m_window != nullptr,
                                               m_progressCancelled, fraction);
}

// renderDockspace() and the shared menu-item lists live in
// src/app/layout/LayoutCommon.cpp; the per-layout chrome is under
// src/app/layout/{classic,modern,imtouch}/.

// An Undo/Redo that re-runs a Boolean (or anything on a big project) blocks the window
// for as long as that takes, and nothing said so (#181). Run it between frames behind
// the card instead; a light step is left to run in the frame as it always did.
bool Application::deferHeavyUndoRedo(bool redo) {
    if (m_inDeferredUndoRedo || m_inSketchMode || !m_history || !m_document) return false;
    const int at = m_history->currentStep() + (redo ? 1 : 0);
    const Operation* op = m_history->getStep(at);
    if (!op || !op->isEnabled()) return false;
    constexpr size_t kHeavyBodies = 15;
    const bool heavy = op->typeId() == "boolean" ||
                       m_document->getAllBodyIds().size() >= kHeavyBodies;
    if (!heavy) return false;
    m_deferredHeavy.queue([this, redo]() {
        if (!m_history || !m_document) return;
        struct Guard {
            bool& noCancel; bool prev; bool& flag;
            ~Guard() { noCancel = prev; flag = false; }
        } guard{m_progressNoCancel, m_progressNoCancel, m_inDeferredUndoRedo};
        m_progressNoCancel = true;
        m_inDeferredUndoRedo = true;
        renderProgressFrame(-1.0f, redo ? materializr::tr("Redoing\xE2\x80\xA6")
                                        : materializr::tr("Undoing\xE2\x80\xA6"));
        if (m_selection) m_selection->clear();
        m_hoveredBodyId = -1;
        if (redo) { if (m_history->canRedo()) redoWithCascade(); }
        else      { if (m_history->canUndo()) undoWithCascade(); }
    });
    return true;
}

void Application::renderSmallScreenWarning() {
    if (m_smallScreenWarned || m_smallScreenAck) return;
    // Same turn-taking as the sketch-recovery prompt: don't fight the Welcome
    // modal for the popup stack (mutual close-reopen churn); show right after.
    if (m_welcomeScreen && m_welcomeScreen->isVisible()) return;
    ImGuiIO& io = ImGui::GetIO();
    // Effective UI canvas in logical points (HiDPI / touch scale is already baked
    // into DisplaySize). The reference tablet sits around 893x558 and is roomy;
    // phones land well under, especially in height. Tunable constants.
    // NB: `small` is a macro in <rpcndr.h> (#define small char), reachable via
    // <windows.h> - renamed to avoid the MSVC collision (see the `far` note in
    // Unfold.cpp; OCCT 7.9.3 leaks these Windows macros where 8.0 doesn't).
    const bool tiny = io.DisplaySize.x < 640.0f || io.DisplaySize.y < 470.0f;
    if (!tiny) return;

    if (!ImGui::IsPopupOpen("Small screen")) ImGui::OpenPopup("Small screen");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Small screen", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(uiW(440));
        ImGui::TextWrapped("%s", materializr::tr("Materializr is designed for tablets and larger displays. On a small screen the panels and toolbars are cramped and some controls may be hard to reach - a tablet or larger is strongly recommended."));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        static bool dontShow = false;
        ImGui::Checkbox(materializr::tr("Don't show this again"), &dontShow);
        ImGui::Spacing();
        if (ImGui::Button(materializr::tr("OK"), uiSz(140, 0))) {
            m_smallScreenAck = true;                 // gone for this run
            if (dontShow) { m_smallScreenWarned = true; saveAppSettings(); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Application::loadAppSettings() {
    AppSettings s = SettingsIO::load(SettingsIO::defaultPath());
    applyAppSettings(s);

    // CLI --safe-mode: stomp anything that could a) crash a driver on a hot
    // restart, b) hang the launch by reopening a large project before the
    // user can intervene, or c) reach for the network during recovery.
    // Persist the safe values so the next normal launch is also recovered
    // without further action.
    if (m_safeMode) {
        m_lightAmbient            = 0.40f;
        m_lightHeadlight          = false;
        m_lightFill               = true;
        m_msaaSamples             = 0;   // disable multisample buffers entirely
        m_meshQuality             = 0;   // Low - coarsest tessellation
        m_autosaveEnabled         = false;
        m_autosavePeriodic        = false;
        m_autoOpenLastProject     = false;
        m_checkForUpdatesOnLaunch = false;
        std::fprintf(stdout,
                     "[safe-mode] Rendering reset to safe defaults "
                     "(MSAA off, mesh quality Low); autosave, "
                     "auto-open-last-project, and update-check disabled.\n");
        saveAppSettings();
    }

    applyRenderingSettings();
    m_meshesDirty = true; // re-tessellate at the loaded quality

    // Auto-open the previously-open project. Suppressed by --safe-mode (the
    // toggle was forced off above), and only reached otherwise if the project
    // wasn't closed via File → Close Project before quit (closeProject clears
    // the path in settings).
    if (m_autoOpenLastProject && !s.lastProjectPath.empty()) {
        // Defer to the first main-loop iteration so the load runs in the
        // between-frames slot where a loading bar can pump (and the window is
        // already up) - otherwise the synchronous load froze startup with the
        // OS flagging "not responding".
        std::string p = s.lastProjectPath;
        m_deferredHeavy.replaceAll([this, p]() {
#if defined(__ANDROID__)
            if (p.rfind("content:", 0) == 0) {
                // A persisted document URI (quick-save identity). Resolve it
                // to a readable temp through the persisted grant, load that,
                // then restore the URI as the live identity.
                std::string tmp = materializr::mobileOpenUri(p);
                if (tmp.empty()) {
                    showToast(materializr::tr("Couldn't reopen the last project - access may "
                                              "have been revoked."));
                    return;
                }
                const bool viaFallback = materializr::mobileLastOpenWasFallback();
                loadProjectWithProgress(tmp);
                if (!m_currentProjectPath.empty()) {   // load succeeded
                    // Backup copy (original gone/disowned): leave the project
                    // unlinked so a save picks a destination instead of
                    // truncating a document we never read. See openRecentProject.
                    m_currentProjectPath = viaFallback ? std::string() : p;
                    std::string nm = materializr::mobileLastDocName();
                    if (!nm.empty()) m_currentProjectName = nm;
                    if (viaFallback)
                        showToast(materializr::tr("Opened a local backup - the original is "
                                                  "gone. Save to keep it."));
                }
                return;
            }
#endif
            loadProjectWithProgress(p);
        });
    }

    // Auto check for updates: hit the GitHub releases API and, if a newer
    // tag is available, pre-populate the update popup so it pops on the
    // first frame. UpdateChecker has a 5-second connect / 10-second total
    // timeout, so the worst case here is a few seconds of startup delay on
    // a broken network. Suppressed by --safe-mode.
    if (m_checkForUpdatesOnLaunch && !m_safeMode) {
        // Run on a worker thread - the synchronous version blocked startup for
        // up to its 10 s network timeout ("not responding"). The main loop
        // polls m_updateCheckFuture each frame and pops the popup when it's in.
        m_updateCheckFuture = std::async(std::launch::async, [pre = m_includePrereleases]() {
            auto t0 = std::chrono::steady_clock::now();
            auto r = UpdateChecker::check("materializr-cad", "materializr", pre);
            auto dt = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            std::fprintf(stderr, "[update-check] %lld ms (ok=%d)\n",
                         static_cast<long long>(dt), r.ok ? 1 : 0);
            return r;
        });
    }

    // Plugins (the Getting Started tour's layout picker) read and switch the
    // interface layout through this bridge; the switch is live and persists.
    materializr::bindUiLayoutBridge(
        [this]() { return static_cast<int>(m_uiLayout); },
        [this](int idx) {
            m_uiLayout = static_cast<UiLayout>(idx);
            saveAppSettings();
        });
    materializr::bindLanguageBridge(
        [this]() { return m_language; },
        [this](int idx) {
            m_language = idx;
            saveAppSettings();
        });
    // Welcome screen: every launch until the user becomes a Supporter.
    // Suppressed by --safe-mode - no asking for coffee while the user is
    // recovering from a crash - and on the VERY FIRST launch, where the
    // Getting Started tour (layout picker first) owns the moment; the welcome
    // starts recurring from the second launch. Same marker the tutorial
    // plugin writes.
    const bool firstRun = [] {
        const std::string base = platformPrefPath();
        if (base.empty()) return false;
        std::ifstream f(base + "tutorial_seen");
        return !f.good();
    }();
    if (!m_supporter && !m_safeMode && !firstRun)
        m_welcomeScreen->setVisible(true);

    // Landing page vs. session restore. "Open last project on launch" now means
    // RESTORE MY TABS: with it on, every project that was open when you quit
    // comes back in its own tab and the home screen is skipped entirely (Steve,
    // 2026-07-28 - the setting had become dead weight once the landing page
    // started superseding the old single-project auto-open, and a tab-aware
    // resume is what it should have meant all along). With it off, the landing
    // page is the start screen. Safe mode gets neither: recovery owns the
    // moment, and the toggle was forced off above. Startup modals are popups
    // and render above the page, so the dialog turn-taking above is unaffected.
    if (!m_safeMode) {
        std::vector<std::string> restore;
        if (m_autoOpenLastProject) {
            for (const auto& p : s.sessionPaths) {
                if (p.empty()) continue;
                // Skip a project already queued: one project, one tab. Settings
                // written before focusExistingProject existed can hold the same
                // path twice (re-opening an open project used to make a second
                // tab), and restoring both faithfully reproduced the duplicate
                // on every launch thereafter.
                if (std::find(restore.begin(), restore.end(), p) != restore.end())
                    continue;
                restore.push_back(p);
            }
            // Settings written by a build that predates tabs have no
            // sessionPaths - fall back to the single last project.
            if (restore.empty() && !s.lastProjectPath.empty())
                restore.push_back(s.lastProjectPath);
        }
        if (restore.empty()) {
            m_deferredHeavy.clear();  // nothing to resume; home screen
            showLandingPage(/*fromStartup=*/true);
        } else {
            // Replaces the single-project auto-open queued above; same deferred
            // slot, so the loads run between frames with the window already up
            // and the loading bar able to pump.
            size_t active = static_cast<size_t>(s.sessionActive);
            m_deferredHeavy.replaceAll([this, restore, active]() {
                restoreSessionTabs(restore, active);
            });
        }
    }
}

void Application::applyRenderingSettings() {
    LightingParams lp;
    lp.ambient = m_lightAmbient;
    lp.headlight = m_lightHeadlight;
    lp.fill = m_lightFill;
    lp.photoReflections = m_photoReflections;
    m_shapeRenderer->setLighting(lp);
    m_viewport->setSamples(m_msaaSamples);
    if (m_grid) m_grid->setMode(m_gridMode);
    if (m_selectionHighlight) m_selectionHighlight->setLineWidth(m_selectionLineWidth);
    if (m_sketchRenderer) m_sketchRenderer->setLineWidth(m_sketchLineWidth);
}

void Application::meshQualityParams(float& deflection, float& angularDeflection) const {
    // Absolute linear deflection (mm) and angular deflection (radians). Lower
    // values produce denser, smoother meshes.
    switch (m_meshQuality) {
        case 0: deflection = 0.50f; angularDeflection = 0.50f; break; // Low
        case 2: deflection = 0.03f; angularDeflection = 0.15f; break; // High
        case 3: deflection = 0.01f; angularDeflection = 0.10f; break; // Ultra
        case 1:
        default: deflection = 0.10f; angularDeflection = 0.30f; break; // Medium
    }
}

AppSettings Application::currentSettings() const {
    AppSettings s;
    s.theme = (m_themeManager->getTheme() == Theme::Light) ? 1 : 0;
    s.touchMode = m_touchMode;
    s.uiScaleUser = m_uiScaleUser;
    s.uiLayout = m_uiLayout;
    s.language = m_language;
    s.displayUnit = m_displayUnit;
    s.imTouchTree = m_imTouchTree;
    s.imTouchTimeline = m_imTouchTimeline;
    s.touchRightTab = m_touchRightTab;
    s.touchRightW = m_touchRightW;
    s.touchRailW = m_touchRailW;
    s.toolOrder = m_railOrder.serialize();
    {
        const materializr::ToolDialogSpot& sp = materializr::toolDialogSpot();
        const float us = std::max(0.25f, materializr::uiScale());
        s.toolDialogSpotSet = sp.set;
        s.toolDialogRightOff = sp.rightOff / us;
        s.toolDialogTopOff = sp.topOff / us;
        s.toolDialogSizes = materializr::serializeToolDialogSizes();
    }
    s.orbitButton = m_orbitButton;
    s.panButton = m_panButton;
    s.levelOrbit = m_viewport->getCamera().isLevelOrbit();
    s.animateCamera = m_animateCamera;
    s.mouseSensitivity = m_viewport->getCamera().getMouseSensitivity();
    s.autosaveEnabled = m_autosaveEnabled;
    s.autosavePeriodic = m_autosavePeriodic;
    s.deleteSketchRemovesBodies = m_deleteSketchRemovesBodies;
    s.autosaveIntervalMin = m_autosaveIntervalMin;
    s.invertCubeDrag = m_invertCubeDrag;
    s.doubleClickTimeSec = m_doubleClickTime;
    s.filletProbeSeconds = m_filletProbeSeconds;
    s.lightAmbient = m_lightAmbient;
    s.lightHeadlight = m_lightHeadlight;
    s.lightFill = m_lightFill;
    s.photoReflections = m_photoReflections;
    s.msaaSamples = m_msaaSamples;
    s.gridMode = m_gridMode;
    s.meshQuality = m_meshQuality;
    s.selectionLineWidth = m_selectionLineWidth;
    s.sketchLineWidth = m_sketchLineWidth;
    s.sketchGridOpacity = m_sketchGridOpacity;
    s.sketchGridThickness = m_sketchGridThickness;
    s.smallScreenWarned = m_smallScreenWarned;
    s.leftPanelHidden = m_leftPanelHidden;
    s.rightPanelHidden = m_rightPanelHidden;
    s.showTools = m_showTools;
    s.showInteractions = m_showInteractions;
    s.showHistory = m_showHistory;
    s.showItems = m_showItems;
    s.showProperties = m_showProperties;
    s.touchOrbitSens = m_touchOrbitSens;
    s.keyBindings = m_keyBindings.toOverrides();
    s.touchPanSens = m_touchPanSens;
    s.touchZoomSens = m_touchZoomSens;
    s.showToolbarTooltips = m_showToolbarTooltips;
    s.showFps = m_showFps;
    s.autoOpenLastProject = m_autoOpenLastProject;
    s.recentProjects = m_recentProjects;
    s.lastProjectPath = m_currentProjectPath; // empty after closeProject()
    // Every open tab, in tab order, so "restore my session" can bring them all
    // back. The ACTIVE tab's path lives in m_currentProjectPath (the session's
    // own copy is only refreshed when it's stashed on the way out), so read it
    // from there; unsaved tabs contribute "" and are skipped on restore.
    s.sessionPaths.clear();
    for (size_t i = 0; i < m_sessions.size(); ++i)
        s.sessionPaths.push_back(i == m_activeSession ? m_currentProjectPath
                                                      : m_sessions[i]->projectPath);
    s.sessionActive = static_cast<int>(m_activeSession);
    s.lastFileDir = materializr::FileDialogs::getLastDir();
    s.checkForUpdatesOnLaunch = m_checkForUpdatesOnLaunch;
    s.ai = m_aiSettings;
    s.includePrereleases = m_includePrereleases;
    s.supporter = m_supporter;
    s.snapToGrid = m_snapToGrid;
    s.menuSectionsOpen = m_menuSectionsOpen;
    s.toolSwitches = packToolSwitches();
    // Stored as the DISPLAY NUMBER, not millimetres. The step is chosen from
    // presets labelled 0.1 / 0.5 / 1 / 10, and "1" means one of whatever unit
    // is showing. Saved as millimetres, picking "1" under feet wrote 304.8 -
    // or, from before the presets converted, wrote 1 and reloaded as a 1 mm
    // grid inside a 40 ft view: 12192 lines, which the renderer fades to
    // nothing, so the grid simply vanished. What persists is this BASE; the
    // step the sketch actually draws and snaps to is the base scaled by zoom
    // (Application.h m_effectiveGridStepMm), and only the base round-trips.
    s.sketchGridStep = static_cast<float>(materializr::toDisplay(m_sketchGridStep));
    // Mirror the live sketch-tool inference level back into the saved settings
    // so cycling the toolbar Full→Reduced→Off button persists across launches.
    s.inferenceLevel = m_sketchTool
        ? static_cast<int>(m_sketchTool->getInferenceLevel()) : 0;
    s.showInferenceToolbarToggle = m_showInferenceToolbarToggle;
    s.exportGreyFills = m_exportGreyFills;
    s.showSelectionMeasurements = m_showSelectionMeasurements;
    s.shadeProfiles = m_shadeProfiles;
    s.showCurvatureComb = m_showCurvatureComb;
    s.showOrigin = m_showOrigin;
    s.combinedMoveGizmo = m_combinedMoveGizmo;
    s.zoomScaledGrid = m_zoomScaledGrid;
    s.gridMinCellPx = m_gridMinCellPx;
    s.androidFullscreen = m_androidFullscreen;
    s.angleSnapDeg = m_sketchTool ? m_sketchTool->getAngleSnapDeg() : 15;
    s.stlImportAccuracy = m_stlImportAccuracy;
    s.meshShowWireframe = m_meshShowWireframe;
    return s;
}

int Application::packToolSwitches() const {
    int b = 0;
    if (m_sketchTool) {
        using ST = SketchTool;
        if (m_sketchTool->getRectMode() == ST::RectMode::Center)       b |= 1 << 0;
        if (m_sketchTool->getCircleMode() == ST::CircleMode::TwoPoint) b |= 1 << 1;
        if (m_sketchTool->circleDiameter())                             b |= 1 << 2;
        if (m_sketchTool->getArcDimMode() == ST::ArcDimMode::Radius)   b |= 1 << 3;
        if (m_sketchTool->polygonSpec().diameter)                       b |= 1 << 4;
        if (m_sketchTool->polygonSpec().inscribed)                      b |= 1 << 5;
        if (m_sketchTool->cornerChamfer())                              b |= 1 << 6;
        if (m_sketchTool->getOffsetCorners() == materializr::OffsetCorners::Sharp)
                                                                        b |= 1 << 8;
    }
    if (m_primitiveUseDiameter) b |= 1 << 7;
    return b;
}

void Application::unpackToolSwitches(int b) {
    m_primitiveUseDiameter = (b & (1 << 7)) != 0;
    if (!m_sketchTool) return;
    using ST = SketchTool;
    m_sketchTool->setRectMode((b & (1 << 0)) ? ST::RectMode::Center : ST::RectMode::Corner);
    m_sketchTool->setCircleMode((b & (1 << 1)) ? ST::CircleMode::TwoPoint : ST::CircleMode::Center);
    m_sketchTool->setCircleDiameter((b & (1 << 2)) != 0);
    m_sketchTool->setArcDimMode((b & (1 << 3)) ? ST::ArcDimMode::Radius : ST::ArcDimMode::Sweep);
    m_sketchTool->polygonSpec().diameter  = (b & (1 << 4)) != 0;
    m_sketchTool->polygonSpec().inscribed = (b & (1 << 5)) != 0;
    m_sketchTool->setCornerChamfer((b & (1 << 6)) != 0);
    m_sketchTool->setOffsetCorners((b & (1 << 8)) ? materializr::OffsetCorners::Sharp
                                                  : materializr::OffsetCorners::Round);
}

// Called once a frame: when a remembered switch or menu section differs from
// what was last written, write the settings again. Cheap - an int compare.
void Application::saveRememberedUiStateIfChanged() {
    const int sw = packToolSwitches();
    // The dialog spot follows the pointer while a dialog is dragged; write it once
    // the drag is over, not every frame of it.
    const materializr::ToolDialogSpot& sp = materializr::toolDialogSpot();
    const bool spotChanged = sp.set != m_savedDialogSpot.set ||
                             sp.rightOff != m_savedDialogSpot.rightOff ||
                             sp.topOff != m_savedDialogSpot.topOff;
    const int sizesRev = materializr::toolDialogSizes().rev;
    const bool spotDue = (spotChanged || sizesRev != m_savedDialogSizesRev) &&
                         !ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (sw == m_savedToolSwitches && m_menuSectionsOpen == m_savedMenuSections && !spotDue) return;
    m_savedDialogSizesRev = sizesRev;
    m_savedToolSwitches = sw;
    m_savedMenuSections = m_menuSectionsOpen;
    m_savedDialogSpot = sp;
    saveAppSettings();
}

// Push a settings struct onto the live members. Preferences only - session
// state (lastProjectPath) and one-shot startup actions (auto-open, update
// check) are deliberately not handled here; loadAppSettings/importSettings
// layer those on top as appropriate. Camera buttons land on both the active
// and the Settings-dialog "staged" copies so an import takes effect at once.
// First-run language guess from the device's own locale. Only the languages we
// ship are mapped; anything else returns -1 so the setup wizard asks instead of
// silently choosing something the user may not read.
static int detectSystemLanguage() {
    const std::string code = materializr::platformSystemLanguageCode();
    if (code.empty()) return -1;
    if (code == "zh") {
        // Taiwan, Hong Kong and Macau write Traditional Chinese.
        const std::string region = materializr::platformSystemCountryCode();
        if (region == "TW" || region == "HK" || region == "MO")
            return static_cast<int>(materializr::Lang::TraditionalChinese);
        return static_cast<int>(materializr::Lang::Chinese);
    }
    if (code == "es") return static_cast<int>(materializr::Lang::Spanish);
    if (code == "pt") return static_cast<int>(materializr::Lang::Portuguese);
    if (code == "fr") return static_cast<int>(materializr::Lang::French);
    if (code == "de") return static_cast<int>(materializr::Lang::German);
    if (code == "it") return static_cast<int>(materializr::Lang::Italian);
    if (code == "ru") return static_cast<int>(materializr::Lang::Russian);
    return -1;
}

void Application::useSavedLanguage() {
    int lang = -1;
    try { lang = SettingsIO::load(SettingsIO::defaultPath()).language; } catch (...) {}
    if (lang < 0) lang = detectSystemLanguage();
    setLanguage((lang > 0 && lang < languageCount()) ? static_cast<Lang>(lang) : Lang::English);
}

void Application::applyAppSettings(const AppSettings& s) {
    m_themeManager->setTheme(s.theme == 1 ? Theme::Light : Theme::Dark);
    // Touch mode drives the UI scale and input/UX model. The scale + fonts are
    // baked at startup (resolved early in the ctor), so a change here fully
    // applies on the next launch; keeping the global in sync means everything
    // reads a consistent value within the run.
    materializr::setTouchMode(s.touchMode);
    m_touchMode = s.touchMode;   // staged value for the Settings dialog
    m_uiScaleUser = s.uiScaleUser;
    m_uiLayout = s.uiLayout;     // interface layout - live, no restart needed
    // UI language - also live. -1 means the user has never chosen; on first run
    // we follow the device's own locale (a Chinese tablet should open in
    // Chinese, not ask someone who may not read English), and anything we don't
    // recognise stays -1 so the setup wizard asks.
    int startupLang = s.language;
    if (startupLang < 0) startupLang = detectSystemLanguage();
    m_language = startupLang;
    setLanguage((startupLang > 0 && startupLang < languageCount())
                    ? static_cast<Lang>(startupLang)
                    : Lang::English);
    applyDisplayUnitChange(s.displayUnit);
    m_imTouchTree = s.imTouchTree;
    m_imTouchTimeline = s.imTouchTimeline;
    m_showFps = s.showFps;
    m_touchRightTab = (s.touchRightTab == 1) ? 1 : 0;
    m_touchRightW = s.touchRightW;
    if (m_touchRightW < 200.0f) m_touchRightW = 200.0f;
    if (m_touchRightW > 520.0f) m_touchRightW = 520.0f;
    m_touchRailW = s.touchRailW;
    m_railOrder.parse(s.toolOrder);
    {
        materializr::ToolDialogSpot& sp = materializr::toolDialogSpot();
        const float us = std::max(0.25f, materializr::uiScale());
        sp.set = s.toolDialogSpotSet;
        sp.rightOff = std::min(0.0f, s.toolDialogRightOff * us);
        sp.topOff = std::max(0.0f, s.toolDialogTopOff * us);
        m_savedDialogSpot = sp;
        materializr::parseToolDialogSizes(s.toolDialogSizes);
        m_savedDialogSizesRev = materializr::toolDialogSizes().rev;
    }
    if (m_touchRailW < 64.0f)  m_touchRailW = 64.0f;
    if (m_touchRailW > 208.0f) m_touchRailW = 208.0f;   // 2-column rail range
    // Camera button bindings are honoured on every platform. Android defaults to
    // trackpad mode (AppSettings sets orbit/pan = Left there) so one-finger touch
    // orbits out of the box, but an attached mouse/trackpad can be rebound via the
    // Settings dialog and the choice persists - touch pan/zoom stays on two-finger
    // gestures regardless, and sketch-mode drawing still overrides orbit.
    m_orbitButton = s.orbitButton;
    m_panButton = s.panButton;
    m_settingsOrbitButton = s.orbitButton;
    m_settingsPanButton = s.panButton;
    m_viewport->getCamera().setLevelOrbit(s.levelOrbit);
    m_animateCamera = s.animateCamera;
    m_viewport->getCamera().setMouseSensitivity(s.mouseSensitivity);
    m_autosaveEnabled = s.autosaveEnabled;
    m_autosavePeriodic = s.autosavePeriodic;
    m_deleteSketchRemovesBodies = s.deleteSketchRemovesBodies;
    m_autosaveIntervalMin = s.autosaveIntervalMin;
    m_invertCubeDrag = s.invertCubeDrag;
    m_doubleClickTime = s.doubleClickTimeSec;
    if (ImGui::GetCurrentContext())
        ImGui::GetIO().MouseDoubleClickTime = m_doubleClickTime;
    m_filletProbeSeconds = s.filletProbeSeconds;
    // The only bound on an uninterruptible OCCT blend, so it must reach the
    // probe on every apply - not just at construction.
    materializr::fillet::setProbeBudget(m_filletProbeSeconds);
    m_lightAmbient = s.lightAmbient;
    m_lightHeadlight = s.lightHeadlight;
    m_lightFill = s.lightFill;
    m_photoReflections = s.photoReflections;
    m_msaaSamples = s.msaaSamples;
    m_gridMode = s.gridMode;
    m_meshQuality = s.meshQuality;
    m_selectionLineWidth = s.selectionLineWidth;
    m_sketchLineWidth = s.sketchLineWidth;
    m_sketchGridOpacity = s.sketchGridOpacity;
    m_sketchGridThickness = s.sketchGridThickness;
    m_smallScreenWarned = s.smallScreenWarned;
    m_leftPanelHidden = s.leftPanelHidden;
    m_rightPanelHidden = s.rightPanelHidden;
    m_showTools = s.showTools;
    m_showInteractions = s.showInteractions;
    m_showHistory = s.showHistory;
    m_showItems = s.showItems;
    m_showProperties = s.showProperties;
    m_touchOrbitSens = s.touchOrbitSens;
    m_keyBindings.fromOverrides(s.keyBindings);
    m_touchPanSens = s.touchPanSens;
    m_touchZoomSens = s.touchZoomSens;
    m_showToolbarTooltips = s.showToolbarTooltips;
    m_autoOpenLastProject = s.autoOpenLastProject;
    m_recentProjects = s.recentProjects;
    m_checkForUpdatesOnLaunch = s.checkForUpdatesOnLaunch;
    m_aiSettings = s.ai;
    m_includePrereleases = s.includePrereleases;
    m_supporter = s.supporter;
    m_snapToGrid = s.snapToGrid;
    m_menuSectionsOpen = s.menuSectionsOpen;
    unpackToolSwitches(s.toolSwitches);
    m_savedMenuSections = m_menuSectionsOpen;
    m_savedToolSwitches = packToolSwitches();
    // Display number -> millimetres. Safe here because the display unit is
    // applied above (applyDisplayUnitChange) before this runs.
    m_sketchGridStep = static_cast<float>(materializr::toMm(s.sketchGridStep));
    m_showInferenceToolbarToggle = s.showInferenceToolbarToggle;
    m_exportGreyFills = s.exportGreyFills;
    m_showSelectionMeasurements = s.showSelectionMeasurements;
    m_shadeProfiles = s.shadeProfiles;
    m_showCurvatureComb = s.showCurvatureComb;
    m_showOrigin = s.showOrigin;
    m_combinedMoveGizmo = s.combinedMoveGizmo;
    if (m_gizmo) m_gizmo->setCombinedEnabled(m_combinedMoveGizmo);
    m_zoomScaledGrid = s.zoomScaledGrid;
    m_gridMinCellPx = s.gridMinCellPx;
    m_androidFullscreen = s.androidFullscreen;
    m_stlImportAccuracy = s.stlImportAccuracy;
    m_meshShowWireframe = s.meshShowWireframe;
    materializr::FileDialogs::setLastDir(s.lastFileDir);
    if (m_sketchTool) {
        using IL = SketchTool::InferenceLevel;
        IL lvl = (s.inferenceLevel == 1) ? IL::Reduced
               : (s.inferenceLevel == 2) ? IL::Off
               : (s.inferenceLevel == 3) ? IL::Max
                                         : IL::Full;
        m_sketchTool->setInferenceLevel(lvl);
        m_sketchTool->setAngleSnapDeg(s.angleSnapDeg);
    }
    // Mirror onto the toolbar so the in-sketch grid controls show the loaded
    // values right away rather than waiting for the first frame's sync.
    if (m_toolbar && m_sketchTool) {
        // The rail icons show which way Circle / Rectangle will draw - from launch.
        m_toolbar->setRectMode(static_cast<int>(m_sketchTool->getRectMode()));
        m_toolbar->setCircleMode(static_cast<int>(m_sketchTool->getCircleMode()));
    }
    if (m_toolbar) {
        m_toolbar->setSnapToGrid(s.snapToGrid);
        m_toolbar->setGridStep(m_sketchGridStep);   // millimetres, not the stored number
        m_toolbar->setShowInferenceToggle(s.showInferenceToolbarToggle);
    }
}

void Application::saveAppSettings() {
#ifndef MZR_PARALLEL_MESH_TESTING
    SettingsIO::save(SettingsIO::defaultPath(), currentSettings());
#endif
}

void Application::exportSettings() {
    FileDialogs::saveFile("Export Settings", "materializr-settings.json",
        {{"JSON Files", "*.json"}},
        [this](const std::string& path) {
            if (path.empty()) return;
            if (SettingsIO::exportJson(path, currentSettings()))
                std::fprintf(stdout, "Exported settings to %s\n", path.c_str());
            else
                std::fprintf(stderr, "Failed to export settings to %s\n", path.c_str());
        });
}

void Application::importSettings() {
    FileDialogs::openFile("Import Settings",
        {{"JSON Files", "*.json"}},
        [this](const std::string& path) {
            if (path.empty()) return;
            bool ok = false;
            AppSettings s = SettingsIO::importJson(path, &ok);
            if (!ok) {
                std::fprintf(stderr, "Failed to import settings from %s\n", path.c_str());
                return;
            }
            // Apply the imported preferences live, then persist them to the
            // regular settings file so they survive the next launch. Theme is
            // applied explicitly since applyAppSettings only stages it.
            // AI settings are session-local and excluded from the portable
            // import/export flow entirely - SettingsIO::importJson strips them to
            // defaults (so a shared backup can't leak/inject an API key), but that
            // must not wipe the user's OWN live AI config on an ordinary import.
            AppSettings::AiSettings savedAiSettings = m_aiSettings;
            applyAppSettings(s);
            m_aiSettings = savedAiSettings;
            m_themeManager->apply();
            m_orbitButton = m_settingsOrbitButton; // commit staged camera buttons
            m_panButton = m_settingsPanButton;
            applyRenderingSettings();
            m_meshesDirty = true; // re-tessellate at the imported quality
            saveAppSettings();
            std::fprintf(stdout, "Imported settings from %s\n", path.c_str());
        });
}

void Application::landMeshes() {
    if (!m_meshWorker) return;
    float deflection, angularDeflection;
    meshQualityParams(deflection, angularDeflection);
    for (const MeshWorker::Result& r : m_meshWorker->collect()) {
        const MeshRequest req{r.tshape, r.deflection, r.angularDeflection};
        TopoDS_Shape cur;
        try { cur = m_document->getBody(r.bodyId); } catch (...) {}
        // Stale if the body was edited again or the quality changed meanwhile;
        // the newer request owns the body now.
        const bool current = !cur.IsNull() && cur.TShape().get() == r.tshape &&
                             r.deflection == deflection && r.angularDeflection == angularDeflection;
        m_meshDispatch.finished(r.bodyId, req, r.millis, current);
        if (!current) continue;
        const int landed = MeshWorker::land(r);
        // The tag records the faces the mesher left bare (if any), so
        // tessellate() reuses this mesh instead of Cleaning and re-meshing.
        // Nothing landed (every face bare): no tag, tessellate() meshes it in
        // the frame as before the worker existed, and the dispatch will not
        // ask the worker for this request again.
        if (landed > 0 && m_shapeRenderer)
            m_shapeRenderer->notePreMeshed(cur, r.deflection, r.angularDeflection);
        // A face selected while its body was pending was cached as "nothing
        // to draw"; the cache keys on the face, not its triangulation.
        if (landed > 0 && m_selectionHighlight) m_selectionHighlight->clearCaches();
        m_dirtyBodyIds.insert(r.bodyId);
        m_sectionDirty = true; // the section overlay sliced unmeshed faces
    }
}

bool Application::meshAsync(int bodyId, const TopoDS_Shape& shape, float deflection,
                            float angularDeflection) {
    if (!m_meshWorker || m_pumpMeshProgress) return false; // load meshes behind its progress frames
    if (m_document->isBodyMesh(bodyId)) return false;      // 100k-face imports: the copy costs more than the mesh
    // Normally only when there is an old mesh to keep on screen: a body shown
    // again after being hidden has none, and would blink absent for a worker
    // pass. A shape that LOOKS heavy is the exception - meshing it in the frame
    // froze the app for 30-100 s (a traced 450-point spline extrude), so it goes
    // to the worker and appears when it lands.
    const bool hasOld = m_shapeRenderer->hasMeshFor(bodyId);
    if (m_shapeRenderer->isPreMeshed(shape, deflection, angularDeflection)) return false;
    const bool heavy = materializr::meshComplexityHint(shape) >= materializr::kHeavyPoleHint;
    if (!hasOld && !heavy) return false;
    const MeshRequest req{shape.TShape().get(), deflection, angularDeflection};
    switch (m_meshDispatch.decide(bodyId, req, heavy)) {
    case MeshPath::InFrame: return false;
    case MeshPath::Pending: return true; // already in flight: keep the old mesh
    case MeshPath::Worker: break;
    }
    if (!m_meshWorker->request(bodyId, shape, deflection, angularDeflection))
        return false; // the copy failed: mesh in the frame as before
    m_meshDispatch.requested(bodyId, req);
    return true;
}

void Application::rebuildMeshes() {
    float deflection, angularDeflection;
    meshQualityParams(deflection, angularDeflection);

    // Diagnostic: a full rebuild that takes seconds on the MAIN thread is a
    // freeze - say so, with the trigger state.
    const uint32_t rmStart = m_meshesDirty ? platformTicksMs() : 0;
    const bool rmWasFull = m_meshesDirty;
    // A full rebuild (body add/remove/reload) or any partial one (a per-body
    // edit routed through markBodyDirty, which covers visibility toggles
    // among other things) can change the scene's bounding extent - see
    // renderViewport()'s minor-grid-tier check. Read before the partial pass
    // below clears m_dirtyBodyIds.
    if (m_meshesDirty || !m_dirtyBodyIds.empty())
        m_gridExtentStale = true;

    if (m_meshesDirty) {
        // Full rebuild - clear everything and re-tessellate every visible
        // body. Used on project load, mesh-quality change, theme switch.
        if (m_picker) m_picker->invalidate(); // meshes change under the same TShapes
        m_shapeRenderer->retireAll();
        m_edgeRenderer->retireAll();
        auto ids = m_document->getAllBodyIds();
        int meshN = static_cast<int>(ids.size()), meshI = 0;
        int visible = 0, polls = 0, draws = 0;
        double meshMs = 0.0;
        DrawThrottle throttle;
        bool stoppedByCancel = false;
        for (int id : ids) {
            // Cancelled on a card whose caller is leaving this tab (see
            // queueTabMeshRebuild): stop here. The view stays unbuilt (the dirty flag
            // is left alone) - it is built if the tab is shown again.
            if (m_pumpMeshProgress && m_meshProgressAbortable && m_progressCancelled) {
                stoppedByCancel = true;
                break;
            }
            // During a load (deferred slot), keep the window responsive: poll
            // for EVERY body, but draw the progress frame only when the
            // throttle allows. Each draw ends in a vsync'd swap (17 ms at
            // 60 Hz), so drawing per body made a 145-body load take 2453 ms
            // for ~300 ms of tessellation. The fraction-0 draw is always
            // allowed: it is what resets the cancel latch (renderProgressFrame).
            if (m_pumpMeshProgress) {
                const float frac = float(meshI) / float(meshN); // ids is non-empty here
                if (pumpStep(throttle, progressFrameWouldDraw(frac),
                             [] { return DrawThrottle::clock::now(); },
                             [&] {
                                 renderProgressFrame(frac, "Preparing view\xE2\x80\xA6");
                                 return DrawThrottle::clock::now();
                             },
                             [&] {
                                 if (!m_window) return;
                                 pollWindow();
                                 ++polls;
                             }))
                    ++draws;
            }
            ++meshI;
            if (id < 0) continue;        // defensive: skip bad ids
            if (!m_document->isBodyVisible(id)) continue;
            TopoDS_Shape shape;
            try { shape = m_document->getBody(id); } catch (...) { continue; }
            ++visible;
            if (meshAsync(id, shape, deflection, angularDeflection)) {
                // The old mesh and edges stay on screen until the worker lands.
                m_shapeRenderer->reclaimStale(id);
                m_edgeRenderer->reclaimStale(id);
                continue;
            }
            int idx = m_shapeRenderer->setBodyMesh(id, shape, deflection,
                                                   angularDeflection);
            if (m_shapeRenderer->lastMeshMillis() >= 0.0) {
                meshMs += m_shapeRenderer->lastMeshMillis();
                m_meshDispatch.meshedInFrame(id, m_shapeRenderer->lastMeshMillis());
            }
            if (idx >= 0) {
                m_shapeRenderer->setColor(idx, m_document->getBodyColor(id));
                const materializr::SurfaceFinish fin = materializr::surfaceFinish(
                    materializr::findMaterial(m_document->getBodyMaterial(id)));
                m_shapeRenderer->setFinish(idx, fin);
                // Set, not only raised: the slot keeps its flags across a per-body
                // rebuild, so a tint raised in Subtract must drop when the mode
                // changes or the preview commits.
                m_shapeRenderer->setSubtractPreview(
                    idx, m_extrudeCtl.active() &&
                             m_extrudeCtl.mode() == ExtrudeMode::Subtract &&
                             id == m_extrudeCtl.previewBodyId());
            }
            // Imported meshes have a facet edge per triangle; only draw that
            // wireframe when the user wants it (clean shaded body otherwise).
            if (m_document->isBodyMesh(id) && !m_meshShowWireframe)
                m_edgeRenderer->removeBody(id);
            else
                m_edgeRenderer->setBodyEdges(id, shape, deflection);
        }
        if (stoppedByCancel) return;
        m_dirtyBodyIds.clear();
        // Every visible body has been visited, so whatever the renderers still
        // hold retired is dead: free it now rather than at the next commit.
        m_shapeRenderer->freeRetired();
        m_edgeRenderer->freeRetired();
        if (rmWasFull) {
            const uint32_t took = platformTicksMs() - rmStart;
            // Every full rebuild reports itself: this is how the load routes
            // without a [load-timing] line (Open Recent, the open dialog,
            // recovery) are measured, and where a per-body draw count would
            // expose a regression of the throttle above. bodyPolls is the
            // loop's own count; each drawn frame polls once more inside the
            // reporter.
            std::fprintf(stderr, "[mesh-rebuild] bodies=%d visible=%d bodyPolls=%d "
                                 "draws=%d ms=%u meshMs=%.1f pumped=%d\n",
                         meshN, visible, polls, draws, took, meshMs,
                         m_pumpMeshProgress ? 1 : 0);
            if (took > 500)
                std::fprintf(stderr, "[Perf] full mesh rebuild took %.2fs "
                                     "on the main thread\n", took / 1000.0);
        }
        return;
    }

    // Partial rebuild - only the bodies in m_dirtyBodyIds need new meshes.
    // The other (potentially 100+) bodies are left untouched, which is the
    // whole point of this path: interactive ops like push/pull stay smooth
    // on a complex project.
    if (m_dirtyBodyIds.empty()) return;

    // Copy out: setBodyMesh may mutate the renderer's internal slots; safer
    // to iterate a snapshot.
    std::vector<int> ids(m_dirtyBodyIds.begin(), m_dirtyBodyIds.end());
    m_dirtyBodyIds.clear();
    if (m_picker) m_picker->invalidate();
    // Under a progress card (runWithMeshProgress), keep it moving: same
    // poll-every-body, draw-when-allowed rule as the full rebuild above.
    DrawThrottle partialThrottle;
    size_t partialI = 0;
    for (int id : ids) {
        // Cancelled on a card whose caller undoes its work: stop here. What was not
        // reached stays dirty, so nothing is lost if the caller keeps any of it.
        if (m_pumpMeshProgress && m_meshProgressAbortable && m_progressCancelled) {
            for (size_t k = partialI; k < ids.size(); ++k) m_dirtyBodyIds.insert(ids[k]);
            break;
        }
        if (m_pumpMeshProgress) {
            const float frac = float(partialI) / float(ids.size());
            pumpStep(partialThrottle, progressFrameWouldDraw(frac),
                     [] { return DrawThrottle::clock::now(); },
                     [&] {
                         renderProgressFrame(frac, "Preparing view\xE2\x80\xA6");
                         return DrawThrottle::clock::now();
                     },
                     [&] { if (m_window) pollWindow(); });
        }
        ++partialI;
        bool exists = false;
        try { (void)m_document->getBody(id); exists = true; } catch (...) {}
        if (!exists || !m_document->isBodyVisible(id)) {
            m_shapeRenderer->removeBody(id);
            m_edgeRenderer->removeBody(id);
            if (!exists) m_meshDispatch.forget(id);
            continue;
        }
        const TopoDS_Shape& shape = m_document->getBody(id);
        if (meshAsync(id, shape, deflection, angularDeflection))
            continue; // the old mesh and edges keep their slots until the worker lands
        int idx = m_shapeRenderer->setBodyMesh(id, shape, deflection,
                                               angularDeflection);
        if (m_shapeRenderer->lastMeshMillis() >= 0.0)
            m_meshDispatch.meshedInFrame(id, m_shapeRenderer->lastMeshMillis());
        if (idx >= 0) {
            m_shapeRenderer->setColor(idx, m_document->getBodyColor(id));
            const materializr::SurfaceFinish fin = materializr::surfaceFinish(
                materializr::findMaterial(m_document->getBodyMaterial(id)));
            m_shapeRenderer->setFinish(idx, fin);
            // Set, not only raised: the slot keeps its flags across a per-body
            // rebuild, so a tint raised in Subtract must drop when the mode
            // changes or the preview commits.
            m_shapeRenderer->setSubtractPreview(
                idx, m_extrudeCtl.active() &&
                         m_extrudeCtl.mode() == ExtrudeMode::Subtract &&
                         id == m_extrudeCtl.previewBodyId());
        }
        // See note above: skip the facet wireframe for imported meshes unless on.
        if (m_document->isBodyMesh(id) && !m_meshShowWireframe)
            m_edgeRenderer->removeBody(id);
        else
            m_edgeRenderer->setBodyEdges(id, shape, deflection);
    }
}

void Application::handleViewCubeAction(int action) {
    ViewCubeAction a = static_cast<ViewCubeAction>(action);
    Camera& cam = m_viewport->getCamera();

    // Incremental rotations: 90° around the camera's current axes (FreeCAD-like).
    constexpr float kRot = static_cast<float>(M_PI * 0.5);
    switch (a) {
        case ViewCubeAction::RotateLeft:  cam.rotateAroundTarget(-kRot, 0.0f); return;
        case ViewCubeAction::RotateRight: cam.rotateAroundTarget( kRot, 0.0f); return;
        case ViewCubeAction::RotateUp:    cam.rotateAroundTarget(0.0f, -kRot); return;
        case ViewCubeAction::RotateDown:  cam.rotateAroundTarget(0.0f,  kRot); return;

        // Roll: rotate the camera's "up" vector around the view direction by
        // 90°. Doesn't change camera position / target, so a snapped ortho
        // view stays snapped - just spins in place.
        case ViewCubeAction::Home:
            // Default 3/4 isometric view (FrontTopRight). Camera offset along
            // (+1,+1,+1) so all three labelled faces (Front, Top, Right) are
            // visible, with world +Y up.
            handleViewCubeAction(static_cast<int>(ViewCubeAction::FrontTopRight));
            return;

        case ViewCubeAction::Ortho:
            toggleOrthographicView();
            return;

        case ViewCubeAction::RollLeft:
        case ViewCubeAction::RollRight: {
            glm::vec3 viewDir = glm::normalize(cam.getTarget() - cam.getPosition());
            float ang = (a == ViewCubeAction::RollLeft) ? +kRot : -kRot;
            float ca = std::cos(ang), sa = std::sin(ang);
            // Rodrigues' rotation of m_up around viewDir.
            glm::vec3 u = cam.getUp();
            glm::vec3 rotated = u * ca + glm::cross(viewDir, u) * sa
                              + viewDir * glm::dot(viewDir, u) * (1.0f - ca);
            cam.setUp(glm::normalize(rotated));
            return;
        }
        default: break;
    }

    // Compute model bbox to centre and size the view.
    Bnd_Box bbox;
    for (int id : m_document->getAllBodyIds()) {
        if (!m_document->isBodyVisible(id)) continue;
        try { BRepBndLib::Add(m_document->getBody(id), bbox); } catch (...) {}
    }
    glm::vec3 cmin(-1.0f), cmax(1.0f);
    if (!bbox.IsVoid()) {
        double x0,y0,z0,x1,y1,z1; bbox.Get(x0,y0,z0,x1,y1,z1);
        cmin = glm::vec3(static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(z0));
        cmax = glm::vec3(static_cast<float>(x1), static_cast<float>(y1), static_cast<float>(z1));
    }
    // An in-progress sketch isn't in the Document yet, so the body loop above
    // can't see it. Frame it too - otherwise a ViewCube click during the very
    // first sketch snaps to the tiny default cube instead of the drawing.
    bool haveBounds = !bbox.IsVoid();
    if (m_activeSketch) {
        glm::vec3 smin, smax;
        if (m_activeSketch->getWorldBounds(smin, smax)) {
            if (!haveBounds) { cmin = smin; cmax = smax; }
            else { cmin = glm::min(cmin, smin); cmax = glm::max(cmax, smax); }
            haveBounds = true;
        }
    }
    // Every other visible sketch counts as an object too: Home frames the whole
    // project, and a project that is only sketches (or whose sketches sit away
    // from its bodies) used to be framed as if they were not there.
    if (m_document) {
        for (int sid : m_document->getAllSketchIds()) {
            if (!m_document->isSketchVisible(sid)) continue;
            if (m_activeSketch && sid == m_activeSketchId) continue;
            auto sk = m_document->getSketch(sid);
            glm::vec3 smin, smax;
            if (!sk || !sk->getWorldBounds(smin, smax)) continue;
            if (!haveBounds) { cmin = smin; cmax = smax; }
            else { cmin = glm::min(cmin, smin); cmax = glm::max(cmax, smax); }
            haveBounds = true;
        }
    }
    glm::vec3 center = (cmin + cmax) * 0.5f;
    float radius = glm::length(cmax - cmin) * 0.5f;
    if (radius < 1.0f) radius = 1.0f;

    // Direction the camera looks FROM (model→camera) and its up vector. World is
    // Y-up, so Top/Bottom views need a non-Y up vector to be defined.
    glm::vec3 dir(0.0f), up(0.0f, 1.0f, 0.0f);
    switch (a) {
        case ViewCubeAction::Front:  dir = { 0, 0, 1}; up = {0, 1, 0}; break;
        case ViewCubeAction::Back:   dir = { 0, 0,-1}; up = {0, 1, 0}; break;
        case ViewCubeAction::Right:  dir = { 1, 0, 0}; up = {0, 1, 0}; break;
        case ViewCubeAction::Left:   dir = {-1, 0, 0}; up = {0, 1, 0}; break;
        // Top + Bottom: the "up" direction is computed from the CURRENT
        // camera's horizontal forward so the snap respects turntable
        // orientation - i.e. whatever was "ahead of you" in the orbiting
        // view ends up at the top of the screen when you look straight
        // down. Without this the view always snaps to the same up
        // direction regardless of where you'd yawed to, which feels
        // jarring after a turntable spin.
        case ViewCubeAction::Top:
        case ViewCubeAction::Bottom: {
            dir = (a == ViewCubeAction::Top) ? glm::vec3(0, 1, 0)
                                             : glm::vec3(0,-1, 0);
            glm::vec3 fwd = cam.getTarget() - cam.getPosition();
            glm::vec3 horiz(fwd.x, 0.0f, fwd.z);
            if (glm::length(horiz) < 1e-3f) horiz = glm::vec3(0, 0, -1);
            up = glm::normalize(horiz);
            break;
        }
        case ViewCubeAction::FrontTopRight:    dir = { 1, 1, 1}; break;
        case ViewCubeAction::FrontTopLeft:     dir = {-1, 1, 1}; break;
        case ViewCubeAction::BackTopRight:     dir = { 1, 1,-1}; break;
        case ViewCubeAction::BackTopLeft:      dir = {-1, 1,-1}; break;
        case ViewCubeAction::FrontBottomRight: dir = { 1,-1, 1}; break;
        case ViewCubeAction::FrontBottomLeft:  dir = {-1,-1, 1}; break;
        case ViewCubeAction::BackBottomRight:  dir = { 1,-1,-1}; break;
        case ViewCubeAction::BackBottomLeft:   dir = {-1,-1,-1}; break;
        // Edge (two-face) views: look down the seam of two faces (one zero
        // component) so both are visible. up stays world +Y - never parallel to
        // an edge dir since each has a non-zero horizontal component.
        case ViewCubeAction::TopFront:     dir = { 0, 1, 1}; break;
        case ViewCubeAction::TopBack:      dir = { 0, 1,-1}; break;
        case ViewCubeAction::TopLeft:      dir = {-1, 1, 0}; break;
        case ViewCubeAction::TopRight:     dir = { 1, 1, 0}; break;
        case ViewCubeAction::BottomFront:  dir = { 0,-1, 1}; break;
        case ViewCubeAction::BottomBack:   dir = { 0,-1,-1}; break;
        case ViewCubeAction::BottomLeft:   dir = {-1,-1, 0}; break;
        case ViewCubeAction::BottomRight:  dir = { 1,-1, 0}; break;
        case ViewCubeAction::FrontLeft:    dir = {-1, 0, 1}; break;
        case ViewCubeAction::FrontRight:   dir = { 1, 0, 1}; break;
        case ViewCubeAction::BackLeft:     dir = {-1, 0,-1}; break;
        case ViewCubeAction::BackRight:    dir = { 1, 0,-1}; break;
        default: return;
    }
    dir = glm::normalize(dir);

    cam.setOrthographic(false);
    cam.setTarget(center);
    cam.setPosition(center + dir * (radius * 3.0f)); // approx; zoomToFit refines
    cam.setUp(up);
    cam.zoomToFit(cmin, cmax);
}

void Application::toggleOrthographicView() {
    if (!m_viewport) return;
    Camera& cam = m_viewport->getCamera();

    // Sketch mode owns the projection (it is orthographic by design).
    if (m_inSketchMode) return;

    // Already orthographic: ease back to perspective. leaveOrthographic keeps
    // the framing, so there is no pop.
    if (cam.isOrthographic()) {
        cam.leaveOrthographic();
        return;
    }

    const glm::vec3 target0 = cam.getTarget();
    const glm::vec3 fwd0 = target0 - cam.getPosition();
    glm::vec3 prevUp = cam.getUp();

    // A selected body face: look straight at it from its outward side and frame it.
    if (m_selection && m_document) {
        for (const SelectionEntry& e : m_selection->getSelection()) {
            if (e.type != SelectionType::Face || e.shape.IsNull() ||
                e.shape.ShapeType() != TopAbs_FACE) continue;
            const TopoDS_Face face = TopoDS::Face(e.shape);
            try {
                Bnd_Box bb;
                BRepBndLib::Add(face, bb);
                if (bb.IsVoid()) continue;
                double x0, y0, z0, x1, y1, z1;
                bb.Get(x0, y0, z0, x1, y1, z1);
                const glm::vec3 fmin((float)x0, (float)y0, (float)z0);
                const glm::vec3 fmax((float)x1, (float)y1, (float)z1);
                const glm::vec3 center = (fmin + fmax) * 0.5f;

                // BRepGProp_Face::Normal is already outward (orientation applied).
                BRepGProp_Face gpFace(face);
                double u1, u2, v1, v2;
                gpFace.Bounds(u1, u2, v1, v2);
                gp_Pnt p;
                gp_Vec nv;
                gpFace.Normal(0.5 * (u1 + u2), 0.5 * (v1 + v2), p, nv);
                if (nv.Magnitude() < 1e-9) continue;
                const glm::vec3 normal = glm::normalize(glm::vec3(
                    (float)nv.X(), (float)nv.Y(), (float)nv.Z()));

                // Up: keep the user's orientation (their up projected onto the
                // face; for a horizontal face, their forward instead), then land
                // it on the nearest 90 degrees of the face's own axes so the view
                // is square to the face rather than cocked at the old yaw.
                glm::vec3 up = prevUp - normal * glm::dot(prevUp, normal);
                if (glm::length(up) < 0.1f) {
                    up = fwd0 - normal * glm::dot(fwd0, normal);
                    if (glm::length(up) < 0.1f)
                        up = glm::cross(normal, glm::vec3(1, 0, 0));
                    if (glm::length(up) < 0.1f)
                        up = glm::cross(normal, glm::vec3(0, 0, 1));
                }
                up = glm::normalize(up);
                BRepAdaptor_Surface surf(face);
                if (surf.GetType() == GeomAbs_Plane) {
                    const gp_Ax3 ax = surf.Plane().Position();
                    const glm::vec3 fy((float)ax.YDirection().X(),
                                       (float)ax.YDirection().Y(),
                                       (float)ax.YDirection().Z());
                    glm::vec3 fx = glm::cross(fy, normal);
                    if (glm::length(fx) > 1e-4f) {
                        fx = glm::normalize(fx);
                        const float dY = glm::dot(up, fy), dX = glm::dot(up, fx);
                        up = (std::abs(dY) >= std::abs(dX)) ? (dY >= 0.0f ? fy : -fy)
                                                            : (dX >= 0.0f ? fx : -fx);
                    }
                }

                const float half = std::max(0.5f * glm::length(fmax - fmin) * 1.2f, 1.0f);
                // Stand off far enough to be clear of the part the face belongs to.
                float standoff = std::max(half * 4.0f, 10.0f);
                try {
                    Bnd_Box body;
                    BRepBndLib::Add(m_document->getBody(e.bodyId), body);
                    if (!body.IsVoid()) {
                        double a0, b0, c0, a1, b1, c1;
                        body.Get(a0, b0, c0, a1, b1, c1);
                        standoff = std::max(standoff,
                            (float)std::sqrt((a1 - a0) * (a1 - a0) + (b1 - b0) * (b1 - b0) +
                                             (c1 - c0) * (c1 - c0)));
                    }
                } catch (...) {}

                cam.setTarget(center);
                cam.setPosition(center + normal * standoff);
                cam.setUp(up);
                cam.setOrthoSize(half);
                cam.setOrthographic(true);
                return;
            } catch (...) {}
        }
    }

    // Nothing to face: the same view, without the perspective. The ortho box is
    // sized to what the perspective view showed at the target. A view that is
    // already nearly along an axis lands on it exactly.
    const float dist = std::max(glm::length(fwd0), 1e-3f);
    glm::vec3 dir = -fwd0 / dist;
    const float half = std::max(dist * std::tan(glm::radians(cam.getFov()) * 0.5f), 1e-3f);
    static const glm::vec3 kAxes[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    const float kSnapCos = std::cos(glm::radians(8.0f));
    for (const glm::vec3& ax : kAxes)
        if (glm::dot(dir, ax) > kSnapCos) { dir = ax; break; }
    glm::vec3 up = prevUp - dir * glm::dot(prevUp, dir);
    if (glm::length(up) < 0.1f) {
        up = fwd0 - dir * glm::dot(fwd0, dir);
        if (glm::length(up) < 0.1f) up = glm::cross(dir, glm::vec3(1, 0, 0));
    }
    cam.setPosition(target0 + dir * std::max(half * 4.0f, 10.0f));
    cam.setUp(glm::normalize(up));
    cam.setOrthoSize(half);
    cam.setOrthographic(true);
}

void Application::applyDisplayUnitChange(int unit) {
    // Clamp here too: Settings clamps on load, but the combo and any future
    // caller should not be able to hand the table an index it cannot serve.
    if (unit < 0 || unit >= materializr::kLengthUnitCount) unit = 0;
    // A text field mid-edit was showing the OLD unit; letting it commit after
    // the switch would interpret those digits in the NEW one. Drop the edit.
    // Guarded: settings are applied before the ImGui context exists.
    if (ImGui::GetCurrentContext()) ImGui::ClearActiveID();

    // ClearActiveID drops FOCUS, and the sketch dimension field only ever
    // grabs focus once per placement - m_sketchDimWasShown latches true on the
    // first frame and is cleared only on commit or on leaving placement. So
    // switching units mid-placement left that popup on screen with an input
    // nothing could type into, and no way to finish the shape by keyboard.
    // Whoever clears the active ID has to clear the latch that guards
    // re-focusing, or the two disagree about whether a field is live.
    //
    // The buffer goes too, and not just for tidiness: it still holds digits
    // meant as the OLD unit. Clearing the active ID stops THIS frame's commit,
    // but the characters survive, so clicking back into the field and pressing
    // Enter would commit them as the new unit - the exact misreading the
    // ClearActiveID above exists to prevent.
    m_sketchDimBuf[0] = '\0';
    m_sketchDimValue = 0.0f;
    m_sketchDimWasShown = false;   // re-seeds and re-grabs focus next frame

    // Carry the grid step's DISPLAYED NUMBER across, not its millimetres. The
    // step is the snap lattice and the visible grid, so leaving it at 1 mm
    // while the view frames 40 ft draws 12192 lines (the renderer fades them
    // to nothing: the grid vanishes) and offers a lattice 1/300th of a usable
    // one. Working "in feet" means a grid of one foot.
    //
    // Safe only because SketchTool::tolStep() now caps what POINTING
    // tolerances take from the step. Rescaling it while trim, pick, inference
    // and hover distances derived from it directly put the trim threshold at
    // 152 mm - see 0733a59, which reverted exactly that.
    const auto next = static_cast<materializr::LengthUnit>(unit);
    if (next != materializr::currentUnit() && m_sketchGridStep > 0.0f) {
        const double shownStep = materializr::toDisplay(m_sketchGridStep);
        materializr::setCurrentUnit(next);
        m_sketchGridStep = static_cast<float>(materializr::toMm(shownStep));
        if (m_toolbar)    m_toolbar->setGridStep(m_sketchGridStep);
        // NOT m_sketchTool->setGridStep here. renderViewport is the single
        // writer of the tool's snap lattice, because that lattice is the BASE
        // SCALED BY ZOOM and only the viewport knows the zoom. Pushing the raw
        // base from here would leave the cursor snapping to a lattice the grid
        // is not drawing until the next frame corrected it.
    } else {
        materializr::setCurrentUnit(next);
    }
    m_displayUnit = unit;
}

bool Application::prewarmMeshPool(std::function<std::vector<int>()> getCandidateIds,
                                   const char* progressLabel, const char* diagTag) {
#if defined(MZR_PARALLEL_MESH_SUPPORTED)
    float deflection, angularDeflection;
    meshQualityParams(deflection, angularDeflection);
    ParallelMeshOptions options;
#ifdef MZR_PARALLEL_MESH_TESTING
    if (m_parallelMeshTestSetup) m_parallelMeshTestSetup(options);
#endif
    std::vector<ParallelMeshJob> jobs;
    for (int id : getCandidateIds()) {
        if (id < 0 || !m_document->isBodyVisible(id)) continue;
        TopoDS_Shape shape;
        try { shape = m_document->getBody(id); } catch (...) { continue; }
        if (!m_shapeRenderer->isPreMeshed(shape, deflection, angularDeflection))
            jobs.push_back({id, shape});
    }
    DrawThrottle throttle;
    // parallelMesh() below has no mid-flight abort - once dispatched, a
    // job's tessellation runs to completion on its worker thread regardless
    // of Cancel. What Cancel actually controls is what the CALLER does with
    // the result: queueHeavyImport discards the imported bodies rather than
    // keeping them once this returns true - previously the
    // renderProgressFrame return value was simply discarded here, so Cancel
    // did nothing user-visible during this phase.
    //
    // Reusing m_progressCancelled (set by renderProgressFrame itself) rather
    // than a local flag, and NOT early-returning from onTick once it's set:
    // pumpStep's contract is poll-first-unconditionally, draw-only-if-
    // allowed (progressFrameWouldDraw already checks m_progressCancelled),
    // so the window keeps answering the compositor for the remainder of the
    // pool's work even after Cancel is clicked. An early return here on our
    // own tracked flag skipped that poll too - freezing event processing for
    // however long the (uninterruptible) meshing had left, worse than the
    // original bug.
    // Cancel on a card that asked for it (see m_meshProgressAbortable) stops the
    // pool between bodies rather than letting it grind through the batch.
    options.shouldStop = [this] {
        return m_pumpMeshProgress && m_meshProgressAbortable && m_progressCancelled;
    };
    options.onTick = [&](size_t done, size_t total) {
        if (!m_pumpMeshProgress) return;
        const float frac = parallelMeshFraction(done, total);
        pumpStep(throttle, progressFrameWouldDraw(frac),
                 [] { return DrawThrottle::clock::now(); },
                 [&] {
                     renderProgressFrame(frac, progressLabel);
                     return DrawThrottle::clock::now();
                 },
                 [&] { if (m_window) pollWindow(); });
    };
    const auto batch = parallelMesh(jobs, deflection, angularDeflection, options);
#ifdef MZR_PARALLEL_MESH_TESTING
    if (m_parallelMeshTestBeforeBookkeeping) m_parallelMeshTestBeforeBookkeeping(batch);
#endif
    const auto bookStart = std::chrono::steady_clock::now();
    size_t pooled = 0;
    for (size_t i = 0; i < jobs.size(); ++i) {
        if (batch.results[i].ok) {
            m_shapeRenderer->notePreMeshed(jobs[i].shape, deflection, angularDeflection);
            // Provisional: OFF under pool contention can over-predict the
            // in-frame cost. An adopted async result replaces this estimate.
            m_meshDispatch.meshedInFrame(jobs[i].bodyId, batch.results[i].millis);
            ++pooled;
        } else {
            m_shapeRenderer->forgetPreMeshed(jobs[i].shape);
            // Mirrors forgetPreMeshed: a failed job leaves nothing behind in
            // either cache that could bias a later decision for this body.
            m_meshDispatch.forget(jobs[i].bodyId);
        }
    }
#ifdef MZR_PARALLEL_MESH_TESTING
    if (m_parallelMeshTestAfterBookkeeping) m_parallelMeshTestAfterBookkeeping(batch);
#endif
    // fallback is 0 only when every job was pooled and succeeded; an empty
    // job list (nothing to mesh) is not a fallback and reports 0 too.
    const bool fellBack = !jobs.empty() &&
                         (batch.path == ParallelMeshPath::Sequential || pooled != jobs.size());
    std::fprintf(stderr, "[%s] jobs=%zu pooled=%zu fallback=%d reason=%s "
                         "poolMs=%.1f scanMs=%.1f bookMs=%.1f\n",
                 diagTag, jobs.size(), pooled, fellBack ? 1 : 0,
                 batch.reason, batch.poolMs, batch.scanMs,
                 std::chrono::duration<double, std::milli>(
                     std::chrono::steady_clock::now() - bookStart).count());
    return m_progressCancelled;
#else
    (void)getCandidateIds; (void)progressLabel; (void)diagTag;
    return false;
#endif
}

// Fillet / Chamfer on a FACE selection: the edges that run around it. Several
// faces count as one patch, so an edge two selected faces share (the seam
// between two halves of a split face) is inside the patch, not on its rim.
// Seam and degenerate edges of a curved face are not real edges to round.
// The rim edges are ADDED to the face selection, not swapped for it: the edge-op gesture
// reads the edges, while the face stays picked so the toolbar keeps showing the face's tools
// (an edge-only selection flipped it to the edge toolbar mid-operation, #196). Both stay
// selected if it is cancelled.
bool Application::selectEdgesAroundSelectedFaces() {
    if (!m_selection || !m_document) return false;
    int bodyId = -1;
    std::vector<TopoDS_Face> faces;
    for (const auto& e : m_selection->getSelection()) {
        if (e.type != SelectionType::Face || e.shape.IsNull() || e.bodyId < 0) continue;
        if (bodyId < 0) bodyId = e.bodyId;
        if (e.bodyId == bodyId) faces.push_back(TopoDS::Face(e.shape));
    }
    if (bodyId < 0 || faces.empty()) return false;

    TopTools_IndexedMapOfShape order;   // first-seen order, so the pick is stable
    std::map<int, int> uses;            // map index -> how many selected faces hold it
    for (const auto& f : faces) {
        TopTools_IndexedMapOfShape own;
        TopExp::MapShapes(f, TopAbs_EDGE, own);
        for (int i = 1; i <= own.Extent(); ++i) {
            const TopoDS_Edge ed = TopoDS::Edge(own(i));
            if (BRep_Tool::Degenerated(ed) || BRep_Tool::IsClosed(ed, f)) continue;
            ++uses[order.Add(ed)];
        }
    }
    std::vector<SelectionEntry> rim;
    for (int i = 1; i <= order.Extent(); ++i) {
        if (uses[i] != 1) continue;
        SelectionEntry ee;
        ee.type = SelectionType::Edge;
        ee.bodyId = bodyId;
        ee.shape = order(i);
        rim.push_back(ee);
    }
    if (rim.empty()) return false;
    for (const auto& ee : rim) m_selection->addToSelection(ee);
    return true;
}

void Application::frameSelection() {
    Bnd_Box bb;
    // Selection first.
    if (m_selection) {
        for (const auto& e : m_selection->getSelection()) {
            if (e.bodyId < 0) continue;
            try {
                const TopoDS_Shape& s = m_document->getBody(e.bodyId);
                if (!s.IsNull()) BRepBndLib::AddOptimal(s, bb,
                                                        Standard_False, Standard_False);
            } catch (...) {}
        }
    }
    // Fall back to all visible bodies.
    if (bb.IsVoid()) {
        for (int id : m_document->getAllBodyIds()) {
            if (!m_document->isBodyVisible(id)) continue;
            try {
                const TopoDS_Shape& s = m_document->getBody(id);
                if (!s.IsNull()) BRepBndLib::AddOptimal(s, bb,
                                                        Standard_False, Standard_False);
            } catch (...) {}
        }
    }
    if (!bb.IsVoid()) {
        Standard_Real x0,y0,z0,x1,y1,z1;
        bb.Get(x0,y0,z0,x1,y1,z1);
        m_viewport->getCamera().zoomToFit(
            glm::vec3((float)x0,(float)y0,(float)z0),
            glm::vec3((float)x1,(float)y1,(float)z1));
    }
}

bool Application::threadAxisCenter2d(int bodyId, const gp_Pln& pln,
                                     glm::vec2& out) const {
    if (!m_history) return false;
    // bodyId < 0 = "any threaded body": a sketch whose body link was severed
    // (saved with sourceBody=-1) still deserves its centre - among all
    // thread axes piercing the plane, the one closest to the plane origin
    // is the host (the sketch was created ON that face).
    const gp_Ax3& ax = pln.Position();
    const gp_Dir n = ax.Direction();
    bool found = false;
    float bestD = 1e30f;
    for (int i = 0; i <= m_history->currentStep(); ++i) {
        const Operation* s = m_history->getStep(i);
        if (!s || !s->isEnabled() || s->kind() != Operation::Kind::Thread) continue;
        const ThreadOp* th = dynamic_cast<const ThreadOp*>(s);
        if (!th) continue;
        if (bodyId >= 0 && th->getBodyId() != bodyId) continue;
        const gp_Ax2& tax = th->getAxis();
        if (std::abs(tax.Direction().Dot(n)) < 0.9999)
            continue; // the axis must pierce the plane squarely (caps)
        const double denom = gp_Vec(tax.Direction()).Dot(gp_Vec(n));
        if (std::abs(denom) < 1e-9) continue;
        const gp_Pnt& O = ax.Location();
        const gp_Pnt& A = tax.Location();
        const double t = gp_Vec(A, O).Dot(gp_Vec(n)) / denom;
        gp_Pnt p(A.X() + tax.Direction().X() * t,
                 A.Y() + tax.Direction().Y() * t,
                 A.Z() + tax.Direction().Z() * t);
        gp_Vec v(O, p);
        glm::vec2 c(static_cast<float>(v.Dot(gp_Vec(ax.XDirection()))),
                    static_cast<float>(v.Dot(gp_Vec(ax.YDirection()))));
        const float d = glm::length(c);
        if (!found || d < bestD) { found = true; bestD = d; out = c; }
        if (bodyId >= 0) break; // explicit body: first matching axis wins
    }
    return found;
}

void Application::beginPushPull() {
    cancelActiveIops();
    if (m_ppCtl.beginPushPull(iopContext()) || !m_selection) return;
    // Refused (the controller has already said why): when a sketch was the
    // target, show where its contour is open, as Extrude and Lathe do.
    for (const auto& e : m_selection->getSelection()) {
        if ((e.type == SelectionType::Sketch || e.type == SelectionType::SketchRegion) &&
            e.sketchId >= 0) {
            flagOpenEnds(e.sketchId);
            break;
        }
    }
}

void Application::refreshCoplanarReferences() {
    if (!m_activeSketch || !m_document) return;
    std::vector<TopoDS_Shape> bodies;
    for (int id : m_document->getAllBodyIds()) {
        if (!m_document->isBodyVisible(id)) continue;
        try { bodies.push_back(m_document->getBody(id)); } catch (...) {}
    }
    const auto st = materializr::addBodyPlaneReferences(*m_activeSketch, bodies);
    std::vector<std::shared_ptr<Sketch>> keep;   // hold them while their pointers are in use
    std::vector<const Sketch*> others;
    for (int sid : m_document->getAllSketchIds()) {
        if (sid == m_activeSketchId || !m_document->isSketchVisible(sid)) continue;
        if (auto sk = m_document->getSketch(sid)) { keep.push_back(sk); others.push_back(sk.get()); }
    }
    const auto ss = materializr::addSketchPlaneReferences(*m_activeSketch, others);
    if (materializr::isVerbose())
        std::fprintf(stderr, "[Sketch] plane references: bodies +%d pts +%d lines +%d circles%s%s; "
                             "sketches +%d pts +%d lines +%d circles\n",
                     st.points, st.lines, st.circles, st.crossSection ? " (cross-section)" : "",
                     st.skippedHeavy ? " (heavy body skipped)" : "", ss.points, ss.lines, ss.circles);
}

// Speed log helpers. The log decides what to write and when; these only
// gather the numbers it asks for. While the log is off, a frame costs a few
// bool tests and clock reads.

std::string Application::perfLogPath() const {
    // Same folder as settings.cfg, fixed name next to it: findable on a
    // tablet with no computer, and free of project data.
    std::string dir = SettingsIO::defaultPath();
    const size_t slash = dir.find_last_of("/\\");
    dir.resize(slash == std::string::npos ? 0 : slash + 1);
    return dir + "speed-log.txt";
}

bool Application::startPerfLog() {
    materializr::PerfDevice dev;
    dev.version = MATERIALIZR_VERSION;
#if defined(__ANDROID__)
    dev.platform = "Android";
#elif defined(MZ_IOS)
    dev.platform = "iOS";
#elif defined(_WIN32)
    dev.platform = "Windows";
#elif defined(__APPLE__)
    dev.platform = "macOS";
#elif defined(__linux__)
    dev.platform = "Linux";
#else
    dev.platform = "Unknown";
#endif
    // Both stay empty when the driver gives nothing.
    if (const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER)))
        dev.renderer = r;
    if (const char* g = reinterpret_cast<const char*>(glGetString(GL_VERSION)))
        dev.gl = g;
    dev.refreshHz = static_cast<double>(m_window->displayRefreshHz());
    // The folder is missing until the first settings save.
    const std::string path = perfLogPath();
    const std::filesystem::path dir = std::filesystem::path(path).parent_path();
    std::error_code ec;
    if (!dir.empty()) std::filesystem::create_directories(dir, ec);
    if (!m_perfLog.start(path, dev, platformTicksNs(), materializr::processMemory)) {
        showToast(materializr::tr("Couldn't start the speed log."));
        return false;
    }
    return true;
}

int Application::pollWindow(int waitMs) {
    const uint64_t start = platformTicksNs();
    const int level = m_window->pollEvents(waitMs);
    const uint64_t end = platformTicksNs();
    // A poll far longer than asked means the OS paused the app inside it
    // (Android never reports background, and it can happen in the middle of an
    // open): the time away is neither a frame nor work.
    if (end - start > static_cast<uint64_t>(waitMs + 1000) * 1000000ull)
        m_perfLog.interrupt(end);
    return level;
}

materializr::PerfActivity Application::perfActivity() {
    const glm::mat4 view = m_viewport->getCamera().getViewMatrix();
    const glm::mat4 proj = m_viewport->getCamera().getProjectionMatrix();
    const bool moved = view != m_perfView || proj != m_perfProj;
    m_perfView = view;   // store even when unchanged: next frame compares against it
    m_perfProj = proj;
    // The projection holds the aspect ratio, so a resize moves it too. That is
    // not the user moving the camera, and the frame pays for new framebuffers.
    const glm::ivec2 size(m_viewport->width(), m_viewport->height());
    const bool resized = size != m_perfViewSize;
    m_perfViewSize = size;
    if (resized) return materializr::PerfActivity::None;
    // The last step of an animation arrives after isAnimating() went false.
    const bool animating = m_viewport->getCamera().isAnimating();
    const bool wasAnimating = m_perfAnimating;
    m_perfAnimating = animating;
    if (moved && !animating && !wasAnimating)
        return materializr::PerfActivity::Camera;
    // Orbit inside a sketch counts as camera above; a press that began on
    // the canvas and is still down is the sketch drag a tablet user feels.
    if (m_inSketchMode && m_touchPressOnCanvas &&
        ImGui::IsMouseDown(ImGuiMouseButton_Left))
        return materializr::PerfActivity::Sketch;
    return materializr::PerfActivity::None;
}

materializr::PerfScene Application::perfScene() const {
    materializr::PerfScene sc;
    sc.viewW = m_viewport->width();
    sc.viewH = m_viewport->height();
    sc.msaa = m_viewport->samples();
    m_window->framebufferSize(sc.windowW, sc.windowH);
    static const char* kQuality[] = {"Low", "Medium", "High", "Ultra"};
    sc.meshQuality = kQuality[std::clamp(m_meshQuality, 0, 3)];
    sc.layout = imTouchLayout() ? "ImTouch" : (modernLayout() ? "Modern" : "Classic");
    if (m_document) sc.bodies = m_document->bodyCount();
    if (m_history) sc.steps = m_history->stepCount();
    return sc;
}

materializr::PerfState Application::perfState() const {
    materializr::PerfState st;
    st.session = m_perfSession;
    if (m_history) {
        st.revision = m_history->revision() - m_history->refusedRevisions();
        st.steps = m_history->stepCount();
        if (const auto* step = m_history->getStep(m_history->currentStep()))
            st.step = step->typeId();
    }
    st.toolActive = anyInteractivePreviewActive() || m_revolveActive || m_gizmoDragging;
    st.pending = m_meshesDirty || !m_dirtyBodyIds.empty() || m_meshDispatch.anyPending() ||
                 !m_threadRecuts.empty() || !m_deferredHeavy.empty() || m_threadComputing;
    return st;
}

void Application::run() {
    // A draft surviving from a previous session means it ended mid-sketch
    // (crash / kill / quit while drawing) - offer to restore on first frame.
    m_pendingSketchRecovery = materializr::hasSketchDraft();
    // A whole-project recovery snapshot surviving means the last session ended
    // unexpectedly with unsaved work - offer to restore that too.
    m_pendingProjectRecovery = materializr::hasProjectRecovery();
    if (materializr::isVerbose())
        std::fprintf(stderr,
                     "[Recovery] startup scan: pending=%d orphans=%d path=%s\n",
                     m_pendingProjectRecovery ? 1 : 0,
                     materializr::projectRecoveryOrphanCount(),
                     materializr::projectRecoveryRestorePath().c_str());

    // Opt-in perf instrumentation (MZR_PERF=1): once a second, report how many
    // frames we actually RENDERED vs how many loop iterations ran, plus which
    // "active work" state forced rendering. Lets us see e.g. "in-sketch idle =
    // 60 rendered/s" (a wasteful continuous-render state) vs "true idle = ~0".
    const bool kPerf = std::getenv("MZR_PERF") != nullptr;
    uint32_t perfLastMs = platformTicksMs();
    int perfRendered = 0, perfIters = 0;
    // Startup render-grace: keep drawing for the first few seconds regardless of
    // reported window focus, so the UI always appears after the loading screen
    // even if the WM is slow to hand the new window focus. See foreground below.
    const uint32_t runStartMs = platformTicksMs();

    // FRAME-LEVEL EXCEPTION FIREWALL.
    //
    // main() wraps app.run() in a catch that returns 1. On desktop that reads
    // as a crash; on Android it is far worse and far more confusing: SDL_main
    // returning makes SDLActivity finish itself, so the window simply vanishes
    // with NO signal, NO tombstone and NO ANR - Android logs it as
    // "app-request". It looks exactly like a crash and is impossible to
    // diagnose from the outside. One real instance: tapping Apply Changes on a
    // recovery-restored project let a std::runtime_error("Body not found: 1")
    // out of a stale body lookup, and the app quietly exited with the user's
    // unsaved work.
    //
    // Document::getBody and friends throw on a missing id, and stale ids
    // outlive a replay in more places than can be audited once and trusted
    // (refreshAllEdgeOpFaces already carries a comment about this same throw
    // aborting the app on load). So: one escaped exception costs a FRAME, not
    // the session. The loop re-enters and the user gets a toast.
    //
    // The catch is not a licence to ignore these - it logs to stderr (logcat on
    // Android), which is how the caller gets found. Anything appearing here is
    // a bug to fix at its source.
    for (;;) {
      try {
        while (true) {
        m_perfLoopStart = platformTicksNs();   // speed log: start of this pass
        // Main-loop stall watchdog: a gap of seconds between iterations IS
        // the "not responding" freeze - print it so the journal names the
        // stall instead of us guessing which subsystem blocked.
        {
            static uint32_t lastIterMs = 0;
            const uint32_t nowMs = platformTicksMs();
            if (lastIterMs != 0 && nowMs - lastIterMs > 1000) {
                // A heavy task deliberately owns the loop for as long as it
                // takes; that is not the freeze this watchdog hunts for, as
                // long as it kept answering the compositor. Say which one it
                // was, or the loading of a big project reads as the bug.
                if (m_heavyRanThisIter)
                    std::fprintf(stderr, "[Perf] heavy task held the loop %.2fs "
                                 "(%d UI pumps, %d frames, worst gap %.2fs)\n",
                                 (nowMs - lastIterMs) / 1000.0,
                                 m_heavyPumps, m_heavyDraws,
                                 m_heavyWorstGapMs / 1000.0);
                else
                    std::fprintf(stderr, "[Perf] main loop stalled %.2fs\n",
                                 (nowMs - lastIterMs) / 1000.0);
            }
            m_heavyRanThisIter = false;
            lastIterMs = nowMs;
        }
        // Apply/discard any landed async thread re-cuts before this frame.
        pollThreadRecuts();
        // Land a finished off-thread preview (push/pull, or a snapshot-body op
        // that went async), or relaunch it; also reaps abandoned jobs, so it
        // runs whether or not a gesture is active.
        {
            IopContext ictx = iopContext();
            for (auto* c : m_iops) c->pollPreview(ictx);
        }
        prewarmSketchRegions();

        // True while any interactive tool or animation is in flight and needs
        // continuous rendering even with no user input.
        auto hasActiveWork = [&]() -> bool {
            // Always-on: self-completing work that needs frames to FINISH -
            // a pending heavy task to run, a toast that must tick down and clear
            // (regressed once as "toast never clears"), a modal popup, or an
            // extension tool that may animate on its own.
            if (!m_deferredHeavy.empty() || m_showUpdatePopup || !m_toastText.empty())
                return true;
            if (m_viewport && m_viewport->getCamera().isAnimating())
                return true;                         // camera glide needs its frames
            if (!m_threadRecuts.empty()) return true; // async re-cut in flight
            if (m_railOrder.animating()) return true; // tool rail still sliding into place
            if (m_pillSlide.animating()) return true; // Modern tab pills still sliding
            // A tool dialog that has just opened is still being lined up on its spot.
            if (ImGui::GetFrameCount() <= materializr::toolDialogHost().lastSettleFrame + 1)
                return true;
            if (m_meshDispatch.anyPending()) return true; // off-thread mesh in flight: land it when it finishes
            for (auto* c : m_iops)
                if (c->previewPending()) return true; // off-thread preview in flight
            // A rebuild is waiting for a frame (a landed worker result marked
            // its body dirty): render it rather than idle on the stale mesh.
            if (m_meshesDirty || !m_dirtyBodyIds.empty()) return true;
            if (PluginRegistry::instance().activeTool()) return true;
            // Interactive manipulation states (sketch + every live preview/op)
            // are INPUT-driven: they only need continuous frames while the user
            // is acting on them. Render for a short grace window after the last
            // input (m_interactiveGraceUntil, refreshed on any event below), then
            // idle - the preview stays on screen, frozen, and wakes instantly on
            // the next drag/keypress. The grace also covers the ~0.3s sketch
            // hover-dwell charge. Previously each of these pinned a flat 60fps
            // the whole time it was open (e.g. a push/pull left mid-edit) -
            // wasteful on the iGPU, a battery/thermal sink on mobile.
            bool interactive =
                m_inSketchMode || m_ppCtl.active() || m_gizmoDragging ||
                m_edgeCtl.active() || m_moveFaceCtl.active() ||
                m_revolveActive;
            if (!interactive)
                for (auto* c : m_iops) if (c && c->active()) { interactive = true; break; }
            if (interactive && platformTicksMs() / 1000.0 < m_interactiveGraceUntil)
                return true;
            return false;
        };

        ++perfIters;
        if (kPerf) {
            uint32_t nowMs = platformTicksMs();
            if (nowMs - perfLastMs >= 1000) {
                std::string st;
                if (m_inSketchMode)            st += "sketch ";
                if (m_ppCtl.active())          st += "pushpull ";
                if (m_gizmoDragging)           st += "gizmo ";
                if (m_edgeCtl.active())            st += "edgeop ";
                if (m_moveFaceCtl.active())       st += "moveface ";
                if (m_revolveActive)           st += "revolve ";
                if (!m_deferredHeavy.empty())  st += "heavy ";
                if (!m_toastText.empty())      st += "toast ";
                if (m_showUpdatePopup)         st += "update ";
                bool iop = false;
                for (auto* c : m_iops) if (c && c->active()) iop = true;
                if (iop)                       st += "iop ";
                if (PluginRegistry::instance().activeTool()) st += "tool ";
                if (st.empty())                st = "(idle)";
                std::fprintf(stderr,
                    "[perf] rendered=%d/s iters=%d/s wake=%d state=%s\n",
                    perfRendered, perfIters, m_wakeFrames, st.c_str());
                perfRendered = 0; perfIters = 0; perfLastMs = nowMs;
            }
        }

        // Suspend rendering entirely while backgrounded (not the focused window,
        // or minimized): a backgrounded GL app still composited at 60fps is what
        // makes the whole desktop's cursor lag on a shared GPU, and it's pure
        // waste on mobile. Autosave + deferred tasks below still run; FOCUS_GAINED
        // is a significant event so we repaint instantly on return.
        // Force continuous rendering for a short grace right after launch so the
        // splash→UI handoff ALWAYS completes on its own. At a fresh idle startup
        // there's no input event (m_wakeFrames == 0) and no active work, so the
        // idle-skip below would otherwise leave the first real UI frame undrawn
        // behind the loading screen until the user clicks or moves the mouse.
        // This is a hard override of BOTH the focus gate and the idle-skip - the
        // earlier "foreground for 3 s" only neutralised the focus term, leaving
        // the idle term to still skip (the splash-hang regression).
        const bool launchGrace = (platformTicksMs() - runStartMs < 3000u);
#if defined(MZ_IOS)
        // iOS: the OS pauses a backgrounded app too, but there is a window
        // around WILLENTERBACKGROUND where GL calls get the app terminated by
        // the watchdog. Hard-stop rendering while UIKit says we are backgrounded
        // (the 500 ms event-wait below keeps the loop cheap until suspension).
        const bool foreground = !materializr::iosInBackground();
#elif defined(MZ_MOBILE)
        // Android exemption: the OS already pauses the activity (and SDL the GL
        // surface) when backgrounded, so the gate buys nothing here - and
        // SDL_WINDOW_INPUT_FOCUS isn't set until the first touch, so gating on it
        // froze the startup splash→UI handoff until the user tapped the screen.
        const bool foreground = true;
#else
        // Desktop: respect window focus to suspend when backgrounded.
        const bool foreground = m_window->isForeground() || launchGrace;
#endif

        // Frame pacing. Active (recent input / live work): no wait - render at
        // vsync rate. Idle in the FOREGROUND: render at a low FLOOR rate
        // instead of stopping. The old hard 0 fps idle made every first tap
        // pay a wake-up round trip and left system-side effects (the iOS
        // soft-keyboard raise, whose request we can only issue at the end of
        // a rendered frame) stranded between bursts - on the tablet the
        // keyboard prompt felt seconds late no matter what counted as "active
        // work". A ~15 fps floor keeps the first tap, the keyboard, and every
        // overlay live at a quarter of the full-rate GPU cost; the wait still
        // returns EARLY on any event, so activity ramps to full rate with no
        // added latency. Backgrounded (desktop) still parks completely in
        // 500 ms waits. During the launch grace we never block - keep frames
        // flowing for the splash→UI handoff.
        constexpr int kIdleFloorMs = 66;   // idle frame interval ≈ 15 fps
        int waitMs = 0;
        if (!launchGrace && !foreground)
            waitMs = 500;
        else if (!launchGrace && m_wakeFrames == 0 && !hasActiveWork())
            waitMs = kIdleFloorMs;
        const uint64_t perfPollStart = platformTicksNs();
        int eventLevel = pollWindow(waitMs);
        const uint64_t perfPollEnd = platformTicksNs();
        {
            // Files dropped on the window. Drained only here (not in the
            // nested progress-window pumps, which also call pollEvents) so an
            // import never starts from inside another import's frame pump.
            // They wait until queued work is done. At startup that is the tabs of the
            // last session: a project opened before or among them ended up behind them,
            // or in a tab that was then filled with another project.
            if (m_deferredHeavy.empty()) {
                auto dropped = m_window->takeDroppedFiles();
                if (!dropped.empty()) handleDroppedFiles(dropped);
            }
        }
        // Start of this iteration's frame budget - read by the frame-rate cap
        // at the bottom of the loop (measured after the event wait so the
        // idle floor's own sleep doesn't count against the budget).
        const uint32_t frameLoopStartMs = platformTicksMs();
#if !defined(MZ_MOBILE) || defined(__ANDROID__)
        const uint64_t frameLoopStartNs = platformTicksNs();   // Android paces to the display too
#endif
        // Significant events (click, key, scroll, resize, focus): 5 frames.
        // Trivial events (mouse motion, expose): 25 frames - at 60 fps that is
        // ~416 ms, enough for ImGui's default 300 ms hover-tooltip delay to fire
        // AFTER the cursor stops moving. Without this extra tail, the tooltip
        // timer freezes the moment we stop rendering (ImGui time only advances
        // inside NewFrame). The idle timeout (eventLevel == 0) is not a trigger:
        // we skip rendering until a real event or active work wakes us.
        if (eventLevel >= 2)
            m_wakeFrames = 5;
        else if (eventLevel == 1)
            m_wakeFrames = std::max(m_wakeFrames, 25);

#if defined(MZ_MOBILE)
        // Multi-finger tap gestures (Android/iOS): two-finger tap = undo,
        // three-finger tap = redo. Same guards as the Edit menu; both flags
        // are consumed every frame so a blocked tap can't fire later.
        {
            const bool undoTap = m_window->consumeUndoTap();
            const bool redoTap = m_window->consumeRedoTap();
            if (!anyInteractivePreviewActive()) {
                if (undoTap && m_history->canUndo()) {
                    undoWithCascade();
                    m_wakeFrames = std::max(m_wakeFrames, 5);
                } else if (redoTap && m_history->canRedo()) {
                    redoWithCascade();
                    m_wakeFrames = std::max(m_wakeFrames, 5);
                }
            }
        }
#endif

        // Any input refreshes the interactive-state render grace (see
        // hasActiveWork): keep rendering for kGraceSec after the last event,
        // then drop to the idle floor rate. 1s comfortably covers the ~0.3s
        // sketch hover-dwell charge; rendering ramps back to full rate
        // instantly on the next event.
        if (eventLevel > 0) {
            constexpr double kGraceSec = 1.0;
            m_interactiveGraceUntil = platformTicksMs() / 1000.0 + kGraceSec;
        }

        // Last frame's GL (driver/ImGui render) can leave the SSE FPU in
        // flush-to-zero / denormals-are-zero mode, which makes OCCT geometry -
        // including SVG import tessellation and wire-building done mid-frame -
        // come out subtly different run to run (a different region degenerates
        // into an uncuttable sliver each re-import). Put the FPU back to OCCT's
        // expected mode at the top of EVERY frame so all geometry is stable.
        resetFpuForOcct();

        // Run a heavy op deferred from last frame's commit HERE, between frames,
        // so its progress reporter (renderProgressFrame) can pump its own frames
        // without nesting ImGui frames.
        // Taken out of the queue BEFORE it runs: a task that throws must not
        // take the ones queued behind it down with it.
        if (auto task = m_deferredHeavy.takeNext()) {
            // Arm the UI keep-alive for the duration of the task, and ONLY for
            // that duration. Between frames is the one place where repainting
            // from deep inside an op is safe (no ImGui frame is in flight), and
            // scoping it here is what lets the same ops call uiKeepAlive() from
            // an OCCT callback during a live drag preview and get a harmless
            // no-op. See core/UiKeepAlive.h.
            // A new task starts uncancelled. The latch is otherwise only
            // cleared by a reporter call with fraction==0, and this block
            // starts indeterminate (-1), so one Cancel used to silence the
            // progress window for every heavy task afterwards.
            m_progressCancelled = false;
            m_heavyProgressFrac = -1.0f;
            m_heavyProgressLabel.clear();
            m_heavyPumps = m_heavyDraws = m_heavyWorstGapMs = 0;
            m_nextHeavyDraw = m_lastHeavyPump = std::chrono::steady_clock::now();
            // Disarmed on EVERY exit. The task can throw out to the frame-level
            // firewall, and a keep-alive left armed would repaint from deep
            // inside every later operation - the exact thing scoping it here
            // is meant to prevent.
            struct KeepAliveGuard {
                ~KeepAliveGuard() { materializr::setUiKeepAlive(nullptr); }
            } keepAliveGuard;
            materializr::setUiKeepAlive([this]() {
                using clock = std::chrono::steady_clock;
                ++m_heavyPumps;
                noteHeavyPumpGap();
                // Pump FIRST and unconditionally. This is the part that keeps
                // the compositor's ping answered, it touches no GL, and it must
                // not be hostage to the draw below -- which is throttled, and
                // which renderProgressFrame skips entirely once the cancel
                // latch is set.
                if (m_window) pollWindow();

                const auto now = clock::now();
                if (now < m_nextHeavyDraw) return;
                // No bookkeeping for a frame that was refused: while a frame
                // is already open the reporter paints nothing, and counting it
                // both inflates the draw count and applies the backoff below
                // to a cost that was never paid.
                if (m_imguiFrameOpen) return;
                renderProgressFrame(m_heavyProgressFrac,
                                    m_heavyProgressLabel.c_str());
                ++m_heavyDraws;
                // Back off from the draw's OWN cost, so a cheap frame animates
                // smoothly and an expensive one (see m_nextHeavyDraw) can never
                // eat more than a fifth of the wall clock.
                const auto after = clock::now();
                const auto cost = after - now;
                m_nextHeavyDraw = after + std::max(
                    std::chrono::duration_cast<clock::duration>(
                        std::chrono::milliseconds(200)), cost * 4);
            });
            task();                // keepAliveGuard disarms on every exit
            m_progressBackdropValid = false;   // stale once the task is done
            noteHeavyPumpGap();   // close the books on the tail of the task
            m_heavyRanThisIter = true;   // the watchdog reads this next time round
            m_wakeFrames = 5; // task finished - repaint the result
        }

        // Apply the launch-time update check once its worker finishes - never
        // block waiting for it.
        if (m_updateCheckFuture.valid() &&
            m_updateCheckFuture.wait_for(std::chrono::seconds(0)) ==
                std::future_status::ready) {
            auto r = m_updateCheckFuture.get();
            if (r.ok && r.updateAvailable) {
                m_updateCurrent    = r.current;
                m_updateLatest     = r.latest;
                m_updateAvailable  = true;
                m_updateReleaseUrl = r.releasePageUrl;
                m_updateMessage    = "";
                m_updateChecked    = true;
                m_showUpdatePopup  = true;
                m_wakeFrames = 5;
            }
        }

        // Keep the in-progress sketch crash-recoverable.
        writeSketchDraftIfDue();
        // Keep the whole committed project crash/hang-recoverable (incl. unsaved).
        writeProjectRecoveryIfDue();

        // The save-prompt's Don't Save / post-save-success path sets this flag
        // directly. Check it every frame so we exit without requiring the user
        // to click the X a second time.
        if (m_confirmedClose) break;

        // Intercept window-close requests: if there are unsaved changes, show
        // the prompt and cancel the close until the user picks Save/Don't Save.
        if (m_window->shouldClose()) {
            requestClose();
            if (m_confirmedClose) break;
        }

        // Periodic autosave (opt-in: Settings > General, off by default; the
        // on-close save in Application::closeProject is separate). A timer
        // save is a full-fidelity saveProjectQuick() on the main thread, which
        // stalled the UI for seconds on projects with long histories (why the
        // timer was removed 2026-09-12), so it is now opt-in and holds off
        // whenever a save could hurt or be disruptive. MUST run before the
        // idle short-circuit below, and uses the platform wall clock: the
        // ImGui clock is frozen while we aren't rendering. Only for projects
        // already on disk with pending changes; measured from the last save.
        if (m_autosavePeriodic && !m_currentProjectPath.empty()) {
            const double now = platformTicksNs() / 1e9;
            if (!isDirty()) {
                m_lastAutosaveTime = now;
            } else if (now - m_lastAutosaveTime >= m_autosaveIntervalMin * 60.0) {
                // Below the history tip a save would silently truncate the redo
                // tail; mid-tool/sketch a save would cancel or serialize a live
                // preview. Hold off and retry each frame until the user is clear.
                const bool hold = (m_history && m_history->canRedo()) ||
                                  anyInteractivePreviewActive() || m_inSketchMode ||
                                  m_edgeCtl.active();
                if (!hold) {
                    try { saveProjectQuick(); }
                    catch (...) {
                        std::fprintf(stderr, "[Autosave] failed - skipped\n");
                    }
                    m_lastAutosaveTime = now;
                }
            }
        } else {
            m_lastAutosaveTime = platformTicksNs() / 1e9;
        }

        // Only a BACKGROUNDED window skips rendering now - foreground idle
        // renders at the floor rate above (see kIdleFloorMs; the old idle
        // skip is what made first-taps and the mobile keyboard feel dead).
        if (!launchGrace && !foreground) { m_perfLog.interrupt(platformTicksNs()); continue; }
        if (m_wakeFrames > 0) m_wakeFrames--;
        ++perfRendered;   // passed the idle skip → this iteration renders a frame

        // Speed log probe: empty the queue before beginFrame so the work
        // after it is processor time, and finish again at workEnd to see
        // what the graphics chip still owes. After the background continue:
        // iOS can stop an app that uses the GPU in the background.
        bool perfProbed = false;
        uint64_t perfProbeReady = 0;
        if (m_perfLog.wantProbe()) {
            glFinish();
            perfProbed = true;
            perfProbeReady = platformTicksNs();
        }

        beginFrame();
        // With the modern/im-touch layouts on, the touch theme wraps the WHOLE
        // frame so every dialog / interactive-op popup matches the shell look
        // (rounded, padded, dark) instead of the classic desktop style. Latched
        // once per frame: the layout can flip mid-frame (Settings dropdown) and
        // the pop below must match this push, not the new value.
        const bool frameTouchTheme = !classicLayout();
        // Palette follows ThemeManager (View → Theme / Settings → Appearance)
        // so the modern/im-touch layouts have a live light mode like classic.
        touchui::setLightMode(m_themeManager &&
                              m_themeManager->getTheme() == Theme::Light);
        // im-touch wears crisp 4 px corners kit-wide; the modern layout keeps
        // the soft rounded look (each widget's own default).
        touchui::setCornerRadius(imTouchLayout() ? 4.0f : -1.0f);
        if (frameTouchTheme) touchui::pushChrome();
        // Always submit the dockspace host - under every layout. ImGui only
        // keeps a dock node alive while its DockSpace() is submitted each frame;
        // skipping it (the old else-only path) dropped the classic nodes, so on
        // switch-BACK the panels returned FLOATING at their last spot instead of
        // docked. The viewport then spanned the full width UNDER them, drawing
        // the ViewCube behind the panel. Kept alive here, the layout restores
        // exactly. In modern/im-touch the host sits behind the shell + pinned
        // viewport (NoBringToFrontOnFocus) and its panels aren't submitted, so
        // it's invisible - it only preserves the node tree.
        renderDockspace();
        // Synced unconditionally, once per frame, before any layout reads it -
        // ItemsPanel's Delete/Edit-Sketch/Combine gating on the sketch being
        // drawn must never see a stale value from a frame where the panel (or
        // a different layout) didn't render.
        if (m_itemsPanel) {
            m_itemsPanel->setActiveSketchContext(m_inSketchMode, m_activeSketchId);
            m_itemsPanel->setMultiSelectArmed(m_multiSelectToggle);
        }
        // Same reasoning while an interactive op is open: every route in the
        // panels and the toolbar that changes steps or items stays locked.
        // Set before the layout switch below, so all layouts use it.
        {
            const bool histLocked = anyInteractivePreviewActive();
            m_historyPanel->setHistoryLocked(histLocked);
            m_propertiesPanel->setHistoryLocked(histLocked);
            if (m_itemsPanel) m_itemsPanel->setHistoryLocked(histLocked);
            if (m_toolbar) m_toolbar->setHistoryLocked(histLocked);
        }
        // Per-layout chrome (src/app/layout/<name>/). A new layout gets a case
        // here; everything below this dispatch is layout-agnostic or gated on
        // the layout helpers. While the landing page is up the modern and
        // im-touch shells stand down completely (their floating chrome would
        // draw over the page); classic keeps its menu bar - the one piece of
        // chrome that is useful above the page - and drops the rest below.
        // No floating chrome until a layout says otherwise. Reset HERE, in the
        // one place every layout passes through, rather than in each layout's
        // else-branch - a third layout that forgot would inherit im-touch's
        // inset from the frame before the user switched.
        materializr::viewportTopChromeBottom() = 0.0f;
        switch (m_uiLayout) {
            case UiLayout::Classic: renderMenuBar();        break;
            case UiLayout::Modern:
                if (!landingPageUp()) renderModernLayout();
                break;
            case UiLayout::ImTouch:
                if (!landingPageUp()) renderImTouchLayout();
                break;
        }
        renderSmallScreenWarning();
        renderSketchExportDialog();

        if (m_renderersReady) {
            renderViewport();
            // Modern's panel pop-in/out edge tabs go on top of the viewport.
            if (m_uiLayout == UiLayout::Modern) renderModernEdgeTabs();
            // Modern and im-touch: keep the floating buttons above the viewport.
            if (!classicLayout()) materializr::keepViewportAtBack();

            saveRememberedUiStateIfChanged();
            m_toolbar->setGridStep(m_sketchGridStep);
            m_toolbar->setSnapToGrid(m_snapToGrid);
            m_toolbar->setCameraOrtho(m_viewport->getCamera().isOrthographic());
            // "Edit Diameter" button only appears when the picked face is a
            // cylinder on a solid-cylinder or tube body. Detection populates
            // m_resizeCyl* fields as a side effect - we throw the result away
            // here, those are only used by the actual begin path (which
            // re-runs the detection itself when the button is pressed).
            //
            // Both this detection (OCCT surface queries + a whole-body face
            // walk for edge picks) and the frozen-round scan below (surface
            // query + an ownsFace() history walk) used to run EVERY rendered
            // frame while a face was selected - the normal working state.
            // They only depend on the selection and the history, so memoize
            // on those revisions and recompute only when one changes.
            {
                static unsigned s_selRev = ~0u, s_histRev = ~0u;
                static bool s_resizeActive = false;
                static bool s_canEditDiameter = false;
                static bool s_frozenRound = false;
                static bool s_selSketchAttached = false;
                static bool s_selFacePlanar = false;
                static bool s_selFaceIsHoleWall = false;
                static bool s_selEdgeIsHoleRim = false;
                // Tab switches swap in a DIFFERENT SelectionManager/History
                // whose revision counters can coincide with the memoized ones
                // (they all start at 0) - key the memo on the session too.
                static size_t s_memoSession = ~size_t(0);
                if (s_memoSession != m_activeSession) {
                    s_memoSession = m_activeSession;
                    s_selRev = ~0u;
                    s_histRev = ~0u;
                }
                const unsigned selRev  = m_selection->revision();
                const unsigned histRev = m_history->revision();
                if (selRev != s_selRev || histRev != s_histRev ||
                    m_resizeCylCtl.active() != s_resizeActive) {
                    s_selRev = selRev;
                    s_histRev = histRev;
                    s_resizeActive = m_resizeCylCtl.active();
                    s_canEditDiameter = !m_resizeCylCtl.active() &&
                                        detectCylindricalResizeCandidate().ok;
                    // "Frozen round" hint: a selected fillet-shaped face
                    // (cylinder / torus) that NO enabled op owns reloaded as
                    // baked geometry - there's no editable FilletOp behind it.
                    // The toolbar surfaces a one-liner pointing at Repair
                    // Geometry. A FULL 2π cylinder is a hole / pin (Edit
                    // Diameter handles it), not a round, so it's excluded.
                    s_frozenRound = false;
                    s_selFacePlanar = false;
                    s_selFaceIsHoleWall = false;
                    TopoDS_Shape pf;
                    int pfBody = -1;
                    for (const auto& e : m_selection->getSelection())
                        if (e.type == SelectionType::Face && !e.shape.IsNull()) {
                            pf = e.shape; pfBody = e.bodyId; break;
                        }
                    if (!pf.IsNull() && pf.ShapeType() == TopAbs_FACE) {
                        try {
                            TopoDS_Face f = TopoDS::Face(pf);
                            s_selFacePlanar = faceIsPlanar(f);  // gates Push (#28)
                            // A round hole's WALL: #28 hides Move on curved
                            // faces, so a full-cylinder bore could never be
                            // moved by clicking its inside - probe buildVoid,
                            // and offer whole-hole Move when it recognizes one.
                            // (A square hole's walls are planar, so they reach
                            // the same slide through the ordinary Move gate.)
                            if (!s_selFacePlanar && pfBody >= 0) {
                                TopoDS_Shape v; gp_Vec n; bool pocket = false;
                                s_selFaceIsHoleWall = MoveHoleOp::buildVoid(
                                    m_document->getBody(pfBody), f, v, n, pocket);
                            }
                            Handle(Geom_Surface) s = BRep_Tool::Surface(f);
                            bool round = false;
                            if (!s.IsNull()) {
                                if (s->IsKind(STANDARD_TYPE(Geom_ToroidalSurface))) {
                                    round = true; // curved-edge fillet
                                } else if (s->IsKind(STANDARD_TYPE(Geom_CylindricalSurface))) {
                                    double u1, u2, v1, v2;
                                    BRepTools::UVBounds(f, u1, u2, v1, v2);
                                    round = (u2 - u1) < 2.0 * M_PI - 0.05; // partial = fillet
                                }
                            }
                            if (round) {
                                s_frozenRound = true; // assume frozen until an op claims it
                                for (const auto& op : m_history->operations())
                                    if (op && op->isEnabled() && op->ownsFace(pf) &&
                                        (op->kind() == Operation::Kind::Fillet ||
                                         op->kind() == Operation::Kind::Chamfer)) {
                                        s_frozenRound = false;
                                        break;
                                    }
                            }
                        } catch (...) {}
                    }
                    // Sketch attachment gate: is any selected sketch / region
                    // still driving a body? Push/Pull is offered for those (it
                    // edits the host body); a standalone sketch offers Extrude
                    // instead (a new body). A detached sketch counts as
                    // standalone - it was deliberately unlinked (issue #21).
                    // Do the selected edges form one hole's rim? Only then
                    // does Move mean anything for an edge selection. In the
                    // memo because classifyRimEdges walks the body and probes
                    // buildVoid - per-frame it burned time and (pre-verbose-
                    // gate) flooded the journal with refusals.
                    s_selEdgeIsHoleRim = false;
                    {
                        std::vector<TopoDS_Edge> picked;
                        int edgeBody = -1;
                        for (const auto& e : m_selection->getSelection()) {
                            if (e.type != SelectionType::Edge || e.shape.IsNull()) continue;
                            if (edgeBody >= 0 && e.bodyId != edgeBody) { picked.clear(); break; }
                            edgeBody = e.bodyId;
                            picked.push_back(TopoDS::Edge(e.shape));
                        }
                        if (!picked.empty() && edgeBody >= 0) {
                            try {
                                s_selEdgeIsHoleRim = MoveHoleOp::classifyRimEdges(
                                          m_document->getBody(edgeBody), picked).ok;
                            } catch (...) {}
                        }
                    }
                    s_selSketchAttached = false;
                    for (const auto& e : m_selection->getSelection()) {
                        if ((e.type == SelectionType::Sketch ||
                             e.type == SelectionType::SketchRegion) &&
                            e.sketchId >= 0) {
                            auto sk = m_document->getSketch(e.sketchId);
                            // ...and the host must still EXIST. Attachment is
                            // an either/or here (attached => Push/Pull, else
                            // Extrude), so a stale id offered the one tool that
                            // cannot work and hid the one that can - delete a
                            // sketch's body and it still claimed to be attached.
                            if (sk && sk->getSourceBody() >= 0 &&
                                !sk->isDetachedFromBody() &&
                                bodyExists(sk->getSourceBody())) {
                                s_selSketchAttached = true;
                                break;
                            }
                        }
                    }
                }
                m_toolbar->setCanEditDiameter(s_canEditDiameter);
                m_toolbar->setSelFacePlanar(s_selFacePlanar);
                m_toolbar->setSelFaceIsHoleWall(s_selFaceIsHoleWall);
                m_toolbar->setSelEdgeIsHoleRim(s_selEdgeIsHoleRim);
                m_toolbar->setSelectedFaceFrozenRound(s_frozenRound);
                m_toolbar->setSelectedSketchAttached(s_selSketchAttached);
            }
            m_toolbar->setShowTooltips(m_showToolbarTooltips);
            // Mirror the live inference level (Full/Reduced/Off) so the sketch
            // toolbar button shows the current state. Int to keep Toolbar free
            // of a SketchTool.h dependency (matches setActiveSketchMode).
            m_toolbar->setInferenceLevel(m_inSketchMode && m_sketchTool
                ? static_cast<int>(m_sketchTool->getInferenceLevel()) : 0);
            // Mirror the live rect/circle draw-origin so the per-tool toggle
            // button shows the current mode.
            if (m_inSketchMode && m_sketchTool) {
                m_toolbar->setRectMode(static_cast<int>(m_sketchTool->getRectMode()));
                m_toolbar->setCircleMode(static_cast<int>(m_sketchTool->getCircleMode()));
            }
            m_toolbar->setConstructionDraw(m_inSketchMode && m_sketchTool &&
                                           m_sketchTool->getConstructionDraw());
            // Per-frame hide/show of the toolbar's inference cycle button.
            // Users who set the level once in Settings can declutter the
            // sketch toolbar; default is on (the live toggle is visible).
            m_toolbar->setShowInferenceToggle(m_showInferenceToolbarToggle);
            // Pass the active sketch tool mode so the matching button gets
            // a highlight border - disambiguates which tool is currently in
            // use (Line vs Circle vs etc.) when in sketch mode.
            m_toolbar->setActiveSketchMode(m_inSketchMode && m_sketchTool
                ? static_cast<int>(m_sketchTool->getMode()) : 0);
            // Drive the Constraints section: it only appears when sketch
            // elements are actually selected, and only shows buttons that
            // match the selection arity.
            if (m_inSketchMode && m_sketchTool) {
                m_toolbar->setSketchSelectionCounts(
                    static_cast<int>(m_sketchTool->getSelectedPoints().size()),
                    static_cast<int>(m_sketchTool->getSelectedLines().size()),
                    static_cast<int>(m_sketchTool->getSelectedCircles().size()),
                    static_cast<int>(m_sketchTool->getSelectedArcs().size()));
            } else {
                m_toolbar->setSketchSelectionCounts(0, 0, 0, 0);
            }
            // Solver-state badge. Only meaningful when in sketch mode AND
            // there are constraints to evaluate; otherwise hide the badge.
            if (m_inSketchMode && m_activeSketch && m_sketchSolver &&
                !m_activeSketch->getConstraints().empty()) {
                m_toolbar->setSketchSolverState(static_cast<int>(m_sketchSolver->getState()));
                m_toolbar->setSketchSolverDof(m_sketchSolver->degreesOfFreedom());
            } else {
                m_toolbar->setSketchSolverState(-1);
                m_toolbar->setSketchSolverDof(0);
            }
            // The Tools palette is the LEFT docked column; it collapses with the
            // left edge handle (or Hide Panels). All the setters above are
            // harmless no-ops on an unsubmitted window.
            ToolAction action = ToolAction::None;
            if (classicLayout() && !landingPageUp() && !m_leftPanelHidden &&
                m_showTools) {
                action = m_toolbar->render();
                m_sketchGridStep = m_toolbar->getGridStep();
                m_snapToGrid = m_toolbar->getSnapToGrid();
                // The toolbar owns neither the step nor the toggle any more -
                // renderViewport pushes both, for every layout. It still READS
                // the toolbar's widgets above, which is what makes a classic
                // user's click take effect.
            }
            if (action != ToolAction::None) {
                handleToolAction(static_cast<int>(action));
            }

            // A plugin toolbar action may have requested an interactive op that
            // needs Application's popup machinery (e.g. PatternPlugin asking for
            // the Linear / Radial pattern popup). Dispatch any pending request.
            if (m_pluginContext) {
                // Typed dispatch (was a chain of string compares - see
                // plugin/InteractiveOp.h and discussion #72). NO default: on
                // purpose - a new InteractiveOp that nobody handles here is a
                // -Wswitch warning at build time, where the string version
                // silently produced a button that did nothing.
                const InteractiveOp pending =
                    m_pluginContext->takeRequestedInteractiveOp();
                // As beginIop does: end a live operation before the next one.
                if (pending != InteractiveOp::None &&
                    pending != InteractiveOp::LoftPickSecond)
                    cancelAllInteractivePreviews();
                switch (pending) {
                    case InteractiveOp::None: break;
                    case InteractiveOp::LinearPattern:  beginPattern(PatternKind::Linear); break;
                    case InteractiveOp::RadialPattern:  beginPattern(PatternKind::Radial); break;
                    case InteractiveOp::Loft:           beginLoft();           break;
                    case InteractiveOp::Sweep:          beginSweep();          break;
                    case InteractiveOp::BoundaryFill:   beginBoundaryFill();   break;
                    case InteractiveOp::Patch:          beginPatch();          break;
                    case InteractiveOp::Sew:            beginSew();            break;
                    case InteractiveOp::LoftPickSecond: m_loftPickHintPending = true; break;
                    case InteractiveOp::ConstructionPlane: beginConstructionPlane(); break;
                    case InteractiveOp::ImportRefImage: beginRefImageImport(); break;
                    case InteractiveOp::ConstructionAxis: beginConstructionAxis(); break;
                    case InteractiveOp::Revolve:        beginRevolve();        break;
                    case InteractiveOp::Midplane:          beginConstructionPlaneMode(4); break;
                    case InteractiveOp::PlaneNormalToAxis: beginConstructionPlaneMode(5); break;
                    case InteractiveOp::TangentPlane:      beginConstructionPlaneMode(6); break;
                    case InteractiveOp::PlaneThroughAxis:  beginConstructionPlaneMode(7); break;
                    case InteractiveOp::AxisFromCylinder:  beginConstructionAxisMode(3); break;
                    case InteractiveOp::AxisAlongEdge:     beginConstructionAxisMode(4); break;
                    case InteractiveOp::AxisTwoPoints:     beginConstructionAxisMode(5); break;
                    case InteractiveOp::AxisNormalToFace:  beginConstructionAxisMode(6); break;
                    case InteractiveOp::AxisTwoPlanes:     beginConstructionAxisMode(7); break;
                    case InteractiveOp::PrimitiveBox:      beginPrimitivePopup(0); break;
                    case InteractiveOp::PrimitiveCylinder: beginPrimitivePopup(1); break;
                    case InteractiveOp::PrimitiveSphere:   beginPrimitivePopup(2); break;
                    case InteractiveOp::PrimitiveCone:     beginPrimitivePopup(3); break;
                    case InteractiveOp::PrimitiveTorus:    beginPrimitivePopup(4); break;
                    case InteractiveOp::StlImport:         beginStlImportDialog(); break;
                }
            }

            // Active interactive tool (plugin system)
            if (auto* tool = PluginRegistry::instance().activeTool()) {
                if (!tool->update(*m_pluginContext)) {
                    // The tool finished (it ran its own commit()/cancel()); just
                    // clear it. Do NOT call deactivateTool() here - that cancels,
                    // which would undo a just-committed operation (e.g. push/pull).
                    PluginRegistry::instance().finishActiveTool();
                } else {
                    tool->renderOverlay(*m_pluginContext);
                }
            }

            // The Interactions reference is docked in the RIGHT column (above
            // Items), so it collapses with the right edge handle too.
            if (classicLayout() && !landingPageUp() && !m_rightPanelHidden &&
                m_showInteractions)
                renderInteractionsPanel();
            renderSettings();
            renderMirrorPopup();

            // Loft (plugin) "pick a second sketch" hint banner. LoftPlugin
            // triggers this when the user clicks Loft with one sketch in the
            // selection. A modal would grey out the viewport and prevent
            // picking the second sketch, so we render it as a non-blocking
            // floating window pinned near the top of the viewport instead.
            // Auto-dismisses once the selection covers two sketches (or
            // two sketch regions from distinct sketches) - at which point a
            // second click on Loft will commit. Manual dismiss via the X.
            if (m_loftPickHintPending) {
                m_loftPickHintVisible = true;
                m_loftPickHintPending = false;
            }
            if (m_loftPickHintVisible) {
                // Count distinct parent sketches in the current selection.
                int distinct = 0;
                std::vector<int> seen;
                if (m_selection) {
                    for (const auto& e : m_selection->getSelection()) {
                        if ((e.type == SelectionType::Sketch ||
                             e.type == SelectionType::SketchRegion) &&
                            e.sketchId >= 0) {
                            bool dup = false;
                            for (int x : seen) if (x == e.sketchId) { dup = true; break; }
                            if (!dup) { seen.push_back(e.sketchId); ++distinct; }
                        }
                    }
                }
                if (distinct >= 2) {
                    m_loftPickHintVisible = false;
                } else {
                    ImGuiViewport* vp = ImGui::GetMainViewport();
                    ImGui::SetNextWindowPos(
                        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                               vp->WorkPos.y + 60.0f),
                        ImGuiCond_Always, ImVec2(0.5f, 0.0f));
                    ImGui::SetNextWindowBgAlpha(0.92f);
                    ImGuiWindowFlags flags =
                        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                        ImGuiWindowFlags_NoSavedSettings |
                        ImGuiWindowFlags_AlwaysAutoResize |
                        ImGuiWindowFlags_NoFocusOnAppearing |
                        ImGuiWindowFlags_NoNav;
                    bool open = true;
                    if (ImGui::Begin("Pick more sketches", &open, flags)) {
                        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "%s", materializr::tr("Loft needs at least two profiles."));
                        ImGui::TextWrapped("%s", materializr::tr("Ctrl-click the other sketches (or their regions) in loft order - as many as you like - then click Loft again."));
                    }
                    ImGui::End();
                    if (!open) m_loftPickHintVisible = false;
                }
            }

            // Help system: dockable user guide, modal About, modal "Check for
            // Updates" popup that fires a one-shot HTTPS GET to GitHub on open.
            m_helpPanel->render();
            m_shortcutsPanel->render();
            m_aboutDialog->render();
            m_bugReportDialog->render();
            // Startup dialogs take turns - two dialogs that each OpenPopup
            // every frame at the same stack level close each other endlessly:
            // neither ever draws, while the modal dim eats every touch (the
            // iPad "second launch locks up" bug). Welcome goes FIRST; sketch
            // recovery and the small-screen notice hold off while it is up
            // (they check m_welcomeScreen->isVisible()).
            renderLandingPage();   // full work-area cover; modals draw above
            renderPartsPickerDialog();
            if (m_welcomeScreen->render() == WelcomeScreen::Action::MarkSupporter) {
                m_supporter = true;
                saveAppSettings();
            }
#if defined(MZ_IOS)
            // A completed or restored Supporter purchase - from the Welcome
            // screen, or an interrupted transaction redelivered at launch.
            if (iosStoreConsumeEntitled() && !m_supporter) {
                m_supporter = true;
                saveAppSettings();
                m_welcomeScreen->setVisible(false);
                showToast(materializr::tr("Thank you for supporting Materializr!"), 6.0);
            }
#endif
            renderUpdatePopup();
            {
                auto ctx = iopContext();
                for (auto* c : m_iops) c->renderPanel(ctx);
            }
            renderPatternPanel();
            renderThreadPanel();
            renderSectionPanel();
            renderTextToolPanel();
            renderSvgToolPanel();
            renderAirfoilToolPanel();
            renderMirrorToolPanel();
            renderOffsetToolPanel();
            renderCornerToolPanel();
            renderPolygonToolPanel();
            renderShapeToolPanel();
            renderCurvePlaneDialog();
            renderLoftPanel();
            renderSweepPanel();
            renderBoundaryFillPanel();
            renderPatchPanel();
            renderRefImagePanel();
            renderMeshTracePanel();
            renderMeshTraceSetupDialog();
            renderConstructionPlanePanel();
            renderConstructionAxisPanel();
            renderPrimitivePopup();
            renderStlImportDialog();
            renderUnfoldDialog();
            renderRevolvePopup();
            renderRotatePlaneAboutAxisPopup();
            renderAlignFacePopup();
            renderSketchMovePanel();
            renderSketchPatternPopup();

            // Keep measurement results in sync with the current selection,
            // then draw the panel. Cheap when inactive.
            if (m_measureTool) {
                m_measureTool->update();
                m_measureTool->renderPanel();
            }

            // History / Items / Properties are the RIGHT docked column; they
            // collapse with the right edge handle (or Hide Panels).
            if (!m_rightPanelHidden) {
                // Reverse-link viewport → history: when exactly one sketch
                // element is selected with the sketch select tool, highlight the
                // step that introduced it so it's obvious where to edit it.
                {
                    int hl = -1;
                    if (m_inSketchMode && m_sketchTool && m_activeSketch && m_history) {
                        const auto& sl = m_sketchTool->getSelectedLines();
                        const auto& sa = m_sketchTool->getSelectedArcs();
                        const auto& sc = m_sketchTool->getSelectedCircles();
                        if (sl.size() + sa.size() + sc.size() == 1) {
                            int lid = sl.empty() ? -1 : *sl.begin();
                            int aid = sa.empty() ? -1 : *sa.begin();
                            int cid = sc.empty() ? -1 : *sc.begin();
                            for (int s = 0; s < m_history->stepCount(); ++s) {
                                auto* se = dynamic_cast<const SketchEditOp*>(
                                    m_history->getStep(s));
                                if (!se || se->getTarget() != m_activeSketch) continue;
                                std::set<int> L, C, A;
                                se->getEditedElements(L, C, A);
                                if ((lid >= 0 && L.count(lid)) ||
                                    (aid >= 0 && A.count(aid)) ||
                                    (cid >= 0 && C.count(cid))) { hl = s; break; }
                            }
                        }
                    }
                    m_historyPanel->setHighlightStep(hl);
                    std::set<int> linked;
                    if (m_selection)
                        for (const auto& e : m_selection->getSelection())
                            if (e.type == SelectionType::Sketch && e.sketchId >= 0)
                                linked.insert(e.sketchId);
                    m_historyPanel->setLinkedSketches(std::move(linked));
                }
                if (classicLayout() && !landingPageUp() && m_showHistory) {
                    m_historyPanel->render();
                }

                if (classicLayout() && !landingPageUp() && m_showItems) {
                    if (m_itemsPanel->render()) {
                        m_hoveredBodyId = -1;
                    }
                }
                m_propertiesPanel->setSketchContext(
                    m_inSketchMode, m_activeSketch.get(), m_activeSketchId,
                    m_sketchTool.get());
                if (classicLayout() && !landingPageUp() && m_showProperties) {
                    m_propertiesPanel->render();
                }
            }
            // Touch edge tabs to collapse/restore each side column (drawn on top
            // of the panels, and still visible when a side is collapsed).
            if (classicLayout() && !landingPageUp()) renderPanelCollapseHandles();

            // Plugin overlays - free-floating per-frame ImGui windows (e.g. the
            // Tutorial). Drawn after the panels so they float on top; non-modal,
            // so they never block the panels or the viewport.
            for (auto& ov : PluginRegistry::instance().overlayContributions()) {
                if (ov.render) ov.render(*m_pluginContext);
            }
            m_statusBar->setSketchMode(m_inSketchMode);
            // Project name = the save file's basename (no extension), or
            // "New project" when unsaved.
            {
                std::string pn;
                if (!m_currentProjectPath.empty()) {
                    pn = projectDisplayName();
                    auto dot = pn.rfind(".materializr");
                    if (dot == std::string::npos) dot = pn.rfind(".mzr");
                    if (dot != std::string::npos) pn = pn.substr(0, dot);
                }
                m_statusBar->setProjectName(pn);
            }
            // Spline placement is the one tool that needs a keyboard step
            // to finish - without this hint it reads as "adds dots and
            // then nothing" (Steve, verbatim).
            if (m_inSketchMode && m_sketchTool &&
                m_sketchTool->getMode() == SketchToolMode::Spline) {
                size_t nPts = m_sketchTool->splinePointsInProgress().size();
                m_statusBar->setMessage(
                    nPts == 0
                        ? "Spline: click to place control points"
                        : "Spline: click FIRST point to close the loop, "
                          "LAST point (or ENTER) to finish open");
            } else {
                m_statusBar->setMessage("");
            }
            if (classicLayout() && !landingPageUp()) m_statusBar->render();
            renderTransientToast();
            FileDialogs::render();
#if defined(__ANDROID__)
            // A Save As that finished in there: its document is written by now.
            if (m_recoveryIndexAwaitingCommit >= 0) {
                if (FileDialogs::lastMobileSaveOk()) {
                    clearRecoveryAfterSave(m_recoveryIndexAwaitingCommit);
                    finishCloseAfterSave();
                } else {
                    markDirty();   // the callback took it for saved
                    saveFailed("the chosen document did not take the copy");
                }
                m_recoveryIndexAwaitingCommit = -1;
            }
#endif
            if (FileDialogs::takeExportFailed())
                showToast(materializr::tr("Nothing was exported: there is nothing visible to "
                                          "export, or the file can't be written there."), 9.0);
            renderSavePrompt();
            // Project recovery takes precedence - one modal at a time, and a
            // restored project supersedes any leftover sketch draft anyway.
            renderProjectRecoveryPrompt();
            if (!m_pendingProjectRecovery) renderSketchRecoveryPrompt();

            handleShortcuts();
            // A sketch emptied by an undo hides until a redo refills it, and
            // is dropped once that redo chain is gone. Not mid-sketch-edit.
            if (m_history && m_document && !m_inSketchMode &&
                m_ghostSyncRevision != m_history->revision()) {
                m_ghostSyncRevision = m_history->revision();
                if (materializr::syncGhostSketches(*m_history, *m_document,
                                                   m_activeSketchId))
                    markDirty();
            }
        }

        if (frameTouchTheme) touchui::popChrome();

        glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        endFrame();
        // Screenshot for Help > Report a Bug: read the finished frame back
        // while the dialog is hidden, before the buffer swap.
        m_bugReportDialog->afterFrameRendered();

        // A heavy task queued this frame runs at the top of the next iteration;
        // keep this frame for its progress window to paint behind.
        if (!m_deferredHeavy.empty()) captureProgressBackdrop();

        const uint64_t perfWorkEnd = platformTicksNs();
        if (perfProbed) glFinish();   // second probe finish: GPU debt since workEnd
        const uint64_t perfSwapStart = platformTicksNs();
        m_window->swapBuffers();
        const uint64_t perfSwapEnd = platformTicksNs();
        if (m_perfLog.active()) {
            materializr::PerfFrame pf;
            pf.loopStart = m_perfLoopStart;
            pf.pollStart = perfPollStart;
            pf.pollEnd = perfPollEnd;
            pf.probeReady = perfProbeReady;
            pf.workEnd = perfWorkEnd;
            pf.swapStart = perfSwapStart;
            pf.swapEnd = perfSwapEnd;
            pf.waited = waitMs > 0;
            pf.heavy = m_heavyRanThisIter;
            pf.probed = perfProbed;
            pf.activity = perfActivity();
            m_perfLog.frame(pf, perfScene(), perfState());
        }

        // Hard frame-rate cap. Desktop GL blocks in swapBuffers on vsync, but
        // iOS's presentRenderbuffer returns immediately (no CADisplayLink in
        // this loop) - so any continuously-"active" state (a focused text
        // field, a live preview) spun this loop at uncapped rate, starving
        // the UIKit main runloop that keyboard raise, keyboard animation and
        // touch delivery all run on: focusing ANY field froze the app.
        // Sleeping out the remainder of a 60 Hz budget yields the main
        // thread to the OS every frame; where vsync already paces us the
        // remainder is ~0 and this is a no-op.
        // Desktop caps at the refresh rate of the display the window is on, not a
        // fixed 60: a 144 Hz monitor gets 144. The swap interval already paces
        // to it; this is the backstop for when it doesn't (a hidden or occluded
        // window, a compositor that doesn't block). 5 % under, so it never
        // fights the swap interval over a frame boundary.
#if defined(MZ_MOBILE) && !defined(__ANDROID__)
        {
            constexpr uint32_t kMinFrameMs = 16;
            const uint32_t spent = platformTicksMs() - frameLoopStartMs;
            if (spent < kMinFrameMs) platformSleepMs(kMinFrameMs - spent);
        }
#else
        {
            const uint64_t minFrameNs =
                static_cast<uint64_t>(0.95e9 / m_window->displayRefreshHz());
            const uint64_t spent = platformTicksNs() - frameLoopStartNs;
            if (spent < minFrameNs) platformSleepPreciseNs(minFrameNs - spent);
        }
#endif
        }
        break;   // the inner loop's own break/exit conditions reached: done
      } catch (const std::exception& e) {
        // Close the half-built ImGui frame before going round again. The throw
        // almost certainly happened between NewFrame() and Render(), leaving
        // windows on the stack; re-entering NewFrame() in that state is its own
        // crash. EndFrame() unwinds what was open.
        if (ImGuiContext* g = ImGui::GetCurrentContext()) {
            if (g->WithinFrameScope) {
                try { ImGui::EndFrame(); } catch (...) {}
            }
        }
        // endFrame() never ran, so clear what it would have. Unconditional and
        // outside the scope check: a stale "a frame is open" silences the
        // progress window for every heavy task afterwards, and a backgrounded
        // window skips beginFrame entirely, so it would never self-clear.
        m_imguiFrameOpen = false;
        std::fprintf(stderr,
                     "[Recovered] exception escaped a frame: %s\n"
                     "[Recovered]   this is a BUG - the frame was abandoned and "
                     "the session kept alive; fix it at the throw site.\n",
                     e.what());
        // The stack is already unwound here, so this is the trace captured AT
        // the throw (see core/ThrowTrace.h). Printed only on escape: the same
        // throw is ordinary guarded control flow at ~40 call sites.
        const std::string trace = materializr::lastThrowTrace();
        if (!trace.empty())
            std::fprintf(stderr, "[Recovered] thrown from:\n%s", trace.c_str());
        // SHORT on purpose: the first version ran past what a tablet toast
        // shows, so the part that mattered (save a copy) was the part cut off.
        showToast(materializr::tr("A step was skipped after an error - save a copy."), 6.0);
        // Previews/tools may be half-applied; drop the ones that hold geometry
        // so the next frame draws from the document rather than a dead handle.
        m_meshesDirty = true;
        // Speed log: the abandoned frame is a gap, not data.
        m_perfLog.interrupt(platformTicksNs());
      }
    }

    // Quietly save any DIRTY INACTIVE tab that already has a file, same as the
    // active-tab quiet-autosave shortcut in closeProject()/requestClose(). Skip
    // it and the tab's only record of the unsaved delta is the recovery
    // snapshot below - which reopens as a SEPARATE new tab next launch (via the
    // orphan-recovery prompt) alongside the same project's last-saved state
    // reopening from its ordinary sessionPaths entry, i.e. two tabs for one
    // project (Steve's report, 2026-09-23). Saving here means that tab is
    // clean by the time the recovery loop below runs, so it clears its
    // snapshot outright instead of orphaning it. Same tip-only guard as those
    // two call sites: below the history tip a quiet save would silently drop
    // the redo tail.
    if (m_autosaveEnabled) {
        const size_t originalActive = m_activeSession;
        for (size_t i = 0; i < m_sessions.size(); ++i) {
            if (i == m_activeSession) continue;
            const auto& s = m_sessions[i];
            const bool dirty = s->dirty();
            if (!dirty || s->projectPath.empty()) continue;
            if (s->history && s->history->canRedo()) continue;
            stashActiveSessionState();
            applySessionState(i);
            // The GPU renderers still hold the ORIGINAL tab's meshes - only the
            // document was swapped. A thumbnail rendered now would be that
            // tab's picture framed for this one's bounds, so the capture
            // carries the project's existing thumbnail over instead.
            struct StaleGuard {
                bool& f;
                explicit StaleGuard(bool& flag, bool v) : f(flag) { f = v; }
                ~StaleGuard() { f = false; }
            } staleGuard(m_thumbRendererStale, i != originalActive);
            saveProjectQuick();
        }
        stashActiveSessionState();
        applySessionState(originalActive);
    }

    // Persist preferences on a clean exit (in addition to saving on each
    // change). Deliberately AFTER the block above: saveProjectQuick() calls
    // saveAppSettings() itself while a background tab is temporarily swapped
    // in as "active" to save it, which would otherwise persist the WRONG
    // sessionActive/lastProjectPath (the tab being saved, not the one the
    // user actually left active) if this ran first.
    saveAppSettings();

    // Clean exit → clear the recovery snapshots, with one deliberate
    // exception: a DIRTY INACTIVE tab keeps its file. The quit prompt only
    // covers the active project, so an unsaved background tab with no path
    // yet (never saved - autosave can't touch it) was never offered a save -
    // deleting its snapshot here would silently destroy its only copy. It is
    // offered back on the next launch instead. (The active session always
    // clears: if it was dirty, the user answered the prompt.)
    for (size_t i = 0; i < m_sessions.size(); ++i) {
        const auto& s = m_sessions[i];
        if (i != m_activeSession) {
            const bool dirty = s->dirty();
            if (dirty) continue;
        }
        materializr::clearProjectRecovery(s->recoveryIndex);
    }
    // The sketch draft goes the same way. It stays only for work nobody was asked
    // about: a finished sketch in a background tab that is still unsaved, or a
    // first shape that was still being placed.
    bool keepDraft = m_inSketchMode && !isDirty();
    for (size_t i = 0; i < m_sessions.size(); ++i)
        if (i != m_activeSession && m_sessions[i]->dirty() &&
            m_sessions[i].get() == m_sketchDraftHold.heldFor())
            keepDraft = true;
    if (!keepDraft) m_sketchDraftHold.drop();
}

} // namespace materializr
