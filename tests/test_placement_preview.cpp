// The Text, SVG and Airfoil tools share one placement preview (box + letter
// outlines) in SketchTool. It belongs to the tool that filled it: the letters
// typed for Text used to stay on the cursor through an SVG import (#268).

#include "modeling/Sketch.h"
#include "modeling/SketchTool.h"
#include "modeling/SvgImport.h"
#include "modeling/TextSketchOp.h"

#include <gtest/gtest.h>
#include <glm/glm.hpp>
#include <string>

namespace materializr {
int SvgImport::place(Sketch*, const SvgPaths&, glm::vec2, float, float, float, bool, bool) { return 0; }
int TextSketch::generate(Sketch*, const std::string&, const std::string&,
                         glm::vec2, float, float) { return 0; }
}

using materializr::SketchTool;
using materializr::SketchToolMode;

namespace {
// What the Text panel leaves behind: a measured box and one glyph contour.
void previewText(SketchTool& tool) {
    tool.setMode(SketchToolMode::Text);
    tool.setTextPreviewBox({0, 0}, {25, 8});
    tool.setTextPreviewLoops({{{0, 0}, {25, 0}, {25, 8}}});
}
}

TEST(PlacementPreview, LettersDoNotFollowIntoAnotherTool) {
    for (SketchToolMode next : {SketchToolMode::Svg, SketchToolMode::Airfoil}) {
        SketchTool tool;
        previewText(tool);
        tool.setMode(next);
        EXPECT_FALSE(tool.hasTextPreviewBox());
        EXPECT_TRUE(tool.getTextPreviewLoops().empty());
    }
}

// Text clicked again while it is already the tool: the panel stays open and does
// not measure again, so the preview has to survive.
TEST(PlacementPreview, PickingTextAgainKeepsThePreview) {
    SketchTool tool;
    previewText(tool);
    tool.setMode(SketchToolMode::Text);
    EXPECT_TRUE(tool.hasTextPreviewBox());
    EXPECT_EQ(tool.getTextPreviewLoops().size(), 1u);
}
