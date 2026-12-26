// A refused Apply must not disable the step.
//
// The History panel saves the step's params as text when the step is opened.
// When the edit is refused, History puts the model and the steps back, and the
// panel then reads that text into the step so the field shows the old value.
// Reading it must not throw away what the text cannot hold (a push/pull's
// profile faces), or no later edit of the step works.
//
//  - RefusedApply:      the panel's sequence, for each step type.
//  - RefusedApplyGuard: the same without the text. It passes before the fix and
//    shows that History's own rollback is not the cause.
//  - RefusedLiveEdit:   the same text, read by History after a refused live edit.
//  - RefusedApplyOldText: the sketch changed after the panel took the text.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "core/HistoryPanelActions.h"
#include "modeling/ChamferOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FaceTweakOp.h"
#include "modeling/FilletOp.h"
#include "modeling/LoftOp.h"
#include "modeling/PatchOp.h"
#include "modeling/PrimitiveOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/ShellOp.h"
#include "modeling/Sketch.h"
#include "modeling/SweepOp.h"
#include "modeling/TaperOp.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRep_Builder.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <cmath>
#include <functional>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

using namespace materializr;

namespace {

// A last step that cannot follow the edit while `refuse` is set.
// The flag is aliased by pointer so the class stays copyable, like every step
// on History (OperationOf needs a working assignment for copyFrom).
class LaterStep : public OperationOf<LaterStep> {
public:
    explicit LaterStep(bool& refuse) : m_refuse(&refuse) {}
    bool execute(Document&) override { return !*m_refuse; }
    bool undo(Document&) override { return true; }
    std::string name() const override { return "Later"; }
    std::string description() const override { return "Later"; }
    std::string typeId() const override { return "test_later"; }
    void renderProperties() override {}
private:
    bool* m_refuse;
};

double totalVolume(const Document& doc) {
    double v = 0;
    for (int id : doc.getAllBodyIds()) {
        GProp_GProps g;
        BRepGProp::VolumeProperties(doc.getBody(id), g);
        v += g.Mass();
    }
    return v;
}

TopoDS_Wire square(double z, double w) {
    BRepBuilderAPI_MakePolygon p;
    p.Add(gp_Pnt(0, 0, z));
    p.Add(gp_Pnt(w, 0, z));
    p.Add(gp_Pnt(w, w, z));
    p.Add(gp_Pnt(0, w, z));
    p.Close();
    return p.Wire();
}

TopoDS_Face squareFace(double z, double w) { return BRepBuilderAPI_MakeFace(square(z, w)).Face(); }

int addBlock(Document& doc) {
    return doc.addBody(BRepPrimAPI_MakeBox(20.0, 20.0, 10.0).Shape(), "Block");
}

// The flat face of the body whose plane passes through z (level) or x = 20.
TopoDS_Face faceOf(const TopoDS_Shape& body, bool top) {
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        const gp_Pln pl = BRepAdaptor_Surface(TopoDS::Face(ex.Current())).Plane();
        const gp_Pnt p = pl.Location();
        const gp_Dir d = pl.Axis().Direction();
        if (top ? (std::abs(d.Z()) > 0.9 && p.Z() > 9.9) : (std::abs(d.X()) > 0.9 && p.X() > 19.9))
            return TopoDS::Face(ex.Current());
    }
    return {};
}

TopoDS_Edge firstEdge(const TopoDS_Shape& body) {
    return TopoDS::Edge(TopExp_Explorer(body, TopAbs_EDGE).Current());
}

// A square 5 wide at (x, 2).
void addSquare(Sketch& sk, float x) {
    const float y = 2.0f, w = 5.0f;
    const int p[4] = {sk.addPoint({x, y}), sk.addPoint({x + w, y}),
                      sk.addPoint({x + w, y + w}), sk.addPoint({x, y + w})};
    for (int i = 0; i < 4; ++i) sk.addLine(p[i], p[(i + 1) % 4]);
}

// Squares 5 wide in a sketch at height z, one every 10 mm.
int addSketch(Document& doc, double z, int squares) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, z), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    for (int n = 0; n < squares; ++n) addSquare(*sk, 2.0f + 10.0f * n);
    return doc.addSketch(sk);
}

std::unique_ptr<Operation> pushSketch(Document& doc, int body, double z, int squares) {
    const int sid = addSketch(doc, z, squares);
    const auto regions = doc.getSketch(sid)->buildRegions();
    std::vector<PushPullOp::Target> targets;
    for (const auto& r : regions) targets.push_back({r.face, body});
    auto op = std::make_unique<PushPullOp>();
    op->setTargets(targets);
    for (int i = 0; i < static_cast<int>(regions.size()); ++i)
        op->setSketchSource(i, sid, i, regions[i].representativePoint);
    op->setDistance(5);
    return op;
}

std::unique_ptr<Operation> pushTopFace(Document& doc, int body) {
    auto op = std::make_unique<PushPullOp>();
    op->setTargets({{faceOf(doc.getBody(body), true), body}});
    op->setDistance(5);
    return op;
}

template <class Op, class V> std::function<void(Operation&, double)> with(void (Op::*set)(V)) {
    return [set](Operation& op, double v) { (dynamic_cast<Op&>(op).*set)(static_cast<V>(v)); };
}

gp_Trsf lift(double z) {
    gp_Trsf t;
    t.SetTranslation(gp_Vec(0, 0, z));
    return t;
}

struct Case {
    const char* name;
    std::function<std::unique_ptr<Operation>(Document&, History&)> make;   // may push steps of its own first
    std::function<void(Operation&, double)> set;
    double refused;   // a value the step itself refuses; equal to `good` if there is none
    double good;
    bool changesVolume = true;   // false: the volume cannot show that `good` took effect
};
void PrintTo(const Case& c, std::ostream* os) { *os << c.name; }

const Case kCases[] = {
    {"PushRegionIntoBody", [](Document& d, History&) { return pushSketch(d, addBlock(d), 10, 1); },
     with(&PushPullOp::setDistance), 0, 8},
    {"PushTwoRegionsIntoBody", [](Document& d, History&) { return pushSketch(d, addBlock(d), 10, 2); },
     with(&PushPullOp::setDistance), 0, 8},
    {"PushRegionToNewBody", [](Document& d, History&) { return pushSketch(d, -1, 0, 1); },
     with(&PushPullOp::setDistance), 0, 8},
    {"PushFaceOfBody",
     [](Document& d, History&) { return pushTopFace(d, addBlock(d)); },
     with(&PushPullOp::setDistance), 0, 8},
    // The same on a body that a step made, so the face can have a name that lasts.
    {"PushFaceOfStepBody",
     [](Document& d, History& h) {
         auto box = std::make_unique<PrimitiveOp>();
         box->setKind(PrimitiveOp::Kind::Box);
         box->setBoxExtents(20, 20, 10);
         if (!h.pushOperation(std::move(box), d)) return std::unique_ptr<Operation>();
         return pushTopFace(d, d.getAllBodyIds().back());
     },
     with(&PushPullOp::setDistance), 0, 8},
    {"PushFaceOfExtrude",
     [](Document& d, History& h) {
         auto ext = std::make_unique<ExtrudeOp>();
         ext->setSketchSource(addSketch(d, 0, 1));
         ext->setDistance(10);
         ext->rebuildProfileFromSketch(d);
         if (!h.pushOperation(std::move(ext), d)) return std::unique_ptr<Operation>();
         return pushTopFace(d, d.getAllBodyIds().back());
     },
     with(&PushPullOp::setDistance), 0, 8},
    {"PushLooseFace",
     [](Document&, History&) {
         auto op = std::make_unique<PushPullOp>();
         op->setTargets({{squareFace(0, 10), -1}});
         op->setDistance(5);
         return op;
     },
     with(&PushPullOp::setDistance), 0, 8},
    {"Extrude",
     [](Document& d, History&) {
         auto op = std::make_unique<ExtrudeOp>();
         op->setSketchSource(addSketch(d, 0, 1));
         op->setDistance(5);
         op->rebuildProfileFromSketch(d);
         return op;
     },
     with(&ExtrudeOp::setDistance), 0, 8},
    {"ExtrudeFace",
     [](Document&, History&) {
         auto op = std::make_unique<ExtrudeOp>();
         op->setProfile(squareFace(0, 10));
         op->setDistance(5);
         return op;
     },
     with(&ExtrudeOp::setDistance), 0, 8},
    {"Revolve",
     [](Document&, History&) {
         auto op = std::make_unique<RevolveOp>();
         op->setProfile(squareFace(0, 5));
         op->setAxis(gp_Ax1(gp_Pnt(-10, 0, 0), gp_Dir(0, 1, 0)));
         op->setAngle(180);
         return op;
     },
     // 0 stands for a union without a target: angle 0 is refused only where
     // OpenCASCADE throws, and the Windows library does not.
     [](Operation& o, double v) {
         auto& op = dynamic_cast<RevolveOp&>(o);
         op.setMode(v == 0 ? RevolveMode::Union : RevolveMode::NewBody);
         if (v != 0) op.setAngle(v);
     }, 0, 90},
    {"Sweep",
     [](Document&, History&) {
         auto op = std::make_unique<SweepOp>();
         op->setProfile(squareFace(0, 5));
         BRepBuilderAPI_MakePolygon path;
         path.Add(gp_Pnt(0, 0, 0));
         path.Add(gp_Pnt(0, 0, 30));
         path.Add(gp_Pnt(20, 0, 30));
         op->setPath(path.Wire());
         return op;
     },
     with(&SweepOp::setKeepPerpendicular), 0, 0, false},
    {"Loft",
     [](Document&, History&) {
         auto op = std::make_unique<LoftOp>();
         op->addProfile(square(0, 10));
         op->addProfile(square(15, 5));
         op->addProfile(square(30, 10));
         op->setSolid(true);
         return op;
     },
     with(&LoftOp::setRuled), 1, 1},
    {"Fillet",
     [](Document& d, History&) {
         const int b = addBlock(d);
         auto op = std::make_unique<FilletOp>();
         op->setBody(b);
         op->setEdges({firstEdge(d.getBody(b))});
         op->setRadius(1);
         return op;
     },
     with(&FilletOp::setRadius), 500, 2},
    {"Chamfer",
     [](Document& d, History&) {
         const int b = addBlock(d);
         auto op = std::make_unique<ChamferOp>();
         op->setBody(b);
         op->setEdges({firstEdge(d.getBody(b))});
         op->setDistance(1);
         return op;
     },
     with(&ChamferOp::setDistance), 500, 2},
    {"Shell",
     [](Document& d, History&) {
         const int b = addBlock(d);
         auto op = std::make_unique<ShellOp>();
         op->setBody(b);
         op->addFaceToRemove(faceOf(d.getBody(b), true));
         op->setThickness(1);
         return op;
     },
     with(&ShellOp::setThickness), 0, 2},
    {"Taper",
     [](Document& d, History&) {
         const int b = addBlock(d);
         auto op = std::make_unique<TaperOp>();
         op->setBody(b);
         op->addFace(faceOf(d.getBody(b), false));
         op->setDirection(0, 0, 1);
         op->setNeutralPoint(0, 0, 0);
         op->setAngleDeg(5);
         return op;
     },
     with(&TaperOp::setAngleDeg), 0, 8},
    {"Patch",
     [](Document& d, History&) {
         // A box with no lid; the patch closes it.
         const TopoDS_Shape box = BRepPrimAPI_MakeBox(20.0, 20.0, 10.0).Shape();
         const TopoDS_Face lid = faceOf(box, true);
         BRep_Builder bb;
         TopoDS_Shell open;
         bb.MakeShell(open);
         for (TopExp_Explorer ex(box, TopAbs_FACE); ex.More(); ex.Next())
             if (!ex.Current().IsSame(lid)) bb.Add(open, ex.Current());
         std::vector<TopoDS_Edge> rim;
         for (TopExp_Explorer ex(lid, TopAbs_EDGE); ex.More(); ex.Next())
             rim.push_back(TopoDS::Edge(ex.Current()));
         auto op = std::make_unique<PatchOp>();
         op->setBody(d.addBody(open, "Open"));
         op->setEdges(rim);
         op->setContinuity(PatchOp::Continuity::Position);
         return op;
     },
     with(&PatchOp::setContinuity), 0, 0, false},
    {"FaceTweak",
     [](Document& d, History&) {
         const int b = addBlock(d);
         auto op = std::make_unique<FaceTweakOp>();
         op->setBody(b);
         op->setFace(faceOf(d.getBody(b), true));
         op->setTransform(lift(1));
         return op;
     },
     [](Operation& op, double v) { dynamic_cast<FaceTweakOp&>(op).setTransform(lift(v)); }, 0, 2},
};

struct Model {
    Document doc;
    History hist;
    bool refuseLater = false;
    double before = 0;
    int index = -1;   // the step under test

    // A step after the one under test can refuse on demand.
    void build(const Case& c) {
        std::unique_ptr<Operation> op = c.make(doc, hist);
        ASSERT_TRUE(op) << "setup: a step before it must run";
        ASSERT_TRUE(hist.pushOperation(std::move(op), doc)) << "setup: the step must run";
        index = hist.currentStep();
        ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(refuseLater), doc));
        before = totalVolume(doc);
        ASSERT_GT(before, 0);
    }
    Operation& step() { return *const_cast<Operation*>(hist.getStep(index)); }
    bool apply() { return applyStepEdit(hist, doc, index, {}); }
};

// What the good value gives when nothing was refused before it.
double expectedVolume(const Case& c) {
    Model m;
    m.build(c);
    if (::testing::Test::HasFatalFailure()) return 0;
    c.set(m.step(), c.good);
    EXPECT_TRUE(m.apply()) << "setup: the good value must work";
    if (c.changesVolume)
        EXPECT_GT(std::abs(totalVolume(m.doc) - m.before), 1e-3) << "setup: the edit must show";
    return totalVolume(m.doc);
}

void refusedThenGood(const Case& c, bool later, bool putTextBack) {
    const double expected = expectedVolume(c);
    if (::testing::Test::HasFatalFailure()) return;
    Model m;
    m.build(c);
    if (::testing::Test::HasFatalFailure()) return;
    const std::string text = m.step().serializeParams();

    m.refuseLater = later;
    c.set(m.step(), later ? c.good : c.refused);
    ASSERT_FALSE(m.apply()) << "setup: the edit must be refused";
    m.refuseLater = false;
    if (putTextBack) {
        ASSERT_TRUE(m.step().deserializeParams(text));
        EXPECT_EQ(m.step().serializeParams(), text);
    }
    EXPECT_NEAR(totalVolume(m.doc), m.before, 1e-6) << "the refused edit changed the model";

    c.set(m.step(), c.good);
    EXPECT_TRUE(m.apply()) << "the step cannot be edited any more";
    EXPECT_NEAR(totalVolume(m.doc), expected, 1e-6);
}

class RefusedApply : public ::testing::TestWithParam<Case> {};
class RefusedApplyGuard : public ::testing::TestWithParam<Case> {};
auto caseName = [](const ::testing::TestParamInfo<Case>& i) { return std::string(i.param.name); };

} // namespace

TEST_P(RefusedApply, ByTheStepItself) {
    if (GetParam().refused == GetParam().good) GTEST_SKIP() << "no value that the step refuses";
    refusedThenGood(GetParam(), false, true);
}
TEST_P(RefusedApply, ByALaterStep) { refusedThenGood(GetParam(), true, true); }

TEST_P(RefusedApplyGuard, ByTheStepItself) {
    if (GetParam().refused == GetParam().good) GTEST_SKIP() << "no value that the step refuses";
    refusedThenGood(GetParam(), false, false);
}
TEST_P(RefusedApplyGuard, ByALaterStep) { refusedThenGood(GetParam(), true, false); }

INSTANTIATE_TEST_SUITE_P(Steps, RefusedApply, ::testing::ValuesIn(kCases), caseName);
INSTANTIATE_TEST_SUITE_P(Steps, RefusedApplyGuard, ::testing::ValuesIn(kCases), caseName);

// The second reader of params text in an open project: a live edit (not
// transactional) that the step refuses. History reads the last good params and
// runs the step again, so the model must stay whole.
class RefusedLiveEdit : public ::testing::TestWithParam<Case> {};

TEST_P(RefusedLiveEdit, KeepsTheModelAndTheStep) {
    const Case& c = GetParam();
    if (c.refused == c.good) GTEST_SKIP() << "no value that the step refuses";
    const double expected = expectedVolume(c);
    if (::testing::Test::HasFatalFailure()) return;
    Model m;
    m.build(c);
    if (HasFatalFailure()) return;
    c.set(m.step(), c.refused);
    EXPECT_FALSE(m.hist.editStep(m.index, m.doc));
    EXPECT_NEAR(totalVolume(m.doc), m.before, 1e-6) << "the refused value changed the model";
    EXPECT_EQ(m.hist.lastReplayFailure(), -1);
    c.set(m.step(), c.good);
    EXPECT_TRUE(m.hist.editStep(m.index, m.doc)) << "the step cannot be edited any more";
    EXPECT_NEAR(totalVolume(m.doc), expected, 1e-6);
}
INSTANTIATE_TEST_SUITE_P(Steps, RefusedLiveEdit, ::testing::ValuesIn(kCases), caseName);

// The panel takes the text when the step is opened. A sketch edit after that can
// add a region to the push; old text must not take it away again.
TEST(RefusedApplyOldText, KeepsARegionAddedAfterTheTextWasTaken) {
    Document doc;
    History hist;
    const int block = addBlock(doc);
    ASSERT_TRUE(hist.pushOperation(pushSketch(doc, block, 10, 1), doc));
    auto& push = dynamic_cast<PushPullOp&>(*const_cast<Operation*>(hist.getStep(0)));
    const std::string text = push.serializeParams();

    // A second 5 x 5 square; the push takes it, as after a sketch edit.
    addSquare(*doc.getSketch(doc.getAllSketchIds().front()), 12.0f);
    ASSERT_TRUE(push.rebuildProfileFromSketch(doc, doc.getAllSketchIds().front(),
                                              /*adoptNewRegions=*/true));
    ASSERT_TRUE(applyStepEdit(hist, doc, 0, {}));
    ASSERT_NEAR(totalVolume(doc), 4000 + 2 * 25 * 5, 1e-6) << "setup: both squares are pushed";

    push.setDistance(0);
    ASSERT_FALSE(applyStepEdit(hist, doc, 0, {}));
    ASSERT_TRUE(push.deserializeParams(text));
    push.setDistance(8);
    EXPECT_TRUE(applyStepEdit(hist, doc, 0, {}));
    EXPECT_NEAR(totalVolume(doc), 4000 + 2 * 25 * 8, 1e-6);
}
