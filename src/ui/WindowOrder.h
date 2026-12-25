#pragma once
#include <imgui.h>
#include <imgui_internal.h>

namespace materializr {

// Modern / im-touch, once per frame after the viewport is drawn. The small fixed windows floating
// over the 3D view (tool bar, top buttons, timeline, ...) carry NoBringToFrontOnFocus: ImGui creates
// them at the back and a tap never raises them, so they stay under the tool windows and cannot take
// taps meant for one (#228). This call puts the viewport and the empty dock host below them, also
// when the viewport is older (a layout switch). The large panels go lowest of the buttons, below the
// small windows at their edge: im-touch's tool bar, when full, reaches behind the navigation-lock bar
// ("Move: Off"), and Modern's side panels take touches 8 px outside their border (TouchExtraPadding),
// which is half of an edge tab.
inline void keepViewportAtBack() {
    for (const char* name : {"##LiteToolBar", "##TouchRail", "##TouchRight", "Viewport", "DockHost"})
        if (ImGuiWindow* w = ImGui::FindWindowByName(name)) ImGui::BringWindowToDisplayBack(w);
}

} // namespace materializr
