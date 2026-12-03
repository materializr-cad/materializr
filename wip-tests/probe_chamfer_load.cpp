// Loads $MZR_PROBE_FILE, reports every chamfer step: pre body, saved result, re-executed result.
#include "core/Document.h"
#include "core/Operation.h"
#include "io/ProjectIO.h"
#include "modeling/ChamferOp.h"
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <map>
using materializr::ProjectIO; using materializr::ProjectHistory;
static void rep(const char* t, const TopoDS_Shape& s) {
    GProp_GProps p; BRepGProp::VolumeProperties(s, p);
    int f = 0; for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++f;
    std::printf("  %-22s faces=%d vol=%.4f valid=%d\n", t, f, p.Mass(), (int)BRepCheck_Analyzer(s).IsValid());
}
TEST(Probe, ChamferLoad) {
    const char* path = std::getenv("MZR_PROBE_FILE");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory hist;
    ASSERT_TRUE(ProjectIO::load(path, doc, &hist).success);
    std::map<int, TopoDS_Shape> running;
    for (auto& [id, s] : hist.initialState) running[id] = s;
    for (const auto& st : hist.steps) {
        if (st.typeId == "chamfer") {
            std::printf("chamfer step: %s\n", st.params.substr(0, 90).c_str());
            Operation::ReloadState reload; int bid = -1;
            for (auto& [id, shp] : st.changed) if (running.count(id)) {
                reload.modifiedBefore.push_back({id, running[id]});
                reload.modifiedAfter.push_back({id, shp}); bid = id; }
            if (bid < 0) continue;
            rep("pre", running[bid]);
            rep("saved result", st.changed.front().second);
            ChamferOp op; ASSERT_TRUE(op.deserializeParams(st.params));
            ASSERT_TRUE(op.rehydrateFromReload(reload, doc));
            doc.updateBody(bid, running[bid]);
            bool ok = op.execute(doc);
            std::printf("  re-execute: %s\n", ok ? "ok" : "FAIL");
            if (ok) rep("re-executed", doc.getBody(bid));
        }
        for (auto& [id, shp] : st.changed) running[id] = shp;
    }
    for (auto& [id, s] : running) rep(("final body " + std::to_string(id)).c_str(), s);
}
