// A number typed on the touch pad counts when the user goes on without Enter.
//
// The pad shows the typed digits in the field, but only its own Enter handed them
// over. Tapping Apply Changes (or Confirm, Create, another field) used the old
// value, with the new one still on screen and no message.
#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>
#include <gtest/gtest.h>

#include "touch_mode.h"
#include "ui/NumField.h"
#include "ui/TouchIcons.h"
#include "ui/TouchWidgets.h"

#include <functional>
#include <string>

namespace {

using namespace materializr;

// One window with two number fields and an Apply button, driven by taps.
struct Panel {
    ImGuiContext* ctx;
    double a = 18.123456, b = 5.0;
    int applied = 0;            // how often Apply went through
    double aAtApply = -1.0;     // what it then read
    bool applyFirst = false;    // Apply drawn before the fields (a corner button)
    bool open = true;
    std::string title;          // its own ids: which pad is open outlives a panel
    std::function<bool()> enabled = [] { return true; };

    Panel() {
        static int count = 0;
        title = "Panel " + std::to_string(++count);
        touchModeRef() = true;
        ctx = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(500, 900);
        io.IniFilename = nullptr;
        unsigned char* px; int w, h;
        io.Fonts->GetTexDataAsAlpha8(&px, &w, &h);
        io.Fonts->SetTexID((ImTextureID)(intptr_t)1);
        for (int i = 0; i < 3; ++i) frame();
    }
    ~Panel() {
        ImGui::DestroyContext(ctx);
        touchModeRef() = false;
    }

    void applyButton() {
        const bool on = enabled();
        ImGui::BeginDisabled(!on);
        const bool go = touchui::confirmTap(ImGui::Button("Apply Changes", ImVec2(-1, 40)));
        ImGui::EndDisabled();
        if (go) { ++applied; aAtApply = a; }
    }
    // `inside` runs in the window, to work out ids there.
    void frame(const std::function<void()>& inside = {}) {
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        if (open) {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(500, 900));
            ImGui::Begin(title.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings);
            if (applyFirst) applyButton();
            inputNumber("Width", &a, 0.1, 1.0, "%.2f");
            inputNumber("Depth", &b, 0.1, 1.0, "%.2f");
            if (!applyFirst) applyButton();
            if (inside) inside();
            ImGui::End();
        }
        ImGui::Render();
    }
    // The spot where the item with this id is, found by moving the pointer there.
    ImVec2 find(const std::function<ImGuiID()>& idOf) {
        ImGuiID id = 0;
        frame([&] { id = idOf(); });
        for (float y = 4; y < 900; y += 8)
            for (float x = 12; x < 500; x += 12) {
                ImGui::GetIO().AddMousePosEvent(x, y);
                frame();
                if (ctx->HoveredId == id) return ImVec2(x, y);
            }
        ADD_FAILURE() << "item not on screen";
        return ImVec2(-1, -1);
    }
    void tap(ImVec2 p) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(p.x, p.y);
        io.AddMouseButtonEvent(0, true);
        for (int i = 0; i < 3; ++i) frame();
        io.AddMouseButtonEvent(0, false);
        for (int i = 0; i < 5; ++i) frame();
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        frame();
    }
    static ImGuiID inField(const char* field, const std::function<ImGuiID()>& f) {
        ImGui::PushID(field);
        const ImGuiID id = f();
        ImGui::PopID();
        return id;
    }
    // A field's button is labelled with its value; its id follows the text shown.
    void tapField(const char* field, const std::string& shown) {
        tap(find([&] { return inField(field, [&] { return ImGui::GetID(shown.c_str()); }); }));
    }
    void key(const char* field, char k) {
        static const std::string order = "789456123.0<";
        const int n = static_cast<int>(order.find(k));
        const std::string label(1, k);
        tap(find([&] {
            return inField(field, [&] {
                ImGui::PushID("##pad");
                ImGui::PushID(n);
                const ImGuiID id = ImGui::GetID(label.c_str());
                ImGui::PopID();
                ImGui::PopID();
                return id;
            });
        }));
    }
    void tapInField(const char* field, const char* button) {
        tap(find([&] { return inField(field, [&] { return ImGui::GetID(button); }); }));
    }
    void apply() { tap(find([] { return ImGui::GetID("Apply Changes"); })); }
};

} // namespace

TEST(PadConfirm, ATypedNumberCountsWithoutEnter) {
    for (bool applyFirst : {false, true}) {
        Panel p;
        p.applyFirst = applyFirst;
        p.tapField("Width", "18.12");
        p.key("Width", '1');
        p.key("Width", '4');
        EXPECT_NEAR(p.a, 18.123456, 1e-12) << "half-typed digits must not reach the model";
        p.apply();
        EXPECT_EQ(p.applied, 1) << "applyFirst=" << applyFirst;
        EXPECT_DOUBLE_EQ(p.aAtApply, 14.0) << "applyFirst=" << applyFirst;
        p.apply();
        EXPECT_EQ(p.applied, 2) << "the next tap is an ordinary one";
    }
}

TEST(PadConfirm, EnterStillWorksAsBefore) {
    Panel p;
    p.tapField("Width", "18.12");
    p.key("Width", '7');
    p.tapInField("Width", "Enter");
    EXPECT_DOUBLE_EQ(p.a, 7.0);
    p.apply();
    EXPECT_EQ(p.applied, 1);
    EXPECT_DOUBLE_EQ(p.aAtApply, 7.0);
}

TEST(PadConfirm, AnOpenPadWithNothingTypedChangesNothing) {
    // The pad opens with the value rounded to two decimals. Taking that would
    // move the model without anybody having typed anything.
    Panel p;
    p.tapField("Width", "18.12");
    p.apply();
    EXPECT_EQ(p.applied, 1);
    EXPECT_DOUBLE_EQ(p.aAtApply, 18.123456);
}

TEST(PadConfirm, GoingToTheNextFieldKeepsTheFirstNumber) {
    Panel p;
    p.tapField("Width", "18.12");
    p.key("Width", '9');
    p.tapField("Depth", "5.00");
    EXPECT_DOUBLE_EQ(p.a, 9.0);
    p.key("Depth", '3');
    p.apply();
    EXPECT_EQ(p.applied, 1);
    EXPECT_DOUBLE_EQ(p.a, 9.0);
    EXPECT_DOUBLE_EQ(p.b, 3.0);
}

TEST(PadConfirm, TheCrossThrowsTheNumberAway) {
    Panel p;
    p.tapField("Width", "18.12");
    p.key("Width", '9');
    p.tapInField("Width", MZ_ICON_CLOSE);
    p.apply();
    EXPECT_EQ(p.applied, 1);
    EXPECT_DOUBLE_EQ(p.aAtApply, 18.123456);
}

TEST(PadConfirm, ANumberThatSwitchesTheButtonOffIsNotApplied) {
    Panel p;
    p.enabled = [&] { return p.a > 1.0; };
    p.tapField("Width", "18.12");
    p.key("Width", '0');
    p.apply();
    EXPECT_DOUBLE_EQ(p.a, 0.0);
    EXPECT_EQ(p.applied, 0);
}

TEST(PadConfirm, AGreyButtonCanBeTappedOnceANumberIsTyped) {
    Panel p;
    p.a = 0.0;
    p.enabled = [&] { return p.a > 1.0 || touchui::numberTyped(); };
    p.apply();
    EXPECT_EQ(p.applied, 0);
    p.tapField("Width", "0.00");
    p.key("Width", '6');
    p.apply();
    EXPECT_EQ(p.applied, 1);
    EXPECT_DOUBLE_EQ(p.aAtApply, 6.0);
    // Still no good with the new number: the tap does nothing.
    p.tapField("Width", "6.00");
    p.key("Width", '0');
    p.apply();
    EXPECT_EQ(p.applied, 1);
    EXPECT_DOUBLE_EQ(p.a, 0.0);
}

TEST(PadConfirm, AClosedPanelLeavesNothingBehind) {
    // The panel goes away on the very tap that asked for the number: neither the
    // number nor the Apply may turn up when it is opened again.
    Panel p;
    p.tapField("Width", "18.12");
    p.key("Width", '9');
    const ImVec2 at = p.find([] { return ImGui::GetID("Apply Changes"); });
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    io.AddMouseButtonEvent(0, true);
    p.frame(); p.frame();
    io.AddMouseButtonEvent(0, false);
    p.frame();                       // Apply asks for the number
    p.open = false;
    for (int i = 0; i < 3; ++i) p.frame();
    p.tap(ImVec2(250, 450));
    p.open = true;
    for (int i = 0; i < 5; ++i) p.frame();
    EXPECT_DOUBLE_EQ(p.a, 18.123456);
    EXPECT_EQ(p.applied, 0);
}
