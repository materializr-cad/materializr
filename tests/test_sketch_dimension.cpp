// DistancePointLine: perpendicular distance from a point (entityA) to the
// infinite line carried by a sketch line (entityB). Solver drives the point
// and the line's endpoints apart/together along the line normal.

#include "modeling/Sketch.h"
#include "modeling/SketchSolver.h"

#include <gtest/gtest.h>
#include <glm/glm.hpp>
#include <cmath>
#include "test_tmp_path.h"

using materializr::Constraint;
using materializr::ConstraintType;
using materializr::Sketch;
using materializr::SketchSolver;

namespace {

double pointLineDist(const Sketch& sk, int ptId, int lineId) {
    const auto* p = sk.getPoint(ptId);
    for (const auto& l : sk.getLines()) {
        if (l.id != lineId) continue;
        const auto* a = sk.getPoint(l.startPointId);
        const auto* b = sk.getPoint(l.endPointId);
        glm::vec2 d = b->pos - a->pos;
        glm::vec2 r = p->pos - a->pos;
        return std::abs(d.x * r.y - d.y * r.x) / glm::length(d);
    }
    return -1.0;
}

Constraint makeDPL(int ptId, int lineId, double value) {
    Constraint c{};
    c.id = 0;
    c.type = ConstraintType::DistancePointLine;
    c.entityA = ptId;
    c.entityB = lineId;
    c.value = value;
    return c;
}

} // namespace

TEST(DistancePointLine, ConvergesToTarget) {
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int ln = sk.addLine(a, b);
    int p = sk.addPoint({5.0f, 3.0f});
    sk.addConstraint(makeDPL(p, ln, 7.0));

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    EXPECT_NEAR(pointLineDist(sk, p, ln), 7.0, 1e-3);
}

TEST(EqualConstraint, EqualisesCircleRadii) {
    // Equal on two circle ids drives both radii to their average.
    Sketch sk;
    int ca = sk.addPoint({0.0f, 0.0f});
    int ciA = sk.addCircle(ca, 4.0);
    int cb = sk.addPoint({20.0f, 0.0f});
    int ciB = sk.addCircle(cb, 10.0);
    Constraint c{};
    c.type = ConstraintType::Equal;
    c.entityA = ciA;
    c.entityB = ciB;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double rA = 0, rB = 0;
    for (const auto& ci : sk.getCircles()) {
        if (ci.id == ciA) rA = ci.radius;
        if (ci.id == ciB) rB = ci.radius;
    }
    EXPECT_NEAR(rA, 7.0, 1e-3); // (4 + 10) / 2
    EXPECT_NEAR(rB, 7.0, 1e-3);
}

TEST(EqualConstraint, StillEqualisesLineLengths) {
    // Regression: Equal on two line ids keeps meaning equal length.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({4.0f, 0.0f});
    int lnA = sk.addLine(a, b);
    int cc = sk.addPoint({0.0f, 5.0f});
    int dd = sk.addPoint({0.0f, 15.0f}); // length 10
    int lnB = sk.addLine(cc, dd);
    Constraint c{};
    c.type = ConstraintType::Equal;
    c.entityA = lnA;
    c.entityB = lnB;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double lenA = glm::length(sk.getPoint(a)->pos - sk.getPoint(b)->pos);
    double lenB = glm::length(sk.getPoint(cc)->pos - sk.getPoint(dd)->pos);
    EXPECT_NEAR(lenA, lenB, 1e-2);
    EXPECT_NEAR(lenA, 7.0, 1e-2); // (4 + 10) / 2
}

TEST(RectangleRigidity, AddRectangleCarriesHVConstraints) {
    Sketch sk;
    sk.addRectangle({0.0f, 0.0f}, {10.0f, 6.0f});
    int nH = 0, nV = 0;
    for (const auto& c : sk.getConstraints()) {
        if (c.type == ConstraintType::Horizontal) ++nH;
        if (c.type == ConstraintType::Vertical) ++nV;
    }
    EXPECT_EQ(nH, 2);
    EXPECT_EQ(nV, 2);
}

TEST(RectangleRigidity, StaysSquareWhenACornerIsPulled) {
    // A rectangle whose corner is dragged (as a distance dim would) must stay
    // rectangular - sides horizontal/vertical - not skew into a parallelogram.
    Sketch sk;
    sk.addRectangle({0.0f, 0.0f}, {10.0f, 6.0f});
    // Pull the top-right corner off-axis, then solve: H/V constraints re-square.
    const auto& pts = sk.getPoints();
    ASSERT_GE(pts.size(), 4u);
    // The 3rd point (corner2) - nudge it diagonally.
    int cornerId = pts[2].id;
    sk.movePoint(cornerId, pts[2].pos + glm::vec2(3.0f, 2.5f));
    SketchSolver solver;
    solver.solve(sk, 500, 1e-4);
    // Every line must be axis-aligned (dx≈0 or dy≈0).
    for (const auto& l : sk.getLines()) {
        glm::vec2 d = sk.getPoint(l.endPointId)->pos - sk.getPoint(l.startPointId)->pos;
        bool axis = std::abs(d.x) < 1e-2f || std::abs(d.y) < 1e-2f;
        EXPECT_TRUE(axis) << "line " << l.id << " not axis-aligned: "
                          << d.x << "," << d.y;
    }
}

TEST(CircleGap, SolverDrivesRimGapToTarget) {
    // Two circles, centres 20 apart, radii 5 and 3 → gap 12. Constrain the
    // rim gap to 2: centres should close to 10 apart, radii untouched.
    Sketch sk;
    int cA = sk.addPoint({0.0f, 0.0f});
    int ciA = sk.addCircle(cA, 5.0);
    int cB = sk.addPoint({20.0f, 0.0f});
    int ciB = sk.addCircle(cB, 3.0);
    Constraint c{};
    c.type = ConstraintType::CircleGap;
    c.entityA = ciA;
    c.entityB = ciB;
    c.value = 2.0;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double centreDist = glm::length(sk.getPoint(cA)->pos - sk.getPoint(cB)->pos);
    EXPECT_NEAR(centreDist, 10.0, 1e-2); // 2 + 5 + 3
    // Radii are left to their own constraints - unchanged here.
    double rA = 0, rB = 0;
    for (const auto& ci : sk.getCircles()) {
        if (ci.id == ciA) rA = ci.radius;
        if (ci.id == ciB) rB = ci.radius;
    }
    EXPECT_NEAR(rA, 5.0, 1e-9);
    EXPECT_NEAR(rB, 3.0, 1e-9);
}

TEST(ReferenceDimension, DoesNotDriveGeometry) {
    // A reference dimension measures without moving anything: the solver skips
    // it entirely. Same setup as SolverDrivesCircleRadius, isDriving cleared.
    Sketch sk;
    int ctr = sk.addPoint({0.0f, 0.0f});
    int ci  = sk.addCircle(ctr, 5.0);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = ci;
    c.value = 8.0;
    c.isDriving = false;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double r = 0.0;
    for (const auto& x : sk.getCircles()) if (x.id == ci) r = x.radius;
    EXPECT_NEAR(r, 5.0, 1e-9) << "reference dimension moved the geometry";
}

TEST(ReferenceDimension, RemeasuresItselfAfterSolve) {
    // The stored value follows the geometry, so the label always reports what
    // is actually there - value 999 is overwritten by the real radius.
    Sketch sk;
    int ctr = sk.addPoint({0.0f, 0.0f});
    int ci  = sk.addCircle(ctr, 5.0);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = ci;
    c.value = 999.0;
    c.isDriving = false;
    int id = sk.addConstraint(c);

    SketchSolver solver;
    solver.solve(sk, 500, 1e-4);
    double stored = 0.0;
    for (const auto& x : sk.getConstraints()) if (x.id == id) stored = x.value;
    EXPECT_NEAR(stored, 5.0, 1e-6) << "reference value did not re-measure";
}

TEST(ReferenceDimension, CostsNoDegreeOfFreedom) {
    // Annotating a sketch must not push it toward Fully/Over-constrained.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    sk.addLine(a, b);

    SketchSolver solver;
    solver.solve(sk, 200, 1e-4);
    int dofBefore = solver.degreesOfFreedom();

    Constraint c{};
    c.type = ConstraintType::Distance;
    c.entityA = a;
    c.entityB = b;
    c.value = 10.0;
    c.isDriving = false;
    sk.addConstraint(c);
    solver.solve(sk, 200, 1e-4);
    EXPECT_EQ(solver.degreesOfFreedom(), dofBefore)
        << "reference dimension consumed a DOF";
}

TEST(ReferenceDimension, DrivingStillConsumesDegreeOfFreedom) {
    // Control for the test above - the same constraint, driving, does count.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    sk.addLine(a, b);

    SketchSolver solver;
    solver.solve(sk, 200, 1e-4);
    int dofBefore = solver.degreesOfFreedom();

    Constraint c{};
    c.type = ConstraintType::Distance;
    c.entityA = a;
    c.entityB = b;
    c.value = 10.0;
    c.isDriving = true;
    sk.addConstraint(c);
    solver.solve(sk, 200, 1e-4);
    EXPECT_EQ(solver.degreesOfFreedom(), dofBefore - 1);
}

TEST(ReferenceDimension, DefaultsToDrivingForBackCompat) {
    // Every constraint ever written before isDriving existed - and every
    // geometric type - must keep driving. The struct default guarantees it.
    Constraint c{};
    EXPECT_TRUE(c.isDriving);
    EXPECT_FALSE(materializr::constraintSupportsReference(ConstraintType::Horizontal));
    EXPECT_TRUE(materializr::constraintSupportsReference(ConstraintType::Distance));
    EXPECT_TRUE(materializr::constraintSupportsReference(ConstraintType::Radius));
}

TEST(RadiusConstraint, SolverDrivesCircleRadius) {
    // Control for the arc case below: Radius on a CIRCLE does drive geometry.
    Sketch sk;
    int ctr = sk.addPoint({0.0f, 0.0f});
    int ci  = sk.addCircle(ctr, 5.0);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = ci;
    c.value = 8.0;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double r = 0.0;
    for (const auto& x : sk.getCircles()) if (x.id == ci) r = x.radius;
    EXPECT_NEAR(r, 8.0, 1e-2);
}

TEST(RadiusConstraint, SolverDrivesArcRadius) {
    // The Dimension tool creates ConstraintType::Radius for an ARC pick
    // (SketchTool::resolveDimension, the DimEntityKind::Arc branch), so the
    // solver must drive an arc's radius exactly as it drives a circle's.
    // computeError()'s Radius branch only scans getCircles(), so an arc id
    // yields error 0.0 → "already satisfied" → applyCorrection's arc branch is
    // never reached and the radius never moves, while solve() still returns
    // true and the label renders the TYPED value (Application_Viewport.cpp
    // renders c.value * 2.0, not the measured radius) - a dimension that
    // disagrees with its own geometry.
    Sketch sk;
    int ctr   = sk.addPoint({0.0f, 0.0f});
    int start = sk.addPoint({5.0f, 0.0f});
    int end   = sk.addPoint({0.0f, 5.0f});
    int ar    = sk.addArc(ctr, start, end, 5.0);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = ar;
    c.value = 8.0;
    sk.addConstraint(c);

    SketchSolver solver;
    bool converged = solver.solve(sk, 500, 1e-4);
    double r = 0.0;
    for (const auto& x : sk.getArcs()) if (x.id == ar) r = x.radius;
    // The bug: converged == true while r is still 5.0.
    EXPECT_NEAR(r, 8.0, 1e-2) << "arc radius not driven (solve returned "
                              << (converged ? "true" : "false")
                              << ") - label would read 16.00 mm on a 10.00 mm arc";
}

TEST(DistancePointLine, DegenerateLineDoesNotNaN) {
    Sketch sk;
    int a = sk.addPoint({2.0f, 2.0f});
    int b = sk.addPoint({2.0f, 2.0f}); // zero-length line
    int ln = sk.addLine(a, b);
    int p = sk.addPoint({5.0f, 3.0f});
    sk.addConstraint(makeDPL(p, ln, 4.0));

    SketchSolver solver;
    solver.solve(sk, 100, 1e-4); // must not crash or NaN, return value unspecified
    for (const auto& pt : sk.getPoints()) {
        EXPECT_TRUE(std::isfinite(pt.pos.x));
        EXPECT_TRUE(std::isfinite(pt.pos.y));
    }
}

TEST(DistancePointLine, MissingEntitiesAreInert) {
    Sketch sk;
    int p = sk.addPoint({1.0f, 1.0f});
    sk.addConstraint(makeDPL(p, 9999, 4.0)); // no such line
    SketchSolver solver;
    solver.solve(sk, 50, 1e-4);
    EXPECT_NEAR(sk.getPoint(p)->pos.x, 1.0f, 1e-6);
    EXPECT_NEAR(sk.getPoint(p)->pos.y, 1.0f, 1e-6);
}

TEST(DistancePointLine, DegeneratePointOnOwnLineStaysBounded) {
    // entityA == the line's own start point is a degenerate constraint that
    // resolveDimension now refuses to produce (see the DimensionResolve
    // rejection tests below), but a constraint can still reach the solver
    // another way - an older project file, or direct injection as here.
    // Before the applyCorrection identity guard, this residual-0 constraint
    // fed a non-zero ~value/2 correction into BOTH the point and the line's
    // endpoints every iteration, which cancelled out for the point (moved
    // back to where it started) but not for the far endpoint, which got
    // flung outward without bound. The guard should leave everything inert.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int ln = sk.addLine(a, b);
    glm::vec2 origA = sk.getPoint(a)->pos;
    glm::vec2 origB = sk.getPoint(b)->pos;
    const double value = 5.0;
    sk.addConstraint(makeDPL(a, ln, value));

    SketchSolver solver;
    solver.solve(sk, 200, 1e-4); // must not crash, NaN, or diverge

    for (const auto& pt : sk.getPoints()) {
        EXPECT_TRUE(std::isfinite(pt.pos.x));
        EXPECT_TRUE(std::isfinite(pt.pos.y));
    }
    double dispA = glm::length(sk.getPoint(a)->pos - origA);
    double dispB = glm::length(sk.getPoint(b)->pos - origB);
    EXPECT_LT(dispA, 10.0 * value);
    EXPECT_LT(dispB, 10.0 * value);
}

#include "core/Document.h"
#include "io/ProjectIO.h"

#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>

using materializr::ProjectIO;

namespace {

std::string tmpProjectPath(const char* name) {
    // temp_directory_path() honours TMPDIR on POSIX and TEMP/TMP on Windows.
    // The previous "/tmp" fallback was an unwritable path on Windows, so
    // ProjectIO::save failed and the ASSERT_TRUE(...success) below reported it
    // as a persistence bug (DimensionPersistence.KLineRoundTripsTypeAndLabelOffsets,
    // the first failure Windows CI ever caught).
    return mzrtest::tmpPath(name);
}

} // namespace

TEST(DimensionPersistence, KLineRoundTripsTypeAndLabelOffsets) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    int a = sk->addPoint({0.0f, 0.0f});
    int b = sk->addPoint({10.0f, 0.0f});
    int ln = sk->addLine(a, b);
    int p = sk->addPoint({5.0f, 3.0f});
    Constraint c{};
    c.type = ConstraintType::DistancePointLine;
    c.entityA = p;
    c.entityB = ln;
    c.value = 3.0;
    c.labelOffX = 1.5;
    c.labelOffY = -2.25;
    sk->addConstraint(c);
    doc.addSketch(sk, "dim-test");

    std::string path = tmpProjectPath("dim_roundtrip.mzr");
    ASSERT_TRUE(ProjectIO::save(path, doc).success);

    Document loaded;
    ASSERT_TRUE(ProjectIO::load(path, loaded).success);
    std::remove(path.c_str());

    // First (only) sketch in the loaded doc.
    auto ids = loaded.getAllSketchIds();
    ASSERT_EQ(ids.size(), 1u);
    auto lsk = loaded.getSketch(ids[0]);
    ASSERT_TRUE(lsk);
    ASSERT_EQ(lsk->getConstraints().size(), 1u);
    const Constraint& lc = lsk->getConstraints()[0];
    EXPECT_EQ(lc.type, ConstraintType::DistancePointLine);
    EXPECT_DOUBLE_EQ(lc.value, 3.0);
    EXPECT_DOUBLE_EQ(lc.labelOffX, 1.5);
    EXPECT_DOUBLE_EQ(lc.labelOffY, -2.25);
}

TEST(DimensionPersistence, LegacySixFieldKLineDefaultsOffsetsToZero) {
    // Legacy (pre-offset) K lines carry 6 fields; parseSketchBody must
    // default offsets to 0 and still load the constraint.
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 1\n"
        "K 4 3 1 2 4 0\n"          // 6 fields, no offsets - ConstraintType 3 = Distance
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 1u);
    EXPECT_EQ(sk.getConstraints()[0].type, ConstraintType::Distance);
    EXPECT_DOUBLE_EQ(sk.getConstraints()[0].value, 4.0);
    EXPECT_DOUBLE_EQ(sk.getConstraints()[0].labelOffX, 0.0);
    EXPECT_DOUBLE_EQ(sk.getConstraints()[0].labelOffY, 0.0);
}

TEST(DimensionPersistence, LegacyKLinesDefaultToDriving) {
    // Neither a 6-field (pre-offset) nor an 8-field (pre-isDriving) K line
    // carries the driving flag. Both must load as DRIVING, or every
    // constraint in every existing project would silently stop enforcing.
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 2\n"
        "K 4 3 1 2 4 0\n"              // 6 fields (legacy)
        "K 5 3 1 2 4 0 1.5 2.5\n"      // 8 fields (pre-isDriving)
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 2u);
    for (const auto& c : sk.getConstraints())
        EXPECT_TRUE(c.isDriving) << "legacy constraint id " << c.id
                                 << " loaded as non-driving";
}

TEST(DimensionPersistence, IsDrivingRoundTrips) {
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 2\n"
        "K 4 3 1 2 4 0 0 0 0\n"        // 9 fields, reference
        "K 5 3 1 2 4 0 0 0 1\n"        // 9 fields, driving
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 2u);
    EXPECT_FALSE(sk.getConstraints()[0].isDriving);
    EXPECT_TRUE(sk.getConstraints()[1].isDriving);

    // And back out through writeSketchBody, then in again.
    std::ostringstream os;
    materializr::ProjectIO::writeSketchBody(os, sk);
    std::istringstream back(os.str());
    Sketch sk2;
    materializr::ProjectIO::parseSketchBody(back, sk2, "SKETCH_END");
    ASSERT_EQ(sk2.getConstraints().size(), 2u);
    EXPECT_FALSE(sk2.getConstraints()[0].isDriving);
    EXPECT_TRUE(sk2.getConstraints()[1].isDriving);
}

TEST(DimensionPersistence, OutOfRangeConstraintTypeIsDropped) {
    // A garbage enum int must not be cast into ConstraintType - the solver's
    // switches have no default arm and the value would be UB.
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 2\n"
        "K 4 999 1 2 4 0 0 0 1\n"      // out of range → dropped
        "K 5 3 1 2 4 0 0 0 1\n"        // valid Distance → kept
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 1u);
    EXPECT_EQ(sk.getConstraints()[0].id, 5);
    EXPECT_EQ(sk.getConstraints()[0].type, ConstraintType::Distance);
}

TEST(DimensionPersistence, WriteSketchBodyPreservesLabelOffsets) {
    // writeSketchBody is used by SketchEditOp for undo/redo snapshots.
    // Verify that label offsets roundtrip through it.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int ln = sk.addLine(a, b);
    int p = sk.addPoint({5.0f, 3.0f});
    Constraint c{};
    c.type = ConstraintType::DistancePointLine;
    c.entityA = p;
    c.entityB = ln;
    c.value = 3.0;
    c.labelOffX = 2.5;
    c.labelOffY = -1.75;
    sk.addConstraint(c);

    // Serialize via writeSketchBody
    std::stringstream ss;
    materializr::ProjectIO::writeSketchBody(ss, sk);

    // Deserialize via parseSketchBody
    Sketch loaded;
    materializr::ProjectIO::parseSketchBody(ss, loaded, "SKETCH_END");

    ASSERT_EQ(loaded.getConstraints().size(), 1u);
    const Constraint& lc = loaded.getConstraints()[0];
    EXPECT_EQ(lc.type, ConstraintType::DistancePointLine);
    EXPECT_DOUBLE_EQ(lc.value, 3.0);
    EXPECT_DOUBLE_EQ(lc.labelOffX, 2.5);
    EXPECT_DOUBLE_EQ(lc.labelOffY, -1.75);
}

#include "modeling/SketchTool.h"

using materializr::DimEntityKind;
using materializr::DimPick;
using materializr::PendingDimension;
using materializr::SketchTool;

namespace {

// 10-unit horizontal line at y=0 and a second line at `deg` degrees from it,
// plus a free point at (5,3). Returns ids via out-params.
struct DimFixture {
    Sketch sk;
    int pA, pB, lnAB;      // horizontal line
    int pC, pD, lnCD;      // rotated line
    int pFree;
    explicit DimFixture(float deg) {
        pA = sk.addPoint({0.0f, 0.0f});
        pB = sk.addPoint({10.0f, 0.0f});
        lnAB = sk.addLine(pA, pB);
        float r = deg * 3.14159265358979f / 180.0f;
        pC = sk.addPoint({0.0f, 5.0f});
        pD = sk.addPoint({10.0f * std::cos(r), 5.0f + 10.0f * std::sin(r)});
        lnCD = sk.addLine(pC, pD);
        pFree = sk.addPoint({5.0f, 3.0f});
    }
};

DimPick pick(DimEntityKind k, int id) { return DimPick{k, id}; }

} // namespace

TEST(DimensionResolve, CircleAloneIsRadius) {
    Sketch sk;
    int c = sk.addPoint({0.0f, 0.0f});
    int ci = sk.addCircle(c, 6.5);
    auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Circle, ci), DimPick{});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Radius);
    EXPECT_EQ(r.entityA, ci);
    EXPECT_NEAR(r.measured, 6.5, 1e-9);
}

TEST(DimensionResolve, LineAloneIsEndpointDistance) {
    DimFixture f(30.0f);
    auto r = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Line, f.lnAB), DimPick{});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Distance);
    EXPECT_EQ(r.entityA, f.pA);
    EXPECT_EQ(r.entityB, f.pB);
    EXPECT_NEAR(r.measured, 10.0, 1e-6);
}

TEST(DimensionResolve, PointPointIsDistance) {
    DimFixture f(30.0f);
    auto r = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Point, f.pA),
                                          pick(DimEntityKind::Point, f.pFree));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Distance);
    EXPECT_NEAR(r.measured, std::sqrt(25.0 + 9.0), 1e-6);
}

TEST(DimensionResolve, PointLineEitherOrderIsDistancePointLine) {
    DimFixture f(30.0f);
    auto r1 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Point, f.pFree),
                                           pick(DimEntityKind::Line, f.lnAB));
    auto r2 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Line, f.lnAB),
                                           pick(DimEntityKind::Point, f.pFree));
    for (const auto& r : {r1, r2}) {
        ASSERT_TRUE(r.valid);
        EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
        EXPECT_EQ(r.entityA, f.pFree);
        EXPECT_EQ(r.entityB, f.lnAB);
        EXPECT_NEAR(r.measured, 3.0, 1e-6);
    }
}

TEST(DimensionResolve, SeparatedRailsDimensionAsGapWhateverTheTilt) {
    // Contact rule: these rails never touch (carriers cross far outside
    // both segments), so the pair dimensions as a GAP at any tilt - the old
    // two-tier window committed an angle for anything past 0.01 deg. These
    // picks carry no click info, so the historic first-candidate pin stands;
    // a click would break score ties at every tilt (pinned in
    // GapAnchorFollowsClickOnScoreTies).
    DimFixture par(0.001f);
    auto rp = SketchTool::resolveDimension(par.sk, pick(DimEntityKind::Line, par.lnAB),
                                           pick(DimEntityKind::Line, par.lnCD));
    ASSERT_TRUE(rp.valid);
    EXPECT_EQ(rp.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(rp.entityA, par.pC);   // second line's start point
    EXPECT_EQ(rp.entityB, par.lnAB); // measured against the first line
    EXPECT_NEAR(rp.measured, 5.0, 1e-3);

    // 30 deg apart and still separated: gap, not arc - "dimension these two
    // lines" between rails that never meet reads as the distance between
    // them. Score tie (both feet inside), no click info -> first candidate.
    DimFixture ang(30.0f);
    auto ra = SketchTool::resolveDimension(ang.sk, pick(DimEntityKind::Line, ang.lnAB),
                                           pick(DimEntityKind::Line, ang.lnCD));
    ASSERT_TRUE(ra.valid);
    EXPECT_EQ(ra.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(ra.entityA, ang.pC);
    EXPECT_EQ(ra.entityB, ang.lnAB);
    EXPECT_NEAR(ra.measured, 5.0, 1e-3);

    // Shift (forceAngle) on the same separated pair forces the angle - the
    // marker falls back to the wedge geometry's phantom-vertex tier.
    auto rf = SketchTool::resolveDimension(ang.sk, pick(DimEntityKind::Line, ang.lnAB),
                                           pick(DimEntityKind::Line, ang.lnCD), true);
    ASSERT_TRUE(rf.valid);
    EXPECT_EQ(rf.type, ConstraintType::Angle);
    EXPECT_EQ(rf.entityA, ang.lnAB);
    EXPECT_EQ(rf.entityB, ang.lnCD);
    EXPECT_NEAR(rf.measured, 30.0 * 3.14159265358979 / 180.0, 1e-4); // signed, B rel A
}

TEST(DimensionResolve, AntiParallelLinesGiveDistance) {
    // 179.999° apart folds to 0.001° - parallel within the exact tier. The
    // rails are separated, so the contact rule gives the gap anyway. No
    // click info here, so the first candidate pins as before; a click would
    // decide among tied ends like any separated pair. (The old 179.5° case
    // folds to 0.5° - separated pairs dimension as a gap at ANY tilt now.)
    DimFixture f(179.999f);
    auto r = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Line, f.lnAB),
                                          pick(DimEntityKind::Line, f.lnCD));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, f.pC);
    EXPECT_EQ(r.entityB, f.lnAB);
}

TEST(DimensionResolve, ParallelPickPrefersEndpointOverFirstSegment) {
    // Second line drawn so its START's perpendicular foot lands past the
    // first segment's end (t≈1.5) while its END's foot lands inside (t≈0.5).
    // The dim must pin the END point, or the label hangs off to the side
    // over unrelated geometry (the rectangle "third line" bug).
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int lnA = sk.addLine(a, b);
    int cS = sk.addPoint({15.0f, 5.0f});
    int cE = sk.addPoint({5.0f, 5.0f});
    int lnC = sk.addLine(cS, cE);
    auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnA),
                                          pick(DimEntityKind::Line, lnC));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, cE); // endpoint whose foot is inside the first segment
    EXPECT_EQ(r.entityB, lnA);
    EXPECT_NEAR(r.measured, 5.0, 1e-6);
}

TEST(DimensionResolve, InvalidCombosAreInvalid) {
    Sketch sk;
    int p = sk.addPoint({5.0f, 0.0f});
    // lone point
    auto r2 = SketchTool::resolveDimension(sk, pick(DimEntityKind::Point, p), DimPick{});
    EXPECT_FALSE(r2.valid);
    // dangling id
    auto r3 = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, 9999), DimPick{});
    EXPECT_FALSE(r3.valid);
}

TEST(DimensionResolve, TwoCirclesGiveRimGap) {
    Sketch sk;
    int cA = sk.addPoint({0.0f, 0.0f});
    int ciA = sk.addCircle(cA, 5.0);
    int cB = sk.addPoint({8.0f, 6.0f}); // centre distance 10
    int ciB = sk.addCircle(cB, 3.0);
    auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Circle, ciA),
                                          pick(DimEntityKind::Circle, ciB));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::CircleGap);
    EXPECT_EQ(r.entityA, ciA); // the circles, not their centre points
    EXPECT_EQ(r.entityB, ciB);
    EXPECT_NEAR(r.measured, 2.0, 1e-6); // 10 - 5 - 3
}

// Degenerate pick: a point that IS an endpoint of the target line measures a
// perpendicular distance of 0 by construction, which - if resolveDimension
// let it through - would create a DistancePointLine constraint whose
// applyCorrection has nothing to correct along (see the solver-side
// DegeneratePointOnOwnLineStaysBounded test above). Both reachable paths
// (direct point+line pick, and the line-line parallel branch whose derived
// point is the second line's own start) must reject instead.
TEST(DimensionResolve, RejectsPointOnOwnLineEndpoint) {
    DimFixture f(30.0f);
    // pA is the START point of lnAB itself.
    auto r1 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Point, f.pA),
                                           pick(DimEntityKind::Line, f.lnAB));
    EXPECT_FALSE(r1.valid);
    // pB is the END point of lnAB - same rejection, opposite endpoint and
    // opposite pick order (line first, point second).
    auto r2 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Line, f.lnAB),
                                           pick(DimEntityKind::Point, f.pB));
    EXPECT_FALSE(r2.valid);
    // Sanity: a genuinely off-line point through the same branch still
    // resolves normally (guards against an over-broad rejection).
    auto r3 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Point, f.pFree),
                                           pick(DimEntityKind::Line, f.lnAB));
    EXPECT_TRUE(r3.valid);
}

TEST(DimensionResolve, ChainedSharedVertexKinkDimsAsAngle_ExactCollinearStillRejected) {
    Sketch sk;
    int pA = sk.addPoint({0.0f, 0.0f});
    int pB = sk.addPoint({10.0f, 0.0f});
    int lnAB = sk.addLine(pA, pB);
    // Second line starts exactly AT pB (a chained segment sharing the
    // vertex, e.g. drawn as a continuing line chain) and is nearly
    // collinear with AB (~0.29 deg). Shared endpoint -> TOUCHING under the
    // contact rule, and the kink is above the exact tier, so the pair
    // commits a signed ANGLE at the shared corner (matches
    // NearParallelSharedVertexKinkDimsAsAngle in the click-flow suite).
    int pF = sk.addPoint({20.0f, 0.05f});
    int lnBF = sk.addLine(pB, pF);
    auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnAB),
                                          pick(DimEntityKind::Line, lnBF));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Angle);
    EXPECT_EQ(r.entityA, lnAB);
    EXPECT_EQ(r.entityB, lnBF);
    EXPECT_NEAR(r.measured, std::atan(0.005f), 1e-4f);   // signed, B rel A

    // Exactly collinear chained segments still refuse: touching AND
    // parallel-within-noise is a chain continuation - the gap is ~0 by
    // construction and the angle reads 0/180 deg, nothing dimensionable.
    Sketch sk2;
    int qA = sk2.addPoint({0.0f, 0.0f});
    int qB = sk2.addPoint({10.0f, 0.0f});
    int lnQA = sk2.addLine(qA, qB);
    int qF = sk2.addPoint({20.0f, 0.0f});
    int lnQB = sk2.addLine(qB, qF);
    auto r2 = SketchTool::resolveDimension(sk2, pick(DimEntityKind::Line, lnQA),
                                           pick(DimEntityKind::Line, lnQB));
    EXPECT_FALSE(r2.valid);
}

// Contact-window contract pin (SketchTool.h): type selection hinges on
// CONTACT, not tilt. Carriers crossing on - or within 25% of - either
// segment touch and dimension the corner angle; a crossing that lands just
// PAST that window leaves the pair separated and it dimensions as a gap.
// The old two-tier tilt thresholds are gone from type selection; the 1 deg
// tolerance lives solely in linesParallelWithinDimTol (the mirrored-
// DistancePointLine dedup). Boundary geometry: A along +X (length 60), B
// vertical at x=74 crosses A's carrier at tA = 74/60 ~ 1.233 (inside the
// 1.25 edge -> touching); at x=76 tA ~ 1.267 lands outside -> separated.
TEST(DimensionResolve, ContactWindowDecidesAngleVsGap) {
    {   // tA ~ 1.233 <= 1.25: touching -> signed angle B rel A = +90 deg.
        Sketch sk;
        const int p0 = sk.addPoint({0.0f, 0.0f});
        const int p1 = sk.addPoint({60.0f, 0.0f});
        const int la = sk.addLine(p0, p1);
        const int q0 = sk.addPoint({74.0f, -10.0f});
        const int q1 = sk.addPoint({74.0f, 10.0f});
        const int lb = sk.addLine(q0, q1);
        auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, la),
                                              pick(DimEntityKind::Line, lb));
        ASSERT_TRUE(r.valid);
        EXPECT_EQ(r.type, ConstraintType::Angle);
        EXPECT_NEAR(r.measured, 3.14159265358979 / 2.0, 1e-4);
    }
    {   // tA ~ 1.267 > 1.25: separated -> gap. Both of B's endpoints foot
        // identically outside A (t ~ 1.27), no click info -> first candidate
        // pins and the perpendicular distance to A's carrier is 10 mm.
        Sketch sk;
        const int p0 = sk.addPoint({0.0f, 0.0f});
        const int p1 = sk.addPoint({60.0f, 0.0f});
        const int la = sk.addLine(p0, p1);
        const int q0 = sk.addPoint({76.0f, -10.0f});
        const int q1 = sk.addPoint({76.0f, 10.0f});
        const int lb = sk.addLine(q0, q1);
        auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, la),
                                              pick(DimEntityKind::Line, lb));
        ASSERT_TRUE(r.valid);
        EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
        EXPECT_NEAR(r.measured, 10.0, 1e-3);
    }
}

// dimClickStation: the ONE projection+clamp behind both the tentative
// preview's leader origin and dimGapStationLabel's commit station - they
// must never disagree about where the click is.
TEST(DimensionResolve, ClickStationProjectsAndClamps) {
    // Interior click projects exactly onto the carrier (offset ignored).
    const glm::vec2 in = materializr::dimClickStation({0.0f, 0.0f},
                                                      {60.0f, 0.0f},
                                                      {17.0f, 3.0f});
    EXPECT_NEAR(in.x, 17.0f, 1e-4f);
    EXPECT_NEAR(in.y, 0.0f, 1e-4f);
    // Past the end -> clamped to the end station.
    const glm::vec2 past = materializr::dimClickStation({0.0f, 0.0f},
                                                        {60.0f, 0.0f},
                                                        {80.0f, -2.0f});
    EXPECT_NEAR(past.x, 60.0f, 1e-4f);
    // Before the start -> clamped.
    const glm::vec2 before = materializr::dimClickStation({0.0f, 0.0f},
                                                          {60.0f, 0.0f},
                                                          {-5.0f, 1.0f});
    EXPECT_NEAR(before.x, 0.0f, 1e-4f);
    // Degenerate segment -> the click itself.
    const glm::vec2 deg = materializr::dimClickStation({4.0f, 4.0f},
                                                       {4.0f, 4.0f},
                                                       {9.0f, 9.0f});
    EXPECT_FLOAT_EQ(deg.x, 9.0f);
    EXPECT_FLOAT_EQ(deg.y, 9.0f);
}

// Click-station anchoring for line-line gap dims (user-locked: "start the
// dimension where I clicked, run straight across, no snapping to ends or
// middle"). resolveDimension stamps the FIRST pick's click as the pending
// station; dimGapStationLabel() turns it into the stored label position -
// the gap midpoint at the click's station along the carrier - so the
// rendered dimension line starts at the click point.
TEST(DimensionResolve, GapStationCarriesFirstClickAndLabelsAtStation) {
    // Two horizontal rails: carrier A along y=0 (x 0..60), B along y=14.
    Sketch sk;
    const int p0 = sk.addPoint({0.0f, 0.0f});
    const int p1 = sk.addPoint({60.0f, 0.0f});
    const int la = sk.addLine(p0, p1);
    const int q0 = sk.addPoint({0.0f, 14.0f});
    const int q1 = sk.addPoint({60.0f, 14.0f});
    const int lb = sk.addLine(q0, q1);

    // First click at x=17 on rail A; second click near B's right end.
    DimPick pa{DimEntityKind::Line, la, glm::vec2(17.0f, 0.0f)};
    DimPick pb{DimEntityKind::Line, lb, glm::vec2(55.0f, 14.0f)};
    auto r = SketchTool::resolveDimension(sk, pa, pb);
    ASSERT_TRUE(r.valid);
    ASSERT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_NEAR(r.measured, 14.0, 1e-3);
    // Station = the FIRST pick's click (the carrier's), not the second's.
    EXPECT_FLOAT_EQ(r.station.x, 17.0f);
    EXPECT_FLOAT_EQ(r.station.y, 0.0f);

    // Label position: gap midpoint at the click's station -> (17, 7).
    const auto* dp = sk.getPoint(r.entityA);   // pinned point on B
    ASSERT_TRUE(dp != nullptr);
    const glm::vec2 labelPos = materializr::dimGapStationLabel(
        {0.0f, 0.0f}, {60.0f, 0.0f}, dp->pos, r.station);
    EXPECT_NEAR(labelPos.x, 17.0f, 1e-4f);
    EXPECT_NEAR(labelPos.y, 7.0f, 1e-4f);

    // No click info (programmatic picks) keeps auto placement: zero station.
    auto r2 = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, la),
                                           pick(DimEntityKind::Line, lb));
    ASSERT_TRUE(r2.valid);
    EXPECT_FLOAT_EQ(r2.station.x, 0.0f);
    EXPECT_FLOAT_EQ(r2.station.y, 0.0f);
}

// dimGapStationLabel clamps the station like the renderer does, so a click
// past the carrier's end still labels at the end station instead of
// floating beyond the segment.
TEST(DimensionResolve, GapStationLabelClampsToCarrierEnds) {
    // Click at x=80 on a carrier spanning x 0..60 -> clamped to t=60.
    const glm::vec2 labelPos = materializr::dimGapStationLabel(
        {0.0f, 0.0f}, {60.0f, 0.0f}, {60.0f, 14.0f}, {80.0f, 0.0f});
    EXPECT_NEAR(labelPos.x, 60.0f, 1e-4f);
    EXPECT_NEAR(labelPos.y, 7.0f, 1e-4f);
}

// Click-aware gap anchoring (DimPick::pos): on score ties the pinned end
// follows the second click - "measure from below where my cursor is" - at
// EVERY tilt, parallel pairs included. A constant gap reads the same
// everywhere, so for those the click only decides WHICH end anchors; a
// re-pick near the other end resolves different ids and
// applyPendingDimension's same-carrier match replaces in place instead of
// stacking a duplicate. With no click info the historic first-candidate pin
// stands.
TEST(DimensionResolve, GapAnchorFollowsClickOnScoreTies) {
    const float r3 = 0.3f * 3.14159265358979f / 180.0f;
    Sketch sk;
    const int a1 = sk.addPoint({0.0f, 0.0f});
    const int a2 = sk.addPoint({60.0f, 0.0f});
    const int lnA = sk.addLine(a1, a2);
    const int b1 = sk.addPoint({0.0f, 25.0f});
    const int b2 = sk.addPoint({static_cast<float>(60.0 * std::cos(r3)),
                                static_cast<float>(25.0 + 60.0 * std::sin(r3))});
    const int lnB = sk.addLine(b1, b2);

    // Varying gap (0.3 deg kink): both endpoints' feet land inside A's span
    // (score tie), so the click decides - near B's END pins that end and
    // reads ~25.314 mm instead of 25.000 at the start.
    DimPick nearEnd{DimEntityKind::Line, lnB, {45.0f, 25.0f}};
    auto re = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnA), nearEnd);
    ASSERT_TRUE(re.valid);
    EXPECT_EQ(re.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(re.entityA, b2);
    EXPECT_NEAR(re.measured, 25.0 + 60.0 * std::sin(r3), 1e-3);

    // Same pair, click near B's START: the other end anchors, 25.000 mm.
    DimPick nearStart{DimEntityKind::Line, lnB, {15.0f, 25.0f}};
    auto rs = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnA), nearStart);
    ASSERT_TRUE(rs.valid);
    EXPECT_EQ(rs.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(rs.entityA, b1);
    EXPECT_NEAR(rs.measured, 25.0, 1e-3);

    // Constant gap (exact parallels): the click still decides WHICH end
    // anchors - a click near C's END pins that end (the gap reads 50 mm at
    // both ends). applyPendingDimension's same-carrier match keeps the
    // re-pick replacing the dimension in place.
    const int c1 = sk.addPoint({0.0f, 50.0f});
    const int c2 = sk.addPoint({60.0f, 50.0f});
    const int lnC = sk.addLine(c1, c2);
    DimPick rightClick{DimEntityKind::Line, lnC, {55.0f, 50.0f}};
    auto rp = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnA), rightClick);
    ASSERT_TRUE(rp.valid);
    EXPECT_EQ(rp.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(rp.entityA, c2) << "click near C's end pins that end";
    EXPECT_NEAR(rp.measured, 50.0, 1e-3);

    // No click info (programmatic resolve / tests): the historic
    // deterministic pin stands - first candidate on ties.
    auto rn = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnA),
                                           DimPick{DimEntityKind::Line, lnC});
    ASSERT_TRUE(rn.valid);
    EXPECT_EQ(rn.entityA, c1);
    EXPECT_NEAR(rn.measured, 50.0, 1e-3);
}

// Epsilon guards in the line-line branch scale with sketch extent (the
// solver's noise floor 4*FLT_EPSILON*extent - see SketchSolver.cpp): fixed
// epsilons tuned at small sketches let representation-noise geometry
// through at large coordinates. Each guard is pinned from both sides -
// refused at ~500 mm, still committing near the origin.

// A 10 nm segment is below the noise floor once the sketch reaches a few
// hundred mm: its direction is float garbage, so the pair must be refused
// instead of dimensioned from it. Near the origin the same segment is above
// the floor and the pair commits - as a gap now: the carriers cross at the
// sliver's start, which lands OUTSIDE the horizontal line's contact window
// (t ~ -1.67), so the separated-pair default applies.
TEST(DimensionResolve, SubNoiseSliversScaleEpsilonWithExtent) {
    {   // Extent ~530 mm -> floor ~2.5e-4 mm > 1e-5 mm sliver: refuse.
        Sketch sk;
        int p1 = sk.addPoint({500.0f, 0.0f});
        int p2 = sk.addPoint({500.0f, 1e-5f});
        int sliver = sk.addLine(p1, p2);
        int p3 = sk.addPoint({520.0f, 0.0f});
        int p4 = sk.addPoint({530.0f, 0.0f});
        int horiz = sk.addLine(p3, p4);
        auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, sliver),
                                              pick(DimEntityKind::Line, horiz));
        EXPECT_FALSE(r.valid);
    }
    {   // Extent 8 mm -> floor ~3.8e-6 mm < 1e-5 mm sliver: commits.
        Sketch sk;
        int p1 = sk.addPoint({0.0f, 0.0f});
        int p2 = sk.addPoint({0.0f, 1e-5f});
        int sliver = sk.addLine(p1, p2);
        int p3 = sk.addPoint({5.0f, 0.0f});
        int p4 = sk.addPoint({8.0f, 0.0f});
        int horiz = sk.addLine(p3, p4);
        auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, sliver),
                                              pick(DimEntityKind::Line, horiz));
        ASSERT_TRUE(r.valid);
        // Separated under the contact rule (the carriers' crossing lands
        // outside the horizontal line's window) -> gap: both endpoints' feet
        // sit at the sliver carrier's origin, so the first candidate pins and
        // the perpendicular distance is 5 mm.
        EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
        EXPECT_NEAR(r.measured, 5.0, 1e-3);
    }
}

// A collinear chain whose join points carry different ids but sit ~10 nm
// apart - what a Coincident-constrained chain looks like after the solver's
// extent-scaled tolerance. The gap gate scales for the same reason: at
// ~600 mm that jitter is below representation noise and must be refused;
// near the origin it is above the floor and still dims as a gap.
TEST(DimensionResolve, SubNoiseGapsScaleEpsilonWithExtent) {
    {   // Extent ~620 mm -> floor ~3e-4 mm > 1e-5 mm jitter: refuse.
        Sketch sk;
        int a1 = sk.addPoint({500.0f, 0.0f});
        int a2 = sk.addPoint({560.0f, 0.0f});
        int lnA = sk.addLine(a1, a2);
        int b1 = sk.addPoint({560.0f, 1e-5f});
        int b2 = sk.addPoint({620.0f, 1e-5f});
        int lnB = sk.addLine(b1, b2);
        auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnA),
                                              pick(DimEntityKind::Line, lnB));
        EXPECT_FALSE(r.valid);
    }
    {   // Extent 20 mm -> floor ~9.5e-6 mm < 1e-5 mm jitter: gap dims.
        Sketch sk;
        int a1 = sk.addPoint({0.0f, 0.0f});
        int a2 = sk.addPoint({10.0f, 0.0f});
        int lnA = sk.addLine(a1, a2);
        int b1 = sk.addPoint({10.0f, 1e-5f});
        int b2 = sk.addPoint({20.0f, 1e-5f});
        int lnB = sk.addLine(b1, b2);
        auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnA),
                                              pick(DimEntityKind::Line, lnB));
        ASSERT_TRUE(r.valid);
        EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
        EXPECT_NEAR(r.measured, 1e-5, 1e-9);
    }
}

// linesParallelWithinDimTol keeps resolveDimension's line-line branch fold
// test as a standalone helper - type selection no longer consults it (the
// contact rule decides Angle vs gap); the mirrored-DistancePointLine dedup
// in Application::applyPendingDimension gates on it (Application-level
// logic remains untestable here per the established exception; this
// standalone helper is the part of that fix that IS unit-testable).
TEST(DimensionResolve, LinesParallelWithinDimTol) {
    DimFixture par(0.5f);   // inside the 1 deg threshold
    EXPECT_TRUE(SketchTool::linesParallelWithinDimTol(par.sk, par.lnAB, par.lnCD));

    DimFixture ang(30.0f);  // well past the threshold
    EXPECT_FALSE(SketchTool::linesParallelWithinDimTol(ang.sk, ang.lnAB, ang.lnCD));

    DimFixture anti(179.5f); // anti-parallel: folds to 0.5 deg, inside threshold
    EXPECT_TRUE(SketchTool::linesParallelWithinDimTol(anti.sk, anti.lnAB, anti.lnCD));

    // Dangling / self / degenerate inputs are all false, not crashes.
    EXPECT_FALSE(SketchTool::linesParallelWithinDimTol(par.sk, par.lnAB, 9999));
    Sketch degenerate;
    int dp1 = degenerate.addPoint({0.0f, 0.0f});
    int dp2 = degenerate.addPoint({0.0f, 0.0f}); // zero-length line
    int dln = degenerate.addLine(dp1, dp2);
    int dp3 = degenerate.addPoint({5.0f, 0.0f});
    int dp4 = degenerate.addPoint({10.0f, 0.0f});
    int dln2 = degenerate.addLine(dp3, dp4);
    EXPECT_FALSE(SketchTool::linesParallelWithinDimTol(degenerate, dln, dln2));
}

// The triangle-altitude scenario the parallel gate exists to prevent: two
// lines sharing endpoint p2 but at a real (non-parallel) angle. Dimensioning
// p1-to-L2 then, separately, p2-to-L1 satisfies the OLD mirrored-DPL
// endpoint-membership check (each picked point is an endpoint of the OTHER
// line) but is not the same physical gap - the fix's parallel gate must
// reject it so applyPendingDimension (untestable here) falls through to
// adding a second, independent constraint instead of overwriting the first.
TEST(DimensionResolve, TriangleAltitudeIsNotMirroredDPL) {
    Sketch sk;
    // A right-angle-ish triangle: L1 = p1-p2 (horizontal), L2 = p2-p3
    // (vertical) - 90 deg apart, nowhere near the 1 deg parallel tolerance.
    int p1 = sk.addPoint({0.0f, 0.0f});
    int p2 = sk.addPoint({10.0f, 0.0f});
    int l1 = sk.addLine(p1, p2);
    int p3 = sk.addPoint({10.0f, 10.0f});
    int l2 = sk.addLine(p2, p3);
    EXPECT_FALSE(SketchTool::linesParallelWithinDimTol(sk, l1, l2));
}

TEST(DimensionResolve, CircleCentreToLineIsDistancePointLine) {
    // Hole-centre-to-edge: the single most common machining dimension. The
    // circle pick substitutes its centre point.
    Sketch sk;
    int la = sk.addPoint({0.0f, 0.0f});
    int lb = sk.addPoint({20.0f, 0.0f});
    int ln = sk.addLine(la, lb);
    int ctr = sk.addPoint({10.0f, 7.0f});
    int ci  = sk.addCircle(ctr, 2.0);

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Circle, ci},
                                              {DimEntityKind::Line, ln});
    ASSERT_TRUE(r.valid) << "circle+line must resolve, not be rejected";
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, ctr) << "should measure from the circle's centre";
    EXPECT_EQ(r.entityB, ln);
    EXPECT_NEAR(r.measured, 7.0, 1e-6);
}

TEST(DimensionResolve, CircleCentreToLineIsOrderIndependent) {
    Sketch sk;
    int la = sk.addPoint({0.0f, 0.0f});
    int lb = sk.addPoint({20.0f, 0.0f});
    int ln = sk.addLine(la, lb);
    int ctr = sk.addPoint({10.0f, 7.0f});
    int ci  = sk.addCircle(ctr, 2.0);

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Line, ln},
                                              {DimEntityKind::Circle, ci});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, ctr);
    EXPECT_NEAR(r.measured, 7.0, 1e-6);
}

TEST(DimensionResolve, CircleCentreToPointIsDistance) {
    Sketch sk;
    int ctr = sk.addPoint({0.0f, 0.0f});
    int ci  = sk.addCircle(ctr, 2.0);
    int p   = sk.addPoint({3.0f, 4.0f});

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Circle, ci},
                                              {DimEntityKind::Point, p});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Distance);
    EXPECT_NEAR(r.measured, 5.0, 1e-6);
}

TEST(DimensionResolve, ArcCentreToLineWorksToo) {
    Sketch sk;
    int la = sk.addPoint({0.0f, 0.0f});
    int lb = sk.addPoint({20.0f, 0.0f});
    int ln = sk.addLine(la, lb);
    int ctr = sk.addPoint({5.0f, 9.0f});
    int s   = sk.addPoint({8.0f, 9.0f});
    int e   = sk.addPoint({5.0f, 12.0f});
    int ar  = sk.addArc(ctr, s, e, 3.0);

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Arc, ar},
                                              {DimEntityKind::Line, ln});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, ctr);
    EXPECT_NEAR(r.measured, 9.0, 1e-6);
}

TEST(DimensionResolve, TwoCirclesStillGiveRimGapNotCentreDistance) {
    // Regression: the centre-substitution above must not swallow the
    // circle+circle case, which stays a rim-to-rim gap.
    Sketch sk;
    int cA = sk.addPoint({0.0f, 0.0f});
    int ciA = sk.addCircle(cA, 5.0);
    int cB = sk.addPoint({20.0f, 0.0f});
    int ciB = sk.addCircle(cB, 3.0);

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Circle, ciA},
                                              {DimEntityKind::Circle, ciB});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::CircleGap);
    EXPECT_NEAR(r.measured, 12.0, 1e-6);
}

TEST(DimensionPersistence, LegacyKLinesCarryNoOrientation) {
    // The orientation pair (which side an unsigned dimension was placed on) is
    // the 10th/11th field. No file written before it existed has it, and a
    // 9-field line leaves the stream failed for the two extractions, so the
    // "not recorded" default must stand rather than picking up garbage.
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 3\n"
        "K 4 3 1 2 4 0\n"                    // 6 fields
        "K 5 3 1 2 4 0 1.5 2.5\n"            // 8 fields
        "K 6 3 1 2 4 0 1.5 2.5 1\n"          // 9 fields (pre-orientation)
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 3u);
    for (const auto& c : sk.getConstraints()) {
        EXPECT_DOUBLE_EQ(c.orientX, 0.0) << "constraint id " << c.id;
        EXPECT_DOUBLE_EQ(c.orientY, 0.0) << "constraint id " << c.id;
        EXPECT_TRUE(c.isDriving) << "constraint id " << c.id;
    }
}

TEST(DimensionPersistence, OrientationRoundTrips) {
    // A point-line distance placed on the NEGATIVE side must come back on the
    // negative side after a save/load, or reopening a project would let the
    // next edit mirror the geometry.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int ln = sk.addLine(a, b);
    int p = sk.addPoint({5.0f, -4.0f});

    Constraint d{};
    d.type = ConstraintType::DistancePointLine;
    d.entityA = p;
    d.entityB = ln;
    d.value = 4.0;
    sk.addConstraint(d);

    SketchSolver solver;
    ASSERT_TRUE(solver.solve(sk, 500, 1e-4));
    ASSERT_LT(sk.getConstraints()[0].orientX, 0.0) << "should record the -1 side";

    std::ostringstream os;
    materializr::ProjectIO::writeSketchBody(os, sk);
    std::istringstream is(os.str());
    Sketch loaded;
    materializr::ProjectIO::parseSketchBody(is, loaded, "SKETCH_END");

    ASSERT_EQ(loaded.getConstraints().size(), 1u);
    EXPECT_DOUBLE_EQ(loaded.getConstraints()[0].orientX,
                     sk.getConstraints()[0].orientX);
    EXPECT_DOUBLE_EQ(loaded.getConstraints()[0].orientY,
                     sk.getConstraints()[0].orientY);
}

TEST(DistanceConstraint, RetypedLengthKeepsTheFirstPoint) {
    // A free line 18 long, retyped to 50 through the dimension popup: the start
    // point stays where it was drawn and only the far end moves. (The solver
    // alone splits the change across both ends.)
    Sketch sk;
    int a = sk.addPoint({3.0f, 4.0f});
    int b = sk.addPoint({3.0f, 22.0f});
    sk.addLine(a, b);
    Constraint c{};
    c.type = ConstraintType::Distance;
    c.entityA = a;
    c.entityB = b;
    c.value = 50.0;
    c.isDriving = true;
    int id = sk.addConstraint(c);

    SketchSolver solver;
    // Control: unseeded, both ends move (this is the old behaviour).
    {
        Sketch plain = sk;
        EXPECT_TRUE(solver.solve(plain, 200, 1e-4));
        EXPECT_NEAR(plain.getPoint(a)->pos.y, -12.0, 1e-3);   // midpoint (13) stays, start drifts
    }
    for (const auto& cn : sk.getConstraints())
        if (cn.id == id) SketchSolver::seedDistanceFromFirst(sk, cn);
    EXPECT_TRUE(solver.solve(sk, 200, 1e-4));
    EXPECT_NEAR(sk.getPoint(a)->pos.x, 3.0, 1e-3);
    EXPECT_NEAR(sk.getPoint(a)->pos.y, 4.0, 1e-3);
    EXPECT_NEAR(sk.getPoint(b)->pos.x, 3.0, 1e-3);
    EXPECT_NEAR(sk.getPoint(b)->pos.y, 54.0, 1e-3);
}

TEST(DistanceConstraint, SeedLeavesOtherConstraintTypesAlone) {
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({5.0f, 0.0f});
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = a;
    c.entityB = b;
    c.value = 9.0;
    SketchSolver::seedDistanceFromFirst(sk, c);
    EXPECT_NEAR(sk.getPoint(b)->pos.x, 5.0, 1e-6);
}
