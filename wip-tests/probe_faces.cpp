#include "core/Document.h"
#include "io/ProjectIO.h"
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
using namespace materializr;
TEST(P, Faces) {
    const char* path = std::getenv("MZR_PROJ"); if (!path) GTEST_SKIP();
    Document doc; ProjectHistory h; ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    for (int id : doc.getAllBodyIds()) {
        std::printf("body %d\n", id);
        int i = 0;
        for (TopExp_Explorer e(doc.getBody(id), TopAbs_FACE); e.More(); e.Next(), ++i) {
            const TopoDS_Face& f = TopoDS::Face(e.Current());
            BRepAdaptor_Surface s(f);
            GProp_GProps g; BRepGProp::SurfaceProperties(f, g);
            Bnd_Box bb; BRepBndLib::Add(f, bb); double a,b,c,d,e2,f2; bb.Get(a,b,c,d,e2,f2);
            const char* t = s.GetType()==GeomAbs_Plane?"plane":s.GetType()==GeomAbs_Cylinder?"cyl":s.GetType()==GeomAbs_Cone?"cone":s.GetType()==GeomAbs_Sphere?"sphere":s.GetType()==GeomAbs_Torus?"torus":"other";
            if (s.GetType()==GeomAbs_Cylinder)
                std::printf("  f%d %s R=%.2f area=%.1f bbox x[%.1f,%.1f] y[%.1f,%.1f] z[%.1f,%.1f]\n", i, t, s.Cylinder().Radius(), g.Mass(), a,d,b,e2,c,f2);
            else if (s.GetType()==GeomAbs_Plane && g.Mass() < 800)
                std::printf("  f%d %s area=%.1f bbox x[%.1f,%.1f] y[%.1f,%.1f] z[%.1f,%.1f]\n", i, t, g.Mass(), a,d,b,e2,c,f2);
        }
    }
}
