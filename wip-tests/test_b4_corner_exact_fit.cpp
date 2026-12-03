// 1.8.0-beta.4 tester (11-7-26): on a 30 mm side, a 15 mm fillet at one end
// leaves exactly 15 mm, and a 15 mm chamfer at the other end must still apply
// (the cut may use the whole line, not strictly less).
#include "modeling/Sketch.h"
#include <gtest/gtest.h>
using namespace materializr;

static int cornerAt(Sketch& sk, glm::vec2 p) {
    for (const auto& pt : sk.getPoints())
        if (glm::distance(pt.pos, p) < 1e-3f) return pt.id;
    return -1;
}

TEST(CornerExactFit, FilletThenChamferUsesTheRest) {
    Sketch sk;
    int a = sk.addPoint({0, 0}), b = sk.addPoint({30, 0});
    int c = sk.addPoint({30, 30}), d = sk.addPoint({0, 30});
    sk.addLine(a, b); sk.addLine(b, c); sk.addLine(c, d); sk.addLine(d, a);
    ASSERT_TRUE(sk.roundCorner(a, 15.0, /*chamfer=*/false));
    const int bId = cornerAt(sk, {30, 0});
    ASSERT_GE(bId, 0);
    // 15 mm of the bottom side is left; a 15 mm chamfer takes exactly that.
    EXPECT_TRUE(sk.roundCorner(bId, 15.0, /*chamfer=*/true));
    // and no zero-length line is left behind
    for (const auto& l : sk.getLines()) {
        const auto* s = sk.getPoint(l.startPointId);
        const auto* e = sk.getPoint(l.endPointId);
        ASSERT_TRUE(s && e);
        EXPECT_GT(glm::distance(s->pos, e->pos), 1e-3f);
    }
}

TEST(CornerExactFit, PastTheEndIsStillRefused) {
    Sketch sk;
    int a = sk.addPoint({0, 0}), b = sk.addPoint({30, 0});
    int c = sk.addPoint({30, 30}), d = sk.addPoint({0, 30});
    sk.addLine(a, b); sk.addLine(b, c); sk.addLine(c, d); sk.addLine(d, a);
    ASSERT_TRUE(sk.roundCorner(a, 15.0, false));
    const int bId = cornerAt(sk, {30, 0});
    EXPECT_FALSE(sk.roundCorner(bId, 15.5, true));
}
