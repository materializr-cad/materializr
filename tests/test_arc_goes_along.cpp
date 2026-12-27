// The end of an arc is dragged, moved or turned: the arc goes along (#309). The point moved
// before and the arc stayed where it was, so an outline that was closed was open.
#include "modeling/Sketch.h"
#include "modeling/SketchSolver.h"
#include "modeling/SketchTool.h"
#include "modeling/SvgImport.h"
#include "modeling/TextSketchOp.h"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

// SketchTool's Text / SVG stamp paths are not part of materializr_core (they
// pull in font rendering); stub them so this links.
namespace materializr {
int SvgImport::place(Sketch*, const SvgPaths&, glm::vec2, float, float, float, bool, bool) { return 0; }
int TextSketch::generate(Sketch*, const std::string&, const std::string&,
                         glm::vec2, float, float) { return 0; }
}

using namespace materializr;

namespace {

glm::vec2 at(const Sketch& s, int id) { return s.getPoint(id)->pos; }

const SketchArc& arcOf(const Sketch& s, int id) {
    for (const auto& a : s.getArcs()) if (a.id == id) return a;
    throw std::runtime_error("no such arc");
}

double sweep(const Sketch& s, int id) {
    const SketchArc& a = arcOf(s, id);
    const glm::vec2 c = at(s, a.centerPointId), p = at(s, a.startPointId) - c, q = at(s, a.endPointId) - c;
    double d = std::atan2(q.y, q.x) - std::atan2(p.y, p.x);
    while (d <= 0) d += 2 * M_PI;
    return d;
}

// Both ends lie on the arc.
void expectWhole(const Sketch& s, int id, const char* when) {
    const SketchArc& a = arcOf(s, id);
    const glm::vec2 c = at(s, a.centerPointId);
    EXPECT_NEAR(glm::distance(c, at(s, a.startPointId)), a.radius, 2e-3) << when << ", start";
    EXPECT_NEAR(glm::distance(c, at(s, a.endPointId)), a.radius, 2e-3) << when << ", end";
}

// A half disc: an arc from (10,0) over (0,10) to (-10,0), and the line back.
struct HalfDisc {
    std::shared_ptr<Sketch> s = std::make_shared<Sketch>();
    int centre, start, end, arc, line;
    explicit HalfDisc(double degrees = 180) {
        const double a = degrees * M_PI / 180;
        centre = s->addPoint({0, 0});
        start = s->addPoint({10, 0});
        end = s->addPoint({float(10 * std::cos(a)), float(10 * std::sin(a))});
        arc = s->addArc(centre, start, end, 10);
        line = s->addLine(end, start);
    }
};

// With the mouse, in steps, as the Select tool gets it.
void drag(Sketch& s, glm::vec2 from, glm::vec2 to, int steps = 8) {
    SketchSolver solver;
    SketchTool tool;
    tool.setSketch(&s);
    tool.setSolver(&solver);
    tool.setMode(SketchToolMode::Select);
    tool.setSnapToGridEnabled(false);
    tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
    tool.onMouseMove(from);
    tool.onMouseDown(from);
    for (int i = 1; i <= steps; ++i) tool.onMouseMove(from + (to - from) * (float(i) / steps));
    tool.onMouseUp(to);
}

} // namespace

TEST(ArcGoesAlong, WhenItsEndIsDragged) {
    for (const double degrees : {60.0, 180.0, 270.0}) {
        SCOPED_TRACE(degrees);
        HalfDisc d(degrees);
        const glm::vec2 end = at(*d.s, d.end), to = end + glm::vec2(-6, 4);
        ASSERT_EQ(d.s->buildRegions().size(), 1u);
        drag(*d.s, end, to);
        EXPECT_LT(glm::distance(at(*d.s, d.end), to), 0.05) << "the end follows the mouse";
        EXPECT_LT(glm::distance(at(*d.s, d.start), glm::vec2(10, 0)), 1e-4) << "the other one stays";
        expectWhole(*d.s, d.arc, "dragged");
        EXPECT_NEAR(sweep(*d.s, d.arc) * 180 / M_PI, degrees, 0.1);
        EXPECT_EQ(d.s->buildRegions().size(), 1u) << "still closed";
    }
}

TEST(ArcGoesAlong, ThereAndBackIsTheSameArc) {
    HalfDisc d(120);
    const Sketch before(*d.s);
    const glm::vec2 end = at(before, d.end);
    drag(*d.s, end, end + glm::vec2(-15, 9));
    drag(*d.s, at(*d.s, d.end), end);
    EXPECT_NEAR(arcOf(*d.s, d.arc).radius, 10, 0.02);
    EXPECT_LT(glm::distance(at(*d.s, d.centre), glm::vec2(0, 0)), 0.02);
}

TEST(ArcGoesAlong, WhenTheLineAtItsCornerIsDragged) {
    // A slot: two lines and two half circles.
    Sketch s;
    const int a = s.addPoint({0, 0}), b = s.addPoint({20, 0}), c = s.addPoint({20, 8}), e = s.addPoint({0, 8});
    const int right = s.addPoint({20, 4}), left = s.addPoint({0, 4});
    s.addLine(a, b);
    s.addLine(c, e);
    const int arcRight = s.addArc(right, b, c, 4), arcLeft = s.addArc(left, e, a, 4);
    ASSERT_EQ(s.buildRegions().size(), 1u);
    drag(s, {10, 0}, {10, -6});
    EXPECT_NEAR(at(s, a).y, -6, 0.05);
    EXPECT_NEAR(at(s, b).y, -6, 0.05);
    expectWhole(s, arcRight, "right");
    expectWhole(s, arcLeft, "left");
    EXPECT_NEAR(arcOf(s, arcRight).radius, 7, 0.05);
    EXPECT_EQ(s.buildRegions().size(), 1u);
}

TEST(ArcGoesAlong, WhenItsCentreIsDragged) {
    HalfDisc d(90);
    drag(*d.s, {0, 0}, {-3, -5});
    EXPECT_LT(glm::distance(at(*d.s, d.start), glm::vec2(10, 0)), 1e-4);
    EXPECT_LT(glm::distance(at(*d.s, d.end), glm::vec2(0, 10)), 1e-4);
    expectWhole(*d.s, d.arc, "centre dragged");
    EXPECT_GT(arcOf(*d.s, d.arc).radius, 11);
}

TEST(ArcGoesAlong, ACircleAroundTheSameCentreStays) {
    HalfDisc d(90);
    const int circle = d.s->addCircle(d.centre, 3);
    drag(*d.s, {0, 10}, {-9, 14});
    EXPECT_LT(glm::distance(at(*d.s, d.centre), glm::vec2(0, 0)), 1e-6) << "the circle's centre as well";
    EXPECT_NEAR(arcOf(*d.s, d.arc).radius, 10, 1e-6);
    expectWhole(*d.s, d.arc, "end slides on the arc");
    EXPECT_GT(sweep(*d.s, d.arc) * 180 / M_PI, 110) << "it went along the arc";
    for (const auto& c : d.s->getCircles()) if (c.id == circle) EXPECT_NEAR(c.radius, 3, 1e-9);
}

TEST(ArcGoesAlong, ADimensionHoldsTheRadius) {
    HalfDisc d(90);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = d.arc;
    c.value = 10;
    d.s->addConstraint(c);
    drag(*d.s, {0, 10}, {-4, 9});
    EXPECT_NEAR(arcOf(*d.s, d.arc).radius, 10, 1e-3);
    expectWhole(*d.s, d.arc, "with a radius");
    // Further than the arc can reach.
    drag(*d.s, at(*d.s, d.end), {-60, 0});
    EXPECT_NEAR(arcOf(*d.s, d.arc).radius, 10, 1e-3);
    expectWhole(*d.s, d.arc, "out of reach");
}

// The handles set each point from where it was at the start, so the arc is fitted from there.
TEST(ArcGoesAlong, WhenItIsMovedOrTurnedWithTheHandles) {
    for (const bool all : {false, true}) {
        SCOPED_TRACE(all ? "with its centre" : "the line only");
        HalfDisc d(180);
        const Sketch before(*d.s);
        std::set<int> moved{d.start, d.end};
        if (all) moved.insert(d.centre);
        std::vector<std::pair<int, glm::vec2>> from;
        for (int id : moved) from.push_back({id, at(before, id)});
        for (const float x : {1.0f, 5.0f, 12.0f}) {   // three pictures of one drag
            for (const auto& [id, pos] : from) d.s->movePoint(id, pos + glm::vec2(x, 2 * x));
            d.s->refitArcs(before, moved);
            expectWhole(*d.s, d.arc, "moved");
            EXPECT_NEAR(arcOf(*d.s, d.arc).radius, 10, 1e-3);
            EXPECT_LT(glm::distance(at(*d.s, d.centre), glm::vec2(x, 2 * x)), 2e-3);
        }
        for (const double degrees : {10.0, 45.0, 170.0}) {
            d.s->rotatePointsAbout(from, {3, 1}, degrees * M_PI / 180, before.getConstraints());
            d.s->refitArcs(before, moved);
            expectWhole(*d.s, d.arc, "turned");
            EXPECT_NEAR(arcOf(*d.s, d.arc).radius, 10, 2e-3);
            EXPECT_NEAR(sweep(*d.s, d.arc) * 180 / M_PI, 180, 0.1);
            EXPECT_EQ(d.s->buildRegions().size(), 1u);
        }
    }
}

// Two arcs around one centre, as Offset makes them: one of them is moved away.
TEST(ArcGoesAlong, OneOfTwoAroundTheSameCentre) {
    HalfDisc d(180);
    const int p = d.s->addPoint({6, 0}), q = d.s->addPoint({-6, 0});
    const int inner = d.s->addArc(d.centre, p, q, 6);
    const Sketch before(*d.s);
    const std::set<int> moved{d.start, d.end};
    for (int id : moved) d.s->movePoint(id, at(before, id) + glm::vec2(0, 5));
    d.s->refitArcs(before, moved);
    expectWhole(*d.s, d.arc, "outer");
    expectWhole(*d.s, inner, "inner");
    EXPECT_LT(glm::distance(at(*d.s, arcOf(*d.s, inner).centerPointId), glm::vec2(0, 0)), 1e-6);
    EXPECT_LT(glm::distance(at(*d.s, arcOf(*d.s, d.arc).centerPointId), glm::vec2(0, 5)), 1e-3);
}
