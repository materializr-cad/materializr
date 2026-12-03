// What the saved body actually shows: centroids of the engraving floors (r=24).
#include "core/Document.h"
#include "io/ProjectIO.h"
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gtest/gtest.h>
#include <cstdio>
using namespace materializr;
TEST(ProbeFloor, Dump) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory loaded;
    ASSERT_TRUE(ProjectIO::load(path, doc, &loaded).success);
    for (int id : doc.getAllBodyIds()) {
        for (TopExp_Explorer e(doc.getBody(id), TopAbs_FACE); e.More(); e.Next()) {
            BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
            if (a.GetType() == GeomAbs_SurfaceOfExtrusion) { GProp_GProps g; BRepGProp::SurfaceProperties(TopoDS::Face(e.Current()), g); gp_Pnt c = g.CentreOfMass(); std::printf("floor(extrusion) area=%.2f centroid=(%.2f, %.2f, %.2f)\n", g.Mass(), c.X(), c.Y(), c.Z()); continue; }
            if (a.GetType() != GeomAbs_Cylinder) continue;
            double r = a.Cylinder().Radius();
            if (r > 24.9) continue;
            GProp_GProps g; BRepGProp::SurfaceProperties(TopoDS::Face(e.Current()), g);
            gp_Pnt c = g.CentreOfMass();
            std::printf("floor r=%.2f area=%.2f centroid=(%.2f, %.2f, %.2f)\n", r, g.Mass(), c.X(), c.Y(), c.Z());
        }
    }
}
