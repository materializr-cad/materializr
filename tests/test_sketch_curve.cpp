#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "core/SelectionManager.h"
#include "modeling/ConstructionAxisOp.h"
#include "modeling/ConstructionPlaneOp.h"
#include "modeling/Sketch.h"
#include "modeling/SurfaceExtrudeOp.h"
#include "modeling/SweepOp.h"
#include "modeling/TrimSurfaceOp.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cmath>

using namespace materializr;

namespace {

int countShapes(const TopoDS_Shape& s, TopAbs_ShapeEnum type) {
    int n = 0;
    for (TopExp_Explorer ex(s, type); ex.More(); ex.Next()) ++n;
    return n;
}

double surfaceArea(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    return g.Mass();
}

} // namespace

TEST(SketchCurve, PickAndBuildSingleCurveFromMultiCurveSketch) {
    Sketch sk;
    const int p0 = sk.addPoint({0.0f, 0.0f});
    const int p1 = sk.addPoint({10.0f, 0.0f});
    const int p2 = sk.addPoint({10.0f, 10.0f});
    const int l1 = sk.addLine(p0, p1);
    const int l2 = sk.addLine(p1, p2);
    const int cCtr = sk.addPoint({30.0f, 0.0f});
    const int circ = sk.addCircle(cCtr, 5.0);

    // Pick strictly near each element.
    EXPECT_EQ(sk.pickCurve2D({5.0f, 0.2f}, 1.0f), l1);
    EXPECT_EQ(sk.pickCurve2D({9.8f, 5.0f}, 1.0f), l2);
    EXPECT_EQ(sk.pickCurve2D({35.0f, 0.1f}, 1.0f), circ);
    // Away from every curve -> miss (-1) so region selection stays untouched.
    EXPECT_EQ(sk.pickCurve2D({30.0f, 0.0f}, 1.0f), -1);

    // buildCurveWire builds only the requested element.
    const TopoDS_Wire w1 = sk.buildCurveWire(l1);
    ASSERT_FALSE(w1.IsNull());
    EXPECT_EQ(countShapes(w1, TopAbs_EDGE), 1);

    const TopoDS_Wire wc = sk.buildCurveWire(circ);
    ASSERT_FALSE(wc.IsNull());
    EXPECT_EQ(wc.Closed(), Standard_True);
    EXPECT_EQ(countShapes(wc, TopAbs_EDGE), 1);
}

TEST(SketchCurve, CurveFrameSupportsNormalAnd90DegPlanesAndAxis) {
    Sketch sk; // XY plane, normal = +Z
    const int a = sk.addPoint({0.0f, 0.0f});
    const int b = sk.addPoint({20.0f, 0.0f});
    const int lineId = sk.addLine(a, b);

    const Sketch::CurveFrame cf = sk.curveFrame(lineId);
    ASSERT_TRUE(cf.valid);
    EXPECT_TRUE(cf.isStraight);
    EXPECT_NEAR(cf.mid.X(), 10.0, 1e-6);
    EXPECT_NEAR(cf.mid.Y(), 0.0, 1e-6);
    EXPECT_NEAR(std::abs(cf.tangent.X()), 1.0, 1e-6);

    // Plane normal to curve (tangent = +X), passing through midpoint (10, 0, 0)
    Document doc;
    {
        auto op = std::make_unique<ConstructionPlaneOp>();
        op->setType(PlaneCreationType::NormalToAxis);
        op->setBasePlane(gp_Pln(cf.mid, cf.tangent));
        op->setPoints(cf.mid, cf.mid, cf.mid);
        op->setOffset(0.0);
        ASSERT_TRUE(op->execute(doc));
    }
    // Plane 90 deg off (through curve, perpendicular to sketch plane -> normal = +Y)
    const gp_Vec cross = gp_Vec(cf.tangent).Crossed(gp_Vec(cf.sketchNormal));
    ASSERT_GT(cross.Magnitude(), 1e-6);
    const gp_Dir throughN(cross);
    EXPECT_NEAR(std::abs(throughN.Dot(cf.tangent)), 0.0, 1e-6);
    EXPECT_NEAR(std::abs(throughN.Dot(cf.sketchNormal)), 0.0, 1e-6);
    {
        auto op = std::make_unique<ConstructionPlaneOp>();
        op->setType(PlaneCreationType::ThroughAxis);
        op->setBasePlane(gp_Pln(cf.mid, throughN));
        op->setPoints(cf.mid, cf.mid, cf.mid);
        op->setOffset(0.0);
        ASSERT_TRUE(op->execute(doc));
    }
    // Axis along straight line
    {
        auto op = std::make_unique<ConstructionAxisOp>();
        op->setType(AxisCreationType::AlongEdge);
        op->setOrigin(cf.mid);
        op->setDirection(cf.tangent);
        ASSERT_TRUE(op->execute(doc));
    }
    const auto pids = doc.getAllPlaneIds();
    EXPECT_EQ(pids.size(), 2u);
    for (int pid : pids) {
        const auto* pe = doc.getPlane(pid);
        ASSERT_NE(pe, nullptr);
        const gp_Pnt loc = pe->plane.Location();
        EXPECT_NEAR(loc.X(), 10.0, 1e-6);
        EXPECT_NEAR(loc.Y(), 0.0, 1e-6);
        EXPECT_NEAR(loc.Z(), 0.0, 1e-6);
    }
    EXPECT_EQ(doc.getAllAxisIds().size(), 1u);

    // Curved element reports isStraight == false.
    const int ctr = sk.addPoint({0.0f, 10.0f});
    const int cId = sk.addCircle(ctr, 5.0);
    const Sketch::CurveFrame ccf = sk.curveFrame(cId);
    ASSERT_TRUE(ccf.valid);
    EXPECT_FALSE(ccf.isStraight);
}

TEST(SketchCurve, SurfaceExtrudeSingleCurveAndRoundTripParams) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    const int p0 = sk->addPoint({0.0f, 0.0f});
    const int p1 = sk->addPoint({10.0f, 0.0f});
    const int p2 = sk->addPoint({10.0f, 10.0f});
    const int l1 = sk->addLine(p0, p1);
    sk->addLine(p1, p2);
    const int skId = doc.addSketch(sk, "TwoLines");

    SurfaceExtrudeOp op;
    op.setSketchSource(skId);
    op.setCurveId(l1);
    op.setDistance(5.0);
    ASSERT_TRUE(op.execute(doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    const TopoDS_Shape surf = doc.getBody(doc.getAllBodyIds().front());
    EXPECT_EQ(countShapes(surf, TopAbs_SOLID), 0);
    EXPECT_EQ(countShapes(surf, TopAbs_FACE), 1);
    EXPECT_NEAR(surfaceArea(surf), 50.0, 1e-4);

    // Params round-trip preserves curve=<id>.
    const std::string blob = op.serializeParams();
    SurfaceExtrudeOp copy;
    ASSERT_TRUE(copy.deserializeParams(blob));
    EXPECT_EQ(copy.curveId(), l1);
}

TEST(SketchCurve, TrimSurfaceSingleCurveAndSweepSingleCurve) {
    Document doc;
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(0, -5, -5), 20.0, 10.0, 10.0).Shape();
    const int bodyId = doc.addBody(box, "Box");

    // Two lines in one sketch: one cuts the box at x=10, the other sits at x=15.
    auto sk = std::make_shared<Sketch>();
    const int a0 = sk->addPoint({10.0f, -10.0f});
    const int a1 = sk->addPoint({10.0f,  10.0f});
    const int cutLine = sk->addLine(a0, a1);
    const int b0 = sk->addPoint({15.0f, -10.0f});
    const int b1 = sk->addPoint({15.0f,  10.0f});
    sk->addLine(b0, b1);
    const int skId = doc.addSketch(sk, "Cutters");

    TrimSurfaceOp trim;
    trim.setTarget(bodyId);
    trim.setToolSketch(skId, cutLine);
    trim.setRemovePoints({gp_Pnt(19.0, 0.0, 0.0)});
    ASSERT_TRUE(trim.execute(doc));
    const std::string trimBlob = trim.serializeParams();
    TrimSurfaceOp trimCopy;
    ASSERT_TRUE(trimCopy.deserializeParams(trimBlob));
    EXPECT_EQ(trimCopy.toolCurveId(), cutLine);

    // Sweep a single curve profile (open line) along a single curve path.
    auto psk = std::make_shared<Sketch>();
    psk->setPlane(gp_Pln(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)));
    const int pp0 = psk->addPoint({-2.0f, 0.0f});
    const int pp1 = psk->addPoint({ 2.0f, 0.0f});
    const int profCurve = psk->addLine(pp0, pp1);
    const int pskId = doc.addSketch(psk, "Profile");

    auto wsk = std::make_shared<Sketch>();
    const int wp0 = wsk->addPoint({0.0f, 0.0f});
    const int wp1 = wsk->addPoint({15.0f, 0.0f});
    const int pathCurve = wsk->addLine(wp0, wp1);
    const int wskId = doc.addSketch(wsk, "Path");

    SweepOp sw;
    sw.setSketchSources(pskId, wskId, profCurve, pathCurve);
    ASSERT_TRUE(sw.rebuildFromSketches(doc));
    ASSERT_TRUE(sw.execute(doc));
    const std::string swBlob = sw.serializeParams();
    SweepOp swCopy;
    ASSERT_TRUE(swCopy.deserializeParams(swBlob));
    EXPECT_EQ(swCopy.getProfileCurveId(), profCurve);
    EXPECT_EQ(swCopy.getPathCurveId(), pathCurve);
}

TEST(SketchCurve, SelectionManagerCountsSketchCurves) {
    SelectionManager sel;
    SelectionEntry e;
    e.type = SelectionType::SketchCurve;
    e.sketchId = 1;
    e.subShapeIndex = 42;
    sel.select(e);
    EXPECT_EQ(sel.primaryType(), SelectionType::SketchCurve);
    EXPECT_EQ(sel.selectedSketchCurveCount(), 1);
}
