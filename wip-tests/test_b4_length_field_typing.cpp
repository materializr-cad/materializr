// 1.8.0-beta.4 tester (11-7-26): a number typed into a desktop length field was
// dropped (cappedStepperInput read IsItemEdited(), which NoMarkEdited keeps
// false). Drives the real widget in a headless ImGui context.
#include "ui/LengthField.h"
#include <gtest/gtest.h>
#include <imgui.h>

TEST(LengthFieldTyping, TypedDigitsReachTheValue) {
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 600);
    unsigned char* px; int w, h;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);

    double mm = 10.0;
    bool everChanged = false;
    for (int frame = 0; frame < 6; ++frame) {
        io.DeltaTime = 1.0f / 60.0f;
        if (frame == 2) io.AddInputCharacter('2');
        if (frame == 3) io.AddInputCharacter('5');
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(400, 200));
        ImGui::Begin("t");
        if (frame == 0) ImGui::SetKeyboardFocusHere();
        if (materializr::lengthField("Size", &mm).changed) everChanged = true;
        ImGui::End();
        ImGui::Render();
    }
    EXPECT_TRUE(everChanged);
    EXPECT_NEAR(mm, 25.0, 1e-9) << "AutoSelectAll replaces the old text, so '2','5' reads 25";
    ImGui::DestroyContext(ctx);
}
