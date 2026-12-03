// 1.7.7_2.mzr: Sketch 2 hole resized 8 -> 6 mm did not reach the body.
// Usage: MZR_PROJ=<file> probe_iron47_holes
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "io/ProjectIO.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"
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

static void load(Document& doc, History& hist) {
    ProjectHistory loaded;
    ASSERT_TRUE(ProjectIO::load(std::getenv("MZR_PROJ"), doc, &loaded).success);
    std::map<int, TopoDS_Shape> running;
    for (const auto& [id, shp] : loaded.initialState) running[id] = shp;
    for (size_t i = 0; i < loaded.steps.size(); ++i) {
        const auto& st = loaded.steps[i];
        Operation::ReloadState rs;
        for (const auto& [id, shape] : st.changed) {
            if (running.find(id) == running.end()) { rs.created.push_back(id); rs.createdAfter.push_back({id, shape}); }
            else { rs.modifiedBefore.push_back({id, running[id]}); rs.modifiedAfter.push_back({id, shape}); }
        }
        for (int id : st.deleted) {
            auto it = running.find(id);
            if (it != running.end()) rs.deletedBefore.push_back({id, it->second});
        }
        for (const auto& [id, shape] : st.changed) running[id] = shape;
        for (int id : st.deleted) running.erase(id);
        std::unique_ptr<Operation> op;
        if (st.typeId == "sketchedit" && !st.params.empty()) op = ProjectIO::rehydrateSketchEditOp(st.params, doc);
        if (!op) {
            auto c = OperationFactory::create(st.typeId);
            if (c && !st.params.empty() && c->deserializeParams(st.params) && c->rehydrateFromReload(rs, doc)) op = std::move(c);
        }
        if (!op) { std::printf("step %zu [%s] FROZEN\n", i, st.typeId.c_str()); continue; }
        hist.pushExecuted(std::move(op));
    }
}

static void cascade(Document& doc, History& hist, int sid, const char* tag) {
    int matched = 0;
    const int earliest = rederiveSketchDrivenOps(hist, doc, sid, &matched);
    std::printf("[%s] earliest=%d matched=%d\n", tag, earliest, matched);
    doc.setCascadeSketchOverride(sid, std::make_shared<Sketch>(*doc.getSketch(sid)));
    const bool ok = hist.editStep(earliest, doc, true);
    doc.clearCascadeSketchOverrides();
    std::printf("[%s] editStep ok=%d\n", tag, ok);
    for (int id : doc.getAllBodyIds()) std::printf("[%s] body %d vol=%.3f\n", tag, id, vol(doc.getBody(id)));
}

TEST(ProbeHoles, FinalSketch) {
    if (!std::getenv("MZR_PROJ")) GTEST_SKIP();
    Document doc; History hist; load(doc, hist);
    for (int id : doc.getAllBodyIds()) std::printf("[stored] body %d vol=%.3f\n", id, vol(doc.getBody(id)));
    cascade(doc, hist, 2, "final-r3");
}

TEST(ProbeHoles, DeleteTopCircle) {
    if (!std::getenv("MZR_PROJ")) GTEST_SKIP();
    Document doc; History hist; load(doc, hist);
    auto sk = doc.getSketch(2);
    sk->removeElements({5});
    sk->pruneOrphanPoints();
    cascade(doc, hist, 2, "del-top");
}

TEST(ProbeHoles, Radii) {
    if (!std::getenv("MZR_PROJ")) GTEST_SKIP();
    for (double r : {4.0, 3.0, 2.0}) {
        Document doc; History hist; load(doc, hist);
        doc.getSketch(2)->setCircleRadius(2, r);
        char tag[32]; std::snprintf(tag, sizeof tag, "r=%.0f", r);
        cascade(doc, hist, 2, tag);
    }
}
