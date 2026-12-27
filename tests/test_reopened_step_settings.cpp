// A step has to be able to run again. Move Face saved its kind but not the angle of a
// tilt, the size of a scale or which holes move: the reopened project looked right, but
// Undo and Redo, switching the step off and on, or an edit further up lost the change.
// Remove Feature and Move Hole did not find their face on a body that was built again.
#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/DefeatureOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/MoveFaceOp.h"
#include "modeling/MoveHoleOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/ReplayOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/Sketch.h"
#include "test_tmp_path.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

struct Part {
    std::unique_ptr<Document> doc = std::make_unique<Document>();
    std::unique_ptr<History> hist = std::make_unique<History>();
    int body = -1;
};

struct Shape {
    double volume = 0, x = 0, y = 0, z = 0, sketchZ = 0;
    size_t bodies = 0;
};

Shape shapeOf(const Part& p) {
    Shape r;
    r.bodies = p.doc->getAllBodyIds().size();
    GProp_GProps g;
    BRepGProp::VolumeProperties(p.doc->getBody(p.body), g);
    r.volume = g.Mass();
    Bnd_Box b;
    BRepBndLib::AddOptimal(p.doc->getBody(p.body), b, Standard_False, Standard_False);
    r.x = b.CornerMax().X(); r.y = b.CornerMax().Y(); r.z = b.CornerMax().Z();
    for (int id : p.doc->getAllSketchIds())
        r.sketchZ += p.doc->getSketch(id)->getPlane().Distance(gp_Pnt(100, 0, 0));
    return r;
}

void expectSame(const Shape& a, const Shape& b, const std::string& when) {
    EXPECT_EQ(a.bodies, b.bodies) << when;
    EXPECT_NEAR(a.volume, b.volume, 1e-3) << when;
    EXPECT_NEAR(a.x, b.x, 1e-4) << when;
    EXPECT_NEAR(a.y, b.y, 1e-4) << when;
    EXPECT_NEAR(a.z, b.z, 1e-4) << when;
    EXPECT_NEAR(a.sketchZ, b.sketchZ, 1e-4) << when << " (sketch on the face)";
}

TopoDS_Face faceAt(const TopoDS_Shape& s, const gp_Pnt& centre) {
    TopoDS_Face best;
    double d = 1e9;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(e.Current(), g);
        if (g.CentreOfMass().Distance(centre) < d) {
            d = g.CentreOfMass().Distance(centre);
            best = TopoDS::Face(e.Current());
        }
    }
    EXPECT_LT(d, 0.5);
    return best;
}

// Save and open the one step of `p`, with the app's own way of bringing a step back.
// `edit` can change what the file says about the step.
Part reopened(const Part& p, const TopoDS_Shape& before,
              const std::function<void(std::string&)>& edit = nullptr) {
    ProjectHistory h;
    h.present = true;
    h.initialState.push_back({p.body, before});
    const Operation* op = p.hist->getStep(0);
    ProjectHistoryStep st;
    st.typeId = op->typeId();
    st.name = op->name();
    st.description = op->description();
    st.enabled = true;
    st.params = op->serializeParams();
    if (edit) edit(st.params);
    // What the step says it changed is what the app saves.
    for (const auto& [id, shape] : op->captureDiff().modifiedBefore)
        st.changed.push_back({id, p.doc->getBody(id)});
    for (int id : op->captureDiff().created) st.changed.push_back({id, p.doc->getBody(id)});
    h.steps.push_back(st);

    Part out;
    out.body = p.body;
    const std::string path = mzrtest::tmpPath("mtz_reopened_step.mzr");
    ProjectHistory in;
    EXPECT_TRUE(ProjectIO::save(path, *p.doc, &h).success);
    EXPECT_TRUE(ProjectIO::load(path, *out.doc, &in).success);
    std::remove(path.c_str());
    std::map<int, TopoDS_Shape> run;
    for (const auto& [id, shape] : in.initialState) run[id] = shape;
    const ReplayOp::BodyState bodiesBefore(run.begin(), run.end());
    const auto& step = in.steps.at(0);
    const Operation::ReloadState state = reloadStateOf(step, run);
    for (const auto& [id, shape] : step.changed) run[id] = shape;
    auto again = OperationFactory::create(step.typeId);
    if (!again->deserializeParams(step.params) || !again->rehydrateFromReload(state, *out.doc))
        again = std::make_unique<ReplayOp>(step.typeId, step.name, step.description, bodiesBefore,
                                           ReplayOp::BodyState(run.begin(), run.end()));
    out.hist->pushExecuted(std::move(again), *out.doc);
    return out;
}

// Undo gives `plain`, Redo and off + on give `made`; a step that is no ReplayOp also runs again.
void expectWorks(Part& p, const Shape& plain, const Shape& made, bool editable) {
    expectSame(shapeOf(p), made, "opened");
    EXPECT_EQ(p.hist->getStep(0)->isFrozenFeature(), !editable);
    ASSERT_TRUE(p.hist->undo(*p.doc));
    expectSame(shapeOf(p), plain, "undo");
    EXPECT_TRUE(p.hist->redo(*p.doc)) << "Redo refused";
    expectSame(shapeOf(p), made, "undo, redo");
    p.hist->setStepEnabled(0, false, *p.doc);
    expectSame(shapeOf(p), plain, "switched off");
    EXPECT_TRUE(p.hist->setStepEnabled(0, true, *p.doc)) << "it cannot be switched on again";
    expectSame(shapeOf(p), made, "switched off and on");
    if (editable) {
        EXPECT_TRUE(p.hist->editStep(0, *p.doc, true)) << "Apply Changes refused";
        expectSame(shapeOf(p), made, "Apply Changes");
    }
}

// A 30 x 20 x 10 block with a round hole, and its top face moved the way `set` says.
struct Moved {
    Part part;
    TopoDS_Shape before;
    Shape plain, made;
};
Moved moveTop(const std::function<void(MoveFaceOp&)>& set, bool sketchOnTop = false) {
    Moved m;
    m.before = BRepAlgoAPI_Cut(
        BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 30, 20, 10).Shape(),
        BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(8, 10, -1), gp_Dir(0, 0, 1)), 3, 12).Shape()).Shape();
    m.part.body = m.part.doc->addBody(m.before, "block");
    auto op = std::make_unique<MoveFaceOp>();
    op->setBody(m.part.body);
    op->setFace(faceAt(m.before, gp_Pnt(15.3, 10, 10)));
    set(*op);
    if (sketchOnTop) {
        auto sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1)));
        sk->addRectangle({20, 5}, {25, 10});
        op->setSketchIds({m.part.doc->addSketch(sk, "on top")});
    }
    m.plain = shapeOf(m.part);
    EXPECT_TRUE(m.part.hist->pushOperation(std::move(op), *m.part.doc));
    m.made = shapeOf(m.part);
    return m;
}

gp_Trsf tilt(double angle) {
    gp_Trsf t;
    t.SetRotation(gp_Ax1(gp_Pnt(15, 10, 10), gp_Dir(0, 1, 0)), angle);
    return t;
}

const std::map<std::string, std::function<void(MoveFaceOp&)>>& kinds() {
    static const std::map<std::string, std::function<void(MoveFaceOp&)>> k = {
        {"move", [](MoveFaceOp& o) {
             o.setKind(MoveFaceOp::Kind::Translate); o.setMoveVector(gp_Vec(3, 0, 0)); }},
        {"move with the hole", [](MoveFaceOp& o) {
             o.setKind(MoveFaceOp::Kind::Translate); o.setMoveVector(gp_Vec(3, 0, 0));
             o.setLoopMotion(true, {true}, {false}); }},
        {"move of the hole's rim", [](MoveFaceOp& o) {
             o.setKind(MoveFaceOp::Kind::Translate); o.setMoveVector(gp_Vec(2, 0, 0));
             o.setLoopMotion(false, {true}, {false}); }},
        {"tilt about one axis", [](MoveFaceOp& o) {
             o.setKind(MoveFaceOp::Kind::Rotate); o.setRotation(gp_Dir(1, 0, 0), 0.17); }},
        {"tilt with the gizmo", [](MoveFaceOp& o) {
             o.setKind(MoveFaceOp::Kind::Rotate); o.setRotationExplicit(tilt(0.17)); }},
        {"scale", [](MoveFaceOp& o) {
             o.setKind(MoveFaceOp::Kind::Scale); o.setScaleFactor(0.7); }},
        {"scale of one direction", [](MoveFaceOp& o) {
             o.setKind(MoveFaceOp::Kind::Scale);
             o.setScaleNonUniform(gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), 0.7, 1.0); }},
    };
    return k;
}

} // namespace

TEST(ReopenedStep, MoveFaceKeepsWhatItNeedsToRunAgain) {
    for (const auto& [name, set] : kinds()) {
        SCOPED_TRACE(name);
        Moved m = moveTop(set);
        Part p = reopened(m.part, m.before);
        expectWorks(p, m.plain, m.made, true);
    }
}

TEST(ReopenedStep, ASketchOnTheMovedFaceRidesAlongAndBack) {
    for (const auto& [name, set] : kinds()) {
        SCOPED_TRACE(name);
        Moved m = moveTop(set, /*sketchOnTop=*/true);
        Part p = reopened(m.part, m.before);
        expectWorks(p, m.plain, m.made, true);
    }
}

// Up to 1.8.1-beta.2 the file has the kind and no angle or size: the step then stays as
// the file shows it, and Undo and Redo still bring the change back.
TEST(ReopenedStep, ATiltFromAnOlderFileIsNotLost) {
    const auto older = [](std::string& params) {
        for (const char* key : {";rot=", ";rax=", ";sf=", ";sn="}) {
            const size_t at = params.find(key);
            if (at != std::string::npos) params.erase(at, params.find(';', at + 1) - at);
        }
    };
    for (const char* name : {"tilt about one axis", "tilt with the gizmo", "scale",
                             "scale of one direction"}) {
        SCOPED_TRACE(name);
        Moved m = moveTop(kinds().at(name));
        Part p = reopened(m.part, m.before, older);
        expectWorks(p, m.plain, m.made, false);
    }
}

// Up to 1.6 the file has not even the kind: every tilt and scale reads as a move by
// nothing. It stays as the file shows it, too.
TEST(ReopenedStep, ATiltFromAFileWithoutTheKindIsNotLost) {
    const auto oldest = [](std::string& params) {
        const size_t face = params.find(";face=");
        ASSERT_NE(face, std::string::npos);
        params = "body=" + std::to_string(std::atoi(params.c_str() + 5)) +
                 ";mx=0.000000;my=0.000000;mz=0.000000" +
                 params.substr(face, params.find(';', face + 1) - face);
    };
    for (const char* name : {"tilt about one axis", "tilt with the gizmo", "scale",
                             "scale of one direction"}) {
        SCOPED_TRACE(name);
        Moved m = moveTop(kinds().at(name));
        Part p = reopened(m.part, m.before, oldest);
        expectWorks(p, m.plain, m.made, false);
    }
}

// Numbers a damaged file can hold: refused, never thrown or used.
TEST(ReopenedStep, DamagedMoveFaceNumbersAreRefused) {
    for (const char* bad : {"k=1;rot=1,0,0", "k=1;rot=0,0,0,0,0,0,0,0,0,0,0,0", "k=1;rax=0,0,0,1",
                            "k=1;rax=nan,0,0,1", "k=2;sf=", "k=2;sn=1,0,0,0,0,0,1,1", "k=2;sf=1,2"}) {
        MoveFaceOp op;
        EXPECT_FALSE(op.deserializeParams(std::string("body=1;") + bad + ";face=1")) << bad;
    }
}

// Remove Feature and Move Hole keep the face that was picked. When the body is built
// again (undone and redone, or a change of an earlier step), they have to find it on
// the new body; both refused, and Redo stopped there.
namespace {
void buildBlockWithHole(Part& p, std::vector<int>& corners, int& sketch) {
    auto sk = std::make_shared<Sketch>();
    for (glm::vec2 at : {glm::vec2{0, 0}, {30, 0}, {30, 20}, {0, 20}}) corners.push_back(sk->addPoint(at));
    for (int i = 0; i < 4; ++i) sk->addLine(corners[i], corners[(i + 1) % 4]);
    sk->addCircle(sk->addPoint({8, 10}), 3.0f);
    sketch = p.doc->addSketch(sk, "outline");
    auto ex = std::make_unique<ExtrudeOp>();
    ex->setSketchSource(sketch);
    ex->setDistance(10);
    ASSERT_TRUE(ex->rebuildProfileFromSketch(*p.doc));
    ASSERT_TRUE(p.hist->pushOperation(std::move(ex), *p.doc));
    // The profile of a sketch with a circle can be two regions: keep the block with the hole.
    ASSERT_EQ(p.doc->getAllBodyIds().size(), 1u);
    p.body = p.doc->getAllBodyIds().front();
}
TopoDS_Face holeWall(const TopoDS_Shape& s) {
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next())
        if (BRepAdaptor_Surface(TopoDS::Face(e.Current())).GetType() == GeomAbs_Cylinder)
            return TopoDS::Face(e.Current());
    return {};
}
} // namespace

// A lathe turned from a full circle to a part of one has other faces. The face that was
// scaled is the one in the same plane, not the disc of before.
TEST(PickedFace, MoveFaceFindsItsFaceWhenTheBodyHasOtherSides) {
    const auto build = [](Part& p, double angle) {
        auto sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0))));
        sk->addRectangle({0, 0}, {10, 20});
        auto lathe = std::make_unique<RevolveOp>();
        lathe->setProfile(RevolveOp::profileFromSketch(*sk));
        lathe->setSketchSource(p.doc->addSketch(sk));
        lathe->setAxis(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)));
        lathe->setAngle(angle);
        ASSERT_TRUE(p.hist->pushOperation(std::move(lathe), *p.doc));
        p.body = p.doc->getAllBodyIds().front();
        TopoDS_Face top;
        for (TopExp_Explorer e(p.doc->getBody(p.body), TopAbs_FACE); e.More(); e.Next()) {
            GProp_GProps g;
            BRepGProp::SurfaceProperties(e.Current(), g);
            if (g.CentreOfMass().Z() > 19.9) top = TopoDS::Face(e.Current());
        }
        ASSERT_FALSE(top.IsNull());
        auto move = std::make_unique<MoveFaceOp>();
        move->setBody(p.body);
        move->setFace(top);
        move->setKind(MoveFaceOp::Kind::Scale);
        move->setScaleFactor(0.8);
        ASSERT_TRUE(p.hist->pushOperation(std::move(move), *p.doc));
    };
    Part full, part;
    build(full, 360);
    build(part, 60);
    ASSERT_FALSE(HasFatalFailure());
    auto* lathe = dynamic_cast<RevolveOp*>(const_cast<Operation*>(full.hist->getStep(0)));
    lathe->setAngle(60);
    ASSERT_TRUE(full.hist->editStep(0, *full.doc, true));
    expectSame(shapeOf(full), shapeOf(part), "turned from 360 to 60 degrees");
    lathe->setAngle(360);
    ASSERT_TRUE(full.hist->editStep(0, *full.doc, true));
    Part again;
    build(again, 360);
    expectSame(shapeOf(full), shapeOf(again), "and back");
}

// The side of a block cannot be closed over. The kernel gives the body back unchanged
// and a warning, and the app recorded a step that did nothing.
TEST(PickedFace, RemoveFeatureRefusesAFaceItCannotRemove) {
    Part p;
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 30, 20, 10).Shape();
    p.body = p.doc->addBody(box, "block");
    const auto removeTop = [&] {
        auto op = std::make_unique<DefeatureOp>();
        op->setBody(p.body);
        op->addFace(faceAt(box, gp_Pnt(15, 10, 10)));
        return op;
    };
    EXPECT_FALSE(p.hist->pushOperation(removeTop(), *p.doc));
    EXPECT_EQ(p.hist->stepCount(), 0);
    EXPECT_TRUE(p.doc->getBody(p.body).IsSame(box));

    // A project that has the step from before still replays.
    p.doc->setReplaying(true);
    auto old = removeTop();
    ASSERT_TRUE(old->execute(*p.doc));
    p.doc->setReplaying(false);
    p.hist->pushExecuted(std::move(old), *p.doc);
    ASSERT_TRUE(p.hist->undo(*p.doc));
    EXPECT_TRUE(p.hist->redo(*p.doc));
    EXPECT_TRUE(p.hist->editStep(0, *p.doc, true));
}

TEST(PickedFace, RemoveFeatureAndMoveHoleFindTheirFaceOnTheRebuiltBody) {
    for (const char* name : {"remove the hole", "move the hole", "tilt the hole"}) {
        SCOPED_TRACE(name);
        Part p;
        std::vector<int> corners;
        int sketch = -1;
        buildBlockWithHole(p, corners, sketch);
        if (HasFatalFailure()) return;
        const TopoDS_Face wall = holeWall(p.doc->getBody(p.body));
        ASSERT_FALSE(wall.IsNull()) << "setup: the block has a hole";
        const Shape plain = shapeOf(p);
        std::unique_ptr<Operation> op;
        const bool removes = std::string(name) == "remove the hole";
        if (removes) {
            auto d = std::make_unique<DefeatureOp>();
            d->setBody(p.body);
            d->addFace(wall);
            op = std::move(d);
        } else {
            auto m = std::make_unique<MoveHoleOp>();
            m->setBody(p.body);
            m->setSeedWall(wall);
            m->setMoveVector(gp_Vec(4, 0, 0));
            if (std::string(name) == "tilt the hole") m->setMode(MoveHoleOp::Mode::Tilt);
            op = std::move(m);
        }
        ASSERT_TRUE(p.hist->pushOperation(std::move(op), *p.doc));
        const Shape made = shapeOf(p);
        if (removes) ASSERT_NEAR(made.volume, 30 * 20 * 10, 1e-3);

        ASSERT_TRUE(p.hist->undo(*p.doc));
        ASSERT_TRUE(p.hist->undo(*p.doc));
        ASSERT_TRUE(p.hist->redo(*p.doc));
        expectSame(shapeOf(p), plain, "undo twice, redo once");
        ASSERT_TRUE(p.hist->redo(*p.doc)) << "Redo refused";
        expectSame(shapeOf(p), made, "undo twice, redo twice");

        // The block 6 longer: the hole is still removed, or still moved.
        auto sk = p.doc->getSketch(sketch);
        sk->movePoint(corners[1], {36, 0});
        sk->movePoint(corners[2], {36, 20});
        auto* ex = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(p.hist->getStep(0)));
        ASSERT_TRUE(ex && ex->rebuildProfileFromSketch(*p.doc));
        ASSERT_TRUE(p.hist->editStep(0, *p.doc, true)) << "the change of the sketch is refused";
        const Shape longer = shapeOf(p);
        EXPECT_NEAR(longer.volume, made.volume + 6 * 20 * 10, 1e-2);
        EXPECT_NEAR(longer.x, 36, 1e-4);
    }
}
