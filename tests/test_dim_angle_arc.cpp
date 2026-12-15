// test_dim_angle_arc - angle-dimension wedge geometry (#243).
//
// The committed render pass draws a yellow arc at the shared vertex of two
// constrained lines and hangs the degree label off its midpoint. Before
// #243 the leader line started at dimensionAutoAnchor's Angle anchor - the
// MEAN of the four line endpoints, a phantom point floating between the
// lines - so leaders stopped short of the arc, or pointed away from it
// entirely when one leg was much longer than the other. The fix starts the
// leader ON the arc; these tests pin the shared geometry helper that both
// the render pass and the placement preview now use.
#include <gtest/gtest.h>
#include <glm/glm.hpp>
#include <cmath>

#include "modeling/SketchConstraints.h"

using materializr::DimAngleArc;
using materializr::dimAngleArcGeometry;
using materializr::dimAngleArcPoint;
using materializr::dimAngleLeaderTarget;
using materializr::dimAngleAutoLabelPos;

namespace {

// Signed angle from vector a to vector b, radians, (-pi, pi].
float signedAngle(const glm::vec2& a, const glm::vec2& b) {
    return std::atan2(a.x * b.y - a.y * b.x, a.x * b.x + a.y * b.y);
}

// Mean of four endpoints = dimensionAutoAnchor's Angle anchor (the phantom
// point the pre-#243 leader started at).
glm::vec2 centroidOf(glm::vec2 aS, glm::vec2 aE, glm::vec2 bS, glm::vec2 bE) {
    return 0.25f * (aS + aE + bS + bE);
}

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;

TEST(DimAngleArc, VertexAndRadiusBasic) {
    // 45-degree corner at the origin: one leg along +X, one at 45 degrees.
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.0f, 0.0f}, {7.071f, 7.071f}, g));
    EXPECT_NEAR(g.vertex.x, 0.0f, 1e-4f);
    EXPECT_NEAR(g.vertex.y, 0.0f, 1e-4f);
    EXPECT_NEAR(g.arcR, 2.5f, 1e-4f);              // min(10,10)/4
    EXPECT_NEAR(g.diff, 45.0f * kDeg2Rad, 1e-4f);  // shorter wedge
}

TEST(DimAngleArc, SweepIsShorterWedge) {
    // Legs at +170 and -170 degrees: the raw delta is -340 degrees, but the
    // user reads the 20-degree wedge straddling 180. The sweep must wrap to
    // the SHORTER side.
    const float a = 170.0f * kDeg2Rad, b = -170.0f * kDeg2Rad;
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f},
                                    {10.0f * std::cos(a), 10.0f * std::sin(a)},
                                    {0.0f, 0.0f},
                                    {10.0f * std::cos(b), 10.0f * std::sin(b)}, g));
    EXPECT_NEAR(std::abs(g.diff), 20.0f * kDeg2Rad, 1e-4f);
    // Arc midpoint lands inside the short wedge (at 180 degrees here).
    glm::vec2 mid = dimAngleArcPoint(g, 0.5f) - g.vertex;
    EXPECT_NEAR(signedAngle({std::cos(a), std::sin(a)}, mid),
                10.0f * kDeg2Rad, 1e-3f);
}

TEST(DimAngleArc, ObtuseAngleSweep) {
    // (0,0)->(10,0) and (0,0)->(-5,12): ~112.6 degrees, no wrap needed.
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.0f, 0.0f}, {-5.0f, 12.0f}, g));
    EXPECT_NEAR(g.diff, std::atan2(12.0f, -5.0f), 1e-4f);
    EXPECT_NEAR(g.arcR, 2.5f, 1e-4f);              // min(10,13)/4
}

TEST(DimAngleArc, ArcRadiusClamps) {
    // Tiny legs: radius would be 0.25mm -> clamped up to 2mm.
    DimAngleArc small;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {1.0f, 0.0f},
                                    {0.0f, 0.0f}, {0.6f, 0.8f}, small));
    EXPECT_NEAR(small.arcR, 2.0f, 1e-4f);
    // Huge legs: stock would be 25mm -> clamped to 20mm, but the 53 deg sweep
    // draws 18.5mm of curve at that radius - over the 15mm arc-length cap - so
    // the radius shrinks to 15/0.927 ~ 16.18mm instead.
    DimAngleArc big;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {100.0f, 0.0f},
                                    {0.0f, 0.0f}, {60.0f, 80.0f}, big));
    EXPECT_NEAR(big.arcR, 15.0f / std::atan2(80.0f, 60.0f), 1e-3f);
}

TEST(DimAngleArc, StockClampStillAppliesForModerateSweep) {
    // Huge legs at a 30 deg corner: stock min(100,100)/4 = 25 clamps to 20mm,
    // and the drawn arc is only 20 * 0.524 ~ 10.5mm - under the 15mm cap, so
    // the stock clamp stands. Pins the [2, 20] ceiling independent of the cap.
    DimAngleArc g;
    const float c = std::cos(30.0f * kDeg2Rad), s = std::sin(30.0f * kDeg2Rad);
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {100.0f, 0.0f},
                                    {0.0f, 0.0f}, {100.0f * c, 100.0f * s}, g));
    EXPECT_NEAR(g.arcR, 20.0f, 1e-4f);
}

TEST(DimAngleArc, NearStraightWedgeShrinksToReadableArc) {
    // User video 2026-12-14: two profile segments meeting at a 176.9 deg
    // (near-straight) corner on 80mm legs. Stock radius min(80,80)/4 = 20mm
    // would draw 20 * 3.087 ~ 62mm of arc - a semicircle-sized bulge across
    // the whole profile. The cap shrinks it to 15/3.087 ~ 4.86mm so the
    // marker stays a compact mark at the corner. The sweep value is untouched.
    DimAngleArc g;
    const float ang = 176.9f * kDeg2Rad;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {80.0f, 0.0f},
                                    {0.0f, 0.0f},
                                    {80.0f * std::cos(ang), 80.0f * std::sin(ang)},
                                    g));
    EXPECT_NEAR(std::abs(g.diff), ang, 1e-4f);
    EXPECT_NEAR(g.arcR, 15.0f / ang, 1e-3f);
    EXPECT_LE(std::abs(g.diff) * g.arcR, 15.0f + 1e-4f);   // cap respected
}

TEST(DimAngleArc, ExactlyStraightSemicircleStaysCompact) {
    // The 180 deg boundary: rays point in exactly opposite directions, the
    // wrap keeps diff at +pi (strict >), and the semicircle draws at
    // 15/pi ~ 4.77mm radius instead of the stock 20mm on long legs.
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {80.0f, 0.0f},
                                    {0.0f, 0.0f}, {-80.0f, 0.0f}, g));
    EXPECT_NEAR(g.diff, kPi, 1e-5f);
    EXPECT_NEAR(g.arcR, 15.0f / kPi, 1e-3f);
}

// ---- Finding 7: tiny-sweep radius growth -----------------------------------
// Below ~2 deg the stock arc is sub-pixel at any sane zoom (arc length =
// |diff| * arcR; at the 2 mm floor a 0.3 deg sweep spans ~0.01 mm). The
// geometry helper grows the radius toward 2 mm of arc length, capped at 4x
// the stock clamp so the marker never floats away from the corner.

TEST(DimAngleArc, TinySweepGrowsRadiusTowardVisibleArc) {
    // 0.3 deg kink on 60 mm legs: stock radius min(60,60)/4 = 15 would span
    // ~0.08 mm of arc. Growth aims for 2 mm (R ~ 382 mm) but caps at 4x
    // stock = 60 mm. The sweep itself must be untouched.
    DimAngleArc g;
    const float c = std::cos(0.3f * kDeg2Rad), s = std::sin(0.3f * kDeg2Rad);
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {60.0f, 0.0f},
                                    {0.0f, 0.0f}, {60.0f * c, 60.0f * s}, g));
    EXPECT_NEAR(std::abs(g.diff), 0.3f * kDeg2Rad, 1e-5f);
    EXPECT_NEAR(g.arcR, 60.0f, 1e-3f);   // 4x stock cap
    // Arc points ride the grown radius (leader target and auto label follow).
    const glm::vec2 mid = dimAngleArcPoint(g, 0.5f);
    EXPECT_NEAR(glm::length(mid - g.vertex), g.arcR, 1e-4f);
}

TEST(DimAngleArc, GrowthIsBoundedByFourTimesStockRadius) {
    // 10 mm legs: stock 2.5 mm, growth wants 2/0.0087 ~ 229 mm - the cap
    // keeps the marker at 10 mm instead of floating 20x past the legs.
    DimAngleArc g;
    const float c = std::cos(0.5f * kDeg2Rad), s = std::sin(0.5f * kDeg2Rad);
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.0f, 0.0f}, {10.0f * c, 10.0f * s}, g));
    EXPECT_NEAR(g.arcR, 10.0f, 1e-3f);
}

TEST(DimAngleArc, GrowthStopsAboveTwoDegrees) {
    // 1.5 deg: still grown (4x stock of min(40,40)/4 = 10 -> 40 mm).
    // 2.5 deg: stock behaviour untouched even though the raw arc would be
    // only ~0.44 mm - the growth is for the sub-pixel regime, not a general
    // radius policy.
    DimAngleArc below, above;
    const float c1 = std::cos(1.5f * kDeg2Rad), s1 = std::sin(1.5f * kDeg2Rad);
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {40.0f, 0.0f},
                                    {0.0f, 0.0f}, {40.0f * c1, 40.0f * s1},
                                    below));
    EXPECT_NEAR(below.arcR, 40.0f, 1e-3f);
    const float c2 = std::cos(2.5f * kDeg2Rad), s2 = std::sin(2.5f * kDeg2Rad);
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {40.0f, 0.0f},
                                    {0.0f, 0.0f}, {40.0f * c2, 40.0f * s2},
                                    above));
    EXPECT_NEAR(above.arcR, 10.0f, 1e-4f);   // min(40,40)/4, unchanged
}

TEST(DimAngleArc, GrowthPreservesSignOfSweep) {
    // Negative tiny sweep (b clockwise from a): the radius grows the same
    // way and diff stays negative - the label side must not flip.
    DimAngleArc g;
    const float c = std::cos(-0.5f * kDeg2Rad), s = std::sin(-0.5f * kDeg2Rad);
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {60.0f, 0.0f},
                                    {0.0f, 0.0f}, {60.0f * c, 60.0f * s}, g));
    EXPECT_LT(g.diff, 0.0f);
    EXPECT_NEAR(std::abs(g.diff), 0.5f * kDeg2Rad, 1e-5f);
    EXPECT_NEAR(g.arcR, 60.0f, 1e-3f);   // 4x stock of 15
}

TEST(DimAngleArc, LooseCoincidentVertex) {
    // Endpoints a few microns apart (loose Coincident): the vertex is the
    // midpoint of the closest pair, not either endpoint.
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.003f, -0.002f}, {8.0f, 6.0f}, g));
    EXPECT_NEAR(g.vertex.x, 0.0015f, 1e-4f);
    EXPECT_NEAR(g.vertex.y, -0.001f, 1e-4f);
}

TEST(DimAngleArc, DegenerateLinesRejected) {
    // A zero-length leg at the meeting point forms no direction: the render
    // pass must skip the marker instead of dividing by zero.
    DimAngleArc g;
    EXPECT_FALSE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                     {10.0f, 0.0f}, {10.0f, 0.0f}, g));
    EXPECT_FALSE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                     {0.0f, 0.0f}, {0.0f, 0.0f}, g));
}

TEST(DimAngleArc, ArcPointEndpointsLandOnLegs) {
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.0f, 0.0f}, {7.071f, 7.071f}, g));
    glm::vec2 p0 = dimAngleArcPoint(g, 0.0f) - g.vertex;
    glm::vec2 p1 = dimAngleArcPoint(g, 1.0f) - g.vertex;
    EXPECT_NEAR(glm::length(p0), g.arcR, 1e-4f);
    EXPECT_NEAR(glm::length(p1), g.arcR, 1e-4f);
    EXPECT_NEAR(signedAngle(g.dirA, p0), 0.0f, 1e-3f);
    EXPECT_NEAR(signedAngle(g.dirB, p1), 0.0f, 1e-3f);
}

TEST(DimAngleArc, LeaderTargetIsOnTheArc) {
    // #243: the leader must start ON the drawn arc, along its bisector -
    // not at the centroid anchor dimensionAutoAnchor uses for stored label
    // offsets.
    const glm::vec2 aS{0.0f, 0.0f}, aE{10.0f, 0.0f};
    const glm::vec2 bS{0.0f, 0.0f}, bE{7.071f, 7.071f};
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry(aS, aE, bS, bE, g));
    glm::vec2 target = dimAngleLeaderTarget(g);
    EXPECT_NEAR(glm::length(target - g.vertex), g.arcR, 1e-4f);
    EXPECT_NEAR(signedAngle(g.dirA, target - g.vertex), g.diff * 0.5f, 1e-3f);
    // The old leader origin (endpoint mean) sat well away from the arc in
    // this configuration - that gap is exactly what #243 reported.
    glm::vec2 centroid = centroidOf(aS, aE, bS, bE);
    EXPECT_GT(glm::length(centroid - g.vertex), g.arcR + 1.0f);
    EXPECT_GT(glm::length(centroid - target), 1.0f);
}

TEST(DimAngleArc, LongLegDragsCentroidAway) {
    // Screenshot-2 shape: a short leg and a much longer one meeting at a
    // ~107-degree corner. The centroid sits ~15mm from the vertex while the
    // arc radius is clamped to 2mm - the pre-fix leader started far outside
    // the wedge and read as "pointing in the opposite direction".
    const float ang = 106.7f * kDeg2Rad;
    const glm::vec2 aS{0.0f, 0.0f}, aE{2.0f, 0.0f};
    const glm::vec2 bS{0.0f, 0.0f};
    const glm::vec2 bE{61.23f * std::cos(ang), 61.23f * std::sin(ang)};
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry(aS, aE, bS, bE, g));
    EXPECT_NEAR(g.arcR, 2.0f, 1e-4f);            // min(2, 61.23)/4 clamped up
    EXPECT_NEAR(std::abs(g.diff), ang, 1e-4f);   // shorter wedge, no wrap
    glm::vec2 centroid = centroidOf(aS, aE, bS, bE);
    EXPECT_GT(glm::length(centroid - g.vertex), 5.0f * g.arcR);
    glm::vec2 target = dimAngleLeaderTarget(g);
    EXPECT_NEAR(glm::length(target - g.vertex), g.arcR, 1e-4f);
}

TEST(DimAngleArc, AutoLabelPosHugsArcMidpoint) {
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.0f, 0.0f}, {7.071f, 7.071f}, g));
    glm::vec2 lp = dimAngleAutoLabelPos(g);
    EXPECT_NEAR(glm::length(lp - g.vertex), g.arcR + 2.5f, 1e-3f);
    EXPECT_NEAR(signedAngle(g.dirA, lp - g.vertex), g.diff * 0.5f, 1e-3f);
}

TEST(DimAngleArc, EndpointOrderInvariance) {
    // Review finding 1: it must not matter WHICH end of each line is stored
    // first. The closest-endpoint search plus the 1-ai / 1-bi far-end pick
    // have to agree on vertex, both leg directions and the sweep across all
    // four storage orders. Meeting point away from the origin so an index
    // mix-up cannot hide behind symmetry about (0,0).
    const glm::vec2 aS{3.0f, -2.0f}, aE{13.0f, -2.0f};
    const glm::vec2 bS{3.0f, -2.0f}, bE{8.0f, 3.0f};   // 45 deg off the corner
    DimAngleArc base;
    ASSERT_TRUE(dimAngleArcGeometry(aS, aE, bS, bE, base));
    EXPECT_NEAR(base.vertex.x, 3.0f, 1e-4f);
    EXPECT_NEAR(base.vertex.y, -2.0f, 1e-4f);
    EXPECT_NEAR(base.diff, 45.0f * kDeg2Rad, 1e-4f);

    auto expectSame = [](const DimAngleArc& ref, const DimAngleArc& got) {
        EXPECT_NEAR(got.vertex.x, ref.vertex.x, 1e-4f);
        EXPECT_NEAR(got.vertex.y, ref.vertex.y, 1e-4f);
        EXPECT_NEAR(got.dirA.x, ref.dirA.x, 1e-4f);
        EXPECT_NEAR(got.dirA.y, ref.dirA.y, 1e-4f);
        EXPECT_NEAR(got.dirB.x, ref.dirB.x, 1e-4f);
        EXPECT_NEAR(got.dirB.y, ref.dirB.y, 1e-4f);
        EXPECT_NEAR(got.arcR, ref.arcR, 1e-4f);
        EXPECT_NEAR(got.angA, ref.angA, 1e-4f);
        EXPECT_NEAR(got.diff, ref.diff, 1e-4f);
    };
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry(aE, aS, bS, bE, g));   // line A reversed
    expectSame(base, g);
    ASSERT_TRUE(dimAngleArcGeometry(aS, aE, bE, bS, g));   // line B reversed
    expectSame(base, g);
    ASSERT_TRUE(dimAngleArcGeometry(aE, aS, bE, bS, g));   // both reversed
    expectSame(base, g);
}

TEST(DimAngleArc, ClockwiseSweepNonOriginVertex) {
    // Review gap: a negative sweep with the corner AWAY from the origin -
    // catches any code that forgets to translate the arc back to the vertex.
    const glm::vec2 V{5.0f, -3.0f};
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry(V, V + glm::vec2(10.0f, 0.0f),
                                    V, V + glm::vec2(0.0f, -10.0f), g));
    EXPECT_NEAR(g.vertex.x, V.x, 1e-4f);
    EXPECT_NEAR(g.vertex.y, V.y, 1e-4f);
    EXPECT_LT(g.diff, 0.0f);                                   // clockwise
    EXPECT_NEAR(std::abs(g.diff), 90.0f * kDeg2Rad, 1e-4f);
    EXPECT_NEAR(g.arcR, 2.5f, 1e-4f);                          // min(10,10)/4
    // Midpoint sits at angA + diff/2 = -45 deg off the TRANSLATED vertex.
    glm::vec2 mid = dimAngleArcPoint(g, 0.5f) - g.vertex;
    EXPECT_NEAR(glm::length(mid), g.arcR, 1e-4f);
    EXPECT_NEAR(signedAngle({1.0f, 0.0f}, mid), -45.0f * kDeg2Rad, 1e-3f);
    EXPECT_NEAR(dimAngleLeaderTarget(g).x, V.x + g.arcR * 0.70710678f, 1e-3f);
    EXPECT_NEAR(dimAngleLeaderTarget(g).y, V.y - g.arcR * 0.70710678f, 1e-3f);
}

TEST(DimAngleArc, LeaderTargetStaysInsideWedge) {
    // Review gap: direction, not just distance. The leader target's bearing
    // from dirA must share diff's sign and never exceed |diff| - it is
    // exactly diff/2, dead centre of the swept wedge. This is the invariant
    // behind #243's "pointing away" symptom.
    auto check = [](glm::vec2 aE, glm::vec2 bE) {
        DimAngleArc g;
        ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, aE, {0.0f, 0.0f}, bE, g));
        glm::vec2 t = dimAngleLeaderTarget(g) - g.vertex;
        float sa = signedAngle(g.dirA, t);
        EXPECT_GT(sa * g.diff, 0.0f);                        // same sign
        EXPECT_LE(std::abs(sa), std::abs(g.diff) + 1e-3f);   // within the wedge
        EXPECT_NEAR(sa, g.diff * 0.5f, 1e-3f);               // dead centre
    };
    const float c170 = std::cos(170.0f * kDeg2Rad);
    const float s170 = std::sin(170.0f * kDeg2Rad);
    check({10.0f, 0.0f}, {7.071f, 7.071f});                  // +45 CCW
    check({10.0f, 0.0f}, {-5.0f, 12.0f});                    // obtuse CCW
    check({10.0f, 0.0f}, {0.0f, -10.0f});                    // -90 CW
    check({10.0f * c170, 10.0f * s170},                      // short wedge
          {10.0f * c170, -10.0f * s170});                    // straddling 180
}

TEST(DimAngleArc, CollinearAndNearZeroTies) {
    // Review gap: pin the tie behaviour at exactly 180 deg and the sign of a
    // near-zero wedge. At exactly pi the wrap condition is strict (>), so d
    // stays +pi: the sweep runs CCW from A to B and the midpoint lands at
    // +90 deg. That is the chosen behaviour; anything else would be float
    // noise flipping the label side.
    DimAngleArc flat;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.0f, 0.0f}, {-10.0f, 0.0f}, flat));
    EXPECT_GT(flat.diff, 0.0f);
    EXPECT_NEAR(std::abs(flat.diff), kPi, 1e-5f);
    glm::vec2 mid = dimAngleArcPoint(flat, 0.5f) - flat.vertex;
    EXPECT_NEAR(signedAngle({1.0f, 0.0f}, mid), 90.0f * kDeg2Rad, 1e-3f);

    // Near-zero wedges keep the sign of the raw delta (no wrap involved).
    const float eps = 0.5f * kDeg2Rad;
    DimAngleArc pos, neg;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.0f, 0.0f},
                                    {10.0f * std::cos(eps), 10.0f * std::sin(eps)},
                                    pos));
    EXPECT_NEAR(pos.diff, eps, 1e-4f);
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {0.0f, 0.0f},
                                    {10.0f * std::cos(-eps), 10.0f * std::sin(-eps)},
                                    neg));
    EXPECT_NEAR(neg.diff, -eps, 1e-4f);
}

TEST(DimAngleArc, DegeneracyBoundaryAt1e4) {
    // Review gap: the guard is a strict `<` on each leg length measured from
    // the vertex - just above passes, just below fails. Also pins the
    // defined-after-failure contract from the review's uninitialised-member
    // point: `vertex` is written before the check, every other field keeps
    // its default initialiser.
    DimAngleArc ok;
    ASSERT_TRUE(dimAngleArcGeometry({1.0f, 0.0f}, {1.0f + 2e-4f, 0.0f},
                                    {1.0f, 0.0f}, {1.0f, 10.0f}, ok));
    EXPECT_NEAR(ok.arcR, 2.0f, 1e-4f);   // min(2e-4, 10)/4 clamped up

    DimAngleArc bad;
    EXPECT_FALSE(dimAngleArcGeometry({1.0f, 0.0f}, {1.0f + 5e-5f, 0.0f},
                                     {1.0f, 0.0f}, {1.0f, 10.0f}, bad));
    EXPECT_NEAR(bad.vertex.x, 1.0f, 1e-6f);
    EXPECT_NEAR(bad.vertex.y, 0.0f, 1e-6f);
    EXPECT_FLOAT_EQ(bad.dirA.x, 0.0f);
    EXPECT_FLOAT_EQ(bad.dirA.y, 0.0f);
    EXPECT_FLOAT_EQ(bad.dirB.x, 0.0f);
    EXPECT_FLOAT_EQ(bad.dirB.y, 0.0f);
    EXPECT_FLOAT_EQ(bad.arcR, 0.0f);
    EXPECT_FLOAT_EQ(bad.angA, 0.0f);
    EXPECT_FLOAT_EQ(bad.diff, 0.0f);

    // Same boundary on line B's leg.
    EXPECT_FALSE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                     {0.0f, 0.0f}, {0.0f, 5e-5f}, bad));
}

TEST(DimAngleArc, AutoLabelIsLeaderTargetPlusBisector) {
    // Review gap: keep the two placement helpers linked - the auto label is
    // exactly the leader target pushed 2.5mm further along the
    // vertex->arc-midpoint bisector, for any wedge shape.
    auto check = [](glm::vec2 aE, glm::vec2 bE) {
        DimAngleArc g;
        ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, aE, {0.0f, 0.0f}, bE, g));
        glm::vec2 target = dimAngleLeaderTarget(g);
        glm::vec2 lp = dimAngleAutoLabelPos(g);
        glm::vec2 bis = (target - g.vertex) / g.arcR;      // unit bisector
        EXPECT_NEAR(glm::length(lp - target), 2.5f, 1e-4f);
        EXPECT_NEAR(lp.x, target.x + bis.x * 2.5f, 1e-4f);
        EXPECT_NEAR(lp.y, target.y + bis.y * 2.5f, 1e-4f);
        EXPECT_NEAR(glm::length(lp - g.vertex), g.arcR + 2.5f, 1e-3f);
    };
    check({10.0f, 0.0f}, {7.071f, 7.071f});                // acute CCW
    check({10.0f, 0.0f}, {-5.0f, 12.0f});                  // obtuse
    const float ang = 106.7f * kDeg2Rad;                   // screenshot-2 shape
    check({2.0f, 0.0f}, {61.23f * std::cos(ang), 61.23f * std::sin(ang)});
}

} // namespace
