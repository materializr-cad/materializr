// Headless repro of the live draft-1.mzsketch session: the user's exact
// sketch geometry (9 points, 9 lines, 5 constraints, coordinates verbatim
// from the recovery file) replayed through the dimension tool's real click
// path.
//
// Two questions this answers when a "two lines, nothing draws" report lands:
//  1. Do the draft's angle pairs produce renderable wedge geometry at all
//     (dimAngleArcGeometry true + finite fields)? The render pass skips an
//     angle marker ONLY on a false return, so a true here means arc+label
//     were drawn if the pass ran.
//  2. Does the click path commit these pairs (ready on the second click),
//     reproducing the values already stored in the file - including the
//     point-line dim and both angle sign conventions?
//
// It also pins the contact rule: shared-endpoint kinks (0.5 deg off
// straight) dimension as angles where they used to be refused, separated
// pairs commit their GAP distance on a plain click (the stored menu angles
// stay reachable with Shift), and exactly-collinear carriers still refuse
// with the collinear toast - the only line+line shape left that commits
// nothing.
//
// Clicks go through onMouseDown's real path. Grid snap is OFF here (the
// draft geometry is non-integer; snapping would move clicks off the lines),
// inferences OFF so nothing pulls a click onto nearby geometry.

#include "modeling/Sketch.h"
#include "modeling/SketchConstraints.h"
#include "modeling/SketchSolver.h"
#include "modeling/SketchTool.h"
#include "modeling/SvgImport.h"
#include "modeling/TextSketchOp.h"

#include <glm/glm.hpp>

#include <gtest/gtest.h>

#include <cmath>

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

// Coordinates verbatim from ~/.config/materializr/recovery/draft-1.mzsketch.
// Point ids are the file's sparse ids; lines keep their start->end direction
// as serialized (the angle sign depends on it).
struct DraftFixture {
    Sketch sk;
    SketchSolver solver;
    SketchTool tool;

    // Draft point id -> sketch point id.
    int p[20] = {};
    // Draft line id -> sketch line id.
    int l[20] = {};

    DraftFixture() {
        const int pid[9] = {1, 2, 4, 6, 8, 10, 13, 14, 16};
        const float px[9] = {34.552f,  15.2529f, 2.17899f, 15.4589f, 15.4604f,
                             2.1775f,  26.978f,  10.0649f, 11.1018f};
        const float py[9] = {-3.47498f, 20.4929f, -16.1349f, -15.7166f, -26.511f,
                             -26.2021f, 6.38132f, 5.65499f, -15.9274f};
        for (int i = 0; i < 9; ++i)
            p[pid[i]] = sk.addPoint({px[i], py[i]});
        const int lid[9] = {3, 5, 7, 9, 11, 12, 15, 17, 18};
        const int ends[9][2] = {{1, 2}, {2, 4}, {4, 6}, {6, 8}, {8, 10},
                                {10, 4}, {13, 14}, {14, 16}, {16, 1}};
        for (int i = 0; i < 9; ++i)
            l[lid[i]] = sk.addLine(p[ends[i][0]], p[ends[i][1]]);
        tool.setSketch(&sk);
        tool.setSolver(&solver);
        tool.setGridStep(0.0f);   // snap OFF: clicks land on exact midpoints
        tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
        tool.setMode(SketchToolMode::Dimension);
    }
};

// Exact endpoint helpers keyed by draft line id (start, end), verbatim from
// the recovery file. Midpoints are derived, never hand-rounded.
struct DraftCoords {
    static glm::vec2 start(int id) {
        switch (id) {
            case 3:  return {34.552f, -3.47498f};
            case 5:  return {15.2529f, 20.4929f};
            case 7:  return {2.17899f, -16.1349f};
            case 9:  return {15.4589f, -15.7166f};
            case 11: return {15.4604f, -26.511f};
            case 12: return {2.1775f, -26.2021f};
            case 15: return {26.978f, 6.38132f};
            case 17: return {10.0649f, 5.65499f};
            case 18: return {11.1018f, -15.9274f};
            default: return {0.0f, 0.0f};
        }
    }
    static glm::vec2 end(int id) {
        switch (id) {
            case 3:  return {15.2529f, 20.4929f};
            case 5:  return {2.17899f, -16.1349f};
            case 7:  return {15.4589f, -15.7166f};
            case 9:  return {15.4604f, -26.511f};
            case 11: return {2.1775f, -26.2021f};
            case 12: return {2.17899f, -16.1349f};
            case 15: return {10.0649f, 5.65499f};
            case 17: return {11.1018f, -15.9274f};
            case 18: return {34.552f, -3.47498f};
            default: return {0.0f, 0.0f};
        }
    }
    static glm::vec2 mid(int id) {
        return 0.5f * (start(id) + end(id));
    }
};

// Sketch bbox from the draft, plus a generous margin: every wedge vertex and
// auto-label position must land inside it (the fallback tier may float a
// vertex between unrelated endpoints, but never far outside the drawing).
constexpr float kMinX = 2.1775f - 30.0f, kMaxX = 34.552f + 30.0f;
constexpr float kMinY = -26.511f - 30.0f, kMaxY = 20.4929f + 30.0f;

void expectRenderable(const materializr::DimAngleArc& g) {
    EXPECT_TRUE(std::isfinite(g.vertex.x) && std::isfinite(g.vertex.y));
    EXPECT_TRUE(std::isfinite(g.arcR) && std::isfinite(g.angA) &&
                std::isfinite(g.diff));
    EXPECT_GE(g.arcR, 2.0f) << "arc radius clamp floor";
    // Stock clamp ceiling is 20 mm; the finding-7 tiny-sweep growth can
    // raise it up to 4x the stock radius (absolute max 4*20 = 80 mm).
    EXPECT_LE(g.arcR, 80.0f) << "arc radius growth ceiling";
    EXPECT_LE(std::abs(g.diff), 3.14159265f) << "diff wraps to (-pi, pi]";
    EXPECT_GT(g.vertex.x, kMinX); EXPECT_LT(g.vertex.x, kMaxX);
    EXPECT_GT(g.vertex.y, kMinY); EXPECT_LT(g.vertex.y, kMaxY);
    const glm::vec2 lab = materializr::dimAngleAutoLabelPos(g);
    EXPECT_TRUE(std::isfinite(lab.x) && std::isfinite(lab.y));
    EXPECT_GT(lab.x, kMinX); EXPECT_LT(lab.x, kMaxX);
    EXPECT_GT(lab.y, kMinY); EXPECT_LT(lab.y, kMaxY);
}

} // namespace

// The draft's three angle pairs - including the two that do NOT share an
// endpoint (L17/L3 and L15/L18 live in different profiles) - must all yield
// renderable wedges. A false return here is exactly what makes the render
// pass skip arc AND label ("nothing draws").
TEST(DimDraftRepro, DraftAnglePairsProduceRenderableWedges) {
    const struct { int a, b; } pairs[] = {{17, 3}, {7, 11}, {15, 18}};
    for (const auto& pr : pairs) {
        materializr::DimAngleArc g;
        const bool ok = materializr::dimAngleArcGeometry(
            DraftCoords::start(pr.a), DraftCoords::end(pr.a),
            DraftCoords::start(pr.b), DraftCoords::end(pr.b), g);
        EXPECT_TRUE(ok) << "L" << pr.a << "+L" << pr.b
                        << " must produce wedge geometry (render pass would "
                           "skip arc AND label on false)";
        if (ok) expectRenderable(g);
    }
}

// The user's reported gesture: Dimension tool, click two lines, commit on the
// second click. L15+L18 are SEPARATED carriers (different profiles; their
// carriers cross far outside both segments), so the contact rule commits the
// GAP - 21.607 mm pinned at p16, whose foot lands inside L15 (t ~ 0.99)
// while p1's lands well outside. The file's stored menu-angle constraint
// (K5, -2.69636 rad) stays reachable: Shift on the second click forces the
// directional reading (second phase below).
TEST(DimDraftRepro, TwoLinePickCommitsOnSecondClick) {
    DraftFixture f;
    f.tool.onMouseDown(DraftCoords::mid(15), false);
    EXPECT_FALSE(f.tool.dimReadyToCommit());
    f.tool.onMouseDown(DraftCoords::mid(18), false);
    EXPECT_TRUE(f.tool.dimReadyToCommit())
        << "two separated lines must commit a gap on the second click";
    EXPECT_FALSE(f.tool.dimLabelPlaced());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::DistancePointLine);
    EXPECT_EQ(pd.entityA, f.p[16]); // pinned end of L18
    EXPECT_EQ(pd.entityB, f.l[15]); // first pick stays the reference
    EXPECT_NEAR(pd.measured, 21.607, 5e-3);

    // Shift phase: same picks, forceAngle -> the stored K5 angle.
    f.tool.clearDimState();
    f.tool.setDimForceAngle(true);
    f.tool.onMouseDown(DraftCoords::mid(15), false);
    f.tool.onMouseDown(DraftCoords::mid(18), false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd2 = f.tool.getPendingDimension();
    ASSERT_TRUE(pd2.valid);
    EXPECT_EQ(pd2.type, materializr::ConstraintType::Angle);
    // Signed angle L15->L18 with the file's serialized directions; stored K5
    // is -2.69636 rad. 5e-3 covers float rounding on both sides.
    EXPECT_NEAR(pd2.measured, -2.69636, 5e-3);
}

// The sign convention, pinned against the file's second angle: L7+L11 run
// near-opposite in direction (stored K4 = +3.08686 rad ~ +176.9 deg). They
// are SEPARATED carriers, so a plain click commits their gap first - 10.789
// mm pinned at p8, whose foot lands inside L7 while p10's lands just
// outside - and Shift then forces the directional ANGLE, which must
// reproduce the POSITIVE value: a folded/absolute reading would fail here.
TEST(DimDraftRepro, AngleSignMatchesStoredDirectionalValue) {
    DraftFixture f;
    f.tool.onMouseDown(DraftCoords::mid(7), false);
    f.tool.onMouseDown(DraftCoords::mid(11), false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::DistancePointLine);
    EXPECT_EQ(pd.entityA, f.p[8]);  // pinned end of L11
    EXPECT_NEAR(pd.measured, 10.789, 5e-3);

    f.tool.clearDimState();
    f.tool.setDimForceAngle(true);
    f.tool.onMouseDown(DraftCoords::mid(7), false);
    f.tool.onMouseDown(DraftCoords::mid(11), false);
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd2 = f.tool.getPendingDimension();
    ASSERT_TRUE(pd2.valid);
    EXPECT_EQ(pd2.type, materializr::ConstraintType::Angle);
    EXPECT_NEAR(pd2.measured, 3.08686, 1e-3);
}

// The draft's one committed tool dim (K2): perpendicular distance from point
// P2 to line L15, stored as 14.6016 mm with a zero (auto-placed) label
// offset - the two-click flow's signature. Replay the same picks. With the
// file's verbatim coordinates the perpendicular distance computes to
// 14.6016 exactly, which also validates the decode itself.
TEST(DimDraftRepro, PointLinePickMatchesStoredDim) {
    DraftFixture f;
    f.tool.onMouseDown({15.2529f, 20.4929f}, false);   // point P2 (exact)
    f.tool.onMouseDown(DraftCoords::mid(15), false);   // line L15 midpoint
    EXPECT_TRUE(f.tool.dimReadyToCommit());
    const materializr::PendingDimension& pd = f.tool.getPendingDimension();
    ASSERT_TRUE(pd.valid);
    EXPECT_EQ(pd.type, materializr::ConstraintType::DistancePointLine);
    EXPECT_NEAR(pd.measured, 14.6016, 0.01);
}

// The contact rule on shared corners: a kink 0.5 deg off straight DIMS as an
// angle (it used to be the dead-end refusal), 5 deg dims as an angle as
// always, and exactly-collinear carriers that share no vertex still refuse
// with the explanatory toast (separated + parallel-within-noise -> zero gap
// below the noise floor).
TEST(DimDraftRepro, TouchingKinksDimensionAsAngle_ExactCollinearStillRefused) {
    auto build = [](double degB, Sketch& sk, int& la, int& lb) {
        const int pc = sk.addPoint({0.0f, 0.0f});      // shared corner
        const int pa = sk.addPoint({60.0f, 0.0f});
        const int pb = sk.addPoint({60.0f * std::cos(degB), 60.0f * std::sin(degB)});
        la = sk.addLine(pc, pa);
        lb = sk.addLine(pc, pb);
    };
    // 0.5 deg apart, shared endpoint -> TOUCHING, kink above the exact
    // tier: the corner dimensions as an angle instead of being refused.
    {
        Sketch sk; SketchSolver solver; SketchTool tool;
        int la = -1, lb = -1;
        build(0.5 * 3.14159265358979323846 / 180.0, sk, la, lb);
        tool.setSketch(&sk);
        tool.setSolver(&solver);
        tool.setGridStep(0.0f);
        tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
        tool.setMode(SketchToolMode::Dimension);
        tool.onMouseDown({30.0f, 0.0f}, false);          // line A midpoint
        tool.onMouseDown({57.0f, 0.498f}, false);        // line B, near its end
        EXPECT_TRUE(tool.dimReadyToCommit());
        const materializr::PendingDimension& pd = tool.getPendingDimension();
        ASSERT_TRUE(pd.valid);
        EXPECT_EQ(pd.type, materializr::ConstraintType::Angle);
        EXPECT_NEAR(pd.measured, 0.5 * 3.14159265358979323846 / 180.0, 1e-3);
    }
    // 5 deg apart, shared endpoint -> valid angle: unchanged.
    {
        Sketch sk; SketchSolver solver; SketchTool tool;
        int la = -1, lb = -1;
        build(5.0 * 3.14159265358979323846 / 180.0, sk, la, lb);
        tool.setSketch(&sk);
        tool.setSolver(&solver);
        tool.setGridStep(0.0f);
        tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
        tool.setMode(SketchToolMode::Dimension);
        tool.onMouseDown({30.0f, 0.0f}, false);
        tool.onMouseDown({57.0f, 4.985f}, false);
        EXPECT_TRUE(tool.dimReadyToCommit());
        const materializr::PendingDimension& pd = tool.getPendingDimension();
        ASSERT_TRUE(pd.valid);
        EXPECT_EQ(pd.type, materializr::ConstraintType::Angle);
        EXPECT_NEAR(pd.measured, 5.0 * 3.14159265358979323846 / 180.0, 1e-3);
    }
    // Exactly-collinear carriers sharing no vertex: separated + parallel
    // within noise -> zero gap below the floor, refused with the toast.
    {
        Sketch sk; SketchSolver solver; SketchTool tool;
        const int p0 = sk.addPoint({0.0f, 0.0f});
        const int p1 = sk.addPoint({60.0f, 0.0f});
        const int p2 = sk.addPoint({20.0f, 0.0f});
        const int p3 = sk.addPoint({80.0f, 0.0f});
        sk.addLine(p0, p1);
        sk.addLine(p2, p3);
        tool.setSketch(&sk);
        tool.setSolver(&solver);
        tool.setGridStep(0.0f);
        tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
        tool.setMode(SketchToolMode::Dimension);
        tool.onMouseDown({30.0f, 0.0f}, false);          // line A midpoint
        tool.onMouseDown({70.0f, 0.0f}, false);          // line B, offset carrier
        EXPECT_FALSE(tool.dimReadyToCommit());
        EXPECT_STREQ(tool.consumeDimRejection(),
                     "These lines can't be dimensioned to each other "
                     "(they are collinear).");
    }
}