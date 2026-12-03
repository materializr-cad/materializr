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
#include "modeling/SketchSolver.h"
#include <BRepCheck_Analyzer.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gtest/gtest.h>
#include <algorithm>
#include <BRepAdaptor_Surface.hxx>
#include <gp_Pln.hxx>
#include <chrono>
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
    if (auto sk = doc.getSketch(2)) {
        for (auto& c : sk->getCircles()) {
            auto* p = sk->getPoint(c.centerPointId);
            std::printf("  S2 circle id=%d c=(%.2f,%.2f) r=%.3f\n", c.id, p ? p->pos.x : 0, p ? p->pos.y : 0, c.radius);
        }
        auto regs = sk->buildRegions();
        std::printf("  S2 regions=%zu:", regs.size());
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
    auto t0 = std::chrono::steady_clock::now();
    bool ok = h.editStep(earliest, doc, true);
    std::printf("  editStep(%d) -> %d failStep=%d  [%.0f ms]\n", earliest, (int)ok, h.lastEditFailStep(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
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


// The app's cascadeFromSketchEdit, incl. the in-sketch time budget.
static bool cascadeBudget(History& h, Document& doc, int sid, double budgetMs) {
    auto start = std::chrono::steady_clock::now();
    auto rev = reviveSuspendedFor(h, sid);
    int matched = 0;
    int earliest = rederiveSketchDrivenOps(h, doc, sid, &matched);
    if (!rev.empty() && (earliest < 0 || rev.front() < earliest)) earliest = rev.front();
    if (earliest < 0) return true;
    if (auto sk = doc.getSketch(sid)) doc.setCascadeSketchOverride(sid, std::make_shared<Sketch>(*sk));
    std::vector<std::pair<Operation*, std::function<bool(float, const char*)>>> budgeted;
    if (budgetMs > 0.0) {
        auto over = [start, budgetMs]() {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() > budgetMs;
        };
        h.setEditAbort(over);
        for (int i = earliest; i <= h.currentStep(); ++i) {
            Operation* op = const_cast<Operation*>(h.getStep(i));
            if (!op || !op->isEnabled()) continue;
            budgeted.emplace_back(op, op->progressReporter());
            op->setProgressReporter([over](float, const char*) { return over(); });
        }
    }
    bool ok = h.editStep(earliest, doc, true);
    bool aborted = !ok && h.lastEditAborted();
    if (budgetMs > 0.0) { h.setEditAbort({}); for (auto& [op, prev] : budgeted) op->setProgressReporter(std::move(prev)); }
    settleRevived(h, rev, ok);
    doc.clearCascadeSketchOverrides();
    std::printf("  cascadeBudget(%.0f) ok=%d aborted=%d\n", budgetMs, (int)ok, (int)aborted);
    return ok;
}
TEST(ProbeRegen, UndoRedo) {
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
    const char* bs = std::getenv("MZR_BUDGET");
    double B = bs ? std::atof(bs) : 300.0;
    while (hist.currentStep() > 27) {
        ASSERT_TRUE(hist.undo(doc));
        int idx = hist.lastUndoneStep();
        int sid = sketchIdForCascade(hist.getStep(idx), doc);
        if (sid >= 0) cascade(hist, doc, sid);
    }
    dump("at step 27", doc, hist);
    // As ensureSketchSourceFace does after a load: bind sketches to the planar face they lie on.
    for (int sid : doc.getAllSketchIds()) {
        auto sk = doc.getSketch(sid);
        for (int bid : doc.getAllBodyIds()) {
            TopoDS_Face bestF; bool withHoles = false;
            for (TopExp_Explorer ex(doc.getBody(bid), TopAbs_FACE); ex.More(); ex.Next()) {
                TopoDS_Face f = TopoDS::Face(ex.Current());
                BRepAdaptor_Surface bs(f);
                if (bs.GetType() != GeomAbs_Plane) continue;
                gp_Pln pl = bs.Plane();
                if (std::abs(pl.Axis().Direction().Dot(sk->getPlane().Axis().Direction())) > 0.9999 &&
                    std::abs(gp_Vec(pl.Location(), sk->getPlane().Location()).Dot(gp_Vec(sk->getPlane().Axis().Direction()))) < 1e-4) {
                    int nw = 0; for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++nw;
                    if (bestF.IsNull() || (nw > 1 && !withHoles)) { bestF = f; withHoles = nw > 1; }
                }
            }
            if (!bestF.IsNull()) { sk->setSourceFace(bestF); std::printf("sketch %d bound to a face of body %d (holes=%d)\n", sid, bid, (int)withHoles); break; }
        }
    }
    for (int step = 28; step <= 31; ++step) { ASSERT_TRUE(hist.redo(doc)); int sid = sketchIdForCascade(hist.getStep(hist.lastRedoneStep()), doc); if (sid >= 0) cascade(hist, doc, sid); }
    dump("at step 31", doc, hist);
    hist.dropRedoTail();
    // Now LIVE edits, as the app makes them: mutate the live sketch, push a SketchEditOp, cascade.
    {
        auto sk = doc.getSketch(2);
        auto before = std::make_shared<Sketch>(*sk);
        for (auto& c : sk->getMutableConstraints())
            if (c.type == ConstraintType::Radius && c.entityA == 2) c.value = 14.0;
        SketchSolver solver; solver.setSketch(sk.get()); solver.solve(*sk);
        auto after = std::make_shared<Sketch>(*sk);
        auto op = std::make_unique<SketchEditOp>(sk, before, after);
        op->setSketchId(2);
        hist.pushExecuted(std::move(op), doc);
        std::printf("--- live edit 1: circle R4 -> R14\n");
        cascadeBudget(hist, doc, 2, B);
        dump("after live edit 1", doc, hist);
        {
            auto regs = sk->buildRegions();
            auto drawn = sk->drawnRegions(regs);
            std::printf("  S2 (host-bound) regions=%zu drawn=%zu\n", regs.size(), drawn.size());
            for (size_t i = 0; i < regs.size(); ++i) {
                GProp_GProps g; BRepGProp::SurfaceProperties(regs[i].face, g);
                bool isD = std::find(drawn.begin(), drawn.end(), (int)i) != drawn.end();
                std::printf("    region %zu area=%.1f holes=%zu drawn=%d rep=(%.2f,%.2f) has(0,0)=%d\n", i, g.Mass(), regs[i].holeWires.size(), (int)isD,
                    regs[i].representativePoint.x, regs[i].representativePoint.y, (int)sk->isPointInRegion(regs[i], {0.0f, 0.0f}));
            }
            TopoDS_Shape prof = sk->buildProfileShape();
            int nf = 0; for (TopExp_Explorer fx(prof, TopAbs_FACE); fx.More(); fx.Next()) { ++nf; GProp_GProps g; BRepGProp::SurfaceProperties(fx.Current(), g); std::printf("    profile face %d area=%.1f\n", nf, g.Mass()); }
        }
    }
    {
        auto sk = doc.getSketch(2);
        auto before = std::make_shared<Sketch>(*sk);
        const float pos[7][2] = {{-14.1421f,14.1421f},{-20,0},{-14.1421f,-14.1421f},{0,-20},{14.1421f,-14.1421f},{20,0},{14.1421f,14.1421f}};
        for (auto& p : pos) {
            int pid = sk->addPoint({p[0], p[1]});
            int cid = sk->addCircle(pid, 1.5);
            Constraint rc; rc.id = 0; rc.type = ConstraintType::Radius; rc.entityA = cid; rc.value = 1.5; rc.isSatisfied = true;
            sk->addConstraint(rc);
        }
        auto after = std::make_shared<Sketch>(*sk);
        auto op = std::make_unique<SketchEditOp>(sk, before, after);
        op->setSketchId(2);
        hist.pushExecuted(std::move(op), doc);
        std::printf("--- live edit 2: +7 circles\n");
        cascadeBudget(hist, doc, 2, B);
        dump("after live edit 2", doc, hist);
    }
    std::printf("--- flush at Finish\n");
    cascadeBudget(hist, doc, 2, 0.0);
    dump("after flush", doc, hist);
}
