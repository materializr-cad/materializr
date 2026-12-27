// Extrude with a draft angle: the outline keeps its size where it was drawn, and the sides
// lean from there on. It was measured from the world's origin instead of the sketch, so the
// same sketch gave another part at another height or in another direction, and turning a
// part changed its shape.
#include "core/Document.h"
#include "core/History.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/Sketch.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <vector>

using namespace materializr;

TEST(SlantedExtrude, IsTheSamePartWhereverTheSketchLies) {
    const double lean = std::tan(5.0 * M_PI / 180.0);
    const std::vector<gp_Ax3> places{
        {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}},     {{0, 0, 50}, {0, 0, 1}, {1, 0, 0}},
        {{0, 0, 100}, {0, 0, 1}, {1, 0, 0}},   {{0, 0, -50}, {0, 0, 1}, {1, 0, 0}},
        {{40, -30, 20}, {0, 0, -1}, {1, 0, 0}}, {{0, 0, 0}, {0, -1, 0}, {1, 0, 0}},
        {{0, 80, 0}, {0, 1, 0}, {0, 0, 1}},    {{-60, 0, 0}, {1, 0, 0}, {0, 1, 0}},
        {{25, 35, 45}, {1, 2, 3}, {3, 0, -1}}};
    for (size_t i = 0; i < places.size(); ++i)
        for (double distance : {15.0, -15.0})
            for (double draft : {5.0, -5.0}) {
                SCOPED_TRACE("place " + std::to_string(i) + ", " + std::to_string(distance) +
                             " mm, " + std::to_string(draft) + " degrees");
                Document doc;
                History hist;
                auto sketch = std::make_shared<Sketch>();
                sketch->setPlane(gp_Pln(places[i]));
                sketch->addRectangle({0, 0}, {30, 20});
                auto op = std::make_unique<ExtrudeOp>();
                op->setSketchSource(doc.addSketch(sketch));
                op->setDistance(distance);
                op->setDraftAngle(draft);
                ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
                ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
                const TopoDS_Shape part = doc.getBody(doc.getAllBodyIds().front());
                EXPECT_TRUE(BRepCheck_Analyzer(part).IsValid());

                // The end in the sketch is the outline, the other one is smaller (or larger)
                // by the lean on every side.
                const double in = 15.0 * lean * (draft > 0 ? 1 : -1);
                double drawn = 0, end = 0;
                for (TopExp_Explorer e(part, TopAbs_FACE); e.More(); e.Next()) {
                    const BRepAdaptor_Surface face(TopoDS::Face(e.Current()));
                    ASSERT_EQ(face.GetType(), GeomAbs_Plane);
                    if (!face.Plane().Axis().IsParallel(places[i].Axis(), 1e-6)) continue;
                    GProp_GProps g;
                    BRepGProp::SurfaceProperties(e.Current(), g);
                    const bool here = gp_Pln(places[i]).Distance(g.CentreOfMass()) < 1e-6;
                    (here ? drawn : end) = g.Mass();
                }
                EXPECT_NEAR(drawn, 30.0 * 20.0, 1e-3);
                EXPECT_NEAR(end, (30.0 - 2 * in) * (20.0 - 2 * in), 1e-3);
            }
}
