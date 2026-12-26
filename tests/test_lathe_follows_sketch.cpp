// A lathe part is moved by moving the sketch that builds it: the body is made again from
// the sketch at the new place. The axis is no part of the sketch and stayed behind, so a
// ring of 20 mm that was dragged 50 mm to the side became one of 120 mm.
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"
#include "modeling/SketchTransformOp.h"

#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

struct Lathe {
    std::unique_ptr<Document> doc = std::make_unique<Document>();
    std::unique_ptr<History> hist = std::make_unique<History>();
    int sketch = -1, body = -1;

    GProp_GProps mass() const {
        GProp_GProps g;
        BRepGProp::VolumeProperties(doc->getBody(body), g);
        return g;
    }
    // What the app does after a sketch was moved.
    bool follow() {
        const int first = rederiveSketchDrivenOps(*hist, *doc, sketch);
        return first >= 0 && hist->editStep(first, *doc, true);
    }
    bool move(const gp_Trsf& t) {
        auto op = std::make_unique<SketchTransformOp>();
        op->setSketch(sketch);
        op->setTransform(t);
        return hist->pushOperation(std::move(op), *doc) && follow();
    }
};

// A ring around z, 4 to 10 mm and 15 mm high, turned by `angle`; or a groove in a block.
void build(Lathe& l, double angle, bool groove) {
    if (groove) {
        auto block = std::make_shared<Sketch>();
        block->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        block->addRectangle({-200, -200}, {200, 200});
        auto e = std::make_unique<ExtrudeOp>();
        e->setSketchSource(l.doc->addSketch(block));
        e->setDistance(30);
        ASSERT_TRUE(e->rebuildProfileFromSketch(*l.doc));
        ASSERT_TRUE(l.hist->pushOperation(std::move(e), *l.doc));
        l.body = l.doc->getAllBodyIds().front();
    }
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0))));
    sk->addRectangle({4, 0}, {10, 15});
    l.sketch = l.doc->addSketch(sk);
    auto op = std::make_unique<RevolveOp>();
    op->setProfile(RevolveOp::profileFromSketch(*sk));
    op->setSketchSource(l.sketch);
    op->setAxis(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)));
    op->setAngle(angle);
    if (groove) { op->setMode(RevolveMode::Subtract); op->setTargetBody(l.body); }
    ASSERT_TRUE(l.hist->pushOperation(std::move(op), *l.doc));
    if (!groove) l.body = l.doc->getAllBodyIds().front();
}

std::vector<std::pair<std::string, gp_Trsf>> moves() {
    std::vector<std::pair<std::string, gp_Trsf>> m(4);
    m[0].first = "to the side"; m[0].second.SetTranslation(gp_Vec(50, 0, 0));
    m[1].first = "across its plane"; m[1].second.SetTranslation(gp_Vec(0, 30, 0));
    m[2].first = "turned about z"; m[2].second.SetRotation(gp_Ax1(gp_Pnt(20, 0, 0), gp_Dir(0, 0, 1)), 1.0);
    m[3].first = "tipped over"; m[3].second.SetRotation(gp_Ax1(gp_Pnt(5, 7, 0), gp_Dir(1, 0, 0)), M_PI / 2);
    return m;
}

} // namespace

TEST(LatheFollowsSketch, AMoveKeepsTheSizeAndTakesTheAxisAlong) {
    for (double angle : {360.0, 200.0})
        for (const auto& [name, t] : moves()) {
            SCOPED_TRACE(name + ", " + std::to_string(angle));
            Lathe l;
            build(l, angle, false);
            ASSERT_FALSE(HasFatalFailure());
            const GProp_GProps before = l.mass();
            ASSERT_TRUE(l.move(t));
            EXPECT_NEAR(l.mass().Mass(), before.Mass(), 1e-6 * before.Mass());
            EXPECT_LT(l.mass().CentreOfMass().Distance(before.CentreOfMass().Transformed(t)), 1e-5);
            EXPECT_TRUE(BRepCheck_Analyzer(l.doc->getBody(l.body)).IsValid());

            // A second move, then both undone one by one.
            ASSERT_TRUE(l.move(t));
            EXPECT_LT(l.mass().CentreOfMass().Distance(
                          before.CentreOfMass().Transformed(t).Transformed(t)), 1e-5);
            ASSERT_TRUE(l.hist->undo(*l.doc) && l.follow());
            ASSERT_TRUE(l.hist->undo(*l.doc) && l.follow());
            EXPECT_NEAR(l.mass().Mass(), before.Mass(), 1e-6 * before.Mass());
            EXPECT_LT(l.mass().CentreOfMass().Distance(before.CentreOfMass()), 1e-5);
        }
}

TEST(LatheFollowsSketch, AGrooveKeepsItsSize) {
    Lathe l;
    build(l, 360, true);
    ASSERT_FALSE(HasFatalFailure());
    const double before = l.mass().Mass();
    gp_Trsf t;
    t.SetTranslation(gp_Vec(50, 20, 0));
    ASSERT_TRUE(l.move(t));
    EXPECT_NEAR(l.mass().Mass(), before, 1e-6 * before);
}

TEST(LatheFollowsSketch, AfterAProjectWasOpenedAgain) {
    for (bool older : {false, true}) {
        SCOPED_TRACE(older ? "a file of 1.8.0" : "a new file");
        Lathe l;
        build(l, 360, false);
        ASSERT_FALSE(HasFatalFailure());
        const GProp_GProps before = l.mass();
        gp_Trsf t;
        t.SetTranslation(gp_Vec(50, 0, 0));
        ASSERT_TRUE(l.move(t));
        std::string params = l.hist->getStep(0)->serializeParams();
        if (older) params.erase(params.find(";frame="));
        Operation::ReloadState state;
        state.created = {l.body};
        auto opened = std::make_unique<RevolveOp>();
        ASSERT_TRUE(opened->deserializeParams(params));
        ASSERT_TRUE(opened->rehydrateFromReload(state, *l.doc));
        l.hist = std::make_unique<History>();
        l.hist->pushExecuted(std::move(opened), *l.doc);
        ASSERT_TRUE(l.move(t));
        EXPECT_NEAR(l.mass().Mass(), before.Mass(), 1e-6 * before.Mass());
        EXPECT_NEAR(l.mass().CentreOfMass().X(), 100, 1e-5);
    }
}

// An end of a lathe part lies on the sketch line that touches the axis, and Push/Pull knew
// it by that line. With the profile moved off the axis the line is somewhere else: the face
// was not found, and the outline of the old one was pushed into the new body. The next
// change of any value then gave another part.
TEST(LatheFollowsSketch, PushPullFindsTheEndOfALatheMovedOffItsAxis) {
    auto make = [](Lathe& l, double shift, int face, double distance) {
        auto sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(60, 30, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0))));
        sk->addRectangle({float(shift), 0}, {float(6 + shift), 5});
        l.sketch = l.doc->addSketch(sk);
        auto op = std::make_unique<RevolveOp>();
        op->setProfile(RevolveOp::profileFromSketch(*sk));
        op->setSketchSource(l.sketch);
        op->setAxis(gp_Ax1(gp_Pnt(60, 30, 0), gp_Dir(0, 0, 1)));
        op->setAngle(90);
        if (!l.hist->pushOperation(std::move(op), *l.doc)) return false;
        l.body = l.doc->getAllBodyIds().front();
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(l.doc->getBody(l.body), TopAbs_FACE, faces);
        if (face > faces.Extent()) return false;
        PushPullOp::Target t;
        t.sourceBodyId = l.body;
        t.profile = TopoDS::Face(faces(face));
        auto push = std::make_unique<PushPullOp>();
        push->setTargets({t});
        push->setDistance(distance);
        return l.hist->pushOperation(std::move(push), *l.doc);
    };
    int tried = 0;
    for (int face = 1; face <= 5; ++face)
        for (double distance : {-2.0, 2.0}) {
            SCOPED_TRACE("face " + std::to_string(face) + " by " + std::to_string(distance));
            Lathe l;
            if (!make(l, 0, face, distance)) continue;
            ++tried;
            const auto live = l.doc->getSketch(l.sketch);
            const auto before = std::make_shared<Sketch>(*live);
            for (const auto& p : before->getPoints())
                live->movePoint(p.id, {p.pos.x + 1.5f, p.pos.y});
            auto edit = std::make_unique<SketchEditOp>(live, before, std::make_shared<Sketch>(*live));
            edit->setSketchId(l.sketch);
            ASSERT_TRUE(l.hist->pushOperation(std::move(edit), *l.doc));
            const int first = rederiveSketchDrivenOps(*l.hist, *l.doc, l.sketch);
            ASSERT_GE(first, 0);
            pinSketchesForReplay(*l.hist, *l.doc, {l.sketch}, first);
            ASSERT_TRUE(l.hist->editStep(first, *l.doc, true));
            l.doc->clearCascadeSketchOverrides();
            const double once = l.mass().Mass();
            ASSERT_TRUE(l.hist->editStep(0, *l.doc, true));
            EXPECT_NEAR(l.mass().Mass(), once, 1e-6) << "Apply Changes without a change";
            EXPECT_TRUE(BRepCheck_Analyzer(l.doc->getBody(l.body)).IsValid());
        }
    EXPECT_GE(tried, 6);
}
