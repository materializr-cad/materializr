// 11-3-26 b2_4: Push on the project's sole sketch extrudes in the sketch plane.
// Usage: MZR_PROJ=1.8.0.b2_4.mzr probe_bug1103_push
#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/PushPullOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/Sketch.h"
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <gtest/gtest.h>
#include <cstdio>
using namespace materializr;
static void bb(const char* t, const TopoDS_Shape& s) {
    Bnd_Box b; BRepBndLib::Add(s, b);
    double x0,y0,z0,x1,y1,z1; b.Get(x0,y0,z0,x1,y1,z1);
    GProp_GProps g; BRepGProp::VolumeProperties(s, g);
    std::printf("  %s vol=%.1f bbox=(%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f)\n", t, g.Mass(), x0,y0,z0,x1,y1,z1);
}
TEST(ProbePush, SoleSketch) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory loaded;
    ASSERT_TRUE(ProjectIO::load(path, doc, &loaded).success);
    for (int sid : doc.getAllSketchIds()) {
        auto sk = doc.getSketch(sid);
        const gp_Pln& p = sk->getPlane();
        std::printf("sketch %d src=%d detached=%d normal=(%.2f,%.2f,%.2f) x=(%.2f,%.2f,%.2f) y=(%.2f,%.2f,%.2f) circles=%zu\n",
            sid, sk->getSourceBody(), (int)sk->isDetachedFromBody(),
            p.Axis().Direction().X(), p.Axis().Direction().Y(), p.Axis().Direction().Z(),
            p.XAxis().Direction().X(), p.XAxis().Direction().Y(), p.XAxis().Direction().Z(),
            p.YAxis().Direction().X(), p.YAxis().Direction().Y(), p.YAxis().Direction().Z(), sk->getCircles().size());
        auto regs = sk->buildRegions();
        std::printf("  regions=%zu\n", regs.size());
        for (size_t i = 0; i < regs.size(); ++i) {
            std::vector<PushPullOp::Target> ts(1);
            ts[0].profile = regs[i].face; ts[0].sourceBodyId = -1;
            PushPullOp op; op.setTargets(ts); op.setDistance(10);
            op.setSketchSource(0, sid, (int)i, regs[i].representativePoint);
            bool ok = op.execute(doc);
            std::printf("  push region %zu -> ok=%d bodies=%zu\n", i, (int)ok, doc.getAllBodyIds().size());
            for (int id : doc.getAllBodyIds()) bb("body", doc.getBody(id));
            op.undo(doc);
        }
        auto prof = sk->buildProfileShape();
        ExtrudeOp ex; ex.setProfile(prof); ex.setDistance(10); ex.setSketchSource(sid);
        bool ok = ex.execute(doc);
        std::printf("  extrude -> ok=%d\n", (int)ok);
        for (int id : doc.getAllBodyIds()) bb("body", doc.getBody(id));
    }
}
