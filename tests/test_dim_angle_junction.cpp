// test_dim_angle_junction - wedge vertex when lines meet WITHOUT a shared
// point ID (user-reported "arc in the wrong location" follow-up to #243).
//
// dimAngleArcGeometry used to anchor the wedge at the midpoint of the two
// closest ENDPOINTS. That is right for welded corners and loose-coincident
// pairs, but wrong for lines that touch or cross without sharing a point -
// T-touch, X-crossing, slight overshoot past the corner - because the
// closest endpoints can sit far from where the lines actually meet. The arc
// then floated off the geometry, sweeping an angle unrelated to the visible
// corner. The fix anchors at the true carrier intersection whenever it lands
// on (or just past) both segments; the welded path stays byte-identical.
#include <gtest/gtest.h>
#include <glm/glm.hpp>
#include <cmath>

#include "modeling/SketchConstraints.h"

using materializr::DimAngleArc;
using materializr::dimAngleArcGeometry;

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;

TEST(DimAngleJunction, TTouchAnchorsAtTrueJunction) {
    // Line B's endpoint rests on line A's interior with DISTINCT point IDs
    // (grid-snapped next to each other, never welded). Closest endpoint pair
    // is (0,0)-(30,0) -> old code anchored at (15,0), a phantom 15mm off the
    // real corner. The junction is (30,0).
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {100.0f, 0.0f},
                                    {30.0f, 0.0f}, {30.0f, 60.0f}, g));
    EXPECT_NEAR(g.vertex.x, 30.0f, 1e-4f);
    EXPECT_NEAR(g.vertex.y, 0.0f, 1e-4f);
    // Rays toward each line's far end: +X along A's right half, +Y up B.
    EXPECT_NEAR(g.dirA.x, 1.0f, 1e-4f);
    EXPECT_NEAR(g.dirA.y, 0.0f, 1e-4f);
    EXPECT_NEAR(g.dirB.x, 0.0f, 1e-4f);
    EXPECT_NEAR(g.dirB.y, 1.0f, 1e-4f);
    EXPECT_NEAR(std::abs(g.diff), 90.0f * kDeg2Rad, 1e-4f);
    // Stock min(70, 60)/4 = 15 from the TRUE junction; the 90 deg sweep draws
    // 23.6mm of curve at that radius, so the 15mm arc-length cap pulls it to
    // 15/(pi/2) ~ 9.55mm.
    EXPECT_NEAR(g.arcR, 30.0f / kPi, 1e-3f);
}

TEST(DimAngleJunction, CrossingLinesAnchorAtIntersection) {
    // X-crossing with distinct IDs: carriers meet at (48,0), inside both
    // segments. Old code anchored at the closest-endpoint midpoint (10,-15)
    // - off both lines entirely.
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {100.0f, 0.0f},
                                    {20.0f, -30.0f}, {90.0f, 45.0f}, g));
    EXPECT_NEAR(g.vertex.x, 48.0f, 1e-3f);
    EXPECT_NEAR(g.vertex.y, 0.0f, 1e-3f);
    // Far-end rays: A toward (100,0) (d=52 beats d=48), B toward (90,45).
    EXPECT_NEAR(g.dirA.x, 1.0f, 1e-4f);
    const float angB = std::atan2(45.0f, 42.0f);   // (90,45)-(48,0)
    EXPECT_NEAR(g.diff, angB, 1e-4f);              // dirA is +X, no wrap
    EXPECT_NEAR(g.arcR, 13.0f, 1e-3f);             // min(52, 61.55)/4
}

TEST(DimAngleJunction, OvershootPastCornerStillAnchorsAtJunction) {
    // B crosses A's carrier 5mm past A's end (t=1.05): a sloppy-sketch
    // overshoot corner. Within the quarter-length extension window, so the
    // junction (105,0) wins over the closest-endpoint midpoint (102.5,-10).
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {100.0f, 0.0f},
                                    {105.0f, -20.0f}, {105.0f, 60.0f}, g));
    EXPECT_NEAR(g.vertex.x, 105.0f, 1e-3f);
    EXPECT_NEAR(g.vertex.y, 0.0f, 1e-3f);
    // A's far end from the junction is (0,0) (d=105 beats d=5): ray points
    // back along the drawn material. B's far end is (105,60).
    EXPECT_NEAR(g.dirA.x, -1.0f, 1e-4f);
    EXPECT_NEAR(g.dirB.y, 1.0f, 1e-4f);
    EXPECT_NEAR(std::abs(g.diff), 90.0f * kDeg2Rad, 1e-4f);
    // Stock min(105, 60)/4 = 15, pulled to 15/(pi/2) by the arc-length cap.
    EXPECT_NEAR(g.arcR, 30.0f / kPi, 1e-3f);
}

TEST(DimAngleJunction, SkewCarriersFallBackToClosestPair) {
    // Carriers meet at (40,0) - far outside both segments (t_A = 4). No
    // honest junction exists on the drawn material: keep the historic
    // closest-endpoint midpoint for the VERTEX so nothing regresses for
    // skew picks. The rays are a different story: far-endpoint rays from
    // that phantom vertex pointed AWAY from both carriers (the old code
    // swept ~163 deg for lines 45 deg apart), so the unanchored path now
    // aims along each segment's start->end direction - exactly what the
    // resolver measures - and arcR scales with the shorter SEGMENT
    // instead of an arbitrary vertex-to-far-end distance.
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {10.0f, 0.0f},
                                    {50.0f, 10.0f}, {60.0f, 20.0f}, g));
    // Closest pair: (10,0)-(50,10), d=41.2 -> midpoint (30,5).
    EXPECT_NEAR(g.vertex.x, 30.0f, 1e-4f);
    EXPECT_NEAR(g.vertex.y, 5.0f, 1e-4f);
    // Segment directions: A along +X, B at 45 deg.
    EXPECT_NEAR(g.dirA.x, 1.0f, 1e-4f);
    EXPECT_NEAR(g.dirA.y, 0.0f, 1e-4f);
    EXPECT_NEAR(g.dirB.x, std::sqrt(0.5f), 1e-4f);
    EXPECT_NEAR(g.dirB.y, std::sqrt(0.5f), 1e-4f);
    EXPECT_NEAR(std::abs(g.diff), 45.0f * kDeg2Rad, 1e-4f);
    EXPECT_NEAR(g.arcR, 10.0f * 0.25f, 1e-3f);   // min(10, 14.142)/4
}

TEST(DimAngleJunction, WeldedCornerPathUnchanged) {
    // Regression pin: shared-start corner must produce EXACTLY what the
    // pre-fix code produced for vertex, rays and sweep (welded fast path,
    // far-end rays). The arc-length cap shrinks the drawn radius like every
    // other wedge - a render-policy change, not a path change.
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {60.0f, 0.0f},
                                    {0.0f, 0.0f}, {0.0f, 120.0f}, g));
    EXPECT_NEAR(g.vertex.x, 0.0f, 1e-6f);
    EXPECT_NEAR(g.vertex.y, 0.0f, 1e-6f);
    EXPECT_NEAR(g.diff, 90.0f * kDeg2Rad, 1e-4f);
    // Stock min(60,120)/4 = 15; the 15mm arc-length cap pulls it to 15/(pi/2).
    EXPECT_NEAR(g.arcR, 30.0f / kPi, 1e-3f);
}

TEST(DimAngleJunction, MixedOrientationWeldedShowsBodyAngle) {
    // Chained-polyline corner: A ENDS where B STARTS (mixed storage
    // orientation), welded at (100,0). The wedge rays run along both drawn
    // segments, so the sweep - and the label - show the BODY angle
    // 126.87 deg. NOTE (known quirk, D3): resolveDimension stores the
    // DIRECTIONAL angle between stored vectors, 53.13 deg = pi - body here.
    // Shape behaviour is consistent either way; the stored value simply
    // differs from the displayed one for mixed-orientation corners. This
    // test pins the display convention so a future convention change has to
    // face it deliberately.
    DimAngleArc g;
    ASSERT_TRUE(dimAngleArcGeometry({0.0f, 0.0f}, {100.0f, 0.0f},
                                    {100.0f, 0.0f}, {130.0f, 40.0f}, g));
    EXPECT_NEAR(g.vertex.x, 100.0f, 1e-4f);
    EXPECT_NEAR(g.vertex.y, 0.0f, 1e-4f);
    const float body = kPi - std::atan2(40.0f, 30.0f);   // 126.87 deg
    EXPECT_NEAR(std::abs(g.diff), body, 1e-4f);
    // Stock min(100,50)/4 = 12.5; the 15mm arc-length cap pulls it to 15/body ~ 6.77mm.
    EXPECT_NEAR(g.arcR, 15.0f / body, 1e-3f);
}

} // namespace