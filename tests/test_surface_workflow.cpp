// End-to-end automated tests for the ported Surface ops:
//   1. Save -> Reopen (.mzr via ProjectIO) + rehydrateFromReload + undo/redo
//      for SurfaceExtrudeOp, ExtendSurfaceOp, OffsetSurfaceOp,
//      TrimSurfaceOp (sketch tool & body tool), and DefeatureOp (heal=0).
//   2. Real interactive controllers (ExtendSurfaceController,
//      OffsetSurfaceController, TrimSurfaceController): begin, live preview,
//      cancel, viewport ray-click, last-piece guard, refusal toast, commit,
//      undo, redo.

#include "app/SurfaceEditControllers.h"
#include "app/TrimSurfaceController.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/SelectionManager.h"
#include "io/ProjectIO.h"
#include "modeling/DefeatureOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"
#include "modeling/SurfaceEditOps.h"
#include "modeling/SurfaceExtrudeOp.h"
#include "modeling/SurfaceOps.h"
#include "modeling/TrimSurfaceOp.h"
#include "test_tmp_path.h"

#include <gtest/gtest.h>

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>

using namespace materializr;

namespace {

int countShapes(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
    int n = 0;
    for (TopExp_Explorer ex(s, t); ex.More(); ex.Next()) ++n;
    return n;
}

double surfaceArea(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    return g.Mass();
}

TopoDS_Shape xyPatch(double x0, double x1, double y0, double y1, double z = 0.0) {
    BRepBuilderAPI_MakePolygon poly;
    poly.Add(gp_Pnt(x0, y0, z));
    poly.Add(gp_Pnt(x1, y0, z));
    poly.Add(gp_Pnt(x1, y1, z));
    poly.Add(gp_Pnt(x0, y1, z));
    poly.Close();
    return BRepBuilderAPI_MakeFace(poly.Wire()).Shape();
}

TopoDS_Shape yzPatch(double x, double y0, double y1, double z0, double z1) {
    BRepBuilderAPI_MakePolygon poly;
    poly.Add(gp_Pnt(x, y0, z0));
    poly.Add(gp_Pnt(x, y1, z0));
    poly.Add(gp_Pnt(x, y1, z1));
    poly.Add(gp_Pnt(x, y0, z1));
    poly.Close();
    return BRepBuilderAPI_MakeFace(poly.Wire()).Shape();
}

TopoDS_Edge edgeNear(const TopoDS_Shape& s, const gp_Pnt& target) {
    TopoDS_Edge best;
    double bestD = 1e100;
    for (TopExp_Explorer ex(s, TopAbs_EDGE); ex.More(); ex.Next()) {
        const TopoDS_Edge e = TopoDS::Edge(ex.Current());
        Bnd_Box bb;
        BRepBndLib::Add(e, bb);
        if (bb.IsVoid()) continue;
        double x0, y0, z0, x1, y1, z1;
        bb.Get(x0, y0, z0, x1, y1, z1);
        const gp_Pnt mid((x0 + x1) * 0.5, (y0 + y1) * 0.5, (z0 + z1) * 0.5);
        const double d = mid.Distance(target);
        if (d < bestD) { bestD = d; best = e; }
    }
    return best;
}

TopoDS_Face firstFace(const TopoDS_Shape& s) {
    TopExp_Explorer ex(s, TopAbs_FACE);
    return ex.More() ? TopoDS::Face(ex.Current()) : TopoDS_Face();
}

TopoDS_Face topBoxFace(const TopoDS_Shape& box, double zTop) {
    for (TopExp_Explorer ex(box, TopAbs_FACE); ex.More(); ex.Next()) {
        const gp_Pnt p = surf::facePoint(TopoDS::Face(ex.Current()));
        if (std::abs(p.Z() - zTop) < 1e-6) return TopoDS::Face(ex.Current());
    }
    return TopoDS_Face();
}

// Mirrors test_body_ids_after_reopen.cpp: serialize Document + History via
// ProjectIO, reload into a brand-new Document + History, and rehydrate every
// step using OperationFactory + deserializeParams + rehydrateFromReload.
bool saveAndReload(const Document& doc, const History& hist,
                   Document& outDoc, History& outHist,
                   const std::string& tag,
                   bool removeFile = true) {
    ProjectHistory ph;
    ph.present = true;
    std::map<int, TopoDS_Shape> cur;
    for (int id : doc.getAllBodyIds()) cur[id] = doc.getBody(id);

    const auto& ops = hist.operations();
    ph.steps.resize(ops.size());
    for (size_t i = ops.size(); i-- > 0;) {
        const OperationDiff d = ops[i]->captureDiff();
        auto& st = ph.steps[i];
        st.typeId = ops[i]->typeId();
        st.params = ops[i]->serializeParams();
        st.enabled = ops[i]->isEnabled();
        for (int id : d.created) {
            if (cur.count(id)) st.changed.push_back({id, cur[id]});
            cur.erase(id);
        }
        for (const auto& [id, before] : d.modifiedBefore) {
            if (cur.count(id)) st.changed.push_back({id, cur[id]});
            cur[id] = before;
        }
        for (const auto& [id, before] : d.deletedBefore) {
            st.deleted.push_back(id);
            cur[id] = before;
        }
    }
    for (const auto& [id, shape] : cur) ph.initialState.push_back({id, shape});

    const std::string path = mzrtest::tmpPath("mzr_surf_" + tag + ".mzr");
    ProjectHistory in;
    const bool saved = ProjectIO::save(path, doc, &ph).success;
    const bool loaded = saved && ProjectIO::load(path, outDoc, &in).success;
    if (removeFile) std::remove(path.c_str());
    if (!loaded) return false;
    if (!in.present || in.steps.size() != ops.size()) return false;

    std::map<int, TopoDS_Shape> run;
    for (const auto& [id, shape] : in.initialState) run[id] = shape;

    for (const auto& st : in.steps) {
        auto op = OperationFactory::create(st.typeId);
        if (!op) return false;
        if (!st.params.empty() && !op->deserializeParams(st.params)) return false;

        Operation::ReloadState rs;
        for (const auto& [id, shape] : st.changed) {
            if (run.count(id)) {
                rs.modifiedBefore.push_back({id, run[id]});
                rs.modifiedAfter.push_back({id, shape});
            } else {
                rs.created.push_back(id);
            }
            run[id] = shape;
        }
        for (int id : st.deleted) {
            if (run.count(id)) {
                rs.deletedBefore.push_back({id, run[id]});
                run.erase(id);
            }
        }
        if (!op->rehydrateFromReload(rs, outDoc)) return false;
        outHist.pushExecuted(std::move(op));
    }
    return true;
}

IopContext makeCtx(Document& doc, History& hist, SelectionManager& sel,
                   std::string* lastToast = nullptr) {
    IopContext ctx{doc, hist, sel};
    ctx.toast = [lastToast](const char* msg) {
        if (lastToast) *lastToast = msg ? msg : "";
    };
    return ctx;
}

SelectionEntry bodyEntry(int id) {
    SelectionEntry e;
    e.type = SelectionType::Body;
    e.bodyId = id;
    return e;
}

SelectionEntry faceEntry(int bodyId, const TopoDS_Face& f) {
    SelectionEntry e;
    e.type = SelectionType::Face;
    e.bodyId = bodyId;
    e.shape = f;
    return e;
}

SelectionEntry edgeEntry(int bodyId, const TopoDS_Edge& edge) {
    SelectionEntry e;
    e.type = SelectionType::Edge;
    e.bodyId = bodyId;
    e.shape = edge;
    return e;
}

void clickRay(InteractiveOpController& ctl, const IopContext& ctx,
              const glm::vec3& origin, const glm::vec3& dir,
              const glm::vec2& screen = {100.0f, 100.0f}) {
    IopViewport vp;
    vp.mouse = screen;
    vp.rayOrigin = origin;
    vp.rayDir = dir;
    vp.clicked = true;
    ctl.onViewportInput(vp, ctx);
    vp.clicked = false;
    vp.released = true;
    ctl.onViewportInput(vp, ctx);
}

} // namespace

// ─── Save / Reopen (.mzr) Round-Trips ────────────────────────────────────────

TEST(SurfaceWorkflowRoundTrip, SurfaceExtrudeReopenAndUndoRedo) {
    Document doc;
    History hist;
    auto sk = std::make_shared<Sketch>();
    sk->addLine(sk->addPoint(glm::vec2(0, 0)), sk->addPoint(glm::vec2(10, 0)));
    const int sid = doc.addSketch(sk);

    auto op = std::make_unique<SurfaceExtrudeOp>();
    op->setSketchSource(sid);
    op->setDistance(6.0);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    const int id = doc.getAllBodyIds()[0];
    EXPECT_EQ(countShapes(doc.getBody(id), TopAbs_SOLID), 0);
    EXPECT_NEAR(surfaceArea(doc.getBody(id)), 60.0, 1e-5);

    Document doc2;
    History hist2;
    ASSERT_TRUE(saveAndReload(doc, hist, doc2, hist2, "surface_extrude"));
    ASSERT_EQ(doc2.getAllBodyIds().size(), 1u);
    const int id2 = doc2.getAllBodyIds()[0];
    EXPECT_EQ(countShapes(doc2.getBody(id2), TopAbs_SOLID), 0);
    EXPECT_NEAR(surfaceArea(doc2.getBody(id2)), 60.0, 1e-5);

    ASSERT_TRUE(hist2.undo(doc2));
    EXPECT_TRUE(doc2.getAllBodyIds().empty());
    ASSERT_TRUE(hist2.redo(doc2));
    ASSERT_EQ(doc2.getAllBodyIds().size(), 1u);
    EXPECT_NEAR(surfaceArea(doc2.getBody(doc2.getAllBodyIds()[0])), 60.0, 1e-5);
}

TEST(SurfaceWorkflowRoundTrip, ExtendAndOffsetReopenAndUndoRedo) {
    Document doc;
    History hist;
    const int sheet = doc.addBody(xyPatch(0, 10, 0, 10), "sheet");

    auto ext = std::make_unique<ExtendSurfaceOp>();
    ext->setBody(sheet);
    ext->setEdges({edgeNear(doc.getBody(sheet), gp_Pnt(10, 5, 0))});
    ext->setLength(5.0);
    ASSERT_TRUE(hist.pushOperation(std::move(ext), doc));
    EXPECT_NEAR(surfaceArea(doc.getBody(sheet)), 150.0, 1e-4);

    auto off = std::make_unique<OffsetSurfaceOp>();
    off->setSource(sheet);
    off->setFaces({firstFace(doc.getBody(sheet))});
    off->setDistance(3.0);
    ASSERT_TRUE(hist.pushOperation(std::move(off), doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);

    Document doc2;
    History hist2;
    ASSERT_TRUE(saveAndReload(doc, hist, doc2, hist2, "extend_offset"));
    ASSERT_EQ(doc2.getAllBodyIds().size(), 2u);
    EXPECT_NEAR(surfaceArea(doc2.getBody(sheet)), 150.0, 1e-4);

    // Undo Offset -> 1 body left, still extended (150).
    ASSERT_TRUE(hist2.undo(doc2));
    ASSERT_EQ(doc2.getAllBodyIds().size(), 1u);
    EXPECT_NEAR(surfaceArea(doc2.getBody(sheet)), 150.0, 1e-4);
    // Undo Extend -> original 100.
    ASSERT_TRUE(hist2.undo(doc2));
    EXPECT_NEAR(surfaceArea(doc2.getBody(sheet)), 100.0, 1e-4);
    // Redo both -> back to 2 bodies, each 150.
    ASSERT_TRUE(hist2.redo(doc2));
    ASSERT_TRUE(hist2.redo(doc2));
    ASSERT_EQ(doc2.getAllBodyIds().size(), 2u);
    for (int id : doc2.getAllBodyIds())
        EXPECT_NEAR(surfaceArea(doc2.getBody(id)), 150.0, 1e-4);
}

TEST(SurfaceWorkflowRoundTrip, TrimBySketchAndBodyReopen) {
    // Sketch cutter
    {
        Document doc;
        History hist;
        auto sk = std::make_shared<Sketch>();
        sk->addLine(sk->addPoint(glm::vec2(0, 0)), sk->addPoint(glm::vec2(10, 0)));
        const int sid = doc.addSketch(sk);

        auto ex = std::make_unique<SurfaceExtrudeOp>();
        ex->setSketchSource(sid);
        ex->setDistance(6.0);
        ASSERT_TRUE(hist.pushOperation(std::move(ex), doc));
        const int body = doc.getAllBodyIds()[0];

        auto cutSk = std::make_shared<Sketch>();
        cutSk->addLine(cutSk->addPoint(glm::vec2(4, -5)), cutSk->addPoint(glm::vec2(4, 5)));
        const int cutId = doc.addSketch(cutSk);

        auto trim = std::make_unique<TrimSurfaceOp>();
        trim->setTarget(body);
        trim->setToolSketch(cutId);
        trim->setRemovePoints({gp_Pnt(1, 0, 3)});
        ASSERT_TRUE(hist.pushOperation(std::move(trim), doc));
        EXPECT_NEAR(surfaceArea(doc.getBody(body)), 36.0, 1e-5);

        Document doc2;
        History hist2;
        ASSERT_TRUE(saveAndReload(doc, hist, doc2, hist2, "trim_sketch"));
        EXPECT_NEAR(surfaceArea(doc2.getBody(body)), 36.0, 1e-5);
        ASSERT_TRUE(hist2.undo(doc2));
        EXPECT_NEAR(surfaceArea(doc2.getBody(body)), 60.0, 1e-5);
        ASSERT_TRUE(hist2.redo(doc2));
        EXPECT_NEAR(surfaceArea(doc2.getBody(body)), 36.0, 1e-5);
    }

    // Body cutter
    {
        Document doc;
        History hist;
        const int target = doc.addBody(xyPatch(0, 10, 0, 10), "sheet");
        const int cutter = doc.addBody(yzPatch(4, -2, 12, -5, 5), "cutter");

        auto trim = std::make_unique<TrimSurfaceOp>();
        trim->setTarget(target);
        trim->setToolBody(cutter);
        trim->setRemovePoints({gp_Pnt(1, 5, 0)});
        ASSERT_TRUE(hist.pushOperation(std::move(trim), doc));
        EXPECT_NEAR(surfaceArea(doc.getBody(target)), 60.0, 1e-4);

        Document doc2;
        History hist2;
        ASSERT_TRUE(saveAndReload(doc, hist, doc2, hist2, "trim_body"));
        EXPECT_NEAR(surfaceArea(doc2.getBody(target)), 60.0, 1e-4);
        ASSERT_TRUE(hist2.undo(doc2));
        EXPECT_NEAR(surfaceArea(doc2.getBody(target)), 100.0, 1e-4);
        ASSERT_TRUE(hist2.redo(doc2));
        EXPECT_NEAR(surfaceArea(doc2.getBody(target)), 60.0, 1e-4);
    }
}

TEST(SurfaceWorkflowRoundTrip, DefeatureNoHealReopenAndUndoRedo) {
    Document doc;
    History hist;
    const int box = doc.addBody(BRepPrimAPI_MakeBox(10, 10, 10).Shape(), "box");
    const TopoDS_Face top = topBoxFace(doc.getBody(box), 10.0);
    ASSERT_FALSE(top.IsNull());

    auto op = std::make_unique<DefeatureOp>();
    op->setBody(box);
    op->setHeal(false);
    op->addFace(top);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    EXPECT_EQ(countShapes(doc.getBody(box), TopAbs_SOLID), 0);
    EXPECT_EQ(countShapes(doc.getBody(box), TopAbs_FACE), 5);
    EXPECT_NEAR(surfaceArea(doc.getBody(box)), 500.0, 1e-5);

    Document doc2;
    History hist2;
    ASSERT_TRUE(saveAndReload(doc, hist, doc2, hist2, "defeature_no_heal"));
    EXPECT_EQ(countShapes(doc2.getBody(box), TopAbs_SOLID), 0);
    EXPECT_EQ(countShapes(doc2.getBody(box), TopAbs_FACE), 5);
    EXPECT_NEAR(surfaceArea(doc2.getBody(box)), 500.0, 1e-5);

    ASSERT_TRUE(hist2.undo(doc2));
    EXPECT_EQ(countShapes(doc2.getBody(box), TopAbs_SOLID), 1);
    EXPECT_NEAR(surfaceArea(doc2.getBody(box)), 600.0, 1e-5);
    ASSERT_TRUE(hist2.redo(doc2));
    EXPECT_EQ(countShapes(doc2.getBody(box), TopAbs_SOLID), 0);
    EXPECT_NEAR(surfaceArea(doc2.getBody(box)), 500.0, 1e-5);
}

// ─── Interactive Controllers ────────────────────────────────────────────────

TEST(SurfaceControllers, ExtendPreviewCancelCommitAndSolidRefusal) {
    Document doc;
    History hist;
    SelectionManager sel;
    auto ctx = makeCtx(doc, hist, sel);

    const int sheet = doc.addBody(xyPatch(0, 10, 0, 10), "sheet");
    const TopoDS_Edge e = edgeNear(doc.getBody(sheet), gp_Pnt(10, 5, 0));
    sel.select(edgeEntry(sheet, e));

    ExtendSurfaceController ctl;
    ASSERT_TRUE(ctl.begin(ctx));
    EXPECT_TRUE(ctl.active());
    EXPECT_TRUE(ctl.previewOk());
    EXPECT_NEAR(surfaceArea(doc.getBody(sheet)), 150.0, 1e-4);   // default 5 mm

    // Cancel restores original sheet untouched.
    ctl.cancel(ctx);
    EXPECT_FALSE(ctl.active());
    EXPECT_NEAR(surfaceArea(doc.getBody(sheet)), 100.0, 1e-4);
    EXPECT_EQ(hist.operations().size(), 0u);

    // Re-begin and commit pushes 1 History step.
    sel.select(edgeEntry(sheet, e));
    ASSERT_TRUE(ctl.begin(ctx));
    ctl.commit(ctx);
    EXPECT_FALSE(ctl.active());
    EXPECT_EQ(hist.operations().size(), 1u);
    EXPECT_NEAR(surfaceArea(doc.getBody(sheet)), 150.0, 1e-4);
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_NEAR(surfaceArea(doc.getBody(sheet)), 100.0, 1e-4);
    ASSERT_TRUE(hist.redo(doc));
    EXPECT_NEAR(surfaceArea(doc.getBody(sheet)), 150.0, 1e-4);

    // Negative check: shared edge on a closed solid must fail preview.
    const int box = doc.addBody(BRepPrimAPI_MakeBox(10, 10, 10).Shape(), "box");
    const TopoDS_Edge solidEdge = edgeNear(doc.getBody(box), gp_Pnt(5, 0, 0));
    sel.clear();
    sel.select(edgeEntry(box, solidEdge));
    ASSERT_TRUE(ctl.begin(ctx));
    EXPECT_FALSE(ctl.previewOk());
    ctl.cancel(ctx);
    EXPECT_NEAR(surfaceArea(doc.getBody(box)), 600.0, 1e-5);
}

TEST(SurfaceControllers, OffsetPreviewCancelCommitAndUndoRedo) {
    Document doc;
    History hist;
    SelectionManager sel;
    auto ctx = makeCtx(doc, hist, sel);

    const int sheet = doc.addBody(xyPatch(0, 10, 0, 10), "sheet");
    const TopoDS_Face f = firstFace(doc.getBody(sheet));
    sel.select(faceEntry(sheet, f));

    OffsetSurfaceController ctl;
    ASSERT_TRUE(ctl.begin(ctx));
    EXPECT_TRUE(ctl.active());
    EXPECT_TRUE(ctl.previewOk());
    EXPECT_EQ(doc.getAllBodyIds().size(), 2u);

    // Cancel removes preview body.
    ctl.cancel(ctx);
    EXPECT_FALSE(ctl.active());
    EXPECT_EQ(doc.getAllBodyIds().size(), 1u);
    EXPECT_EQ(hist.operations().size(), 0u);

    // Re-begin and commit keeps both bodies and adds 1 History step.
    sel.select(faceEntry(sheet, f));
    ASSERT_TRUE(ctl.begin(ctx));
    ctl.commit(ctx);
    EXPECT_FALSE(ctl.active());
    EXPECT_EQ(doc.getAllBodyIds().size(), 2u);
    EXPECT_EQ(hist.operations().size(), 1u);
    for (int id : doc.getAllBodyIds())
        EXPECT_NEAR(surfaceArea(doc.getBody(id)), 100.0, 1e-4);

    ASSERT_TRUE(hist.undo(doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 1u);
    ASSERT_TRUE(hist.redo(doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 2u);
}

TEST(SurfaceControllers, TrimRefusalClickLastPieceGuardAndCommit) {
    Document doc;
    History hist;
    SelectionManager sel;
    std::string toast;
    auto ctx = makeCtx(doc, hist, sel, &toast);

    const int target = doc.addBody(xyPatch(0, 10, 0, 10), "sheet");
    const int cutter = doc.addBody(yzPatch(4, -2, 12, -5, 5), "cutter");

    // Refuses with only one body selected, explaining why via toast.
    TrimSurfaceController ctl;
    sel.select(bodyEntry(target));
    EXPECT_FALSE(ctl.begin(ctx));
    EXPECT_FALSE(toast.empty());

    // Select both bodies -> split preview starts.
    sel.select(bodyEntry(target));
    sel.addToSelection(bodyEntry(cutter));
    ASSERT_TRUE(ctl.begin(ctx));
    EXPECT_TRUE(ctl.active());
    EXPECT_TRUE(ctl.previewOk());
    EXPECT_NEAR(surfaceArea(doc.getBody(target)), 100.0, 1e-4);

    // Click left piece (x=1, y=5, z=0) -> removed, 6x10 = 60 remains.
    clickRay(ctl, ctx, {1.0f, 5.0f, 10.0f}, {0.0f, 0.0f, -1.0f});
    EXPECT_TRUE(ctl.previewOk());
    EXPECT_NEAR(surfaceArea(doc.getBody(target)), 60.0, 1e-4);

    // Click the ONLY remaining piece (x=7, y=5, z=0) -> auto-rolls back.
    clickRay(ctl, ctx, {7.0f, 5.0f, 10.0f}, {0.0f, 0.0f, -1.0f});
    EXPECT_TRUE(ctl.previewOk());
    EXPECT_NEAR(surfaceArea(doc.getBody(target)), 60.0, 1e-4);

    ctl.commit(ctx);
    EXPECT_FALSE(ctl.active());
    EXPECT_EQ(hist.operations().size(), 1u);
    EXPECT_NEAR(surfaceArea(doc.getBody(target)), 60.0, 1e-4);
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_NEAR(surfaceArea(doc.getBody(target)), 100.0, 1e-4);
    ASSERT_TRUE(hist.redo(doc));
    EXPECT_NEAR(surfaceArea(doc.getBody(target)), 60.0, 1e-4);
}

// Optional demo file generator for the Xvfb GUI smoke check: when
// MZR_WRITE_SURFACE_DEMO is set, write a ready-to-open .mzr with an open
// curved surface (from SurfaceExtrudeOp), a solid box, and a crossing sketch.
TEST(SurfaceWorkflowRoundTrip, WriteGuiDemoWhenRequested) {
    const char* outPath = std::getenv("MZR_WRITE_SURFACE_DEMO");
    if (!outPath || !*outPath) GTEST_SKIP();

    Document doc;
    History hist;
    auto sk = std::make_shared<Sketch>();
    sk->addLine(sk->addPoint(glm::vec2(-20, -10)), sk->addPoint(glm::vec2(20, -10)));
    const int sid = doc.addSketch(sk);

    auto ex = std::make_unique<SurfaceExtrudeOp>();
    ex->setSketchSource(sid);
    ex->setDistance(20.0);
    ASSERT_TRUE(hist.pushOperation(std::move(ex), doc));

    const int sheetId = doc.getAllBodyIds()[0];
    auto ext = std::make_unique<ExtendSurfaceOp>();
    ext->setBody(sheetId);
    ext->setEdges({edgeNear(doc.getBody(sheetId), gp_Pnt(20, -10, 10))});
    ext->setLength(10.0);
    ASSERT_TRUE(hist.pushOperation(std::move(ext), doc));

    auto off = std::make_unique<OffsetSurfaceOp>();
    off->setSource(sheetId);
    off->setFaces({firstFace(doc.getBody(sheetId))});
    off->setDistance(8.0);
    ASSERT_TRUE(hist.pushOperation(std::move(off), doc));

    ProjectHistory ph;
    ph.present = true;
    std::map<int, TopoDS_Shape> cur;
    for (int id : doc.getAllBodyIds()) cur[id] = doc.getBody(id);
    ph.steps.resize(hist.operations().size());
    for (size_t i = hist.operations().size(); i-- > 0;) {
        const auto& op = hist.operations()[i];
        const OperationDiff d = op->captureDiff();
        ph.steps[i].typeId = op->typeId();
        ph.steps[i].params = op->serializeParams();
        ph.steps[i].enabled = op->isEnabled();
        for (int id : d.created) { if (cur.count(id)) ph.steps[i].changed.push_back({id, cur[id]}); cur.erase(id); }
        for (const auto& [id, b] : d.modifiedBefore) { if (cur.count(id)) ph.steps[i].changed.push_back({id, cur[id]}); cur[id] = b; }
    }
    for (const auto& [id, s] : cur) ph.initialState.push_back({id, s});
    ASSERT_TRUE(ProjectIO::save(outPath, doc, &ph).success);
}
