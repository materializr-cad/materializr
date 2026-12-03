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
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <sstream>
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
static void refreshAllLocal(History& hist, Document& doc) {   // copy of refreshAllEdgeOpFaces (app target only)
    for (int i = 0; i < hist.stepCount(); ++i) {
        const Operation* op = hist.getStep(i);
        if (!op || !op->isEnabled()) continue;
        auto* c = const_cast<ChamferOp*>(dynamic_cast<const ChamferOp*>(op));
        if (!c) continue;
        try { c->refreshGeneratedFaces(doc.getBody(c->getBodyId()), doc.bodyFaceIds(c->getBodyId())); } catch (...) {}
    }
}
static void meshAll(Document& doc) {
    if (!std::getenv("MZR_MESH")) return;
    for (int id : doc.getAllBodyIds()) { BRepMesh_IncrementalMesh m(doc.getBody(id), 0.1, false, 0.3, true); (void)m; }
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
    meshAll(doc);
    return ok;
}
TEST(ProbeB862Reload, Run) {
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
    if (std::getenv("MZR_REFRESH")) refreshAllLocal(hist, doc);
    dump("loaded", doc, hist);
    // Undo the final saved move (sketch transform) so we are at the state BEFORE it.
    const char* undoN = std::getenv("MZR_UNDO");
    int n = undoN ? std::atoi(undoN) : 1;
    for (int k = 0; k < n; ++k) ASSERT_TRUE(hist.undo(doc));
    dump("after undo", doc, hist);
    auto walk = [&](const char* tag) {
        std::vector<double> v;
        int top = hist.currentStep();
        for (int t = top; t >= 0; --t) {
            double sum = 0; for (int id : doc.getAllBodyIds()) sum += vol(doc.getBody(id));
            v.push_back(sum);
            if (t > 0) hist.undo(doc);
        }
        for (int t = 0; t < top; ++t) hist.redo(doc);
        std::printf("-- %s vols by tip (from top): ", tag);
        for (double x : v) std::printf("%.2f ", x);
        std::printf("\n");
    };
    if (!std::getenv("MZR_NOWALK")) walk("before move");
    const char* movesEnv = std::getenv("MZR_MOVES");   // "dx,dy,dz;dx,dy,dz;..."
    std::vector<gp_Vec> moves;
    if (movesEnv) {
        std::stringstream ss(movesEnv); std::string item;
        while (std::getline(ss, item, ';')) { double x=0,y=0,z=0; std::sscanf(item.c_str(), "%lf,%lf,%lf", &x,&y,&z); moves.push_back(gp_Vec(x,y,z)); }
    } else {
        const char* mv = std::getenv("MZR_MOVE");
        moves.push_back(gp_Vec(0, 0, mv ? std::atof(mv) : -20.0));
    }
    if (std::getenv("MZR_RESYNC")) {   // what the app does after a load: resync every sketch-driven body
        cascade(hist, doc, 1);
        cascade(hist, doc, 2);
        for (int sid : doc.getAllSketchIds()) { auto sk = doc.getSketch(sid); std::printf("  after resync sketch %d srcBody=%d\n", sid, sk->getSourceBody()); }
    }
    for (const gp_Vec& mvv : moves) {
    for (int sid : doc.getAllSketchIds()) { auto sk = doc.getSketch(sid); std::printf("  sketch %d srcBody=%d detached=%d\n", sid, sk->getSourceBody(), (int)sk->isDetachedFromBody()); }
    for (const auto& [sid, bs] : computeSketchBodyLinks(hist)) { std::printf("  link sketch %d ->", sid); for (int b : bs) std::printf(" %d", b); std::printf("\n"); }
    auto op = std::make_unique<SketchTransformOp>();
    op->setSketch(1);
    gp_Trsf t; t.SetTranslation(mvv);
    op->setTransform(t);
    for (int f : hostedFollowerSketches(computeSketchBodyLinks(hist), hist, doc, 1)) { std::printf("follower %d\n", f); op->addFollower(f); }
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    dump("after move", doc, hist);
    cascade(hist, doc, 1);
    dump("after cascade", doc, hist);
    }
    if (const char* un = std::getenv("MZR_UNDOMOVES")) {   // what the app does for Ctrl+Z: undo, then the sketch cascade
        const int n = std::atoi(un);
        for (int k = 1; k <= n; ++k) {
            ASSERT_TRUE(hist.undo(doc));
            std::printf("-- undo %d\n", k);
            cascade(hist, doc, 1);
            int off = 0; for (int i = 0; i < hist.stepCount(); ++i) if (hist.getStep(i)->typeId() == "chamfer" && !hist.getStep(i)->isEnabled()) ++off;
            std::printf("   chamfers switched off: %d\n", off);
        }
    }
    { std::printf("== final ordered steps\n"); }
    if (!std::getenv("MZR_NOWALK")) walk("after cascade");
}
