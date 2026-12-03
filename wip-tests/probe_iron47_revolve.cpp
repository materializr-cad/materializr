// Iron47's 1.7.7.mzr: revolve body vanished after editing Sketch 1.
// Usage: MZR_PROJ=<file> probe_iron47_revolve
// Loads the project, rehydrates the history like the app does, prints the
// stored body volumes, then replays the whole chain against the current
// (final) sketches and prints them again.
#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"
#include "modeling/RevolveOp.h"
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <gtest/gtest.h>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>

using namespace materializr;

static double vol(const TopoDS_Shape& s) {
    if (s.IsNull()) return -1;
    GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass();
}

TEST(ProbeIron47, Replay) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory loaded;
    ASSERT_TRUE(ProjectIO::load(path, doc, &loaded).success);
    for (int id : doc.getAllBodyIds())
        std::printf("stored body %d vol=%.2f\n", id, vol(doc.getBody(id)));

    auto sk1 = doc.getSketch(1);
    ASSERT_NE(sk1, nullptr);
    std::printf("sketch1: wires=%zu\n", sk1->buildWires().size());

    History hist;
    std::map<int, TopoDS_Shape> running;
    for (const auto& [id, shp] : loaded.initialState) running[id] = shp;
    for (size_t i = 0; i < loaded.steps.size(); ++i) {
        const auto& st = loaded.steps[i];
        Operation::ReloadState rs;
        for (const auto& [id, shape] : st.changed) {
            if (running.find(id) == running.end()) {
                rs.created.push_back(id);
                rs.createdAfter.push_back({id, shape});
            } else {
                rs.modifiedBefore.push_back({id, running[id]});
                rs.modifiedAfter.push_back({id, shape});
            }
        }
        for (int id : st.deleted) {
            auto it = running.find(id);
            if (it != running.end()) rs.deletedBefore.push_back({id, it->second});
        }
        for (const auto& [id, shape] : st.changed) running[id] = shape;
        for (int id : st.deleted) running.erase(id);
        std::unique_ptr<Operation> op;
        if (st.typeId == "sketchedit" && !st.params.empty())
            op = ProjectIO::rehydrateSketchEditOp(st.params, doc);
        if (!op) {
            auto c = OperationFactory::create(st.typeId);
            if (c && !st.params.empty() && c->deserializeParams(st.params) &&
                c->rehydrateFromReload(rs, doc))
                op = std::move(c);
        }
        if (!op) { std::printf("step %zu [%s] FROZEN\n", i, st.typeId.c_str()); continue; }
        hist.pushExecuted(std::move(op));
    }
    std::printf("history steps=%d\n", hist.stepCount());
    const bool ok = hist.editStep(0, doc, /*transactional=*/true);
    std::printf("editStep(0) -> %s\n", ok ? "ok" : "FAILED");
    for (int id : doc.getAllBodyIds())
        std::printf("replayed body %d vol=%.2f\n", id, vol(doc.getBody(id)));
}

static void report(const char* tag, Sketch& sk) {
    auto regions = sk.buildRegions();
    std::printf("<%s> regions=%zu\n", tag, regions.size());
    for (size_t i = 0; i < regions.size(); ++i) {
        Bnd_Box bb; BRepBndLib::Add(regions[i].outerWire, bb);
        double a, b, c, d, e, f; bb.Get(a, b, c, d, e, f);
        GProp_GProps g; BRepGProp::SurfaceProperties(regions[i].face, g);
        std::printf("  region %zu: holes=%zu area=%.3f bbox x[%.2f,%.2f] y[%.2f,%.2f]\n",
                    i, regions[i].holeWires.size(), g.Mass(), a, d, b, e);
        Document d2;
        RevolveOp op; op.setProfile(regions[i].face);
        op.setAxis(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)));
        op.setMode(RevolveMode::NewBody);
        const bool ok = op.execute(d2);
        double v = 0; bool valid = false;
        for (int id : d2.getAllBodyIds()) { v = vol(d2.getBody(id)); valid = BRepCheck_Analyzer(d2.getBody(id)).IsValid(); }
        std::printf("    revolve ok=%d vol=%.3f valid=%d\n", ok, v, valid);
    }
}

TEST(ProbeIron47, Regions) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory loaded;
    ASSERT_TRUE(ProjectIO::load(path, doc, &loaded).success);
    auto sk = doc.getSketch(1);
    ASSERT_NE(sk, nullptr);
    report("final", *sk);
    // positions at the time of the Lathe (step 24)
    Sketch orig(*sk);
    const std::pair<int, glm::vec2> o[] = {
        {4,{0,35}},{11,{-10,35}},{17,{-23.6491f,25}},{18,{-15,33.6491f}},
        {19,{-24.0641f,1.98006f}},{20,{-26.5548f,4.72297f}},{21,{-27.8921f,8.15424f}},
        {22,{-28.2488f,11.8349f}},{23,{-27.4487f,15.4326f}},{24,{-25.7034f,18.699f}},
        {25,{-23.5979f,21.75f}},{26,{-21.3466f,24.6959f}},{27,{-18.9444f,27.5195f}},
        {28,{-16.3286f,30.1451f}},{29,{-13.2975f,32.2467f}},{30,{-9.67624f,33.02f}}};
    for (auto& [id, p] : o) orig.movePoint(id, p);
    report("at-lathe", orig);
    Sketch cross(*sk);          // step 75: top corner dragged 0.4 mm past the axis
    cross.movePoint(4, {0.4f, 34.6f});
    report("cross-axis(4)", cross);
    Sketch cross2(*sk);         // step 76-77: inner corner dragged past the axis
    cross2.movePoint(32, {0.4f, 33.0f});
    report("cross-axis(32)", cross2);
}
