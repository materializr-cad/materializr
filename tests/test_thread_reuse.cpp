// A fillet added or changed away from a thread must not cut the thread again
// (#230: tens of seconds per edit). The finished thread is carried over to the
// edited body instead, with the same result; anything near the thread still
// gets a fresh cut.
//
// The recut hook stands in for the app's worker: it counts the cuts asked for.

#include "core/Document.h"
#include "core/History.h"
#include "modeling/FilletOp.h"
#include "modeling/ThreadOp.h"
#include "modeling/ThreadReuse.h"

#include <gtest/gtest.h>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

double volumeOf(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

gp_Ax2 up(double z) { return gp_Ax2(gp_Pnt(0, 0, z), gp_Dir(0, 0, 1)); }

// A wheel (radius 30, z 0..10) with a boss on top (radius 10, z 10..14) and
// lugs out to x = +-45.
TopoDS_Shape plainHub() {
    static const TopoDS_Shape hub = [] {
        TopoDS_Shape b = BRepAlgoAPI_Fuse(
            BRepPrimAPI_MakeCylinder(30, 10).Shape(),
            BRepPrimAPI_MakeCylinder(up(10), 10, 4).Shape()).Shape();
        return BRepAlgoAPI_Fuse(b, BRepPrimAPI_MakeBox(
            gp_Pnt(-45, -6, 1), gp_Pnt(45, 6, 9)).Shape()).Shape();
    }();
    return hub;
}

std::unique_ptr<ThreadOp> hubThread(int body) {
    auto t = std::make_unique<ThreadOp>();
    t->setBody(body);
    t->setAxis(gp_Ax2(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
    t->setRadius(10);
    t->setLength(4);
    t->setPitch(2);
    t->setDepth(1.2);
    t->setIsHole(false);
    return t;
}

const TopoDS_Shape& threadedHub() {   // the one real cut, shared
    static const TopoDS_Shape s = hubThread(0)->buildResult(plainHub());
    return s;
}

// The upright edges at the lug ends, both ends of them outside the wheel.
std::vector<TopoDS_Edge> lugEdges(const TopoDS_Shape& body) {
    std::vector<TopoDS_Edge> out;
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(body, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(m(i));
        BRepAdaptor_Curve c(e);
        const gp_Pnt a = c.Value(c.FirstParameter());
        const gp_Pnt b = c.Value(c.LastParameter());
        if (std::abs(std::abs(a.X()) - 45) < 1e-6 &&
            std::hypot(a.X() - b.X(), a.Y() - b.Y()) < 1e-6)
            out.push_back(e);
    }
    return out;
}

// The full circle of this radius at this height.
TopoDS_Edge circleEdge(const TopoDS_Shape& body, double r, double z) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(body, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i) {
        BRepAdaptor_Curve c(TopoDS::Edge(m(i)));
        if (c.GetType() != GeomAbs_Circle) continue;
        if (std::abs(c.Circle().Radius() - r) < 1e-6 &&
            std::abs(c.Circle().Location().Z() - z) < 1e-6)
            return TopoDS::Edge(m(i));
    }
    return {};
}

std::unique_ptr<FilletOp> filletOp(int body, std::vector<TopoDS_Edge> e, double r) {
    auto f = std::make_unique<FilletOp>();
    f->setBody(body);
    f->setEdges(e);
    f->setRadius(r);
    return f;
}

TopoDS_Shape filleted(const TopoDS_Shape& b, const std::vector<TopoDS_Edge>& es,
                      double r) {
    BRepFilletAPI_MakeFillet f(b);
    for (const TopoDS_Edge& e : es) f.Add(r, e);
    f.Build();
    return f.Shape();
}

class ThreadReuse : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_FALSE(threadedHub().IsNull());
        body = doc.addBody(plainHub(), "hub");
        auto t = hubThread(body);
        t->setPrecomputedResult(threadedHub());
        ASSERT_TRUE(history.pushOperation(std::move(t), doc));
        ThreadOp::setAsyncRecutHook([this](ThreadOp&, Document&) {
            ++cuts;
            return true;
        });
    }
    void TearDown() override { ThreadOp::setAsyncRecutHook(nullptr); }

    double grooves() const {
        return volumeOf(plainHub()) - volumeOf(threadedHub());
    }
    // The body is `plain` with exactly the old grooves in it.
    void expectCarried(const TopoDS_Shape& plain) {
        const TopoDS_Shape now = doc.getBody(body);
        EXPECT_EQ(cuts, 0) << "the thread was cut again";
        EXPECT_TRUE(BRepCheck_Analyzer(now).IsValid());
        EXPECT_NEAR(volumeOf(now), volumeOf(plain) - grooves(), 0.05);
    }

    Document doc;
    History history;
    int body = -1;
    int cuts = 0;
};

} // namespace

TEST_F(ThreadReuse, FilletElsewhereKeepsTheThread) {
    ASSERT_TRUE(history.insertStepAndReplay(
        0, filletOp(body, lugEdges(plainHub()), 1.0), doc));
    expectCarried(filleted(plainHub(), lugEdges(plainHub()), 1.0));
}

TEST_F(ThreadReuse, ChangingThatFilletKeepsItEachTime) {
    ASSERT_TRUE(history.insertStepAndReplay(
        0, filletOp(body, lugEdges(plainHub()), 1.0), doc));
    for (double r : {2.5, 0.5, 2.0}) {
        auto* f = const_cast<FilletOp*>(dynamic_cast<const FilletOp*>(history.getStep(0)));
        ASSERT_NE(f, nullptr);
        f->setRadius(r);
        ASSERT_TRUE(history.editStep(0, doc));
        expectCarried(filleted(plainHub(), lugEdges(plainHub()), r));
    }
}

TEST_F(ThreadReuse, FilletOnTheShoulderRimKeepsTheThread) {
    // The wheel's top face is both filleted at its rim and met by the thread.
    const TopoDS_Edge rim = circleEdge(plainHub(), 30, 10);
    ASSERT_FALSE(rim.IsNull());
    ASSERT_TRUE(history.insertStepAndReplay(0, filletOp(body, {rim}, 0.5), doc));
    expectCarried(filleted(plainHub(), {rim}, 0.5));
}

TEST_F(ThreadReuse, UndoAndRedoKeepIt) {
    ASSERT_TRUE(history.undo(doc));
    EXPECT_NEAR(volumeOf(doc.getBody(body)), volumeOf(plainHub()), 1e-3);
    ASSERT_TRUE(history.redo(doc));
    expectCarried(plainHub());
}

TEST_F(ThreadReuse, WorksOnAReloadedStep) {
    auto fresh = std::make_unique<ThreadOp>();
    const auto* old = history.getStep(0);
    ASSERT_TRUE(fresh->deserializeParams(old->serializeParams()));
    Operation::ReloadState state;
    state.modifiedBefore.push_back({body, plainHub()});
    ASSERT_TRUE(fresh->rehydrateFromReload(state, doc));
    ASSERT_TRUE(fresh->undo(doc));
    ASSERT_TRUE(fresh->execute(doc));
    expectCarried(plainHub());
}

// Save and open the thread step again, as the app does.
static std::unique_ptr<ThreadOp> reopened(const Operation& step, int body, Document& doc) {
    auto fresh = std::make_unique<ThreadOp>();
    Operation::ReloadState state;
    state.modifiedBefore.push_back({body, plainHub()});
    if (!fresh->deserializeParams(step.serializeForSave()) ||
        !fresh->rehydrateFromReload(state, doc))
        return nullptr;
    return fresh;
}

TEST_F(ThreadReuse, SavedAndReopenedStepIsStillCarriedOver) {
    auto fresh = reopened(*history.getStep(0), body, doc);
    ASSERT_NE(fresh, nullptr);
    ASSERT_TRUE(fresh->undo(doc));
    ASSERT_TRUE(fresh->execute(doc));
    expectCarried(plainHub());
}

// #289: a setting changed without Apply is in the file, but the thread in the
// file was cut without it. Apply after the reopen must cut again.
TEST_F(ThreadReuse, ChangeSavedWithoutApplyCutsAgainAfterReopen) {
    const std::vector<std::function<void(ThreadOp&)>> changes = {
        [](ThreadOp& t) { t.setPitch(1.5); },
        [](ThreadOp& t) { t.setDepth(0.9); },
        [](ThreadOp& t) { t.setStarts(2); },
        [](ThreadOp& t) { t.setClearance(0.3); },
        [](ThreadOp& t) { t.setGrooveWidth(0.7); },
        [](ThreadOp& t) { t.setRightHanded(false); },
        [](ThreadOp& t) { t.setProfile(ThreadProfile::Square); },
    };
    const auto* step = dynamic_cast<const ThreadOp*>(history.getStep(0));
    ASSERT_NE(step, nullptr);
    for (size_t i = 0; i < changes.size(); ++i) {
        SCOPED_TRACE(i);
        for (int saves : {1, 2}) {   // the second save is of a step that never ran
            SCOPED_TRACE(saves);
            ThreadOp waiting = *step;
            changes[i](waiting);
            auto fresh = reopened(waiting, body, doc);
            ASSERT_NE(fresh, nullptr);
            if (saves == 2) fresh = reopened(*fresh, body, doc);
            ASSERT_NE(fresh, nullptr);
            EXPECT_EQ(fresh->serializeParams(), waiting.serializeParams());
            doc.updateBody(body, threadedHub());
            cuts = 0;
            ASSERT_TRUE(fresh->undo(doc));
            ASSERT_TRUE(fresh->execute(doc));
            EXPECT_EQ(cuts, 1);
        }
    }
}

TEST_F(ThreadReuse, ChangePutBackBeforeTheSaveIsCarriedOver) {
    ThreadOp step = *dynamic_cast<const ThreadOp*>(history.getStep(0));
    step.setPitch(1.5);
    step.setPitch(2.0);
    auto fresh = reopened(step, body, doc);
    ASSERT_NE(fresh, nullptr);
    ASSERT_TRUE(fresh->undo(doc));
    ASSERT_TRUE(fresh->execute(doc));
    expectCarried(plainHub());
}

TEST_F(ThreadReuse, FilletOnTheThreadedTipCutsAgain) {
    const TopoDS_Edge tip = circleEdge(plainHub(), 10, 14);
    ASSERT_FALSE(tip.IsNull());
    ASSERT_TRUE(history.insertStepAndReplay(0, filletOp(body, {tip}, 0.5), doc));
    EXPECT_EQ(cuts, 1);
}

TEST_F(ThreadReuse, FilletAtTheThreadsRootCutsAgain) {
    const TopoDS_Edge root = circleEdge(plainHub(), 10, 10);
    ASSERT_FALSE(root.IsNull());
    ASSERT_TRUE(history.insertStepAndReplay(0, filletOp(body, {root}, 0.5), doc));
    EXPECT_EQ(cuts, 1);
}

TEST_F(ThreadReuse, ChangedThreadCutsAgain) {
    auto* t = const_cast<ThreadOp*>(dynamic_cast<const ThreadOp*>(history.getStep(0)));
    ASSERT_NE(t, nullptr);
    t->setDepth(0.9);
    ASSERT_TRUE(history.editStep(0, doc));
    EXPECT_EQ(cuts, 1);
}

TEST_F(ThreadReuse, StaysCorrectWhileARecutIsPending) {
    // The hook never delivers, so the body stays plain: that plain body must
    // not be taken for a finished thread by the next edit.
    auto* t = const_cast<ThreadOp*>(dynamic_cast<const ThreadOp*>(history.getStep(0)));
    t->setDepth(0.9);
    ASSERT_TRUE(history.editStep(0, doc));
    ASSERT_TRUE(history.editStep(0, doc));
    EXPECT_EQ(cuts, 2);
    EXPECT_NEAR(volumeOf(doc.getBody(body)), volumeOf(plainHub()), 1e-3);
    // Back to the old depth: the kept cut fits again.
    t->setDepth(1.2);
    cuts = 0;
    ASSERT_TRUE(history.editStep(0, doc));
    expectCarried(plainHub());
}

// The rule itself, on shapes simple enough to know the answer to.
namespace {
ThreadZone bossZone() {
    ThreadZone z;
    z.axis = up(10);
    z.radius = 10.6;
    z.vLo = -5;
    z.vHi = 9;
    return z;
}
} // namespace

TEST(ThreadReuseRule, ShoulderChangedByBothIsPutTogether) {
    // A notch at the boss's root opens the shoulder's inner outline while the
    // edit rounds its outer one.
    const TopoDS_Shape notch = BRepAlgoAPI_Cut(
        BRepPrimAPI_MakeBox(gp_Pnt(7, -2, 9), gp_Pnt(10.4, 2, 12)).Shape(),
        BRepPrimAPI_MakeCylinder(up(0), 8, 20).Shape()).Shape();
    const TopoDS_Shape cut = BRepAlgoAPI_Cut(plainHub(), notch).Shape();
    const TopoDS_Edge rim = circleEdge(plainHub(), 30, 10);
    const TopoDS_Shape edited = filleted(plainHub(), {rim}, 0.5);
    const TopoDS_Shape got = reuseThread(plainHub(), cut, edited, bossZone());
    ASSERT_FALSE(got.IsNull());
    EXPECT_TRUE(BRepCheck_Analyzer(got).IsValid());
    EXPECT_NEAR(volumeOf(got),
                volumeOf(BRepAlgoAPI_Cut(edited, notch).Shape()), 0.02);
}

TEST(ThreadReuseRule, MovedBodyIsNotReused) {
    gp_Trsf t;
    t.SetTranslation(gp_Vec(0.5, 0, 0));
    const TopoDS_Shape moved = plainHub().Moved(TopLoc_Location(t));
    EXPECT_TRUE(reuseThread(plainHub(), threadedHub(), moved, bossZone()).IsNull());
}

TEST(ThreadReuseRule, HoleThroughTheBossIsNotReused) {
    const TopoDS_Shape bored = BRepAlgoAPI_Cut(
        plainHub(), BRepPrimAPI_MakeCylinder(up(-1), 3, 20).Shape()).Shape();
    EXPECT_TRUE(reuseThread(plainHub(), threadedHub(), bored, bossZone()).IsNull());
}

TEST(ThreadReuseRule, LeavesItsInputsAlone) {
    const TopoDS_Shape edited = filleted(plainHub(), lugEdges(plainHub()), 1.0);
    const double before = volumeOf(edited);
    ASSERT_FALSE(reuseThread(plainHub(), threadedHub(), edited, bossZone()).IsNull());
    EXPECT_TRUE(BRepCheck_Analyzer(edited).IsValid());
    EXPECT_TRUE(BRepCheck_Analyzer(threadedHub()).IsValid());
    EXPECT_DOUBLE_EQ(volumeOf(edited), before);
}
