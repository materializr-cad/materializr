// A self-sizing tool dialog must be as wide as its content, not stuck wide (#234).
#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>
#include <gtest/gtest.h>

#include "touch_mode.h"
#include "ui/ToolDialog.h"

namespace {
float widthAfter(bool grip, bool closable, float viewW, float viewH) {
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(viewW, viewH);
    io.IniFilename = nullptr;
    io.FontGlobalScale = 2.5f;
    unsigned char* px; int tw, th;
    io.Fonts->GetTexDataAsAlpha8(&px, &tw, &th);
    io.Fonts->SetTexID((ImTextureID)(intptr_t)1);
    auto& host = materializr::toolDialogHost();
    host = {};
    host.w = viewW; host.h = viewH; host.grip = grip;
    float w = 0;
    for (int f = 0; f < 12; ++f) {
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        materializr::toolDialogPlace(2.5f);
        ImGui::SetNextWindowSize(ImVec2(260 * 2.5f, 0), ImGuiCond_Appearing);
        bool open = true;
        materializr::toolDialogBegin("New Box", closable ? &open : nullptr, ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
        materializr::toolDialogRemember(2.5f);
        // content narrower than the starting width, none of it stretching to fill
        ImGui::TextUnformatted("Width (X) (mm)");
        ImGui::Button("10.00", ImVec2(100, 0));
        ImGui::TextUnformatted("Box origin = corner.");
        w = ImGui::GetWindowSize().x;
        ImGui::End();
        ImGui::Render();
    }
    ImGui::DestroyContext(ctx);
    return w;
}
} // namespace

TEST(ToolDialogWidth, SelfSizingDialogIsNotStretched) {
    // The title-bar frame always sized to content; the grip frame must come out the same.
    const float titled = widthAfter(false, false, 1840, 2944);
    ASSERT_LT(titled, 600.0f);
    for (bool closable : {false, true})
        EXPECT_NEAR(widthAfter(true, closable, 1840, 2944), titled, 20.0f) << "closable=" << closable;
}

namespace {
// One self-sizing dialog driven through frames with a scripted mouse.
struct Dialog {
    ImGuiContext* ctx;
    ImVec2 pos, size;
    Dialog() {
        ctx = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(1600, 1000);
        io.IniFilename = nullptr;
        unsigned char* px; int tw, th;
        io.Fonts->GetTexDataAsAlpha8(&px, &tw, &th);
        io.Fonts->SetTexID((ImTextureID)(intptr_t)1);
        auto& host = materializr::toolDialogHost();
        host = {};
        host.w = 1600; host.h = 1000; host.grip = true;
        materializr::toolDialogSizes().bySize.clear();
    }
    ~Dialog() { ImGui::DestroyContext(ctx); materializr::toolDialogSizes().bySize.clear(); }
    void frame(ImVec2 mouse, bool down) {
        ImGuiIO& io = ImGui::GetIO();
        io.DeltaTime = 1.0f / 60.0f;
        io.AddMousePosEvent(mouse.x, mouse.y);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        materializr::toolDialogPlace(1.0f);
        materializr::toolDialogBegin("Offset", nullptr, ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
        materializr::toolDialogRemember(1.0f);
        float v = 1.0f;
        ImGui::InputFloat("Distance", &v);
        ImGui::Button("Apply to everything that is selected");
        // a number-pad well: as wide as the dialog offers
        ImGui::Button("10.00", ImVec2(ImGui::GetContentRegionAvail().x, 0));
        pos = ImGui::GetWindowPos();
        size = ImGui::GetWindowSize();
        ImGui::End();
        ImGui::Render();
    }
    ImVec2 corner() const { return ImVec2(pos.x + size.x - 3, pos.y + size.y - 3); }
};
} // namespace

TEST(ToolDialogResize, DragIsRememberedAndDoubleClickFitsAgain) {
    Dialog d;
    for (int f = 0; f < 10; ++f) d.frame(ImVec2(5, 5), false);
    const ImVec2 fitted = d.size;
    for (int f = 0; f < 10; ++f) d.frame(ImVec2(5, 5), false);
    EXPECT_FLOAT_EQ(d.size.x, fitted.x) << "a fitted dialog must not creep";
    EXPECT_FLOAT_EQ(d.size.y, fitted.y);

    const ImVec2 from = d.corner();
    d.frame(from, false); d.frame(from, false);
    d.frame(from, true);
    for (int i = 1; i <= 5; ++i) d.frame(ImVec2(from.x + 40 * i, from.y + 20 * i), true);
    for (int f = 0; f < 5; ++f) d.frame(ImVec2(from.x + 200, from.y + 100), false);
    EXPECT_NEAR(d.size.x, fitted.x + 200, 12.0f);
    EXPECT_NEAR(d.size.y, fitted.y + 100, 12.0f);
    EXPECT_EQ(materializr::toolDialogSizes().bySize.count("0:Offset"), 1u);

    // Double-click the corner, holding the second press a few frames as a hand does.
    for (int f = 0; f < 30; ++f) d.frame(ImVec2(5, 5), false);
    const ImVec2 at = d.corner();
    d.frame(at, false); d.frame(at, false);
    d.frame(at, true); d.frame(at, false); d.frame(at, true);
    d.frame(at, true); d.frame(at, true);
    for (int f = 0; f < 10; ++f) d.frame(at, false);
    EXPECT_TRUE(materializr::toolDialogSizes().bySize.empty()) << "the old size came back";
    EXPECT_NEAR(d.size.x, fitted.x, 1.0f);
    EXPECT_NEAR(d.size.y, fitted.y, 1.0f);
}

// A finger never hovers: it arrives at the corner already down. Touch also has edge
// resizing off, and a size dragged in one layout does not apply to another.
TEST(ToolDialogResize, TouchDragFromTheCornerAndPerLayoutSizes) {
    Dialog d;
    ImGui::GetIO().ConfigWindowsResizeFromEdges = false;
    for (int f = 0; f < 10; ++f) d.frame(ImVec2(5, 5), false);
    const ImVec2 fitted = d.size, from = d.corner();
    d.frame(from, true);
    for (int i = 1; i <= 5; ++i) d.frame(ImVec2(from.x + 30 * i, from.y + 10 * i), true);
    for (int f = 0; f < 5; ++f) d.frame(ImVec2(from.x + 150, from.y + 50), false);
    EXPECT_NEAR(d.size.x, fitted.x + 150, 12.0f);
    EXPECT_NEAR(d.size.y, fitted.y + 50, 12.0f);
    ASSERT_EQ(materializr::toolDialogSizes().bySize.count("0:Offset"), 1u);

    materializr::toolDialogHost().layout = 2;
    EXPECT_EQ(materializr::toolDialogSizes().bySize.count("2:Offset"), 0u);
}

// A dialog that comes out wider than it was first placed is moved left to keep its right edge
// on the shared spot. Moving it mid-frame offered the full-width fields the distance moved on
// top of the width, so it grew on every alignment frame (the "abnormally large" windows).
TEST(ToolDialogWidth, LiningUpDoesNotWidenIt) {
    for (bool grip : {false, true}) {
        Dialog d;
        materializr::toolDialogHost().grip = grip;
        const char* longest = "Box origin = corner; the rest use it as the axis base / centre.";
        float width = 0, textW = 0;
        for (int f = 0; f < 12; ++f) {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            materializr::toolDialogPlace(1.0f);
            ImGui::SetNextWindowSize(ImVec2(260, 0), ImGuiCond_Appearing);
            materializr::toolDialogBegin("New Box", nullptr, ImGuiWindowFlags_NoResize |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
            materializr::toolDialogRemember(1.0f);
            ImGui::Button("10.00", ImVec2(ImGui::GetContentRegionAvail().x, 0));
            ImGui::TextUnformatted(longest);
            textW = ImGui::CalcTextSize(longest).x;
            width = ImGui::GetWindowSize().x;
            ImGui::End();
            ImGui::Render();
        }
        EXPECT_NEAR(width, textW + 2.0f * ImGui::GetStyle().WindowPadding.x, 4.0f) << "grip=" << grip;
    }
}

// A dialog that grows - a number pad unfolding - or was left low is brought back on screen.
TEST(ToolDialogOnScreen, GrowingNearTheBottomMovesItUp) {
    Dialog d;
    auto& spot = materializr::toolDialogSpot();
    const materializr::ToolDialogSpot before = spot;
    spot = {true, -20.0f, 900.0f};                  // left near the bottom of a 1000 px view
    float rows = 2, bottom = 0, top = 0;
    for (int f = 0; f < 20; ++f) {
        if (f == 8) rows = 14;                      // the pad unfolds
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        materializr::toolDialogPlace(1.0f);
        materializr::toolDialogBegin("Move", nullptr, ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
        materializr::toolDialogRemember(1.0f);
        for (int i = 0; i < static_cast<int>(rows); ++i) ImGui::Button("7", ImVec2(120, 30));
        top = ImGui::GetWindowPos().y;
        bottom = top + ImGui::GetWindowSize().y;
        ImGui::End();
        ImGui::Render();
    }
    EXPECT_LE(bottom, 1000.0f) << "the bottom rows are off the screen";
    EXPECT_GE(top, 0.0f);
    spot = before;
}

// A dialog taller than the view (New Cylinder on an 11 inch tablet) stops at its height and scrolls,
// so its last row can be reached. ImGui only limits it to the whole display, and the view is less
// than that: below the top bar (`barH`, modern) or below floating buttons (`chrome`, im-touch). It
// ran off the bottom by that much and was held there.
TEST(ToolDialogOnScreen, TallerThanTheViewScrolls) {
    struct View { float barH, chrome; int rows; };
    for (bool grip : {false, true})
        for (View v : {View{0, 0, 40}, View{160, 0, 40}, View{160, 0, 27}, View{0, 120, 40}}) {
            Dialog d;
            auto& host = materializr::toolDialogHost();
            host.grip = grip;
            host.y = v.barH;
            host.h = 1000.0f - v.barH;
            host.chromeBottom = v.chrome;
            const float roomTop = std::max(v.barH, v.chrome);
            auto& spot = materializr::toolDialogSpot();
            const materializr::ToolDialogSpot before = spot;
            spot = {};
            float top = 0, bottom = 0, lastRow = 0, scrollMax = 0;
            for (int f = 0; f < 20; ++f) {
                ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
                ImGui::NewFrame();
                materializr::toolDialogPlace(1.0f);
                materializr::toolDialogBegin("New Cylinder", nullptr, ImGuiWindowFlags_NoResize |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
                materializr::toolDialogRemember(1.0f);
                if (f > 10) ImGui::SetScrollY(ImGui::GetScrollMaxY());
                for (int i = 0; i < v.rows; ++i) ImGui::Button("+10", ImVec2(120, 30));
                lastRow = ImGui::GetItemRectMax().y;   // 27 rows: under the display, over the view
                scrollMax = ImGui::GetScrollMaxY();
                top = ImGui::GetWindowPos().y;
                bottom = top + ImGui::GetWindowSize().y;
                ImGui::End();
                ImGui::Render();
            }
            SCOPED_TRACE(testing::Message() << "grip=" << grip << " bar=" << v.barH
                                            << " chrome=" << v.chrome << " rows=" << v.rows);
            EXPECT_LE(bottom, 1000.0f + 0.5f);
            EXPECT_GE(top, roomTop - 0.5f);
            EXPECT_GT(scrollMax, 0.0f);
            EXPECT_LE(lastRow, bottom) << "the last row cannot be reached";
            spot = before;
        }
}

// ImGui keeps the scroll of a closed window: a tall dialog scrolled down to Create opened at the
// bottom the next time. It must open at the top, and keep its scroll for as long as it is open.
TEST(ToolDialogOnScreen, TallDialogOpensAtTheTopAgain) {
    for (bool grip : {false, true})
        for (const char* name : {"New Box", "Lathe###RevolvePopup"}) {
            Dialog d;
            materializr::toolDialogHost().grip = grip;
            float whileOpen = 0, scrollMax = 0, reopened = -1, settled = -1;
            for (int f = 0; f < 50; ++f) {
                ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
                ImGui::NewFrame();
                if (f < 20 || f >= 30) {   // closed for ten frames
                    materializr::toolDialogPlace(1.0f);
                    materializr::toolDialogBegin(name, nullptr, ImGuiWindowFlags_NoResize |
                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
                    materializr::toolDialogRemember(1.0f);
                    if (f == 10) ImGui::SetScrollY(ImGui::GetScrollMaxY());
                    for (int i = 0; i < 40; ++i) ImGui::Button("+10", ImVec2(120, 30));
                    if (f == 19) { whileOpen = ImGui::GetScrollY(); scrollMax = ImGui::GetScrollMaxY(); }
                    if (f == 30) reopened = ImGui::GetScrollY();
                    if (f == 49) settled = ImGui::GetScrollY();
                    ImGui::End();
                }
                ImGui::Render();
            }
            SCOPED_TRACE(testing::Message() << "grip=" << grip << " name=" << name);
            EXPECT_GT(scrollMax, 0.0f);
            EXPECT_FLOAT_EQ(whileOpen, scrollMax) << "scrolled back while open";
            EXPECT_FLOAT_EQ(reopened, 0.0f);
            EXPECT_FLOAT_EQ(settled, 0.0f);
        }
}

// Touch: a drag on the empty space of a dialog that scrolls must not move it (the app turns that
// drag into scrolling); a drag on the grip still does, and so does one on a dialog that fits.
TEST(ToolDialogOnScreen, TouchDragScrollsATallDialogAndMovesAShortOne) {
    struct Case { int rows; bool onGrip; bool moves; };
    for (Case c : {Case{40, false, false}, Case{40, true, true}, Case{3, false, true}}) {
        Dialog d;
        materializr::setTouchMode(true);
        auto& spot = materializr::toolDialogSpot();
        const materializr::ToolDialogSpot before = spot;
        spot = {};
        ImVec2 pos, size, press;
        float startX = 0;
        for (int f = 0; f < 30; ++f) {
            ImGuiIO& io = ImGui::GetIO();
            io.DeltaTime = 1.0f / 60.0f;
            if (f == 10) {   // empty space right of the buttons, or the middle of the grip
                startX = pos.x;
                press = c.onGrip ? ImVec2(pos.x + size.x * 0.5f, pos.y + 14.0f)
                                 : ImVec2(pos.x + size.x - 60.0f, pos.y + 90.0f);
                io.AddMousePosEvent(press.x, press.y);
            }
            if (f == 12) io.AddMouseButtonEvent(0, true);
            if (f > 13 && f < 24) io.AddMousePosEvent(press.x - 12.0f * (f - 13), press.y);
            if (f == 25) io.AddMouseButtonEvent(0, false);
            ImGui::NewFrame();
            materializr::toolDialogPlace(1.0f);
            ImGui::SetNextWindowSize(ImVec2(400, 0), ImGuiCond_Appearing);
            materializr::toolDialogBegin("New Cylinder", nullptr, ImGuiWindowFlags_NoResize |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
            materializr::toolDialogRemember(1.0f);
            ImGui::Dummy(ImVec2(380, 1));
            for (int i = 0; i < c.rows; ++i) {
                ImGui::PushID(i);
                ImGui::Button("+10", ImVec2(120, 30));
                ImGui::PopID();
            }
            pos = ImGui::GetWindowPos();
            size = ImGui::GetWindowSize();
            ImGui::End();
            ImGui::Render();
        }
        SCOPED_TRACE(testing::Message() << "rows=" << c.rows << " onGrip=" << c.onGrip);
        if (c.moves) EXPECT_LT(pos.x, startX - 60.0f);
        else         EXPECT_NEAR(pos.x, startX, 1.0f);
        materializr::setTouchMode(false);
        spot = before;
    }
}

// A dialog wider than the view: a phone held upright, where the Modern side panels leave the view a
// strip in the middle. It was lined up on the strip and ran off the right edge of the screen.
TEST(ToolDialogOnScreen, WiderThanTheViewStaysOnTheScreen) {
    struct View { float x, w, dialog; };
    for (bool grip : {false, true})
        for (View v : {View{370, 150, 700}, View{370, 150, 100}, View{600, 380, 500}, View{0, 1000, 700}}) {
            Dialog d;
            auto& host = materializr::toolDialogHost();
            const materializr::ToolDialogHost hostBefore = host;
            host.grip = grip;
            host.x = v.x;
            host.w = v.w;
            ImGui::GetIO().DisplaySize.x = 1000.0f;
            auto& spot = materializr::toolDialogSpot();
            const materializr::ToolDialogSpot before = spot;
            spot = {};
            const float screen = ImGui::GetIO().DisplaySize.x;
            float left = 0, right = 0;
            for (int f = 0; f < 12; ++f) {
                ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
                ImGui::NewFrame();
                materializr::toolDialogPlace(1.0f);
                materializr::toolDialogBegin("New Cone", nullptr, ImGuiWindowFlags_NoResize |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
                materializr::toolDialogRemember(1.0f);
                ImGui::Button("Create", ImVec2(v.dialog, 30));
                left = ImGui::GetWindowPos().x;
                right = left + ImGui::GetWindowSize().x;
                ImGui::End();
                ImGui::Render();
            }
            SCOPED_TRACE(testing::Message() << "grip=" << grip << " view=" << v.x << "+" << v.w
                                            << " dialog=" << v.dialog);
            const bool fits = right - left <= v.w;   // then it keeps to the view, as before
            EXPECT_GE(left, (fits ? v.x : 0.0f) - 0.5f);
            EXPECT_LE(right, (fits ? v.x + v.w : screen) + 0.5f);
            spot = before;
            host = hostBefore;
        }
}

// im-touch: turning the device upright adds a second row of floating buttons. A dialog that is open
// moves below it; one the user then puts higher up stays there.
TEST(ToolDialogOnScreen, OpenDialogClearsANewRowOfButtons) {
    Dialog d;
    auto& host = materializr::toolDialogHost();
    auto& spot = materializr::toolDialogSpot();
    const materializr::ToolDialogSpot before = spot;
    spot = {};
    host.chromeBottom = 110.0f;
    float top = 0;
    auto frames = [&](int n, float moveTo = -1.0f) {
        for (int f = 0; f < n; ++f) {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            materializr::toolDialogPlace(1.0f);
            if (f == 0 && moveTo >= 0.0f) ImGui::SetNextWindowPos(ImVec2(400, moveTo));
            materializr::toolDialogBegin("New Cylinder", nullptr, ImGuiWindowFlags_NoResize |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
            materializr::toolDialogRemember(1.0f);
            for (int i = 0; i < 20; ++i) ImGui::Button("+10", ImVec2(120, 30));
            top = ImGui::GetWindowPos().y;
            ImGui::End();
            ImGui::Render();
        }
    };
    frames(8);
    EXPECT_LT(top, 200.0f);
    host.chromeBottom = 200.0f;
    frames(3);
    EXPECT_GE(top, 200.0f) << "its grip is behind the buttons";
    frames(3, /*moveTo=*/60.0f);
    EXPECT_FLOAT_EQ(top, 60.0f);
    spot = before;
}

// Settings on a phone: wider than the screen, then the phone is turned. All of it is on the screen
// each time, and a window the user moves on a big screen is left where it is put.
TEST(WindowOnScreen, FitsWhenOpenedAndWhenTurned) {
    Dialog d;
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 display = io.DisplaySize;
    ImVec2 pos, size;
    auto frames = [&](int n, bool move = false) {
        for (int f = 0; f < n; ++f) {
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            if (f == 0 && move) ImGui::SetNextWindowPos(ImVec2(700, 300));
            else ImGui::SetNextWindowPos(ImVec2(300, 90), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(630, 420), ImGuiCond_Appearing);
            bool open = true;
            materializr::beginOnScreen("Settings", &open, ImGuiWindowFlags_NoSavedSettings);
            pos = ImGui::GetWindowPos();
            size = ImGui::GetWindowSize();
            ImGui::End();
            ImGui::Render();
        }
    };
    auto onScreen = [&] {
        EXPECT_GE(pos.x, 0.0f);
        EXPECT_GE(pos.y, 0.0f);
        EXPECT_LE(pos.x + size.x, io.DisplaySize.x);
        EXPECT_LE(pos.y + size.y, io.DisplaySize.y);
    };
    io.DisplaySize = ImVec2(411, 890);      // upright
    frames(3);
    onScreen();
    io.DisplaySize = ImVec2(890, 411);      // on its side
    frames(3);
    onScreen();
    io.DisplaySize = ImVec2(411, 890);
    frames(3);
    onScreen();
    io.DisplaySize = ImVec2(1000, 1000);
    frames(3);
    frames(3, /*move=*/true);
    EXPECT_FLOAT_EQ(pos.x, 700.0f) << "moved partly off the edge on purpose";
    io.DisplaySize = display;
}
