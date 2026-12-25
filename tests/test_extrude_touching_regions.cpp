// One extrude over two regions of a sketch that share a divider line, joined to
// or cut from a body. The profile the step is made with (the picked regions) and
// the profile a sketch edit rebuilds must both give a valid boolean.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "modeling/BooleanOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/Sketch.h"

#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <memory>

using namespace materializr;

namespace {

int faceCount(const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_FACE, m);
    return m.Extent();
}

// Two 10 x 10 regions, x 0..10 and x 10..20, on a 40 x 30 x 20 block.
struct Pair {
    Document doc;
    History hist;
    std::shared_ptr<Sketch> sk = std::make_shared<Sketch>();
    ExtrudeMode mode;
    TopoDS_Shape block;
    int sid = -1, body = -1, farLow = -1, farHigh = -1;
    double blockVolume = 40.0 * 30.0 * 20.0;

    explicit Pair(ExtrudeMode m) : mode(m) {
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        const int a = sk->addPoint({0, 0}), b = sk->addPoint({10, 0});
        const int c = sk->addPoint({10, 10}), d = sk->addPoint({0, 10});
        farLow = sk->addPoint({20, 0});
        farHigh = sk->addPoint({20, 10});
        sk->addLine(a, b); sk->addLine(b, c); sk->addLine(c, d); sk->addLine(d, a);
        sk->addLine(b, farLow); sk->addLine(farLow, farHigh); sk->addLine(farHigh, c);
        sid = doc.addSketch(sk, "Sketch");
        // A join grows out of the block's top face, a cut goes into the block.
        const double z = m == ExtrudeMode::Union ? -20 : 0;
        block = BRepPrimAPI_MakeBox(gp_Pnt(-10, -10, z), 40, 30, 20).Shape();
        body = doc.addBody(block, "Block");
    }

    TopoDS_Shape pickedRegions() const {
        BRep_Builder bb;
        TopoDS_Compound both;
        bb.MakeCompound(both);
        for (const auto& r : sk->buildRegions()) bb.Add(both, r.face);
        return both;
    }

    ExtrudeOp* extrude(const TopoDS_Shape& profile, SketchScope scope,
                       ExtrudeDirection dir = ExtrudeDirection::Normal) {
        auto op = std::make_unique<ExtrudeOp>();
        ExtrudeOp* raw = op.get();
        op->setProfile(profile);
        op->setSketchSource(sid);
        op->setSketchScope(scope);
        op->setDistance(5);
        op->setDirection(dir);
        op->setMode(mode);
        op->setTargetBody(body);
        return hist.pushOperation(std::move(op), doc) ? raw : nullptr;
    }

    // What a sketch edit does in the app: derive the profiles again, replay.
    bool cascade() {
        const int first = rederiveSketchDrivenOps(hist, doc, sid);
        return first >= 0 && hist.editStep(first, doc, /*transactional=*/true);
    }

    // Joins `other` to the block, or cuts it from the block.
    bool combine(int other) {
        auto op = std::make_unique<BooleanOp>();
        op->setTargetBodyId(body);
        op->setToolBodyId(other);
        op->setMode(mode == ExtrudeMode::Union ? BooleanMode::Union : BooleanMode::Subtract);
        return hist.pushOperation(std::move(op), doc);
    }

    void expectChangedBy(double volume) const {
        GProp_GProps g;
        BRepGProp::VolumeProperties(doc.getBody(body), g);
        EXPECT_NEAR(std::abs(g.Mass() - blockVolume), volume, 0.01);
        EXPECT_TRUE(BRepCheck_Analyzer(doc.getBody(body)).IsValid());
    }
};

class TouchingRegions : public ::testing::TestWithParam<ExtrudeMode> {};

} // namespace

// The sketch did not change at all, so the step must give the same body again.
TEST_P(TouchingRegions, UnchangedSketchReplays) {
    Pair p(GetParam());
    ASSERT_NE(p.extrude(p.pickedRegions(), SketchScope::Contours), nullptr);
    p.expectChangedBy(1000);
    const int faces = faceCount(p.doc.getBody(p.body));
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(1000);
    EXPECT_EQ(faceCount(p.doc.getBody(p.body)), faces);
}

TEST_P(TouchingRegions, SketchEditIsFollowed) {
    Pair p(GetParam());
    ASSERT_NE(p.extrude(p.pickedRegions(), SketchScope::Contours), nullptr);
    p.sk->movePoint(p.farLow, {25, 0});
    p.sk->movePoint(p.farHigh, {25, 10});
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(1250);
}

// Extrude of the sketch as a whole: the first execute already gets the profile
// that a rebuild makes.
TEST_P(TouchingRegions, WholeSketchIsAccepted) {
    Pair p(GetParam());
    EXPECT_NE(p.extrude(p.sk->buildProfileShape(), SketchScope::Whole), nullptr);
    p.expectChangedBy(1000);
}

// A join or a cut sweeps the rebuilt regions, but a step changed to New Body goes
// back to the picked ones: a body made from rebuilt regions refuses this boolean.
TEST_P(TouchingRegions, ChangedToNewBodyStillTakesABoolean) {
    Pair p(GetParam());
    ExtrudeOp* op = p.extrude(p.pickedRegions(), SketchScope::Contours);
    ASSERT_NE(op, nullptr);
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(p.hist.editStep(0, p.doc, /*transactional=*/true));
    p.body = p.doc.addBody(p.block, "Second block");
    EXPECT_TRUE(p.combine(op->createdBodyId()));
    p.expectChangedBy(1000);
}

// The same after a change that was refused: the cut would leave nothing of its target.
TEST_P(TouchingRegions, RefusedChangeKeepsThePickedRegions) {
    Pair p(GetParam());
    const ExtrudeMode wanted = p.mode;
    p.mode = ExtrudeMode::NewBody;
    ExtrudeOp* op = p.extrude(p.pickedRegions(), SketchScope::Contours);
    ASSERT_NE(op, nullptr);
    const int crumb = p.doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(1, 1, 1), 2, 2, 2).Shape(), "Crumb");
    op->setMode(ExtrudeMode::Subtract);
    op->setTargetBody(crumb);
    ASSERT_FALSE(p.hist.editStep(0, p.doc, /*transactional=*/true));
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(p.hist.editStep(0, p.doc, /*transactional=*/true));
    p.mode = wanted;
    EXPECT_TRUE(p.combine(op->createdBodyId()));
    p.expectChangedBy(1000);
}

INSTANTIATE_TEST_SUITE_P(JoinAndCut, TouchingRegions,
                         ::testing::Values(ExtrudeMode::Union, ExtrudeMode::Subtract),
                         [](const auto& info) {
                             return info.param == ExtrudeMode::Union ? "Join" : "Cut";
                         });
