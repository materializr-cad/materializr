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

#include <BRepAlgoAPI_Section.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <gp_Pln.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
static void slices(const char* tag, Document& doc) {
    for (int id : doc.getAllBodyIds()) {
        const TopoDS_Shape& b = doc.getBody(id);
        Bnd_Box bb; BRepBndLib::Add(b, bb); double x0,y0,z0,x1,y1,z1; bb.Get(x0,y0,z0,x1,y1,z1);
        std::printf("%s body %d vol=%.1f bbox x[%.1f,%.1f] y[%.1f,%.1f] z[%.1f,%.1f]\n", tag, id, vol(b), x0,x1,y0,y1,z0,z1);
        for (int k = 0; k <= 4; ++k) {
            double z = z0 + (z1 - z0) * (0.02 + 0.96 * k / 4.0);
            BRepAlgoAPI_Section sec(b, gp_Pln(gp_Pnt(0,0,z), gp_Dir(0,0,1)), Standard_False); sec.Build();
            Bnd_Box sb; BRepBndLib::Add(sec.Shape(), sb);
            if (sb.IsVoid()) { std::printf("   z=%.1f: empty\n", z); continue; }
            double a,b2,c,d,e,f; sb.Get(a,b2,c,d,e,f);
            std::printf("   z=%.2f: x[%.2f,%.2f] y[%.2f,%.2f]\n", z, a, d, b2, e);
        }
    }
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
    std::printf("tip=%d steps=%d\n", hist.currentStep(), hist.stepCount());
    for (int i = 0; i < hist.stepCount(); ++i) std::printf("  step %d %s %s enabled=%d\n", i, hist.getStep(i)->typeId().c_str(), hist.getStep(i)->description().c_str(), (int)hist.getStep(i)->isEnabled());
    // The live app re-binds a sketch to the face it was drawn on (ensureSketchSourceFace):
    // do the same for any sketch lying on a planar face of a body.
    for (int sid : doc.getAllSketchIds()) {
        auto sk = doc.getSketch(sid);
        for (int bid : doc.getAllBodyIds()) {
            for (TopExp_Explorer ex(doc.getBody(bid), TopAbs_FACE); ex.More(); ex.Next()) {
                TopoDS_Face f = TopoDS::Face(ex.Current());
                BRepAdaptor_Surface bs(f);
                if (bs.GetType() != GeomAbs_Plane) continue;
                gp_Pln pl = bs.Plane();
                if (std::abs(pl.Axis().Direction().Dot(sk->getPlane().Axis().Direction())) > 0.9999 &&
                    std::abs(gp_Vec(pl.Location(), sk->getPlane().Location()).Dot(gp_Vec(sk->getPlane().Axis().Direction()))) < 1e-4) {
                    sk->setSourceFace(f);
                    std::printf("sketch %d bound to a planar face of body %d\n", sid, bid);
                    goto bound;
                }
            }
        }
        bound:;
        auto regs = sk->buildRegions();
        std::printf("sketch %d regions=%zu drawn=%zu\n", sid, regs.size(), sk->drawnRegions(regs).size());
    }
    slices("loaded", doc);
    for (int sid : {1, 2}) {
        if (!doc.getSketch(sid)) continue;
        std::printf("cascade sketch %d\n", sid);
        cascade(hist, doc, sid);
        slices("after cascade", doc);
    }
}
