// Writes a two-overlapping-boxes project for rig checks of Union/Subtract.
// Usage: MZR_OUT=/path/bool2.mzr probe_make_bool2
#include "core/Document.h"
#include "io/ProjectIO.h"
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <gp_Trsf.hxx>
#include <gtest/gtest.h>
#include <cstdlib>
using namespace materializr;
TEST(MakeBool2, Write) {
    const char* out = std::getenv("MZR_OUT");
    if (!out) GTEST_SKIP();
    Document doc;
    doc.addBody(BRepPrimAPI_MakeBox(30, 30, 30).Shape(), "A");
    gp_Trsf t; t.SetTranslation(gp_Vec(18, 12, 10));
    doc.addBody(BRepBuilderAPI_Transform(BRepPrimAPI_MakeBox(30, 30, 30).Shape(), t).Shape(), "B");
    ASSERT_TRUE(ProjectIO::save(out, doc).success);
}
