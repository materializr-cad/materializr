// Select-mode clicks must pick splines, not only points/lines/circles/arcs
// (before this, a spline could only be caught by box-select). Also pins
// SketchTool::pickSpline (nearest wins, closed spline's closing span) and
// selectAll() covering splines.

#include <gtest/gtest.h>

#include "modeling/Sketch.h"
#include "modeling/SketchSolver.h"
#include "modeling/SketchTool.h"
#include "modeling/SvgImport.h"
#include "modeling/TextSketchOp.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <vector>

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

// Grid snap stays ON (the default) so clicks go through onMouseDown's real
// snapping; inferences OFF so snap() is plain grid rounding and cannot pull a
// click back onto the spline.
void initSelectTool(SketchTool& tool, Sketch& sk, SketchSolver& solver) {
    tool.setSketch(&sk);
    tool.setSolver(&solver);
    tool.setGridStep(1.0f);
    tool.setInferenceLevel(SketchTool::InferenceLevel::Off);
    tool.setMode(SketchToolMode::Select);
}

int addSpline(Sketch& sk, const std::vector<glm::vec2>& ctrl, bool closed = false) {
    std::vector<int> ids;
    for (glm::vec2 p : ctrl) ids.push_back(sk.addPoint(p));
    if (closed) ids.push_back(ids.front());
    return sk.addSpline(ids);
}

float segDist(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
    glm::vec2 ab = b - a;
    float t = glm::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
    return glm::distance(a + ab * t, p);
}

// Curved spline plus an unrelated line; `click` is a point on the drawn curve
// that only a sampled-curve, raw-cursor pick can hit.
struct Fixture {
    Sketch sk;
    SketchSolver solver;
    SketchTool tool;
    int splineId = -1;
    int lineId = -1;
    glm::vec2 click{0.0f};
    glm::vec2 miss{10.0f, 16.0f};

    void build() {
        initSelectTool(tool, sk, solver);
        const std::vector<glm::vec2> ctrl{{0, 0}, {10, 10}, {20, 0}};
        splineId = addSpline(sk, ctrl);
        lineId = sk.addLine(sk.addPoint({0, -10}), sk.addPoint({20, -10}));

        const float tol = tool.selectTolerance();
        const auto& sp = sk.getSplines().front();
        bool found = false;
        for (glm::vec2 q : sk.sampleSpline2D(sp, 48)) {
            const glm::vec2 rounded{std::round(q.x), std::round(q.y)};
            if (tool.coincidentPoint(q) != -1) continue;           // a point would win
            if (segDist(q, ctrl[0], ctrl[1]) <= tol ||
                segDist(q, ctrl[1], ctrl[2]) <= tol) continue;       // polygon would hit too
            if (tool.pickSpline(rounded, tol) != -1) continue;      // snapping would still hit
            click = q;
            found = true;
            break;
        }
        ASSERT_TRUE(found) << "no discriminating click point on the spline";
        ASSERT_EQ(tool.pickSpline(click, tol), splineId);
        ASSERT_EQ(tool.coincidentPoint(miss), -1);
        ASSERT_EQ(tool.pickSpline(miss, tol), -1);
    }
};

TEST(SketchSplineClickSelect, ClickSelectsSpline) {
    Fixture f;
    ASSERT_NO_FATAL_FAILURE(f.build());
    f.tool.setSelectionFull({}, {f.lineId}, {}, {}, {});

    f.tool.onMouseDown(f.click, false);

    EXPECT_EQ(f.tool.getSelectedSplines(), std::set<int>{f.splineId});
    EXPECT_TRUE(f.tool.getSelectedLines().empty());
    EXPECT_TRUE(f.tool.getSelectedPoints().empty());
}

TEST(SketchSplineClickSelect, CtrlClickTogglesSpline) {
    Fixture f;
    ASSERT_NO_FATAL_FAILURE(f.build());
    f.tool.setSelectionFull({}, {f.lineId}, {}, {}, {});

    f.tool.onMouseDown(f.click, true);
    f.tool.onMouseUp(f.click);
    EXPECT_EQ(f.tool.getSelectedSplines(), std::set<int>{f.splineId});
    EXPECT_EQ(f.tool.getSelectedLines(), std::set<int>{f.lineId});

    f.tool.onMouseDown(f.click, true);
    f.tool.onMouseUp(f.click);
    EXPECT_TRUE(f.tool.getSelectedSplines().empty());
    EXPECT_EQ(f.tool.getSelectedLines(), std::set<int>{f.lineId});
}

TEST(SketchSplineClickSelect, ClickMissSelectsNothing) {
    Fixture f;
    ASSERT_NO_FATAL_FAILURE(f.build());
    f.tool.onMouseDown(f.click, false);
    f.tool.onMouseUp(f.click);
    ASSERT_EQ(f.tool.getSelectedSplines(), std::set<int>{f.splineId});

    f.tool.onMouseDown(f.miss, false);

    EXPECT_FALSE(f.tool.hasElementSelection());
}

TEST(SketchSplineClickSelect, PickSplineReturnsNearest) {
    // Two straight (collinear-control) splines 0.6 apart; the query sits 0.4
    // from A and 0.2 from B, both inside the 0.5 tolerance.
    const std::vector<glm::vec2> a{{0, 0}, {10, 0}, {20, 0}};
    const std::vector<glm::vec2> b{{0, 0.6f}, {10, 0.6f}, {20, 0.6f}};
    for (bool aFirst : {true, false}) {
        Sketch sk;
        SketchSolver solver;
        SketchTool tool;
        initSelectTool(tool, sk, solver);
        int idA, idB;
        if (aFirst) { idA = addSpline(sk, a); idB = addSpline(sk, b); }
        else        { idB = addSpline(sk, b); idA = addSpline(sk, a); }
        (void)idA;
        ASSERT_GE(tool.selectTolerance(), 0.45f);
        EXPECT_EQ(tool.pickSpline({5.0f, 0.4f}, tool.selectTolerance()), idB)
            << "aFirst=" << aFirst;
    }
}

TEST(SketchSplineClickSelect, PickSplineClosedSeam) {
    Sketch sk;
    SketchSolver solver;
    SketchTool tool;
    initSelectTool(tool, sk, solver);
    const int id = addSpline(sk, {{0, 0}, {10, 0}, {10, 10}, {0, 10}}, true);

    // By symmetry the closing span (0,10)->(0,0) bulges out to x = -b just
    // as the first span bulges down to y = -b.
    float minY = std::numeric_limits<float>::max();
    for (glm::vec2 q : sk.sampleSpline2D(sk.getSplines().front(), 12))
        minY = std::min(minY, q.y);
    ASSERT_LT(minY, -0.5f);
    const glm::vec2 onSeam{minY, 5.0f};

    EXPECT_EQ(tool.pickSpline(onSeam, tool.selectTolerance()), id);
}

TEST(SketchSplineClickSelect, SelectAllIncludesSplines) {
    Sketch sk;
    SketchSolver solver;
    SketchTool tool;
    initSelectTool(tool, sk, solver);
    const int s1 = addSpline(sk, {{0, 0}, {10, 10}, {20, 0}});
    const int s2 = addSpline(sk, {{0, 20}, {10, 30}, {20, 20}});
    tool.setSelectionFull({}, {}, {}, {}, {999});

    tool.selectAll();

    EXPECT_EQ(tool.getSelectedSplines(), (std::set<int>{s1, s2}));
}

} // namespace
