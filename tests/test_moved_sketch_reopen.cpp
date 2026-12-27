// A sketch that is not where it was when a step was built from it.
//
// Moving a body that cannot be built again from its sketch (it has a draft, a shell, a
// boolean...) moves the body as it stands and takes the sketches drawn on it along. The
// steps before the move were built from those sketches at the old place. Opening the
// project let each step take its outline from the sketch as it lies now, so a pocket was
// looked for 100 mm beside its body: a change of any earlier value lost it without a
// message. The same for a sketch that was moved with its link to the body cut.
//
// Every case is done twice, once in a project that stayed open and once in one that was
// saved and opened, and both have to end up the same.
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "io/ProjectIO.h"
#include "io/SketchesAtStep.h"
#include "modeling/BatchTransformOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/LoftOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/ProjectSketchOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/ReplayOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"
#include "modeling/SketchRide.h"
#include "modeling/SketchTransformOp.h"
#include "modeling/TaperOp.h"
#include "modeling/TransformOp.h"
#include "test_tmp_path.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Pln.hxx>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace materializr;

namespace {

struct Project {
    std::unique_ptr<Document> doc = std::make_unique<Document>();
    std::unique_ptr<History> hist = std::make_unique<History>();

    bool push(std::unique_ptr<Operation> op) { return hist->pushOperation(std::move(op), *doc); }
    int body() const { return doc->getAllBodyIds().front(); }
    template <class T> T* step(int i) {
        return dynamic_cast<T*>(const_cast<Operation*>(hist->getStep(i)));
    }
};

std::shared_ptr<Sketch> rectangle(double x0, double y0, double x1, double y1, double z) {
    auto s = std::make_shared<Sketch>();
    s->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, z), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    s->addRectangle({x0, y0}, {x1, y1});
    return s;
}

TopoDS_Face faceTowards(const TopoDS_Shape& s, const gp_Dir& n) {
    TopoDS_Face best;
    double far = -1e9;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(e.Current(), g);
        const double d = gp_Vec(g.CentreOfMass().XYZ()).Dot(gp_Vec(n));
        if (d > far) { far = d; best = TopoDS::Face(e.Current()); }
    }
    return best;
}

// The same way the app saves a project and brings its steps back. `older`: as a file of
// 1.8.1-beta.2 or before, which says nothing of the sketches that a move took along.
Project reopened(const Project& p, bool older = false,
                 const std::function<void(std::string&)>& change = {}) {
    ProjectHistory h;
    h.present = true;
    std::map<int, TopoDS_Shape> cur;
    for (int id : p.doc->getAllBodyIds()) cur[id] = p.doc->getBody(id);
    h.steps.resize(p.hist->currentStep() + 1);
    for (int i = p.hist->currentStep(); i >= 0; --i) {
        const Operation* op = p.hist->getStep(i);
        ProjectHistoryStep& st = h.steps[i];
        st.typeId = op->typeId();
        st.name = op->name();
        st.description = op->description();
        st.enabled = op->isEnabled();
        const auto* edit = dynamic_cast<const SketchEditOp*>(op);
        st.params = edit ? edit->serializeWithDocument(*p.doc) : op->settingsForFile();
        if (older)
            for (const char* key : {";ride=", ";cut="})
                if (const size_t at = st.params.find(key); at != std::string::npos)
                    st.params.erase(at, st.params.find(';', at + 1) - at);
        if (change) change(st.params);
        const OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) {
            st.changed.push_back({id, cur[id]});
            cur[id] = before;
        }
        for (int id : d.created) { st.changed.push_back({id, cur[id]}); cur.erase(id); }
    }
    for (const auto& [id, s] : cur) h.initialState.push_back({id, s});

    const std::string path = mzrtest::tmpPath("mtz_moved_sketch.mzr");
    Project out;
    ProjectHistory in;
    EXPECT_TRUE(ProjectIO::save(path, *p.doc, &h).success);
    EXPECT_TRUE(ProjectIO::load(path, *out.doc, &in).success);
    std::remove(path.c_str());

    std::map<int, TopoDS_Shape> run;
    for (const auto& [id, s] : in.initialState) run[id] = s;
    SketchesAtStep sketches(in.steps, *out.doc);
    for (size_t i = 0; i < in.steps.size(); ++i) {
        const auto& st = in.steps[i];
        const Operation::ReloadState state = reloadStateOf(st, run);
        for (const auto& [id, s] : st.changed) run[id] = s;
        std::unique_ptr<Operation> op;
        if (st.typeId == "sketchedit") {
            op = ProjectIO::rehydrateSketchEditOp(st.params, *out.doc);
        } else {
            sketches.at(i);
            op = OperationFactory::create(st.typeId);
            if (!op->deserializeParams(st.params) || !op->rehydrateFromReload(state, *out.doc))
                op.reset();
            else
                sketches.completeMove(i, *op);
            sketches.at(in.steps.size());
        }
        EXPECT_TRUE(op) << st.typeId << " came back frozen";
        if (!op) break;
        op->setEnabled(st.enabled);
        out.hist->pushExecuted(std::move(op), *out.doc);
    }
    return out;
}

void expectSame(const Project& open, const Project& opened, const std::string& what,
                bool links = true) {
    ASSERT_EQ(open.doc->getAllBodyIds(), opened.doc->getAllBodyIds()) << what;
    for (int id : open.doc->getAllBodyIds()) {
        GProp_GProps a, b;
        BRepGProp::VolumeProperties(open.doc->getBody(id), a);
        BRepGProp::VolumeProperties(opened.doc->getBody(id), b);
        EXPECT_NEAR(a.Mass(), b.Mass(), 1e-3) << what << ", body " << id;
        EXPECT_LT(a.CentreOfMass().Distance(b.CentreOfMass()), 1e-4) << what << ", body " << id;
        Bnd_Box ba, bb;
        BRepBndLib::AddOptimal(open.doc->getBody(id), ba, Standard_False, Standard_False);
        BRepBndLib::AddOptimal(opened.doc->getBody(id), bb, Standard_False, Standard_False);
        EXPECT_LT(ba.CornerMin().Distance(bb.CornerMin()), 1e-4) << what << ", body " << id;
        EXPECT_LT(ba.CornerMax().Distance(bb.CornerMax()), 1e-4) << what << ", body " << id;
    }
    for (int id : open.doc->getAllSketchIds()) {
        const auto a = open.doc->getSketch(id), b = opened.doc->getSketch(id);
        EXPECT_LT(a->getPlane().Location().Distance(b->getPlane().Location()), 1e-6)
            << what << ", place of sketch " << id;
        EXPECT_EQ(a->getPoints().size(), b->getPoints().size()) << what << ", sketch " << id;
        if (links)
            EXPECT_EQ(a->isDetachedFromBody(), b->isDetachedFromBody()) << what << ", link of " << id;
    }
}

using Do = std::function<bool(Project&)>;
void doInBoth(const std::function<void(Project&)>& build, const std::string& what, const Do& act,
              bool older = false) {
    Project open, saved;
    build(open);
    build(saved);
    if (testing::Test::HasFatalFailure()) return;
    Project opened = reopened(saved, older);
    expectSame(open, opened, "just opened", !older);
    EXPECT_TRUE(act(open)) << what << " (open all along)";
    EXPECT_TRUE(act(opened)) << what << " (opened again)";
    expectSame(open, opened, what, !older);
}

bool undo(Project& p, int times) {
    bool ok = true;
    for (int i = 0; i < times; ++i) ok = p.hist->undo(*p.doc) && ok;
    return ok;
}
bool redo(Project& p, int times) {
    bool ok = true;
    for (int i = 0; i < times; ++i) ok = p.hist->redo(*p.doc) && ok;
    return ok;
}
bool distance(Project& p, int step, double d) {
    auto* e = p.step<ExtrudeOp>(step);
    if (!e) return false;
    e->setDistance(d);
    return p.hist->editStep(step, *p.doc, true);
}

// A block, a pocket from a sketch on its top, a draft; then the block is moved and takes
// the sketch of the pocket along. Steps 0..3.
enum class Cut { Pocket, PushPull, Engraving };
void movedBlock(Project& p, bool several, bool turned = false, bool takesSketch = true, int times = 1,
                Cut cut = Cut::Pocket, double right = 16) {
    auto block = std::make_unique<ExtrudeOp>();
    const int base = p.doc->addSketch(rectangle(0, 0, 40, 30, 0));
    block->setSketchSource(base);
    block->setDistance(20);
    ASSERT_TRUE(block->rebuildProfileFromSketch(*p.doc));
    ASSERT_TRUE(p.push(std::move(block)));
    const int body = p.body();

    auto drawn = rectangle(6, 6, right, 14, 20);
    drawn->setSourceBody(body);
    const int pocketSketch = p.doc->addSketch(drawn);
    if (cut == Cut::Pocket) {
        auto pocket = std::make_unique<ExtrudeOp>();
        pocket->setSketchSource(pocketSketch);
        pocket->setDistance(-4);
        pocket->setMode(ExtrudeMode::Subtract);
        pocket->setTargetBody(body);
        ASSERT_TRUE(pocket->rebuildProfileFromSketch(*p.doc));
        ASSERT_TRUE(p.push(std::move(pocket)));
    } else if (cut == Cut::PushPull) {
        auto pocket = std::make_unique<PushPullOp>();
        PushPullOp::Target t;
        t.sourceBodyId = body;
        t.profile = drawn->buildRegions().at(0).face;
        pocket->setTargets({t});
        pocket->setSketchSource(0, pocketSketch, 0);
        pocket->setDistance(-4);
        ASSERT_TRUE(p.push(std::move(pocket)));
    } else {
        auto pocket = std::make_unique<ProjectSketchOp>();
        pocket->setBody(body);
        pocket->setTargetFace(faceTowards(p.doc->getBody(body), gp_Dir(0, 0, 1)));
        pocket->setSketchId(pocketSketch);
        pocket->setDepth(4);
        ASSERT_TRUE(p.push(std::move(pocket)));
    }

    auto draft = std::make_unique<TaperOp>();
    draft->setBody(body);
    draft->setAngleDeg(5);
    draft->addFace(faceTowards(p.doc->getBody(body), gp_Dir(1, 0, 0)));
    draft->setDirection(0, 0, 1);
    draft->setNeutralPoint(0, 0, 0);
    ASSERT_TRUE(p.push(std::move(draft)));

    gp_Trsf t;
    if (turned) t.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), M_PI / 2);
    else t.SetTranslation(gp_Vec(100, 7, 0));
    for (int i = 0; i < times; ++i) if (several) {
        auto move = std::make_unique<BatchTransformOp>();
        move->setBodies({body});
        move->setTransform(gp_GTrsf(t));
        if (takesSketch) move->addFollowSketch(pocketSketch);
        ASSERT_TRUE(p.push(std::move(move)));
    } else {
        auto move = std::make_unique<TransformOp>();
        move->setBodyId(body);
        if (turned) { move->setType(TransformType::Rotate); move->setRotation(1, 0, 0, 90); }
        else { move->setType(TransformType::Translate); move->setTranslation(100, 7, 0); }
        if (takesSketch) move->addFollowSketch(pocketSketch);
        move->addDetachSketch(base);
        ASSERT_TRUE(p.push(std::move(move)));
    }
}

} // namespace

TEST(MovedSketch, APocketStaysInTheBodyThatWasMoved) {
    for (bool several : {false, true})
        for (bool turned : {false, true}) {
            SCOPED_TRACE(std::string(several ? "several bodies" : "one body") +
                         (turned ? ", turned" : ", moved"));
            const auto build = [&](Project& p) { movedBlock(p, several, turned); };
            doInBoth(build, "undo the move", [](Project& p) { return undo(p, 1); });
            doInBoth(build, "undo and redo the move",
                     [](Project& p) { return undo(p, 1) && redo(p, 1); });
            doInBoth(build, "the pocket deeper", [](Project& p) { return distance(p, 1, -8); });
            doInBoth(build, "the block higher", [](Project& p) { return distance(p, 0, 22); });
            doInBoth(build, "undo all, redo all",
                     [](Project& p) { return undo(p, 4) && redo(p, 4); });
            doInBoth(build, "the move off and on", [](Project& p) {
                p.hist->setStepEnabled(3, false, *p.doc);
                return p.hist->setStepEnabled(3, true, *p.doc);
            });
        }
}

TEST(MovedSketch, AnOlderFileShowsWhichSketchRodeAlong) {
    for (bool several : {false, true})
        for (bool turned : {false, true})
            for (bool took : {true, false})
                for (int times : {1, 2}) {
                    SCOPED_TRACE(std::string(several ? "several bodies" : "one body") +
                                 (turned ? ", turned " : ", moved ") + std::to_string(times) +
                                 (took ? " x with the sketch" : " x without the sketch"));
                    const auto build = [&](Project& p) { movedBlock(p, several, turned, took, times); };
                    doInBoth(build, "undo the moves", [&](Project& p) { return undo(p, times); }, true);
                    doInBoth(build, "the pocket deeper", [](Project& p) { return distance(p, 1, -8); }, true);
                    doInBoth(build, "undo all, redo all",
                             [&](Project& p) { return undo(p, 3 + times) && redo(p, 3 + times); }, true);
                }
    // Once opened, the next save says it.
    Project open, saved;
    movedBlock(open, false);
    movedBlock(saved, false);
    Project once = reopened(saved, true);
    EXPECT_NE(once.hist->getStep(3)->serializeParams().find(";ride="), std::string::npos);
    Project twice = reopened(once);
    ASSERT_TRUE(distance(open, 1, -8) && distance(twice, 1, -8));
    expectSame(open, twice, "the pocket deeper after two reopens", false);
}

// The pocket's own sketch is changed after the move, the way the app does it: the steps
// built from the sketch read it again and the history runs again from the first of them.
bool widenPocket(Project& p, double right) {
    int id = -1;
    for (int s : p.doc->getAllSketchIds()) if (p.doc->getSketch(s)->getSourceBody() >= 0) id = s;
    auto live = p.doc->getSketch(id);
    auto before = std::make_shared<Sketch>(*live);
    for (const SketchPoint& at : std::vector<SketchPoint>(before->getPoints()))
        if (at.pos.x > 10) live->movePoint(at.id, {static_cast<float>(right), at.pos.y});
    auto edit = std::make_unique<SketchEditOp>(live, before, std::make_shared<Sketch>(*live));
    edit->setSketchId(id);
    if (!p.push(std::move(edit))) return false;
    const int first = rederiveSketchDrivenOps(*p.hist, *p.doc, id);
    if (first < 0) return false;
    pinSketchesForReplay(*p.hist, *p.doc, {id}, first);
    const bool ok = p.hist->editStep(first, *p.doc, true);
    p.doc->clearCascadeSketchOverrides();
    return ok;
}

TEST(MovedSketch, ThePocketFollowsItsSketchAfterTheMove) {
    for (Cut cut : {Cut::Pocket, Cut::PushPull, Cut::Engraving})
        for (bool several : {false, true})
            for (bool turned : {false, true})
                for (int times : {0, 1, 2}) {
                    SCOPED_TRACE(std::string(cut == Cut::Pocket ? "pocket" : cut == Cut::PushPull ? "push/pull" : "engraving") +
                                 (several ? ", several bodies" : ", one body") +
                                 (turned ? ", turned " : ", moved ") + std::to_string(times) + " x");
                    const auto build = [&](Project& p) { movedBlock(p, several, turned, true, times, cut); };
                    Project open, saved, wide;
                    build(open);
                    build(saved);
                    movedBlock(wide, several, turned, true, times, cut, 20);   // drawn so from the start
                    ASSERT_FALSE(HasFatalFailure());
                    ASSERT_TRUE(widenPocket(open, 20)) << "the change is refused";
                    expectSame(wide, open, "changed, open all along");
                    Project opened = reopened(saved);
                    ASSERT_TRUE(widenPocket(opened, 20)) << "the change is refused after a reopen";
                    expectSame(wide, opened, "changed after a reopen");
                    // Saved after the change, and a value of an early step changed then.
                    Project later = reopened(open);
                    ASSERT_TRUE(distance(wide, 0, 22) && distance(later, 0, 22));
                    expectSame(wide, later, "saved after the change, then the block higher");
                    ASSERT_TRUE(undo(later, 1 + times));
                    ASSERT_TRUE(redo(later, 1 + times));
                    expectSame(wide, later, "undo and redo of the moves");
                }
}

TEST(MovedSketch, ItIsStillKnownAfterASecondSave) {
    Project open, saved;
    movedBlock(open, false);
    movedBlock(saved, false);
    ASSERT_FALSE(HasFatalFailure());
    Project once = reopened(saved);
    Project twice = reopened(once);
    ASSERT_TRUE(distance(open, 1, -8));
    ASSERT_TRUE(distance(twice, 1, -8));
    expectSame(open, twice, "the pocket deeper after two reopens");
}

// The sketch moved without the body, with the link cut: from files of 1.8.0 and before.
// Its later edits are none of the body's business either.
TEST(MovedSketch, ABodyStaysWhenItsSketchWasMovedAway) {
    struct Kind { const char* name; std::function<void(Project&, int)> make; Do change; };
    const std::vector<Kind> kinds = {
        {"extrude", [](Project& p, int id) {
             auto e = std::make_unique<ExtrudeOp>();
             e->setSketchSource(id);
             e->setDistance(5);
             ASSERT_TRUE(e->rebuildProfileFromSketch(*p.doc));
             ASSERT_TRUE(p.push(std::move(e)));
         }, [](Project& p) { return distance(p, 0, 9); }},
        {"lathe", [](Project& p, int id) {
             auto r = std::make_unique<RevolveOp>();
             r->setProfile(RevolveOp::profileFromSketch(*p.doc->getSketch(id)));
             r->setSketchSource(id);
             r->setAxis(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)));
             r->setAngle(180);
             ASSERT_TRUE(p.push(std::move(r)));
         }, [](Project& p) {
             p.step<RevolveOp>(0)->setAngle(90);
             return p.hist->editStep(0, *p.doc, true);
         }},
        {"push/pull", [](Project& p, int id) {
             auto e = std::make_unique<PushPullOp>();
             PushPullOp::Target t;
             t.profile = p.doc->getSketch(id)->buildRegions().at(0).face;
             e->setTargets({t});
             e->setSketchSource(0, id, 0);
             e->setDistance(6);
             ASSERT_TRUE(p.push(std::move(e)));
         }, [](Project& p) {
             p.step<PushPullOp>(0)->setDistance(3);
             return p.hist->editStep(0, *p.doc, true);
         }},
        {"loft", [](Project& p, int id) {
             auto l = std::make_unique<LoftOp>();
             const int top = p.doc->addSketch(rectangle(4, 4, 10, 8, 12));
             for (int s : {id, top}) {
                 std::vector<TopoDS_Wire> holes;
                 bool closed = false;
                 const auto w = LoftOp::sectionFromSketch(p.doc->getSketch(s).get(), holes, &closed);
                 ASSERT_TRUE(closed);
                 l->addProfile(w, holes, s, false);
             }
             l->setSolid(true);
             l->setRuled(true);
             ASSERT_TRUE(p.push(std::move(l)));
         }, [](Project& p) { return p.hist->editStep(0, *p.doc, true); }},
    };
    for (const Kind& k : kinds)
        for (const gp_Vec& way : {gp_Vec(20, 15, 0), gp_Vec(0, 0, 25)})
            for (bool edited : {false, true}) {
                SCOPED_TRACE(std::string(k.name) + (way.Z() > 0 ? ", moved up" : ", moved in its plane") +
                             (edited ? ", then changed" : ""));
                const auto build = [&](Project& p) {
                    const int id = p.doc->addSketch(rectangle(2, 2, 12, 10, 0));
                    k.make(p, id);
                    auto move = std::make_unique<SketchTransformOp>();
                    move->setSketch(id);
                    gp_Trsf t;
                    t.SetTranslation(way);
                    move->setTransform(t);
                    move->setDetachTarget(1);
                    ASSERT_TRUE(p.push(std::move(move)));
                    if (!edited) return;
                    auto live = p.doc->getSketch(id);
                    auto before = std::make_shared<Sketch>(*live);
                    live->movePoint(live->getPoints().at(0).id, {-3, -3});
                    auto edit = std::make_unique<SketchEditOp>(live, before, std::make_shared<Sketch>(*live));
                    edit->setSketchId(id);
                    ASSERT_TRUE(p.push(std::move(edit)));
                };
                const int after = edited ? 2 : 1;
                doInBoth(build, "undo and redo", [&](Project& p) {
                    return undo(p, after + 1) && redo(p, after + 1);
                });
                doInBoth(build, "a change of the step", k.change);
            }
}

// Betas of 1.8.0 could write the plane of an empty sketch as the old place of a moved one.
TEST(MovedSketch, AMissingOldPlaneIsWorkedOutFromTheMove) {
    const auto build = [](Project& p) {
        const int id = p.doc->addSketch(rectangle(2, 2, 12, 10, 7));
        auto e = std::make_unique<ExtrudeOp>();
        e->setSketchSource(id);
        e->setDistance(5);
        ASSERT_TRUE(e->rebuildProfileFromSketch(*p.doc));
        ASSERT_TRUE(p.push(std::move(e)));
        auto move = std::make_unique<SketchTransformOp>();
        move->setSketch(id);
        gp_Trsf t;
        t.SetTranslation(gp_Vec(0, 3, -0.5));
        move->setTransform(t);
        move->setDetachTarget(1);
        ASSERT_TRUE(p.push(std::move(move)));
    };
    Project open, saved;
    build(open);
    build(saved);
    ASSERT_FALSE(HasFatalFailure());
    saved.step<SketchTransformOp>(1)->setPlaneBefore(gp_Pln());
    Project opened = reopened(saved);
    for (Project* p : {&open, &opened}) ASSERT_TRUE(undo(*p, 2) && redo(*p, 2));
    expectSame(open, opened, "undo and redo");
    ASSERT_TRUE(distance(open, 0, 9) && distance(opened, 0, 9));
    expectSame(open, opened, "the body higher");
}

// A file can hold the bodies of the early steps where a later move had put them (1.5 did not
// say which bodies a move of several changed). Then the sketch of now is the right one.
TEST(MovedSketch, TheBodiesInTheFileCountForMore) {
    Project p;
    const int id = p.doc->addSketch(rectangle(2, 2, 12, 10, 0));
    auto e = std::make_unique<ExtrudeOp>();
    e->setSketchSource(id);
    e->setDistance(5);
    ASSERT_TRUE(e->rebuildProfileFromSketch(*p.doc));
    ASSERT_TRUE(p.push(std::move(e)));
    ProjectHistoryStep built, moved;
    built.typeId = "extrude";
    built.params = p.hist->getStep(0)->serializeParams();
    auto move = std::make_unique<SketchTransformOp>();
    move->setSketch(id);
    gp_Trsf t;
    t.SetTranslation(gp_Vec(50, 0, 0));
    move->setTransform(t);
    move->setDetachTarget(1);
    ASSERT_TRUE(p.push(std::move(move)));
    moved.typeId = "sketchtransform";
    moved.params = p.hist->getStep(1)->serializeParams();
    const auto placeAtFirstStep = [&](const gp_Vec& bodyMoved) {
        gp_Trsf b;
        b.SetTranslation(bodyMoved);
        built.changed = {{p.body(), p.doc->getBody(p.body()).Moved(TopLoc_Location(b))}};
        SketchesAtStep sketches({built, moved}, *p.doc);
        sketches.at(0);
        return p.doc->getSketch(id)->getPlane().Location().X();
    };
    EXPECT_NEAR(placeAtFirstStep(gp_Vec(0, 0, 0)), 0, 1e-9);
    EXPECT_NEAR(placeAtFirstStep(gp_Vec(50, 0, 0)), 50, 1e-9);
    EXPECT_NEAR(p.doc->getSketch(id)->getPlane().Location().X(), 50, 1e-9) << "put back";
}

// A turn of several bodies comes from the file as twelve numbers. It is still a turn, not a
// change of shape that needs every surface as a B-spline.
TEST(MovedSketch, ACylinderTurnedWithOthersStaysACylinder) {
    Project p;
    auto s = std::make_shared<Sketch>();
    s->addCircle(s->addPoint({10, 5}), 4.0f);
    auto e = std::make_unique<ExtrudeOp>();
    e->setSketchSource(p.doc->addSketch(s));
    e->setDistance(12);
    ASSERT_TRUE(e->rebuildProfileFromSketch(*p.doc));
    ASSERT_TRUE(p.push(std::move(e)));
    auto turn = std::make_unique<BatchTransformOp>();
    turn->setBodies({p.body()});
    gp_Trsf t;
    t.SetRotation(gp_Ax1(gp_Pnt(1, 2, 3), gp_Dir(1, 2, 0.5)), 0.7);
    turn->setTransform(gp_GTrsf(t));
    ASSERT_TRUE(p.push(std::move(turn)));
    Project opened = reopened(p);
    ASSERT_TRUE(undo(opened, 1) && redo(opened, 1));
    expectSame(p, opened, "undo and redo the turn");
    int round = 0;
    for (TopExp_Explorer f(opened.doc->getBody(opened.body()), TopAbs_FACE); f.More(); f.Next())
        round += BRepAdaptor_Surface(TopoDS::Face(f.Current())).GetType() == GeomAbs_Cylinder;
    EXPECT_EQ(round, 1);
}

// Damaged lists are cut short, never thrown at.
TEST(MovedSketch, DamagedPlanesInTheFile) {
    EXPECT_TRUE(parseSketchPlanes("").empty());
    EXPECT_TRUE(parseSketchPlanes("3 1 2 3").empty());
    EXPECT_TRUE(parseSketchPlanes("3 0 0 0 0 0 0 1 0 0").empty());
    EXPECT_TRUE(parseSketchPlanes("3 0 0 0 0 0 1 0 0 1").empty());
    EXPECT_EQ(parseSketchPlanes("3 0 0 0 0 0 1 1 0 0 4 x").size(), 1u);
}

// ---- A hole that is moved in its sketch after a reopen -------------------------------
// An extrude knows its contour by points inside it. A hole moved by more than its radius
// left them behind, and the outline saved in the file was used instead: the sketch showed
// the hole at the new place, the body had it at the old one. In a project that was not
// closed in between it went right.
namespace {

// A plate with three circles on it. The step cuts the first one, or all of them.
Project plateWithHoles(bool all, int& sketch) {
    Project p;
    auto plate = std::make_unique<ExtrudeOp>();
    plate->setSketchSource(p.doc->addSketch(rectangle(0, 0, 60, 40, 0)));
    plate->setDistance(10);
    EXPECT_TRUE(plate->rebuildProfileFromSketch(*p.doc));
    EXPECT_TRUE(p.push(std::move(plate)));
    auto circles = std::make_shared<Sketch>();
    circles->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    for (float x : {15.0f, 30.0f, 45.0f}) circles->addCircle(circles->addPoint({x, 20}), 2.5f);
    circles->setSourceBody(p.body());
    sketch = p.doc->addSketch(circles);
    auto cut = std::make_unique<ExtrudeOp>();
    cut->setSketchSource(sketch);
    cut->setDistance(-20);
    cut->setMode(ExtrudeMode::Subtract);
    cut->setTargetBody(p.body());
    if (all) {
        EXPECT_TRUE(cut->rebuildProfileFromSketch(*p.doc));
    } else {
        for (const auto& region : circles->buildRegions())
            if (glm::length(region.representativePoint - glm::vec2(15, 20)) < 2.5f)
                cut->setProfile(region.face);
        cut->setSketchScope(SketchScope::Contours);
    }
    EXPECT_TRUE(p.push(std::move(cut)));
    return p;
}

// Moves the first circle in the sketch, as a drag in the sketch does, and lets the body follow.
bool moveFirstHole(Project& p, int sketch, float dx, float dy, bool theOthersToo = false) {
    const auto live = p.doc->getSketch(sketch);
    const auto before = std::make_shared<Sketch>(*live);
    for (const auto& point : before->getPoints()) {
        live->movePoint(point.id, {point.pos.x + dx, point.pos.y + dy});
        if (!theOthersToo) break;
    }
    auto edit = std::make_unique<SketchEditOp>(live, before, std::make_shared<Sketch>(*live));
    edit->setSketchId(sketch);
    if (!p.push(std::move(edit))) return false;
    const int first = rederiveSketchDrivenOps(*p.hist, *p.doc, sketch);
    if (first < 0) return false;
    pinSketchesForReplay(*p.hist, *p.doc, {sketch}, first);
    const bool ok = p.hist->editStep(first, *p.doc, true);
    p.doc->clearCascadeSketchOverrides();
    return ok;
}

std::string holes(const Project& p) {
    std::vector<std::string> at;
    for (TopExp_Explorer e(p.doc->getBody(p.body()), TopAbs_FACE); e.More(); e.Next()) {
        const BRepAdaptor_Surface face(TopoDS::Face(e.Current()));
        if (face.GetType() != GeomAbs_Cylinder) continue;
        const gp_Pnt c = face.Cylinder().Location();
        char text[40];
        std::snprintf(text, sizeof(text), "(%.2f, %.2f)", c.X(), c.Y());
        at.push_back(text);
    }
    std::sort(at.begin(), at.end());
    std::string out;
    for (const std::string& s : at) out += s;
    return out;
}

} // namespace

TEST(MovedHoleReopen, TheHoleGoesWhereTheSketchHasIt) {
    for (bool all : {false, true}) {
        const std::string rest = all ? "(30.00, 20.00)(45.00, 20.00)" : "";
        for (float step : {1.0f, 2.5f, 8.0f}) {
            SCOPED_TRACE(std::string(all ? "all" : "one") + " of the circles, " +
                         std::to_string(step) + " mm");
            int sketch = -1;
            const Project saved = plateWithHoles(all, sketch);
            Project p = reopened(saved);
            char want[80];
            for (int i = 1; i <= 3; ++i) {
                ASSERT_TRUE(moveFirstHole(p, sketch, 0, step / (i == 2 ? -2 : 1)));
                const float y = 20 + step * (i == 1 ? 1.0f : i == 2 ? 0.5f : 1.5f);
                std::snprintf(want, sizeof(want), "(15.00, %.2f)", y);
                EXPECT_EQ(holes(p), want + rest) << "change " << i;
                if (i != 2) p = reopened(p);
                EXPECT_EQ(holes(p), want + rest) << "reopened after change " << i;
            }
            ASSERT_TRUE(p.hist->editStep(0, *p.doc, true));
            EXPECT_EQ(holes(p), want + rest) << "Apply Changes on the plate";
        }
    }
}

// 1.8.0 let the hole follow as long as the project was open, and then wrote the points of the
// first place next to the outline of the last one.
TEST(MovedHoleReopen, AlsoFromAFileWithPointsOfAnEarlierPlace) {
    int sketch = -1;
    Project p = plateWithHoles(false, sketch);
    auto points = [](const std::string& text) {
        const size_t from = text.find(";regions=");
        return text.substr(from, text.find(';', from + 1) - from);
    };
    const std::string first = points(p.step<ExtrudeOp>(1)->serializeParams());
    ASSERT_TRUE(moveFirstHole(p, sketch, 0, 8));
    const std::string now = points(p.step<ExtrudeOp>(1)->serializeParams());
    ASSERT_NE(first, now) << "the points follow the hole";
    Project old = reopened(p, false, [&](std::string& params) {
        if (const size_t at = params.find(now); at != std::string::npos) params.replace(at, now.size(), first);
    });
    EXPECT_EQ(holes(old), "(15.00, 28.00)");
    ASSERT_TRUE(moveFirstHole(old, sketch, 9, 0));
    EXPECT_EQ(holes(old), "(24.00, 28.00)");
}

// The circles that were left out move as well, and are not taken for new ones. Files from
// before 1.8.0 do not say whether an extrude was made from picked contours; one drawn later
// is added to it then.
// A text is engraved, the sketch is cleared and used for something else, and that is engraved
// as well. After a reopen the first engraving took the drawing of the second one, as soon as
// #310: a bar joined to a block, a chamfer on one of its edges. The bodies in the file list
// their edges in another order than the ones made again, so after a reopen the chamfer went to
// a neighbouring edge when the bar was made longer. Every edge of the part, and a fillet on
// every third.
TEST(ReopenedEdges, AChamferStaysWhenAnEarlierStepChangesItsSize) {
    int tried = 0;
    for (const bool round : {false, true})
        for (int edge = 1; edge <= 40; edge += round ? 3 : 1) {
            bool made = false;
            const auto build = [&](Project& p) {
                made = false;
                auto block = std::make_unique<ExtrudeOp>();
                block->setSketchSource(p.doc->addSketch(rectangle(0, 30, 10, 50, 0)));
                block->setDistance(25);
                block->setDirection(ExtrudeDirection::Symmetric);
                ASSERT_TRUE(block->rebuildProfileFromSketch(*p.doc));
                ASSERT_TRUE(p.push(std::move(block)));
                auto bar = std::make_unique<ExtrudeOp>();
                bar->setSketchSource(p.doc->addSketch(rectangle(3, 48, 18, 53, 2)));
                bar->setDistance(14);
                bar->setMode(ExtrudeMode::Union);
                bar->setTargetBody(p.body());
                ASSERT_TRUE(bar->rebuildProfileFromSketch(*p.doc));
                ASSERT_TRUE(p.push(std::move(bar)));
                TopTools_IndexedMapOfShape edges;
                TopExp::MapShapes(p.doc->getBody(p.body()), TopAbs_EDGE, edges);
                if (edge > edges.Extent()) return;
                if (round) {
                    auto op = std::make_unique<FilletOp>();
                    op->setBody(p.body());
                    op->setEdges({TopoDS::Edge(edges(edge))});
                    op->setRadius(1);
                    made = p.push(std::move(op));
                } else {
                    auto op = std::make_unique<ChamferOp>();
                    op->setBody(p.body());
                    op->setEdges({TopoDS::Edge(edges(edge))});
                    op->setDistance(1);
                    made = p.push(std::move(op));
                }
            };
            Project probe;
            build(probe);
            if (!made) continue;
            ++tried;
            SCOPED_TRACE(std::string(round ? "fillet" : "chamfer") + " on edge " + std::to_string(edge));
            doInBoth(build, "the bar longer", [](Project& p) { return distance(p, 1, 18); });
        }
    EXPECT_GE(tried, 35);
}

// anything before it changed.
TEST(MovedSketch, AnEngravingKeepsTheDrawingItWasMadeFrom) {
    const auto stamp = [](Project& p, int sketch, double depth) {
        auto op = std::make_unique<ProjectSketchOp>();
        op->setBody(p.doc->getAllBodyIds().front());
        op->setTargetFace(faceTowards(p.doc->getBody(p.doc->getAllBodyIds().front()), gp_Dir(0, 0, 1)));
        op->setSketchId(sketch);
        op->setDepth(depth);
        ASSERT_TRUE(p.push(std::move(op)));
    };
    for (const bool again : {true, false}) {
        SCOPED_TRACE(again ? "engraved again" : "only drawn");
        const auto build = [&](Project& p) {
            const int base = p.doc->addSketch(rectangle(0, 0, 40, 30, 0));
            auto block = std::make_unique<ExtrudeOp>();
            block->setSketchSource(base);
            block->setDistance(20);
            ASSERT_TRUE(block->rebuildProfileFromSketch(*p.doc));
            ASSERT_TRUE(p.push(std::move(block)));

            const auto drawing = rectangle(5, 5, 12, 9, 40);
            const int sketch = p.doc->addSketch(drawing);
            stamp(p, sketch, 1);

            const auto before = std::make_shared<Sketch>(*drawing);
            *drawing = *rectangle(22, 14, 34, 25, 40);
            auto edit = std::make_unique<SketchEditOp>(drawing, before, std::make_shared<Sketch>(*drawing));
            edit->setSketchId(sketch);
            ASSERT_TRUE(p.push(std::move(edit)));
            if (again) stamp(p, sketch, 2);
        };
        doInBoth(build, "the block higher", [](Project& p) { return distance(p, 0, 22); });
        doInBoth(build, "the first one deeper", [](Project& p) {
            auto* op = p.step<ProjectSketchOp>(1);
            op->setDepth(3);
            return p.hist->editStep(1, *p.doc, true);
        });
        doInBoth(build, "the first one off and on", [](Project& p) {
            p.hist->setStepEnabled(1, false, *p.doc);
            return p.hist->setStepEnabled(1, true, *p.doc);
        });
    }
}

TEST(MovedHoleReopen, TheCirclesLeftOutStayLeftOut) {
    int sketch = -1;
    const Project saved = plateWithHoles(false, sketch);
    Project p = reopened(saved, false, [](std::string& params) {
        const size_t at = params.find(";scope=1");
        if (at == std::string::npos) return;
        params.erase(at, params.find(";known=") - at);   // and the signatures behind it
    });
    float y = 20;
    for (float step : {8.0f, -8.0f, 3.0f, 9.0f, -12.0f}) {
        y += step;
        ASSERT_TRUE(moveFirstHole(p, sketch, 0, step, true));
        char want[40];
        std::snprintf(want, sizeof(want), "(15.00, %.2f)", y);
        EXPECT_EQ(holes(p), want) << "all circles moved by " << step;
    }
    // A circle that is drawn now does count as new.
    const auto live = p.doc->getSketch(sketch);
    const auto before = std::make_shared<Sketch>(*live);
    live->addCircle(live->addPoint({52, 8}), 2);
    auto edit = std::make_unique<SketchEditOp>(live, before, std::make_shared<Sketch>(*live));
    edit->setSketchId(sketch);
    ASSERT_TRUE(p.push(std::move(edit)));
    ASSERT_TRUE(moveFirstHole(p, sketch, 0, 7, true));
    EXPECT_EQ(holes(p), "(15.00, 27.00)(52.00, 15.00)");
}
