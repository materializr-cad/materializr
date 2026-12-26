// A name the user typed for a body must stay when the step that made the body
// is edited (History, Apply Changes), and must stay on the SAME body.
//
// Two kinds of test:
//  - BodyNameOnEdit: wrong on the code before the fix.
//  - BodyNameGuard: right before the fix, and easy to break with a fix that only
//    stops ops from sending their default name.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/BooleanOp.h"
#include "modeling/CopyOp.h"
#include "modeling/DeleteOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/LoftOp.h"
#include "modeling/MirrorOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/PatternOp.h"
#include "modeling/PrimitiveOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/Sketch.h"
#include "modeling/SweepOp.h"
#include "test_tmp_path.h"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

Bnd_Box boundsOf(const Document& doc, int id) {
    Bnd_Box b;
    BRepBndLib::Add(doc.getBody(id), b);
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

// The body whose lowest corner is at (x, y), or -1. Bodies are looked up by
// place, not by id: which id ends up where is the thing under test.
int bodyAt(const Document& doc, double x, double y) {
    for (int id : doc.getAllBodyIds()) {
        const gp_Pnt p = boundsOf(doc, id).CornerMin();
        if (std::abs(p.X() - x) < 0.01 && std::abs(p.Y() - y) < 0.01) return id;
    }
    return -1;
}

// Returns the ids of the four lines.
std::vector<int> addSquare(Sketch& sk, float x, float y, float w) {
    const int p[4] = {sk.addPoint({x, y}), sk.addPoint({x + w, y}),
                      sk.addPoint({x + w, y + w}), sk.addPoint({x, y + w})};
    std::vector<int> lines;
    for (int i = 0; i < 4; ++i) lines.push_back(sk.addLine(p[i], p[(i + 1) % 4]));
    return lines;
}

// Extrude a w x w square at (x, y) into a new body; returns the body id.
int addExtrude(Document& doc, History& hist, float x, float y, float w, double height) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    addSquare(*sk, x, y, w);
    const int sid = doc.addSketch(sk);
    auto ext = std::make_unique<ExtrudeOp>();
    ext->setSketchSource(sid);
    ext->setDistance(height);
    if (!ext->rebuildProfileFromSketch(doc)) return -1;
    if (!hist.pushOperation(std::move(ext), doc)) return -1;
    return doc.getAllBodyIds().back();
}

template <class Op> Op* stepAs(History& hist, int i) {
    return dynamic_cast<Op*>(const_cast<Operation*>(hist.getStep(i)));
}

bool editHeight(Document& doc, History& hist, int step, double height) {
    auto* ext = stepAs<ExtrudeOp>(hist, step);
    if (!ext) return false;
    ext->setDistance(height);
    return hist.editStep(step, doc, /*transactional=*/true);
}

bool addSubtract(Document& doc, History& hist, int target, int tool) {
    auto cut = std::make_unique<BooleanOp>();
    cut->setTargetBodyId(target);
    cut->setToolBodyId(tool);
    cut->setMode(BooleanMode::Subtract);
    return hist.pushOperation(std::move(cut), doc);
}

// Save through the real ProjectIO and open again, with every step editable.
// Short form of the walk in test_full_replay.cpp (Application's save and load).
// `damage` may change the params text of a step on the way.
bool reopen(Document& doc, History& hist, Document& doc2, History& hist2,
            const std::function<void(std::string&)>& damage = {}) {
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
        if (damage) damage(st.params);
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
        mzrtest::tmpPath(std::string("mzr_name_") + info->name() + ".materializr");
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

const glm::vec3 kRed(1.0f, 0.0f, 0.0f);

// Two 5 mm boxes, A at y=0 and B at y=20, copied along X every 10 mm. The first
// copy of B gets the user's name and colour.
void buildPattern(Document& doc, History& hist, int count) {
    const int a = doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 5, 5, 5).Shape(), "A");
    const int b = doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(0, 20, 0), 5, 5, 5).Shape(), "B");
    auto op = std::make_unique<PatternOp>();
    op->setBodies({a, b});
    op->setType(PatternType::Linear);
    op->setCount(count);
    op->setLinearSpacing(10, 0, 0);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    const int copy = bodyAt(doc, 10, 20);
    ASSERT_GE(copy, 0);
    doc.setBodyName(copy, "Bracket");
    doc.setBodyColor(copy, kRed);
}

bool editCount(Document& doc, History& hist, int count) {
    auto* p = stepAs<PatternOp>(hist, 0);
    if (!p) return false;
    p->setCount(count);
    return hist.editStep(0, doc, /*transactional=*/true);
}

// "Bracket" and red belong to the first copy of B and to no other body.
void expectBracketOnlyOnFirstCopyOfB(const Document& doc, int count) {
    ASSERT_EQ(doc.getAllBodyIds().size(), static_cast<size_t>(2 * count));
    for (int row = 0; row < 2; ++row) {
        for (int i = 0; i < count; ++i) {
            const int id = bodyAt(doc, 10.0 * i, 20.0 * row);
            ASSERT_GE(id, 0) << "no body at row " << row << " copy " << i;
            const bool want = row == 1 && i == 1;
            EXPECT_EQ(doc.getBodyName(id) == "Bracket", want)
                << (row ? "B" : "A") << " copy " << i << " is \""
                << doc.getBodyName(id) << "\"";
            EXPECT_EQ(doc.getBodyColor(id) == kRed, want)
                << (row ? "B" : "A") << " copy " << i << " colour";
        }
    }
}

} // namespace

// ---- One body ---------------------------------------------------------------

TEST(BodyNameOnEdit, ExtrudeDistance) {
    Document doc;
    History hist;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    ASSERT_GE(plate, 0);
    doc.setBodyName(plate, "Plate");
    ASSERT_TRUE(editHeight(doc, hist, 0, 15));
    EXPECT_NEAR(heightOf(doc, plate), 15, 0.01);
    EXPECT_EQ(doc.getBodyName(plate), "Plate");
}

TEST(BodyNameOnEdit, ExtrudeDistanceAfterReopen) {
    Document doc, doc2;
    History hist, hist2;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    ASSERT_GE(plate, 0);
    doc.setBodyName(plate, "Plate");
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    ASSERT_EQ(doc2.getBodyName(plate), "Plate");
    ASSERT_TRUE(editHeight(doc2, hist2, 0, 15));
    EXPECT_NEAR(heightOf(doc2, plate), 15, 0.01);
    EXPECT_EQ(doc2.getBodyName(plate), "Plate");
}

TEST(BodyNameOnEdit, UndoThenRedo) {
    Document doc;
    History hist;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    ASSERT_GE(plate, 0);
    doc.setBodyName(plate, "Plate");
    ASSERT_TRUE(hist.undo(doc));
    ASSERT_TRUE(hist.redo(doc));
    EXPECT_EQ(doc.getBodyName(plate), "Plate");
}

// The edit is refused and the model goes back; the name must go back too.
TEST(BodyNameOnEdit, RefusedEdit) {
    Document doc;
    History hist;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    ASSERT_GE(plate, 0);
    doc.setBodyName(plate, "Plate");
    ASSERT_TRUE(hist.pushOperation(std::make_unique<RunsOnceOp>(), doc));
    ASSERT_FALSE(editHeight(doc, hist, 0, 15));
    EXPECT_NEAR(heightOf(doc, plate), 10, 0.01);
    EXPECT_EQ(doc.getBodyName(plate), "Plate");
}

// ---- Pattern over two bodies ------------------------------------------------

TEST(BodyNameOnEdit, PatternTwoSourcesCountUp) {
    Document doc;
    History hist;
    ASSERT_NO_FATAL_FAILURE(buildPattern(doc, hist, 3));
    ASSERT_TRUE(editCount(doc, hist, 4));
    expectBracketOnlyOnFirstCopyOfB(doc, 4);
}

TEST(BodyNameOnEdit, PatternTwoSourcesCountDown) {
    Document doc;
    History hist;
    ASSERT_NO_FATAL_FAILURE(buildPattern(doc, hist, 4));
    ASSERT_TRUE(editCount(doc, hist, 3));
    expectBracketOnlyOnFirstCopyOfB(doc, 3);
}

// Down until the renamed copy is gone, then up again: it comes back as it was.
TEST(BodyNameOnEdit, PatternTwoSourcesDownThenUp) {
    Document doc;
    History hist;
    ASSERT_NO_FATAL_FAILURE(buildPattern(doc, hist, 3));
    const int last = bodyAt(doc, 20, 20);
    ASSERT_GE(last, 0);
    doc.setBodyName(last, "End stop");
    ASSERT_TRUE(editCount(doc, hist, 2));
    ASSERT_TRUE(editCount(doc, hist, 3));
    expectBracketOnlyOnFirstCopyOfB(doc, 3);
    const int again = bodyAt(doc, 20, 20);
    ASSERT_GE(again, 0);
    EXPECT_EQ(doc.getBodyName(again), "End stop");
}

// The first edit mixes old and new ids, so after the reopen the ids of the
// copies are no longer in rising order.
TEST(BodyNameOnEdit, PatternTwoSourcesAcrossReopen) {
    Document doc, doc2;
    History hist, hist2;
    ASSERT_NO_FATAL_FAILURE(buildPattern(doc, hist, 3));
    ASSERT_TRUE(editCount(doc, hist, 4));
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    ASSERT_TRUE(editCount(doc2, hist2, 5));
    expectBracketOnlyOnFirstCopyOfB(doc2, 5);
}

// A count that was typed but not applied is saved with the step, so the file says
// 4 while it holds the copies for 3.
TEST(BodyNameOnEdit, PatternCountTypedButNotAppliedThenReopen) {
    Document doc, doc2;
    History hist, hist2;
    ASSERT_NO_FATAL_FAILURE(buildPattern(doc, hist, 3));
    stepAs<PatternOp>(hist, 0)->setCount(4);
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    ASSERT_TRUE(editCount(doc2, hist2, 4));
    expectBracketOnlyOnFirstCopyOfB(doc2, 4);
}

// ---- Upstream of a boolean --------------------------------------------------

TEST(BodyNameOnEdit, TargetUpstreamOfBoolean) {
    Document doc;
    History hist;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    const int cutter = addExtrude(doc, hist, 10, 10, 5, 40);
    ASSERT_GE(plate, 0);
    ASSERT_GE(cutter, 0);
    doc.setBodyName(plate, "Plate");
    doc.setBodyName(cutter, "Cutter");
    ASSERT_TRUE(addSubtract(doc, hist, plate, cutter));
    ASSERT_TRUE(editHeight(doc, hist, 0, 15));
    EXPECT_NEAR(heightOf(doc, plate), 15, 0.01);
    EXPECT_EQ(doc.getBodyName(plate), "Plate");
    ASSERT_TRUE(hist.undo(doc));   // the boolean gives its tool back
    EXPECT_EQ(doc.getBodyName(plate), "Plate");
    EXPECT_EQ(doc.getBodyName(cutter), "Cutter");
}

TEST(BodyNameOnEdit, ToolUpstreamOfBoolean) {
    Document doc;
    History hist;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    const int cutter = addExtrude(doc, hist, 10, 10, 5, 40);
    ASSERT_GE(plate, 0);
    ASSERT_GE(cutter, 0);
    doc.setBodyName(plate, "Plate");
    doc.setBodyName(cutter, "Cutter");
    ASSERT_TRUE(addSubtract(doc, hist, plate, cutter));
    ASSERT_TRUE(editHeight(doc, hist, 1, 50));
    EXPECT_EQ(doc.getBodyName(plate), "Plate");
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_NEAR(heightOf(doc, cutter), 50, 0.01);
    EXPECT_EQ(doc.getBodyName(cutter), "Cutter");
}

// The tool was never renamed: it comes back with the name it had.
TEST(BodyNameOnEdit, UndoOfBooleanKeepsADefaultToolName) {
    Document doc;
    History hist;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    const int cutter = addExtrude(doc, hist, 10, 10, 5, 40);
    ASSERT_GE(plate, 0);
    ASSERT_GE(cutter, 0);
    ASSERT_TRUE(addSubtract(doc, hist, plate, cutter));
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_EQ(doc.getBodyName(cutter), "Extrude");
}

// After a reopen the file has no name for the tool, so it gets a plain one.
TEST(BodyNameOnEdit, UndoOfBooleanAfterReopenGivesAPlainName) {
    Document doc, doc2;
    History hist, hist2;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    const int cutter = addExtrude(doc, hist, 10, 10, 5, 40);
    ASSERT_GE(plate, 0);
    ASSERT_GE(cutter, 0);
    doc.setBodyName(cutter, "Cutter");
    ASSERT_TRUE(addSubtract(doc, hist, plate, cutter));
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    ASSERT_TRUE(hist2.undo(doc2));
    EXPECT_EQ(doc2.getBodyName(cutter), "Body " + std::to_string(cutter));
}

// ---- The other steps that make one body --------------------------------------

static TopoDS_Wire squareWire(double z, double w) {
    BRepBuilderAPI_MakePolygon p;
    p.Add(gp_Pnt(100, 0, z));
    p.Add(gp_Pnt(100 + w, 0, z));
    p.Add(gp_Pnt(100 + w, w, z));
    p.Add(gp_Pnt(100, w, z));
    p.Close();
    return p.Wire();
}

static std::unique_ptr<Operation> makeStep(const std::string& kind, int source) {
    if (kind == "copy") {
        auto op = std::make_unique<CopyOp>();
        op->setSourceBodyId(source);
        op->setOffset(50, 0, 0);
        return op;
    }
    if (kind == "mirror") {
        auto op = std::make_unique<MirrorOp>();
        op->setBody(source);
        op->setKeepOriginal(true);
        return op;
    }
    if (kind == "loft") {
        auto op = std::make_unique<LoftOp>();
        op->addProfile(squareWire(0, 10));
        op->addProfile(squareWire(15, 5));
        op->setSolid(true);
        return op;
    }
    if (kind == "sweep") {
        auto op = std::make_unique<SweepOp>();
        op->setProfile(BRepBuilderAPI_MakeFace(squareWire(0, 5)).Face());
        BRepBuilderAPI_MakePolygon path;
        path.Add(gp_Pnt(100, 0, 0));
        path.Add(gp_Pnt(100, 0, 30));
        op->setPath(path.Wire());
        return op;
    }
    auto op = std::make_unique<RevolveOp>();
    op->setProfile(BRepBuilderAPI_MakeFace(squareWire(0, 5)).Face());
    op->setAxis(gp_Ax1(gp_Pnt(90, 0, 0), gp_Dir(0, 1, 0)));
    op->setAngle(180);
    return op;
}

class BodyNameOneBodyStep : public ::testing::TestWithParam<const char*> {};

TEST_P(BodyNameOneBodyStep, KeepsTheTypedNameWhenItRunsAgain) {
    Document doc;
    History hist;
    const int source = doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(5, 5, 5), 5, 5, 5).Shape(), "A");
    ASSERT_TRUE(hist.pushOperation(makeStep(GetParam(), source), doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);
    const int made = doc.getAllBodyIds().back();
    doc.setBodyName(made, "Plate");
    ASSERT_TRUE(hist.editStep(0, doc, /*transactional=*/true));
    EXPECT_EQ(doc.getAllBodyIds().back(), made);
    EXPECT_EQ(doc.getBodyName(made), "Plate");
}

INSTANTIATE_TEST_SUITE_P(Steps, BodyNameOneBodyStep,
                         ::testing::Values("copy", "mirror", "loft", "sweep", "revolve"),
                         [](const auto& i) { return std::string(i.param); });

// ---- Push/pull of two contours ----------------------------------------------

// Two squares pushed into two bodies in one step. The first body is renamed and
// coloured, then its square is deleted: the second body must not take over.
static void deleteFirstContour(bool reopened) {
    Document doc, doc2;
    History hist, hist2;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const std::vector<int> first = addSquare(*sk, 0, 0, 10);
    addSquare(*sk, 30, 0, 10);
    const int sid = doc.addSketch(sk);
    const auto regions = sk->buildRegions();
    ASSERT_EQ(regions.size(), 2u);
    auto op = std::make_unique<PushPullOp>();
    // The square at x=0 is always target 0, however the regions are ordered.
    const int left = regions[0].representativePoint.x < 20 ? 0 : 1;
    op->setTargets({{regions[left].face, -1}, {regions[1 - left].face, -1}});
    op->setSketchSource(0, sid, left, regions[left].representativePoint);
    op->setSketchSource(1, sid, 1 - left, regions[1 - left].representativePoint);
    op->setDistance(5);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    const int plate = bodyAt(doc, 0, 0);
    const int other = bodyAt(doc, 30, 0);
    ASSERT_GE(plate, 0);
    ASSERT_GE(other, 0);
    doc.setBodyName(plate, "Plate");
    doc.setBodyColor(plate, kRed);
    if (reopened) ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    Document& d = reopened ? doc2 : doc;
    History& h = reopened ? hist2 : hist;

    d.getSketch(sid)->removeElements(first);
    auto* push = stepAs<PushPullOp>(h, 0);
    ASSERT_TRUE(push->rebuildProfileFromSketch(d, sid));
    push->setDistance(8);
    ASSERT_TRUE(h.editStep(0, d, /*transactional=*/true));
    ASSERT_EQ(d.getAllBodyIds().size(), 1u);
    EXPECT_EQ(bodyAt(d, 30, 0), other);
    EXPECT_EQ(d.getBodyName(d.getAllBodyIds().front()), "Push");
    EXPECT_FALSE(d.getBodyColor(d.getAllBodyIds().front()) == kRed);
}

TEST(BodyNameOnEdit, PushOfTwoContoursOneDeleted) { deleteFirstContour(false); }
TEST(BodyNameOnEdit, PushOfTwoContoursOneDeletedAfterReopen) { deleteFirstContour(true); }

// One step that cuts a block with its first contour and makes a body with its
// second. After a reopen the file must still say which contour made the body.
static void cutAndCreate(bool reopened) {
    Document doc, doc2;
    History hist, hist2;
    const int block =
        doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 20, 20, 20).Shape(), "Block");
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    addSquare(*sk, 5, 5, 5);
    addSquare(*sk, 50, 0, 10);
    const int sid = doc.addSketch(sk);
    const auto regions = sk->buildRegions();
    ASSERT_EQ(regions.size(), 2u);
    const int in = regions[0].representativePoint.x < 30 ? 0 : 1;
    auto op = std::make_unique<PushPullOp>();
    op->setTargets({{regions[in].face, -1}, {regions[1 - in].face, -1}});
    op->setSketchSource(0, sid, in, regions[in].representativePoint);
    op->setSketchSource(1, sid, 1 - in, regions[1 - in].representativePoint);
    op->setDistance(5);
    op->setCutIntersecting(true);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    const int plate = bodyAt(doc, 50, 0);
    ASSERT_GE(plate, 0);
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);
    const double cutVolume = volumeOf(doc, block);
    ASSERT_LT(cutVolume, 8000 - 1);
    doc.setBodyName(plate, "Plate");
    if (reopened) ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    Document& d = reopened ? doc2 : doc;
    History& h = reopened ? hist2 : hist;
    stepAs<PushPullOp>(h, 0)->setDistance(8);
    ASSERT_TRUE(h.editStep(0, d, /*transactional=*/true));
    EXPECT_EQ(d.getAllBodyIds().size(), 2u);
    EXPECT_NEAR(volumeOf(d, block), 8000 - 5 * 5 * 8, 0.1) << "the block is still cut";
    EXPECT_EQ(bodyAt(d, 50, 0), plate);
    EXPECT_EQ(d.getBodyName(plate), "Plate");
}

TEST(BodyNameOnEdit, PushThatCutsAndCreates) { cutAndCreate(false); }
TEST(BodyNameOnEdit, PushThatCutsAndCreatesAfterReopen) { cutAndCreate(true); }

// A damaged file that names one body for two contours must not lose a body.
TEST(BodyNameGuard, OneBodyNamedForTwoContours) {
    Document doc, doc2;
    History hist, hist2;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    addSquare(*sk, 0, 0, 10);
    addSquare(*sk, 30, 0, 10);
    const int sid = doc.addSketch(sk);
    const auto regions = sk->buildRegions();
    ASSERT_EQ(regions.size(), 2u);
    auto op = std::make_unique<PushPullOp>();
    op->setTargets({{regions[0].face, -1}, {regions[1].face, -1}});
    for (int i = 0; i < 2; ++i)
        op->setSketchSource(i, sid, i, regions[i].representativePoint);
    op->setDistance(5);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    const std::vector<int> ids = stepAs<PushPullOp>(hist, 0)->captureDiff().created;
    ASSERT_EQ(ids.size(), 2u);
    bool damaged = false;
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2, [&](std::string& params) {
        const std::string key = "o1=" + std::to_string(ids[1]);
        const size_t at = params.find(key);
        if (at == std::string::npos) return;
        params.replace(at, key.size(), "o1=" + std::to_string(ids[0]));
        damaged = true;
    }));
    ASSERT_TRUE(damaged);
    stepAs<PushPullOp>(hist2, 0)->setDistance(8);
    ASSERT_TRUE(hist2.editStep(0, doc2, /*transactional=*/true));
    EXPECT_EQ(doc2.getAllBodyIds().size(), 2u);
    EXPECT_GE(bodyAt(doc2, 0, 0), 0);
    EXPECT_GE(bodyAt(doc2, 30, 0), 0);
}

// ---- Primitives -------------------------------------------------------------

static int addBox(Document& doc, History& hist, double x, double y, double z) {
    auto op = std::make_unique<PrimitiveOp>();
    op->setKind(PrimitiveOp::Kind::Box);
    op->setBoxExtents(x, y, z);
    if (!hist.pushOperation(std::move(op), doc)) return -1;
    return doc.getAllBodyIds().back();
}

TEST(BodyNameOnEdit, PrimitiveSize) {
    Document doc;
    History hist;
    const int box = addBox(doc, hist, 30, 30, 30);
    ASSERT_GE(box, 0);
    doc.setBodyName(box, "Plate");
    stepAs<PrimitiveOp>(hist, 0)->setBoxExtents(40, 40, 40);
    ASSERT_TRUE(hist.editStep(0, doc, /*transactional=*/true));
    ASSERT_EQ(doc.getAllBodyIds(), std::vector<int>{box});
    EXPECT_NEAR(heightOf(doc, box), 40, 0.01);
    EXPECT_EQ(doc.getBodyName(box), "Plate");
}

TEST(BodyNameOnEdit, PrimitiveKeepsColourAndFolder) {
    Document doc;
    History hist;
    const int box = addBox(doc, hist, 30, 30, 30);
    ASSERT_GE(box, 0);
    const int folder = doc.addFolder("Parts");
    doc.setBodyColor(box, kRed);
    doc.setBodyFolder(box, folder);
    stepAs<PrimitiveOp>(hist, 0)->setBoxExtents(40, 40, 40);
    ASSERT_TRUE(hist.editStep(0, doc, /*transactional=*/true));
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    const int now = doc.getAllBodyIds().front();
    EXPECT_TRUE(doc.getBodyColor(now) == kRed);
    EXPECT_EQ(doc.getBodyFolder(now), folder);
}

TEST(BodyNameOnEdit, PrimitiveUpstreamOfBoolean) {
    Document doc;
    History hist;
    const int box = addBox(doc, hist, 30, 30, 30);
    const int cutter = addExtrude(doc, hist, 10, 10, 5, 60);
    ASSERT_GE(box, 0);
    ASSERT_GE(cutter, 0);
    doc.setBodyName(box, "Plate");
    ASSERT_TRUE(addSubtract(doc, hist, box, cutter));
    stepAs<PrimitiveOp>(hist, 0)->setBoxExtents(40, 40, 40);
    ASSERT_TRUE(hist.editStep(0, doc, /*transactional=*/true));
    EXPECT_NEAR(heightOf(doc, box), 40, 0.01);
    EXPECT_EQ(doc.getBodyName(box), "Plate");
}

// After a refused edit the step must still own its body: undo removes it.
TEST(BodyNameOnEdit, PrimitiveRefusedEditThenUndo) {
    Document doc;
    History hist;
    const int box = addBox(doc, hist, 30, 30, 30);
    ASSERT_GE(box, 0);
    doc.setBodyName(box, "Plate");
    ASSERT_TRUE(hist.pushOperation(std::make_unique<RunsOnceOp>(), doc));
    stepAs<PrimitiveOp>(hist, 0)->setBoxExtents(40, 40, 40);
    ASSERT_FALSE(hist.editStep(0, doc, /*transactional=*/true));
    EXPECT_EQ(doc.getBodyName(box), "Plate");
    ASSERT_TRUE(hist.undo(doc));
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_TRUE(doc.getAllBodyIds().empty());
}

// ---- Guards -----------------------------------------------------------------

// After a reopen the name of a consumed tool is not in the file, so undo of the
// boolean has to make one up. A made-up name must not stick to the body: once
// its own step runs again it is "Extrude", as before.
TEST(BodyNameGuard, MadeUpToolNameDoesNotStick) {
    Document doc, doc2;
    History hist, hist2;
    const int plate = addExtrude(doc, hist, 0, 0, 30, 10);
    const int cutter = addExtrude(doc, hist, 10, 10, 5, 40);
    ASSERT_GE(plate, 0);
    ASSERT_GE(cutter, 0);
    ASSERT_TRUE(addSubtract(doc, hist, plate, cutter));
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));
    ASSERT_TRUE(hist2.undo(doc2));   // boolean
    ASSERT_TRUE(hist2.undo(doc2));   // cutter's extrude
    ASSERT_TRUE(hist2.redo(doc2));   // cutter's extrude
    EXPECT_EQ(doc2.getBodyName(cutter), "Extrude");
}

// Push a 10 x 10 face up by 5 into a new body; returns the body id.
static int addPush(Document& doc, History& hist) {
    auto op = std::make_unique<PushPullOp>();
    op->setTargets({{BRepBuilderAPI_MakeFace(
                         gp_Pln(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), 0, 10, 0, 10).Face(),
                     -1}});
    op->setDistance(5);
    if (!hist.pushOperation(std::move(op), doc)) return -1;
    return doc.getAllBodyIds().back();
}

static bool editPush(Document& doc, History& hist, double distance) {
    stepAs<PushPullOp>(hist, 0)->setDistance(distance);
    return hist.editStep(0, doc, /*transactional=*/true);
}

// A name the app chose still follows the step, more than once.
TEST(BodyNameGuard, DefaultNameStillFollowsTheStep) {
    Document doc;
    History hist;
    const int id = addPush(doc, hist);
    ASSERT_GE(id, 0);
    ASSERT_EQ(doc.getBodyName(id), "Push");
    ASSERT_TRUE(editPush(doc, hist, -5));
    EXPECT_EQ(doc.getBodyName(id), "Pull");
    ASSERT_TRUE(editPush(doc, hist, 5));
    EXPECT_EQ(doc.getBodyName(id), "Push");
}

// The rename box writes the name back when it closes, also with no change. So
// does the undo of a delete. Neither makes it a name the user typed.
TEST(BodyNameGuard, SameNameWrittenBackIsStillADefault) {
    Document doc;
    History hist;
    const int id = addPush(doc, hist);
    ASSERT_GE(id, 0);
    doc.setBodyName(id, "Push");
    ASSERT_TRUE(editPush(doc, hist, -5));
    EXPECT_EQ(doc.getBodyName(id), "Pull");

    auto del = std::make_unique<DeleteOp>();
    del->setBodyId(id);
    ASSERT_TRUE(hist.pushOperation(std::move(del), doc));
    ASSERT_TRUE(hist.undo(doc));
    ASSERT_TRUE(editPush(doc, hist, 5));
    EXPECT_EQ(doc.getBodyName(id), "Push");
}

// A body made while the count was lower must not share an id with a copy that
// comes back.
TEST(BodyNameGuard, PatternCountBackUpLeavesNewerBodiesAlone) {
    Document doc;
    History hist;
    ASSERT_NO_FATAL_FAILURE(buildPattern(doc, hist, 4));
    ASSERT_TRUE(editCount(doc, hist, 2));
    const int other = addExtrude(doc, hist, 100, 100, 5, 7);
    ASSERT_GE(other, 0);
    doc.setBodyName(other, "Other");
    ASSERT_TRUE(editCount(doc, hist, 4));
    EXPECT_EQ(doc.getAllBodyIds().size(), 9u);
    EXPECT_EQ(bodyAt(doc, 100, 100), other);
    EXPECT_NEAR(heightOf(doc, other), 7, 0.01);
}

// Renamed away and back: now the user did choose it, also if a step uses the
// same word.
TEST(BodyNameOnEdit, TypedNameThatIsAlsoADefault) {
    Document doc;
    History hist;
    const int id = addPush(doc, hist);
    ASSERT_GE(id, 0);
    doc.setBodyName(id, "Extrude");
    ASSERT_TRUE(editPush(doc, hist, -5));
    EXPECT_EQ(doc.getBodyName(id), "Extrude");
    doc.setBodyName(id, "Pull");
    ASSERT_TRUE(editPush(doc, hist, 5));
    EXPECT_EQ(doc.getBodyName(id), "Pull");
}

// The same source twice must still give every copy a body of its own.
TEST(BodyNameGuard, PatternWithARepeatedSourceKeepsAllCopies) {
    Document doc;
    History hist;
    const int a = doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 5, 5, 5).Shape(), "A");
    auto op = std::make_unique<PatternOp>();
    op->setBodies({a, a});
    op->setCount(3);
    op->setLinearSpacing(10, 0, 0);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 5u);
    ASSERT_TRUE(editCount(doc, hist, 4));
    EXPECT_EQ(doc.getAllBodyIds().size(), 7u);
}
