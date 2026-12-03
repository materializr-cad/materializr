// Two parallel lines drawn in opposite directions + a circle, for rig checks of the
// multi-chain Offset preview (#186). MZR_OUT=/path/x.mzr
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include <gtest/gtest.h>
#include <cstdlib>
using namespace materializr;
TEST(MakeOffsetScene, Write) {
    const char* out = std::getenv("MZR_OUT");
    if (!out) GTEST_SKIP();
    Document doc;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int a0 = sk->addPoint({-20, -8}), a1 = sk->addPoint({0, -8});
    sk->addLine(a0, a1);
    const int b0 = sk->addPoint({0, 8}), b1 = sk->addPoint({-20, 8});   // drawn right to left
    sk->addLine(b0, b1);
    const int c = sk->addPoint({25, 0});
    sk->addCircle(c, 7.0);
    doc.addSketch(sk);
    ASSERT_TRUE(ProjectIO::save(out, doc).success);
}
