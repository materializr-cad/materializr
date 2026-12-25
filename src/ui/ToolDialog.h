#pragma once
#include <imgui.h>
#include <imgui_internal.h>   // GImGui->MovingWindow: "the user is dragging THIS window"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>
#include <string>
#include "ui/OpDialogGrip.h"
#include "ui/ToolDialogSpot.h"
#include "ui/UiTheme.h"
#include "touch_mode.h"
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
    int layout = 0;              // which UI layout: dragged dialog sizes are kept per layout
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

// The left and right edge a dialog of this width is kept between: the view, or the whole screen when
// it is wider than the view. The side panels of the Modern layout leave a phone held upright a strip
// of a view, and a dialog lined up on that strip ran off the right edge of the screen.
inline ImVec2 toolDialogSpanX(float width) {
    const ToolDialogHost& h = toolDialogHost();
    if (width <= h.w) return ImVec2(h.x, h.x + h.w);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    return ImVec2(std::min(h.x, vp->WorkPos.x), std::max(h.x + h.w, vp->WorkPos.x + vp->WorkSize.x));
}

// Before Begin(): never taller than the view it is kept inside; what does not fit scrolls. A
// dialog is held on screen (toolDialogRemember), so on a small tablet the last rows of a tall one -
// Create and Cancel of the primitives - were past the bottom edge with no way to get at them. A size
// limit the caller has already set stays, apart from the height.
inline void toolDialogCapHeight() {
    const ToolDialogHost& h = toolDialogHost();
    if (h.h <= 0.0f) return;
    float room = h.h;
    if (h.chromeBottom > h.y) room -= h.chromeBottom - h.y;   // im-touch: below the floating buttons
    const ImGuiNextWindowData& next = ImGui::GetCurrentContext()->NextWindowData;
    ImVec2 lo(0.0f, 0.0f), hi(FLT_MAX, FLT_MAX);
    if (next.HasFlags & ImGuiNextWindowDataFlags_HasSizeConstraint) {
        lo = next.SizeConstraintRect.Min;
        hi = next.SizeConstraintRect.Max;
    }
    hi.y = std::max(lo.y, std::min(hi.y, room));
    ImGui::SetNextWindowSizeConstraints(lo, hi);
}

// Touch, and the dialog has more than fits: a finger on its empty space scrolls it, as it does on
// its fields. ImGui moves a window without a title bar from anywhere in it, so such a swipe moved
// the dialog instead. The grip at the top still moves it.
inline bool toolDialogDragScrolls(const char* name, float s) {
    if (!touchMode()) return false;
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiWindow* win = ImGui::FindWindowByName(name);
    if (!win || win->ScrollMax.y <= 0.0f || g.MovingWindow == win) return false;
    const float gripBottom = win->Pos.y - win->Scroll.y + win->WindowPadding.y + 22.0f * s;
    return g.IO.MousePos.y > gripBottom;
}

// Before Begin(): a dialog that is just appearing goes to the shared spot. It is
// ImGuiCond_Appearing on purpose, so a dialog the user is dragging is never snapped back.
inline void toolDialogPlace(float s) {
    ImGui::SetNextWindowPos(toolDialogCorner(s), ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
}

// Resizing (#234). Most tool dialogs size themselves to their content and ImGui cannot resize
// those, which is a problem on a small screen or for a long translated label. They are left
// self-sizing until the pointer is on a corner or edge: for those frames the flag comes off and
// ImGui's own resizing takes over - the same handles as Settings. Dragging fixes the dialog at that
// size, remembered per dialog and per layout; double-clicking the corner gives it back to its
// content. Dialogs that already resize themselves (neither NoResize nor AlwaysAutoResize) are left
// alone.
struct ToolDialogResizeState {
    std::string key;                       // the dialog being built
    bool resizable = false, fits = false;
    struct Last { ImVec2 pos, size; bool dragging = false; int refit = 0; };
    std::map<std::string, Last> last;      // where each was on its previous frame
};
inline ToolDialogResizeState& toolDialogResizeState() { static ToolDialogResizeState s; return s; }

// Is the pointer where ImGui would take hold of a window of this rect to resize it?
inline bool toolDialogOnHandle(const ImVec2& pos, const ImVec2& size) {
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 m = io.MousePos, br(pos.x + size.x, pos.y + size.y);
    const float edge = 4.0f, corner = ImGui::GetFontSize() * 1.35f;
    if (m.x < pos.x - edge || m.y < pos.y - edge || m.x > br.x + edge || m.y > br.y + edge) return false;
    if (m.x >= br.x - corner && m.y >= br.y - corner) return true;
    if (!io.ConfigWindowsResizeFromEdges) return false;     // touch: bottom-right only (#171)
    if (m.x <= pos.x + corner && m.y >= br.y - corner) return true;
    return m.x <= pos.x + edge || m.x >= br.x - edge || m.y <= pos.y + edge || m.y >= br.y - edge;
}

inline std::string toolDialogSizeKey(const char* name) {
    std::string k(name);
    const size_t hh = k.find("###");
    if (hh != std::string::npos) return k.substr(hh + 3);   // the stable id, not the translated title
    const size_t h2 = k.find("##");
    if (h2 != std::string::npos && h2 > 0) k.erase(h2);
    return k;
}

// After Begin(): record a size the user drags to, and show the handle on a self-sizing dialog.
inline void toolDialogResize(float s) {
    ToolDialogResizeState& st = toolDialogResizeState();
    if (!st.resizable || st.key.empty()) return;
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    ToolDialogSizes& sizes = toolDialogSizes();

    // The width a self-sizing window gives its fields. Kept while the flag is off for a hover,
    // or they would jump to the width ImGui gives fields in a resizable window.
    if (st.fits && !sizes.bySize.count(st.key))
        win->DC.ItemWidth = win->DC.ItemWidthDefault = ImTrunc(g.FontSize * 16.0f);

    const ImGuiID corner0 = ImGui::GetWindowResizeCornerID(win, 0);
    const ImGuiID corner1 = ImGui::GetWindowResizeCornerID(win, 1);
    bool dragging = g.ActiveId != 0 && (g.ActiveId == corner0 || g.ActiveId == corner1);
    for (int d = 0; d < 4 && !dragging; ++d)
        dragging = g.ActiveId != 0 && g.ActiveId == ImGui::GetWindowResizeBorderID(win, static_cast<ImGuiDir>(d));

    int refit = std::max(0, st.last[st.key].refit - 1);
    const bool onCorner = g.HoveredIdPreviousFrame == corner0 || g.HoveredIdPreviousFrame == corner1;
    if (onCorner && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (sizes.bySize.erase(st.key)) ++sizes.rev;       // back to sizing itself
        ImGui::ClearActiveID();                            // the second press must not drag
        dragging = false;
        refit = 2;                                         // see toolDialogBegin
        toolDialogHost().lastSettleFrame = ImGui::GetFrameCount();
    } else if (dragging && g.IO.MouseDragMaxDistanceSqr[0] >= 4.0f) {   // a click is not a resize
        const std::pair<float, float> now{std::max(win->SizeFull.x, 220.0f * s) / s,
                                          std::max(win->SizeFull.y, 100.0f * s) / s};
        auto it = sizes.bySize.find(st.key);
        if (it == sizes.bySize.end() || it->second != now) { sizes.bySize[st.key] = now; ++sizes.rev; }
    }
    if (refit > 0) toolDialogHost().lastSettleFrame = ImGui::GetFrameCount();
    st.last[st.key] = {win->Pos, win->Size, dragging, refit};

    // A self-sizing window has no handle of ImGui's drawn on it: draw the same triangle, so
    // there is something to take hold of with a finger.
    if (win->Flags & ImGuiWindowFlags_AlwaysAutoResize) {
        const float r = ImTrunc(ImMax(g.FontSize * 1.10f, win->WindowRounding + 1.0f + g.FontSize * 0.2f));
        const ImVec2 br(win->Pos.x + win->Size.x, win->Pos.y + win->Size.y);
        ImDrawList* dl = win->DrawList;
        dl->PushClipRect(win->Pos, br);
        dl->AddTriangleFilled(ImVec2(br.x - r, br.y), br, ImVec2(br.x, br.y - r),
                              ImGui::GetColorU32(ImGuiCol_ResizeGrip));
        dl->PopClipRect();
    }
}

// Right before Begin(), with the same `id`.
//  - Never scroll sideways: focusing a field wider than the window (a long translated label)
//    scrolled the whole dialog left, cutting off the first characters of every row.
//  - Open at the top: ImGui keeps a closed window's scroll, so a tall dialog scrolled down to
//    Create came back with its title and grip out of sight. Not touched while it stays open.
inline void toolDialogScroll(const char* id) {
    const ImGuiWindow* win = ImGui::FindWindowByName(id);
    const bool opening = !win || !win->WasActive;
    ImGui::SetNextWindowScroll(ImVec2(0.0f, opening ? 0.0f : -1.0f));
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
    {   // Resizing (#234): see toolDialogResize.
        ToolDialogResizeState& rs = toolDialogResizeState();
        rs.resizable = (flags & (ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) != 0;
        rs.fits = (flags & ImGuiWindowFlags_AlwaysAutoResize) != 0;
        rs.key = std::to_string(toolDialogHost().layout) + ":" + toolDialogSizeKey(name);
        if (rs.resizable) {
            const auto& m = toolDialogSizes().bySize;
            const auto it = m.find(rs.key);
            if (it != m.end()) {
                const float s = uiScale();
                flags &= ~(ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize);
                ImGui::SetNextWindowSizeConstraints(ImVec2(220.0f * s, 100.0f * s), ImVec2(FLT_MAX, FLT_MAX));
                ImGui::SetNextWindowSize(ImVec2(it->second.first * s, it->second.second * s), ImGuiCond_Appearing);
            } else {
                const auto last = rs.last.find(rs.key);
                // Just handed back to its content: full-width fields would hold it at the
                // dragged width, so measure again from as narrow as it goes.
                if (rs.fits && last != rs.last.end() && last->second.refit > 0)
                    ImGui::SetNextWindowSize(ImVec2(1.0f, 0.0f), ImGuiCond_Always);
                if (last != rs.last.end() &&
                    (last->second.dragging || toolDialogOnHandle(last->second.pos, last->second.size)))
                    flags &= ~(ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize);
            }
        }
    }
    toolDialogCapHeight();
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
        toolDialogScroll(id.c_str());
        return ImGui::Begin(id.c_str(), open, flags);
    }
    const float s = uiScale();
    if (toolDialogDragScrolls(name, s)) flags |= ImGuiWindowFlags_NoMove;
    toolDialogScroll(name);
    if (!ImGui::Begin(name, nullptr, flags | ImGuiWindowFlags_NoTitleBar)) return false;
    opDialogDragGrip(s);
    if (!hidden) {
        std::string title(tr(name));
        const size_t hh = title.find("###");
        if (hh != std::string::npos) title.erase(hh);
        ImGui::TextColored(accentText(), "%s", title.c_str());
        if (open) {
            const float bw = ImGui::GetFontSize() + 8.0f * s;
            ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - bw);
            // Pinned to the right edge, so it must not count towards the content width (#234).
            ImGuiWindow* win = ImGui::GetCurrentWindow();
            const float maxX = win->DC.CursorMaxPos.x, idealX = win->DC.IdealMaxPos.x;
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            if (ImGui::SmallButton("x##tdclose")) *open = false;
            ImGui::PopStyleColor();
            win->DC.CursorMaxPos.x = maxX;
            win->DC.IdealMaxPos.x = idealX;
        }
        ImGui::Separator();
    }
    return true;
}

// Move the dialog being built, between Begin() and its content. SetWindowPos moves the window and
// its cursor but not the rects this frame lays out against, so after a move left, full-width fields
// were offered the distance moved on top of the width - and an auto-sizing dialog grew by it every
// time (#234, the "abnormally large" windows). Move them along.
inline void toolDialogMove(ImGuiWindow* win, ImVec2 to) {
    const ImVec2 from = win->Pos;
    ImGui::SetWindowPos(to);
    const ImVec2 by(win->Pos.x - from.x, win->Pos.y - from.y);
    win->WorkRect.Translate(by);
    win->ContentRegionRect.Translate(by);
    win->ParentWorkRect.Translate(by);
}

// Begin() for an ordinary window that opens at a size of its own (Settings, the user guide): no
// bigger than the screen and all of it on the screen when it opens and when the screen is turned.
// On a phone held upright they opened with the right half cut off. Free to be moved after that.
inline bool beginOnScreen(const char* name, bool* open, ImGuiWindowFlags flags = 0) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), vp->WorkSize);
    const bool shown = ImGui::Begin(name, open, flags);
    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetID("##screenWidth");
    if (ImGui::IsWindowAppearing() || st->GetFloat(key, vp->WorkSize.x) != vp->WorkSize.x) {
        const ImVec2 p = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
        const ImVec2 lo = vp->WorkPos, hi(lo.x + vp->WorkSize.x, lo.y + vp->WorkSize.y);
        const ImVec2 in(std::max(lo.x, std::min(p.x, hi.x - size.x)),
                        std::max(lo.y, std::min(p.y, hi.y - size.y)));
        if (in.x != p.x || in.y != p.y) toolDialogMove(ImGui::GetCurrentWindow(), in);
    }
    st->SetFloat(key, vp->WorkSize.x);
    return shown;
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
    toolDialogResize(s);
    const ImVec2 sz = ImGui::GetWindowSize();

    ImGuiStorage* st = ImGui::GetStateStorage();
    const ImGuiID key = ImGui::GetID("##toolDialogAge");
    const int age = ImGui::IsWindowAppearing() ? 0 : st->GetInt(key, 99);
    if (align && age < 3 && !moving) {
        const ImVec2 c = toolDialogCorner(s, win->ID);
        const ImVec2 span = toolDialogSpanX(sz.x);
        toolDialogMove(win, ImVec2(std::max(span.x, std::min(std::max(c.x - sz.x, h.x), span.y - sz.x)), c.y));
        st->SetInt(key, age + 1);
        // The app draws on demand: ask for frames until the dialog has settled, or the
        // last one drawn is the half-moved one (its first row clipped).
        toolDialogHost().lastSettleFrame = ImGui::GetFrameCount();
    } else if (age < 99) {
        st->SetInt(key, 99);
    }

    // Keep all of it on screen: a number pad unfolding, or a spot saved low down, pushed keys and
    // buttons past the edge where they could not be reached. A drag is left alone until released.
    // im-touch gets a second row of floating buttons when the device is turned upright; a dialog
    // that was open is moved below it, or its grip is behind the buttons.
    const ImGuiID chromeKey = ImGui::GetID("##toolDialogChrome");
    const bool chromeMoved = h.grip && st->GetFloat(chromeKey, h.chromeBottom) != h.chromeBottom;
    if (!moving) st->SetFloat(chromeKey, h.chromeBottom);
    if (!moving && !ImGui::IsWindowAppearing()) {
        const float top = chromeMoved ? std::max(h.y, h.chromeBottom) : h.y;
        const ImVec2 p = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
        const ImVec2 span = toolDialogSpanX(size.x);
        const ImVec2 in(std::max(span.x, std::min(p.x, span.y - size.x)),
                        std::max(top, std::min(p.y, h.y + h.h - size.y)));
        if (std::fabs(in.x - p.x) > 0.5f || std::fabs(in.y - p.y) > 0.5f) {
            toolDialogMove(win, in);
            toolDialogHost().lastSettleFrame = ImGui::GetFrameCount();
        }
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
