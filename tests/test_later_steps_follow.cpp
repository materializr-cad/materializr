// #293: a step that uses a face or an edge has to find it again after an earlier
// step changed. A change of size keeps the structure of the body, so the picked
// face or edge is the one in the same place of that structure. Before, a feature
// on the end of an extrude jumped to the other end, Scale Face built the old body
// again, Push/Pull on a box kept the old outline, and a fillet or a draft on a
// mirrored or copied body refused every change.
//
// Each case is compared with the same part made at the new size from the start.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "modeling/ChamferOp.h"
#include "modeling/CopyOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/MirrorOp.h"
#include "modeling/PatternOp.h"
#include "modeling/PrimitiveOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/ScaleFaceOp.h"
#include "modeling/ShellOp.h"
#include "modeling/Sketch.h"
#include "modeling/SplitBodyOp.h"
#include "modeling/SubShapeIndex.h"
#include "modeling/TaperOp.h"
#include "modeling/TransformOp.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace materializr;

namespace {

gp_Pnt middleOf(const TopoDS_Shape& face) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(face, g);
    return g.CentreOfMass();
}

struct Part {
    Document doc;
    History hist;
    int body = -1;

    void push(std::unique_ptr<Operation> op) {
        const std::string what = op->name();
        ASSERT_TRUE(hist.pushOperation(std::move(op), doc)) << what;
    }
    int newest() const { return doc.getAllBodyIds().back(); }
    void extrude(double height) {
        auto sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        sk->addRectangle({0, 0}, {40, 30});
        auto op = std::make_unique<ExtrudeOp>();
        op->setSketchSource(doc.addSketch(sk));
        op->setDistance(height);
        ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
        push(std::move(op));
        body = newest();
    }
    void box(double width) {
        auto op = std::make_unique<PrimitiveOp>();
        op->setKind(PrimitiveOp::Kind::Box);
        op->setBoxExtents(width, 30, 20);
        push(std::move(op));
        body = newest();
    }
    std::vector<TopoDS_Shape> parts(TopAbs_ShapeEnum t) const {
        TopTools_IndexedMapOfShape m;
        TopExp::MapShapes(doc.getBody(body), t, m);
        std::vector<TopoDS_Shape> out;
        for (int i = 1; i <= m.Extent(); ++i) out.push_back(m(i));
        return out;
    }
    // The flat face whose middle is furthest that way.
    TopoDS_Face faceTo(const gp_Vec& way) const {
        TopoDS_Face best;
        double most = -1e9;
        for (const TopoDS_Shape& f : parts(TopAbs_FACE)) {
            if (BRepAdaptor_Surface(TopoDS::Face(f)).GetType() != GeomAbs_Plane) continue;
            const double d = gp_Vec(gp_Pnt(0, 0, 0), middleOf(f)).Dot(way);
            if (d > most) { most = d; best = TopoDS::Face(f); }
        }
        return best;
    }
    // The straight edge of the end face that is nearest to that side.
    TopoDS_Edge rim() const {
        TopTools_IndexedMapOfShape m;
        TopExp::MapShapes(faceTo(gp_Vec(0, 0, 1)), TopAbs_EDGE, m);
        TopoDS_Edge best;
        double least = 1e9;
        for (int i = 1; i <= m.Extent(); ++i) {
            BRepAdaptor_Curve c(TopoDS::Edge(m(i)));
            if (c.GetType() != GeomAbs_Line) continue;
            const gp_Pnt p = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
            const double d = p.X() + 0.1 * p.Y();
            if (d < least) { least = d; best = TopoDS::Edge(m(i)); }
        }
        return best;
    }
    GProp_GProps mass() const {
        GProp_GProps g;
        BRepGProp::VolumeProperties(doc.getBody(body), g);
        return g;
    }
};

using Step = std::pair<const char*, std::function<void(Part&)>>;

void translate(Part& p) {
    auto t = std::make_unique<TransformOp>();
    t->setBodyId(p.body);
    t->setType(TransformType::Translate);
    t->setTranslation(55, 7, 3);
    p.push(std::move(t));
}
void turn(Part& p) {
    auto t = std::make_unique<TransformOp>();
    t->setBodyId(p.body);
    t->setType(TransformType::Rotate);
    t->setRotation(0, 0, 1, 30);
    t->setCenter(20, 15, 10);
    p.push(std::move(t));
}
void mirrored(Part& p) {
    auto t = std::make_unique<MirrorOp>();
    t->setBody(p.body);
    t->setPlane(MirrorPlane::YZ);
    p.push(std::move(t));
    p.body = p.newest();
}
void copied(Part& p) {
    auto t = std::make_unique<CopyOp>();
    t->setSourceBodyId(p.body);
    t->setOffset(0, 60, 0);
    p.push(std::move(t));
    p.body = p.newest();
}
void patterned(Part& p) {
    auto t = std::make_unique<PatternOp>();
    t->setBody(p.body);
    t->setType(PatternType::Linear);
    t->setCount(2);
    t->setLinearSpacing(60, 0, 0);
    p.push(std::move(t));
    p.body = p.newest();
}
void halved(Part& p) {
    auto t = std::make_unique<SplitBodyOp>();
    t->setBody(p.body);
    t->setSplitPlane(gp_Pln(gp_Pnt(20, 0, 0), gp_Dir(1, 0, 0)));
    p.push(std::move(t));
}
const std::vector<Step> kBetween = {{"nothing", [](Part&) {}}, {"move", translate},
                                    {"turn", turn},            {"mirror", mirrored},
                                    {"copy", copied},          {"pattern", patterned},
                                    {"split", halved}};

void pushEnd(Part& p) {
    PushPullOp::Target t;
    t.sourceBodyId = p.body;
    t.profile = p.faceTo(gp_Vec(0, 0, 1));
    auto op = std::make_unique<PushPullOp>();
    op->setTargets({t});
    op->setDistance(5);
    p.push(std::move(op));
}
void shellEnd(Part& p) {
    auto op = std::make_unique<ShellOp>();
    op->setBody(p.body);
    op->setThickness(2);
    op->addFaceToRemove(p.faceTo(gp_Vec(0, 0, 1)));
    p.push(std::move(op));
}
void filletEnd(Part& p) {
    auto op = std::make_unique<FilletOp>();
    op->setBody(p.body);
    op->setEdges({p.rim()});
    op->setRadius(2);
    p.push(std::move(op));
}
void chamferEnd(Part& p) {
    auto op = std::make_unique<ChamferOp>();
    op->setBody(p.body);
    op->setEdges({p.rim()});
    op->setDistance(2);
    p.push(std::move(op));
}
void draftSide(Part& p) {
    auto op = std::make_unique<TaperOp>();
    op->setBody(p.body);
    op->setAngleDeg(5);
    op->addFace(p.faceTo(gp_Vec(-1, -0.1, 0)));
    op->setDirection(0, 0, 1);
    op->setNeutralPoint(0, 0, 0);
    p.push(std::move(op));
}
void scaleEnd(Part& p) {
    auto op = std::make_unique<ScaleFaceOp>();
    op->setBody(p.body);
    op->setFace(p.faceTo(gp_Vec(0, 0, 1)));
    op->setScaleUV(70, 70);
    op->setLength(4);
    op->setMode(ScaleFaceOp::Mode::Pinch);
    p.push(std::move(op));
}
const std::vector<Step> kFeature = {{"push/pull", pushEnd}, {"shell", shellEnd},
                                    {"fillet", filletEnd},  {"chamfer", chamferEnd},
                                    {"draft", draftSide},   {"scale face", scaleEnd}};

void expectSame(const Part& got, const Part& want) {
    const GProp_GProps g = got.mass(), w = want.mass();
    EXPECT_NEAR(g.Mass(), w.Mass(), 0.5);
    EXPECT_LT(g.CentreOfMass().Distance(w.CentreOfMass()), 1e-2);
}

} // namespace

TEST(LaterStepsFollow, TheLengthOfAnExtrude) {
    for (const auto& [between, move] : kBetween)
        for (const auto& [feature, make] : kFeature) {
            Part p;
            p.extrude(20);
            move(p);
            make(p);
            // 50 is more than twice as long: the start is then nearer to where the end was.
            for (double length : {30.0, 50.0, 12.0}) {
                SCOPED_TRACE(std::string(between) + ", " + feature + ", " + std::to_string(length));
                dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(p.hist.getStep(0)))->setDistance(length);
                ASSERT_TRUE(p.hist.editStep(0, p.doc, true));
                Part fresh;
                fresh.extrude(length);
                move(fresh);
                make(fresh);
                expectSame(p, fresh);
            }
        }
}

TEST(LaterStepsFollow, TheWidthOfABox) {
    for (const auto& [between, move] : kBetween)
        for (const auto& [feature, make] : kFeature) {
            SCOPED_TRACE(std::string(between) + ", " + feature);
            Part p;
            p.box(40);
            move(p);
            make(p);
            dynamic_cast<PrimitiveOp*>(const_cast<Operation*>(p.hist.getStep(0)))->setBoxExtents(60, 30, 20);
            ASSERT_TRUE(p.hist.editStep(0, p.doc, true));
            Part fresh;
            fresh.box(60);
            move(fresh);
            make(fresh);
            expectSame(p, fresh);
        }
}

// The middle of a short side is exactly over the line of a long one after this turn.
TEST(LaterStepsFollow, RedoTakesTheSameSideOfATurnedBody) {
    const double c = std::cos(std::acos(-1.0) / 6), h = 0.5;   // 30 degrees
    for (const gp_Vec& way : {gp_Vec(c, h, 0), gp_Vec(-c, -h, 0), gp_Vec(-h, c, 0), gp_Vec(h, -c, 0)}) {
        SCOPED_TRACE(std::to_string(way.X()) + ", " + std::to_string(way.Y()));
        Part p;
        auto sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        sk->addRectangle({0, 0}, {20, 10});
        auto op = std::make_unique<ExtrudeOp>();
        op->setSketchSource(p.doc.addSketch(sk));
        op->setDistance(20);
        ASSERT_TRUE(op->rebuildProfileFromSketch(p.doc));
        p.push(std::move(op));
        p.body = p.newest();
        auto t = std::make_unique<TransformOp>();
        t->setBodyId(p.body);
        t->setType(TransformType::Rotate);
        t->setRotation(0, 0, 1, 30);
        t->setCenter(10, 5, 0);
        p.push(std::move(t));
        PushPullOp::Target target;
        target.sourceBodyId = p.body;
        target.profile = p.faceTo(way);
        auto pull = std::make_unique<PushPullOp>();
        pull->setTargets({target});
        pull->setDistance(-2);
        p.push(std::move(pull));
        const GProp_GProps before = p.mass();
        for (int i = 0; i < 3; ++i) ASSERT_TRUE(p.hist.undo(p.doc));
        for (int i = 0; i < 3; ++i) ASSERT_TRUE(p.hist.redo(p.doc));
        EXPECT_NEAR(p.mass().Mass(), before.Mass(), 1e-3);
        EXPECT_LT(p.mass().CentreOfMass().Distance(before.CentreOfMass()), 1e-4);
    }
}

// After a refused change the step must still know its face.
TEST(LaterStepsFollow, AfterARefusedChange) {
    Part p;
    p.extrude(20);
    mirrored(p);
    filletEnd(p);
    scaleEnd(p);
    auto* base = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(p.hist.getStep(0)));
    base->setDistance(1);   // no room for the fillet
    ASSERT_FALSE(p.hist.editStep(0, p.doc, true));
    base->setDistance(50);
    ASSERT_TRUE(p.hist.editStep(0, p.doc, true));
    Part fresh;
    fresh.extrude(50);
    mirrored(fresh);
    filletEnd(fresh);
    scaleEnd(fresh);
    expectSame(p, fresh);
}

TEST(Counterparts, OnlyInABodyOfTheSameStructure) {
    const TopoDS_Shape was = BRepPrimAPI_MakeBox(10, 20, 30).Shape();
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(was, TopAbs_FACE, faces);
    const std::vector<TopoDS_Shape> pick{faces(3)};
    std::vector<TopoDS_Shape> out;

    const TopoDS_Shape bigger = BRepPrimAPI_MakeBox(70, 5, 90).Shape();
    ASSERT_TRUE(SubShapeIndex::counterparts(was, bigger, pick, TopAbs_FACE, out));
    gp_Pln a = BRepAdaptor_Surface(TopoDS::Face(pick[0])).Plane(), b = BRepAdaptor_Surface(TopoDS::Face(out[0])).Plane();
    EXPECT_TRUE(a.Axis().IsParallel(b.Axis(), 1e-6));

    const TopoDS_Shape notched = BRepAlgoAPI_Cut(bigger, BRepPrimAPI_MakeBox(3, 3, 3).Shape()).Shape();
    EXPECT_FALSE(SubShapeIndex::counterparts(was, notched, pick, TopAbs_FACE, out));
    EXPECT_TRUE(out.empty());

    gp_Trsf quarter;   // the same box, but face 3 looks another way now
    quarter.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 1, 1)), 2 * std::acos(-1.0) / 3);
    EXPECT_FALSE(SubShapeIndex::counterparts(was, BRepBuilderAPI_Transform(was, quarter, true).Shape(),
                                             pick, TopAbs_FACE, out));
    EXPECT_FALSE(SubShapeIndex::counterparts(bigger, was, pick, TopAbs_FACE, out)) << "not a face of it";
}

// The same body, its faces and edges listed in another order.
TEST(Counterparts, WhateverTheOrder) {
    // A step on a plate, off to one side, with a notch: no two faces alike.
    const auto part = [](double wide, bool otherWay) {
        const TopoDS_Shape plate = BRepPrimAPI_MakeBox(wide, 30, 10).Shape();
        const TopoDS_Shape step = BRepPrimAPI_MakeBox(gp_Pnt(-5, 4, 3), 12, 9, 20).Shape();
        const TopoDS_Shape both = otherWay ? BRepAlgoAPI_Fuse(step, plate).Shape()
                                           : BRepAlgoAPI_Fuse(plate, step).Shape();
        return BRepAlgoAPI_Cut(both, BRepPrimAPI_MakeBox(gp_Pnt(wide - 6, 20, -1), 20, 20, 8).Shape()).Shape();
    };
    const TopoDS_Shape was = part(40, false), now = part(55, true);
    ASSERT_FALSE(SubShapeIndex::sameStructure(was, now)) << "the same order: this test shows nothing";
    // Where a point of `was` lies in the wider one.
    const auto wider = [](gp_Pnt p) { if (p.X() > 20) p.SetX(p.X() + 15); return p; };
    const auto ends = [](const TopoDS_Shape& edge) {
        TopoDS_Vertex a, b;
        TopExp::Vertices(TopoDS::Edge(edge), a, b);
        return std::make_pair(BRep_Tool::Pnt(a), BRep_Tool::Pnt(b));
    };
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(was, TopAbs_EDGE, edges);
    int found = 0;
    for (int i = 1; i <= edges.Extent(); ++i) {
        std::vector<TopoDS_Shape> out;
        if (!SubShapeIndex::counterparts(was, now, {edges(i)}, TopAbs_EDGE, out)) continue;
        ++found;
        const auto [a, b] = ends(edges(i));
        const auto [c, d] = ends(out.at(0));
        const gp_Pnt p = wider(a), q = wider(b);
        EXPECT_LT(std::min(p.Distance(c) + q.Distance(d), p.Distance(d) + q.Distance(c)), 1e-6) << "edge " << i;
    }
    EXPECT_EQ(found, edges.Extent());

    // Turned or mirrored in between, it is not the same body here.
    const std::vector<TopoDS_Shape> pick{edges(1)};
    std::vector<TopoDS_Shape> out;
    for (const gp_Dir axis : {gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)}) {
        gp_Trsf half, flip;
        half.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), axis), std::acos(-1.0));
        flip.SetMirror(gp_Ax2(gp_Pnt(0, 0, 0), axis));
        for (const gp_Trsf& t : {half, flip})
            EXPECT_FALSE(SubShapeIndex::counterparts(was, BRepBuilderAPI_Transform(now, t, true).Shape(),
                                                     pick, TopAbs_EDGE, out));
    }
    // Turned over, a plate with a bar across it looks as before. Only its place says so.
    const auto cross = [](bool otherWay) {
        const TopoDS_Shape plate = BRepPrimAPI_MakeBox(40, 30, 10).Shape();
        const TopoDS_Shape bar = BRepPrimAPI_MakeBox(gp_Pnt(-5, 10, 2), 50, 10, 6).Shape();
        return otherWay ? BRepAlgoAPI_Fuse(bar, plate).Shape() : BRepAlgoAPI_Fuse(plate, bar).Shape();
    };
    const TopoDS_Shape one = cross(false), other = cross(true);
    ASSERT_FALSE(SubShapeIndex::sameStructure(one, other)) << "the same order: this shows nothing";
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(one, TopAbs_FACE, faces);
    EXPECT_TRUE(SubShapeIndex::counterparts(one, other, {faces(1)}, TopAbs_FACE, out));
    gp_Trsf over;
    over.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), std::acos(-1.0));
    for (const TopoDS_Shape& s : {one, other})
        EXPECT_FALSE(SubShapeIndex::counterparts(one, BRepBuilderAPI_Transform(s, over, true).Shape(),
                                                 {faces(1)}, TopAbs_FACE, out));
}
