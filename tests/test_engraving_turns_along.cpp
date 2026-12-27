// An engraving on a part that is turned. The part is built again from its turned sketch, and
// the engraving looks for its face there. A face that looked another way than before was
// taken for the wrong one, so from 45 degrees on the engraving was switched off, or it went
// into the side that now looks the way its own side did.
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/ProjectSketchOp.h"
#include "modeling/Sketch.h"
#include "modeling/SketchTransformOp.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

GProp_GProps massOf(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g;
}

// What the app does after a sketch was moved or the move undone.
bool follow(Document& doc, History& hist, int sketch, int mark) {
    int first = -1;
    for (int id : {sketch, mark}) {
        const int step = rederiveSketchDrivenOps(hist, doc, id);
        if (step >= 0 && (first < 0 || step < first)) first = step;
    }
    if (first < 0) return false;
    pinSketchesForReplay(hist, doc, {sketch, mark}, first);
    const bool ok = hist.editStep(first, doc, true);
    doc.clearCascadeSketchOverrides();
    return ok;
}

} // namespace

TEST(EngravingTurnsAlong, OnEverySideAndEveryWay) {
    struct Turn { gp_Dir axis; double degrees; };
    const std::vector<Turn> turns{{{0, 0, 1}, 30},  {{0, 0, 1}, 90},  {{0, 0, 1}, 180},
                                  {{1, 0, 0}, 90},  {{1, 0, 0}, 180}, {{0, 1, 0}, 90},
                                  {{0, 1, 0}, 180}, {{1, 1, 1}, 120}};
    for (int side = 1; side <= 6; ++side)
        for (const Turn& turn : turns)
            for (const auto mode : {ProjectSketchOp::Mode::Engrave, ProjectSketchOp::Mode::Emboss}) {
                SCOPED_TRACE("side " + std::to_string(side) + ", " + std::to_string(turn.degrees) +
                             " degrees about " + std::to_string(turn.axis.X()) + " " +
                             std::to_string(turn.axis.Y()) + " " + std::to_string(turn.axis.Z()));
                Document doc;
                History hist;
                auto outline = std::make_shared<Sketch>();
                outline->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
                outline->addRectangle({0, 0}, {40, 30});
                const int sketch = doc.addSketch(outline);
                auto block = std::make_unique<ExtrudeOp>();
                block->setSketchSource(sketch);
                block->setDistance(20);
                ASSERT_TRUE(block->rebuildProfileFromSketch(doc));
                ASSERT_TRUE(hist.pushOperation(std::move(block), doc));
                const int body = doc.getAllBodyIds().front();

                // A mark away from the middle of that side, drawn on it.
                TopTools_IndexedMapOfShape faces;
                TopExp::MapShapes(doc.getBody(body), TopAbs_FACE, faces);
                ASSERT_EQ(faces.Extent(), 6);
                const TopoDS_Face face = TopoDS::Face(faces(side));
                BRepGProp_Face prop(face);
                double u1, u2, v1, v2;
                prop.Bounds(u1, u2, v1, v2);
                gp_Pnt centre;
                gp_Vec out;
                prop.Normal((u1 + u2) / 2, (v1 + v2) / 2, centre, out);
                auto drawing = std::make_shared<Sketch>();
                drawing->setPlane(gp_Pln(gp_Ax3(centre, gp_Dir(out))));
                drawing->addRectangle({1, 2}, {6, 5});
                drawing->setSourceBody(body);
                const int mark = doc.addSketch(drawing);
                auto stamp = std::make_unique<ProjectSketchOp>();
                stamp->setBody(body);
                stamp->setTargetFace(face);
                stamp->setSketchId(mark);
                stamp->setDepth(1);
                stamp->setMode(mode);
                ASSERT_TRUE(hist.pushOperation(std::move(stamp), doc));
                const GProp_GProps before = massOf(doc.getBody(body));
                ASSERT_NEAR(std::abs(before.Mass() - 40.0 * 30 * 20), 15.0, 1e-3);

                gp_Trsf t;
                t.SetRotation(gp_Ax1(gp_Pnt(10, 5, 0), turn.axis), turn.degrees * M_PI / 180);
                auto move = std::make_unique<SketchTransformOp>();
                move->setSketch(sketch);
                move->addFollower(mark);
                move->setTransform(t);
                ASSERT_TRUE(hist.pushOperation(std::move(move), doc));
                ASSERT_TRUE(follow(doc, hist, sketch, mark));
                const GProp_GProps after = massOf(doc.getBody(body));
                EXPECT_NEAR(after.Mass(), before.Mass(), 1e-3);
                EXPECT_LT(after.CentreOfMass().Distance(before.CentreOfMass().Transformed(t)), 1e-6);
                EXPECT_TRUE(BRepCheck_Analyzer(doc.getBody(body)).IsValid());

                ASSERT_TRUE(hist.undo(doc));
                ASSERT_TRUE(follow(doc, hist, sketch, mark));
                const GProp_GProps back = massOf(doc.getBody(body));
                EXPECT_NEAR(back.Mass(), before.Mass(), 1e-3);
                EXPECT_LT(back.CentreOfMass().Distance(before.CentreOfMass()), 1e-6);
            }
}
