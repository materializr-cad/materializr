#include "core/Document.h"
#include "io/ProjectIO.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
using namespace materializr;
static void dump(const char* tag, const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape e; TopExp::MapShapes(s, TopAbs_EDGE, e);
    std::printf("%s: %d edges\n", tag, e.Extent());
    for (int i = 1; i <= e.Extent(); ++i) {
        BRepAdaptor_Curve c(TopoDS::Edge(e(i)));
        gp_Pnt a, b, m; double f = c.FirstParameter(), l = c.LastParameter();
        c.D0(f, a); c.D0(l, b); c.D0(0.5*(f+l), m);
        std::printf("  [%d] type=%d (%.3f,%.3f,%.3f)-(%.3f,%.3f,%.3f) mid(%.3f,%.3f,%.3f)\n", i, (int)c.GetType(),
            a.X(),a.Y(),a.Z(), b.X(),b.Y(),b.Z(), m.X(),m.Y(),m.Z());
    }
}
TEST(P, Cyl) {
    const char* path = std::getenv("MZR_PROJ"); if (!path) GTEST_SKIP();
    Document doc; ProjectHistory h; ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    for (int id : doc.getAllBodyIds()) {
        dump("body", doc.getBody(id));
        for (auto n : {gp_Dir(0,0,1), gp_Dir(1,0,0)}) {
            gp_Pln pln(gp_Pnt(0,0,0), n);
            BRepAlgoAPI_Section sec(doc.getBody(id), pln, Standard_False); sec.Build();
            std::printf("plane normal (%g,%g,%g)\n", n.X(), n.Y(), n.Z());
            dump("section", sec.Shape());
        }
    }
}
