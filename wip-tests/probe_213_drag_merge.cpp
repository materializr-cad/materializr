// #213: drag a line's loose end onto the start corner in Select, per inference level / drop offset.
#include <gtest/gtest.h>
#include "modeling/Sketch.h"
#include "modeling/SketchSolver.h"
#include "modeling/SketchTool.h"
#include "modeling/SvgImport.h"
#include "modeling/TextSketchOp.h"
namespace materializr {
int SvgImport::place(Sketch*, const SvgPaths&, glm::vec2, float, float, float, bool, bool) { return 0; }
int TextSketch::generate(Sketch*, const std::string&, const std::string&, glm::vec2, float, float) { return 0; }
}
using materializr::Sketch; using materializr::SketchSolver; using materializr::SketchTool; using materializr::SketchToolMode;
using IL = SketchTool::InferenceLevel;

static void run(IL lvl, bool snap, float off) {
    Sketch sk; SketchSolver solver; SketchTool tool;
    tool.setSketch(&sk); tool.setSolver(&solver); tool.setGridStep(0.5f); tool.setSnapToGridEnabled(snap);
    tool.setInferenceLevel(lvl);
    int p1 = sk.addPoint({-10,-10}), p2 = sk.addPoint({-10,0}), p4 = sk.addPoint({0,0}),
        p6 = sk.addPoint({0,-10}), p8 = sk.addPoint({-8,-10});
    sk.addLine(p1,p2); sk.addLine(p2,p4); sk.addLine(p4,p6); sk.addLine(p6,p8);
    tool.setMode(SketchToolMode::Select);
    tool.onMouseMove({-8,-10});
    tool.onMouseDown({-8,-10});
    for (float x = -8.5f; x >= -10.0f + off - 1e-4f; x -= 0.25f) tool.onMouseMove({x,-10.0f});
    tool.onMouseMove({-10.0f + off,-10.0f});
    tool.onMouseUp({-10.0f + off,-10.0f});
    const auto* a = sk.getPoint(p8);
    printf("lvl=%d snap=%d off=%.2f -> points=%zu  p8=%s\n", (int)lvl, snap, off, sk.getPoints().size(),
           a ? (std::to_string(a->pos.x)+","+std::to_string(a->pos.y)).c_str() : "merged");
}
TEST(Probe213, Variants) {
    for (IL l : {IL::Full, IL::Reduced, IL::Off, IL::Max}) for (bool snap : {true,false}) for (float off : {0.0f, 0.04f, 0.2f}) run(l,snap,off);
}
