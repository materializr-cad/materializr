// Draft keeps the faces that were picked. Where a face has no name (after Move Face, on a
// loft), it did not look for it any other way when the body was built again: a change of an
// earlier step was refused, with the old value as well, and a step that was switched off
// did not come back. Which face loses its name depends on what was moved, so: all of them.
#include "core/Document.h"
#include "core/History.h"
#include "modeling/BatchTransformOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/MoveFaceOp.h"
#include "modeling/Sketch.h"
#include "modeling/TaperOp.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Pln.hxx>

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

double volume(const Document& doc, int body) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(doc.getBody(body), g);
    return g.Mass();
}
std::vector<TopoDS_Face> flatFaces(const TopoDS_Shape& s) {
    std::vector<TopoDS_Face> out;
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_FACE, m);
    for (int i = 1; i <= m.Extent(); ++i)
        if (BRepAdaptor_Surface(TopoDS::Face(m(i))).GetType() == GeomAbs_Plane)
            out.push_back(TopoDS::Face(m(i)));
    return out;
}

} // namespace

TEST(Draft, FindsItsFaceOnABodyThatWasBuiltAgain) {
    int tried = 0;
    for (size_t moved = 0; moved < 6; ++moved)
        for (size_t drafted = 0; drafted < 6; ++drafted) {
            SCOPED_TRACE("face " + std::to_string(moved) + " moved, face " +
                         std::to_string(drafted) + " drafted");
            Document doc;
            History hist;
            auto sketch = std::make_shared<Sketch>();
            sketch->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
            sketch->addRectangle({0, 15}, {10, 25});
            auto block = std::make_unique<ExtrudeOp>();
            block->setSketchSource(doc.addSketch(sketch));
            block->setDistance(15);
            block->setDraftAngle(5);
            ASSERT_TRUE(block->rebuildProfileFromSketch(doc));
            ASSERT_TRUE(hist.pushOperation(std::move(block), doc));
            const int body = doc.getAllBodyIds().front();

            const auto before = flatFaces(doc.getBody(body));
            if (moved >= before.size()) continue;
            auto slide = std::make_unique<MoveFaceOp>();
            slide->setBody(body);
            slide->setFace(before[moved]);
            slide->setKind(MoveFaceOp::Kind::Translate);
            slide->setMoveVector(gp_Vec(2, 1, 2));
            if (!hist.pushOperation(std::move(slide), doc)) continue;
            auto turn = std::make_unique<BatchTransformOp>();
            turn->setBodies({body});
            gp_Trsf t;
            t.SetRotation(gp_Ax1(gp_Pnt(10, 5, 0), gp_Dir(1, 0, 0)), M_PI / 2);
            turn->setTransform(gp_GTrsf(t));
            ASSERT_TRUE(hist.pushOperation(std::move(turn), doc));

            const auto after = flatFaces(doc.getBody(body));
            if (drafted >= after.size()) continue;
            auto draft = std::make_unique<TaperOp>();
            draft->setBody(body);
            draft->setAngleDeg(4);
            draft->addFace(after[drafted]);
            draft->setDirection(0, 0, 1);
            draft->setNeutralPoint(0, 0, 0);
            if (!hist.pushOperation(std::move(draft), doc)) continue;   // an end cannot be drafted
            ++tried;
            const double made = volume(doc, body);

            for (int i = 0; i < 4; ++i) ASSERT_TRUE(hist.undo(doc));
            for (int i = 0; i < 4; ++i) ASSERT_TRUE(hist.redo(doc)) << "redo of step " << i + 1;
            EXPECT_NEAR(volume(doc, body), made, 1e-6) << "undo and redo";
            EXPECT_TRUE(hist.editStep(0, doc, true)) << "Apply Changes on the block";
            auto* extrude = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(hist.getStep(0)));
            extrude->setDistance(18);
            EXPECT_TRUE(hist.editStep(0, doc, true)) << "the block higher";
            extrude->setDistance(15);
            EXPECT_TRUE(hist.editStep(0, doc, true)) << "and back";
            EXPECT_NEAR(volume(doc, body), made, 1e-6) << "the height changed and back";
            for (int step : {0, 1, 2}) {
                hist.setStepEnabled(step, false, doc);
                EXPECT_TRUE(hist.setStepEnabled(step, true, doc)) << "step " << step + 1 << " off and on";
                EXPECT_NEAR(volume(doc, body), made, 1e-6) << "step " << step + 1 << " off and on";
            }
        }
    EXPECT_GE(tried, 8);
}
