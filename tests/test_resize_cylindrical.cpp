// ResizeCylindricalOp (Edit Diameter) must confine its change to the resized
// segment. Shrinking one segment of a STEPPED rod used to pad the annular cut
// over the whole body, carving the [newR,oldR] shell out of a LARGER coaxial
// neighbour and turning it into a tube (Steve's gift-box bolt: an 11mm end
// resized to 10.8 hollowed the adjacent 13mm section to an ID-11mm tube).
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/ResizeCylindricalOp.h"
#include "modeling/Sketch.h"

#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pln.hxx>

#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {
bool solidAt(const TopoDS_Shape& s, double x, double y, double z) {
    BRepClass3d_SolidClassifier c(s, gp_Pnt(x, y, z), 1e-6);
    return c.State() == TopAbs_IN;
}
} // namespace

TEST(ResizeCylindrical, ShrinkEndKeepsLargerNeighbourSolid) {
    // 13mm section (r6.5) [0,20] + 11mm end (r5.5) [20,32], one solid.
    TopoDS_Shape big = BRepPrimAPI_MakeCylinder(6.5, 20.0).Shape();
    TopoDS_Shape end = BRepPrimAPI_MakeCylinder(
        gp_Ax2(gp_Pnt(0, 0, 20), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)),
        5.5, 12.0).Shape();
    TopoDS_Shape rod = BRepAlgoAPI_Fuse(big, end).Shape();
    Document doc;
    int id = doc.addBody(rod, "rod");

    ResizeCylindricalOp op;
    op.setBody(id);
    op.setAxis(gp_Ax2(gp_Pnt(0, 0, 20), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
    op.setHeight(12.0);
    op.setOldRadii(5.5, 5.5);
    op.setNewRadii(5.4, 5.4);   // 11mm -> 10.8mm
    op.setIsHole(false);
    ASSERT_TRUE(op.execute(doc));
    TopoDS_Shape res = doc.getBody(id);
    ASSERT_FALSE(res.IsNull());
    EXPECT_TRUE(BRepCheck_Analyzer(res).IsValid());

    // The 11mm end IS shrunk to r5.4: solid just inside, void just outside.
    EXPECT_TRUE(solidAt(res, 5.35, 0, 26)) << "end core removed";
    EXPECT_FALSE(solidAt(res, 5.45, 0, 26)) << "end not shrunk";
    // The 13mm neighbour stays a SOLID rod - no internal void ring.
    EXPECT_TRUE(solidAt(res, 5.45, 0, 10))
        << "neighbour hollowed into a tube (the bug)";
    EXPECT_TRUE(solidAt(res, 0.0, 0, 10)) << "neighbour core gone";
    EXPECT_TRUE(solidAt(res, 6.0, 0, 10)) << "neighbour wall gone";
}

TEST(ResizeCylindrical, ShrinkStandaloneRodStillWorks) {
    // A plain rod (both ends free flat caps) must still shrink cleanly - the
    // free-end padding path.
    TopoDS_Shape rod = BRepPrimAPI_MakeCylinder(5.5, 20.0).Shape();
    Document doc;
    int id = doc.addBody(rod, "rod");
    ResizeCylindricalOp op;
    op.setBody(id);
    op.setAxis(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
    op.setHeight(20.0);
    op.setOldRadii(5.5, 5.5);
    op.setNewRadii(5.4, 5.4);
    op.setIsHole(false);
    ASSERT_TRUE(op.execute(doc));
    TopoDS_Shape res = doc.getBody(id);
    EXPECT_TRUE(BRepCheck_Analyzer(res).IsValid());
    EXPECT_TRUE(solidAt(res, 5.35, 0, 10));
    EXPECT_FALSE(solidAt(res, 5.45, 0, 10));
}

// ---- The body is built again after an earlier step changed ----
// The step kept the place, the length and the radius the cylinder had when it was
// picked. A shaft made shorter in the first step kept its old length as a thin tube, one
// made longer changed its diameter half way, and a moved one got a ring beside it.
namespace {
struct Scene {
    std::unique_ptr<Document> doc = std::make_unique<Document>();
    std::unique_ptr<History> hist = std::make_unique<History>();
    std::shared_ptr<Sketch> circle;   // of the shaft, or of the hole
    int centre = -1, circleId = -1, body = -1;
    ExtrudeOp* first = nullptr;       // the step with the height
};
struct Want { bool hole; double radius, bottom, top; };

// A shaft, or a plate with a hole through it, and the diameter of that cylinder changed.
void build(Scene& s, const Want& w, double height, double x, double radius = 7.5) {
    auto extrude = [&](std::shared_ptr<Sketch> sk, double z, double h, bool cut) {
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, z), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        auto op = std::make_unique<ExtrudeOp>();
        ExtrudeOp* raw = op.get();
        const int id = s.doc->addSketch(sk);
        op->setSketchSource(id);
        op->setDistance(h);
        if (cut) { op->setMode(ExtrudeMode::Subtract); op->setTargetBody(s.body); }
        EXPECT_TRUE(op->rebuildProfileFromSketch(*s.doc));
        EXPECT_TRUE(s.hist->pushOperation(std::move(op), *s.doc));
        if (sk == s.circle) s.circleId = id;
        return raw;
    };
    s.circle = std::make_shared<Sketch>();
    s.centre = s.circle->addPoint({static_cast<float>(x), 0});
    s.circle->addCircle(s.centre, static_cast<float>(radius));
    if (w.hole) {
        auto plate = std::make_shared<Sketch>();
        plate->addRectangle({-30, -30}, {40, 30});
        s.first = extrude(plate, 0, height, false);
        s.body = s.doc->getAllBodyIds().front();
        extrude(s.circle, -1, 60, true);
    } else {
        s.first = extrude(s.circle, 0, height, false);
        s.body = s.doc->getAllBodyIds().front();
    }
    auto op = std::make_unique<ResizeCylindricalOp>();
    op->setBody(s.body);
    op->setAxis(gp_Ax2(gp_Pnt(x, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
    op->setHeight(height);
    op->setOldRadii(radius, radius);
    op->setNewRadii(w.bottom, w.top);
    op->setIsHole(w.hole);
    EXPECT_TRUE(s.hist->pushOperation(std::move(op), *s.doc));
}
void expectSameBody(const Scene& a, const Scene& b) {
    GProp_GProps ga, gb;
    BRepGProp::VolumeProperties(a.doc->getBody(a.body), ga);
    BRepGProp::VolumeProperties(b.doc->getBody(b.body), gb);
    EXPECT_NEAR(ga.Mass(), gb.Mass(), 1e-3 * gb.Mass());
    EXPECT_LT(ga.CentreOfMass().Distance(gb.CentreOfMass()), 1e-2);
    Bnd_Box ba, bb;
    BRepBndLib::AddOptimal(a.doc->getBody(a.body), ba, Standard_False, Standard_False);
    BRepBndLib::AddOptimal(b.doc->getBody(b.body), bb, Standard_False, Standard_False);
    EXPECT_LT(ba.CornerMin().Distance(bb.CornerMin()), 1e-3);
    EXPECT_LT(ba.CornerMax().Distance(bb.CornerMax()), 1e-3);
}
const std::vector<Want>& wants() {
    static const std::vector<Want> w = {
        {false, 7.5, 9, 9},   {false, 7.5, 6, 6},   {false, 7.5, 9, 8},   {false, 7.5, 6, 5},
        {false, 7.5, 7.5, 5}, {true, 7.5, 9, 9},    {true, 7.5, 6, 6},    {true, 7.5, 9, 8},
        {true, 7.5, 6, 5},    {true, 7.5, 7.5, 9}};
    return w;
}
std::string say(const Want& w) {
    return std::string(w.hole ? "hole" : "shaft") + " to " + std::to_string(w.bottom) + " / " +
           std::to_string(w.top);
}
} // namespace

TEST(ResizeCylindricalFollows, TheHeightOfAnEarlierStep) {
    for (const Want& w : wants())
        for (double height : {30.0, 12.0}) {
            SCOPED_TRACE(say(w) + ", height 20 to " + std::to_string(height));
            Scene s, fresh;
            build(s, w, 20, 0);
            s.first->setDistance(height);
            ASSERT_TRUE(s.hist->editStep(0, *s.doc, true));
            build(fresh, w, height, 0);
            expectSameBody(s, fresh);
            // And back: exactly what it was.
            s.first->setDistance(20);
            ASSERT_TRUE(s.hist->editStep(0, *s.doc, true));
            Scene before;
            build(before, w, 20, 0);
            expectSameBody(s, before);
        }
}

TEST(ResizeCylindricalFollows, ACircleThatMovesOrChangesItsSize) {
    for (const Want& w : wants())
        for (bool bigger : {false, true}) {
            SCOPED_TRACE(say(w) + (bigger ? ", the circle bigger" : ", the circle moved"));
            Scene s, fresh;
            build(s, w, 20, 0);
            const double radius = bigger ? 8.2 : 7.5, x = bigger ? 0 : 6;
            if (bigger) s.circle->setCircleRadius(s.circle->getCircles().front().id, 8.2);
            else s.circle->movePoint(s.centre, {6, 0});
            const int step = w.hole ? 1 : 0;
            auto* op = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(s.hist->getStep(step)));
            ASSERT_TRUE(op && op->rebuildProfileFromSketch(*s.doc));
            ASSERT_TRUE(s.hist->editStep(step, *s.doc, true));
            Want then = w;
            if (w.bottom == w.radius) then.bottom = radius;   // the end nobody changed
            if (w.top == w.radius) then.top = radius;
            build(fresh, then, 20, x, radius);
            expectSameBody(s, fresh);
        }
}

// The cylinder is made just as wide as the changed diameter, and back. For that while the
// numbers say "not changed", and the diameter was forgotten.
TEST(ResizeCylindricalFollows, ThroughTheSameDiameterAndBack) {
    for (const Want& w : wants())
        for (bool openedBetween : {false, true}) {
            SCOPED_TRACE(say(w) + (openedBetween ? ", saved and opened in between" : ""));
            Scene s, before;
            build(s, w, 20, 0);
            build(before, w, 20, 0);
            const int step = w.hole ? 1 : 0, last = s.hist->currentStep();
            const auto circle = [&](double radius) {
                s.circle->setCircleRadius(s.circle->getCircles().front().id, radius);
                auto* op = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(s.hist->getStep(step)));
                return op && op->rebuildProfileFromSketch(*s.doc) && s.hist->editStep(step, *s.doc, true);
            };
            ASSERT_TRUE(circle(w.top));
            if (openedBetween) {
                auto* op = dynamic_cast<ResizeCylindricalOp*>(const_cast<Operation*>(s.hist->getStep(last)));
                Operation::ReloadState state;
                state.modifiedBefore = op->captureDiff().modifiedBefore;
                ResizeCylindricalOp opened;
                ASSERT_TRUE(opened.deserializeParams(op->serializeParams()));
                ASSERT_TRUE(opened.rehydrateFromReload(state, *s.doc));
                *op = opened;
            }
            ASSERT_TRUE(circle(w.radius));
            expectSameBody(s, before);
        }
}

// The file has the numbers and not the face: the opened step finds it on the body it
// was made on, and goes on from there.
TEST(ResizeCylindricalFollows, AfterAProjectWasOpenedAgain) {
    for (const Want& w : wants()) {
        SCOPED_TRACE(say(w));
        Scene s, longer;
        build(s, w, 20, 0);
        build(longer, w, 30, 0);
        const int step = s.hist->currentStep();
        const Operation* made = s.hist->getStep(step);
        ResizeCylindricalOp opened;
        ASSERT_TRUE(opened.deserializeParams(made->serializeParams()));
        Operation::ReloadState state;
        state.modifiedBefore = made->captureDiff().modifiedBefore;
        ASSERT_TRUE(opened.rehydrateFromReload(state, *s.doc));

        // The longer body, before its diameter was changed.
        Scene now;
        now.body = longer.body;
        now.doc->putBody(now.body, longer.hist->getStep(step)->captureDiff().modifiedBefore.front().second, "b");
        ASSERT_TRUE(opened.execute(*now.doc));
        expectSameBody(now, longer);
    }
}
