// 11-3-26 b2_2 bug 2: only one of two closed contours of Sketch 2 gets the tint.
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include <gtest/gtest.h>
#include <cstdio>
using namespace materializr;
TEST(ProbeRegions, Tint) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory loaded;
    ASSERT_TRUE(ProjectIO::load(path, doc, &loaded).success);
    for (int sid : doc.getAllSketchIds()) {
        auto sk = doc.getSketch(sid);
        auto regs = sk->buildRegions();
        auto drawn = sk->drawnRegions(regs);
        auto wires = sk->buildWires();
        std::printf("sketch %d: regions=%zu drawn=%zu wires=%zu lines=%zu arcs=%zu circles=%zu pts=%zu\n", sid,
            regs.size(), drawn.size(), wires.size(), sk->getLines().size(), sk->getArcs().size(), sk->getCircles().size(), sk->getPoints().size());
        for (size_t i = 0; i < regs.size(); ++i)
            std::printf("  region %zu rep=(%.2f,%.2f) holes=%zu\n", i, regs[i].representativePoint.x, regs[i].representativePoint.y, regs[i].holeWires.size());
        for (auto& l : sk->getLines()) {
            auto* a = sk->getPoint(l.startPointId); auto* b = sk->getPoint(l.endPointId);
            std::printf("  line %d (%d)(%.2f,%.2f)->(%d)(%.2f,%.2f)\n", l.id, l.startPointId, a->pos.x, a->pos.y, l.endPointId, b->pos.x, b->pos.y);
        }
        for (auto& c : sk->getArcs()) {
            auto* s = sk->getPoint(c.startPointId); auto* e = sk->getPoint(c.endPointId); auto* ct = sk->getPoint(c.centerPointId);
            std::printf("  arc %d c(%d)(%.2f,%.2f) s(%d)(%.2f,%.2f) e(%d)(%.2f,%.2f) r=%.2f\n", c.id, c.centerPointId, ct->pos.x, ct->pos.y, c.startPointId, s->pos.x, s->pos.y, c.endPointId, e->pos.x, e->pos.y, c.radius);
        }
    }
}
