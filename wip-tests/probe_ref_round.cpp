// 1.8.0-beta.5 tester: Reference tool on round bodies (sphere / cylinder) copies
// only part of the outline. Usage: MZR_PROJ=1.8.0b5_5.mzr probe_ref_round
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/PlaneReferences.h"
#include "modeling/Sketch.h"
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
using namespace materializr;

TEST(ProbeRefRound, AllSketches) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    std::vector<TopoDS_Shape> bodies;
    for (int id : doc.getAllBodyIds()) bodies.push_back(doc.getBody(id));
    for (int sid : doc.getAllSketchIds()) {
        auto sk = doc.getSketch(sid);
        Sketch::FaceReference empty;
        sk->setFaceReferences(empty);
        auto st = addBodyPlaneReferences(*sk, bodies, true);
        std::printf("== sketch %d  pts=%d lines=%d circles=%d section=%d heavy=%d\n", sid,
                    st.points, st.lines, st.circles, (int)st.crossSection, (int)st.skippedHeavy);
        for (auto& l : sk->getFaceReferences().lines)
            std::printf("  line (%.3f,%.3f)-(%.3f,%.3f)\n", l.first.x, l.first.y, l.second.x, l.second.y);
        for (auto& c : sk->getFaceReferences().circles)
            std::printf("  circle c=(%.3f,%.3f) r=%.3f start=%.3f sweep=%.3f\n", c.center.x, c.center.y, c.radius, c.startAngle, c.sweep);
    }
}
