// Issue #237: pressing Tab in a tool dialog must move straight from one input
// field to the next, skipping the -10 .. +10 stepper buttons and sliders.
#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>
#include <gtest/gtest.h>

#include "ui/LengthField.h"
#include "ui/StepperRow.h"
#include "ui/ToolDialog.h"

TEST(TabFocusOrder, SingleTabSkipsSteppersAndSliders) {
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.IniFilename = nullptr;
    unsigned char* px = nullptr;
    int tw = 0, th = 0;
    io.Fonts->GetTexDataAsAlpha8(&px, &tw, &th);
    io.Fonts->SetTexID((ImTextureID)(intptr_t)1);

    materializr::toolDialogHost() = {};
    materializr::toolDialogHost().w = 1280;
    materializr::toolDialogHost().h = 720;

    double w = 10.0, h = 20.0;
    float angle = 30.0f;
    bool focusFirst = true;
    int activeField = -1;

    auto stepFrame = [&](bool pressTab) {
        io.DeltaTime = 1.0f / 60.0f;
        if (pressTab) io.AddKeyEvent(ImGuiKey_Tab, true);
        ImGui::NewFrame();
        if (pressTab) io.AddKeyEvent(ImGuiKey_Tab, false);

        materializr::toolDialogPlace(1.0f);
        materializr::toolDialogBegin("TabTest", nullptr,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_AlwaysAutoResize);

        activeField = -1;
        if (focusFirst) {
            ImGui::SetKeyboardFocusHere();
            focusFirst = false;
        }
        auto r1 = materializr::lengthField("Width", &w);
        if (r1.active) activeField = 0;
        ImGui::PushID("wStep");
        materializr::lengthStepperRow("##step", &w, true, 0.1, 1000.0, 0.0, false);
        ImGui::PopID();
        materializr::lengthSlider("##wSlider", &w, 0.1, 100.0);

        auto r2 = materializr::lengthField("Height", &h);
        if (r2.active) activeField = 1;
        ImGui::PushID("hStep");
        materializr::lengthStepperRow("##step", &h, true, 0.1, 1000.0, 0.0, false);
        ImGui::PopID();

        ImGui::InputFloat("Angle", &angle, 0.0f, 0.0f, "%.1f");
        if (ImGui::IsItemActive()) activeField = 2;
        materializr::stepperRow("angStep", &angle, true, -360.0f, 360.0f);

        ImGui::End();
        ImGui::Render();
    };

    // Focus field 0 initially.
    stepFrame(false);
    stepFrame(false);
    ASSERT_EQ(activeField, 0) << "first field should start active";

    // One Tab press must jump straight past the 6 stepper buttons + slider to field 1.
    stepFrame(true);
    stepFrame(false);
    EXPECT_EQ(activeField, 1) << "single Tab should jump directly from Width to Height";

    // One more Tab press must jump straight past Height's stepper buttons to Angle.
    stepFrame(true);
    stepFrame(false);
    EXPECT_EQ(activeField, 2) << "single Tab should jump directly from Height to Angle";

    // One more Tab press wraps straight back to Width.
    stepFrame(true);
    stepFrame(false);
    EXPECT_EQ(activeField, 0) << "single Tab should wrap directly from Angle back to Width";

    ImGui::DestroyContext(ctx);
}
