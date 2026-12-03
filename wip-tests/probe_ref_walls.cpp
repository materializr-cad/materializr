// 1.8.0 beta tester: Reference tool misses a pipe's outer + inner wall.
// Usage: MZR_PROJ=1.8.0b.mzr probe_ref_walls
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/PlaneReferences.h"
#include "modeling/Sketch.h"
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
using namespace materializr;

TEST(ProbeRefWalls, Sketch3) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    auto sk = doc.getSketch(3);
    ASSERT_NE(sk, nullptr);
    std::vector<TopoDS_Shape> bodies;
    for (int id : doc.getAllBodyIds()) bodies.push_back(doc.getBody(id));
    std::printf("bodies=%zu\n", bodies.size());
    auto st = addBodyPlaneReferences(*sk, bodies, true);
    std::printf("points=%d lines=%d circles=%d section=%d heavy=%d\n",
                st.points, st.lines, st.circles, (int)st.crossSection, (int)st.skippedHeavy);
    for (auto& l : sk->getFaceReferences().lines)
        std::printf("line (%.3f,%.3f)-(%.3f,%.3f)\n", l.first.x, l.first.y, l.second.x, l.second.y);
    for (auto& c : sk->getFaceReferences().circles)
        std::printf("circle c=(%.3f,%.3f) r=%.3f start=%.3f sweep=%.3f\n", c.center.x, c.center.y, c.radius, c.startAngle, c.sweep);
    std::printf("sketch3 existing lines=%zu arcs=%zu\n", sk->getLines().size(), sk->getArcs().size());
    for (auto& l : sk->getLines()) {
        auto a = sk->getPoint(l.startPointId); auto b = sk->getPoint(l.endPointId);
        std::printf(" own line (%.3f,%.3f)-(%.3f,%.3f)\n", a->pos.x, a->pos.y, b->pos.x, b->pos.y);
    }
}
