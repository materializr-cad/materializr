// 1.8.0 beta tester: Lathe takes only one of a sketch's two closed contours.
// Usage: MZR_PROJ=1.8.0b_3.mzr probe_lathe_regions
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/RevolveOp.h"
#include "modeling/Sketch.h"
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
using namespace materializr;

static int faces(const TopoDS_Shape& s) { int n = 0; for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++n; return n; }
static double vol(const TopoDS_Shape& s) { GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }

TEST(ProbeLathe, Regions) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory h;
    ASSERT_TRUE(ProjectIO::load(path, doc, &h).success);
    for (int sid : {1, 2}) {
        auto sk = doc.getSketch(sid);
        if (!sk) continue;
        auto regs = sk->buildRegions();
        std::printf("sketch %d: regions=%zu drawn=%zu\n", sid, regs.size(), sk->drawnRegions(regs).size());
        for (size_t i = 0; i < regs.size(); ++i) {
            Bnd_Box bb; BRepBndLib::Add(regs[i].outerWire, bb);
            double a,b,c,d,e,f; bb.Get(a,b,c,d,e,f);
            std::printf("  region %zu holes=%zu bbox x[%.2f,%.2f] y[%.2f,%.2f]\n", i, regs[i].holeWires.size(), a, d, b, e);
        }
        TopoDS_Shape prof = RevolveOp::profileFromSketch(*sk);
        std::printf("  profile faces=%d\n", prof.IsNull() ? -1 : faces(prof));
        if (prof.IsNull()) continue;
        for (int axis = 0; axis < 2; ++axis) {
            gp_Ax1 ax(gp_Pnt(0,0,0), axis == 0 ? gp_Dir(0,1,0) : gp_Dir(1,0,0));
            try {
                BRepPrimAPI_MakeRevol rv(prof, ax); rv.Build();
                std::printf("  axis %c: done=%d valid=%d vol=%.1f solids=", axis?'X':'Y', (int)rv.IsDone(),
                            rv.IsDone() ? (int)BRepCheck_Analyzer(rv.Shape()).IsValid() : -1,
                            rv.IsDone() ? vol(rv.Shape()) : -1.0);
                int ns = 0; if (rv.IsDone()) for (TopExp_Explorer e(rv.Shape(), TopAbs_SOLID); e.More(); e.Next()) ++ns;
                std::printf("%d\n", ns);
            } catch (...) { std::printf("  axis threw\n"); }
        }
    }
}
