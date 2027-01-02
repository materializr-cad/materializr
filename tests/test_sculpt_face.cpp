#include <gtest/gtest.h>

#include "modeling/NurbsSculpt.h"
#include "modeling/SculptFaceOp.h"
#include "modeling/OperationFactory.h"
#include "core/Document.h"
#include "core/History.h"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepTools.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>

#include <cmath>

using namespace materializr::sculpt;

namespace {

TopoDS_Face findTopFace(const TopoDS_Shape& shape) {
    TopoDS_Face best;
    double bestZ = -1e18;
    for (TopExp_Explorer ex(shape, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face f = TopoDS::Face(ex.Current());
        double u1, u2, v1, v2;
        BRepTools::UVBounds(f, u1, u2, v1, v2);
        gp_Pnt p; gp_Vec n;
        BRepGProp_Face(f).Normal(0.5 * (u1 + u2), 0.5 * (v1 + v2), p, n);
        if (n.Magnitude() > 1e-9 && n.Normalized().Z() > 0.9 && p.Z() > bestZ) {
            bestZ = p.Z();
            best = f;
        }
    }
    return best;
}

TopoDS_Face findCylindricalFace(const TopoDS_Shape& shape) {
    for (TopExp_Explorer ex(shape, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face f = TopoDS::Face(ex.Current());
        BRepAdaptor_Surface as(f);
        if (as.GetType() == GeomAbs_Cylinder) return f;
    }
    return TopoDS_Face();
}

double shapeVolume(const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::VolumeProperties(s, p);
    return p.Mass();
}

} // namespace

TEST(NurbsSculpt, LockedG0InteriorBumpStaysWatertightSolid) {
    TopoDS_Shape box = BRepPrimAPI_MakeBox(20.0, 20.0, 10.0).Shape();
    TopoDS_Face top = findTopFace(box);
    ASSERT_FALSE(top.IsNull());

    GridState grid;
    ASSERT_TRUE(initGrid(box, top, 5, 5, PerimeterMode::FixedEdgeG0, grid));
    EXPECT_EQ(grid.count(), 25);
    EXPECT_TRUE(grid.isLocked(grid.index(0, 0)));
    EXPECT_TRUE(grid.isLocked(grid.index(0, 2)));
    EXPECT_FALSE(grid.isLocked(grid.index(2, 2)));

    // Local frame Z column should align with +Z (top face outward normal).
    EXPECT_NEAR(grid.localFrame[2].z, 1.0f, 1e-4f);

    // Pull center pole up by +6 mm along face normal.
    applyDragDelta(grid, {grid.index(2, 2)}, gp_Vec(0, 0, 6.0), 0.0f);
    // Attempting to drag a locked perimeter pole must do nothing.
    applyDragDelta(grid, {grid.index(0, 0)}, gp_Vec(0, 0, 9.0), 0.0f);
    EXPECT_NEAR(grid.deltas[grid.index(0, 0)].Magnitude(), 0.0, 1e-12);

    ApplyResult r = applySculpt(box, top, grid);
    ASSERT_TRUE(r.ok) << r.message;
    EXPECT_FALSE(r.openedShell);
    EXPECT_EQ(r.shape.ShapeType(), TopAbs_SOLID);
    EXPECT_TRUE(BRepCheck_Analyzer(r.shape).IsValid());

    // Volume increased strictly above original 20*20*10 = 4000.
    EXPECT_GT(shapeVolume(r.shape), 4000.0 + 50.0);
    Bnd_Box bb;
    BRepBndLib::Add(r.shape, bb);
    double x0, y0, z0, x1, y1, z1;
    bb.Get(x0, y0, z0, x1, y1, z1);
    EXPECT_GT(z1, 12.0);
    EXPECT_NEAR(z0, 0.0, 1e-4);
}

TEST(NurbsSculpt, LockedG1OuterTwoRingsLocked) {
    TopoDS_Shape box = BRepPrimAPI_MakeBox(20.0, 20.0, 10.0).Shape();
    TopoDS_Face top = findTopFace(box);
    GridState grid;
    ASSERT_TRUE(initGrid(box, top, 5, 5, PerimeterMode::SmoothEdgeG1, grid));

    // Only center (2,2) is unlocked in a 5x5 G1 grid.
    int freeCount = 0;
    for (int i = 0; i < grid.count(); ++i) if (!grid.isLocked(i)) ++freeCount;
    EXPECT_EQ(freeCount, 1);
    EXPECT_FALSE(grid.isLocked(grid.index(2, 2)));
    EXPECT_TRUE(grid.isLocked(grid.index(1, 2)));
}

TEST(NurbsSculpt, DensityChangePreservesSculptedShape) {
    TopoDS_Shape sheet = BRepBuilderAPI_MakeFace(gp_Pln(gp::Origin(), gp::DZ()),
                                                 0.0, 20.0, 0.0, 20.0).Face();
    TopoDS_Face f = TopoDS::Face(sheet);

    GridState grid;
    ASSERT_TRUE(initGrid(sheet, f, 5, 5, PerimeterMode::FixedEdgeG0, grid));
    applyDragDelta(grid, {grid.index(2, 2)}, gp_Vec(0, 0, 8.0), 0.35f);

    Handle(Geom_BSplineSurface) before = buildDeltaSurface(grid);
    const double midBefore = before->Value(10.0, 10.0).Z();
    ASSERT_GT(midBefore, 1.5);

    // Raise density from 5x5 to 25x5 (long edge): shape must stay virtually identical.
    ASSERT_TRUE(resampleGrid(sheet, f, 25, 5, grid));
    EXPECT_EQ(grid.uCount, 25);
    EXPECT_EQ(grid.vCount, 5);
    Handle(Geom_BSplineSurface) after = buildDeltaSurface(grid);
    const double midAfter = after->Value(10.0, 10.0).Z();
    EXPECT_NEAR(midAfter, midBefore, 0.10);
    // Border must remain locked at zero.
    EXPECT_NEAR(after->Value(0.0, 10.0).Z(), 0.0, 1e-6);
}

TEST(NurbsSculpt, UnlockedPerimeterPullsAdjacentFacesAndStaysSolid) {
    TopoDS_Shape box = BRepPrimAPI_MakeBox(20.0, 20.0, 10.0).Shape();
    TopoDS_Face top = findTopFace(box);
    ASSERT_FALSE(top.IsNull());

    GridState grid;
    ASSERT_TRUE(initGrid(box, top, 5, 5, PerimeterMode::Unlocked, grid));
    EXPECT_FALSE(grid.isLocked(grid.index(0, 0)));
    EXPECT_FALSE(grid.isLocked(grid.index(0, 2)));

    // Pull a perimeter edge midpoint AND a corner upward!
    applyDragDelta(grid, {grid.index(0, 2), grid.index(0, 0)}, gp_Vec(0, 0, 5.0), 0.0f);

    ApplyResult r = applySculpt(box, top, grid);
    ASSERT_TRUE(r.ok) << r.message;
    EXPECT_FALSE(r.openedShell) << r.message;
    EXPECT_EQ(r.shape.ShapeType(), TopAbs_SOLID);
    EXPECT_TRUE(BRepCheck_Analyzer(r.shape).IsValid());
    EXPECT_GT(shapeVolume(r.shape), 4000.0 + 30.0);

    Bnd_Box bb;
    BRepBndLib::Add(r.shape, bb);
    double x0, y0, z0, x1, y1, z1;
    bb.Get(x0, y0, z0, x1, y1, z1);
    EXPECT_NEAR(z1, 15.0, 0.1);
    EXPECT_NEAR(z0, 0.0, 1e-4);
}

TEST(NurbsSculpt, CurvedCylinderFaceSculptsCleanly) {
    // Rational curved surface (cylinder) tests the curved-face + rational path.
    TopoDS_Shape cyl = BRepPrimAPI_MakeCylinder(10.0, 20.0, M_PI).Shape();
    TopoDS_Face side = findCylindricalFace(cyl);
    ASSERT_FALSE(side.IsNull());

    GridState grid;
    ASSERT_TRUE(initGrid(cyl, side, 5, 5, PerimeterMode::FixedEdgeG0, grid));
    const gp_Vec outNormal(grid.localFrame[2].x, grid.localFrame[2].y, grid.localFrame[2].z);
    applyDragDelta(grid, {grid.index(2, 2)}, outNormal * 4.0, 0.0f);

    ApplyResult r = applySculpt(cyl, side, grid);
    ASSERT_TRUE(r.ok) << r.message;
    EXPECT_FALSE(r.openedShell);
    EXPECT_EQ(r.shape.ShapeType(), TopAbs_SOLID);
    EXPECT_GT(shapeVolume(r.shape), shapeVolume(cyl) + 10.0);
}

TEST(NurbsSculpt, OperationUndoRedoAndReloadRoundTrip) {
    Document doc;
    TopoDS_Shape box = BRepPrimAPI_MakeBox(20.0, 20.0, 10.0).Shape();
    const int bodyId = doc.addBody(box, "Box");
    TopoDS_Face top = findTopFace(box);

    GridState grid;
    ASSERT_TRUE(initGrid(box, top, 5, 5, PerimeterMode::FixedEdgeG0, grid));
    applyDragDelta(grid, {grid.index(2, 2)}, gp_Vec(0, 0, 5.0), 0.25f);

    auto op = std::make_unique<SculptFaceOp>();
    op->setBody(bodyId);
    op->setFace(top);
    op->setGrid(grid.uCount, grid.vCount, grid.perimeter, grid.deltas);

    History hist;
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    const double sculptedVol = shapeVolume(doc.getBody(bodyId));
    EXPECT_GT(sculptedVol, 4050.0);

    // Serialize & rehydrate via OperationFactory.
    const Operation* step = hist.getStep(0);
    ASSERT_NE(step, nullptr);
    const std::string blob = step->serializeParams();
    OperationDiff diff = step->captureDiff();

    auto reloaded = OperationFactory::create(step->typeId());
    ASSERT_NE(reloaded, nullptr);
    ASSERT_TRUE(reloaded->deserializeParams(blob));
    Operation::ReloadState rs;
    rs.modifiedBefore = diff.modifiedBefore;
    ASSERT_TRUE(reloaded->rehydrateFromReload(rs, doc));

    // Undo restores exact box volume.
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_NEAR(shapeVolume(doc.getBody(bodyId)), 4000.0, 1e-3);

    // Re-executing the reloaded op reproduces the exact sculpted volume.
    ASSERT_TRUE(reloaded->execute(doc));
    EXPECT_NEAR(shapeVolume(doc.getBody(bodyId)), sculptedVol, 1e-2);
}
