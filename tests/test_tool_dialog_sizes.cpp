// Sizes the user dragged tool dialogs to (#234) are written to the settings file as
// "name=w,h;name=w,h" and read back; junk in the file must not produce a dialog that is
// unusably small or huge.
#include <gtest/gtest.h>

#include "ui/ToolDialogSpot.h"

using namespace materializr;

TEST(ToolDialogSizes, RoundTrip) {
    auto& m = toolDialogSizes().bySize;
    m.clear();
    m["Offset"] = {320.0f, 240.0f};
    m["Construction Plane"] = {400.0f, 300.0f};
    const std::string text = serializeToolDialogSizes();

    m.clear();
    parseToolDialogSizes(text);
    ASSERT_EQ(m.size(), 2u);
    EXPECT_FLOAT_EQ(m["Offset"].first, 320.0f);
    EXPECT_FLOAT_EQ(m["Offset"].second, 240.0f);
    EXPECT_FLOAT_EQ(m["Construction Plane"].first, 400.0f);
    m.clear();
}

TEST(ToolDialogSizes, JunkIsIgnored) {
    auto& m = toolDialogSizes().bySize;
    m.clear();
    parseToolDialogSizes("good=300,200;nosize;=5,5;tiny=10,10;huge=99999,99999;bad=a,b;;also good=250,150");
    EXPECT_EQ(m.size(), 2u);
    EXPECT_EQ(m.count("good"), 1u);
    EXPECT_EQ(m.count("also good"), 1u);
    parseToolDialogSizes("");
    EXPECT_TRUE(m.empty());
}
