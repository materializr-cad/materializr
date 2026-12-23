// Projection onto the curved side of a lathed cup. The mark is a circle between
// two crescents that overlap it by 0.02 mm, so the sketch has a sliver region
// besides the three shapes. Cut in one boolean with the sliver, the circle was
// left out (with the cup turned one way), or the volume came out wrong and the
// panel said "Projection failed".
#include <gtest/gtest.h>

#include "core/Document.h"
#include "modeling/ProjectSketchOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/Sketch.h"

#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>

#include <cmath>
#include <memory>
#include <vector>

using namespace materializr;

namespace {

double vol(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);   // see shapeVolume in ProjectSketchOp.cpp
    return g.Mass();
}

// The reporter's cup: bowl (R 54 outside, 50 inside), stem and domed foot, drawn
// as a sketch and lathed about Y. A plain half ball does not show the fault.
TopoDS_Shape cup(bool flipAxis) {
    Sketch sk;
    sk.setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int p1 = sk.addPoint({-50, 50}), p2 = sk.addPoint({0, 0});
    const int p3 = sk.addPoint({0, 50}), p5 = sk.addPoint({-54, 50});
    const int p8 = sk.addPoint({-52, 50}), p11 = sk.addPoint({-20, -20});
    const int p12 = sk.addPoint({-40, -40}), p13 = sk.addPoint({-12.6795f, -47.3205f});
    const int p16 = sk.addPoint({-17, -1.25427f}), p18 = sk.addPoint({-40, -43});
    const int p20 = sk.addPoint({-25, -43}), p22 = sk.addPoint({0, -12});
    sk.addLine(p12, p18);
    sk.addLine(p18, p20);
    sk.addLine(p20, p22);
    sk.addLine(p22, p2);
    sk.addLine(p11, p16);
    sk.addArc(p3, p1, p2, 50.0);
    sk.addArc(p8, p1, p5, 1.99995);
    sk.addArc(p13, p11, p12, 28.2843);
    sk.addArc(p3, p5, p16, 54.0);
    RevolveOp op;
    op.setProfile(RevolveOp::profileFromSketch(sk));
    op.setAxis(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, flipAxis ? -1 : 1, 0)));
    op.setAngle(360.0);
    op.setMode(RevolveMode::NewBody);
    Document doc;
    if (!op.execute(doc) || doc.getAllBodyIds().empty()) return {};
    return doc.getBody(doc.getAllBodyIds().front());
}

TopoDS_Face outside(const TopoDS_Shape& s) {
    TopoDS_Face best;
    double most = 0.0;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(e.Current(), g, 1.0e-6);
        if (g.Mass() > most) { most = g.Mass(); best = TopoDS::Face(e.Current()); }
    }
    return best;
}

std::shared_ptr<Sketch> tripleMoon() {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 56), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const double x0 = 0.0157948, xl = -19.9842, xr = 19.9803;
    sk->addCircle(sk->addPoint({x0, 30}), 10.0);
    const int lt = sk->addPoint({xl, 40}), lb = sk->addPoint({xl, 20});
    sk->addArc(sk->addPoint({-24.1263, 30}), lb, lt, 10.8239);
    sk->addArc(sk->addPoint({xl, 30}), lb, lt, 10.0);
    const int rt = sk->addPoint({xr, 40}), rb = sk->addPoint({xr, 20});
    sk->addArc(sk->addPoint({24.1224, 30}), rt, rb, 10.8239);
    sk->addArc(sk->addPoint({xr, 30}), rt, rb, 10.0);
    return sk;
}

struct Case { bool flip; bool emboss; double depth; };

class ProjectLathe : public ::testing::TestWithParam<Case> {};

} // namespace

TEST_P(ProjectLathe, EveryShapeOfTheMarkGoesIn) {
    const Case c = GetParam();
    Document doc;
    const TopoDS_Shape body = cup(c.flip);
    ASSERT_FALSE(body.IsNull());
    ASSERT_TRUE(BRepCheck_Analyzer(body).IsValid());
    const int id = doc.addBody(body, "Cup");
    const auto sk = tripleMoon();
    ASSERT_EQ(sk->buildRegions().size(), 4u) << "circle, two crescents, sliver";
    const int sid = doc.addSketch(sk, "Mark");

    ProjectSketchOp op;
    op.setBody(id);
    op.setTargetFace(outside(body));
    op.setSketchId(sid);
    op.setDepth(c.depth);
    op.setMode(c.emboss ? ProjectSketchOp::Mode::Emboss
                        : ProjectSketchOp::Mode::Engrave);
    ASSERT_TRUE(op.execute(doc));

    const TopoDS_Shape after = doc.getBody(id);
    EXPECT_TRUE(BRepCheck_Analyzer(after).IsValid());
    // Pushed straight along the sketch's normal: flat area times depth.
    double area = 0.0;
    for (const auto& r : sk->buildRegions()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(r.face, g, 1.0e-6);
        area += g.Mass();
    }
    const double moved = c.emboss ? vol(after) - vol(body) : vol(body) - vol(after);
    // 0.5 mm^3 for measuring a 156,000 mm^3 body twice; the smallest shape here
    // (a crescent at 0.2 mm) is 12.
    EXPECT_NEAR(moved, area * c.depth, 0.5 + 0.005 * area * c.depth);

    // Half way down (or up) each shape: gone from the wall, or new in the air.
    BRepClass3d_SolidClassifier in(after);
    for (const auto& p : {gp_Pnt2d(0, 30), gp_Pnt2d(-12, 30), gp_Pnt2d(12, 30)}) {
        const double z = std::sqrt(54.0 * 54.0 - p.X() * p.X() -
                                   (p.Y() - 50) * (p.Y() - 50));
        in.Perform(gp_Pnt(p.X(), p.Y(), z + (c.emboss ? 0.5 : -0.5) * c.depth), 1e-7);
        EXPECT_EQ(in.State(), c.emboss ? TopAbs_IN : TopAbs_OUT) << "at x " << p.X();
    }
}

// The circle picked together with only the sliver beside it: the first try leaves
// the circle out, and must not spoil the body for the second.
TEST_P(ProjectLathe, CirclePickedWithTheSliverGoesIn) {
    const Case c = GetParam();
    Document doc;
    const TopoDS_Shape body = cup(c.flip);
    ASSERT_FALSE(body.IsNull());
    const int id = doc.addBody(body, "Cup");
    const auto sk = tripleMoon();
    const auto regions = sk->buildRegions();
    ASSERT_EQ(regions.size(), 4u);
    int big = 0, small = 0;
    std::vector<double> area;
    for (const auto& r : regions) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(r.face, g, 1.0e-6);
        area.push_back(g.Mass());
        const int k = static_cast<int>(area.size()) - 1;
        if (area[k] > area[big]) big = k;
        if (area[k] < area[small]) small = k;
    }
    ASSERT_LT(area[small], 0.1);
    const int sid = doc.addSketch(sk, "Mark");
    ProjectSketchOp op;
    op.setBody(id);
    op.setTargetFace(outside(body));
    op.setSketchId(sid);
    op.setDepth(c.depth);
    op.setRegionFilter({small, big});
    op.setMode(c.emboss ? ProjectSketchOp::Mode::Emboss
                        : ProjectSketchOp::Mode::Engrave);
    ASSERT_TRUE(op.execute(doc));
    const TopoDS_Shape after = doc.getBody(id);
    EXPECT_TRUE(BRepCheck_Analyzer(after).IsValid());
    const double want = area[big] * c.depth;
    EXPECT_NEAR(std::abs(vol(after) - vol(body)), want, 0.5 + 0.005 * want);
}

INSTANTIATE_TEST_SUITE_P(BothWaysRound, ProjectLathe,
    ::testing::Values(Case{false, false, 1.0}, Case{true, false, 1.0},
                      Case{false, true, 1.0}, Case{true, true, 1.0},
                      Case{false, false, 0.2}, Case{true, false, 0.2},
                      Case{false, false, 3.0}, Case{true, false, 3.0},
                      Case{true, true, 3.0}));
