#pragma once
#include <imgui.h>
#include <imgui_internal.h>   // GImGui->MovingWindow: "the user is dragging THIS window"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#include <string>
#include "ui/OpDialogGrip.h"
#include "ui/ToolDialogSpot.h"
#include "ui/UiTheme.h"
#include "ui_scale.h"
#include "i18n.h"

namespace materializr {

// ONE place for every tool dialog (Loft, Push, Lathe, Shell, Mirror, ...).
//
// Each dialog used to pick its own spot - some a hard-coded 250-360 px in from the
// viewport's right edge (straight over the ViewCube), some centred at the top, a few
// never movable at all - so no two tools opened in the same place and the one you had
// just dragged out of the way was forgotten by the next. Now a dialog opens where the
// last one was left, in every layout. Until the user has dragged one, they open at a
// default that clears the ViewCube and the top of the view.
//
// Use: call toolDialogPlace(s) just before the dialog's Begin(), and
// toolDialogRemember(s) right after it. The dialog must be movable (no NoMove) and
// have a handle to move it by: ImGui's title bar, or opDialogDragGrip() when the
// window is title-less.
//
// What is remembered is the dialog's RIGHT edge relative to the viewport's right edge,
// and its top relative to the viewport's top, so a dialog of any width lines up with
// the last one and the spot survives resizing the window or hiding a panel.

// The viewport window's rect (screen px), refreshed every frame by the viewport.
struct ToolDialogHost {
    float x = 0, y = 0, w = 0, h = 0; float chromeBottom = 0;
    bool grip = false;           // Modern / im-touch frame: grip + heading; Classic: title bar
    int lastSettleFrame = -10;   // last frame a dialog was still being lined up (see below)
};
inline ToolDialogHost& toolDialogHost() { static ToolDialogHost h; return h; }

// Space to keep clear at the viewport's top-right: the ViewCube and its buttons.
inline float toolDialogCubeClearance(float s) { return 172.0f * s; }

// Tool dialogs showing right now (a tool can open a second one - Construction Plane and its
// Move panel), so that a newcomer opens BESIDE them rather than on top.
struct ToolDialogLive { ImGuiID id; ImVec2 mn, mx; int frame; };
inline std::vector<ToolDialogLive>& toolDialogLive() { static std::vector<ToolDialogLive> v; return v; }

// Where a dialog's top-right corner goes right now. `selfId` is the dialog's own window
// (0 before it exists): the others that are open and reach into its row push it left.
inline ImVec2 toolDialogCorner(float s, ImGuiID selfId = 0) {
    const ToolDialogHost& h = toolDialogHost();
    const ToolDialogSpot& sp = toolDialogSpot();
    float rx, ty;
    if (sp.set) {
        rx = h.x + h.w + sp.rightOff;
        ty = h.y + sp.topOff;
    } else {
        rx = h.x + h.w - toolDialogCubeClearance(s);
        ty = h.y + 12.0f * s;
        // The im-touch top-right cluster floats over the view: start below it.
        if (h.chromeBottom > 0.0f) ty = std::max(ty, h.chromeBottom + 8.0f * s);
    }
    const int now = ImGui::GetFrameCount();
    for (const ToolDialogLive& o : toolDialogLive()) {
        if (o.id == selfId || o.frame < now - 1) continue;
        if (o.mx.y > ty && o.mn.y < ty + 40.0f * s && o.mx.x > rx - 40.0f * s)
            rx = std::min(rx, o.mn.x - 8.0f * s);
    }
    // Always inside the viewport (it may have shrunk since the spot was saved).
    rx = std::min(std::max(rx, h.x + 160.0f * s), h.x + h.w);
    ty = std::min(std::max(ty, h.y), h.y + std::max(0.0f, h.h - 80.0f * s));
    return ImVec2(rx, ty);
}

// Before Begin(): a dialog that is just appearing goes to the shared spot. It is
// ImGuiCond_Appearing on purpose, so a dialog the user is dragging is never snapped back.
inline void toolDialogPlace(float s) {
    ImGui::SetNextWindowPos(toolDialogCorner(s), ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
}

// Resizing (#234). Most tool dialogs size themselves to their content and cannot be resized, which
// is a problem on a small screen or for a long translated label. They now get a grip in the bottom
// right corner (mouse or finger). Dragging it fixes the dialog at that size, remembered per dialog;
// double-clicking the grip gives it back to its content. Dialogs that already resize themselves
// (they carry neither NoResize nor AlwaysAutoResize) are left alone.
struct ToolDialogResizeState { std::string key; bool grip = false; };
inline ToolDialogResizeState& toolDialogResizeState() { static ToolDialogResizeState s; return s; }

inline std::string toolDialogSizeKey(const char* name) {
    std::string k(name);
    const size_t hh = k.find("###");
    if (hh != std::string::npos) return k.substr(hh + 3);   // the stable id, not the translated title
    const size_t h2 = k.find("##");
    if (h2 != std::string::npos && h2 > 0) k.erase(h2);
    return k;
}

inline void toolDialogResizeGrip(float s) {
    ToolDialogResizeState& st = toolDialogResizeState();
    if (!st.grip || st.key.empty()) return;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    const ImVec2 pos = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    const float g = 22.0f * s;
    const ImRect bb(ImVec2(pos.x + sz.x - g, pos.y + sz.y - g), ImVec2(pos.x + sz.x, pos.y + sz.y));
    const ImGuiID id = win->GetID("##tdresize");
    bool hov = false, held = false;
    ImGui::KeepAliveID(id);   // ButtonBehavior alone does not: ImGui would drop the drag after a frame
    ImGui::ButtonBehavior(bb, id, &hov, &held, ImGuiButtonFlags_PressedOnClick);
    if (hov || held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);

    ToolDialogSizes& sizes = toolDialogSizes();
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (sizes.bySize.erase(st.key)) ++sizes.rev;       // back to sizing itself
    } else if (held) {
        // Anchored to where the drag began, so the corner follows the pointer exactly.
        static ImVec2 s_startSize, s_startMouse;
        static ImGuiID s_dragId = 0;
        const ImVec2 mp = ImGui::GetIO().MousePos;
        if (s_dragId != id || ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            // The press position ImGui recorded, not the pointer now: with on-demand drawing a
            // fast drag can already have moved by the first frame that sees it held.
            s_dragId = id; s_startSize = sz; s_startMouse = ImGui::GetIO().MouseClickedPos[0];
        }
        const ToolDialogHost& h = toolDialogHost();
        const float maxW = h.w > 0 ? h.w : 4000.0f, maxH = h.h > 0 ? h.h : 4000.0f;
        const float w = std::min(std::max(s_startSize.x + (mp.x - s_startMouse.x), 220.0f * s), maxW);
        const float hh = std::min(std::max(s_startSize.y + (mp.y - s_startMouse.y), 100.0f * s), maxH);
        if (std::fabs(w - sz.x) > 0.5f || std::fabs(hh - sz.y) > 0.5f) {
            sizes.bySize[st.key] = {w / s, hh / s};
            ++sizes.rev;
            ImGui::SetWindowSize(ImVec2(w, hh));
        }
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text, (hov || held) ? 0.7f : 0.30f);
    const ImVec2 br(bb.Max.x - 4.0f * s, bb.Max.y - 4.0f * s);
    for (int i = 1; i <= 3; ++i) {
        const float o = i * 4.5f * s;
        dl->AddLine(ImVec2(br.x - o, br.y), ImVec2(br.x, br.y - o), col, std::max(1.0f, s));
    }
}

// Begin() for a tool dialog, framed the way the layout frames them - the same for every
// tool, so none looks like a one-off:
//  - Classic: ImGui's own title bar (no collapse arrow - a tool dialog has nothing to fold).
//  - Modern / im-touch: no title bar; the three-dot grip along the top moves it, then the
//    title as a heading, then (when `open` is given) a close x.
// `name` is the window's identity and, before any "###", its title. A hidden name ("##Id")
// has no title of its own: `classicTitle` is shown in Classic, and the other layouts leave
// the dialog's own first line to say what it is.
inline bool toolDialogBegin(const char* name, bool* open, ImGuiWindowFlags flags,
                            const char* classicTitle = nullptr) {
    // Never scroll sideways: focusing a field wider than the window (a long translated
    // label) scrolled the whole dialog left, cutting off the first characters of every row.
    ImGui::SetNextWindowScroll(ImVec2(0.0f, -1.0f));
    {   // Resizing (#234): see toolDialogResizeGrip.
        ToolDialogResizeState& rs = toolDialogResizeState();
        rs.grip = (flags & (ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) != 0;
        rs.key = toolDialogSizeKey(name);
        if (rs.grip) {
            const float s = uiScale();
            const auto& m = toolDialogSizes().bySize;
            const auto it = m.find(rs.key);
            if (it != m.end()) {
                flags &= ~ImGuiWindowFlags_AlwaysAutoResize;
                ImGui::SetNextWindowSizeConstraints(ImVec2(220.0f * s, 100.0f * s), ImVec2(FLT_MAX, FLT_MAX));
                ImGui::SetNextWindowSize(ImVec2(it->second.first * s, it->second.second * s), ImGuiCond_Always);
            }
            flags |= ImGuiWindowFlags_NoResize;   // our grip does the resizing
        }
    }
    const bool hidden = name[0] == '#' && name[1] == '#';
    if (!toolDialogHost().grip) {
        // The title bar is the one place a dialog's name is shown in Classic, so it is
        // translated here for every tool at once; the untranslated name stays the window's
        // identity ("###"), so nothing that is keyed on it moves. tr() leaves a name it has
        // no row for as it is, and one that is already translated (the caller ran tr()).
        std::string id(name);
        if (!hidden)
            id = std::strstr(name, "##") ? std::string(tr(name))
                                         : std::string(tr(name)) + "###" + name;
        if (hidden && classicTitle) id = std::string(classicTitle) + "###" + (name + 2);
        flags = (flags & ~ImGuiWindowFlags_NoTitleBar) | ImGuiWindowFlags_NoCollapse;
        return ImGui::Begin(id.c_str(), open, flags);
    }
    if (!ImGui::Begin(name, nullptr, flags | ImGuiWindowFlags_NoTitleBar)) return false;
    const float s = uiScale();
    opDialogDragGrip(s);
    if (!hidden) {
        std::string title(tr(name));
        const size_t hh = title.find("###");
        if (hh != std::string::npos) title.erase(hh);
        ImGui::TextColored(accentText(), "%s", title.c_str());
        if (open) {
            const float bw = ImGui::GetFontSize() + 8.0f * s;
            ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - bw);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            if (ImGui::SmallButton("x##tdclose")) *open = false;
            ImGui::PopStyleColor();
        }
        ImGui::Separator();
    }
    return true;
}

// After Begin(): (1) on its first frames a dialog is lined up on the shared spot by its
// real right edge - an auto-sizing window has no size yet when it is first placed, so
// the placement made before Begin() can only be approximate; (2) when the user is
// dragging the dialog, its position becomes the spot. `align` is false for a dialog that
// is deliberately anchored elsewhere (im-touch: beside the handle being dragged).
inline void toolDialogRemember(float s, bool align = true) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ToolDialogHost& h = toolDialogHost();
    if (h.w <= 0.0f) return;
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    const bool moving = (g.MovingWindow != nullptr && g.MovingWindow == win);
    toolDialogResizeGrip(s);
    const ImVec2 sz = ImGui::GetWindowSize();

    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetID("##toolDialogAge");
    const int age = ImGui::IsWindowAppearing() ? 0 : st->GetInt(key, 99);
    if (align && age < 3 && !moving) {
        const ImVec2 c = toolDialogCorner(s, win->ID);
        ImGui::SetWindowPos(ImVec2(std::max(c.x - sz.x, h.x), c.y));
        st->SetInt(key, age + 1);
        // The app draws on demand: ask for frames until the dialog has settled, or the
        // last one drawn is the half-moved one (its first row clipped).
        toolDialogHost().lastSettleFrame = ImGui::GetFrameCount();
    } else if (age < 99) {
        st->SetInt(key, 99);
    }

    {   // Register where this dialog is, for the ones that open after it.
        const ImVec2 q = ImGui::GetWindowPos();
        auto& live = toolDialogLive();
        const int now = ImGui::GetFrameCount();
        bool found = false;
        for (auto& o : live)
            if (o.id == win->ID) { o.mn = q; o.mx = ImVec2(q.x + sz.x, q.y + sz.y); o.frame = now; found = true; break; }
        if (!found) live.push_back({win->ID, q, ImVec2(q.x + sz.x, q.y + sz.y), now});
        live.erase(std::remove_if(live.begin(), live.end(),
                                  [now](const ToolDialogLive& o) { return o.frame < now - 120; }),
                   live.end());
    }

    if (!moving) return;
    const ImVec2 p = ImGui::GetWindowPos();
    ToolDialogSpot& sp = toolDialogSpot();
    sp.set = true;
    sp.rightOff = std::min(0.0f, (p.x + sz.x) - (h.x + h.w));
    sp.topOff = p.y - h.y;
}

} // namespace materializr
