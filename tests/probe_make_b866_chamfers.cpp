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
#include "modeling/SubShapeIndex.h"
#include <TopoDS.hxx>
#include <sstream>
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

static std::vector<int> parseList(const std::string& params, const char* key) {
    std::vector<int> out;
    const std::string k = std::string(key) + "=";
    size_t a = params.find(k);
    if (a == std::string::npos) return out;
    a += k.size();
    size_t b = params.find(';', a);
    std::stringstream ss(params.substr(a, b == std::string::npos ? std::string::npos : b - a));
    std::string tok;
    while (std::getline(ss, tok, ',')) out.push_back(std::atoi(tok.c_str()));
    return out;
}
static double parseNum(const std::string& params, const char* key) {
    const std::string k = std::string(key) + "=";
    size_t a = params.find(k);
    return a == std::string::npos ? 0 : std::atof(params.c_str() + a + k.size());
}

TEST(MakeB866, Chamfers) {
    const char* path = std::getenv("MZR_PROJ");
    const char* outp = std::getenv("MZR_OUT");
    ASSERT_TRUE(path && outp);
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


    // The two chamfers the tester built, from their saved edge indices.
    std::vector<std::pair<std::vector<int>, double>> cham;
    for (const auto& st : loaded.steps)
        if (st.typeId == "chamfer") cham.push_back({parseList(st.params, "edges"), parseNum(st.params, "distance")});
    ASSERT_EQ(cham.size(), 2u);
    // Keep only the steps up to and including the push/pull (index 8), then rebuild.
    History h2;
    // Re-use hist's first 9 steps by undoing the rest.
    while (hist.currentStep() > 8) ASSERT_TRUE(hist.undo(doc));
    const int body = doc.getAllBodyIds().front();
    std::printf("body %d vol=%.3f at step %d\n", body, vol(doc.getBody(body)), hist.currentStep());
    for (size_t i = 0; i < cham.size(); ++i) {
        std::vector<TopoDS_Shape> resolved;
        ASSERT_TRUE(SubShapeIndex::resolveAll(doc.getBody(body), cham[i].first, TopAbs_EDGE, resolved)) << "chamfer " << i;
        std::vector<TopoDS_Edge> edges;
        for (auto& s : resolved) edges.push_back(TopoDS::Edge(s));
        auto c = std::make_unique<ChamferOp>();
        c->setBody(body); c->setEdges(edges); c->setDistance(cham[i].second); c->setSourceSketch(1);
        ASSERT_TRUE(hist.pushOperation(std::move(c), doc)) << "chamfer " << i;
        std::printf("chamfer %zu: %zu edges d=%.2f -> vol=%.3f\n", i, edges.size(), cham[i].second, vol(doc.getBody(body)));
    }
    // Save as the app would.
    ProjectHistory ph;
    ph.present = true;
    const int n = hist.currentStep() + 1;
    std::map<int, TopoDS_Shape> cur;
    for (int id : doc.getAllBodyIds()) cur[id] = doc.getBody(id);
    std::vector<ProjectHistoryStep> steps(n);
    for (int i = n - 1; i >= 0; --i) {
        const Operation* op = hist.getStep(i);
        if (!op) continue;
        steps[i].typeId = op->typeId(); steps[i].name = op->name(); steps[i].description = op->description();
        steps[i].enabled = op->isEnabled();
        if (auto* sk = dynamic_cast<const SketchEditOp*>(op)) steps[i].params = sk->serializeWithDocument(doc);
        else steps[i].params = op->serializeParams();
        if (!op->isEnabled()) continue;
        OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) {
            auto it = cur.find(id);
            if (it != cur.end()) steps[i].changed.push_back({id, it->second});
            cur[id] = before;
        }
        for (int id : d.created) {
            auto it = cur.find(id);
            if (it != cur.end()) steps[i].changed.push_back({id, it->second});
            cur.erase(id);
        }
        for (const auto& [id, before] : d.deletedBefore) { steps[i].deleted.push_back(id); cur[id] = before; }
    }
    for (const auto& [id, shp] : cur) ph.initialState.push_back({id, shp});
    ph.steps = std::move(steps);
    ASSERT_TRUE(ProjectIO::save(outp, doc, &ph).success);
}
