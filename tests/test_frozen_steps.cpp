// A step came back from a project file frozen, for no reason the user could see:
//  - #291: it was switched off when the project was saved. Switching it on again
//    did nothing, what it made was lost.
//  - #289: a setting that says which body it makes or changes was waiting for Apply.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/AlignOp.h"
#include "modeling/BooleanOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/MirrorOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/PatternOp.h"
#include "modeling/PrimitiveOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/ReplayOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/ScaleFaceOp.h"
#include "modeling/ShellOp.h"
#include "modeling/Sketch.h"
#include "modeling/SubShapeIndex.h"
#include "modeling/TaperOp.h"
#include "modeling/TransformOp.h"
#include "test_tmp_path.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

struct Scene {
    std::unique_ptr<Document> doc = std::make_unique<Document>();
    std::unique_ptr<History> hist = std::make_unique<History>();
    int a = -1, b = -1, bar = -1;

    void push(std::unique_ptr<Operation> op) {
        const std::string what = op->name();
        ASSERT_TRUE(hist->pushOperation(std::move(op), *doc)) << what;
    }
    int rect(double x0, double y0, double x1, double y1) {
        auto sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        sk->addRectangle({x0, y0}, {x1, y1});
        return doc->addSketch(sk);
    }
    int extrude(int sketch, double height, ExtrudeMode mode = ExtrudeMode::NewBody, int target = -1) {
        auto op = std::make_unique<ExtrudeOp>();
        op->setSketchSource(sketch);
        op->setDistance(height);
        op->setMode(mode);
        if (target >= 0) op->setTargetBody(target);
        EXPECT_TRUE(op->rebuildProfileFromSketch(*doc));
        push(std::move(op));
        return doc->getAllBodyIds().back();
    }
    // Two blocks, and a bar that reaches into both.
    Scene() {
        a = extrude(rect(0, 0, 40, 30), 20);
        b = extrude(rect(60, 0, 80, 30), 20);
        bar = extrude(rect(30, 10, 70, 20), 10);
    }
    int last() const { return hist->stepCount() - 1; }
    Operation* step(int i) { return const_cast<Operation*>(hist->getStep(i)); }
    template <class Op> Op& lastAs() { return dynamic_cast<Op&>(*step(last())); }
    TopoDS_Shape part(int body, TopAbs_ShapeEnum t, int n) const {
        TopTools_IndexedMapOfShape m;
        TopExp::MapShapes(doc->getBody(body), t, m);
        return m(n);
    }
    std::string bodies() const {
        std::string out;
        for (int id : doc->getAllBodyIds()) {
            GProp_GProps g;
            BRepGProp::VolumeProperties(doc->getBody(id), g);
            char t[96];
            std::snprintf(t, sizeof t, "%.1f at %.2f %.2f %.2f; ", g.Mass() + 1e-6, g.CentreOfMass().X() + 1e-6,
                          g.CentreOfMass().Y() + 1e-6, g.CentreOfMass().Z() + 1e-6);
            out += t;
        }
        return out;
    }
};

// As the app saves and opens (captureProjectHistory, rebuildHistoryFromProject).
void reopen(Scene& s) {
    ProjectHistory h;
    h.present = true;
    std::map<int, TopoDS_Shape> cur;
    for (int id : s.doc->getAllBodyIds()) cur[id] = s.doc->getBody(id);
    h.steps.resize(s.hist->currentStep() + 1);
    for (int i = s.hist->currentStep(); i >= 0; --i) {
        const Operation* op = s.hist->getStep(i);
        ProjectHistoryStep& st = h.steps[i];
        st.typeId = op->typeId();
        st.name = op->name();
        st.enabled = op->isEnabled();
        st.params = op->settingsForFile();
        if (!op->isEnabled()) {
            st.offOutdated = op->isReloaded();
            for (const auto& [id, before] : op->pickedOn())
                if (!cur.count(id) || !SubShapeIndex::sameStructure(before, cur[id])) st.offOutdated = true;
            continue;
        }
        const OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) { st.changed.push_back({id, cur[id]}); cur[id] = before; }
        for (int id : d.created) { st.changed.push_back({id, cur[id]}); cur.erase(id); }
        for (const auto& [id, before] : d.deletedBefore) { st.deleted.push_back(id); cur[id] = before; }
    }
    for (const auto& [id, shape] : cur) h.initialState.push_back({id, shape});
    const std::string path = mzrtest::tmpPath("mzr_frozen.materializr");
    ProjectHistory in;
    Scene o;
    o.doc = std::make_unique<Document>();
    o.hist = std::make_unique<History>();
    ASSERT_TRUE(ProjectIO::save(path, *s.doc, &h).success);
    ASSERT_TRUE(ProjectIO::load(path, *o.doc, &in).success);
    std::remove(path.c_str());
    std::map<int, TopoDS_Shape> run;
    for (const auto& [id, shape] : in.initialState) run[id] = shape;
    auto state = [](const std::map<int, TopoDS_Shape>& m) { return ReplayOp::BodyState(m.begin(), m.end()); };
    for (const auto& st : in.steps) {
        const auto before = state(run);
        const Operation::ReloadState rs = reloadStateOf(st, run);
        for (const auto& [id, shape] : st.changed) run[id] = shape;
        for (int id : st.deleted) run.erase(id);
        auto op = OperationFactory::create(st.typeId);
        if (st.offOutdated || !op || !op->deserializeParams(st.params) || !op->rehydrateFromReload(rs, *o.doc))
            op = std::make_unique<ReplayOp>(st.typeId, st.name, st.description, before, state(run));
        op->setEnabled(st.enabled);
        o.hist->pushExecuted(std::move(op), *o.doc);
    }
    s.doc = std::move(o.doc);
    s.hist = std::move(o.hist);
}

struct Case { const char* name; std::function<void(Scene&)> make; };

template <class Op, class Set> std::function<void(Scene&)> with(Set set) {
    return [set](Scene& s) { auto op = std::make_unique<Op>(); set(s, *op); s.push(std::move(op)); };
}
void cut(Scene& s) { s.extrude(s.rect(5, 5, 15, 15), 8, ExtrudeMode::Subtract, s.a); }
void separate(Scene& s) { s.extrude(s.rect(5, 45, 15, 55), 8); }
const auto kBoolean = with<BooleanOp>([](Scene& s, BooleanOp& o) {
    o.setTargetBodyId(s.a); o.setToolBodyId(s.bar); o.setMode(BooleanMode::Subtract); });
const auto kMove = with<TransformOp>([](Scene& s, TransformOp& o) {
    o.setBodyId(s.a); o.setType(TransformType::Translate); o.setTranslation(0, -50, 0); });
const auto kAlign = with<AlignOp>([](Scene& s, AlignOp& o) {
    o.setBodyId(s.a); o.setSourcePoint(gp_Pnt(0, 0, 0)); o.setTargetPoint(gp_Pnt(0, -50, 0)); });
const auto kMirror = with<MirrorOp>([](Scene& s, MirrorOp& o) { o.setBody(s.a); o.setPlane(MirrorPlane::YZ); });
void lathe(Scene& s) {
    auto op = std::make_unique<RevolveOp>();
    const int sk = s.rect(2, 0, 15, 5);
    op->setSketchSource(sk);
    op->setProfile(RevolveOp::profileFromSketch(*s.doc->getSketch(sk)));
    op->setAxis(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)));
    op->setAngle(360);
    op->setMode(RevolveMode::Subtract);
    op->setTargetBody(s.a);
    s.push(std::move(op));
}
const auto kFillet = with<FilletOp>([](Scene& s, FilletOp& o) {
    o.setBody(s.a); o.setEdges({TopoDS::Edge(s.part(s.a, TopAbs_EDGE, 3))}); o.setRadius(3); });
const auto kChamfer = with<ChamferOp>([](Scene& s, ChamferOp& o) {
    o.setBody(s.a); o.setEdges({TopoDS::Edge(s.part(s.a, TopAbs_EDGE, 5))}); o.setDistance(3); });
const auto kShell = with<ShellOp>([](Scene& s, ShellOp& o) {
    o.setBody(s.a); o.setThickness(2); o.addFaceToRemove(TopoDS::Face(s.part(s.a, TopAbs_FACE, 6))); });
const auto kDraft = with<TaperOp>([](Scene& s, TaperOp& o) {
    o.setBody(s.a); o.setAngleDeg(5); o.addFace(TopoDS::Face(s.part(s.a, TopAbs_FACE, 2)));
    o.setDirection(0, 0, 1); o.setNeutralPoint(0, 0, 0); });
const auto kScale = with<ScaleFaceOp>([](Scene& s, ScaleFaceOp& o) {
    o.setBody(s.a); o.setFace(TopoDS::Face(s.part(s.a, TopAbs_FACE, 6))); o.setScaleUV(70, 70); o.setLength(5);
    o.setMode(ScaleFaceOp::Mode::Pinch); });
const auto kPush = with<PushPullOp>([](Scene& s, PushPullOp& o) {
    PushPullOp::Target t;
    t.sourceBodyId = s.a;
    t.profile = TopoDS::Face(s.part(s.a, TopAbs_FACE, 1));
    o.setTargets({t}); o.setDistance(4); });
const auto kPattern = with<PatternOp>([](Scene& s, PatternOp& o) {
    o.setBody(s.b); o.setType(PatternType::Linear); o.setCount(3); o.setLinearSpacing(30, 0, 0); });
const auto kBox = with<PrimitiveOp>([](Scene&, PrimitiveOp& o) {
    o.setKind(PrimitiveOp::Kind::Box); o.setBoxExtents(10, 10, 10); o.setOrigin(0, 100, 0); });

const std::vector<Case> kSteps = {
    {"cut", cut}, {"new body", separate}, {"lathe", lathe}, {"boolean", kBoolean}, {"move", kMove},
    {"align", kAlign}, {"mirror", kMirror}, {"fillet", kFillet}, {"chamfer", kChamfer}, {"shell", kShell},
    {"draft", kDraft}, {"scale face", kScale}, {"push/pull", kPush}, {"pattern", kPattern}, {"box", kBox}};

} // namespace

TEST(FrozenSteps, OffWhenSavedCanBeSwitchedOnAgain) {
    for (const Case& c : kSteps)
        for (int saves : {1, 2}) {
            SCOPED_TRACE(std::string(c.name) + ", saved " + std::to_string(saves) + " times");
            Scene s;
            c.make(s);
            const std::string on = s.bodies();
            ASSERT_TRUE(s.hist->setStepEnabled(s.last(), false, *s.doc));
            const std::string off = s.bodies();
            ASSERT_NE(on, off);
            for (int i = 0; i < saves; ++i) reopen(s);
            EXPECT_EQ(s.bodies(), off);
            ASSERT_FALSE(s.hist->getStep(s.last())->isFrozenFeature());
            ASSERT_TRUE(s.hist->setStepEnabled(s.last(), true, *s.doc));
            EXPECT_EQ(s.bodies(), on);
            ASSERT_TRUE(s.hist->undo(*s.doc));
            EXPECT_EQ(s.bodies(), off);
        }
}

TEST(FrozenSteps, OffStepFollowsANewSizeButNotANewHole) {
    for (const auto& make : {std::function<void(Scene&)>(kFillet), std::function<void(Scene&)>(kPush)})
    for (bool hole : {false, true}) {
        SCOPED_TRACE(hole);
        Scene s;
        make(s);
        ASSERT_TRUE(s.hist->setStepEnabled(s.last(), false, *s.doc));
        if (hole) {
            auto op = std::make_unique<ExtrudeOp>();
            op->setSketchSource(s.rect(12, 12, 18, 18));
            op->setDistance(30);
            op->setMode(ExtrudeMode::Subtract);
            op->setTargetBody(s.a);
            ASSERT_TRUE(op->rebuildProfileFromSketch(*s.doc));
            ASSERT_TRUE(s.hist->insertStepAndReplay(1, std::move(op), *s.doc));
        } else {
            dynamic_cast<ExtrudeOp&>(*s.step(0)).setDistance(25);
            ASSERT_TRUE(s.hist->editStep(0, *s.doc, true));
        }
        reopen(s);
        // With the hole the number of the edge no longer fits: better frozen than on another edge.
        EXPECT_EQ(s.hist->getStep(s.last())->isFrozenFeature(), hole);
        reopen(s);
        EXPECT_EQ(s.hist->getStep(s.last())->isFrozenFeature(), hole) << "after a second save";
    }
}

TEST(FrozenSteps, ChangeWithoutApplyKeepsTheStepEditable) {
    using Change = std::function<void(Scene&)>;
    struct Waiting { const char* name; std::function<void(Scene&)> make; Change change; };
    const std::vector<Waiting> cases = {
        {"cut to new body", cut, [](Scene& s) { s.lastAs<ExtrudeOp>().setMode(ExtrudeMode::NewBody); }},
        {"new body to cut", separate, [](Scene& s) { s.lastAs<ExtrudeOp>().setMode(ExtrudeMode::Subtract); }},
        {"cut, other body", cut, [](Scene& s) { s.lastAs<ExtrudeOp>().setTargetBody(s.b); }},
        {"lathe to new body", lathe, [](Scene& s) { s.lastAs<RevolveOp>().setMode(RevolveMode::NewBody); }},
        {"lathe, other body", lathe, [](Scene& s) { s.lastAs<RevolveOp>().setTargetBody(s.b); }},
        {"boolean, other target", kBoolean, [](Scene& s) { s.lastAs<BooleanOp>().setTargetBodyId(s.b); }},
        {"boolean, other tool", kBoolean, [](Scene& s) { s.lastAs<BooleanOp>().setToolBodyId(s.b); }},
        {"mirror, original off", kMirror, [](Scene& s) { s.lastAs<MirrorOp>().setKeepOriginal(false); }},
        {"move, other body", kMove, [](Scene& s) { s.lastAs<TransformOp>().setBodyId(s.b); }},
        {"align, other body", kAlign, [](Scene& s) { s.lastAs<AlignOp>().setBodyId(s.b); }}};
    for (const Waiting& w : cases) {
        SCOPED_TRACE(w.name);
        Scene s;
        w.make(s);
        const std::string before = s.bodies();
        w.change(s);
        reopen(s);
        EXPECT_EQ(s.bodies(), before);
        ASSERT_FALSE(s.hist->getStep(s.last())->isFrozenFeature());
        ASSERT_TRUE(s.hist->editStep(s.last(), *s.doc, true));
        EXPECT_EQ(s.bodies(), before) << "the settings go with the model";
        dynamic_cast<ExtrudeOp&>(*s.step(0)).setDistance(25);
        ASSERT_TRUE(s.hist->editStep(0, *s.doc, true));
        EXPECT_NE(s.bodies(), before) << "an earlier step still changes the model";
    }
}
