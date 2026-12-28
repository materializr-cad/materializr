// Projects: tabs and sessions, open / save / close, import and export, crash recovery.
// Part of the Application class; the rest is in the other Application*.cpp files.

#include "gl_common.h"
#include "app/Application.h"
#include "ui/UiTheme.h"
#include "ui/ToolDialog.h"
#include "platform_sdl.h"
#include "../core/SketchSignature.h"
#include "app/DeferredTasks.h"
#include "app/DrawThrottle.h"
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
#include "modeling/SubShapeIndex.h"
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
#include "modeling/ThreadOp.h"
#include "modeling/CopyOp.h"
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
#include "io/SketchesAtStep.h"
#include "io/SketchRecovery.h"
#include "io/ProjectRecovery.h"
#include "io/Settings.h"
#include "mobile_files.h" // mobileLastDocUri/Name + mobileOpenUri (Open Recent via persisted refs)
#include "ios_platform.h" // iosInBackground (inline false off-iOS)
#include "core/EventBus.h"
#include "core/Events.h"
#include "core/Verbose.h"
#include "core/UiKeepAlive.h"
#include "plugin/PluginContext.h"
#include "plugin/PluginRegistry.h"
#include "core/MeshParams.h"
#include <BRepMesh_IncrementalMesh.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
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

void Application::stashActiveSessionState() {
    // The mirrors themselves (m_document & co) need no stashing - they
    // already point into the active session; only the working copies do.
    if (m_activeSession >= m_sessions.size()) return;
    ProjectSession& out = *m_sessions[m_activeSession];
    out.projectPath = m_currentProjectPath;
    out.projectName = m_currentProjectName;
    out.savedMark = m_savedMark;
    out.unsavedNonHistoryChanges = m_unsavedNonHistoryChanges;
    if (m_viewport) out.camera = m_viewport->getCamera();
}

void Application::applySessionState(size_t idx) {
    ++m_perfSession;             // speed log: a new session interrupts open work
    m_tabSelectionSync = true;   // tab bars re-assert the visual selection
    m_activeSession = idx;
    ProjectSession& in = *m_sessions[idx];
    m_document = in.document.get();
    m_history = in.history.get();
    m_selection = in.selection.get();
    m_currentProjectPath = in.projectPath;
    m_currentProjectName = in.projectName;
    m_savedMark = in.savedMark;
    m_unsavedNonHistoryChanges = in.unsavedNonHistoryChanges;
    if (m_viewport) {
        m_viewport->getCamera() = in.camera;
        // The copied camera carries the aspect of wherever it was stashed
        // (or a fresh session's default) - squished/stretched rendering
        // until a real resize without this (Steve's "taller and skinnier
        // mug", 2026-07-28).
        m_viewport->syncCameraAspect();
    }
    wireDocumentConsumers();
}

void Application::adoptSession(size_t idx) {
    if (idx >= m_sessions.size()) return;
    // Snapshot the outgoing project's recovery file while its state is still
    // live in the mirrors - inactive tabs don't tick the debounced writer.
    if (idx != m_activeSession) writeSessionRecoveryNow();
    stashActiveSessionState();
    applySessionState(idx);
}

int Application::nextFreeRecoveryIndex() const {
    // Smallest index no open session uses. Recycling keeps every snapshot
    // inside the startup scan's namespace - the bound that makes recovery
    // files impossible to orphan by de-linking (Steve's concern, 2026-07-28).
    // Past that many simultaneous tabs the last index is shared, best-effort.
    for (int i = 0; i < materializr::kMaxSessionsPerSlot; ++i) {
        bool used = false;
        for (const auto& s : m_sessions)
            if (s->recoveryIndex == i) { used = true; break; }
        if (!used) return i;
    }
    return materializr::kMaxSessionsPerSlot - 1;
}

bool Application::activeSessionIsScratch() const {
    // An untouched empty workspace - the tab a fresh launch or a "+" click
    // leaves you in. Anything else (a named project, geometry, sketches, or
    // history) counts as occupied, so opening a project from the home screen
    // gets its own tab rather than replacing what's there.
    if (!m_currentProjectPath.empty()) return false;
    if (!m_document) return true;
    if (!m_document->getAllBodyIds().empty()) return false;
    if (!m_document->getAllSketchIds().empty()) return false;
    return !m_history || m_history->stepCount() == 0;
}

bool Application::sessionIsBlank(size_t idx) const {
    if (idx >= m_sessions.size()) return true;
    if (idx == m_activeSession) return activeSessionIsScratch();
    const ProjectSession& s = *m_sessions[idx];
    if (!s.projectPath.empty()) return false;
    if (s.document && (!s.document->getAllBodyIds().empty() ||
                       !s.document->getAllSketchIds().empty())) return false;
    return !s.history || s.history->stepCount() == 0;
}

size_t Application::sessionForProjectRef(const std::string& ref) const {
    if (ref.empty()) return m_sessions.size();
    for (size_t i = 0; i < m_sessions.size(); ++i) {
        const std::string& p = (i == m_activeSession) ? m_currentProjectPath
                                                      : m_sessions[i]->projectPath;
        if (!p.empty() && p == ref) return i;
    }
    return m_sessions.size();
}

bool Application::focusExistingProject(const std::string& ref) {
    const size_t idx = sessionForProjectRef(ref);
    if (idx >= m_sessions.size()) return false;
    if (idx == m_activeSession) {          // already looking at it
        if (m_landingPage) m_landingPage->setVisible(false);
        return true;
    }
    // The caller may have made a blank tab to load into before it knew the
    // project was already open; take it back out rather than leaving a stray
    // "Untitled". Checked BEFORE the switch, while it is still active.
    const bool dropScratch = activeSessionIsScratch();
    const size_t scratchIdx = m_activeSession;
    if (!switchToSession(idx)) return false;   // refused (mid-sketch) - it toasted
    if (dropScratch && m_sessions.size() > 1) closeSession(scratchIdx);
    if (m_landingPage) m_landingPage->setVisible(false);
    showToast(materializr::tr("That project is already open - switched to its tab."));
    return true;
}

size_t Application::createSession() {
    auto s = std::make_unique<ProjectSession>();
    s->recoveryIndex = nextFreeRecoveryIndex();
    m_sessions.push_back(std::move(s));
    return m_sessions.size() - 1;
}

bool Application::switchToSession(size_t idx) {
    if (idx >= m_sessions.size()) return false;
    if (idx == m_activeSession) {
        // Choosing the tab that is already open from the Home Screen is still a trip
        // from Home: closing it should go back there.
        if (m_tabSwitchFromHome || (m_landingPage && m_landingPage->isVisible())) {
            m_tabBackStack.erase(std::remove(m_tabBackStack.begin(), m_tabBackStack.end(),
                                             static_cast<const ProjectSession*>(nullptr)),
                                 m_tabBackStack.end());
            m_tabBackStack.push_back(nullptr);
        }
        // Back on a tab whose view a Cancel left unbuilt (from the Home Screen).
        if (m_tabViewCancelled) {
            m_tabViewCancelled = false;
            m_meshesDirty = true;
            queueTabMeshRebuild();
        }
        return true;
    }
    // Mid-gesture state doesn't survive a document swap. A half-drawn sketch
    // is the user's call to resolve - refuse loudly rather than silently
    // committing or dropping it. A thread re-cut owns its body until it
    // lands; blocking on it here would freeze the switch for seconds.
    if (m_inSketchMode) {
        showToast(materializr::tr("Finish or cancel the sketch before switching tabs."));
        return false;
    }
    if (!m_threadRecuts.empty()) {
        showToast(materializr::tr("Wait for the thread re-cut to finish before switching tabs."));
        return false;
    }
    cancelAllInteractivePreviews();
    // Anything queued for the between-frames slot belongs to the OUTGOING
    // session and captured its document and history. Run it now, before the
    // swap.
    runPendingHeavyTasks();
    // A drained task can itself open or close tabs (restoreSessionTabs does),
    // so the index this switch was asked for may no longer mean what it did.
    // The two outcomes are not the same answer: a vanished index is a refusal,
    // but "already active" is success, and callers close the tab on a refusal.
    if (idx >= m_sessions.size()) return false;
    if (idx == m_activeSession) return true;
    // The section cut is view state aimed at the OUTGOING project's geometry;
    // carried across it would carve the wrong model. Off on every switch.
    m_sectionEnabled = false;
    m_sectionDirty = true;

    // Where Cancel on the incoming tab's card goes back to. A tab left behind by a
    // Cancel itself is not one to return to.
    // The Home Screen counts as a place to go back to (a null entry): a tab opened from
    // it, then cancelled, returns there rather than to whatever tab sat behind it.
    const bool fromHome = m_tabSwitchFromHome || (m_landingPage && m_landingPage->isVisible());
    if (!m_tabSwitchIsBack) {
        if (fromHome) {
            m_tabBackStack.erase(std::remove(m_tabBackStack.begin(), m_tabBackStack.end(),
                                             static_cast<const ProjectSession*>(nullptr)),
                                 m_tabBackStack.end());
            m_tabBackStack.push_back(nullptr);
        } else if (m_activeSession < m_sessions.size()) {
            pushTabBackStack(m_sessions[m_activeSession].get());
        }
    }
    m_tabViewCancelled = false;
    adoptSession(idx);

    // Shelve the outgoing tab's GPU meshes on EVERY platform (uniform by
    // design - an invisible tab holds no GPU memory) and queue the incoming
    // tab's full rebuild for the next frame. Same discipline as project load.
    if (m_shapeRenderer) m_shapeRenderer->clear();
    if (m_edgeRenderer) m_edgeRenderer->clear();
    m_meshDispatch = materializr::MeshDispatch{}; // body ids restart with the document
    if (m_selectionHighlight) m_selectionHighlight->clearCaches();
    if (m_sketchRenderer) m_sketchRenderer->clearCache();
    m_dirtyBodyIds.clear();
    m_meshesDirty = true;
    queueTabMeshRebuild();
    return true;
}

// A tab with many bodies used to re-tessellate every one of them inside the
// frame that clicked it - a frozen window on the way back to a big project (#181).
// Past a handful of bodies, do it between frames behind the progress card instead,
// the way opening the project did. The viewport leaves the rebuild alone while
// this is queued (tabMeshRebuildPending); if the task is ever dropped the normal
// path simply does it, so a tab can never stay blank.
void Application::queueTabMeshRebuild() {
    constexpr size_t kHeavyTabBodies = 15;
    m_tabMeshQueued = false;
    if (!m_document || m_document->getAllBodyIds().size() < kHeavyTabBodies) return;
    m_tabMeshQueued = true;
    m_deferredHeavy.queue([this]() {
        m_tabMeshQueued = false;
        if (!m_document || !m_meshesDirty) return;
        bool cancelled = false;
        {
            struct Guard {
                bool& pump; bool& noCancel; bool& abortable;
                bool pumpPrev, noCancelPrev, abortablePrev;
                ~Guard() { pump = pumpPrev; noCancel = noCancelPrev; abortable = abortablePrev; }
            } guard{m_pumpMeshProgress, m_progressNoCancel, m_meshProgressAbortable,
                    m_pumpMeshProgress, m_progressNoCancel, m_meshProgressAbortable};
            // Cancel is offered: a wrong click on a big project is worth backing out of.
            m_progressNoCancel = false;
            m_meshProgressAbortable = true;
            m_pumpMeshProgress = true;
            m_progressCancelled = false;
            renderProgressFrame(-1.0f, materializr::tr("Preparing view\xE2\x80\xA6"));
            // No pool prewarm here, unlike a load: these shapes were tessellated before
            // the switch, and the pool's plain mesher must only see bare shapes.
            if (!m_progressCancelled) rebuildMeshes();
            cancelled = m_progressCancelled && m_meshesDirty;
            m_progressCancelled = false;
        }
        if (cancelled) { cancelTabView(); return; }
        m_meshesDirty = false;
    });
}

void Application::requestCloseTab(size_t i) {
    if (i >= m_sessions.size()) return;
    if (i != m_activeSession && !sessionDirty(i)) {
        closeSession(i);
        saveAppSettings();
        return;
    }
    if (activateTabFor(i))
        guardedOpen([this]() { closeSession(m_activeSession); saveAppSettings(); },
                    /*closingTab=*/true);
}

void Application::pushTabBackStack(const ProjectSession* leaving) {
    if (!leaving) return;
    forgetTabInBackStack(leaving);
    m_tabBackStack.push_back(leaving);
    if (m_tabBackStack.size() > 16) m_tabBackStack.erase(m_tabBackStack.begin());
}

void Application::forgetTabInBackStack(const ProjectSession* gone) {
    m_tabBackStack.erase(std::remove(m_tabBackStack.begin(), m_tabBackStack.end(), gone),
                         m_tabBackStack.end());
}

// Cancel on the "Preparing view" card: leave the tab being built. Back to the tab the
// user came from (whose own view then builds behind its own card, which can be
// cancelled in turn), or to the Home Screen when there is nowhere to go back to.
void Application::cancelTabView() {
    while (!m_tabBackStack.empty()) {
        const ProjectSession* target = m_tabBackStack.back();
        m_tabBackStack.pop_back();
        if (!target) break;   // the Home Screen
        size_t idx = m_sessions.size();
        for (size_t i = 0; i < m_sessions.size(); ++i)
            if (m_sessions[i].get() == target) { idx = i; break; }
        if (idx >= m_sessions.size() || idx == m_activeSession) continue;
        m_tabSwitchIsBack = true;
        const bool ok = switchToSession(idx);
        m_tabSwitchIsBack = false;
        if (ok) return;
    }
    // Nowhere to go back to: the Home Screen. The tab stays as it was, its view built
    // when it is shown again.
    m_tabViewCancelled = true;
    if (m_landingPage) showLandingPage(/*fromStartup=*/false);
}

void Application::moveSession(size_t from, size_t to) {
    if (from >= m_sessions.size() || to >= m_sessions.size() || from == to) return;
    const ProjectSession* active =
        m_activeSession < m_sessions.size() ? m_sessions[m_activeSession].get() : nullptr;
    auto moved = std::move(m_sessions[from]);
    m_sessions.erase(m_sessions.begin() + static_cast<long>(from));
    m_sessions.insert(m_sessions.begin() + static_cast<long>(to), std::move(moved));
    for (size_t k = 0; k < m_sessions.size(); ++k)
        if (m_sessions[k].get() == active) { m_activeSession = k; break; }
    ++m_tabBarGen;
    m_tabSelectionSync = true;
}

void Application::applyTabOrder(const std::vector<const ProjectSession*>& order) {
    if (order.size() != m_sessions.size()) return;
    std::vector<std::unique_ptr<ProjectSession>> next;
    next.reserve(order.size());
    std::vector<bool> used(m_sessions.size(), false);
    for (const ProjectSession* p : order) {
        bool found = false;
        for (size_t k = 0; k < m_sessions.size(); ++k)
            if (!used[k] && m_sessions[k].get() == p) { used[k] = true; found = true; break; }
        if (!found) return;   // not a permutation: leave the order alone
    }
    const ProjectSession* active =
        m_activeSession < m_sessions.size() ? m_sessions[m_activeSession].get() : nullptr;
    for (const ProjectSession* p : order)
        for (auto& u : m_sessions)
            if (u && u.get() == p) { next.push_back(std::move(u)); break; }
    m_sessions = std::move(next);
    for (size_t k = 0; k < m_sessions.size(); ++k)
        if (m_sessions[k].get() == active) { m_activeSession = k; break; }
}

void Application::closeSession(size_t idx) {
    if (idx >= m_sessions.size()) return;
    const bool wasActive = (idx == m_activeSession);
    // Closing the tab you are sketching in ends that sketch with it. The sketch
    // session lives on the Application, not on the session, so without this it
    // outlived the tab: the next New Project came up with the same sketch open
    // (and its crash-recovery draft still on disk).
    if (wasActive && m_inSketchMode) {
        exitSketchMode();
        m_sketchDraftHold.drop();
        m_lastDraftElemCount = -1;
    }
    m_sketchDraftHold.tabSettled(m_sessions[idx].get());
    // The preview cancel reaches the closing session through m_document, which
    // keeps pointing into it until applySessionState repoints it below, so it
    // must happen BEFORE the erase (doing it after dereferenced freed memory).
    //
    // Queued tasks are DROPPED here rather than run: every producer targets
    // the document this close is about to destroy, so running them would be a
    // silent multi-second freeze whose result is thrown away a line later.
    // The operation is held in a shared_ptr, so clearing releases it.
    // switchToSession is the case that must actually run them.
    if (wasActive) {
        cancelAllInteractivePreviews();
        m_deferredHeavy.clear();
    }
    // The closing tab's snapshot is no longer unfinished work, and its
    // recovery index returns to the pool by virtue of the session vanishing.
    materializr::clearProjectRecovery(m_sessions[idx]->recoveryIndex);
    forgetTabInBackStack(m_sessions[idx].get());
    m_sessions.erase(m_sessions.begin() + static_cast<long>(idx));
    bool closedLast = false;
    if (m_sessions.empty()) {
        // Always at least one tab: a fresh empty workspace takes its place.
        m_sessions.push_back(std::make_unique<ProjectSession>());
        closedLast = true;
    }
    if (wasActive) {
        // No stash - the outgoing session is gone. Apply a neighbor and run
        // the same GPU-shelving discipline as a normal switch. (The preview
        // cancel happened above, while its document was still alive.)
        m_sectionEnabled = false;
        m_sectionDirty = true;
        // Where to land: the last place visited before this one - a tab, or the Home
        // Screen - not whichever tab happens to sit next to it in the strip (#184).
        // The history is held by identity, so it is read after the erase above.
        size_t landOn = std::min(idx, m_sessions.size() - 1);
        bool backToHome = false;
        while (!closedLast && !m_tabBackStack.empty()) {
            const ProjectSession* prev = m_tabBackStack.back();
            m_tabBackStack.pop_back();
            if (!prev) { backToHome = true; break; }
            bool found = false;
            for (size_t i = 0; i < m_sessions.size(); ++i)
                if (m_sessions[i].get() == prev) { landOn = i; found = true; break; }
            if (found) break;
        }
        applySessionState(landOn);
        if (m_shapeRenderer) m_shapeRenderer->clear();
        if (m_edgeRenderer) m_edgeRenderer->clear();
        m_meshDispatch = materializr::MeshDispatch{};
        if (m_selectionHighlight) m_selectionHighlight->clearCaches();
        if (m_sketchRenderer) m_sketchRenderer->clearCache();
        m_dirtyBodyIds.clear();
        m_meshesDirty = true;
        m_tabViewCancelled = false;
        // The neighbour that takes over gets the same "Preparing view" card as a click
        // on its tab would (#181) - closing a tab is also a way to switch to one.
        queueTabMeshRebuild();
        // An intentional close - clean, or dirty-and-discarded through the
        // prompt - with no other project open lands on the HOME PAGE, not in
        // a bare untitled workspace (Steve, 2026-07-28). With other tabs
        // still open, the neighbor takes over instead, browser-style.
        if (closedLast) showLandingPage(/*fromStartup=*/true);
        else if (backToHome && m_landingPage) showLandingPage(/*fromStartup=*/false);
    } else if (m_activeSession > idx) {
        // The vector shifted under the active index; the session object (and
        // the mirrors into it) are untouched.
        --m_activeSession;
    }
}

// Reopen a previous session's tabs. The FIRST project loads into the startup
// session (there is always exactly one, empty); each later one gets a new tab.
// A project that no longer exists is skipped with a toast rather than aborting
// the whole restore - a moved file should cost you that tab, not the session.
void Application::restoreSessionTabs(const std::vector<std::string>& paths,
                                     size_t activeIndex) {
    if (paths.empty()) return;
    std::vector<size_t> opened;
    int failed = 0;
    for (size_t i = 0; i < paths.size(); ++i) {
        if (i > 0) {
            const size_t idx = createSession();
            if (!switchToSession(idx)) { closeSession(idx); ++failed; continue; }
        }
        bool ok = false;
#if defined(MZ_MOBILE)
        // A persisted SAF document URI, not a filesystem path - resolve it
        // through the grant first, then restore the URI as the live identity
        // so quick-save still writes back to the real document. A backup copy
        // (original gone) leaves the tab unlinked, same rule as Open Recent.
        if (paths[i].rfind("content:", 0) == 0) {
            const std::string tmp = materializr::mobileOpenUri(paths[i]);
            const bool viaFallback = materializr::mobileLastOpenWasFallback();
            if (!tmp.empty()) {
                loadProjectWithProgress(tmp);
                ok = !m_currentProjectPath.empty();
                if (ok) {
                    m_currentProjectPath = viaFallback ? std::string() : paths[i];
                    std::string nm = materializr::mobileLastDocName();
                    if (!nm.empty()) m_currentProjectName = nm;
                }
            }
        } else
#endif
        {
            loadProjectWithProgress(paths[i]);
            // loadProject* leaves m_currentProjectPath empty on failure -
            // that's the only signal it reports.
            ok = !m_currentProjectPath.empty();
        }
        if (!ok) {
            ++failed;
            if (i > 0) closeSession(m_activeSession);
            continue;
        }
        opened.push_back(m_activeSession);
    }
    // Restore focus to whichever tab was in front, by position among the tabs
    // that actually came back. Indices stay valid through the loop above: it
    // only ever appends, and the only closes are of the tab it just made.
    if (!opened.empty()) {
        size_t want = activeIndex < opened.size() ? activeIndex : 0;
        switchToSession(opened[want]);
        // The startup session is pre-existing and empty; if its project was
        // the one that went missing, it would otherwise linger as a stray
        // "Untitled" tab standing in for a file that no longer exists. Focus
        // moved first, so this close only shifts the active index.
        if (std::find(opened.begin(), opened.end(), size_t{0}) == opened.end() &&
            m_sessions.size() > 1)
            closeSession(0);
    }
    if (failed > 0)
        showToast(materializr::tr(failed == 1 ? "1 project from your last session is missing."
                                              : "Some projects from your last session are "
                                                "missing."));
    // Everything failed: don't strand the user in an empty tab.
    if (opened.empty()) showLandingPage(/*fromStartup=*/false);
    // The per-project loads above each persisted settings MID-restore, so the
    // file still describes the half-built tab list (including any tab that
    // turned out to be missing). Rewrite it against the finished state.
    saveAppSettings();
}

std::string Application::projectDisplayName() const {
    if (!m_currentProjectName.empty()) return m_currentProjectName;
    if (m_currentProjectPath.empty()) return "New project";
    std::string pn = m_currentProjectPath;
    auto slash = pn.find_last_of("/\\");
    if (slash != std::string::npos) pn = pn.substr(slash + 1);
    return pn;
}

std::string Application::recentProjectName(const std::string& ref) const {
    for (const auto& rp : m_recentProjects)
        if (!ref.empty() && rp.ref == ref) return rp.name;
    return {};
}

void Application::saveProject() {
    // Seed the picker with the CURRENT project's name (a resave keeps its
    // name instead of silently reverting to "project.materializr").
    std::string suggest = m_currentProjectName;
    if (suggest.empty() && !m_currentProjectPath.empty() &&
        m_currentProjectPath.rfind("content:", 0) != 0) {
        std::filesystem::path p(m_currentProjectPath);
        suggest = p.filename().string();
    }
    // .mzr is the preferred extension; the long-form .materializr stays fully
    // interchangeable (the loader identifies projects by header, not name), so
    // a resave keeps whichever extension the file already has.
    if (suggest.empty()) suggest = "project.mzr";
    else if (suggest.find(".mzr") == std::string::npos &&
             suggest.find(".materializr") == std::string::npos)
        suggest += ".mzr";
    FileDialogs::saveFile("Save Project", suggest,
        {{"Materializr Project", "*.mzr *.materializr"}, {"All Files", "*"}},
        [this](const std::string& chosenPath) {
            if (chosenPath.empty()) { cancelCloseAfterSave(); return; }
            // Only commit the in-progress sketch once the user has actually
            // confirmed a destination - flushing before the picker opened
            // meant merely opening-then-cancelling Save As permanently
            // registered the sketch and flipped the dirty flag with no file
            // ever written.
            flushActiveSketchToDocument();
            flushPendingCascadesBeforeSave();
            std::string path = chosenPath;
#if !defined(MZ_MOBILE)
            // Keep a project extension. The file is gzip-compressed, so
            // without one the OS shows it as a generic "compressed archive"
            // and the open filter can't find it. Either spelling is accepted;
            // a bare name gets the preferred .mzr. (On Android the SAF
            // picker, not this path, names the file.)
            {
                const auto ext = std::filesystem::path(path).extension();
                if (ext != ".mzr" && ext != ".materializr")
                    path += ".mzr";
            }
#endif
            ProjectHistory hist = captureProjectHistory();
            std::vector<uint8_t> thumb;
            captureProjectThumbnailPNG(thumb);
            auto result = ProjectIO::save(path, *m_document, &hist,
                                          thumb.empty() ? nullptr : &thumb);
            if (result.success) {
#if !defined(MZ_MOBILE)
                // On mobile (Android SAF / iOS export sheet) `path` here is
                // only a temp cache file - FileDialogs::poll() commits it to
                // the user's actual chosen document in a SEPARATE step
                // AFTER this callback returns (mobileCommitSave(), whose
                // result isn't even threaded back here). Clearing the
                // recovery draft on this "success" would delete the only
                // recovery copy before the real destination write has even
                // been attempted. Desktop has no such gap: `path` IS the
                // final destination and this write is durable.
                acknowledgeSketchDraftCommitted();
                clearRecoveryAfterSave(currentSession().recoveryIndex);
#elif defined(__ANDROID__)
                // Decided right after this callback, when the copy to the chosen
                // document has been made (see the FileDialogs::render() call).
                m_recoveryIndexAwaitingCommit = currentSession().recoveryIndex;
#endif
                m_currentProjectPath = path;
                m_currentProjectName =
                    std::filesystem::path(path).filename().string();
#if defined(__ANDROID__)
                // Adopt the picked DOCUMENT (content:// URI with a persisted
                // write grant) as the project identity, not the throwaway
                // cache temp `path` points at. Quick-save then overwrites the
                // real file in place; before this it silently wrote to the
                // dead temp and the user's document never saw another byte.
                {
                    std::string uri = materializr::mobileLastDocUri();
                    if (!uri.empty()) {
                        m_currentProjectPath = uri;
                        std::string nm = materializr::mobileLastDocName();
                        if (!nm.empty()) m_currentProjectName = nm;
                    }
                }
#endif
                markSaved();
                saveAppSettings(); // persist lastProjectPath for auto-open
                // Save As also lands in Open Recent (persistable ref on Android).
                {
                    std::string ref, name;
#if defined(MZ_MOBILE)
                    ref  = materializr::mobileLastDocUri();
                    name = materializr::mobileLastDocName();
                    if (ref.empty()) ref = path;
#else
                    ref = path;
#endif
                    if (name.empty()) name = std::filesystem::path(path).filename().string();
                    addRecentProject(ref, name);
                    // Keyed by the SAME ref the recents list uses, so the
                    // landing tile finds it (matters on Android, where the
                    // identity is the content: URI, not the temp path).
                    cacheProjectThumbnail(ref, thumb);
                }
                std::fprintf(stdout, "Project saved to %s\n", path.c_str());
#if !defined(__ANDROID__)
                finishCloseAfterSave();   // Android: after the copy, as above
#endif
            } else {
                saveFailed(result.errorMessage);
            }
        });
}

void Application::finishCloseAfterSave() {
    if (!m_closeAfterSave) return;
    m_closeAfterSave = false;
    if (m_postSaveAction == PostSaveAction::CloseProject) {
        doCloseProject();
        m_postSaveAction = PostSaveAction::None;
    } else if (m_postSaveAction == PostSaveAction::OpenProject) {
        auto act = std::move(m_pendingOpenAction);
        m_pendingOpenAction = nullptr;
        m_postSaveAction = PostSaveAction::None;
        if (act) act();
    } else {
        m_confirmedClose = true;
    }
}

void Application::cancelCloseAfterSave() {
    m_closeAfterSave = false;
    m_pendingOpenAction = nullptr;
    m_postSaveAction = PostSaveAction::None;
}

void Application::saveFailed(const std::string& reason) {
    cancelCloseAfterSave();
    std::fprintf(stderr, "Save failed: %s\n", reason.c_str());
    showToast(materializr::trFormat(
        "Couldn't save %s: the disk may be full, or the place read-only. The last "
        "saved version is still there. Try Save Project As.",
        projectDisplayName()), 12.0);
}

bool Application::saveProjectQuick() {
    flushActiveSketchToDocument();
    flushPendingCascadesBeforeSave();
    // An explicit save expresses "keep what's committed" - captureProjectHistory
    // cancels any live preview first, so a mid-preview save can't persist the
    // preview body and its phantom history step. (Historically that leaked and
    // crashed at least once.)
    if (m_currentProjectPath.empty()) {
        saveProject();
        return false;   // the file picker is open
    }
    // Android: the project identity is a content:// document URI. Write to a
    // private temp, then commit into the document through the persisted write
    // grant - in-place overwrite, no picker, no "name (1)" copies.
    if (m_currentProjectPath.rfind("content:", 0) == 0) {
        const char* home = std::getenv("HOME");
        std::string tmp = std::string(home ? home : ".") + "/.mz_qsave.materializr";
        ProjectHistory hist = captureProjectHistory();
        std::vector<uint8_t> thumb;
        captureProjectThumbnailPNG(thumb);
        auto result = ProjectIO::save(tmp, *m_document, &hist,
                                      thumb.empty() ? nullptr : &thumb);
        const bool saved = result.success &&
            materializr::mobileCommitSaveToRef(m_currentProjectPath, tmp);
        if (saved) {
            acknowledgeSketchDraftCommitted();
            clearRecoveryAfterSave(currentSession().recoveryIndex);
            markSaved();
            saveAppSettings();
            cacheProjectThumbnail(m_currentProjectPath, thumb);
            showToast(materializr::trFormat("Saved %s", projectDisplayName()));
            finishCloseAfterSave();
        } else if (!result.success) {
            saveFailed(result.errorMessage);
        } else {
            // The grant was revoked or the file is gone: fall back to Save As
            // so the work still lands somewhere the user picks.
            showToast(materializr::tr("Couldn't write the original file - choose where to save"));
            saveProject();
        }
        std::remove(tmp.c_str());
        return saved;
    }
    ProjectHistory hist = captureProjectHistory();
    std::vector<uint8_t> thumb;
    captureProjectThumbnailPNG(thumb);
    auto result = ProjectIO::save(m_currentProjectPath, *m_document, &hist,
                                  thumb.empty() ? nullptr : &thumb);
    if (result.success) {
        acknowledgeSketchDraftCommitted();
#if !defined(MZ_MOBILE)
        // On mobile a plain path here is the app's own temp copy, not the
        // user's document: keep the snapshot.
        clearRecoveryAfterSave(currentSession().recoveryIndex);
#endif
        markSaved();
        saveAppSettings(); // persist lastProjectPath for auto-open
        cacheProjectThumbnail(m_currentProjectPath, thumb);
        std::fprintf(stdout, "Project saved to %s\n", m_currentProjectPath.c_str());
        finishCloseAfterSave();
    } else {
        saveFailed(result.errorMessage);
    }
    return result.success;
}

ProjectHistory Application::captureProjectHistory(bool cancelPreviews) {
    // A snapshot taken while an async thread re-cut is in flight would bake
    // the UNTHREADED body under a Thread step. Drain first (rare, seconds).
    flushThreadRecuts();
    // A live preview writes the previewed geometry straight into the document
    // body every frame. Since we seed the snapshot from the current body
    // (below), an uncommitted preview would leak into the last committed step's
    // snapshot - the shell-preview-not-cancelled leak that produced a hollow,
    // un-re-shellable body with no shell op in the history. Cancel first so the
    // capture reflects only committed operations. (Recovery opts out to avoid
    // reverting the user's in-progress drag on a background autosave tick.)
    if (cancelPreviews) cancelAllInteractivePreviews();

    ProjectHistory h;
    int n = m_history->currentStep() + 1; // number of applied steps
    if (n <= 0) return h;                  // nothing to persist

    // Current full body set (id -> shape): the state after the last applied step.
    std::map<int, TopoDS_Shape> cur;
    for (int id : m_document->getAllBodyIds()) cur[id] = m_document->getBody(id);

    // Walk the steps backward, reading each op's stored before-shapes. This is
    // non-destructive (unlike undo()) and never recomputes geometry.
    std::vector<ProjectHistoryStep> steps(n);
    // Descriptions go INTO THE FILE (ProjectIO writes them as DESC), and
    // Operation::description() now formats lengths in the display unit. Saved
    // under inches, a step read "Extrude 2.000 in" forever after - on any
    // machine, whatever its unit setting - because a step that reloads as a
    // baked ReplayOp returns the stored string verbatim. Capture in
    // millimetres so what reaches disk is canonical and portable.
    const materializr::ScopedUnit canonicalForFile(materializr::LengthUnit::Mm);
    for (int i = n - 1; i >= 0; --i) {
        const Operation* op = m_history->getStep(i);
        if (!op) continue;
        steps[i].typeId = op->typeId();
        steps[i].name = op->name();
        steps[i].description = op->description();
        steps[i].enabled = op->isEnabled();
        steps[i].suspended = op->isCascadeSuspended() && !op->isEnabled();
        // SketchEditOp's params blob needs the live document to look up the
        // sketch id its m_target belongs to. Other ops use the parameterless
        // serializeForSave() - base Operation returns "" so they're a no-op.
        if (auto* sk = dynamic_cast<const materializr::SketchEditOp*>(op)) {
            steps[i].params = sk->serializeWithDocument(*m_document);
        } else {
            steps[i].params = op->settingsForFile();
        }
        steps[i].timestampUnix = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::seconds>(
                op->timestamp().time_since_epoch()).count());
        if (!op->isEnabled()) {   // a disabled step changed nothing
            steps[i].offOutdated = op->isReloaded();   // baked, so it stays baked
            for (const auto& [id, before] : op->pickedOn()) {
                const auto it = cur.find(id);
                if (it == cur.end() || !SubShapeIndex::sameStructure(before, it->second))
                    steps[i].offOutdated = true;
            }
            continue;
        }

        OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) {
            auto it = cur.find(id);
            if (it != cur.end()) steps[i].changed.push_back({id, it->second}); // after
            cur[id] = before;                                                  // step back
        }
        for (int id : d.created) {
            auto it = cur.find(id);
            if (it != cur.end()) steps[i].changed.push_back({id, it->second}); // after
            cur.erase(id);                                                     // didn't exist before
        }
        for (const auto& [id, before] : d.deletedBefore) {
            steps[i].deleted.push_back(id); // gone after this step
            cur[id] = before;               // existed before
        }
    }

    // `cur` is now the initial state (before step 0).
    h.present = true;
    for (const auto& [id, shape] : cur) h.initialState.push_back({id, shape});
    h.steps = std::move(steps);
    return h;
}

void Application::rebuildHistoryFromProject(const ProjectHistory& hist,
                                            const std::string& savedByVersion) {
    m_history->clear();
    if (!hist.present) return;

    // Health report: count steps that reload as baked (non-editable) ReplayOps.
    // A body-affecting baked step means geometry the user can see but can't edit
    // (e.g. frozen by an older save) - surfaced after the loop so the parametric
    // state of a project is visible up front instead of discovered mid-edit.
    int bakedBodySteps = 0;     // baked steps that change/delete a body
    int bakedSketchSteps = 0;   // baked sketch-only steps (benign)
    int unsureMirrors = 0;      // older file, and the mirror plane was not found

    // Accumulate full states forward from the initial snapshot, giving each
    // reloaded step a ReplayOp that knows its complete before/after body set.
    std::map<int, TopoDS_Shape> running;
    for (const auto& [id, shape] : hist.initialState) running[id] = shape;

    auto toVec = [](const std::map<int, TopoDS_Shape>& m) {
        ReplayOp::BodyState v; v.reserve(m.size());
        for (const auto& [id, s] : m) v.push_back({id, s});
        return v;
    };

    // Replaying a step RE-RUNS its geometry: on a slower machine four extrude
    // booleans in one real project cost ~6 s each, 24 s of the 24.4 s load, all
    // inside a single main-loop iteration. Offer the keep-alive a step count
    // so the load shows honest progress instead of a frozen window; it decides
    // how often that is actually worth drawing. Within a step, the ops' own
    // OCCT progress callbacks keep it fed - see core/UiKeepAlive.h.
    const size_t totalSteps = hist.steps.size();
    size_t stepNo = 0;
    SketchesAtStep sketches(hist.steps, *m_document);
    for (const auto& st : hist.steps) {
        ++stepNo;
        const auto stepT0 = std::chrono::steady_clock::now();
        if (totalSteps > 1) {
            char lbl[96];
            std::snprintf(lbl, sizeof(lbl), "Rebuilding history - step %d of %d",
                          static_cast<int>(stepNo), static_cast<int>(totalSteps));
            m_heavyProgressLabel = lbl;
            m_heavyProgressFrac =
                static_cast<float>(stepNo - 1) / static_cast<float>(totalSteps);
            // Through the keep-alive, NOT straight to renderProgressFrame: it
            // is what rate-limits the drawing. A frame per step is 52 frames
            // whether or not the machine can afford them.
            materializr::uiKeepAlive();
        }
        ReplayOp::BodyState before = toVec(running);

        // While `running` still holds the pre-step state, derive what this
        // step did to the body set so a rehydrated real op can restore its
        // post-execution bookkeeping (Operation::rehydrateFromReload).
        const Operation::ReloadState reload = reloadStateOf(st, running);

        for (const auto& [id, shape] : st.changed) running[id] = shape;
        for (int id : st.deleted) running.erase(id);
        ReplayOp::BodyState after = toVec(running);

        // First, try to reconstruct a real op type from typeId + params blob
        // - this is how reloaded steps stay editable (live-Properties panel
        // works on the sketch, but the History → click-step → Properties
        // path needs an actual SketchEditOp, not a ReplayOp). Falls through
        // to the generic ReplayOp path on any parse failure.
        std::unique_ptr<Operation> op;
        if (st.typeId == "sketchedit" && !st.params.empty()) {
            op = ProjectIO::rehydrateSketchEditOp(st.params, *m_document);
        }

        // Backward-compat: boolean/delete steps written before they serialised
        // params have an empty blob, so they'd reload as baked ReplayOps and
        // silently overwrite any edit made to an UPSTREAM step (e.g. a fillet
        // feeding a union). Synthesise a params blob from the step's body diff
        // - target = the modified body, tool/victim = the deleted body - plus
        // the boolean mode parsed from the saved description. New projects carry
        // real params and skip this path.
        std::string params = st.params;
        if (params.empty()) {
            char buf[320];
            if (st.typeId == "boolean" && reload.modifiedBefore.size() == 1 &&
                reload.deletedBefore.size() == 1) {
                int mode = st.description.find("Subtract")  != std::string::npos ? 1
                         : st.description.find("Intersect") != std::string::npos ? 2 : 0;
                std::snprintf(buf, sizeof(buf), "target=%d;tool=%d;mode=%d",
                              reload.modifiedBefore[0].first,
                              reload.deletedBefore[0].first, mode);
                params = buf;
            } else if (st.typeId == "delete" && reload.deletedBefore.size() == 1) {
                std::snprintf(buf, sizeof(buf), "body=%d",
                              reload.deletedBefore[0].first);
                params = buf;
            } else if (st.typeId == "transform" &&
                       reload.modifiedBefore.size() == 1 &&
                       reload.modifiedAfter.size() == 1) {
                // Recover the rigid transform from the before/after snapshots so
                // the step reloads as a real op that re-applies to the LIVE body
                // (instead of a baked ReplayOp that overwrites upstream edits).
                gp_Trsf t;
                if (TransformOp::rigidTrsfBetween(reload.modifiedBefore[0].second,
                                                  reload.modifiedAfter[0].second, t)) {
                    std::snprintf(buf, sizeof(buf),
                        "body=%d;raw=%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g",
                        reload.modifiedBefore[0].first,
                        t.Value(1,1), t.Value(1,2), t.Value(1,3), t.Value(1,4),
                        t.Value(2,1), t.Value(2,2), t.Value(2,3), t.Value(2,4),
                        t.Value(3,1), t.Value(3,2), t.Value(3,3), t.Value(3,4));
                    params = buf;
                }
            }
        }

        // Generic factory path: build the real op from typeId, restore its
        // parameters, then its post-execution state. Only ops that opt into
        // rehydrateFromReload() (returning true) come back editable; everyone
        // else falls through to the baked ReplayOp below, unchanged.
        if (!op && !params.empty() && !st.offOutdated) {
            sketches.at(stepNo - 1);
            auto candidate = OperationFactory::create(st.typeId);
            if (candidate && candidate->deserializeParams(params) &&
                candidate->rehydrateFromReload(reload, *m_document)) {
                op = std::move(candidate);
                sketches.completeMove(stepNo - 1, *op);
                // Per-step reload tracing is --verbose only (fires once per
                // history step on every project load); the one-line [Reload]
                // health summary below stays always-on for bug reports.
                if (materializr::isVerbose())
                    std::fprintf(stderr, "[Reload] step '%s' (%s): rehydrated as "
                                         "real op (created=%zu modified=%zu)\n",
                                 st.name.c_str(), st.typeId.c_str(),
                                 reload.created.size(), reload.modifiedBefore.size());
            }
            sketches.at(totalSteps);
        }
        if (!op) {
            const bool affectsBody = !st.changed.empty() || !st.deleted.empty();
            if (affectsBody) ++bakedBodySteps; else ++bakedSketchSteps;
            if (materializr::isVerbose())
                std::fprintf(stderr, "[Reload] step '%s' (%s): baked ReplayOp "
                                     "(params=%s, affectsBody=%d)\n",
                             st.name.c_str(), st.typeId.c_str(),
                             st.params.empty() ? "none" : "present", (int)affectsBody);
            op = std::make_unique<ReplayOp>(
                st.typeId, st.name, st.description,
                std::move(before), std::move(after));
            // Carry the saved blob into the ReplayOp so future loaders /
            // editors can still see it.
            if (!st.params.empty())
                static_cast<ReplayOp*>(op.get())->setStoredParams(st.params);
        }
        if (const auto* mirror = dynamic_cast<const MirrorOp*>(op.get()))
            if (mirror->planeIsAGuess()) ++unsureMirrors;
        op->setEnabled(st.enabled);
        op->setCascadeSuspended(st.suspended && !st.enabled);
        // Restore the original timestamp so the HistoryPanel's date grouping
        // is preserved across reload. Legacy projects (timestamp == 0) get
        // bumped to "yesterday" so they group under that header instead of
        // landing on today and mixing with new work.
        if (st.timestampUnix > 0) {
            op->setTimestamp(std::chrono::system_clock::time_point{
                std::chrono::seconds{st.timestampUnix}});
        } else {
            op->setTimestamp(std::chrono::system_clock::now() -
                             std::chrono::hours{24});
        }
        m_history->pushExecuted(std::move(op), *m_document);
        // Which steps a slow load spends its time in (a 52-step project took
        // 12 s on desktop and ~32 s on a tablet, almost all of it here).
        if (materializr::isVerbose()) {
            const auto stepMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - stepT0).count();
            if (stepMs >= 50)
                std::fprintf(stderr, "[Reload] step %d '%s' (%s) took %lld ms\n",
                             static_cast<int>(stepNo), st.name.c_str(), st.typeId.c_str(),
                             static_cast<long long>(stepMs));
        }
    }

    // After all ops are rehydrated, the document bodies reflect their final state
    // (potentially after downstream Transforms). Re-resolve each fillet/chamfer's
    // generated-face indices against the final body so ownsFace() matches the
    // face positions the user actually sees and can click.
    materializr::refreshAllEdgeOpFaces(*m_history, *m_document);

    // Retrofit generative anchors onto fillets/chamfers loaded from a project
    // that predates the feature (their saved params carry no anchor= key). Do
    // it now, while their edges are still valid against the loaded body - the
    // user's next sketch edit would otherwise break the rebind before anchors
    // could ever be captured. Source sketch is derived from the body links.
    if (m_history) {
        auto links = sketchBodyLinks();
        for (int i = 0; i < m_history->stepCount(); ++i) {
            Operation* op = const_cast<Operation*>(m_history->getStep(i));
            if (auto* f = dynamic_cast<FilletOp*>(op)) {
                if (f->getSourceSketch() < 0)
                    for (const auto& [sid, bodies] : links)
                        if (bodies.count(f->getBodyId())) { f->setSourceSketch(sid); break; }
                f->ensureAnchors(*m_document);
            } else if (auto* c = dynamic_cast<ChamferOp*>(op)) {
                if (c->getSourceSketch() < 0)
                    for (const auto& [sid, bodies] : links)
                        if (bodies.count(c->getBodyId())) { c->setSourceSketch(sid); break; }
                c->ensureAnchors(*m_document);
            }
        }
    }

    // Health report. Two sources of non-editable geometry:
    //  • baked body-affecting STEPS (an op that didn't round-trip), and
    //  • base bodies in the INITIAL STATE that are not touched by any history
    //    step - geometry with no construction history (truly imported or frozen).
    //
    // A body in initialState that IS later modified by a step (common when the
    // project was saved mid-undo, causing a push/pull to lose its created-body
    // tracking) is NOT truly frozen: the ops still drive it. Count only bodies
    // that no step's diff references at all.
    std::set<int> touchedByOps;
    for (const auto& st : hist.steps) {
        for (const auto& [id, shp] : st.changed) touchedByOps.insert(id);
    }
    int frozenBodies = 0;
    for (const auto& [id, shp] : hist.initialState) {
        if (!touchedByOps.count(id)) ++frozenBodies;
    }
    std::fprintf(stderr,
        "[Reload] health: %d steps, %d baked body-features, %d baked sketch-edits, "
        "%zu base bodies (%d truly frozen, %zu op-driven phantoms)\n",
        static_cast<int>(hist.steps.size()), bakedBodySteps, bakedSketchSteps,
        hist.initialState.size(), frozenBodies,
        hist.initialState.size() - static_cast<std::size_t>(frozenBodies));
    const int nonEditable = bakedBodySteps + frozenBodies;
    // Only warn about frozen geometry if the file predates version tagging
    // (no SAVED_BY line). A file that WAS saved by a versioned build is current
    // - phantom initialState bodies in it are save-tracking artifacts, not a
    // true format downgrade, so we must not call it "older format".
    if (nonEditable > 0 && savedByVersion.empty()) {
        const int n = frozenBodies > 0 ? frozenBodies : bakedBodySteps;
        const std::string msg = materializr::trFormat(frozenBodies > 0
            ? "This project was saved in an older format: %d body(ies) are frozen "
              "and can't be edited by value. The shapes are intact - to change a "
              "baked round/chamfer, select its face and use Remove Feature to "
              "restore the sharp edge, then redo it. New saves won't have this."
            : "This project was saved in an older format: %d feature(s) are frozen "
              "and can't be edited by value. The shapes are intact - to change a "
              "baked round/chamfer, select its face and use Remove Feature to "
              "restore the sharp edge, then redo it. New saves won't have this.", n);
        showToast(msg, 9.0);
    } else if (unsureMirrors > 0) {
        showToast(materializr::trFormat(
            "This project was saved by an older version, which did not store the "
            "plane of a Mirror step. It could not be found for %d step(s): check "
            "Mirror Plane in History before you change an earlier step.",
            unsureMirrors), 9.0);
    }
}

bool Application::loadProjectAt(const std::string& path) {
    if (path.empty()) return false;
    m_document->clear();
    m_history->clear();
    m_selection->clear();
    // The tab is nobody's until the load is through. It kept the name and the file
    // of the project before: when the new one could not be read, the next Save, or
    // the periodic autosave, wrote an empty project over that file.
    m_currentProjectPath.clear();
    m_currentProjectName.clear();
    markSaved();
    // Every cached highlight tessellation belongs to the outgoing project's
    // shapes - drop them (the entries pin their TShapes alive; see
    // SelectionHighlight::clearCaches).
    if (m_selectionHighlight) m_selectionHighlight->clearCaches();
    // Same for the static-sketch GPU buffers (keyed on the outgoing
    // project's sketch pointers; signature validation makes staleness
    // harmless, but the GPU memory belongs to dead sketches).
    if (m_sketchRenderer) m_sketchRenderer->clearCache();
    ProjectHistory hist;
    const auto tParse = std::chrono::steady_clock::now();
    auto result = ProjectIO::load(path, *m_document, &hist);
    if (!result.success) {
        std::fprintf(stderr, "Load failed: %s\n", result.errorMessage.c_str());
        m_document->clear();   // part of the bad file can be in it
        m_meshesDirty = true;
        return false;
    }
    const auto tPrewarm = std::chrono::steady_clock::now();
    prewarmMeshPool([this]{ return m_document->getAllBodyIds(); },
                    "Preparing view\xE2\x80\xA6", "load-parmesh");
    const auto tRebuild = std::chrono::steady_clock::now();
    rebuildHistoryFromProject(hist, result.savedByVersion);
    if (materializr::isVerbose()) {
        auto ms = [](std::chrono::steady_clock::duration d) {
            return static_cast<long long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(d).count());
        };
        std::fprintf(stderr, "[load-timing] read=%lld ms  mesh-prewarm=%lld ms  history=%lld ms\n",
                     ms(tPrewarm - tParse), ms(tRebuild - tPrewarm),
                     ms(std::chrono::steady_clock::now() - tRebuild));
    }
    // A reopened project should sit at the history tip with no redo stack - a
    // phantom redo tail would, e.g., block autosave (which won't save below-tip).
    m_history->dropRedoTail();
    m_currentProjectPath = path;
    m_currentProjectName.clear();   // callers adopting a doc URI set it after
    markSaved();
    m_meshesDirty = true;
    // Builds up to 1.8.0-beta.2 let edits made through the sketch tools (a new
    // circle, a typed dimension, trim, offset, mirror) skip the model, so a file
    // saved from one can hold a body that does not match its sketch (#170). Up to
    // 1.8.0-beta.5 a file could also be SAVED while edits still waited for Finish
    // on a heavy model (see flushPendingCascadesBeforeSave). Follow
    // the sketches once after opening such a file; it is silent unless a body
    // actually changes, and a replay that cannot follow leaves the model as saved.
    m_projectSavedBy = result.savedByVersion;
    m_resyncedAtLoad = !result.savedByVersion.empty() &&
        UpdateChecker::compareVersions(result.savedByVersion, "1.8.0-beta.5") <= 0;
    if (m_resyncedAtLoad)
        resyncModelToSketches(/*manual=*/false);
    // Home view = the ViewCube Home button: default isometric orientation AND
    // zoom-to-fit the loaded geometry (computed from the OCCT body bounds, which
    // are ready now). Plain Camera::reset() only sets a fixed (5,5,5) eye that
    // ignores the model's size/position, leaving it zoomed-in or off-screen.
    handleViewCubeAction(static_cast<int>(ViewCubeAction::FrontTopRight));

    // m_sourceFace (the TopoDS_Face the sketch was drawn on) isn't part of
    // the project file - only the plane and sourceBodyId are. Re-derive it
    // for every loaded sketch so Sketch::buildRegions can union the host
    // face's wires (holes, fillets) into the sketch profile.
    for (int sid : m_document->getAllSketchIds()) {
        ensureSketchSourceFace(sid);
    }

    std::fprintf(stdout, "Loaded %d bodies, %d history steps from %s\n",
                 result.bodiesLoaded, static_cast<int>(hist.steps.size()),
                 path.c_str());
    // (Plane re-sync happens automatically - ConstructionPlanePlugin's
    // PlaneAddedEvent subscriber flips its own dirty flag during the
    // history replay above.)
    // Persist as the last-open project so the next launch can auto-reopen it.
    saveAppSettings();
    // A project is on screen now - the landing page's job is done.
    if (m_landingPage) m_landingPage->setVisible(false);
    return true;
}

bool Application::loadProjectWithProgress(const std::string& path) {
    // Speed log: the open starts here, at the pass that runs the queued load;
    // time in the file picker is not part of it.
    m_perfLog.begin(materializr::PerfSpan::Open, m_perfLoopStart, platformTicksNs());
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::duration d) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(d).count();
    };
    // Show something immediately so the window isn't a frozen blank. Start the
    // latch clear: a Cancel/Escape left over from an earlier op would otherwise
    // make every progress frame below return without drawing OR pumping.
    // Two clocks: tTotal spans the whole user-visible interval, from before
    // the first frame; t0 starts after it, so parse+history excludes that
    // frame and first-frame reports it. The four numbers reconcile within
    // millisecond rounding (each interval is truncated independently).
    auto tTotal = clock::now();
    m_progressCancelled = false;
    renderProgressFrame(-1.0f, "Loading project\xE2\x80\xA6");

    struct PumpGuard {
        bool& flag;
        bool previous;
        ~PumpGuard() { flag = previous; }
    } guard{m_pumpMeshProgress, m_pumpMeshProgress};
    m_pumpMeshProgress = true;
    auto t0 = clock::now();
    bool ok = loadProjectAt(path);   // ProjectIO::load (BREP read) + history rebuild
    auto t1 = clock::now();
    if (ok) {
        // Tessellate up front HERE (between frames) so the per-body progress
        // frames are safe, instead of letting the first render frame block.
        // The disk mesh cache is consulted for this pass only (MeshDiskCache.h).
        materializr::meshcache::LoadScope meshCacheScope;
        rebuildMeshes();
        m_meshesDirty = false;
    }
    auto t2 = clock::now();
    std::fprintf(stderr, "[load-timing] first-frame=%lld ms  parse+history=%lld ms  "
                         "tessellate=%lld ms  total=%lld ms\n",
                 static_cast<long long>(ms(t0 - tTotal)),
                 static_cast<long long>(ms(t1 - t0)),
                 static_cast<long long>(ms(t2 - t1)),
                 static_cast<long long>(ms(t2 - tTotal)));
    // end(Ok) defers the write until the result is on screen; Failed writes now.
    m_perfLog.end(ok ? materializr::PerfResult::Ok : materializr::PerfResult::Failed,
                  platformTicksNs());
    return ok;
}

void Application::addRecentProject(const std::string& ref, const std::string& name) {
    if (ref.empty()) return;
    constexpr size_t kMaxRecents = 10;
    // Drop any existing entry with the same ref, then push this to the front.
    for (auto it = m_recentProjects.begin(); it != m_recentProjects.end(); ) {
        if (it->ref == ref) it = m_recentProjects.erase(it);
        else                ++it;
    }
    AppSettings::RecentProject rp;
    rp.ref  = ref;
    rp.name = name.empty() ? ref : name;
    m_recentProjects.insert(m_recentProjects.begin(), rp);
    if (m_recentProjects.size() > kMaxRecents)
        m_recentProjects.resize(kMaxRecents);
    saveAppSettings();
}

void Application::removeRecentProject(const std::string& ref) {
    bool changed = false;
    for (auto it = m_recentProjects.begin(); it != m_recentProjects.end(); ) {
        if (it->ref == ref) { it = m_recentProjects.erase(it); changed = true; }
        else                ++it;
    }
    if (changed) saveAppSettings();
}

void Application::guardedOpen(std::function<void()> doOpen, bool closingTab) {
    if (!isDirty()) { doOpen(); return; }
    // Unsaved changes: defer the open until the save prompt resolves so we never
    // silently discard work (this also closes the same gap on the Open dialog).
    m_pendingOpenAction = std::move(doOpen);
    m_pendingActionClosesTab = closingTab;
    m_postSaveAction = PostSaveAction::OpenProject;
    m_showSavePrompt = true;
}

void Application::openRecentProject(const AppSettings::RecentProject& r) {
    // Copy first: addRecentProject/removeRecentProject mutate m_recentProjects,
    // which may be the vector backing the reference `r`.
    const std::string ref  = r.ref;
    const std::string name = r.name;
    // One project, one tab. Every recent-open route lands here - the home
    // screen's tiles, the "+" dropdown, the File menu - so the guard sits here
    // rather than at each of them.
    if (focusExistingProject(ref)) return;
    // The load itself runs between frames (m_deferredHeavy), through the same
    // progress path as the startup auto-open: a loading bar, frames pumped
    // while history rebuilds, and the disk mesh cache consulted. Loaded inline
    // here it froze the window for the whole open - most of a minute for a
    // 52-step project on a tablet - with no sign it was working.
    guardedOpen([this, ref, name]() { m_deferredHeavy.queue([this, ref, name]() {
#if defined(MZ_MOBILE)
        // ref is a persisted SAF content:// URI - resolve to a temp file, no picker.
        std::string tmp = materializr::mobileOpenUri(ref);
        if (tmp.empty()) {
            showToast(materializr::trFormat("Couldn't open \"%s\" - access may have been revoked.", name));
            removeRecentProject(ref);
            return;
        }
        // A BACKUP copy, served because the document is gone or disowned -
        // real content, but not what that URI holds now. Keeping the URI as
        // the save target would let the next quick-save truncate a document
        // we never read (or recreate one the user deliberately deleted), so
        // the project comes back UNLINKED: saving prompts for a destination.
        const bool viaFallback = materializr::mobileLastOpenWasFallback();
        if (loadProjectWithProgress(tmp)) {
            addRecentProject(ref, name);  // bump to front
            // The resolved temp is peekable even though the content: ref is
            // not - harvest the embedded thumbnail into the cache so this
            // project's landing tile fills in from the next show onward.
            {
                std::vector<uint8_t> png;
                if (ProjectIO::peekThumbnail(tmp, png))
                    cacheProjectThumbnail(ref, png);
            }
#if defined(__ANDROID__)
            if (viaFallback) {
                m_currentProjectPath.clear();   // Save → picker, not overwrite
                m_currentProjectName = name;
                showToast(materializr::trFormat(
                    "Opened a local backup of \"%s\" - the original is gone. Save to keep it.", name));
            } else {
                // Track the DOCUMENT as the project identity so quick-save
                // writes back to the real file (loadProjectAt stored the
                // cache temp).
                m_currentProjectPath = ref;
                m_currentProjectName = name;
            }
            saveAppSettings();            // lastProjectPath -> the real ref
#endif
        }
        else { showToast(materializr::trFormat("Failed to open \"%s\".", name)); removeRecentProject(ref); }
#else
        if (loadProjectWithProgress(ref)) addRecentProject(ref, name);  // bump to front
        else {
            showToast(materializr::trFormat("Couldn't open \"%s\" - the file may have moved or been deleted.", name));
            removeRecentProject(ref);
        }
#endif
    }); });
}

// `fromHome`: asked for on the Home Screen, which stays up while the picker is open and
// only goes away once a file has been chosen - hiding it first showed whatever tab sat
// behind it, and left the user there if they cancelled (#184).
void Application::loadProject(bool fromHome) {
    FileDialogs::openFile("Open Project",
        {{"Materializr Project", "*.mzr *.materializr"}, {"All Files", "*"}},
        [this, fromHome](const std::string& path) {
            if (path.empty()) return;
            if (fromHome && m_landingPage) m_landingPage->setVisible(false);
            openProjectPath(path);
        });
}

// The picker first, the tab after: a tab made beforehand was an empty "Untitled" left
// behind when the picker was cancelled, and sat in the way when it was not (#184). The
// file goes into a tab of its own unless the open one is untouched, and an already-open
// project just gets its tab shown.
void Application::loadProjectIntoNewTab(bool fromHome) {
    FileDialogs::openFile("Open Project",
        {{"Materializr Project", "*.mzr *.materializr"}, {"All Files", "*"}},
        [this, fromHome](const std::string& path) {
            if (path.empty()) return;
            if (fromHome && m_landingPage) m_landingPage->setVisible(false);
            m_tabSwitchFromHome = fromHome;
            openProjectInNewTab(path);
            m_tabSwitchFromHome = false;
        });
}

void Application::openProjectPath(const std::string& path) {
    if (path.empty()) return;
    // Picking a file that is already open in another tab focuses it
    // instead of making a second one. Checked here, after the picker,
    // because that is the first moment the file is known.
    //
    // Compare on the same IDENTITY a tab stores. On mobile that is the
    // SAF content:// URI, not `path` - the picker hands back a cache
    // temp it copied the document into, and a fresh temp per open would
    // never match anything. The URI is already readable here: the
    // poll that produced `path` only fires once the Java side has
    // opened the document and recorded it.
    std::string ident = path;
#if defined(MZ_MOBILE)
    {
        const std::string uri = materializr::mobileLastDocUri();
        if (!uri.empty()) ident = uri;
    }
#endif
    if (focusExistingProject(ident)) return;
    // Guard unsaved changes (the picked path is captured for after the
    // save prompt resolves), then load + record in Open Recent.
    // Between frames with a progress bar - see openRecentProject.
    guardedOpen([this, path]() { m_deferredHeavy.queue([this, path]() {
        if (!loadProjectWithProgress(path)) {   // damaged, or not a project at all
            showToast(materializr::trFormat("Failed to open \"%s\".",
                                            std::filesystem::path(path).filename().string()), 9.0);
            return;
        }
        // Record with a *persistable* ref: the SAF content:// URI on
        // Android (the `path` is a throwaway temp there), the real path
        // on desktop.
        std::string ref, name;
#if defined(MZ_MOBILE)
        ref  = materializr::mobileLastDocUri();
        name = materializr::mobileLastDocName();
        if (ref.empty()) ref = path; // fallback (non-persistable provider)
#if defined(__ANDROID__)
        // Same identity adoption as Open Recent: quick-save must reach
        // the picked document, not the cache temp it was read from.
        if (ref.rfind("content:", 0) == 0) {
            m_currentProjectPath = ref;
            m_currentProjectName =
                name.empty()
                    ? std::filesystem::path(path).filename().string()
                    : name;
            saveAppSettings();
        }
#endif
#else
        ref = path;
#endif
        if (name.empty()) name = std::filesystem::path(path).filename().string();
        addRecentProject(ref, name);
    }); });
}

void Application::openAtStart(const std::vector<std::string>& files) {
    for (const std::string& f : files) {
        // Absolute, because the path is kept: as the save target and in Open Recent.
        std::error_code ec;
        std::filesystem::path full = std::filesystem::absolute(f, ec);
        if (ec) full = f;
        // Without "../", so that a project that is already open is recognised.
        const std::filesystem::path plain = full.lexically_normal();
        if (std::filesystem::equivalent(plain, full, ec)) full = plain;
        m_window->addDroppedFile(full.string());
    }
}

void Application::openProjectInNewTab(const std::string& path) {
    if (path.empty()) return;
    // One project, one tab - and check BEFORE creating a tab, so an
    // already-open project never leaves an empty one behind.
    if (focusExistingProject(path)) return;
    // A fresh untouched workspace is the natural landing spot; otherwise a
    // new tab (a refused switch, e.g. mid-sketch, has already toasted). It is not
    // free while a project is still queued to load into it: of two files opened
    // together, the second used to replace the first.
    if (!(activeSessionIsScratch() && m_deferredHeavy.empty()) && !openNewTab()) return;
    openProjectPath(path);
}

void Application::closeProject() {
    // If nothing to lose, close immediately. If autosave is on and the project
    // already has a path, autosave quietly before closing. Otherwise (dirty +
    // no autosave) route through the save-prompt with CloseProject intent.
    if (!isDirty()) { doCloseProject(); return; }
    // The quiet-autosave shortcut only applies at the history tip - saving in
    // an undone state would silently drop the redo tail from the file (only
    // applied steps persist). Below the tip, fall through to the explicit
    // prompt so losing those steps is the user's call, not autosave's.
    if (m_autosaveEnabled && !m_currentProjectPath.empty() &&
        !(m_history && m_history->canRedo()) && saveProjectQuick()) {
        doCloseProject();
        return;
    }
    // Not saved: ask, so that leaving without it is the user's call.
    m_postSaveAction = PostSaveAction::CloseProject;
    m_showSavePrompt = true;
}

void Application::doCloseProject() {
    m_document->clear();
    m_history->clear();
    m_selection->clear();
    m_currentProjectPath.clear();
    m_currentProjectName.clear();
    m_savedMark = m_history->contentMark();
    m_unsavedNonHistoryChanges = false;
    m_meshesDirty = true;
    // Home view (empty scene → sensible default at origin), same as ViewCube Home.
    handleViewCubeAction(static_cast<int>(ViewCubeAction::FrontTopRight));
    // Persist: lastProjectPath now empty → no auto-open on next launch.
    saveAppSettings();
}

bool Application::isDirty() const {
    return (m_history && m_history->contentMark() != m_savedMark)
        || m_unsavedNonHistoryChanges;
}

void Application::markDirty() {
    m_unsavedNonHistoryChanges = true;
    // Recovery debounce: remember WHEN the newest change landed so the
    // crash-recovery writer can snapshot once things settle (see
    // writeProjectRecoveryIfDue), instead of re-gzipping on a timer.
    m_lastChangeSeenAt = platformTicksMs() / 1000.0;
}

void Application::markSaved() {
    m_savedMark = m_history ? m_history->contentMark() : History::ContentMark{};
    m_unsavedNonHistoryChanges = false;
}

void Application::clearRecoveryAfterSave(int recoveryIndex) {
    // Call only once the save is durable. The snapshot used to stay until a clean
    // exit - which Android rarely gives an app - so the next start offered saved
    // work as "unsaved". The next change writes a new one.
    int tabs = 0;
    const ProjectSession* saved = nullptr;
    for (const auto& s : m_sessions)
        if (s->recoveryIndex == recoveryIndex) { ++tabs; saved = s.get(); }
    if (tabs > 1) return;   // past kMaxSessionsPerSlot tabs share the last index
    m_sketchDraftHold.tabSettled(saved);
    materializr::clearProjectRecovery(recoveryIndex);
}

void Application::requestClose() {
    if (m_confirmedClose) return;
    if (!isDirty()) { m_confirmedClose = true; return; }
    // Same quiet-autosave shortcut as closeProject() - duplicated here rather
    // than shared because this is the OS/window-quit path, not a project
    // close, so there's no PostSaveAction to route through. Without this,
    // "Autosave on close" only ever fired when closing a project explicitly
    // and every quit still hit the modal regardless of the setting (Steve's
    // report: "it doesn't autosave but rather prompts you"). Same tip-only
    // guard: below the history tip, a quiet save would silently drop the
    // redo tail, so fall through to the prompt there too.
    if (m_autosaveEnabled && !m_currentProjectPath.empty() &&
        !(m_history && m_history->canRedo()) && saveProjectQuick()) {
        m_confirmedClose = true;
        return;
    }
    m_showSavePrompt = true;
    m_closeAfterSave = false;
    m_window->requestClose(false);
}

void Application::renderSavePrompt() {
    if (m_showSavePrompt) {
        ImGui::OpenPopup("Unsaved Changes");
        m_showSavePrompt = false; // OpenPopup latches; only call once per request
    }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const char* prompt;
        switch (m_postSaveAction) {
            case PostSaveAction::CloseProject:
                prompt = "You have unsaved changes. Save before closing the project?"; break;
            case PostSaveAction::OpenProject:
                prompt = m_pendingActionClosesTab
                    ? "You have unsaved changes. Save before closing this tab?"
                    : "You have unsaved changes. Save before opening another project?";
                break;
            default:
                prompt = "You have unsaved changes. Save before exiting?"; break;
        }
        ImGui::Text("%s", prompt);
        ImGui::Separator();
        if (ImGui::Button(materializr::tr("Save"), materializr::uiSz(100, 0))) {
            m_closeAfterSave = true;
            saveProjectQuick();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Don't Save"), materializr::uiSz(100, 0))) {
            if (m_postSaveAction == PostSaveAction::CloseProject) {
                doCloseProject();
                m_postSaveAction = PostSaveAction::None;
            } else if (m_postSaveAction == PostSaveAction::OpenProject) {
                auto act = std::move(m_pendingOpenAction);
                m_pendingOpenAction = nullptr;
                m_postSaveAction = PostSaveAction::None;
                if (act) act();
            } else {
                m_confirmedClose = true;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(100, 0))) {
            m_closeAfterSave = false;
            m_pendingOpenAction = nullptr;
            m_postSaveAction = PostSaveAction::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Application::importStepFile() {
    // Ctrl+I's own path (see handleShortcuts) - StepIOPlugin's menu entry is
    // the other caller of StepIO::import. Both go through queueHeavyImport,
    // which pumps the window during the (usually dominant) tessellation
    // phase. StepIO::import's own parse still runs uninterrupted on the main
    // thread first - a known, unaddressed gap on a STEP file whose parse
    // itself is slow, not just its body count.
    FileDialogs::openFile("Import STEP",
        {{"STEP Files", "*.step *.stp *.STEP *.STP"}},
        [this](const std::string& path) {
            if (path.empty()) return;
            queueHeavyImport("Importing STEP\xE2\x80\xA6", [this, path]() {
                auto result = StepIO::import(path, *m_document);
                if (!result.success) {
                    std::fprintf(stderr, "Import failed: %s\n", result.errorMessage.c_str());
                    return false;
                }
                std::fprintf(stdout, "Imported %d bodies from %s\n", result.bodiesImported, path.c_str());
                return true;
            });
        });
}

void Application::queueHeavyImport(std::string message, std::function<bool()> importFn) {
    // Shared by any import that can add many bodies at once (STEP today):
    // defer the call itself, then mesh under the same pool+pump machinery
    // loadProjectAt uses, instead of a plain m_meshesDirty=true that leaves
    // the next full rebuild to tessellate everything serially on the main
    // thread - see the STEP-import freeze this was written for.
    m_deferredHeavy.queue([this, message = std::move(message), importFn = std::move(importFn)]() {
        // Honour Cancel on the initial indeterminate frame, same as
        // commitStlImport: importing anyway would make the button look broken.
        if (renderProgressFrame(-1.0f, message.c_str())) return;
        // Speed log: only an import that was not cancelled at once counts.
        m_perfLog.begin(materializr::PerfSpan::Import, m_perfLoopStart, platformTicksNs());
        // loadProjectAt's identical pool-prewarm block is safe scanning EVERY
        // body because a fresh load is guaranteed bare (ProjectIO never
        // persists a triangulation). This caller runs against a live,
        // possibly-populated document, so a pre-existing body whose mesh
        // cache happens to miss isPreMeshed would otherwise be handed to the
        // pool's uncleaned BRepMesh_IncrementalMesh path - safe only for
        // never-before-meshed shapes. Snapshot before/after and mesh only
        // what this import actually added.
        const auto before = m_document->getAllBodyIds();
        const std::set<int> beforeIds(before.begin(), before.end());
        const bool importOk = importFn();
        // A callback, not a precomputed vector, called fresh each time: both
        // StepIO::import and IgesIO::import add bodies in a loop and only
        // report failure when a LATER shape/entity fails (IGES's own
        // kMaxEntities cap trips mid-loop; a STEP file can throw mid-parse
        // too), so importFn() returning false does not mean the Document is
        // unchanged. This used to be checked only on the success path,
        // silently orphaning whatever was added before the failure point:
        // invisible (never meshed), untracked by autosave, until some
        // unrelated later action happened to flag a rebuild.
        auto newIdsNow = [this, &beforeIds] {
            std::vector<int> ids;
            for (int id : m_document->getAllBodyIds())
                if (!beforeIds.count(id)) ids.push_back(id);
            return ids;
        };
        if (!importOk && newIdsNow().empty()) {
            m_perfLog.end(materializr::PerfResult::Failed, platformTicksNs());
            showToast(materializr::tr("Import failed."), 6.0);
            return;
        }
        markDirty();
        // The import only touched the Document; without this, rebuildMeshes()
        // below is a no-op (neither m_meshesDirty nor m_dirtyBodyIds is set)
        // and the new bodies never reach the renderer until something
        // unrelated later flips the flag.
        m_meshesDirty = true;
        struct PumpGuard {
            bool& flag;
            bool previous;
            ~PumpGuard() { flag = previous; }
        } guard{m_pumpMeshProgress, m_pumpMeshProgress};
        m_pumpMeshProgress = true;
        const bool cancelled = prewarmMeshPool([this, beforeIds]{
                            std::vector<int> newIds;
                            for (int id : m_document->getAllBodyIds())
                                if (!beforeIds.count(id)) newIds.push_back(id); // see comment above
                            return newIds;
                        }, message.c_str(), "heavy-parmesh");
        if (cancelled) {
            // Honour Cancel for real: the pool's own job loop can't be
            // interrupted mid-flight (see prewarmMeshPool), so tessellation
            // already dispatched still runs to completion, but discard its
            // RESULT rather than silently keeping bodies the user asked to
            // cancel - previously Cancel here did nothing observable.
            for (int id : newIdsNow()) m_document->removeBody(id);
            m_meshesDirty = false;
            m_perfLog.end(materializr::PerfResult::Cancelled, platformTicksNs());
            showToast(materializr::tr("Import cancelled."), 4.0);
            return;
        }
        if (!importOk) {
            showToast(materializr::tr("Import failed partway through - kept the bodies "
                                      "added before the error."), 6.0);
        }
        rebuildMeshes();
        m_meshesDirty = false;
        frameImportedBodies(newIdsNow());
        // A partial failure lands here too: importOk decides the result.
        m_perfLog.end(importOk ? materializr::PerfResult::Ok : materializr::PerfResult::Failed,
                      platformTicksNs());
    });
}

void Application::frameImportedBodies(const std::vector<int>& ids) {
    if (!m_viewport || ids.empty()) return;
    Bnd_Box box;
    for (int id : ids) {
        if (!m_document->isBodyVisible(id)) continue;
        try { BRepBndLib::Add(m_document->getBody(id), box); } catch (...) {}
    }
    if (box.IsVoid()) return;
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    m_viewport->getCamera().animateToFit(
        glm::vec3(static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(z0)),
        glm::vec3(static_cast<float>(x1), static_cast<float>(y1), static_cast<float>(z1)));
}

void Application::exportStepFile() {
    FileDialogs::saveFile("Export STEP", "export.step",
        {{"STEP Files", "*.step *.stp"}},
        [this](std::string path) {
            if (path.empty()) return;
            // Keep a STEP extension - accept either .step or .stp; append
            // .step only when the typed name has neither.
            std::string ext = std::filesystem::path(path).extension().string();
            if (ext != ".step" && ext != ".stp") path += ".step";
            auto result = StepIO::exportFile(path, *m_document);
            if (result.success) std::fprintf(stdout, "Exported to %s\n", path.c_str());
            else std::fprintf(stderr, "Export failed: %s\n", result.errorMessage.c_str());
        });
}

void Application::exportBodyAsStl(int bodyId) {
    if (!m_document || bodyId < 0) return;
    // Build a safe default filename from the body's name. Strip / replace
    // characters that the OS would reject in a filename so the dialog
    // doesn't open with an invalid suggestion the user has to fix.
    std::string name = m_document->getBodyName(bodyId);
    if (name.empty()) name = "body-" + std::to_string(bodyId);
    for (char& ch : name) {
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' ||
            ch == '"' || ch == '<' || ch == '>' || ch == '|') ch = '_';
    }
    std::string defaultFile = name + ".stl";

    TopoDS_Shape shape;
    try { shape = m_document->getBody(bodyId); } catch (...) {}
    if (shape.IsNull()) {
        std::fprintf(stderr, "Export STL: body %d has no geometry\n", bodyId);
        return;
    }

#if defined(MZ_MOBILE)
    // Touch: offer Share (to Drive/email/3D apps) or Save-to-device. Both context
    // menus (viewport long-press + Items panel) route here.
    FileDialogs::mobileExportShareOrSave(defaultFile, "application/octet-stream",
        [shape](const std::string& path) {
            auto result = StlExport::exportShape(path, shape);
            if (result.success)
                std::fprintf(stdout, "Exported %d triangles to %s\n",
                             result.triangleCount, path.c_str());
            else
                std::fprintf(stderr, "STL export failed: %s\n", result.errorMessage.c_str());
            return result.success;
        });
#else
    FileDialogs::saveFile("Export Body to STL", defaultFile,
        {{"STL Files", "*.stl"}},
        [shape](std::string path) {
            if (path.empty()) return;
            // Keep the .stl extension - pfd/zenity don't force it, so a typed
            // name with no extension saved a valid but extensionless file
            // (mirrors the .materializr project-save enforcement).
            if (std::filesystem::path(path).extension() != ".stl")
                path += ".stl";
            auto result = StlExport::exportShape(path, shape);
            if (result.success) {
                std::fprintf(stdout, "Exported %d triangles to %s\n",
                             result.triangleCount, path.c_str());
            } else {
                std::fprintf(stderr, "STL export failed: %s\n",
                             result.errorMessage.c_str());
            }
        });
#endif
}

void Application::exportBodiesAs(const std::vector<int>& bodyIds,
                                 const std::string& formatName) {
    if (!m_document || bodyIds.empty()) return;
    // Find the format's document exporter in the registry. exportFn is no use
    // here: it runs its own file dialog whose callback reads ctx.document()
    // frames later, which would export the WHOLE project instead of the
    // chosen bodies.
    const IOFormatContribution* fmt = nullptr;
    for (const auto& f : PluginRegistry::instance().ioFormats()) {
        if (f.name == formatName && f.exportDocFn) { fmt = &f; break; }
    }
    if (!fmt) { showToast(materializr::trFormat("Can't export to %s.", formatName)); return; }

    // A scratch document holding BAKED copies of the chosen bodies, at their
    // real positions - that's what makes a print-in-place assembly come out
    // as one file with the parts still where they belong. shared_ptr because
    // the dialog's callback runs frames later.
    auto scratch = std::make_shared<Document>();
    for (int id : bodyIds) {
        TopoDS_Shape s;
        try { s = m_document->getBody(id); } catch (...) {}
        if (s.IsNull()) continue;
        const int nid = scratch->addBody(s, m_document->getBodyName(id));
        scratch->setBodyColor(nid, m_document->getBodyColor(id));
        scratch->setBodyMaterial(nid, m_document->getBodyMaterial(id));
        scratch->setBodyPrint(nid, m_document->getBodyPrint(id));
    }
    if (scratch->getAllBodyIds().empty()) {
        showToast(materializr::tr("Nothing to export - those bodies have no geometry."));
        return;
    }

    // Default filename: the body's name for one, the project's for a set.
    std::string base;
    if (bodyIds.size() == 1) base = m_document->getBodyName(bodyIds.front());
    if (base.empty()) base = m_currentProjectName;
    if (base.empty()) base = "export";
    if (const auto dot = base.rfind('.'); dot != std::string::npos && dot > 0)
        base = base.substr(0, dot);          // drop a project extension
    for (char& ch : base)
        if (std::strchr("/\\:*?\"<>|", ch)) ch = '_';
    const std::string ext = fmt->extensions.empty() ? "dat" : fmt->extensions.front();
    const std::string defaultFile = base + "." + ext;

    auto write = [scratch, fmt, ext](std::string path) {
        if (path.empty()) return false;
        if (std::filesystem::path(path).extension() != "." + ext) path += "." + ext;
        const bool ok = fmt->exportDocFn(*scratch, path);
        std::fprintf(ok ? stdout : stderr, "%s %s\n",
                     ok ? "Exported" : "Export FAILED:", path.c_str());
        return ok;
    };
    const std::string title = bodyIds.size() > 1
        ? "Export " + std::to_string(bodyIds.size()) + " Bodies"
        : "Export Body";
    FileDialogs::exportFile(title, defaultFile, "application/octet-stream",
                            {{formatName + " Files", "*." + ext}}, write);
}

void Application::requestSketchExport(int sketchId, bool dxf) {
    if (!m_document || sketchId < 0) return;
    auto sketch = m_document->getSketch(sketchId);
    if (!sketch) return;
    SketchExportOptions opts;
    opts.greyFills = m_exportGreyFills;
    // Nothing to choose without fills: straight to the file dialog, as before.
    if (!sketch->hasFills()) {
        if (dxf) exportSketchAsDxf(sketchId, opts);
        else     exportSketchAsSvg(sketchId, opts);
        return;
    }
    // The export needs the sketch's regions. Start building them off-thread
    // now; the dialog gives the build the time it takes to be read.
    if (m_regionWorker) m_regionWorker->ensure(*sketch);
    m_sketchExportReq = {true, sketchId, dxf};
}

void Application::renderSketchExportDialog() {
    if (m_sketchExportReq.open) {
        ImGui::OpenPopup("###SketchExport");
        m_sketchExportReq.open = false; // OpenPopup latches; call it once per request
    }
    const std::string title =
        std::string(materializr::tr(m_sketchExportReq.dxf ? "Export Sketch as DXF"
                                                          : "Export Sketch as SVG")) +
        "###SketchExport";
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    auto sk = m_document ? m_document->getSketch(m_sketchExportReq.sketchId) : nullptr;
    if (!sk) { // deleted while the dialog was up
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    const int filled = sk->regionsCached()
        ? static_cast<int>(sk->filledRegionsCached().size())
        : static_cast<int>(sk->getFillAnchors().size());
    ImGui::Text(materializr::trf("Filled regions: %d"), filled);
    if (ImGui::Checkbox(materializr::tr("Fills in grey"), &m_exportGreyFills))
        saveAppSettings();
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(materializr::uiSz(340, 0).x);
        ImGui::TextUnformatted(materializr::tr(
            "Writes filled regions in grey so they stay distinct from the black "
            "outlines. Laser software can give each colour or layer its own "
            "operation, e.g. cut the outlines and engrave the grey. In SVG a "
            "fill is a solid shape; DXF has no solid fill, so it is written as "
            "closed outlines on a separate FILL layer. Off: fills keep the "
            "outline colour."));
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    ImGui::Separator();
    if (ImGui::Button(materializr::tr("Export"), materializr::uiSz(110, 0))) {
        SketchExportOptions opts;
        opts.greyFills = m_exportGreyFills;
        const int id = m_sketchExportReq.sketchId;
        const bool dxf = m_sketchExportReq.dxf;
        ImGui::CloseCurrentPopup();
        if (dxf) exportSketchAsDxf(id, opts);
        else     exportSketchAsSvg(id, opts);
    }
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(110, 0)))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void Application::exportSketchAsSvg(int sketchId, const SketchExportOptions& opts) {
    if (!m_document || sketchId < 0) return;
    auto sketch = m_document->getSketch(sketchId);
    if (!sketch) return;

    // Safe default filename from the sketch name (strip characters the OS rejects).
    std::string name = m_document->getSketchName(sketchId);
    if (name.empty()) name = "sketch-" + std::to_string(sketchId);
    for (char& ch : name) {
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' ||
            ch == '"' || ch == '<' || ch == '>' || ch == '|') ch = '_';
    }
    std::string defaultFile = name + ".svg";

    // Capture the shared_ptr so the (async) dialog callback can't dangle.
    auto sk = sketch;

    FileDialogs::exportFile("Export Sketch to SVG", defaultFile, "image/svg+xml",
        {{"SVG Files", "*.svg"}},
        [sk, opts](std::string path) {
            // Keep the .svg extension - the picker does not force it.
            if (std::filesystem::path(path).extension() != ".svg") path += ".svg";
            auto result = materializr::SvgExport::exportSketch(path, *sk, opts);
            if (result.success)
                std::fprintf(stdout, "Exported %d curve(s), %d fill(s) to %s\n",
                             result.curveCount, result.fillCount, path.c_str());
            else
                std::fprintf(stderr, "SVG export failed: %s\n", result.errorMessage.c_str());
            return result.success;
        });
}

void Application::exportSketchAsDxf(int sketchId, const SketchExportOptions& opts) {
    // The SVG twin (above) for the CAM/laser-cutter world: R12 DXF entities
    // in millimeters. Same name derivation and dialog flow.
    if (!m_document || sketchId < 0) return;
    auto sketch = m_document->getSketch(sketchId);
    if (!sketch) return;

    std::string name = m_document->getSketchName(sketchId);
    if (name.empty()) name = "sketch-" + std::to_string(sketchId);
    for (char& ch : name) {
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' ||
            ch == '"' || ch == '<' || ch == '>' || ch == '|') ch = '_';
    }
    std::string defaultFile = name + ".dxf";
    auto sk = sketch; // keep alive across the async dialog callback

    FileDialogs::exportFile("Export Sketch to DXF", defaultFile, "application/dxf",
        {{"DXF Files", "*.dxf"}},
        [sk, opts](std::string path) {
            // Keep the .dxf extension - the picker does not force it.
            if (std::filesystem::path(path).extension() != ".dxf") path += ".dxf";
            auto result = materializr::DxfExport::exportSketch(path, *sk, opts);
            if (result.success)
                std::fprintf(stdout, "Exported %d DXF entit%s to %s\n",
                             result.entityCount,
                             result.entityCount == 1 ? "y" : "ies", path.c_str());
            else
                std::fprintf(stderr, "DXF export failed: %s\n", result.errorMessage.c_str());
            return result.success;
        });
}

void Application::writeProjectRecoveryIfDue() {
    // Snapshot the whole project to the crash-recovery sidecar - including an
    // UNSAVED one, which the user-facing autosave can't touch (it needs a path).
    // Snapshots immediately when a new step commits (so a hang in the NEXT op's
    // preview loses nothing), else throttled for non-structural dirtiness.
    if (m_pendingProjectRecovery) return;      // don't clobber a snapshot we may restore
    if (!isDirty()) {                          // nothing unsaved to protect
        m_sketchDraftHold.tabSettled(&currentSession());
        return;
    }
    // Same guards as autosave: never snapshot a half-baked live preview / sketch,
    // and never below the history tip (the file only persists applied steps, so a
    // below-tip save would silently drop the redo tail).
    if (m_history && m_history->canRedo()) return;
    if (anyInteractivePreviewActive() || m_inSketchMode || m_edgeCtl.active())
        return;
    const int bodies = m_document ? m_document->bodyCount() : 0;
    const int curStep = m_history ? m_history->currentStep() : -1;
    // A sketch / plane / reference image is work too: a trace-over-an-image
    // project has none of bodies or history until it is extruded, and skipping
    // it here lost a committed 30-minute trace (Steve, 2026-09-30).
    if (bodies == 0 && curStep < 0 && m_document->sketchCount() == 0 &&
        m_document->planeCount() == 0)
        return;                                // empty new document: nothing to lose

    const double now = platformTicksMs() / 1000.0;

    // Debounce, not a metronome (Steve's call, #48): snapshot once ~5 s AFTER
    // the last committed change settles - "time to save a good copy in case
    // the NEXT change crashes the program" - then go quiet until something
    // changes again. The old scheme re-serialized + re-gzipped the whole
    // project every 5 s for as long as it sat dirty (a periodic multi-MB
    // CPU/disk hit forever, even backgrounded).
    const History::ContentMark mark = m_history ? m_history->contentMark() : History::ContentMark{};
    if (mark != m_lastSeenMarkForRecovery) {
        m_lastSeenMarkForRecovery = mark;      // a step came, went or was edited
        m_lastChangeSeenAt = now;              // (markDirty stamps the rest)
    }
    // Nothing new since the last snapshot → nothing to protect; stay quiet.
    if (m_lastRecoveryWrite >= m_lastChangeSeenAt) return;
    // First change of a new episode: remember when the oldest UNSNAPSHOTTED
    // change landed - the burst backstop below is measured from here, not
    // from the last write, or the first change after a long quiet spell
    // would trip it instantly instead of settling for 5 s.
    if (m_pendingChangeSince <= m_lastRecoveryWrite)
        m_pendingChangeSince = m_lastChangeSeenAt;
    if (now - m_lastChangeSeenAt < 5.0) {
        // Still inside the settle window. Backstop: during a long BURST of
        // rapid changes (each < 5 s apart) a pure debounce would never fire
        // and a crash mid-burst would lose the whole run - strictly worse
        // than the old metronome. Write anyway once the oldest pending
        // change has waited a minute.
        if (now - m_pendingChangeSince < 60.0) return;
    }

    // Don't cancel a live preview on a background recovery tick - that would
    // revert the user's in-progress drag. The recovery file may then capture a
    // preview, which is acceptable for crash recovery (best-effort snapshot).
    //
    // And don't BLOCK on an in-flight async thread re-cut: capture drains
    // recuts (flushThreadRecuts), which on a background tick reads as the
    // whole app going "not responding" for the length of a boolean thread
    // cut. Skip this tick - the body is mid-recompute anyway, and the next
    // tick lands right after the recut does.
    if (!m_threadRecuts.empty()) return;
    if (writeRecoveryCopy()) {
        m_lastRecoveryWrite = now;
        m_lastRecoveryStep = curStep;
    } else {
        m_lastChangeSeenAt = m_pendingChangeSince = now;   // again in 5 s, not every frame
    }
}

bool Application::writeRecoveryCopy() {
    // With the steps when that is quick. They are most of the work in a long
    // history (every step holds its bodies in full), and this runs on the main
    // thread a few seconds after each change, so a large project goes without and
    // comes back as shapes and sketches (see restoreProjectRecoveryNow).
    constexpr double kMaxMs = 200.0;
    const double start = platformTicksNs() / 1e6;
    ProjectHistory hist = captureProjectHistory(/*cancelPreviews=*/false);
    int faces = 0;
    for (const auto& st : hist.steps)
        for (const auto& [id, shape] : st.changed) {
            TopTools_IndexedMapOfShape map;
            TopExp::MapShapes(shape, TopAbs_FACE, map);
            faces += map.Extent();
        }
    const bool steps = faces * m_recoveryMsPerFace <= kMaxMs;
    const bool ok = materializr::writeProjectRecovery(
        *m_document, steps ? &hist : nullptr, m_currentProjectPath,
        m_document->bodyCount(), steps ? static_cast<int>(hist.steps.size()) : 0,
        currentSession().recoveryIndex);
    if (ok) m_sketchDraftHold.tabSettled(&currentSession());   // its sketches are in it
    if (!steps) m_recoveryMsPerFace *= 0.9;   // one slow moment must not decide for good
    else if (faces > 200) m_recoveryMsPerFace = (platformTicksNs() / 1e6 - start) / faces;
    return ok;
}

bool Application::writeSessionRecoveryNow() {
    // Forced (undebounced) snapshot of the ACTIVE session - called when a tab
    // is about to deactivate. An inactive session cannot change, so this one
    // write keeps its recovery file exact until it becomes active again;
    // combined with the debounced writer above, EVERY open project survives a
    // crash, not just the front tab.
    if (!m_document) return false;
    if (!isDirty()) return true;                     // saved: nothing to protect
    if (m_history && m_history->canRedo()) return false;   // same below-tip guard
    if (!m_threadRecuts.empty()) return false;
    return writeRecoveryCopy();
}

void Application::renderProjectRecoveryPrompt() {
    if (!m_pendingProjectRecovery) return;
    // Wait for the Welcome screen - same popup-stack turn-taking as the
    // sketch-recovery prompt (see renderSketchRecoveryPrompt).
    if (m_welcomeScreen && m_welcomeScreen->isVisible()) return;
    ImGui::OpenPopup("Recover Project?");
    // Pinned centred every frame - see the Android note on the sketch prompt.
    ImVec2 c = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(c, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    // NoSavedSettings - see the identical note on renderSketchRecoveryPrompt.
    if (ImGui::BeginPopupModal("Recover Project?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoSavedSettings)) {
        materializr::ProjectRecoveryMeta meta;
        materializr::readProjectRecoveryMeta(meta);
        ImGui::PushTextWrapPos(uiSz(360, 0).x);   // Android project paths are long
        ImGui::TextUnformatted(
            materializr::tr("Unsaved work from your last session was recovered."));
        // An Android document address means nothing to the user: show the name.
        std::string project = meta.projectPath;
        if (project.rfind("content:", 0) == 0) {
            const std::string name = recentProjectName(project);
            if (!name.empty()) project = name;
        }
        if (!project.empty())
            ImGui::TextDisabled(materializr::tr("Project: %s"), project.c_str());
        else
            ImGui::TextDisabled("%s", materializr::tr("An unsaved project (never written to a file)."));
        ImGui::TextDisabled(materializr::tr("%d bodies, %d history steps."),
                            meta.bodyCount, meta.stepCount);
        ImGui::TextDisabled("%s", materializr::tr("Materializr didn't close cleanly (a crash, hang, or restart)."));
        if (meta.stepCount == 0 && !meta.projectPath.empty())
            ImGui::TextUnformatted(materializr::tr(
                "It has the shapes and sketches, but not the history steps, so it "
                "opens as a new project. Your saved project stays as it is."));
        // One snapshot per tab the dead instance had open - the summary above
        // describes the newest; all of them come back, a tab each.
        const int nOrphans = materializr::projectRecoveryOrphanCount();
        if (nOrphans > 1)
            ImGui::TextDisabled(materializr::tr("%d projects in total - each reopens in its own tab."), nOrphans);
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (ImGui::Button(nOrphans > 1 ? "Restore all" : "Restore it",
                          materializr::uiSz(140, 0))) {
            restoreProjectRecoveryNow();
            m_pendingProjectRecovery = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Discard"), materializr::uiSz(140, 0))) {
            // These are the dead session's orphaned snapshots - our own live
            // slot is separate and untouched. Discard means ALL of them, to
            // match the restore: leaving the rest to resurface on the next
            // launch after the user said no is just nagging.
            for (const auto& p : materializr::projectRecoveryOrphanPaths())
                materializr::clearProjectRecoveryAt(p);
            materializr::clearProjectRecoveryCandidate();
            m_pendingProjectRecovery = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Application::restoreProjectRecoveryNow() {
    // EVERY orphan comes back, one per tab - a crash with four tabs open used
    // to hand them back one launch at a time (Steve, 2026-07-28). The newest
    // (the prompt's candidate) goes first so it lands in the tab the user is
    // already looking at.
    std::vector<std::string> paths = materializr::projectRecoveryOrphanPaths();
    const std::string newest = materializr::projectRecoveryRestorePath();
    if (!newest.empty()) {
        auto it = std::find(paths.begin(), paths.end(), newest);
        if (it != paths.end()) std::rotate(paths.begin(), it, it + 1);
        else paths.insert(paths.begin(), newest);
    }
    if (paths.empty()) return;

    int restored = 0, failed = 0;
    bool firstLandedInNewTab = false;
    size_t firstTab = m_activeSession;   // where the newest snapshot lands
    for (size_t i = 0; i < paths.size(); ++i) {
        const std::string& recPath = paths[i];
        materializr::ProjectRecoveryMeta meta;
        materializr::readProjectRecoveryMetaAt(recPath, meta);
        // Each snapshot after the first gets its own tab. The first one does
        // too, UNLESS the active tab is an empty scratch workspace: this
        // restore can run at any point in a live session, not just at a
        // fresh launch, and the active tab may hold real, unrelated,
        // unsaved work - an orphan from a completely different dead
        // instance must never silently overwrite it (Steve's report: an
        // orphan snapshot replaced an open, in-progress project). A refused
        // switch can't happen at true startup, but honour it anyway rather
        // than restoring into the wrong tab.
        // The start has often opened the project itself again already, from its
        // file, so without the unsaved work. The snapshot takes that tab: with two
        // tabs of one file, a Save in the old one wrote over what was recovered.
        size_t own = m_sessions.size();
        if (meta.stepCount > 0 && !meta.projectPath.empty())
            for (size_t t = 0; t < m_sessions.size(); ++t)
                if (!sessionDirty(t) &&
                    (t == m_activeSession ? m_currentProjectPath
                                          : m_sessions[t]->projectPath) == meta.projectPath)
                    own = t;
        const bool ownTab = own < m_sessions.size() && switchToSession(own);
        if (ownTab) {
            if (restored == 0) firstTab = m_activeSession;
        } else if (restored > 0 || !activeSessionIsScratch()) {
            const size_t idx = createSession();
            if (!switchToSession(idx)) { closeSession(idx); ++failed; continue; }
            if (restored == 0) { firstTab = idx; firstLandedInNewTab = true; }
        }
        // Load through the normal project loader (rebuilds bodies + editable
        // history). loadProjectAt sets m_currentProjectPath to the sidecar and
        // marks it saved - override both with the project's ORIGINAL identity
        // so the user can't overwrite the sidecar and unsaved work stays
        // unsaved/dirty.
        if (!loadProjectAt(recPath)) {
            std::fprintf(stderr, "[Recovery] failed to load snapshot %s\n",
                         recPath.c_str());
            materializr::clearProjectRecoveryAt(recPath);
            if (restored > 0 && !ownTab) closeSession(m_activeSession);
            ++failed;
            continue;
        }
        // Consumed: drop the orphan so it isn't offered again next launch. The
        // restored state is re-snapshotted into OUR slot within seconds (the
        // markDirty below makes writeProjectRecoveryIfDue fire).
        materializr::clearProjectRecoveryAt(recPath);
        m_currentProjectPath = meta.projectPath; // "" if it was never saved
        m_currentProjectName = recentProjectName(meta.projectPath);
        // A snapshot without steps must not go over a project that has them: Save
        // would leave shapes that nobody can edit by value. It becomes a project
        // of its own, and Save asks where to put it.
        if (!meta.projectPath.empty() && m_history->stepCount() == 0) {
            std::string stem = m_currentProjectName;
            if (stem.empty() && meta.projectPath.rfind("content:", 0) != 0)
                stem = std::filesystem::path(meta.projectPath).filename().string();
            const auto dot = stem.rfind('.');
            if (dot != std::string::npos && dot > 0) stem.resize(dot);
            m_currentProjectPath.clear();
            m_currentProjectName = (stem.empty() ? std::string("project") : stem) + " (recovered).mzr";
        }
        markDirty();                             // unsaved since the snapshot
        m_lastRecoveryStep = -2;                 // force a fresh snapshot
        ++restored;
        std::fprintf(stdout, "[Recovery] restored project (%d bodies, %d steps)"
                             " into tab %zu\n",
                     meta.bodyCount, meta.stepCount, m_activeSession);
    }
    // Land on the tab the PROMPT described (the newest snapshot), not
    // whichever one happened to load last - including when that snapshot
    // got redirected to a fresh tab above because the active one wasn't
    // scratch.
    if ((restored > 1 || firstLandedInNewTab) && firstTab < m_sessions.size())
        switchToSession(firstTab);
    materializr::clearProjectRecoveryCandidate();  // whatever is left of it
    saveAppSettings();                             // fix lastProjectPath off the sidecar
    if (restored > 1)
        showToast(materializr::trFormat("Recovered %d projects.", restored));
    else if (restored == 1 && firstLandedInNewTab)
        showToast(materializr::tr("Recovered unsaved work into a new tab."));
    if (failed > 0)
        showToast(materializr::trFormat("%d recovered project(s) couldn't be reopened.", failed));
}

} // namespace materializr
