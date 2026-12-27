// The rules. Each takes a list of actions, builds the part and says what did not hold.
#include "Hunt.h"

#include "core/SketchCascadeTarget.h"
#include "modeling/MoveFaceOp.h"
#include "modeling/Sketch.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <tuple>

using namespace materializr;

namespace hunt {
namespace {

// Builds a part and writes down how.
struct Builder {
    World world;
    std::string story;
    const Options& options;

    explicit Builder(const Options& o) : options(o) {}
    Answer add(const Action& action, std::string& what, bool reopens = false) {
        const auto began = std::chrono::steady_clock::now();
        const Answer answer = act(world, action, options, what, reopens);
        if (options.show && answer != Answer::Nothing)
            std::printf("   %s: %s, %.1f s\n", what.c_str(), answer == Answer::Done ? "done" : "refused",
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
        const bool happened = action.kind != Action::Reopen || reopens;
        if (answer != Answer::Nothing && happened)
            story += "   " + what + (answer == Answer::Refused ? "   [refused]" : "") + "\n";
        return answer;
    }
    void all(const std::vector<Action>& part) {
        std::string what;
        for (const Action& action : part) add(action, what);
    }
    // A step that cannot run now (its face is gone) makes the comparisons below pointless.
    bool complete() const { return world.hist->lastReplayFailure() < 0; }
};

// "fillet 2, edge 3 of body 1" -> "fillet": the same fault in another part is the same find.
std::string kindOf(const std::string& what) {
    const size_t colon = what.find(": ");
    const std::string text = what.rfind("step ", 0) == 0 && colon != std::string::npos
                                 ? what.substr(colon + 2) : what;
    std::string out = text.substr(0, text.find_first_of("0123456789-"));
    while (!out.empty() && (out.back() == ' ' || out.back() == ',')) out.pop_back();
    return out;
}

double volume(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

int faceCount(const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_FACE, m);
    return m.Extent();
}

std::string compared(const char* first, const Look& a, const char* second, const Look& b) {
    return std::string("   ") + first + ":\n" + describe(a) + "   " + second + ":\n" + describe(b);
}

Finding reopenOnTheWay(const std::vector<Action>& part, const Options& options) {
    Builder stays(options), reopens(options);
    for (const Action& action : part) {
        std::string what, again;
        const Answer a = stays.add(action, what), b = reopens.add(action, again, /*reopens=*/true);
        if (a != b)
            return {"after a reopen, another answer: " + kindOf(what.empty() ? again : what),
                    reopens.story + "   the last one: " + (a == Answer::Done ? "done" : "refused") +
                        " in the project that stayed open, " +
                        (b == Answer::Done ? "done" : "refused") + " in the reopened one\n"};
        const Look x = look(stays.world), y = look(reopens.world);
        if (!same(x, y, Compare::ShapesOnly))
            return {"after a reopen, another part: " + kindOf(what),
                    reopens.story + compared("the project that stayed open", x, "the reopened one", y)};
    }
    return {};
}

Finding openedAndApplied(const std::vector<Action>& part, const Options& options) {
    Builder b(options);
    b.all(part);
    World& w = b.world;
    for (int i = 0; i < w.applied(); ++i)
        if (!w.step(i)->isEnabled()) return {};
    if (!b.complete() || w.applied() == 0) return {};
    const Look before = look(w);
    if (!reopen(w)) return {"cannot be saved and opened", b.story};
    const Look opened = look(w);
    if (!same(before, opened))
        return {"opened as another part", b.story + compared("saved", before, "opened", opened)};
    for (int i = 0; i < w.applied(); ++i) {
        const std::string type = w.step(i)->typeId();
        if (w.step(i)->isFrozenFeature())
            return {"frozen after opening: " + type, b.story + "   step " + std::to_string(i + 1) + "\n"};
        const bool ok = w.hist->editStep(i, *w.doc, true);
        const Look now = look(w);
        if (!ok || !same(before, now))
            return {std::string("after opening, Apply without a change ") +
                        (ok ? "changes the part: " : "is refused: ") + type,
                    b.story + "   save, open, Apply on step " + std::to_string(i + 1) + "\n" +
                        compared("before", before, "after", now)};
    }
    return {};
}

Finding undoAll(const std::vector<Action>& part, const Options& options) {
    Builder b(options);
    b.all(part);
    World& w = b.world;
    if (!b.complete()) return {};
    const Look before = look(w);
    auto anythingOn = [&w] {
        for (int i = 0; i < w.applied(); ++i)
            if (w.step(i)->isEnabled()) return true;
        return false;
    };
    int undone = 0;
    while (w.hist->canUndo() && anythingOn()) {
        if (!undo(w)) return {"undo is refused", b.story};
        ++undone;
    }
    if (!w.bodies().empty())
        return {"bodies are left after undoing everything", b.story + describe(look(w))};
    for (int i = 0; i < undone; ++i)
        if (!redo(w))
            return {"redo is refused", b.story + "   undo all, redo " + std::to_string(i + 1) + " steps\n"};
    const Look after = look(w);
    if (same(before, after)) return {};
    return {"undo and redo of everything changes the part", b.story + compared("before", before, "after", after)};
}

Finding applyAgain(const std::vector<Action>& part, const Options& options) {
    Builder b(options);
    b.all(part);
    World& w = b.world;
    if (!b.complete()) return {};
    for (int i = 0; i < w.applied(); ++i) {
        if (!w.step(i)->isEnabled()) continue;
        const Look before = look(w);
        const bool ok = w.hist->editStep(i, *w.doc, true);
        const Look after = look(w);
        if (ok && same(before, after)) continue;
        return {std::string("Apply without a change ") + (ok ? "changes the part" : "is refused"),
                b.story + "   Apply on step " + std::to_string(i + 1) + "\n" +
                    compared("before", before, "after", after)};
    }
    return {};
}

Finding offAndOn(const std::vector<Action>& part, const Options& options) {
    Builder b(options);
    b.all(part);
    World& w = b.world;
    if (!b.complete()) return {};
    for (int i = 0; i < w.applied(); ++i) {
        if (!w.step(i)->isEnabled()) continue;
        const Look before = look(w);
        w.hist->setStepEnabled(i, false, *w.doc);
        const bool ok = w.hist->setStepEnabled(i, true, *w.doc);
        const Look after = look(w);
        if (ok && same(before, after)) continue;
        return {ok ? "a step switched off and on changes the part"
                   : "a step does not come back after switching one off and on",
                b.story + "   switch step " + std::to_string(i + 1) + " off and on\n" +
                    compared("before", before, "after", after)};
    }
    return {};
}

Finding thereAndBack(const std::vector<Action>& part, const Options& options) {
    Builder b(options);
    b.all(part);
    World& w = b.world;
    if (!b.complete()) return {};
    for (int i = 0; i < w.applied(); ++i) {
        Operation* op = w.step(i);
        const StepKind* kind = stepKind(op->typeId());
        if (!op->isEnabled() || !kind || !kind->change) continue;
        Dice dice(7 * i + 2);
        const Look before = look(w);
        const std::string old = op->serializeParams();
        const std::string value = kind->change(*op, dice);
        const bool changed = w.hist->editStep(i, *w.doc, true);
        const Look between = look(w);
        op->deserializeParams(old);
        const std::string line = "   step " + std::to_string(i + 1) + ": " + value;
        if (!changed && !same(before, between))
            return {"a refused change leaves another part", b.story + line + "   [refused]\n" +
                        compared("before", before, "after", between)};
        const bool ok = w.hist->editStep(i, *w.doc, true);
        const Look after = look(w);
        if (ok && same(before, after)) continue;
        return {ok ? "a value changed and changed back gives another part"
                   : "a value changed, and the old one is refused",
                b.story + line + ", then back\n" + compared("before", before, "with the other value", between) +
                    "   back:\n" + describe(after)};
    }
    return {};
}

// Each flat face of the finished part slides a little, one after the other. That shears the
// body: a hole that gets filled on the way, or a boss that gets lost, takes its faces along.
// The volume changes a little where the far end is not parallel.
Finding slides(const std::vector<Action>& part, const Options& options) {
    Builder b(options);
    b.all(part);
    World& w = b.world;
    for (int body : w.bodies()) {
        const TopoDS_Shape was = w.doc->getBody(body);
        TopTools_IndexedMapOfShape all;
        TopExp::MapShapes(was, TopAbs_FACE, all);
        for (int i = 1; i <= std::min(all.Extent(), 12); ++i) {
            const TopoDS_Face face = TopoDS::Face(all(i));
            const BRepAdaptor_Surface surface(face, Standard_False);
            if (surface.GetType() != GeomAbs_Plane) continue;
            Document doc;
            const int copy = doc.addBody(was, "slide");
            MoveFaceOp op;
            op.setBody(copy);
            op.setFace(face);
            op.setKind(MoveFaceOp::Kind::Translate);
            op.setMoveVector(gp_Vec(surface.Plane().XAxis().Direction()));
            if (!op.execute(doc)) continue;
            const TopoDS_Shape is = doc.getBody(copy);
            const int before = all.Extent(), after = faceCount(is);
            const double ratio = volume(is) / volume(was);
            if (after >= before && ratio > 0.9 && ratio < 1.1) continue;
            char text[160];
            std::snprintf(text, sizeof(text),
                          "   slide face %d of body %d by 1\n   faces %d -> %d, volume x %.4f\n",
                          i - 1, body, before, after, ratio);
            return {"sliding a face takes something away", b.story + text};
        }
    }
    return {};
}

Finding refusals(const std::vector<Action>& part, const Options& options) {
    Builder b(options);
    bool valid = true;
    for (const Action& action : part) {
        const Look before = look(b.world);
        std::string what;
        const Answer answer = b.add(action, what);
        if (answer == Answer::Refused) {
            const Look after = look(b.world);
            if (!same(before, after))
                return {"refused, but the part is another one: " + kindOf(what),
                        b.story + compared("before", before, "after", after)};
        }
        const bool now = allValid(b.world);
        if (valid && !now) return {"a faulty body after: " + kindOf(what), b.story};
        valid = now;
    }
    return {};
}

// A step keeps the bodies it started from: Undo brings them back.
Finding startingBodies(const std::vector<Action>& part, const Options& options) {
    Builder b(options);
    for (const Action& action : part) {
        std::vector<TopoDS_Shape> before;
        for (int id : b.world.bodies()) before.push_back(b.world.doc->getBody(id));
        const bool valid = allValid(b.world);
        std::string what;
        b.add(action, what);
        if (!valid) return {};
        for (const TopoDS_Shape& shape : before)
            if (!BRepCheck_Analyzer(shape).IsValid())
                return {"damages the body it started from: " + kindOf(what), b.story};
    }
    return {};
}

Finding turned(const std::vector<Action>& part, const Options& options) {
    struct Way { const char* name; gp_Trsf motion; };
    std::vector<Way> ways;
    gp_Trsf motion;
    motion.SetTranslation(gp_Vec(30, 15, 0));
    ways.push_back({"move", motion});
    const gp_Pnt at(10, 5, 0);
    for (const auto& [name, axis, degrees] :
         {std::tuple{"turn by 30 about z,", gp_Dir(0, 0, 1), 30}, std::tuple{"turn by 90 about z,", gp_Dir(0, 0, 1), 90},
          std::tuple{"turn by 180 about z,", gp_Dir(0, 0, 1), 180}, std::tuple{"turn by 90 about x,", gp_Dir(1, 0, 0), 90},
          std::tuple{"turn by 180 about x,", gp_Dir(1, 0, 0), 180}}) {
        motion.SetRotation(gp_Ax1(at, axis), degrees * M_PI / 180);
        ways.push_back({name, motion});
    }
    for (const Way& way : ways) {
        Builder b(options);
        b.all(part);
        World& w = b.world;
        if (!b.complete() || w.bodies().empty() || !allValid(w)) return {};
        const int body = w.bodies().front();
        // A sketch in the air that cuts into the body stays where it is when the body goes.
        const auto links = w.links();
        const BodyMovePlan plan = planBodyMove(links, *w.hist, *w.doc, {body});
        std::set<int> along(plan.drivers.begin(), plan.drivers.end());
        along.insert(plan.followers.begin(), plan.followers.end());
        for (int driver : plan.drivers)
            for (int follower : hostedFollowerSketches(links, *w.hist, *w.doc, driver)) along.insert(follower);
        if (!plan.drivers.empty())
            for (const auto& [sketch, made] : links)
                if (made.count(body) && !along.count(sketch)) return {};

        const Look before = look(w);
        std::string what = way.name;
        const bool ok = moveBody(w, body, way.motion, what);
        b.story += "   " + what + (ok ? "\n" : "   [refused]\n");
        const Look after = look(w);
        // Steps on another body that was made from this one (a pattern, a mirror) can have
        // good reasons not to follow.
        if (!ok && before.size() > 1) return {};
        if (!ok) return {"a body cannot be moved or turned", b.story + describe(before)};
        const auto find = [body](const Look& all) {
            return std::find_if(all.begin(), all.end(), [body](const BodyLook& l) { return l.id == body; });
        };
        const auto a = find(before), z = find(after);
        // Not the number of faces: the kernel may divide a round wall another way.
        bool good = z != after.end() &&
                    std::abs(a->volume - z->volume) <= 0.02 + 1e-4 * std::abs(a->volume);
        if (good) {
            const gp_Pnt want = gp_Pnt(a->centre[0], a->centre[1], a->centre[2]).Transformed(way.motion);
            good = want.Distance(gp_Pnt(z->centre[0], z->centre[1], z->centre[2])) < 0.05;
        }
        if (!good)
            return {"a body is another one after moving or turning it", b.story + compared("before", before, "after", after)};
    }
    return {};
}

} // namespace

const std::vector<Check>& checks() {
    static const std::vector<Check> all{
        {"reopen", "saving and opening on the way makes no difference to what comes after", reopenOnTheWay},
        {"saved", "a saved project opens as the same part, and Apply on each step keeps it", openedAndApplied},
        {"undo", "undoing everything and redoing it gives the same part", undoAll},
        {"noop", "Apply without a change changes nothing", applyAgain},
        {"toggle", "a step switched off and on again gives the same part", offAndOn},
        {"back", "a value changed and changed back gives the same part", thereAndBack},
        {"refuse", "what is refused changes nothing, and no step leaves a faulty body", refusals},
        {"start", "no step damages the body it started from, the one Undo brings back", startingBodies},
        {"turn", "a body that is moved or turned stays the same body", turned},
        {"slide", "a flat face that slides in its plane takes nothing away", slides},
    };
    return all;
}

} // namespace hunt
