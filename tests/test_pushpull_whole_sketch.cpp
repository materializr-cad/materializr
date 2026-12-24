// #253: Push/Pull on a whole sketch sent its contours two ways at once.
//
// An XY sketch holds a 24 mm square around a 20 mm square. The inner square was
// pushed up 5 mm into a block. Then the whole sketch was pushed again: both
// contours get the block as their host (the ring's footprint box covers the
// block's base), and each target worked out its own direction. The inner one
// was turned to point out of the block (down), the ring kept the sketch normal
// (up) - it is judged against the body as the inner square has already left
// it. One push raised the ring and lowered the inner square, leaving a cup on
// top of a smaller block. Every contour of one sketch now goes the way the arrow
// shows (the first target's direction), whichever contour comes first.

#include "core/Document.h"
#include "modeling/PushPullOp.h"
#include "modeling/Sketch.h"

#include <gtest/gtest.h>
#include <BRepBndLib.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <memory>
#include <vector>

namespace {

struct Result {
    bool ran = false;
    int bodies = 0;
    double volume = 0.0;
    bool arrowDown = false;   // the arrow Push/Pull shows: the first target's direction
    bool belowRing = false, aboveRing = false, belowInner = false, aboveInner = false;
};

bool inside(const TopoDS_Shape& s, double x, double y, double z) {
    BRepClass3d_SolidClassifier c(s, gp_Pnt(x, y, z), 1e-7);
    return c.State() == TopAbs_IN;
}

// innerFirst: which contour is target 0 (the one the arrow is drawn from).
// outer / in: half sizes of the two squares; h: how far the inner one went up first.
Result run(bool innerFirst, double distance, double outer = 12.0, double in = 10.0,
           double h = 5.0) {
    Document doc;
    auto sk = std::make_shared<materializr::Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    sk->addRectangle({-outer, -outer}, {outer, outer});
    sk->addRectangle({-in, -in}, {in, in});
    const int sid = doc.addSketch(sk, "Sketch 1");

    auto regions = sk->buildRegions();
    int inner = -1, ring = -1;
    for (int ri : sk->drawnRegions(regions)) {
        Bnd_Box b; BRepBndLib::Add(regions[ri].face, b);
        double x0, y0, z0, x1, y1, z1; b.Get(x0, y0, z0, x1, y1, z1);
        (x1 - x0 < in + outer ? inner : ring) = ri;
    }
    if (inner < 0 || ring < 0) return {};

    // The inner square, pushed up from free space: a 20 x 20 block.
    PushPullOp first;
    first.setTargets({{regions[inner].face, -1}});
    first.setDistance(h);
    first.setCutIntersecting(true);
    first.setSketchSource(0, sid, inner, regions[inner].representativePoint);
    if (!first.execute(doc) || doc.getAllBodyIds().size() != 1) return {};
    const int block = doc.getAllBodyIds().front();

    Result r;
    // The whole sketch, both contours hosted by the block, as the app builds it.
    regions = sk->buildRegions();
    std::vector<int> order = innerFirst ? std::vector<int>{inner, ring}
                                        : std::vector<int>{ring, inner};
    std::vector<PushPullOp::Target> targets;
    for (int ri : order) targets.push_back({regions[ri].face, block});
    // The arrow, worked out as PushPullController does: the first target's
    // normal, turned out of its host body.
    {
        BRepGProp_Face prop(targets.front().profile);
        double u1, u2, v1, v2; prop.Bounds(u1, u2, v1, v2);
        gp_Pnt c; gp_Vec n; prop.Normal((u1 + u2) * 0.5, (v1 + v2) * 0.5, c, n);
        gp_Vec arrow = correctedOutwardNormal(doc.getBody(block), targets.front().profile, c, n);
        r.arrowDown = arrow.Z() < 0.0;
    }
    PushPullOp whole;
    whole.setTargets(targets);
    whole.setDistance(distance);
    whole.setCutIntersecting(distance < 0.0);
    for (size_t i = 0; i < order.size(); ++i)
        whole.setSketchSource(static_cast<int>(i), sid, order[i],
                              regions[order[i]].representativePoint);
    whole.execute(doc);

    const TopoDS_Shape body = doc.getBody(block);
    r.ran = true;
    r.bodies = static_cast<int>(doc.getAllBodyIds().size());
    GProp_GProps g; BRepGProp::VolumeProperties(body, g);
    r.volume = g.Mass();
    r.belowRing = inside(body, 11.0, 0.0, -2.5);
    r.aboveRing = inside(body, 11.0, 0.0, 2.5);
    r.belowInner = inside(body, 0.0, 0.0, -2.5);
    r.aboveInner = inside(body, 0.0, 0.0, 2.5);
    return r;
}

// Every contour went DOWN: a 24 x 24 x 5 slab under the plane, the 20 mm block
// still above it.
void expectDown(const Result& r) {
    EXPECT_TRUE(r.belowRing);
    EXPECT_TRUE(r.belowInner);
    EXPECT_FALSE(r.aboveRing) << "the ring went up while the inner square went down";
    EXPECT_TRUE(r.aboveInner);
    EXPECT_NEAR(r.volume, 20.0 * 20.0 * 5.0 + 24.0 * 24.0 * 5.0, 1e-3);
}

// Every contour went UP: the ring raised round the block, nothing below the plane.
// (What the inner square's cut into the block leaves depends on whether that cut
// would take the whole body, so only the directions are checked.)
void expectUp(const Result& r) {
    EXPECT_TRUE(r.aboveRing);
    EXPECT_FALSE(r.belowRing);
    EXPECT_FALSE(r.belowInner) << "the inner square went down while the ring went up";
}

// Along the arrow for a positive distance, against it for a negative one.
void expectOneWay(const Result& r, double distance) {
    ASSERT_TRUE(r.ran);
    const bool down = r.arrowDown == (distance > 0.0);
    if (down) expectDown(r); else expectUp(r);
}

} // namespace

// The reporter's order: the inner square is the first target, and its arrow points
// down, out of the block. Pushing along it sent the ring up.
TEST(PushPullWholeSketch, InnerFirstPushGoesTheArrowsWay) {
    const Result r = run(true, 5.0);
    EXPECT_TRUE(r.arrowDown);
    expectOneWay(r, 5.0);
}
TEST(PushPullWholeSketch, InnerFirstPullGoesAgainstTheArrow) { expectOneWay(run(true, -5.0), -5.0); }

TEST(PushPullWholeSketch, RingFirstPushGoesTheArrowsWay) { expectOneWay(run(false, 5.0), 5.0); }
TEST(PushPullWholeSketch, RingFirstPullGoesAgainstTheArrow) { expectOneWay(run(false, -5.0), -5.0); }

// Picked one by one in the viewport, the ring can be the first target. Its arrow is
// the sketch normal (up), so "down" is a negative distance - and the ring only meets
// the block along an edge until the middle has been filled in. It was dropped, and
// the push made the middle alone (#253, Bug_XY_plane4). Same sizes as the report.
TEST(PushPullWholeSketch, RingPickedFirstIsNotDropped) {
    for (bool innerFirst : {false, true}) {
        const Result r = run(innerFirst, innerFirst ? 6.0 : -6.0, 14.0, 10.0, 10.0);
        ASSERT_TRUE(r.ran);
        EXPECT_EQ(r.arrowDown, innerFirst);
        EXPECT_EQ(r.bodies, 1);
        EXPECT_TRUE(r.belowRing) << "the outer contour was left out";
        EXPECT_TRUE(r.belowInner);
        EXPECT_FALSE(r.aboveRing);
        EXPECT_NEAR(r.volume, 20.0 * 20.0 * 10.0 + 28.0 * 28.0 * 6.0, 1e-3);
    }
}
