// The small fixed windows over the 3D view stay above it and under the tool windows (#228).
#include <imgui.h>
#include <imgui_internal.h>
#include <gtest/gtest.h>

#include "app/layout/LayoutCommon.h"
#include "ui/WindowOrder.h"

namespace {
constexpr ImGuiWindowFlags kButtons = materializr::layoutui::kFloatingWindowFlags;
constexpr ImGuiWindowFlags kBack =
    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings;

const ImVec2 kEmptyView(900, 900), kFreeButton(60, 150), kOverlap(80, 260), kLateOverlap(230, 290),
    kCornerFree(660, 650), kCornerOverlap(560, 650), kBarFree(30, 750), kBarOverlap(90, 750);

// The app's frame order: dock host, button windows, viewport, tool window.
struct Shell {
    bool classic = false, timeline = false, modernPanel = false, toolWindow = false, openPopup = false;
    ImVec2 toolAt = ImVec2(50, 220), secondToolAt = ImVec2(0, 0);   // second: 0,0 = closed
    ImVec2 barAt = ImVec2(10, 700);
    int buttonTaps = 0, toolTaps = 0, popupTaps = 0, secondTaps = 0, barTaps = 0;

    Shell() {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(1600, 1000);
        io.IniFilename = nullptr;
        unsigned char* px; int w, h;
        io.Fonts->GetTexDataAsAlpha8(&px, &w, &h);
        io.Fonts->SetTexID((ImTextureID)(intptr_t)1);
    }
    ~Shell() { ImGui::DestroyContext(); }

    static void beginFull(const char* name, ImGuiWindowFlags flags) {
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin(name, nullptr, flags);
    }
    void frame(ImVec2 mouse = kEmptyView, bool down = false) {
        ImGuiIO& io = ImGui::GetIO();
        io.DeltaTime = 1.0f / 60.0f;
        io.AddMousePosEvent(mouse.x, mouse.y);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        beginFull("DockHost", kBack | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::End();
        if (!classic) {
            ImGui::SetNextWindowPos(ImVec2(10, 100));
            ImGui::Begin("##LiteToolBar", nullptr, kButtons);
            if (ImGui::Button("A", ImVec2(100, 100))) ++buttonTaps;
            if (ImGui::Button("B", ImVec2(100, 100))) ++buttonTaps;
            if (openPopup) { ImGui::OpenPopup("menu"); openPopup = false; }
            if (ImGui::BeginPopup("menu")) {
                if (ImGui::Button("Item", ImVec2(300, 200))) ++popupTaps;
                ImGui::EndPopup();
            }
            ImGui::End();
            if (timeline) {
                ImGui::SetNextWindowPos(ImVec2(200, 260));
                ImGui::Begin("##LiteTimeline", nullptr, kButtons);
                if (ImGui::Button("T", ImVec2(100, 60))) ++buttonTaps;
                ImGui::End();
            }
            ImGui::SetNextWindowPos(ImVec2(540, 600));
            ImGui::Begin("##LiteFab", nullptr, materializr::layoutui::kCornerWindowFlags);
            if (ImGui::Button("Apply", ImVec2(150, 100))) ++buttonTaps;
            ImGui::End();
        }
        if (modernPanel) {
            ImGui::SetNextWindowPos(ImVec2(1000, 400));
            ImGui::SetNextWindowSize(ImVec2(100, 200));
            ImGui::Begin("##TouchRail", nullptr, materializr::layoutui::kShellWindowFlags);
            ImGui::End();
        }
        beginFull("Viewport", classic ? kBack : kBack | ImGuiWindowFlags_NoBringToFrontOnFocus);
        // Drawn from inside the viewport in every layout; flagged only outside Classic.
        ImGui::SetNextWindowPos(barAt);
        ImGui::Begin("##ViewportBarLeft", nullptr,
                     classic ? kButtons & ~ImGuiWindowFlags_NoBringToFrontOnFocus : kButtons);
        if (ImGui::Button("Move: Off", ImVec2(200, 90))) ++barTaps;
        ImGui::End();
        ImGui::End();
        if (modernPanel) {   // Modern's edge tab, flush with the rail drawn before the viewport
            ImGui::SetNextWindowPos(ImVec2(1100, 480));
            ImGui::SetNextWindowSize(ImVec2(18, 40));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::Begin("##railTab", nullptr, materializr::layoutui::kShellWindowFlags);
            if (ImGui::InvisibleButton("##grip", ImVec2(18, 40))) ++buttonTaps;
            ImGui::End();
            ImGui::PopStyleVar(2);
        }
        if (!classic) materializr::keepViewportAtBack();
        if (toolWindow) {
            ImGui::SetNextWindowPos(toolAt, ImGuiCond_Appearing);
            ImGui::Begin("##MovePanel", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::BeginChild("rows", ImVec2(260, 100));
            if (ImGui::Button("P", ImVec2(250, 90))) ++toolTaps;
            ImGui::EndChild();
            ImGui::End();
        }
        if (secondToolAt.x > 0.0f) {
            ImGui::SetNextWindowPos(secondToolAt, ImGuiCond_Appearing);
            ImGui::Begin("##SecondPanel", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize);
            if (ImGui::Button("S", ImVec2(250, 90))) ++secondTaps;
            ImGui::End();
        }
        ImGui::Render();
    }
    void settle() { for (int i = 0; i < 4; ++i) frame(); }
    enum Hit { Nothing, Button, NavigationBar, ToolWindow, SecondTool, Popup };
    Hit tap(ImVec2 at) {
        buttonTaps = toolTaps = popupTaps = secondTaps = barTaps = 0;
        frame(at); frame(at, true); frame(at, true); frame(at); frame(at);
        if (popupTaps) return Popup;
        if (toolTaps) return ToolWindow;
        if (barTaps) return NavigationBar;
        if (secondTaps) return SecondTool;
        return buttonTaps ? Button : Nothing;
    }
};

// false: started in im-touch. true: switched to it from Classic, so the viewport is older.
class WindowOrder : public ::testing::TestWithParam<bool> {
protected:
    Shell shell;
    void SetUp() override {
        if (GetParam()) { shell.classic = true; shell.settle(); shell.classic = false; }
        shell.settle();
    }
};
} // namespace

TEST_P(WindowOrder, ButtonsAreAboveTheViewport) {
    EXPECT_EQ(shell.tap(kFreeButton), Shell::Button);
}

TEST_P(WindowOrder, TappedButtonsStayUnderAToolWindow) {
    shell.toolWindow = true;
    shell.settle();
    EXPECT_EQ(shell.tap(kOverlap), Shell::ToolWindow);
    EXPECT_EQ(shell.tap(kFreeButton), Shell::Button);
    EXPECT_EQ(shell.tap(kOverlap), Shell::ToolWindow);
}

TEST_P(WindowOrder, ButtonsThatAppearLaterStayUnderAToolWindow) {
    shell.toolWindow = true;
    shell.settle();
    shell.timeline = true;
    shell.settle();
    EXPECT_EQ(shell.tap(kLateOverlap), Shell::ToolWindow);
    shell.toolWindow = false;
    shell.settle();
    EXPECT_EQ(shell.tap(kLateOverlap), Shell::Button);   // above the viewport all the same
}

TEST_P(WindowOrder, PopupOfAButtonOpensOnTop) {
    shell.toolWindow = true;
    shell.settle();
    shell.openPopup = true;
    shell.settle();
    ImVec2 centre(0, 0);
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
        if (w->WasActive && (w->Flags & ImGuiWindowFlags_Popup)) centre = w->Rect().GetCenter();
    EXPECT_EQ(shell.tap(centre), Shell::Popup);
}

TEST_P(WindowOrder, OrderSurvivesALayoutSwitch) {
    shell.toolWindow = true;
    shell.settle();
    shell.classic = true;
    shell.settle();
    shell.classic = false;
    shell.settle();
    EXPECT_EQ(shell.tap(kFreeButton), Shell::Button);
    EXPECT_EQ(shell.tap(kOverlap), Shell::ToolWindow);
}

TEST_P(WindowOrder, TappingTheViewportDoesNotRaiseIt) {
    shell.toolWindow = true;
    shell.settle();
    EXPECT_EQ(shell.tap(kEmptyView), Shell::Nothing);
    EXPECT_EQ(shell.tap(kFreeButton), Shell::Button);
    EXPECT_EQ(shell.tap(kOverlap), Shell::ToolWindow);
}

TEST_P(WindowOrder, ToolWindowsStillRaiseOverEachOther) {
    shell.toolWindow = true;                    // x 50..325, y 220..335
    shell.settle();
    shell.secondToolAt = ImVec2(200, 220);      // opens over its right half
    shell.settle();
    EXPECT_EQ(shell.tap(ImVec2(260, 260)), Shell::SecondTool);
    EXPECT_EQ(shell.tap(kOverlap), Shell::ToolWindow);
    EXPECT_EQ(shell.tap(ImVec2(260, 260)), Shell::ToolWindow);
}

TEST_P(WindowOrder, CornerButtonsCanStillBeLifted) {
    shell.toolAt = ImVec2(330, 600);            // covers the left part of the corner button
    shell.toolWindow = true;
    shell.settle();
    EXPECT_EQ(shell.tap(kCornerOverlap), Shell::ToolWindow);
    EXPECT_EQ(shell.tap(kCornerFree), Shell::Button);
    EXPECT_EQ(shell.tap(kCornerOverlap), Shell::Button);
}

TEST_P(WindowOrder, NavigationBarFollowsTheLayout) {
    shell.toolAt = ImVec2(60, 700);
    shell.toolWindow = true;
    shell.settle();
    EXPECT_EQ(shell.tap(kBarFree), Shell::NavigationBar);
    EXPECT_EQ(shell.tap(kBarOverlap), Shell::ToolWindow);
    shell.classic = true;
    shell.settle();
    EXPECT_EQ(shell.tap(kBarFree), Shell::NavigationBar);   // not lost behind the view in Classic
    shell.classic = false;
    shell.settle();
    // The tap in Classic raised the bar; the first tap on the tool window puts it back under.
    EXPECT_EQ(shell.tap(ImVec2(280, 750)), Shell::ToolWindow);
    EXPECT_EQ(shell.tap(kBarFree), Shell::NavigationBar);
    EXPECT_EQ(shell.tap(kBarOverlap), Shell::ToolWindow);
}

TEST_P(WindowOrder, AFullToolBarStaysBehindTheNavigationBar) {
    shell.barAt = ImVec2(10, 250);              // over the lower tool bar button
    shell.settle();
    EXPECT_EQ(shell.tap(ImVec2(60, 290)), Shell::NavigationBar);
    EXPECT_EQ(shell.tap(kFreeButton), Shell::Button);
    EXPECT_EQ(shell.tap(ImVec2(60, 290)), Shell::NavigationBar);
}

// In touch mode every window also takes taps 8 px outside its border.
TEST_P(WindowOrder, ModernsEdgeTabStaysAboveThePanelItTouches) {
    ImGui::GetStyle().TouchExtraPadding = ImVec2(8, 8);
    shell.modernPanel = true;
    shell.settle();
    EXPECT_EQ(shell.tap(ImVec2(1104, 500)), Shell::Button);
    EXPECT_EQ(shell.tap(ImVec2(1114, 500)), Shell::Button);
}

INSTANTIATE_TEST_SUITE_P(StartedIn, WindowOrder, ::testing::Bool(),
                         [](const auto& i) { return i.param ? "Classic" : "ImTouch"; });
