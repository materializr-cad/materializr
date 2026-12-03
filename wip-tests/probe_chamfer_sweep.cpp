// Sweeps chamfer distance on the edges of the FIRST chamfer step of $MZR_PROBE_FILE.
// For each distance: both saved edges together, and each edge alone.
#include "core/Document.h"
#include "core/Operation.h"
#include "io/ProjectIO.h"
#include "modeling/ChamferOp.h"
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <map>
using materializr::ProjectIO; using materializr::ProjectHistory;

static void line(const char* tag, double d, bool ok, const TopoDS_Shape& s, double baseVol, int baseFaces) {
    if (!ok) { std::printf("  %-7s d=%.2f  FAIL (op refused)\n", tag, d); return; }
    GProp_GProps p; BRepGProp::VolumeProperties(s, p);
    int f = 0; for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++f;
    std::printf("  %-7s d=%.2f  ok  faces=%+d vol=%+.4f valid=%d\n", tag, d, f - baseFaces, p.Mass() - baseVol,
                (int)BRepCheck_Analyzer(s).IsValid());
}

TEST(Probe, ChamferSweep) {
    const char* path = std::getenv("MZR_PROBE_FILE");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory hist;
    ASSERT_TRUE(ProjectIO::load(path, doc, &hist).success);
    std::map<int, TopoDS_Shape> running;
    for (auto& [id, s] : hist.initialState) running[id] = s;
    for (const auto& st : hist.steps) {
        if (st.typeId == "chamfer") {
            Operation::ReloadState reload; int bid = -1;
            for (auto& [id, shp] : st.changed) if (running.count(id)) {
                reload.modifiedBefore.push_back({id, running[id]});
                reload.modifiedAfter.push_back({id, shp}); bid = id; }
            ASSERT_GE(bid, 0);
            const TopoDS_Shape pre = running[bid];
            GProp_GProps g0; BRepGProp::VolumeProperties(pre, g0);
            int f0 = 0; for (TopExp_Explorer e(pre, TopAbs_FACE); e.More(); e.Next()) ++f0;
            ChamferOp seed; ASSERT_TRUE(seed.deserializeParams(st.params));
            ASSERT_TRUE(seed.rehydrateFromReload(reload, doc));
            std::vector<TopoDS_Edge> edges = seed.getEdges();
            std::printf("first chamfer step: %zu saved edges; pre faces=%d vol=%.4f\n", edges.size(), f0, g0.Mass());
            if (std::getenv("MZR_DUMP_BREP")) {
                BRepTools::Write(pre, std::getenv("MZR_DUMP_BREP"));
                for (size_t i = 0; i < edges.size(); ++i) {
                    BRepAdaptor_Curve c(edges[i]);
                    gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
                    std::printf("EDGE %zu (%.4f %.4f %.4f) -> (%.4f %.4f %.4f)\n", i, a.X(), a.Y(), a.Z(), b.X(), b.Y(), b.Z());
                }
                int nf = 0; for (TopExp_Explorer e(pre, TopAbs_FACE); e.More(); e.Next()) ++nf;
                std::printf("PRE faces=%d\n", nf);
                return;
            }
            for (double d : {0.1, 0.3, 0.5, 0.7, 0.75, 0.8, 0.9, 1.0, 1.05, 1.2, 1.5, 2.0, 5.0, 20.0}) {
                struct Case { const char* tag; std::vector<TopoDS_Edge> e; };
                std::vector<Case> cases;
                cases.push_back({"both", edges});
                for (size_t i = 0; i < edges.size(); ++i) cases.push_back({i == 0 ? "edge0" : "edge1", {edges[i]}});
                // Sequential: edge0 then edge1 on the result (each its own op).
                if (edges.size() == 2) {
                    Document d3; d3.addBody(pre, "b");
                    ChamferOp o1; o1.setBody(1); o1.setEdges({edges[0]}); o1.setDistance(d);
                    bool ok1 = o1.execute(d3);
                    bool ok2 = false;
                    if (ok1) {
                        ChamferOp o2; o2.setBody(1); o2.setEdges({edges[1]}); o2.setDistance(d);
                        ok2 = o2.execute(d3);
                    }
                    line("seq", d, ok1 && ok2, ok1 && ok2 ? d3.getBody(1) : TopoDS_Shape(), g0.Mass(), f0);
                }
                for (auto& c : cases) {
                    Document d2; d2.addBody(pre, "b"); // id 1
                    ChamferOp op; op.setBody(1); op.setEdges(c.e); op.setDistance(d);
                    bool ok = op.execute(d2);
                    line(c.tag, d, ok, ok ? d2.getBody(1) : TopoDS_Shape(), g0.Mass(), f0);
                }
            }
            break;
        }
        for (auto& [id, shp] : st.changed) running[id] = shp;
    }
}
