// A transactional editStep that a later step refuses must put EVERY step and
// the whole document back, not only the steps of a few known types. The model
// of each case: base PrimitiveOp box (its size is what the test edits), the
// middle step under test, then a LaterStep that can refuse on demand. Failed
// edit: refuse=true, change the base size, editStep(base) must be false, base
// size back, refuse=false. After it, checks a-e run: the middle step's diff,
// every body in the document, a successful re-edit of the middle step, the
// enable/disable volumes, and undo back to the base.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/EventBus.h"
#include "core/Events.h"
#include "core/History.h"
#include "modeling/AlignOp.h"
#include "modeling/BatchTransformOp.h"
#include "modeling/BooleanOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/ConstructionAxisOp.h"
#include "modeling/ConstructionPlaneOp.h"
#include "modeling/DefeatureOp.h"
#include "modeling/DeleteOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FaceTweakOp.h"
#include "modeling/FilletOp.h"
#include "modeling/LoftOp.h"
#include "modeling/MergeFacesOp.h"
#include "modeling/MirrorOp.h"
#include "modeling/MoveFaceOp.h"
#include "modeling/MoveHoleOp.h"
#include "modeling/PatchOp.h"
#include "modeling/PatternOp.h"
#include "modeling/PrimitiveOp.h"
#include "modeling/ProjectSketchOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/ResizeCylindricalOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/ScaleFaceOp.h"
#include "modeling/SeparateBodyOp.h"
#include "modeling/SewOp.h"
#include "modeling/ShellOp.h"
#include "modeling/Sketch.h"
#include "modeling/SplitBodyOp.h"
#include "modeling/ThreadOp.h"
#include "modeling/TaperOp.h"
#include "modeling/TransformOp.h"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRep_Builder.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Tool.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

using namespace materializr;

namespace {

// A last step that cannot follow the edit while `refuse` is set. The flag is
// aliased by pointer so the class stays copyable, like every step on History.
class LaterStep : public OperationOf<LaterStep> {
public:
    explicit LaterStep(bool& refuse) : m_refuse(&refuse) {}
    bool execute(Document&) override { return !*m_refuse; }
    bool undo(Document&) override { return true; }
    std::string name() const override { return "Later"; }
    std::string description() const override { return "Later"; }
    std::string typeId() const override { return "test_later"; }
    void renderProperties() override {}
private:
    bool* m_refuse;
};

// Makes a body of a fixed form, as a NEW shape each time it runs. A replay thus
// hands the step above it another shape, so a step that is not put back after a
// refused edit still holds the shape of the replay. With `renew` false it gives the
// same shape: for the steps that cannot find their face on a new one here.
class SourceStep : public OperationOf<SourceStep> {
public:
    SourceStep(TopoDS_Shape form, bool renew) : m_form(std::move(form)), m_renew(renew) {}
    bool execute(Document& doc) override {
        doc.addOrPutBody(m_id, m_renew ? BRepBuilderAPI_Copy(m_form).Shape() : m_form,
                         "Source");
        return true;
    }
    bool undo(Document& doc) override { doc.removeBody(m_id); return true; }
    std::string name() const override { return "Source"; }
    std::string description() const override { return "Source"; }
    std::string typeId() const override { return "test_source"; }
    void renderProperties() override {}
private:
    TopoDS_Shape m_form;
    bool m_renew;
    int m_id = -1;
};

int addSource(Document& doc, History& hist, const TopoDS_Shape& form,
              bool renew = true) {
    if (!hist.pushOperation(std::make_unique<SourceStep>(form, renew), doc)) return -1;
    return doc.getAllBodyIds().back();
}

double totalVolume(const Document& doc) {
    double v = 0;
    for (int id : doc.getAllBodyIds()) {
        GProp_GProps g;
        BRepGProp::VolumeProperties(doc.getBody(id), g);
        v += g.Mass();
    }
    return v;
}
double volumeOf(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

TopoDS_Wire square(double z, double w) {
    BRepBuilderAPI_MakePolygon p;
    p.Add(gp_Pnt(0, 0, z));
    p.Add(gp_Pnt(w, 0, z));
    p.Add(gp_Pnt(w, w, z));
    p.Add(gp_Pnt(0, w, z));
    p.Close();
    return p.Wire();
}
TopoDS_Face squareFace(double z, double w) {
    return BRepBuilderAPI_MakeFace(square(z, w)).Face();
}

// The flat face of the base box whose plane passes through z = 10 (top) or
// x = 20 (side), as in test_refused_apply.
TopoDS_Face faceOf(const TopoDS_Shape& body, bool top) {
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        const gp_Pln pl = BRepAdaptor_Surface(TopoDS::Face(ex.Current())).Plane();
        const gp_Pnt p = pl.Location();
        const gp_Dir d = pl.Axis().Direction();
        if (top ? (std::abs(d.Z()) > 0.9 && p.Z() > 9.9)
                : (std::abs(d.X()) > 0.9 && p.X() > 19.9))
            return TopoDS::Face(ex.Current());
    }
    return {};
}

// A planar face at the given height, used on purpose-built raw bodies.
TopoDS_Face faceAtZ(const TopoDS_Shape& body, double z) {
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face f = TopoDS::Face(ex.Current());
        const gp_Pln pl = BRepAdaptor_Surface(f).Plane();
        if (std::abs(pl.Axis().Direction().Z()) > 0.9 &&
            std::abs(pl.Location().Z() - z) < 1e-6)
            return f;
    }
    return {};
}

TopoDS_Edge firstEdge(const TopoDS_Shape& body) {
    return TopoDS::Edge(TopExp_Explorer(body, TopAbs_EDGE).Current());
}

TopoDS_Face firstNonPlanarFace(const TopoDS_Shape& body) {
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face f = TopoDS::Face(ex.Current());
        if (BRepAdaptor_Surface(f).GetType() != GeomAbs_Plane) return f;
    }
    return {};
}

TopoDS_Face findCylWall(const TopoDS_Shape& s) {
    for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
        TopoDS_Face f = TopoDS::Face(ex.Current());
        Handle(Geom_Surface) surf = BRep_Tool::Surface(f);
        if (!surf.IsNull() && surf->IsKind(STANDARD_TYPE(Geom_CylindricalSurface)))
            return f;
    }
    return TopoDS_Face();
}

gp_Trsf lift(double z) {
    gp_Trsf t;
    t.SetTranslation(gp_Vec(0, 0, z));
    return t;
}

int addRectSketch(Document& doc, double z, double x0, double y0, double x1,
                  double y1) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, z), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int p[4] = {sk->addPoint({(float)x0, (float)y0}),
                      sk->addPoint({(float)x1, (float)y0}),
                      sk->addPoint({(float)x1, (float)y1}),
                      sk->addPoint({(float)x0, (float)y1})};
    for (int i = 0; i < 4; ++i) sk->addLine(p[i], p[(i + 1) % 4]);
    return doc.addSketch(sk);
}

// The faces of a box, each as its own one-face surface body (test_sew).
std::vector<int> boxAsLooseFaces(Document& doc, History& hist, double size) {
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(size, size, size).Shape();
    std::vector<int> ids;
    for (TopExp_Explorer ex(box, TopAbs_FACE); ex.More(); ex.Next())
        ids.push_back(addSource(doc, hist, ex.Current()));
    return ids;
}

struct Case {
    const char* name;
    // May push helper steps or raw bodies of its own first. The base box is
    // already in the history; `base` is its body id.
    std::function<std::unique_ptr<Operation>(Document&, History&, int)> make;
};
void PrintTo(const Case& c, std::ostream* os) { *os << c.name; }

// Group 1: the middle step types checked with a-e only.
const Case kCases[] = {
    {"Shell", [](Document& d, History&, int base) {
         auto op = std::make_unique<ShellOp>();
         op->setBody(base);
         op->addFaceToRemove(faceOf(d.getBody(base), true));
         op->setThickness(1);
         return op;
     }},
    {"BatchTransform", [](Document& d, History&, int base) {
         gp_Trsf t;
         t.SetTranslation(gp_Vec(5, 0, 0));
         auto op = std::make_unique<BatchTransformOp>();
         op->setBodies({base});
         op->setTransform(gp_GTrsf(t));
         return op;
     }},
    {"Taper", [](Document& d, History& h, int) {
         const int id = addSource(d, h,
             BRepPrimAPI_MakeBox(gp_Pnt(0, 100, 0), 20, 20, 10).Shape(),
             /*renew=*/false);
         auto op = std::make_unique<TaperOp>();
         op->setBody(id);
         op->addFace(faceOf(d.getBody(id), false));
         op->setDirection(0, 0, 1);
         op->setNeutralPoint(0, 0, 0);
         op->setAngleDeg(5);
         return op;
     }},
    {"Defeature", [](Document& d, History& h, int) {
         const TopoDS_Shape box =
             BRepPrimAPI_MakeBox(gp_Pnt(0, 100, 0), 20, 20, 10).Shape();
         BRepFilletAPI_MakeFillet round(box);
         round.Add(1.0, firstEdge(box));
         const int id = addSource(d, h, round.Shape(), /*renew=*/false);
         auto op = std::make_unique<DefeatureOp>();
         op->setBody(id);
         op->addFace(firstNonPlanarFace(d.getBody(id)));
         return op;
     }},
    {"Delete", [](Document& d, History& h, int) {
         const int extra = addSource(d, h,
             BRepPrimAPI_MakeBox(gp_Pnt(100, 0, 0), 10, 10, 10).Shape());
         auto op = std::make_unique<DeleteOp>();
         op->setBodyId(extra);
         return op;
     }},
    {"Loft", [](Document&, History&, int) {
         auto op = std::make_unique<LoftOp>();
         op->addProfile(square(60, 10));
         op->addProfile(square(75, 5));
         op->addProfile(square(90, 10));
         op->setSolid(true);
         return op;
     }},
    {"MergeFaces", [](Document& d, History& h, int) {
         // Two boxes fused with the raw kernel call: the shared top plane comes
         // back as two coplanar faces (test_merge_faces).
         const TopoDS_Shape a =
             BRepPrimAPI_MakeBox(gp_Pnt(100, 0, 0), 10, 10, 10).Shape();
         const TopoDS_Shape b =
             BRepPrimAPI_MakeBox(gp_Pnt(110, 0, 0), 10, 10, 10).Shape();
         BRepAlgoAPI_Fuse fuse(a, b);
         fuse.Build();
         auto op = std::make_unique<MergeFacesOp>();
         op->setBody(addSource(d, h, fuse.Shape()));
         return op;
     }},
    {"MoveFace", [](Document& d, History&, int base) {
         auto op = std::make_unique<MoveFaceOp>();
         op->setBody(base);
         op->setFace(faceOf(d.getBody(base), true));
         op->setMoveVector(gp_Vec(2, 0, 0));
         return op;
     }},
    {"MoveHole", [](Document& d, History& h, int) {
         // A raw plate with a hole through Z at (5,5) (test_move_hole).
         const TopoDS_Shape box =
             BRepPrimAPI_MakeBox(gp_Pnt(100, 0, 0), 20, 20, 10).Shape();
         const TopoDS_Shape cyl = BRepPrimAPI_MakeCylinder(
             gp_Ax2(gp_Pnt(105, 5, -1), gp_Dir(0, 0, 1)), 2.0, 12.0).Shape();
         const int id =
             addSource(d, h, BRepAlgoAPI_Cut(box, cyl).Shape(), /*renew=*/false);
         auto op = std::make_unique<MoveHoleOp>();
         op->setBody(id);
         op->setSeedWall(findCylWall(d.getBody(id)));
         op->setMoveVector(gp_Vec(6, 0, 0));
         return op;
     }},
    {"Primitive", [](Document&, History&, int) {
         auto op = std::make_unique<PrimitiveOp>();
         op->setKind(PrimitiveOp::Kind::Cylinder);
         op->setRadius(4);
         op->setHeight(8);
         op->setOrigin(60, 0, 0);
         return op;
     }},
    {"ResizeCylindrical", [](Document& d, History& h, int) {
         // A stepped rod as one solid (test_resize_cylindrical).
         const TopoDS_Shape big = BRepPrimAPI_MakeCylinder(
             gp_Ax2(gp_Pnt(100, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)),
             6.5, 20.0).Shape();
         const TopoDS_Shape end = BRepPrimAPI_MakeCylinder(
             gp_Ax2(gp_Pnt(100, 0, 20), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)),
             5.5, 12.0).Shape();
         BRepAlgoAPI_Fuse fuse(big, end);
         fuse.Build();
         const int id = addSource(d, h, fuse.Shape());
         auto op = std::make_unique<ResizeCylindricalOp>();
         op->setBody(id);
         op->setAxis(gp_Ax2(gp_Pnt(100, 0, 20), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
         op->setHeight(12.0);
         op->setOldRadii(5.5, 5.5);
         op->setNewRadii(5.4, 5.4);
         op->setIsHole(false);
         return op;
     }},
    {"ScaleFace", [](Document& d, History& h, int) {
         // A raw 20 mm box, pinch its top face (test_scale_face_range).
         const TopoDS_Shape box =
             BRepPrimAPI_MakeBox(gp_Pnt(100, 0, 0), 20, 20, 20).Shape();
         const int id = addSource(d, h, box);
         auto op = std::make_unique<ScaleFaceOp>();
         op->setBody(id);
         op->setFace(faceAtZ(d.getBody(id), 20));
         op->setMode(ScaleFaceOp::Mode::Pinch);
         op->setScalePercent(50.0);
         op->setLength(20.0);
         return op;
     }},
    {"SeparateBody", [](Document& d, History& h, int) {
         TopoDS_Compound comp;
         BRep_Builder b;
         b.MakeCompound(comp);
         b.Add(comp, BRepPrimAPI_MakeBox(gp_Pnt(100, 0, 0), 10, 10, 10).Shape());
         b.Add(comp, BRepPrimAPI_MakeBox(gp_Pnt(150, 0, 0), 2, 2, 2).Shape());
         b.Add(comp, BRepPrimAPI_MakeBox(gp_Pnt(50, 30, 0), 3, 3, 3).Shape());
         const int id = addSource(d, h, comp);
         auto op = std::make_unique<SeparateBodyOp>();
         op->setBody(id);
         return op;
     }},
    {"Sew", [](Document& d, History& h, int) {
         auto op = std::make_unique<SewOp>();
         op->setBodies(boxAsLooseFaces(d, h, 10.0));
         return op;
     }},
    {"Thread", [](Document& d, History& h, int) {
         // An external thread on a raw cylinder (test_full_replay).
         const int id = addSource(d, h,
             BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(60, 40, 0), gp_Dir(0, 0, 1)),
                                      6.0, 12.0)
                 .Shape());
         auto op = std::make_unique<ThreadOp>();
         op->setBody(id);
         op->setAxis(gp_Ax2(gp_Pnt(60, 40, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
         op->setRadius(6.0);
         op->setLength(12.0);
         op->setPitch(2.0);
         op->setDepth(0.8);
         op->setIsHole(false);
         op->setRightHanded(true);
         return op;
     }},
    {"ProjectSketch", [](Document& d, History&, int base) {
         // A rectangle drawn on the top face plane, engraved into the face.
         const int sid = addRectSketch(d, 10, 3, 3, 9, 9);
         auto op = std::make_unique<ProjectSketchOp>();
         op->setBody(base);
         op->setTargetFace(faceOf(d.getBody(base), true));
         op->setSketchId(sid);
         op->setDepth(1);
         op->setMode(ProjectSketchOp::Mode::Engrave);
         return op;
     }},
};

// Group 2: the same checks a-e plus the params text and lastGoodParams, and a
// further successful edit of the base afterwards.
const Case kParamCases[] = {
    {"Align", [](Document&, History&, int base) {
         auto op = std::make_unique<AlignOp>();
         op->setBodyId(base);
         op->setSourcePoint(gp_Pnt(0, 0, 0));
         op->setTargetPoint(gp_Pnt(30, 0, 0));
         return op;
     }},
    {"Boolean", [](Document& d, History& h, int base) {
         const int tool = addSource(d, h,
             BRepPrimAPI_MakeBox(gp_Pnt(5, 5, -1), 10, 10, 12).Shape());
         auto op = std::make_unique<BooleanOp>();
         op->setTargetBodyId(base);
         op->setToolBodyId(tool);
         op->setMode(BooleanMode::Subtract);
         return op;
     }},
    {"Chamfer", [](Document& d, History&, int base) {
         auto op = std::make_unique<ChamferOp>();
         op->setBody(base);
         op->setEdges({firstEdge(d.getBody(base))});
         op->setDistance(1);
         return op;
     }},
    {"ExtrudeCut", [](Document& d, History&, int base)
             -> std::unique_ptr<Operation> {
         auto op = std::make_unique<ExtrudeOp>();
         op->setSketchSource(addRectSketch(d, 0, 5, 5, 15, 15));
         op->setDistance(10);
         op->setMode(ExtrudeMode::Subtract);
         op->setTargetBody(base);
         if (!op->rebuildProfileFromSketch(d)) return nullptr;
         return op;
     }},
    {"FaceTweak", [](Document& d, History&, int base) {
         auto op = std::make_unique<FaceTweakOp>();
         op->setBody(base);
         op->setFace(faceOf(d.getBody(base), true));
         op->setTransform(lift(1));
         return op;
     }},
    {"Fillet", [](Document& d, History&, int base) {
         auto op = std::make_unique<FilletOp>();
         op->setBody(base);
         op->setEdges({firstEdge(d.getBody(base))});
         op->setRadius(1);
         return op;
     }},
    {"Mirror", [](Document& d, History&, int base) {
         auto op = std::make_unique<MirrorOp>();
         op->setBody(base);
         op->setPlane(MirrorPlane::YZ);
         op->setKeepOriginal(true);
         (void)d;
         return op;
     }},
    {"Patch", [](Document& d, History& h, int) {
         // A box with no lid; the patch closes it (test_refused_apply).
         const TopoDS_Shape box =
             BRepPrimAPI_MakeBox(gp_Pnt(100, 0, 0), 20, 20, 10).Shape();
         const TopoDS_Face lid = faceAtZ(box, 10);
         BRep_Builder bb;
         TopoDS_Shell open;
         bb.MakeShell(open);
         for (TopExp_Explorer ex(box, TopAbs_FACE); ex.More(); ex.Next())
             if (!ex.Current().IsSame(lid)) bb.Add(open, ex.Current());
         std::vector<TopoDS_Edge> rim;
         for (TopExp_Explorer ex(lid, TopAbs_EDGE); ex.More(); ex.Next())
             rim.push_back(TopoDS::Edge(ex.Current()));
         auto op = std::make_unique<PatchOp>();
         op->setBody(addSource(d, h, open));
         op->setEdges(rim);
         op->setContinuity(PatchOp::Continuity::Position);
         return op;
     }},
    {"Pattern", [](Document&, History&, int base) {
         auto op = std::make_unique<PatternOp>();
         op->setBody(base);
         op->setType(PatternType::Linear);
         op->setCount(3);
         op->setLinearSpacing(50, 0, 0);
         return op;
     }},
    {"PushPull", [](Document& d, History&, int base) {
         auto op = std::make_unique<PushPullOp>();
         op->setTargets({{faceOf(d.getBody(base), true), base}});
         op->setDistance(5);
         return op;
     }},
    {"Revolve", [](Document&, History&, int) {
         auto op = std::make_unique<RevolveOp>();
         op->setProfile(squareFace(0, 5));
         op->setAxis(gp_Ax1(gp_Pnt(-10, 0, 0), gp_Dir(0, 1, 0)));
         op->setAngle(90);
         return op;
     }},
    {"SplitBody", [](Document&, History&, int base) {
         auto op = std::make_unique<SplitBodyOp>();
         op->setBody(base);
         op->setSplitPlane(gp_Pln(gp_Pnt(10, 0, 0), gp_Dir(1, 0, 0)));
         return op;
     }},
    {"Transform", [](Document&, History&, int base) {
         auto op = std::make_unique<TransformOp>();
         op->setBodyId(base);
         op->setType(TransformType::Translate);
         op->setTranslation(0, 0, 30);
         return op;
     }},
};

// Small enough that every middle step can follow it, so that the later step is
// the one that refuses. 4400 mm^3 if it leaks into the model.
constexpr double kRefusedHeight = 11;

// One model of a case, with everything a-e needs captured BEFORE the failed
// edit, never after it.
struct Model {
    Document doc;
    History hist;
    bool refuseLater = false;
    int baseId = -1;
    int midIndex = -1;
    double before = 0;   // total volume with every step applied
    double noMid = 0;    // total volume with the middle step disabled
    std::vector<int> bodyIds;
    std::map<int, TopoDS_Shape> bodies;
    OperationDiff diff;
    std::string params;
    std::string goodParams;

    void build(const Case& c) {
        auto box = std::make_unique<PrimitiveOp>();
        box->setKind(PrimitiveOp::Kind::Box);
        box->setBoxExtents(20, 20, 10);
        ASSERT_TRUE(hist.pushOperation(std::move(box), doc)) << "setup: base box";
        const std::vector<int> ids0 = doc.getAllBodyIds();
        ASSERT_EQ(ids0.size(), 1u);
        baseId = ids0.front();
        std::unique_ptr<Operation> op = c.make(doc, hist, baseId);
        if (::testing::Test::HasFatalFailure()) return;
        ASSERT_TRUE(op) << "setup: the middle step must be built";
        ASSERT_TRUE(hist.pushOperation(std::move(op), doc))
            << "setup: the middle step must run";
        midIndex = hist.currentStep();
        ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(refuseLater), doc))
            << "setup: the later step must run";

        before = totalVolume(doc);
        ASSERT_GT(before, 0);
        // The no-step volume, measured now, before any failed edit.
        ASSERT_TRUE(hist.setStepEnabled(midIndex, false, doc))
            << "setup: disabling the middle step must rebuild";
        noMid = totalVolume(doc);
        ASSERT_TRUE(hist.setStepEnabled(midIndex, true, doc))
            << "setup: re-enabling the middle step must rebuild";
        EXPECT_NEAR(totalVolume(doc), before, 1e-3)
            << "setup: toggling the middle step changed the model";
        // After the toggle: it builds the bodies anew.
        bodyIds = doc.getAllBodyIds();
        for (int id : bodyIds) bodies[id] = doc.getBody(id);
        diff = step()->captureDiff();
        params = step()->serializeParams();
        goodParams = step()->lastGoodParams();
    }

    Operation* step() {
        return const_cast<Operation*>(hist.getStep(midIndex));
    }
    void changeBase(double z) {
        static_cast<PrimitiveOp*>(const_cast<Operation*>(hist.getStep(0)))
            ->setBoxExtents(20, 20, z);
    }
    // a-e up to check d, starting from the refused edit.
    bool failEdit() {
        refuseLater = true;
        changeBase(kRefusedHeight);
        const bool ok = hist.editStep(0, doc, /*transactional=*/true);
        EXPECT_EQ(hist.lastEditFailStep(), midIndex + 1)
            << "setup: the later step must be the one that refuses";
        refuseLater = false;
        changeBase(10);
        return ok;
    }
};

void expectSameDiff(const OperationDiff& a, const OperationDiff& b) {
    ASSERT_EQ(a.created.size(), b.created.size());
    ASSERT_EQ(a.modifiedBefore.size(), b.modifiedBefore.size());
    ASSERT_EQ(a.deletedBefore.size(), b.deletedBefore.size());
    for (size_t i = 0; i < a.created.size(); ++i) EXPECT_EQ(a.created[i], b.created[i]);
    for (size_t i = 0; i < a.modifiedBefore.size(); ++i) {
        EXPECT_EQ(a.modifiedBefore[i].first, b.modifiedBefore[i].first);
        EXPECT_TRUE(a.modifiedBefore[i].second.IsSame(b.modifiedBefore[i].second))
            << "the shape before body " << a.modifiedBefore[i].first << " changed";
    }
    for (size_t i = 0; i < a.deletedBefore.size(); ++i) {
        EXPECT_EQ(a.deletedBefore[i].first, b.deletedBefore[i].first);
        EXPECT_TRUE(a.deletedBefore[i].second.IsSame(b.deletedBefore[i].second))
            << "the deleted shape of body " << a.deletedBefore[i].first << " changed";
    }
}

void expectSameBodies(const Model& m) {
    const std::vector<int> now = m.doc.getAllBodyIds();
    EXPECT_EQ(now, m.bodyIds) << "the body ids changed";
    for (int id : m.bodyIds) {
        const TopoDS_Shape& s = m.doc.getBody(id);
        EXPECT_FALSE(s.IsNull());
        EXPECT_TRUE(s.IsSame(m.bodies.at(id))) << "body " << id << " changed";
    }
}

// The failed edit itself must be refused, then checks a and b run.
void refusedThenRestored(Model& m) {
    ASSERT_FALSE(m.failEdit()) << "setup: the edit must be refused";
    expectSameDiff(m.diff, m.step()->captureDiff());
    expectSameBodies(m);
}

// Check c: re-editing the middle step works and the volume is the pre-failed
// one. Check d: disabling gives the no-step volume, enabling gives it back.
void checkEditAndToggle(Model& m) {
    ASSERT_TRUE(m.hist.editStep(m.midIndex, m.doc, /*transactional=*/true))
        << "the middle step cannot be edited any more";
    EXPECT_NEAR(totalVolume(m.doc), m.before, 1e-3);
    ASSERT_TRUE(m.hist.setStepEnabled(m.midIndex, false, m.doc));
    EXPECT_NEAR(totalVolume(m.doc), m.noMid, 1e-3) << "disabled volume wrong";
    ASSERT_TRUE(m.hist.setStepEnabled(m.midIndex, true, m.doc));
    EXPECT_NEAR(totalVolume(m.doc), m.before, 1e-3) << "enabled volume wrong";
}

// Check e: undo back to the base step. The base keeps its own size (4000 mm^3),
// not the refused one (4400).
void checkUndoToBase(const Model& m, History& hist, Document& doc, int baseId) {
    for (int i = hist.currentStep(); i > 0; --i) ASSERT_TRUE(hist.undo(doc));
    EXPECT_NEAR(volumeOf(doc.getBody(baseId)), 4000.0, 1e-3)
        << "undo left the refused base size in the model";
}

class EditRollback : public ::testing::TestWithParam<Case> {};
class EditRollbackParams : public ::testing::TestWithParam<Case> {};
auto caseName = [](const ::testing::TestParamInfo<Case>& i) {
    return std::string(i.param.name);
};

TEST_P(EditRollback, RefusedEditRestoresEveryStep) {
    Model m;
    m.build(GetParam());
    if (::testing::Test::HasFatalFailure()) return;
    ASSERT_NO_FATAL_FAILURE(refusedThenRestored(m));
    ASSERT_NO_FATAL_FAILURE(checkEditAndToggle(m));
    ASSERT_NO_FATAL_FAILURE(checkUndoToBase(m, m.hist, m.doc, m.baseId));
}
INSTANTIATE_TEST_SUITE_P(Steps, EditRollback, ::testing::ValuesIn(kCases), caseName);

TEST_P(EditRollbackParams, RestoresTheStepAndItsParamsText) {
    const Case& c = GetParam();
    Model m;
    m.build(c);
    if (::testing::Test::HasFatalFailure()) return;
    ASSERT_FALSE(m.failEdit()) << "setup: the edit must be refused";
    // The base size is back before the params are compared.
    EXPECT_EQ(m.step()->serializeParams(), m.params) << c.name;
    EXPECT_EQ(m.step()->lastGoodParams(), m.goodParams) << c.name;
    expectSameDiff(m.diff, m.step()->captureDiff());
    expectSameBodies(m);
    ASSERT_NO_FATAL_FAILURE(checkEditAndToggle(m));
    // A further successful edit of the base to a good size works.
    m.changeBase(10);
    ASSERT_TRUE(m.hist.editStep(0, m.doc, /*transactional=*/true))
        << "the base step cannot be edited any more";
    EXPECT_NEAR(totalVolume(m.doc), m.before, 1e-3);
    ASSERT_NO_FATAL_FAILURE(checkUndoToBase(m, m.hist, m.doc, m.baseId));
}
INSTANTIATE_TEST_SUITE_P(Steps, EditRollbackParams, ::testing::ValuesIn(kParamCases),
                         caseName);

// ---- Test 3: the document state around the failed edit ---------------------

TEST(EditRollbackDocState, FaceIdsLedgersPlanesAndAxesComeBack) {
    Document doc;
    History hist;
    bool refuse = false;
    auto box = std::make_unique<PrimitiveOp>();
    box->setBoxExtents(20, 20, 10);
    ASSERT_TRUE(hist.pushOperation(std::move(box), doc));
    const int base = doc.getAllBodyIds().front();

    // The middle step cuts a pocket through the base and publishes face ids
    // and a generation ledger for the bodies it touches.
    auto ext = std::make_unique<ExtrudeOp>();
    ext->setSketchSource(addRectSketch(doc, 0, 5, 5, 15, 15));
    ext->setDistance(10);
    ext->setMode(ExtrudeMode::Subtract);
    ext->setTargetBody(base);
    ASSERT_TRUE(ext->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(hist.pushOperation(std::move(ext), doc));

    // A construction plane and an axis between the base and the LaterStep.
    auto plane = std::make_unique<ConstructionPlaneOp>();
    plane->setType(PlaneCreationType::OffsetFromPlane);
    plane->setBasePlane(gp_Pln(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)));
    plane->setOffset(10);
    ASSERT_TRUE(hist.pushOperation(std::move(plane), doc));
    ASSERT_TRUE(hist.pushOperation(std::make_unique<ConstructionAxisOp>(), doc));
    ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(refuse), doc));

    using FaceIds = std::vector<std::vector<int>>;
    auto faceIdMap = [&](int id) {
        FaceIds f;
        if (const auto* m = doc.bodyFaceIds(id))
            for (const auto& e : *m) f.push_back(e.ids);
        return f;
    };
    auto ledgerInfo = [&](int id) {
        const auto* l = doc.bodyLedger(id);
        return l ? std::make_pair(l->inputs.size(), (int)l->generated.Extent())
                 : std::pair<size_t, int>((size_t)-1, -1);
    };
    auto snapshot = [&]() {
        std::map<int, FaceIds> faces;
        std::map<int, std::pair<size_t, int>> ledgers;
        for (int id : doc.getAllBodyIds()) {
            faces[id] = faceIdMap(id);
            ledgers[id] = ledgerInfo(id);
        }
        std::vector<int> planes = doc.getAllPlaneIds();
        std::vector<gp_Pnt> planePos;
        for (int id : planes) planePos.push_back(doc.getPlane(id)->plane.Location());
        std::vector<int> axes = doc.getAllAxisIds();
        std::vector<gp_Pnt> axisOrigins;
        std::vector<gp_Dir> axisDirs;
        for (int id : axes) {
            axisOrigins.push_back(doc.getAxis(id)->origin);
            axisDirs.push_back(doc.getAxis(id)->direction);
        }
        return std::tuple{faces, ledgers, planes, planePos, axes, axisOrigins,
                          axisDirs};
    };

    // The test is only meaningful if the extrude really published naming.
    ASSERT_FALSE(doc.bodyFaceIds(base)->empty()) << "setup: no face ids on base";
    ASSERT_NE(doc.bodyLedger(base), nullptr) << "setup: no ledger on base";
    const auto pre = snapshot();

    refuse = true;
    static_cast<PrimitiveOp*>(const_cast<Operation*>(hist.getStep(0)))
        ->setBoxExtents(20, 20, 15);
    EXPECT_FALSE(hist.editStep(0, doc, /*transactional=*/true));
    refuse = false;
    static_cast<PrimitiveOp*>(const_cast<Operation*>(hist.getStep(0)))
        ->setBoxExtents(20, 20, 10);

    const auto post = snapshot();
    EXPECT_EQ(std::get<0>(post), std::get<0>(pre)) << "face id map changed";
    EXPECT_EQ(std::get<1>(post), std::get<1>(pre)) << "ledger changed";
    EXPECT_EQ(std::get<2>(post), std::get<2>(pre)) << "plane ids changed";
    for (size_t i = 0; i < std::get<3>(pre).size(); ++i) {
        const gp_Pnt& a = std::get<3>(pre)[i];
        const gp_Pnt& b = std::get<3>(post)[i];
        ASSERT_EQ(std::get<3>(pre).size(), std::get<3>(post).size());
        EXPECT_NEAR(a.X(), b.X(), 1e-9);
        EXPECT_NEAR(a.Y(), b.Y(), 1e-9);
        EXPECT_NEAR(a.Z(), b.Z(), 1e-9);
    }
    EXPECT_EQ(std::get<4>(post), std::get<4>(pre)) << "axis ids changed";
    ASSERT_EQ(std::get<5>(pre).size(), std::get<5>(post).size());
    for (size_t i = 0; i < std::get<5>(pre).size(); ++i) {
        EXPECT_TRUE(std::get<5>(pre)[i].IsEqual(std::get<5>(post)[i], 1e-9));
        EXPECT_TRUE(std::get<6>(pre)[i].IsEqual(std::get<6>(post)[i], 1e-9));
    }
}

// ---- Test 4: the results a failed edit reports ------------------------------

TEST(EditRollbackResults, HardFailureNamesTheStepAndIsNotAnAbort) {
    Document doc;
    History hist;
    bool refuse[2] = {false, false};
    auto box = std::make_unique<PrimitiveOp>();
    box->setBoxExtents(20, 20, 10);
    ASSERT_TRUE(hist.pushOperation(std::move(box), doc));
    for (bool& r : refuse)
        ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(r), doc));

    refuse[1] = true;
    EXPECT_FALSE(hist.editStep(0, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), 2);
    EXPECT_FALSE(hist.lastEditAborted());
    EXPECT_NEAR(totalVolume(doc), 4000.0, 1e-3);
}

TEST(EditRollbackResults, OverTheTimeLimitReportsAnAbortWithNoStep) {
    Document doc;
    History hist;
    bool refuse = false;
    auto box = std::make_unique<PrimitiveOp>();
    box->setBoxExtents(20, 20, 10);
    ASSERT_TRUE(hist.pushOperation(std::move(box), doc));
    ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(refuse), doc));

    hist.setEditAbort([] { return true; });
    EXPECT_FALSE(hist.editStep(0, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), -1);
    EXPECT_TRUE(hist.lastEditAborted());
    EXPECT_NEAR(totalVolume(doc), 4000.0, 1e-3);
    hist.setEditAbort(nullptr);
}

TEST(EditRollbackResults, BadIndexReportsNothing) {
    Document doc;
    History hist;
    auto box = std::make_unique<PrimitiveOp>();
    box->setBoxExtents(20, 20, 10);
    ASSERT_TRUE(hist.pushOperation(std::move(box), doc));
    EXPECT_FALSE(hist.editStep(99, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), -1);
    EXPECT_FALSE(hist.editStep(-1, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), -1);
}

TEST(EditRollbackResults, RollingForwardToAFailingStepChangesNothing) {
    Document doc;
    History hist;
    bool refuse[3] = {false, false, false};
    auto box = std::make_unique<PrimitiveOp>();
    box->setBoxExtents(20, 20, 10);
    ASSERT_TRUE(hist.pushOperation(std::move(box), doc));
    for (bool& r : refuse)
        ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(r), doc));

    // A non-transactional edit stops at step 1 and leaves steps above it.
    refuse[0] = true;
    EXPECT_FALSE(hist.editStep(0, doc, /*transactional=*/false));
    ASSERT_EQ(hist.currentStep(), 0);
    const int current = hist.currentStep();

    // A transactional edit of a step ABOVE the tip rolls forward to it; step 1
    // still refuses, so nothing may move.
    EXPECT_FALSE(hist.editStep(2, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), -1);
    EXPECT_EQ(hist.currentStep(), current);
}

TEST(EditRollbackResults, ASecondFailureNamesTheNewStep) {
    Document doc;
    History hist;
    bool refuse[3] = {false, false, false};
    auto box = std::make_unique<PrimitiveOp>();
    box->setBoxExtents(20, 20, 10);
    ASSERT_TRUE(hist.pushOperation(std::move(box), doc));
    for (bool& r : refuse)
        ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(r), doc));

    refuse[0] = true;
    EXPECT_FALSE(hist.editStep(0, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), 1);
    refuse[0] = false;
    refuse[1] = true;
    EXPECT_FALSE(hist.editStep(0, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), 2) << "the new failure is not reported";
}

// ---- Test 5: two failed edits in a row, then undo and redo ------------------

TEST(EditRollbackDouble, VolumesHoldThroughUndoAndRedo) {
    Document doc;
    History hist;
    bool refuse = false;
    auto box = std::make_unique<PrimitiveOp>();
    box->setBoxExtents(20, 20, 10);
    ASSERT_TRUE(hist.pushOperation(std::move(box), doc));
    const double vBase = totalVolume(doc);
    ASSERT_NEAR(vBase, 4000.0, 1e-3);

    auto fil = std::make_unique<FilletOp>();
    fil->setBody(doc.getAllBodyIds().front());
    fil->setEdges({firstEdge(doc.getBody(doc.getAllBodyIds().front()))});
    fil->setRadius(1);
    ASSERT_TRUE(hist.pushOperation(std::move(fil), doc));
    const double vFillet = totalVolume(doc);
    ASSERT_LT(vFillet, vBase) << "setup: the fillet must remove material";
    ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(refuse), doc));
    const double vTip = totalVolume(doc);

    // Two failed edits in sequence: each must leave the tip volume alone.
    for (int round = 0; round < 2; ++round) {
        SCOPED_TRACE(round);
        refuse = true;
        static_cast<PrimitiveOp*>(const_cast<Operation*>(hist.getStep(0)))
            ->setBoxExtents(20, 20, 15);
        EXPECT_FALSE(hist.editStep(0, doc, /*transactional=*/true));
        refuse = false;
        static_cast<PrimitiveOp*>(const_cast<Operation*>(hist.getStep(0)))
            ->setBoxExtents(20, 20, 10);
        EXPECT_NEAR(totalVolume(doc), vTip, 1e-3);
    }

    // Undo everything: the volumes at each level are the ones from before.
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_NEAR(totalVolume(doc), vFillet, 1e-3);
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_NEAR(totalVolume(doc), vBase, 1e-3);
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_NEAR(totalVolume(doc), 0.0, 1e-9);
    ASSERT_FALSE(hist.canUndo());

    // Redo everything: back up through the same levels.
    ASSERT_TRUE(hist.redo(doc));
    EXPECT_NEAR(totalVolume(doc), vBase, 1e-3);
    ASSERT_TRUE(hist.redo(doc));
    EXPECT_NEAR(totalVolume(doc), vFillet, 1e-3);
    ASSERT_TRUE(hist.redo(doc));
    EXPECT_NEAR(totalVolume(doc), vTip, 1e-3);
    ASSERT_FALSE(hist.canRedo());
}

} // namespace

// ---- Test 6: the work a refused edit gave to a worker -----------------------

// The app cuts threads on a worker. After a refused edit it drops the cuts that
// this edit started, and keeps an older one that is still running. This checks
// what History tells it, not Application::dropThreadRecuts() itself.
TEST(EditRollbackThread, TellsWhichThreadCutsBelongToTheRefusedEdit) {
    Document doc;
    History hist;
    EventBus bus;
    hist.setEventBus(&bus);
    std::vector<unsigned> rolledBack;
    bus.subscribe<EditRolledBackEvent>([&](const EditRolledBackEvent& e) {
        rolledBack.push_back(e.revision);
        EXPECT_NEAR(totalVolume(doc), 4000.0, 1e-3) << "sent before the model is back";
    });
    std::vector<unsigned> cuts;
    ThreadOp::setAsyncRecutHook([&](ThreadOp&, Document&) {
        cuts.push_back(hist.revision());
        return true;
    });
    struct HookOff { ~HookOff() { ThreadOp::setAsyncRecutHook(nullptr); } } hookOff;

    bool refuse = false;
    auto box = std::make_unique<PrimitiveOp>();
    box->setBoxExtents(20, 20, 10);
    ASSERT_TRUE(hist.pushOperation(std::move(box), doc));
    auto thread = std::make_unique<ThreadOp>();
    thread->setBody(doc.getAllBodyIds().front());
    ASSERT_TRUE(hist.pushOperation(std::move(thread), doc));
    ASSERT_TRUE(hist.pushOperation(std::make_unique<LaterStep>(refuse), doc));

    cuts.clear();
    ASSERT_TRUE(hist.editStep(0, doc, /*transactional=*/true));
    ASSERT_EQ(cuts.size(), 1u);
    EXPECT_TRUE(rolledBack.empty()) << "an edit that stays is not rolled back";

    refuse = true;
    auto* base = static_cast<PrimitiveOp*>(const_cast<Operation*>(hist.getStep(0)));
    base->setBoxExtents(20, 20, 15);
    EXPECT_FALSE(hist.editStep(0, doc, /*transactional=*/true));
    ASSERT_EQ(cuts.size(), 2u);
    ASSERT_EQ(rolledBack.size(), 1u);
    EXPECT_LT(cuts[0], rolledBack[0]) << "the older cut would be dropped";
    EXPECT_GE(cuts[1], rolledBack[0]) << "the cut of the refused edit would stay";
}
