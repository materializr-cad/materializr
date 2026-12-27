// A step keeps the body it started from: Undo brings it back, and a changed value starts
// from it again. The kernel's booleans may write into the shapes they are given (they widen
// tolerances where the two meet) unless they are told not to. After a Push/Pull outwards
// that body could be invalid, and the same step set to cut then took nothing off, which
// counts as "fill this" and added material.
#include "core/Document.h"
#include "core/History.h"
#include "modeling/FilletOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/Sketch.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <ShapeAnalysis_ShapeTolerance.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <gtest/gtest.h>

#include <memory>
#include <string>

using namespace materializr;

namespace {
double volume(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}
double loosest(const TopoDS_Shape& s) {
    ShapeAnalysis_ShapeTolerance t;
    return t.Tolerance(s, 1);
}
} // namespace

TEST(StartingBodyStays, PushPullOnARoundedLathePart) {
    int tried = 0;
    for (int edge = 1; edge <= 9; ++edge)
        for (int face = 1; face <= 6; ++face)
            for (bool symmetric : {false, true}) {
                SCOPED_TRACE("edge " + std::to_string(edge) + ", face " + std::to_string(face) +
                             (symmetric ? ", symmetric" : ""));
                Document doc;
                History hist;
                auto sketch = std::make_shared<Sketch>();
                sketch->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 15, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0))));
                sketch->addRectangle({0, 0}, {6, 5});
                auto lathe = std::make_unique<RevolveOp>();
                lathe->setProfile(RevolveOp::profileFromSketch(*sketch));
                lathe->setSketchSource(doc.addSketch(sketch));
                lathe->setAxis(gp_Ax1(gp_Pnt(0, 15, 0), gp_Dir(0, 0, 1)));
                lathe->setAngle(90);
                ASSERT_TRUE(hist.pushOperation(std::move(lathe), doc));
                const int body = doc.getAllBodyIds().front();
                TopTools_IndexedMapOfShape edges;
                TopExp::MapShapes(doc.getBody(body), TopAbs_EDGE, edges);
                if (edge > edges.Extent()) continue;
                auto round = std::make_unique<FilletOp>();
                round->setBody(body);
                round->setEdges({TopoDS::Edge(edges(edge))});
                round->setRadius(1);
                if (!hist.pushOperation(std::move(round), doc)) continue;

                const TopoDS_Shape start = doc.getBody(body);
                if (!BRepCheck_Analyzer(start).IsValid()) continue;
                const double loose = loosest(start);
                TopTools_IndexedMapOfShape faces;
                TopExp::MapShapes(start, TopAbs_FACE, faces);
                if (face > faces.Extent()) continue;
                if (BRepAdaptor_Surface(TopoDS::Face(faces(face))).GetType() != GeomAbs_Plane) continue;
                PushPullOp::Target t;
                t.sourceBodyId = body;
                t.profile = TopoDS::Face(faces(face));
                auto push = std::make_unique<PushPullOp>();
                push->setTargets({t});
                push->setDistance(-2);
                push->setSymmetric(symmetric);
                PushPullOp* step = push.get();
                if (!hist.pushOperation(std::move(push), doc)) continue;
                const double cut = volume(doc.getBody(body));
                ++tried;

                step->setDistance(4);
                ASSERT_TRUE(hist.editStep(2, doc, true));
                EXPECT_TRUE(BRepCheck_Analyzer(start).IsValid());
                EXPECT_LE(loosest(start), loose * 1.001);
                step->setDistance(-2);
                ASSERT_TRUE(hist.editStep(2, doc, true));
                EXPECT_NEAR(volume(doc.getBody(body)), cut, 1e-3) << "out and back in";
            }
    EXPECT_GE(tried, 20);
}
