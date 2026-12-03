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
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <BRepTools.hxx>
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


static void bbox(const TopoDS_Shape& s, double o[6]) {
    Bnd_Box b; BRepBndLib::Add(s, b); b.Get(o[0], o[1], o[2], o[3], o[4], o[5]);
}
static void dump2(const char* tag, Document& doc, History& h) {
    std::printf("== %s (tip=%d)\n", tag, h.currentStep());
    for (int id : doc.getAllBodyIds()) {
        double b[6]; bbox(doc.getBody(id), b);
        int nf = 0; for (TopExp_Explorer e(doc.getBody(id), TopAbs_FACE); e.More(); e.Next()) ++nf;
        std::printf("  body %d vol=%.3f faces=%d bbox=(%.2f %.2f %.2f)-(%.2f %.2f %.2f) valid=%d\n", id, vol(doc.getBody(id)), nf,
                    b[0], b[1], b[2], b[3], b[4], b[5], (int)BRepCheck_Analyzer(doc.getBody(id)).IsValid());
    }
    for (int sid : doc.getAllSketchIds()) if (auto sk = doc.getSketch(sid)) {
        const gp_Pln& p = sk->getPlane();
        gp_Pnt o = p.Location(); gp_Dir n = p.Axis().Direction();
        float x0=1e9,y0=1e9,x1=-1e9,y1=-1e9;
        for (auto& pt : sk->getPoints()) { x0=std::min(x0,pt.pos.x); y0=std::min(y0,pt.pos.y); x1=std::max(x1,pt.pos.x); y1=std::max(y1,pt.pos.y); }
        std::printf("  sketch %d '%s' origin=(%.2f %.2f %.2f) n=(%.2f %.2f %.2f) pts=%zu lines=%zu circ=%zu 2Dbbox=(%.2f %.2f)-(%.2f %.2f) detached=%d\n",
                    sid, doc.getSketchName(sid).c_str(), o.X(), o.Y(), o.Z(), n.X(), n.Y(), n.Z(),
                    sk->getPoints().size(), sk->getLines().size(), sk->getCircles().size(), x0, y0, x1, y1, (int)sk->isDetachedFromBody());
    }
    for (int i = 0; i < h.stepCount(); ++i) {
        const Operation* op = h.getStep(i);
        if (op && op->typeId() != "sketchedit" && op->typeId() != "sketchtransform")
            std::printf("  step %d [%s] %s enabled=%d susp=%d\n", i, op->typeId().c_str(), op->description().c_str(), (int)op->isEnabled(), (int)op->isCascadeSuspended());
    }
}

TEST(ProbeB4, Cascade) {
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
    dump2("loaded", doc, hist);
    for (int sid : doc.getAllSketchIds()) {
        std::printf("--- cascade sketch %d\n", sid);
        auto t0 = std::chrono::steady_clock::now();
        cascade(hist, doc, sid);
        std::printf("  cascade took %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        dump2("after cascade", doc, hist);
    }
}
