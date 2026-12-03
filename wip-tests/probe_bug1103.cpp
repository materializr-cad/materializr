// 1.8.0 beta tester: 1.8.0b_2.mzr - Undo then Redo of the last diameter edit
// leaves the central hole at the old size and drops the small holes.
// Usage: MZR_PROJ=1.8.0b_2.mzr probe_regen_undo_redo
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "io/ProjectIO.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"
#include <BRepCheck_Analyzer.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
using namespace materializr;

static double vol(const TopoDS_Shape& s) {
    if (s.IsNull()) return -1;
    GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass();
}
static void cylFaces(const TopoDS_Shape& s, std::map<long, int>& radii) {
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
        BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
        if (a.GetType() == GeomAbs_Cylinder) radii[std::lround(a.Cylinder().Radius() * 100)]++;
    }
}
static void dump(const char* tag, Document& doc, History& h) {
    std::printf("== %s (tip=%d)\n", tag, h.currentStep());
    for (int sid : doc.getAllSketchIds()) if (auto sk = doc.getSketch(sid)) {
        for (auto& c : sk->getCircles()) {
            auto* p = sk->getPoint(c.centerPointId);
            std::printf("  S%d circle id=%d c=(%.2f,%.2f) r=%.3f\n", sid, c.id, p ? p->pos.x : 0, p ? p->pos.y : 0, c.radius);
        }
        auto regs = sk->buildRegions();
        std::printf("  S%d regions=%zu:", sid, regs.size());
        for (auto& r : regs) { GProp_GProps g; BRepGProp::SurfaceProperties(r.face, g); std::printf(" %.1f(h%zu)", g.Mass(), r.holeWires.size()); }
        std::printf("\n");
    }
    for (int id : doc.getAllBodyIds()) {
        std::map<long, int> r; cylFaces(doc.getBody(id), r);
        std::printf("  body %d vol=%.2f valid=%d cyl-radii(x100:count):", id, vol(doc.getBody(id)),
                    (int)BRepCheck_Analyzer(doc.getBody(id)).IsValid());
        for (auto& [k, n] : r) std::printf(" %ld:%d", k, n);
        std::printf("\n");
    }
    for (int i = 0; i < h.stepCount(); ++i) {
        const Operation* op = h.getStep(i);
        if (op && (!op->isEnabled() || op->isCascadeSuspended()))
            std::printf("  step %d [%s] enabled=%d suspended=%d\n", i, op->typeId().c_str(),
                        (int)op->isEnabled(), (int)op->isCascadeSuspended());
    }
}
static bool cascade(History& h, Document& doc, int sid) {
    auto rev = reviveSuspendedFor(h, sid);
    int matched = 0;
    int earliest = rederiveSketchDrivenOps(h, doc, sid, &matched);
    if (!rev.empty() && (earliest < 0 || rev.front() < earliest)) earliest = rev.front();
    std::printf("  cascade sid=%d matched=%d earliest=%d revived=%zu\n", sid, matched, earliest, rev.size());
    if (earliest < 0) return true;
    if (auto sk = doc.getSketch(sid))
        doc.setCascadeSketchOverride(sid, std::make_shared<Sketch>(*sk));
    bool ok = h.editStep(earliest, doc, true);
    std::printf("  editStep(%d) -> %d failStep=%d\n", earliest, (int)ok, h.lastEditFailStep());
    std::vector<int> disabled;
    while (!ok && h.lastEditFailStep() >= 0 && disabled.size() < 8) {
        int bad = h.lastEditFailStep();
        Operation* op = const_cast<Operation*>(h.getStep(bad));
        if (!op) break;
        if (op->isReviving()) { op->setReviving(false); op->setEnabled(false); }
        else { h.setStepEnabled(bad, false, doc); op->setCascadeSuspended(true); disabled.push_back(bad);
               std::printf("  disabling step %d [%s]\n", bad, op->typeId().c_str()); }
        ok = h.editStep(earliest, doc, true);
    }
    settleRevived(h, rev, ok);
    doc.clearCascadeSketchOverrides();
    return ok;
}

TEST(ProbeBug, UndoRedo) {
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
        for (int id : st.deleted) { auto it = running.find(id); if (it != running.end()) rs.deletedBefore.push_back({id, it->second}); }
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
    dump("loaded", doc, hist);
    if (std::getenv("MZR_CASCADE")) { for (int sid : doc.getAllSketchIds()) { std::printf("--- cascade-on-load sid=%d\n", sid); cascade(hist, doc, sid); dump("after load-cascade", doc, hist);} }
    for (int round = 0; round < (std::getenv("MZR_ROUNDS") ? std::atoi(std::getenv("MZR_ROUNDS")) : 3); ++round) {
        std::printf("--- round %d: undo\n", round);
        ASSERT_TRUE(hist.undo(doc));
        int idx = hist.lastUndoneStep();
        int sid = sketchIdForCascade(hist.getStep(idx), doc);
        std::printf("  undone step %d sketch=%d\n", idx, sid);
        if (sid >= 0) cascade(hist, doc, sid);
        dump("after undo", doc, hist);
        std::printf("--- round %d: redo\n", round);
        ASSERT_TRUE(hist.redo(doc));
        idx = hist.lastRedoneStep();
        sid = sketchIdForCascade(hist.getStep(idx), doc);
        std::printf("  redone step %d sketch=%d\n", idx, sid);
        if (sid >= 0) cascade(hist, doc, sid);
        dump("after redo", doc, hist);
    }
}
