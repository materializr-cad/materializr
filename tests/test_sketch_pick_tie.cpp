// Two sketches on one plane (a duplicated sketch): which one a click picks.
#include "app/SketchPickTie.h"

#include <gtest/gtest.h>
#include <limits>

using materializr::sketchHitReplaces;

TEST(SketchPickTie, FirstHitAlwaysTaken) {
    EXPECT_TRUE(sketchHitReplaces(5.0f, std::numeric_limits<float>::infinity(), false));
}

TEST(SketchPickTie, CoincidentCopyBeatsOriginal) {
    EXPECT_TRUE(sketchHitReplaces(12.5f, 12.5f, false)) << "the newer sketch takes an exact tie";
}

TEST(SketchPickTie, ActiveSketchKeepsATie) {
    EXPECT_FALSE(sketchHitReplaces(12.5f, 12.5f, true));
}

TEST(SketchPickTie, NearerSketchStillWins) {
    EXPECT_TRUE(sketchHitReplaces(10.0f, 12.5f, false));
    EXPECT_TRUE(sketchHitReplaces(10.0f, 12.5f, true));
}

TEST(SketchPickTie, FartherSketchNeverWins) {
    EXPECT_FALSE(sketchHitReplaces(13.0f, 12.5f, false));
    EXPECT_FALSE(sketchHitReplaces(13.0f, 12.5f, true));
}

TEST(SketchPickTie, FloatNoiseCountsAsATie) {
    EXPECT_TRUE(sketchHitReplaces(12.5f + 1e-5f, 12.5f, false));
}
