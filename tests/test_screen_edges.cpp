// The interface keeps clear of a phone's camera cutout and rounded corners (#343).
//
// Android only told it about the top edge. On a phone held sideways the cutout is
// at the left or right, and in full screen not even the top was kept free, so some
// buttons were under the camera or cut off by a corner.
#include "ui/ScreenEdges.h"

#include <gtest/gtest.h>

#include <cmath>

using materializr::ScreenEdges;
using materializr::screenEdges;

namespace {
constexpr float kSquare[4] = {0, 0, 0, 0};

// Is this point of the screen on the glass, with corners of this radius?
bool visible(float x, float y, float w, float h, float r) {
    const float cx = x < r ? r : (x > w - r ? w - r : x);
    const float cy = y < r ? r : (y > h - r ? h - r : y);
    return std::hypot(x - cx, y - cy) <= r + 1e-3f || (cx == x || cy == y);
}
} // namespace

TEST(ScreenEdges, ACutoutIsKeptClearOnWhicheverSideItIs) {
    ScreenEdges bars;
    bars.left = 136;
    ScreenEdges e = screenEdges(bars, kSquare, 2340, 1080, 2.625f);
    EXPECT_FLOAT_EQ(e.left, 136);
    EXPECT_FLOAT_EQ(e.right, 0);
    EXPECT_FLOAT_EQ(e.top, 0);
    EXPECT_FLOAT_EQ(e.bottom, 0);

    bars = {};
    bars.right = 90;
    bars.top = 63;
    e = screenEdges(bars, kSquare, 2340, 1080, 2.625f);
    EXPECT_FLOAT_EQ(e.right, 90);
    EXPECT_FLOAT_EQ(e.top, 63);
    EXPECT_FLOAT_EQ(e.left, 0);
}

TEST(ScreenEdges, NothingIsTakenFromAScreenWithoutAny) {
    const ScreenEdges e = screenEdges({}, kSquare, 1920, 1200, 1.5f);
    EXPECT_FLOAT_EQ(e.left + e.top + e.right + e.bottom, 0);
}

TEST(ScreenEdges, AButtonInTheCornerIsOnTheGlass) {
    // The layouts keep 12 dp to each edge; the outermost point of a button is there.
    const float dp = 2.625f, own = 12 * dp;
    for (float r : {60.0f, 100.0f, 120.0f, 160.0f, 200.0f}) {
        const float radius[4] = {r, r, r, r};
        for (bool sideways : {true, false}) {
            const float w = sideways ? 2340 : 1080, h = sideways ? 1080 : 2340;
            const ScreenEdges e = screenEdges({}, radius, w, h, dp);
            const float x0 = e.left + own, x1 = w - e.right - own;
            const float y0 = e.top + own, y1 = h - e.bottom - own;
            for (float x : {x0, x1})
                for (float y : {y0, y1})
                    EXPECT_TRUE(visible(x, y, w, h, r)) << "r=" << r << " sideways=" << sideways
                                                        << " at " << x << "," << y;
            // Only the long side gives room away.
            if (sideways) EXPECT_FLOAT_EQ(e.top + e.bottom, 0);
            else          EXPECT_FLOAT_EQ(e.left + e.right, 0);
        }
    }
}

TEST(ScreenEdges, ATabletsSmallCornersChangeNothing) {
    const float radius[4] = {40, 40, 40, 40};
    const ScreenEdges e = screenEdges({}, radius, 1920, 1200, 1.5f);
    EXPECT_FLOAT_EQ(e.left + e.top + e.right + e.bottom, 0);
}

TEST(ScreenEdges, TheCutoutAlreadyCoversTheCornersOnItsSide) {
    const float radius[4] = {120, 120, 120, 120};
    ScreenEdges bars;
    bars.left = 136;
    const ScreenEdges e = screenEdges(bars, radius, 2340, 1080, 2.625f);
    EXPECT_FLOAT_EQ(e.left, 136) << "not the two added up";
    EXPECT_GT(e.right, 0);
    EXPECT_LT(e.right, 136);
}

TEST(ScreenEdges, AWrongReportLeavesRoomToWorkIn) {
    ScreenEdges bars;
    bars.left = 900;
    bars.right = 900;
    bars.top = -20;
    const ScreenEdges e = screenEdges(bars, kSquare, 1000, 800, 1.0f);
    EXPECT_LE(e.left + e.right, 400.5f);
    EXPECT_FLOAT_EQ(e.top, 0);
}
