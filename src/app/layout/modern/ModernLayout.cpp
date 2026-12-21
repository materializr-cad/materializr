// Modern layout (UiLayout::Modern) - the tablet shell (docs/im-touch-ui-plan.md
// Phase 0 skeleton with the Phase 1 theme/widgets/icons applied).
//
// Replaces the desktop menu bar / dockspace / status bar with fixed chrome:
// a top app bar (project, undo/redo, Focus, overflow menu), a left tool rail
// (the shared selection-context catalogue), and a right side panel hosting
// the same Items/History/Properties content renderers as classic's docks.
// The 3D viewport is pinned into the remaining center rect by
// renderViewport() via m_touchVp* (set here, read there, every frame).
//
// Everything fundamental (menus, tool catalogue, panel content) is shared
// code - see layout/LayoutCommon.h for the keep-in-lockstep contract.

#include <cstring>
#include <functional>
#include <algorithm>
#include "app/Application.h"
#include "app/layout/LayoutCommon.h"
#include "core/SelectionManager.h"
#include "modeling/SketchTool.h"   // SketchToolMode for the select-mode gate
#include "core/History.h"
#include "plugin/PluginContext.h"
#include "ui/HistoryPanel.h"
#include "ui/ItemsPanel.h"
#include "ui/PropertiesPanel.h"
#include "ui/Toolbar.h"       // ToolAction for the starter rail entries
#include "ui/TouchIcons.h"
#include "ui/TouchTheme.h"
#include "ui/TouchWidgets.h"
#include "ui/LandingPage.h"   // edge tabs stand down while the landing page is up
#include <imgui_internal.h>   // GetTopMostPopupModal: edge tabs yield to modals
#include "touch_mode.h"
#include "ui_scale.h"

#include <imgui.h>
#include <set>
#include <string>
#include "../../../i18n.h"
#include "../../../i18n.h"
#include "../../../i18n.h"
#include "../../../i18n.h"

namespace materializr {

using layoutui::kShellWindowFlags;

void Application::renderModernLayout() {
    touchui::Scope style; // TouchTheme push/pop around the whole shell

    const float s = uiScale();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 wp = vp->WorkPos;
    const ImVec2 ws = vp->WorkSize;

    // Hover tooltip on the previous item - honours the same "toolbar
    // tooltips" setting the classic toolbar uses. (Hover exists on desktop
    // modern and on a tablet with a mouse; bare-finger use never sees it.)
    auto tip = [&](const char* text) {
        if (!m_showToolbarTooltips || !text) return;
        if (ImGui::BeginItemTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    };

    const float topH   = 60.0f * s;
    const float railW  = m_leftPanelHidden  ? 0.0f : m_touchRailW * s; // user-resizable
    const float rightW = m_rightPanelHidden ? 0.0f : m_touchRightW * s; // user-resizable

    // ── Top app bar ─────────────────────────────────────────────────────────
    // The fixed bars are edge-flush strips - opt out of the theme's global
    // WindowRounding (their corners would notch against the viewport). The
    // pop right after Begin keeps rounding intact for anything opened inside
    // (modals, popups pick up style at their own Begin).
    auto beginFlushBar = [](const char* name, ImGuiWindowFlags flags) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        const bool open = ImGui::Begin(name, nullptr, flags);
        ImGui::PopStyleVar();
        return open;
    };

    ImGui::SetNextWindowPos(wp);
    ImGui::SetNextWindowSize(ImVec2(ws.x, topH));
    if (beginFlushBar("##TouchTopBar", kShellWindowFlags)) {
        const float pad = 14.0f * s;
        const float bh  = 44.0f * s;
        const float cy  = (topH - bh) * 0.5f; // vertical center for controls

        // Right-aligned controls: [Finish, Discard,] Undo, Redo,
        // Focus, ⋯. Measured HERE, before the tab strip is drawn, because the
        // strip has to know where this cluster starts: with enough tabs open
        // the pills used to run straight under Finish Sketch / Exit Sketch
        // (Steve, 2026-08-07). `total` below is that boundary.
        // Focus, ⋯. Finish/Discard appear in sketch mode - the two actions
        // that must never be hunted for.
        const float sp = 8.0f * s;
        // Square icon buttons in the right cluster: undo, redo.
        // (The ⋯ overflow moved to the top-left; the soft-keyboard toggle is
        // gone - numeric fields raise the native keyboard on focus now.)
        const int nSquare = 2;
        // Multi-Select toggle (the touch Ctrl stand-in): shown for 3D selection
        // and in sketch Select/move mode, hidden in the sketch draw tools where
        // adding to a selection is meaningless. Its old home was the bottom-left
        // viewport bar, where it overlapped the FULL pill.
        // Reference too: its Ctrl+click copies a whole contour and touch has no Ctrl (#236).
        const bool showMulti = !m_inSketchMode ||
            (m_sketchTool && (m_sketchTool->getMode() == SketchToolMode::Select ||
                              m_sketchTool->getMode() == SketchToolMode::Reference));
        // Context-clear labels so nobody discards a whole sketch by reflex: while
        // a draw tool is running the buttons act on its SHAPE (Finish / Cancel);
        // with no tool running (e.g. Select/move) they act on the SKETCH, and say
        // so - "Finish Sketch" / "Exit Sketch". (Exit still asks to confirm
        // before discarding - the warning popup does the "throw away" wording.)
        const bool toolRunning = m_inSketchMode && m_sketchTool &&
                                 m_sketchTool->isPlacing();
        const char* finishLbl = toolRunning ? materializr::tr("Finish")
                                            : materializr::tr("Finish Sketch");
        const char* exitLbl   = toolRunning ? materializr::tr("Cancel")
                                            : materializr::tr("Exit Sketch");
        // Inference-level toggle (sketch mode only): a compact two-row button
        // just left of Finish, click-cycles Max->Full->Reduced->Off like the
        // classic toolbar's guides button.
        const char* infLbl = "Full";
        if (m_inSketchMode && m_sketchTool) {
            switch (m_sketchTool->getInferenceLevel()) {
                case SketchTool::InferenceLevel::Full:    infLbl = "Full"; break;
                case SketchTool::InferenceLevel::Reduced: infLbl = "Reduced"; break;
                case SketchTool::InferenceLevel::Off:     infLbl = "Off"; break;
                case SketchTool::InferenceLevel::Max:     infLbl = "Max"; break;
            }
        }
        // Right-align the cluster with EXACT widths (touchui::pillButtonWidth
        // shares pillButton's sizing) - the previous estimate overshot per
        // pill, leaving an awkward gap against the right edge.
        // Focus is a 3-position cycle: full UI -> side panel hidden ->
        // viewport only (which retired the old bottom-left FULL pill). The
        // label/icon reflect the CURRENT state; width uses the current label.
        const int focusState = m_leftPanelHidden ? 2 : (m_rightPanelHidden ? 1 : 0);
        const char* focusIcon = focusState == 2 ? MZ_ICON_FULL_EXIT : MZ_ICON_FOCUS;
        const char* focusLbl  = focusState == 2 ? materializr::tr("Full")
                                                : materializr::tr("Focus");
        float total = bh * nSquare + sp * nSquare +
                      touchui::pillButtonWidth(focusIcon, focusLbl);
        // "Back": the touch twin of Backspace while a line chain / spline is being
        // laid down (classic has it in the viewport bar; this layout had none).
        const bool canBack = toolRunning && m_sketchTool &&
            ((m_sketchTool->getMode() == SketchToolMode::Line &&
              m_sketchTool->lineSegmentCount() >= 1) ||
             (m_sketchTool->getMode() == SketchToolMode::Spline &&
              !m_sketchTool->splinePointsInProgress().empty()));
        if (canBack)
            total += touchui::pillButtonWidth(MZ_ICON_UNDO, materializr::tr("Back")) + sp;
        if (m_inSketchMode)
            total += touchui::twoRowButtonWidth(materializr::tr("Inference level"), materializr::tr(infLbl)) + sp +
                     touchui::pillButtonWidth(MZ_ICON_FINISH, finishLbl) +
                     touchui::pillButtonWidth(MZ_ICON_DISCARD, exitLbl) + sp * 2;
        if (showMulti)
            total += touchui::pillButtonWidth(MZ_ICON_SELECT, materializr::tr("Multi")) + sp;
        // Logo menu button (top-left): the emblem IS the menu, then the tab row.
        {
            const float bh0 = 44.0f * s;
            ImGui::SetCursorPos(ImVec2(pad, (topH - bh0) * 0.5f));
            if (layoutui::logoMenuButton("logomenu", bh0))
                ImGui::OpenPopup("##TouchOverflow");
            tip(materializr::tr("Menu: file, edit, view, help and settings"));
            renderTouchOverflowPopup();

            // The old "/ projectname" breadcrumb is now the tab row: one pill
            // per open project (dirty dot included), right-click/long-press
            // for Save / Save As / Close, and a trailing "+".
            const float pillH = 30.0f * s;
            ImGui::SetCursorPos(ImVec2(pad + bh0 + 12.0f * s, (topH - pillH) * 0.5f));

            // The strip is BOUNDED. `total` (measured above) is where the
            // right-hand cluster begins; the "+" and a divider sit just inside
            // that, and the pills scroll within whatever is left. Without this
            // the row simply kept growing and ran under Finish Sketch / Exit
            // Sketch once enough projects were open.
            const float plusW  = pillH;                 // square icon button
            const float sepGap = 10.0f * s;
            const float tabsX0 = ImGui::GetCursorPosX();
            const float tabsX1 = ws.x - pad - total - sepGap * 2.0f - plusW;
            const float tabsW  = (tabsX1 > tabsX0) ? (tabsX1 - tabsX0) : 0.0f;
            // Long project names are truncated so a couple of tabs can't eat
            // the whole strip; the dirty dot is appended after, never cut.
            auto elide = [](std::string t, float maxW) {
                if (ImGui::CalcTextSize(t.c_str()).x <= maxW) return t;
                const char* ell = "\xE2\x80\xA6";
                while (!t.empty() &&
                       ImGui::CalcTextSize((t + ell).c_str()).x > maxW) {
                    // Drop whole UTF-8 code points, not bytes.
                    do { t.pop_back(); }
                    while (!t.empty() &&
                           (static_cast<unsigned char>(t.back()) & 0xC0) == 0x80);
                }
                return t + ell;
            };
            const float maxLabelW = 130.0f * s;

            // Natural width of the pills, so the strip only takes what it
            // needs: with a few tabs open the "+" stays next to them instead
            // of being flung against the divider.
            float wantW = 0.0f;
            for (size_t i = 0; i < m_sessions.size(); ++i) {
                std::string l = elide(sessionDisplayLabel(i), maxLabelW);
                if (sessionDirty(i)) l += " \xe2\x80\xa2";
                wantW += ImGui::CalcTextSize(l.c_str()).x +
                         ImGui::GetStyle().FramePadding.x * 2.0f + 6.0f * s;
            }
            const float stripW = (wantW < tabsW) ? wantW : tabsW;

            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 8.0f * s);
            ImGui::BeginChild("##tabstrip", ImVec2(stripW, pillH + 10.0f * s),
                              false,
                              ImGuiWindowFlags_HorizontalScrollbar |
                              ImGuiWindowFlags_NoBackground |
                              ImGuiWindowFlags_NoSavedSettings);
            // Drag a pill sideways past its neighbour to reorder (#192). Touch keeps the
            // "Move Left/Right" menu items instead: a finger drag here scrolls the strip.
            // The pills slide into their new places as the rail's tools do, and the
            // one being dragged looks picked up.
            static bool s_pillDragged = false;
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) s_pillDragged = false;
            // A move is applied after the strip is drawn: every pill is drawn every
            // frame, so each one's slide carries on from where it was.
            size_t moveFrom = 0, moveTo = 0;
            bool movePill = false;
            for (size_t i = 0; i < m_sessions.size(); ++i) {
                ImGui::PushID(m_sessions[i].get());
                std::string label = elide(sessionDisplayLabel(i), maxLabelW);
                if (sessionDirty(i)) label += " \xe2\x80\xa2";
                const bool active = (i == m_activeSession);
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImGui::GetColorU32(active ? touchui::rowBg()
                                              : touchui::panelBg()));
                ImGui::PushStyleColor(ImGuiCol_Text,
                    ImGui::GetColorU32(active ? touchui::textPrimary()
                                              : touchui::textDim()));
                m_pillSlide.begin();
                const bool pillClicked = ImGui::Button(label.c_str(), ImVec2(0, pillH));
                const bool held = !materializr::touchMode() && ImGui::IsItemActive() &&
                                  ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6.0f * s);
                if (held) {
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    const ImU32 acc = ImGui::GetColorU32(touchui::accentFill());
                    const float r = ImGui::GetStyle().FrameRounding;
                    dl->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                      (acc & 0x00FFFFFFu) | 0x38000000u, r);
                    dl->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), acc, r,
                                0, 2.0f * s);
                }
                m_pillSlide.end(m_sessions[i].get());
                if (pillClicked && !active && !s_pillDragged)
                    switchToSession(i);
                ImGui::PopStyleColor(2);
                if (held && !movePill) {
                    const float mx = ImGui::GetIO().MousePos.x;
                    if (mx < ImGui::GetItemRectMin().x && i > 0) {
                        moveFrom = i; moveTo = i - 1; movePill = true; s_pillDragged = true;
                    } else if (mx > ImGui::GetItemRectMax().x && i + 1 < m_sessions.size()) {
                        moveFrom = i; moveTo = i + 1; movePill = true; s_pillDragged = true;
                    }
                }
                // Hover on the pill itself feeds the long-press gate, so a
                // press-and-hold reaches this menu on touch (m_tabBarHovered).
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup))
                    m_tabBarHovered = true;
                if (ImGui::BeginPopupContextItem("tabctx")) {
                    renderTabMenuItems(i);
                    ImGui::EndPopup();
                }
                ImGui::SameLine(0.0f, 6.0f * s);
                ImGui::PopID();
            }
            // Keep the ACTIVE tab in view when the strip is scrolled - after a
            // switch from the tab menu it may be off to one side.
            ImGui::EndChild();
            ImGui::PopStyleVar(2);
            if (movePill) moveSession(moveFrom, moveTo);

            // "+" stays OUTSIDE the scrolling region: a new tab must never be
            // something you have to scroll to reach.
            ImGui::SameLine(0.0f, sepGap);
            ImGui::SetCursorPosY((topH - pillH) * 0.5f);
            if (touchui::iconButton("newtab", MZ_ICON_ADD, pillH))
                ImGui::OpenPopup("##newTabMenu");
            tip(materializr::tr("New tab: empty, open a file, or a recent project"));
            if (ImGui::BeginPopup("##newTabMenu")) {
                renderNewTabMenuBody();
                ImGui::EndPopup();
            }
            // Divider between the tab strip and the right-hand cluster, so the
            // boundary the strip stops at is visible rather than implied.
            {
                ImGui::SameLine(0.0f, sepGap);
                const ImVec2 wp0 = ImGui::GetWindowPos();
                const float dx = wp0.x + ImGui::GetCursorPosX();
                const float y0 = wp0.y + (topH - pillH) * 0.5f;
                ImGui::GetWindowDrawList()->AddLine(
                    ImVec2(dx, y0), ImVec2(dx, y0 + pillH),
                    ImGui::GetColorU32(ImVec4(touchui::textDim().x,
                                              touchui::textDim().y,
                                              touchui::textDim().z, 0.35f)),
                    1.0f * s);
            }
        }

        float x = ws.x - pad - total;
        ImGui::SetCursorPos(ImVec2(x, cy));

        if (showMulti) {
            if (touchui::pillButton("multi", MZ_ICON_SELECT, materializr::tr("Multi"),
                                    m_multiSelectToggle))
                m_multiSelectToggle = !m_multiSelectToggle;
            const bool refMode = m_inSketchMode && m_sketchTool &&
                m_sketchTool->getMode() == SketchToolMode::Reference;
            tip(refMode
                ? materializr::tr("Multi-select (Reference): tap an edge to copy the whole connected contour\n(the touch equivalent of holding Ctrl)")
                : materializr::tr("Multi-select: add taps to the current selection\n(the touch equivalent of holding Ctrl)"));
            ImGui::SameLine(0.0f, sp);
            ImGui::SetCursorPosY(cy);
        }

        if (canBack) {
            if (touchui::pillButton("back", MZ_ICON_UNDO, materializr::tr("Back")))
                sketchChainBack();
            tip(materializr::tr("Remove the last segment and keep drawing"));
            ImGui::SameLine(0.0f, sp);
            ImGui::SetCursorPosY(cy);
        }

        if (m_inSketchMode) {
            // Inference level - just left of Finish; click cycles the level.
            if (touchui::twoRowButton("inflvl", materializr::tr("Inference level"), materializr::tr(infLbl))) {
                handleToolAction(static_cast<int>(ToolAction::SketchCycleInference));
            }
            tip(materializr::tr("Sketch inference level (snapping / guides)\nClick to cycle: Full \xE2\x86\x92 Reduced \xE2\x86\x92 Off \xE2\x86\x92 Max"));
            ImGui::SameLine(0.0f, sp);
            ImGui::SetCursorPosY(cy);
            if (touchui::pillButton("finish", MZ_ICON_FINISH, finishLbl, true)) {
                if (toolRunning)
                    recordSketchMutation([&]{ m_sketchTool->onConfirm(); });
                else
                    handleToolAction(static_cast<int>(ToolAction::FinishSketch));
            }
            tip(materializr::tr(toolRunning
                    ? "Finish the current shape, keeping the points placed"
                    : "Leave sketch mode, keeping the sketch"));
            ImGui::SameLine(0.0f, sp);
            ImGui::SetCursorPosY(cy);
            if (touchui::pillButton("exit", MZ_ICON_DISCARD, exitLbl)) {
                if (toolRunning)
                    m_sketchTool->onCancel();       // discard the in-progress shape
                else
                    // Whole-sketch discard is destructive - confirm first so a
                    // misclick can't throw the sketch away.
                    ImGui::OpenPopup("Discard sketch?");
            }
            tip(materializr::tr(toolRunning
                    ? "Cancel the in-progress shape"
                    : "Throw the sketch away and leave (asks to confirm)"));
            if (ImGui::BeginPopupModal("Discard sketch?", nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::TextUnformatted(
                    materializr::tr("Leave the sketch and throw away its changes?"));
                ImGui::Spacing();
                const float bw = 150.0f * s;
                if (ImGui::Button(materializr::tr("Discard Sketch"), ImVec2(bw, 44.0f * s))) {
                    ImGui::CloseCurrentPopup();
                    handleToolAction(static_cast<int>(ToolAction::ExitSketchDiscard));
                }
                ImGui::SameLine();
                if (ImGui::Button(materializr::tr("Keep Editing"), ImVec2(bw, 44.0f * s)))
                    ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
            ImGui::SameLine(0.0f, sp);
            ImGui::SetCursorPosY(cy);
        }

        const bool histLocked = anyInteractivePreviewActive();
        ImGui::BeginDisabled(histLocked || !touchCanUndo());
        if (touchui::iconButton("undo", MZ_ICON_UNDO, bh)) touchUndo();
        ImGui::EndDisabled();
        tip(materializr::tr("Undo (in a sketch: backs out the in-progress shape first)"));
        ImGui::SameLine(0.0f, sp);
        ImGui::SetCursorPosY(cy);
        ImGui::BeginDisabled(histLocked || !m_history->canRedo());
        if (touchui::iconButton("redo", MZ_ICON_REDO, bh)) redoWithCascade();
        ImGui::EndDisabled();
        tip(materializr::tr("Redo"));

        // Focus cycle: 0 = everything, 1 = side panel hidden, 2 = viewport
        // only (rail hidden too). One button, three positions.
        ImGui::SameLine(0.0f, sp);
        ImGui::SetCursorPosY(cy);
        if (touchui::pillButton("focus", focusIcon, focusLbl,
                                focusState != 0)) {
            const int next = (focusState + 1) % 3;
            m_rightPanelHidden = next >= 1;
            m_leftPanelHidden  = next == 2;
            saveAppSettings();
        }
        tip(materializr::tr(
            focusState == 0 ? "Focus: hide the side panel (tap again for viewport only)"
            : focusState == 1 ? "Focus: hide the tool rail too (viewport only)"
                              : "Bring the panels back"));
        // (The ⋯ overflow menu now lives at the top-left of this bar.)
    }
    ImGui::End();

    // ── Left tool rail - the selection-context tool catalogue. ──────────────
    if (railW > 0.0f) {
        ImGui::SetNextWindowPos(ImVec2(wp.x, wp.y + topH));
        ImGui::SetNextWindowSize(ImVec2(railW, ws.y - topH));
        if (beginFlushBar("##TouchRail",
                          kShellWindowFlags & ~ImGuiWindowFlags_NoScrollbar)) {
            ImGui::SetCursorPosX(10.0f * s);
            touchui::sectionHeader(materializr::tr("Tools"));

            // TWO-COLUMN GRID when the rail is dragged wide: dragging wider
            // used to just stretch the same buttons into slabs; past the
            // threshold the catalogue reflows into two half-width cells per
            // row (left->right, top->bottom), halving the scroll length. Each
            // cell keeps the narrow rail's icon-over-label proportions.
            const float railInnerW = ImGui::GetContentRegionAvail().x;
            const int   railCols   = (m_touchRailW >= 118.0f) ? 2 : 1;
            const float railCellW  = railCols == 2
                ? (railInnerW - ImGui::GetStyle().ItemSpacing.x) * 0.5f
                : 0.0f;                        // 0 = railButton full width
            int railCellIdx = 0;
            // Evaluated as the width argument of each railButton: places the
            // cell (SameLine for the right column) and returns its width.
            auto cell = [&]() -> float {
                if (railCols == 2 && (railCellIdx & 1)) ImGui::SameLine();
                ++railCellIdx;
                return railCellW;
            };

            // Grouped popups for the create tools the contextual rail omits -
            // one tap away (not buried in the ⋯ menu). On a touch screen they
            // get roomier rows (bigger padding + row gap) for finger targets.
            const bool nothingSel = !m_inSketchMode &&
                (!m_selection || !m_selection->hasSelection());
            const bool touchPad = materializr::touchMode();
            auto pushPopupPad = [&] {
                if (!touchPad) return;
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                                    ImVec2(16.0f * s, 13.0f * s));
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                                    ImVec2(12.0f * s, 14.0f * s));
            };
            auto popPopupPad = [&] { if (touchPad) ImGui::PopStyleVar(2); };
            auto constructGroup = [&] {
                m_railOrder.beginEntry();
                bool constructClicked = touchui::railButton("constructGroup", MZ_ICON_FOCUS,
                                        materializr::tr("Construct"), false, cell(),
                                        false, /*hasMenu=*/true);
                constructClicked = m_railOrder.item("group:construct", constructClicked);
                if (constructClicked)
                    ImGui::OpenPopup("##railConstruct");
                tip(materializr::tr("Create a construction plane or axis derived from the selection"));
                pushPopupPad();
                if (ImGui::BeginPopup("##railConstruct")) {
                    renderConstructionMenuItems();
                    ImGui::EndPopup();
                }
                popPopupPad();
            };

            // With nothing selected the create tools lead (Sketch on… at the
            // very top) and railTools' Measure lands at the bottom; with a
            // selection the contextual tools lead and Construct follows. All
            // three are entries in the rail's user-arranged order like every
            // other button (queued below), not fixed furniture (#180).
            auto sketchOnEntry = [&] {
                m_railOrder.beginEntry();
                bool clicked = touchui::railButton("sketchOnGroup", MZ_ICON_SKETCH,
                                        materializr::tr("Sketch on..."), false, cell(),
                                        false, /*hasMenu=*/true);
                clicked = m_railOrder.item("group:sketchOn", clicked);
                if (clicked) ImGui::OpenPopup("##railSketchOn");
                tip(materializr::tr("Start a sketch on a world plane (XY / XZ / YZ)"));
                pushPopupPad();
                if (ImGui::BeginPopup("##railSketchOn")) {
                    if (ImGui::MenuItem(materializr::tr("XY plane")))
                        handleToolAction(static_cast<int>(ToolAction::StartSketchXY));
                    if (ImGui::MenuItem(materializr::tr("XZ plane")))
                        handleToolAction(static_cast<int>(ToolAction::StartSketchXZ));
                    if (ImGui::MenuItem(materializr::tr("YZ plane")))
                        handleToolAction(static_cast<int>(ToolAction::StartSketchYZ));
                    ImGui::EndPopup();
                }
                popPopupPad();
            };
            auto primitiveEntry = [&] {
                m_railOrder.beginEntry();
                bool clicked = touchui::railButton("primGroup", MZ_ICON_PRIMITIVE,
                                        materializr::tr("Primitive"), false, cell(),
                                        false, /*hasMenu=*/true);
                clicked = m_railOrder.item("group:primitive", clicked);
                if (clicked) ImGui::OpenPopup("##railPrimitive");
                tip(materializr::tr("Add a primitive solid: box, cylinder, sphere, cone or torus"));
                pushPopupPad();
                if (ImGui::BeginPopup("##railPrimitive")) {
                    if (m_pluginContext) {
                        if (ImGui::MenuItem(materializr::tr("Box")))
                            m_pluginContext->requestInteractiveOp(InteractiveOp::PrimitiveBox);
                        if (ImGui::MenuItem(materializr::tr("Cylinder")))
                            m_pluginContext->requestInteractiveOp(InteractiveOp::PrimitiveCylinder);
                        if (ImGui::MenuItem(materializr::tr("Sphere")))
                            m_pluginContext->requestInteractiveOp(InteractiveOp::PrimitiveSphere);
                        if (ImGui::MenuItem(materializr::tr("Cone")))
                            m_pluginContext->requestInteractiveOp(InteractiveOp::PrimitiveCone);
                        if (ImGui::MenuItem(materializr::tr("Torus")))
                            m_pluginContext->requestInteractiveOp(InteractiveOp::PrimitiveTorus);
                    }
                    ImGui::EndPopup();
                }
                popPopupPad();
            };

            if (m_toolbar) {
                const auto rail = m_toolbar->railToolsForRail(m_filletChamferIsChamfer);
                // Fewer rail buttons = less scrolling (the point of this on a
                // 1080 desktop / a tablet). Two collapses, MODERN ONLY (classic
                // keeps its palette; im-touch mirrors these two):
                //   Transform = Move + Rotate + Scale                 -> move icon
                //   Multiply  = Duplicate + Mirror + patterns + splits -> copy icon
                // And two entries move OUT of the rail entirely: Measure (now
                // the View menu) and the inference level (now the top bar).
                //
                // "Transform" used to label the Copy/Mirror/Duplicate group,
                // which is why Move/Rotate/Scale - the actual transforms - had
                // to sit loose. The name belongs here (classic's palette has
                // always headed that trio "Transform"); everything that changes
                // how MANY bodies you end up with is Multiply.
                //   Repair    = Patch + Sew + Merge Faces + Remove Feature
                // The repair group is the one whose members come from four
                // different selection contexts, so it collapses to whichever
                // are usable right now - and to nothing at all when none are.
                auto groupOf = [](const Toolbar::RailTool& t) -> int {
                    if (t.pluginIndex >= 0) {
                        if (t.label && std::strcmp(t.label, "Linear") == 0)    return 1;
                        if (t.label && std::strcmp(t.label, "Circular") == 0)  return 1;
                        if (t.label && std::strcmp(t.label, "Duplicate") == 0) return 1;
                        if (t.label && std::strcmp(t.label, "Patch") == 0)     return 4;
                        if (t.label && std::strcmp(t.label, "Sew") == 0)       return 4;
                        return 0;
                    }
                    switch (t.action) {
                        case ToolAction::SketchCopy:
                        case ToolAction::SketchMirror:
                        case ToolAction::Mirror:
                        case ToolAction::Split:
                        case ToolAction::SketchLinearPattern:
                        case ToolAction::SketchRadialPattern:  return 1;
                        case ToolAction::Move:
                        case ToolAction::Rotate:
                        case ToolAction::Scale:                return 2;
                        // Both bring OUTSIDE geometry into the sketch, which is
                        // a different act from drawing it; grouping them keeps
                        // the rail short and makes the pair discoverable.
                        case ToolAction::SketchSvg:
                        case ToolAction::SketchAirfoil:        return 3;
                        case ToolAction::MergeFaces:
                        case ToolAction::AddPlane:
                        case ToolAction::RemoveFace:           return 4;
                        default: return 0;
                    }
                };
                auto skip = [](const Toolbar::RailTool& t) {
                    return t.action == ToolAction::Measure ||           // -> View menu
                           t.action == ToolAction::SketchCycleInference; // -> top bar
                };
                auto count = [&](int g) {
                    int n = 0;
                    for (const auto& t : rail)
                        if (!skip(t) && groupOf(t) == g) ++n;
                    return n;
                };
                auto fire = [&](const Toolbar::RailTool& t) {
                    if (t.pluginIndex >= 0) m_toolbar->fireRailPlugin(t.pluginIndex);
                    else handleToolAction(static_cast<int>(t.action));
                };

                // One entry per rail button: a plain tool, or a whole group
                // (placed where its first member sat). The user can drag
                // entries into their own order (long-press, see RailOrder).
                struct Entry { std::string key; int group; const Toolbar::RailTool* tool;
                               std::function<void()> draw = nullptr; };
                std::vector<Entry> entries;
                if (nothingSel) {
                    entries.push_back({ "group:sketchOn",   0, nullptr, sketchOnEntry });
                    entries.push_back({ "group:primitive",  0, nullptr, primitiveEntry });
                    entries.push_back({ "group:construct",  0, nullptr, constructGroup });
                }
                {
                    bool added[5] = { false, false, false, false, false };
                    std::set<std::string> seen;
                    for (const auto& t : rail) {
                        if (skip(t)) continue;
                        const int g = groupOf(t);
                        // Only collapse when the group actually has 2+ members
                        // in this context; a lone Mirror stays a plain button.
                        if (g != 0 && count(g) >= 2) {
                            if (added[g]) continue;
                            added[g] = true;
                            const char* gName = g == 1 ? "Multiply"
                                              : g == 2 ? "Transform"
                                              : g == 4 ? "Repair" : "Import";
                            entries.push_back({ std::string("group:") + gName, g, nullptr });
                            continue;
                        }
                        std::string k = std::string(t.pluginIndex >= 0 ? "p:" : "a:") +
                                        (t.orderKey ? t.orderKey : t.label ? t.label : "");
                        for (int n = 2; !seen.insert(k).second; ++n)
                            k = k.substr(0, k.find('#')) + "#" + std::to_string(n);
                        entries.push_back({ k, 0, &t });
                    }
                }
                // With a selection Construct follows the contextual tools; its
                // options derive from the selection.
                if (!m_inSketchMode && !nothingSel)
                    entries.push_back({ "group:construct", 0, nullptr, constructGroup });
                std::vector<std::string> entryKeys;
                for (const auto& e : entries) entryKeys.push_back(e.key);
                const auto order = m_railOrder.arrange(
                    std::string("modern/") + m_toolbar->contextKey(), entryKeys);

                for (int oi : order) {
                    const Entry& e = entries[oi];
                    if (e.draw) { e.draw(); continue; }
                    if (e.group != 0) {
                        const int g = e.group;
                        const char* gIcon  = g == 1 ? MZ_ICON_COPY
                                           : g == 2 ? MZ_ICON_MOVE
                                           : g == 4 ? MZ_ICON_REPAIR : MZ_ICON_SVG;
                        const char* gLabel = g == 1 ? "Multiply"
                                           : g == 2 ? "Transform"
                                           : g == 4 ? "Repair" : "Import";
                        const char* gPopup = g == 1 ? "##railMultiply"
                                           : g == 2 ? "##railTransform"
                                           : g == 4 ? "##railRepair"
                                                    : "##railImport";
                        ImGui::PushID(2000 + g);
                        m_railOrder.beginEntry();
                        bool gClicked = touchui::railButton(gLabel, gIcon, tr(gLabel), false, cell(),
                                                            false, /*hasMenu=*/true);
                        gClicked = m_railOrder.item(e.key, gClicked);
                        if (gClicked) ImGui::OpenPopup(gPopup);
                        tip(materializr::tr(
                            g == 3 ? "Bring outside artwork into the sketch: an "
                                     "SVG outline or an aerofoil section"
                          : g == 4 ? "Fix up geometry: fill an opening, stitch "
                                     "surfaces into a solid, merge split faces, "
                                     "or take a feature back off"
                          : g == 1 ? "Copy, mirror, pattern or split the selection"
                                   : "Move, rotate or scale the selection"));
                        pushPopupPad();
                        if (ImGui::BeginPopup(gPopup)) {
                            for (const auto& m : rail) {
                                if (skip(m) || groupOf(m) != g) continue;
                                if (ImGui::MenuItem(materializr::tr(m.label))) fire(m);
                            }
                            ImGui::EndPopup();
                        }
                        popPopupPad();
                        ImGui::PopID();
                        continue;
                    }
                    const Toolbar::RailTool& tool = *e.tool;
                    // Keyed by entry, not position: the id has to follow the
                    // button when the user drags it to another slot.
                    ImGui::PushID(e.key.c_str());
                    // Circle / Rectangle / Polygon carry `menu`: a corner wedge
                    // on the button, and a second tap while active opens the
                    // origin / sides menu instead of the old extra toggle row.
                    bool inZone = false;
                    m_railOrder.beginEntry();
                    bool clicked = touchui::railButton(
                        tool.label, tool.icon, tr(tool.label), tool.active, cell(),
                        false, tool.menu, &inZone);
                    clicked = m_railOrder.item(e.key, clicked);
                    tip(materializr::tr(tool.tip));
                    if (tool.pluginIndex >= 0) {
                        if (clicked) m_toolbar->fireRailPlugin(tool.pluginIndex);
                    } else if (tool.action == ToolAction::Polygon)
                        renderRailPolygonSidesPopup(clicked);
                    else if (tool.menu && (tool.action == ToolAction::Fillet ||
                                           tool.action == ToolAction::Chamfer))
                        renderRailFilletChamferMenu(tool.action == ToolAction::Chamfer,
                                                    clicked, inZone);
                    else if (tool.action == ToolAction::Rectangle ||
                             tool.action == ToolAction::Circle)
                        renderRailDrawOriginPopup(tool.action == ToolAction::Rectangle,
                                                  tool.active, clicked, inZone);
                    else if (clicked)
                        handleToolAction(static_cast<int>(tool.action));
                    ImGui::PopID();
                }
                if (m_railOrder.takeChanged()) saveAppSettings();
            }

        }
        ImGui::End();
    }

    // ── Right side panel (Items | History & Properties) ─────────────────────
    if (rightW > 0.0f) {
        ImGui::SetNextWindowPos(ImVec2(wp.x + ws.x - rightW, wp.y + topH));
        ImGui::SetNextWindowSize(ImVec2(rightW, ws.y - topH));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, touchui::panelBg());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                            ImVec2(14.0f * s, 12.0f * s));
        if (beginFlushBar("##TouchRight", kShellWindowFlags)) {
            // Left-edge drag splitter: the panel is resizable. Screen-space
            // strip along the window's left edge; drag left = wider (the
            // panel is right-anchored). Width persists via m_touchRightW.
            {
                const ImVec2 winPos = ImGui::GetWindowPos();
                const ImVec2 keep = ImGui::GetCursorPos();
                ImGui::SetCursorScreenPos(winPos);
                ImGui::InvisibleButton("##rightResize",
                                       ImVec2(10.0f * s, ws.y - topH));
                const bool active = ImGui::IsItemActive();
                if (ImGui::IsItemHovered() || active)
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                if (active) {
                    m_touchRightW -= ImGui::GetIO().MouseDelta.x / s;
                    if (m_touchRightW < 200.0f) m_touchRightW = 200.0f;
                    if (m_touchRightW > 520.0f) m_touchRightW = 520.0f;
                }
                if (ImGui::IsItemDeactivated()) saveAppSettings();
                // Grip hint: hairline normally, accent while grabbed/hovered.
                ImGui::GetWindowDrawList()->AddRectFilled(
                    winPos, ImVec2(winPos.x + 3.0f * s, winPos.y + ws.y - topH),
                    ImGui::GetColorU32(active ? touchui::accentDeep()
                                              : touchui::hairline()));
                ImGui::SetCursorPos(keep);
            }

            // Properties lives inside the History tab (below the steps) but
            // the tab just says "History" - that's where people expect it,
            // and the short label keeps the switcher clean.
            // Rebuilt per frame (NOT static) so a live language switch
            // retranslates it; tr() pointers are stable per language.
            const char* kTabs[] = { materializr::tr("Items"),
                                    materializr::tr("History") };
            if (m_touchRightTab > 1) m_touchRightTab = 1; // migrate old 3-tab value
            const int tab = touchui::segmented("rightTabs", kTabs, 2,
                                               m_touchRightTab);
            if (tab != m_touchRightTab) {
                m_touchRightTab = tab;
                saveAppSettings();
            }
            // Scrolling body below the pinned switcher. The panels' content
            // renderers are the same code the desktop docks host - identical
            // behavior, different container.
            if (ImGui::BeginChild("##touchRightBody", ImVec2(0, 0), false)) {
                if (m_touchRightTab == 0) {
                    if (m_itemsPanel && m_itemsPanel->renderContent()) {
                        m_hoveredBodyId = -1;
                    }
                } else {
                    // History on top, Properties beneath - one tab hosts
                    // both. When a history STEP is selected the History panel
                    // shows the step's editor INLINE, so the bottom Properties
                    // section would just duplicate an empty panel beneath it
                    // ("two properties windows, the bottom one blank") - give
                    // History the full height instead and skip the section.
                    const bool stepEditing =
                        m_historyPanel && m_historyPanel->getEditingStep() >= 0;
                    // History fills the panel; Properties is a bottom footer
                    // that SIZES TO ITS CONTENT (Steve: no dead gap above it,
                    // no premature scrollbar). The footer's real height is
                    // measured each frame; History reserves last frame's value
                    // (`-footerH` = fill all but that), so a selection change
                    // settles in one frame. Capped at half the panel so a
                    // many-field selection can't swallow the step list - past
                    // the cap the footer becomes a fixed scrolling box.
                    const float availH = ImGui::GetContentRegionAvail().y;
                    // Properties owns its height: it sizes to its content and
                    // NEVER scrolls, growing upward from the bottom as a
                    // selection needs more room. History takes whatever's left
                    // and scrolls (it always would - the step list is long).
                    // History keeps a small floor so it can't vanish entirely
                    // when a selection is field-heavy.
                    const float minHistH = ImGui::GetFrameHeightWithSpacing() * 2.5f;
                    // Bootstrap / re-show seed: History must reserve SOME footer
                    // room on the first frame (and the frame we leave step
                    // editing), or it fills the panel, pushes the footer past
                    // the bottom edge, and AutoResizeY - which only measures
                    // while visible - can never size it (stuck at 0). A rough
                    // seed makes the footer visible; it snaps to exact next
                    // frame.
                    if (!stepEditing && m_propsFooterH <= 0.0f)
                        m_propsFooterH = 120.0f * s;
                    const float footerH = stepEditing ? 0.0f
                        : std::min(m_propsFooterH,
                                   std::max(availH - minHistH, 0.0f));
                    if (ImGui::BeginChild("##histHalf", ImVec2(0, -footerH), false)) {
                        if (m_historyPanel) {
                            // Undo/redo live in the shell's top bar; the panel
                            // shows its step counter beside the label instead.
                            m_historyPanel->setShowUndoRedo(false);
                            m_historyPanel->renderContent();
                        }
                    }
                    ImGui::EndChild();
                    if (!stepEditing) {
                        const float footerTop = ImGui::GetCursorPosY();
                        ImGui::Separator();
                        touchui::sectionHeader(materializr::tr("Properties"));
                        // AutoResizeY (no max constraint) = exactly content
                        // height; NoScrollbar guarantees it never grows a
                        // scrollbar. History above already reserved this height
                        // via -footerH, so there's no dead gap and no outer
                        // scroll.
                        if (ImGui::BeginChild("##propsHalf", ImVec2(0, 0),
                                              ImGuiChildFlags_AutoResizeY,
                                              ImGuiWindowFlags_NoScrollbar)) {
                            if (m_propertiesPanel)
                                m_propertiesPanel->renderContent();
                        }
                        ImGui::EndChild();
                        // Measure the whole footer (separator + header + box) so
                        // next frame's History split reserves exactly this much.
                        m_propsFooterH = ImGui::GetCursorPosY() - footerTop;
                    }
                    // (When step editing, keep the last measured footer height
                    //  so re-showing Properties reserves the right room at once.)
                }
            }
            ImGui::EndChild();
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }

    // (The old bottom-left FULL pill folded into the Focus cycle above.)
    // The panel/viewport edge tabs (pop-in/out chevrons) render in
    // renderModernEdgeTabs(), called AFTER renderViewport so their windows are
    // submitted after the (NoBringToFrontOnFocus) Viewport window and sit ON
    // TOP of it. Submitting them here - before the viewport - let the viewport
    // cover them until a focus reorder (e.g. toggling Settings) surfaced them,
    // which read as "no chevrons on first launch" on the tablet.

    // ── fps readout - a small solid chip at the top-centre. Hidden entirely
    //    via Settings → Appearance → "Show FPS counter". Mirrors
    //    ImTouchLayout's readout (kept separate since Modern's shell doesn't
    //    share that file's local kFloat/margin locals) - this is the ONLY
    //    place Modern (the live desktop layout) draws it, so without this
    //    block the setting has no visible effect at all on desktop.
    if (m_showFps) {
        const ImGuiWindowFlags fpsFlags =
            (layoutui::kShellWindowFlags & ~ImGuiWindowFlags_NoBringToFrontOnFocus) |
            ImGuiWindowFlags_AlwaysAutoResize;
        ImGui::SetNextWindowPos(ImVec2(wp.x + ws.x * 0.5f, wp.y + topH + 8.0f * s),
                                ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.92f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, touchui::radius(14.0f * s));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, touchui::panelBg());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(9.0f * s, 4.0f * s));
        if (ImGui::Begin("##ModernFps", nullptr, fpsFlags)) {
            ImGui::SetWindowFontScale(0.82f);
            ImGui::TextColored(touchui::textDim(), materializr::tr("%.0f fps"),
                               ImGui::GetIO().Framerate);
            ImGui::SetWindowFontScale(1.0f);
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
    }

    // Center rect for renderViewport()'s pin.
    m_touchVpX = wp.x + railW;
    m_touchVpY = wp.y + topH;
    m_touchVpW = ws.x - railW - rightW;
    m_touchVpH = ws.y - topH;
}

// The panel/viewport pop-in/out edge tabs. Called AFTER renderViewport (see
// the dispatch in run()) so these windows are submitted last and sit above the
// Viewport window - otherwise the viewport covered them until a focus reorder.
// Geometry comes from m_touchVp* (the panel/viewport boundaries), set by
// renderModernLayout earlier this frame.
void Application::renderModernEdgeTabs() {
    // The tabs belong to the panel edges - when the landing page covers the
    // shell there are no edges to pop, and while a modal is up the dim layer
    // owns the screen. Both input and visual skip entirely (long-standing
    // bug: the old foreground-drawn chevrons floated over everything).
    if (m_landingPage && m_landingPage->isVisible()) return;
    if (ImGui::GetTopMostPopupModal() != nullptr) return;
    const float s = uiScale();
    const float tabW = 16.0f * s, tabH = 72.0f * s;
    const float midY = m_touchVpY + m_touchVpH * 0.5f;
    // side: -1 = tab bulges rightward (left rail edge), +1 = leftward.
    auto edgeTab = [&](const char* id, float edgeX, int side,
                       bool* hiddenVar, float* widthVar, float minW,
                       float maxW, bool* dragged) {
        // Anchor by the window's LEFT edge (pivot 0) so the flat side lands
        // exactly on the panel boundary. Push WindowMinSize 0 (tabW is below
        // the default 32) and derive geometry from our own winLeft, never
        // GetWindowPos - so cx = winLeft(+tabW) is exactly edgeX.
        const float winLeft = (side < 0) ? edgeX : edgeX - tabW;
        ImGui::SetNextWindowPos(ImVec2(winLeft, midY), ImGuiCond_Always,
                                ImVec2(0.0f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(tabW, tabH));
        ImGui::SetNextWindowBgAlpha(0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        // NOT kShellWindowFlags: those carry NoBringToFrontOnFocus, which (with
        // the Viewport window, also NoBringToFrontOnFocus, sharing this rect)
        // left the tab BURIED under the viewport in ImGui's persistent z-order
        // until an unrelated focus event surfaced it - "no chevrons on cold
        // start". Without the flag the tiny input window rises to the front on
        // creation and stays there (the viewport can't climb above it). The
        // VISUAL is drawn into the foreground draw list below, so it's on top
        // regardless of any window ordering.
        const ImGuiWindowFlags tabFlags =
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoFocusOnAppearing;
        if (ImGui::Begin(id, nullptr, tabFlags)) {
            const ImVec2 p(winLeft, midY - tabH * 0.5f); // our exact rect
            ImGui::SetCursorScreenPos(p);
            ImGui::InvisibleButton("##grip", ImVec2(tabW, tabH));
            const bool hov = ImGui::IsItemHovered();
            const bool act = ImGui::IsItemActive();
            if (hov || act)
                ImGui::SetMouseCursor(*hiddenVar ? ImGuiMouseCursor_Hand
                                                 : ImGuiMouseCursor_ResizeEW);
            // Drag = resize (visible panel only); a few px of slop separates a
            // tap from a drag.
            if (act && !*hiddenVar && ImGui::IsMouseDragging(0, 4.0f)) {
                *dragged = true;
                *widthVar += (side < 0 ? 1.0f : -1.0f) *
                             ImGui::GetIO().MouseDelta.x / s;
                if (*widthVar < minW) *widthVar = minW;
                if (*widthVar > maxW) *widthVar = maxW;
            }
            if (ImGui::IsItemDeactivated()) {
                if (*dragged) {
                    saveAppSettings();          // resize ended
                } else {
                    *hiddenVar = !*hiddenVar;   // tap: pop out / back in
                    saveAppSettings();
                }
                *dragged = false;
            }

            // The tab window's OWN draw list - it already rises above the
            // viewport on creation (see the flags note above), and unlike the
            // foreground list it lets dialogs/panels opened later stack above
            // the chevron naturally. (The foreground list made the wedges
            // float over every dialog - the bug this replaces. If "no
            // chevrons on cold start" ever returns on the tablet, the window
            // z-order fix regressed - fix THAT, don't move this back.)
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float cx = side < 0 ? p.x : p.x + tabW;
            const ImVec2 c(cx, p.y + tabH * 0.5f);
            const float pi = 3.1415926f;
            dl->PathArcTo(c, tabW - 1.0f * s,
                          side < 0 ? -pi * 0.5f : pi * 0.5f,
                          side < 0 ? pi * 0.5f : pi * 1.5f, 24);
            dl->PathFillConvex(ImGui::GetColorU32(
                (hov || act) ? touchui::rowBg() : touchui::panelBg()));
            // Chevron points where the panel edge moves on tap.
            const float bulge = side < 0 ? 1.0f : -1.0f;
            const float dir = *hiddenVar ? bulge : -bulge;
            const float chw = 4.0f * s, chh = 5.0f * s;
            const ImVec2 tipPt(c.x + bulge * 6.0f * s + dir * chw * 0.5f, c.y);
            dl->AddLine(ImVec2(tipPt.x - dir * chw, c.y - chh), tipPt,
                        ImGui::GetColorU32(touchui::textDim()), 2.0f * s);
            dl->AddLine(ImVec2(tipPt.x - dir * chw, c.y + chh), tipPt,
                        ImGui::GetColorU32(touchui::textDim()), 2.0f * s);
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
    };
    edgeTab("##railTab", m_touchVpX, -1, &m_leftPanelHidden,
            &m_touchRailW, 64.0f, 208.0f, &m_railTabDragged);
    edgeTab("##rightTab", m_touchVpX + m_touchVpW, +1, &m_rightPanelHidden,
            &m_touchRightW, 200.0f, 520.0f, &m_rightTabDragged);
}

} // namespace materializr
