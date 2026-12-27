#include "Hunt.h"

#include "core/SketchCascadeTarget.h"
#include "io/ProjectIO.h"
#include "io/SketchesAtStep.h"
#include "modeling/BatchTransformOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/ReplayOp.h"
#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"
#include "modeling/SketchTransformOp.h"
#include "modeling/SubShapeIndex.h"
#include "modeling/TransformOp.h"

#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <gp_Ax1.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Quaternion.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

using namespace materializr;

namespace hunt {

std::vector<int> World::bodies() const {
    std::vector<int> ids = doc->getAllBodyIds();
    std::sort(ids.begin(), ids.end());
    return ids;
}

// The same as Application::sketchBodyLinks().
std::map<int, std::set<int>> World::links() const {
    std::map<int, std::set<int>> out;
    for (int i = 0; i < applied(); ++i) {
        const Operation* op = hist->getStep(i);
        if (!op->isEnabled()) continue;
        const std::set<int> sources = opSourceSketches(op);
        if (sources.empty()) continue;
        const OperationDiff diff = op->captureDiff();
        for (int sketch : sources) {
            for (int body : diff.created) out[sketch].insert(body);
            for (const auto& [body, before] : diff.modifiedBefore) out[sketch].insert(body);
        }
    }
    return out;
}

// ---- Looks ----------------------------------------------------------------------------

Look look(const World& w) {
    Look out;
    for (int id : w.bodies()) {
        BodyLook b;
        b.id = id;
        const TopoDS_Shape shape = w.doc->getBody(id);
        GProp_GProps mass;
        BRepGProp::VolumeProperties(shape, mass);
        b.volume = mass.Mass();
        const gp_Pnt c = mass.CentreOfMass();
        b.centre[0] = c.X(); b.centre[1] = c.Y(); b.centre[2] = c.Z();
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(shape, TopAbs_FACE, faces);
        b.faces = faces.Extent();
        Bnd_Box box;
        BRepBndLib::AddOptimal(shape, box, Standard_False, Standard_False);
        if (!box.IsVoid()) box.Get(b.box[0], b.box[1], b.box[2], b.box[3], b.box[4], b.box[5]);
        const auto colour = w.doc->getBodyColor(id);
        const int folder = w.doc->getBodyFolder(id);
        char text[64];
        std::snprintf(text, sizeof(text), " colour %.2f %.2f %.2f%s", colour.x, colour.y, colour.z,
                      w.doc->isBodyVisible(id) ? "" : " hidden");
        b.label = "\"" + w.doc->getBodyName(id) + "\"" + text +
                  (folder < 0 ? "" : " in " + w.doc->getFolderName(folder));
        out.push_back(b);
    }
    return out;
}

// Room for the last digits: a body that is built again, or saved and opened, is not equal
// bit by bit.
static bool close(double a, double b) {
    return std::abs(a - b) <= 0.02 + 5e-5 * std::max(std::abs(a), std::abs(b));
}

static bool sameShape(const BodyLook& a, const BodyLook& b) {
    if (a.faces != b.faces || !close(a.volume, b.volume)) return false;
    for (int i = 0; i < 6; ++i)
        if (!close(a.box[i], b.box[i])) return false;
    return true;
}

bool same(const Look& a, const Look& b, Compare how) {
    if (a.size() != b.size()) return false;
    if (how == Compare::Everything) {
        for (size_t i = 0; i < a.size(); ++i)
            if (a[i].id != b[i].id || a[i].label != b[i].label || !sameShape(a[i], b[i]))
                return false;
        return true;
    }
    std::vector<bool> taken(b.size(), false);
    for (const BodyLook& x : a) {
        size_t i = 0;
        while (i < b.size() && (taken[i] || !sameShape(x, b[i]))) ++i;
        if (i == b.size()) return false;
        taken[i] = true;
    }
    return true;
}

std::string describe(const Look& all) {
    if (all.empty()) return "     no bodies\n";
    std::string out;
    for (const BodyLook& b : all) {
        char text[200];
        std::snprintf(text, sizeof(text),
                      "     b%d volume %.1f, %d faces, %.2f %.2f %.2f to %.2f %.2f %.2f, ", b.id,
                      b.volume, b.faces, b.box[0], b.box[1], b.box[2], b.box[3], b.box[4], b.box[5]);
        out += text + b.label + "\n";
    }
    return out;
}

bool allValid(const World& w) {
    for (int id : w.bodies())
        if (!BRepCheck_Analyzer(w.doc->getBody(id)).IsValid()) return false;
    return true;
}

// ---- Sketches and moves ----------------------------------------------------------------

// Application::cascadeFromSketchEdit() without what is for the window. The app goes on
// without a step that cannot follow; here that is a refusal, and nothing changes.
bool rebuildFromSketch(World& w, int sketch) {
    const auto live = w.doc->getSketch(sketch);
    if (!live || live->isDetachedFromBody()) return true;
    std::vector<int> group{sketch};
    for (int follower : hostedFollowerSketches(w.links(), *w.hist, *w.doc, sketch))
        group.push_back(follower);
    int first = -1;
    for (int id : group) {
        const int step = rederiveSketchDrivenOps(*w.hist, *w.doc, id);
        if (step >= 0 && (first < 0 || step < first)) first = step;
    }
    if (first < 0) return true;
    pinSketchesForReplay(*w.hist, *w.doc, group, first);
    const bool ok = w.hist->editStep(first, *w.doc, /*transactional=*/true);
    w.doc->clearCascadeSketchOverrides();
    return ok;
}

// Nothing to say when that is refused: between the two sketches of a sweep that was moved, it
// has to be. The next step puts it right.
static void followSketch(World& w, int step) {
    dispatchUndoRedoCascade(step, step < 0 ? nullptr : w.hist->getStep(step), *w.doc, -1,
                            [&w](int sketch) { rebuildFromSketch(w, sketch); });
}

bool undo(World& w) {
    if (!w.hist->undo(*w.doc)) return false;
    followSketch(w, w.hist->lastUndoneStep());
    return true;
}

bool redo(World& w) {
    if (!w.hist->redo(*w.doc)) return false;
    followSketch(w, w.hist->lastRedoneStep());
    return true;
}

static Answer editSketch(World& w, Dice& dice, std::string& what) {
    std::vector<int> used;
    for (const auto& [sketch, made] : w.links())
        if (w.doc->getSketch(sketch) && !w.doc->getSketch(sketch)->getPoints().empty())
            used.push_back(sketch);
    if (used.empty()) return Answer::Nothing;
    const int id = used[dice.below(static_cast<int>(used.size()))];
    const auto live = w.doc->getSketch(id);
    const auto before = std::make_shared<Sketch>(*live);
    const float by = 1.5f + dice.below(3) * (dice.maybe() ? 1.0f : 3.0f);
    const int how = dice.below(3);
    const char* change = "wider";
    if (how == 0 && !before->getCircles().empty()) {
        const auto& circle = before->getCircles().front();
        live->setCircleRadius(circle.id, circle.radius + 0.5 * by);
        change = "circle bigger";
    } else {
        float right = -1e9f;
        for (const auto& p : before->getPoints()) right = std::max(right, p.pos.x);
        for (const auto& p : before->getPoints())
            if (how == 1 || p.pos.x > right - 0.01f)
                live->movePoint(p.id, {p.pos.x + by, p.pos.y});
        if (how == 1) change = "moved";
    }
    char text[80];
    std::snprintf(text, sizeof(text), "change sketch %d (%s by %.1f)", id, change, by);
    what = text;
    auto edit = std::make_unique<SketchEditOp>(live, before, std::make_shared<Sketch>(*live));
    edit->setSketchId(id);
    if (!w.hist->pushOperation(std::move(edit), *w.doc)) return Answer::Refused;
    if (rebuildFromSketch(w, id)) return Answer::Done;
    w.hist->undo(*w.doc);
    w.hist->dropRedoTail();
    rebuildFromSketch(w, id);
    return Answer::Refused;
}

bool moveBody(World& w, int body, const gp_Trsf& motion, std::string& what) {
    const auto links = w.links();
    const BodyMovePlan plan = planBodyMove(links, *w.hist, *w.doc, {body});
    char text[120];
    if (!plan.drivers.empty()) {
        std::snprintf(text, sizeof(text), "%s body %d with its sketch %d", what.c_str(), body,
                      plan.drivers.front());
        what = text;
        std::set<int> taken;   // a sweep has two sketches, and what is on it goes along once
        for (int sketch : plan.drivers) {
            auto op = std::make_unique<SketchTransformOp>();
            op->setSketch(sketch);
            op->setTransform(motion);
            for (int follower : hostedFollowerSketches(links, *w.hist, *w.doc, sketch))
                if (taken.insert(follower).second) op->addFollower(follower);
            if (!w.hist->pushOperation(std::move(op), *w.doc)) return false;
        }
        for (int sketch : plan.drivers) {
            if (rebuildFromSketch(w, sketch)) continue;
            for (size_t i = 0; i < plan.drivers.size(); ++i) w.hist->undo(*w.doc);
            w.hist->dropRedoTail();
            for (int again : plan.drivers) rebuildFromSketch(w, again);
            return false;
        }
        return true;
    }
    std::snprintf(text, sizeof(text), "%s body %d as it stands, %d sketches along", what.c_str(),
                  body, static_cast<int>(plan.followers.size()));
    what = text;
    auto op = std::make_unique<BatchTransformOp>();
    op->setBodies({body});
    op->setTransform(gp_GTrsf(motion));
    op->setLabel("Move");
    op->setDescription("Move");
    for (int follower : plan.followers)
        if (w.doc->getSketch(follower)->getSourceBody() == body) op->addFollowSketch(follower);
    return w.hist->pushOperation(std::move(op), *w.doc);
}

// ---- Actions -----------------------------------------------------------------------------

std::vector<Action> partFor(unsigned seed, int actions) {
    Dice dice(seed);
    std::vector<Action> out;
    for (int i = 0; i < actions; ++i) {
        const auto kind = i < 2 ? Action::AddStep
            : dice.oneOf({Action::AddStep, Action::AddStep, Action::AddStep, Action::AddStep,
                          Action::AddStep, Action::ChangeValue, Action::ChangeValue,
                          Action::ChangeValue, Action::EditSketch, Action::EditSketch,
                          Action::EditSketch, Action::MoveBody, Action::MoveBody, Action::Reopen,
                          Action::Reopen});
        out.push_back({kind, dice.seed()});
    }
    return out;
}

static Answer addStep(World& w, Dice& dice, const Options& options, std::string& what) {
    const std::vector<int> bodies = w.bodies();
    const int body = bodies.empty() ? -1 : bodies[dice.below(static_cast<int>(bodies.size()))];
    std::vector<const StepKind*> possible;
    for (const StepKind& kind : stepKinds())
        if ((options.slow || !kind.slow) && (body >= 0 || !kind.needsBody)) possible.push_back(&kind);
    auto op = possible[dice.below(static_cast<int>(possible.size()))]->make(w, body, dice, what);
    if (!op) return Answer::Nothing;
    if (options.show) std::printf("   %s ...\n", what.c_str()), std::fflush(stdout);   // it may not come back
    return w.hist->pushOperation(std::move(op), *w.doc) ? Answer::Done : Answer::Refused;
}

static Answer changeValue(World& w, Dice& dice, std::string& what) {
    if (w.applied() == 0) return Answer::Nothing;
    const int i = dice.below(w.applied());
    Operation* op = w.step(i);
    const StepKind* kind = stepKind(op->typeId());
    if (!op->isEnabled() || op->isFrozenFeature() || !kind || !kind->change) return Answer::Nothing;
    const std::string before = op->serializeParams();
    const std::string value = kind->change(*op, dice);
    if (value.empty()) return Answer::Nothing;
    what = "step " + std::to_string(i + 1) + ": " + value;
    if (w.hist->editStep(i, *w.doc, /*transactional=*/true)) return Answer::Done;
    op->deserializeParams(before);
    return Answer::Refused;
}

Answer act(World& w, const Action& action, const Options& options, std::string& what,
           bool reopens) {
    Dice dice(action.seed);
    what.clear();
    switch (action.kind) {
    case Action::AddStep: return addStep(w, dice, options, what);
    case Action::ChangeValue: return changeValue(w, dice, what);
    case Action::EditSketch: return editSketch(w, dice, what);
    case Action::MoveBody: {
        const std::vector<int> bodies = w.bodies();
        if (bodies.empty()) return Answer::Nothing;
        const int body = bodies[dice.below(static_cast<int>(bodies.size()))];
        gp_Trsf motion;
        if (dice.maybe()) {
            motion.SetRotation(gp_Ax1(gp_Pnt(10, 5, 0), dice.maybe() ? gp_Dir(0, 0, 1) : gp_Dir(1, 0, 0)),
                               M_PI / 2);
            what = "turn";
        } else {
            motion.SetTranslation(gp_Vec(10 + 20 * dice.below(3), 15 * dice.below(2), 0));
            what = "move";
        }
        return moveBody(w, body, motion, what) ? Answer::Done : Answer::Refused;
    }
    case Action::Reopen:
        if (w.applied() == 0) return Answer::Nothing;
        what = "save and open";
        w.hist->dropRedoTail();
        return !reopens || reopen(w) ? Answer::Done : Answer::Refused;
    }
    return Answer::Nothing;
}

// ---- Files ----------------------------------------------------------------------------------

// Application::captureProjectHistory()
static ProjectHistory historyForFile(const World& w) {
    ProjectHistory out;
    out.present = true;
    std::map<int, TopoDS_Shape> now;
    for (int id : w.bodies()) now[id] = w.doc->getBody(id);
    out.steps.resize(w.applied());
    for (int i = w.applied() - 1; i >= 0; --i) {
        const Operation* op = w.hist->getStep(i);
        ProjectHistoryStep& step = out.steps[i];
        step.typeId = op->typeId();
        step.name = op->name();
        step.description = op->description();
        step.enabled = op->isEnabled();
        const auto* edit = dynamic_cast<const SketchEditOp*>(op);
        step.params = edit ? edit->serializeWithDocument(*w.doc) : op->settingsForFile();
        if (!op->isEnabled()) {
            step.offOutdated = op->isReloaded();
            for (const auto& [id, picked] : op->pickedOn()) {
                const auto it = now.find(id);
                if (it == now.end() || !SubShapeIndex::sameStructure(picked, it->second))
                    step.offOutdated = true;
            }
            continue;
        }
        const OperationDiff diff = op->captureDiff();
        for (const auto& [id, before] : diff.modifiedBefore) {
            if (now.count(id)) step.changed.push_back({id, now[id]});
            now[id] = before;
        }
        for (int id : diff.created) {
            if (now.count(id)) step.changed.push_back({id, now[id]});
            now.erase(id);
        }
        for (const auto& [id, before] : diff.deletedBefore) {
            step.deleted.push_back(id);
            now[id] = before;
        }
    }
    for (const auto& [id, shape] : now) out.initialState.push_back({id, shape});
    return out;
}

// Application::rebuildHistoryFromProject(), without what it does for files of old versions.
bool open(World& w, const std::string& path) {
    World out;
    ProjectHistory file;
    if (!ProjectIO::load(path, *out.doc, &file).success) return false;
    std::map<int, TopoDS_Shape> now;
    for (const auto& [id, shape] : file.initialState) now[id] = shape;
    auto state = [&now] { return ReplayOp::BodyState(now.begin(), now.end()); };
    SketchesAtStep sketches(file.steps, *out.doc);
    for (size_t i = 0; i < file.steps.size(); ++i) {
        const ProjectHistoryStep& step = file.steps[i];
        const auto before = state();
        const Operation::ReloadState reload = reloadStateOf(step, now);
        for (const auto& [id, shape] : step.changed) now[id] = shape;
        for (int id : step.deleted) now.erase(id);
        std::unique_ptr<Operation> op;
        if (step.typeId == "sketchedit") {
            op = ProjectIO::rehydrateSketchEditOp(step.params, *out.doc);
        } else {
            sketches.at(i);
            op = OperationFactory::create(step.typeId);
            if (step.offOutdated || !op || !op->deserializeParams(step.params) ||
                !op->rehydrateFromReload(reload, *out.doc))
                op.reset();
            else
                sketches.completeMove(i, *op);
            sketches.at(file.steps.size());
        }
        if (!op) {
            auto frozen = std::make_unique<ReplayOp>(step.typeId, step.name, step.description,
                                                     before, state());
            frozen->setStoredParams(step.params);
            op = std::move(frozen);
        }
        op->setEnabled(step.enabled);
        out.hist->pushExecuted(std::move(op), *out.doc);
    }
    w = std::move(out);
    return true;
}

bool reopen(World& w) {
    if (w.applied() == 0) return true;
    static std::random_device entropy;
    const auto path = std::filesystem::temp_directory_path() /
                      ("mzr_hunt_" + std::to_string(entropy()) + ".mzr");
    const ProjectHistory history = historyForFile(w);
    const std::string name = path.u8string();
    const bool ok = ProjectIO::save(name, *w.doc, &history).success && open(w, name);
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return ok;
}

} // namespace hunt
