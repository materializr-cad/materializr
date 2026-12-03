// 11-3-26 b2_1: Project (engrave) text onto a cylinder from planes on either side.
// Prints, per sketch, where the engraved material sits against where a
// non-mirrored wrap would put it (viewer outside, looking at the wall).
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/ProjectSketchOp.h"
#include "modeling/Sketch.h"
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gtest/gtest.h>
#include <cstdio>
using namespace materializr;
TEST(ProbeProject, Mirror) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory loaded;
    ASSERT_TRUE(ProjectIO::load(path, doc, &loaded).success);
    // original cylinder = first step's result
    ASSERT_FALSE(loaded.steps.empty());
    TopoDS_Shape cyl0;
    for (auto& [id, shp] : loaded.steps[0].changed) cyl0 = shp;
    ASSERT_FALSE(cyl0.IsNull());
    {
        Bnd_Box b; BRepBndLib::Add(cyl0, b); double x0,y0,z0,x1,y1,z1; b.Get(x0,y0,z0,x1,y1,z1);
        std::printf("cylinder bbox (%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f)\n", x0,y0,z0,x1,y1,z1);
    }
    for (int sid : doc.getAllSketchIds()) {
        auto sk = doc.getSketch(sid);
        const gp_Pln& p = sk->getPlane();
        auto regs = sk->buildRegions();
        std::printf("sketch %d: origin z=%.1f normal=(%.0f,%.0f,%.0f) regions=%zu\n", sid, p.Location().Z(),
            p.Axis().Direction().X(), p.Axis().Direction().Y(), p.Axis().Direction().Z(), regs.size());
        // sketch-space centroid of the whole drawing, weighted by region area
        double sx = 0, sy = 0, sa = 0;
        for (auto& r : regs) { GProp_GProps g; BRepGProp::SurfaceProperties(r.face, g); gp_Pnt c = g.CentreOfMass();
            gp_Vec v(p.Location(), c); double s = v.Dot(gp_Vec(p.XAxis().Direction())), t = v.Dot(gp_Vec(p.YAxis().Direction()));
            sx += s * g.Mass(); sy += t * g.Mass(); sa += g.Mass(); }
        sx /= sa; sy /= sa;
        std::printf("  drawing centroid in sketch coords: (%.2f, %.2f)\n", sx, sy);

        Document d2;
        int bid = d2.addBody(cyl0, "Cyl");
        int sid2 = d2.addSketch(sk, "S");
        TopoDS_Face side;
        for (TopExp_Explorer e(d2.getBody(bid), TopAbs_FACE); e.More(); e.Next()) {
            BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
            if (a.GetType() == GeomAbs_Cylinder) side = TopoDS::Face(e.Current());
        }
        for (size_t ri = 0; ri < regs.size(); ++ri) {
            Document d3; int b3 = d3.addBody(cyl0, "Cyl"); int s3 = d3.addSketch(sk, "S");
            TopoDS_Face sd;
            for (TopExp_Explorer e(d3.getBody(b3), TopAbs_FACE); e.More(); e.Next()) {
                BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
                if (a.GetType() == GeomAbs_Cylinder) sd = TopoDS::Face(e.Current());
            }
            ProjectSketchOp o; o.setBody(b3); o.setTargetFace(sd); o.setSketchId(s3); o.setDepth(1.0);
            o.setMode(ProjectSketchOp::Mode::Engrave); o.setRegionFilter({(int)ri});
            GProp_GProps a0; BRepGProp::VolumeProperties(d3.getBody(b3), a0);
            bool k = o.execute(d3);
            GProp_GProps a1; BRepGProp::VolumeProperties(d3.getBody(b3), a1);
            double rem = a0.Mass() - a1.Mass();
            gp_Vec mm = gp_Vec(gp_Pnt(0,0,0), a0.CentreOfMass()) * a0.Mass() - gp_Vec(gp_Pnt(0,0,0), a1.CentreOfMass()) * a1.Mass();
            GProp_GProps rg; BRepGProp::SurfaceProperties(regs[ri].face, rg); gp_Vec vv(p.Location(), rg.CentreOfMass());
            std::printf("    region %zu: sketch s=%.2f t=%.2f  -> engraved ok=%d x=%.2f y=%.2f z=%.2f\n", ri,
                vv.Dot(gp_Vec(p.XAxis().Direction())), vv.Dot(gp_Vec(p.YAxis().Direction())), (int)k, k&&rem>1e-6? mm.X()/rem:0, k&&rem>1e-6?mm.Y()/rem:0, k&&rem>1e-6?mm.Z()/rem:0);
        }
        ProjectSketchOp op; op.setBody(bid); op.setTargetFace(side); op.setSketchId(sid2); op.setDepth(1.0);
        op.setMode(ProjectSketchOp::Mode::Engrave);
        GProp_GProps g0; BRepGProp::VolumeProperties(d2.getBody(bid), g0);
        bool ok = op.execute(d2);
        GProp_GProps g1; BRepGProp::VolumeProperties(d2.getBody(bid), g1);
        double removed = g0.Mass() - g1.Mass();
        gp_Vec m = gp_Vec(gp_Pnt(0,0,0), g0.CentreOfMass()) * g0.Mass() - gp_Vec(gp_Pnt(0,0,0), g1.CentreOfMass()) * g1.Mass();
        std::printf("  engrave ok=%d removed=%.2f centroid=(%.2f, %.2f, %.2f)\n", (int)ok, removed, m.X()/removed, m.Y()/removed, m.Z()/removed);
    }
}
