// Dimension-tool click flow: Onshape-style two-click commit.
//
// Upstream took THREE clicks for a pair dimension: PickFirst ->
// PickSecondOrPlace -> PlaceLabel (a third click just positioned the label).
// The fork removed the placement phase: the pair resolves and commits on the
// second click with m_dimLabelPlaced=false, so the app stores a zero label
// offset - the renderer's "auto-placed" sentinel (label hugs the geometry,
// no leader, keeps tracking edits). A single-entity dim commits when the
// user confirms - an empty-space click or a re-click of the picked line -
// and that path places the label AT the click point.
//
// Clicks go through onMouseDown's real path: grid snap ON at 1 mm so integer
// clicks survive snapping untouched, inferences OFF so nothing pulls a click
// onto nearby geometry. Geometry mirrors the #243 repro shape: two lines
// meeting at the origin with one leg twice as long.

#include "modeling/Sketch.h"
#include "modeling/SketchConstraints.h"
#include "modeling/SketchSolver.h"
#include "modeling/SketchTool.h"
#include "modeling/SvgImport.h"
#include "modeling/TextSketchOp.h"

#include <glm/glm.hpp>

#include <cmath>

#include <gtest/gtest.h>

namespace materializr {
int SvgImport::place(Sketch*, const SvgPaths&, glm::vec2, float, float, float, bool, bool) { return 0; }
int TextSketch::generate(Sketch*, const std::string&, const std::string&,
                         glm::vec2, float, float) { return 0; }
}

using materializr::Sketch;
using materializr::SketchSolver;
using materializr::SketchTool;
using materializr::SketchToolMode;

namespace {

// Two lines meeting at the origin: A along +X (length 60), B along +Y
// (length 120). They SHARE the origin endpoint, so the contact rule
// dimensions the corner: an Angle of +pi/2 (signed angle of B relative to
// A - the first pick stays the reference).
struct DimFlowFixture {
    Sketch sk;
    SketchSolver solver;
    SketchTool tool;

    DimFlowFixture() {
        int a0 = sk.addPoint({0.0f, 0.0f});
        int a1 = sk.addPoint({60.0f, 0.0f});
        int b1 = sk.addPoint({0.0f, 120.0f});
        sk.addLine(a0, a1);
        sk.addLine(a0, b1);
        tool.setSketch(&sk);
        tool.setSolver(&solver);
        tool.setGridStep(1.0f);
        tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
        tool.setMode(SketchToolMode::Dimension);
    }
};

} // namespace

// The core contract: clicking the second entity commits the pair dimension on
// that same click - no third placement click, and the label is NOT marked
// placed (zero offset = renderer auto-placement).
TEST(DimClickFlow, PairCommitsOnSecondClick) {
    DimFlowFixture f;
    f.tool.onMouseDown({30.0f, 0.0f}, false);   // line A
    EXPECT_FALSE(f.tool.dimReadyToCommit())
        << "one pick must not commit anything";
    f.tool.onMouseDown({0.0f, 60.0f}, false);   // line B -> commit
    EXPECT_TRUE(f.tool.dimReadyToCommit())
        << "pair dim must be ready to commit after the SECOND click";
    EXPECT_FALSE(f.tool.dimLabelPlaced())
        << "auto-committed label must carry the unplaced (zero-offset) flag";
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::Angle);
    EXPECT_NEAR(pd.measured, 1.5707963267948966, 1e-6); // +90 deg, A first
}

// Single-entity dims keep the old two-click shape: entity, then empty space
// to place the label. That path MUST mark the label placed so the stored
// offset is a real one, not the auto sentinel.
TEST(DimClickFlow, SingleEntityPlacesLabelOnEmptySpaceClick) {
    DimFlowFixture f;
    f.tool.onMouseDown({30.0f, 0.0f}, false);    // line A (tentative length)
    EXPECT_FALSE(f.tool.dimReadyToCommit());
    f.tool.onMouseDown({200.0f, 200.0f}, false); // empty space -> place
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    EXPECT_TRUE(f.tool.dimLabelPlaced())
        << "an explicitly placed label must not fall back to auto placement";
    const glm::vec2 pos = f.tool.getDimLabelPos();
    EXPECT_FLOAT_EQ(pos.x, 200.0f);
    EXPECT_FLOAT_EQ(pos.y, 200.0f);
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::Distance);
    EXPECT_NEAR(pd.measured, 60.0, 1e-6);        // line A spans (0,0)-(60,0)
}

// Re-clicking the already-picked entity is a confirmation gesture: it
// commits the tentative single-entity dim with the label AT the click
// point - the same placement rule as an empty-space click. Hand-testing:
// users click the line itself to place its length dim; the old rejection
// toast (easy to miss) left the dim tentative forever.
TEST(DimClickFlow, SameLineReClickCommitsWithLabelAtClick) {
    DimFlowFixture f;
    f.tool.onMouseDown({30.0f, 0.0f}, false);    // line A (tentative length)
    f.tool.onMouseDown({10.0f, 0.0f}, false);    // re-click ON the line
    EXPECT_TRUE(f.tool.dimReadyToCommit())
        << "re-clicking the picked line must confirm its length dim";
    EXPECT_TRUE(f.tool.dimLabelPlaced());
    const glm::vec2 pos = f.tool.getDimLabelPos();
    EXPECT_FLOAT_EQ(pos.x, 10.0f);
    EXPECT_FLOAT_EQ(pos.y, 0.0f);
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::Distance);
    EXPECT_NEAR(pd.measured, 60.0, 1e-6);        // line A spans (0,0)-(60,0)
}

// A lone point has no tentative dim to confirm, so re-clicking it still
// rejects and explains itself.
TEST(DimClickFlow, LonePointReClickIsStillRejected) {
    DimFlowFixture f;
    f.tool.onMouseDown({0.0f, 0.0f}, false);     // origin: point beats lines
    ASSERT_FALSE(f.tool.getPendingDimension().valid)
        << "a lone point forms no tentative dim";
    f.tool.onMouseDown({0.0f, 0.0f}, false);     // same point again
    EXPECT_FALSE(f.tool.dimReadyToCommit());
    EXPECT_STREQ(f.tool.consumeDimRejection(),
                 "Same entity - pick a different one.");
}

// clearDimState (what the app calls after committing, and Escape's backout)
// must reset the placed flag too - a stale true would make the NEXT dim
// store a bogus offset instead of auto-placing.
TEST(DimClickFlow, ClearDimStateResetsPlacedFlag) {
    DimFlowFixture f;
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown({200.0f, 200.0f}, false); // placed single-entity dim
    ASSERT_TRUE(f.tool.dimLabelPlaced());
    f.tool.clearDimState();
    EXPECT_FALSE(f.tool.dimReadyToCommit());
    EXPECT_FALSE(f.tool.dimLabelPlaced())
        << "clearDimState must reset the placed flag";
    EXPECT_FALSE(f.tool.getPendingDimension().valid);
}

// ---- Contact rule (SketchTool.h) ------------------------------------------
// Separated line pairs dimension as a GAP distance at any tilt; touching or
// crossing pairs dimension the corner angle; Shift (setDimForceAngle) forces
// the angle on a separated pair. These pin every branch of resolveDimension's
// line-line resolver through the real click path.

namespace {

// Segment builder + tool wiring for the contact-rule matrix. Grid snap
// OFF so fractional click points survive untouched, inferences OFF so
// nothing pulls a click onto nearby geometry.
struct ParallelWinFixture {
    Sketch sk;
    SketchSolver solver;
    SketchTool tool;

    void setup() {
        tool.setSketch(&sk);
        tool.setSolver(&solver);
        tool.setGridStep(0.0f);
        tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
        tool.setMode(SketchToolMode::Dimension);
    }
    int seg(float x0, float y0, float x1, float y1) {
        const int p0 = sk.addPoint({x0, y0});
        const int p1 = sk.addPoint({x1, y1});
        return sk.addLine(p0, p1);
    }
};

constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

} // namespace

TEST(DimClickFlow, ExactParallelRailsKeepGapDistance) {
    ParallelWinFixture f;
    f.setup();
    f.seg(0.0f, 0.0f, 60.0f, 0.0f);    // rail A along +X at y=0
    f.seg(0.0f, 25.0f, 60.0f, 25.0f);  // rail B, same direction, 25 mm up
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown({30.0f, 25.0f}, false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::DistancePointLine);
    EXPECT_NEAR(pd.measured, 25.0, 1e-3);
}

TEST(DimClickFlow, ExactAntiparallelRailsKeepGapDistance) {
    ParallelWinFixture f;
    f.setup();
    f.seg(0.0f, 0.0f, 60.0f, 0.0f);     // A along +X
    f.seg(60.0f, 25.0f, 0.0f, 25.0f);   // B along -X: carriers still parallel
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown({30.0f, 25.0f}, false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::DistancePointLine);
    EXPECT_NEAR(pd.measured, 25.0, 1e-3);
}

TEST(DimClickFlow, NearParallelSeparatedPairDimsAsGapAnchoredAtClick) {
    ParallelWinFixture f;
    f.setup();
    f.seg(0.0f, 0.0f, 60.0f, 0.0f);    // A along +X
    // B leaves (0,25) heading 0.3 deg up: the carriers meet ~4.8 km away,
    // far outside the contact window, so the pair is SEPARATED and the
    // default is the gap - anchored at whichever end of B the second click
    // landed nearer ("measure from below where my cursor is"). The gap
    // varies along B: 25.000 mm at its start, ~25.314 mm at its end.
    f.seg(0.0f, 25.0f,
          static_cast<float>(60.0 * std::cos(0.3 * kDegToRad)),
          static_cast<float>(25.0 + 60.0 * std::sin(0.3 * kDegToRad)));
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown(
        {45.0f, static_cast<float>(25.0 + 45.0 * std::tan(0.3 * kDegToRad))},
        false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::DistancePointLine);
    EXPECT_NEAR(pd.measured, 25.0 + 60.0 * std::sin(0.3 * kDegToRad), 1e-3);

    // Same pair, second click near B's START: the anchor - and the reading -
    // move to the other end.
    f.tool.clearDimState();
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown(
        {15.0f, static_cast<float>(25.0 + 15.0 * std::tan(0.3 * kDegToRad))},
        false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd2 = f.tool.getPendingDimension();
    ASSERT_TRUE(pd2.valid);
    EXPECT_EQ(pd2.type, materializr::ConstraintType::DistancePointLine);
    EXPECT_NEAR(pd2.measured, 25.0, 1e-3);
}

TEST(DimClickFlow, ShiftForcesAngleOnSeparatedPair) {
    // The same separated near-parallel pair with Shift held on the second
    // click (the viewport sets this from ImGui KeyShift; tests set it
    // directly): the resolver returns the directional angle instead of the
    // gap. Touching pairs are unaffected - they dimension the corner anyway.
    ParallelWinFixture f;
    f.setup();
    f.seg(0.0f, 0.0f, 60.0f, 0.0f);
    f.seg(0.0f, 25.0f,
          static_cast<float>(60.0 * std::cos(0.3 * kDegToRad)),
          static_cast<float>(25.0 + 60.0 * std::sin(0.3 * kDegToRad)));
    f.tool.setDimForceAngle(true);
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown(
        {30.0f, static_cast<float>(25.0 + 30.0 * std::tan(0.3 * kDegToRad))},
        false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::Angle);
    EXPECT_NEAR(pd.measured, 0.3 * kDegToRad, 1e-4);
}

TEST(DimClickFlow, NearParallelSharedVertexKinkDimsAsAngle) {
    // The old dead end: shared endpoint, 0.3 deg kink -> refused with the
    // collinear toast. Under the contact rule the shared endpoint makes the
    // pair TOUCHING and the corner dimensions as an angle; the wedge still
    // renders (see the geometry pin below).
    ParallelWinFixture f;
    f.setup();
    const int pc = f.sk.addPoint({0.0f, 0.0f});
    const int pa = f.sk.addPoint({60.0f, 0.0f});
    const int pb = f.sk.addPoint(
        {static_cast<float>(60.0 * std::cos(0.3 * kDegToRad)),
         static_cast<float>(60.0 * std::sin(0.3 * kDegToRad))});
    f.sk.addLine(pc, pa);
    f.sk.addLine(pc, pb);
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown(
        {57.0f, static_cast<float>(57.0 * std::tan(0.3 * kDegToRad))}, false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::Angle);
    EXPECT_NEAR(pd.measured, 0.3 * kDegToRad, 1e-4);
}

TEST(DimClickFlow, NearAntiparallelSeparatedPairDimsAsGap) {
    // 179.7 deg apart: 0.3 deg off ANTI-parallel, carriers meeting ~4.8 km
    // away -> SEPARATED, so the default is the gap. The foot-inside score
    // dominates here: B's start foot lands inside A's span (score 0) while
    // its end foot lands a full segment-length outside, so the pin is the
    // START endpoint and the reading is 25.000 mm wherever on B the click
    // fell. Shift on this pair forces the signed angle ~pi - 0.3 deg (the
    // force branch itself is pinned in ShiftForcesAngleOnSeparatedPair).
    ParallelWinFixture f;
    f.setup();
    f.seg(0.0f, 0.0f, 60.0f, 0.0f);    // A along +X
    f.seg(0.0f, 25.0f,
          static_cast<float>(60.0 * std::cos((180.0 - 0.3) * kDegToRad)),
          static_cast<float>(25.0 + 60.0 * std::sin((180.0 - 0.3) * kDegToRad)));
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    // B runs from (0,25) toward -X drifting up: at x=-30 its y is
    // 25 + 30*tan(0.3 deg).
    f.tool.onMouseDown(
        {-30.0f, static_cast<float>(25.0 + 30.0 * std::tan(0.3 * kDegToRad))},
        false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::DistancePointLine);
    EXPECT_NEAR(pd.measured, 25.0, 1e-3);
}

TEST(DimClickFlow, ExactCollinearMeetingLinesStillRejected) {
    // The only surviving line-line dead end: exactly collinear carriers
    // sharing a vertex - gap ~0, angle 0/180 deg, nothing meaningful.
    // Still refused, still explained by the toast.
    ParallelWinFixture f;
    f.setup();
    const int pc = f.sk.addPoint({0.0f, 0.0f});
    const int pa = f.sk.addPoint({60.0f, 0.0f});
    const int pb = f.sk.addPoint({-40.0f, 0.0f});   // fold-back: exactly pi
    f.sk.addLine(pc, pa);
    f.sk.addLine(pc, pb);
    f.tool.onMouseDown({30.0f, 0.0f}, false);
    f.tool.onMouseDown({-20.0f, 0.0f}, false);
    EXPECT_FALSE(f.tool.dimReadyToCommit());
    EXPECT_STREQ(f.tool.consumeDimRejection(),
                 "These lines can't be dimensioned to each other "
                 "(they are collinear).");
}

TEST(DimClickFlow, NearParallelKinkWedgeIsRenderable) {
    // The 0.3 deg shared-corner kink must produce drawable wedge geometry:
    // dimAngleArcGeometry only bails on degenerate legs and clamps arcR to
    // >= 2 mm, so the sliver stays finite. ("Two lines, nothing draws" was
    // the original complaint - this pins that the corner really renders.)
    materializr::DimAngleArc wedge;
    const float c = static_cast<float>(std::cos(0.3 * kDegToRad));
    const float s = static_cast<float>(std::sin(0.3 * kDegToRad));
    ASSERT_TRUE(materializr::dimAngleArcGeometry(
        {0.0f, 0.0f}, {60.0f, 0.0f},
        {0.0f, 0.0f}, {60.0f * c, 60.0f * s},
        wedge));
    EXPECT_GT(wedge.arcR, 0.0f);
    EXPECT_NEAR(std::abs(wedge.diff), static_cast<float>(0.3 * kDegToRad), 1e-5f);
}

TEST(DimClickFlow, ConstrainedParallelPairDimsAsGapDespiteResidualTilt) {
    // Review finding 1: the solver's tolerance scales with sketch extent
    // (SketchSolver.cpp), so a Parallel-constrained pair drawn far from the
    // origin can sit above the inner exact tier on residual jitter alone.
    // Separated pairs dimension as a gap anyway; the constraint is explicit
    // intent. The pin is click-aware like any separated pair - this fixture
    // clicks the exact midpoint of B, so the first candidate still pins.
    ParallelWinFixture f;
    f.setup();
    const float tilt = std::atan(0.0002f);   // ~0.011 deg: past the inner tier
    const int p0 = f.sk.addPoint({500.0f, 0.0f});
    const int p1 = f.sk.addPoint({560.0f, 0.0f});
    const int p2 = f.sk.addPoint({500.0f, 25.0f});
    const int p3 = f.sk.addPoint({560.0f, 25.0f + 60.0f * tilt});
    const int la = f.sk.addLine(p0, p1);
    const int lb = f.sk.addLine(p2, p3);
    materializr::Constraint c{};
    c.type = materializr::ConstraintType::Parallel;
    c.entityA = la;
    c.entityB = lb;
    f.sk.addConstraint(c);

    f.tool.onMouseDown({530.0f, 0.0f}, true);
    f.tool.onMouseDown({530.0f, 25.0f + 30.0f * tilt}, true);

    ASSERT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    EXPECT_EQ(pd.type, materializr::ConstraintType::DistancePointLine)
        << "a Parallel-constrained pair keeps its gap dimension";
    EXPECT_NEAR(pd.measured, 25.0, 1e-3);
}

TEST(DimClickFlow, OffsetBandPairWedgeSpansTrueAngle) {
    // Review finding 2: near-parallel OFFSET carriers meet ~4.8 m away -
    // outside the overshoot window - so the wedge vertex falls back to the
    // midpoint of the closest endpoint pair. The old far-endpoint rays from
    // that phantom vertex swept ~24 deg for a 0.3 deg kink while the label
    // read 0.3 deg. The arc must span what the resolver measures.
    const float c = std::cos(0.3 * kDegToRad), s = std::sin(0.3 * kDegToRad);
    materializr::DimAngleArc wedge;
    ASSERT_TRUE(materializr::dimAngleArcGeometry(
        {0.0f, 0.0f}, {60.0f, 0.0f},
        {0.0f, 25.0f}, {60.0f * c, 25.0f + 60.0f * s},
        wedge));
    EXPECT_NEAR(std::abs(wedge.diff), static_cast<float>(0.3 * kDegToRad), 1e-4f);
}

TEST(DimClickFlow, AntiParallelBandPairWedgeSpansTrueAngle) {
    // Same fallback, anti-parallel: the drawn angle is pi - 0.3 deg and the
    // wedge must sweep that, not something built from far-endpoint rays.
    const float c = std::cos((180.0f - 0.3f) * kDegToRad),
                s = std::sin((180.0f - 0.3f) * kDegToRad);
    materializr::DimAngleArc wedge;
    ASSERT_TRUE(materializr::dimAngleArcGeometry(
        {0.0f, 0.0f}, {60.0f, 0.0f},
        {0.0f, 25.0f}, {60.0f * c, 25.0f + 60.0f * s},
        wedge));
    EXPECT_NEAR(std::abs(wedge.diff),
                static_cast<float>(std::acos(-1.0) - 0.3 * kDegToRad), 1e-4f);
}

TEST(DimClickFlow, LinesConstrainedParallelCoversExplicitAndAxisPairs) {
    // Unit pins for the resolver's constrained-parallel gate: an explicit
    // Parallel naming the pair, or both lines pinned to the same axis.
    Sketch sk;
    const int p0 = sk.addPoint({0.0f, 0.0f});
    const int p1 = sk.addPoint({60.0f, 0.0f});
    const int p2 = sk.addPoint({0.0f, 25.0f});
    const int p3 = sk.addPoint({60.0f, 25.0f});
    const int la = sk.addLine(p0, p1);
    const int lb = sk.addLine(p2, p3);
    EXPECT_FALSE(SketchTool::linesConstrainedParallel(sk, la, lb))
        << "drawn-parallel alone is not parallel BY CONSTRAINT";
    materializr::Constraint c{};
    c.type = materializr::ConstraintType::Parallel;
    c.entityA = la;
    c.entityB = lb;
    sk.addConstraint(c);
    EXPECT_TRUE(SketchTool::linesConstrainedParallel(sk, la, lb));

    Sketch sk2;
    const int q0 = sk2.addPoint({0.0f, 0.0f});
    const int q1 = sk2.addPoint({60.0f, 0.0f});
    const int q2 = sk2.addPoint({0.0f, 25.0f});
    const int q3 = sk2.addPoint({60.0f, 25.0f});
    const int ha = sk2.addLine(q0, q1);
    const int hb = sk2.addLine(q2, q3);
    materializr::Constraint h{};
    h.type = materializr::ConstraintType::Horizontal;
    h.entityA = ha;
    sk2.addConstraint(h);
    h.entityA = hb;
    sk2.addConstraint(h);
    EXPECT_TRUE(SketchTool::linesConstrainedParallel(sk2, ha, hb))
        << "both Horizontal pins both directions";
    // One axis-aligned line alone is not parallelism.
    Sketch sk3;
    const int r0 = sk3.addPoint({0.0f, 0.0f});
    const int r1 = sk3.addPoint({60.0f, 0.0f});
    const int r2 = sk3.addPoint({0.0f, 25.0f});
    const int r3 = sk3.addPoint({30.0f, 45.0f});
    const int ra = sk3.addLine(r0, r1);
    const int rb = sk3.addLine(r2, r3);
    materializr::Constraint v{};
    v.type = materializr::ConstraintType::Horizontal;
    v.entityA = ra;
    sk3.addConstraint(v);
    EXPECT_FALSE(SketchTool::linesConstrainedParallel(sk3, ra, rb));
}