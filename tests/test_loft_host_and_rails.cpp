// Two Loft bugs from the 1.8.0-beta.5 tester list.
//   * A loft section taken from a sketch drawn ON a body face used the whole host
//     face as its base (the biggest region) - the loft "was affected by the object
//     the sketch was created on", although that body was never selected.
//   * A guided-loft rail drawn on the far side of the base plane was read upside
//     down, so the loft climbed the wrong way carrying a profile that tapered
//     backwards (a cone came out as an hourglass).
#include "core/Document.h"
#include "core/History.h"
#include "modeling/GuidedLoftOp.h"
#include "modeling/LoftOp.h"
#include "modeling/Sketch.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <GProp_GProps.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <Bnd_Box.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gtest/gtest.h>
#include <cmath>
#include <memory>

using namespace materializr;

TEST(LoftSection, SketchOnAFaceTakesTheDrawnShapeNotTheFace) {
    // A 50-wide cylinder, top at z=10, with a 20 x 20 square drawn on top.
    TopoDS_Shape cyl = BRepPrimAPI_MakeCylinder(25.0, 10.0).Shape();
    TopoDS_Face top;
    for (TopExp_Explorer ex(cyl, TopAbs_FACE); ex.More(); ex.Next()) {
        Bnd_Box bb; BRepBndLib::Add(ex.Current(), bb);
        double a, b, c, d, e, f; bb.Get(a, b, c, d, e, f);
        if (std::abs(c - 10.0) < 1e-6 && std::abs(f - 10.0) < 1e-6) top = TopoDS::Face(ex.Current());
    }
    ASSERT_FALSE(top.IsNull());
    Sketch sk;
    sk.setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int p0 = sk.addPoint({-10, -10}), p1 = sk.addPoint({10, -10});
    const int p2 = sk.addPoint({10, 10}),   p3 = sk.addPoint({-10, 10});
    sk.addLine(p0, p1); sk.addLine(p1, p2); sk.addLine(p2, p3); sk.addLine(p3, p0);
    sk.setSourceFace(top);

    std::vector<TopoDS_Wire> holes;
    bool closed = false;
    TopoDS_Wire w = LoftOp::sectionFromSketch(&sk, holes, &closed);
    ASSERT_TRUE(closed);
    Bnd_Box bb; BRepBndLib::Add(w, bb);
    double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
    EXPECT_NEAR(x1 - x0, 20.0, 1e-3) << "took the host face's outline instead of the square";
    EXPECT_NEAR(y1 - y0, 20.0, 1e-3);
}

namespace {
double radiusAtZ(const TopoDS_Shape& body, double z) {
    BRepAlgoAPI_Section sec(body, gp_Pln(gp_Pnt(0, 0, z), gp_Dir(0, 0, 1)), Standard_False);
    sec.Build();
    Bnd_Box bb; BRepBndLib::Add(sec.Shape(), bb);
    if (bb.IsVoid()) return -1.0;
    double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
    return 0.5 * (x1 - x0);
}
}

TEST(GuidedLoftRails, RailBelowTheBasePlaneTapersTheRightWay) {
    for (const double dir : { 1.0, -1.0 }) {
        Document doc; History hist;
        auto base = std::make_shared<Sketch>();
        base->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        base->addCircle(base->addPoint({0, 0}), 10.0);
        // Rail in the XZ plane: from the rim (x=10, z=0) to (x=4, z=22*dir).
        auto rail = std::make_shared<Sketch>();
        rail->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0))));
        const int r0 = rail->addPoint({10, 0});
        const int r1 = rail->addPoint({4, static_cast<float>(22.0 * dir)});
        rail->addLine(r0, r1);
        const int ib = doc.addSketch(base), ir = doc.addSketch(rail);
        std::vector<TopoDS_Wire> holes; bool closed = false;
        auto w = LoftOp::sectionFromSketch(base.get(), holes, &closed);
        ASSERT_TRUE(closed);
        auto op = std::make_unique<GuidedLoftOp>();
        op->setBase(w, base->getPlane());
        op->setBaseSketch(ib);
        op->addRail(rail->buildOpenWire(), ir);
        ASSERT_TRUE(hist.pushOperation(std::move(op), doc)) << "dir " << dir;
        const TopoDS_Shape body = doc.getBody(doc.getAllBodyIds().front());
        // Wide at the base, narrow at the far end - whichever side the rail is on.
        const double zNear = dir * 1.0, zFar = dir * 21.0;
        const double rNear = radiusAtZ(body, zNear), rFar = radiusAtZ(body, zFar);
        EXPECT_GT(rNear, 8.5) << "dir " << dir;
        EXPECT_LT(rFar, 5.5) << "dir " << dir;
        Bnd_Box bb; BRepBndLib::Add(body, bb);
        double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
        if (dir > 0) EXPECT_NEAR(z1, 22.0, 0.1); else EXPECT_NEAR(z0, -22.0, 0.1);
    }
}

// 1.8.0 beta tester list 11-14-26: a rail drawn THROUGH the base plane (up on one
// side, down on the other) is two rails in one stroke. It used to be folded onto
// a single climb - the profile pinched to nothing right after the base, swelled
// back, then closed again - instead of a body each way. Now each side is lofted
// on its own and the halves are joined into one solid.
TEST(GuidedLoftRails, RailThroughTheBasePlaneLoftsBothSides) {
    Document doc; History hist;
    // The tester's file: a 5 x 5 square on a plane whose normal is +Y, and a "<"
    // rail in the XY plane from (0, 2.5) back to (-2.5, 0) on the base plane and
    // on to (0, -2.5).
    auto base = std::make_shared<Sketch>();
    base->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0))));
    const int a = base->addPoint({2.5f, 2.5f}), b = base->addPoint({-2.5f, 2.5f});
    const int c = base->addPoint({-2.5f, -2.5f}), d = base->addPoint({2.5f, -2.5f});
    base->addLine(a, b); base->addLine(b, c); base->addLine(c, d); base->addLine(d, a);
    auto rail = std::make_shared<Sketch>();
    rail->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int top = rail->addPoint({0, 2.5f}), mid = rail->addPoint({-2.5f, 0}),
              bot = rail->addPoint({0, -2.5f});
    rail->addLine(mid, top); rail->addLine(mid, bot);
    const int ib = doc.addSketch(base), ir = doc.addSketch(rail);
    std::vector<TopoDS_Wire> holes; bool closed = false;
    auto w = LoftOp::sectionFromSketch(base.get(), holes, &closed);
    ASSERT_TRUE(closed);
    auto op = std::make_unique<GuidedLoftOp>();
    op->setBase(w, base->getPlane());
    op->setBaseSketch(ib);
    op->addRail(rail->buildOpenWire(), ir);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));

    ASSERT_EQ(1u, doc.getAllBodyIds().size()) << "the two halves should be one body";
    const TopoDS_Shape body = doc.getBody(doc.getAllBodyIds().front());
    EXPECT_TRUE(BRepCheck_Analyzer(body).IsValid());
    int nSolids = 0;
    for (TopExp_Explorer ex(body, TopAbs_SOLID); ex.More(); ex.Next()) ++nSolids;
    EXPECT_EQ(1, nSolids);
    // Reaches 2.5 each way along the plane normal (Y)...
    Bnd_Box bb; BRepBndLib::Add(body, bb);
    double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
    EXPECT_NEAR(y1, 2.5, 0.05);
    EXPECT_NEAR(y0, -2.5, 0.05);
    // ...and is two square pyramids (base 5 x 5, height 2.5) base to base.
    GProp_GProps vp; BRepGProp::VolumeProperties(body, vp);
    EXPECT_NEAR(vp.Mass(), 2.0 * (25.0 * 2.5 / 3.0), 0.5);
}

namespace {
// The 11-14-26 tester's examples 3 and 4: a 5 x 5 square on a +Y-normal plane and,
// in the XY plane, ONE slanted outline line that crosses the base plane at x = -2.5,
// drawn together with construction lines (the vertical spine, the ground line...)
// that must play no part in the rail. Returns the single body.
TopoDS_Shape loftSlantedRail(Document& doc, History& hist, glm::vec2 from, glm::vec2 to) {
    auto base = std::make_shared<Sketch>();
    base->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0))));
    const int a = base->addPoint({2.5f, 2.5f}), b = base->addPoint({-2.5f, 2.5f});
    const int c = base->addPoint({-2.5f, -2.5f}), d = base->addPoint({2.5f, -2.5f});
    base->addLine(a, b); base->addLine(b, c); base->addLine(c, d); base->addLine(d, a);

    auto rail = std::make_shared<Sketch>();
    rail->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    // Construction first (ids below the cut), then the real outline.
    const int o  = rail->addPoint({0, 0});
    const int sp = rail->addPoint({0, to.y > from.y ? to.y : from.y});
    const int sn = rail->addPoint({0, to.y < from.y ? to.y : from.y});
    const int firstConstruction = rail->addLine(o, sp);
    rail->addLine(sp, sn);
    rail->setConstructionSince(firstConstruction, true);
    const int p0 = rail->addPoint(from), pm = rail->addPoint(0.5f * (from + to)),
              p1 = rail->addPoint(to);
    rail->addLine(p0, pm); rail->addLine(pm, p1);        // the outline, in two pieces

    const int ib = doc.addSketch(base), ir = doc.addSketch(rail);
    std::vector<TopoDS_Wire> holes; bool closed = false;
    auto w = LoftOp::sectionFromSketch(base.get(), holes, &closed);
    EXPECT_TRUE(closed);
    auto op = std::make_unique<GuidedLoftOp>();
    op->setBase(w, base->getPlane());
    op->setBaseSketch(ib);
    TopoDS_Wire rw = rail->buildOpenWire();
    EXPECT_FALSE(rw.IsNull()) << "construction lines leaked into / broke the rail";
    op->addRail(rw, ir);
    EXPECT_TRUE(hist.pushOperation(std::move(op), doc));
    EXPECT_EQ(1u, doc.getAllBodyIds().size());
    return doc.getAllBodyIds().empty() ? TopoDS_Shape() : doc.getBody(doc.getAllBodyIds().front());
}

double frustum(double h, double s0, double s1) {      // square sides s0 -> s1 over height h
    const double a0 = s0 * s0, a1 = s1 * s1;
    return h / 3.0 * (a0 + a1 + std::sqrt(a0 * a1));
}
}

// Example 3: apex above, the section WIDENS below the plane.
TEST(GuidedLoftRails, SlantedRailThroughThePlaneShrinksUpAndWidensDown) {
    Document doc; History hist;
    const TopoDS_Shape body = loftSlantedRail(doc, hist, {0.0f, 3.0f}, {-5.0f, -3.0f});
    ASSERT_FALSE(body.IsNull());
    EXPECT_TRUE(BRepCheck_Analyzer(body).IsValid());
    Bnd_Box bb; BRepBndLib::Add(body, bb);
    double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
    EXPECT_NEAR(y1, 3.0, 0.05);
    EXPECT_NEAR(y0, -3.0, 0.05);
    GProp_GProps vp; BRepGProp::VolumeProperties(body, vp);
    EXPECT_NEAR(vp.Mass(), frustum(3.0, 5.0, 0.0) + frustum(3.0, 5.0, 10.0), 1.0);
}

// Example 4: the mirror - widens above, closes to a point below.
TEST(GuidedLoftRails, SlantedRailThroughThePlaneWidensUpAndShrinksDown) {
    Document doc; History hist;
    const TopoDS_Shape body = loftSlantedRail(doc, hist, {-5.0f, 2.5f}, {0.0f, -2.5f});
    ASSERT_FALSE(body.IsNull());
    EXPECT_TRUE(BRepCheck_Analyzer(body).IsValid());
    Bnd_Box bb; BRepBndLib::Add(body, bb);
    double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
    EXPECT_NEAR(y1, 2.5, 0.05);
    EXPECT_NEAR(y0, -2.5, 0.05);
    GProp_GProps vp; BRepGProp::VolumeProperties(body, vp);
    EXPECT_NEAR(vp.Mass(), frustum(2.5, 5.0, 10.0) + frustum(2.5, 5.0, 0.0), 1.0);
}

// ─── 2-section Loft with 1 or 2 guide curves ────────────────────────────────

TEST(LoftGuides, CurvedFinTwoTiltedRectanglesTwoGuides) {
    // Models a curved blade/fin:
    // - Ground sketch on XY (z=0) has two curved side edges connecting
    //   wide end at y=0 (x from -20 to +20) to narrow tilted end at (x=10, y=50)
    //   oriented at 30 deg (width 6 mm).
    // - Outer guide bulges strongly out to x = -25 at y = 25.
    // - Inner guide curves gently to x = +16 at y = 25.
    Document doc;
    History hist;

    // Ground sketch carrying the two curved guide edges (plus closing lines so
    // it's a closed region just like a user drawing a curved silhouette).
    auto ground = std::make_shared<Sketch>();
    ground->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const double ang = 30.0 * M_PI / 180.0;
    const float tipCx = 10.0f, tipCy = 50.0f;
    const float tipHalf = 3.0f;
    const float ux = static_cast<float>(std::cos(ang));
    const float uy = static_cast<float>(std::sin(ang));
    const glm::vec2 p0L(-20.0f, 0.0f), p0R(20.0f, 0.0f);
    const glm::vec2 p1L(tipCx - tipHalf * ux, tipCy - tipHalf * uy);
    const glm::vec2 p1R(tipCx + tipHalf * ux, tipCy + tipHalf * uy);
    const int g0L = ground->addPoint(p0L), g0R = ground->addPoint(p0R);
    const int g1L = ground->addPoint(p1L), g1R = ground->addPoint(p1R);
    const int gMidL = ground->addPoint({-25.0f, 25.0f});
    const int gMidR = ground->addPoint({16.0f, 25.0f});
    const int arcL = ground->addSpline({g0L, gMidL, g1L});
    const int arcR = ground->addSpline({g0R, gMidR, g1R});
    ground->addLine(g0L, g0R);
    ground->addLine(g1L, g1R);

    // Wide end rectangle (40 x 4) in XZ plane at y = 0.
    auto sk0 = std::make_shared<Sketch>();
    sk0->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0))));
    {
        const int a = sk0->addPoint({-20.0f, -2.0f}), b = sk0->addPoint({20.0f, -2.0f});
        const int c = sk0->addPoint({20.0f,  2.0f}), d = sk0->addPoint({-20.0f, 2.0f});
        sk0->addLine(a, b); sk0->addLine(b, c); sk0->addLine(c, d); sk0->addLine(d, a);
    }

    // Narrow end rectangle (6 x 3) on tilted plane at tip.
    auto sk1 = std::make_shared<Sketch>();
    sk1->setPlane(gp_Pln(gp_Ax3(gp_Pnt(tipCx, tipCy, 0.0),
                                gp_Dir(-uy, ux, 0.0),
                                gp_Dir(ux, uy, 0.0))));
    {
        const int a = sk1->addPoint({-3.0f, -1.5f}), b = sk1->addPoint({3.0f, -1.5f});
        const int c = sk1->addPoint({ 3.0f,  1.5f}), d = sk1->addPoint({-3.0f, 1.5f});
        sk1->addLine(a, b); sk1->addLine(b, c); sk1->addLine(c, d); sk1->addLine(d, a);
    }

    const int idGround = doc.addSketch(ground);
    const int id0 = doc.addSketch(sk0);
    const int id1 = doc.addSketch(sk1);

    std::vector<TopoDS_Wire> h0, h1;
    bool c0 = false, c1 = false;
    TopoDS_Wire w0 = LoftOp::sectionFromSketch(sk0.get(), h0, &c0);
    TopoDS_Wire w1 = LoftOp::sectionFromSketch(sk1.get(), h1, &c1);
    ASSERT_TRUE(c0 && c1);

    TopoDS_Wire gwL = ground->buildCurveWire(arcL);
    TopoDS_Wire gwR = ground->buildCurveWire(arcR);
    ASSERT_FALSE(gwL.IsNull());
    ASSERT_FALSE(gwR.IsNull());

    auto op = std::make_unique<LoftOp>();
    op->addProfile(w0, h0, id0, false);
    op->addProfile(w1, h1, id1, false);
    op->addGuide(gwL, idGround, arcL);
    op->addGuide(gwR, idGround, arcR);
    op->setSolid(true);
    op->setRuled(false);

    // Save params before moving op into history for reload test below.
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    ASSERT_EQ(1u, doc.getAllBodyIds().size());
    const TopoDS_Shape body = doc.getBody(doc.getAllBodyIds().front());
    EXPECT_TRUE(BRepCheck_Analyzer(body).IsValid());

    Bnd_Box bb; BRepBndLib::Add(body, bb);
    double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
    // Outer guide bulges to x = -25 (plain straight loft only reaches x = -20).
    EXPECT_LT(x0, -24.0) << "loft did not bulge out to follow the outer guide arc";
    EXPECT_NEAR(x1, 20.0, 0.2);
    EXPECT_NEAR(z0, -2.0, 0.1);
    EXPECT_NEAR(z1,  2.0, 0.1);

    GProp_GProps vp; BRepGProp::VolumeProperties(body, vp);
    EXPECT_GT(vp.Mass(), 4000.0);

    // Verify serialize/deserialize round-trip and sketch-edit rebuild.
    const auto* liveOp = dynamic_cast<const LoftOp*>(hist.getStep(0));
    ASSERT_NE(liveOp, nullptr);
    const std::string blob = liveOp->serializeParams();
    LoftOp restored;
    ASSERT_TRUE(restored.deserializeParams(blob));
    EXPECT_EQ(restored.guideCount(), 2);
    EXPECT_TRUE(restored.usesSketch(idGround));
    EXPECT_EQ(restored.getGuideSketchId(0), idGround);
    EXPECT_EQ(restored.getGuideCurveId(0), arcL);

    // Edit the outer guide arc midpoint further left (-32, 25) and rebuild.
    ground->movePoint(gMidL, {-32.0f, 25.0f});
    ASSERT_TRUE(restored.rebuildFromSketches(doc));
    Document doc2;
    ASSERT_TRUE(restored.execute(doc2));
    ASSERT_EQ(1u, doc2.getAllBodyIds().size());
    Bnd_Box bb2; BRepBndLib::Add(doc2.getBody(doc2.getAllBodyIds().front()), bb2);
    double ax0, ay0, az0, ax1, ay1, az1; bb2.Get(ax0, ay0, az0, ax1, ay1, az1);
    EXPECT_LT(ax0, -31.0) << "rebuilt loft did not follow edited guide curve";
}

TEST(LoftGuides, MismatchedShapesRectangleToCircleWithTwoGuides) {
    Document doc;
    // Rectangle 20 x 6 at y = 0 -> Circle radius 4 at y = 40, guided by two
    // curved arcs bulging outward to x = +-16 at y = 20.
    auto ground = std::make_shared<Sketch>();
    ground->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int l0 = ground->addPoint({-10, 0}), l1 = ground->addPoint({-4, 40}), lm = ground->addPoint({-16, 20});
    const int r0 = ground->addPoint({ 10, 0}), r1 = ground->addPoint({ 4, 40}), rm = ground->addPoint({ 16, 20});
    const int eL = ground->addSpline({l0, lm, l1});
    const int eR = ground->addSpline({r0, rm, r1});

    auto sk0 = std::make_shared<Sketch>();
    sk0->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0))));
    const int a = sk0->addPoint({-10, -3}), b = sk0->addPoint({10, -3});
    const int c = sk0->addPoint({ 10,  3}), d = sk0->addPoint({-10, 3});
    sk0->addLine(a, b); sk0->addLine(b, c); sk0->addLine(c, d); sk0->addLine(d, a);

    auto sk1 = std::make_shared<Sketch>();
    sk1->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 40, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0))));
    sk1->addCircle(sk1->addPoint({0, 0}), 4.0);

    std::vector<TopoDS_Wire> h0, h1;
    bool c0 = false, c1 = false;
    LoftOp op;
    op.addProfile(LoftOp::sectionFromSketch(sk0.get(), h0, &c0), h0, -1, false);
    op.addProfile(LoftOp::sectionFromSketch(sk1.get(), h1, &c1), h1, -1, false);
    ASSERT_TRUE(c0 && c1);
    op.addGuide(ground->buildCurveWire(eL));
    op.addGuide(ground->buildCurveWire(eR));
    op.setSolid(true);
    ASSERT_TRUE(op.execute(doc));
    ASSERT_EQ(1u, doc.getAllBodyIds().size());
    const TopoDS_Shape body = doc.getBody(doc.getAllBodyIds().front());
    EXPECT_TRUE(BRepCheck_Analyzer(body).IsValid());
    Bnd_Box bb; BRepBndLib::Add(body, bb);
    double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
    EXPECT_LT(x0, -15.0);
    EXPECT_GT(x1,  15.0);
}

TEST(LoftGuides, SingleGuideQuarterArcAndShellMode) {
    // Two profiles along a 90-degree arc of radius 20 in XY plane:
    // Start profile in XZ at (20, 0, 0), end profile in YZ at (0, 20, 0).
    auto pathSk = std::make_shared<Sketch>();
    pathSk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int pc = pathSk->addPoint({0.0f, 0.0f});
    const int p0 = pathSk->addPoint({20.0f, 0.0f});
    const int p1 = pathSk->addPoint({0.0f, 20.0f});
    const int arcId = pathSk->addArc(pc, p0, p1, 20.0);

    auto sk0 = std::make_shared<Sketch>();
    sk0->setPlane(gp_Pln(gp_Ax3(gp_Pnt(20, 0, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0))));
    const int a0 = sk0->addPoint({-3, -2}), b0 = sk0->addPoint({3, -2});
    const int c0 = sk0->addPoint({ 3,  2}), d0 = sk0->addPoint({-3,  2});
    sk0->addLine(a0, b0); sk0->addLine(b0, c0); sk0->addLine(c0, d0); sk0->addLine(d0, a0);

    auto sk1 = std::make_shared<Sketch>();
    sk1->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 20, 0), gp_Dir(-1, 0, 0), gp_Dir(0, 1, 0))));
    const int a1 = sk1->addPoint({-2, -2}), b1 = sk1->addPoint({2, -2});
    const int c1 = sk1->addPoint({ 2,  2}), d1 = sk1->addPoint({-2,  2});
    sk1->addLine(a1, b1); sk1->addLine(b1, c1); sk1->addLine(c1, d1); sk1->addLine(d1, a1);

    std::vector<TopoDS_Wire> h0, h1;
    bool cl0 = false, cl1 = false;
    TopoDS_Wire w0 = LoftOp::sectionFromSketch(sk0.get(), h0, &cl0);
    TopoDS_Wire w1 = LoftOp::sectionFromSketch(sk1.get(), h1, &cl1);
    ASSERT_TRUE(cl0 && cl1);
    TopoDS_Wire gw = pathSk->buildCurveWire(arcId);
    ASSERT_FALSE(gw.IsNull());

    for (bool solid : {true, false}) {
        Document doc;
        LoftOp op;
        op.addProfile(w0, h0, -1, false);
        op.addProfile(w1, h1, -1, false);
        op.addGuide(gw);
        op.setSolid(solid);
        ASSERT_TRUE(op.execute(doc)) << "solid=" << solid;
        ASSERT_EQ(1u, doc.getAllBodyIds().size());
        const TopoDS_Shape body = doc.getBody(doc.getAllBodyIds().front());
        EXPECT_TRUE(BRepCheck_Analyzer(body).IsValid()) << "solid=" << solid;
        Bnd_Box bb; BRepBndLib::Add(body, bb);
        double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
        // Must swing out along the arc past the straight chord (midpoint ~14.14, 14.14).
        EXPECT_GT(x1, 21.0) << "solid=" << solid;
        EXPECT_GT(y1, 21.0) << "solid=" << solid;
    }
}

TEST(LoftGuides, RoundedEdgeWingPreservesEndArcRadiusWithoutPinching) {
    // Wing root: 60 mm wide x 2 mm thick stadium (1 mm radius end arcs).
    // Wing tip:   6 mm wide x 2 mm thick stadium (same 1 mm radius end arcs).
    // Curved guides bulge outward to width ~48 mm at y = 25.
    // The 1 mm leading/trailing arcs must stay ~1 mm wide along the wing
    // instead of stretching to 4-5 mm and pinching the edges.
    auto makeStadium = [](double yPos, double halfW, double r) {
        auto sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, yPos, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0))));
        const float fw = static_cast<float>(halfW - r);
        const float fr = static_cast<float>(r);
        const int tl = sk->addPoint({-fw,  fr}), tr = sk->addPoint({ fw,  fr});
        const int br = sk->addPoint({ fw, -fr}), bl = sk->addPoint({-fw, -fr});
        const int cl = sk->addPoint({-fw, 0.0f}), cr = sk->addPoint({ fw, 0.0f});
        sk->addLine(tl, tr);
        sk->addArc(cr, br, tr, r);
        sk->addLine(br, bl);
        sk->addArc(cl, tl, bl, r);
        return sk;
    };

    auto sk0 = makeStadium(0.0, 30.0, 1.0);
    auto sk1 = makeStadium(50.0, 3.0, 1.0);

    auto ground = std::make_shared<Sketch>();
    ground->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int l0 = ground->addPoint({-30.0f, 0.0f}), lm = ground->addPoint({-24.0f, 25.0f}), l1 = ground->addPoint({-3.0f, 50.0f});
    const int r0 = ground->addPoint({ 30.0f, 0.0f}), rm = ground->addPoint({ 24.0f, 25.0f}), r1 = ground->addPoint({ 3.0f, 50.0f});
    const int eL = ground->addSpline({l0, lm, l1});
    const int eR = ground->addSpline({r0, rm, r1});

    std::vector<TopoDS_Wire> h0, h1;
    bool c0 = false, c1 = false;
    TopoDS_Wire w0 = LoftOp::sectionFromSketch(sk0.get(), h0, &c0);
    TopoDS_Wire w1 = LoftOp::sectionFromSketch(sk1.get(), h1, &c1);
    ASSERT_TRUE(c0 && c1);

    Document doc;
    LoftOp op;
    op.addProfile(w0, h0, -1, false);
    op.addProfile(w1, h1, -1, false);
    op.addGuide(ground->buildCurveWire(eL));
    op.addGuide(ground->buildCurveWire(eR));
    op.setSolid(true);
    ASSERT_TRUE(op.execute(doc));
    ASSERT_EQ(1u, doc.getAllBodyIds().size());
    const TopoDS_Shape body = doc.getBody(doc.getAllBodyIds().front());
    EXPECT_TRUE(BRepCheck_Analyzer(body).IsValid());

    // Slice at y = 25 (x spans ~-24..+24) and check the thickness just 1.5 mm
    // inside the leading edge (x in [-22.5, -22.0]): it must already be at full
    // 2.0 mm thickness (the old formula stretched the 1 mm arc to ~4.8 mm wide
    // and pinched this region down well below 1.6 mm).
    BRepAlgoAPI_Section sec(body, gp_Pln(gp_Pnt(0.0, 25.0, 0.0), gp_Dir(0, 1, 0)), Standard_False);
    sec.Build();
    double zMinNearEdge = 1e9, zMaxNearEdge = -1e9;
    int hits = 0;
    for (TopExp_Explorer ex(sec.Shape(), TopAbs_EDGE); ex.More(); ex.Next()) {
        BRepAdaptor_Curve ac(TopoDS::Edge(ex.Current()));
        const double u0 = ac.FirstParameter(), u1 = ac.LastParameter();
        for (int i = 0; i <= 40; ++i) {
            const gp_Pnt p = ac.Value(u0 + (u1 - u0) * (static_cast<double>(i) / 40.0));
            if (p.X() >= -22.6 && p.X() <= -21.8) {
                zMinNearEdge = std::min(zMinNearEdge, p.Z());
                zMaxNearEdge = std::max(zMaxNearEdge, p.Z());
                ++hits;
            }
        }
    }
    ASSERT_GT(hits, 0);
    EXPECT_NEAR(zMaxNearEdge - zMinNearEdge, 2.0, 0.05)
        << "leading edge arc stretched and pinched the wing edge";

    // Both solid and open surface-shell lofts must orient top/bottom flat
    // faces outward (top at z=+1 -> normal +Z, bottom at z=-1 -> normal -Z).
    for (bool solidMode : {true, false}) {
        Document d2;
        LoftOp op2;
        op2.addProfile(w0, h0, -1, false);
        op2.addProfile(w1, h1, -1, false);
        op2.addGuide(ground->buildCurveWire(eL));
        op2.addGuide(ground->buildCurveWire(eR));
        op2.setSolid(solidMode);
        ASSERT_TRUE(op2.execute(d2)) << "solid=" << solidMode;
        const TopoDS_Shape s2 = d2.getBody(d2.getAllBodyIds().front());
        int topChecked = 0, botChecked = 0;
        for (TopExp_Explorer ex(s2, TopAbs_FACE); ex.More(); ex.Next()) {
            const TopoDS_Face f = TopoDS::Face(ex.Current());
            BRepGProp_Face gf(f);
            double u1, u2, v1, v2;
            gf.Bounds(u1, u2, v1, v2);
            gp_Pnt fp;
            gp_Vec fn;
            gf.Normal(0.5 * (u1 + u2), 0.5 * (v1 + v2), fp, fn);
            if (fn.Magnitude() < 1e-9) continue;
            fn.Normalize();
            if (std::abs(fp.Z() - 1.0) < 0.05 && std::abs(fn.Z()) > 0.9) {
                EXPECT_GT(fn.Z(), 0.9) << "top face normal inverted (solid=" << solidMode << ")";
                ++topChecked;
            } else if (std::abs(fp.Z() + 1.0) < 0.05 && std::abs(fn.Z()) > 0.9) {
                EXPECT_LT(fn.Z(), -0.9) << "bottom face normal inverted (solid=" << solidMode << ")";
                ++botChecked;
            }
        }
        EXPECT_GT(topChecked, 0) << "solid=" << solidMode;
        EXPECT_GT(botChecked, 0) << "solid=" << solidMode;
    }
}
