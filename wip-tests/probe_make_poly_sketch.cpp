// Writes a project holding one sketch with a hexagon, for rig checks of Copy / patterns.
// Usage: MZR_OUT=/path/poly.mzr probe_make_poly_sketch
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include <gtest/gtest.h>
#include <cstdlib>
using namespace materializr;
TEST(MakePolySketch, Write) {
    const char* out = std::getenv("MZR_OUT");
    if (!out) GTEST_SKIP();
    Document doc;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int c = sk->addPoint({0, 0});
    sk->addPolygon(c, 10.0, 6);
    doc.addSketch(sk);
    ASSERT_TRUE(ProjectIO::save(out, doc).success);
}
