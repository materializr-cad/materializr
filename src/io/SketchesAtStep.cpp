#include "SketchesAtStep.h"

#include "../core/Document.h"
#include "../core/SketchCascadeTarget.h"
#include "../modeling/BatchTransformOp.h"
#include "../modeling/OperationFactory.h"
#include "../modeling/Sketch.h"
#include "../modeling/SketchEditOp.h"
#include "../modeling/SketchTransformOp.h"
#include "../modeling/TransformOp.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <ElSLib.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

namespace materializr {

namespace {

// Does an outline drawn in `sketch`, on `plane`, show in the body? The share of its corners
// and circles that are corners and circles of `body` (up to 40 of them), or -1 without any.
double outlineShown(const Sketch& sketch, const gp_Pln& plane, const TopoDS_Shape& body) {
    const auto onPlane = [&](glm::vec2 p) { return ElSLib::Value(p.x, p.y, plane); };
    std::vector<gp_Pnt> corners;
    std::vector<std::pair<gp_Pnt, double>> circles;
    const auto corner = [&](int id) {
        if (const auto* p = sketch.getPoint(id); p && corners.size() < 40)
            corners.push_back(onPlane(p->pos));
    };
    for (const auto& l : sketch.getLines())
        if (!l.isConstruction) { corner(l.startPointId); corner(l.endPointId); }
    for (const auto& a : sketch.getArcs())
        if (!a.isConstruction) { corner(a.startPointId); corner(a.endPointId); }
    for (const auto& c : sketch.getCircles())
        if (const auto* p = sketch.getPoint(c.centerPointId); p && !c.isConstruction && circles.size() < 40)
            circles.push_back({onPlane(p->pos), c.radius});
    const size_t all = corners.size() + circles.size();
    if (all == 0) return -1.0;

    const double tol = 1e-3;
    size_t shown = 0;
    TopTools_IndexedMapOfShape vertices, edges;
    TopExp::MapShapes(body, TopAbs_VERTEX, vertices);
    TopExp::MapShapes(body, TopAbs_EDGE, edges);
    for (const gp_Pnt& c : corners)
        for (int i = 1; i <= vertices.Extent(); ++i)
            if (BRep_Tool::Pnt(TopoDS::Vertex(vertices(i))).Distance(c) < tol) { ++shown; break; }
    if (!circles.empty()) {
        std::vector<std::pair<gp_Pnt, double>> have;
        for (int i = 1; i <= edges.Extent(); ++i) {
            const TopoDS_Edge& e = TopoDS::Edge(edges(i));
            if (BRep_Tool::Degenerated(e)) continue;
            const BRepAdaptor_Curve curve(e);
            if (curve.GetType() == GeomAbs_Circle)
                have.push_back({curve.Circle().Location(), curve.Circle().Radius()});
        }
        for (const auto& [centre, radius] : circles)
            for (const auto& [at, r] : have)
                if (std::abs(r - radius) < tol && at.Distance(centre) < tol) { ++shown; break; }
    }
    return static_cast<double>(shown) / static_cast<double>(all);
}

bool samePlane(const gp_Pln& a, const gp_Pln& b) {
    return a.Location().Distance(b.Location()) < 1e-5 &&
           a.Position().Direction().IsEqual(b.Position().Direction(), 1e-6) &&
           a.Position().XDirection().IsEqual(b.Position().XDirection(), 1e-6);
}

template <class Op> bool readStep(const ProjectHistoryStep& st, Op& op) {
    return op.deserializeParams(st.params);
}

// The steps whose outline comes from a sketch, by sketch.
struct Built { size_t step; std::set<int> bodies; };
std::map<int, std::vector<Built>> builtFromSketches(const std::vector<ProjectHistoryStep>& steps) {
    static const std::set<std::string> kinds = {"extrude", "pushpull", "project_sketch", "revolve", "loft"};
    std::map<int, std::vector<Built>> out;
    for (size_t i = 0; i < steps.size(); ++i) {
        const ProjectHistoryStep& st = steps[i];
        if (!st.enabled || st.params.empty() || !kinds.count(st.typeId)) continue;
        const auto op = OperationFactory::create(st.typeId);
        if (!op || !op->deserializeParams(st.params)) continue;
        Built b{i, {}};
        for (const auto& [id, shape] : st.changed) b.bodies.insert(id);
        for (int sketch : opSourceSketches(op.get())) out[sketch].push_back(b);
    }
    return out;
}

// Two planes a sketch may have had when `step` was built from it: which of them do the
// bodies of that step show? +1 `there`, -1 `here`, 0 cannot tell.
int whichShows(const Sketch& sketch, const gp_Pln& there, const gp_Pln& here,
               const ProjectHistoryStep& step) {
    for (const auto& [body, shape] : step.changed) {
        const double a = outlineShown(sketch, there, shape), b = outlineShown(sketch, here, shape);
        if (a >= 0.9 && b < 0.5) return 1;
        if (b >= 0.9 && a < 0.5) return -1;
    }
    return 0;
}

} // namespace

// A move of a body in an older file says nothing about sketches. Whether it took one along
// shows in the bodies: the pocket cut from it lies under the sketch when the sketch is moved
// back, and not where the sketch is now.
void SketchesAtStep::findOldRides(const std::vector<ProjectHistoryStep>& steps) {
    struct Move { size_t step; std::set<int> bodies; gp_Trsf back; };
    std::vector<Move> moves;
    std::set<int> known;   // sketches of which the file tells the moves
    for (size_t i = 0; i < steps.size(); ++i) {
        const ProjectHistoryStep& st = steps[i];
        if (!st.enabled) continue;
        gp_Trsf t;
        if (TransformOp one; st.typeId == "transform" && readStep(st, one)) {
            if (one.sketchPlanesInFile().empty() && one.rigidMotion(t))
                moves.push_back({i, {one.getBodyId()}, t.Inverted()});
            for (const auto& ride : one.sketchPlanesInFile()) known.insert(ride.first);
        } else if (BatchTransformOp many; st.typeId == "batchtransform" && readStep(st, many)) {
            if (many.sketchPlanesInFile().empty() && many.rigidMotion(t))
                moves.push_back({i, {many.bodies().begin(), many.bodies().end()}, t.Inverted()});
            for (const auto& ride : many.sketchPlanesInFile()) known.insert(ride.first);
        } else if (SketchTransformOp alone; st.typeId == "sketchtransform" && readStep(st, alone)) {
            known.insert(alone.getSketchId());
        }
    }
    if (moves.empty()) return;

    const auto built = builtFromSketches(steps);
    for (const auto& [id, from] : built) {
        const auto sketch = m_doc.getSketch(id);
        if (!sketch || known.count(id)) continue;
        // The moves of the bodies it shaped, and the plane it had before each if it rode.
        std::vector<std::pair<const Move*, gp_Pln>> rides;
        gp_Pln plane = sketch->getPlane();
        for (auto m = moves.rbegin(); m != moves.rend(); ++m) {
            const bool its = std::any_of(from.begin(), from.end(), [&](const Built& b) {
                return b.step < m->step && std::any_of(b.bodies.begin(), b.bodies.end(),
                                                       [&](int body) { return m->bodies.count(body) > 0; });
            });
            if (!its) continue;
            plane.Transform(m->back);
            rides.push_back({&*m, plane});
        }
        if (rides.empty()) continue;
        int rode = 0, stayed = 0;
        for (const Built& b : from) {
            gp_Pln then = sketch->getPlane();
            for (const auto& [m, before] : rides) if (m->step > b.step) then = before;
            if (samePlane(then, sketch->getPlane()))
                continue;   // no move after this step, or moved back to where it was
            const int shows = whichShows(*sketch, then, sketch->getPlane(), steps[b.step]);
            rode += shows > 0;
            stayed += shows < 0;
        }
        if (rode == 0 || stayed > 0) continue;
        for (const auto& [m, before] : rides) m_oldRides[m->step].push_back({id, before});
    }
}

SketchesAtStep::SketchesAtStep(const std::vector<ProjectHistoryStep>& steps, Document& doc)
    : m_doc(doc), m_steps(steps.size()) {
    try { findOldRides(steps); } catch (...) { m_oldRides.clear(); }

    // What a step did to a sketch that the steps before it did not follow. (A change they
    // did follow is in them: they are built from the sketch as it is now.)
    struct Event {
        size_t step;
        int sketch;
        bool edited = false;   // its drawing; otherwise it was moved
        gp_Trsf motion;
    };
    std::vector<Event> events;
    std::map<int, bool> cut;   // the link of the sketch to its body is cut
    const auto rode = [&](size_t i, const SketchPlanes& planes, const gp_Trsf& motion) {
        for (const auto& ride : planes) events.push_back({i, ride.first, false, motion});
    };
    for (size_t i = 0; i < steps.size(); ++i) {
        const ProjectHistoryStep& st = steps[i];
        if (!st.enabled || st.params.empty()) continue;
        const auto old = m_oldRides.find(i);
        gp_Trsf motion;
        if (SketchTransformOp move; st.typeId == "sketchtransform" && readStep(st, move)) {
            const int id = move.getSketchId();
            if (move.detachTarget() >= 0) cut[id] = move.detachTarget() == 1;
            if (cut[id]) events.push_back({i, id, false, move.transform()});
        } else if (TransformOp one; st.typeId == "transform" && readStep(st, one)) {
            if (one.rigidMotion(motion))
                rode(i, old != m_oldRides.end() ? old->second : one.sketchPlanesInFile(), motion);
            for (int id : one.detachedSketches()) cut[id] = true;
        } else if (BatchTransformOp many; st.typeId == "batchtransform" && readStep(st, many)) {
            if (many.rigidMotion(motion))
                rode(i, old != m_oldRides.end() ? old->second : many.sketchPlanesInFile(), motion);
        } else if (st.typeId == "sketchedit") {
            int id = -1;
            if (std::sscanf(st.params.c_str(), "SKETCH_START %d", &id) == 1 && cut[id])
                events.push_back({i, id, true, gp_Trsf()});
        }
    }
    findMissingPlanes(steps);
    if (events.empty()) return;
    const auto built = builtFromSketches(steps);

    // Backwards from the sketches of now.
    std::set<int> done;
    for (auto e = events.rbegin(); e != events.rend(); ++e) {
        const auto live = doc.getSketch(e->sketch);
        if (!live || done.count(e->sketch)) continue;
        Moved& m = m_moved[e->sketch];
        if (!m.now) m.now = std::make_shared<Sketch>(*live);
        auto was = std::make_shared<Sketch>(m.past.empty() ? *m.now : *m.past.back().sketch);
        if (e->edited) {
            const auto edit = ProjectIO::rehydrateSketchEditOp(steps[e->step].params, doc);
            if (!edit) { done.insert(e->sketch); continue; }
            const gp_Pln here = was->getPlane();
            SketchEditOp::assignKeepingHost(*was, *edit->getBeforeSnapshot());
            was->setPlane(here);
        } else {
            const gp_Pln before = was->getPlane().Transformed(e->motion.Inverted());
            // What the bodies show counts for more than what a step says: files of 1.5 can
            // hold the bodies of the early steps where a later move had put them.
            int shows = 0;
            if (const auto from = built.find(e->sketch); from != built.end())
                for (const Built& b : from->second)
                    if (b.step < e->step && shows <= 0)
                        if (const int s = whichShows(*was, before, was->getPlane(), steps[b.step])) shows = s;
            if (shows < 0) { done.insert(e->sketch); continue; }
            was->setPlane(before);
        }
        m.past.push_back({e->step, std::move(was)});
    }
}

// Betas of 1.8.0 could save the plane of a sketch that has none yet as the old place of a
// moved one: an undo then threw it to the origin. The move itself is right, so the old place
// is where the sketch was after it, moved back.
void SketchesAtStep::findMissingPlanes(const std::vector<ProjectHistoryStep>& steps) {
    std::map<int, gp_Pln> after;   // going backwards: where the sketch was after this step
    for (size_t i = steps.size(); i-- > 0;) {
        if (!steps[i].enabled) continue;
        gp_Trsf motion;
        SketchPlanes rides;
        if (TransformOp one; steps[i].typeId == "transform" && readStep(steps[i], one) && one.rigidMotion(motion))
            rides = one.sketchPlanesInFile();
        else if (BatchTransformOp many; steps[i].typeId == "batchtransform" && readStep(steps[i], many) &&
                                        many.rigidMotion(motion))
            rides = many.sketchPlanesInFile();
        if (const auto old = m_oldRides.find(i); old != m_oldRides.end()) rides = old->second;
        for (const auto& ride : rides)
            if (const auto sketch = m_doc.getSketch(ride.first)) {
                gp_Pln& plane = after.emplace(ride.first, sketch->getPlane()).first->second;
                plane.Transform(motion.Inverted());
            }
        SketchTransformOp move;
        if (steps[i].typeId != "sketchtransform" || !readStep(steps[i], move)) continue;
        const int id = move.getSketchId();
        const auto sketch = m_doc.getSketch(id);
        if (!sketch || !move.planeBefore()) continue;
        const gp_Pln now = after.emplace(id, sketch->getPlane()).first->second;
        gp_Pln before = *move.planeBefore();
        if (samePlane(before, gp_Pln()) && !samePlane(before.Transformed(move.transform()), now)) {
            before = now.Transformed(move.transform().Inverted());
            m_planeMissing[i] = before;
        }
        after[id] = before;
    }
}

void SketchesAtStep::at(size_t step) {
    for (auto& [id, m] : m_moved) {
        const Sketch* want = m.now.get();
        for (const Past& p : m.past) if (p.before > step) want = p.sketch.get();
        if (want == (m.shown ? m.shown : m.now.get())) continue;
        if (const auto live = m_doc.getSketch(id)) *live = *want;
        m.shown = want;
    }
}

void SketchesAtStep::completeMove(size_t step, Operation& op) const {
    if (const auto missing = m_planeMissing.find(step); missing != m_planeMissing.end())
        if (auto* move = dynamic_cast<SketchTransformOp*>(&op)) move->setPlaneBefore(missing->second);
    const auto old = m_oldRides.find(step);
    if (old == m_oldRides.end()) return;
    if (auto* one = dynamic_cast<TransformOp*>(&op)) one->setRiddenSketches(old->second);
    else if (auto* many = dynamic_cast<BatchTransformOp*>(&op)) many->setRiddenSketches(old->second);
}

} // namespace materializr
