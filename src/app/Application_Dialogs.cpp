#include "ui/UiTheme.h"
#include "ui/StepperRow.h"
#include "app/UserAxes.h"
#include "i18n.h"
#include "app/ui_layout_bridge.h"
#include "ui/TouchWidgets.h" // im-touch number-pad amount fields
#include "ui_scale.h"
#include "touch_mode.h"
#include "gl_common.h"
#include "url_open.h"
#include "../platform_defs.h"
#if !defined(MZ_MOBILE)
#include "../ai/AiConnectionTest.h"
#endif

#include <cstdlib>
#include <filesystem>
#include <map>
#include <glm/gtc/matrix_transform.hpp>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include "app/Application.h"
#include "modeling/ConstructionPlaneOp.h"
#include "app/Window.h"
#include "core/Verbose.h"
#include "core/NumParse.h"
#include "viewport/Viewport.h"
#include "viewport/Grid.h"
#include "viewport/ShapeRenderer.h"
#include "viewport/SketchRenderer.h"
#include "viewport/ViewCube.h"
#include "viewport/Picker.h"
#include "viewport/Gizmo.h"
#include "viewport/SelectionHighlight.h"
#include "viewport/BoxSelect.h"
#include "viewport/EdgeRenderer.h"
#include "viewport/BackgroundRenderer.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/SelectionManager.h"
#include "ui/Toolbar.h"
#include "ui/HistoryPanel.h"
#include "ui/ItemsPanel.h"
#include "ui/StatusBar.h"
#include "ui/ThemeManager.h"
#include "ui/PropertiesPanel.h"
#include "ui/AboutDialog.h"
#include "ui/ShortcutsPanel.h"
#include "ui/HelpPanel.h"
#include "ui/UpdateChecker.h"
#include "ui/WelcomeScreen.h"
#include "ui/LandingPage.h"
#include "app/layout/LayoutCommon.h"
#include "ui/OpDialogGrip.h"
#include "ui/ToolDialog.h"  // layoutui::logoTexture for the landing header
#include "mobile_files.h"             // mobileOpenUri (content: refs on mobile)
#include "platform_sdl.h"             // platformPrefPath: thumbnail cache dir
#include <cstring>
#include "modeling/Sketch.h"
#include "modeling/MeshTraceSetupOp.h"
#include "viewport/SectionCap.h"
#include "modeling/SketchSolver.h"
#include "modeling/SketchTool.h"
#include "modeling/TextSketchOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/ReplayOp.h"
#include "modeling/PrimitiveOp.h"
#include "modeling/PatchOp.h"
#include "modeling/ThreadOp.h"
#include <chrono>
#include <future>
#include "modeling/PushPullOp.h"
#include "modeling/TransformOp.h"
#include "modeling/SketchTransformOp.h"
#include "core/SketchCascadeTarget.h"
#include <gp_Quaternion.hxx>
#include "modeling/PlaneTransformOp.h"
#include "modeling/FilletProbe.h"
#include "ui/LengthField.h"
#include "modeling/MirrorOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/FilletOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/DeleteOp.h"
#include "modeling/SketchEditOp.h"
#include "io/StepIO.h"
#include "io/StlIO.h"
#include "io/StlExport.h"
#include "io/FileDialogs.h"
#include "io/ImageDecode.h"
#include <fstream>
#include "io/ProjectIO.h"
#include "io/Settings.h"
#include "modeling/Unfold.h"
#include "core/SheetSpec.h"
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <algorithm>
#include <cstdio>
#include <cstdarg>
#include "core/EventBus.h"
#include "plugin/PluginContext.h"
#include "plugin/PluginRegistry.h"

namespace materializr { namespace force_link { void linkAll(); } }

// Mouse-button index → display name (used by the Interactions panel).
static const char* mouseButtonName(int b) {
    switch (b) {
        case 0: return "Left";
        case 1: return "Right";
        case 2: return "Middle";
        default: return "?";
    }
}

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <gp_Ax3.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Plane.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <GProp_GProps.hxx>
#include <BRepGProp.hxx>
#include <gp_Ax1.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Mat.hxx>
#include <gp_XYZ.hxx>
#include "../ui/NumField.h"
#include "../android_platform.h" // kIsAndroid

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// Implementations split out of Application.cpp - the small modal/popup
// renderers that don't share state with the main 3D viewport.
namespace materializr {

void Application::renderSettings() {
    if (!m_showSettings) return;
    if (m_settingsRaise) {
        // An already-open Settings window can sit BURIED under the full-
        // screen home page (it only auto-focuses on first appearance) - the
        // gear then looks dead. Raise on every explicit open request.
        ImGui::SetNextWindowFocus();
        m_settingsRaise = false;
    }
    // 630 wide: the keyboard-shortcut list (Navigation) needs the room.
    ImGui::SetNextWindowSize(uiSz(630, 420), ImGuiCond_Appearing);
    if (materializr::beginOnScreen("Settings", &m_showSettings)) {
        bool changed = false; // any change persists the settings file

        // Tabs share the same `changed` flag; the Apply/Close row below the
        // tab bar stays visible regardless of which tab is open. A scrolling
        // child holds the tab contents so the buttons stay pinned at the
        // bottom even when a tab's controls overflow.
        const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
        if (ImGui::BeginChild("SettingsBody", ImVec2(0, -footer))) {
            if (ImGui::BeginTabBar("SettingsTabs")) {

                // ── General ───────────────────────────────────────────────
                if (ImGui::BeginTabItem(materializr::tr("General###General"))) {
                    ImGui::SeparatorText(materializr::tr("Autosave"));
                    if (ImGui::Checkbox(materializr::tr("Autosave on close"), &m_autosaveEnabled)) changed = true;
                    ImGui::TextWrapped("%s", materializr::tr("Saves the project automatically when you close it or quit, once it has been saved to a file at least once - no prompt needed. Crash recovery is separate and always on."));
                    if (ImGui::Checkbox(materializr::tr("Also autosave every few minutes"), &m_autosavePeriodic)) changed = true;
                    ImGui::TextWrapped("%s", materializr::tr("Re-saves the project on a timer while it has unsaved changes, once it has been saved to a file at least once. Waits while a tool, a sketch or an undone step is open. Large projects can pause briefly while saving."));
                    ImGui::BeginDisabled(!m_autosavePeriodic);
                    if (ImGui::SliderInt(materializr::tr("Interval (min)"), &m_autosaveIntervalMin, 1, 30, "%d min")) changed = true;
                    ImGui::EndDisabled();
                    if ((m_autosaveEnabled || m_autosavePeriodic) && m_currentProjectPath.empty()) {
                        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s", materializr::tr("Save the project once to start autosaving."));
                    }

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Session"));
                    if (ImGui::Checkbox(materializr::tr("Reopen last session on launch"), &m_autoOpenLastProject)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("If on, Materializr reopens every project you had open when you quit - one tab each - and skips the home screen. Closing a project's tab before quitting leaves it out; projects that have never been saved aren't restored here (crash recovery offers those separately)."));

                    ImGui::Spacing();
                    if (ImGui::Checkbox(materializr::tr("Check for updates on launch"), &m_checkForUpdatesOnLaunch)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("If on, Materializr asks GitHub for the latest release at startup and pops a small dialog when a newer build is available. Turn off for offline or portable use; you can still check manually via Help → Check for Updates."));

                    ImGui::Spacing();
                    if (ImGui::Checkbox(materializr::tr("Include pre-release (beta) builds"), &m_includePrereleases)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Join the beta channel: update checks also consider pre-release builds (e.g. 1.3.0-beta.1) - early access to the next version's features, which may be rougher. Off keeps you on stable releases only."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Experimental (NiCAD ports)"));
                    if (ImGui::Checkbox(materializr::tr("Show Origin planes in 3D view"), &m_showOrigin)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Displays selectable translucent XY, XZ and YZ base planes and axes at the world origin."));
                    if (ImGui::Checkbox(materializr::tr("Combined Move gizmo (arrows + arcs + planes)"), &m_combinedMoveGizmo)) {
                        if (m_gizmo) m_gizmo->setCombinedEnabled(m_combinedMoveGizmo);
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Shows translate arrows, plane squares and rotation quarter-arcs together at a constant screen size (Fusion-style)."));
                    ImGui::EndTabItem();
                }

                // ── Appearance (layout, theme, visuals) ───────────────────
                // Everything that changes how the app LOOKS, gathered from the
                // old General / Sketch / Rendering tabs into one place.
                // "###Appearance" pins the ImGui ID to the ENGLISH name. Without
                // it the tab's identity is derived from its visible label, so
                // translating the label creates a different tab and the bar
                // jumps to another one the moment the language changes. Every
                // widget that carries state across frames -- tabs, headers,
                // tree nodes, windows -- needs this when its label is
                // translated. tr() splits on the first "##", so the visible
                // half is translated and "###Appearance" is re-attached intact.
                if (ImGui::BeginTabItem(materializr::tr("Appearance###Appearance"))) {
                    // Language first: it governs everything else on this tab,
                    // and someone hunting for it cannot read the labels around
                    // it, so it must be findable by position rather than text.
                    ImGui::SeparatorText(materializr::tr("Language"));
                    {
                        int lang = (m_language < 0) ? 0 : m_language;
                        // Native names, so the list stays readable no matter
                        // what the UI is currently set to.
                        const char* names[16];
                        const int n = std::min(materializr::languageCount(), 16);
                        for (int i = 0; i < n; ++i)
                            names[i] = materializr::languageNativeName(i);
                        if (ImGui::Combo(materializr::tr("Interface language"), &lang, names, n)) {
                            materializr::requestLanguage(lang);  // live + persists
                            m_language = lang;
                            changed = true;
                        }
                    }
                    ImGui::Spacing();

                    ImGui::SeparatorText(materializr::tr("Units"));
                    // ONE mutually-exclusive choice, so a dropdown; order
                    // matches materializr::LengthUnit and the Settings int.
                    // The model stays millimetres - this changes what every
                    // length readout shows and what typed lengths mean.
                    {
                        int unit = m_displayUnit;
                        const char* unitNames[] = {
                            materializr::tr("Millimetres"), materializr::tr("Centimetres"),
                            materializr::tr("Metres"),      materializr::tr("Inches"),
                            materializr::tr("Feet") };
                        if (ImGui::Combo(materializr::tr("Display unit"), &unit, unitNames, 5)) {
                            applyDisplayUnitChange(unit);
                            changed = true;
                        }
                        ImGui::SetItemTooltip("%s", materializr::tr(
                            "Unit for every length you see and type. Geometry is "
                            "stored in millimetres regardless; a typed value may "
                            "also carry its own unit, e.g. 2in or 50mm."));
                    }
                    ImGui::Spacing();

                    ImGui::SeparatorText(materializr::tr("Layout"));
                    // Interface layout is ONE mutually-exclusive choice
                    // (UiLayout in io/Settings.h) - a dropdown so the modes
                    // can never combine into an inconsistent state. The combo
                    // order matches the enum's numeric values.
                    int layoutMode = static_cast<int>(m_uiLayout);
                    const char* layoutNames[] = { "Classic", "Modern", "im-touch" };
                    if (ImGui::Combo(materializr::tr("Interface"), &layoutMode, layoutNames, 3)) {
                        m_uiLayout = static_cast<UiLayout>(layoutMode);
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Classic: the traditional docked panels and menu bar. Modern: a top app bar, tool rail and side panel. im-touch: a near-zero-chrome full-screen viewport with floating controls only. Switches immediately; each layout keeps its own arrangement."));

                    ImGui::Spacing();
                    if (ImGui::Button(materializr::tr("Reset tool order"))) {
                        m_railOrder.reset();
                        changed = true;
                    }
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s", materializr::tr("Put the Modern and im-touch tool rails back in their default order. To rearrange a rail, press and hold a tool for a moment, then drag it to a new place."));
                    ImGui::SameLine();
                    if (ImGui::Button(materializr::tr("Reset panel layout"))) resetLayout();
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s", materializr::tr("Restore the default panel arrangement - use this if a panel gets dragged off-screen or docking gets messy. Also re-applies the interface scale to the panel widths."));

                    ImGui::Spacing();
                    // One multiplier over everything the interface draws, not
                    // just text: the font atlas, padding, widgets, toolbar
                    // heights, cursor and default panel widths all derive from
                    // the same scale, so they stay in proportion. Baked at
                    // startup like Touch mode, hence the restart note.
                    ImGui::SeparatorText(materializr::tr("Interface scale"));
                    ImGui::BeginDisabled(m_cliUiScale > 0.0f);
                    {
                        int pct = static_cast<int>(m_uiScaleUser * 100.0f + 0.5f);
                        ImGui::SetNextItemWidth(materializr::uiSz(200, 0).x);
                        if (ImGui::SliderInt("##uiScaleUser", &pct, 50, 250, "%d%%",
                                             ImGuiSliderFlags_AlwaysClamp)) {
                            m_uiScaleUser = static_cast<float>(pct) / 100.0f;
                        }
                        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
                        ImGui::SameLine();
                        if (ImGui::Button(materializr::tr("Reset##uiScale")) &&
                            m_uiScaleUser != 1.0f) {
                            m_uiScaleUser = 1.0f;
                            changed = true;
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::TextWrapped("%s", materializr::tr("Makes the whole interface larger or smaller: text, buttons, spacing and panels together. 100% is the size picked for your display (in Touch mode, the finger-sized default). Takes effect on restart."));
                    if (m_cliUiScale > 0.0f) {
                        ImGui::TextDisabled("%s", materializr::tr("This launch was started with --ui-scale, which takes priority."));
                    } else if (std::abs(m_uiScaleUser - m_uiScaleApplied) > 1e-4f) {
                        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s", materializr::tr("Restart Materializr to apply the new size, then use Reset panel layout if the panels look cramped."));
                    }

                    ImGui::Spacing();
                    // Touch mode is a separate axis (input model), independent of
                    // the layout above - it swaps mouse/keyboard for finger
                    // gestures + larger targets and takes full effect on restart.
                    if (ImGui::Checkbox(materializr::tr("Touch mode (large UI + touch gestures)"), &m_touchMode)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("On: finger-sized UI, long-press menus, on-screen toggles, trackpad navigation. Off: the desktop mouse/keyboard layout - use it with an attached mouse/keyboard. Takes full effect on restart."));
                    // Numeric entry rides on this flag (ui/NumField.h gates the
                    // in-app pad on touchMode()), which is not something anyone
                    // would guess from "Touch mode". Say so here rather than add
                    // a second setting for it: with a keyboard attached, turning
                    // this off is already the way back to typing.
                    ImGui::TextWrapped("%s", materializr::tr("Also switches numeric fields between the in-app number pad and the system keyboard."));
                    if (materializr::touchMode() != m_touchMode) {
                        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s", materializr::tr("Restart Materializr to apply the new mode."));
                    }

                    if (materializr::kIsAndroid) {
                        ImGui::Spacing();
                        if (ImGui::Checkbox(materializr::tr("Full screen (hide the status bar)"), &m_androidFullscreen)) {
                            changed = true;
                        }
                        ImGui::TextWrapped("%s", materializr::tr("Off (default): the clock and notifications stay visible above the app. On: the app uses the whole screen; swipe down from the top edge to see the status bar."));
                    }

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Theme"));
                    // Theme selector (the View menu mirrors this).
                    if (m_themeManager->renderSelector()) {
                        m_themeManager->apply();
                        changed = true;
                    }

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Materials"));
                    if (ImGui::Checkbox(materializr::tr("Photo studio reflections"), &m_photoReflections)) {
                        applyRenderingSettings();
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Metal and varnished wood reflect a photographed studio. Off: a plain drawn studio instead."));


                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Toolbar tooltips"));
                    if (ImGui::Checkbox(materializr::tr("Show toolbar tooltips"), &m_showToolbarTooltips)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Hover any toolbar button for a short description of what it does. Turn off if you already know the tools and find the pop-ups distracting."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Overlays"));
                    if (ImGui::Checkbox(materializr::tr("Show FPS counter"), &m_showFps)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Show a small frames-per-second readout at the top of the screen (im-touch layout). Turn off to hide it entirely."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Modelling"));
                    // Fillet probe budget. OCCT's blend cannot be interrupted
                    // once entered, so every fillet is first proven to
                    // terminate on a worker within this window; exceeding it is
                    // the only way a bad radius can be refused instead of
                    // hanging the app.
                    if (ImGui::SliderFloat(materializr::tr("Fillet time limit"),
                                           &m_filletProbeSeconds, 0.25f, 30.0f,
                                           "%.2f s")) {
                        // setProbeBudget clamps authoritatively; no second
                        // copy of the range to drift out of sync with it.
                        materializr::fillet::setProbeBudget(m_filletProbeSeconds);
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr(
                        "How long a fillet may take before it is refused. OCCT's "
                        "blend cannot be cancelled once started, so a fillet is "
                        "first run on a background copy and abandoned if it "
                        "exceeds this. Raise it for large or heavy bodies where "
                        "fillets legitimately take longer; lower it if a fillet "
                        "that cannot be built keeps you waiting."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Selection"));
                    // Selection line width - how boldly picked edges/bodies are outlined.
                    if (ImGui::SliderFloat(materializr::tr("Selection line width"), &m_selectionLineWidth, 1.0f, 10.0f, "%.1f px")) {
                        if (m_selectionLineWidth < 1.0f) m_selectionLineWidth = 1.0f;
                        if (m_selectionLineWidth > 10.0f) m_selectionLineWidth = 10.0f;
                        applyRenderingSettings();
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Thickness of the highlight drawn over selected edges and bodies. Increase to make selected edges easier to see."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Sketch"));
                    // Sketch line width - how boldly sketch geometry reads over the grid.
                    if (ImGui::SliderFloat(materializr::tr("Sketch line width"), &m_sketchLineWidth, 1.0f, 6.0f, "%.1f px")) {
                        if (m_sketchLineWidth < 1.0f) m_sketchLineWidth = 1.0f;
                        if (m_sketchLineWidth > 6.0f) m_sketchLineWidth = 6.0f;
                        applyRenderingSettings();
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Thickness of sketch lines, circles and arcs (and the vertex dots). Increase if sketch geometry is too thin or blends into the grid."));
                    if (ImGui::SliderFloat(materializr::tr("Grid opacity"), &m_sketchGridOpacity,
                                           0.0f, 1.0f, "%.2f")) {
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Opacity of the sketch-plane grid. Lower it if the grid competes with your sketch lines; 0 hides it."));
                    if (ImGui::SliderFloat(materializr::tr("Grid thickness"), &m_sketchGridThickness,
                                           0.1f, 2.0f, "%.2fx")) {
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Sketch grid line width, as a multiplier of the default (1.0x). Raise it for a bolder grid, lower it for a finer one. Only affects the sketch-plane grid, not the ground."));
                    ImGui::EndTabItem();
                }

                // ── Sketch helpers (tooltips) ─────────────────────────────
                // Inference assistance now lives on a live Full/Reduced/Off
                // toggle in the sketch toolbar (no longer a persisted setting);
                // constraints are always on the right-click "Add Constraint"
                // menu. This tab keeps the toolbar-tooltip toggle.
                if (ImGui::BeginTabItem(materializr::tr("Sketch###Sketch"))) {
                    ImGui::SeparatorText(materializr::tr("Deleting sketches"));
                    if (ImGui::Checkbox(materializr::tr("Deleting a sketch also deletes the bodies built from it"), &m_deleteSketchRemovesBodies)) changed = true;
                    ImGui::TextWrapped("%s", materializr::tr("Off (default): the bodies stay, as plain solids, when you delete the sketch they were extruded or lathed from. On: the bodies that sketch created are deleted with it (bodies it only cut into are kept). Each is its own undo step."));
                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Drawing inferences"));
                    ImGui::TextWrapped("%s", materializr::tr("As you draw, coloured ghost guides show alignment (perpendicular, parallel, on-axis, on-midpoint, etc.) and the cursor snaps. Full adds hover-to-charge references (dwell on a point / midpoint / face vertex to align from it). Reduced is the classic guides only, no hover-charging. Off is grid only. Constraints live on the sketch right-click \"Add Constraint\" menu."));

                    ImGui::Spacing();
                    {
                        // The combo edits the live sketch tool inference level,
                        // which currentSettings() then reads back when the file
                        // saves below - so the user's last-set level survives a
                        // relaunch regardless of whether they used this combo or
                        // the toolbar's live cycle button.
                        using IL = SketchTool::InferenceLevel;
                        int cur = m_sketchTool
                            ? static_cast<int>(m_sketchTool->getInferenceLevel()) : 0;
                        const char* labels[] = { materializr::tr("Full"), materializr::tr("Reduced"),
                                                 materializr::tr("Off"), materializr::tr("Max (touch)") };
                        if (ImGui::Combo(materializr::tr("Inference level"), &cur, labels, 4)) {
                            if (m_sketchTool) {
                                IL next = (cur == 1) ? IL::Reduced
                                        : (cur == 2) ? IL::Off
                                        : (cur == 3) ? IL::Max
                                                     : IL::Full;
                                m_sketchTool->setInferenceLevel(next);
                            }
                            changed = true;
                        }
                        ImGui::SetItemTooltip("%s", materializr::tr("Max widens snap/alignment catch ranges for fingertips - stronger than Full. Full and below behave the same on every device."));
                    }

                    ImGui::Spacing();
                    {
                        // Angle-snap increment for the line tool. Maps the combo
                        // index to a degree value; 0 = off (free angles only).
                        static const int kDegs[] = { 0, 5, 15, 30, 45, 90 };
                        const char* degLabels[] = {
                            "Off", "5°", "15°", "30°", "45°", "90°" };
                        int curDeg = m_sketchTool ? m_sketchTool->getAngleSnapDeg() : 15;
                        int idx = 2; // default 15°
                        for (int i = 0; i < 6; ++i) if (kDegs[i] == curDeg) idx = i;
                        if (ImGui::Combo(materializr::tr("Angle snap"), &idx, degLabels, 6)) {
                            if (m_sketchTool) m_sketchTool->setAngleSnapDeg(kDegs[idx]);
                            changed = true;
                        }
                        ImGui::SetItemTooltip("%s", materializr::tr("While drawing a line, snap its direction to multiples of this angle from the start point. Lower = more snap rays (15° is the classic CAD default); higher = only the cardinal angles; Off = free angles."));
                    }

                    ImGui::Spacing();
                    ImGui::TextDisabled("%s", materializr::tr("Grid step scaling lives in the snap popup (click the grid badge in the viewport)."));

                    ImGui::Spacing();
                    if (ImGui::Checkbox(materializr::tr("Show level toggle in sketch toolbar"),
                                        &m_showInferenceToolbarToggle)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Off hides the live Full / Reduced / Off cycle button from the sketch toolbar - use this combo instead. On (default) keeps the per-session button visible."));

                    ImGui::Spacing();
                    if (ImGui::Checkbox(materializr::tr("Show measurements with Select tool"),
                                        &m_showSelectionMeasurements)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("With the Select tool, selected lines show their length, circles show diameter and radius, and arcs show radius, sweep angle and arc length. Selecting several lines also shows a total. Splines are not measured."));

                    ImGui::Spacing();
                    if (ImGui::Checkbox(materializr::tr("Shade closed profiles on inactive sketches"),
                                        &m_shadeProfiles)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Shows a pale warm fill inside closed loops on visible sketches that are not being edited (depth-tested against bodies)."));

                    ImGui::Spacing();
                    if (ImGui::Checkbox(materializr::tr("Show spline curvature comb"),
                                        &m_showCurvatureComb)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Draws curvature teeth and an envelope along splines in the active sketch to help spot bumps or sharp bends."));

                    ImGui::EndTabItem();
                }

                // ── Navigation (camera + touch) ───────────────────────────
                if (ImGui::BeginTabItem(materializr::tr("Navigation###Navigation"))) {
                    ImGui::SeparatorText(materializr::tr("Mouse"));
                    ImGui::TextWrapped("%s", materializr::tr("Choose which mouse button orbits and which pans. Zoom is always the scroll wheel."));
                    ImGui::Spacing();

                    const char* buttons[] = { materializr::tr("Left"), materializr::tr("Middle"),
                                              materializr::tr("Right") };
                    // Map button index <-> combo index (Left=0, Middle=2, Right=1 in ImGui).
                    auto toCombo = [](int b) { return b == 0 ? 0 : (b == 2 ? 1 : 2); };
                    auto fromCombo = [](int c) { return c == 0 ? 0 : (c == 1 ? 2 : 1); };

                    // Trackpad preset: both orbit and pan on the left button (with Shift
                    // toggling between them). Mirrors what most laptops without a middle
                    // mouse button can reach. Editing the combos manually disables the box.
                    bool trackpad = (m_settingsOrbitButton == 0 && m_settingsPanButton == 0);
                    if (ImGui::Checkbox(materializr::tr("Trackpad mode (left-drag = orbit, Shift+left = pan)"),
                                        &trackpad)) {
                        if (trackpad) { m_settingsOrbitButton = 0; m_settingsPanButton = 0; }
                        else          { m_settingsOrbitButton = 2; m_settingsPanButton = 1; }
                    }

                    int orbitC = toCombo(m_settingsOrbitButton);
                    if (ImGui::Combo(materializr::tr("Orbit"), &orbitC, buttons, 3)) m_settingsOrbitButton = fromCombo(orbitC);
                    int panC = toCombo(m_settingsPanButton);
                    if (ImGui::Combo(materializr::tr("Pan"), &panC, buttons, 3)) m_settingsPanButton = fromCombo(panC);

                    if (!trackpad && (m_settingsOrbitButton == 0 || m_settingsPanButton == 0)) {
                        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s", materializr::tr("Note: Left is also used to select; assigning it here may conflict."));
                    }
                    ImGui::TextDisabled("%s", materializr::tr("Orbit/Pan buttons take effect on Apply."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Double-click"));
                    // Trackpads double-tap slower than a mouse; a too-short
                    // window splits a slow body double-click into two single
                    // clicks, which cycle-selects past the body. Applied live.
                    if (ImGui::SliderFloat(materializr::tr("Double-click speed"), &m_doubleClickTime,
                                           0.20f, 0.75f, "%.2f s")) {
                        if (m_doubleClickTime < 0.20f) m_doubleClickTime = 0.20f;
                        if (m_doubleClickTime > 0.75f) m_doubleClickTime = 0.75f;
                        ImGui::GetIO().MouseDoubleClickTime = m_doubleClickTime;
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Max time between two clicks to count as a double-click. Raise it if double-clicking to select a body feels too fast on a trackpad. Default 0.30 s."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Mouse sensitivity"));
                    // One uniform multiplier on orbit / pan / zoom input deltas
                    // - so a trackpad that's already slow at the OS level
                    // doesn't whip the camera around. Applied live (the camera
                    // multiplies it onto each delta on the next mouse event).
                    {
                        float sens = m_viewport->getCamera().getMouseSensitivity();
                        if (ImGui::SliderFloat(materializr::tr("Mouse sensitivity"), &sens,
                                               0.10f, 3.00f, "%.2fx")) {
                            m_viewport->getCamera().setMouseSensitivity(sens);
                            changed = true;
                        }
                        ImGui::TextWrapped("%s", materializr::tr("Scales orbit, pan, and zoom uniformly. Lower it if a trackpad feels too fast compared to desktop cursor speed; raise it for a snappier feel with a mouse. 1.00x is the default baseline."));
                    }

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Orbit behaviour"));
                    // Level (turntable) orbit toggle - applied live.
                    bool level = m_viewport->getCamera().isLevelOrbit();
                    if (ImGui::Checkbox(materializr::tr("Level orbit (keep horizon flat)"), &level)) {
                        m_viewport->getCamera().setLevelOrbit(level);
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("On: orbiting is a level turntable. Off: free trackball that can tumble in any direction."));

                    if (ImGui::Checkbox(materializr::tr("Animate camera moves"), &m_animateCamera)) {
                        changed = true;
                    }
                    ImGui::TextWrapped("%s", materializr::tr("Glide to the sketch plane so you can follow where the view went. Off: cut straight to it."));

                    // Invert the cube-drag → orbit direction.
                    if (ImGui::Checkbox(materializr::tr("Invert ViewCube drag direction"), &m_invertCubeDrag)) {
                        changed = true;
                    }

                    if (materializr::touchMode()) {
                        ImGui::Spacing();
                        ImGui::SeparatorText(materializr::tr("Touch sensitivity"));
                        ImGui::TextWrapped("%s", materializr::tr("Scale how far the camera moves per gesture (1.00x = default)."));
                        // ##suffix keeps the visible label ("Orbit"/"Pan") but
                        // gives a unique ID: the Orbit/Pan mouse-button Combos
                        // above share this tab's ID scope, so a bare "Orbit"/"Pan"
                        // slider collided with them (ImGui id-conflict warning).
                        // Zoom had no matching Combo, which is why it never warned.
                        if (ImGui::SliderFloat(materializr::tr("Orbit##touchSens"), &m_touchOrbitSens, 0.25f, 3.0f, "%.2fx")) changed = true;
                        if (ImGui::SliderFloat(materializr::tr("Pan##touchSens"),   &m_touchPanSens,   0.25f, 3.0f, "%.2fx")) changed = true;
                        if (ImGui::SliderFloat(materializr::tr("Zoom##touchSens"),  &m_touchZoomSens,  0.25f, 3.0f, "%.2fx")) changed = true;
                    }

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Panels (Materializr classic UI)"));
                    ImGui::TextWrapped("%s", materializr::tr("Show or hide the classic interface's docked panels. Applies to the classic UI only - the im-touch shell arranges its own panels."));
                    if (ImGui::Checkbox(materializr::tr("Tools"),        &m_showTools))        changed = true;
                    if (ImGui::Checkbox(materializr::tr("Interactions"), &m_showInteractions)) changed = true;
                    if (ImGui::Checkbox(materializr::tr("History"),      &m_showHistory))      changed = true;
                    if (ImGui::Checkbox(materializr::tr("Items"),        &m_showItems))        changed = true;
                    if (ImGui::Checkbox(materializr::tr("Properties"),   &m_showProperties))   changed = true;

                    ImGui::Spacing();
                    renderKeyBindingsSettings(changed);
                    ImGui::EndTabItem();
                }

                // ── Rendering ─────────────────────────────────────────────
                if (ImGui::BeginTabItem(materializr::tr("Rendering###Rendering"))) {
                    ImGui::SeparatorText(materializr::tr("Lighting"));
                    // Lighting - tame the harsh single-direction shadows.
                    ImGui::TextWrapped("%s", materializr::tr("Lighting controls how evenly the model is lit."));
                    if (ImGui::SliderFloat(materializr::tr("Ambient"), &m_lightAmbient, 0.0f, 1.0f, "%.2f")) {
                        applyRenderingSettings();
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Higher values brighten shadowed faces for more uniform lighting."));
                    if (ImGui::Checkbox(materializr::tr("Headlight (light follows camera)"), &m_lightHeadlight)) {
                        applyRenderingSettings();
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("The face you're looking at is always lit; removes large cast shadows."));
                    if (ImGui::Checkbox(materializr::tr("Fill light (soften opposite side)"), &m_lightFill)) {
                        applyRenderingSettings();
                        changed = true;
                    }

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Quality"));
                    // Anti-aliasing.
                    const char* aaItems[] = { materializr::tr("Off"), "2x", "4x", "8x" };
                    auto samplesToIdx = [](int s) { return s >= 8 ? 3 : (s >= 4 ? 2 : (s >= 2 ? 1 : 0)); };
                    const int idxToSamples[] = { 0, 2, 4, 8 };
                    int aaIdx = samplesToIdx(m_msaaSamples);
                    if (ImGui::Combo(materializr::tr("Anti-aliasing"), &aaIdx, aaItems, 4)) {
                        m_msaaSamples = idxToSamples[aaIdx];
                        applyRenderingSettings();
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Multisampling (MSAA) smooths jagged edges in the viewport."));

                    // Experimental (#123): workarounds for a grid that shimmers
                    // under multisampling on some GPU drivers (seen on Intel Arc).
                    const char* gridItems[] = {
                        materializr::tr("Default"),
                        materializr::tr("1: measure line width directly"),
                        materializr::tr("2: grid without multisampling"),
                        materializr::tr("3: both"),
                    };
                    if (ImGui::Combo(materializr::tr("Grid rendering (experimental)"),
                                     &m_gridMode, gridItems, 4)) {
                        applyRenderingSettings();
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr(
                        "Only change this if the grid looks speckled or flickering with "
                        "anti-aliasing on. Try 1, 2 and 3 and keep whichever fixes it."));

                    // Mesh quality - denser tessellation for smoother curved surfaces.
                    const char* mqItems[] = { materializr::tr("Low"), materializr::tr("Medium"),
                                              materializr::tr("High"), materializr::tr("Ultra") };
                    if (ImGui::Combo(materializr::tr("Mesh quality"), &m_meshQuality, mqItems, 4)) {
                        if (m_meshQuality < 0) m_meshQuality = 0;
                        if (m_meshQuality > 3) m_meshQuality = 3;
                        m_meshesDirty = true; // re-tessellate at the new density
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Higher quality uses more polygons, smoothing curves and holes."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Imported meshes (STL)"));
                    // Wireframe of imported mesh bodies - toggling applies live by
                    // re-running just the mesh bodies' edge rebuild.
                    if (ImGui::Checkbox(materializr::tr("Show mesh wireframe"), &m_meshShowWireframe)) {
                        for (int id : m_document->getAllBodyIds())
                            if (m_document->isBodyMesh(id)) markBodyDirty(id);
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Draw the facet edges of imported STL bodies. Turn off for a clean shaded surface to sketch on."));
                    // Default fidelity pre-filling the STL import dialog's slider.
                    if (ImGui::SliderFloat(materializr::tr("Default STL accuracy"), &m_stlImportAccuracy,
                                           0.0f, 1.0f, "%.2f")) {
                        m_stlImportAccuracy = std::clamp(m_stlImportAccuracy, 0.0f, 1.0f);
                        changed = true;
                    }
                    ImGui::SetItemTooltip("%s", materializr::tr("Pre-fills the STL import dialog. Lower = coarser/faster with larger merged flat faces; higher = more faithful but heavier."));

                    ImGui::Spacing();
                    ImGui::SeparatorText(materializr::tr("Speed log"));
                    // Diagnostics switch, not a rendering setting: deliberately
                    // does not set `changed`, so nothing here persists or applies
                    // live. Not saved across restarts either.
                    bool perfOn = m_perfLog.active();
                    if (ImGui::Checkbox(materializr::tr("Record a speed log"), &perfOn)) {
                        if (perfOn) startPerfLog();
                        else m_perfLog.stop(platformTicksNs());
                    }
                    ImGui::TextWrapped("%s", materializr::tr(
                        "Records how fast the 3D view is drawn, how long opening, importing and editing take, and memory use. Also records app and device details and the number and type of steps. No file names or geometry. The log stays on this device until you export it. Turning this on again replaces the old log."));
                    std::error_code ecLog;
                    const bool hasLog = std::filesystem::exists(perfLogPath(), ecLog);
                    if (!hasLog) ImGui::BeginDisabled();
                    if (ImGui::Button(materializr::tr("Export speed log..."))) {
                        // Flush first so the exported file carries the batches
                        // that are still open at export time.
                        m_perfLog.flush(platformTicksNs());
                        // Copy rather than move: the log must stay in place so
                        // later exports carry everything recorded since.
                        const std::string src = perfLogPath();
                        materializr::FileDialogs::exportFile(
                            "Export Speed Log", "materializr-speed-log.txt", "text/plain",
                            {{"Text Files", "*.txt"}},
                            [this, src](const std::string& dest) -> bool {
                                std::error_code ce;
                                std::filesystem::copy_file(src, dest,
                                    std::filesystem::copy_options::overwrite_existing, ce);
                                if (ce) {
                                    std::fprintf(stderr, "Save failed: %s\n", ce.message().c_str());
                                    showToast(materializr::tr("Save failed - see log"));
                                    return false;
                                }
                                return true;
                            });
                    }
                    if (!hasLog) ImGui::EndDisabled();
                    ImGui::EndTabItem();
                }

#if !defined(MZ_MOBILE)
                if (ImGui::BeginTabItem(materializr::tr("AI Assistant###AI Assistant"))) {
                    if (ImGui::Checkbox(materializr::tr("Show the AI Assistant"), &m_aiSettings.enabled))
                        changed = true;
                    ImGui::SetItemTooltip("%s", materializr::tr("Off: there is no AI button anywhere, and nothing is sent. Your key and model stay saved."));
                    // Off means off: greyed out, Test Connection included.
                    ImGui::BeginDisabled(!m_aiSettings.enabled);
                    static char anthropicKeyBuf[256] = {};
                    static char anthropicModelBuf[128] = {};
                    static char openAiKeyBuf[256] = {};
                    static char openAiUrlBuf[256] = {};
                    static char openAiModelBuf[128] = {};
                    // buffersLoaded only ever populates once per process lifetime. If
                    // m_aiSettings changes from outside this tab, the displayed fields go
                    // stale; no other tab in this dialog has a "reload on dialog open"
                    // pattern to follow, and Import no longer touches m_aiSettings (see
                    // Application::importSettings), so this is an accepted limitation.
                    static bool buffersLoaded = false;
                    if (!buffersLoaded) {
                        std::snprintf(anthropicKeyBuf, sizeof(anthropicKeyBuf), "%s",
                                     m_aiSettings.anthropicApiKey.c_str());
                        std::snprintf(anthropicModelBuf, sizeof(anthropicModelBuf), "%s",
                                     m_aiSettings.anthropicModel.c_str());
                        std::snprintf(openAiKeyBuf, sizeof(openAiKeyBuf), "%s",
                                     m_aiSettings.openAiApiKey.c_str());
                        std::snprintf(openAiUrlBuf, sizeof(openAiUrlBuf), "%s",
                                     m_aiSettings.openAiBaseUrl.c_str());
                        std::snprintf(openAiModelBuf, sizeof(openAiModelBuf), "%s",
                                     m_aiSettings.openAiModel.c_str());
                        buffersLoaded = true;
                    }

                    int providerIdx = m_aiSettings.provider == materializr::AiProvider::Anthropic ? 0 : 1;
                    const char* providerNames[] = {"Anthropic", materializr::tr("OpenAI-compatible (OpenAI/Ollama/LM Studio)")};
                    if (ImGui::Combo(materializr::tr("Provider"), &providerIdx, providerNames, 2)) {
                        m_aiSettings.provider = providerIdx == 0 ? materializr::AiProvider::Anthropic
                                                                  : materializr::AiProvider::OpenAiCompatible;
                        changed = true;
                    }

                    if (m_aiSettings.provider == materializr::AiProvider::Anthropic) {
                        if (ImGui::InputText(materializr::tr("API Key"), anthropicKeyBuf, sizeof(anthropicKeyBuf),
                                             ImGuiInputTextFlags_Password)) {
                            m_aiSettings.anthropicApiKey = anthropicKeyBuf;
                            changed = true;
                        }
                        if (ImGui::InputText(materializr::tr("Model"), anthropicModelBuf, sizeof(anthropicModelBuf))) {
                            m_aiSettings.anthropicModel = anthropicModelBuf;
                            changed = true;
                        }
                    } else {
                        if (ImGui::InputText(materializr::tr("API Key"), openAiKeyBuf, sizeof(openAiKeyBuf),
                                             ImGuiInputTextFlags_Password)) {
                            m_aiSettings.openAiApiKey = openAiKeyBuf;
                            changed = true;
                        }
                        if (ImGui::InputText(materializr::tr("Base URL"), openAiUrlBuf, sizeof(openAiUrlBuf))) {
                            m_aiSettings.openAiBaseUrl = openAiUrlBuf;
                            changed = true;
                        }
                        if (ImGui::InputText(materializr::tr("Model"), openAiModelBuf, sizeof(openAiModelBuf))) {
                            m_aiSettings.openAiModel = openAiModelBuf;
                            changed = true;
                        }
                    }
                    ImGui::TextWrapped("%s", materializr::tr(
                        "Point the base URL at http://localhost:11434/v1 for Ollama, or "
                        "LM Studio's local server address, to run without any cloud key."));

                    // Test Connection: fires one minimal, tool-free request against
                    // the current in-memory settings (auto-persisted the same frame
                    // they change, via saveAppSettings() below) so the user gets a
                    // yes/no on their setup before ever opening the chat overlay - the
                    // whole point of "quick and simple" per the spec.
                    static std::future<materializr::ai::LlmTurnResult> testFuture;
                    static std::string testResultText;
                    static bool testResultIsError = false;
                    const bool testBusy = testFuture.valid() &&
                        testFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
                    if (testFuture.valid() &&
                        testFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                        try {
                            materializr::ai::LlmTurnResult r = testFuture.get();
                            testResultIsError = !r.ok;
                            testResultText = r.ok ? std::string(materializr::tr("Connection OK."))
                                                   : materializr::trFormat("Failed: %s", r.error);
                        } catch (const std::exception& e) {
                            testResultIsError = true;
                            testResultText = materializr::trFormat("Failed: %s", e.what());
                        }
                    }
                    ImGui::BeginDisabled(testBusy);
                    if (ImGui::Button(materializr::tr("Test Connection"))) {
                        testResultText.clear();
                        testFuture = materializr::ai::testConnection(m_aiSettings);
                    }
                    ImGui::EndDisabled();
                    if (testBusy) { ImGui::SameLine(); ImGui::TextDisabled("%s", materializr::tr("Testing...")); }
                    if (!testResultText.empty()) {
                        ImGui::TextColored(testResultIsError ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
                                                             : ImVec4(0.4f, 1.0f, 0.4f, 1.0f),
                                           "%s", testResultText.c_str());
                    }
                    ImGui::EndDisabled();
                    ImGui::EndTabItem();
                }
#endif // !defined(MZ_MOBILE)

                ImGui::EndTabBar();
            }
        }
        ImGui::EndChild();

        ImGui::Separator();
        if (ImGui::Button(materializr::tr("Apply"), materializr::uiSz(90, 0))) {
            m_orbitButton = m_settingsOrbitButton;
            m_panButton = m_settingsPanButton;
            changed = true;
            m_showSettings = false; // Apply commits + dismisses; matches expectation
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Close"), materializr::uiSz(90, 0))) {
            m_showSettings = false;
        }

        // Import/Export the whole preference set as JSON, for backup or sharing
        // between machines. The file browsers render on the next frames; import
        // applies live and persists, so dismiss the dialog to avoid showing
        // stale staged values over freshly-imported ones.
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Import..."), materializr::uiSz(90, 0))) {
            importSettings();
            m_showSettings = false;
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Export..."), materializr::uiSz(90, 0))) {
            exportSettings();
        }

        if (changed) saveAppSettings();
    }
    ImGui::End();
}

// Settings > Navigation > Keyboard shortcuts: every rebindable shortcut with its
// current key, click one then press the new combination. Changes apply live and
// are saved through `changed` like the rest of the dialog; the defaults live in
// KeyBindings.cpp.
void Application::renderKeyBindingsSettings(bool& changed) {
    ImGui::SeparatorText(materializr::tr("Keyboard Shortcuts"));
    ImGui::TextWrapped("%s", materializr::tr("Click a shortcut, then press the new key combination. Esc cancels. A combination already in use is taken from its old action. Esc, Enter and Space cannot be assigned."));
    ImGui::Spacing();

    ImGuiIO& io = ImGui::GetIO();
    const int frame = ImGui::GetFrameCount();

    // Capture first, so a binding made this frame shows in the list below. The
    // key pressed becomes the binding AND must not run as a command: the
    // capture's end frame is recorded for handleShortcuts to skip.
    if (m_keyCapture != KeyAction::COUNT) {
        m_keyCaptureSeenFrame = frame;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            m_keyCapture = KeyAction::COUNT;
            m_keyCaptureEndFrame = frame;
        } else {
            for (int k : KeyBindings::bindableKeys()) {
                if (!ImGui::IsKeyPressed(static_cast<ImGuiKey>(k), false)) continue;
                KeyChord c;
                c.key = k;
                c.ctrl = Window::isCtrlDown() || io.KeyCtrl;
                c.shift = io.KeyShift;
                c.alt = io.KeyAlt;
                if (!KeyBindings::bindable(c)) {
                    m_keyBindNote = materializr::tr("That key combination is reserved.");
                } else {
                    const KeyAction taken = m_keyBindings.assign(m_keyCapture, c);
                    m_keyBindNote = (taken == KeyAction::COUNT) ? std::string()
                        : materializr::trFormat("Taken from: %s.",
                              materializr::tr(KeyBindings::info(taken).label));
                    changed = true;
                }
                m_keyCapture = KeyAction::COUNT;
                m_keyCaptureEndFrame = frame;
                break;
            }
        }
        // A click anywhere but the armed button gives up the capture.
        if (m_keyCapture != KeyAction::COUNT && ImGui::IsMouseClicked(0) &&
            !ImGui::IsAnyItemHovered())
            m_keyCapture = KeyAction::COUNT;
    }

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("##keybindings", 3, flags)) {
        ImGui::TableSetupColumn("##action", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##shortcut", ImGuiTableColumnFlags_WidthFixed, materializr::uiSz(190, 0).x);
        ImGui::TableSetupColumn("##reset", ImGuiTableColumnFlags_WidthFixed, materializr::uiSz(150, 0).x);

        const char* group = nullptr;
        for (int i = 0; i < KeyBindings::count(); ++i) {
            const KeyAction a = KeyBindings::fromIndex(i);
            const KeyActionInfo& inf = KeyBindings::info(a);
            if (!group || std::strcmp(group, inf.group) != 0) {
                group = inf.group;
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Spacing();
                ImGui::TextColored(materializr::accentText(), "%s", materializr::tr(inf.group));
            }
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextWrapped("%s", materializr::tr(inf.label));

            ImGui::TableSetColumnIndex(1);
            const bool capturing = (m_keyCapture == a);
            std::string text = capturing ? std::string(materializr::tr("Press a key..."))
                             : m_keyBindings.chord(a).bound() ? keyLabel(a)
                             : std::string(materializr::tr("Unassigned"));
            if (capturing)
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button((text + "###bind").c_str(), ImVec2(-FLT_MIN, 0))) {
                m_keyCapture = capturing ? KeyAction::COUNT : a;
                m_keyCaptureSeenFrame = frame;
                m_keyBindNote.clear();
            }
            if (capturing) ImGui::PopStyleColor();

            ImGui::TableSetColumnIndex(2);
            ImGui::BeginDisabled(!m_keyBindings.chord(a).bound());
            if (ImGui::Button(materializr::tr("Clear"))) {
                m_keyBindings.unbind(a);
                m_keyBindNote.clear();
                changed = true;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(m_keyBindings.isDefault(a));
            if (ImGui::Button(materializr::tr("Reset"))) {
                // Taking the default back may displace an action that has since
                // been bound to the same combination.
                const KeyAction taken = m_keyBindings.assign(a, inf.def);
                m_keyBindNote = (taken == KeyAction::COUNT) ? std::string()
                    : materializr::trFormat("Taken from: %s.",
                          materializr::tr(KeyBindings::info(taken).label));
                changed = true;
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    if (!m_keyBindNote.empty())
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s", m_keyBindNote.c_str());
    ImGui::Spacing();
    if (ImGui::Button(materializr::tr("Reset all shortcuts"))) {
        m_keyBindings.resetAll();
        m_keyCapture = KeyAction::COUNT;
        m_keyBindNote.clear();
        changed = true;
    }
}

void Application::renderMirrorPopup() {
    if (m_showMirrorPopup) {
        ImGui::OpenPopup("MirrorPopup");
        m_showMirrorPopup = false;
    }
    if (ImGui::BeginPopup("MirrorPopup")) {
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Mirror across"));
        ImGui::Separator();

        // Mirror the body across the plane on its own bounding box for the chosen
        // axis (the copy lands flush beside the original).
        auto mirrorAxis = [&](int axis) {
            try {
                auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
                // One plane for the whole selection (the union box), so a group
                // mirrors as a group and keeps its internal layout.
                Bnd_Box bb;
                for (int mid : m_mirrorBodyIds)
                    BRepBndLib::Add(m_document->getBody(mid), bb);
                if (bb.IsVoid()) return;
                double x1, y1, z1, x2, y2, z2; bb.Get(x1, y1, z1, x2, y2, z2);
                double cx = (x1 + x2) * 0.5, cy = (y1 + y2) * 0.5, cz = (z1 + z2) * 0.5;
                gp_Pnt pt; gp_Dir dir;
                // `axis` is the user's (app/UserAxes.h); each plane sits on that axis's low side.
                if (axis == 0)      { pt = gp_Pnt(x1, cy, cz); dir = gp_Dir(1, 0, 0); }
                else if (axis == 1) { pt = gp_Pnt(cx, cy, z2); dir = gp_Dir(0, 0, 1); }
                else                { pt = gp_Pnt(cx, y1, cz); dir = gp_Dir(0, 1, 0); }
                for (int mid : m_mirrorBodyIds) {
                    auto op = std::make_unique<MirrorOp>();
                    op->setBody(mid);
                    op->setPlane(MirrorPlane::Custom);
                    op->setCustomPlane(gp_Ax2(pt, dir));
                    op->setKeepOriginal(true);
                    m_history->pushOperation(std::move(op), *m_document);
                }
            } catch (...) {}
        };

        if (ImGui::Button(materializr::tr("X axis"), materializr::uiSz(150, 0))) { mirrorAxis(0); ImGui::CloseCurrentPopup(); }
        if (ImGui::Button(materializr::tr("Y axis"), materializr::uiSz(150, 0))) { mirrorAxis(1); ImGui::CloseCurrentPopup(); }
        if (ImGui::Button(materializr::tr("Z axis"), materializr::uiSz(150, 0))) { mirrorAxis(2); ImGui::CloseCurrentPopup(); }
        ImGui::Separator();
        // About the world origin, not the body's own edge: the copy lands where a
        // part and its twin sit either side of the origin (#153). Named in the
        // user's Z-up axes, like the AI mirror tool: world Y is "up" here.
        ImGui::TextDisabled("%s", materializr::tr("Through the origin"));
        auto mirrorOrigin = [&](MirrorPlane plane) {
            auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
            for (int mid : m_mirrorBodyIds) {
                auto op = std::make_unique<MirrorOp>();
                op->setBody(mid);
                op->setPlane(plane);
                op->setKeepOriginal(true);
                m_history->pushOperation(std::move(op), *m_document);
            }
        };
        if (ImGui::Button(materializr::tr("X = 0 plane"), materializr::uiSz(150, 0))) { mirrorOrigin(MirrorPlane::YZ); ImGui::CloseCurrentPopup(); }
        if (ImGui::Button(materializr::tr("Y = 0 plane"), materializr::uiSz(150, 0))) { mirrorOrigin(MirrorPlane::XY); ImGui::CloseCurrentPopup(); }
        if (ImGui::Button(materializr::tr("Z = 0 plane"), materializr::uiSz(150, 0))) { mirrorOrigin(MirrorPlane::XZ); ImGui::CloseCurrentPopup(); }
        ImGui::Separator();
        if (ImGui::Button(materializr::tr("Across a face…"), materializr::uiSz(150, 0))) {
            m_mirrorPickFace = true; // next planar face click defines the mirror plane
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Application::renderUpdatePopup() {
    if (!m_showUpdatePopup) return;
    // Startup dialogs take turns for the popup-stack level (see the Welcome
    // screen's render site in Application.cpp run(), and the identical gate
    // on renderProjectRecoveryPrompt/renderSketchRecoveryPrompt): this popup
    // and the crash-recovery prompts both call OpenPopup() unconditionally
    // every frame, and two such raw reopens contending for the same level
    // closes each other every frame forever - neither ever draws, while the
    // modal dim still blocks all input (see run()'s comment on this class of
    // bug). The launch-time update check resolves on a background thread and
    // can flip m_showUpdatePopup true at ANY frame, including while a
    // recovery prompt is up - hold off exactly like those prompts hold off
    // for Welcome, until they've resolved.
    if (m_welcomeScreen && m_welcomeScreen->isVisible()) return;
    if (m_pendingProjectRecovery || m_pendingSketchRecovery) return;

    ImGui::OpenPopup("Check for Updates");

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(uiSz(400, 220), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("Check for Updates", &m_showUpdatePopup,
                               ImGuiWindowFlags_NoResize)) {
        // First open: run the network check.
        if (!m_updateChecked) {
            auto r = UpdateChecker::check("materializr-cad", "materializr",
                                          m_includePrereleases);
            m_updateCurrent     = r.current;
            m_updateLatest      = r.latest;
            m_updateAvailable   = r.updateAvailable;
            m_updateReleaseUrl  = r.releasePageUrl;
            m_updateMessage     = r.ok ? "" : r.errorMessage;
            m_updateChecked     = true;
        }

        ImGui::Text(materializr::tr("Current version: %s"), m_updateCurrent.c_str());
        if (!m_updateLatest.empty()) {
            ImGui::Text(materializr::tr("Latest release:  %s"), m_updateLatest.c_str());
        }
        ImGui::Spacing();

        if (!m_updateMessage.empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f),
                               materializr::tr("Couldn't reach GitHub: %s"), m_updateMessage.c_str());
        } else if (m_updateAvailable) {
            ImGui::TextColored(ImVec4(0.6f, 1.0f, 0.6f, 1.0f), "%s", materializr::tr("A newer release is available."));
            ImGui::TextWrapped("%s", materializr::tr("Download the new build from the release page; the installer or portable zip will replace this one."));
            ImGui::Spacing();
            if (ImGui::Button(materializr::tr("Open Release Page"), materializr::uiSz(180, 0))) {
                // m_updateReleaseUrl is the GitHub API's html_url - server
                // controlled - so open it via the shell-free helper, pinned to
                // github.com (a tampered response can neither inject a shell
                // command nor redirect the user elsewhere).
                materializr::openUrl(m_updateReleaseUrl, "https://github.com/");
            }
        } else {
            ImGui::TextColored(ImVec4(0.6f, 1.0f, 0.6f, 1.0f), "%s", materializr::tr("You are running the latest release."));
        }

        ImGui::Spacing();
        ImGui::Separator();
        if (ImGui::Button(materializr::tr("Close"), materializr::uiSz(100, 0))) {
            m_showUpdatePopup = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Re-check"), materializr::uiSz(100, 0))) {
            m_updateChecked = false;
        }
        ImGui::EndPopup();
    } else {
        m_showUpdatePopup = false;
    }
}

// Rotate type-in panel. Appears as soon as the Rotate gizmo is active (same
// pattern as renderScalePanel), for one item or many - bodies, sketches and
// construction planes alike. The gizmo's drag snaps to 15 deg (45 deg soft), so
// this is the way to type an exact angle. Apply does not rotate anything itself:
// it queues one rotation per non-zero axis and the viewport's gizmo commit path
// runs them, so undo / replay / sketch-link handling match a mouse drag.
void Application::renderRotatePanel() {
    // Typed degrees live as long as the tool does: leaving Rotate (or losing the
    // selection) ends the session.
    auto endSession = [&] {
        for (int i = 0; i < 3; ++i) m_multiRotate[i] = m_multiRotateApplied[i] = 0.0f;
        m_rotateSteps.clear();
        m_rotatePending = false;
    };
    if (m_inSketchMode || !m_gizmo || m_gizmo->getMode() != GizmoMode::Rotate) {
        endSession();
        return;
    }
    const bool isPlane = m_selection->primaryType() == SelectionType::Plane;
    if (!m_selection->hasSelectedBodies() && !m_selection->hasSelectedSketches() &&
        !m_selection->hasSelectedSketchRegions() && !isPlane) {
        endSession();
        return;
    }
    if (isPlane && !m_planeGizmoArmed) {   // see renderMovePanel
        endSession();
        return;
    }
    // The Construction Plane dialog has its own "Rotate by" fields (#196).
    if (m_planeOpActive) return;

    // An Apply has fully drained once the queue is empty and the gizmo commit is
    // done; whatever it pushed onto history becomes one Revert step.
    if (m_rotatePending && m_typedRotateQueue.empty() && !m_gizmoDragging) {
        m_rotatePending = false;
        const int after = m_history->currentStep();
        if (after > m_rotatePendingBefore) {
            TypedRotateStep st{m_rotatePendingBefore, after, {0, 0, 0}};
            for (int i = 0; i < 3; ++i) st.delta[i] = m_rotatePendingDelta[i];
            m_rotateSteps.push_back(st);
        }
    }

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(230, 0));
    materializr::toolDialogBegin("##RotatePanel", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize, materializr::tr("Rotate"));
    materializr::toolDialogRemember(uiScale());

    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Rotate (degrees)"));
    ImGui::Separator();

    // User axes (Z up): user X = world X, user Y = world -Z, user Z = world Y -
    // the same remap the Scale panel and the gizmo's own readout use.
    const char* axisLabels[3] = {"X", "Y", "Z"};
    const ImVec4 axisColors[3] = {
        ImVec4(1.00f, 0.35f, 0.35f, 1.0f),   // user X = world X: red gizmo axis
        ImVec4(0.35f, 1.00f, 0.35f, 1.0f),   // user Y = world -Z: green gizmo axis
        ImVec4(0.40f, 0.55f, 1.00f, 1.0f),   // user Z = world Y: blue gizmo axis
    };
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        ImGui::TextColored(axisColors[i], "%s", axisLabels[i]);
        ImGui::SameLine(28);
        ImGui::SetNextItemWidth(95.0f);
        materializr::inputNumber("##deg", &m_multiRotate[i], 0.0f, 0.0f, "%.3f");
        ImGui::SameLine(); ImGui::TextUnformatted("\xC2\xB0");
        ImGui::PopID();
    }

    ImGui::Spacing();
    // Fields persist; Apply rotates by whatever the field has gained since the
    // last Apply, so editing 30 -> 45 turns the part another 15.
    float pending[3];
    bool anyNonZero = false;
    for (int i = 0; i < 3; ++i) {
        pending[i] = m_multiRotate[i] - m_multiRotateApplied[i];
        anyNonZero |= std::abs(pending[i]) > 1e-3f;
    }
    const bool busy = m_gizmoDragging || !m_typedRotateQueue.empty() || m_rotatePending;
    ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
    ImGui::BeginDisabled((!anyNonZero && !touchui::numberTyped()) || busy);
    if (touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(70, 0)))) {
        const int userToWorld[3] = {0, 2, 1};
        m_rotatePendingBefore = m_history->currentStep();
        for (int i = 0; i < 3; ++i) {
            m_rotatePendingDelta[i] = 0.0f;
            if (std::abs(pending[i]) > 1e-3f) {
                m_typedRotateQueue.push_back({userToWorld[i], materializr::userAxisSign(i) * pending[i]});
                m_rotatePendingDelta[i] = pending[i];
                m_multiRotateApplied[i] = m_multiRotate[i];
            }
        }
        m_rotatePending = true;
        m_wakeFrames = std::max(m_wakeFrames, 5); // render-on-demand: let the commit run
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    // Revert = undo of this panel's last Apply; greyed unless that Apply is still
    // the latest thing in history.
    const bool canRevert = !busy && !m_rotateSteps.empty() &&
                           m_rotateSteps.back().after == m_history->currentStep() &&
                           !anyInteractivePreviewActive();
    ImGui::BeginDisabled(!canRevert);
    if (ImGui::Button(materializr::tr("Undo"), materializr::uiSz(70, 0))) {
        const TypedRotateStep st = m_rotateSteps.back();
        m_rotateSteps.pop_back();
        for (int n = st.after - st.before; n > 0 && m_history->canUndo(); --n)
            undoWithCascade();
        for (int i = 0; i < 3; ++i) {
            m_multiRotate[i]        -= st.delta[i];
            m_multiRotateApplied[i] -= st.delta[i];
        }
        m_wakeFrames = std::max(m_wakeFrames, 5);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Close"), materializr::uiSz(70, 0))) {
        endSession();
        m_gizmo->setMode(GizmoMode::Translate);
    }
    ImGui::PopItemFlag();
    ImGui::End();
}

// Move type-in panel: the Translate-gizmo twin of renderRotatePanel. Fields are
// per user axis (Z up) in the current length unit and persist until the tool is
// left; Apply moves by (field - already applied) through the gizmo's commit path
// (history, link detaching and sketch handling match a mouse drag, minus grid
// snapping). Undo reverts the last Apply while it is still the latest step.
// Standalone sketches keep their own panel (renderSketchMovePanel).
void Application::endMoveSession() {
    for (int i = 0; i < 3; ++i) m_multiMove[i] = m_multiMoveApplied[i] = 0.0f;
    m_moveSteps.clear();
    m_movePending = false;
}

void Application::renderMovePanel() {
    const bool isPlane = m_selection && m_selection->primaryType() == SelectionType::Plane;
    // While the Construction Plane tool is open its own dialog carries these fields
    // (renderConstructionPlanePanel), so there is no second window to overlap the
    // ViewCube or outlive a cancel (#196). The session is left alone: it is the
    // same one, and ends the first frame the panel is wanted again and is not.
    if (m_planeOpActive) return;
    // A plane's gizmo exists only once Move is chosen (m_planeGizmoArmed), and the
    // typed Apply is carried out THROUGH that gizmo. Showing the panel for a merely
    // selected plane gave a field whose Apply did nothing and then stayed disabled.
    if (m_inSketchMode || !m_gizmo || m_gizmo->getMode() != GizmoMode::Translate ||
        m_selection->navigationOnly() ||
        (isPlane && !m_planeGizmoArmed) ||
        !(m_selection->hasSelectedBodies() || isPlane)) {
        endMoveSession();
        return;
    }

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(230, 0));
    materializr::toolDialogBegin("##MovePanel", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize, materializr::tr("Move"));
    materializr::toolDialogRemember(uiScale());

    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Move"));
    ImGui::Separator();
    renderMoveFields(/*embedded=*/false);
    ImGui::End();
}

// The typed-move fields with their Apply / Undo (and, in the standalone panel, Close).
// `embedded` is the Construction Plane dialog, which has its own way to close.
void Application::renderMoveFields(bool embedded) {
    // Its own ID scope: embedded in the Construction Plane dialog, whose own "Apply"
    // button would otherwise share this one's ID.
    ImGui::PushID("moveFields");
    if (m_movePending && m_typedMoveQueue.empty() && !m_gizmoDragging) {
        m_movePending = false;
        const int after = m_history->currentStep();
        if (after > m_movePendingBefore) {
            TypedRotateStep st{m_movePendingBefore, after, {0, 0, 0}};
            for (int i = 0; i < 3; ++i) st.delta[i] = m_movePendingDelta[i];
            m_moveSteps.push_back(st);
        }
    }
    // User axes (Z up): user X = world X, user Y = world -Z, user Z = world Y.
    const char* axisLabels[3] = {"X", "Y", "Z"};
    const ImVec4 axisColors[3] = {
        ImVec4(1.00f, 0.35f, 0.35f, 1.0f),   // user X = world X: red gizmo axis
        ImVec4(0.35f, 1.00f, 0.35f, 1.0f),   // user Y = world -Z: green gizmo axis
        ImVec4(0.40f, 0.55f, 1.00f, 1.0f),   // user Z = world Y: blue gizmo axis
    };
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        ImGui::TextColored(axisColors[i], "%s", axisLabels[i]);
        ImGui::SameLine(28);
        ImGui::SetNextItemWidth(95.0f);
        materializr::lengthField("##mv", &m_multiMove[i]);
        ImGui::SameLine(); ImGui::TextUnformatted(materializr::unitSuffix());
        ImGui::PopID();
    }

    ImGui::Spacing();
    float pending[3];
    bool anyNonZero = false;
    for (int i = 0; i < 3; ++i) {
        pending[i] = m_multiMove[i] - m_multiMoveApplied[i];
        anyNonZero |= std::abs(pending[i]) > 1e-4f;
    }
    const bool busy = m_gizmoDragging || !m_typedMoveQueue.empty() || m_movePending;
    ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
    ImGui::BeginDisabled((!anyNonZero && !touchui::numberTyped()) || busy);
    if (touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(70, 0)))) {
        m_movePendingBefore = m_history->currentStep();
        for (int i = 0; i < 3; ++i) {
            m_movePendingDelta[i] = pending[i];
            m_multiMoveApplied[i] = m_multiMove[i];
        }
        m_typedMoveQueue.push_back(materializr::userToWorld(glm::vec3(pending[0], pending[1], pending[2])));
        m_movePending = true;
        m_wakeFrames = std::max(m_wakeFrames, 5); // render-on-demand: let the commit run
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool canRevert = !busy && !m_moveSteps.empty() &&
                           m_moveSteps.back().after == m_history->currentStep() &&
                           !anyInteractivePreviewActive();
    ImGui::BeginDisabled(!canRevert);
    if (ImGui::Button(materializr::tr("Undo"), materializr::uiSz(70, 0))) {
        const TypedRotateStep st = m_moveSteps.back();
        m_moveSteps.pop_back();
        for (int n = st.after - st.before; n > 0 && m_history->canUndo(); --n)
            undoWithCascade();
        for (int i = 0; i < 3; ++i) {
            m_multiMove[i]        -= st.delta[i];
            m_multiMoveApplied[i] -= st.delta[i];
        }
        m_wakeFrames = std::max(m_wakeFrames, 5);
    }
    ImGui::EndDisabled();
    if (!embedded) {
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Close"), materializr::uiSz(70, 0))) {
            endMoveSession();
            m_selection->setNavigationOnly(true);   // hide the gizmo, keep the selection
        }
    }
    ImGui::PopItemFlag();
    ImGui::PopID();
}

void Application::renderScalePanel() {
    // Shown only while the Scale gizmo is active with a body selected.
    if (m_inSketchMode || !m_selection->hasSelectedBodies()) return;
    if (m_gizmo->getMode() != GizmoMode::Scale) return;

    // mm mode only makes sense for a single body - multi-body scale needs a
    // dimensionless factor. Force Percent if more than one body is in the
    // selection so the popup stays coherent.
    const bool singleBody = (m_selection->selectedBodyCount() == 1);
    if (!singleBody) m_scaleUnitMode = ScaleUnitMode::Percent;

    // Resolve the (single-body) bbox now so mm-mode fields can pre-fill from
    // the live dimensions. user-Z-up remap: user X = world X, user Y = world
    // Z, user Z = world Y (matches the Properties size readout and the
    // move-gizmo Z-bottom label).
    const int userToWorld[3] = {0, 2, 1};
    double worldMins[3] = {0, 0, 0};
    double userExtents[3] = {0, 0, 0};
    int targetBodyId = -1;
    bool haveBbox = false;
    if (singleBody) {
        targetBodyId = m_selection->getSelection()[0].bodyId;
        try {
            const TopoDS_Shape& shape = m_document->getBody(targetBodyId);
            if (!shape.IsNull()) {
                Bnd_Box bb;
                BRepBndLib::AddOptimal(shape, bb, Standard_False, Standard_False);
                if (!bb.IsVoid()) {
                    Standard_Real x1, y1, z1, x2, y2, z2;
                    bb.Get(x1, y1, z1, x2, y2, z2);
                    worldMins[0] = x1; worldMins[1] = y1; worldMins[2] = z1;
                    const double worldExtents[3] = {
                        x2 - x1, y2 - y1, z2 - z1,
                    };
                    for (int i = 0; i < 3; ++i)
                        userExtents[i] = worldExtents[userToWorld[i]];
                    haveBbox = true;
                }
            }
        } catch (...) {}
    }

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(280, 0));
    materializr::toolDialogBegin("##ScalePanel", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize, materializr::tr("Scale"));
    materializr::toolDialogRemember(uiScale());

    const bool mm = (m_scaleUnitMode == ScaleUnitMode::Millimeter);
    // Two calls, not one format string with a conditional: TextColored is
    // printf-style, and the mm branch takes an argument the other does not.
    // Sharing one call left "%s" with nothing to consume it - undefined
    // behaviour, and the compiler said so (-Wformat-insufficient-args).
    if (mm)
        ImGui::TextColored(materializr::accentText(), materializr::trf("Scale (target %s)"),
                           materializr::unitSuffix());
    else
        ImGui::TextColored(materializr::accentText(), "%s",
                           materializr::trFormat("Scale (%% of current)").c_str());
    ImGui::Separator();

    // Unit toggle. mm disabled when multi-body so we don't mislead - there's
    // no single "current dimension" to type a target against.
    ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
    ImGui::BeginDisabled(!singleBody);
    if (ImGui::RadioButton("%", !mm))  m_scaleUnitMode = ScaleUnitMode::Percent;
    ImGui::SameLine();
    if (ImGui::RadioButton(materializr::unitSuffix(), mm))  m_scaleUnitMode = ScaleUnitMode::Millimeter;
    ImGui::EndDisabled();

    ImGui::SameLine(0.0f, 20.0f);
    ImGui::Checkbox(materializr::tr("Uniform"), &m_scaleUniform);
    ImGui::PopItemFlag();

    ImGui::Spacing();

    // Per-axis edit row. % mode: m_scalePct in [0,inf]; field is a percent.
    // mm mode: m_scaleMmEdit[i].buf reflects the current bbox extent on the
    // user-X/Y/Z axis (Z-up); typing a new value reflects the absolute
    // target dimension. Uniform mirrors percent value (% mode) or ratio
    // (mm mode) so the body keeps proportional in both modes.
    const char* axisLabels[3] = {"X", "Y", "Z"};
    const ImVec4 axisColors[3] = {
        ImVec4(1.00f, 0.35f, 0.35f, 1.0f),   // user X = world X: red gizmo axis
        ImVec4(0.35f, 1.00f, 0.35f, 1.0f),   // user Y = world -Z: green gizmo axis
        ImVec4(0.40f, 0.55f, 1.00f, 1.0f),   // user Z = world Y: blue gizmo axis
    };

    if (!mm) {
        for (int i = 0; i < 3; ++i) {
            ImGui::PushID(i);
            ImGui::TextColored(axisColors[i], "%s", axisLabels[i]);
            ImGui::SameLine(28);
            ImGui::SetNextItemWidth(95.0f);
            if (materializr::inputNumber("##pct", &m_scalePct[i], 0.0f, 0.0f, "%.1f")) {
                if (m_scaleUniform) {
                    m_scalePct[0] = m_scalePct[1] = m_scalePct[2] = m_scalePct[i];
                }
            }
            ImGui::SameLine(); ImGui::Text("%%");
            ImGui::PopID();
        }
    } else {
        // mm mode - show current dim, target on commit applies a per-axis
        // ratio anchored at bbox-min so growth happens along +axis only
        // (predictable, matches the old body-dim-editor anchor).
        for (int i = 0; i < 3; ++i) {
            auto& edit = m_scaleMmEdit[i];
            if (haveBbox && (!edit.focused || edit.bodyId != targetBodyId)) {
                materializr::formatLengthDigits(edit.buf, sizeof(edit.buf), userExtents[i]);
            }
            ImGui::PushID(100 + i);
            ImGui::TextColored(axisColors[i], "%s", axisLabels[i]);
            ImGui::SameLine(28);
            ImGui::SetNextItemWidth(95.0f);
            if (materializr::touchMode()) {
                // Number pad. Its commit pins the buffer like a keyboard edit
                // would (focused), or the next frame reseeds it from the
                // body's current extent and Apply never sees the target.
                if (materializr::inputNumberText("##extent", edit.buf, sizeof(edit.buf))) {
                    edit.focused = true;
                    edit.bodyId = targetBodyId;
                    edit.initialExtent = userExtents[i];
                }
            } else {
            ImGui::InputText("##mm", edit.buf, sizeof(edit.buf),
                             ImGuiInputTextFlags_AutoSelectAll);   // letters: "2in"
            if (ImGui::IsItemActivated()) {
                edit.focused = true;
                edit.bodyId = targetBodyId;
                edit.initialExtent = userExtents[i];
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) edit.focused = false;
            }
            ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
            ImGui::PopID();
        }
    }

    ImGui::Spacing();
    ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
    if (touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(86, 0)))) {
        if (m_selection->hasSelectedBodies()) {
            int bodyId = m_selection->getSelection()[0].bodyId;
            float sx = 1.0f, sy = 1.0f, sz = 1.0f;       // per-WORLD-axis ratios
            double cx = 0, cy = 0, cz = 0;               // pivot in world coords

            try {
                const TopoDS_Shape& shape = m_document->getBody(bodyId);
                Bnd_Box bb;
                BRepBndLib::AddOptimal(shape, bb, Standard_False, Standard_False);
                if (!bb.IsVoid()) {
                    Standard_Real x1, y1, z1, x2, y2, z2;
                    bb.Get(x1, y1, z1, x2, y2, z2);

                    if (!mm) {
                        // % mode: existing centre-pivot scale.
                        cx = (x1 + x2) * 0.5; cy = (y1 + y2) * 0.5; cz = (z1 + z2) * 0.5;
                        sx = m_scalePct[0] / 100.0f;
                        // The fields are user X / Y / Z: user Y is world Z, user Z world Y.
                        sy = (m_scaleUniform ? m_scalePct[0] : m_scalePct[2]) / 100.0f;
                        sz = (m_scaleUniform ? m_scalePct[0] : m_scalePct[1]) / 100.0f;
                    } else if (haveBbox) {
                        // mm mode: target dims → ratios on each USER axis,
                        // then route to WORLD axes via userToWorld. Pivot at
                        // bbox-MIN so the body grows along +axis only.
                        double targetUser[3];
                        for (int i = 0; i < 3; ++i) {
                            // parseFinite: "1e999" → inf passed the > 0 guards
                            // below and exploded the body; garbage input now
                            // means "no scale on this axis" (ratio stays 1).
                            targetUser[i] = 0.0;
                            (void)materializr::parseLength(m_scaleMmEdit[i].buf,
                                                           targetUser[i]);
                        }
                        // Uniform mode: derive ratio from whichever axis the
                        // user most recently changed (focused), or from X by
                        // default. Mirror that ratio to the other axes.
                        int driver = 0;
                        for (int i = 0; i < 3; ++i)
                            if (m_scaleMmEdit[i].focused) { driver = i; break; }
                        if (m_scaleUniform &&
                            userExtents[driver] > 1e-6 &&
                            targetUser[driver] > 0.0) {
                            const double r = targetUser[driver] / userExtents[driver];
                            for (int i = 0; i < 3; ++i)
                                targetUser[i] = userExtents[i] * r;
                        }
                        double userRatio[3] = {1, 1, 1};
                        for (int i = 0; i < 3; ++i) {
                            if (userExtents[i] > 1e-6 && targetUser[i] > 0.0)
                                userRatio[i] = targetUser[i] / userExtents[i];
                        }
                        // user → world remap. Default per-world-axis ratio
                        // stays 1; only the axes that map from a user slot
                        // get overwritten (all three do).
                        float worldRatio[3] = {1.0f, 1.0f, 1.0f};
                        for (int i = 0; i < 3; ++i)
                            worldRatio[userToWorld[i]] = static_cast<float>(userRatio[i]);
                        sx = worldRatio[0]; sy = worldRatio[1]; sz = worldRatio[2];
                        cx = x1; cy = y1; cz = z2; // pivot at the user-min corner (user Y runs against world Z)
                    }
                }
            } catch (...) {}

            if (sx > 0.001f && sy > 0.001f && sz > 0.001f &&
                (std::abs(sx - 1) > 1e-4f ||
                 std::abs(sy - 1) > 1e-4f ||
                 std::abs(sz - 1) > 1e-4f)) {
                // Around the PUSH, not around the bounding-box read above: that
                // try block closes before the operation runs, so a scope there
                // would observe no change and leave the scaled body stale.
                auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
                auto op = std::make_unique<TransformOp>();
                op->setBodyId(bodyId);
                op->setType(TransformType::Scale);
                op->setCenter(cx, cy, cz);
                op->setScaleXYZ(sx, sy, sz);
                m_history->pushOperation(std::move(op), *m_document);
            }
            // Reset % fields after Apply. mm-mode fields reseed naturally
            // from the new bbox next frame.
            m_scalePct[0] = m_scalePct[1] = m_scalePct[2] = 100.0f;
            for (int i = 0; i < 3; ++i) m_scaleMmEdit[i].focused = false;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Reset"), materializr::uiSz(86, 0))) {
        m_scalePct[0] = m_scalePct[1] = m_scalePct[2] = 100.0f;
        for (int i = 0; i < 3; ++i) m_scaleMmEdit[i].focused = false;
    }
    // The other type-in panels (Move, Rotate) have a Close; this one had none, so the
    // only way out of Scale was to pick another tool (#196). Back to Move with the
    // gizmo hidden, selection kept - what Move's own Close does.
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Close"), materializr::uiSz(86, 0))) {
        m_scalePct[0] = m_scalePct[1] = m_scalePct[2] = 100.0f;
        for (int i = 0; i < 3; ++i) m_scaleMmEdit[i].focused = false;
        m_gizmo->setMode(GizmoMode::Translate);
        m_selection->setNavigationOnly(true);
    }
    ImGui::PopItemFlag();
    ImGui::End();
}

void Application::renderInteractionsPanel() {
    // A quick-reference of the viewport interactions, docked above Items. The
    // camera rows reflect the live mouse bindings chosen in File > Settings.
    // No collapse handle - Settings > Panels owns show/hide now, so the per-window
    // minimize is just wasted title-bar space.
    ImGui::Begin("Interactions", nullptr, ImGuiWindowFlags_NoCollapse);
    // Action label in a fixed left column, keys to its right. Keeping the action
    // first (it's short) means a long key string extends rightward instead of
    // overlapping the label.
    // Action label, then the binding. Desktop aligns the binding in a fixed
    // column (120 px); touch lays it out ragged (binding right after the label
    // with default spacing) because the 2x font makes a fixed column either
    // overlap the label or force the panel wide - ragged never overlaps and
    // needs the least width.
    const bool touchRagged = materializr::touchMode();
    auto row = [touchRagged](const char* action, const char* keys) {
        const float startX = ImGui::GetCursorPosX();
        ImGui::TextUnformatted(action);
        if (touchRagged) ImGui::SameLine();
        else {
            // The binding column is 120 px, but never closer than a gap after
            // the label: a long action ("Move / Rotate / Scale", #233) or a
            // wider font used to run into its own keys.
            const float afterLabel = startX + ImGui::GetItemRectSize().x +
                                     ImGui::GetStyle().ItemSpacing.x * 2.0f;
            ImGui::SameLine(std::max(120.0f, afterLabel));
        }
        ImGui::TextColored(materializr::accentText(), "%s", keys);
    };
    if (materializr::touchMode()) {
    // Touch gesture reference. The mouse/keyboard legend is nonsense on a bare
    // tablet ("Scroll wheel", "Ctrl+Click", "W/E/R"), so show the actual finger
    // gestures. Labels/values kept short so the panel can stay narrow. With a
    // mouse/keyboard attached, turn off touch mode for the desktop bindings.
    ImGui::SeparatorText(materializr::tr("Camera"));
    row("Orbit", "1-finger drag");
    row("Pan", "2-finger drag");
    row("Zoom", "Pinch");
    row("Reset view", "View menu");
    ImGui::SeparatorText(materializr::tr("Select"));
    row("Face", "Tap");
    row("Context menu", "Long-press");
    row("Body", "Hold ▸ Body");
    row("Add to sel.", "Multi-Select");
    ImGui::SeparatorText(materializr::tr("Sketch"));
    row("Draw", "Tap or drag");
    row("Finish / cancel", "Buttons");
    row("Dimension", "Tap + type");
    ImGui::SeparatorText(materializr::tr("General"));
    row("Nav lock", "Move toggle");
    row("Undo / redo", "Buttons");
    } else {
    char orbitKeys[32], panKeys[32];
    std::snprintf(orbitKeys, sizeof(orbitKeys), "%s-drag", mouseButtonName(m_orbitButton));
    std::snprintf(panKeys, sizeof(panKeys), "%s-drag", mouseButtonName(m_panButton));
    ImGui::SeparatorText(materializr::tr("Camera"));
    row("Orbit", orbitKeys);
    row("Pan", panKeys);
    row("Zoom", "Scroll wheel");
    // Keyboard rows show the live binding (Settings > Navigation), "-" when unbound.
    auto lab = [this](KeyAction a) {
        const std::string l = keyLabel(a);
        return l.empty() ? std::string("-") : l;
    };
    row("Reset view", lab(KeyAction::ResetCamera).c_str());
    ImGui::SeparatorText(materializr::tr("Select"));
    row("Select face", "Click");
    row("Select body", "Double-click");
    row("Select behind", "Slow double-click");
    row("Add to selection", "Ctrl+Click");
    {
        // In trackpad / left-camera mode a plain drag orbits, so box-select is
        // Alt+Drag; with the default bindings Left is free, so it's a plain drag.
        const bool leftIsCamera = (m_orbitButton == ImGuiMouseButton_Left ||
                                   m_panButton  == ImGuiMouseButton_Left);
        row("Box-select", leftIsCamera ? "Alt+Drag" : "Drag empty space");
    }
    row("Delete selected", lab(KeyAction::Delete).c_str());
    ImGui::SeparatorText(materializr::tr("Transform (body)"));
    // One action per line (#233): the three names in one label were wider than
    // the fixed key column and overprinted the W / E / R beside them.
    row("Move",   lab(KeyAction::GizmoTranslate).c_str());
    row("Rotate", lab(KeyAction::GizmoRotate).c_str());
    row("Scale",  lab(KeyAction::GizmoScale).c_str());
    ImGui::SeparatorText(materializr::tr("Sketch"));
    row("Start", "Pick a base plane / face");
    row("Finish / Cancel", "Enter / Esc");
    row("Dimension", "Type value + Enter");
    ImGui::SeparatorText(materializr::tr("General"));
    row("Undo / Redo", (lab(KeyAction::Undo) + " / " + lab(KeyAction::Redo)).c_str());
    }
    ImGui::End();
}

void Application::renderSketchPatternPopup() {
    if (!m_sketchPatternActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(280, 0), ImGuiCond_Appearing);
    const char* title = (m_sketchPatternKind == PatternKind::Linear)
                            ? "Sketch Linear Pattern"
                            : "Sketch Circular Pattern";
    materializr::toolDialogBegin(title, nullptr,
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    if (m_sketchPatternKind == PatternKind::Linear) {
        ImGui::TextDisabled("%s", materializr::tr("Pick one or more directions. Two or more (e.g. Right + Down) make a grid."));
    } else {
        ImGui::TextDisabled("%s", materializr::tr("Rotates copies around the (x, y) origin in sketch coords."));
    }
    ImGui::Separator();

    // The first text field takes the focus (#237): the count, not the Left/Right
    // toggles above it. With no direction picked yet there is none, so the
    // request waits for the field to appear.
    auto focusFirstField = [&]() {
        if (!m_sketchPatternFocusInput) return;
        ImGui::SetKeyboardFocusHere();
        m_sketchPatternFocusInput = false;
    };
    bool changed = false;

    const bool linear = m_sketchPatternKind == PatternKind::Linear;
    // Each direction is an independent toggle; more than one at once combines
    // into a grid (see updateSketchPattern).
    auto dirToggle = [&](const char* label, bool& on) {
        if (ImGui::Selectable(materializr::tr(label), on, 0, materializr::uiSz(60, 0))) {
            on = !on; changed = true;
        }
    };
    if (linear) {
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        dirToggle("Left", m_sketchPatternDirL); ImGui::SameLine();
        dirToggle("Right", m_sketchPatternDirR);
        dirToggle("Up", m_sketchPatternDirU); ImGui::SameLine();
        dirToggle("Down", m_sketchPatternDirD);
        ImGui::PopItemFlag();
        ImGui::Separator();
    }
    // Circular has its own Copies + Sweep block below; neither reach applies.
    const bool useH = linear && (m_sketchPatternDirL || m_sketchPatternDirR);
    const bool useV = linear && (m_sketchPatternDirU || m_sketchPatternDirD);
    const bool both = useH && useV;
    // Clamp: atoi has no overflow guard, so a pasted/typed huge integer
    // (e.g. "999999999") would ask PatternOp to build ~a billion instances
    // and hang. 1000 is far beyond any hand-built parametric pattern; a grid
    // multiplies its two counts, so each is capped lower.
    const int maxCount = both ? 30 : 1000;

    // One count + spacing block: text box + unit + slider (+ touch field).
    auto reach = [&](const char* countLabel, const char* countId, char* countBuf,
                     size_t countBufSize, int& count,
                     const char* spLabel, const char* textId, const char* sliderId,
                     const char* touchId, char* buf, size_t bufSize, float& value) {
        ImGui::Text("%s", materializr::tr(countLabel)); ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        focusFirstField();
        materializr::inputNumberText(countId, countBuf, countBufSize,
                         ImGuiInputTextFlags_CharsDecimal);
        int newCount = std::min(maxCount, std::max(2, std::atoi(countBuf)));
        if (newCount != count) { count = newCount; changed = true; }

        ImGui::Text("%s", materializr::tr(spLabel)); ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        materializr::inputNumberText(textId, buf, bufSize,
                         0 /* letters allowed: parseLength accepts a typed "2in" */);
        ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
        // Only while typing. An idle re-parse rewrote the model from the
        // buffer's rounded text and, after a unit switch, reinterpreted the old
        // unit's digits in the new one.
        if (materializr::lengthBufferIsActive(textId)) {
            float newDist = value;
            if (materializr::parseLength(buf, newDist) &&
                std::abs(newDist - value) > 1e-4f) {
                value = newDist; changed = true;
            }
        } else {
            materializr::formatLengthDigits(buf, bufSize, value);
        }
        if (materializr::lengthSlider(sliderId, &value, 0.1f, 100.0f)) {
            materializr::formatLengthDigits(buf, bufSize, value);
            changed = true;
        }
        if (imTouchLayout() &&
            materializr::amountLengthField(touchId, nullptr, &value, /*allowSign=*/false, 0.1f, 100.0f)) {
            materializr::formatLengthDigits(buf, bufSize, value);
            changed = true;
        }
    };

    if (useH)
        reach(both ? "Columns" : "Copies", "##spcount", m_sketchPatternCountBuf,
              sizeof(m_sketchPatternCountBuf), m_sketchPatternCount,
              both ? "X spacing" : "Spacing", "##spdist", "##spdistslider", "spDistAmt",
              m_sketchPatternDistanceBuf, sizeof(m_sketchPatternDistanceBuf),
              m_sketchPatternDistance);
    if (useV)
        reach(both ? "Rows" : "Copies", "##sprows", m_sketchPatternRowsBuf,
              sizeof(m_sketchPatternRowsBuf), m_sketchPatternRows,
              both ? "Y spacing" : "Spacing", "##spdisty", "##spdistyslider", "spDistYAmt",
              m_sketchPatternDistanceYBuf, sizeof(m_sketchPatternDistanceYBuf),
              m_sketchPatternDistanceY);
    if (linear && !useH && !useV)
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "%s", materializr::tr("Choose at least one direction."));
    if (!linear) {
        ImGui::Text("%s", materializr::tr("Copies")); ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        focusFirstField();
        materializr::inputNumberText("##spcount", m_sketchPatternCountBuf,
                         sizeof(m_sketchPatternCountBuf),
                         ImGuiInputTextFlags_CharsDecimal);
        int newCount = std::min(maxCount, std::max(2, std::atoi(m_sketchPatternCountBuf)));
        if (newCount != m_sketchPatternCount) { m_sketchPatternCount = newCount; changed = true; }

        ImGui::Text("%s", materializr::tr("Sweep")); ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        materializr::inputNumberText("##spangle", m_sketchPatternAngleBuf,
                         sizeof(m_sketchPatternAngleBuf),
                         ImGuiInputTextFlags_CharsDecimal);
        ImGui::SameLine(); ImGui::Text("°");
        float newAng = m_sketchPatternAngle;
        if (materializr::parseFinite(m_sketchPatternAngleBuf, newAng) &&
            std::abs(newAng - m_sketchPatternAngle) > 1e-3f) {
            m_sketchPatternAngle = newAng; changed = true;
        }
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        if (ImGui::SliderFloat("##spangslider", &m_sketchPatternAngle,
                               5.0f, 360.0f, "%.1f°")) {
            std::snprintf(m_sketchPatternAngleBuf,
                          sizeof(m_sketchPatternAngleBuf),
                          "%.1f", m_sketchPatternAngle);
            changed = true;
        }
        ImGui::PopItemFlag();
        if (imTouchLayout() &&
            touchui::amountField("spAngAmt", nullptr,
                                 &m_sketchPatternAngle, "deg", 1,
                                 /*allowSign=*/false, 5.0f, 360.0f)) {
            std::snprintf(m_sketchPatternAngleBuf,
                          sizeof(m_sketchPatternAngleBuf),
                          "%.1f", m_sketchPatternAngle);
            changed = true;
        }

        ImGui::Separator();
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Origin"));
        ImGui::Text(materializr::tr("(%.2f, %.2f) sketch coords"),
                    m_sketchPatternOriginX, m_sketchPatternOriginY);
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        if (m_sketchPatternPickingOrigin) {
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "%s", materializr::tr("Click a point in the sketch… (Esc to cancel)"));
            if (ImGui::Button(materializr::tr("Cancel picking"), ImVec2(-1, materializr::uiW(0)))) {
                m_sketchPatternPickingOrigin = false;
            }
        } else {
            if (ImGui::Button(materializr::tr("Pick origin in sketch"), ImVec2(-1, materializr::uiW(0)))) {
                m_sketchPatternPickingOrigin = true;
            }
            ImGui::TextDisabled("%s", materializr::tr("Click in the sketch - snaps to the grid."));
        }
        ImGui::PopItemFlag();
    }

    ImGui::Separator();
    ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
    bool apply  = touchui::confirmTap(ImGui::Button(materializr::tr("Apply"),  materializr::uiSz(120, 0)));
    ImGui::SameLine();
    bool cancel = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
    ImGui::PopItemFlag();
    bool esc    = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    if (changed) updateSketchPattern();
    if (apply) {
        commitSketchPattern();
    } else if (cancel || esc) {
        cancelSketchPattern();
    }
    ImGui::End();
}

void Application::renderPatternPanel() {
    if (!m_patternActive) return;

    // Same anchor-then-drag pattern as Edit Diameter - first appearance only,
    // then the user can move the popup somewhere convenient.
    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(280, 0), ImGuiCond_Appearing);
    const char* title = (m_patternKind == PatternKind::Linear)
                            ? "Linear Pattern"
                            : "Circular Pattern";
    materializr::toolDialogBegin(title, nullptr,
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    bool axisChanged = false;
    ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
    if (m_patternKind == PatternKind::Linear) {
        // ---- Direction radio buttons (X / Y / Z) ----
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Direction"));
        const char* labels[] = { "X", "Y", "Z" };
        for (int i = 0; i < 3; ++i) {
            if (i > 0) ImGui::SameLine();
            if (ImGui::RadioButton(labels[i], m_patternAxisIdx == i)) {
                m_patternAxisIdx = i;
                axisChanged = true;
            }
        }
    } else {
        // ---- Rotation axis combo: construction axes + world X/Y/Z ----
        // Mirrors the Revolve axis picker so any construction axis the user
        // made can drive the pattern (the headline of "axes feed patterns").
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Rotation axis"));
        std::vector<int> axisIds = m_document->getAllAxisIds();
        std::string current;
        const char* userLabels[3] = {"X (user)", "Y (user)", "Z (user, floor-up)"};
        if (m_patternAxisId >= 0) {
            current = m_document->getAxisName(m_patternAxisId) +
                      " (id " + std::to_string(m_patternAxisId) + ")";
        } else {
            current = userLabels[std::clamp(m_patternAxisIdx, 0, 2)];
        }
        if (ImGui::BeginCombo("##patAxisCombo", current.c_str())) {
            for (int aid : axisIds) {
                const auto* a = m_document->getAxis(aid);
                if (!a) continue;
                std::string label = a->name + "  (id " + std::to_string(aid) + ")";
                if (ImGui::Selectable(label.c_str(), m_patternAxisId == aid)) {
                    m_patternAxisId = aid;
                    axisChanged = true;
                }
            }
            if (!axisIds.empty()) ImGui::Separator();
            for (int i = 0; i < 3; ++i) {
                bool sel = (m_patternAxisId < 0 && m_patternAxisIdx == i);
                if (ImGui::Selectable(userLabels[i], sel)) {
                    m_patternAxisId = -1;
                    m_patternAxisIdx = i;
                    axisChanged = true;
                }
            }
            ImGui::EndCombo();
        }
    }
    ImGui::PopItemFlag();
    ImGui::Separator();

    // ---- Count ----
    ImGui::Text("%s", materializr::tr("Copies")); ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    if (m_patternInputFocus) {
        ImGui::SetKeyboardFocusHere();
        m_patternInputFocus = false;
    }
    bool countEnter = materializr::inputNumberText("##patcount", m_patternCountBuf,
                                       sizeof(m_patternCountBuf),
                                       ImGuiInputTextFlags_EnterReturnsTrue |
                                       ImGuiInputTextFlags_CharsDecimal);
    // Clamp - see the sketch-pattern count above (billion-instance hang guard).
    int parsedCount = std::min(1000, std::max(2, std::atoi(m_patternCountBuf)));
    bool countChanged = parsedCount != m_patternCount;
    if (countChanged) m_patternCount = parsedCount;

    // ---- Distance (linear) or Angle (radial) ----
    bool distChanged = false;
    if (m_patternKind == PatternKind::Linear) {
        ImGui::Text("%s", materializr::tr("Spacing")); ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        materializr::inputNumberText("##patdist", m_patternDistanceBuf,
                         sizeof(m_patternDistanceBuf),
                         0 /* letters allowed: parseLength accepts a typed "2in" */);
        ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
        if (materializr::lengthBufferIsActive("##patdist")) {
            float parsed = m_patternDistance;
            if (materializr::parseLength(m_patternDistanceBuf, parsed) &&
                std::abs(parsed - m_patternDistance) > 1e-4f) {
                m_patternDistance = parsed; distChanged = true;
            }
        } else {
            materializr::formatLengthDigits(m_patternDistanceBuf,
                                            sizeof(m_patternDistanceBuf), m_patternDistance);
        }
        // Slider that mirrors the text field - quick sweep without retyping.
        if (materializr::lengthSlider("##patdistslider", &m_patternDistance, 0.1f, 100.0f)) {
            materializr::formatLengthDigits(m_patternDistanceBuf, sizeof(m_patternDistanceBuf), m_patternDistance);
            distChanged = true;
        }
        if (imTouchLayout() &&
            materializr::amountLengthField("patDistAmt", nullptr, &m_patternDistance, /*allowSign=*/false, 0.1f, 100.0f)) {
            materializr::formatLengthDigits(m_patternDistanceBuf, sizeof(m_patternDistanceBuf), m_patternDistance);
            distChanged = true;
        }
    } else {
        ImGui::Text("%s", materializr::tr("Sweep")); ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        materializr::inputNumberText("##patangle", m_patternAngleBuf,
                         sizeof(m_patternAngleBuf),
                         ImGuiInputTextFlags_CharsDecimal);
        ImGui::SameLine(); ImGui::Text("°");
        float parsed = m_patternAngle;
        if (materializr::parseFinite(m_patternAngleBuf, parsed) &&
            std::abs(parsed - m_patternAngle) > 1e-3f) {
            m_patternAngle = parsed; distChanged = true;
        }
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        if (ImGui::SliderFloat("##patangleslider", &m_patternAngle, 5.0f, 360.0f, "%.1f°")) {
            std::snprintf(m_patternAngleBuf, sizeof(m_patternAngleBuf),
                          "%.1f", m_patternAngle);
            distChanged = true;
        }
        ImGui::PopItemFlag();
        if (imTouchLayout() &&
            touchui::amountField("patAngAmt", nullptr, &m_patternAngle,
                                 "deg", 1, /*allowSign=*/false, 5.0f, 360.0f)) {
            std::snprintf(m_patternAngleBuf, sizeof(m_patternAngleBuf),
                          "%.1f", m_patternAngle);
            distChanged = true;
        }

        // ---- Axis origin (radial only) ----
        ImGui::Separator();
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Axis origin"));
        if (m_patternAxisId >= 0) {
            // A construction axis defines its own origin - copies orbit its
            // centreline, so the manual origin picker doesn't apply.
            if (const auto* a = m_document->getAxis(m_patternAxisId)) {
                ImGui::Text("(%.2f, %.2f, %.2f)", a->origin.X(), materializr::userYFromWorldZ(a->origin.Z()), a->origin.Y());
            }
            ImGui::TextDisabled("%s", materializr::tr("From the selected construction axis."));
        } else {
            ImGui::Text("(%.2f, %.2f, %.2f)", m_patternOriginX, materializr::userYFromWorldZ(m_patternOriginZ), m_patternOriginY);
            ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
            if (m_patternPickingOrigin) {
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "%s", materializr::tr("Pick a point in the viewport… (Esc to cancel)"));
                if (ImGui::Button(materializr::tr("Cancel picking"), ImVec2(-1, materializr::uiW(0)))) {
                    m_patternPickingOrigin = false;
                }
            } else {
                if (ImGui::Button(materializr::tr("Pick axis origin in viewport"), ImVec2(-1, materializr::uiW(0)))) {
                    m_patternPickingOrigin = true;
                }
                ImGui::TextDisabled("%s", materializr::tr("Click a point in the viewport - snaps to the grid."));
            }
            ImGui::PopItemFlag();
        }
    }

    // ---- Apply / Cancel ---- (im-touch hosts them as corner ✓/✗ FABs)
    bool applyClicked = false, cancelClicked = false;
    if (!imTouchActionCorner()) {
        ImGui::Separator();
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        applyClicked  = touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0)));
        ImGui::SameLine();
        cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
        ImGui::PopItemFlag();
    }
    bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    if (axisChanged || countChanged || distChanged) updatePattern();
    if (countEnter || applyClicked) {
        commitPattern();
    } else if (cancelClicked || escPressed) {
        cancelPattern();
    }

    ImGui::End();
}


void Application::renderThreadPanel() {
    // Worker-thread completion: poll the future each frame; when the cut
    // lands, push the real op with the precomputed result (instant) and tear
    // the popup down. A modal keeps input blocked meanwhile so the window
    // stays responsive instead of "not responding".
    if (m_threadComputing) {
        if (m_threadFuture.wait_for(std::chrono::milliseconds(0)) ==
            std::future_status::ready) {
            // Inside the landing branch, not around the poll: the poll runs
            // every frame the cut is computing, and a document snapshot per
            // frame is the cost this whole change exists to remove.
            auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
            TopoDS_Shape result = m_threadFuture.get();
            m_threadComputing = false;
            if (!result.IsNull()) {
                if (m_shapeRenderer)
                    m_shapeRenderer->notePreMeshed(result, m_threadPreMeshDefl,
                                                   m_threadPreMeshAng);
                auto op = makeThreadOpFromState();
                op->setPrecomputedResult(result);
                if (!m_history->pushOperation(std::move(op), *m_document)) {
                    std::fprintf(stderr, "[Thread] push failed unexpectedly\n");
                    // Speed log: nothing landed. An interrupt here would wait
                    // for a landing and swallow the next real edit.
                    m_perfLog.editAbandoned();
                }
            } else {
                std::fprintf(stderr, "[Thread] failed - pitch/depth may be too "
                                     "large for the face (or > 300 turns)\n");
                // Speed log: the cut produced nothing; same as abandoning it.
                m_perfLog.editAbandoned();
            }
            m_threadActive = false;
            m_threadBodyId = -1;
            m_selection->clear();
        } else {
            ImGui::OpenPopup("Cutting thread…");
            ImVec2 center = ImGui::GetMainViewport()->GetCenter();
            ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
            if (ImGui::BeginPopupModal("Cutting thread…", nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoMove)) {
                int dots = static_cast<int>(ImGui::GetTime() * 2.0) % 4;
                ImGui::Text(materializr::tr("Cutting the helical groove%.*s"), dots, "...");
                ImGui::Spacing();
                drawIndeterminateBar();
                ImGui::Spacing();
                // Standard sweeps in ~200ms; the maker profiles cut per-turn,
                // so a long thread is a genuinely heavy op - set expectations.
                if (m_threadProfile != 0)
                    ImGui::TextDisabled("%s", materializr::tr("Shaped profiles cut per-turn - a long thread can take up to a minute."));
                else
                    ImGui::TextDisabled("%s", materializr::tr("A few seconds for typical threads."));
                ImGui::Spacing();
                // Escape hatch: signal the worker (it aborts between turns
                // and mid-boolean via user-break), abandon the future, and
                // return to the parameter popup so the values can be tweaked
                // and re-applied.
                if (ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0)) ||
                    ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                    if (m_threadApplyCancel) m_threadApplyCancel->store(true);
                    m_threadZombies.push_back(std::move(m_threadFuture));
                    m_threadComputing = false;
                    // Speed log: the user cancelled the confirmed cut.
                    m_perfLog.editAbandoned();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            return; // suppress the parameter popup while computing
        }
    }

    // Async thread RE-CUT (reflow / cascade): the worker saturates the cores
    // and the app reads as "not responding" anyway - draw the same blocking
    // modal honestly instead of a toast, with the same escape hatch.
    if (!m_threadRecuts.empty()) {
        ImGui::OpenPopup("Re-cutting thread…");
        ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing,
                                ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal("Re-cutting thread…", nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoMove)) {
            int dots = static_cast<int>(ImGui::GetTime() * 2.0) % 4;
            ImGui::Text(materializr::tr("Re-cutting the thread on the changed body%.*s"),
                        dots, "...");
            ImGui::Spacing();
            drawIndeterminateBar();
            ImGui::Spacing();
            ImGui::TextDisabled("%s", materializr::tr("Sharp profiles can take a while on long threads."));
            ImGui::Spacing();
            if (ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0)) ||
                ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                cancelThreadRecuts();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        return; // suppress the parameter popup while re-cutting
    }
    if (!m_threadActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(280, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Thread", nullptr,
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    ImGui::TextColored(materializr::accentText(), materializr::tr("%s thread"),
                       m_threadIsHole ? "Internal" : "External");
    ImGui::TextUnformatted(materializr::trFormat("Diameter %s, length %s", materializr::fmtLength(m_threadRadius * 2.0), materializr::fmtLength(m_threadLength)).c_str());
    ImGui::Separator();

    if (imTouchLayout()) {
        // im-touch: number-pad amount fields (native keyboard froze iOS).
        if (materializr::amountLengthField("thrPitchAmt", materializr::tr("Pitch"), &m_threadPitch, /*allowSign=*/false, 0.1f, 50.0f))
            materializr::formatLengthDigits(m_threadPitchBuf, sizeof(m_threadPitchBuf), m_threadPitch);
    } else {
    ImGui::Text("%s", materializr::tr("Pitch")); ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    if (materializr::inputNumberText("##thrPitch", m_threadPitchBuf, sizeof(m_threadPitchBuf),
                         0 /* letters allowed: parseLength accepts a typed "2in" */)) {
        float v = 0.0f; // parseFinite: inf would pass the >= 0.1 guard
        if (materializr::parseLength(m_threadPitchBuf, v) && v >= 0.1f)
            m_threadPitch = v;
    }
    ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
    }

    if (imTouchLayout()) {
        if (materializr::amountLengthField("thrDepthAmt", materializr::tr("Depth"), &m_threadDepth, /*allowSign=*/false, 0.05f, 50.0f))
            materializr::formatLengthDigits(m_threadDepthBuf, sizeof(m_threadDepthBuf), m_threadDepth);
    } else {
    ImGui::Text("%s", materializr::tr("Depth")); ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    if (materializr::inputNumberText("##thrDepth", m_threadDepthBuf, sizeof(m_threadDepthBuf),
                         0 /* letters allowed: parseLength accepts a typed "2in" */)) {
        float v = 0.0f;
        if (materializr::parseLength(m_threadDepthBuf, v) && v >= 0.05f)
            m_threadDepth = v;
    }
    ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
    }
    // Depth beyond ~0.65·pitch merges grooves into floating helical fins;
    // beyond ~45% of the radius it eats the core. Multi-start Rounded cuts
    // with the semicircular rope tool whose radius IS the depth, capped at
    // 0.45·pitch so a land survives between the interleaved grooves - the
    // panel must advertise the depth the engine will actually cut, not one
    // it silently truncates. Clamp + say so.
    {
        const bool ropeCap = m_threadStarts > 1 &&
                             m_threadProfile == 4;   // Rounded (combo index)
        float maxDepth = static_cast<float>(std::min(
            (ropeCap ? 0.45 : 0.65) * m_threadPitch, 0.45 * m_threadRadius));
        if (m_threadDepth > maxDepth) {
            m_threadDepth = maxDepth;
            materializr::formatLengthDigits(m_threadDepthBuf, sizeof(m_threadDepthBuf), m_threadDepth);
        }
        ImGui::TextDisabled(ropeCap
            ? "Depth caps at 0.45 \xC3\x97 pitch (multi-start rounded)."
            : "Depth caps at 0.65 \xC3\x97 pitch.");
    }

    // Cross-section profile. Standard is the fast shipped V-thread; the others
    // are the maker/printing set - clean, but a boolean cut per turn, so a long
    // thread is slow (the progress bar on Apply shows it working).
    {
        const char* kProfiles[] = {materializr::tr("Standard (V)"), materializr::tr("Trapezoidal (ACME)"),
                                   materializr::tr("Square"), materializr::tr("Buttress"),
                                   materializr::tr("Rounded (print)")};
        ImGui::SetNextItemWidth(uiSz(180, 0).x);
        ImGui::Combo(materializr::tr("Profile"), &m_threadProfile, kProfiles,
                     IM_ARRAYSIZE(kProfiles));
        if (m_threadProfile != 0) {
            ImGui::Text("%s", materializr::tr("Fit clearance")); ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            materializr::lengthField("##thrClr", &m_threadClearance);
            if (m_threadClearance < 0.0f) m_threadClearance = 0.0f;
            ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
            ImGui::SetItemTooltip("%s", materializr::tr("Radial gap so a PRINTED thread fits its mate (0.2\xE2\x80\x93""0.4mm typical). 0 = exact."));
        }
        // Groove width: normally a fixed fraction of the pitch, so a coarse
        // pitch always means a wide groove. Setting it explicitly decouples
        // the two - a narrow groove on a long lead (a wire seat, a grip
        // spiral, a cable channel). Only the straight-flanked profiles size
        // their groove this way; Standard and Rounded are swept forms.
        if (ThreadOp::profileTakesGrooveWidth(
                static_cast<ThreadProfile>(m_threadProfile))) {
            ImGui::Text("%s", materializr::tr("Groove width")); ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            materializr::lengthField("##thrGWidth", &m_threadGrooveWidth);
            if (m_threadGrooveWidth < 0.0f) m_threadGrooveWidth = 0.0f;
            ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
            ImGui::SetItemTooltip("%s", materializr::tr("Width of the cut at the surface. 0 = automatic (a set fraction of the pitch, which is how threads are normally proportioned)."));
            const float autoW = static_cast<float>(
                ThreadOp::profileOpenFraction(
                    static_cast<ThreadProfile>(m_threadProfile))) *
                std::max(0.1f, m_threadPitch);
            if (m_threadGrooveWidth <= 0.0f)
                ImGui::TextDisabled("%s", materializr::trFormat("automatic: %s at this pitch", materializr::fmtLength(autoW)).c_str());
            else if (m_threadGrooveWidth > 0.9f * m_threadPitch)
                ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.3f, 1.0f), "%s", materializr::trFormat("Capped at %s - a crest must survive between turns.", materializr::fmtLength(0.9f * m_threadPitch)).c_str());
        }
    }

    ImGui::Checkbox(materializr::tr("Right-handed"), &m_threadRightHanded);

    // Multi-start: N interleaved helixes; crest spacing stays = pitch, each
    // helix advances N x pitch per turn (a quarter-turn bottle cap = 3-4
    // starts with a coarse pitch). Stepped field, not a slider (Steve);
    // im-touch gets bare +/- buttons - a text field would summon the mobile
    // keyboard for a single-digit value.
    ImGui::Text("%s", materializr::tr("Starts")); ImGui::SameLine();
    if (imTouchLayout()) {
        if (ImGui::Button("-##thrStartsDn") && m_threadStarts > 1)
            --m_threadStarts;
        ImGui::SameLine(); ImGui::Text("%d", m_threadStarts); ImGui::SameLine();
        if (ImGui::Button("+##thrStartsUp") && m_threadStarts < 6)
            ++m_threadStarts;
    } else {
        ImGui::SetNextItemWidth(uiSz(120, 0).x);
        if (materializr::inputNumberInt("##thrStarts", &m_threadStarts, 1, 1))
            m_threadStarts = std::min(6, std::max(1, m_threadStarts));
        if (m_threadStarts > 1)
            ImGui::SetItemTooltip(materializr::tr("Multi-start thread: %d interleaved helixes. One full seat = 1/%d turn."),
                                  m_threadStarts, m_threadStarts);
    }
    if (m_threadStarts > 1) {
        ImGui::TextDisabled("%s", materializr::trFormat("lead %s/turn", materializr::fmtLength(m_threadStarts *
                            std::max(0.1f, m_threadPitch))).c_str());
        // The single-start sweep shortcuts don't apply to interleaved
        // helixes - every multi-start thread is a boolean cut.
        if (m_threadProfile == 0 || m_threadProfile == 4)
            ImGui::TextDisabled("%s", materializr::tr("Multi-start cuts per-groove - slower than a single start."));
    }

    // "Turns" a user perceives = revolutions of one helix (length/lead);
    // crest count (length/pitch) is what sets the boolean cost, so the
    // guards key on it. The engine refuses >300 crests outright, and the
    // per-turn fallback (which a multi-start cut lands on whenever the
    // compound tool demotes) tops out at 120 zones - warn before Apply
    // instead of failing after a minute of cutting.
    double crests = m_threadLength / std::max(0.1f, m_threadPitch);
    if (m_threadStarts > 1)
        ImGui::TextDisabled(materializr::tr("%.0f crests over the face; each start winds %.1f turns"), crests, crests / m_threadStarts);
    else
        ImGui::TextDisabled(materializr::tr("%.0f turns over the face"), crests);
    if (crests > 300.0) {
        ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.3f, 1.0f), "%s", materializr::tr("Too many turns (max 300) - raise the pitch."));
    } else if (m_threadStarts > 1 && crests > 120.0) {
        ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.3f, 1.0f), "%s", materializr::tr("Multi-start beyond 120 crests can fail the cut - raise the pitch."));
    }
    ImGui::TextDisabled("%s", materializr::tr("Computed on Apply - may take a few seconds."));
    ImGui::TextWrapped("%s", materializr::tr("Later cuts (holes, slots, chamfers) reorder beneath the thread automatically; the thread then re-cuts in the background. Sharp profiles on long threads can take a while each re-cut, so threading last is still fastest."));

    // Apply / Cancel - im-touch hosts them as corner ✓/✗ FABs instead.
    bool applyClicked = false, cancelClicked = false;
    if (!imTouchActionCorner()) {
        ImGui::Separator();
        applyClicked  = touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0)));
        ImGui::SameLine();
        cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
    }
    bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    // >300 crests is the engine's hard refusal; the multi-start >120 case is
    // only a warning (the compound path can still land it - per-turn is the
    // fallback ceiling, not the front door).
    if (applyClicked && crests <= 300.0) {
        commitThread();
    } else if (cancelClicked || escPressed) {
        cancelThread();
    }

    ImGui::End();
}

void Application::renderSweepPanel() {
    if (!m_sweepActive) return;
    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(300, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Sweep", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    auto sketchLabel = [&](int id) {
        std::string label = "Sketch " + std::to_string(id);
        if (m_document)
            if (auto sk = m_document->getSketch(id)) {
                label = sk->getName();
                if (label == "Sketch") label += " " + std::to_string(id);
            }
        return label;
    };
    bool changed = false;
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Sweep"));
    ImGui::TextWrapped(materializr::tr("Profile: %s"), sketchLabel(m_sweepProfileSketch).c_str());
    ImGui::TextWrapped(materializr::tr("Path: %s"), sketchLabel(m_sweepPathSketch).c_str());
    if (ImGui::Button(materializr::tr("Swap profile and path"))) {
        std::swap(m_sweepProfileSketch, m_sweepPathSketch);
        changed = true;
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Use the other sketch as the profile."));
    ImGui::Separator();
    if (ImGui::Checkbox(materializr::tr("Keep the profile square to the path"), &m_sweepPerpendicular))
        changed = true;
    ImGui::SetItemTooltip("%s", materializr::tr("On: the profile is turned square to the path so the tube keeps the size you drew. Off: it is swept at whatever angle it was drawn."));
    ImGui::TextDisabled("%s", materializr::tr("The profile is carried to the nearest end of the path."));
    if (!m_sweepFailure.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f), "%s", materializr::tr(m_sweepFailure.c_str()));
    }
    ImGui::Separator();
    const bool canApply = m_sweepPreview.applied();
    ImGui::BeginDisabled(!canApply);
    bool applyClicked = ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0));
    ImGui::EndDisabled();
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
    const bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (changed) updateSweep();
    if (applyClicked && canApply) commitSweep();
    else if (cancelClicked || escPressed) cancelSweep();
    ImGui::End();
}

void Application::renderLoftPanel() {
    if (!m_loftActive) return;

    // Anchor near the top-right on first open; subsequent frames let the user
    // drag the popup somewhere convenient (same pattern as Pattern panel).
    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(280, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Loft", nullptr,
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    bool changed = false;

    auto sketchLabel = [&](int id) {
        std::string label = "Sketch " + std::to_string(id);
        if (m_document) {
            if (auto sk = m_document->getSketch(id)) {
                label = sk->getName();
                if (label == "Sketch") label += " " + std::to_string(id);
            }
        }
        return label;
    };

    // ── Guided ("rails") mode: one closed base + open side-silhouette
    //    curves. A different machine entirely (GuidedLoftOp), so the panel
    //    swaps to a read-only summary + the Solid toggle.
    if (m_loftRailsMode) {
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Guided loft"));
        ImGui::TextWrapped(materializr::tr("Base: %s"),
                           m_loftSections.empty() ? "?"
                               : sketchLabel(m_loftSections[0].sketchId).c_str());
        for (size_t i = 0; i < m_loftRails.size(); ++i)
            ImGui::TextWrapped(materializr::tr("Rail %zu: %s"), i + 1,
                               sketchLabel(m_loftRails[i].sketchId).c_str());
        ImGui::TextDisabled("%s", materializr::tr("The base profile shrinks/grows to follow the\nrails as it rises; rails meeting a single point\nclose to an apex."));
        ImGui::TextDisabled("%s", materializr::tr("It stays centred over its base. To make a shape\nfollow a path, use Sweep."));
        ImGui::Separator();
        if (ImGui::Checkbox(materializr::tr("Solid (off = surface shell)"), &m_loftSolid))
            changed = true;

        ImGui::Separator();
        bool applyClicked  = ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0));
        ImGui::SameLine();
        bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
        bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (changed) updateLoft();
        if (applyClicked) commitLoft();
        else if (cancelClicked || escPressed) cancelLoft();
        ImGui::End();
        return;
    }

    // ── Section list: the loft skins these top-to-bottom. ↑/↓ reorder;
    //    Flip reverses a section's vertex order (fixes pinch/twist against
    //    its neighbours).
    ImGui::TextColored(materializr::accentText(), materializr::tr("Sections (%d)"),
                       static_cast<int>(m_loftSections.size()));
    ImGui::SetItemTooltip("%s", materializr::tr("Profiles are skinned in this order - top of the list is one end of the loft. Reorder with the arrows if the surface jumps back and forth. Flip a section if the loft pinches or twists there."));
    for (int i = 0; i < static_cast<int>(m_loftSections.size()); ++i) {
        LoftSection& sec = m_loftSections[i];
        ImGui::PushID(i);
        // ↑ / ↓ reorder (disabled at the ends).
        ImGui::BeginDisabled(i == 0);
        if (ImGui::ArrowButton("up", ImGuiDir_Up)) {
            std::swap(m_loftSections[i], m_loftSections[i - 1]);
            changed = true;
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, 2.0f);
        ImGui::BeginDisabled(i + 1 == static_cast<int>(m_loftSections.size()));
        if (ImGui::ArrowButton("down", ImGuiDir_Down)) {
            std::swap(m_loftSections[i], m_loftSections[i + 1]);
            changed = true;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        // sketchId < 0 marks a section taken from a picked FACE, which has no
        // sketch to name it after.
        ImGui::TextUnformatted(sec.sketchId >= 0
                                   ? sketchLabel(sec.sketchId).c_str()
                                   : "Face");
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - uiSz(50, 0).x);
        if (ImGui::Checkbox(materializr::tr("Flip"), &sec.reverse)) changed = true;
        ImGui::SetItemTooltip("%s", materializr::tr("Reverse this profile's vertex order. Use it if the loft pinches to an apex or twists at this section - usually means its start vertex isn't lined up with the neighbouring profiles'."));
        ImGui::PopID();
    }

    // ── Optional guide curves (2-section loft) ──
    if (m_loftSections.size() == 2) {
        ImGui::Separator();
        ImGui::TextColored(materializr::accentText(), materializr::tr("Guide curves (%d/2)"),
                           static_cast<int>(m_loftRails.size()));
        if (m_loftRails.empty() && !m_loftPickGuide) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + uiSz(260, 0).x);
            ImGui::TextDisabled("%s", materializr::tr("Optional: pick 1-2 curved sketch edges for the loft to follow."));
            ImGui::PopTextWrapPos();
        }
        int removeGuideIdx = -1;
        for (int i = 0; i < static_cast<int>(m_loftRails.size()); ++i) {
            const LoftRail& r = m_loftRails[i];
            ImGui::PushID(1000 + i);
            std::string gLabel = sketchLabel(r.sketchId);
            if (r.curveId >= 0) gLabel += " (edge)";
            ImGui::TextUnformatted(gLabel.c_str());
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - uiSz(28, 0).x);
            if (ImGui::SmallButton("X")) removeGuideIdx = i;
            ImGui::PopID();
        }
        if (removeGuideIdx >= 0) {
            m_loftRails.erase(m_loftRails.begin() + removeGuideIdx);
            changed = true;
        }
        if (m_loftRails.size() < 2) {
            if (m_loftPickGuide) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.55f, 0.55f, 1.0f));
                if (ImGui::Button(materializr::tr("Click a sketch edge... (Done)"), ImVec2(-1, 0))) {
                    m_loftPickGuide = false;
                }
                ImGui::PopStyleColor();
            } else {
                if (ImGui::Button(materializr::tr("+ Pick guide edge"), ImVec2(-1, 0))) {
                    m_loftPickGuide = true;
                }
            }
        } else {
            m_loftPickGuide = false;
        }
    }

    // Warn when the sections don't sit on (roughly) parallel planes and no
    // guide curves are driving the path between them.
    if (m_document && m_loftSections.size() >= 2 && m_loftRails.empty()) {
        gp_Dir n0;
        bool have0 = false, skewed = false;
        for (const LoftSection& sec : m_loftSections) {
            auto sk = m_document->getSketch(sec.sketchId);
            if (!sk) continue;
            gp_Dir n = sk->getPlane().Axis().Direction();
            if (!have0) { n0 = n; have0 = true; continue; }
            if (std::abs(n.Dot(n0)) < 0.85) { skewed = true; break; }  // >~32 deg
        }
        if (skewed) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + uiSz(260, 0).x);
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.3f, 1.0f), "%s", materializr::tr("Sections sit on very different planes. Plain Loft skins straight between them and may fold - try adding 1-2 guide edges above so the loft follows the curve between them."));
            ImGui::PopTextWrapPos();
        }
    }

    if (!m_loftFailure.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + uiSz(260, 0).x);
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "%s", m_loftFailure.c_str());
        ImGui::PopTextWrapPos();
    }

    ImGui::Separator();
    if (ImGui::Checkbox(materializr::tr("Solid (off = surface shell)"), &m_loftSolid)) changed = true;
    ImGui::SetItemTooltip("%s", materializr::tr("On: ThruSections caps the ends and produces a solid body. Off: open shell - useful when one profile is open or you want a swept surface."));
    if (ImGui::Checkbox(materializr::tr("Ruled surface (off = smooth)"), &m_loftRuled)) changed = true;
    ImGui::SetItemTooltip("%s", materializr::tr("Ruled draws straight-line ribs between matching vertices on adjacent profiles. Smooth interpolates a curved surface - usually nicer between similar profiles, less predictable between dissimilar ones."));

    ImGui::Separator();
    bool applyClicked  = ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0));
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
    bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    if (changed) updateLoft();
    if (applyClicked) {
        commitLoft();
    } else if (escPressed && m_loftPickGuide) {
        m_loftPickGuide = false;
    } else if (cancelClicked || escPressed) {
        cancelLoft();
    }

    ImGui::End();
}

// ─── Reference image (photo underlay on a construction plane) ───────────────

// Read an image file into a RefImageEntry. Shared by the "import a reference
// image" flow (which makes a plane for it) and by attaching one to a plane the
// user already has, so both report the same refusals for the same files.
bool Application::loadRefImageFile(const std::string& path, RefImageEntry& out,
                                   std::string& baseName) {
    if (path.empty()) return false;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        showToast(materializr::tr("Could not open the image file."));
        return false;
    }
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)),
                                     std::istreambuf_iterator<char>());
    int w = 0, h = 0;
    if (!materializr::probeImageSize(bytes.data(), bytes.size(), w, h)) {
        // probeImageSize also refuses images that are readable but too large to
        // decode safely, so the message has to cover both - "not readable" alone
        // is simply untrue for a valid 30000x30000 photo.
        showToast(materializr::tr("Could not use this image - it must be a PNG / JPEG / BMP "
                  "no larger than 16384 x 16384."));
        return false;
    }
    baseName = std::filesystem::path(path).stem().string();
    if (baseName.empty()) baseName = "Reference";
    out.fileBytes = std::move(bytes);
    out.pixW = w;
    out.pixH = h;
    out.widthMM = 100.0;   // sane default; calibration refines it
    out.opacity = 0.6f;
    return true;
}

// Attach (or replace) a reference image on a plane the user already built --
// so a photo can sit on an offset plane, a face-derived plane or a midplane,
// not only on the ground plane the import flow creates.
void Application::attachRefImageToPlane(int planeId) {
    if (planeId < 0 || !m_document) return;
    materializr::FileDialogs::openFile(
        "Attach Reference Image",
        {{"Images", "*.png *.jpg *.jpeg *.bmp *.PNG *.JPG *.JPEG *.BMP"}},
        [this, planeId](const std::string& path) {
            if (!m_document || m_document->getPlane(planeId) == nullptr) return;
            RefImageEntry e;
            std::string base;
            if (!loadRefImageFile(path, e, base)) return;
            const bool replacing = m_document->getRefImage(planeId) != nullptr;
            m_document->setRefImage(planeId, std::move(e));
            showToast(replacing
                          ? materializr::tr("Reference image replaced.")
                          : materializr::tr("Reference image attached - set its real size with "
                                            "Calibrate, then sketch over it."),
                      6.0);
            m_meshesDirty = true;
            markDirty();   // not a history op; see beginRefImageImport
        });
}

void Application::beginRefImageImport() {
    materializr::FileDialogs::openFile(
        "Import Reference Image",
        {{"Images", "*.png *.jpg *.jpeg *.bmp *.PNG *.JPG *.JPEG *.BMP"}},
        [this](const std::string& path) { importRefImageAt(path); });
}

void Application::importRefImageAt(const std::string& path) {
    if (!m_document) return;
    RefImageEntry e;
    std::string base;
    if (!loadRefImageFile(path, e, base)) return;
    // Host plane: the GROUND plane at the origin - where a top-down
    // "photo with a ruler" naturally lives; move/rotate it with the
    // gizmo like any construction plane afterwards. The world is Y-up
    // internally (the user-facing "XY" sketch plane is normal +Y -
    // same pose as Sketch on XY), so normal (0,0,1) would be a wall.
    // For any OTHER pose, build the plane first and attach the image
    // to it from the plane's properties.
    int planeId = m_document->addPlane(
        gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0),
                      gp_Dir(1, 0, 0))),
        "Image: " + base);
    m_document->setRefImage(planeId, std::move(e));
    if (m_selection) {
        SelectionEntry se;
        se.type = SelectionType::Plane;
        se.planeId = planeId;
        m_selection->select(se);
    }
    showToast(materializr::tr("Reference image imported - set its real size with "
                              "Calibrate, then sketch over it."), 6.0);
    m_meshesDirty = true;
    // Reference images aren't a history op, so they don't move the
    // history step - mark the non-history dirty flag so crash-recovery
    // re-snapshots (else a recovered project loses the image; the
    // blob lives in the doc, but the sidecar was never rewritten).
    markDirty();
}

// ─── Mesh trace (sketch on 3 planes through an imported STL) ────────────────

// Sets up tracing planes through a mesh body: three orthogonal construction
// planes (Top/Front/Right, matching the StartSketchXY/XZ/YZ toolbar
// conventions) through the body's bounding-box center, each hosting a live
// cross-section of the mesh (MeshTraceEntry - see Document.h and
// MeshTracePlugin.cpp) and an empty paired sketch. Nothing is baked into a
// sketch yet - the overlay is a live PREVIEW while renderMeshTraceSetupDialog
// is open; the user positions each plane (or switches it to Shadow mode)
// and explicitly clicks "Place Sketch" per plane before anything becomes
// real geometry. The source mesh is hidden immediately so it doesn't occlude
// the planes; nothing here is destructive, the mesh body itself is untouched
// and can be re-shown from the Items panel regardless of how the session
// ends.
void Application::beginMeshTraceSetup(int bodyId) {
    if (!m_document || !m_history) return;
    if (m_meshTraceSetupActive) {
        showToast(materializr::tr("Finish the current tracing-plane setup first."));
        return;
    }
    if (!m_document->isBodyMesh(bodyId)) {
        showToast(materializr::tr("Set Up Tracing Planes only works on an imported mesh body."));
        return;
    }

    // A real history step (MeshTraceSetupOp) - shows up in the History
    // panel and is Ctrl+Z-undoable like any other op. "Place Sketch"/mode-
    // toggle/offset-slider edits that happen WHILE the dialog is open stay
    // direct document edits (not their own steps), same as reference-image
    // import - only the create-3-planes action itself is tracked.
    auto op = std::make_unique<MeshTraceSetupOp>();
    op->setBodyId(bodyId);
    MeshTraceSetupOp* opPtr = op.get();
    if (!m_history->pushOperation(std::move(op), *m_document)) {
        showToast(materializr::tr("Couldn't set up tracing planes for that mesh."));
        return;
    }

    for (int i = 0; i < 3; ++i) {
        m_meshTraceSetupPlaneIds[i] = opPtr->planeId(i);
        m_meshTraceSetupPlaced[i] = false;
    }
    m_meshTraceSetupActive = true;
    m_meshTraceSetupBodyId = bodyId;
    m_meshTraceSetupCurrent = 0;
    if (m_selection) {
        SelectionEntry se;
        se.type = SelectionType::Plane;
        se.planeId = m_meshTraceSetupPlaneIds[0];
        m_selection->select(se);
    }
    m_meshesDirty = true;
    markDirty();
}

// The rendered overlay (MeshTraceRenderer) is only ever a picture to look
// at - it is recomputed every frame (for Shadow, via the cheap
// computeMeshShadow: every triangle flattened, no loop-chaining at all) and
// never touches Document geometry. This is the other half: turn the
// CURRENT capture into real, editable sketch geometry. Cross-section's loop
// IS the mesh (sliceSection's crossing points are exact plane/triangle-edge
// intersections), so straight lines per loop edge are exact, not an
// approximation - no curve-fitting has anything to gain there. Shadow's
// loop is a raster trace (computeMeshShadowOutline: the flattened triangles
// rasterized onto a grid, with the occupancy boundary traced into loops),
// so on its own it comes out as an axis-aligned staircase at grid
// resolution even where the real part is straight-edged or smoothly
// curved; recoverSketchLoop (shared with SvgImport, see Sketch.h) turns
// that staircase back into straight runs and Douglas-Peucker-simplified
// splines the same way it recovers curves from a densely-sampled SVG path.
bool Application::insertMeshTraceIntoSketch(int planeId) {
    if (!m_document) return false;
    const MeshTraceEntry* trace = m_document->getMeshTrace(planeId);
    if (!trace) return false;
    if (trace->sketchId < 0 || !m_document->getSketch(trace->sketchId)) {
        showToast(materializr::tr("This plane has no paired sketch to insert into."));
        return false;
    }
    const PlaneEntry* plane = m_document->getPlane(planeId);
    TopoDS_Shape shape;
    try { shape = m_document->getBody(trace->bodyId); } catch (...) {}
    if (!plane || shape.IsNull()) return false;

    materializr::SectionSlice slice;
    if (trace->mode == MeshTraceMode::Shadow)
        materializr::computeMeshShadowOutline(shape, plane->plane, slice);
    else
        materializr::sliceSection(materializr::faceMeshes(shape), plane->plane, slice);
    if (slice.loops.empty()) {
        showToast(trace->mode == MeshTraceMode::Shadow
            ? materializr::tr("No closed silhouette here - the mesh may be open/non-manifold "
                              "from this direction.")
            : materializr::tr("No closed cross-section here - move the plane through the "
                              "mesh first."));
        return false;
    }

    auto sk = std::make_shared<materializr::Sketch>(*m_document->getSketch(trace->sketchId));
    for (const auto& loop : slice.loops) {
        if (loop.size() < 2) continue;
        if (trace->mode == MeshTraceMode::Shadow) {
            materializr::recoverSketchLoop(sk.get(), loop, /*closed=*/true);
            continue;
        }
        std::vector<int> ptIds;
        ptIds.reserve(loop.size());
        for (const auto& p : loop) ptIds.push_back(sk->addPoint(p));
        for (size_t i = 0; i < ptIds.size(); ++i)
            sk->addLine(ptIds[i], ptIds[(i + 1) % ptIds.size()]);
    }
    m_document->putSketch(trace->sketchId, sk, m_document->getSketchName(trace->sketchId));
    m_meshesDirty = true;
    markDirty();
    return true;
}

// Offset slider / opacity / Cross-section-vs-Shadow / Insert Outline /
// Remove Trace for ONE plane's mesh trace. Shared body: draws into whatever
// window the caller already opened (renderMeshTracePanel's floating panel,
// or renderMeshTraceSetupDialog's session dialog), same split as
// renderRefImageControls from renderRefImagePanel.
void Application::renderMeshTraceControls(int planeId) {
    const MeshTraceEntry* trace =
        planeId >= 0 && m_document ? m_document->getMeshTrace(planeId) : nullptr;
    if (!trace) return;
    const PlaneEntry* plane = m_document->getPlane(planeId);
    if (!plane) return;

    // Offset: slide the plane along its OWN normal only, bounded to the
    // source body's extent on that axis so the slider always lands
    // somewhere the mesh actually is. Bound is the projection of all 8 bbox
    // corners onto the normal (not just the two "aligned" ones) so this
    // stays correct even if the plane was later rotated off-axis by the
    // generic gizmo.
    TopoDS_Shape bodyShape;
    bool haveBody = false;
    try { bodyShape = m_document->getBody(trace->bodyId); haveBody = !bodyShape.IsNull(); }
    catch (...) {}
    if (haveBody) {
        Bnd_Box box;
        BRepBndLib::Add(bodyShape, box);
        if (!box.IsVoid()) {
            double x0, y0, z0, x1, y1, z1;
            box.Get(x0, y0, z0, x1, y1, z1);
            const gp_Ax3& ax = plane->plane.Position();
            const gp_Dir& n = ax.Direction();
            const gp_Pnt corners[8] = {
                {x0, y0, z0}, {x1, y0, z0}, {x0, y1, z0}, {x0, y0, z1},
                {x1, y1, z0}, {x1, y0, z1}, {x0, y1, z1}, {x1, y1, z1},
            };
            double tMin = 1e30, tMax = -1e30;
            for (const auto& c : corners) {
                const double t = gp_Vec(n.X(), n.Y(), n.Z()).Dot(gp_Vec(c.X(), c.Y(), c.Z()));
                tMin = std::min(tMin, t);
                tMax = std::max(tMax, t);
            }
            const gp_Pnt& o = ax.Location();
            const double tCur = gp_Vec(n.X(), n.Y(), n.Z()).Dot(gp_Vec(o.X(), o.Y(), o.Z()));
            float t = static_cast<float>(tCur);
            if (tMax > tMin &&
                ImGui::SliderFloat(materializr::tr("Slice position"), &t,
                                   static_cast<float>(tMin), static_cast<float>(tMax), "%.1f mm")) {
                const double dt = static_cast<double>(t) - tCur;
                gp_Pnt newO(o.X() + n.X() * dt, o.Y() + n.Y() * dt, o.Z() + n.Z() * dt);
                gp_Ax3 newAx = ax;
                newAx.SetLocation(newO);
                m_document->setPlane(planeId, gp_Pln(newAx));
                markDirty();
            }
            ImGui::SetItemTooltip("%s", materializr::tr("Slides the plane along its own normal through the mesh - same as dragging its move gizmo, just bounded to where the mesh actually is."));
        }
    } else {
        ImGui::TextDisabled("%s", materializr::tr("Source mesh not found."));
    }

    float opacity = trace->opacity;
    if (ImGui::SliderFloat(materializr::tr("Opacity"), &opacity, 0.05f, 1.0f, "%.2f")) {
        m_document->setMeshTraceOpacity(planeId, opacity);
        markDirty();
    }

    int mode = static_cast<int>(trace->mode);
    ImGui::TextUnformatted(materializr::tr("Capture"));
    ImGui::SameLine();
    if (ImGui::RadioButton(materializr::tr("Cross-section"), mode == static_cast<int>(MeshTraceMode::CrossSection))) {
        MeshTraceEntry e = *trace;
        e.mode = MeshTraceMode::CrossSection;
        m_document->setMeshTrace(planeId, e);
        markDirty();
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Exactly what the plane cuts through right now - precise, but only the one slice."));
    ImGui::SameLine();
    if (ImGui::RadioButton(materializr::tr("Shadow"), mode == static_cast<int>(MeshTraceMode::Shadow))) {
        MeshTraceEntry e = *trace;
        e.mode = MeshTraceMode::Shadow;
        m_document->setMeshTrace(planeId, e);
        markDirty();
    }
    ImGui::SetItemTooltip("%s", materializr::tr("The whole mesh's silhouette flattened onto the plane, like a shadow - use it to trace an outline whose depth varies, instead of hunting for the one slice that catches it."));

    // The overlay above is only ever a picture - THIS is what turns it into
    // real, editable sketch geometry. Works in EITHER mode: Shadow's
    // silhouette is real closed loops too (computeMeshShadowOutline, a
    // separate one-shot rasterize-and-trace pass - not the fast per-frame
    // overlay), not the raw overlapping-triangle blob an earlier version of
    // this used.
    if (ImGui::Button(materializr::tr("Insert Outline into Sketch"), ImVec2(uiSz(220, 0).x, 0))) {
        insertMeshTraceIntoSketch(planeId);
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Appends the CURRENT capture's closed loops as real lines into this plane's sketch. Additive - move the plane (or reposition/re-orient) and click again to capture another slice into the same sketch."));

    if (ImGui::Button(materializr::tr("Remove Trace"), ImVec2(uiSz(120, 0).x, 0))) {
        // Detaches the underlay only - the plane (and any sketch already
        // started on it) stays. Unlike RefImage's Remove, the plane here
        // isn't scaffolding that only existed for this: it's one of a
        // coordinated set of 3, may already carry the user's sketch work.
        m_document->removeMeshTrace(planeId);
        markDirty();
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Removes the tracing underlay. The plane and its sketch are kept - delete those separately if you don't want them either."));
}

// Floating panel while a trace-hosting plane is selected AND no guided setup
// session is active (the session has its own dialog - renderMeshTraceSetupDialog -
// which does NOT depend on selection, so it can't be dismissed by a
// misclick; this one is for touching up a plane after the fact, e.g. weeks
// later, where selection-driven is the natural way to reach it).
void Application::renderMeshTracePanel() {
    if (!m_selection || !m_document || m_inSketchMode || m_meshTraceSetupActive) return;
    int planeId = -1;
    for (const auto& e : m_selection->getSelection()) {
        if (e.type == SelectionType::Plane && e.planeId >= 0) {
            planeId = e.planeId;
            break;
        }
    }
    if (planeId < 0 || !m_document->getMeshTrace(planeId)) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(300, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Mesh Trace", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());
    ImGui::TextColored(materializr::accentText(), "%s",
                       m_document->getPlaneName(planeId).c_str());
    renderMeshTraceControls(planeId);
    ImGui::Separator();
    ImGui::TextWrapped("%s", materializr::tr("Move with the gizmo like a construction plane, or use the slider above. Sketch on it to trace."));
    ImGui::End();
}

// The guided setup session (see beginMeshTraceSetup): Top/Front/Right
// selector buttons pick which of the 3 planes renderMeshTraceControls below
// targets, so a viewport misclick (which only changes SELECTION) can't
// switch plane or dismiss the dialog - only these buttons and Finish can.
// Each plane shows a check once "Place Sketch" has been used on it, purely
// informational; Finish works regardless of how many are checked.
void Application::renderMeshTraceSetupDialog() {
    if (!m_meshTraceSetupActive || !m_document) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(300, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Set Up Tracing Planes", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    ImGui::TextWrapped("%s", materializr::tr(
        "Position each plane (drag its gizmo, or use Slice position below), "
        "pick Cross-section or Shadow, then Place Sketch. The overlay is a "
        "live preview - nothing is real geometry until you place it."));
    ImGui::Separator();

    static const char* kLabels[3] = {"Top", "Front", "Right"};
    for (int i = 0; i < 3; ++i) {
        if (i > 0) ImGui::SameLine();
        std::string label = materializr::tr(kLabels[i]);
        if (m_meshTraceSetupPlaced[i]) label += " \xE2\x9C\x93"; // check mark
        bool isCurrent = (m_meshTraceSetupCurrent == i);
        if (isCurrent) ImGui::PushStyleColor(ImGuiCol_Button, materializr::accentText());
        if (ImGui::Button(label.c_str(), ImVec2(uiSz(88, 0).x, 0))) {
            m_meshTraceSetupCurrent = i;
            if (m_selection && m_meshTraceSetupPlaneIds[i] >= 0) {
                SelectionEntry se;
                se.type = SelectionType::Plane;
                se.planeId = m_meshTraceSetupPlaneIds[i];
                m_selection->select(se);
            }
        }
        if (isCurrent) ImGui::PopStyleColor();
    }
    ImGui::Separator();

    const int planeId = m_meshTraceSetupPlaneIds[m_meshTraceSetupCurrent];
    ImGui::TextColored(materializr::accentText(), "%s",
                       m_document->getPlaneName(planeId).c_str());
    renderMeshTraceControls(planeId);
    if (ImGui::Button(materializr::tr("Place Sketch"), ImVec2(uiSz(150, 0).x, 0))) {
        if (insertMeshTraceIntoSketch(planeId))
            m_meshTraceSetupPlaced[m_meshTraceSetupCurrent] = true;
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Bakes the CURRENT preview into this plane's sketch as real, editable lines. Click again after repositioning to add another slice."));

    ImGui::Separator();
    if (ImGui::Button(materializr::tr("Finish"), ImVec2(uiSz(120, 0).x, 0))) {
        m_meshTraceSetupActive = false;
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Closes this dialog. Every plane keeps whatever you placed (or didn't) - re-select a plane any time to adjust it further."));
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Cancel"), ImVec2(uiSz(120, 0).x, 0))) {
        // "Set Up Tracing Planes" is ONE history step (MeshTraceSetupOp) -
        // undoing it removes all 3 planes/sketches (with whatever "Place
        // Sketch" content they'd accumulated) and re-shows the mesh, exactly
        // as if the action never ran. Relies on nothing else having been
        // pushed to history while this dialog was open - true as long as the
        // user only used this dialog's own controls, which don't route
        // through m_history themselves.
        m_history->undo(*m_document);
        if (m_selection) m_selection->clear();
        m_meshTraceSetupActive = false;
        m_meshesDirty = true;
        markDirty();
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Undoes this whole setup - removes all 3 planes and sketches, re-shows the mesh. Same as Ctrl+Z right after running Set Up Tracing Planes."));

    ImGui::End();
}

void Application::renderRefImagePanel() {
    // Gate: exactly the case where a construction plane hosting an image is
    // selected (outside sketch mode). The plane click / Items-panel click is
    // the selection path - no separate tool state.
    if (!m_selection || !m_document || m_inSketchMode) return;
    int planeId = -1;
    for (const auto& e : m_selection->getSelection()) {
        if (e.type == SelectionType::Plane && e.planeId >= 0) {
            planeId = e.planeId;
            break;
        }
    }
    const RefImageEntry* img =
        planeId >= 0 ? m_document->getRefImage(planeId) : nullptr;
    // During construction-plane placement the same controls are shown INLINE
    // in that dialog, so the floating panel would be a duplicate. The
    // calibration popup still runs -- it is what the inline Calibrate opens.
    if (m_planeOpActive) {
        if (planeId >= 0) renderRefImageCalibrationPopup(planeId);
        return;
    }
    if (!img) {
        // Selection moved off the image - drop the calibration popup state
        // and the preview texture so we don't hold a stale GL object.
        if (m_refImgPreviewTex) {
            glDeleteTextures(1, &m_refImgPreviewTex);
            m_refImgPreviewTex = 0;
            m_refImgPreviewPlane = -1;
        }
        m_refImgCalibPlane = -1;
        return;
    }

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(300, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Reference Image", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    ImGui::TextColored(materializr::accentText(), "%s",
                       m_document->getPlaneName(planeId).c_str());
    double heightMM = img->pixW > 0
        ? img->widthMM * static_cast<double>(img->pixH) / img->pixW
        : img->widthMM;
    ImGui::TextDisabled("%s", materializr::trFormat("%d x %d px  ·  %s x %s", img->pixW, img->pixH, materializr::fmtLength(img->widthMM), materializr::fmtLength(heightMM)).c_str());

    renderRefImageControls(planeId);

    ImGui::Separator();
    ImGui::TextWrapped("%s", materializr::tr("Move / rotate with the gizmo like a construction plane. Sketch on it to trace the photo."));
    ImGui::End();
    renderRefImageCalibrationPopup(planeId);
}

// Size / opacity / Calibrate for a plane's reference image. Shared so the
// construction-plane dialog can show them INLINE while the plane is still
// being placed, instead of the user having to hunt a second floating window.
void Application::renderRefImageControls(int planeId) {
    const RefImageEntry* img = m_document ? m_document->getRefImage(planeId) : nullptr;
    if (!img) return;

    float opacity = img->opacity;
    if (ImGui::SliderFloat(materializr::tr("Opacity"), &opacity, 0.05f, 1.0f, "%.2f")) {
        m_document->setRefImageOpacity(planeId, opacity);
        markDirty();
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Underlay strength - drop it until your sketch lines read clearly on top of the photo."));

    float widthMM = static_cast<float>(img->widthMM);
    ImGui::SetNextItemWidth(uiSz(120, 0).x);
    if (materializr::lengthField(materializr::trFormat("Width (%s)", materializr::unitSuffix()).c_str(), &widthMM,
                          ImGuiInputTextFlags_EnterReturnsTrue)) {
        if (widthMM > 0.01f) {
            m_document->setRefImageWidthMM(planeId, widthMM);
            markDirty();
        }
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Physical width of the photo's full frame. Height follows the image's aspect ratio. Use Calibrate to derive this from a ruler in the shot."));

    if (ImGui::Button(materializr::tr("Calibrate scale..."), ImVec2(uiSz(135, 0).x, 0))) {
        m_refImgCalibPlane = planeId;
        m_refImgPickCount = 0;
        m_refImgCalibZoom = 1.0f;
        m_refImgCalibPan[0] = m_refImgCalibPan[1] = 0.0f;
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Click two points a known distance apart in the photo (the ruler you photographed), type that distance, and the image scales to real millimetres."));
    ImGui::SameLine();
    // While a construction plane is being previewed, Remove would delete the
    // preview plane out from under its own dialog. Untick the checkbox there
    // instead; that detaches the image and leaves the plane being placed.
    ImGui::BeginDisabled(m_planeOpActive);
    if (ImGui::Button(materializr::tr("Remove"), ImVec2(uiSz(90, 0).x, 0))) {
        // Removing the image removes its host plane too - the plane existed
        // only to carry the photo. (No history op: reference scaffolding,
        // same as sketch drafts.)
        m_document->removePlane(planeId);
        if (m_selection) m_selection->clear();
        m_refImgCalibPlane = -1;
        markDirty();
        // No ImGui::End() here: this helper does not own the window it draws
        // into -- the caller does, and ending it from inside would close the
        // caller's window out from under it.
        ImGui::EndDisabled();
        return;
    }
    ImGui::EndDisabled();
}

// The two-click ruler calibration. Split out so it still runs when the panel
// itself is suppressed (during construction-plane placement, where the same
// controls are shown inline instead).
void Application::renderRefImageCalibrationPopup(int planeId) {
    const RefImageEntry* img = m_document ? m_document->getRefImage(planeId) : nullptr;
    if (!img) return;

    // ── Calibration popup ────────────────────────────────────────────────
    if (m_refImgCalibPlane != planeId) return;

    // (Re)build the preview texture for this plane's image if needed. The
    // decode is at most a few hundred ms for a phone photo and happens once
    // per popup open - acceptable without a spinner.
    if (m_refImgPreviewPlane != planeId || !m_refImgPreviewTex) {
        if (m_refImgPreviewTex) {
            glDeleteTextures(1, &m_refImgPreviewTex);
            m_refImgPreviewTex = 0;
        }
        materializr::DecodedImage dec;
        if (materializr::decodeImage(img->fileBytes.data(),
                                     img->fileBytes.size(), dec)) {
            glGenTextures(1, &m_refImgPreviewTex);
            glBindTexture(GL_TEXTURE_2D, m_refImgPreviewTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            // Pin unpack state (same trap as the logo texture): this upload
            // inherits whatever GL_UNPACK_ROW_LENGTH / alignment a prior frame's
            // texture upload left set. If it's non-zero the preview reads its
            // rows at the wrong stride and comes out as garbled static - clean
            // the first time, corrupt on every later open once something dirties
            // the state. Save/pin/restore so tightly-packed RGBA reads right.
            GLint prevRowLen = 0, prevAlign = 4;
            glGetIntegerv(GL_UNPACK_ROW_LENGTH, &prevRowLen);
            glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, dec.width, dec.height, 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, dec.rgba.data());
            glPixelStorei(GL_UNPACK_ROW_LENGTH, prevRowLen);
            glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
            glBindTexture(GL_TEXTURE_2D, 0);
            m_refImgPreviewW = dec.width;
            m_refImgPreviewH = dec.height;
            m_refImgPreviewPlane = planeId;
        } else {
            m_refImgCalibPlane = -1;
            showToast(materializr::tr("Could not decode the image for calibration."));
            return;
        }
    }

    bool calibOpen = true;
    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(540, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Calibrate Image Scale", &calibOpen,
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    ImGui::TextWrapped("%s", materializr::tr("Click two points a KNOWN distance apart (e.g. two marks on the ruler in your photo), then enter that distance."));
    ImGui::Spacing();

    // Fit the image INSIDE the viewport, preserving aspect - sizing by width
    // alone let a portrait phone photo (3000×4000 px) blow the popup past the
    // bottom of the screen. Cap both dimensions against the work area and take
    // the tighter constraint.
    const ImGuiViewport* mainVp = ImGui::GetMainViewport();
    const float maxW = std::min(uiSz(520, 0).x, mainVp->WorkSize.x * 0.55f);
    const float maxH = mainVp->WorkSize.y * 0.55f;
    const float aspect = m_refImgPreviewW > 0
        ? static_cast<float>(m_refImgPreviewH) / m_refImgPreviewW : 1.0f;
    float dispW = maxW;
    float dispH = dispW * aspect;
    if (dispH > maxH) { dispH = maxH; dispW = dispH / aspect; }
    // Zoomable, pannable preview inside a clipped child: scroll zooms about
    // the cursor, right-drag pans - a 4000 px phone photo's ruler ticks are
    // unpickable at fit-to-window scale.
    ImVec2 viewPos = ImGui::GetCursorScreenPos();
    ImGui::BeginChild("##calibView", ImVec2(dispW, dispH), false,
                      ImGuiWindowFlags_NoScrollbar |
                      ImGuiWindowFlags_NoScrollWithMouse);
    const float zoom = m_refImgCalibZoom;
    const float imgW = dispW * zoom, imgH = dispH * zoom;
    // Clamp pan so the image always covers the viewportable area.
    auto clampPan = [&](float pan, float imgSz, float viewSz) {
        if (imgSz <= viewSz) return (viewSz - imgSz) * 0.5f;
        return std::min(0.0f, std::max(viewSz - imgSz, pan));
    };
    m_refImgCalibPan[0] = clampPan(m_refImgCalibPan[0], imgW, dispW);
    m_refImgCalibPan[1] = clampPan(m_refImgCalibPan[1], imgH, dispH);
    ImVec2 imgPos(viewPos.x + m_refImgCalibPan[0],
                  viewPos.y + m_refImgCalibPan[1]);
    ImGui::SetCursorScreenPos(imgPos);
    ImGui::Image((ImTextureID)(intptr_t)m_refImgPreviewTex,
                 ImVec2(imgW, imgH));
    ImGui::SetCursorScreenPos(viewPos);
    ImGui::InvisibleButton("##calibClicks", ImVec2(dispW, dispH));
    const bool hovered = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    if (hovered && io.MouseWheel != 0.0f) {
        const float newZoom = std::min(12.0f,
            std::max(1.0f, zoom * std::pow(1.25f, io.MouseWheel)));
        if (newZoom != zoom) {
            // Keep the image point under the cursor fixed while zooming.
            ImVec2 m = ImGui::GetMousePos();
            const float fx = (m.x - imgPos.x) / imgW;
            const float fy = (m.y - imgPos.y) / imgH;
            m_refImgCalibZoom = newZoom;
            m_refImgCalibPan[0] = (m.x - viewPos.x) - fx * dispW * newZoom;
            m_refImgCalibPan[1] = (m.y - viewPos.y) - fy * dispH * newZoom;
        }
    }
    // Panning: right-drag (desktop) or LEFT-drag (a tablet's one finger IS
    // the left mouse). Picking then happens on RELEASE of a non-drag (a tap),
    // so panning never places stray points.
    if (hovered && (ImGui::IsMouseDragging(ImGuiMouseButton_Right) ||
                    ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6.0f))) {
        m_refImgCalibPan[0] += io.MouseDelta.x;
        m_refImgCalibPan[1] += io.MouseDelta.y;
    }
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
        m_refImgPickCount < 2) {
        ImVec2 drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 6.0f);
        const bool wasTap = drag.x == 0.0f && drag.y == 0.0f;
        if (wasTap) {
            ImVec2 m = ImGui::GetMousePos();
            float px = (m.x - imgPos.x) / imgW * m_refImgPreviewW;
            float py = (m.y - imgPos.y) / imgH * m_refImgPreviewH;
            if (px >= 0 && py >= 0 && px <= m_refImgPreviewW &&
                py <= m_refImgPreviewH) {
                m_refImgPickPx[m_refImgPickCount][0] = px;
                m_refImgPickPx[m_refImgPickCount][1] = py;
                ++m_refImgPickCount;
            }
        }
    }
    // Markers + connecting line (in the child's draw list, clipped with it).
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto toScreen = [&](int i) {
        return ImVec2(imgPos.x + m_refImgPickPx[i][0] / m_refImgPreviewW * imgW,
                      imgPos.y + m_refImgPickPx[i][1] / m_refImgPreviewH * imgH);
    };
    for (int i = 0; i < m_refImgPickCount; ++i) {
        ImVec2 p = toScreen(i);
        dl->AddCircle(p, 7.0f, IM_COL32(255, 200, 40, 255), 0, 2.5f);
        dl->AddCircleFilled(p, 2.5f, IM_COL32(255, 200, 40, 255));
    }
    if (m_refImgPickCount == 2)
        dl->AddLine(toScreen(0), toScreen(1), IM_COL32(255, 200, 40, 220), 2.0f);
    ImGui::EndChild();
    // Zoom buttons: pinch is routed to the 3D camera on tablets, so the
    // dialog gets explicit controls (they help on desktop too). Zoom about
    // the view centre.
    auto zoomAbout = [&](float factor) {
        const float newZoom = std::min(12.0f,
            std::max(1.0f, m_refImgCalibZoom * factor));
        if (newZoom == m_refImgCalibZoom) return;
        const float cxv = dispW * 0.5f, cyv = dispH * 0.5f;
        const float fx = (cxv - m_refImgCalibPan[0]) / imgW;
        const float fy = (cyv - m_refImgCalibPan[1]) / imgH;
        m_refImgCalibZoom = newZoom;
        m_refImgCalibPan[0] = cxv - fx * dispW * newZoom;
        m_refImgCalibPan[1] = cyv - fy * dispH * newZoom;
    };
    if (ImGui::Button("+", ImVec2(uiSz(34, 0).x, 0))) zoomAbout(1.5f);
    ImGui::SameLine();
    if (ImGui::Button("-", ImVec2(uiSz(34, 0).x, 0))) zoomAbout(1.0f / 1.5f);
    ImGui::SameLine();
    if (ImGui::SmallButton(materializr::tr("Fit"))) {
        m_refImgCalibZoom = 1.0f;
        m_refImgCalibPan[0] = m_refImgCalibPan[1] = 0.0f;
    }
    ImGui::SameLine();
    ImGui::TextDisabled(materializr::tr("%.0f%%  -  drag to pan, tap to pick, scroll to zoom"),
                        m_refImgCalibZoom * 100.0f);

    ImGui::Text(materializr::tr("Points picked: %d / 2"), m_refImgPickCount);
    ImGui::SameLine();
    if (ImGui::SmallButton(materializr::tr("Reset points"))) m_refImgPickCount = 0;

    ImGui::SetNextItemWidth(uiSz(120, 0).x);
    materializr::inputNumberText(materializr::trFormat("Distance between points (%s)", materializr::unitSuffix()).c_str(),
                     m_refImgDistBuf, sizeof(m_refImgDistBuf), 0);   // letters: "2in"

    // Typed in the display unit (or with its own suffix); the model wants mm.
    float distMM = 0.0f;
    (void)materializr::parseLength(m_refImgDistBuf, distMM);
    bool canApply = m_refImgPickCount == 2 && (distMM > 0.0f || touchui::numberTyped());
    ImGui::BeginDisabled(!canApply);
    if (touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0)))) {
        float ddx = m_refImgPickPx[1][0] - m_refImgPickPx[0][0];
        float ddy = m_refImgPickPx[1][1] - m_refImgPickPx[0][1];
        float pxDist = std::sqrt(ddx * ddx + ddy * ddy);
        if (pxDist > 1.0f) {
            // mm-per-pixel from the picked pair → full-frame physical width.
            double mmPerPx = static_cast<double>(distMM) / pxDist;
            m_document->setRefImageWidthMM(planeId, img->pixW * mmPerPx);
            markDirty();
            showToast(materializr::tr("Image calibrated to real size."));
        }
        m_refImgCalibPlane = -1;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0))) m_refImgCalibPlane = -1;

    ImGui::End();
    if (!calibOpen) m_refImgCalibPlane = -1;
}


void Application::renderBoundaryFillPanel() {
    if (!m_bfillActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(280, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Boundary Fill", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    ImGui::TextColored(materializr::accentText(), materializr::tr("Silhouettes (%d)"),
                       static_cast<int>(m_bfillProfiles.size()));
    for (const BFillProfile& prof : m_bfillProfiles) {
        std::string label = "Sketch " + std::to_string(prof.sketchId);
        if (m_document) {
            if (auto sk = m_document->getSketch(prof.sketchId)) {
                label = sk->getName();
                if (label == "Sketch")
                    label += " " + std::to_string(prof.sketchId);
            }
        }
        ImGui::BulletText("%s", label.c_str());
    }
    ImGui::TextDisabled("%s", materializr::tr("Each sketch is the body's outline seen from\nits plane's direction; the solid is what\nmatches ALL of them (order doesn't matter)."));

    ImGui::Separator();
    bool applyClicked  = ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0));
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
    bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    if (applyClicked) commitBoundaryFill();
    else if (cancelClicked || escPressed) cancelBoundaryFill();

    ImGui::End();
}

void Application::renderPatchPanel() {
    if (!m_patchActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(300, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Patch", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    ImGui::TextColored(materializr::accentText(), materializr::tr("Boundary edges: %d"),
                       static_cast<int>(m_patchEdges.size()));
    if (!m_patchSupports.empty())
        ImGui::TextDisabled(materializr::tr("%d picked support face(s)"),
                            static_cast<int>(m_patchSupports.size()));
    // Why the patch is (or isn't) going to join the body. Three different
    // reasons produce the same loose surface, and the one that reads as the
    // tool ignoring you - a hole that goes right THROUGH, which capping one end
    // cannot close - used to say nothing at all.
    if (auto* pop = static_cast<PatchOp*>(m_patchPreview.op())) {
        switch (pop->healOutcome()) {
            case PatchOp::Heal::Sewn:
                break;
            case PatchOp::Heal::NoSingleBody:
                ImGui::TextDisabled("%s", materializr::tr("Standalone surface (the edges\ndon't bound one body)."));
                break;
            case PatchOp::Heal::BodyIsClosed:
                ImGui::PushTextWrapPos(280.0f);
                ImGui::TextDisabled("%s", materializr::tr(
                    "This body is already closed, so there's nothing to sew into - "
                    "the patch lands as its own surface. A hole that goes right "
                    "through needs both ends capped, then Sew."));
                ImGui::PopTextWrapPos();
                break;
            case PatchOp::Heal::SewFailed:
                ImGui::PushTextWrapPos(280.0f);
                ImGui::TextDisabled("%s", materializr::tr(
                    "The patch wouldn't join the opening, so it lands as its own "
                    "surface - the fitted edge may not reach the rim."));
                ImGui::PopTextWrapPos();
                break;
        }
    } else if (m_patchBodyId < 0) {
        ImGui::TextDisabled("%s", materializr::tr("Standalone surface (the edges\ndon't bound one body)."));
    }

    ImGui::Separator();

    bool dirty = false;
    const char* contLabels[] = {materializr::tr("Position (C0)"), materializr::tr("Tangent (G1)"),
                                materializr::tr("Curvature (G2)")};
    ImGui::SetNextItemWidth(uiSz(170, 0).x);
    if (ImGui::Combo(materializr::tr("Continuity"), &m_patchParams.continuity,
                     contLabels, 3))
        dirty = true;

    // Every numeric control goes through materializr::inputNumber* rather than
    // an ImGui slider. On desktop that is an InputInt/InputDouble with its
    // spinners; under touchMode() it unfolds the number pad, so a tolerance can
    // be TYPED. A slider is draggable with a finger but there is no way to ask
    // it for 5e-4, and the tolerances are exactly where an exact value matters.
    // Steppers sit beside the ones people scrub rather than type.
    auto clampInt = [](int& v, int lo, int hi) { v = std::min(hi, std::max(lo, v)); };

    ImGui::Text("%s", materializr::tr("Detail"));
    ImGui::SetNextItemWidth(uiSz(110, 0).x);
    if (materializr::inputNumberInt("##patchDetail", &m_patchParams.nbPtsOnCur, 1, 5)) {
        clampInt(m_patchParams.nbPtsOnCur, 4, 60);
        dirty = true;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", materializr::tr("Sample points per boundary curve. More follows the rim more closely; fewer smooths it out."));
    {
        float f = static_cast<float>(m_patchParams.nbPtsOnCur);
        if (materializr::stepperRow("patchDetailStep", &f, /*allowNegative=*/false,
                                    4.0f, 60.0f)) {
            m_patchParams.nbPtsOnCur = static_cast<int>(std::lround(f));
            clampInt(m_patchParams.nbPtsOnCur, 4, 60);
            dirty = true;
        }
    }

    ImGui::Text("%s", materializr::tr("Stiffness"));
    ImGui::SetNextItemWidth(uiSz(110, 0).x);
    if (materializr::inputNumberInt("##patchDegree", &m_patchParams.degree, 1, 1)) {
        clampInt(m_patchParams.degree, 2, 8);
        dirty = true;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", materializr::tr("Degree of the surface the fit starts from. Higher lets it bulge more freely - and invent waves the boundary never asked for."));

    if (ImGui::CollapsingHeader(materializr::tr("Advanced"))) {
        ImGui::Text("%s", materializr::tr("Gap tolerance (mm)"));
        ImGui::SetNextItemWidth(uiSz(130, 0).x);
        if (materializr::inputNumber("##patchTol3d", &m_patchParams.tol3d,
                                     1e-4, 1e-3, "%.5f")) {
            m_patchParams.tol3d = std::min(1e-1, std::max(1e-5, m_patchParams.tol3d));
            dirty = true;
        }

        ImGui::Text("%s", materializr::tr("Tangency tolerance (deg)"));
        ImGui::SetNextItemWidth(uiSz(130, 0).x);
        {
            double deg = m_patchParams.tolAng * 180.0 / 3.14159265358979323846;
            if (materializr::inputNumber("##patchTolAng", &deg, 0.1, 1.0, "%.2f")) {
                deg = std::min(10.0, std::max(0.01, deg));
                m_patchParams.tolAng = deg * 3.14159265358979323846 / 180.0;
                dirty = true;
            }
        }

        ImGui::Text("%s", materializr::tr("Curvature tolerance"));
        ImGui::SetNextItemWidth(uiSz(130, 0).x);
        if (materializr::inputNumber("##patchTolCurv", &m_patchParams.tolCurv,
                                     0.05, 0.25, "%.2f")) {
            m_patchParams.tolCurv = std::min(2.0, std::max(0.01, m_patchParams.tolCurv));
            dirty = true;
        }

        ImGui::Text("%s", materializr::tr("Iterations"));
        ImGui::SetNextItemWidth(uiSz(110, 0).x);
        if (materializr::inputNumberInt("##patchIter", &m_patchParams.nbIter, 1, 1)) {
            clampInt(m_patchParams.nbIter, 1, 8);
            dirty = true;
        }

        ImGui::Text("%s", materializr::tr("Max degree"));
        ImGui::SetNextItemWidth(uiSz(110, 0).x);
        if (materializr::inputNumberInt("##patchMaxDeg", &m_patchParams.maxDeg, 1, 2)) {
            clampInt(m_patchParams.maxDeg, 3, 16);
            dirty = true;
        }

        ImGui::Text("%s", materializr::tr("Max segments"));
        ImGui::SetNextItemWidth(uiSz(110, 0).x);
        if (materializr::inputNumberInt("##patchMaxSeg", &m_patchParams.maxSegments, 1, 5)) {
            clampInt(m_patchParams.maxSegments, 1, 40);
            dirty = true;
        }

        if (ImGui::Checkbox(materializr::tr("Anisotropic"), &m_patchParams.anisotropic))
            dirty = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", materializr::tr("Let the fit stretch differently along and across the patch. Helps on long thin openings."));
    }

    // What the fit actually achieved, not what was asked for. A patch whose
    // tangency was discarded is still a good plug for the hole, and saying so
    // beats letting the user hunt for a setting that would not have helped.
    ImGui::Separator();
    if (auto* op = static_cast<PatchOp*>(m_patchPreview.op())) {
        if (m_patchPreview.applied()) {
            ImGui::TextDisabled(materializr::tr("Gap %.4f mm  -  tangency %.2f deg"),
                                op->g0Error(),
                                op->g1Error() * 180.0 / 3.14159265358979323846);
            if (op->healedIntoBody())
                ImGui::TextDisabled("%s", materializr::tr("Sewn into the body."));
            if (op->unsupportedEdgeCount() > 0)
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f),
                                   materializr::tr("%d edge(s) have no neighbouring face, so\nthey only hold position."),
                                   op->unsupportedEdgeCount());
            else if (!op->continuityAchieved())
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s",
                                   materializr::tr("No tangent surface exists here - the faces\naround the opening stand square to it.\nThe hole is filled, held in position only."));
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s",
                               materializr::tr("No surface fits these edges."));
        }
    }

    ImGui::Separator();
    // Touch has no Escape key and Patch is not in anyInteractivePreviewActive(),
    // so im-touch hosts no confirm corner for it - these two buttons are the
    // only way out of the gesture on a tablet. Full-height so a finger can hit
    // them, matching the other op popups.
    const ImVec2 btn = materializr::uiSz(130, materializr::touchMode() ? 44 : 0);
    bool applyClicked  = touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), btn));
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), btn);
    bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    ImGui::End();

    // Re-fit AFTER the window closes: updatePatch retracts and re-executes the
    // op, which can churn body ids, and doing that mid-window leaves the panel
    // drawing against state it has already read.
    if (dirty) updatePatch();
    if (applyClicked) commitPatch();
    else if (cancelClicked || escPressed) cancelPatch();
}

void Application::renderSketchMovePanel() {
    // Only when Move gizmo is active on a single standalone sketch - counted
    // as the number of DISTINCT parent sketch ids across Sketch and
    // SketchRegion entries (a region clicked inside is the user pointing at
    // its sketch). No bodies - those route through the multi-transform path.
    int distinctSketches = 0;
    if (m_selection) {
        std::vector<int> seen;
        for (const auto& e : m_selection->getSelection()) {
            if ((e.type == SelectionType::Sketch ||
                 e.type == SelectionType::SketchRegion) && e.sketchId >= 0) {
                bool dup = false;
                for (int x : seen) if (x == e.sketchId) { dup = true; break; }
                if (!dup) { seen.push_back(e.sketchId); ++distinctSketches; }
            }
        }
    }
    // Only appears when the user has explicitly armed the sketch gizmo (via
    // Move in the Tools panel) for the currently-selected sketch - matches
    // the visibility rule for the gizmo itself. Without this gate the panel
    // pops up as soon as you select a sketch, because the gizmo's mode
    // persists across selections and defaults to Translate.
    bool conditionsMet = m_gizmo && m_gizmo->getMode() == GizmoMode::Translate &&
                         m_selection && distinctSketches == 1 &&
                         m_selection->selectedBodyCount() == 0 &&
                         !m_inSketchMode &&
                         m_sketchGizmoArmed;
    if (conditionsMet && !m_sketchMoveConditionsMet) {
        m_sketchMovePanelOpen = true;
        m_sketchMove[0] = m_sketchMove[1] = m_sketchMove[2] = 0.0f;
        for (int i = 0; i < 3; ++i)
            std::snprintf(m_sketchMoveBuf[i], sizeof(m_sketchMoveBuf[i]), "0");
    }
    m_sketchMoveConditionsMet = conditionsMet;
    if (!conditionsMet || !m_sketchMovePanelOpen) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(340, 0), ImGuiCond_Appearing);
    if (!materializr::toolDialogBegin("Move Sketch###SketchMove", &m_sketchMovePanelOpen,
                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                      ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End(); return;
    }
    materializr::toolDialogRemember(uiScale());

    ImGui::TextWrapped("%s", materializr::tr("Type an exact offset to translate the sketch's plane by - useful when you want the second \"construction plane\" at a precise distance instead of dragging the gizmo. Apply nudges the sketch by the typed values (from its current pose) and resets the fields."));
    ImGui::Spacing();

    // Buffer-based inputs: more reliable than ImGui::InputFloat for our case.
    // The buffer is the source of truth each frame; atof + writeback into
    // m_sketchMove keeps the value live without needing an Enter-press.
    const char* axisLabels[3] = { "X", "Y", "Z" };
    const ImVec4 axisColors[3] = {
        ImVec4(1.00f, 0.35f, 0.35f, 1.0f),   // user X = world X: red gizmo axis
        ImVec4(0.35f, 1.00f, 0.35f, 1.0f),   // user Y = world -Z: green gizmo axis
        ImVec4(0.40f, 0.55f, 1.00f, 1.0f),   // user Z = world Y: blue gizmo axis
    };
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        ImGui::TextColored(axisColors[i], "%s", axisLabels[i]);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        materializr::inputNumberText("##input", m_sketchMoveBuf[i], sizeof(m_sketchMoveBuf[i]),
                         0 |
                         ImGuiInputTextFlags_CharsNoBlank |
                         ImGuiInputTextFlags_AutoSelectAll);
        ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
        if (materializr::lengthBufferIsActive("##input")) {
            float mv = m_sketchMove[i];
            if (materializr::parseLength(m_sketchMoveBuf[i], mv)) m_sketchMove[i] = mv;
        } else {
            materializr::formatLengthDigits(m_sketchMoveBuf[i],
                                            sizeof(m_sketchMoveBuf[i]), m_sketchMove[i]);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(130);
        if (materializr::lengthSlider("##slider", &m_sketchMove[i], -100.0f, 100.0f)) {
            materializr::formatLengthDigits(m_sketchMoveBuf[i], sizeof(m_sketchMoveBuf[i]), m_sketchMove[i]);
        }
        ImGui::PopID();
    }

    ImGui::Separator();
    bool anyNonZero = std::abs(m_sketchMove[0]) > 1e-4f ||
                      std::abs(m_sketchMove[1]) > 1e-4f ||
                      std::abs(m_sketchMove[2]) > 1e-4f;
    ImGui::BeginDisabled(!anyNonZero && !touchui::numberTyped());
    if (touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(100, 0)))) applySketchMove();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Reset"), materializr::uiSz(100, 0))) {
        m_sketchMove[0] = m_sketchMove[1] = m_sketchMove[2] = 0.0f;
        for (int i = 0; i < 3; ++i)
            std::snprintf(m_sketchMoveBuf[i], sizeof(m_sketchMoveBuf[i]), "0");
    }
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Close"), materializr::uiSz(100, 0))) m_sketchMovePanelOpen = false;

    ImGui::End();
}

void Application::applySketchMove() {
    if (!m_selection || !m_document || !m_history) {
        std::fprintf(stderr, "[SketchMove] missing selection/document/history\n");
        return;
    }
    auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
    int sketchId = -1;
    for (const auto& e : m_selection->getSelection()) {
        if ((e.type == SelectionType::Sketch ||
             e.type == SelectionType::SketchRegion) && e.sketchId >= 0) {
            sketchId = e.sketchId; break;
        }
    }
    if (sketchId < 0) {
        std::fprintf(stderr, "[SketchMove] no sketch in selection\n");
        return;
    }

    gp_Trsf trsf;
    const glm::vec3 byW = materializr::userToWorld(glm::vec3(m_sketchMove[0], m_sketchMove[1], m_sketchMove[2]));
    trsf.SetTranslation(gp_Vec(byW.x, byW.y, byW.z));
    auto op = std::make_unique<materializr::SketchTransformOp>();
    op->setSketch(sketchId);
    op->setTransform(trsf);
    // Sketches drawn on the body this one builds travel with it (#185).
    materializr::addHostedFollowers(*op, sketchBodyLinks(), *m_history, *m_document, sketchId);
    bool ok = m_history->pushOperation(std::move(op), *m_document);
    if (ok) cascadeFromSketchEdit(sketchId);   // what was built from it follows
    std::fprintf(stderr, "[SketchMove] apply sketch=%d delta=(%.3f, %.3f, %.3f) -> %s\n",
                 sketchId, m_sketchMove[0], m_sketchMove[1], m_sketchMove[2],
                 ok ? "ok" : "FAILED");

    m_sketchMove[0] = m_sketchMove[1] = m_sketchMove[2] = 0.0f;
    for (int i = 0; i < 3; ++i)
        std::snprintf(m_sketchMoveBuf[i], sizeof(m_sketchMoveBuf[i]), "0");
}

void Application::renderSnapWidget() {
    // im-touch hosts snap in its top button cluster instead (next to Multi)
    // - no corner widget there, and no hover latch keeping viewport picks
    // away from a square that isn't drawn.
    if (imTouchLayout()) {
        m_snapWidgetHovered = false;
        return;
    }
    // The snap square tucks just under the ViewCube. Only the cases where the
    // cube itself moved need the cube-tracking anchor: TOUCH mode enlarges the
    // cube (1.5x) and im-touch-LITE drops it below the floating button cluster -
    // there the widget follows the cube's cached bottom, scaled to match. In
    // classic and modern on desktop the cube is at its default size and spot, so
    // keep the ORIGINAL fixed tuck (the position Steve is used to) unchanged.
    ImVec2 wp = ImGui::GetWindowPos();
    ImVec2 ws = ImGui::GetWindowSize();
    // ALWAYS anchor to the cube's cached bottom. The desktop path used to
    // re-derive the position from its own copy of the cube's layout constants
    // (pad 10, widgetR 38, +26, +96) on the assumption that "on desktop the
    // cube is at its default size and spot" - true until the cube started
    // scaling with the interface, after which the cube grew and this square
    // stayed put. Reading the anchors means it can't drift again the next time
    // the cube's geometry changes.
    //
    // The nudges differ only to preserve each mode's existing position: touch
    // keeps the (0, 10) it already had, and at scale 1 the desktop pair
    // (20, 12) reproduces the old fixed tuck exactly - in CLASSIC. In modern it
    // lands ~8px up and left of where it used to, because the cube there takes
    // a setExtraOffset(8, -8) nudge that the old hand-rolled position ignored;
    // the square now follows the cube instead of sitting beside it. Measured on
    // the rig: 1222,293 -> 1212,283.
    const bool anchorToCube =
        materializr::touchMode() || imTouchLayout();
    // Same rule as the ViewCube it tucks under (see ViewCube::render): follow
    // the interface size on desktop, keep touch's own factor.
    const float tScale = materializr::touchMode() ? 1.5f
                                                 : materializr::uiScale();
    const float size     = 28.0f * tScale;
    const float xNudge   = anchorToCube ?  0.0f : 20.0f;
    const float yGap     = anchorToCube ? 10.0f : 12.0f;
    const ImVec2 widgetPos(
        m_viewCube->widgetCenterX() - size * 0.5f + xNudge * tScale,
        m_viewCube->widgetBottomY() + yGap * tScale);
    (void)wp; (void)ws;
    ImVec2 widgetEnd(widgetPos.x + size, widgetPos.y + size);

    // Manual hit-test - same pattern the ViewCube uses to anchor in a corner
    // without polluting the parent window's layout cursor (which is what
    // ImGui's boundary-extension assert was complaining about when we used
    // SetCursorScreenPos + InvisibleButton).
    ImGui::PushID("snap-corner-widget");
    bool hovered = ImGui::IsMouseHoveringRect(widgetPos, widgetEnd) &&
                   ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup |
                                          ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    bool clicked      = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    bool rightClicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (hovered) {
        ImGui::BeginTooltip();
        // Both numbers: the badge and this line show what the cursor SNAPS to,
        // while the popup highlights the preset that was chosen. Showing only
        // the effective step made the highlighted preset look wrong whenever
        // zoom had scaled it.
        ImGui::TextUnformatted(
            std::abs(m_effectiveGridStepMm - m_sketchGridStep) < 1e-4f
              ? materializr::trFormat("Snap step: %s   |   %s",
                    materializr::fmtLength(m_effectiveGridStepMm),
                    m_snapToGrid ? "Snap ON" : "Snap off").c_str()
              : materializr::trFormat("Snap step: %s (base %s)   |   %s",
                    materializr::fmtLength(m_effectiveGridStepMm),
                    materializr::fmtLength(m_sketchGridStep),
                    m_snapToGrid ? "Snap ON" : "Snap off").c_str());
        ImGui::TextDisabled("%s", materializr::tr("Click: open snap settings"));
        ImGui::TextDisabled("%s", materializr::tr("Right-click: toggle snap"));
        ImGui::EndTooltip();
    }
    if (clicked) ImGui::OpenPopup("SnapSettings");
    if (rightClicked) {
        m_snapToGrid = !m_snapToGrid;
        if (m_toolbar) m_toolbar->setSnapToGrid(m_snapToGrid);
        saveAppSettings();
    }
    // Latch this frame's hover state so the next frame's viewport input
    // handlers know to skip picker / sketch-tool clicks over the widget.
    // OR with the popup-open check so dragging through the popup also stays
    // out of the picker.
    m_snapWidgetHovered = hovered || ImGui::IsPopupOpen("SnapSettings");

    // Draw the square + step label + blue border when snap is on.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 bg = hovered ? IM_COL32(60, 70, 90, 230) : IM_COL32(30, 35, 45, 210);
    dl->AddRectFilled(widgetPos, widgetEnd, bg, 5.0f);
    if (m_snapToGrid) {
        dl->AddRect(widgetPos, widgetEnd, IM_COL32(60, 140, 255, 255), 5.0f, 0, 2.5f);
    } else {
        dl->AddRect(widgetPos, widgetEnd, IM_COL32(120, 120, 130, 200), 5.0f, 0, 1.0f);
    }
    // The badge shows the step in the DISPLAY unit, like the presets that set
    // it. It used to bucket the raw millimetre value against fixed thresholds
    // and print a literal, so choosing "1" under centimetres stored 10 mm and
    // the badge then read "10" - the widget contradicting the popup that had
    // just set it. %.3g so a converted step stays short enough for the square.
    // The EFFECTIVE step, which is what the cursor snaps to at this zoom -
    // not the base preset. A badge naming a step the cursor ignores is the
    // same contradiction the display-unit conversion already fixed here once.
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.3g", materializr::toDisplay(m_effectiveGridStepMm));
    ImGui::PushFont(nullptr);
    ImVec2 ts = ImGui::CalcTextSize(buf);
    ImVec2 tp(widgetPos.x + (size - ts.x) * 0.5f,
              widgetPos.y + (size - ts.y) * 0.5f);
    dl->AddText(tp, IM_COL32(240, 240, 245, 255), buf);
    ImGui::PopFont();

    // Settings popup - checkbox + radio buttons. Each change saves to the
    // settings file immediately so the choice survives the next launch.
    renderSnapSettingsPopup();

    ImGui::PopID();
}

void Application::renderSnapSettingsPopup() {
    // SetItemTooltip draws one unbroken line, which for these paragraphs runs
    // wider than the screen. Same wrap as the other long tooltips.
    auto wrapTip = [](const char* text) {
        if (ImGui::BeginItemTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    };
    if (ImGui::BeginPopup("SnapSettings")) {
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Snap & Grid"));
        ImGui::Separator();
        bool snap = m_snapToGrid;
        if (ImGui::Checkbox(materializr::tr("Snap to grid"), &snap)) {
            m_snapToGrid = snap;
            if (m_toolbar) m_toolbar->setSnapToGrid(m_snapToGrid);
            saveAppSettings();
        }
        // The auto-scaling is invisible unless you know to look for the badge,
        // so the switch lives where the step is chosen as well as in Settings.
        if (ImGui::Checkbox(materializr::tr("Scale grid with zoom"), &m_zoomScaledGrid)) {
            saveAppSettings();
        }
        wrapTip(materializr::tr("On (default): the step you pick below is a starting point. When the grid cells would be too small to click, the sketch uses a coarser step (0.1, 0.5, 1, 5, 10 ...), and a finer one when you zoom well in. The number on the badge shows the step in use. Off: the grid and snapping always use exactly the step you picked, at every zoom."));
        // Where the steps happen. Different screens cover different amounts
        // of sketch per point, so what reads as "too small" differs; the
        // checkbox alone left no way to tune it.
        ImGui::BeginDisabled(!m_zoomScaledGrid);
        ImGui::SetNextItemWidth(materializr::uiSz(150, 0).x);
        if (ImGui::SliderFloat(materializr::tr("Step switch size"), &m_gridMinCellPx,
                               4.0f, 40.0f, "%.0f px", ImGuiSliderFlags_AlwaysClamp)) {
            saveAppSettings();
        }
        wrapTip(materializr::tr("How wide a grid cell may get before the step changes while you zoom. Higher = coarser grid, steps change sooner when zooming out. Lower = finer grid. Default 8."));
        ImGui::EndDisabled();
        ImGui::Spacing();

        // The same dropdown as Settings, here because this is where step size
        // is chosen and the two are meaningless apart. Changing it rewrites the
        // presets below and every readout in the app.
        {
            int unit = m_displayUnit;
            const char* unitNames[] = {
                materializr::tr("Millimetres"), materializr::tr("Centimetres"),
                materializr::tr("Metres"),      materializr::tr("Inches"),
                materializr::tr("Feet") };
            ImGui::SetNextItemWidth(materializr::uiSz(150, 0).x);
            if (ImGui::Combo(materializr::tr("Display unit"), &unit, unitNames, 5)) {
                applyDisplayUnitChange(unit);
                saveAppSettings();
                // Close, for the same reason the step presets below do - and
                // here it is not just convenience. m_snapWidgetHovered is held
                // true for as long as this popup is open, and that flag gates
                // the WHOLE sketch input block (onMouseMove, onMouseDown,
                // onMouseUp alike). Leaving it open froze the rubber-band
                // preview and swallowed every canvas click, so after picking a
                // unit mid-sketch the only thing that still responded was the
                // dimension field - "I can only click and input".
                ImGui::CloseCurrentPopup();
            }
        }

        // Angle snap for the line tool, duplicated from Settings (Sketch tab) so
        // it can be flipped without leaving the sketch, like Display unit above.
        {
            static const int kDegs[] = { 0, 5, 15, 30, 45, 90 };
            const char* degLabels[] = { "Off", "5\xc2\xb0", "15\xc2\xb0", "30\xc2\xb0", "45\xc2\xb0", "90\xc2\xb0" };
            int curDeg = m_sketchTool ? m_sketchTool->getAngleSnapDeg() : 15;
            int idx = 2; // default 15 deg
            for (int i = 0; i < 6; ++i) if (kDegs[i] == curDeg) idx = i;
            ImGui::SetNextItemWidth(materializr::uiSz(150, 0).x);
            if (ImGui::Combo(materializr::tr("Angle snap"), &idx, degLabels, 6)) {
                if (m_sketchTool) m_sketchTool->setAngleSnapDeg(kDegs[idx]);
                saveAppSettings();
                // Same reason as the unit combo: an open popup holds
                // m_snapWidgetHovered and freezes sketch input.
                ImGui::CloseCurrentPopup();
            }
            wrapTip(materializr::tr("While drawing a line, snap its direction to multiples of this angle from the start point. Lower = more snap rays (15\xc2\xb0 is the classic CAD default); higher = only the cardinal angles; Off = free angles."));
        }

        ImGui::Spacing();
        ImGui::Text("%s", materializr::trFormat("Step (%s)", materializr::unitSuffix()).c_str());
        // The presets are in the DISPLAY unit, not millimetres. They used to be
        // literal mm under a header that already said "(cm)" or "(in)", so the
        // label named one unit while the button set another - 1 meant 1 mm while
        // the popup claimed centimetres. m_sketchGridStep stays mm; only the
        // choice offered is converted.
        const float stepsDisp[] = { 0.1f, 0.5f, 1.0f, 10.0f };
        const char* labels[] = { "0.1", "0.5", "1", "10" };
        for (int i = 0; i < 4; ++i) {
            if (i > 0) ImGui::SameLine();
            const float stepMm = static_cast<float>(materializr::toMm(stepsDisp[i]));
            bool active = std::abs(m_sketchGridStep - stepMm) < 1e-4f;
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.45f, 0.85f, 1.0f));
            if (ImGui::Button(labels[i], materializr::uiSz(46, 26))) {
                m_sketchGridStep = stepMm;
                if (m_toolbar) m_toolbar->setGridStep(m_sketchGridStep);
                saveAppSettings();
                // Picking a step is the task - close the popup so drawing
                // resumes immediately (no click-away-to-dismiss).
                ImGui::CloseCurrentPopup();
            }
            if (active) ImGui::PopStyleColor();
        }
        ImGui::Spacing();
        ImGui::TextDisabled("%s", materializr::tr("Settings persist across launches."));
        ImGui::EndPopup();
    }
}

void Application::renderConstructionPlanePanel() {
    if (!m_planeOpActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(280, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Construction Plane", nullptr,
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());
    const bool planeAppearing = ImGui::IsWindowAppearing();

    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Alignment"));
    bool kindChanged = false;
    auto kindRadio = [&](const char* label, int idx, bool enabled = true) {
        if (!enabled) ImGui::BeginDisabled();
        if (idx > 0) ImGui::SameLine();
        if (ImGui::RadioButton(label, m_planeOpKindIdx == idx)) {
            m_planeOpKindIdx = idx;
            kindChanged = true;
        }
        if (!enabled) ImGui::EndDisabled();
    };
    kindRadio("XY", 0);
    kindRadio("XZ", 1);
    kindRadio("YZ", 2);
    if (m_planeOpHaveFace) {
        if (ImGui::RadioButton(materializr::tr("Parallel to selected face"), m_planeOpKindIdx == 3)) {
            m_planeOpKindIdx = 3;
            kindChanged = true;
        }
    } else {
        ImGui::TextDisabled("%s", materializr::tr("(Select a planar face to enable Parallel-to-face.)"));
    }

    // Derived modes - each enabled only when its required selection exists.
    if (m_planeOpHaveTwoPlanes) {
        if (ImGui::RadioButton(materializr::tr("Midplane (between 2 planes/faces)"), m_planeOpKindIdx == 4)) {
            m_planeOpKindIdx = 4; kindChanged = true;
        }
    }
    if (m_planeOpHaveAxis) {
        if (ImGui::RadioButton(materializr::tr("Normal to selected axis/edge"), m_planeOpKindIdx == 5)) {
            m_planeOpKindIdx = 5; kindChanged = true;
        }
    }
    if (m_planeOpHaveCylinder) {
        if (ImGui::RadioButton(materializr::tr("Tangent to selected cylinder"), m_planeOpKindIdx == 6)) {
            m_planeOpKindIdx = 6; kindChanged = true;
        }
        if (ImGui::RadioButton(materializr::tr("Through cylinder axis (longitudinal)"), m_planeOpKindIdx == 7)) {
            m_planeOpKindIdx = 7; kindChanged = true;
        }
    }
    if (!m_planeOpHaveTwoPlanes && !m_planeOpHaveAxis && !m_planeOpHaveCylinder) {
        ImGui::TextDisabled("%s", materializr::tr("(Select 2 planes/faces, an axis/edge, or a cylinder\n for Midplane / Normal-to-axis / Tangent.)"));
    }

    ImGui::Separator();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Offset"));
    // Sync the slider/field with the live preview plane's distance from
    // world origin along its current normal, so the value reflects gizmo
    // drags and rotations rather than only the popup-input history. Skip
    // when the user is actively typing the field (else editing would jump
    // mid-keystroke).
    // Only sync for the standard / parallel modes: the derived modes (4/5/6)
    // measure their offset relative to a computed base position, so reading
    // back the plane's absolute distance-from-origin would fight them.
    if (m_planeOpKindIdx <= 3 && !m_planeOpHasGizmoDelta) {
        auto ids = m_document->getAllPlaneIds();
        if (!ids.empty()) {
            const auto* p = m_document->getPlane(ids.back());
            if (p) {
                const gp_Dir& nd = p->plane.Position().Direction();
                const gp_Pnt& o  = p->plane.Position().Location();
                double along = planeOffsetSign() * (nd.X() * o.X() + nd.Y() * o.Y() + nd.Z() * o.Z());
                if (!ImGui::IsItemActive() &&
                    std::abs(along - m_planeOpOffset) > 1e-4) {
                    m_planeOpOffset = along;
                    materializr::formatLengthDigits(m_planeOpOffsetBuf, sizeof(m_planeOpOffsetBuf), m_planeOpOffset);
                }
            }
        }
    }
    ImGui::Text("%s", materializr::tr("Distance")); ImGui::SameLine();
    if (planeAppearing && !materializr::touchMode()) ImGui::SetKeyboardFocusHere(); // #237
    ImGui::SetNextItemWidth(100);
    bool offsetChanged = false;
    if (materializr::inputNumberText("##planeoffset", m_planeOpOffsetBuf, sizeof(m_planeOpOffsetBuf),
                         0 /* letters allowed: parseLength accepts a typed "2in" */)) {
        double parsed = m_planeOpOffset;
        if (materializr::parseLength(m_planeOpOffsetBuf, parsed) &&
            std::abs(parsed - m_planeOpOffset) > 1e-4) {
            m_planeOpOffset = parsed;
            offsetChanged = true;
        }
    }
    ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());
    // Relative nudges rather than a slider: an offset is a distance you dial
    // in, and dragging a -100..100 slider cannot land on 12.5 mm. Same row the
    // push/pull dialog uses, so the gesture is identical across ops.
    float offsetF = static_cast<float>(m_planeOpOffset);
    if (materializr::lengthStepperRow("planeOffsetStep", &offsetF, /*allowNegative=*/true,
                                -1000.0f, 1000.0f)) {
        m_planeOpOffset = offsetF;
        materializr::formatLengthDigits(m_planeOpOffsetBuf, sizeof(m_planeOpOffsetBuf), m_planeOpOffset);
        offsetChanged = true;
    }
    ImGui::TextDisabled("%s", materializr::tr("Pushes the plane along its normal. Negative for the opposite side."));
    // A vertex is selected: one tap puts the plane through it (the distance
    // would otherwise have to be typed from the point's coordinates).
    if (m_planeOpHavePoint && m_planeOpKindIdx <= 3 &&
        ImGui::Button(materializr::tr("Through selected point"))) {
        double through = m_planeOpOffset;
        bool ok = false;
        if (m_planeOpKindIdx == 3 && m_planeOpHaveFace) {
            // Distance is measured from the face along its normal.
            const gp_Dir n = m_planeOpBaseFace.Axis().Direction();
            const gp_Pnt o = m_planeOpBaseFace.Axis().Location();
            through = (m_planeOpPoint.X() - o.X()) * n.X() +
                      (m_planeOpPoint.Y() - o.Y()) * n.Y() +
                      (m_planeOpPoint.Z() - o.Z()) * n.Z();
            ok = true;
        } else if (m_planeOpKindIdx <= 2) {
            // Distance is from the world origin along the plane's normal.
            auto ids = m_document->getAllPlaneIds();
            if (!ids.empty()) {
                if (const auto* p = m_document->getPlane(ids.back())) {
                    const gp_Dir n = p->plane.Position().Direction();
                    through = planeOffsetSign() * (m_planeOpPoint.X() * n.X() +
                              m_planeOpPoint.Y() * n.Y() + m_planeOpPoint.Z() * n.Z());
                    ok = true;
                }
            }
        }
        if (ok) {
            m_planeOpOffset = through;
            materializr::formatLengthDigits(m_planeOpOffsetBuf, sizeof(m_planeOpOffsetBuf), m_planeOpOffset);
            offsetChanged = true;
        }
    }

    // Gizmo for the preview plane appears automatically (the popup auto-
    // selects the just-pushed plane). W / E switch it from the keyboard; the
    // toggle is the way there without one - touch had no route to Rotate (#201).
    if (m_gizmo) {
        const GizmoMode gm = m_gizmo->getMode();
        if (ImGui::RadioButton(materializr::tr("Move"), gm != GizmoMode::Rotate)) {
            m_gizmo->setMode(GizmoMode::Translate);
            m_selection->setNavigationOnly(false);
        }
        ImGui::SameLine();
        if (ImGui::RadioButton(materializr::tr("Rotate"), gm == GizmoMode::Rotate)) {
            m_gizmo->setMode(GizmoMode::Rotate);
            m_selection->setNavigationOnly(false);
        }
        if (!materializr::touchMode()) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", materializr::tr("(W / E)"));
        }
        // Typed move, in this dialog rather than a second window (#196).
        if (gm != GizmoMode::Rotate && !m_selection->navigationOnly() &&
            m_selection->primaryType() == SelectionType::Plane) {
            ImGui::Spacing();
            ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Move by"));
            renderMoveFields(/*embedded=*/true);
        }
    }

    // Type-an-exact-angle rotation. Applies on top of whatever the popup
    // base orientation + gizmo edits produced; lets the user dial in a
    // precise angle (e.g. 23.5°) that's awkward to land with the snap.
    // Axis labels use Z-up convention (user X = world X, user Y = world Z,
    // user Z = world Y), so picking "Z" rotates around the up axis.
    ImGui::Separator();
    // One ABSOLUTE field per axis: together they describe the plane's total
    // tilt from its chosen alignment, so the fields keep reading what you set
    // and pressing Enter twice cannot double it. Rotation is re-applied after
    // every preview rebuild, so changing the alignment or nudging the offset
    // no longer throws it away.
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Rotate by"));
    const float rotW = materializr::uiW(64.0f);
    auto rotField = [&](const char* id, const char* label, char* buf,
                        std::size_t bufSz) {
        ImGui::SetNextItemWidth(rotW);
        const bool entered = materializr::inputNumberText(id, buf, bufSz,
                                              ImGuiInputTextFlags_CharsDecimal |
                                              ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::Text("%s", label);
        return entered;
    };
    // Touch mode stacks the three: each number pad unfolds under its own well,
    // and a SameLine would hang the next field off the pad's last row.
    const bool rotRow = !materializr::touchMode();
    bool rotEnter = rotField("##planeRotX", "X", m_planeOpRotBufX, sizeof(m_planeOpRotBufX));
    if (rotRow) ImGui::SameLine();
    rotEnter |= rotField("##planeRotY", "Y", m_planeOpRotBufY, sizeof(m_planeOpRotBufY));
    if (rotRow) ImGui::SameLine();
    rotEnter |= rotField("##planeRotZ", "Z", m_planeOpRotBufZ, sizeof(m_planeOpRotBufZ));
    if (rotRow) ImGui::SameLine();
    const bool rotApply = touchui::confirmTap(ImGui::SmallButton(materializr::tr("Apply##planeRotApply")));
    ImGui::SameLine();
    const bool rotReset = ImGui::SmallButton(materializr::tr("Reset##planeRotReset"));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", materializr::tr(
            "Return the plane to its chosen alignment and offset, with no tilt."));

    if (rotReset) {
        m_planeOpHasGizmoDelta = false;
        m_planeOpRotX = m_planeOpRotY = m_planeOpRotZ = 0.0f;
        std::snprintf(m_planeOpRotBufX, sizeof(m_planeOpRotBufX), "0.0");
        std::snprintf(m_planeOpRotBufY, sizeof(m_planeOpRotBufY), "0.0");
        std::snprintf(m_planeOpRotBufZ, sizeof(m_planeOpRotBufZ), "0.0");
        updateConstructionPlane();      // rebuild flat, keeping any image
    } else if (rotApply || rotEnter) {
        float dx = 0.0f, dy = 0.0f, dz = 0.0f;
        materializr::parseFinite(m_planeOpRotBufX, dx);
        materializr::parseFinite(m_planeOpRotBufY, dy);
        materializr::parseFinite(m_planeOpRotBufZ, dz);
        m_planeOpRotX = dx;
        m_planeOpRotY = dy;
        m_planeOpRotZ = dz;
        // Rebuild from the alignment + offset, then re-apply the absolute
        // rotation -- so editing 10 to 15 gives 15 of tilt, not 25.
        updateConstructionPlane();
    }

    ImGui::Separator();
    // A reference image is a construction plane carrying a picture, so it is
    // offered HERE -- which means a traceable photo can sit on any alignment
    // this dialog builds (XY/XZ/YZ, parallel-to-face, midplane, normal-to-axis,
    // tangent) at any offset, not only on the ground plane the old standalone
    // import made. The file is chosen after Apply, when the plane exists.
    if (ImGui::Checkbox(materializr::tr("Add a reference image to this plane"),
                        &m_planeOpWantRefImage)) {
        if (m_planeOpWantRefImage) {
            pickPlaneOpRefImage();      // choose it NOW, so it renders live
        } else if (m_planeOpHasPendingImage) {
            m_planeOpHasPendingImage = false;
            m_planeOpPendingImage = RefImageEntry{};
            const auto ids = m_document ? m_document->getAllPlaneIds()
                                        : std::vector<int>{};
            if (!ids.empty()) m_document->removeRefImage(ids.back());
            m_meshesDirty = true;
        }
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", materializr::tr(
            "Pick a photo or drawing to trace over. It appears on the plane "
            "straight away, so you can set the alignment, offset and real-world "
            "scale with the image in view."));
    if (m_planeOpHasPendingImage && m_document) {
        // Inline, not a second window: the image belongs to the plane being
        // placed, so its size / opacity / calibration live in the same dialog
        // as the alignment and offset that position it.
        const auto ids = m_document->getAllPlaneIds();
        if (!ids.empty()) {
            const int previewPlane = ids.back();
            ImGui::Indent(materializr::uiW(8.0f));
            if (m_planeOpPendingImage.pixW > 0) {
                const double hMM = m_planeOpPendingImage.widthMM *
                                   static_cast<double>(m_planeOpPendingImage.pixH) /
                                   m_planeOpPendingImage.pixW;
                ImGui::TextDisabled("%s", materializr::trFormat("%d x %d px  \xc2\xb7  %s x %s", m_planeOpPendingImage.pixW, m_planeOpPendingImage.pixH, materializr::fmtLength(m_planeOpPendingImage.widthMM), materializr::fmtLength(hMM)).c_str());
            }
            renderRefImageControls(previewPlane);
            // Keep the staged copy in step, so the next preview rebuild
            // re-attaches the CURRENT size/opacity rather than the originals.
            if (const RefImageEntry* live = m_document->getRefImage(previewPlane))
                m_planeOpPendingImage = *live;
            ImGui::Unindent(materializr::uiW(8.0f));
        }
    }
    ImGui::Separator();
    bool applyClicked  = touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0)));
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
    bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    if (kindChanged || offsetChanged) updateConstructionPlane();
    if (applyClicked) {
        commitConstructionPlane();
    } else if (cancelClicked || escPressed) {
        cancelConstructionPlane();
    }

    ImGui::End();
}

void Application::beginRevolve() {
    if (m_revolveActive) return;
    m_revolveSketchId = -1;
    m_revolveAxisId   = -1;
    m_revolveBodyId   = -1;
    m_revolveBodyIds.clear();
    // First-of-kind capture for sketch / axis (popup operates on one of
    // each); collect EVERY body so Rotate Body can multi-rotate them
    // around a single axis. Sweep Sketch only uses the primary body for
    // boolean targeting.
    // ANY entry that names a body - Body / Face / Edge / Vertex - counts
    // its parent body as a rotate target. The user's "ctrl-click two
    // bodies, click Revolve" flow often lands one as Body and the other
    // as Face (depending on where they clicked); treating both as body
    // targets matches the visible selection.
    for (const auto& e : m_selection->getSelection()) {
        if ((e.type == SelectionType::Sketch ||
             e.type == SelectionType::SketchRegion) &&
            e.sketchId >= 0 && m_revolveSketchId < 0) {
            m_revolveSketchId = e.sketchId;
        } else if (e.type == SelectionType::Axis && e.axisId >= 0 &&
                   m_revolveAxisId < 0) {
            m_revolveAxisId = e.axisId;
        } else if (e.bodyId >= 0 &&
                   (e.type == SelectionType::Body ||
                    e.type == SelectionType::Face ||
                    e.type == SelectionType::Edge ||
                    e.type == SelectionType::Vertex)) {
            if (m_revolveBodyId < 0) m_revolveBodyId = e.bodyId;
            bool dup = false;
            for (int bid : m_revolveBodyIds)
                if (bid == e.bodyId) { dup = true; break; }
            if (!dup) m_revolveBodyIds.push_back(e.bodyId);
        }
    }
    // Default the What mode from the selection: a captured sketch profile
    // means the user wants to revolve it (Sweep); bodies-only means rotate
    // in place. Previously this kept its last value (default Rotate Body),
    // so revolving a selected profile silently committed a rotate-snapshot
    // step ("Batched transform") instead of a real, re-editable RevolveOp.
    m_revolveWhatIdx = (m_revolveSketchId >= 0) ? 1 : 0;
    m_revolveSelRev = m_selection->revision();
    // Reset to a neutral start angle every time the popup opens so the
    // user isn't surprised by the last session's value sticking around
    // (and so live preview begins at "no rotation" and tracks the slider
    // outwards from there).
    m_revolveAngle = 0.0f;
    m_revolveActive = true;
    std::snprintf(m_revolveAngleBuf, sizeof(m_revolveAngleBuf), "%.1f",
                  m_revolveAngle);
    if (materializr::isVerbose()) {
        std::fprintf(stderr, "[Revolve] begin: captured %d bodies (primary=%d), "
                             "sketch=%d, axis=%d\n",
                     (int)m_revolveBodyIds.size(), m_revolveBodyId,
                     m_revolveSketchId, m_revolveAxisId);
        for (size_t i = 0; i < m_revolveBodyIds.size(); ++i)
            std::fprintf(stderr, "[Revolve]   body[%zu] = id %d (%s)\n",
                         i, m_revolveBodyIds[i],
                         m_document->getBodyName(m_revolveBodyIds[i]).c_str());
    }
    revolveLiveBegin();
}

void Application::renderRevolvePopup() {
    if (!m_revolveActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(320, 0), ImGuiCond_Appearing);
    // The mode is chosen by the selection (sketch → Lathe, body → Revolve) in
    // beginRevolve(); the window title reflects it. No in-popup mode switch -
    // to change mode you change the selection.
    const bool lathe = (m_revolveWhatIdx == 1);
    // Lathe: the sketch, axis and target body can be picked in either order,
    // including after the popup is open. The popup only captured the selection
    // when it opened, so a body clicked afterwards was ignored (Lathe > Cut with
    // the sketch selected first). Follow later picks; a plain click replaces the
    // selection, so anything the new selection doesn't mention stays as it was.
    // Rotate Body (what 0) is left alone - its bodies are mid-preview.
    if (lathe && m_selection->revision() != m_revolveSelRev) {
        m_revolveSelRev = m_selection->revision();
        std::vector<int> bodies;
        for (const auto& e : m_selection->getSelection()) {
            if ((e.type == SelectionType::Sketch ||
                 e.type == SelectionType::SketchRegion) && e.sketchId >= 0) {
                m_revolveSketchId = e.sketchId;
            } else if (e.type == SelectionType::Axis && e.axisId >= 0) {
                m_revolveAxisId = e.axisId;
            } else if (e.bodyId >= 0 &&
                       (e.type == SelectionType::Body || e.type == SelectionType::Face ||
                        e.type == SelectionType::Edge || e.type == SelectionType::Vertex) &&
                       std::find(bodies.begin(), bodies.end(), e.bodyId) == bodies.end()) {
                bodies.push_back(e.bodyId);
            }
        }
        if (!bodies.empty()) {
            m_revolveBodyIds = bodies;
            m_revolveBodyId = bodies.front();
        }
    }
    materializr::toolDialogBegin(lathe ? "Lathe###RevolvePopup" : "Revolve###RevolvePopup", nullptr,
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    // Selection summary so the popup reflects what the click captured.
    // Both flows want a body shown (Rotate Body operates on it; Sweep
    // boolean modes target it). Sketch only matters in Sweep mode.
    ImGui::Separator();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Selection"));
    const int bodyCount = static_cast<int>(m_revolveBodyIds.size());
    if (bodyCount == 1) {
        ImGui::Text(materializr::tr("• Body: %s (id %d)"),
                    m_document->getBodyName(m_revolveBodyId).c_str(),
                    m_revolveBodyId);
    } else if (bodyCount > 1) {
        ImGui::Text(materializr::tr("• %d bodies - rotate together around the axis"), bodyCount);
    } else {
        ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.35f, 1.0f), "%s", materializr::tr("• Body: none"));
    }
    if (m_revolveWhatIdx == 1) {
        if (m_revolveSketchId >= 0) {
            ImGui::Text(materializr::tr("• Sketch: %s (id %d)"),
                        m_document->getSketchName(m_revolveSketchId).c_str(),
                        m_revolveSketchId);
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.35f, 1.0f), "%s", materializr::tr("• Sketch: none - select one and re-open."));
        }
    }

    // Axis picker - combo box listing every construction axis in the
    // document plus the canonical user-Z-up world axes at the bottom.
    // Solves the "I can't pick the axis I just made" report.
    ImGui::Separator();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Axis"));
    std::vector<int> axisIds = m_document->getAllAxisIds();
    std::string current;
    if (m_revolveAxisId >= 0) {
        current = m_document->getAxisName(m_revolveAxisId) +
                  " (id " + std::to_string(m_revolveAxisId) + ")";
    } else {
        const char* worldLabels[3] = {"World X", "World Y (Z-up depth)", "World Z (Z-up up)"};
        current = worldLabels[std::clamp(m_revolveWorldAxisIdx, 0, 2)];
    }
    if (ImGui::BeginCombo("##revAxisCombo", current.c_str())) {
        for (int aid : axisIds) {
            const auto* a = m_document->getAxis(aid);
            if (!a) continue;
            std::string label = a->name + "  (id " + std::to_string(aid) + ")";
            bool sel = (m_revolveAxisId == aid);
            if (ImGui::Selectable(label.c_str(), sel)) m_revolveAxisId = aid;
        }
        if (!axisIds.empty()) ImGui::Separator();
        // Z-up: the popup's "X / Y / Z" maps to world X / Z / Y so the
        // labels line up with the sketch / move-gizmo conventions
        // elsewhere in the app.
        const char* userLabels[3] = {"X (user)", "Y (user)", "Z (user, floor-up)"};
        for (int i = 0; i < 3; ++i) {
            bool sel = (m_revolveAxisId < 0 && m_revolveWorldAxisIdx == i);
            if (ImGui::Selectable(userLabels[i], sel)) {
                m_revolveAxisId = -1;
                m_revolveWorldAxisIdx = i;
            }
        }
        ImGui::EndCombo();
    }

    ImGui::Separator();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Angle"));
    ImGui::SetNextItemWidth(100);
    bool angleChanged = false;
    if (materializr::inputNumberText("##revAng", m_revolveAngleBuf, sizeof(m_revolveAngleBuf),
                         ImGuiInputTextFlags_CharsDecimal)) {
        { float a = m_revolveAngle;
          if (materializr::parseFinite(m_revolveAngleBuf, a)) m_revolveAngle = a; }
        angleChanged = true;
    }
    ImGui::SameLine(); ImGui::Text("°");
    if (ImGui::SliderFloat("##revAngSld", &m_revolveAngle,
                            (m_revolveWhatIdx == 0 ? -360.0f : 0.1f),
                            360.0f, "%.1f°")) {
        std::snprintf(m_revolveAngleBuf, sizeof(m_revolveAngleBuf),
                      "%.1f", m_revolveAngle);
        angleChanged = true;
    }
    // Live preview: every angle change in Rotate Body mode applies a
    // fresh-from-snapshot rotation so the user sees the result without
    // having to Apply. Threshold guards against float jitter triggering a
    // pointless rebuild every frame the slider's parked.
    // (Per-drag-frame tracing of angle changes lives behind --verbose: an
    // always-on stderr flush per slider tick is measurable drag cost.)
    if (materializr::isVerbose() && angleChanged && m_revolveWhatIdx == 0) {
        std::fprintf(stderr, "[Revolve] angle changed to %.2f  liveActive=%d "
                             "lastApplied=%.2f  bodies=%zu\n",
                     m_revolveAngle,
                     int(m_revolveLiveActive),
                     m_revolveLastAppliedAngle,
                     m_revolveBodyIds.size());
    }
    if (m_revolveWhatIdx == 0 && m_revolveLiveActive &&
        std::abs(m_revolveAngle - m_revolveLastAppliedAngle) > 0.05f) {
        revolveLiveApply(m_revolveAngle);
    }

    // Boolean mode applies only to Sweep Sketch - Rotate Body is always
    // an in-place transform, no mode choice.
    if (m_revolveWhatIdx == 1) {
        ImGui::Separator();
        ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Mode"));
        const char* modes[] = {materializr::tr("New Body"), materializr::tr("Union"),
                               materializr::tr("Cut"), materializr::tr("Intersect")};
        for (int i = 0; i < 4; ++i) {
            if (i > 0) ImGui::SameLine();
            if (ImGui::RadioButton(modes[i], m_revolveModeIdx == i))
                m_revolveModeIdx = i;
        }
        if (m_revolveModeIdx != 0 && m_revolveBodyId < 0) {
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.35f, 1.0f), "%s", materializr::tr("Boolean modes need a target body in the selection."));
        }
    }

    // Apply-enabled validation depends on the chosen What. Whatever is missing
    // is SAID, in red above the buttons: a dead Apply with no reason (or one
    // that closed the popup and did nothing) reads as a bug.
    const char* blocker = nullptr;
    if (m_revolveWhatIdx == 0) {
        if (m_revolveBodyIds.empty())
            blocker = materializr::tr("Select the body (or bodies) to rotate first.");
    } else if (m_revolveSketchId < 0) {
        blocker = materializr::tr("Select the sketch to revolve first.");
    } else if (auto sk = m_document->getSketch(m_revolveSketchId);
               !sk || sk->buildRegions().empty()) {
        blocker = materializr::tr("This sketch has no closed contour to revolve - "
                                  "close its open ends first.");
        flagOpenEnds(m_revolveSketchId, 0.5);   // refreshed every frame the popup is up
    } else if (m_revolveModeIdx != 0 && m_revolveBodyId < 0) {
        blocker = materializr::tr("Select the target body together with the sketch "
                                  "to use Union, Subtract or Intersect.");
    }
    const bool canApply = blocker == nullptr;

    ImGui::Separator();
    if (blocker)
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "%s", blocker);
    ImGui::BeginDisabled(!canApply);
    bool applyClicked  = touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(130, 0)));
    ImGui::EndDisabled();
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(130, 0));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancelClicked = true;

    if (applyClicked && canApply) {
        // Restore original first so TransformOp::execute can capture the
        // pre-rotation state as its previousShape. Without this the real
        // op would compute "previous = already-rotated", and undo would
        // bring us back to the live-preview state instead of true origin.
        revolveLiveRestore();
        if (applyRevolve()) {
            m_revolveActive = false;
        } else {
            // Said, not swallowed - and the popup stays up so the settings
            // can be fixed instead of re-entered.
            showToast(m_revolveWhatIdx == 0
                ? materializr::tr("Nothing could be rotated - bodies placed by a mate are skipped.")
                : materializr::tr("The Lathe couldn't be built from this profile. "
                                  "Check that it doesn't cross the axis."), 6.0);
            revolveLiveBegin();
        }
    } else if (cancelClicked) {
        revolveLiveRestore();
        m_revolveActive = false;
    }

    ImGui::End();
}


// ─── Lay Flat on Plane ──────────────────────────────────────────────────────
// The align target list: three world planes, then every construction plane.
// Index space matches m_alignPlaneIdx.
static void alignTargetAxes(const Document* doc, int idx,
                            gp_Pnt& o, gp_Dir& n, gp_Dir& u, gp_Dir& v) {
    switch (idx) {
        case 0: o = gp_Pnt(0,0,0); n = gp_Dir(0,1,0); u = gp_Dir(1,0,0); break; // Ground (user XY)
        case 1: o = gp_Pnt(0,0,0); n = gp_Dir(0,0,1); u = gp_Dir(1,0,0); break; // user XZ
        case 2: o = gp_Pnt(0,0,0); n = gp_Dir(1,0,0); u = gp_Dir(0,1,0); break; // YZ
        default: {
            o = gp_Pnt(0,0,0); n = gp_Dir(0,1,0); u = gp_Dir(1,0,0);
            if (!doc) break;
            const std::vector<int> ids = doc->getAllPlaneIds();
            const int k = idx - 3;
            if (k >= 0 && k < static_cast<int>(ids.size())) {
                if (const auto* pe = doc->getPlane(ids[k])) {
                    const gp_Ax3& ax = pe->plane.Position();
                    o = ax.Location(); n = ax.Direction(); u = ax.XDirection();
                }
            }
            break;
        }
    }
    v = n.Crossed(u);
}

void Application::beginAlignSketchToPlane(int sketchId) {
    if (!m_document || sketchId < 0) return;
    auto sk = m_document->getSketch(sketchId);
    if (!sk) return;
    m_alignBodyId = -1;
    m_alignFace.Nullify(); m_alignSnapshot.Nullify();
    m_alignSketchId = sketchId;
    m_alignSketchPlaneBefore = sk->getPlane();
    m_alignPlaneIdx = 0;
    m_alignOffset = 0.0f; m_alignFlip = false;
    m_alignSetPos = false; m_alignU = 0.0f; m_alignV = 0.0f;
    std::snprintf(m_alignOffsetBuf, sizeof(m_alignOffsetBuf), "0.00");
    std::snprintf(m_alignUBuf, sizeof(m_alignUBuf), "0.00");
    std::snprintf(m_alignVBuf, sizeof(m_alignVBuf), "0.00");
    m_alignActive = true;
    applyAlignPreview();
}

void Application::beginAlignFaceToPlane(int bodyId, const TopoDS_Shape& face) {
    if (!m_document || bodyId < 0 || face.IsNull() ||
        face.ShapeType() != TopAbs_FACE) return;
    const TopoDS_Shape body = m_document->getBody(bodyId);
    if (body.IsNull()) return;
    m_alignSketchId = -1;
    m_alignBodyId = bodyId;
    m_alignFace = face;
    m_alignSnapshot = body;
    m_alignPlaneIdx = 0;
    m_alignOffset = 0.0f; m_alignFlip = false;
    m_alignSetPos = false; m_alignU = 0.0f; m_alignV = 0.0f;
    std::snprintf(m_alignOffsetBuf, sizeof(m_alignOffsetBuf), "0.00");
    std::snprintf(m_alignUBuf, sizeof(m_alignUBuf), "0.00");
    std::snprintf(m_alignVBuf, sizeof(m_alignVBuf), "0.00");
    m_alignActive = true;
    applyAlignPreview();
}

// The whole computation. Face normal comes from BRepGProp_Face -- the surface
// parameterisation with orientation applied -- NEVER from the plane's stored
// axis, which can be anti-parallel to the real normal (five faces on one
// measured part; see the face-normal fix).
bool Application::computeAlignTransform(gp_Trsf& rotOut, gp_Trsf& moveOut,
                                        gp_Pnt& centerOut, bool& needRot,
                                        bool& needMove) {
    needRot = needMove = false;
    gp_Pnt c; gp_Dir nFace;
    if (m_alignSketchId >= 0) {
        // Sketch: anchor on the drawn content's centroid (the plane origin
        // can sit far from the geometry) and use the plane normal. Lay flat
        // for a sketch means drawing side up: its normal maps to +m, so the
        // sketch lies ON the target, ready to draw on / extrude from.
        auto sk = m_document ? m_document->getSketch(m_alignSketchId) : nullptr;
        if (!sk) return false;
        const gp_Ax3& ax = m_alignSketchPlaneBefore.Position();
        double cu = 0, cv = 0; int np = 0;
        for (const auto& pt : sk->getPoints()) { cu += pt.pos.x; cv += pt.pos.y; ++np; }
        if (np > 0) { cu /= np; cv /= np; }
        c = gp_Pnt(ax.Location().X() + cu*ax.XDirection().X() + cv*ax.YDirection().X(),
                   ax.Location().Y() + cu*ax.XDirection().Y() + cv*ax.YDirection().Y(),
                   ax.Location().Z() + cu*ax.XDirection().Z() + cv*ax.YDirection().Z());
        nFace = ax.Direction().Reversed();   // shared math then maps it to +m
        centerOut = c;
    } else
    {
    if (m_alignFace.IsNull() || m_alignSnapshot.IsNull()) return false;
    const TopoDS_Face f = TopoDS::Face(m_alignFace);
    try {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(f, g);
        c = g.CentreOfMass();
        BRepGProp_Face gf(f);
        Standard_Real u0,u1,v0,v1; gf.Bounds(u0,u1,v0,v1);
        gp_Pnt dummy; gp_Vec nv;
        gf.Normal(0.5*(u0+u1), 0.5*(v0+v1), dummy, nv);
        if (nv.Magnitude() < 1e-12) return false;
        nFace = gp_Dir(nv);
    } catch (...) { return false; }
    centerOut = c;
    }

    gp_Pnt o; gp_Dir m, u, v;
    alignTargetAxes(m_document ? &*m_document : nullptr, m_alignPlaneIdx, o, m, u, v);
    if (m_alignFlip) m.Reverse();

    // face pressed against the plane: outward normal maps to -m
    const gp_Dir want = m.Reversed();
    const double ang = nFace.Angle(want);
    if (ang > 1e-9) {
        gp_Dir axis;
        if (ang > M_PI - 1e-6) {
            // antiparallel: any direction perpendicular to the normal works
            axis = (std::fabs(nFace.Dot(u)) < 0.9) ? gp_Dir(nFace.Crossed(u))
                                                   : gp_Dir(nFace.Crossed(v));
        } else {
            axis = gp_Dir(nFace.Crossed(want));
        }
        rotOut.SetRotation(gp_Ax1(c, axis), ang);   // about the face centre
        needRot = true;
    }
    // centroid is unmoved by the rotation-about-centre; place it
    const gp_Vec w(o, c);
    const double curU = w.Dot(gp_Vec(u)), curV = w.Dot(gp_Vec(v));
    const double tu = m_alignSetPos ? (double)m_alignU : curU;
    const double tv = m_alignSetPos ? (double)m_alignV : curV;
    const gp_Pnt target(o.X() + tu*u.X() + tv*v.X() + (double)m_alignOffset*m.X(),
                        o.Y() + tu*u.Y() + tv*v.Y() + (double)m_alignOffset*m.Y(),
                        o.Z() + tu*u.Z() + tv*v.Z() + (double)m_alignOffset*m.Z());
    const gp_Vec T(c, target);
    if (T.Magnitude() > 1e-9) {
        moveOut.SetTranslation(T);
        needMove = true;
    }
    return needRot || needMove;
}

void Application::applyAlignPreview() {
    if (!m_alignActive || !m_document) return;
    // Marked by id, not diffed: this runs again on every value edit while the
    // popup is open, and it moves exactly one known body (the sketch branch
    // moves no body at all), so a whole-document snapshot per edit would cost
    // more than the move it is tracking.
    if (m_alignSketchId >= 0) {
        auto sk = m_document->getSketch(m_alignSketchId);
        if (!sk) return;
        gp_Trsf R, T; gp_Pnt c; bool nr, nm;
        if (!computeAlignTransform(R, T, c, nr, nm)) {
            sk->setPlane(m_alignSketchPlaneBefore);
        } else {
            gp_Trsf full;
            if (nr && nm) full = T * R; else if (nr) full = R; else full = T;
            gp_Pln next = m_alignSketchPlaneBefore;
            next.Transform(full);
            sk->setPlane(next);
        }
        return;
    }
    if (m_alignBodyId < 0) return;
    gp_Trsf R, T; gp_Pnt c; bool nr, nm;
    if (!computeAlignTransform(R, T, c, nr, nm)) {
        m_document->updateBody(m_alignBodyId, m_alignSnapshot);
        markBodyDirty(m_alignBodyId);
        return;
    }
    gp_Trsf full;
    if (nr && nm) full = T * R;
    else if (nr)  full = R;
    else          full = T;
    try {
        const TopoDS_Shape moved =
            BRepBuilderAPI_Transform(m_alignSnapshot, full, Standard_True).Shape();
        if (!moved.IsNull()) {
            m_document->updateBody(m_alignBodyId, moved);
            markBodyDirty(m_alignBodyId);
        }
    } catch (...) {}
}

void Application::cancelAlignFace() {
    // The scope lives inside the null check, like every use below it: it
    // takes a Document reference, so constructing it first would dereference
    // the very pointer this function is careful about.
    if (m_document) {
        auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
        if (m_alignBodyId >= 0 && !m_alignSnapshot.IsNull())
            m_document->updateBody(m_alignBodyId, m_alignSnapshot);
        if (m_alignSketchId >= 0)
            if (auto sk = m_document->getSketch(m_alignSketchId))
                sk->setPlane(m_alignSketchPlaneBefore);
    }
    m_alignSketchId = -1;
    m_alignActive = false;
    m_alignFace.Nullify(); m_alignSnapshot.Nullify();
}

void Application::renderAlignFacePopup() {
    if (!m_alignActive) return;
    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(360, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Lay Flat on Plane", nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    bool changed = false;

    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Target plane"));
    std::vector<std::string> names = {"Ground (XY)", "XZ plane", "YZ plane"};
    if (m_document)
        for (int pid : m_document->getAllPlaneIds())
            names.push_back(m_document->getPlaneName(pid));
    if (m_alignPlaneIdx >= static_cast<int>(names.size())) m_alignPlaneIdx = 0;
    if (ImGui::BeginCombo("##alignPlane", names[m_alignPlaneIdx].c_str())) {
        for (int i = 0; i < static_cast<int>(names.size()); ++i) {
            const bool sel = (m_alignPlaneIdx == i);
            if (ImGui::Selectable(names[i].c_str(), sel)) { m_alignPlaneIdx = i; changed = true; }
        }
        ImGui::EndCombo();
    }
    if (ImGui::Checkbox(materializr::tr("Flip side"), &m_alignFlip)) changed = true;
    ImGui::SameLine();
    ImGui::TextDisabled("%s", materializr::tr("(body on the other side of the plane)"));

    ImGui::Separator();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Offset from plane"));
    ImGui::SetNextItemWidth(100);
    if (materializr::inputNumberText("##alignOff", m_alignOffsetBuf, sizeof(m_alignOffsetBuf),
                         0 /* letters allowed: parseLength accepts a typed "2in" */)) {
        float a = m_alignOffset;
        if (materializr::parseLength(m_alignOffsetBuf, a)) m_alignOffset = a;
        changed = true;
    }
    ImGui::SameLine(); ImGui::Text("%s", materializr::unitSuffix());

    ImGui::Separator();
    if (ImGui::Checkbox(materializr::tr("Set position on plane"), &m_alignSetPos)) {
        if (m_alignSetPos) {
            // seed with the CURRENT projected position so ticking the box
            // doesn't jump the body
            gp_Pnt o; gp_Dir n, u, v;
            alignTargetAxes(m_document ? &*m_document : nullptr, m_alignPlaneIdx, o, n, u, v);
            gp_Trsf R, T; gp_Pnt c; bool nr, nm;
            if (computeAlignTransform(R, T, c, nr, nm)) {
                const gp_Vec w(o, c);
                m_alignU = (float)w.Dot(gp_Vec(u));
                m_alignV = (float)w.Dot(gp_Vec(v));
                materializr::formatLengthDigits(m_alignUBuf, sizeof(m_alignUBuf), m_alignU);
                materializr::formatLengthDigits(m_alignVBuf, sizeof(m_alignVBuf), m_alignV);
            }
        }
        changed = true;
    }
    if (m_alignSetPos) {
        ImGui::TextDisabled("%s", materializr::tr("Face centre, along the plane's own axes"));
        ImGui::SetNextItemWidth(90);
        if (materializr::inputNumberText("U##alignU", m_alignUBuf, sizeof(m_alignUBuf),
                             0 /* letters allowed: parseLength accepts a typed "2in" */)) {
            float a = m_alignU;
            if (materializr::parseLength(m_alignUBuf, a)) m_alignU = a;
            changed = true;
        }
        if (!materializr::touchMode()) ImGui::SameLine();   // touch: stacked, like the axis origin
        ImGui::SetNextItemWidth(90);
        if (materializr::inputNumberText("V##alignV", m_alignVBuf, sizeof(m_alignVBuf),
                             0 /* letters allowed: parseLength accepts a typed "2in" */)) {
            float a = m_alignV;
            if (materializr::parseLength(m_alignVBuf, a)) m_alignV = a;
            changed = true;
        }
    }
    if (changed) applyAlignPreview();

    ImGui::Separator();
    const bool applyClicked  = touchui::confirmTap(ImGui::Button(materializr::btnConfirm(), materializr::uiSz(150, 0)));
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::btnCancel(), materializr::uiSz(150, 0));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancelClicked = true;

    if (applyClicked && m_alignSketchId >= 0) {
        auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
        gp_Trsf R, T; gp_Pnt c; bool nr, nm;
        const bool any = computeAlignTransform(R, T, c, nr, nm);
        if (auto sk = m_document->getSketch(m_alignSketchId))
            sk->setPlane(m_alignSketchPlaneBefore);   // op re-applies from clean
        if (any && m_history) {
            gp_Trsf full;
            if (nr && nm) full = T * R; else if (nr) full = R; else full = T;
            auto op = std::make_unique<SketchTransformOp>();
            op->setSketch(m_alignSketchId);
            op->setTransform(full);
            materializr::addHostedFollowers(*op, sketchBodyLinks(), *m_history, *m_document, m_alignSketchId);
            if (m_history->pushOperation(std::move(op), *m_document))
                cascadeFromSketchEdit(m_alignSketchId);   // what was built from it follows
            markDirty();
        }
        m_alignSketchId = -1;
        m_alignActive = false;
    } else if (applyClicked) {
        auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
        // Restore the snapshot, then commit through the ordinary op path so
        // undo / reload capture everything (a rotate then a move, matching
        // what the preview showed).
        gp_Trsf R, T; gp_Pnt c; bool nr, nm;
        const bool any = computeAlignTransform(R, T, c, nr, nm);
        m_document->updateBody(m_alignBodyId, m_alignSnapshot);
        if (any && m_history) {
            if (nr) {
                const gp_Quaternion q = R.GetRotation();
                gp_Vec axis; Standard_Real ang = 0.0;
                q.GetVectorAndAngle(axis, ang);
                if (axis.Magnitude() > 1e-12 && std::fabs(ang) > 1e-9) {
                    auto op = std::make_unique<TransformOp>();
                    op->setBodyId(m_alignBodyId);
                    op->setType(TransformType::Rotate);
                    op->setRotation(axis.X(), axis.Y(), axis.Z(),
                                    ang * 180.0 / M_PI);
                    op->setCenter(c.X(), c.Y(), c.Z());
                    m_history->pushOperation(std::move(op), *m_document);
                }
            }
            if (nm) {
                const gp_XYZ t = T.TranslationPart();
                auto op = std::make_unique<TransformOp>();
                op->setBodyId(m_alignBodyId);
                op->setType(TransformType::Translate);
                op->setTranslation(t.X(), t.Y(), t.Z());
                m_history->pushOperation(std::move(op), *m_document);
            }
            markDirty();
        }
        m_alignActive = false;
        m_alignFace.Nullify(); m_alignSnapshot.Nullify();
    } else if (cancelClicked) {
        cancelAlignFace();
    }
    ImGui::End();
}

// ─── Rotate Plane About Axis popup ─────────────────────────────────────────
// Tilts / hinges an existing construction plane about a chosen line by a
// typed angle, with live preview. Hinge candidates + the snapshot are seeded
// by beginRotatePlaneAboutAxis(); this just drives the UI. Writes through
// Document::setPlane (no history op - matches the plane gizmo). Apply leaves
// the current pose; Cancel / Escape restores the snapshot.
void Application::renderRotatePlaneAboutAxisPopup() {
    if (!m_rotPlaneActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(340, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Rotate Plane About Axis", nullptr,
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    if (m_document && m_rotPlaneId >= 0) {
        ImGui::Text(materializr::tr("Plane: %s"), m_document->getPlaneName(m_rotPlaneId).c_str());
    }

    // Hinge picker - the lines computed at open time.
    ImGui::Separator();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Hinge"));
    const char* curLabel =
        (m_rotPlaneHingeIdx >= 0 &&
         m_rotPlaneHingeIdx < static_cast<int>(m_rotPlaneHingeLabels.size()))
            ? m_rotPlaneHingeLabels[m_rotPlaneHingeIdx].c_str()
            : "(none)";
    if (ImGui::BeginCombo("##rotPlaneHinge", curLabel)) {
        for (int i = 0; i < static_cast<int>(m_rotPlaneHingeLabels.size()); ++i) {
            bool sel = (m_rotPlaneHingeIdx == i);
            if (ImGui::Selectable(m_rotPlaneHingeLabels[i].c_str(), sel)) {
                m_rotPlaneHingeIdx = i;
                applyRotatePlanePreview();   // re-preview about the new hinge
            }
        }
        ImGui::EndCombo();
    }

    // Angle - typed entry + slider, both live-preview on change.
    ImGui::Separator();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Angle"));
    ImGui::SetNextItemWidth(100);
    bool angleChanged = false;
    if (materializr::inputNumberText("##rotPlaneAng", m_rotPlaneAngleBuf, sizeof(m_rotPlaneAngleBuf),
                         ImGuiInputTextFlags_CharsDecimal)) {
        { float a = m_rotPlaneAngle;
          if (materializr::parseFinite(m_rotPlaneAngleBuf, a)) m_rotPlaneAngle = a; }
        angleChanged = true;
    }
    ImGui::SameLine(); ImGui::Text("°");
    if (ImGui::SliderFloat("##rotPlaneAngSld", &m_rotPlaneAngle, -180.0f, 180.0f, "%.1f°")) {
        std::snprintf(m_rotPlaneAngleBuf, sizeof(m_rotPlaneAngleBuf), "%.1f", m_rotPlaneAngle);
        angleChanged = true;
    }
    if (angleChanged) applyRotatePlanePreview();

    ImGui::Separator();
    bool applyClicked  = touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(150, 0)));
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(150, 0));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancelClicked = true;

    if (applyClicked) {
        // Make sure the final pose is in the document, then record an
        // undoable PlaneTransformOp (before = snapshot, after = current) so
        // Ctrl+Z reverts the rotation. Skip the push for a no-op (angle 0 /
        // unchanged) so we don't litter history with empty steps.
        applyRotatePlanePreview();
        // Same ordering trap as the plane gizmo: a plane still previewed by the
        // Construction Plane popup is in the document and therefore rotatable,
        // but its creation op is not in history yet. Recording the rotation
        // first yields rotate-then-create, which on reload replays the rotation
        // and then resets the plane to its birth pose.
        if (m_planeOpActive) {
            std::fprintf(stderr,
                "[Plane] rotated a plane still previewed by the popup - committing "
                "its creation first so history stays in order.\n");
            commitConstructionPlane();
        }
        const auto* pe = (m_document && m_rotPlaneId >= 0)
                             ? m_document->getPlane(m_rotPlaneId) : nullptr;
        if (m_history && pe && std::abs(m_rotPlaneAngle) > 1e-4f) {
            std::vector<PlaneTransformOp::Entry> entries{
                {m_rotPlaneId, m_rotPlaneOriginal, pe->plane}};
            m_history->pushExecuted(
                std::make_unique<PlaneTransformOp>("Rotate Plane", std::move(entries)));
        }
        markDirty();
        m_rotPlaneActive = false;
        m_rotPlaneId = -1;
        m_rotPlaneHinges.clear();
        m_rotPlaneHingeLabels.clear();
    } else if (cancelClicked) {
        cancelRotatePlaneAboutAxis();
    }

    ImGui::End();
}

// ─── Revolve live-preview helpers (Rotate Body mode) ───────────────────────

void Application::revolveLiveBegin() {
    if (m_revolveLiveActive) {
        std::fprintf(stderr, "[Revolve] revolveLiveBegin: ALREADY ACTIVE - "
                             "stale state from a previous popup? Force-restore "
                             "and rebegin to clear it.\n");
        revolveLiveRestore();
    }
    if (m_revolveWhatIdx != 0) {
        if (materializr::isVerbose())
            std::fprintf(stderr, "[Revolve] revolveLiveBegin: skipped - what=%d\n",
                         m_revolveWhatIdx);
        return;
    }
    if (m_revolveBodyIds.empty()) {
        if (materializr::isVerbose())
            std::fprintf(stderr, "[Revolve] revolveLiveBegin: skipped - no bodies\n");
        return;
    }
    m_revolveOrigBodyId = m_revolveBodyId;
    m_revolveLastAppliedAngle = m_revolveAngle;
    m_revolveLiveActive = true;
    if (materializr::isVerbose())
        std::fprintf(stderr, "[Revolve] revolveLiveBegin: ACTIVATED  bodies=%zu  "
                             "seed lastAppliedAngle=%.2f\n",
                     m_revolveBodyIds.size(), m_revolveLastAppliedAngle);
}

void Application::revolveLiveApply(float angle) {
    // GPU-matrix preview path: we no longer need m_revolveOrigBodyId or
    // m_revolveOrigShape - those were guards from the old single-body
    // geometric-rebuild preview that updateBody'd into the document. The
    // current path just sets a model-matrix uniform per slot, so the only
    // precondition is "we have bodies to preview and we've called Begin".
    if (!m_revolveLiveActive) return;
    if (m_revolveBodyIds.empty()) return;
    // Resolve the axis once per call - the user might have switched
    // between Construction Axis and a canonical world axis mid-preview.
    gp_Pnt axisOrigin(0, 0, 0);
    gp_Dir axisDir(0, 0, 1);
    if (m_revolveAxisId >= 0) {
        const auto* a = m_document->getAxis(m_revolveAxisId);
        if (a) { axisOrigin = a->origin; axisDir = a->direction; }
    } else {
        switch (m_revolveWorldAxisIdx) {
            case 0: axisDir = gp_Dir(1, 0, 0); break;
            case 1: axisDir = gp_Dir(0, 0, 1); break;
            case 2: axisDir = gp_Dir(0, 1, 0); break;
        }
    }

    // GPU-only preview: build a model matrix for the rotation and push it
    // to the renderer's slot for this body. No geometry rebuild, no
    // re-tessellation, no edge re-sampling - orders of magnitude cheaper
    // than the previous BRepBuilderAPI_Transform + updateBody path on
    // complex bodies (the live-edit lag the user reported). Apply() will
    // do the real geometric transform once through TransformOp.
    glm::vec3 pivot((float)axisOrigin.X(), (float)axisOrigin.Y(),
                    (float)axisOrigin.Z());
    glm::vec3 axis((float)axisDir.X(), (float)axisDir.Y(), (float)axisDir.Z());
    glm::mat4 m(1.0f);
    m = glm::translate(m, pivot);
    m = glm::rotate(m, glm::radians(angle), axis);
    m = glm::translate(m, -pivot);
    // Apply to every body in the multi-selection. Each body's mesh slot
    // gets the same model matrix so they all rotate as a rigid group
    // around the chosen axis - the natural reading of "revolve these
    // around the axis together".
    int hits = 0, misses = 0;
    for (int bid : m_revolveBodyIds) {
        bool found = false;
        if (m_shapeRenderer) {
            int slot = m_shapeRenderer->findSlotByBody(bid);
            if (slot >= 0) { m_shapeRenderer->setModelMatrix(slot, m); found = true; }
        }
        if (m_edgeRenderer) {
            int slot = m_edgeRenderer->findSlotByBody(bid);
            if (slot >= 0) m_edgeRenderer->setModelMatrix(slot, m);
        }
        if (found) ++hits; else ++misses;
    }
    // Per-drag-frame trace - --verbose only (stderr flush per slider tick).
    if (materializr::isVerbose())
        std::fprintf(stderr, "[Revolve] live-apply: angle=%.2f hits=%d misses=%d  "
                             "axis dir=(%.3f,%.3f,%.3f) origin=(%.2f,%.2f,%.2f)\n",
                     angle, hits, misses,
                     axisDir.X(), axisDir.Y(), axisDir.Z(),
                     axisOrigin.X(), axisOrigin.Y(), axisOrigin.Z());
    m_revolveLastAppliedAngle = angle;
}

void Application::revolveLiveRestore() {
    if (!m_revolveLiveActive) return;
    // Reset every previewed body's model matrix to identity. Geometry
    // never changed, so this is the only step needed - slots stay,
    // meshes stay, just the transform uniform goes back to identity.
    glm::mat4 id(1.0f);
    for (int bid : m_revolveBodyIds) {
        if (m_shapeRenderer) {
            int slot = m_shapeRenderer->findSlotByBody(bid);
            if (slot >= 0) m_shapeRenderer->setModelMatrix(slot, id);
        }
        if (m_edgeRenderer) {
            int slot = m_edgeRenderer->findSlotByBody(bid);
            if (slot >= 0) m_edgeRenderer->setModelMatrix(slot, id);
        }
    }
    m_revolveOrigShape.Nullify();
    m_revolveOrigBodyId = -1;
    m_revolveLastAppliedAngle = 0.0f;
    m_revolveLiveActive = false;
}

bool Application::applyRevolve() {
    if (!m_history || !m_document) return false;
    auto trackBodies = trackBodyChanges(); // re-tessellate only what changes

    // Resolve the axis once - both flows use the same picker.
    gp_Pnt axisOrigin(0, 0, 0);
    gp_Dir axisDir(0, 0, 1);
    if (m_revolveAxisId >= 0) {
        const auto* a = m_document->getAxis(m_revolveAxisId);
        if (a) {
            axisOrigin = a->origin;
            axisDir = a->direction;
        }
    } else {
        switch (m_revolveWorldAxisIdx) {
            case 0: axisDir = gp_Dir(1, 0, 0); break;
            case 1: axisDir = gp_Dir(0, 0, -1); break; // user Y = world -Z
            case 2: axisDir = gp_Dir(0, 1, 0); break; // user Z = world Y up
        }
    }

    if (m_revolveWhatIdx == 0) {
        if (m_revolveBodyIds.empty()) {
            std::fprintf(stderr, "[Revolve] apply skipped: no bodies captured\n");
            return false;
        }
        // Bundle all bodies' rotations into one ReplayOp so the user undoes
        // the entire revolve in a single Ctrl+Z. Snapshot each body before
        // applying the transform, run the transform directly via OCCT
        // (skipping per-body TransformOp ops), snapshot the new shape, then
        // wrap before/after into a single ReplayOp the history pushes
        // executed. The single op is enough - multi-body undo replays all
        // bodies' before-states at once.
        gp_Trsf trsf;
        trsf.SetRotation(gp_Ax1(axisOrigin, axisDir),
                         static_cast<double>(m_revolveAngle) * M_PI / 180.0);

        ReplayOp::BodyState before;
        ReplayOp::BodyState after;
        int rotated = 0;
        for (int bid : m_revolveBodyIds) {
            // Same mate-placed guard the typed Rotate path relies on, for the
            // same reason: skip a mate-placed body here rather than let the
            // solve that follows this op's pushExecuted snap it back.
            if (!m_document->isReplaying() &&
                materializr::bodyIsMatePlaced(*m_document, bid)) continue;
            TopoDS_Shape src;
            try { src = m_document->getBody(bid); } catch (...) { continue; }
            if (src.IsNull()) continue;
            before.push_back({bid, src});
            try {
                BRepBuilderAPI_Transform xf(src, trsf, /*copy=*/true);
                xf.Build();
                if (!xf.IsDone() || xf.Shape().IsNull()) {
                    // Roll the before-entry off - couldn't transform this
                    // body, don't pretend we did.
                    before.pop_back();
                    std::fprintf(stderr, "[Revolve]   body %d: transform FAILED\n",
                                 bid);
                    continue;
                }
                m_document->updateBody(bid, xf.Shape());
                after.push_back({bid, xf.Shape()});
                ++rotated;
            } catch (...) {
                before.pop_back();
                std::fprintf(stderr, "[Revolve]   body %d: THREW\n", bid);
            }
        }

        if (rotated > 0) {
            char buf[96];
            std::snprintf(buf, sizeof(buf),
                          "Revolve %d bodies by %.1f\xC2\xB0", rotated,
                          m_revolveAngle);
            auto op = std::make_unique<ReplayOp>("revolve_rotate",
                                                  "Revolve",
                                                  buf,
                                                  std::move(before),
                                                  std::move(after),
                                                  /*fromReload=*/false);
            // pushExecuted: state's already been applied directly to the
            // document above; we just want history to know it happened so
            // Ctrl+Z can roll it back via the captured before-state.
            m_history->pushExecuted(std::move(op), *m_document);
            m_meshesDirty = true;
            if (materializr::isVerbose())
                std::fprintf(stderr, "[Revolve] applied: %.1f° dir(%.3f,%.3f,%.3f) "
                                     "origin(%.2f,%.2f,%.2f) over %d bodies "
                                     "(single ReplayOp)\n",
                             m_revolveAngle, axisDir.X(), axisDir.Y(), axisDir.Z(),
                             axisOrigin.X(), axisOrigin.Y(), axisOrigin.Z(),
                             rotated);
        }
        return rotated > 0;
    }

    // Sweep Sketch path - original RevolveOp flow.
    if (m_revolveSketchId < 0) return false;
    auto sk = m_document->getSketch(m_revolveSketchId);
    if (!sk) return false;
    // Every solid region of the sketch, not just the biggest: two separate
    // closed contours lathe together (see RevolveOp::profileFromSketch).
    const TopoDS_Shape profile = RevolveOp::profileFromSketch(*sk);
    if (profile.IsNull()) {
        std::fprintf(stderr, "[Revolve] sketch has no closed region to revolve\n");
        return false;
    }

    auto op = std::make_unique<RevolveOp>();
    op->setProfile(profile);
    op->setSketchSource(m_revolveSketchId); // for reload profile re-derivation
    op->setAxis(gp_Ax1(axisOrigin, axisDir));
    op->setAngle(static_cast<double>(m_revolveAngle));
    RevolveMode mode = RevolveMode::NewBody;
    switch (m_revolveModeIdx) {
        case 0: mode = RevolveMode::NewBody;   break;
        case 1: mode = RevolveMode::Union;     break;
        case 2: mode = RevolveMode::Subtract;  break;
        case 3: mode = RevolveMode::Intersect; break;
    }
    op->setMode(mode);
    if (mode != RevolveMode::NewBody) op->setTargetBody(m_revolveBodyId);

    if (m_history->pushOperation(std::move(op), *m_document)) {
        std::fprintf(stdout, "[Revolve] sweep-sketch applied: angle=%.1f° mode=%d\n",
                     m_revolveAngle, m_revolveModeIdx);
        return true;
    }
    std::fprintf(stderr, "[Revolve] op execute failed\n");
    return false;
}

void Application::renderConstructionAxisPanel() {
    if (!m_axisOpActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(280, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Construction Axis", nullptr,
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Direction"));
    bool kindChanged = false;
    auto kindRadio = [&](const char* label, int idx) {
        if (idx > 0) ImGui::SameLine();
        if (ImGui::RadioButton(label, m_axisOpKindIdx == idx)) {
            m_axisOpKindIdx = idx;
            kindChanged = true;
        }
    };
    // User-Z-up labels: "X" world-X, "Y" world-Z (depth in user terms),
    // "Z" world-Y (up). Matches the plane popup's user-axis convention so
    // an "X axis" through (0,0,0) reads as the red world arrow.
    kindRadio("X", 0);
    kindRadio("Y", 1);
    kindRadio("Z", 2);
    ImGui::TextDisabled("%s", materializr::tr("Labels are user-Z-up: Z is the floor-up axis."));

    ImGui::Separator();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::trFormat("Origin (%s)", materializr::unitSuffix()).c_str());
    bool originChanged = false;
    const char* axisLetters[3] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        ImGui::Text("%s", axisLetters[i]); ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        if (materializr::inputNumberText("##axisOrig", m_axisOpOriginBuf[i],
                             sizeof(m_axisOpOriginBuf[i]), 0)) {   // letters: "2in"
            double parsed = m_axisOpOrigin[i];
            if (materializr::parseLength(m_axisOpOriginBuf[i], parsed) &&
                std::abs(parsed - m_axisOpOrigin[i]) > 1e-4) {
                m_axisOpOrigin[i] = parsed;
                originChanged = true;
            }
        }
        ImGui::PopID();
        // Stacked in touch mode: each number pad unfolds under its own well.
        if (i < 2 && !materializr::touchMode()) ImGui::SameLine();
    }
    ImGui::TextDisabled("%s", materializr::tr("Point the axis passes through. Drag the gizmo later (after Apply) to fine-tune."));
    if (m_axisOpKindIdx == 4 && !m_axisOpExtraEdges.empty())
        ImGui::TextColored(materializr::accentText(),
                           materializr::tr("Apply adds an axis along each of the %d selected edges."),
                           static_cast<int>(m_axisOpExtraEdges.size()) + 1);

    ImGui::Separator();
    bool applyClicked  = touchui::confirmTap(ImGui::Button(materializr::tr("Apply"), materializr::uiSz(120, 0)));
    ImGui::SameLine();
    bool cancelClicked = ImGui::Button(materializr::tr("Cancel"), materializr::uiSz(120, 0));
    bool escPressed    = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    if (kindChanged || originChanged) updateConstructionAxis();
    if (applyClicked) {
        commitConstructionAxis();
    } else if (cancelClicked || escPressed) {
        cancelConstructionAxis();
    }

    ImGui::End();
}

// ---------------------------------------------------------------------------
// Section View - render-only clip plane for inspecting interiors (thread
// profiles, wall thickness) without destructive booleans.

gp_Pln Application::sectionBasePlane() const {
    gp_Pln pl;
    bool fromDatum = false;
    if (m_sectionPlaneId >= 0) {
        if (const PlaneEntry* pe = m_document->getPlane(m_sectionPlaneId)) {
            pl = pe->plane;
            fromDatum = true;
        }
    }
    if (!fromDatum) {
        switch (m_sectionWorldPlane) {
            case 0:  pl = gp_Pln(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)); break; // XY
            case 1:  pl = gp_Pln(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)); break; // XZ
            default: pl = gp_Pln(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)); break; // YZ
        }
    }
    if (m_sectionFlip) {
        const gp_Ax3& ax = pl.Position();
        pl = gp_Pln(gp_Ax3(ax.Location(), ax.Direction().Reversed()));
    }
    return pl;
}

void Application::renderSectionPanel() {
    if (!m_sectionEnabled) return;

    // Top-centre, like the other tool popups. The first version pinned this
    // top-RIGHT - squarely behind the Items/Properties panels, so the plane
    // picker existed but was never seen.
    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    if (materializr::toolDialogBegin("Section View", &open,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        static const char* kWorldNames[3] = {
            "World XY (front)", "World XZ (ground)", "World YZ (side)"};

        // The selected construction plane may have been deleted - fall back
        // to a world plane rather than sectioning by a stale gp_Pln.
        std::string current;
        if (m_sectionPlaneId >= 0) {
            const PlaneEntry* pe = m_document->getPlane(m_sectionPlaneId);
            if (pe) current = pe->name;
            else { m_sectionPlaneId = -1; m_sectionDirty = true; }
        }
        if (m_sectionPlaneId < 0) current = kWorldNames[m_sectionWorldPlane];

        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::BeginCombo(materializr::tr("Plane"), current.c_str())) {
            for (int w = 0; w < 3; ++w) {
                bool sel = m_sectionPlaneId < 0 && m_sectionWorldPlane == w;
                if (ImGui::Selectable(kWorldNames[w], sel)) {
                    m_sectionPlaneId = -1;
                    m_sectionWorldPlane = w;
                    m_sectionDirty = true;
                }
            }
            auto planeIds = m_document->getAllPlaneIds();
            if (!planeIds.empty()) ImGui::Separator();
            for (int id : planeIds) {
                const PlaneEntry* pe = m_document->getPlane(id);
                if (!pe) continue;
                ImGui::PushID(id);
                if (ImGui::Selectable(pe->name.c_str(),
                                      m_sectionPlaneId == id)) {
                    m_sectionPlaneId = id;
                    m_sectionDirty = true;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }

        // Offset range adapts to the model so large parts can be fully
        // traversed - the old fixed ±100 mm couldn't reach the far side of a
        // bigger body. Use the largest bounding-box dimension of the visible
        // bodies (floored at 100 mm so small parts keep a usable range), cached
        // and refreshed every ~0.5 s so the bbox walk isn't run every frame.
        static double s_secNextCheck = 0.0;
        static float  s_secRange     = 100.0f;
        double secNow = ImGui::GetTime();
        if (secNow >= s_secNextCheck) {
            try {
                Bnd_Box bb;
                bool any = false;
                for (int id : m_document->getAllBodyIds()) {
                    if (!m_document->isBodyVisible(id)) continue;
                    BRepBndLib::Add(m_document->getBody(id), bb);
                    any = true;
                }
                if (any && !bb.IsVoid()) {
                    double xmn, ymn, zmn, xmx, ymx, zmx;
                    bb.Get(xmn, ymn, zmn, xmx, ymx, zmx);
                    double ext = std::max({xmx - xmn, ymx - ymn, zmx - zmn});
                    s_secRange = std::max(100.0f, static_cast<float>(ext));
                }
            } catch (...) {}
            s_secNextCheck = secNow + 0.5;
        }
        ImGui::SetNextItemWidth(200.0f);
        if (materializr::lengthSlider(materializr::trFormat("Offset (%s)", materializr::unitSuffix()).c_str(), &m_sectionOffset, -s_secRange, s_secRange))
            m_sectionDirty = true; // Ctrl+click still types exact values past the range
        // Same ±10/1/0.1 stepper the plane-offset dial and Push/Pull use - the
        // slider alone can't land on a round mm value once the range has
        // scaled up for a large part (Steve, 2026-09-23: "no way to move
        // millimeter by millimeter... on large objects").
        if (materializr::lengthStepperRow("sectionOffsetStep", &m_sectionOffset,
                                    /*allowNegative=*/true, -s_secRange, s_secRange))
            m_sectionDirty = true;
        if (ImGui::Checkbox(materializr::tr("Flip side"), &m_sectionFlip))
            m_sectionDirty = true;

        ImGui::TextDisabled("%s", materializr::tr("View-only: bodies are not modified."));
        ImGui::Separator();
        if (ImGui::Button(materializr::tr("Exit Section View"), materializr::uiSz(200, 0)) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            open = false;
        }
    }
    ImGui::End();
    if (!open) m_sectionEnabled = false;
}

void Application::renderTextToolPanel() {
    if (!m_inSketchMode || !m_sketchTool ||
        m_sketchTool->getMode() != SketchToolMode::Text)
        return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    if (materializr::toolDialogBegin("Text", &open,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        // The string buffer lives here; the tool consumes the committed
        // std::string. Re-seeded each time the window (re)appears.
        static char buf[128];
        if (ImGui::IsWindowAppearing()) {
            std::snprintf(buf, sizeof(buf), "%s",
                          m_sketchTool->getTextString().c_str());
        }
        // Ready to type as soon as the tool is picked (#237); not on touch (keyboard).
        if (ImGui::IsWindowAppearing() && !materializr::touchMode()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::InputText("##textString", buf, sizeof(buf)))
            m_sketchTool->setTextString(buf);

        // Bundled fonts only - deterministic across machines, unlike a
        // system-font scan.
        static const char* kFontNames[] = {"Mono (JetBrains)",
                                           "Sans (DejaVu)",
                                           "Serif (DejaVu)",
                                           "Times (Liberation)",
                                           "Arial (Liberation)",
                                           "Ubuntu",
                                           "Comic (Neue)",
                                           "Stencil (Black Ops)",
                                           "Impact (Anton)",
                                           "Script (Pacifico)",
                                           "中文 (Noto Sans SC)",
                                           "繁體中文 (Noto Sans TC)"};
        static const char* kFontFiles[] = {"JetBrainsMono-Regular.ttf",
                                           "DejaVuSans.ttf",
                                           "DejaVuSerif.ttf",
                                           "LiberationSerif-Regular.ttf",
                                           "LiberationSans-Regular.ttf",
                                           "Ubuntu-Regular.ttf",
                                           "ComicNeue-Regular.ttf",
                                           "BlackOpsOne-Regular.ttf",
                                           "Anton-Regular.ttf",
                                           "Pacifico-Regular.ttf",
                                           "NotoSansSC.ttf",
                                           "NotoSansTC.ttf"};
        static_assert(IM_ARRAYSIZE(kFontNames) == IM_ARRAYSIZE(kFontFiles),
                      "font name/file lists must stay in lockstep");
        static int fontIdx = 0;
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::Combo(materializr::tr("Font"), &fontIdx, kFontNames, IM_ARRAYSIZE(kFontNames))) {
            std::string p = resolveBundledFont(kFontFiles[fontIdx]);
            if (p.empty()) {
                std::fprintf(stderr, "[Text] bundled font missing: %s\n",
                             kFontFiles[fontIdx]);
            }
            m_sketchTool->setTextFontPath(p);
        }

        float h = m_sketchTool->getTextHeight();
        ImGui::SetNextItemWidth(220.0f);
        if (materializr::lengthSlider(materializr::trFormat("Height (%s)", materializr::unitSuffix()).c_str(), &h, 1.0f, 50.0f)) {
            // Snap the height to the sketch grid increment when snap-to-grid is
            // on, so text sizes land on the same lattice as everything else.
            // The BASE step, not the zoom-scaled one: this quantises a model
            // dimension, and a text height that came out 1 mm or 100 mm
            // depending on how far the camera happened to be pulled back would
            // make the model a function of the view.
            if (m_snapToGrid && m_sketchGridStep > 0.0f)
                h = std::round(h / m_sketchGridStep) * m_sketchGridStep;
            if (h < 1.0f) h = 1.0f; // keep within the slider's lower bound
            m_sketchTool->setTextHeight(h);
        }

        // 90° steps about the click anchor. The default is seeded from the
        // camera so text usually starts upright; these fix the rest.
        int ang = m_sketchTool->getTextAngle();
        if (ImGui::Button(materializr::tr("Rotate left")))
            m_sketchTool->setTextAngle(ang + 90);
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Rotate right")))
            m_sketchTool->setTextAngle(ang - 90);
        ImGui::SameLine();
        ImGui::TextDisabled(materializr::tr("%d deg"), m_sketchTool->getTextAngle());

        // Keep the placement-preview extents current. Re-measured only when
        // string / font / height actually change (font load isn't free), or when
        // the panel opens: changing tools drops the preview.
        {
            static std::string lastKey;
            std::string key = m_sketchTool->getTextString() + "|" +
                              m_sketchTool->getTextFontPath() + "|" +
                              std::to_string(m_sketchTool->getTextHeight());
            if (key != lastKey || ImGui::IsWindowAppearing()) {
                glm::vec2 mn, mx;
                if (TextSketch::measure(m_sketchTool->getTextString(),
                                        m_sketchTool->getTextFontPath(),
                                        m_sketchTool->getTextHeight(),
                                        mn, mx)) {
                    m_sketchTool->setTextPreviewBox(mn, mx);
                    // Also capture the actual glyph contours for a live preview.
                    std::vector<std::vector<glm::vec2>> loops;
                    TextSketch::outline(m_sketchTool->getTextString(),
                                        m_sketchTool->getTextFontPath(),
                                        m_sketchTool->getTextHeight(), loops);
                    m_sketchTool->setTextPreviewLoops(std::move(loops));
                } else {
                    m_sketchTool->clearTextPreviewBox();
                }
                lastKey = key;
            }
        }

        if (materializr::touchMode()) {
            // Touch has no hover: drag in the sketch to slide the preview anchor
            // (the Move toggle frees the camera; two-finger still pans/zooms),
            // then commit with Place. Remove-last walks back through stamps.
            ImGui::TextDisabled("%s", materializr::tr("Drag in the sketch to position."));
            if (ImGui::Button(materializr::tr("Place Here")))
                recordSketchMutation([&]{ m_sketchTool->commitStamp(); });
            if (m_sketchTool->hasLastStamp()) {
                ImGui::SameLine();
                if (ImGui::Button(materializr::tr("Remove Last Placement")))
                    recordSketchMutation([&]{ m_sketchTool->undoLastStamp(); });
            }
        } else {
            ImGui::TextDisabled("%s", materializr::tr("Click in the sketch to place."));
            if (m_sketchTool->hasLastStamp())
                ImGui::TextDisabled("%s", materializr::tr("Backspace removes the last placement."));
        }
        if (m_sketchTool->getTextFontPath().empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f), "%s", materializr::tr("Font file not found - cannot place text."));
        }

    }
    ImGui::End();
    if (!open) m_sketchTool->setMode(SketchToolMode::Select);
}

void Application::renderAirfoilToolPanel() {
    if (!m_inSketchMode || !m_sketchTool ||
        m_sketchTool->getMode() != SketchToolMode::Airfoil)
        return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    if (materializr::toolDialogBegin((std::string(materializr::tr("Airfoil Section")) + "###AirfoilTool").c_str(), &open,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        const materializr::AirfoilProfile& prof = m_sketchTool->getAirfoil();
        // Identify the section by what it IS, not by the filename: thickness
        // and camber are how aerofoils are named and the quickest check that
        // the file parsed as the shape the user expected.
        ImGui::TextColored(materializr::accentText(), "%s",
                           prof.name.empty() ? "(unnamed section)" : prof.name.c_str());
        ImGui::TextDisabled(materializr::tr("%.1f%% thick, %.1f%% camber, %d + %d points"),
                            prof.thickness() * 100.0f, prof.camber() * 100.0f,
                            static_cast<int>(prof.upper.size()),
                            static_cast<int>(prof.lower.size()));

        float chord = m_sketchTool->getAirfoilChord();
        ImGui::SetNextItemWidth(220.0f);
        if (materializr::lengthSlider(materializr::trFormat("Chord (%s)", materializr::unitSuffix()).c_str(), &chord, 5.0f, 1000.0f))
            m_sketchTool->setAirfoilChord(chord);
        ImGui::SetItemTooltip("%s", materializr::tr(
            "Chord length: the straight distance from the leading edge to the "
            "trailing edge. The section is scaled to it."));

        // Re-simplifying has to start from the FILE, not from the already
        // decimated profile -- decimating a decimation compounds the error and
        // could never add points back when the budget is raised.
        int budget = m_airfoilPointBudget;
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::SliderInt(materializr::tr("Points per surface"), &budget, 8, 200) &&
            !m_airfoilSource.empty()) {
            materializr::AirfoilProfile fresh;
            if (materializr::AirfoilImport::load(m_airfoilSource, fresh)) {
                materializr::AirfoilImport::simplify(fresh, budget);
                m_sketchTool->setAirfoil(std::move(fresh));
                m_airfoilPointBudget = budget;
            }
        }
        ImGui::SetItemTooltip("%s", materializr::tr(
            "Spline control points per surface. Published sections carry far "
            "more than the shape needs; fewer points solve and rebuild faster."));

        // Where the click lands on the section. Leading edge is the default
        // because chord and twist are quoted from it and stacked wing stations
        // align on it; quarter chord is the aerodynamic centre and a common
        // spar position.
        {
            int anch = static_cast<int>(m_sketchTool->getAirfoilAnchor());
            const char* items[] = { materializr::tr("Leading edge"),
                                    materializr::tr("Quarter chord"),
                                    materializr::tr("Centre") };
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::Combo(materializr::tr("Place at"), &anch, items, 3))
                m_sketchTool->setAirfoilAnchor(static_cast<materializr::AirfoilAnchor>(anch));
            ImGui::SetItemTooltip("%s", materializr::tr(
                "Which point of the section lands on your click, and what it "
                "rotates about. Stacked wing stations normally align on the "
                "leading edge; the quarter chord is the usual spar position."));
        }

        if (prof.bluntTrailingEdge) {
            ImGui::TextDisabled("%s", materializr::tr(
                "Blunt trailing edge - closed with a straight segment."));
            ImGui::SetItemTooltip("%s", materializr::tr(
                "The section's own trailing edge has thickness, which is what "
                "you want for a printed or machined part; a knife edge cannot "
                "be manufactured."));
        }

        int ang = m_sketchTool->getTextAngle();
        if (ImGui::Button(materializr::tr("Rotate left")))
            m_sketchTool->setTextAngle(ang + 90);
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Rotate right")))
            m_sketchTool->setTextAngle(ang - 90);
        ImGui::SameLine();
        ImGui::TextDisabled(materializr::tr("%d deg"), m_sketchTool->getTextAngle());

        // Preview box: chord long, thickness tall, anchored at the LEADING
        // EDGE rather than centred -- that is where the click lands.
        {
            const float c = m_sketchTool->getAirfoilChord();
            const glm::vec2 a0 =
                materializr::AirfoilImport::anchorPoint(prof, m_sketchTool->getAirfoilAnchor());
            // Real extents of the section, anchor-relative and in mm, so the
            // box matches the ghost for every anchor choice.
            glm::vec2 mn(1e30f, 1e30f), mx(-1e30f, -1e30f);
            auto acc = [&](const std::vector<glm::vec2>& v) {
                for (const glm::vec2& q : v) {
                    mn = glm::vec2(std::min(mn.x, q.x), std::min(mn.y, q.y));
                    mx = glm::vec2(std::max(mx.x, q.x), std::max(mx.y, q.y));
                }
            };
            acc(prof.upper);
            acc(prof.lower);
            if (mx.x > mn.x)
                m_sketchTool->setTextPreviewBox((mn - a0) * c, (mx - a0) * c);
        }

        if (materializr::touchMode()) {
            ImGui::TextDisabled("%s", materializr::tr(
                "Drag in the sketch to position, then Place Here."));
            if (ImGui::Button(materializr::tr("Place Here")))
                recordSketchMutation([&]{ m_sketchTool->commitStamp(); });
        } else {
            ImGui::TextDisabled("%s", materializr::tr(
                "Click in the sketch to place the leading edge (Backspace undoes the last)."));
        }

        ImGui::Separator();
        if (m_sketchTool->hasLastStamp()) {
            if (ImGui::Button(materializr::tr("Undo Last Placement")))
                recordSketchMutation([&]{ m_sketchTool->undoLastStamp(); });
            ImGui::SameLine();
        }
        if (ImGui::Button(materializr::tr("Done")))
            m_sketchTool->setMode(SketchToolMode::Select);
    }
    ImGui::End();
    if (!open) m_sketchTool->setMode(SketchToolMode::Select);
}

void Application::renderSvgToolPanel() {
    if (!m_inSketchMode || !m_sketchTool ||
        m_sketchTool->getMode() != SketchToolMode::Svg)
        return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    if (materializr::toolDialogBegin("Import SVG", &open,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        const auto& svg = m_sketchTool->getSvgPaths();
        ImGui::TextDisabled(materializr::tr("%d path(s) ready."),
                            static_cast<int>(svg.loops.size()));

        // Width: typed, with the -10 .. +10 row under it like the other tools'
        // sizes (#250); the old slider only moved in coarse steps.
        {
            const std::string wLabel = materializr::trFormat("Width (%s)", materializr::unitSuffix());
            float w = m_sketchTool->getSvgWidth();
            bool edited = false;
            if (imTouchLayout())
                edited = materializr::amountLengthField("svgWidth", wLabel.c_str(), &w,
                                                        /*allowSign=*/false, 0.1f, 10000.0f);
            else
                edited = materializr::lengthField(wLabel.c_str(), &w).changed;
            ImGui::PushID("svgWidthStep");
            edited |= materializr::lengthStepperRow("##step", &w, /*allowNegative=*/true,
                                                    0.1f, 10000.0f, 0.0f, /*showZero=*/false);
            ImGui::PopID();
            if (edited && w >= 0.1f) m_sketchTool->setSvgWidth(w);
        }

        // Height + Lock aspect ratio (#250): unlock to scale X and Y independently.
        {
            bool lockAspect = m_sketchTool->isSvgLockAspect();
            ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
            if (ImGui::Checkbox(materializr::tr("Lock aspect ratio"), &lockAspect))
                m_sketchTool->setSvgLockAspect(lockAspect);
            ImGui::PopItemFlag();

            const std::string hLabel = materializr::trFormat("Height (%s)", materializr::unitSuffix());
            float h = m_sketchTool->getSvgHeight();
            bool edited = false;
            if (imTouchLayout())
                edited = materializr::amountLengthField("svgHeight", hLabel.c_str(), &h,
                                                        /*allowSign=*/false, 0.1f, 10000.0f);
            else
                edited = materializr::lengthField(hLabel.c_str(), &h).changed;
            ImGui::PushID("svgHeightStep");
            edited |= materializr::lengthStepperRow("##step", &h, /*allowNegative=*/true,
                                                    0.1f, 10000.0f, 0.0f, /*showZero=*/false);
            ImGui::PopID();
            if (edited && h >= 0.1f) m_sketchTool->setSvgHeight(h);
        }

        // Mirror X / Y in local artwork space before rotation (#250).
        {
            bool mx = m_sketchTool->isSvgMirrorX();
            bool my = m_sketchTool->isSvgMirrorY();
            ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
            if (ImGui::Checkbox(materializr::tr("Mirror X"), &mx))
                m_sketchTool->setSvgMirrorX(mx);
            ImGui::SameLine();
            if (ImGui::Checkbox(materializr::tr("Mirror Y"), &my))
                m_sketchTool->setSvgMirrorY(my);
            ImGui::PopItemFlag();
        }

        // Angle: any whole degree can be typed (#250); the buttons still turn a quarter.
        int ang = m_sketchTool->getTextAngle();
        ImGui::SetNextItemWidth(materializr::uiSz(140, 0).x);
        if (ImGui::InputInt(materializr::tr("Angle (deg)"), &ang, 0, 0))
            m_sketchTool->setTextAngle(ang);
        ang = m_sketchTool->getTextAngle();
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        if (ImGui::Button(materializr::tr("Rotate left")))
            m_sketchTool->setTextAngle(ang + 90);
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Rotate right")))
            m_sketchTool->setTextAngle(ang - 90);
        ImGui::PopItemFlag();

        // Preview box: artwork extents centred on the cursor anchor.
        {
            glm::vec2 size = svg.size();
            float rawW = (size.x > 1e-6f) ? size.x : size.y;
            float rawH = (size.y > 1e-6f) ? size.y : size.x;
            if (rawW > 1e-6f) {
                float w = m_sketchTool->getSvgWidth();
                float h = m_sketchTool->isSvgLockAspect()
                              ? (w * (rawH / rawW))
                              : m_sketchTool->getSvgHeight();
                glm::vec2 half(0.5f * w, 0.5f * h);
                m_sketchTool->setTextPreviewBox(-half, half);
            }
        }

        if (materializr::touchMode()) {
            // Touch has no hover: drag in the sketch to slide the preview anchor
            // (the Move toggle frees the camera; two-finger still pans/zooms).
            ImGui::TextDisabled("%s", materializr::tr("Drag in the sketch to position, then Place Here."));
            if (touchui::confirmTap(ImGui::Button(materializr::tr("Place Here"))))
                recordSketchMutation([&]{ m_sketchTool->commitStamp(); });
        } else {
            ImGui::TextDisabled("%s", materializr::tr("Click in the sketch to place (Backspace undoes the last)."));
        }

        ImGui::Separator();
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        // SVG-scoped undo: pops just the most recent placement's elements (each
        // press walks back one). recordSketchMutation makes it one history step,
        // so it plays nicely with normal undo/redo too.
        if (m_sketchTool->hasLastStamp()) {
            if (ImGui::Button(materializr::tr("Undo Last Placement")))
                recordSketchMutation([&]{ m_sketchTool->undoLastStamp(); });
            ImGui::SetItemTooltip("%s", materializr::tr("Remove the outlines from the most recent placement (also Backspace). Press again to walk back further."));
            ImGui::SameLine();
        }
        if (touchui::confirmTap(ImGui::Button(materializr::tr("Finish"))))
            m_sketchTool->setMode(SketchToolMode::Select);
        ImGui::SetItemTooltip("%s", materializr::tr("Done placing - return to the Select tool (same as the window's X)."));
        ImGui::PopItemFlag();
    }
    ImGui::End();
    if (!open) m_sketchTool->setMode(SketchToolMode::Select);
}

void Application::renderMirrorToolPanel() {
    if (!m_inSketchMode || !m_sketchTool ||
        m_sketchTool->getMode() != SketchToolMode::Mirror ||
        !m_sketchTool->isMirrorActive()) {
        m_mirrorPickingLine = false;
        return;
    }

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    if (materializr::toolDialogBegin("Mirror", &open,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        ImGui::TextDisabled(materializr::touchMode()
            ? "Drag the line to move it; drag the end dot to rotate."
            : "Drag the line to move it; drag the end dot to rotate.");

        // Quick orientation presets - snap the line vertical / horizontal.
        if (ImGui::Button(materializr::tr("Vertical")))
            m_sketchTool->setMirrorAngle(static_cast<float>(M_PI) * 0.5f);
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Horizontal")))
            m_sketchTool->setMirrorAngle(0.0f);
        // Mirror across a line that is already in the sketch: click this, then
        // the line. The mirror line takes its position and direction.
        if (ImGui::Button(m_mirrorPickingLine ? materializr::tr("Click a line in the sketch...")
                                              : materializr::tr("Along a sketch line")))
            m_mirrorPickingLine = !m_mirrorPickingLine;
        // Pin the line to the sketch origin, so a part and its twin sit either
        // side of the sketch's own axes (#153). Combine with Vertical/Horizontal.
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Through origin")))
            m_sketchTool->setMirrorAnchor(glm::vec2(0.0f, 0.0f));
        ImGui::SameLine();
        float degs = m_sketchTool->getMirrorAngle() * 180.0f / static_cast<float>(M_PI);
        // Normalise to [0,180) - a line's direction and its reverse are the same.
        while (degs < 0.0f)    degs += 180.0f;
        while (degs >= 180.0f) degs -= 180.0f;
        ImGui::TextDisabled(materializr::tr("%.0f deg"), degs);

        // ±45° nudges for when the on-canvas handle is fiddly.
        if (ImGui::Button(materializr::tr("Rotate -45")))
            m_sketchTool->setMirrorAngle(m_sketchTool->getMirrorAngle() -
                                         static_cast<float>(M_PI) * 0.25f);
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Rotate +45")))
            m_sketchTool->setMirrorAngle(m_sketchTool->getMirrorAngle() +
                                         static_cast<float>(M_PI) * 0.25f);

        ImGui::Separator();
        if (ImGui::Button(materializr::tr("Mirror"))) {
            auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
            std::set<int> newPts, newLines;
            recordSketchMutation([&]{ m_sketchTool->commitMirror(newPts, newLines); });
            m_mirrorPickingLine = false;
            m_sketchTool->cancelMirror();
            m_sketchTool->setMode(SketchToolMode::Select);
            m_sketchTool->setSelection(newPts, newLines);
            markDirty();
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Cancel"))) {
            m_mirrorPickingLine = false;
            m_sketchTool->abortMirror();
        }
    }
    ImGui::End();
    if (!open) {
        m_mirrorPickingLine = false;
        m_sketchTool->abortMirror();
    }
}

void Application::renderPolygonToolPanel() {
    if (!m_inSketchMode || !m_sketchTool ||
        m_sketchTool->getMode() != SketchToolMode::Polygon)
        return;

    // A click / Place with a typed size of 0 does nothing; say why.
    if (const char* why = m_sketchTool->consumeShapeRejection())
        showToast(materializr::tr(why), 3.0);

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    auto& spec = m_sketchTool->polygonSpec();
    if (materializr::toolDialogBegin("Polygon", &open,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 22.0f);
        ImGui::TextDisabled("%s", m_sketchTool->isPlacing()
            ? materializr::tr("Drag to size it, or type an exact size and angle below, then click or press Place.")
            : materializr::tr("Click the centre. Choose how the size is measured below."));
        ImGui::PopTextWrapPos();

        int sides = m_sketchTool->getPolygonSides();
        // Ready to type as soon as the tool is picked (#237). Not on touch: focusing a field
        // there raises the on-screen keyboard over the drawing.
        if (ImGui::IsWindowAppearing() && !materializr::touchMode()) ImGui::SetKeyboardFocusHere();
        // Tab goes field to field: sides, size, angle (#237). InputInt's own -/+
        // are Tab stops that cannot be turned off without the field, so they are
        // drawn here instead, in the same place.
        {
            const float side = ImGui::GetFrameHeight();
            const float sp = ImGui::GetStyle().ItemInnerSpacing.x;
            ImGui::SetNextItemWidth(std::max(1.0f, materializr::uiSz(120, 0).x - 2.0f * (side + sp)));
            bool changed = ImGui::InputInt("##polySides", &sides, 0, 0);
            ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
            ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
            ImGui::SameLine(0.0f, sp);
            if (ImGui::Button("-##polySides", ImVec2(side, side))) { --sides; changed = true; }
            ImGui::SameLine(0.0f, sp);
            if (ImGui::Button("+##polySides", ImVec2(side, side))) { ++sides; changed = true; }
            ImGui::PopItemFlag();
            ImGui::PopItemFlag();
            ImGui::SameLine(0.0f, sp);
            ImGui::TextUnformatted(materializr::tr("Sides"));
            if (changed) m_sketchTool->setPolygonSides(sides);
        }

        // "##" ids: the size field below carries the same words as its label.
        int dm = spec.diameter ? 1 : 0;
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        if (ImGui::RadioButton((std::string(materializr::tr("Radius")) + "##polyMode").c_str(), &dm, 0)) {}
        ImGui::SameLine();
        if (ImGui::RadioButton((std::string(materializr::tr("Diameter")) + "##polyMode").c_str(), &dm, 1)) {}
        spec.diameter = dm == 1;
        int ins = spec.inscribed ? 1 : 0;
        if (ImGui::RadioButton(materializr::tr("Circumscribed"), &ins, 0)) {}
        ImGui::SameLine();
        if (ImGui::RadioButton(materializr::tr("Inscribed"), &ins, 1)) {}
        ImGui::PopItemFlag();
        spec.inscribed = ins == 1;
        ImGui::TextDisabled("%s", spec.inscribed
            ? materializr::tr("Inscribed: the circle touching the sides (across flats).")
            : materializr::tr("Circumscribed: the circle through the corners."));

        // The size: what is being dragged until it is typed.
        float curR = 0.0f, curRot = 0.0f;
        const bool placing = m_sketchTool->isPlacing();
        if (placing)
            m_sketchTool->polygonResolve(m_sketchTool->getFirstClick(),
                                         m_sketchTool->getCurrentPos(), curR, curRot);
        double size = spec.hasSize ? spec.size : m_sketchTool->polygonSizeFor(curR);
        const char* sizeLabel = spec.diameter ? materializr::tr("Diameter") : materializr::tr("Radius");
        bool edited = false;
        ImGui::Separator();
        if (imTouchLayout())
            edited = materializr::amountLengthField("polySize", sizeLabel, &size);
        else
            edited = materializr::lengthField(sizeLabel, &size).changed;
        // -10 / -1 / -0.1 / +0.1 / +1 / +10, like every other length - in
        // every layout, im-touch included (its number pad is no substitute).
        ImGui::PushID("polySizeStep");
        edited |= materializr::lengthStepperRow("##step", &size, /*allowNegative=*/true,
                                                0.0, 1.0e6, 0.0, /*showZero=*/true);
        ImGui::PopID();
        // The 0 button (and a typed 0) sets 0.00 - a place to start stepping
        // from - and a negative value is 0. A size of 0 makes no polygon: Place
        // or a click says so (Follow cursor hands the size back to the mouse).
        if (edited) { spec.hasSize = true; spec.size = std::max(size, 0.0); }

        // The angle of the first corner, from the sketch's +X axis.
        double ang = spec.hasAngle ? spec.angleDeg : curRot * 180.0 / M_PI;
        bool angEdited = false;
        ImGui::SetNextItemWidth(materializr::uiSz(140, 0).x);
        angEdited = ImGui::InputDouble(materializr::tr("First corner angle (deg)"), &ang, 0.0, 0.0, "%.2f");
        {
            static const double steps[] = {-90, -45, -15, 0, 15, 45, 90};
            ImGui::PushID("polyAngStep");
            ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
            for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
                if (i) ImGui::SameLine();
                char b[16];
                if (steps[i] == 0) std::snprintf(b, sizeof b, "0");
                else               std::snprintf(b, sizeof b, "%+g", steps[i]);
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::SmallButton(b)) {
                    ang = steps[i] == 0 ? 0.0 : ang + steps[i];
                    angEdited = true;
                }
                ImGui::PopID();
            }
            ImGui::PopItemFlag();
            ImGui::PopID();
        }
        if (angEdited) {
            while (ang >= 360.0) ang -= 360.0;
            while (ang < 0.0)    ang += 360.0;
            spec.hasAngle = true;
            spec.angleDeg = ang;
        }

        ImGui::Separator();
        ImGui::BeginDisabled(!placing);
        if (touchui::confirmTap(ImGui::Button(materializr::tr("Place")))) {
            auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
            recordSketchMutation([&]{ m_sketchTool->commitPolygonNow(); });
            markDirty();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!spec.hasSize && !spec.hasAngle);
        if (ImGui::Button(materializr::tr("Follow cursor"))) {
            spec.hasSize = false;
            spec.hasAngle = false;
        }
        ImGui::EndDisabled();
    }
    ImGui::End();
    if (!open) m_sketchTool->setMode(SketchToolMode::Select);
}

// Line / Circle / Rectangle / Arc: the Polygon panel's idea for the other four
// drawing tools. Every value the cursor would set can be typed instead - length,
// angle, width, height, chord, sweep or radius - with the -10 .. +10 steppers
// beside it; Place puts the shape down now, Follow cursor hands everything back
// to the mouse. The values live in SketchTool::ShapeSpec, which both the live
// preview and the commit read, so what is drawn is what is placed.
void Application::renderShapeToolPanel() {
    // The four shape tools share one window, so IsWindowAppearing() does not fire when the
    // tool changes between them; remember which tool last focused its first field instead (#237).
    static SketchToolMode s_focusedFor = SketchToolMode::None;
    if (!m_inSketchMode || !m_sketchTool) { s_focusedFor = SketchToolMode::None; return; }
    const SketchToolMode mode = m_sketchTool->getMode();
    if (mode != SketchToolMode::Line && mode != SketchToolMode::Circle &&
        mode != SketchToolMode::Rectangle && mode != SketchToolMode::Arc) {
        s_focusedFor = SketchToolMode::None;
        return;
    }
    bool focusFirst = mode != s_focusedFor && !materializr::touchMode();
    s_focusedFor = mode;

    using namespace materializr;
    // A click / Place with a typed size of 0 does nothing; say why.
    if (const char* why = m_sketchTool->consumeShapeRejection())
        showToast(tr(why), 3.0);
    auto& spec = m_sketchTool->shapeSpec();
    const SketchTool::ShapeNow now = m_sketchTool->shapeMeasure();
    const bool placing = m_sketchTool->isPlacing();
    const int  clicks  = m_sketchTool->getClickCount();

    const char* name = mode == SketchToolMode::Line ? "Line"
                     : mode == SketchToolMode::Circle ? "Circle"
                     : mode == SketchToolMode::Rectangle ? "Rectangle" : "Arc";
    // One window id for all four so it keeps its place when the tool changes.
    const std::string title = std::string(tr(name)) + "###shapeToolPanel";

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    if (materializr::toolDialogBegin(title.c_str(), &open,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        const char* hint = "";
        switch (mode) {
            case SketchToolMode::Line:
                hint = placing ? tr("Type the length and angle below, then click or press Place. A value you leave alone follows the cursor.")
                               : tr("Click the start of the line.");
                break;
            case SketchToolMode::Circle:
                hint = placing ? tr("Type the size below, then click or press Place. It follows the cursor until you do.")
                               : tr("Click the centre (or the first end of the diameter).");
                break;
            case SketchToolMode::Rectangle:
                hint = placing ? tr("Type the width, height and angle below, then click or press Place. Angle 0 keeps the sides horizontal and vertical.")
                               : tr("Click the first corner (or the centre).");
                break;
            default:
                hint = clicks == 0 ? tr("Click the start of the arc.")
                     : clicks == 1 ? tr("Type the chord, then click the end or press Place - or just click it.")
                                   : tr("Set the sweep or radius below, then click or press Place. The cursor chooses which way it bows.");
                break;
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 22.0f);
        ImGui::TextDisabled("%s", hint);
        ImGui::PopTextWrapPos();

        // A length: field, then the -10 .. +10 row (no 0 button - zero is not
        // a valid size, matching the primitive dialogs and sweep angles below).
        // Typing or stepping to <= 0 clears the override back to Follow cursor
        // instead of locking the tool at 0.00. `cur` is what the cursor says.
        auto lengthRow = [&](const char* id, const char* label, bool& has, double& val, double cur) {
            double v = has ? val : cur;
            bool edited = false;
            ImGui::PushID(id);
            if (focusFirst) { ImGui::SetKeyboardFocusHere(); focusFirst = false; }
            if (imTouchLayout())
                edited = amountLengthField(id, label, &v);
            else
                edited = lengthField(label, &v).changed;
            edited |= lengthStepperRow("##step", &v, /*allowNegative=*/true,
                                       0.0, 1.0e6, 0.0, /*showZero=*/false);
            ImGui::PopID();
            if (edited) {
                if (v <= 0.0) { has = false; val = 0.0; }
                else          { has = true;  val = v;   }
            }
        };
        // An angle in degrees: field, then -90 .. +90. `wrap` keeps it in 0..360
        // (a direction); off, the value is clamped by the caller (a sweep).
        // Zero sets 0 for a direction (horizontal / axis-aligned) but clears a
        // sweep, where 0 is no arc.
        auto angleRow = [&](const char* id, const char* label, bool& has, double& val,
                            double cur, bool direction, double lo, double hi) {
            double a = has ? val : cur;
            bool edited = false;
            ImGui::PushID(id);
            if (focusFirst) { ImGui::SetKeyboardFocusHere(); focusFirst = false; }
            ImGui::SetNextItemWidth(uiSz(140, 0).x);
            edited = ImGui::InputDouble(label, &a, 0.0, 0.0, "%.2f");
            static const double steps[] = { -90, -45, -15, 0, 15, 45, 90 };
            bool cleared = false;
            ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);   // Tab: field to field (#237)
            for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
                if (i) ImGui::SameLine();
                char b[16];
                if (steps[i] == 0) std::snprintf(b, sizeof b, "0");
                else               std::snprintf(b, sizeof b, "%+g", steps[i]);
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::SmallButton(b)) {
                    if (steps[i] == 0) { a = 0.0; if (!direction) cleared = true; }
                    else a += steps[i];
                    edited = true;
                }
                ImGui::PopID();
            }
            ImGui::PopItemFlag();
            ImGui::PopID();
            if (edited) {
                if (cleared) { has = false; }
                else {
                    if (direction) { while (a >= 360.0) a -= 360.0; while (a < 0.0) a += 360.0; }
                    else a = std::min(std::max(a, lo), hi);
                    has = true; val = a;
                }
            }
        };
        auto placeRow = [&](bool placeEnabled) {
            ImGui::Separator();
            ImGui::BeginDisabled(!placeEnabled);
            if (touchui::confirmTap(ImGui::Button(tr("Place")))) {
                auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
                recordSketchMutation([&]{ m_sketchTool->commitShapeNow(); });
                markDirty();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!spec.any());
            if (ImGui::Button(tr("Follow cursor"))) m_sketchTool->clearShapeSpec();
            ImGui::EndDisabled();
        };

        ImGui::Separator();
        switch (mode) {
            case SketchToolMode::Line: {
                lengthRow("lineLen", tr("Length"), spec.hasLen, spec.len, now.len);
                angleRow("lineAng", tr("Angle (deg)"), spec.hasAngle, spec.angleDeg, now.angleDeg,
                         /*direction=*/true, 0.0, 360.0);
                placeRow(placing);
                break;
            }
            case SketchToolMode::Circle: {
                int dm = m_sketchTool->circleDiameter() ? 1 : 0;
                const int was = dm;
                ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
                if (ImGui::RadioButton((std::string(tr("Radius")) + "##circMode").c_str(), &dm, 0)) {}
                ImGui::SameLine();
                if (ImGui::RadioButton((std::string(tr("Diameter")) + "##circMode").c_str(), &dm, 1)) {}
                ImGui::PopItemFlag();
                if (dm != was) {
                    // Keep the same circle: the typed number changes meaning.
                    if (spec.hasLen) spec.len *= (dm == 1) ? 2.0 : 0.5;
                    m_sketchTool->setCircleDiameter(dm == 1);
                }
                lengthRow("circSize", dm == 1 ? tr("Diameter") : tr("Radius"),
                          spec.hasLen, spec.len, now.len);
                placeRow(placing);
                break;
            }
            case SketchToolMode::Rectangle: {
                lengthRow("rectW", tr("Width"),  spec.hasW, spec.w, now.w);
                lengthRow("rectH", tr("Height"), spec.hasH, spec.h, now.h);
                angleRow("rectAng", tr("Angle (deg)"), spec.hasAngle, spec.angleDeg, now.angleDeg,
                         /*direction=*/true, 0.0, 360.0);
                placeRow(placing);
                break;
            }
            default: {   // Arc
                lengthRow("arcChord", tr("Chord"), spec.hasLen, spec.len, now.len);
                ImGui::Separator();
                int rm = m_sketchTool->getArcDimMode() == SketchTool::ArcDimMode::Radius ? 1 : 0;
                const int was = rm;
                ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
                if (ImGui::RadioButton((std::string(tr("Degrees")) + "##arcMode").c_str(), &rm, 0)) {}
                ImGui::SameLine();
                if (ImGui::RadioButton((std::string(tr("Radius")) + "##arcMode").c_str(), &rm, 1)) {}
                ImGui::PopItemFlag();
                if (rm != was) {
                    // Degrees and millimetres do not convert: start over.
                    spec.hasApex = false;
                    m_sketchTool->setArcDimMode(rm == 1 ? SketchTool::ArcDimMode::Radius
                                                        : SketchTool::ArcDimMode::Sweep);
                }
                if (rm == 1) {
                    lengthRow("arcRadius", tr("Radius"), spec.hasApex, spec.apex, now.apex);
                    if (clicks == 2)
                        ImGui::TextDisabled("%s", trFormat("min %s (half the chord)", fmtLength(m_sketchTool->arcMinRadius())).c_str());
                } else {
                    angleRow("arcSweep", tr("Degrees"), spec.hasApex, spec.apex, now.apex,
                             /*direction=*/false, 0.1, 359.9);
                }
                placeRow(placing);
                break;
            }
        }
    }
    ImGui::End();
    if (!open) m_sketchTool->setMode(SketchToolMode::Select);
}

void Application::renderCurvePlaneDialog() {
    if (!m_curvePlaneOpen || !m_document || !m_history) return;
    auto sk = m_document->getSketch(m_curvePlaneSketchId);
    const Sketch::CurveFrame cf = sk ? sk->curveFrame(m_curvePlaneCurveId) : Sketch::CurveFrame{};
    if (!cf.valid) {
        m_curvePlaneOpen = false;
        showToast(materializr::tr("Selected sketch curve is no longer available."));
        return;
    }

    using namespace materializr;
    toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.95f);
    bool open = true;
    if (toolDialogBegin(tr("Plane from Curve"), &open,
                        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        toolDialogRemember(uiScale());
        ImGui::RadioButton(tr("Across curve (perpendicular)"), &m_curvePlaneMode, 0);
        ImGui::RadioButton(tr("Along curve (contains curve)"), &m_curvePlaneMode, 1);
        ImGui::Separator();
        ImGui::TextDisabled("%s", tr("Anchor point"));
        ImGui::RadioButton(tr("Midpoint"), &m_curvePlaneAnchor, 0);
        ImGui::SameLine();
        ImGui::RadioButton(tr("Start"), &m_curvePlaneAnchor, 1);
        ImGui::SameLine();
        ImGui::RadioButton(tr("End"), &m_curvePlaneAnchor, 2);
        lengthField(tr("Offset"), &m_curvePlaneOffset);
        ImGui::Separator();
        if (touchui::confirmTap(ImGui::Button(tr("Create")))) {
            const gp_Pnt anchor = (m_curvePlaneAnchor == 1) ? cf.start
                                : (m_curvePlaneAnchor == 2) ? cf.end
                                : cf.mid;
            // Mode 0 (NormalToAxis): plane cuts across the curve at 90 deg (normal = tangent).
            // Mode 1 (ThroughAxis): plane contains the curve and stands perpendicular to the sketch.
            gp_Dir plnNormal = cf.tangent;
            if (m_curvePlaneMode == 1) {
                const gp_Vec cross = gp_Vec(cf.tangent).Crossed(gp_Vec(cf.sketchNormal));
                if (cross.Magnitude() > 1e-6) plnNormal = gp_Dir(cross);
            }
            const gp_Pnt origin = anchor.Translated(gp_Vec(plnNormal) * m_curvePlaneOffset);
            auto op = std::make_unique<ConstructionPlaneOp>();
            op->setType(m_curvePlaneMode == 0 ? PlaneCreationType::NormalToAxis
                                              : PlaneCreationType::ThroughAxis);
            op->setBasePlane(gp_Pln(origin, plnNormal));
            op->setPoints(origin, origin, origin); // computePlane() reads m_p1 as the through-point
            op->setOffset(0.0);
            op->setName(m_curvePlaneMode == 0 ? "Plane (Across)" : "Plane (Along)");
            if (m_history->pushOperation(std::move(op), *m_document)) {
                markDirty();
                showToast(tr("Created construction plane."), 2.5);
            }
            m_curvePlaneOpen = false;
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Cancel"))) {
            m_curvePlaneOpen = false;
        }
    }
    ImGui::End();
    if (!open) m_curvePlaneOpen = false;
}

void Application::renderCornerToolPanel() {
    if (!m_inSketchMode || !m_sketchTool ||
        m_sketchTool->getMode() != SketchToolMode::Corner)
        return;
    // A click that could not be applied (the size does not fit) says why.
    if (const char* why = m_sketchTool->consumeCornerRejection())
        showToast(materializr::tr(why), 3.0);

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    if (materializr::toolDialogBegin("Corner", &open,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 22.0f);
        ImGui::TextDisabled("%s", materializr::tr("Click a corner where two lines meet. Set the size first; it stays for the next corner."));
        ImGui::PopTextWrapPos();
        int kind = m_sketchTool->cornerChamfer() ? 1 : 0;
        if (ImGui::RadioButton(materializr::tr("Fillet"), &kind, 0)) {}
        ImGui::SameLine();
        if (ImGui::RadioButton(materializr::tr("Chamfer"), &kind, 1)) {}
        m_sketchTool->setCornerChamfer(kind == 1);

        double size = m_sketchTool->cornerSize();
        if (ImGui::IsWindowAppearing() && !materializr::touchMode()) ImGui::SetKeyboardFocusHere(); // #237
        const char* label = kind == 1 ? materializr::tr("Distance") : materializr::tr("Radius");
        if (imTouchLayout())
            materializr::amountLengthField("cornerSize", label, &size);
        else
            materializr::lengthField(label, &size);
        materializr::lengthStepperRow("##cornerStep", &size, /*allowNegative=*/true,
                                      0.0, 1.0e6, 0.0, /*showZero=*/false);
        if (size < 0.001) size = 0.001;
        m_sketchTool->setCornerSize(size);
    }
    ImGui::End();
    if (!open) m_sketchTool->setMode(SketchToolMode::Select);
}

void Application::renderOffsetToolPanel() {
    if (!m_inSketchMode || !m_sketchTool ||
        m_sketchTool->getMode() != SketchToolMode::Offset)
        return;

    // A Distance-phase click, or a typed value, only ASKS for the commit; it
    // happens here so it lands inside recordSketchMutation as one undo step.
    // One commit path for all three triggers (canvas click, typed value, and
    // the button below), so each lands inside recordSketchMutation as one undo
    // step and each reports the same way.
    auto commitOffsetNow = [&]() {
        auto trackBodies = trackBodyChanges(); // re-tessellate only what changes
        std::set<int> newPts, newEls;
        recordSketchMutation([&]{ m_sketchTool->commitOffset(newPts, newEls); });
        // Without this the commit is genuinely hard to see: the new geometry
        // lands right beside the source, in the same colour, and the tool goes
        // quiet for the next pick. Say what happened.
        if (newEls.size() == 1) {
            showToast(materializr::tr("Offset created - 1 new element"), 2.0);
        } else if (!newEls.empty()) {
            char msg[128];
            std::snprintf(msg, sizeof(msg),
                          materializr::tr("Offset created - %d new elements"),
                          static_cast<int>(newEls.size()));
            showToast(msg, 2.0);
        }
        markDirty();
    };

    if (m_sketchTool->offsetReadyToCommit()) commitOffsetNow();

    const bool picked =
        m_sketchTool->getOffsetPhase() == materializr::SketchTool::OffsetPhase::Distance;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowBgAlpha(0.92f);
    bool open = true;
    if (materializr::toolDialogBegin("Offset", &open,
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoSavedSettings)) {
        materializr::toolDialogRemember(uiScale());
        // Wrap the hints at a fixed width. Auto-resize otherwise sizes the
        // window to the longest unwrapped line, which at touch scale is wider
        // than a tablet - and since the position is only set on first use, the
        // longer second hint grew the window off the right edge.
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 22.0f);
        if (!picked) {
            if (const int n = m_sketchTool->offsetSelectionCount(); n > 0) {
                ImGui::TextDisabled("%s", materializr::tr(
                    "Offsetting only what you had selected. Hover one of those "
                    "and click to choose it."));
                if (ImGui::SmallButton(materializr::tr("Use the whole connected contour")))
                    m_sketchTool->clearOffsetSelection();
            } else {
                ImGui::TextDisabled("%s", materializr::tr(
                    "Hover a line, arc or circle - the whole connected chain "
                    "highlights. Click to choose it."));
                ImGui::TextDisabled("%s", materializr::tr(
                    "To offset just some segments, select them first, then choose Offset."));
            }
        } else {
            // Touch: a tap FIXES the distance and the Offset button places it;
            // a mouse click places it directly.
            m_sketchTool->setOffsetTapLocks(materializr::touchMode());
            ImGui::TextDisabled("%s", materializr::tr(
                materializr::touchMode()
                    ? "Move the stylus to set the distance, then tap to fix it, or type "
                      "a value. Press Offset to place it."
                    : "Move the cursor to set the distance; the side it is on picks "
                      "the direction. Click or press Enter to place it."));

            // Edited as a magnitude - the sign is a direction, and Flip owns it.
            float mag = std::abs(m_sketchTool->getOffsetDistance());
            ImGui::SetNextItemWidth(120.0f);
            if (materializr::lengthField("##offsetDist", &mag,
                                         ImGuiInputTextFlags_EnterReturnsTrue)) {
                if (mag < 0.0f) mag = 0.0f;
                m_sketchTool->setOffsetDistance(
                    m_sketchTool->getOffsetDistance() < 0.0f ? -mag : mag);
                m_sketchTool->lockOffsetDistance();
            }
            // Focusing the field freezes the distance where it is, so the preview
            // stops chasing the pointer while the value is being typed.
            if (ImGui::IsItemActive()) m_sketchTool->lockOffsetDistance();
            ImGui::SameLine();
            if (ImGui::Button(materializr::tr("Flip"))) m_sketchTool->flipOffsetSide();
            ImGui::SetItemTooltip("%s", materializr::tr(
                "Put the offset on the other side of the chain."));

            int corner = (m_sketchTool->getOffsetCorners() ==
                          materializr::OffsetCorners::Round) ? 0 : 1;
            ImGui::SetNextItemWidth(120.0f);
            const char* items[] = { materializr::tr("Round corners"), materializr::tr("Sharp corners") };
            if (ImGui::Combo("##offsetCorners", &corner, items, 2))
                m_sketchTool->setOffsetCorners(corner == 0
                    ? materializr::OffsetCorners::Round
                    : materializr::OffsetCorners::Sharp);
            ImGui::SetItemTooltip("%s", materializr::tr(
                "Round bridges an opening corner with an arc; Sharp extends "
                "both edges to their intersection."));

            if (const char* why = m_sketchTool->offsetRejection()) {
                ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.35f, 1.0f), "%s",
                                   materializr::tr(why));
            }
        }

        ImGui::PopTextWrapPos();
        ImGui::Separator();
        ImGui::BeginDisabled(!m_sketchTool->offsetReady() && !touchui::numberTyped());
        if (touchui::confirmTap(ImGui::Button(materializr::tr("Offset")))) commitOffsetNow();
        ImGui::EndDisabled();
        if (picked) {
            ImGui::SameLine();
            ImGui::BeginDisabled(!m_sketchTool->offsetDistanceLocked());
            if (ImGui::Button(materializr::tr("Follow cursor")))
                m_sketchTool->unlockOffsetDistance();
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Cancel"))) {
            if (picked) m_sketchTool->cancelOffset();
            else m_sketchTool->setMode(SketchToolMode::Select);
        }
    }
    ImGui::End();
    if (!open) {
        m_sketchTool->cancelOffset();
        m_sketchTool->setMode(SketchToolMode::Select);
    }
}

// ─── Primitive popup ─────────────────────────────────────────────────────────
void Application::renderPrimitivePopup() {
    if (!m_primitivePopupActive) return;

    const char* titles[] = {
        "New Box", "New Cylinder", "New Sphere", "New Cone", "New Torus"};
    const int   k = m_primitivePopupKind;
    if (k < 0 || k > 4) { m_primitivePopupActive = false; return; }

    // Same pinned top-right placement the IOp panels use, so the popup never
    // hides the viewport's body / selection.
    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(260, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin(titles[k], nullptr,
                 ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());
    // The first size field takes the focus when the popup opens (#237); not on
    // touch, where a focused field raises the on-screen keyboard.
    bool focusFirst = ImGui::IsWindowAppearing() && !materializr::touchMode();

    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Dimensions"));
    // im-touch: number-pad amount fields (the native keyboard froze iOS);
    // other layouts keep the typed InputDouble spinners.
    // Desktop: a -10 / -1 / -0.1 / +0.1 / +1 / +10 row under each field, like
    // the other tools - the field's own -/+ only step one unit at a time.
    // Sizes get no 0 button (zero is not a useful size); origins keep it.
    auto dimField = [&](const char* label, double* v, bool isOrigin = false) {
        if (focusFirst) { ImGui::SetKeyboardFocusHere(); focusFirst = false; }
        if (imTouchLayout())
            materializr::amountLengthField(label, label, v);
        else
            materializr::lengthField(label, v);
        ImGui::PushID(label);
        materializr::lengthStepperRow("##step", v, /*allowNegative=*/true,
                                      isOrigin ? -1.0e6 : 0.0, 1.0e6,
                                      0.0, /*showZero=*/isOrigin);
        ImGui::PopID();
    };
    // Radius or diameter: the part is often specified as a diameter (a bore, a
    // bolt), so the radius fields can be typed as one. The value is kept as a
    // radius underneath, whichever way it is entered.
    auto radiusField = [&](const char* radiusLabel, const char* diameterLabel, double* r) {
        if (!m_primitiveUseDiameter) { dimField(radiusLabel, r); return; }
        double d = *r * 2.0;
        dimField(diameterLabel, &d);
        *r = d * 0.5;
    };
    if (k >= 1) {
        int dm = m_primitiveUseDiameter ? 1 : 0;
        // "##" ids: the field below carries the same words as its label.
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true);
        if (ImGui::RadioButton((std::string(materializr::tr("Radius")) + "##primMode").c_str(), &dm, 0)) {}
        ImGui::SameLine();
        if (ImGui::RadioButton((std::string(materializr::tr("Diameter")) + "##primMode").c_str(), &dm, 1)) {}
        ImGui::PopItemFlag();
        m_primitiveUseDiameter = dm == 1;
    }
    switch (k) {
    case 0: // Box
        dimField("Width (X)",  &m_primitivePopupExtents[0]);
        dimField("Depth (Y)",  &m_primitivePopupExtents[1]);
        dimField("Height (Z)", &m_primitivePopupExtents[2]);
        break;
    case 1: // Cylinder
        radiusField("Radius", "Diameter", &m_primitivePopupRadius);
        dimField("Height", &m_primitivePopupHeight);
        break;
    case 2: // Sphere
        radiusField("Radius", "Diameter", &m_primitivePopupRadius);
        break;
    case 3: // Cone
        radiusField("Bottom radius", "Bottom diameter", &m_primitivePopupRadius);
        radiusField("Top radius",    "Top diameter",    &m_primitivePopupTopRadius);
        dimField("Height",        &m_primitivePopupHeight);
        break;
    case 4: // Torus
        radiusField("Major radius", "Major diameter", &m_primitivePopupRadius);
        radiusField("Minor radius", "Minor diameter", &m_primitivePopupMinorRadius);
        ImGui::TextDisabled("%s", materializr::tr("Major must exceed minor - equal radii are a degenerate self-touching torus."));
        break;
    }

    ImGui::Spacing();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::trFormat("Origin (%s)", materializr::unitSuffix()).c_str());
    dimField("X", &m_primitivePopupOrigin[0], /*isOrigin=*/true);
    dimField("Y", &m_primitivePopupOrigin[1], /*isOrigin=*/true);
    dimField("Z", &m_primitivePopupOrigin[2], /*isOrigin=*/true);
    // Wrapped: on one line it set the width of the whole dialog, wider than a phone's screen.
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + uiSz(260, 0).x);
    ImGui::TextDisabled("%s", materializr::tr("Box origin = corner; the rest use it as the axis base / centre."));
    ImGui::PopTextWrapPos();

    // Geometric validity check - must mirror the bounds in PrimitiveOp::
    // execute(). If the user typed a degenerate combination (zero/negative
    // extent, torus minor ≥ major, etc.) we grey out Create and explain
    // WHY so they aren't left clicking a dead button. (Steve: a major <
    // minor torus crashed the app instead of being rejected up-front.)
    const char* invalidReason = nullptr;
    bool ok = true;
    switch (k) {
    case 0:
        if (m_primitivePopupExtents[0] <= 0.0 ||
            m_primitivePopupExtents[1] <= 0.0 ||
            m_primitivePopupExtents[2] <= 0.0) {
            ok = false;
            invalidReason = "All three extents must be > 0.";
        }
        break;
    case 1:
        if (m_primitivePopupRadius <= 0.0 || m_primitivePopupHeight <= 0.0) {
            ok = false;
            invalidReason = "Radius and height must both be > 0.";
        }
        break;
    case 2:
        if (m_primitivePopupRadius <= 0.0) {
            ok = false; invalidReason = "Radius must be > 0.";
        }
        break;
    case 3:
        if (m_primitivePopupRadius < 0.0 || m_primitivePopupTopRadius < 0.0 ||
            m_primitivePopupHeight <= 0.0 ||
            (m_primitivePopupRadius <= 0.0 &&
             m_primitivePopupTopRadius <= 0.0)) {
            ok = false;
            invalidReason = "Height must be > 0 and at least one radius "
                            "must be positive (the other may be 0 for a tip).";
        }
        break;
    case 4:
        if (m_primitivePopupRadius <= 0.0 || m_primitivePopupMinorRadius <= 0.0) {
            ok = false;
            invalidReason = "Major and minor radii must both be > 0.";
        } else if (m_primitivePopupRadius <= m_primitivePopupMinorRadius) {
            ok = false;
            invalidReason = "Major radius must exceed minor "
                            "(equal = horn torus with zero-diameter hole; "
                            "smaller = self-intersecting spindle torus).";
        }
        break;
    }
    if (!ok && invalidReason) {
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 240.0f);
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.4f, 1.0f),
                           "%s", invalidReason);
        ImGui::PopTextWrapPos();
    }

    ImGui::Spacing();
    ImGui::BeginDisabled(!ok && !touchui::numberTyped());
    if (touchui::confirmTap(ImGui::Button(materializr::btnCreate(), materializr::uiSz(110, 0))) ||
        (ok && ImGui::IsKeyPressed(ImGuiKey_Enter, false))) {
        commitPrimitivePopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(materializr::btnCancel(), materializr::uiSz(110, 0)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        cancelPrimitivePopup();
    }
    ImGui::End();
}

void Application::beginStlImportDialog() {
    cancelAllInteractivePreviews();
    m_stlDialogActive = true;
    m_stlDialogPath.clear();
    m_stlDialogAccuracy = std::clamp(m_stlImportAccuracy, 0.0f, 1.0f);
    m_stlDialogWireframe = m_meshShowWireframe;
}

void Application::commitStlImport() {
    if (m_stlDialogPath.empty()) return;
    // Remember the chosen accuracy as the new default, and apply the wireframe
    // choice to the global mesh-wireframe setting.
    m_stlImportAccuracy = m_stlDialogAccuracy;
    m_meshShowWireframe = m_stlDialogWireframe;
    saveAppSettings(); // persist the accuracy/wireframe choices

    const std::string path = m_stlDialogPath;
    const double acc = m_stlDialogAccuracy;
    m_stlDialogActive = false; // close the dialog before the heavy work

    // Defer the import: decimate + build + UnifySameDomain can take a few seconds
    // at high accuracy, so run it in the between-frames slot where it can paint a
    // progress frame instead of freezing the window (same path as project load).
    m_deferredHeavy.queue([this, path, acc]() {
        // Honour Cancel: the reporter returns true when the user asked to
        // stop, and importing anyway made the button look broken.
        if (renderProgressFrame(-1.0f, "Importing STL\xE2\x80\xA6")) return;
        // Speed log: only an import that was not cancelled at once counts.
        m_perfLog.begin(materializr::PerfSpan::Import, m_perfLoopStart, platformTicksNs());
        auto result = materializr::StlIO::import(path, *m_document, acc);
        if (result.success) {
            m_meshesDirty = true;
            auto ids = m_document->getAllBodyIds();
            if (!ids.empty()) {
                SelectionEntry e;
                e.type = SelectionType::Body;
                e.bodyId = ids.back();
                m_selection->select(e);
                frameImportedBodies({ids.back()});
            }
            const int faces = static_cast<int>(result.faceCount);
            const std::string msg =
                (result.trianglesAfter > 0 && result.trianglesAfter < result.trianglesBefore)
                    ? materializr::trFormat("Imported STL - %d faces (simplified %d \xE2\x86\x92 %d triangles). "
                                            "Pick a flat face \xE2\x86\x92 Sketch on Face to trace it.",
                                            faces, static_cast<int>(result.trianglesBefore),
                                            static_cast<int>(result.trianglesAfter))
                    : materializr::trFormat("Imported STL - %d faces. "
                                            "Pick a flat face \xE2\x86\x92 Sketch on Face to trace it.",
                                            faces);
            showToast(msg, 9.0);
        } else {
            showToast(materializr::trFormat("STL import failed: %s", result.errorMessage), 6.0);
        }
        // end(Ok) defers the write until the result is on screen.
        m_perfLog.end(result.success ? materializr::PerfResult::Ok : materializr::PerfResult::Failed,
                      platformTicksNs());
    });
}

void Application::cancelStlImport() {
    m_stlDialogActive = false;
}

void Application::renderStlImportDialog() {
    if (!m_stlDialogActive) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(300, 0), ImGuiCond_Appearing);
    materializr::toolDialogBegin("Import STL", nullptr,
                 ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_AlwaysAutoResize);
    materializr::toolDialogRemember(uiScale());

    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("File"));
    if (ImGui::Button(materializr::tr("Browse\xE2\x80\xA6"), materializr::uiSz(90, 0))) {
        // Deferred/non-blocking: the callback fires on a later frame and just
        // stores the path; the dialog stays open meanwhile.
        materializr::FileDialogs::openFile(
            "Import STL", {{"STL Files", "*.stl *.STL"}},
            // Guard on m_stlDialogActive: if the user cancels this dialog while
            // the native picker is still open, a late-resolving path must not
            // leak into a freshly-reopened dialog.
            [this](const std::string& p) {
                if (m_stlDialogActive && !p.empty()) m_stlDialogPath = p;
            });
    }
    ImGui::SameLine();
    if (m_stlDialogPath.empty()) {
        ImGui::TextDisabled("%s", materializr::tr("(no file chosen)"));
    } else {
        // Show just the file name; full path on hover.
        size_t slash = m_stlDialogPath.find_last_of("/\\");
        std::string name = slash == std::string::npos
                               ? m_stlDialogPath : m_stlDialogPath.substr(slash + 1);
        ImGui::TextUnformatted(name.c_str());
        ImGui::SetItemTooltip("%s", m_stlDialogPath.c_str());
    }

    ImGui::Spacing();
    ImGui::TextColored(materializr::accentText(), "%s", materializr::tr("Detail"));
    ImGui::SetNextItemWidth(180.0f);
    ImGui::SliderFloat(materializr::tr("Accuracy"), &m_stlDialogAccuracy, 0.0f, 1.0f, "%.2f");
    m_stlDialogAccuracy = std::clamp(m_stlDialogAccuracy, 0.0f, 1.0f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 280.0f);
    ImGui::TextDisabled("%s", materializr::tr("Lower = coarser, faster, with larger merged flat faces to sketch on. Higher = more faithful but heavier; very high may take a few seconds."));
    ImGui::PopTextWrapPos();

    ImGui::Spacing();
    ImGui::Checkbox(materializr::tr("Show facet wireframe"), &m_stlDialogWireframe);
    ImGui::SetItemTooltip("%s", materializr::tr("Off gives a clean shaded body. You can also toggle this later in Settings \xE2\x96\xB8 Rendering."));
    if (m_stlDialogWireframe) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 280.0f);
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.35f, 1.0f), "%s", materializr::tr("Note: drawing the facet wireframe has a performance cost on dense meshes - turn it off if the viewport feels sluggish."));
        ImGui::PopTextWrapPos();
    }

    ImGui::Spacing();
    const bool ok = !m_stlDialogPath.empty();
    if (!ok) ImGui::BeginDisabled();
    if (ImGui::Button(materializr::tr("Import"), materializr::uiSz(120, 0)) ||
        (ok && ImGui::IsKeyPressed(ImGuiKey_Enter, false))) {
        commitStlImport();
    }
    if (!ok) ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(materializr::btnCancel(), materializr::uiSz(120, 0)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        cancelStlImport();
    }
    ImGui::End();
}

// ─── Unfold / Flatten ────────────────────────────────────────────────────────

namespace {

// Offset a fold segment perpendicular by ±d → the two parallel marking lines
// (foam V-groove edges, or rigid mitre cut edges).
void foldOffsetLines(const materializr::FoldLine& fl, double d,
                     glm::dvec2& a1, glm::dvec2& b1, glm::dvec2& a2, glm::dvec2& b2) {
    glm::dvec2 u = fl.b - fl.a;
    const double len = glm::length(u);
    u = (len > 1e-9) ? u / len : glm::dvec2{1, 0};
    const glm::dvec2 n{-u.y, u.x};
    a1 = fl.a + d * n; b1 = fl.b + d * n;
    a2 = fl.a - d * n; b2 = fl.b - d * n;
}

// Write a 1:1-mm SVG. cut = solid black (the outline). For SemiRigid the fold
// layer is the score centreline plus the V-groove offset edges; for Rigid it's
// the mitre cut edges; Pliable emits no fold marks at all.
bool writeFlatPatternSvg(const std::string& path, const materializr::FlatPattern& fp,
                         materializr::FoldMode foldMode, double thicknessMm) {
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;
    auto grow = [&](const glm::dvec2& p) {
        minx = std::min(minx, p.x); miny = std::min(miny, p.y);
        maxx = std::max(maxx, p.x); maxy = std::max(maxy, p.y);
    };
    for (const auto& f : fp.faces)
        for (const auto& l : f.loops)
            for (const auto& p : l.pts) grow(p);
    for (const auto& fl : fp.folds) { grow(fl.a); grow(fl.b); }
    if (minx > maxx) return false;

    const double M = 5.0;
    const double W = (maxx - minx) + 2 * M;
    const double H = (maxy - miny) + 2 * M;
    auto X = [&](double x) { return (x - minx) + M; };
    auto Y = [&](double y) { return (maxy - y) + M; };   // flip to SVG top-left

    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    std::fprintf(f, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%.3fmm\" "
                    "height=\"%.3fmm\" viewBox=\"0 0 %.3f %.3f\">\n", W, H, W, H);
    auto line = [&](glm::dvec2 a, glm::dvec2 b) {
        std::fprintf(f, "  <line x1=\"%.3f\" y1=\"%.3f\" x2=\"%.3f\" y2=\"%.3f\"/>\n",
                     X(a.x), Y(a.y), X(b.x), Y(b.y));
    };

    std::fprintf(f, "<g id=\"cut\" fill=\"none\" stroke=\"#000000\" stroke-width=\"0.2\">\n");
    for (const auto& face : fp.faces)
        for (const auto& l : face.loops) {
            if (l.pts.size() < 2) continue;
            std::fprintf(f, "  <polygon points=\"");
            for (const auto& p : l.pts) std::fprintf(f, "%.3f,%.3f ", X(p.x), Y(p.y));
            std::fprintf(f, "\"/>\n");
        }
    std::fprintf(f, "</g>\n");

    if (foldMode == materializr::FoldMode::Score) {
        std::fprintf(f, "<g id=\"score\" stroke=\"#0066ff\" stroke-width=\"0.2\" "
                        "stroke-dasharray=\"2,1\">\n");
        for (const auto& fl : fp.folds) line(fl.a, fl.b);   // hinge centrelines
        std::fprintf(f, "</g>\n");
        std::fprintf(f, "<g id=\"bevel\" fill=\"none\" stroke=\"#ff8000\" stroke-width=\"0.15\">\n");
        for (const auto& fl : fp.folds) {                   // V-groove edges
            const double d = materializr::sheetFoldOffsetMm(thicknessMm, fl.foldAngleDeg);
            if (d < 1e-3) continue;
            glm::dvec2 a1, b1, a2, b2; foldOffsetLines(fl, d, a1, b1, a2, b2);
            line(a1, b1); line(a2, b2);
        }
        std::fprintf(f, "</g>\n");
    } else if (foldMode == materializr::FoldMode::Miter) {
        std::fprintf(f, "<g id=\"miter\" fill=\"none\" stroke=\"#ff8000\" stroke-width=\"0.2\">\n");
        for (const auto& fl : fp.folds) {                   // mitre cut edges
            const double d = materializr::sheetFoldOffsetMm(thicknessMm, fl.foldAngleDeg);
            glm::dvec2 a1, b1, a2, b2; foldOffsetLines(fl, std::max(d, 1e-3), a1, b1, a2, b2);
            line(a1, b1); line(a2, b2);
        }
        std::fprintf(f, "</g>\n");
    }
    // Pliable: no fold marks.

    std::fprintf(f, "</svg>\n");
    std::fclose(f);
    return true;
}

// Append a printf-formatted line to a PDF content stream / object body.
void pdff(std::string& s, const char* fmt, ...) {
    char buf[256];
    va_list ap; va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    s += buf;
}

// Rotate a whole flat pattern by `deg` about its bounding-box centre - the
// viewer's Rotate control re-orients the layout (e.g. to fall on fewer PDF
// pages); the same rotated copy feeds both the canvas and the exporters.
materializr::FlatPattern rotatePattern(const materializr::FlatPattern& fp, double deg) {
    if (std::fabs(deg) < 1e-6) return fp;
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;
    auto grow = [&](const glm::dvec2& p) {
        minx = std::min(minx, p.x); miny = std::min(miny, p.y);
        maxx = std::max(maxx, p.x); maxy = std::max(maxy, p.y);
    };
    for (const auto& f : fp.faces) for (const auto& l : f.loops) for (const auto& p : l.pts) grow(p);
    for (const auto& fl : fp.folds) { grow(fl.a); grow(fl.b); }
    if (minx > maxx) return fp;
    const glm::dvec2 c{(minx + maxx) * 0.5, (miny + maxy) * 0.5};
    const double r = deg * M_PI / 180.0, cs = std::cos(r), sn = std::sin(r);
    auto rot = [&](glm::dvec2 p) { p -= c; return glm::dvec2{cs * p.x - sn * p.y, sn * p.x + cs * p.y} + c; };
    materializr::FlatPattern out = fp;
    for (auto& f : out.faces) for (auto& l : f.loops) for (auto& p : l.pts) p = rot(p);
    for (auto& fl : out.folds) { fl.a = rot(fl.a); fl.b = rot(fl.b); }
    return out;
}

// Page-tiling geometry shared by the PDF export and the viewer's page-break
// preview, so the overlay shows EXACTLY how the PDF will be split into sheets.
struct PdfTiling {
    double minx = 0, miny = 0, maxx = 0, maxy = 0;   // pattern bbox (mm)
    double pageWpt = 612, pageHpt = 792;             // page size (points)
    double pad = 5, margin = 12, strip = 12, overlap = 12;  // mm
    double cwMM = 0, chMM = 0, stepX = 0, stepY = 0; // tile content + step (mm)
    int nCols = 0, nRows = 0;
};
PdfTiling computePdfTiling(const materializr::FlatPattern& fp, bool a4) {
    PdfTiling t;
    t.minx = 1e300; t.miny = 1e300; t.maxx = -1e300; t.maxy = -1e300;
    auto grow = [&](const glm::dvec2& p) {
        t.minx = std::min(t.minx, p.x); t.miny = std::min(t.miny, p.y);
        t.maxx = std::max(t.maxx, p.x); t.maxy = std::max(t.maxy, p.y);
    };
    for (const auto& f : fp.faces) for (const auto& l : f.loops) for (const auto& p : l.pts) grow(p);
    for (const auto& fl : fp.folds) { grow(fl.a); grow(fl.b); }
    const double K = 72.0 / 25.4;
    t.pageWpt = a4 ? 595.28 : 612.0; t.pageHpt = a4 ? 841.89 : 792.0;
    const double pageWmm = t.pageWpt / K, pageHmm = t.pageHpt / K;
    t.cwMM = pageWmm - 2 * t.margin;
    t.chMM = pageHmm - 2 * t.margin - t.strip;
    t.stepX = std::max(10.0, t.cwMM - t.overlap);
    t.stepY = std::max(10.0, t.chMM - t.overlap);
    if (t.maxx < t.minx) return t;   // empty
    const double Wmm = (t.maxx - t.minx) + 2 * t.pad, Hmm = (t.maxy - t.miny) + 2 * t.pad;
    auto tiles = [&](double total, double content, double step) {
        return total <= content ? 1 : 1 + int(std::ceil((total - content) / step));
    };
    t.nCols = tiles(Wmm, t.cwMM, t.stepX);
    t.nRows = tiles(Hmm, t.chMM, t.stepY);
    return t;
}

// An alignment cross at a position (in drawing-mm) that falls inside a tile
// overlap - so it prints on both adjacent sheets at the same spot.
struct RegMark { double x, y; };
// Build the registration lattice for a tiling: crosses along every column- and
// row-overlap centreline (where adjacent sheets share content), with `spacingMm`
// filler marks between the seams so you can pick the density. The same drawing-mm
// point prints on every sheet it lands on, so the crosses line up directly.
// spacingMm ≤ 0 (or a single page) yields no marks.
std::vector<RegMark> computeRegMarks(const PdfTiling& T, double spacingMm) {
    std::vector<RegMark> out;
    if (spacingMm <= 0.0 || (T.nCols <= 1 && T.nRows <= 1)) return out;
    const double Wmm = (T.maxx - T.minx) + 2 * T.pad, Hmm = (T.maxy - T.miny) + 2 * T.pad;
    struct Line { double pos; bool seam; };
    auto buildLines = [&](double extent, const std::vector<double>& seams) {
        std::vector<Line> v;
        for (double p = spacingMm * 0.5; p < extent; p += spacingMm) v.push_back({p, false});
        for (double s : seams) v.push_back({s, true});
        std::sort(v.begin(), v.end(), [](const Line& a, const Line& b) { return a.pos < b.pos; });
        std::vector<Line> d;                 // drop a filler that nearly coincides with a seam
        for (const Line& l : v) {
            if (!d.empty() && std::fabs(d.back().pos - l.pos) < spacingMm * 0.4) {
                if (l.seam) d.back() = l;
                continue;
            }
            d.push_back(l);
        }
        return d;
    };
    std::vector<double> seamX, seamY;
    for (int c = 1; c < T.nCols; ++c) seamX.push_back(c * T.stepX + (T.cwMM - T.stepX) * 0.5);
    for (int r = 1; r < T.nRows; ++r) seamY.push_back(r * T.stepY + (T.chMM - T.stepY) * 0.5);
    const std::vector<Line> X = buildLines(Wmm, seamX);
    const std::vector<Line> Y = buildLines(Hmm, seamY);
    for (size_t i = 0; i < X.size(); ++i)
        for (size_t j = 0; j < Y.size(); ++j) {
            if (!X[i].seam && !Y[j].seam) continue;   // not in any overlap → useless
            out.push_back({X[i].pos, Y[j].pos});
        }
    return out;
}

// Write the flat pattern as a TILED, 1:1 (full-size) PDF: each page is a US
// Letter sheet carrying a slice of the pattern, with crop marks at the content
// corners, an overlap between tiles for assembly, and a 50 mm scale bar in the
// bottom strip so the print can be checked for true scale. Hand-rolled minimal
// PDF (vector line art only) - no external dependency, matching the SVG path.
bool writeFlatPatternPdf(const std::string& path, const materializr::FlatPattern& fp,
                         materializr::FoldMode foldMode, double thicknessMm, bool a4,
                         double regSpacingMm) {
    const PdfTiling T = computePdfTiling(fp, a4);
    if (T.nCols == 0) return false;
    const std::vector<RegMark> regMarks = computeRegMarks(T, regSpacingMm);

    const double K = 72.0 / 25.4;            // points per millimetre (1:1 scale)
    const double pad = T.pad, minx = T.minx, miny = T.miny;
    auto DX = [&](double x) { return (x - minx) + pad; };   // world → drawing mm (Y up)
    auto DY = [&](double y) { return (y - miny) + pad; };

    const double pageWpt = T.pageWpt, pageHpt = T.pageHpt;
    const double pageWmm = pageWpt / K;     // for the right-aligned tile label
    const double margin = T.margin, strip = T.strip;
    const double cwMM = T.cwMM, chMM = T.chMM, stepX = T.stepX, stepY = T.stepY;
    const int nCols = T.nCols, nRows = T.nRows;

    auto pageStream = [&](int col, int row) -> std::string {
        const double ox = col * stepX, oy = row * stepY;    // tile origin (drawing mm)
        auto PX = [&](double dxmm) { return (margin + (dxmm - ox)) * K; };
        auto PY = [&](double dymm) { return (margin + strip + (dymm - oy)) * K; };
        std::string s;
        // Clip to the tile's content rectangle.
        pdff(s, "q\n%.2f %.2f %.2f %.2f re W n\n", margin * K, (margin + strip) * K, cwMM * K, chMM * K);
        // Cut outline (black, closed loops).
        pdff(s, "0 0 0 RG 0.5 w\n");
        for (const auto& face : fp.faces)
            for (const auto& l : face.loops) {
                if (l.pts.size() < 2) continue;
                pdff(s, "%.2f %.2f m\n", PX(DX(l.pts[0].x)), PY(DY(l.pts[0].y)));
                for (size_t i = 1; i < l.pts.size(); ++i)
                    pdff(s, "%.2f %.2f l\n", PX(DX(l.pts[i].x)), PY(DY(l.pts[i].y)));
                pdff(s, "h\n");
            }
        pdff(s, "S\n");
        auto strokeSegs = [&](const std::vector<std::array<glm::dvec2, 2>>& segs) {
            for (const auto& sg : segs) {
                pdff(s, "%.2f %.2f m\n", PX(DX(sg[0].x)), PY(DY(sg[0].y)));
                pdff(s, "%.2f %.2f l\n", PX(DX(sg[1].x)), PY(DY(sg[1].y)));
            }
            pdff(s, "S\n");
        };
        if (foldMode == materializr::FoldMode::Score) {
            pdff(s, "0 0.4 1 RG 0.4 w [2 1] 0 d\n");                  // hinge centrelines
            { std::vector<std::array<glm::dvec2, 2>> segs;
              for (const auto& fl : fp.folds) segs.push_back({fl.a, fl.b}); strokeSegs(segs); }
            pdff(s, "[] 0 d\n1 0.5 0 RG 0.35 w\n");                   // bevel V-groove edges
            { std::vector<std::array<glm::dvec2, 2>> segs;
              for (const auto& fl : fp.folds) {
                  const double d = materializr::sheetFoldOffsetMm(thicknessMm, fl.foldAngleDeg);
                  if (d < 1e-3) continue;
                  glm::dvec2 a1, b1, a2, b2; foldOffsetLines(fl, d, a1, b1, a2, b2);
                  segs.push_back({a1, b1}); segs.push_back({a2, b2});
              }
              strokeSegs(segs); }
        } else if (foldMode == materializr::FoldMode::Miter) {
            pdff(s, "1 0.5 0 RG 0.4 w\n");                            // mitre cut edges
            std::vector<std::array<glm::dvec2, 2>> segs;
            for (const auto& fl : fp.folds) {
                const double d = materializr::sheetFoldOffsetMm(thicknessMm, fl.foldAngleDeg);
                glm::dvec2 a1, b1, a2, b2; foldOffsetLines(fl, std::max(d, 1e-3), a1, b1, a2, b2);
                segs.push_back({a1, b1}); segs.push_back({a2, b2});
            }
            strokeSegs(segs);
        }
        // Registration crosses in the tile OVERLAPS: the same drawing-mm point
        // prints on both adjacent sheets (the clip keeps each page's share), so
        // overlaying the sheets until the crosses coincide gives precise fitment.
        if (!regMarks.empty()) {
            pdff(s, "1 0 1 RG 0.4 w\n");                  // magenta stroke
            const double regArm = 4.0;                    // mm half-length of each arm
            for (const RegMark& m : regMarks) {
                if (m.x < ox - 1 || m.x > ox + cwMM + 1 || m.y < oy - 1 || m.y > oy + chMM + 1) continue;
                const double px = PX(m.x), py = PY(m.y);
                pdff(s, "%.2f %.2f m %.2f %.2f l S\n", px - regArm * K, py, px + regArm * K, py);
                pdff(s, "%.2f %.2f m %.2f %.2f l S\n", px, py - regArm * K, px, py + regArm * K);
            }
        }
        pdff(s, "Q\n");   // end clip

        // Crop marks just outside the content rectangle's four corners.
        pdff(s, "0 0 0 RG 0.3 w\n");
        const double x0 = margin * K, y0 = (margin + strip) * K;
        const double x1 = x0 + cwMM * K, y1 = y0 + chMM * K, t = 6.0;
        auto seg = [&](double ax, double ay, double bx, double by) {
            pdff(s, "%.2f %.2f m %.2f %.2f l S\n", ax, ay, bx, by);
        };
        seg(x0 - t, y0, x0, y0); seg(x0, y0 - t, x0, y0);            // bottom-left
        seg(x1, y0, x1 + t, y0); seg(x1, y0 - t, x1, y0);            // bottom-right
        seg(x0 - t, y1, x0, y1); seg(x0, y1, x0, y1 + t);            // top-left
        seg(x1, y1, x1 + t, y1); seg(x1, y1, x1, y1 + t);            // top-right

        // 50 mm scale bar in the bottom strip + caption + tile label.
        const double by = (margin + strip * 0.5) * K, bx0 = margin * K, bx1 = (margin + 50.0) * K;
        pdff(s, "0 0 0 RG 0.8 w\n");
        seg(bx0, by, bx1, by);
        seg(bx0, by - 3, bx0, by + 3); seg(bx1, by - 3, bx1, by + 3);
        pdff(s, "BT /F1 8 Tf %.2f %.2f Td (50 mm \\(5 cm\\) - verify print scale) Tj ET\n",
             (margin + 54.0) * K, by - 3.0);
        pdff(s, "BT /F1 8 Tf %.2f %.2f Td (Tile %d,%d of %dx%d  -  1:1  Materializr) Tj ET\n",
             (pageWmm - margin - 62.0) * K, by - 3.0, col + 1, row + 1, nCols, nRows);
        return s;
    };

    // Assemble the PDF: 1=Catalog, 2=Pages, 3=Font, then a Page+Contents pair per tile.
    std::vector<std::pair<int, int>> order;     // (col,row), row-major top is row 0
    for (int r = 0; r < nRows; ++r) for (int c = 0; c < nCols; ++c) order.push_back({c, r});
    const int nPages = int(order.size());
    const int numObjs = 3 + 2 * nPages;
    std::vector<size_t> off(numObjs + 1, 0);
    std::string pdf = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    auto obj = [&](int n, const std::string& body) {
        off[n] = pdf.size();
        pdf += std::to_string(n) + " 0 obj\n" + body + "\nendobj\n";
    };
    obj(1, "<< /Type /Catalog /Pages 2 0 R >>");
    std::string kids;
    for (int i = 0; i < nPages; ++i) kids += std::to_string(4 + 2 * i) + " 0 R ";
    obj(2, "<< /Type /Pages /Count " + std::to_string(nPages) + " /Kids [ " + kids + "] >>");
    obj(3, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
    char mb[64];
    std::snprintf(mb, sizeof mb, "[0 0 %.2f %.2f]", pageWpt, pageHpt);
    for (int i = 0; i < nPages; ++i) {
        std::string cs = pageStream(order[i].first, order[i].second);
        if (cs.empty() || cs.back() != '\n') cs += "\n";
        const int pageN = 4 + 2 * i, contN = 5 + 2 * i;
        obj(pageN, std::string("<< /Type /Page /Parent 2 0 R /MediaBox ") + mb +
                   " /Resources << /Font << /F1 3 0 R >> >> /Contents " + std::to_string(contN) + " 0 R >>");
        obj(contN, "<< /Length " + std::to_string(cs.size()) + " >>\nstream\n" + cs + "endstream");
    }
    const size_t xref = pdf.size();
    pdf += "xref\n0 " + std::to_string(numObjs + 1) + "\n0000000000 65535 f \n";
    for (int n = 1; n <= numObjs; ++n) {
        char b[32]; std::snprintf(b, sizeof b, "%010zu 00000 n \n", off[n]); pdf += b;
    }
    pdf += "trailer\n<< /Size " + std::to_string(numObjs + 1) + " /Root 1 0 R >>\nstartxref\n"
         + std::to_string(xref) + "\n%%EOF\n";

    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(pdf.data(), 1, pdf.size(), f);
    std::fclose(f);
    return true;
}

} // namespace

void Application::beginUnfoldDialog() {
    std::vector<TopoDS_Face> faces;
    int bodyId = -1;

    // Prefer an explicit FACE selection - unfold just the faces of one panel
    // (e.g. a wing's top skin), not the whole closed body. Falls back to the
    // whole body only when no faces are picked.
    if (m_selection)
        for (const auto& e : m_selection->getSelection())
            if (e.type == SelectionType::Face && !e.shape.IsNull() &&
                e.shape.ShapeType() == TopAbs_FACE) {
                faces.push_back(TopoDS::Face(e.shape));
                if (bodyId < 0) bodyId = e.bodyId;
            }

    if (faces.empty()) {
        if (m_selection)
            for (const auto& e : m_selection->getSelection())
                if (e.type == SelectionType::Body && e.bodyId >= 0) { bodyId = e.bodyId; break; }
        if (bodyId < 0) {
            showToast(materializr::tr("Select a body, or pick the faces of one panel, to unfold."));
            return;
        }
        TopoDS_Shape shape;
        try { shape = m_document->getBody(bodyId); } catch (...) {}
        if (shape.IsNull()) { showToast(materializr::tr("Select a body to unfold.")); return; }
        for (TopExp_Explorer ex(shape, TopAbs_FACE); ex.More(); ex.Next())
            faces.push_back(TopoDS::Face(ex.Current()));
    }

    m_unfoldSourceFaces = faces;
    m_unfoldBodyId = bodyId;
    if (m_document->isBodySheet(bodyId)) {
        const materializr::SheetSpec s = m_document->getBodySheet(bodyId);
        m_unfoldRigidity = s.rigidity;
        m_unfoldThicknessMm = float(s.thicknessMm);
    } else {
        materializr::SheetSpec s;
        s.isSheet = true;
        s.rigidity = m_unfoldRigidity;
        s.thicknessMm = m_unfoldThicknessMm;
        m_document->setBodySheet(bodyId, s);
    }
    m_unfoldConformal = false;   // default to the developable net; conformal is opt-in
    m_unfoldRotationDeg = 0.0f;   // start each unfold un-rotated
    recomputeUnfold();
    if (!m_unfoldPattern || !m_unfoldPattern->ok) {
        const std::string w = m_unfoldPattern ? m_unfoldPattern->warning : std::string();
        showToast(materializr::trFormat("Couldn't unfold that: %s",
                                         materializr::tr(w.empty() ? "nothing to flatten." : w.c_str())));
        m_unfoldSourceFaces.clear();
        return;
    }
    m_unfoldDialogActive = true;
}

void Application::recomputeUnfold() {
    if (m_unfoldSourceFaces.empty()) { m_unfoldPattern.reset(); return; }
    // All-planar selection (a box, faceted panels) → the face-net engine, which
    // spanning-trees the faces into a connected net with proper cut outlines even
    // for a CLOSED body. Any curved face → the mesh engine (tessellate + unroll),
    // where the bevel cap drives how finely a curve is diced into score lines.
    bool allPlanar = true;
    for (const TopoDS_Face& f : m_unfoldSourceFaces)
        if (BRepAdaptor_Surface(f).GetType() != GeomAbs_Plane) { allPlanar = false; break; }

    if (allPlanar) {
        m_unfoldPattern = std::make_unique<materializr::FlatPattern>(
            materializr::unfoldPlanarFaces(m_unfoldSourceFaces));
    } else if (m_unfoldConformal) {
        // Conformal (LSCM) unwrap → one stretchy piece. Falls back to the
        // developable face-net if LSCM can't map it (e.g. a closed surface).
        auto fp = materializr::unfoldConformal(m_unfoldSourceFaces, m_unfoldMaxBevelDeg, 1.0);
        if (!fp.ok)
            fp = materializr::unfoldDevelopableNet(m_unfoldSourceFaces, m_unfoldMaxBevelDeg, 1.0);
        m_unfoldPattern = std::make_unique<materializr::FlatPattern>(std::move(fp));
    } else {
        // Papercraft net: unroll each face on its own and hinge whole faces along
        // shared edges (keeps cone/cylinder seams open, joins panels to the flat
        // face they border - no triangle-soup jumble). Falls back to the raw mesh
        // unfold only if the net engine produces nothing.
        auto fp = materializr::unfoldDevelopableNet(m_unfoldSourceFaces, m_unfoldMaxBevelDeg, 1.0);
        if (!fp.ok)
            fp = materializr::unfoldFaces(m_unfoldSourceFaces, m_unfoldMaxBevelDeg, 1.0);
        m_unfoldPattern = std::make_unique<materializr::FlatPattern>(std::move(fp));
    }
}

void Application::renderUnfoldDialog() {
    if (!m_unfoldDialogActive || !m_unfoldPattern) return;

    materializr::toolDialogPlace(uiScale());
    ImGui::SetNextWindowSize(uiSz(560, 580), ImGuiCond_Appearing);
    if (!materializr::toolDialogBegin("Flat Pattern", &m_unfoldDialogActive,
                                      ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    materializr::toolDialogRemember(uiScale());

    // Persist the current rigidity/thickness back onto the source body.
    auto persistSheet = [&]() {
        if (m_unfoldBodyId < 0) return;
        materializr::SheetSpec s;
        s.isSheet = true;
        s.rigidity = m_unfoldRigidity;
        s.thicknessMm = m_unfoldThicknessMm;
        m_document->setBodySheet(m_unfoldBodyId, s);
    };

    // Rigidity (not a specific material) drives how folds are processed.
    const char* rigs[] = {materializr::tr("Pliable"), materializr::tr("Semi-rigid"),
                          materializr::tr("Rigid")};
    int ri = static_cast<int>(m_unfoldRigidity);
    ImGui::SetNextItemWidth(140.0f);
    if (ImGui::Combo(materializr::tr("Material"), &ri, rigs, 3)) {
        m_unfoldRigidity = static_cast<materializr::Rigidity>(ri);
        // Material only drives the fold marks (score / bevel / mitre) - it no
        // longer flips the unwrap algorithm; Conformal stays as the user set it.
        persistSheet();
        recomputeUnfold();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", materializr::rigidityHint(m_unfoldRigidity));

    const materializr::FoldMode fm = materializr::foldModeFor(m_unfoldRigidity);

    // Thickness sets the bevel/mitre setback; irrelevant for pliable (boundary only).
    if (fm != materializr::FoldMode::None) {
        ImGui::SetNextItemWidth(120.0f);
        if (materializr::lengthField(materializr::trFormat("Thickness (%s)", materializr::unitSuffix()).c_str(), &m_unfoldThicknessMm)) {
            m_unfoldThicknessMm = std::clamp(m_unfoldThicknessMm, 0.1f, 50.0f);
            persistSheet();
        }
        ImGui::SameLine();
        ImGui::TextDisabled(fm == materializr::FoldMode::Score
                            ? "→ V-groove bevels" : "→ mitre setback");
    }

    // Curve detail: how finely a curved surface is faceted. Drives the number of
    // score lines AND the number of cut fragments/pieces - so it matters in every
    // material (a coarser setting = bigger, fewer facets), which is why it's
    // always shown, not just when there are folds.
    ImGui::SetNextItemWidth(160.0f);
    if (ImGui::SliderFloat(materializr::tr("Curve detail"), &m_unfoldMaxBevelDeg, 2.0f, 40.0f, "%.0f°"))
        recomputeUnfold();
    ImGui::SetItemTooltip("%s", materializr::tr("How finely curved surfaces are faceted (max angle per facet). Larger = coarser: fewer, bigger pieces/score lines. Smaller = closer to the true curve but many more cuts."));

    // Conformal (LSCM) unwrap: one connected stretchy piece for a doubly-curved
    // surface, instead of splitting into developable pieces. Best for materials
    // that conform (vinyl, Monokote, fabric); the cost is some area stretch.
    if (ImGui::Checkbox(materializr::tr("Conformal unwrap (stretch to fit)"), &m_unfoldConformal))
        recomputeUnfold();
    ImGui::SetItemTooltip("%s", materializr::tr("LSCM, like a Blender UV unwrap. One connected piece with the distortion spread out - cut it and let a pliable material stretch to shape. Off = accurate developable pieces (for rigid stock)."));

    // Bind AFTER any recompute above (recomputeUnfold replaces m_unfoldPattern).
    if (!m_unfoldPattern) { ImGui::End(); return; }
    const materializr::FlatPattern& fp = *m_unfoldPattern;

    if (fm == materializr::FoldMode::None) {
        ImGui::Text("%s", materializr::tr("Boundary cut only"));
    } else {
        ImGui::Text(materializr::tr("%zu fold/score line%s"), fp.folds.size(), fp.folds.size() == 1 ? "" : "s");
        // ~30 score lines on one piece is the practical ceiling for any material
        // (holes don't count). Past that, suggest coarsening or splitting.
        if (fp.folds.size() > 30) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f), "%s", materializr::tr("  - a lot to cut; coarsen the bevel or split the piece"));
        }
    }
    if (fp.hasOverlap) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f), "%s", materializr::tr("  ⚠ net overlaps - may need cutting into pieces"));
    }
    // Developability: ~0 = unrolls exactly; large = doubly-curved.
    if (m_unfoldConformal) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 360.0f);
        if (fp.distortionPct > 150.0)
            // Hundreds of % stretch = the surface can't be conformally flattened in
            // one piece (a closed solid, or something far too curved). Steer back to
            // the developable net rather than present an unusable squashed blob.
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.3f, 1.0f),
                materializr::tr("⚠ Can't flatten this in one piece (%.0f%% stretch - it'd be a squashed blob). Untick \"Conformal unwrap\" for accurate developable pieces."),
                fp.distortionPct);
        else if (fp.distortionPct > 0.5)
            ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f),
                materializr::tr("Conformal unwrap - one piece, up to %.0f%% area stretch (a pliable material takes up the difference)."), fp.distortionPct);
        else
            ImGui::TextDisabled("%s", materializr::tr("Conformal unwrap - one piece, ~no stretch."));
        ImGui::PopTextWrapPos();
    } else if (fp.curvatureDeg > 12.0) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 360.0f);
        ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.3f, 1.0f),
            materializr::tr("⚠ Doubly-curved (~%.0f° total) - won't lie flat as accurate developable pieces. Tick \"Conformal unwrap\" for one stretchy piece, or split into developable strips."), fp.curvatureDeg);
        ImGui::PopTextWrapPos();
    } else if (fp.curvatureDeg > 1.5) {
        ImGui::TextDisabled(materializr::tr("Nearly developable (~%.1f° curvature)."), fp.curvatureDeg);
    } else {
        ImGui::TextDisabled("%s", materializr::tr("Developable - unrolls exactly."));
    }

    // ── Layout: rotate the pattern + preview the PDF page split ──
    ImGui::SetNextItemWidth(150);
    ImGui::SliderFloat(materializr::tr("Rotate"), &m_unfoldRotationDeg, -180.0f, 180.0f, "%.0f°");
    ImGui::SameLine();
    if (ImGui::Button("-", materializr::uiSz(24, 0))) { m_unfoldRotationDeg -= 1.0f; if (m_unfoldRotationDeg < -180.0f) m_unfoldRotationDeg += 360.0f; }
    ImGui::SetItemTooltip("%s", materializr::tr("Rotate -1°"));
    ImGui::SameLine();
    if (ImGui::Button("+", materializr::uiSz(24, 0))) { m_unfoldRotationDeg += 1.0f; if (m_unfoldRotationDeg > 180.0f) m_unfoldRotationDeg -= 360.0f; }
    ImGui::SetItemTooltip("%s", materializr::tr("Rotate +1°"));
    ImGui::SameLine();
    if (ImGui::Button("+90°")) {
        m_unfoldRotationDeg += 90.0f;
        if (m_unfoldRotationDeg > 180.0f) m_unfoldRotationDeg -= 360.0f;
    }
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Auto-fit"))) {
        // Search orientations for the one needing the fewest pages (tie → least
        // wasted sheet area). Rotates the ORIGINAL pattern by each absolute angle.
        const PdfTiling cur = computePdfTiling(rotatePattern(fp, m_unfoldRotationDeg), m_unfoldPageA4);
        int bestPages = std::max(1, cur.nCols * cur.nRows);
        double bestWaste = 1e300; float bestAng = m_unfoldRotationDeg;
        for (int a = 0; a < 180; a += 3) {
            const PdfTiling t = computePdfTiling(rotatePattern(fp, double(a)), m_unfoldPageA4);
            if (t.nCols == 0) continue;
            const int pages = t.nCols * t.nRows;
            const double waste = pages * t.cwMM * t.chMM - (t.maxx - t.minx) * (t.maxy - t.miny);
            if (pages < bestPages || (pages == bestPages && waste < bestWaste - 1e-6)) {
                bestPages = pages; bestWaste = waste; bestAng = float(a);
            }
        }
        m_unfoldRotationDeg = bestAng;
    }
    ImGui::SetItemTooltip("%s", materializr::tr("Rotate to the orientation that needs the fewest PDF pages."));

    // The rotated pattern drives the canvas AND the exporters - what you see is
    // what you get.
    const materializr::FlatPattern rfp = rotatePattern(fp, m_unfoldRotationDeg);
    const PdfTiling tiling = computePdfTiling(rfp, m_unfoldPageA4);

    // ── 2D canvas ──
    ImVec2 avail = ImGui::GetContentRegionAvail();
    // Leave room for the two control rows below (page-size combo + export buttons).
    avail.y -= 2.0f * ImGui::GetFrameHeightWithSpacing() + 8.0f;
    if (avail.y < 80.0f) avail.y = 80.0f;
    ImGui::BeginChild("flatcanvas", avail, true);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 cmin = ImGui::GetCursorScreenPos();
    const ImVec2 csz = ImGui::GetContentRegionAvail();

    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;
    for (const auto& face : rfp.faces)
        for (const auto& l : face.loops)
            for (const auto& p : l.pts) {
                minx = std::min(minx, p.x); miny = std::min(miny, p.y);
                maxx = std::max(maxx, p.x); maxy = std::max(maxy, p.y);
            }
    // With the page grid shown, fit the view to the whole sheet extent so every
    // page is visible; otherwise fit to the pattern alone.
    // Only the PDF (tiled) export has page breaks - SVG is one 1:1 file, so its
    // preview stays clean (no "ghost paper edge" lines to confuse).
    const bool showGrid = (m_unfoldExportFmt == 1) && tiling.nCols > 0;
    auto regSpacingFor = [](int d) -> double {
        switch (d) { case 1: return 90.0; case 2: return 55.0; case 3: return 32.0; default: return 0.0; }
    };
    const double regSpacing = showGrid ? regSpacingFor(m_unfoldRegDensity) : 0.0;
    double gx0 = minx, gy0 = miny, gx1 = maxx, gy1 = maxy;
    if (showGrid) {
        gx0 = std::min(gx0, tiling.minx - tiling.pad);
        gy0 = std::min(gy0, tiling.miny - tiling.pad);
        gx1 = std::max(gx1, tiling.minx - tiling.pad + (tiling.nCols - 1) * tiling.stepX + tiling.cwMM);
        gy1 = std::max(gy1, tiling.miny - tiling.pad + (tiling.nRows - 1) * tiling.stepY + tiling.chMM);
    }
    if (minx <= maxx) {
        const double pw = std::max(1e-6, gx1 - gx0);
        const double ph = std::max(1e-6, gy1 - gy0);
        const double sc = std::min((csz.x - 20) / pw, (csz.y - 20) / ph);
        const double ox = cmin.x + (csz.x - pw * sc) * 0.5;
        const double oy = cmin.y + (csz.y - ph * sc) * 0.5;
        auto S = [&](const glm::dvec2& p) {
            return ImVec2(float(ox + (p.x - gx0) * sc),
                          float(oy + (gy1 - p.y) * sc)); // flip Y
        };
        const ImU32 cutCol   = IM_COL32(230, 230, 235, 255);
        const ImU32 scoreCol = IM_COL32(80, 150, 255, 255);   // hinge centreline
        const ImU32 bevelCol = IM_COL32(255, 140, 40, 255);   // V-groove / mitre edges

        // Page-break grid behind the pattern: each rect is one PDF page's content
        // area at 1:1 (adjacent pages overlap by the assembly margin).
        if (showGrid) {
            const ImU32 pageCol = IM_COL32(90, 200, 230, 70);
            for (int r = 0; r < tiling.nRows; ++r)
                for (int c = 0; c < tiling.nCols; ++c) {
                    const double tx0 = tiling.minx - tiling.pad + c * tiling.stepX;
                    const double ty0 = tiling.miny - tiling.pad + r * tiling.stepY;
                    const ImVec2 a = S({tx0, ty0}), b = S({tx0 + tiling.cwMM, ty0 + tiling.chMM});
                    dl->AddRect(ImVec2(std::min(a.x, b.x), std::min(a.y, b.y)),
                                ImVec2(std::max(a.x, b.x), std::max(a.y, b.y)), pageCol, 0.0f, 0, 1.0f);
                }
        }

        for (const auto& face : rfp.faces)
            for (const auto& l : face.loops) {
                for (size_t i = 0; i + 1 < l.pts.size(); ++i)
                    dl->AddLine(S(l.pts[i]), S(l.pts[i + 1]), cutCol, 1.5f);
                if (l.pts.size() >= 3)
                    dl->AddLine(S(l.pts.back()), S(l.pts.front()), cutCol, 1.5f);
            }

        if (fm != materializr::FoldMode::None) {
            for (const auto& fl : rfp.folds) {
                if (fm == materializr::FoldMode::Score)
                    dl->AddLine(S(fl.a), S(fl.b), scoreCol, 1.0f);  // hinge line
                const double d = materializr::sheetFoldOffsetMm(m_unfoldThicknessMm,
                                                                fl.foldAngleDeg);
                if (d < 1e-3 && fm == materializr::FoldMode::Score) continue;
                glm::dvec2 a1, b1, a2, b2;
                foldOffsetLines(fl, std::max(d, 1e-3), a1, b1, a2, b2);
                dl->AddLine(S(a1), S(b1), bevelCol, 1.0f);        // bevel / mitre edges
                dl->AddLine(S(a2), S(b2), bevelCol, 1.0f);
            }
        }

        // Labelled registration crosses in the overlaps (same lattice the PDF
        // exports), so the density choice is visible before printing.
        if (regSpacing > 0.0) {
            const ImU32 regCol = IM_COL32(230, 90, 230, 220);
            for (const RegMark& m : computeRegMarks(tiling, regSpacing)) {
                const ImVec2 cc = S({m.x + tiling.minx - tiling.pad, m.y + tiling.miny - tiling.pad});
                dl->AddLine(ImVec2(cc.x - 4, cc.y), ImVec2(cc.x + 4, cc.y), regCol, 1.0f);
                dl->AddLine(ImVec2(cc.x, cc.y - 4), ImVec2(cc.x, cc.y + 4), regCol, 1.0f);
            }
        }
    }
    if (showGrid) {
        const int pages = tiling.nCols * tiling.nRows;
        char buf[96];
        std::snprintf(buf, sizeof buf, "PDF: %d page%s  (%d x %d, %s)", pages, pages == 1 ? "" : "s",
                      tiling.nCols, tiling.nRows, m_unfoldPageA4 ? "A4" : "Letter");
        dl->AddText(ImVec2(cmin.x + 6, cmin.y + 6), IM_COL32(150, 215, 235, 230), buf);
    }
    ImGui::EndChild();

    // ── Export ──
    // Format picks both the output AND the preview above: SVG = one 1:1 file
    // (clean preview), PDF = tiled sheets (page grid shown). PDF also gets a
    // page-size choice.
    ImGui::SetNextItemWidth(190);
    ImGui::Combo(materializr::tr("Format"), &m_unfoldExportFmt, "SVG - one 1:1 file\0PDF - tiled, printable\0");
    if (m_unfoldExportFmt == 1) {
        ImGui::SameLine();
        int pg = m_unfoldPageA4 ? 1 : 0;
        ImGui::SetNextItemWidth(110);
        if (ImGui::Combo(materializr::tr("Page"), &pg, "US Letter\0A4\0")) m_unfoldPageA4 = (pg == 1);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        ImGui::Combo(materializr::tr("Marks"), &m_unfoldRegDensity, "None\0Sparse\0Normal\0Dense\0");
        ImGui::SetItemTooltip("%s", materializr::tr("Alignment crosses in the page overlaps for precise assembly."));
    }
    if (touchui::confirmTap(ImGui::Button(materializr::tr("Export…"), materializr::uiSz(110, 0)))) {
        const double th = m_unfoldThicknessMm;
        const materializr::FlatPattern pat = rfp;  // rotated copy; dialog may recompute later
        if (m_unfoldExportFmt == 0) {
            materializr::FileDialogs::exportFile(
                "Export Flat Pattern", "flat-pattern.svg", "image/svg+xml",
                {{"SVG Files", "*.svg"}},
                [pat, fm, th](const std::string& path) {
                    return writeFlatPatternSvg(path, pat, fm, th);
                });
        } else {
            const bool a4 = m_unfoldPageA4;
            const double regSp = regSpacing;
            materializr::FileDialogs::exportFile(
                "Export Flat Pattern (tiled 1:1)", "flat-pattern.pdf", "application/pdf",
                {{"PDF Files", "*.pdf"}},
                [pat, fm, th, a4, regSp](const std::string& path) {
                    return writeFlatPatternPdf(path, pat, fm, th, a4, regSp);
                });
        }
    }
    ImGui::SetItemTooltip(m_unfoldExportFmt == 0
        ? "One full-size (1:1) SVG for a laser/CNC bed."
        : "Tiled, full-size (1:1) PDF with crop marks, a 50 mm scale bar, and "
          "registration crosses in the overlaps for precise assembly.");
    ImGui::SameLine();
    if (ImGui::Button(materializr::tr("Close"), materializr::uiSz(90, 0))) m_unfoldDialogActive = false;

    ImGui::End();
}

// ─── Landing page ────────────────────────────────────────────────────────────

namespace {
// thumbs/<fnv1a64(ref)>.png under the platform pref path. The hash keys content://
// URIs and filesystem paths alike; collisions are astronomically unlikely and
// cost only a wrong tile picture.
std::string thumbCacheFile(const std::string& ref) {
    const std::string base = platformPrefPath();
    if (base.empty()) return {};
    std::string dir = base + "thumbs";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : ref) { h ^= c; h *= 1099511628211ull; }
    char name[24];
    std::snprintf(name, sizeof(name), "%016llx", static_cast<unsigned long long>(h));
    return dir + "/" + name + ".png";
}
} // namespace

void Application::cacheProjectThumbnail(const std::string& ref,
                                        const std::vector<uint8_t>& png) {
    if (ref.empty() || png.empty()) return;
    const std::string path = thumbCacheFile(ref);
    if (path.empty()) return;
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (f) f.write(reinterpret_cast<const char*>(png.data()),
                   static_cast<std::streamsize>(png.size()));
}

// Is the cached PNG at least as new as the project it came from? Peeking a
// thumbnail costs a full gunzip of the whole project (the section sits after
// the body blocks), so the cache is the difference between "inflate 10
// projects on every launch" and "inflate each one once, ever". An mtime
// comparison is two stats and needs no format change; a re-saved project is
// newer than its cache and gets peeked again.
bool Application::thumbCacheFresh(const std::string& ref) const {
    if (ref.rfind("content:", 0) == 0) return true;  // no cheap stat via SAF
    const std::string path = thumbCacheFile(ref);
    if (path.empty()) return false;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return false;
    auto cached = std::filesystem::last_write_time(path, ec);
    if (ec) return false;
    auto src = std::filesystem::last_write_time(ref, ec);
    if (ec) return true;   // project unreadable - a stale tile beats none
    return cached >= src;
}

bool Application::readCachedThumbnail(const std::string& ref,
                                      std::vector<uint8_t>& png) {
    const std::string path = thumbCacheFile(ref);
    if (path.empty()) return false;
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    png.assign(std::istreambuf_iterator<char>(f),
               std::istreambuf_iterator<char>());
    return !png.empty();
}

// Upload one decoded RGBA image as a GL texture. Main thread only.
static GLuint uploadThumbTexture(const DecodedImage& img) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width, img.height,
                 0, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return tex;
}

void Application::showLandingPage(bool fromStartup) {
    if (!m_landingPage) return;
    // Going to the Home Screen from a tab is leaving that tab: remember it, so closing
    // whatever is opened from here comes back to it, or to Home, in the order visited
    // (#184).
    if (!fromStartup && !m_landingPage->isVisible() && m_activeSession < m_sessions.size())
        pushTabBackStack(m_sessions[m_activeSession].get());
    m_landingPage->setCanDismiss(!fromStartup);
    // Tiles go up IMMEDIATELY: refs + names from the MRU, plus any preview the
    // cache can serve straight away (a small PNG read). Anything that needs
    // the project file itself is left blank and filled in by a worker - a peek
    // gunzips the WHOLE project to read one line near the end of the body
    // blocks, so doing ten of them inline froze startup for seconds on big
    // projects, and again on every return to the home screen.
    std::vector<std::string> misses;
    std::vector<LandingPage::Entry> entries;
    entries.reserve(m_recentProjects.size());
    for (const auto& rp : m_recentProjects) {
        LandingPage::Entry e;
        e.ref = rp.ref;
        e.name = rp.name.empty() ? rp.ref : rp.name;
        std::vector<uint8_t> png;
        if (thumbCacheFresh(rp.ref) && readCachedThumbnail(rp.ref, png)) {
            DecodedImage img;
            if (decodeImage(png.data(), png.size(), img))
                e.tex = uploadThumbTexture(img);
        } else if (rp.ref.rfind("content:", 0) != 0) {
            // Only filesystem refs can be peeked; a content: URI has no cheap
            // read path through SAF, so it keeps whatever the cache holds
            // (written when the project was last opened or saved).
            misses.push_back(rp.ref);
            if (readCachedThumbnail(rp.ref, png)) {   // stale, but better than
                DecodedImage img;                     // an empty tile meanwhile
                if (decodeImage(png.data(), png.size(), img))
                    e.tex = uploadThumbTexture(img);
            }
        }
        entries.push_back(std::move(e));
    }
    m_landingPage->setEntries(std::move(entries));
    m_landingPage->setVisible(true);
    startThumbnailPeeks(misses);
}

// Peek the projects the cache couldn't serve, off the UI thread. Results are
// dropped in a shared queue and drained by drainThumbnailPeeks() on the main
// thread, which owns the GL context. The job is shared_ptr-held and carries a
// cancel flag, so a landing page that closes (or a second show) abandons the
// old worker's results instead of racing them.
void Application::startThumbnailPeeks(const std::vector<std::string>& refs) {
    if (m_thumbJob) m_thumbJob->cancel = true;   // supersede any earlier show
    m_thumbJob.reset();
    if (refs.empty()) return;
    auto job = std::make_shared<ThumbJob>();
    m_thumbJob = job;
    // DETACHED, deliberately not std::async: destroying the previous future
    // would BLOCK the main thread until that worker finished, and the cancel
    // flag can only be seen between files - mid-inflate of a 100MB project it
    // would stall exactly the startup this exists to keep smooth. The job is
    // shared_ptr-owned, so the thread never touches Application state.
    std::thread([job, refs]() {
        for (const auto& ref : refs) {
            if (job->cancel) return;
            std::vector<uint8_t> png;
            if (!ProjectIO::peekThumbnail(ref, png)) continue;
            // Cache it so this file is never inflated again (until re-saved).
            // Temp-then-rename: this thread is detached, so process exit can
            // kill it mid-write, and a torn PNG would be served as a real
            // cache hit forever after.
            const std::string path = thumbCacheFile(ref);
            if (!path.empty()) {
                const std::string tmp = path + ".tmp";
                bool wrote = false;
                {
                    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                    if (f) {
                        f.write(reinterpret_cast<const char*>(png.data()),
                                static_cast<std::streamsize>(png.size()));
                        wrote = f.good();
                    }
                }
                std::error_code ec;
                if (wrote) std::filesystem::rename(tmp, path, ec);
                else       std::filesystem::remove(tmp, ec);
            }
            DecodedImage img;
            if (!decodeImage(png.data(), png.size(), img)) continue;
            if (job->cancel) return;
            std::lock_guard<std::mutex> lk(job->mutex);
            job->done.push_back({ref, std::move(img)});
        }
    }).detach();
}

// Main thread: hand any finished peeks to the landing page as GL textures.
void Application::drainThumbnailPeeks() {
    if (!m_thumbJob || !m_landingPage) return;
    std::vector<ThumbResult> batch;
    {
        std::lock_guard<std::mutex> lk(m_thumbJob->mutex);
        batch.swap(m_thumbJob->done);
    }
    for (auto& r : batch)
        m_landingPage->setEntryTexture(r.ref, uploadThumbTexture(r.img));
}

void Application::exportRecentProjectAs(const std::string& ref,
                                        const std::string& name, bool asStl) {
    // The deliberate CHEAP export model (Steve, 2026-07-27): read the file's
    // baked final bodies into a scratch Document and hand them to the normal
    // exporters. Nothing parametric crosses a file boundary.
    std::string path = ref;
#if defined(MZ_MOBILE)
    if (ref.rfind("content:", 0) == 0) {
        path = materializr::mobileOpenUri(ref);
        if (path.empty()) {
            showToast(materializr::trFormat("Couldn't read \"%s\" - access may have been revoked.", name));
            return;
        }
    }
#endif
    // shared_ptr: the save dialog's callback runs frames later; the scratch
    // document must outlive this function.
    auto doc = std::make_shared<Document>();
    auto res = ProjectIO::load(path, *doc);
    if (!res.success) {
        showToast(materializr::trFormat("Couldn't read \"%s\" for export.", name));
        return;
    }
    if (doc->getAllBodyIds().empty()) {
        showToast(materializr::trFormat("\"%s\" has no bodies to export.", name));
        return;
    }
    // Default filename = the project's name minus its extension, with the
    // same character sanitising the body-STL export applies.
    std::string base = std::filesystem::path(name).stem().string();
    if (base.empty()) base = "export";
    for (char& c : base)
        if (std::strchr("\\/:*?\"<>|", c)) c = '_';

    if (asStl) {
        FileDialogs::saveFile("Export STL", base + ".stl",
            {{"STL Files", "*.stl"}},
            [this, doc](const std::string& p) {
                if (p.empty()) return;
                std::string out = p;
                if (std::filesystem::path(out).extension() != ".stl") out += ".stl";
                auto r = StlExport::exportFile(out, *doc);
                showToast(r.success ? materializr::trFormat("Exported %s",
                                          std::filesystem::path(out).filename().string())
                                    : std::string(materializr::tr("Export failed - see log")));
                if (!r.success)
                    std::fprintf(stderr, "Export failed: %s\n",
                                 r.errorMessage.c_str());
            });
    } else {
        FileDialogs::saveFile("Export STEP", base + ".step",
            {{"STEP Files", "*.step *.stp"}},
            [this, doc](const std::string& p) {
                if (p.empty()) return;
                std::string out = p;
                std::string ext = std::filesystem::path(out).extension().string();
                if (ext != ".step" && ext != ".stp") out += ".step";
                auto r = StepIO::exportFile(out, *doc);
                showToast(r.success ? materializr::trFormat("Exported %s",
                                          std::filesystem::path(out).filename().string())
                                    : std::string(materializr::tr("Export failed - see log")));
                if (!r.success)
                    std::fprintf(stderr, "Export failed: %s\n",
                                 r.errorMessage.c_str());
            });
    }
}

bool Application::landingPageUp() const {
    return m_landingPage && m_landingPage->isVisible();
}

void Application::goToHomeScreen() {
    // The home screen no longer CLOSES anything (Steve, 2026-07-28: "clicking
    // a tile with a currently open one should open a new tab"). It used to
    // prompt and close the project on the way in, which meant there was never
    // an open project left for a tile to displace - the page is now just a
    // launcher laid over the session you already have. Nothing is lost, so
    // there is nothing to prompt about; the × takes you back, and opening
    // anything from here lands in its own tab.
    showLandingPage(/*fromStartup=*/activeSessionIsScratch());
}

// ─── Cross-project parts (picker + per-body export) ─────────────────────────

void Application::openPartsPicker(const std::string& ref,
                                  const std::string& name,
                                  bool intoNewProject) {
    std::string path = ref;
#if defined(MZ_MOBILE)
    if (ref.rfind("content:", 0) == 0) {
        path = materializr::mobileOpenUri(ref);
        if (path.empty()) {
            showToast(materializr::trFormat("Couldn't read \"%s\" - access may have been revoked.", name));
            return;
        }
    }
#endif
    auto doc = std::make_shared<Document>();
    auto res = ProjectIO::load(path, *doc);
    if (!res.success) {
        showToast(materializr::trFormat("Couldn't read \"%s\".", name));
        return;
    }
    m_partsPickerBodies.clear();
    m_partsPickerSketches.clear();
    for (int id : doc->getAllBodyIds())
        m_partsPickerBodies.emplace_back(id, true);
    for (int id : doc->getAllSketchIds())
        m_partsPickerSketches.emplace_back(id, true);
    if (m_partsPickerBodies.empty() && m_partsPickerSketches.empty()) {
        showToast(materializr::trFormat("\"%s\" has no parts to import.", name));
        return;
    }
    m_partsPickerDoc = std::move(doc);
    m_partsPickerSource = name;
    m_partsPickerIntoNew = intoNewProject;
    m_partsPickerOpen = true;
}

void Application::renderPartsPickerDialog() {
    if (!m_partsPickerOpen || !m_partsPickerDoc) return;
    // Guarded reopen (see the Welcome render site): a raw OpenPopup every
    // frame stomps any other popup at the same stack level.
    if (!ImGui::IsPopupOpen("Import Parts")) ImGui::OpenPopup("Import Parts");
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(uiSz(360, 0), uiSz(520, 560));
    if (!ImGui::BeginPopupModal("Import Parts", &m_partsPickerOpen,
                                ImGuiWindowFlags_AlwaysAutoResize)) {
        if (!m_partsPickerOpen) m_partsPickerDoc.reset();   // closed via ×
        return;
    }

    ImGui::TextColored(dimText(), materializr::tr("From %s"), m_partsPickerSource.c_str());
    ImGui::TextColored(dimText(), m_partsPickerIntoNew
                                      ? "Parts are copied into a new project."
                                      : "Parts are copied into the current project.");
    ImGui::Separator();

    auto checkList = [&](const char* title,
                         std::vector<std::pair<int, bool>>& items,
                         const char* prefix, auto nameOf) {
        if (items.empty()) return;
        ImGui::TextColored(accentText(), "%s", title);
        for (auto& [id, on] : items) {
            ImGui::PushID(prefix);
            ImGui::PushID(id);
            std::string label = nameOf(id);
            if (label.empty()) label = std::string(prefix) + " " + std::to_string(id);
            ImGui::Checkbox(label.c_str(), &on);
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::Spacing();
    };
    checkList("Bodies", m_partsPickerBodies, "Body",
              [&](int id) { return m_partsPickerDoc->getBodyName(id); });
    checkList("Sketches", m_partsPickerSketches, "Sketch",
              [&](int id) { return m_partsPickerDoc->getSketchName(id); });

    if (ImGui::SmallButton(materializr::tr("Select all"))) {
        for (auto& [id, on] : m_partsPickerBodies) on = true;
        for (auto& [id, on] : m_partsPickerSketches) on = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(materializr::tr("Select none"))) {
        for (auto& [id, on] : m_partsPickerBodies) on = false;
        for (auto& [id, on] : m_partsPickerSketches) on = false;
    }
    ImGui::Separator();

    int nSel = 0;
    for (auto& [id, on] : m_partsPickerBodies) nSel += on ? 1 : 0;
    for (auto& [id, on] : m_partsPickerSketches) nSel += on ? 1 : 0;

    ImGui::BeginDisabled(nSel == 0);
    std::string importLbl = "Import " + std::to_string(nSel) +
                            (nSel == 1 ? " part" : " parts");
    bool doImport = ImGui::Button(importLbl.c_str(), uiSz(160, 0));
    ImGui::EndDisabled();
    ImGui::SameLine();
    bool doCancel = ImGui::Button(materializr::tr("Cancel"), uiSz(90, 0));

    if (doImport) {
        bool proceed = true;
        if (m_partsPickerIntoNew) {
            if (isDirty()) {
                // Clearing the workspace under an async save-prompt would
                // race it; make the user resolve the open project first.
                showToast(materializr::tr("Save or close the open project first."));
                proceed = false;
            } else {
                doCloseProject();
            }
        }
        if (proceed) {
            int n = 0;
            for (auto& [id, on] : m_partsPickerBodies) {
                if (!on) continue;
                try {
                    const TopoDS_Shape& s = m_partsPickerDoc->getBody(id);
                    if (s.IsNull()) continue;
                    int nid = m_document->addBody(s, m_partsPickerDoc->getBodyName(id));
                    m_document->setBodyColor(nid, m_partsPickerDoc->getBodyColor(id));
                    m_document->setBodyMaterial(nid, m_partsPickerDoc->getBodyMaterial(id));
                    m_document->setBodyPrint(nid, m_partsPickerDoc->getBodyPrint(id));
                    ++n;
                } catch (...) {}
            }
            for (auto& [id, on] : m_partsPickerSketches) {
                if (!on) continue;
                auto src = m_partsPickerDoc->getSketch(id);
                if (!src) continue;
                auto cp = std::make_shared<Sketch>(*src);
                // Sever the source-body/face link (the DuplicateSketchOp
                // lesson): the copy must never drive or re-bind a body from
                // ANOTHER project - it builds its region from its own loops.
                cp->setSourceBody(-1);
                cp->setSourceFace(TopoDS_Face());
                cp->setDetachedFromBody(false);
                int nid = m_document->addSketch(cp, m_partsPickerDoc->getSketchName(id));
                m_document->setSketchVisible(nid, true);
                ++n;
            }
            m_meshesDirty = true;
            markDirty();
            // Frame the arrivals like a project open does (home orientation +
            // zoom-fit) - otherwise the camera stays wherever it was and the
            // imported parts can fill the screen or sit out of view.
            handleViewCubeAction(static_cast<int>(ViewCubeAction::FrontTopRight));
            if (m_landingPage) m_landingPage->setVisible(false);
            showToast(n == 1
                ? materializr::trFormat("Imported 1 part from %s", m_partsPickerSource)
                : materializr::trFormat("Imported %d parts from %s", static_cast<int>(n),
                                        m_partsPickerSource));
            m_partsPickerOpen = false;
        }
    }
    if (doCancel) m_partsPickerOpen = false;
    if (!m_partsPickerOpen) {
        m_partsPickerDoc.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Application::exportBodiesToNewProject(const std::vector<int>& bodyIds) {
    if (!m_document || bodyIds.empty()) return;
    // Snapshot BEFORE opening the tab: openNewTab repoints m_document at the
    // new session, so anything read afterwards would come from the empty one.
    struct Part { TopoDS_Shape shape; std::string name; glm::vec3 color; std::string material; PrintSettings print; };
    std::vector<Part> parts;
    for (int id : bodyIds) {
        TopoDS_Shape s;
        try { s = m_document->getBody(id); } catch (...) {}
        if (s.IsNull()) continue;
        parts.push_back({s, m_document->getBodyName(id),
                         m_document->getBodyColor(id),
                         m_document->getBodyMaterial(id),
                         m_document->getBodyPrint(id)});
    }
    if (parts.empty()) {
        showToast(materializr::tr("Those bodies have no geometry."));
        return;
    }
    // A NEW TAB rather than a save dialog (Steve, 2026-07-29): the parts land
    // in a workspace you can look at and keep working on, and saving is a
    // normal Ctrl+S afterwards if you want a file at all. Writing the file
    // first forced a naming decision before you could see what you'd got.
    if (!openNewTab()) return;   // refused (mid-sketch etc.) - already toasted

    for (const auto& p : parts) {
        const int nid = m_document->addBody(p.shape, p.name);
        m_document->setBodyColor(nid, p.color);
        m_document->setBodyMaterial(nid, p.material);
        m_document->setBodyPrint(nid, p.print);
    }
    // Name the tab after the part (single) - it is still UNSAVED, so the path
    // stays empty and Save goes through the picker.
    m_currentProjectName = parts.size() == 1 && !parts.front().name.empty()
                               ? parts.front().name
                               : std::string();
    m_currentProjectPath.clear();
    m_meshesDirty = true;
    markDirty();
    // Frame the arrivals the way a project open does - otherwise the camera
    // sits wherever the source project left it.
    handleViewCubeAction(static_cast<int>(ViewCubeAction::FrontTopRight));
    showToast(parts.size() == 1
                  ? std::string(materializr::tr("Opened in a new tab - unsaved."))
                  : materializr::trFormat("%d parts opened in a new tab - unsaved.",
                                          static_cast<int>(parts.size())));
}

void Application::sendBodiesToTab(const std::vector<int>& bodyIds, size_t tabIndex) {
    if (!m_document || bodyIds.empty() || tabIndex >= m_sessions.size() ||
        tabIndex == m_activeSession)
        return;
    // Snapshot BEFORE switching: switchToSession repoints m_document at the
    // target session, so anything read afterwards would come from THAT one.
    struct Part { TopoDS_Shape shape; std::string name; glm::vec3 color; std::string material; PrintSettings print; };
    std::vector<Part> parts;
    for (int id : bodyIds) {
        TopoDS_Shape s;
        try { s = m_document->getBody(id); } catch (...) {}
        if (s.IsNull()) continue;
        parts.push_back({s, m_document->getBodyName(id),
                         m_document->getBodyColor(id),
                         m_document->getBodyMaterial(id),
                         m_document->getBodyPrint(id)});
    }
    if (parts.empty()) {
        showToast(materializr::tr("Those bodies have no geometry."));
        return;
    }
    const std::string destLabel = sessionDisplayLabel(tabIndex);
    if (!switchToSession(tabIndex)) return;   // refused (mid-sketch etc.) - already toasted

    std::vector<int> newIds;
    newIds.reserve(parts.size());
    for (const auto& p : parts) {
        const int nid = m_document->addBody(p.shape, p.name);
        m_document->setBodyColor(nid, p.color);
        m_document->setBodyMaterial(nid, p.material);
        m_document->setBodyPrint(nid, p.print);
        newIds.push_back(nid);
    }
    m_meshesDirty = true;
    markDirty();
    // Select the arrivals so the move gizmo comes straight up and frame them
    // - they land at the SOURCE project's coordinates, which may be nowhere
    // near wherever this tab's camera was left. The whole point of this flow
    // is picking where they go, so the user needs to see them to drag them.
    if (m_selection) {
        m_selection->clear();
        for (int nid : newIds)
            m_selection->addToSelection(SelectionEntry{SelectionType::Body, nid});
    }
    frameSelection();
    showToast(parts.size() == 1
                  ? materializr::trFormat("Sent to %s - drag to place.", destLabel)
                  : materializr::trFormat("%d parts sent to %s - drag to place.",
                                          static_cast<int>(parts.size()), destLabel));
}

namespace {
// World-space bbox of a sketch's 2D points, via its plane (same 2D->3D
// mapping SketchRenderer::toWorld uses). A freshly-arrived sketch has no body
// to derive a bbox from, so exportSketchesToNewProject / sendSketchesToTab
// use this to frame it themselves - otherwise it lands wherever its plane
// happens to sit in the destination's world space, off-screen more often
// than not.
void expandWithSketchPoints(const Sketch& sketch, glm::vec3& mn, glm::vec3& mx, bool& any) {
    const gp_Pln& pln = sketch.getPlane();
    const gp_Ax3& ax = pln.Position();
    const gp_Pnt origin = ax.Location();
    const gp_Dir xd = ax.XDirection();
    const gp_Dir yd = ax.YDirection();
    for (const auto& p : sketch.getPoints()) {
        glm::vec3 w(origin.X() + p.pos.x * xd.X() + p.pos.y * yd.X(),
                    origin.Y() + p.pos.x * xd.Y() + p.pos.y * yd.Y(),
                    origin.Z() + p.pos.x * xd.Z() + p.pos.y * yd.Z());
        if (!any) { mn = mx = w; any = true; }
        else { mn = glm::min(mn, w); mx = glm::max(mx, w); }
    }
}
}

void Application::exportSketchesToNewProject(const std::vector<int>& sketchIds) {
    if (!m_document || sketchIds.empty()) return;
    // Snapshot BEFORE opening the tab: openNewTab repoints m_document at the
    // new session, so anything read afterwards would come from the empty one.
    struct Part { std::shared_ptr<Sketch> sketch; std::string name; };
    std::vector<Part> parts;
    for (int id : sketchIds) {
        auto src = m_document->getSketch(id);
        if (!src) continue;
        // Independent copy, same rule as Duplicate Sketch (issue #21): sever
        // the body/face link, since that body doesn't exist in the
        // destination project at all.
        auto copy = std::make_shared<Sketch>(*src);
        copy->setSourceBody(-1);
        copy->setSourceFace(TopoDS_Face());
        copy->setDetachedFromBody(false);
        parts.push_back({copy, m_document->getSketchName(id)});
    }
    if (parts.empty()) {
        showToast(materializr::tr("Those sketches have no geometry."));
        return;
    }
    // A NEW TAB rather than a save dialog - same reasoning as
    // exportBodiesToNewProject: you get a workspace to look at and keep
    // working on, and saving is a normal Ctrl+S afterwards if you want a file.
    if (!openNewTab()) return;   // refused (mid-sketch etc.) - already toasted

    for (const auto& p : parts) m_document->addSketch(p.sketch, p.name);
    m_currentProjectName = parts.size() == 1 && !parts.front().name.empty()
                               ? parts.front().name
                               : std::string();
    m_currentProjectPath.clear();
    markDirty();
    // Frame the arrivals - mirrors the handleViewCubeAction() call in
    // exportBodiesToNewProject, just off sketch points instead of body meshes.
    glm::vec3 mn(0.0f), mx(0.0f);
    bool any = false;
    for (const auto& p : parts) expandWithSketchPoints(*p.sketch, mn, mx, any);
    if (any) {
        if (mn == mx) { mn -= glm::vec3(5.0f); mx += glm::vec3(5.0f); }
        m_viewport->getCamera().zoomToFit(mn, mx);
    }
    showToast(parts.size() == 1
                  ? std::string(materializr::tr("Opened in a new tab - unsaved."))
                  : materializr::trFormat("%d sketches opened in a new tab - unsaved.",
                                          static_cast<int>(parts.size())));
}

void Application::sendSketchesToTab(const std::vector<int>& sketchIds, size_t tabIndex) {
    if (!m_document || sketchIds.empty() || tabIndex >= m_sessions.size() ||
        tabIndex == m_activeSession)
        return;
    // Snapshot BEFORE switching: switchToSession repoints m_document at the
    // target session, so anything read afterwards would come from THAT one.
    struct Part { std::shared_ptr<Sketch> sketch; std::string name; };
    std::vector<Part> parts;
    for (int id : sketchIds) {
        auto src = m_document->getSketch(id);
        if (!src) continue;
        auto copy = std::make_shared<Sketch>(*src);
        copy->setSourceBody(-1);
        copy->setSourceFace(TopoDS_Face());
        copy->setDetachedFromBody(false);
        parts.push_back({copy, m_document->getSketchName(id)});
    }
    if (parts.empty()) {
        showToast(materializr::tr("Those sketches have no geometry."));
        return;
    }
    const std::string destLabel = sessionDisplayLabel(tabIndex);
    if (!switchToSession(tabIndex)) return;   // refused (mid-sketch etc.) - already toasted

    std::vector<int> newIds;
    newIds.reserve(parts.size());
    for (const auto& p : parts)
        newIds.push_back(m_document->addSketch(p.sketch, p.name));
    markDirty();
    if (m_selection) {
        m_selection->clear();
        for (int nid : newIds) {
            SelectionEntry entry;
            entry.type = SelectionType::Sketch;
            entry.sketchId = nid;
            m_selection->addToSelection(entry);
        }
    }
    // Frame the arrivals - same reasoning as exportSketchesToNewProject
    // above: they land at the SOURCE project's coordinates, which the
    // destination tab's camera has no reason to already be pointed at.
    glm::vec3 mn(0.0f), mx(0.0f);
    bool any = false;
    for (const auto& p : parts) expandWithSketchPoints(*p.sketch, mn, mx, any);
    if (any) {
        if (mn == mx) { mn -= glm::vec3(5.0f); mx += glm::vec3(5.0f); }
        m_viewport->getCamera().zoomToFit(mn, mx);
    }
    showToast(parts.size() == 1
                  ? materializr::trFormat("Sent to %s.", destLabel)
                  : materializr::trFormat("%d sketches sent to %s.",
                                          static_cast<int>(parts.size()), destLabel));
}

void Application::renderLandingPage() {
    if (!m_landingPage || !m_landingPage->isVisible()) return;
    // Thumbnails peeked off-thread since the last frame become textures here,
    // where the GL context lives; tiles fill in as they arrive.
    drainThumbnailPeeks();
    // The projects open in tabs, so the page can say so and take you back to
    // one (#184). Every tab is listed, blank "Untitled" ones included, so the row
    // matches the tab bar; the only one left out is a lone untouched workspace
    // (the state right after launch), which has nothing to go back to.
    {
        std::vector<LandingPage::OpenTab> open;
        for (size_t i = 0; i < m_sessions.size(); ++i) {
            if (m_sessions.size() == 1 && sessionIsBlank(i)) continue;
            LandingPage::OpenTab t;
            t.index = i;
            t.name = sessionDisplayLabel(i);
            t.active = (i == m_activeSession);
            t.dirty = sessionDirty(i);
            open.push_back(std::move(t));
        }
        m_landingPage->setOpenTabs(std::move(open));
    }
    // ImTextureID is an integer alias in this imgui config; the logo texture
    // is a plain GL name, so a value cast is exact.
    m_landingPage->setLogoTexture(
        static_cast<unsigned int>(layoutui::logoTexture()));
    // Modern and im-touch have no menu bar: on the Home Screen the emblem is
    // the same menu button the project view has (Classic keeps its bar, #197).
    if (m_uiLayout == UiLayout::Classic) {
        m_landingPage->setLogoMenu(nullptr);
    } else {
        m_landingPage->setLogoMenu([this](float side) {
            if (layoutui::logoMenuButton("homelogomenu", side))
                ImGui::OpenPopup("##TouchOverflow");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", materializr::tr("Menu: file, edit, view, help and settings"));
            renderTouchOverflowPopup();
        });
    }
    const LandingPage::Action act = m_landingPage->render();
    using AT = LandingPage::ActionType;
    // A tab made from the Home Screen remembers that it was: Cancel on its loading card,
    // or closing it, goes back to the Home Screen (#184). The page has already been
    // hidden by the time the tab is made, so say so explicitly.
    auto openTabFromHome = [this]() {
        m_tabSwitchFromHome = true;
        const bool ok = openNewTab();
        m_tabSwitchFromHome = false;
        return ok;
    };
    switch (act.type) {
    case AT::NewProject:
        m_landingPage->setVisible(false);
        // An empty tab is reused; otherwise a new one, so the project behind
        // the page survives (same rule as the recent tiles below).
        if (activeSessionIsScratch()) closeProject();
        else openTabFromHome();
        break;
    case AT::OpenEntry: {
        // A file that is gone is reported and dropped from the list WITHOUT making a
        // tab for it first: the tab was created before the load, so the failed load
        // left an empty project behind and the Home Screen gone (#184).
        if (act.ref.rfind("content:", 0) != 0) {
            std::error_code existsEc;
            if (!std::filesystem::exists(act.ref, existsEc)) {
                showToast(materializr::trFormat(
                    "Couldn't open \"%s\" - the file may have moved or been deleted.",
                    act.name.empty() ? act.ref : act.name));
                removeRecentProject(act.ref);
                showLandingPage(/*fromStartup=*/false);   // tiles without the dead one
                break;
            }
        }
        m_landingPage->setVisible(false);
        AppSettings::RecentProject rp;
        rp.ref = act.ref;
        rp.name = act.name;
        // A tile opens in a NEW tab when this one already holds a project
        // (Steve, 2026-07-28). The home screen is reachable from a live
        // session via File → Home Screen, so loading in place would displace
        // work the user only meant to set aside. An untouched empty
        // workspace is loaded into directly - no point stacking a blank tab.
        if (!activeSessionIsScratch() && !openTabFromHome()) break;
        openRecentProject(rp);   // resolves URIs, bumps the MRU, toasts failures
        break;
    }
    case AT::OpenFileDialog:
        // The page stays up behind the picker and goes when a file is chosen (#184).
        if (activeSessionIsScratch()) loadProject(/*fromHome=*/true);   // an empty tab is loaded into
        else loadProjectIntoNewTab(/*fromHome=*/true);    // otherwise the tab is made after the pick
        break;
    case AT::SwitchTab:
        // Back to a project that is already open: the page just closes over it.
        m_landingPage->setVisible(false);
        m_tabSwitchFromHome = true;
        if (act.tab != m_activeSession && !switchToSession(act.tab))
            m_landingPage->setVisible(true);   // refused: stay where we are
        m_tabSwitchFromHome = false;
        m_tabSelectionSync = true;             // classic tab bar re-asserts the selection
        break;
    // The right-click menu on an open project. The page stays up: these are errands
    // on a tab, not a way off the page. Save needs the project open, so it comes
    // forward behind the page; closing a clean one does not touch it (#192).
    case AT::TabSave:
        if (activateTabFor(act.tab)) saveProjectQuick();
        m_tabSelectionSync = true;
        break;
    case AT::TabSaveAs:
        if (activateTabFor(act.tab)) saveProject();
        m_tabSelectionSync = true;
        break;
    case AT::TabClose:
        requestCloseTab(act.tab);
        m_tabSelectionSync = true;
        break;
    case AT::ExportStep:
        exportRecentProjectAs(act.ref, act.name, /*asStl=*/false);
        break;   // page stays up - export is a side errand, not a departure
    case AT::ExportStl:
        exportRecentProjectAs(act.ref, act.name, /*asStl=*/true);
        break;
    case AT::ImportParts:
        // Page stays up; the modal draws above it and, on import, the page
        // hides itself (see renderPartsPickerDialog).
        openPartsPicker(act.ref, act.name, /*intoNewProject=*/true);
        break;
    case AT::RemoveEntry:
        removeRecentProject(act.ref);                      // the list entry only; the file stays
        showLandingPage(/*fromStartup=*/false);            // tiles without it
        break;
    case AT::DeleteEntry:
        m_landingDeleteRef = act.ref;
        m_landingDeleteName = act.name;
        m_landingDeleteAsk = true;   // the popup below asks before anything goes
        break;
    case AT::OpenSettings:
        // Same staging as the File menu item: the dialog can Cancel cleanly.
        m_settingsOrbitButton = m_orbitButton;
        m_settingsPanButton = m_panButton;
        m_showSettings = true;
        m_settingsRaise = true;
        break;   // page stays up beneath the settings window
    case AT::OpenHelp:
        if (m_helpPanel) m_helpPanel->setVisible(true);
        break;   // page stays up beneath the help window
    case AT::Exit:
        // Same path as File > Exit: the main loop's requestClose() still runs
        // the unsaved-changes prompt for any tab with work in it.
        m_window->requestClose(true);
        break;
    case AT::Dismiss:
        m_landingPage->setVisible(false);
        break;
    case AT::None:
        break;
    }

    // Delete-project confirmation. A filesystem project is removed from disk
    // (no recycle bin, so it asks); a content:// document (Android's file
    // picker) cannot be deleted through the paths this app has, so for those
    // the tile just comes off the recent list and the file stays put.
    if (m_landingDeleteAsk) {
        ImGui::OpenPopup("##LandingDelete");
        m_landingDeleteAsk = false;
    }
    if (ImGui::BeginPopupModal("##LandingDelete", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoTitleBar)) {
        const bool isUri = m_landingDeleteRef.rfind("content:", 0) == 0;
        const bool openElsewhere =
            !isUri && sessionForProjectRef(m_landingDeleteRef) < m_sessions.size();
        ImGui::TextColored(materializr::accentText(), "%s",
                           isUri ? materializr::tr("Remove from the home screen?")
                                 : materializr::tr("Delete this project?"));
        ImGui::Separator();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
        ImGui::TextUnformatted(m_landingDeleteName.c_str());
        ImGui::TextDisabled("%s", isUri ? "" : m_landingDeleteRef.c_str());
        ImGui::Spacing();
        if (openElsewhere)
            ImGui::TextUnformatted(materializr::tr(
                "This project is open in a tab. Close that tab first."));
        else if (isUri)
            ImGui::TextUnformatted(materializr::tr(
                "This project lives in a document provider, so the file itself is "
                "left where it is. Only its tile is removed."));
        else
            ImGui::TextUnformatted(materializr::tr(
                "The project file will be deleted from this device. This cannot be undone."));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        const float bw = materializr::uiSz(120, 0).x;
        const float bh = materializr::touchMode() ? 44.0f * uiScale() : 0.0f;
        ImGui::BeginDisabled(openElsewhere);
        if (ImGui::Button(isUri ? materializr::tr("Remove") : materializr::tr("Delete"),
                          ImVec2(bw, bh))) {
            bool ok = true;
            if (!isUri) {
                std::error_code ec;
                std::filesystem::remove(m_landingDeleteRef, ec);
                ok = !ec;
                if (ok) {
                    const std::string thumb = thumbCacheFile(m_landingDeleteRef);
                    if (!thumb.empty()) std::filesystem::remove(thumb, ec);
                } else {
                    showToast(materializr::trFormat("Could not delete %s.",
                                                    m_landingDeleteName.c_str()));
                }
            }
            if (ok) {
                removeRecentProject(m_landingDeleteRef);
                m_landingPage->removeEntry(m_landingDeleteRef);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(materializr::tr("Cancel"), ImVec2(bw, bh)))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

} // namespace materializr
