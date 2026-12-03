// #185 round 3: Iron47 b861 transform project - chamfer 2 (built on chamfer 1) is
// switched off when the sketch / body moves. MZR_PROJ=<file>
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "io/ProjectIO.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/SketchTransformOp.h"
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
using namespace materializr;
static double vol(const TopoDS_Shape& s) { if (s.IsNull()) return -1; GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }
static void dump(const char* tag, Document& doc, History& h) {
    std::printf("== %s (tip=%d)\n", tag, h.currentStep());
    for (int id : doc.getAllBodyIds()) std::printf("  body %d vol=%.3f valid=%d\n", id, vol(doc.getBody(id)), (int)BRepCheck_Analyzer(doc.getBody(id)).IsValid());
    for (int i = 0; i < h.stepCount(); ++i) {
        const Operation* op = h.getStep(i);
        if (op) std::printf("  step %2d %-16s en=%d susp=%d  %s\n", i, op->typeId().c_str(), (int)op->isEnabled(), (int)op->isCascadeSuspended(), op->description().substr(0, 50).c_str());
    }
}
static bool cascade(History& hist, Document& doc, int sid) {
    auto links = computeSketchBodyLinks(hist);
    std::vector<int> group{sid};
    for (int f : hostedFollowerSketches(links, hist, doc, sid)) group.push_back(f);
    int earliest = -1;
    for (int g : group) { int e = rederiveSketchDrivenOps(hist, doc, g); if (e >= 0 && (earliest < 0 || e < earliest)) earliest = e; }
    std::printf("  cascade group=%zu earliest=%d\n", group.size(), earliest);
    if (earliest < 0) return true;
    for (int g : group) if (auto sk = doc.getSketch(g)) doc.setCascadeSketchOverride(g, std::make_shared<Sketch>(*sk));
    bool ok = hist.editStep(earliest, doc, true);
    std::printf("  editStep(%d) -> %d failStep=%d\n", earliest, (int)ok, hist.lastEditFailStep());
    int guard = 0;
    while (!ok && hist.lastEditFailStep() >= 0 && guard++ < 8) {
        int bad = hist.lastEditFailStep();
        Operation* op = const_cast<Operation*>(hist.getStep(bad));
        if (!op) break;
        hist.setStepEnabled(bad, false, doc); op->setCascadeSuspended(true);
        std::printf("  disabling step %d [%s]\n", bad, op->typeId().c_str());
        ok = hist.editStep(earliest, doc, true);
    }
    doc.clearCascadeSketchOverrides();
    return ok;
}
TEST(ProbeChamferMove, Run) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; ProjectHistory loaded;
    ASSERT_TRUE(ProjectIO::load(path, doc, &loaded).success);
    History hist;
    std::map<int, TopoDS_Shape> running;
    for (const auto& [id, shp] : loaded.initialState) running[id] = shp;
    for (size_t i = 0; i < loaded.steps.size(); ++i) {
        const auto& st = loaded.steps[i];
        Operation::ReloadState rs;
        for (const auto& [id, shape] : st.changed) {
            if (running.find(id) == running.end()) { rs.created.push_back(id); rs.createdAfter.push_back({id, shape}); }
            else { rs.modifiedBefore.push_back({id, running[id]}); rs.modifiedAfter.push_back({id, shape}); }
        }
        for (const auto& [id, shape] : st.changed) running[id] = shape;
        std::unique_ptr<Operation> op;
        if (st.typeId == "sketchedit" && !st.params.empty()) op = ProjectIO::rehydrateSketchEditOp(st.params, doc);
        if (!op) {
            auto c = OperationFactory::create(st.typeId);
            if (c && !st.params.empty() && c->deserializeParams(st.params) && c->rehydrateFromReload(rs, doc)) op = std::move(c);
        }
        if (!op) { std::printf("step %zu [%s] FROZEN\n", i, st.typeId.c_str()); continue; }
        if (!st.enabled) op->setEnabled(false);
        hist.pushExecuted(std::move(op));
    }

    {
        auto links = computeSketchBodyLinks(hist);
        for (int i = 0; i < hist.stepCount(); ++i) {
            Operation* op = const_cast<Operation*>(hist.getStep(i));
            if (auto* c = dynamic_cast<ChamferOp*>(op)) {
                if (c->getSourceSketch() < 0)
                    for (const auto& [sid, bodies] : links)
                        if (bodies.count(c->getBodyId())) { c->setSourceSketch(sid); break; }
                c->ensureAnchors(doc);
            }
        }
    }
    dump("loaded", doc, hist);
    // rewind to just after chamfer 1 (index 10), then rebuild chamfer 2 live from its saved params
    while (hist.currentStep() > 10) ASSERT_TRUE(hist.undo(doc));
    dump("at 10", doc, hist);
    {
        const auto& st = loaded.steps[11];
        std::printf("chamfer2 params: %s\n", st.params.c_str());
        auto c = std::make_unique<ChamferOp>();
        ASSERT_TRUE(c->deserializeParams(st.params));
        Operation::ReloadState rs;
        rs.modifiedBefore.push_back({3, doc.getBody(3)});
        ASSERT_TRUE(c->rehydrateFromReload(rs, doc));
        {
            auto links = computeSketchBodyLinks(hist);
            for (const auto& [sid, bodies] : links) if (bodies.count(3)) { c->setSourceSketch(sid); break; }
        }
        bool ok = hist.pushOperation(std::move(c), doc);
        std::printf("push chamfer2 -> %d vol=%.3f\n", (int)ok, vol(doc.getBody(3)));
    }
    dump("with chamfer2", doc, hist);
    const char* mv = std::getenv("MZR_MOVE");
    double dx = mv ? std::atof(mv) : 7.0;
    auto op = std::make_unique<SketchTransformOp>();
    op->setSketch(1);
    gp_Trsf t; t.SetTranslation(gp_Vec(dx, 0, 0));
    op->setTransform(t);
    for (int f : hostedFollowerSketches(computeSketchBodyLinks(hist), hist, doc, 1)) { std::printf("follower %d\n", f); op->addFollower(f); }
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    dump("after move", doc, hist);
    cascade(hist, doc, 1);
    dump("after cascade", doc, hist);
}
