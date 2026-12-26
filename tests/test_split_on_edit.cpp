// A split makes a second body. When a step before the split is edited, that body
// must stay in the document, with the same id, name, colour and folder, and each
// half must stay on its own side of the plane.
//
// Two kinds of test:
//  - SplitOnEdit: wrong on the code before the fix.
//  - SplitOnEditGuard: right before the fix, and easy to break with it.
#include <gtest/gtest.h>

#include "app/HistoryEditPreview.h"
#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/Mate.h"
#include "modeling/MateSolver.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"
#include "modeling/SplitBodyOp.h"
#include "modeling/TransformOp.h"
#include "test_tmp_path.h"

#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace materializr;

namespace {

const glm::vec3 kRed(1.0f, 0.0f, 0.0f);

Bnd_Box boundsOf(const Document& doc, int id) {
    Bnd_Box b;
    BRepBndLib::AddOptimal(doc.getBody(id), b, Standard_False, Standard_False);
    return b;
}

double heightOf(const Document& doc, int id) {
    const Bnd_Box b = boundsOf(doc, id);
    return b.CornerMax().Z() - b.CornerMin().Z();
}

double volumeOf(const Document& doc, int id) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(doc.getBody(id), g);
    return g.Mass();
}

double centreX(const Document& doc, int id) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(doc.getBody(id), g);
    return g.CentreOfMass().X();
}

template <class Op> Op* stepAs(History& hist, int i) {
    return dynamic_cast<Op*>(const_cast<Operation*>(hist.getStep(i)));
}

// Extrude the square (0,0)-(10,10) by 10 into a new body. Returns the body id.
int addCube(Document& doc, History& hist) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int p[4] = {sk->addPoint({0, 0}), sk->addPoint({10, 0}),
                      sk->addPoint({10, 10}), sk->addPoint({0, 10})};
    for (int i = 0; i < 4; ++i) sk->addLine(p[i], p[(i + 1) % 4]);
    const int sid = doc.addSketch(sk);
    auto ext = std::make_unique<ExtrudeOp>();
    ext->setSketchSource(sid);
    ext->setDistance(10);
    if (!ext->rebuildProfileFromSketch(doc)) return -1;
    if (!hist.pushOperation(std::move(ext), doc)) return -1;
    return doc.getAllBodyIds().back();
}

// Fillet the vertical edge at (x, y).
bool addCornerFillet(Document& doc, History& hist, int body, double x, double y,
                     double radius) {
    for (TopExp_Explorer ex(doc.getBody(body), TopAbs_EDGE); ex.More(); ex.Next()) {
        const TopoDS_Edge e = TopoDS::Edge(ex.Current());
        const gp_Pnt a = BRep_Tool::Pnt(TopExp::FirstVertex(e));
        const gp_Pnt b = BRep_Tool::Pnt(TopExp::LastVertex(e));
        if (std::hypot(a.X() - x, a.Y() - y) > 1e-6) continue;
        if (std::hypot(b.X() - x, b.Y() - y) > 1e-6) continue;
        auto f = std::make_unique<FilletOp>();
        f->setBody(body);
        f->setEdges({e});
        f->setRadius(radius);
        return hist.pushOperation(std::move(f), doc);
    }
    return false;
}

// Split at the middle of the cube, by default at x = 5. Returns the id of the
// second body.
int addSplit(Document& doc, History& hist, int body,
             const gp_Dir& normal = gp_Dir(1, 0, 0)) {
    auto op = std::make_unique<SplitBodyOp>();
    op->setBody(body);
    op->setSplitPlane(gp_Pln(gp_Pnt(5, 5, 5), normal));
    auto* raw = op.get();
    if (!hist.pushOperation(std::move(op), doc)) return -1;
    return raw->getSecondBodyId();
}

// The state of each half, as the user set it up.
struct Halves {
    int first = -1, second = -1, folder = -1;
    double firstX = 0, secondX = 0;
};

// Give the second half a name, a colour and a folder.
Halves dressUp(Document& doc, int first, int second) {
    Halves h{first, second, doc.addFolder("Lids")};
    doc.setBodyName(first, "Base");
    doc.setBodyName(second, "Lid");
    doc.setBodyColor(second, kRed);
    doc.setBodyFolder(second, h.folder);
    h.firstX = centreX(doc, first);
    h.secondX = centreX(doc, second);
    return h;
}

// Both halves are there, under their ids, on their own sides, with their looks.
void expectHalves(const Document& doc, const Halves& h) {
    const std::vector<int> ids = doc.getAllBodyIds();
    ASSERT_EQ(ids.size(), 2u) << "the document must hold two halves";
    ASSERT_FALSE(doc.getBodyName(h.second).empty())
        << "no body " << h.second << ": the second half has another id";
    ASSERT_FALSE(doc.getBodyName(h.first).empty());
    EXPECT_EQ(centreX(doc, h.first) < 5, h.firstX < 5) << "first half changed side";
    EXPECT_EQ(centreX(doc, h.second) < 5, h.secondX < 5) << "second half changed side";
    EXPECT_EQ(doc.getBodyName(h.first), "Base");
    EXPECT_EQ(doc.getBodyName(h.second), "Lid");
    EXPECT_EQ(doc.getBodyColor(h.second), kRed);
    EXPECT_EQ(doc.getBodyFolder(h.second), h.folder);
}

// Cube (step 0), fillet of the corner at (0, 0) (step 1), split (step 2).
void buildFilletSplit(Document& doc, History& hist, Halves& h, double radius) {
    const int cube = addCube(doc, hist);
    ASSERT_GE(cube, 0);
    ASSERT_TRUE(addCornerFillet(doc, hist, cube, 0, 0, radius));
    const int second = addSplit(doc, hist, cube);
    ASSERT_GE(second, 0);
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);
    h = dressUp(doc, cube, second);
}

// Cube (step 0) and split (step 1).
void buildCubeSplit(Document& doc, History& hist, Halves& h) {
    const int cube = addCube(doc, hist);
    ASSERT_GE(cube, 0);
    const int second = addSplit(doc, hist, cube);
    ASSERT_GE(second, 0);
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);
    h = dressUp(doc, cube, second);
}

// The two halves together: the 10 mm cube less the fillet of one corner.
void expectVolumeWithFillet(const Document& doc, const Halves& h, double r) {
    EXPECT_NEAR(volumeOf(doc, h.first) + volumeOf(doc, h.second),
                1000 - (1 - std::acos(-1.0) / 4) * r * r * 10, 0.01);
}

bool editHeight(Document& doc, History& hist, double height, bool transactional) {
    auto* ext = stepAs<ExtrudeOp>(hist, 0);
    if (!ext) return false;
    ext->setDistance(height);
    return hist.editStep(0, doc, transactional);
}

// Save through the real ProjectIO and open again, with every step editable.
// Same walk as reopen() in test_body_name_on_edit.cpp.
// `oldFile`: without the side of the split, as versions before it wrote.
bool reopen(Document& doc, History& hist, Document& doc2, History& hist2,
            bool oldFile = false) {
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
        st.description = op->description();
        st.params = op->serializeForSave();
        const size_t side = st.params.find(";side=");
        if (oldFile && op->typeId() == SplitBodyOp().typeId()) {
            EXPECT_NE(side, std::string::npos) << "the split did not save its side";
            if (side != std::string::npos) st.params.erase(side);   // the last key
        }
        const OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) {
            st.changed.push_back({id, cur[id]});
            cur[id] = before;
        }
        for (int id : d.created) {
            st.changed.push_back({id, cur[id]});
            cur.erase(id);
        }
        for (const auto& [id, before] : d.deletedBefore) {
            st.deleted.push_back(id);
            cur[id] = before;
        }
    }
    for (const auto& [id, shape] : cur) h.initialState.push_back({id, shape});

    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string path =
        mzrtest::tmpPath(std::string("mzr_split_") + info->name() + ".materializr");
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
        }
        for (int id : st.deleted) rs.deletedBefore.push_back({id, run[id]});
        for (const auto& [id, shape] : st.changed) run[id] = shape;
        for (int id : st.deleted) run.erase(id);
        auto op = OperationFactory::create(st.typeId);
        if (!op || !op->deserializeParams(st.params) ||
            !op->rehydrateFromReload(rs, doc2))
            return false;
        hist2.pushExecuted(std::move(op));
    }
    return true;
}

} // namespace

// ---- Live edit (a drag) -----------------------------------------------------

TEST(SplitOnEdit, LiveExtrudeDistance) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc, hist, h));
    for (double height : {12.0, 15.0, 20.0}) {
        SCOPED_TRACE(height);
        ASSERT_TRUE(editHeight(doc, hist, height, /*transactional=*/false));
        ASSERT_NO_FATAL_FAILURE(expectHalves(doc, h));
        EXPECT_NEAR(heightOf(doc, h.first), height, 0.01);
        EXPECT_NEAR(heightOf(doc, h.second), height, 0.01);
    }
}

// The path of the app: EdgeOpController writes the radius and calls
// HistoryEditPreview::replay for each frame and for the commit. Cancel puts
// the saved state back instead (see FilletDragCancelled).
TEST(SplitOnEdit, FilletDrag) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, 1));
    HistoryEditPreview drag;
    drag.begin(doc, hist);
    for (double r : {1.5, 2.0, 3.0}) {
        SCOPED_TRACE(r);
        stepAs<FilletOp>(hist, 1)->setRadius(r);
        ASSERT_TRUE(drag.replay(1, doc, hist));
        ASSERT_NO_FATAL_FAILURE(expectHalves(doc, h));
        expectVolumeWithFillet(doc, h, r);
    }
}

TEST(SplitOnEdit, FilletDragCancelled) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, 1));
    HistoryEditPreview drag;
    drag.begin(doc, hist);
    stepAs<FilletOp>(hist, 1)->setRadius(3);
    ASSERT_TRUE(drag.replay(1, doc, hist));
    // What a Cancel does: put the saved state back, replay nothing.
    ASSERT_TRUE(drag.restore(doc, hist));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc, h));
    expectVolumeWithFillet(doc, h, 1);
}

// The plane is at z = 5. At a height of 3 it misses the body and the frame is
// refused. The next good frame must still have both halves.
TEST(SplitOnEdit, DragPastThePlaneAndBack) {
    Document doc;
    History hist;
    const int cube = addCube(doc, hist);
    ASSERT_GE(cube, 0);
    const int second = addSplit(doc, hist, cube, gp_Dir(0, 0, 1));
    ASSERT_GE(second, 0);
    doc.setBodyName(second, "Lid");
    const bool secondWasBelow = boundsOf(doc, second).CornerMin().Z() < 1;
    HistoryEditPreview drag;
    drag.begin(doc, hist);
    stepAs<ExtrudeOp>(hist, 0)->setDistance(3);
    ASSERT_FALSE(drag.replay(0, doc, hist));
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);
    stepAs<ExtrudeOp>(hist, 0)->setDistance(12);
    ASSERT_TRUE(drag.replay(0, doc, hist));
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);
    EXPECT_EQ(doc.getBodyName(second), "Lid");
    EXPECT_EQ(boundsOf(doc, second).CornerMin().Z() < 1, secondWasBelow);
    EXPECT_NEAR(volumeOf(doc, cube) + volumeOf(doc, second), 1200, 0.01);
}

// Two refused frames in one drag (a refused preview, then Confirm on the same
// value). The step must still know the cube it cut, so that undo gives it back.
TEST(SplitOnEdit, TwoRefusedFramesThenUndo) {
    Document doc;
    History hist;
    const int cube = addCube(doc, hist);
    ASSERT_GE(cube, 0);
    ASSERT_GE(addSplit(doc, hist, cube, gp_Dir(0, 0, 1)), 0);
    HistoryEditPreview drag;
    drag.begin(doc, hist);
    stepAs<ExtrudeOp>(hist, 0)->setDistance(3);
    ASSERT_FALSE(drag.replay(0, doc, hist));
    // The refused frame put the saved height back, so set it again.
    stepAs<ExtrudeOp>(hist, 0)->setDistance(3);
    ASSERT_FALSE(drag.replay(0, doc, hist));
    stepAs<ExtrudeOp>(hist, 0)->setDistance(10);
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);
    ASSERT_TRUE(hist.undo(doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    EXPECT_NEAR(volumeOf(doc, cube), 1000, 0.01) << "undo gave the refused shape";
}

// ---- Which half is which ----------------------------------------------------

// The splitter gives the halves in another order when the corner fillet grows
// past the plane. A kept id alone would then go to the other half.
TEST(SplitOnEdit, LiveEditThatSwapsTheSplitterOrder) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, 4));
    stepAs<FilletOp>(hist, 1)->setRadius(6);
    ASSERT_TRUE(hist.editStep(1, doc, /*transactional=*/false));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc, h));
    expectVolumeWithFillet(doc, h, 6);
}

TEST(SplitOnEdit, AppliedEditThatSwapsTheSplitterOrder) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, 4));
    stepAs<FilletOp>(hist, 1)->setRadius(6);
    ASSERT_TRUE(hist.editStep(1, doc, /*transactional=*/true));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc, h));
    expectVolumeWithFillet(doc, h, 6);
}

TEST(SplitOnEdit, SwapAfterReopen) {
    Document doc, doc2;
    History hist, hist2;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, 4));
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    stepAs<FilletOp>(hist2, 1)->setRadius(6);
    ASSERT_TRUE(hist2.editStep(1, doc2, /*transactional=*/true));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc2, h));
    expectVolumeWithFillet(doc2, h, 6);
}

// The swap in the other direction: made at 6, edited to 4, so the body that
// kept the old id is the one on the far side of the plane.
TEST(SplitOnEdit, SwapBackAfterReopen) {
    Document doc, doc2;
    History hist, hist2;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, 6));
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    stepAs<FilletOp>(hist2, 1)->setRadius(4);
    ASSERT_TRUE(hist2.editStep(1, doc2, /*transactional=*/true));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc2, h));
    expectVolumeWithFillet(doc2, h, 4);
}

// The side is saved as it is, and a value that is not a side is not taken.
TEST(SplitOnEdit, TheSideIsSavedAndRead) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, 4.0));
    std::string saved;
    for (int i = 0; i < hist.stepCount(); ++i)
        if (hist.getStep(i)->typeId() == SplitBodyOp().typeId())
            saved = hist.getStep(i)->serializeParams();
    const size_t at = saved.find(";side=");
    ASSERT_NE(at, std::string::npos);
    const std::string base = saved.substr(0, at);
    for (const char* side : {";side=1", ";side=-1"}) {
        SplitBodyOp op;
        ASSERT_TRUE(op.deserializeParams(base + side));
        EXPECT_EQ(op.serializeParams(), base + side);
    }
    for (const char* side : {"", ";side=0", ";side=7", ";side=x"}) {
        SplitBodyOp op;
        ASSERT_TRUE(op.deserializeParams(base + side));
        EXPECT_EQ(op.serializeParams(), base) << side;
    }
}

// The same for a file that does not hold the side: the saved halves tell it.
TEST(SplitOnEdit, SwapAfterReopenOfAnOldFile) {
    for (const auto& [before, after] : {std::pair{4.0, 6.0}, std::pair{6.0, 4.0}}) {
        SCOPED_TRACE(before);
        Document doc, doc2;
        History hist, hist2;
        Halves h;
        ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, before));
        ASSERT_TRUE(reopen(doc, hist, doc2, hist2, /*oldFile=*/true));
        stepAs<FilletOp>(hist2, 1)->setRadius(after);
        ASSERT_TRUE(hist2.editStep(1, doc2, /*transactional=*/true));
        ASSERT_NO_FATAL_FAILURE(expectHalves(doc2, h));
        expectVolumeWithFillet(doc2, h, after);
    }
}

// A mate moves a half without a step in the history, and the file holds the body
// where the mate put it. So the saved shapes do not always tell the side.
TEST(SplitOnEdit, HalfMovedAcrossThePlaneByAMateAndReopened) {
    Document doc, doc2;
    History hist, hist2;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc, hist, h));
    // Fasten the far half to the near one, 30 mm to the other side.
    const int nearHalf = h.firstX < 5 ? h.first : h.second;
    const int farHalf = nearHalf == h.first ? h.second : h.first;
    doc.setGroundedBody(nearHalf);
    Mate m{};
    m.type = MateType::Fasten;
    m.bodyA = nearHalf;
    m.bodyB = farHalf;
    m.offset = -30;
    doc.addMate(m);
    MateSolver solver;
    ASSERT_TRUE(solver.solve(doc).ok);
    ASSERT_LT(centreX(doc, farHalf), centreX(doc, nearHalf));
    // The mate does not move the near half, so its place tells who is who.
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    ASSERT_TRUE(editHeight(doc2, hist2, 15, /*transactional=*/true));
    ASSERT_EQ(doc2.getAllBodyIds().size(), 2u);
    ASSERT_FALSE(doc2.getBodyName(farHalf).empty()) << "the far half has another id";
    ASSERT_FALSE(doc2.getBodyName(nearHalf).empty()) << "the near half has another id";
    EXPECT_NEAR(centreX(doc2, nearHalf), 2.5, 0.01);
    EXPECT_NEAR(heightOf(doc2, nearHalf), 15, 0.01);
}

// The tests above need the order to change. If a new kernel stops that, they
// prove nothing, and this says so.
TEST(SplitOnEditGuard, TheSplitterOrderReallyChanges) {
    double firstX[2];
    int i = 0;
    for (double r : {4.0, 6.0}) {
        Document doc;
        History hist;
        Halves h;
        ASSERT_NO_FATAL_FAILURE(buildFilletSplit(doc, hist, h, r));
        firstX[i++] = h.firstX;
    }
    EXPECT_NE(firstX[0] < 5, firstX[1] < 5);
}

// ---- Applied edit, undo, reopen ---------------------------------------------

TEST(SplitOnEdit, AppliedExtrudeDistance) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc, hist, h));
    ASSERT_TRUE(editHeight(doc, hist, 15, /*transactional=*/true));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc, h));
    EXPECT_NEAR(heightOf(doc, h.second), 15, 0.01);
}

TEST(SplitOnEdit, UndoThenRedo) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc, hist, h));
    ASSERT_TRUE(hist.undo(doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    ASSERT_TRUE(hist.redo(doc));
    expectHalves(doc, h);
}

TEST(SplitOnEdit, StepOffThenOn) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc, hist, h));
    ASSERT_TRUE(hist.setStepEnabled(1, false, doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    ASSERT_TRUE(hist.setStepEnabled(1, true, doc));
    expectHalves(doc, h);
}

TEST(SplitOnEdit, LiveEditAfterReopen) {
    Document doc, doc2;
    History hist, hist2;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc, hist, h));
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc2, h));
    ASSERT_TRUE(editHeight(doc2, hist2, 15, /*transactional=*/false));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc2, h));
    EXPECT_NEAR(heightOf(doc2, h.first), 15, 0.01);
    EXPECT_NEAR(heightOf(doc2, h.second), 15, 0.01);
}

TEST(SplitOnEdit, AppliedEditAfterReopen) {
    Document doc, doc2;
    History hist, hist2;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc, hist, h));
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    ASSERT_TRUE(editHeight(doc2, hist2, 15, /*transactional=*/true));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc2, h));
    EXPECT_NEAR(heightOf(doc2, h.first), 15, 0.01);
    EXPECT_NEAR(heightOf(doc2, h.second), 15, 0.01);
}

// ---- A later step that uses the second half ---------------------------------

static void laterStep(bool transactional, bool reopened) {
    Document doc1, doc2;
    History hist1, hist2;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc1, hist1, h));
    auto mv = std::make_unique<TransformOp>();
    mv->setBodyId(h.second);
    mv->setType(TransformType::Translate);
    mv->setTranslation(0, 0, 30);
    ASSERT_TRUE(hist1.pushOperation(std::move(mv), doc1));
    if (reopened) ASSERT_TRUE(reopen(doc1, hist1, doc2, hist2));
    Document& doc = reopened ? doc2 : doc1;
    History& hist = reopened ? hist2 : hist1;
    ASSERT_TRUE(editHeight(doc, hist, 15, transactional))
        << "the later step did not find the second half";
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc, h));
    EXPECT_NEAR(boundsOf(doc, h.second).CornerMin().Z(), 30, 0.01);
    EXPECT_NEAR(boundsOf(doc, h.first).CornerMin().Z(), 0, 0.01);
    EXPECT_NEAR(heightOf(doc, h.second), 15, 0.01);
}
TEST(SplitOnEdit, LaterStepLiveEdit) { laterStep(false, false); }
TEST(SplitOnEdit, LaterStepAppliedEdit) { laterStep(true, false); }
TEST(SplitOnEdit, LaterStepLiveEditAfterReopen) { laterStep(false, true); }
TEST(SplitOnEdit, LaterStepAppliedEditAfterReopen) { laterStep(true, true); }

// ---- Right before the fix ---------------------------------------------------

// Runs once, then refuses: makes a transactional edit below it roll back.
class RunsOnceOp : public OperationOf<RunsOnceOp> {
public:
    bool execute(Document&) override { return m_runs++ == 0; }
    bool undo(Document&) override { return true; }
    std::string name() const override { return "RunsOnce"; }
    std::string description() const override { return "test"; }
    void renderProperties() override {}
    std::string typeId() const override { return "test_runs_once"; }
private:
    int m_runs = 0;
};

// A refused edit puts both halves back, and undo then gives the old cube.
TEST(SplitOnEditGuard, RefusedEditThenUndo) {
    Document doc;
    History hist;
    Halves h;
    ASSERT_NO_FATAL_FAILURE(buildCubeSplit(doc, hist, h));
    ASSERT_TRUE(hist.pushOperation(std::make_unique<RunsOnceOp>(), doc));
    ASSERT_FALSE(editHeight(doc, hist, 15, /*transactional=*/true));
    ASSERT_NO_FATAL_FAILURE(expectHalves(doc, h));
    ASSERT_TRUE(hist.undo(doc));
    ASSERT_TRUE(hist.undo(doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    EXPECT_NEAR(volumeOf(doc, h.first), 1000, 0.01);
}
