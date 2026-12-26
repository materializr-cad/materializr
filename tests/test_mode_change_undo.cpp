// A step is undone with the settings it RAN with, not with the settings the
// History panel shows now. The panel writes each change into the step at once, so
// undo() sees the new mode or the new body id before the step has run with it.
//
// Two kinds of test:
//  - ModeChangeUndo: wrong on the code before the fix.
//  - ModeChangeUndoGuard: right before the fix, and easy to break with it.
#include <gtest/gtest.h>

#include "app/EdgeOpController.h"
#include "app/HistoryEditPreview.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/SelectionManager.h"
#include "io/ProjectIO.h"
#include "modeling/AlignOp.h"
#include "modeling/BooleanOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/ConstructionAxisOp.h"
#include "modeling/ConstructionPlaneOp.h"
#include "modeling/DeleteSketchOp.h"
#include "modeling/DuplicateSketchOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/MateSolver.h"
#include "modeling/MirrorOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/PatternOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/ShellOp.h"
#include "modeling/Sketch.h"
#include "modeling/TransformOp.h"
#include "test_tmp_path.h"

#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>

using namespace materializr;

namespace {

constexpr double kA = 8000;    // block A: 20 x 20 x 20
constexpr double kB = 12000;   // block B: 30 x 20 x 20
constexpr double kCut = 1000;  // what the tool removes from A, and from B
constexpr double kTool = 3000; // the tool: 10 x 30 x 10, it reaches into A and B

TopoDS_Shape boxAt(double x, double y, double z, double dx, double dy, double dz) {
    return BRepPrimAPI_MakeBox(gp_Pnt(x, y, z), dx, dy, dz).Shape();
}

GProp_GProps propsOf(const Document& doc, int id) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(doc.getBody(id), g);
    return g;
}
double volumeOf(const Document& doc, int id) { return propsOf(doc, id).Mass(); }
double centreX(const Document& doc, int id) { return propsOf(doc, id).CentreOfMass().X(); }

template <class Op> Op* stepAs(History& hist, int i) {
    return dynamic_cast<Op*>(const_cast<Operation*>(hist.getStep(i)));
}

struct Scene {
    Document doc;
    History hist;
    int a = -1, b = -1;
    size_t bodies() const { return doc.getAllBodyIds().size(); }
    bool apply(int step) { return hist.editStep(step, doc, /*transactional=*/true); }

    Scene() {
        a = doc.addBody(boxAt(0, 0, 0, 20, 20, 20), "A");
        b = doc.addBody(boxAt(0, 30, 0, 30, 20, 20), "B");
    }
    int sketchRect(double x0, double y0, double x1, double y1) {
        auto sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        const int p[4] = {sk->addPoint({(float)x0, (float)y0}), sk->addPoint({(float)x1, (float)y0}),
                          sk->addPoint({(float)x1, (float)y1}), sk->addPoint({(float)x0, (float)y1})};
        for (int i = 0; i < 4; ++i) sk->addLine(p[i], p[(i + 1) % 4]);
        return doc.addSketch(sk);
    }
    ExtrudeOp* extrude(ExtrudeMode mode) {
        auto op = std::make_unique<ExtrudeOp>();
        op->setSketchSource(sketchRect(5, 10, 15, 40));
        op->setDistance(10);
        op->setMode(mode);
        op->setTargetBody(a);
        auto* raw = op.get();
        if (!op->rebuildProfileFromSketch(doc)) return nullptr;
        return hist.pushOperation(std::move(op), doc) ? raw : nullptr;
    }
    // A cylinder of radius 5 on the X axis, x 0 to 15.
    RevolveOp* lathe(RevolveMode mode) {
        auto op = std::make_unique<RevolveOp>();
        const int sid = sketchRect(0, 0, 15, 5);
        op->setSketchSource(sid);
        op->setProfile(RevolveOp::profileFromSketch(*doc.getSketch(sid)));
        op->setAxis(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)));
        op->setAngle(360);
        op->setMode(mode);
        op->setTargetBody(a);
        auto* raw = op.get();
        return hist.pushOperation(std::move(op), doc) ? raw : nullptr;
    }
    MirrorOp* mirror(bool keep) {
        auto op = std::make_unique<MirrorOp>();
        op->setBody(a);
        op->setPlane(MirrorPlane::YZ);
        op->setKeepOriginal(keep);
        auto* raw = op.get();
        return hist.pushOperation(std::move(op), doc) ? raw : nullptr;
    }
};

// A later step that cannot follow the edit when `fail` is set.
struct LaterStep : OperationOf<LaterStep> {
    bool fail = false;
    bool execute(Document&) override { return !fail; }
    bool undo(Document&) override { return true; }
    std::string name() const override { return "Later"; }
    std::string description() const override { return "Later"; }
    void renderProperties() override {}
    std::string typeId() const override { return "test_later"; }
};

// Apply Changes on step 0 is refused because a later step fails. The panel puts the
// old settings back, then the user presses Undo two times.
template <class Change>
void refusedByALaterStepThenUndo(Scene& s, Operation* op, Change change) {
    auto later = std::make_unique<LaterStep>();
    auto* raw = later.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(later), s.doc));
    const std::string before = op->serializeParams();
    change();
    raw->fail = true;
    ASSERT_FALSE(s.apply(0));
    ASSERT_TRUE(op->deserializeParams(before));
    ASSERT_TRUE(s.hist.undo(s.doc));
    ASSERT_TRUE(s.hist.undo(s.doc));
}

// Save through the real ProjectIO and open again (as in test_split_on_edit.cpp).
bool reopen(Document& doc, History& hist, Document& doc2, History& hist2) {
    ProjectHistory h;
    h.present = true;
    std::map<int, TopoDS_Shape> cur;
    for (int id : doc.getAllBodyIds()) cur[id] = doc.getBody(id);
    h.steps.resize(hist.currentStep() + 1);
    for (int i = hist.currentStep(); i >= 0; --i) {
        const Operation* op = hist.getStep(i);
        ProjectHistoryStep& st = h.steps[i];
        st.typeId = op->typeId();
        st.name = op->name();
        st.params = op->serializeForSave();
        const OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) {
            st.changed.push_back({id, cur[id]});
            cur[id] = before;
        }
        for (int id : d.created) { st.changed.push_back({id, cur[id]}); cur.erase(id); }
        for (const auto& [id, before] : d.deletedBefore) { st.deleted.push_back(id); cur[id] = before; }
    }
    for (const auto& [id, shape] : cur) h.initialState.push_back({id, shape});
    const std::string path = mzrtest::tmpPath(
        std::string("mzr_mode_") +
        ::testing::UnitTest::GetInstance()->current_test_info()->name() + ".materializr");
    ProjectHistory in;
    const bool ok = ProjectIO::save(path, doc, &h).success &&
                    ProjectIO::load(path, doc2, &in).success;
    std::remove(path.c_str());
    if (!ok) return false;
    std::map<int, TopoDS_Shape> run;
    for (const auto& [id, shape] : in.initialState) run[id] = shape;
    for (const auto& st : in.steps) {
        Operation::ReloadState rs;
        for (const auto& [id, shape] : st.changed) {
            if (run.count(id)) {
                rs.modifiedBefore.push_back({id, run[id]});
                rs.modifiedAfter.push_back({id, shape});
            } else {
                rs.created.push_back(id);
                rs.createdAfter.push_back({id, shape});
            }
            run[id] = shape;
        }
        for (int id : st.deleted) { rs.deletedBefore.push_back({id, run[id]}); run.erase(id); }
        auto op = OperationFactory::create(st.typeId);
        if (!op || !op->deserializeParams(st.params) || !op->rehydrateFromReload(rs, doc2))
            return false;
        hist2.pushExecuted(std::move(op));
    }
    return true;
}

} // namespace

// ---- The cause: undo() alone, no editStep, no execute -----------------------

TEST(ModeChangeUndo, UndoAloneRestoresTheBlockAfterTheModeWasChanged) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ASSERT_NEAR(volumeOf(s.doc, s.a), kA - kCut, 1e-3);
    ex->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(ex->undo(s.doc));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3) << "undo() left the pocket in the block";
}

// ---- Extrude, Apply Changes -------------------------------------------------

TEST(ModeChangeUndo, ExtrudeSubtractToNewBodyFillsThePocket) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(s.apply(0));
    ASSERT_EQ(s.bodies(), 3u);
    EXPECT_NEAR(volumeOf(s.doc, s.doc.getAllBodyIds().back()), kTool, 1e-3);
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
}

TEST(ModeChangeUndo, ExtrudeNewBodyToSubtractRemovesTheOldBody) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::NewBody);
    ASSERT_TRUE(ex);
    ASSERT_EQ(s.bodies(), 3u);
    ex->setMode(ExtrudeMode::Subtract);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA - kCut, 1e-3);
    EXPECT_EQ(s.bodies(), 2u) << "the body of the New Body run is still there";
}

TEST(ModeChangeUndo, ExtrudeNewBodyToUnionRemovesTheOldBody) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::NewBody);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::Union);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA + kTool - kCut, 1e-3);
    EXPECT_EQ(s.bodies(), 2u) << "the body of the New Body run is still there";
}

TEST(ModeChangeUndo, ExtrudeNewTargetLeavesBothBlocksRight) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setTargetBody(s.b);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3) << "A keeps the cut";
    EXPECT_NEAR(volumeOf(s.doc, s.b), kB - kCut, 1e-3) << "B lost its own shape";
}

TEST(ModeChangeUndo, ExtrudeThereAndBackIsTheSame) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(s.apply(0));
    ex->setMode(ExtrudeMode::Subtract);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA - kCut, 1e-3);
    EXPECT_EQ(s.bodies(), 2u);
}

// ---- Changed in the panel, Apply not pressed --------------------------------

TEST(ModeChangeUndo, UndoWithAnUnappliedModeChange) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
}

TEST(ModeChangeUndo, DisableWithAnUnappliedModeChange) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(s.hist.setStepEnabled(0, false, s.doc));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
}

TEST(ModeChangeUndo, DiffWithAnUnappliedModeChangeIsWhatRan) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);
    const OperationDiff d = ex->captureDiff();
    EXPECT_TRUE(d.created.empty());
    ASSERT_EQ(d.modifiedBefore.size(), 1u);
    EXPECT_EQ(d.modifiedBefore[0].first, s.a);
}

// ---- After a refused edit ---------------------------------------------------

// The tool does not touch C, so Intersect is refused. By then the step has already
// noted C as the block it changed. The panel puts the old settings back.
TEST(ModeChangeUndo, UndoAfterARefusedEditRestoresTheRightBlock) {
    Scene s;
    const int c = s.doc.addBody(boxAt(100, 0, 0, 10, 20, 20), "C");
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    const std::string before = ex->serializeParams();
    ex->setMode(ExtrudeMode::Intersect);
    ex->setTargetBody(c);
    ASSERT_FALSE(s.apply(0));
    ASSERT_TRUE(ex->deserializeParams(before));
    ASSERT_NEAR(volumeOf(s.doc, s.a), kA - kCut, 1e-3);
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3) << "A became a copy of C";
}

TEST(ModeChangeUndo, UndoAfterALaterStepRefusedNewBodyToSubtract) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::NewBody);
    ASSERT_TRUE(ex);
    ASSERT_NO_FATAL_FAILURE(refusedByALaterStepThenUndo(
        s, ex, [&] { ex->setMode(ExtrudeMode::Subtract); }));
    EXPECT_EQ(s.bodies(), 2u) << "Undo left the new body";
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
}

// ---- After save and open ----------------------------------------------------

TEST(ModeChangeUndo, ExtrudeSubtractToNewBodyAfterReopen) {
    Scene s;
    ASSERT_TRUE(s.extrude(ExtrudeMode::Subtract));
    Document doc2;
    History hist2;
    ASSERT_TRUE(reopen(s.doc, s.hist, doc2, hist2));
    stepAs<ExtrudeOp>(hist2, 0)->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(hist2.editStep(0, doc2, /*transactional=*/true));
    EXPECT_NEAR(volumeOf(doc2, s.a), kA, 1e-3);
    ASSERT_EQ(doc2.getAllBodyIds().size(), 3u);
    EXPECT_NEAR(volumeOf(doc2, doc2.getAllBodyIds().back()), kTool, 1e-3);
}

TEST(ModeChangeUndo, LatheSubtractToNewBodyAfterReopen) {
    Scene s;
    ASSERT_TRUE(s.lathe(RevolveMode::Subtract));
    Document doc2;
    History hist2;
    ASSERT_TRUE(reopen(s.doc, s.hist, doc2, hist2));
    stepAs<RevolveOp>(hist2, 0)->setMode(RevolveMode::NewBody);
    ASSERT_TRUE(hist2.editStep(0, doc2, /*transactional=*/true));
    EXPECT_NEAR(volumeOf(doc2, s.a), kA, 1e-3);
    EXPECT_EQ(doc2.getAllBodyIds().size(), 3u);
}

TEST(ModeChangeUndo, MirrorToKeepOriginalAfterReopen) {
    Scene s;
    ASSERT_TRUE(s.mirror(false));
    Document doc2;
    History hist2;
    ASSERT_TRUE(reopen(s.doc, s.hist, doc2, hist2));
    stepAs<MirrorOp>(hist2, 0)->setKeepOriginal(true);
    ASSERT_TRUE(hist2.editStep(0, doc2, /*transactional=*/true));
    EXPECT_NEAR(centreX(doc2, s.a), 10, 1e-6);
    EXPECT_EQ(doc2.getAllBodyIds().size(), 3u);
}

TEST(ModeChangeUndo, MirrorUndoAfterReopenWithAnUnappliedKeepOriginal) {
    Scene s;
    auto* op = s.mirror(false);
    ASSERT_TRUE(op);
    ASSERT_GT(std::abs(centreX(s.doc, s.a) - 10), 1);
    op->setKeepOriginal(true);  // no Apply
    Document doc2;
    History hist2;
    ASSERT_TRUE(reopen(s.doc, s.hist, doc2, hist2));
    ASSERT_TRUE(hist2.undo(doc2));
    EXPECT_NEAR(centreX(doc2, s.a), 10, 1e-6);
    EXPECT_EQ(doc2.getAllBodyIds().size(), 2u);
}

TEST(ModeChangeUndo, BooleanNewTargetAfterReopen) {
    Scene s;
    const int tool = s.doc.addBody(boxAt(5, 10, 0, 10, 30, 10), "Tool");
    auto op = std::make_unique<BooleanOp>();
    op->setTargetBodyId(s.a);
    op->setToolBodyId(tool);
    op->setMode(BooleanMode::Subtract);
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    Document doc2;
    History hist2;
    ASSERT_TRUE(reopen(s.doc, s.hist, doc2, hist2));
    stepAs<BooleanOp>(hist2, 0)->setTargetBodyId(s.b);
    ASSERT_TRUE(hist2.editStep(0, doc2, /*transactional=*/true));
    EXPECT_NEAR(volumeOf(doc2, s.a), kA, 1e-3);
    EXPECT_NEAR(volumeOf(doc2, s.b), kB - kCut, 1e-3);
}

TEST(ModeChangeUndo, MoveOfAnotherBodyAfterReopen) {
    Scene s;
    auto op = std::make_unique<TransformOp>();
    op->setBodyId(s.a);
    op->setType(TransformType::Translate);
    op->setTranslation(100, 0, 0);
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    Document doc2;
    History hist2;
    ASSERT_TRUE(reopen(s.doc, s.hist, doc2, hist2));
    stepAs<TransformOp>(hist2, 0)->setBodyId(s.b);
    ASSERT_TRUE(hist2.editStep(0, doc2, /*transactional=*/true));
    EXPECT_NEAR(centreX(doc2, s.a), 10, 1e-6);
    EXPECT_NEAR(volumeOf(doc2, s.b), kB, 1e-3);
}

// ---- Lathe ------------------------------------------------------------------

TEST(ModeChangeUndo, LatheSubtractToNewBodyFillsThePocket) {
    Scene s;
    auto* op = s.lathe(RevolveMode::Subtract);
    ASSERT_TRUE(op);
    ASSERT_LT(volumeOf(s.doc, s.a), kA - 100);
    op->setMode(RevolveMode::NewBody);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_EQ(s.bodies(), 3u);
}

TEST(ModeChangeUndo, LatheNewBodyToSubtractRemovesTheOldBody) {
    Scene s;
    auto* op = s.lathe(RevolveMode::NewBody);
    ASSERT_TRUE(op);
    op->setMode(RevolveMode::Subtract);
    ASSERT_TRUE(s.apply(0));
    EXPECT_LT(volumeOf(s.doc, s.a), kA - 100);
    EXPECT_EQ(s.bodies(), 2u);
}

TEST(ModeChangeUndo, LatheNewTargetLeavesBothBlocksRight) {
    Scene s;
    auto* op = s.lathe(RevolveMode::Union);
    ASSERT_TRUE(op);
    op->setTargetBody(s.b);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_GT(volumeOf(s.doc, s.b), kB + 100);
}

// ---- Mirror: volume cannot show this fault, the position can ----------------

TEST(ModeChangeUndo, MirrorInPlaceToKeepOriginalPutsTheOriginalBack) {
    Scene s;
    auto* op = s.mirror(false);
    ASSERT_TRUE(op);
    ASSERT_NEAR(centreX(s.doc, s.a), -10, 1e-6);
    op->setKeepOriginal(true);
    ASSERT_TRUE(s.apply(0));
    ASSERT_EQ(s.bodies(), 3u);
    EXPECT_NEAR(centreX(s.doc, s.a), 10, 1e-6);
    EXPECT_NEAR(centreX(s.doc, s.doc.getAllBodyIds().back()), -10, 1e-6);
}

TEST(ModeChangeUndo, MirrorKeepOriginalToInPlaceRemovesTheCopy) {
    Scene s;
    auto* op = s.mirror(true);
    ASSERT_TRUE(op);
    op->setKeepOriginal(false);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(centreX(s.doc, s.a), -10, 1e-6);
    EXPECT_EQ(s.bodies(), 2u);
}

// ---- Steps whose body id can be typed in the panel --------------------------

TEST(ModeChangeUndo, BooleanNewTargetLeavesTheOldTargetWhole) {
    Scene s;
    const int tool = s.doc.addBody(boxAt(5, 10, 0, 10, 30, 10), "Tool");
    auto op = std::make_unique<BooleanOp>();
    op->setTargetBodyId(s.a);
    op->setToolBodyId(tool);
    op->setMode(BooleanMode::Subtract);
    auto* raw = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    raw->setTargetBodyId(s.b);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_NEAR(volumeOf(s.doc, s.b), kB - kCut, 1e-3);
}

TEST(ModeChangeUndo, BooleanNewToolPutsTheOldToolBack) {
    Scene s;
    const int t1 = s.doc.addBody(boxAt(5, 10, 0, 10, 30, 10), "T1");
    const int t2 = s.doc.addBody(boxAt(0, 0, 0, 5, 5, 5), "T2");
    auto op = std::make_unique<BooleanOp>();
    op->setTargetBodyId(s.a);
    op->setToolBodyId(t1);
    op->setMode(BooleanMode::Subtract);
    auto* raw = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    raw->setToolBodyId(t2);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA - 125, 1e-3) << "cut with the wrong tool";
    ASSERT_FALSE(s.doc.getBody(t1).IsNull()) << "the first tool is lost";
    EXPECT_NEAR(volumeOf(s.doc, t1), kTool, 1e-3);
}

TEST(ModeChangeUndo, MoveOfAnotherBodyPutsTheFirstBack) {
    Scene s;
    auto op = std::make_unique<TransformOp>();
    op->setBodyId(s.a);
    op->setType(TransformType::Translate);
    op->setTranslation(100, 0, 0);
    auto* raw = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    raw->setBodyId(s.b);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(centreX(s.doc, s.a), 10, 1e-6) << "A stays moved";
    EXPECT_NEAR(volumeOf(s.doc, s.b), kB, 1e-3) << "B became a copy of A";
    EXPECT_NEAR(centreX(s.doc, s.b), 115, 1e-6);
}

TEST(ModeChangeUndo, AlignOfAnotherBodyPutsTheFirstBack) {
    Scene s;
    auto op = std::make_unique<AlignOp>();
    op->setBodyId(s.a);
    op->setSourcePoint(gp_Pnt(0, 0, 0));
    op->setTargetPoint(gp_Pnt(100, 0, 0));
    auto* raw = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    raw->setBodyId(s.b);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(centreX(s.doc, s.a), 10, 1e-6);
    EXPECT_NEAR(volumeOf(s.doc, s.b), kB, 1e-3);
    EXPECT_NEAR(centreX(s.doc, s.b), 115, 1e-6);
}

// ---- Guards: right today ----------------------------------------------------

TEST(ModeChangeUndoGuard, NewDistance) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setDistance(5);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA - kCut / 2, 1e-3);
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
}

TEST(ModeChangeUndoGuard, SubtractToUnionOnTheSameBlock) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::Union);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA + kTool - kCut, 1e-3);
    EXPECT_EQ(s.bodies(), 2u);
}

TEST(ModeChangeUndoGuard, NewBodyKeepsItsIdOnUndoAndRedo) {
    Scene s;
    ASSERT_TRUE(s.extrude(ExtrudeMode::NewBody));
    const int id = s.doc.getAllBodyIds().back();
    ASSERT_TRUE(s.hist.undo(s.doc));
    ASSERT_EQ(s.bodies(), 2u);
    ASSERT_TRUE(s.hist.redo(s.doc));
    ASSERT_EQ(s.bodies(), 3u);
    EXPECT_EQ(s.doc.getAllBodyIds().back(), id);
}

// Target 99 does not exist, so Apply is refused and the panel puts the old target back.
TEST(ModeChangeUndoGuard, UndoAfterARefusedTarget) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    const std::string before = ex->serializeParams();
    ex->setTargetBody(99);
    ASSERT_FALSE(s.apply(0));
    ASSERT_TRUE(ex->deserializeParams(before));
    ASSERT_NEAR(volumeOf(s.doc, s.a), kA - kCut, 1e-3);
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
}

// These pass today because undo() reads the settings that the panel put back. A
// record of the last run must be rolled back with the edit to keep them right.
TEST(ModeChangeUndoGuard, UndoAfterALaterStepRefusedSubtractToNewBody) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ASSERT_NO_FATAL_FAILURE(refusedByALaterStepThenUndo(
        s, ex, [&] { ex->setMode(ExtrudeMode::NewBody); }));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_EQ(s.bodies(), 2u);
}

TEST(ModeChangeUndoGuard, UndoAfterALaterStepRefusedLatheToNewBody) {
    Scene s;
    auto* op = s.lathe(RevolveMode::Subtract);
    ASSERT_TRUE(op);
    ASSERT_NO_FATAL_FAILURE(refusedByALaterStepThenUndo(
        s, op, [&] { op->setMode(RevolveMode::NewBody); }));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_EQ(s.bodies(), 2u);
}

TEST(ModeChangeUndo, UndoAfterALaterStepRefusedMirrorKeepOriginal) {
    Scene s;
    auto* op = s.mirror(false);
    ASSERT_TRUE(op);
    ASSERT_NO_FATAL_FAILURE(refusedByALaterStepThenUndo(
        s, op, [&] { op->setKeepOriginal(true); }));
    EXPECT_NEAR(centreX(s.doc, s.a), 10, 1e-6);
    EXPECT_EQ(s.bodies(), 2u);
}

// A step that failed for a time must still load from a file as a real step. The
// loader bakes a step whose saved diff names no body, and then the settings are lost.
void comesBackEditable(Scene& s, int step) {
    const Operation* op = s.hist.getStep(step);
    const OperationDiff d = op->captureDiff();
    ASSERT_EQ(d.modifiedBefore.size(), 1u);
    EXPECT_EQ(d.modifiedBefore[0].first, s.a);
    Operation::ReloadState rs;
    rs.modifiedBefore = d.modifiedBefore;
    rs.modifiedAfter.push_back({s.a, s.doc.getBody(s.a)});
    rs.deletedBefore = d.deletedBefore;
    auto again = OperationFactory::create(op->typeId());
    ASSERT_TRUE(again && again->deserializeParams(op->serializeForSave()));
    EXPECT_TRUE(again->rehydrateFromReload(rs, s.doc));
}

// Step 0 moves A by 100. Step 1 keeps only the part of A inside a box at the new
// place, so it fails while step 0 is off. It must then not write an old shape into A
// when step 0 comes on again.
void moveOffAndOn(Scene& s, std::unique_ptr<Operation> keepPart) {
    auto move = std::make_unique<TransformOp>();
    move->setBodyId(s.a);
    move->setType(TransformType::Translate);
    move->setTranslation(100, 0, 0);
    ASSERT_TRUE(s.hist.pushOperation(std::move(move), s.doc));
    ASSERT_TRUE(s.hist.pushOperation(std::move(keepPart), s.doc));
    ASSERT_NEAR(volumeOf(s.doc, s.a), kCut, 1e-3);
    ASSERT_NEAR(centreX(s.doc, s.a), 110, 1e-6);
    s.hist.setStepEnabled(0, false, s.doc);
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3) << "step 1 should have failed";
    EXPECT_NEAR(centreX(s.doc, s.a), 10, 1e-6);
    comesBackEditable(s, 1);
    s.hist.setStepEnabled(0, true, s.doc);
    EXPECT_NEAR(volumeOf(s.doc, s.a), kCut, 1e-3);
    EXPECT_NEAR(centreX(s.doc, s.a), 110, 1e-6) << "A was moved two times";
}

TEST(ModeChangeUndoGuard, ExtrudeThatFailedForATimeWritesNoOldShape) {
    Scene s;
    auto op = std::make_unique<ExtrudeOp>();
    op->setSketchSource(s.sketchRect(105, 10, 115, 40));
    op->setDistance(10);
    op->setMode(ExtrudeMode::Intersect);
    op->setTargetBody(s.a);
    ASSERT_TRUE(op->rebuildProfileFromSketch(s.doc));
    moveOffAndOn(s, std::move(op));
}

TEST(ModeChangeUndoGuard, BooleanThatFailedForATimeWritesNoOldShape) {
    Scene s;
    const int tool = s.doc.addBody(boxAt(105, 10, 0, 10, 30, 10), "Tool");
    auto op = std::make_unique<BooleanOp>();
    op->setTargetBodyId(s.a);
    op->setToolBodyId(tool);
    op->setMode(BooleanMode::Intersect);
    moveOffAndOn(s, std::move(op));
}

// ---- After the fix: edits that later steps refuse, and previews -------------

// New Body, a fillet on that body, then Subtract. The body is gone, so the fillet
// cannot run: Apply is refused and the model stays as it was. Before the fix Apply
// worked, because the old body wrongly stayed.
TEST(ModeChangeUndo, ExtrudeToSubtractIsRefusedWhenAFilletUsesItsBody) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::NewBody);
    ASSERT_TRUE(ex);
    const int made = ex->createdBodyId();
    auto fillet = std::make_unique<FilletOp>();
    fillet->setBody(made);
    TopExp_Explorer edge(s.doc.getBody(made), TopAbs_EDGE);
    fillet->setEdges({TopoDS::Edge(edge.Current())});
    fillet->setRadius(1);
    ASSERT_TRUE(s.hist.pushOperation(std::move(fillet), s.doc));
    const double rounded = volumeOf(s.doc, made);
    ASSERT_LT(rounded, kTool - 1e-3);

    ex->setMode(ExtrudeMode::Subtract);
    EXPECT_FALSE(s.apply(0));
    EXPECT_EQ(s.bodies(), 3u);
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_NEAR(volumeOf(s.doc, made), rounded, 1e-3);
}

// A live preview takes one save and restores after EVERY refused frame.
TEST(ModeChangeUndo, UndoAfterTwoRefusedPreviewFrames) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::NewBody);
    ASSERT_TRUE(ex);
    auto later = std::make_unique<LaterStep>();
    auto* raw = later.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(later), s.doc));
    const std::string before = ex->serializeParams();
    HistoryEditPreview preview;
    preview.begin(s.doc, s.hist);
    for (int frame = 0; frame < 2; ++frame) {
        SCOPED_TRACE(frame);
        // The refused frame of the loop before put `fail` back to false with
        // everything else, so set it again.
        raw->fail = true;
        ex->setMode(ExtrudeMode::Subtract);
        ASSERT_FALSE(preview.replay(0, s.doc, s.hist));
        // The refused frame restored the step as well as the model.
        ASSERT_EQ(ex->serializeParams(), before);
    }
    ASSERT_TRUE(s.hist.undo(s.doc));
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_EQ(s.bodies(), 2u) << "Undo left the new body";
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
}

// A move that carries a sketch, an edit that a later step refuses, then Undo.
TEST(ModeChangeUndoGuard, UndoAfterARefusedMoveOfAnotherBodyPutsTheSketchBack) {
    Scene s;
    const int sid = s.sketchRect(0, 0, 5, 5);
    auto op = std::make_unique<TransformOp>();
    op->setBodyId(s.a);
    op->setType(TransformType::Translate);
    op->setTranslation(100, 0, 0);
    op->addFollowSketch(sid);
    auto* raw = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    auto sketchX = [&] { return s.doc.getSketch(sid)->getPlane().Location().X(); };
    ASSERT_NEAR(sketchX(), 100, 1e-6);
    ASSERT_NO_FATAL_FAILURE(refusedByALaterStepThenUndo(
        s, raw, [&] { raw->setBodyId(s.b); }));
    EXPECT_NEAR(sketchX(), 0, 1e-6);
    EXPECT_NEAR(centreX(s.doc, s.a), 10, 1e-6);
    EXPECT_NEAR(volumeOf(s.doc, s.b), kB, 1e-3);
    EXPECT_NEAR(centreX(s.doc, s.b), 15, 1e-6);
}

// A move that is refused must leave the link between sketch and body alone: its
// undo() has nothing to put back.
TEST(ModeChangeUndoGuard, ARefusedMoveLeavesTheSketchLinked) {
    Scene s;
    const int sk = s.sketchRect(5, 10, 15, 40);
    TransformOp op;
    op.setBodyId(s.a);
    op.setType(TransformType::Rotate);
    op.setRotation(0, 0, 0, 90);
    op.addDetachSketch(sk);
    ASSERT_FALSE(op.execute(s.doc));
    op.undo(s.doc);
    EXPECT_FALSE(s.doc.getSketch(sk)->isDetachedFromBody());
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
}

TEST(ModeChangeUndo, UndoAfterAnAppliedModeChangeAndReopen) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(s.apply(0));
    Document doc2;
    History hist2;
    ASSERT_TRUE(reopen(s.doc, s.hist, doc2, hist2));
    ASSERT_EQ(doc2.getAllBodyIds().size(), 3u);
    ASSERT_TRUE(hist2.undo(doc2));
    EXPECT_EQ(doc2.getAllBodyIds().size(), 2u);
    EXPECT_NEAR(volumeOf(doc2, s.a), kA, 1e-3);
}

// ---- editStep and the breakpoint --------------------------------------------

// setBreakpoint only stores a number: the steps above it stay in the model. An edit
// must take them back before it runs them again.
TEST(EditStepBreakpoint, EditAboveTheBreakpointTakesTheOldRunBack) {
    Scene s;
    ASSERT_TRUE(s.hist.pushOperation(std::make_unique<LaterStep>(), s.doc));
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ASSERT_TRUE(s.hist.pushOperation(std::make_unique<LaterStep>(), s.doc));
    s.hist.setBreakpoint(0);
    ex->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(s.apply(1));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3) << "A keeps the pocket";
    EXPECT_EQ(s.bodies(), 3u);
    EXPECT_EQ(s.hist.currentStep(), 2) << "the step above the edited one fell out";
}

TEST(EditStepBreakpoint, EditBelowTheBreakpointKeepsTheStepsAbove) {
    Scene s;
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    auto move = std::make_unique<TransformOp>();
    move->setBodyId(s.a);
    move->setType(TransformType::Translate);
    move->setTranslation(100, 0, 0);
    ASSERT_TRUE(s.hist.pushOperation(std::move(move), s.doc));
    s.hist.setBreakpoint(0);
    ex->setDistance(5);
    ASSERT_TRUE(s.apply(0));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA - kCut / 2, 1e-3);
    EXPECT_GT(centreX(s.doc, s.a), 100) << "the move above the breakpoint is lost";
    ASSERT_TRUE(s.hist.undo(s.doc));
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_NEAR(centreX(s.doc, s.a), 10, 1e-6);
}

// ---- A drag on an earlier step, with a later change that was not applied ----

namespace {
FilletOp* filletOn(Scene& s, int body) {
    auto op = std::make_unique<FilletOp>();
    op->setBody(body);
    TopExp_Explorer edge(s.doc.getBody(body), TopAbs_EDGE);
    op->setEdges({TopoDS::Edge(edge.Current())});
    op->setRadius(1);
    auto* raw = op.get();
    return s.hist.pushOperation(std::move(op), s.doc) ? raw : nullptr;
}
bool dragFrame(Scene& s, FilletOp* fillet, double radius) {
    fillet->setRadius(radius);
    return s.hist.editStep(0, s.doc, /*transactional=*/false);
}

} // namespace

TEST(EditStepDrag, KeepsTheBodyOfAnUnappliedNewBodyExtrude) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);  // no Apply
    for (double r : {1.5, 2.0}) {
        ASSERT_TRUE(dragFrame(s, fillet, r));
        ASSERT_EQ(s.bodies(), 3u) << "the new body is gone at radius " << r;
        EXPECT_NEAR(volumeOf(s.doc, ex->createdBodyId()), kTool, 1e-3);
        EXPECT_GT(volumeOf(s.doc, s.a), kA - 100);
    }
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_EQ(s.bodies(), 2u);
}

TEST(EditStepDrag, KeepsTheCopyOfAnUnappliedKeepOriginalMirror) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    auto* mirror = s.mirror(false);
    ASSERT_TRUE(mirror);
    mirror->setKeepOriginal(true);  // no Apply
    ASSERT_TRUE(dragFrame(s, fillet, 1.5));
    EXPECT_EQ(s.bodies(), 3u) << "the mirrored copy is gone";
    EXPECT_GT(centreX(s.doc, s.a), 0);
}

// Frame 1 works, a later step refuses frame 2 and the preview puts everything back,
// then frame 3 works.
TEST(EditStepDrag, KeepsTheNewBodyAfterARefusedFrame) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    auto later = std::make_unique<LaterStep>();
    auto* raw = later.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(later), s.doc));
    ex->setMode(ExtrudeMode::NewBody);  // no Apply
    HistoryEditPreview preview;
    preview.begin(s.doc, s.hist);
    auto frame = [&](double r) {
        fillet->setRadius(r);
        return preview.replay(0, s.doc, s.hist);
    };
    ASSERT_TRUE(frame(1.5));
    raw->fail = true;
    ASSERT_FALSE(frame(2.0));
    ASSERT_EQ(s.bodies(), 2u);
    raw->fail = false;
    ASSERT_TRUE(frame(1.5));
    EXPECT_EQ(s.bodies(), 3u) << "the new body is gone";
}

// A step that failed for a time stays in the applied range, but it is not in the
// model. When a drag brings it back, its body stays.
TEST(EditStepDrag, KeepsTheBodyOfAStepThatComesBack) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    struct Maker : LaterStep {
        int made = -1;
        bool there = false;
        bool execute(Document& doc) override {
            there = false;
            if (fail) return false;
            made = doc.addBody(boxAt(200, 0, 0, 1, 1, 1), "Made");
            return there = true;
        }
        bool undo(Document& doc) override {
            if (there) doc.removeBody(made);
            there = false;
            return true;
        }
        OperationDiff captureDiff() const override {
            OperationDiff d;
            if (there) d.created.push_back(made);
            return d;
        }
        // Derived from another mock: the inherited pair would slice this off.
        std::unique_ptr<Operation> clone() const override {
            return std::make_unique<Maker>(*this);
        }
        void copyFrom(const Operation& other) override {
            *this = static_cast<const Maker&>(other);
        }
    };
    auto op = std::make_unique<Maker>();
    auto* raw = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    raw->fail = true;
    s.hist.setStepEnabled(0, false, s.doc);
    s.hist.setStepEnabled(0, true, s.doc);
    ASSERT_EQ(s.bodies(), 2u);
    raw->fail = false;
    ASSERT_TRUE(dragFrame(s, fillet, 1.5));
    EXPECT_EQ(s.bodies(), 3u) << "the body of the step that came back is gone";
}

// The boolean used up T1. With T2 chosen and not applied, a drag gives T1 back. No
// step made T1, so nothing could bring it back if the cleanup removed it.
TEST(EditStepDrag, KeepsTheToolThatAnUnappliedBooleanGivesBack) {
    Scene s;
    const int t1 = s.doc.addBody(boxAt(5, 10, 0, 10, 30, 10), "T1");
    const int t2 = s.doc.addBody(boxAt(15, 15, 15, 10, 10, 10), "T2");
    auto* fillet = filletOn(s, s.b);
    ASSERT_TRUE(fillet);
    auto op = std::make_unique<BooleanOp>();
    op->setTargetBodyId(s.a);
    op->setToolBodyId(t1);
    op->setMode(BooleanMode::Subtract);
    auto* raw = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    raw->setToolBodyId(t2);  // no Apply
    ASSERT_TRUE(dragFrame(s, fillet, 1.5));
    EXPECT_FALSE(s.doc.getBody(t1).IsNull()) << "the first tool is lost";
    EXPECT_EQ(s.bodies(), 3u);
}

// The first tool was made by a push/pull that also changes A. Its body is not in the
// model, but its record is not damaged: the Boolean used the body.
TEST(EditStepDrag, KeepsAPushPullBodyThatAnUnappliedBooleanGivesBack) {
    Scene s;
    const int t2 = s.doc.addBody(boxAt(15, 15, 15, 10, 10, 10), "T2");
    auto* fillet = filletOn(s, s.b);
    ASSERT_TRUE(fillet);
    const int onA = s.sketchRect(5, 5, 15, 15), away = s.sketchRect(100, 0, 110, 10);
    auto pp = std::make_unique<PushPullOp>();
    pp->setTargets({PushPullOp::Target{TopoDS_Face(), s.a}, PushPullOp::Target{TopoDS_Face(), -1}});
    pp->setSketchSource(0, onA, 0);
    pp->setSketchSource(1, away, 0);
    pp->setDistance(30);
    ASSERT_TRUE(pp->rebuildProfileFromSketch(s.doc, onA));
    ASSERT_TRUE(pp->rebuildProfileFromSketch(s.doc, away));
    auto* rawPp = pp.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(pp), s.doc));
    ASSERT_EQ(rawPp->captureDiff().modifiedBefore.size(), 1u);
    ASSERT_EQ(rawPp->captureDiff().created.size(), 1u);
    const int made = rawPp->captureDiff().created[0];
    auto op = std::make_unique<BooleanOp>();
    op->setTargetBodyId(s.a);
    op->setToolBodyId(made);
    op->setMode(BooleanMode::Union);
    auto* raw = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    raw->setToolBodyId(t2);  // no Apply
    for (double r : {1.5, 1.8}) {
        ASSERT_TRUE(dragFrame(s, fillet, r));
        ASSERT_EQ(rawPp->captureDiff().created.size(), 1u);
        const std::vector<int> ids = s.doc.getAllBodyIds();
        EXPECT_NE(std::find(ids.begin(), ids.end(), rawPp->captureDiff().created[0]), ids.end())
            << "the push/pull body is lost at " << r;
        EXPECT_EQ(s.bodies(), 3u);
    }
}

// The case the cleanup was written for: an old file in which a push/pull lost the
// record of its body, but still names the block it changed. The body is in the model,
// and each replay makes it a second time.
static Operation* damagedPushPull(Scene& s) {
    const TopoDS_Shape before = s.doc.getBody(s.a);
    const int onA = s.sketchRect(5, 5, 15, 15), away = s.sketchRect(100, 0, 110, 10);
    auto make = [&] {
        auto op = std::make_unique<PushPullOp>();
        op->setTargets({PushPullOp::Target{TopoDS_Face(), s.a}, PushPullOp::Target{TopoDS_Face(), -1}});
        op->setSketchSource(0, onA, 0);
        op->setSketchSource(1, away, 0);
        op->setDistance(30);
        return op;
    };
    auto first = make();
    if (!first->rebuildProfileFromSketch(s.doc, onA) ||
        !first->rebuildProfileFromSketch(s.doc, away) || !first->execute(s.doc) || s.bodies() != 3)
        return nullptr;
    Operation::ReloadState rs;  // names A, not the new body
    rs.modifiedBefore.push_back({s.a, before});
    rs.modifiedAfter.push_back({s.a, s.doc.getBody(s.a)});
    // As the loader does it: from the text in the file, here without the "o" key
    // that names the body of each target (older versions did not write it).
    const std::string text = make()->serializeParams();
    auto damaged = OperationFactory::create("pushpull");
    if (text.find(";o") != std::string::npos || !damaged || !damaged->deserializeParams(text) ||
        !damaged->rehydrateFromReload(rs, s.doc))
        return nullptr;
    auto* raw = damaged.get();
    s.hist.pushExecuted(std::move(damaged), s.doc);
    return raw;
}

TEST(EditStepDragGuard, StillRemovesTheSecondBodyOfADamagedPushPull) {
    Scene s;
    auto* fillet = filletOn(s, s.b);
    ASSERT_TRUE(fillet);
    auto* raw = damagedPushPull(s);
    ASSERT_TRUE(raw);
    size_t want = 3;
    for (double r : {1.5, 2.0, 2.5}) {
        EXPECT_EQ(raw->serializeParams(), raw->lastGoodParams()) << "looks like a waiting change";
        ASSERT_TRUE(dragFrame(s, fillet, r));
        EXPECT_EQ(s.bodies(), want) << "a second copy of the body at radius " << r;
        // A body the user adds between two drags must not get the id that the
        // damaged step still names.
        const int mine = s.doc.addBody(boxAt(300, 0, 0, 1, 1, 1), "Mine");
        for (int id : raw->captureDiff().created) EXPECT_NE(id, mine);
        ++want;
    }
}

// Good frame, two refused frames, good frame. What the step knows of its last run
// must come back complete each time.
static LaterStep* pushLater(Scene& s) {
    auto op = std::make_unique<LaterStep>();
    auto* raw = op.get();
    return s.hist.pushOperation(std::move(op), s.doc) ? raw : nullptr;
}
template <class Check>
static void dragWithTwoRefusals(Scene& s, FilletOp* fillet, LaterStep* refuser, Check afterRefusal) {
    ASSERT_TRUE(refuser);
    HistoryEditPreview preview;
    preview.begin(s.doc, s.hist);
    auto frame = [&](double r) {
        fillet->setRadius(r);
        return preview.replay(0, s.doc, s.hist);
    };
    ASSERT_TRUE(frame(1.5));
    for (int i = 0; i < 2; ++i) {
        // A refused frame puts all steps back, this one too - set it again.
        refuser->fail = true;
        ASSERT_FALSE(frame(2.0));
        afterRefusal(i);
    }
    refuser->fail = false;
    ASSERT_TRUE(frame(1.5));
}

// The step that refuses is below the push/pull (which then does not run again in that
// frame) or above it (which then has run).
TEST(EditStepDrag, ADamagedPushPullIsStillKnownAfterRefusedFrames) {
    for (bool below : {true, false}) {
        SCOPED_TRACE(below ? "refused below the push/pull" : "refused above the push/pull");
        Scene s;
        auto* fillet = filletOn(s, s.b);
        ASSERT_TRUE(fillet);
        LaterStep* refuser = below ? pushLater(s) : nullptr;
        auto* raw = damagedPushPull(s);
        ASSERT_TRUE(raw);
        if (!below) refuser = pushLater(s);
        ASSERT_NO_FATAL_FAILURE(dragWithTwoRefusals(s, fillet, refuser, [&](int i) {
            EXPECT_EQ(raw->serializeParams(), raw->lastGoodParams())
                << "looks like a waiting change after refusal " << i;
            EXPECT_EQ(raw->captureDiff().modifiedBefore.size(), 1u)
                << "the record is gone after refusal " << i;
        }));
        EXPECT_EQ(s.bodies(), 3u) << "a second copy of the body";
    }
}

// The same step type with a change that waits: the cut goes the other way, misses A
// and makes a body. It is not damaged, so the body stays.
static bool cutWithAWaitingChange(Scene& s) {
    const int sk = s.sketchRect(5, 5, 15, 15);
    auto op = std::make_unique<PushPullOp>();
    op->setTargets({PushPullOp::Target{TopoDS_Face(), -1}});
    op->setSketchSource(0, sk, 0);
    op->setDistance(10);
    op->setCutIntersecting(true);
    auto* raw = op.get();
    if (!op->rebuildProfileFromSketch(s.doc, sk) || !s.hist.pushOperation(std::move(op), s.doc) ||
        s.bodies() != 2 || std::abs(volumeOf(s.doc, s.a) - (kA - 1000)) > 1e-3)
        return false;
    raw->setDistance(-10);  // no Apply
    return true;
}

TEST(EditStepDrag, KeepsTheBodyOfAnUnappliedPushPullChange) {
    Scene s;
    auto* fillet = filletOn(s, s.b);
    ASSERT_TRUE(fillet);
    ASSERT_TRUE(cutWithAWaitingChange(s));
    ASSERT_TRUE(dragFrame(s, fillet, 1.5));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_EQ(s.bodies(), 3u) << "the new body is gone";
}

TEST(EditStepDrag, KeepsTheBodyOfAnUnappliedPushPullChangeAfterRefusedFrames) {
    Scene s;
    auto* fillet = filletOn(s, s.b);
    ASSERT_TRUE(fillet);
    ASSERT_TRUE(cutWithAWaitingChange(s));
    ASSERT_NO_FATAL_FAILURE(dragWithTwoRefusals(s, fillet, pushLater(s), [](int) {}));
    EXPECT_NEAR(volumeOf(s.doc, s.a), kA, 1e-3);
    EXPECT_EQ(s.bodies(), 3u) << "the new body is gone";
}

// Both faults together: a drag below the breakpoint, a waiting change above it.
TEST(EditStepDrag, KeepsTheNewBodyWithABreakpointSet) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    s.hist.setBreakpoint(0);
    ex->setMode(ExtrudeMode::NewBody);  // no Apply
    for (double r : {1.5, 2.0}) {
        ASSERT_TRUE(dragFrame(s, fillet, r));
        ASSERT_EQ(s.bodies(), 3u) << "at radius " << r;
        EXPECT_NEAR(volumeOf(s.doc, ex->createdBodyId()), kTool, 1e-3);
        EXPECT_GT(volumeOf(s.doc, s.a), kA - 100) << "A keeps the pocket";
    }
    EXPECT_EQ(s.hist.getBreakpoint(), 0);
}

// ---- Cancel of a drag ---------------------------------------------------------
//
// These use the controller of the app: click the fillet, drag its arrow, Cancel.
// Cancel puts the model back as it was before the drag. A change that waits in the
// History panel is not in the model, and it keeps waiting.

namespace {
struct Drag : EdgeOpController {
    Scene& s;
    SelectionManager selection;
    IopContext ctx{s.doc, s.hist, selection, [] {}};
    explicit Drag(Scene& scene) : s(scene) {}
    bool begin(int step, int body) { return beginEdgeOpEdit(ctx, step, body); }
    // Pulls the arrow out until the value is `size`. The camera looks along the edge.
    void to(double size) {
        Bnd_Box bb;
        BRepBndLib::Add(edgeStepBefore(), bb);
        const gp_Pnt lo = bb.CornerMin(), hi = bb.CornerMax();
        const glm::vec3 c((lo.X() + hi.X()) / 2, (lo.Y() + hi.Y()) / 2, (lo.Z() + hi.Z()) / 2);
        glm::vec3 out = mid() - c, along(0.0f);
        for (int i = 0; i < 3; ++i)
            if (std::abs(out[i]) < 1e-3f) { out[i] = 0; along[i] = 1; }
        IopViewport vp;
        vp.toScreen = [](const glm::vec3&, glm::vec2& p) { p = {0, 0}; return true; };
        vp.camPos = mid() - along * 100.0f;
        vp.camTarget = mid();
        vp.rayDir = along;
        vp.rayOrigin = vp.camPos + glm::normalize(out) * (float)size;
        vp.clicked = vp.down = vp.dragging = true;
        onViewportInput(vp, ctx);
        vp.clicked = vp.down = vp.dragging = false;
        onViewportInput(vp, ctx);
    }
    TopoDS_Shape edgeStepBefore() const {
        const Operation* op = s.hist.getStep(0);
        if (auto* f = dynamic_cast<const FilletOp*>(op)) return f->getPreviousShape();
        return dynamic_cast<const ChamferOp*>(op)->getPreviousShape();
    }
};

// All that the user can see of the model.
struct Look {
    std::map<int, std::pair<double, double>> bodies;  // volume, centre X
    std::map<int, std::pair<double, double>> sketches;
    std::map<int, double> planes;
    std::map<int, size_t> photos;  // plane id, bytes
    std::vector<int> axes;
    std::map<int, std::vector<std::vector<int>>> faceIds;
    int step = -1, failed = -1;
    explicit Look(const Scene& s) : step(s.hist.currentStep()), failed(s.hist.lastReplayFailure()) {
        auto mm = [](double v) { return std::round(v * 1e4) / 1e4 + 0.0; };
        for (int id : s.doc.getAllBodyIds()) {
            bodies[id] = {mm(volumeOf(s.doc, id)), mm(centreX(s.doc, id))};
            if (auto* ids = s.doc.bodyFaceIds(id))
                for (const auto& f : *ids) faceIds[id].push_back(f.ids);
        }
        for (int id : s.doc.getAllSketchIds()) {
            const gp_Pnt o = s.doc.getSketch(id)->getPlane().Location();
            sketches[id] = {mm(o.X()), mm(o.Z())};
        }
        for (int id : s.doc.getAllPlaneIds()) {
            planes[id] = mm(s.doc.getPlane(id)->plane.Location().Z());
            if (auto* photo = s.doc.getRefImage(id)) photos[id] = photo->fileBytes.size();
        }
        axes = s.doc.getAllAxisIds();
    }
};
void expectSame(const Look& now, const Look& before) {
    EXPECT_EQ(now.bodies, before.bodies);
    EXPECT_EQ(now.sketches, before.sketches);
    EXPECT_EQ(now.planes, before.planes);
    EXPECT_EQ(now.photos, before.photos);
    EXPECT_EQ(now.axes, before.axes);
    EXPECT_EQ(now.faceIds, before.faceIds);
    EXPECT_EQ(now.step, before.step);
    EXPECT_EQ(now.failed, before.failed);
}
// A hollow A, open on the side x = 20.
bool shellOnA(Scene& s) {
    auto op = std::make_unique<ShellOp>();
    op->setBody(s.a);
    op->setThickness(0.5);
    for (TopExp_Explorer f(s.doc.getBody(s.a), TopAbs_FACE); f.More(); f.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(f.Current(), g);
        if (std::abs(g.CentreOfMass().X() - 20) < 1e-6) op->addFaceToRemove(TopoDS::Face(f.Current()));
    }
    return s.hist.pushOperation(std::move(op), s.doc);
}
// The settings of every step, as the panel shows them.
std::vector<std::string> settingsOf(const Scene& s) {
    std::vector<std::string> all;
    for (const auto& op : s.hist.operations()) all.push_back(op->serializeParams());
    return all;
}
// A face id is of use only if its face is in the body.
void expectFaceIdsNameRealFaces(const Scene& s) {
    for (int id : s.doc.getAllBodyIds()) {
        auto* ids = s.doc.bodyFaceIds(id);
        if (!ids) continue;
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(s.doc.getBody(id), TopAbs_FACE, faces);
        for (const auto& f : *ids)
            EXPECT_TRUE(faces.Contains(f.face)) << "body " << id << " does not have a named face";
    }
}
void dragAndCancel(Scene& s, double size = 3) {
    const Look before(s);
    const auto settings = settingsOf(s);
    Drag drag(s);
    ASSERT_TRUE(drag.begin(0, s.a));
    drag.to(size);
    drag.cancel(drag.ctx);
    expectSame(Look(s), before);
    EXPECT_EQ(settingsOf(s), settings);
    expectFaceIdsNameRealFaces(s);
}
} // namespace

TEST(EditStepDragCancel, TheDragReallyChangesTheModel) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    const double before = volumeOf(s.doc, s.a);
    Drag drag(s);
    ASSERT_TRUE(drag.begin(0, s.a));
    drag.to(3);
    EXPECT_NEAR(fillet->getRadius(), 3, 1e-6);
    EXPECT_LT(volumeOf(s.doc, s.a), before - 1);
    drag.cancel(drag.ctx);
    EXPECT_NEAR(volumeOf(s.doc, s.a), before, 1e-3);
}

TEST(EditStepDragCancel, AnUnappliedNewBodyExtrudeKeepsWaiting) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    const Look applied(s);
    ex->setMode(ExtrudeMode::NewBody);  // no Apply
    for (int i = 0; i < 2; ++i) {
        SCOPED_TRACE(i);
        ASSERT_NO_FATAL_FAILURE(dragAndCancel(s));
        EXPECT_EQ(ex->getMode(), ExtrudeMode::NewBody) << "the waiting change is gone";
        EXPECT_EQ(fillet->getRadius(), 1);
    }
    // Undo and redo of the step, and then Apply, still work.
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_EQ(s.bodies(), 2u);
    EXPECT_GT(volumeOf(s.doc, s.a), kA - 100) << "undo left the pocket";
    ex->setMode(ExtrudeMode::Subtract);
    ASSERT_TRUE(s.hist.redo(s.doc));
    expectSame(Look(s), applied);
    ex->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(s.apply(1));
    EXPECT_EQ(s.bodies(), 3u);
}

// Click the fillet and press Cancel at once. The click alone rebuilds the model.
TEST(EditStepDragCancel, CancelWithoutADrag) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);  // no Apply
    const Look before(s);
    Drag drag(s);
    ASSERT_TRUE(drag.begin(0, s.a));
    drag.cancel(drag.ctx);
    expectSame(Look(s), before);
}

// A drag to zero and Confirm means the same as Cancel.
TEST(EditStepDragCancel, ConfirmAtZeroIsACancel) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    ex->setMode(ExtrudeMode::NewBody);  // no Apply
    const Look before(s);
    Drag drag(s);
    ASSERT_TRUE(drag.begin(0, s.a));
    drag.to(3);
    drag.to(-1);
    drag.commit(drag.ctx);
    expectSame(Look(s), before);
    EXPECT_EQ(ex->getMode(), ExtrudeMode::NewBody);
}

// A step list that changes under a session makes its save unusable: restore
// refuses and changes nothing - not even the steps it would have restored.
TEST(EditStepDragCancel, AChangedStepListMakesRestoreRefuse) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    ASSERT_TRUE(s.extrude(ExtrudeMode::Subtract));
    HistoryEditPreview preview;
    preview.begin(s.doc, s.hist);
    fillet->setRadius(2);
    ASSERT_TRUE(preview.replay(0, s.doc, s.hist));  // one good frame moves the model
    ASSERT_TRUE(s.hist.removeStep(1, s.doc));       // the list changes under the drag
    const Look afterRemove(s);
    const auto settingsAfterRemove = settingsOf(s);
    EXPECT_FALSE(preview.restore(s.doc, s.hist));
    expectSame(Look(s), afterRemove);
    EXPECT_EQ(settingsOf(s), settingsAfterRemove);
    EXPECT_EQ(fillet->getRadius(), 2) << "restore touched a step it must not touch";
}

TEST(EditStepDragCancel, AfterARefusedFrame) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    auto* refuser = pushLater(s);
    ex->setMode(ExtrudeMode::NewBody);  // no Apply
    const Look before(s);
    Drag drag(s);
    ASSERT_TRUE(drag.begin(0, s.a));
    drag.to(2);
    refuser->fail = true;
    drag.to(3);
    refuser->fail = false;
    drag.cancel(drag.ctx);
    expectSame(Look(s), before);
}

// The radius typed in the panel for the dragged fillet itself also waits.
TEST(EditStepDragCancel, AWaitingRadiusOfTheDraggedFillet) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    fillet->setRadius(2.123456789);  // no Apply
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s));
    EXPECT_EQ(fillet->getRadius(), 2.123456789);
}

TEST(EditStepDragCancel, AWaitingDistanceOfTheDraggedChamfer) {
    Scene s;
    auto op = std::make_unique<ChamferOp>();
    op->setBody(s.a);
    TopExp_Explorer edge(s.doc.getBody(s.a), TopAbs_EDGE);
    op->setEdges({TopoDS::Edge(edge.Current())});
    op->setDistance(1);
    auto* chamfer = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    chamfer->setDistance(1.5);
    chamfer->setDistance2(2.5);  // no Apply
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s));
    EXPECT_EQ(chamfer->getDistance(), 1.5);
    EXPECT_EQ(chamfer->getDistance2(), 2.5);
}

TEST(EditStepDragCancel, AWaitingMoveLeavesTheSketchInPlace) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    ASSERT_TRUE(s.extrude(ExtrudeMode::Subtract));
    const int onA = s.sketchRect(0, 0, 5, 5);
    s.doc.getSketch(onA)->setSourceBody(s.a);
    auto op = std::make_unique<TransformOp>();
    op->setBodyId(s.a);
    op->setType(TransformType::Translate);
    op->setTranslation(5, 0, 0);
    op->addFollowSketch(onA);
    auto* move = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    ASSERT_NEAR(s.doc.getSketch(onA)->getPlane().Location().X(), 5, 1e-6);
    move->setTranslation(50, 0, 0);  // no Apply
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s));
}

TEST(EditStepDragCancel, AWaitingOffsetOfAPlane) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    auto op = std::make_unique<ConstructionPlaneOp>();
    op->setType(PlaneCreationType::OffsetFromPlane);
    op->setBasePlane(gp_Pln(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)));
    op->setOffset(10);
    auto* plane = op.get();
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    plane->setOffset(25);  // no Apply
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s));
}

// A step above the waiting change must know the block as it is in the model.
TEST(EditStepDragCancel, UndoOfAShellAboveTheWaitingChange) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    auto* ex = s.extrude(ExtrudeMode::Subtract);
    ASSERT_TRUE(ex);
    const Look beforeShell(s);
    ASSERT_TRUE(shellOnA(s));
    ASSERT_LT(volumeOf(s.doc, s.a), kA / 2);
    ex->setMode(ExtrudeMode::NewBody);  // no Apply
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s, 1.5));
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_EQ(Look(s).bodies, beforeShell.bodies);
}

// The refused frame stops below these steps, so the frame took their results away.
TEST(EditStepDragCancel, ARefusedLastFrameGivesBackWhatTheStepsAboveMade) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    auto* refuser = pushLater(s);
    ASSERT_TRUE(refuser);
    ASSERT_TRUE(s.hist.pushOperation(std::make_unique<ConstructionAxisOp>(), s.doc));
    auto planeOp = std::make_unique<ConstructionPlaneOp>();
    planeOp->setType(PlaneCreationType::OffsetFromPlane);
    planeOp->setBasePlane(gp_Pln(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)));
    planeOp->setOffset(10);
    ASSERT_TRUE(s.hist.pushOperation(std::move(planeOp), s.doc));
    RefImageEntry photo;
    photo.fileBytes = {1, 2, 3};
    s.doc.setRefImage(s.doc.getAllPlaneIds().at(0), photo);
    const int first = s.sketchRect(0, 0, 5, 5), second = s.sketchRect(0, 0, 7, 7);
    auto dup = std::make_unique<DuplicateSketchOp>();
    dup->setCopy(std::make_shared<Sketch>(*s.doc.getSketch(first)), first, "Copy");
    ASSERT_TRUE(s.hist.pushOperation(std::move(dup), s.doc));
    auto del = std::make_unique<DeleteSketchOp>();
    del->setSketchId(second);
    ASSERT_TRUE(s.hist.pushOperation(std::move(del), s.doc));
    ASSERT_EQ(s.doc.getAllSketchIds().size(), 2u);

    const Look before(s);
    const auto settings = settingsOf(s);
    Drag drag(s);
    ASSERT_TRUE(drag.begin(0, s.a));
    refuser->fail = true;
    drag.to(3);
    drag.cancel(drag.ctx);
    refuser->fail = false;
    expectSame(Look(s), before);
    EXPECT_EQ(settingsOf(s), settings);
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_TRUE(s.doc.getSketch(second)) << "undo did not give the deleted sketch back";
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_EQ(s.doc.getAllSketchIds(), (std::vector<int>{first, second}));
}

TEST(EditStepDragCancel, UndoOfADeletedSketchAndItsBody) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    const int sid = s.sketchRect(0, 0, 5, 5);
    const Look beforeDelete(s);
    auto del = std::make_unique<DeleteSketchOp>();
    del->setSketchId(sid);
    del->addBodyDelete(s.b);
    ASSERT_TRUE(s.hist.pushOperation(std::move(del), s.doc));
    ASSERT_EQ(s.bodies(), 1u);
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s));
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_EQ(Look(s).bodies, beforeDelete.bodies);
    EXPECT_EQ(Look(s).sketches, beforeDelete.sketches);
}

// The steps hold pointers to the sketch objects, so the same objects must come back,
// with their old contents, also when the drag took one out or put another in.
TEST(EditStepDragCancel, TheSameSketchObjectsComeBack) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    const int out = s.sketchRect(0, 0, 5, 5), swapped = s.sketchRect(0, 0, 7, 7);
    const auto outObj = s.doc.getSketch(out), swappedObj = s.doc.getSketch(swapped);
    const gp_Pln moved(gp_Pnt(99, 0, 0), gp_Dir(0, 0, 1));
    const Look before(s);
    HistoryEditPreview preview;
    preview.begin(s.doc, s.hist);
    outObj->setPlane(moved);
    s.doc.removeSketch(out);
    swappedObj->setPlane(moved);
    s.doc.putSketch(swapped, std::make_shared<Sketch>());
    ASSERT_TRUE(preview.restore(s.doc, s.hist));
    expectSame(Look(s), before);
    EXPECT_EQ(s.doc.getSketch(out), outObj);
    EXPECT_EQ(s.doc.getSketch(swapped), swappedObj);
}

// The screen must follow when Cancel puts an old colour back on another body.
TEST(EditStepDragCancel, MarksABodyWhoseColourWentBack) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    const glm::vec3 old = s.doc.getBodyColor(s.b);
    std::vector<int> marked;
    Drag drag(s);
    drag.ctx.markBodyDirty = [&](int id) { marked.push_back(id); };
    ASSERT_TRUE(drag.begin(0, s.a));
    s.doc.setBodyColor(s.b, glm::vec3(1, 0, 0));
    marked.clear();
    drag.cancel(drag.ctx);
    EXPECT_EQ(s.doc.getBodyColor(s.b), old);
    EXPECT_EQ(std::count(marked.begin(), marked.end(), s.b), 1);
}

// Another part of the app adds a step during the drag, and then a step refuses a
// frame. The copies do not fit the new list, but the model must not stay half built.
TEST(EditStepDragCancel, ARefusedFrameAfterAnAddedStepKeepsTheModelWhole) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    ASSERT_TRUE(s.extrude(ExtrudeMode::Subtract));
    auto* refuser = pushLater(s);
    Drag drag(s);
    ASSERT_TRUE(drag.begin(0, s.a));
    ASSERT_TRUE(s.mirror(true));
    const double a = volumeOf(s.doc, s.a);
    const size_t bodies = s.bodies();
    const int current = s.hist.currentStep();
    refuser->fail = true;
    drag.to(3);
    EXPECT_NEAR(volumeOf(s.doc, s.a), a, 1e-6);
    EXPECT_EQ(s.bodies(), bodies);
    EXPECT_EQ(s.hist.currentStep(), current);
    EXPECT_NEAR(stepAs<FilletOp>(s.hist, 0)->getRadius(), 1, 1e-6);
}

// A thread re-cut that a frame started must not land after the model went back.
TEST(EditStepDragCancel, StopsAThreadRecutThatTheDragStarted) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    auto* refuser = pushLater(s);
    int stops = 0;
    Drag drag(s);
    drag.ctx.dropThreadRecuts = [&] { ++stops; };
    ASSERT_TRUE(drag.begin(0, s.a));
    drag.to(2);
    EXPECT_EQ(stops, 0) << "a good frame must keep its re-cut";
    refuser->fail = true;
    drag.to(3);
    EXPECT_GT(stops, 0) << "a refused frame puts the model back too";
    stops = 0;
    drag.cancel(drag.ctx);
    EXPECT_EQ(stops, 1);
}

// Confirm that a later step refuses leaves the waiting radius as it was typed.
TEST(EditStepDragCancel, ARefusedConfirmKeepsTheWaitingRadius) {
    Scene s;
    auto* fillet = filletOn(s, s.a);
    ASSERT_TRUE(fillet);
    // A move gives every face a new place: the step must keep the faces it made.
    auto move = std::make_unique<TransformOp>();
    move->setBodyId(s.a);
    move->setType(TransformType::Translate);
    move->setTranslation(5, 0, 0);
    ASSERT_TRUE(s.hist.pushOperation(std::move(move), s.doc));
    auto* refuser = pushLater(s);
    fillet->setRadius(2.123456789);  // no Apply
    const Look before(s);
    const auto settings = settingsOf(s);
    Drag drag(s);
    ASSERT_TRUE(drag.begin(0, s.a));
    drag.to(3);
    refuser->fail = true;
    drag.commit(drag.ctx);
    refuser->fail = false;
    expectSame(Look(s), before);
    EXPECT_EQ(settingsOf(s), settings);
    EXPECT_EQ(fillet->getRadius(), 2.123456789);
}

// ---- Cancel with nothing waiting in the panel ---------------------------------

TEST(EditStepDragCancelGuard, UndoOfAShell) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    const Look beforeShell(s);
    ASSERT_TRUE(shellOnA(s));
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s, 1.5));
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_EQ(Look(s).bodies, beforeShell.bodies);
}

TEST(EditStepDragCancelGuard, AnUndoneStepStaysUndone) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    ASSERT_TRUE(s.extrude(ExtrudeMode::Subtract));
    const Look applied(s);
    ASSERT_TRUE(s.hist.undo(s.doc));
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s));
    ASSERT_TRUE(s.hist.canRedo());
    ASSERT_TRUE(s.hist.redo(s.doc));
    expectSame(Look(s), applied);
}

// The solver keeps the shape of a mated body from before the mate moved it.
TEST(EditStepDragCancelGuard, AMatedBodyKeepsItsFilletAtTheNextStep) {
    Scene s;
    ASSERT_TRUE(filletOn(s, s.a));
    s.doc.setGroundedBody(s.b);
    Mate m{};
    m.type = MateType::Fasten;
    m.bodyA = s.b;
    m.bodyB = s.a;
    m.offset = 100;
    s.doc.addMate(m);
    ASSERT_TRUE(pushLater(s));
    ASSERT_NEAR(centreX(s.doc, s.a), 110, 0.5);
    ASSERT_NO_FATAL_FAILURE(dragAndCancel(s));
    const Look before(s);
    ASSERT_TRUE(pushLater(s));
    EXPECT_EQ(Look(s).bodies, before.bodies);
}

// ---- Two refused frames in one drag -------------------------------------------

TEST(EditStepDrag, UndoOfAPatternAfterTwoRefusedFrames) {
    Scene s;
    auto* fillet = filletOn(s, s.b);
    ASSERT_TRUE(fillet);
    auto* refuser = pushLater(s);
    auto op = std::make_unique<PatternOp>();
    op->setBody(s.a);
    op->setType(PatternType::Linear);
    op->setCount(3);
    op->setLinearSpacing(50, 0, 0);
    ASSERT_TRUE(s.hist.pushOperation(std::move(op), s.doc));
    ASSERT_EQ(s.bodies(), 4u);
    HistoryEditPreview preview;
    preview.begin(s.doc, s.hist);
    for (int i = 0; i < 2; ++i) {
        refuser->fail = true;  // a refused frame puts all steps back, this one too
        fillet->setRadius(2);
        ASSERT_FALSE(preview.replay(0, s.doc, s.hist));
    }
    ASSERT_EQ(s.bodies(), 4u);
    ASSERT_TRUE(s.hist.undo(s.doc));
    EXPECT_EQ(s.bodies(), 2u) << "the pattern does not know its copies";
}

// Four steps; step 2 fails when step 0 is edited, so 2 and 3 wait above the tip.
static void twoStepsAndTwoThatWait(Scene& s) {
    for (int i = 0; i < 4; ++i)
        ASSERT_TRUE(s.hist.pushOperation(std::make_unique<LaterStep>(), s.doc));
    stepAs<LaterStep>(s.hist, 2)->fail = true;
    ASSERT_FALSE(s.hist.editStep(0, s.doc, /*transactional=*/false));
    ASSERT_EQ(s.hist.lastReplayFailure(), 2);
}

TEST(EditStepBreakpoint, TheFailedStepIsStillNamedAfterADelete) {
    {
        Scene s;
        ASSERT_NO_FATAL_FAILURE(twoStepsAndTwoThatWait(s));
        ASSERT_TRUE(s.hist.removeStep(3, s.doc));  // above it
        EXPECT_EQ(s.hist.lastReplayFailure(), 2);
        ASSERT_TRUE(s.hist.removeStep(2, s.doc));  // the failed step, now the last
        EXPECT_EQ(s.hist.lastReplayFailure(), -1) << "names a step that is gone";
    }
    Scene s;
    ASSERT_NO_FATAL_FAILURE(twoStepsAndTwoThatWait(s));
    ASSERT_TRUE(s.hist.removeStep(0, s.doc));  // below it
    EXPECT_EQ(s.hist.lastReplayFailure(), 1) << "names the wrong step";
}

// Step 2 failed and waits above the tip. An edit with the breakpoint below the tip
// does not run it, so History must still say that it is out.
TEST(EditStepBreakpoint, AStepThatWaitsAboveTheBreakpointIsNotForgotten) {
    Scene s;
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(s.hist.pushOperation(std::make_unique<LaterStep>(), s.doc));
    stepAs<LaterStep>(s.hist, 2)->fail = true;
    ASSERT_FALSE(s.hist.editStep(0, s.doc, /*transactional=*/false));
    ASSERT_EQ(s.hist.lastReplayFailure(), 2);
    ASSERT_EQ(s.hist.currentStep(), 1);
    s.hist.setBreakpoint(0);
    ASSERT_TRUE(s.apply(0));
    EXPECT_EQ(s.hist.currentStep(), 1);
    EXPECT_EQ(s.hist.lastReplayFailure(), 2);
}

// Step 1 cannot follow when step 0 is switched off. It is skipped, and the steps above
// it stay applied. An edit of a LATER step does not run step 1, so it is still out. An
// edit at or below it does run it.
TEST(EditStepBreakpoint, AnEditAboveTheFailedStepDoesNotClearIt) {
    Scene s;
    for (int i = 0; i < 4; ++i)
        ASSERT_TRUE(s.hist.pushOperation(std::make_unique<LaterStep>(), s.doc));
    stepAs<LaterStep>(s.hist, 1)->fail = true;
    ASSERT_FALSE(s.hist.setStepEnabled(0, false, s.doc));
    ASSERT_EQ(s.hist.lastReplayFailure(), 1);
    ASSERT_EQ(s.hist.currentStep(), 3);
    ASSERT_TRUE(s.apply(2));
    EXPECT_EQ(s.hist.lastReplayFailure(), 1) << "step 1 did not run, but the warning is gone";
    ASSERT_TRUE(s.hist.undo(s.doc));  // Undo takes the warning away on purpose
    s.hist.suspendStep(1);
    ASSERT_TRUE(s.apply(3));          // rolls forward to step 3
    EXPECT_EQ(s.hist.lastReplayFailure(), 1) << "the same, on the way forward";
    stepAs<LaterStep>(s.hist, 1)->fail = false;
    ASSERT_TRUE(s.apply(0));
    EXPECT_EQ(s.hist.lastReplayFailure(), -1);
}

// A new step erases the steps that wait. The warning must not move to the new step.
TEST(EditStepBreakpoint, ANewStepEndsTheWarningOfTheStepsItErases) {
    Scene s;
    ASSERT_NO_FATAL_FAILURE(twoStepsAndTwoThatWait(s));
    ASSERT_TRUE(s.hist.pushOperation(std::make_unique<LaterStep>(), s.doc));
    ASSERT_EQ(s.hist.stepCount(), 3);  // the new step is number 2, as the failed one was
    EXPECT_EQ(s.hist.lastReplayFailure(), -1) << "names the new step";
    auto failTheLast = [&] {
        stepAs<LaterStep>(s.hist, 2)->fail = true;
        ASSERT_FALSE(s.hist.editStep(0, s.doc, /*transactional=*/false));
        ASSERT_EQ(s.hist.lastReplayFailure(), 2);
    };
    ASSERT_NO_FATAL_FAILURE(failTheLast());
    s.hist.pushExecuted(std::make_unique<LaterStep>(), s.doc);
    EXPECT_EQ(s.hist.lastReplayFailure(), -1) << "names the step that was recorded";
    ASSERT_NO_FATAL_FAILURE(failTheLast());
    s.hist.dropRedoTail();
    EXPECT_EQ(s.hist.lastReplayFailure(), -1) << "names a step that is gone";
}

// Step 2 is skipped while step 1 is on. Deleting step 1 runs step 2 again, and it works.
TEST(EditStepBreakpoint, ADeleteThatRunsTheFailedStepAgainEndsTheWarning) {
    Scene s;
    for (int i = 0; i < 4; ++i)
        ASSERT_TRUE(s.hist.pushOperation(std::make_unique<LaterStep>(), s.doc));
    ASSERT_TRUE(s.hist.setStepEnabled(1, false, s.doc));
    stepAs<LaterStep>(s.hist, 2)->fail = true;
    ASSERT_FALSE(s.hist.setStepEnabled(1, true, s.doc));
    ASSERT_EQ(s.hist.lastReplayFailure(), 2);
    ASSERT_EQ(s.hist.currentStep(), 3);
    stepAs<LaterStep>(s.hist, 2)->fail = false;
    ASSERT_TRUE(s.hist.removeStep(1, s.doc));
    EXPECT_EQ(s.hist.lastReplayFailure(), -1) << "the step is back, the warning is not true";

    // The marked step is the tip, and the step above it was undone, it did not fail.
    ASSERT_TRUE(s.hist.undo(s.doc));
    s.hist.suspendStep(1);
    ASSERT_TRUE(s.hist.removeStep(1, s.doc));
    EXPECT_EQ(s.hist.lastReplayFailure(), -1) << "names the step that was undone";

    // Deleting an undone step runs nothing, so a mark below it stays.
    s.hist.suspendStep(0);
    ASSERT_TRUE(s.hist.removeStep(1, s.doc));
    EXPECT_EQ(s.hist.lastReplayFailure(), 0);
}

// A new step goes below a Thread on the same body, and the Thread is cut again.
TEST(EditStepBreakpoint, TheWarningFollowsItsStepWhenAStepGoesBelowAThread) {
    struct OnA : LaterStep {
        int body = -1;
        const char* type = "test_later";
        std::string typeId() const override { return type; }
        std::vector<int> plannedBodyIds() const override { return {body}; }
        OperationDiff captureDiff() const override {
            OperationDiff d;
            d.modifiedBefore.push_back({body, TopoDS_Shape()});
            return d;
        }
        // Derived from another mock: the inherited pair would slice this off.
        std::unique_ptr<Operation> clone() const override {
            return std::make_unique<OnA>(*this);
        }
        void copyFrom(const Operation& other) override {
            *this = static_cast<const OnA&>(other);
        }
    };
    auto onBody = [](int body, const char* type) {
        auto op = std::make_unique<OnA>();
        op->body = body;
        op->type = type;
        return op;
    };
    for (int marked : {0, 1}) {
        Scene s;
        ASSERT_TRUE(s.hist.pushOperation(onBody(s.a, "thread"), s.doc));
        ASSERT_TRUE(s.hist.pushOperation(onBody(s.b, "test_later"), s.doc));
        s.hist.suspendStep(marked);
        ASSERT_TRUE(s.hist.pushOperation(onBody(s.a, "test_later"), s.doc));
        ASSERT_EQ(s.hist.stepCount(), 3);
        ASSERT_EQ(s.hist.getStep(1)->typeId(), "thread") << "the new step is not below it";
        // The Thread ran again. The step on B did not: it is number 2 now.
        EXPECT_EQ(s.hist.lastReplayFailure(), marked == 0 ? -1 : 2);
    }
}
