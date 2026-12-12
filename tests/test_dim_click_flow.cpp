// Dimension-tool click flow: Onshape-style two-click commit.
//
// Upstream took THREE clicks for a pair dimension: PickFirst ->
// PickSecondOrPlace -> PlaceLabel (a third click just positioned the label).
// The fork removed the placement phase: the pair resolves and commits on the
// second click with m_dimLabelPlaced=false, so the app stores a zero label
// offset - the renderer's "auto-placed" sentinel (label hugs the geometry,
// no leader, keeps tracking edits). A single-entity dim still needs the
// empty-space click to place its label, and that path marks it placed.
//
// Clicks go through onMouseDown's real path: grid snap ON at 1 mm so integer
// clicks survive snapping untouched, inferences OFF so nothing pulls a click
// onto nearby geometry. Geometry mirrors the #243 repro shape: two lines
// meeting at the origin with one leg twice as long.

#include "modeling/Sketch.h"
#include "modeling/SketchSolver.h"
#include "modeling/SketchTool.h"
#include "modeling/SvgImport.h"
#include "modeling/TextSketchOp.h"

#include <glm/glm.hpp>

#include <gtest/gtest.h>

namespace materializr {
int SvgImport::place(Sketch*, const SvgPaths&, glm::vec2, float, float) { return 0; }
int TextSketch::generate(Sketch*, const std::string&, const std::string&,
                         glm::vec2, float, float) { return 0; }
}

using materializr::Sketch;
using materializr::SketchSolver;
using materializr::SketchTool;
using materializr::SketchToolMode;

namespace {

// Two lines meeting at the origin: A along +X (length 60), B along +Y
// (length 120). Non-parallel, so the pair resolves to an Angle of +pi/2
// (signed angle of B relative to A - the first pick stays the reference).
struct DimFlowFixture {
    Sketch sk;
    SketchSolver solver;
    SketchTool tool;

    DimFlowFixture() {
        int a0 = sk.addPoint({0.0f, 0.0f});
        int a1 = sk.addPoint({60.0f, 0.0f});
        int b1 = sk.addPoint({0.0f, 120.0f});
        sk.addLine(a0, a1);
        sk.addLine(a0, b1);
        tool.setSketch(&sk);
        tool.setSolver(&solver);
        tool.setGridStep(1.0f);
        tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
        tool.setMode(SketchToolMode::Dimension);
    }
};

} // namespace

// The core contract: clicking the second entity commits the pair dimension on
// that same click - no third placement click, and the label is NOT marked
// placed (zero offset = renderer auto-placement).
TEST(DimClickFlow, PairCommitsOnSecondClick) {
    DimFlowFixture f;
    f.tool.onMouseDown({30.0f, 0.0f}, false);   // line A
    EXPECT_FALSE(f.tool.dimReadyToCommit())
        << "one pick must not commit anything";
    f.tool.onMouseDown({0.0f, 60.0f}, false);   // line B -> commit
    EXPECT_TRUE(f.tool.dimReadyToCommit())
        << "pair dim must be ready to commit after the SECOND click";
    EXPECT_FALSE(f.tool.dimLabelPlaced())
        << "auto-committed label must carry the unplaced (zero-offset) flag";
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::Angle);
    EXPECT_NEAR(pd.measured, 1.5707963267948966, 1e-6); // +90 deg, A first
}

// Single-entity dims keep the old two-click shape: entity, then empty space
// to place the label. That path MUST mark the label placed so the stored
// offset is a real one, not the auto sentinel.
TEST(DimClickFlow, SingleEntityPlacesLabelOnEmptySpaceClick) {
    DimFlowFixture f;
    f.tool.onMouseDown({30.0f, 0.0f}, false);    // line A (tentative length)
    EXPECT_FALSE(f.tool.dimReadyToCommit());
    f.tool.onMouseDown({200.0f, 200.0f}, false); // empty space -> place
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    EXPECT_TRUE(f.tool.dimLabelPlaced())
        << "an explicitly placed label must not fall back to auto placement";
    const glm::vec2 pos = f.tool.getDimLabelPos();
    EXPECT_FLOAT_EQ(pos.x, 200.0f);
    EXPECT_FLOAT_EQ(pos.y, 200.0f);
    EXPECT_TRUE(f.tool.getPendingDimension().valid);
}

// Rejections must not advance or commit anything: clicking the same entity
// twice keeps the first pick and explains itself.
TEST(DimClickFlow, SameEntityTwiceIsRejectedWithoutCommitting) {
    DimFlowFixture f;
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown({30.0f, 0.0f}, false);   // same line again
    EXPECT_FALSE(f.tool.dimReadyToCommit());
    EXPECT_STREQ(f.tool.consumeDimRejection(),
                 "Same entity - pick a different one.");
    // The first pick survives so the user can just click elsewhere now.
    EXPECT_TRUE(f.tool.getPendingDimension().valid);
}

// clearDimState (what the app calls after committing, and Escape's backout)
// must reset the placed flag too - a stale true would make the NEXT dim
// store a bogus offset instead of auto-placing.
TEST(DimClickFlow, ClearDimStateResetsPlacedFlag) {
    DimFlowFixture f;
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown({200.0f, 200.0f}, false); // placed single-entity dim
    ASSERT_TRUE(f.tool.dimLabelPlaced());
    f.tool.clearDimState();
    EXPECT_FALSE(f.tool.dimReadyToCommit());
    EXPECT_FALSE(f.tool.dimLabelPlaced())
        << "clearDimState must reset the placed flag";
    EXPECT_FALSE(f.tool.getPendingDimension().valid);
}