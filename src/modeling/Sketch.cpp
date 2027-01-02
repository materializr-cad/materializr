#include "Sketch.h"

#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BOPAlgo_Builder.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <Message_ProgressScope.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Wire.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopTools_ListOfShape.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom_Curve.hxx>
#include <GC_MakeCircle.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColStd_HArray1OfReal.hxx>
#include <Geom_BSplineCurve.hxx>
#include <limits>
#include <ElCLib.hxx>
#include <gp_Pnt.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Pnt2d.hxx>
#include <TopoDS.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>

#include <algorithm>
#include <functional>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <cmath>
#include <set>

namespace materializr {

Sketch::Sketch()
    : m_plane(gp_Pln()) // default XY plane at origin
{
}

void Sketch::setPlane(const gp_Pln& plane) {
    m_plane = plane;
}

const gp_Pln& Sketch::getPlane() const {
    return m_plane;
}

// NB: the point parameter is `nearPt`, not `near`. <windef.h> still defines
// `near` (and `far`) as empty macros from the 16-bit memory-model days, so on
// MSVC a parameter called `near` is erased: `return near;` becomes `return ;`
// and `gp_Vec rel(o, near)` becomes `gp_Vec rel(o, )`. The build breaks with a
// pile of errors that never mention the macro.
gp_Pnt Sketch::latticeAnchor(const gp_Pln& plane, const gp_Pnt& nearPt,
                             double step) {
    if (step <= 0.0) return nearPt;
    const gp_Ax3& ax = plane.Position();
    const gp_Pnt o = ax.Location();
    const gp_Dir xd = ax.XDirection();
    const gp_Dir yd = ax.YDirection();
    const gp_Vec rel(o, nearPt);
    const double u = std::round(rel.Dot(gp_Vec(xd)) / step) * step;
    const double v = std::round(rel.Dot(gp_Vec(yd)) / step) * step;
    return gp_Pnt(o.X() + u * xd.X() + v * yd.X(),
                  o.Y() + u * xd.Y() + v * yd.Y(),
                  o.Z() + u * xd.Z() + v * yd.Z());
}

gp_Pnt Sketch::sketchToWorld(glm::vec2 pt2d) const {
    const gp_Ax3& ax = m_plane.Position();
    gp_Pnt origin = ax.Location();
    gp_Dir xDir = ax.XDirection();
    gp_Dir yDir = ax.YDirection();
    return gp_Pnt(
        origin.X() + pt2d.x * xDir.X() + pt2d.y * yDir.X(),
        origin.Y() + pt2d.x * xDir.Y() + pt2d.y * yDir.Y(),
        origin.Z() + pt2d.x * xDir.Z() + pt2d.y * yDir.Z()
    );
}

// Point management

int Sketch::addPoint(glm::vec2 pos, bool fromText) {
    SketchPoint pt;
    pt.id = nextId();
    pt.pos = pos;
    pt.isConstruction = false;
    pt.fromText = fromText;
    m_points.push_back(pt);
    return pt.id;
}

void Sketch::setPointOnCurve(int pointId, int curveId) {
    if (SketchPoint* pt = findPoint(pointId)) pt->onCurveId = curveId;
}

void Sketch::movePoint(int id, glm::vec2 pos) {
    SketchPoint* pt = findPoint(id);
    if (pt) {
        pt->pos = pos;
    }
}

const SketchPoint* Sketch::getPoint(int id) const {
    for (const auto& pt : m_points) {
        if (pt.id == id) return &pt;
    }
    return nullptr;
}

bool Sketch::getWorldBounds(glm::vec3& outMin, glm::vec3& outMax) const {
    if (m_points.empty()) return false;
    glm::vec3 lo( std::numeric_limits<float>::max());
    glm::vec3 hi(-std::numeric_limits<float>::max());
    auto addPt = [&](const gp_Pnt& p) {
        glm::vec3 v(static_cast<float>(p.X()), static_cast<float>(p.Y()),
                    static_cast<float>(p.Z()));
        lo = glm::min(lo, v);
        hi = glm::max(hi, v);
    };
    // An arc's centre is the centre of the (possibly enormous) circle the arc
    // lies on - for a subtle, nearly-flat arc it sits far from the drawn
    // geometry. Including it here made "frame sketch" and sketch-entry zoom
    // right out to nothing. Exclude arc centres from the framing bounds (the
    // point itself stays visible and interactive - this only affects the
    // camera box) and enclose the arc's actual swept rim instead. Circle
    // centres are kept: their rim expansion below brackets the centre exactly.
    std::unordered_set<int> arcCentres;
    for (const auto& a : m_arcs) arcCentres.insert(a.centerPointId);

    for (const auto& pt : m_points) {
        if (arcCentres.count(pt.id)) continue;
        addPt(sketchToWorld(pt.pos));
    }
    // Points only capture circle centres; expand by radius along the plane axes
    // so the rim is enclosed too.
    for (const auto& c : m_circles) {
        const SketchPoint* ctr = getPoint(c.centerPointId);
        if (!ctr) continue;
        float r = static_cast<float>(c.radius);
        addPt(sketchToWorld(ctr->pos + glm::vec2( r, 0)));
        addPt(sketchToWorld(ctr->pos + glm::vec2(-r, 0)));
        addPt(sketchToWorld(ctr->pos + glm::vec2( 0, r)));
        addPt(sketchToWorld(ctr->pos + glm::vec2( 0,-r)));
    }
    // Arc rim: sample the swept span (start->end CCW, the buildWires
    // convention) so the drawn arc - including any bulge past its endpoints -
    // is enclosed without dragging in the far centre.
    for (const auto& a : m_arcs) {
        const SketchPoint* c = getPoint(a.centerPointId);
        const SketchPoint* s = getPoint(a.startPointId);
        const SketchPoint* e = getPoint(a.endPointId);
        if (!c || !s || !e) continue;
        const glm::vec2 cp = c->pos;
        const double r = glm::length(s->pos - cp);   // actual, not stored
        double a0 = std::atan2(s->pos.y - cp.y, s->pos.x - cp.x);
        double sweep = std::atan2(e->pos.y - cp.y, e->pos.x - cp.x) - a0;
        while (sweep <= 0.0)          sweep += 2.0 * M_PI;
        while (sweep > 2.0 * M_PI)    sweep -= 2.0 * M_PI;
        const int N = 16;
        for (int i = 0; i <= N; ++i) {
            double ang = a0 + sweep * (static_cast<double>(i) / N);
            addPt(sketchToWorld(cp + glm::vec2(
                static_cast<float>(r * std::cos(ang)),
                static_cast<float>(r * std::sin(ang)))));
        }
    }
    outMin = lo;
    outMax = hi;
    return true;
}

const std::vector<SketchPoint>& Sketch::getPoints() const {
    return m_points;
}

SketchPoint* Sketch::findPoint(int id) {
    for (auto& pt : m_points) {
        if (pt.id == id) return &pt;
    }
    return nullptr;
}

// Element creation

int Sketch::addLine(int startPtId, int endPtId, bool fromText) {
    SketchLine line;
    line.id = nextId();
    line.startPointId = startPtId;
    line.endPointId = endPtId;
    line.isConstruction = false;
    line.fromText = fromText;
    m_lines.push_back(line);
    return line.id;
}

int Sketch::addCircle(int centerPtId, double radius) {
    SketchCircle circle;
    circle.id = nextId();
    circle.centerPointId = centerPtId;
    circle.radius = radius;
    circle.isConstruction = false;
    m_circles.push_back(circle);
    return circle.id;
}

void Sketch::setCircleRadius(int circleId, double r) {
    for (auto& c : m_circles) {
        if (c.id == circleId) { c.radius = std::max(r, 1e-6); return; }
    }
}

void Sketch::setArcRadius(int arcId, double r) {
    // An arc is built from its centre, both endpoints AND its stored radius:
    // buildWires places the arc's mid point at centre + (cos,sin)(midAngle) *
    // radius and hands that to GC_MakeArcOfCircle, so writing the radius alone
    // left the curve fitted through three mutually inconsistent points. The
    // endpoints have to move with it.
    //
    // resizeArc already does exactly that - slide both endpoints onto the new
    // radius along their existing bearings, which preserves the swept angle -
    // and it is what the Properties panel has always called. Delegating keeps
    // the dimension path and the panel path on one behaviour instead of two
    // that disagree in the degenerate case.
    resizeArc(arcId, r);
}

namespace {
// CCW swept angle (0, 2π] of an arc going start->end about centre c. Mirrors
// the start->end CCW convention buildWires() uses to emit the arc edge.
double ccwSweep(glm::vec2 c, glm::vec2 s, glm::vec2 e) {
    double aS = std::atan2(s.y - c.y, s.x - c.x);
    double aE = std::atan2(e.y - c.y, e.x - c.x);
    double d = aE - aS;
    while (d <= 0.0)        d += 2.0 * M_PI;
    while (d > 2.0 * M_PI)  d -= 2.0 * M_PI;
    return d;
}
} // namespace

void Sketch::moveEndpointPreservingArcs(int pointId, glm::vec2 newPos) {
    // Capture the arcs hinging on this point BEFORE moving it - the swept angle
    // has to be read from the current geometry. We also remember the opposite
    // (unmoved) endpoint's position, which stays put.
    struct Cap { int arcId; double sweep; glm::vec2 fixedPt; bool movedIsStart; };
    std::vector<Cap> caps;
    for (const auto& a : m_arcs) {
        bool isStart = (a.startPointId == pointId);
        bool isEnd   = (a.endPointId == pointId);
        if (!isStart && !isEnd) continue;
        const SketchPoint* c = getPoint(a.centerPointId);
        const SketchPoint* s = getPoint(a.startPointId);
        const SketchPoint* e = getPoint(a.endPointId);
        if (!c || !s || !e) continue;
        caps.push_back({a.id, ccwSweep(c->pos, s->pos, e->pos),
                        isStart ? e->pos : s->pos, isStart});
    }

    movePoint(pointId, newPos);

    for (const auto& cap : caps) {
        SketchArc* a = nullptr;
        for (auto& x : m_arcs) if (x.id == cap.arcId) { a = &x; break; }
        if (!a) continue;
        glm::vec2 S = cap.movedIsStart ? newPos : cap.fixedPt;
        glm::vec2 E = cap.movedIsStart ? cap.fixedPt : newPos;
        glm::vec2 chord = E - S;
        double c = glm::length(chord);
        double half = cap.sweep * 0.5;
        double sinH = std::sin(half);
        if (c < 1e-9 || std::abs(sinH) < 1e-9) continue; // degenerate; leave arc
        double R = std::abs(c / (2.0 * sinH));
        glm::vec2 mid = 0.5f * (S + E);
        glm::vec2 dir = chord / static_cast<float>(c);
        glm::vec2 n(-dir.y, dir.x);                 // left normal of the chord
        double h = R * std::cos(half);              // signed offset mid->centre
        glm::vec2 c1 = mid + n * static_cast<float>(h);
        glm::vec2 c2 = mid - n * static_cast<float>(h);
        // Two centres give the same circle; pick the one whose CCW start->end
        // sweep matches the angle we're preserving (vs. its 2π-complement).
        auto err = [&](glm::vec2 cc) {
            double d = std::abs(ccwSweep(cc, S, E) - cap.sweep);
            return std::min(d, std::abs(d - 2.0 * M_PI));
        };
        glm::vec2 center = (err(c1) <= err(c2)) ? c1 : c2;
        movePoint(a->centerPointId, center);
        a->radius = R;
    }
}

void Sketch::refitArcs(const Sketch& before, const std::set<int>& moved) {
    const auto held = [this](int arcId, ConstraintType type) {
        return std::any_of(m_constraints.begin(), m_constraints.end(), [&](const Constraint& c) {
            return c.type == type && c.isDriving && (c.entityA == arcId || c.entityB == arcId);
        });
    };
    // Something else uses this point, or is measured from it: it cannot go where the arc needs it.
    const auto shared = [this](int point, int arcId) {
        for (const auto& a : m_arcs)
            if ((a.id != arcId && a.centerPointId == point) || a.startPointId == point ||
                a.endPointId == point)
                return true;
        for (const auto& c : m_circles) if (c.centerPointId == point) return true;
        for (const auto& l : m_lines)
            if (l.startPointId == point || l.endPointId == point) return true;
        for (const auto& s : m_splines)
            for (int id : s.controlPointIds) if (id == point) return true;
        for (const auto& p : m_polygons) if (p.centerPointId == point) return true;
        return std::any_of(m_constraints.begin(), m_constraints.end(), [&](const Constraint& c) {
            if (c.type != ConstraintType::Coincident && c.type != ConstraintType::Distance &&
                c.type != ConstraintType::Fixed && c.type != ConstraintType::DistancePointLine)
                return false;
            return c.isDriving && (c.entityA == point || c.entityB == point);
        });
    };

    std::map<int, const SketchArc*> old;
    for (const auto& a : before.m_arcs) old[a.id] = &a;
    for (size_t i = 0; i < m_arcs.size(); ++i) {
        const SketchArc arc = m_arcs[i];   // a copy: addPoint() below may not touch it, but be safe
        const auto was = old.find(arc.id);
        if (was == old.end()) continue;
        const bool startMoved = moved.count(arc.startPointId) > 0;
        const bool endMoved = moved.count(arc.endPointId) > 0;
        const bool centreMoved = moved.count(arc.centerPointId) > 0;
        if (!startMoved && !endMoved && !centreMoved) continue;
        const SketchPoint *c0 = before.getPoint(was->second->centerPointId),
                          *s0 = before.getPoint(was->second->startPointId),
                          *e0 = before.getPoint(was->second->endPointId);
        const SketchPoint *cNow = getPoint(arc.centerPointId), *sNow = getPoint(arc.startPointId),
                          *eNow = getPoint(arc.endPointId);
        if (!c0 || !s0 || !e0 || !cNow || !sNow || !eNow) continue;
        const glm::dvec2 C(cNow->pos), S(sNow->pos), E(eNow->pos);
        const double sweep = ccwSweep(c0->pos, s0->pos, e0->pos), radius = was->second->radius;
        const double chord = glm::length(E - S);
        if (chord < 1e-6) continue;   // both ends in one place: no arc goes through that
        const glm::dvec2 along = (E - S) / chord, across(-along.y, along.x), mid = 0.5 * (S + E);
        const auto put = [&](const glm::dvec2& centre, double r) {
            movePoint(arc.centerPointId, glm::vec2(centre));
            m_arcs[i].radius = r;
        };

        if (centreMoved && !startMoved && !endMoved) {
            const glm::dvec2 centre = mid + across * glm::dot(C - mid, across);
            put(centre, glm::length(S - centre));
            continue;
        }
        if (centreMoved) {   // all of it, or the centre and one end
            const double a = glm::length(S - C), b = glm::length(E - C);
            if (std::abs(a - b) <= 1e-4 * std::max(a, b)) { m_arcs[i].radius = 0.5 * (a + b); continue; }
        } else if (shared(arc.centerPointId, arc.id) || held(arc.id, ConstraintType::Concentric)) {
            if (startMoved != endMoved) {
                const int end = startMoved ? arc.startPointId : arc.endPointId;
                const glm::dvec2 out = (startMoved ? S : E) - C;
                const double len = glm::length(out);
                if (len > 1e-9) movePoint(end, glm::vec2(C + out * (radius / len)));
                continue;
            }
            m_arcs[i].centerPointId = addPoint(cNow->pos);   // moved as a whole: out of the group
        }

        // Through both ends, with the swept angle of before; or with the radius of before.
        const SketchArc now = m_arcs[i];
        glm::dvec2 from = S, to = E;
        double half = 0.5 * chord, r = half / std::max(std::sin(0.5 * sweep), 1e-9);
        if (held(arc.id, ConstraintType::Radius)) {
            r = radius;
            if (half > r && startMoved != endMoved) {   // out of reach: as far as it goes
                half = r;
                (startMoved ? from : to) = startMoved ? E - along * (2.0 * r) : S + along * (2.0 * r);
                movePoint(startMoved ? now.startPointId : now.endPointId, glm::vec2(startMoved ? from : to));
            }
        }
        const double height = std::sqrt(std::max(r * r - half * half, 0.0));
        // Counter-clockwise from start to end: the centre is on the left of a flat arc, and
        // on the right of one that goes further than half round.
        const glm::dvec2 centre = 0.5 * (from + to) + across * (sweep <= M_PI ? height : -height);
        movePoint(now.centerPointId, glm::vec2(centre));
        m_arcs[i].radius = glm::length(from - centre);
    }
}

void Sketch::setLineLength(int lineId, double newLength) {
    SketchLine* l = nullptr;
    for (auto& x : m_lines) if (x.id == lineId) { l = &x; break; }
    if (!l) return;
    const SketchPoint* p1 = getPoint(l->startPointId);
    const SketchPoint* p2 = getPoint(l->endPointId);
    if (!p1 || !p2) return;
    glm::vec2 a = p1->pos, b = p2->pos;
    glm::vec2 d = b - a;
    double len = glm::length(d);
    glm::vec2 dir = (len > 1e-9) ? d / static_cast<float>(len) : glm::vec2(1.0f, 0.0f);
    glm::vec2 mid = 0.5f * (a + b);
    float half = static_cast<float>(std::max(newLength, 1e-6) * 0.5);
    moveEndpointPreservingArcs(l->startPointId, mid - dir * half);
    moveEndpointPreservingArcs(l->endPointId,   mid + dir * half);
}

void Sketch::resizeArc(int arcId, double newRadius) {
    SketchArc* a = nullptr;
    for (auto& x : m_arcs) if (x.id == arcId) { a = &x; break; }
    if (!a) return;
    const SketchPoint* c = getPoint(a->centerPointId);
    if (!c) return;
    glm::vec2 C = c->pos;
    float R = static_cast<float>(std::max(newRadius, 1e-6));
    auto reproject = [&](int pid) {
        const SketchPoint* p = getPoint(pid);
        if (!p) return;
        glm::vec2 v = p->pos - C;
        double l = glm::length(v);
        glm::vec2 dir = (l > 1e-9) ? v / static_cast<float>(l) : glm::vec2(1.0f, 0.0f);
        movePoint(pid, C + dir * R);
    };
    reproject(a->startPointId);
    reproject(a->endPointId);
    a->radius = R;
}

void Sketch::setArcChord(int arcId, double chordLen) {
    SketchArc* a = nullptr;
    for (auto& x : m_arcs) if (x.id == arcId) { a = &x; break; }
    if (!a) return;
    const SketchPoint* c = getPoint(a->centerPointId);
    const SketchPoint* s = getPoint(a->startPointId);
    const SketchPoint* e = getPoint(a->endPointId);
    if (!c || !s || !e) return;
    // Keep the SAME arc shape (sweep angle), just scaled so the endpoints are
    // `chordLen` apart: chord = 2 R sin(sweep/2)  ->  R = chord / (2 sin(sweep/2)).
    // Then resize, which holds the centre and both endpoint angles and slides
    // the ends radially - so the arc grows/shrinks symmetrically and the sweep
    // is unchanged.
    double sweep = ccwSweep(c->pos, s->pos, e->pos);
    double sinHalf = std::sin(sweep * 0.5);
    if (std::abs(sinHalf) < 1e-9) return; // ~0° or ~360°: chord undefined
    resizeArc(arcId, std::max(chordLen, 1e-6) / (2.0 * std::abs(sinHalf)));
}

void Sketch::setArcSweep(int arcId, double sweepRad) {
    SketchArc* a = nullptr;
    for (auto& x : m_arcs) if (x.id == arcId) { a = &x; break; }
    if (!a) return;
    const SketchPoint* c = getPoint(a->centerPointId);
    const SketchPoint* s = getPoint(a->startPointId);
    if (!c || !s) return;
    double sweep = std::clamp(sweepRad, 1.0 * M_PI / 180.0, 359.0 * M_PI / 180.0);
    double aS = std::atan2(s->pos.y - c->pos.y, s->pos.x - c->pos.x);
    double aE = aS + sweep; // CCW from start
    float R = static_cast<float>(a->radius);
    movePoint(a->endPointId,
              glm::vec2(c->pos.x + std::cos(aE) * R, c->pos.y + std::sin(aE) * R));
}

bool Sketch::findAxisAlignedRect(int lineId, RectInfo& out) const {
    const SketchLine* l0 = nullptr;
    for (const auto& x : m_lines) if (x.id == lineId) { l0 = &x; break; }
    if (!l0) return false;

    // Walk a closed 4-cycle of lines: each step hops to the (unique) other line
    // sharing the current point. Bail on any T-junction (a point used by >2
    // lines) or a chain that doesn't close after exactly four hops.
    auto otherLineAt = [&](int pid, int excludeLine) -> const SketchLine* {
        const SketchLine* found = nullptr;
        for (const auto& x : m_lines) {
            if (x.id == excludeLine) continue;
            if (x.startPointId == pid || x.endPointId == pid) {
                if (found) return nullptr; // ambiguous: more than one
                found = &x;
            }
        }
        return found;
    };
    auto otherEnd = [](const SketchLine& l, int pid) {
        return (l.startPointId == pid) ? l.endPointId : l.startPointId;
    };

    const SketchLine* lines[4] = {l0, nullptr, nullptr, nullptr};
    int corners[4];
    corners[0] = l0->startPointId;
    int cur = l0->endPointId;
    corners[1] = cur;
    for (int i = 1; i < 4; ++i) {
        const SketchLine* nxt = otherLineAt(cur, lines[i - 1]->id);
        if (!nxt) return false;
        lines[i] = nxt;
        cur = otherEnd(*nxt, cur);
        if (i < 3) corners[i + 1] = cur;
    }
    // The fourth line must close back onto the start point.
    if (cur != corners[0]) return false;
    // Four distinct corners.
    for (int i = 0; i < 4; ++i)
        for (int j = i + 1; j < 4; ++j)
            if (corners[i] == corners[j]) return false;

    glm::vec2 P[4];
    for (int i = 0; i < 4; ++i) {
        const SketchPoint* p = getPoint(corners[i]);
        if (!p) return false;
        P[i] = p->pos;
    }
    // Every side axis-aligned (horizontal or vertical).
    const float axTol = 1e-4f;
    for (int i = 0; i < 4; ++i) {
        glm::vec2 d = P[(i + 1) % 4] - P[i];
        if (std::abs(d.x) > axTol && std::abs(d.y) > axTol) return false;
    }
    float minx = std::min(std::min(P[0].x, P[1].x), std::min(P[2].x, P[3].x));
    float maxx = std::max(std::max(P[0].x, P[1].x), std::max(P[2].x, P[3].x));
    float miny = std::min(std::min(P[0].y, P[1].y), std::min(P[2].y, P[3].y));
    float maxy = std::max(std::max(P[0].y, P[1].y), std::max(P[2].y, P[3].y));
    out.center = glm::vec2(0.5f * (minx + maxx), 0.5f * (miny + maxy));
    out.width  = maxx - minx;
    out.height = maxy - miny;
    for (int i = 0; i < 4; ++i) { out.cornerPts[i] = corners[i]; out.lineIds[i] = lines[i]->id; }
    return true;
}

void Sketch::setRectangleSize(int lineId, double width, double height) {
    RectInfo r;
    if (!findAxisAlignedRect(lineId, r)) return;
    float hw = static_cast<float>(std::max(width, 1e-6) * 0.5);
    float hh = static_cast<float>(std::max(height, 1e-6) * 0.5);
    for (int i = 0; i < 4; ++i) {
        const SketchPoint* p = getPoint(r.cornerPts[i]);
        if (!p) continue;
        glm::vec2 q = p->pos - r.center;  // keep each corner in its own quadrant
        glm::vec2 np(q.x >= 0.0f ? hw : -hw, q.y >= 0.0f ? hh : -hh);
        moveEndpointPreservingArcs(r.cornerPts[i], r.center + np);
    }
}

Sketch::ElementIds Sketch::allElementIds() const {
    ElementIds ids;
    for (const auto& p : m_points)  ids.points.insert(p.id);
    for (const auto& l : m_lines)   ids.lines.insert(l.id);
    for (const auto& c : m_circles) ids.circles.insert(c.id);
    for (const auto& a : m_arcs)    ids.arcs.insert(a.id);
    for (const auto& s : m_splines) ids.splines.insert(s.id);
    return ids;
}

Sketch::ElementIds Sketch::copyElements(const ElementIds& src, glm::vec2 offset) {
    ElementIds made;
    std::map<int, int> remap;
    auto copyPt = [&](int oldId) -> int {
        auto it = remap.find(oldId);
        if (it != remap.end()) return it->second;
        const SketchPoint* p = getPoint(oldId);
        if (!p) return -1;
        const int nid = addPoint(p->pos + offset);   // may reallocate m_points: p is dead after
        remap[oldId] = nid;
        made.points.insert(nid);
        return nid;
    };
    // Snapshot the element lists: adding to the sketch can reallocate them.
    const auto lines = m_lines;
    const auto circles = m_circles;
    const auto arcs = m_arcs;
    const auto splines = m_splines;
    for (int id : src.points) copyPt(id);
    for (const auto& l : lines) {
        if (!src.lines.count(l.id)) continue;
        const int s = copyPt(l.startPointId), e = copyPt(l.endPointId);
        if (s < 0 || e < 0 || s == e) continue;
        const int nl = addLine(s, e);
        setElementOrigin(nl, l.id);
        if (l.isConstruction) setElementConstruction(nl, true);
        made.lines.insert(nl);
    }
    for (const auto& c : circles) {
        if (!src.circles.count(c.id)) continue;
        const int ctr = copyPt(c.centerPointId);
        if (ctr < 0) continue;
        const int nc = addCircle(ctr, c.radius);
        setElementOrigin(nc, c.id);
        if (c.isConstruction) setElementConstruction(nc, true);
        made.circles.insert(nc);
    }
    for (const auto& a : arcs) {
        if (!src.arcs.count(a.id)) continue;
        const int ctr = copyPt(a.centerPointId);
        const int s = copyPt(a.startPointId), e = copyPt(a.endPointId);
        if (ctr < 0 || s < 0 || e < 0) continue;
        const int na = addArc(ctr, s, e, a.radius);
        setElementOrigin(na, a.id);
        if (a.isConstruction) setElementConstruction(na, true);
        made.arcs.insert(na);
    }
    for (const auto& sp : splines) {
        if (!src.splines.count(sp.id)) continue;
        std::vector<int> cps;
        for (int cp : sp.controlPointIds) {
            const int n = copyPt(cp);
            if (n >= 0) cps.push_back(n);
        }
        if (cps.size() < 2) continue;
        const int ns = addSpline(cps);
        setElementOrigin(ns, sp.id);
        if (sp.isConstruction) setElementConstruction(ns, true);
        made.splines.insert(ns);
    }
    // A polygon whose edges were all copied is copied AS a polygon, so the copy still
    // edits by sides / size instead of turning into plain lines.
    for (int pid : copyPolygonRecords(polygonsMadeOf(src.lines),
                                      [&](int id) { return copyPt(id); }))
        made.polygons.insert(pid);
    return made;
}

float Sketch::distanceToArc(const SketchArc& arc, glm::vec2 p) const {
    const SketchPoint* c = getPoint(arc.centerPointId);
    const SketchPoint* s = getPoint(arc.startPointId);
    const SketchPoint* e = getPoint(arc.endPointId);
    if (!c || !s || !e) return std::numeric_limits<float>::infinity();
    const float twoPi = 2.0f * static_cast<float>(M_PI);
    auto wrap = [&](float a) { while (a < 0.0f) a += twoPi; while (a >= twoPi) a -= twoPi; return a; };
    const glm::vec2 v = p - c->pos;
    const float startA = std::atan2(s->pos.y - c->pos.y, s->pos.x - c->pos.x);
    const float sweep  = wrap(std::atan2(e->pos.y - c->pos.y, e->pos.x - c->pos.x) - startA);
    const float at     = wrap(std::atan2(v.y, v.x) - startA);
    const bool full    = sweep < 1e-5f;                 // start == end: the whole circle
    if (full || at <= sweep)
        return std::abs(glm::length(v) - static_cast<float>(arc.radius));
    return std::min(glm::distance(p, s->pos), glm::distance(p, e->pos));
}

int Sketch::addArc(int centerPtId, int startPtId, int endPtId, double radius) {
    SketchArc arc;
    arc.id = nextId();
    arc.centerPointId = centerPtId;
    arc.startPointId = startPtId;
    arc.endPointId = endPtId;
    arc.radius = radius;
    arc.isConstruction = false;
    m_arcs.push_back(arc);
    return arc.id;
}

int Sketch::addSpline(const std::vector<int>& controlPointIds) {
    SketchSpline spline;
    spline.id = nextId();
    spline.controlPointIds = controlPointIds;
    spline.isConstruction = false;
    m_splines.push_back(spline);
    return spline.id;
}

bool Sketch::appendSplineControlPoint(int splineId, int pointId) {
    for (auto& sp : m_splines)
        if (sp.id == splineId) {
            sp.controlPointIds.push_back(pointId);
            return true;
        }
    return false;
}

bool Sketch::popSplineControlPoint(int splineId) {
    for (auto& sp : m_splines)
        if (sp.id == splineId) {
            if (sp.controlPointIds.size() <= 2) return false;
            sp.controlPointIds.pop_back();
            return true;
        }
    return false;
}

int Sketch::addPolygon(int centerPtId, double radius, int sides, double rotationRad) {
    SketchPolygon polygon;
    polygon.id = nextId();
    polygon.centerPointId = centerPtId;
    polygon.radius = radius;
    polygon.sides = sides;

    const SketchPoint* center = getPoint(centerPtId);
    if (!center) return -1;
    // COPY the centre position - `center` points INTO m_points, and the
    // addPoint calls below reallocate that vector. The dangling pointer
    // produced vertices missing the centre offset or at ±1e26 ("many
    // meters long"), and only on the FIRST polygon per session: the first
    // commit grows the vector past capacity; after an undo the capacity
    // remains, the retry doesn't reallocate, and the same clicks succeed.
    const glm::vec2 centerPos = center->pos;

    // Create N vertex points evenly spaced around center. The first vertex
    // lands at angle `rotationRad` so the caller can align it with the cursor
    // direction - used by SketchTool to snap a corner of the polygon to the
    // grid (the first vertex is exactly under the snapped cursor).
    for (int i = 0; i < sides; ++i) {
        double angle = rotationRad + 2.0 * M_PI * i / sides;
        float vx = centerPos.x + static_cast<float>(radius * std::cos(angle));
        float vy = centerPos.y + static_cast<float>(radius * std::sin(angle));
        int ptId = addPoint(glm::vec2(vx, vy));
        polygon.vertexPointIds.push_back(ptId);
    }

    // Create N lines connecting consecutive vertices (closing the loop)
    for (int i = 0; i < sides; ++i) {
        int startPtId = polygon.vertexPointIds[i];
        int endPtId = polygon.vertexPointIds[(i + 1) % sides];
        int lineId = addLine(startPtId, endPtId);
        polygon.lineIds.push_back(lineId);
    }

    polygon.isConstruction = false;
    m_polygons.push_back(polygon);
    return polygon.id;
}

std::vector<SketchPolygon> Sketch::polygonsMadeOf(const std::set<int>& lineIds) const {
    std::vector<SketchPolygon> out;
    for (const auto& p : m_polygons) {
        if (p.lineIds.empty()) continue;
        bool whole = true;
        for (int l : p.lineIds) if (!lineIds.count(l)) { whole = false; break; }
        if (whole) out.push_back(p);
    }
    return out;
}

int Sketch::lineBetween(int a, int b) const {
    for (const auto& l : m_lines)
        if ((l.startPointId == a && l.endPointId == b) || (l.startPointId == b && l.endPointId == a))
            return l.id;
    return -1;
}

std::vector<int> Sketch::copyPolygonRecords(const std::vector<SketchPolygon>& src,
                                            const std::function<int(int)>& mapPoint) {
    std::vector<int> made;
    for (const auto& p : src) {
        if (p.vertexPointIds.size() < 3 || p.vertexPointIds.size() != p.lineIds.size()) continue;
        SketchPolygon np;
        np.centerPointId = mapPoint(p.centerPointId);
        np.radius = p.radius;
        np.sides = p.sides;
        np.isConstruction = p.isConstruction;
        bool ok = np.centerPointId >= 0;
        for (int v : p.vertexPointIds) {
            const int nv = ok ? mapPoint(v) : -1;
            if (nv < 0) { ok = false; break; }
            np.vertexPointIds.push_back(nv);
        }
        if (!ok) continue;
        const size_t n = np.vertexPointIds.size();
        for (size_t i = 0; i < n && ok; ++i) {
            const int nl = lineBetween(np.vertexPointIds[i], np.vertexPointIds[(i + 1) % n]);
            if (nl < 0) ok = false; else np.lineIds.push_back(nl);
        }
        if (!ok) continue;
        np.id = nextId();
        m_polygons.push_back(np);
        made.push_back(np.id);
    }
    return made;
}

int Sketch::addRectangle(glm::vec2 corner1, glm::vec2 corner2) {
    // Create 4 corner points
    glm::vec2 c1 = corner1;
    glm::vec2 c2 = glm::vec2(corner2.x, corner1.y);
    glm::vec2 c3 = corner2;
    glm::vec2 c4 = glm::vec2(corner1.x, corner2.y);

    int p1 = addPoint(c1);
    int p2 = addPoint(c2);
    int p3 = addPoint(c3);
    int p4 = addPoint(c4);

    // Create 4 lines forming a closed rectangle
    int firstLineId = addLine(p1, p2);
    int l2 = addLine(p2, p3);
    int l3 = addLine(p3, p4);
    int l4 = addLine(p4, p1);

    // Keep the rectangle rigid: top/bottom horizontal, sides vertical. Without
    // these a later dimension (e.g. a 2 mm gap to another edge) lets the naive
    // relaxation solver skew the box into a parallelogram, since nothing holds
    // its sides square. p1→p2 and p3→p4 are horizontal; p2→p3 and p4→p1 vertical.
    auto addC = [&](ConstraintType t, int a) {
        Constraint c; c.id = 0; c.type = t; c.entityA = a; c.entityB = -1;
        c.isSatisfied = true; addConstraint(c);
    };
    addC(ConstraintType::Horizontal, firstLineId);
    addC(ConstraintType::Horizontal, l3);
    addC(ConstraintType::Vertical, l2);
    addC(ConstraintType::Vertical, l4);

    // Width/height as Distance constraints between the corner points, added
    // unconditionally - not only when a size was typed - so a click-and-drag
    // rectangle is just as editable from the History panel as a typed one
    // (the Radius equivalent for circles is handleCircleTool; rectangles had
    // no such counterpart before, only the read-only H/V rows above).
    auto addDistance = [&](int a, int b) {
        Constraint c; c.id = 0; c.type = ConstraintType::Distance;
        c.entityA = a; c.entityB = b;
        c.value = glm::length(getPoint(b)->pos - getPoint(a)->pos);
        c.isSatisfied = true; addConstraint(c);
    };
    addDistance(p1, p2); // width
    addDistance(p2, p3); // height

    return firstLineId;
}

int Sketch::addRotatedRectangle(const glm::vec2 corners[4]) {
    int p[4];
    for (int i = 0; i < 4; ++i) p[i] = addPoint(corners[i]);
    int l[4];
    for (int i = 0; i < 4; ++i) l[i] = addLine(p[i], p[(i + 1) % 4]);

    // No Horizontal / Vertical here - the sides are not axis-aligned. Square
    // corners instead (three are enough, the fourth follows), so a later
    // dimension cannot skew the box into a parallelogram.
    auto addPerp = [&](int a, int b) {
        Constraint c; c.id = 0; c.type = ConstraintType::Perpendicular;
        c.entityA = a; c.entityB = b; c.isSatisfied = true; addConstraint(c);
    };
    addPerp(l[0], l[1]);
    addPerp(l[1], l[2]);
    addPerp(l[2], l[3]);
    auto addDistance = [&](int a, int b) {
        Constraint c; c.id = 0; c.type = ConstraintType::Distance;
        c.entityA = a; c.entityB = b;
        c.value = glm::length(getPoint(b)->pos - getPoint(a)->pos);
        c.isSatisfied = true; addConstraint(c);
    };
    addDistance(p[0], p[1]);   // width
    addDistance(p[1], p[2]);   // height
    return l[0];
}

// Element access

const std::vector<SketchLine>& Sketch::getLines() const {
    return m_lines;
}

const std::vector<SketchCircle>& Sketch::getCircles() const {
    return m_circles;
}

const std::vector<SketchArc>& Sketch::getArcs() const {
    return m_arcs;
}

const std::vector<SketchSpline>& Sketch::getSplines() const {
    return m_splines;
}

namespace {
// Centripetal Catmull-Rom point on the span p1->p2 at local t in [0,1].
// LOCAL control: each span only sees its two neighbours, so the curve
// hugs the clicked points instead of ballooning the way a global C2
// interpolation does around sparse points and closed seams (Steve's
// "the math is just a little off / it ends weird" vase).
glm::vec2 catmullRomPoint(glm::vec2 p0, glm::vec2 p1, glm::vec2 p2,
                          glm::vec2 p3, float t) {
    auto tj = [](float ti, glm::vec2 a, glm::vec2 b) {
        float d = glm::length(b - a);
        return ti + std::sqrt(std::max(d, 1e-6f));
    };
    float t0 = 0.0f;
    float t1 = tj(t0, p0, p1);
    float t2 = tj(t1, p1, p2);
    float t3 = tj(t2, p2, p3);
    float tt = t1 + (t2 - t1) * t;
    auto lp = [](glm::vec2 a, glm::vec2 b, float u) {
        return a * (1.0f - u) + b * u;
    };
    glm::vec2 A1 = lp(p0, p1, (tt - t0) / std::max(t1 - t0, 1e-6f));
    glm::vec2 A2 = lp(p1, p2, (tt - t1) / std::max(t2 - t1, 1e-6f));
    glm::vec2 A3 = lp(p2, p3, (tt - t2) / std::max(t3 - t2, 1e-6f));
    glm::vec2 B1 = lp(A1, A2, (tt - t0) / std::max(t2 - t0, 1e-6f));
    glm::vec2 B2 = lp(A2, A3, (tt - t1) / std::max(t3 - t1, 1e-6f));
    return lp(B1, B2, (tt - t1) / std::max(t2 - t1, 1e-6f));
}
// Exact C2 interpolant through pts (used when a spline is marked isC2 or has
// a Tangent/G2 end condition). Memoised per thread on pts + closed + conds.
Handle(Geom_BSplineCurve) exactSplineInterpolantUncached(
    const std::vector<glm::dvec3>& pts, bool closed,
    std::vector<double>& params,
    const std::vector<fitspline::Constraint>* conds) {
    params.clear();
    const int n = static_cast<int>(pts.size());
    if (n < 2) return nullptr;
    const int chords = closed ? n : n - 1;
    std::vector<double> chord(static_cast<size_t>(chords));
    double total = 0.0;
    for (int i = 0; i < chords; ++i) {
        chord[static_cast<size_t>(i)] =
            glm::length(pts[static_cast<size_t>((i + 1) % n)] - pts[static_cast<size_t>(i)]);
        total += chord[static_cast<size_t>(i)];
    }
    if (total < 1e-12) return nullptr;
    params.reserve(static_cast<size_t>(n) + 1);
    params.push_back(0.0);
    double acc = 0.0;
    for (int i = 0; i < chords; ++i) {
        acc += chord[static_cast<size_t>(i)];
        params.push_back(acc / total);
    }
    try {
        if (closed && n >= 3) {
            params.back() = 1.0;
            Handle(TColgp_HArray1OfPnt) arr = new TColgp_HArray1OfPnt(1, n);
            Handle(TColStd_HArray1OfReal) prm = new TColStd_HArray1OfReal(1, n + 1);
            for (int i = 0; i < n; ++i) {
                arr->SetValue(i + 1, gp_Pnt(pts[static_cast<size_t>(i)].x,
                                            pts[static_cast<size_t>(i)].y,
                                            pts[static_cast<size_t>(i)].z));
                prm->SetValue(i + 1, params[static_cast<size_t>(i)]);
            }
            prm->SetValue(n + 1, params.back());
            GeomAPI_Interpolate ip(arr, prm, Standard_True, 1e-7);
            ip.Perform();
            return ip.IsDone() ? ip.Curve() : nullptr;
        }
        const bool constrained = conds && !conds->empty();
        if (constrained || n <= 40) {
            const std::vector<fitspline::Constraint> empty;
            fitspline::Curve c;
            if (!fitspline::interpolate(pts, constrained ? *conds : empty, 3, c))
                return nullptr;
            Handle(Geom_BSplineCurve) curve = fitspline::toOcct(c);
            if (!curve.IsNull()) params = c.params;
            return curve;
        }
        Handle(TColgp_HArray1OfPnt) arr = new TColgp_HArray1OfPnt(1, n);
        Handle(TColStd_HArray1OfReal) prm = new TColStd_HArray1OfReal(1, n);
        for (int i = 0; i < n; ++i) {
            arr->SetValue(i + 1, gp_Pnt(pts[static_cast<size_t>(i)].x,
                                        pts[static_cast<size_t>(i)].y,
                                        pts[static_cast<size_t>(i)].z));
            prm->SetValue(i + 1, params[static_cast<size_t>(i)]);
        }
        GeomAPI_Interpolate ip(arr, prm, Standard_False, 1e-7);
        ip.Perform();
        return ip.IsDone() ? ip.Curve() : nullptr;
    } catch (...) {
        return nullptr;
    }
}

Handle(Geom_BSplineCurve) exactSplineInterpolant(
    const std::vector<glm::dvec3>& pts, bool closed,
    std::vector<double>& params,
    const std::vector<fitspline::Constraint>* conds = nullptr) {
    static const std::vector<fitspline::Constraint> kEmpty;
    const std::vector<fitspline::Constraint>& keyConds = conds ? *conds : kEmpty;
    struct Entry {
        std::vector<glm::dvec3> pts;
        bool closed = false;
        std::vector<fitspline::Constraint> conds;
        Handle(Geom_BSplineCurve) curve;
        std::vector<double> params;
    };
    thread_local std::vector<Entry> cache;
    for (const Entry& e : cache) {
        if (e.closed == closed && e.pts == pts && e.conds == keyConds) {
            params = e.params;
            return e.curve;
        }
    }
    Handle(Geom_BSplineCurve) c =
        exactSplineInterpolantUncached(pts, closed, params, conds);
    if (cache.size() >= 64) cache.erase(cache.begin());
    cache.push_back({pts, closed, keyConds, c, params});
    return c;
}

std::vector<fitspline::Constraint> build2DEndConditions(
    const std::vector<glm::dvec3>& pts3,
    const SplineEndCondition& startCond,
    const SplineEndCondition& endCond) {
    std::vector<fitspline::Constraint> conds;
    if ((!startCond.active && !endCond.active) || pts3.size() < 2) return conds;
    double chord = 0.0;
    for (size_t k = 1; k < pts3.size(); ++k)
        chord += glm::length(pts3[k] - pts3[k - 1]);
    if (chord < 1e-12) return conds;
    auto push = [&](bool isStart, const SplineEndCondition& c) {
        fitspline::Constraint fc;
        fc.index = isStart ? 0 : static_cast<int>(pts3.size()) - 1;
        fc.d1 = glm::dvec3(c.dir.x, c.dir.y, 0.0) * chord;
        if (c.g2)
            fc.d2 = glm::dvec3(c.normal.x, c.normal.y, 0.0) * (c.curvature * chord * chord);
        conds.push_back(fc);
    };
    if (startCond.active) push(true, startCond);
    if (endCond.active) push(false, endCond);
    return conds;
}

} // anonymous

std::vector<glm::vec2> Sketch::interpolate2D(const std::vector<glm::vec2>& ctrl,
                                             int segsPerSpan, bool closed,
                                             std::vector<int>* spanStartIdx,
                                             const SplineEndCondition& startCond,
                                             const SplineEndCondition& endCond,
                                             bool useC2) {
    int n = static_cast<int>(ctrl.size());
    if (spanStartIdx) spanStartIdx->clear();
    if (n < 2) return ctrl;
    const bool wantExact = useC2 || (!closed && (startCond.active || endCond.active));
    if (wantExact) {
        constexpr float kTargetSegMm = 0.4f;
        constexpr int kMaxSegsPerSpan = 200;
        const int spans = closed ? n : n - 1;
        auto at = [&](int i) -> glm::vec2 {
            return closed ? ctrl[((i % n) + n) % n] : ctrl[i];
        };
        std::vector<glm::dvec3> pts3;
        pts3.reserve(static_cast<size_t>(n));
        for (const glm::vec2& p : ctrl) pts3.emplace_back(p.x, p.y, 0.0);
        const std::vector<fitspline::Constraint> conds =
            closed ? std::vector<fitspline::Constraint>{}
                   : build2DEndConditions(pts3, startCond, endCond);
        std::vector<double> params;
        Handle(Geom_BSplineCurve) curve = exactSplineInterpolant(
            pts3, closed && n >= 3, params, conds.empty() ? nullptr : &conds);
        const bool smooth = !curve.IsNull() && params.size() == static_cast<size_t>(spans) + 1;
        std::vector<glm::vec2> out;
        out.reserve(static_cast<size_t>(spans) * segsPerSpan + 1);
        for (int s = 0; s < spans; ++s) {
            const float spanLen = glm::length(at(s + 1) - at(s));
            const int segs = std::clamp(
                static_cast<int>(std::ceil(spanLen / kTargetSegMm)),
                segsPerSpan, kMaxSegsPerSpan);
            if (spanStartIdx) spanStartIdx->push_back(static_cast<int>(out.size()));
            for (int i = 0; i < segs; ++i) {
                if (i == 0) {
                    out.push_back(at(s));
                } else if (smooth) {
                    const double u = params[static_cast<size_t>(s)] +
                                     (params[static_cast<size_t>(s + 1)] -
                                      params[static_cast<size_t>(s)]) *
                                         (static_cast<double>(i) / segs);
                    const gp_Pnt q = curve->Value(u);
                    out.emplace_back(static_cast<float>(q.X()), static_cast<float>(q.Y()));
                } else {
                    const float t = static_cast<float>(i) / segs;
                    out.push_back(at(s) * (1.0f - t) + at(s + 1) * t);
                }
            }
        }
        if (spanStartIdx) spanStartIdx->push_back(static_cast<int>(out.size()));
        out.push_back(closed ? ctrl[0] : ctrl[n - 1]);
        return out;
    }
    auto at = [&](int i) -> glm::vec2 {
        if (closed) return ctrl[((i % n) + n) % n];
        // Open ends: reflect the end point through its neighbour for a
        // natural phantom tangent.
        if (i < 0) return ctrl[0] * 2.0f - ctrl[1];
        if (i >= n) return ctrl[n - 1] * 2.0f - ctrl[n - 2];
        return ctrl[i];
    };
    // `segsPerSpan` is a per-caller MINIMUM, not the actual count: a control
    // point pair a handful of mm apart (anywhere someone clicks close
    // together, e.g. SketchTool's freehand spline) wants exactly that many:
    // fine at any zoom, cheap to redraw every frame. But a span can also be
    // much longer than that - recoverSketchLoop's Douglas-Peucker thinning
    // keeps a control point only where the traced boundary actually turns,
    // so a gently curving stretch of a real part's outline can go many mm
    // between kept points. A fixed segment count there stops looking like a
    // curve at all once zoomed in past a few chords - the same shape of bug
    // as a JPEG's 8x8 blocks: fine from a distance, a grid up close. Scale
    // the segment count up by the span's own control-to-control distance so
    // the chord length stays bounded regardless of how sparse the control
    // points are; the cap keeps one absurdly long or degenerate span from
    // making a single redraw expensive.
    constexpr float kTargetSegMm = 0.4f;
    constexpr int kMaxSegsPerSpan = 200;
    int spans = closed ? n : n - 1;
    std::vector<glm::vec2> out;
    out.reserve(spans * segsPerSpan + 1);
    for (int s = 0; s < spans; ++s) {
        const float spanLen = glm::length(at(s + 1) - at(s));
        const int segs = std::clamp(
            static_cast<int>(std::ceil(spanLen / kTargetSegMm)),
            segsPerSpan, kMaxSegsPerSpan);
        if (spanStartIdx) spanStartIdx->push_back(static_cast<int>(out.size()));
        for (int i = 0; i < segs; ++i) {
            float t = static_cast<float>(i) / segs;
            // The curve passes through the point, but computing it there comes out a
            // rounding error (1e-6 mm) away - enough for a wire builder to say the
            // next spline, which starts on the point itself, does not touch (#222).
            out.push_back(i == 0 ? at(s)
                                 : catmullRomPoint(at(s - 1), at(s), at(s + 1),
                                                   at(s + 2), t));
        }
    }
    if (spanStartIdx) spanStartIdx->push_back(static_cast<int>(out.size()));
    out.push_back(closed ? ctrl[0] : ctrl[n - 1]);
    return out;
}

std::vector<CurvatureCombSample> Sketch::curvatureComb2D(
    const std::vector<glm::vec2>& ctrl, int samplesPerSpan, bool closed,
    const SplineEndCondition& startCond, const SplineEndCondition& endCond,
    bool useC2) {
    std::vector<CurvatureCombSample> out;
    const int n = static_cast<int>(ctrl.size());
    if (n < 2 || samplesPerSpan < 1) return out;
    const bool wantExact = useC2 || (!closed && (startCond.active || endCond.active));
    if (wantExact) {
        const int spans = closed ? n : n - 1;
        std::vector<glm::dvec3> pts3;
        pts3.reserve(static_cast<size_t>(n));
        for (const glm::vec2& p : ctrl) pts3.emplace_back(p.x, p.y, 0.0);
        const std::vector<fitspline::Constraint> conds =
            closed ? std::vector<fitspline::Constraint>{}
                   : build2DEndConditions(pts3, startCond, endCond);
        std::vector<double> params;
        Handle(Geom_BSplineCurve) curve = exactSplineInterpolant(
            pts3, closed && n >= 3, params, conds.empty() ? nullptr : &conds);
        if (!curve.IsNull() && params.size() == static_cast<size_t>(spans) + 1) {
            auto sampleAt = [&](double u) {
                gp_Pnt p; gp_Vec d1, d2;
                curve->D2(u, p, d1, d2);
                const double speed = std::hypot(d1.X(), d1.Y());
                if (speed < 1e-12) return;
                CurvatureCombSample cs;
                cs.point = glm::dvec2(p.X(), p.Y());
                cs.normal = glm::dvec2(-d1.Y(), d1.X()) / speed;
                cs.curvature = (d1.X() * d2.Y() - d1.Y() * d2.X()) / (speed * speed * speed);
                out.push_back(cs);
            };
            out.reserve(static_cast<size_t>(spans) * samplesPerSpan + 1);
            for (int s = 0; s < spans; ++s) {
                const double u0 = params[static_cast<size_t>(s)];
                const double u1 = params[static_cast<size_t>(s + 1)];
                for (int i = 0; i < samplesPerSpan; ++i)
                    sampleAt(u0 + (u1 - u0) * (static_cast<double>(i) / samplesPerSpan));
            }
            sampleAt(params.back());
            return out;
        }
    }
    auto at = [&](int i) -> glm::dvec2 {
        if (closed) return glm::dvec2(ctrl[((i % n) + n) % n]);
        if (i < 0) return glm::dvec2(ctrl[0]) * 2.0 - glm::dvec2(ctrl[1]);
        if (i >= n) return glm::dvec2(ctrl[n - 1]) * 2.0 - glm::dvec2(ctrl[n - 2]);
        return glm::dvec2(ctrl[i]);
    };
    auto evalCR = [](glm::dvec2 p0, glm::dvec2 p1, glm::dvec2 p2,
                     glm::dvec2 p3, double t) -> glm::dvec2 {
        auto tj = [](double ti, glm::dvec2 a, glm::dvec2 b) {
            return ti + std::sqrt(std::max(glm::length(b - a), 1e-12));
        };
        const double t0 = 0.0;
        const double t1 = tj(t0, p0, p1);
        const double t2 = tj(t1, p1, p2);
        const double t3 = tj(t2, p2, p3);
        const double tt = t1 + (t2 - t1) * t;
        auto lp = [](glm::dvec2 a, glm::dvec2 b, double u) {
            return a * (1.0 - u) + b * u;
        };
        const glm::dvec2 A1 = lp(p0, p1, (tt - t0) / std::max(t1 - t0, 1e-12));
        const glm::dvec2 A2 = lp(p1, p2, (tt - t1) / std::max(t2 - t1, 1e-12));
        const glm::dvec2 A3 = lp(p2, p3, (tt - t2) / std::max(t3 - t2, 1e-12));
        const glm::dvec2 B1 = lp(A1, A2, (tt - t0) / std::max(t2 - t0, 1e-12));
        const glm::dvec2 B2 = lp(A2, A3, (tt - t1) / std::max(t3 - t1, 1e-12));
        return lp(B1, B2, (tt - t1) / std::max(t2 - t1, 1e-12));
    };
    const int spans = closed ? n : n - 1;
    out.reserve(static_cast<size_t>(spans) * samplesPerSpan + 1);
    auto sampleSpan = [&](int s, double t) {
        const glm::dvec2 p0 = at(s - 1), p1 = at(s), p2 = at(s + 1), p3 = at(s + 2);
        constexpr double h = 1e-3;
        // One-sided or centered finite difference inside [0, 1] avoids
        // crossing a C1-only Catmull-Rom knot where d2 may jump.
        const double tc = std::clamp(t, h, 1.0 - h);
        const glm::dvec2 pm = evalCR(p0, p1, p2, p3, tc - h);
        const glm::dvec2 p  = evalCR(p0, p1, p2, p3, tc);
        const glm::dvec2 pp = evalCR(p0, p1, p2, p3, tc + h);
        const glm::dvec2 d1 = (pp - pm) / (2.0 * h);
        const glm::dvec2 d2 = (pp - 2.0 * p + pm) / (h * h);
        const double speed = std::hypot(d1.x, d1.y);
        if (speed < 1e-12) return;
        CurvatureCombSample cs;
        cs.point = evalCR(p0, p1, p2, p3, t);
        cs.normal = glm::dvec2(-d1.y, d1.x) / speed;
        cs.curvature = (d1.x * d2.y - d1.y * d2.x) / (speed * speed * speed);
        out.push_back(cs);
    };
    for (int s = 0; s < spans; ++s) {
        for (int i = 0; i < samplesPerSpan; ++i)
            sampleSpan(s, static_cast<double>(i) / samplesPerSpan);
    }
    sampleSpan(spans - 1, 1.0);
    return out;
}

std::vector<CurvatureCombSample> Sketch::curvatureComb(
    const SketchSpline& sp, int samplesPerSpan) const {
    const auto& ids = sp.controlPointIds;
    const bool closedSp = ids.size() > 2 && ids.front() == ids.back();
    std::vector<glm::vec2> ctrl;
    const size_t n = ids.size() - (closedSp ? 1 : 0);
    ctrl.reserve(n);
    for (size_t k = 0; k < n; ++k) {
        const SketchPoint* p = getPoint(ids[k]);
        if (p) ctrl.push_back(p->pos);
    }
    if (ctrl.size() < 2) return {};
    SplineEndCondition startCond, endCond;
    splineEndConditions(sp, startCond, endCond);
    return curvatureComb2D(ctrl, samplesPerSpan, closedSp, startCond, endCond, sp.isC2);
}

// GeomAPI_PointsToBSpline is a least-squares fit whose cost climbs steeply with
// point count. A long traced spline (hundreds of control points, 24+ samples a
// span) hands it >10k points and the UI thread sat in it for minutes (Steve's
// "autumn" trace, 2026-09-30). Keep both ends exactly and thin the interior to
// a cap that still leaves several samples per control span.
static void thinSamplesForFit(std::vector<glm::vec2>& samp, size_t cap = 600) {
    if (samp.size() <= cap || cap < 3) return;
    const size_t stride = (samp.size() + cap - 1) / cap;
    std::vector<glm::vec2> out;
    out.reserve(cap + 2);
    for (size_t i = 0; i < samp.size(); i += stride) out.push_back(samp[i]);
    if (glm::length(out.back() - samp.back()) > 1e-9f) out.push_back(samp.back());
    samp.swap(out);
}

// The farthest any point of `pts` lies from the polyline `line`. Both run the same
// way, so each point is looked for near the last hit first; `enough` is the
// distance that counts as "on it" and ends the search for that point.
static double strayFromPolyline(const std::vector<gp_Pnt>& pts,
                                const std::vector<gp_Pnt>& line, double enough) {
    const size_t segs = line.size() - 1;
    double worst = 0.0;
    size_t hint = 0;
    for (const gp_Pnt& q : pts) {
        double best = std::numeric_limits<double>::max();
        size_t bestAt = hint;
        for (size_t step = 0; step < segs && best > enough; ++step) {
            const size_t i = (hint + step) % segs;
            const gp_Vec ab(line[i], line[i + 1]);
            const double len2 = ab.SquareMagnitude();
            const double t = len2 > 1e-18
                ? std::min(1.0, std::max(0.0, gp_Vec(line[i], q).Dot(ab) / len2)) : 0.0;
            const double d = q.Distance(line[i].Translated(ab * t));
            if (d < best) { best = d; bestAt = i; }
        }
        hint = bestAt;
        worst = std::max(worst, best);
    }
    return worst;
}

// How far `curve` strays from the samples it was made from. Measured both ways: a
// curve can also race across a shortcut between two sample steps, and then only
// the samples it left out show it.
static double strayFromSamples(const Handle(Geom_BSplineCurve)& curve,
                               const std::vector<gp_Pnt>& ref, double enough) {
    const int n = static_cast<int>(std::min<size_t>(4000, std::max<size_t>(64, 3 * ref.size())));
    const double u0 = curve->FirstParameter(), u1 = curve->LastParameter();
    std::vector<gp_Pnt> along;
    along.reserve(static_cast<size_t>(n) + 1);
    for (int k = 0; k <= n; ++k) along.push_back(curve->Value(u0 + (u1 - u0) * k / n));
    return std::max(strayFromPolyline(along, ref, enough),
                    strayFromPolyline(ref, along, enough));
}

// The B-spline edge curve for a sampled sketch spline.
//
// GeomAPI_PointsToBSpline is asked for 1e-3 mm, but it does not promise it: on a
// long spline (an offset one, with many tight bends) it can run out of room and
// hand back a curve that swings millimetres - in the worst case hundreds of them -
// away from the points, while still reporting success. The face built on such a
// curve crosses itself, and Extrude on it closed the program (#222). So the result
// is measured against the samples, and when it has strayed the points are
// interpolated instead, which stays on them. A good fit is used as before: it has
// far fewer poles, which the booleans downstream are glad of.
static Handle(Geom_BSplineCurve) curveThroughSamples(const std::vector<gp_Pnt>& full,
                                                     const std::vector<gp_Pnt>& thinned) {
    if (thinned.size() < 2 || full.size() < 2) return nullptr;
    constexpr double kStray = 0.02;
    // Both makers can end a hair (1e-6 mm) off the point asked for. The next edge
    // starts exactly there, and a wire builder leaves out an edge that does not
    // touch the last one, so put the end poles where they belong.
    auto pinned = [&](const Handle(Geom_BSplineCurve)& c) {
        if (!c.IsNull()) {
            c->SetPole(1, thinned.front());
            c->SetPole(c->NbPoles(), thinned.back());
        }
        return c;
    };
    Handle(Geom_BSplineCurve) fitted;
    double fittedStray = std::numeric_limits<double>::max();
    try {
        TColgp_Array1OfPnt arr(1, static_cast<int>(thinned.size()));
        for (size_t k = 0; k < thinned.size(); ++k)
            arr.SetValue(static_cast<int>(k) + 1, thinned[k]);
        const int degMin = std::min(3, static_cast<int>(thinned.size()) - 1);
        GeomAPI_PointsToBSpline fit(arr, degMin, 8, GeomAbs_C2, 1.0e-3);
        if (fit.IsDone()) {
            fitted = fit.Curve();
            fittedStray = strayFromSamples(fitted, full, kStray);
        }
    } catch (...) { fitted.Nullify(); }
    if (!fitted.IsNull() && fittedStray <= kStray) return pinned(fitted);

    try {
        std::vector<gp_Pnt> pts;          // the interpolator refuses repeated points
        for (const gp_Pnt& q : thinned)
            if (pts.empty() || q.Distance(pts.back()) > 1e-5) pts.push_back(q);
        if (pts.size() < 2) return pinned(fitted);
        pts.back() = thinned.back();      // the end is shared with the next edge
        Handle(TColgp_HArray1OfPnt) arr = new TColgp_HArray1OfPnt(1, static_cast<int>(pts.size()));
        for (size_t k = 0; k < pts.size(); ++k) arr->SetValue(static_cast<int>(k) + 1, pts[k]);
        GeomAPI_Interpolate ip(arr, Standard_False, 1e-7);
        ip.Perform();
        // Heavily thinned traces stray a little either way; only a clear gain is
        // worth the extra poles.
        if (ip.IsDone() && (fitted.IsNull() ||
                            strayFromSamples(ip.Curve(), full, kStray) < 0.5 * fittedStray))
            return pinned(ip.Curve());
    } catch (...) {}
    return pinned(fitted);
}

std::vector<glm::vec2> Sketch::sampleSpline2D(const SketchSpline& sp,
                                              int segsPerSpan,
                                              std::vector<int>* ctrlSampleIdx,
                                              std::vector<int>* ctrlIds) const {
    if (ctrlSampleIdx) ctrlSampleIdx->clear();
    if (ctrlIds) ctrlIds->clear();
    const auto& ids = sp.controlPointIds;
    bool closedSp = ids.size() > 2 && ids.front() == ids.back();
    std::vector<glm::vec2> ctrl;
    std::vector<int> usedIds;
    ctrl.reserve(ids.size());
    size_t n = ids.size() - (closedSp ? 1 : 0);
    for (size_t k = 0; k < n; ++k) {
        const SketchPoint* p = getPoint(ids[k]);
        // SKIP a dangling control-point id instead of truncating: returning
        // the partial RAW control polygon (old behaviour) collapsed a whole
        // spline to a tiny un-interpolated stub whenever one referenced point
        // was gone - every classification against it then missed by miles.
        if (!p) continue;
        ctrl.push_back(p->pos);
        usedIds.push_back(ids[k]);
    }
    if (ctrl.size() < 2) return {};
    SplineEndCondition startCond, endCond;
    splineEndConditions(sp, startCond, endCond);
    if (!ctrlSampleIdx && !ctrlIds)
        return interpolate2D(ctrl, segsPerSpan, closedSp, nullptr, startCond, endCond, sp.isC2);
    std::vector<glm::vec2> out =
        interpolate2D(ctrl, segsPerSpan, closedSp, ctrlSampleIdx, startCond, endCond, sp.isC2);
    if (ctrlIds) {
        *ctrlIds = usedIds;
        if (closedSp) ctrlIds->push_back(usedIds.front());
    }
    return out;
}

// --- Spline Tangent/G2 contacts ---------------------------------------------

namespace {

struct CurveContact {
    bool valid = false;
    glm::dvec2 point{0.0};
    glm::dvec2 tangent{0.0};
    double curvature = 0.0;
    glm::dvec2 normal{0.0};
};

bool mengerCurvature(const glm::dvec2& a, const glm::dvec2& b,
                     const glm::dvec2& c, double& kappa, glm::dvec2& toCenter) {
    const glm::dvec2 ab = b - a, bc = c - b, ac = c - a;
    const double lab = glm::length(ab), lbc = glm::length(bc), lac = glm::length(ac);
    if (lab < 1e-12 || lbc < 1e-12 || lac < 1e-12) return false;
    const double cross = ab.x * bc.y - ab.y * bc.x;
    kappa = 2.0 * std::abs(cross) / (lab * lbc * lac);
    const glm::dvec2 travel = ac / lac;
    toCenter = (cross > 0.0) ? glm::dvec2(-travel.y, travel.x)
                             : glm::dvec2(travel.y, -travel.x);
    return true;
}

CurveContact curveContact(const Sketch& sk, int curveId, glm::vec2 probe) {
    CurveContact out;
    const glm::dvec2 p(probe.x, probe.y);
    for (const auto& line : sk.getLines()) {
        if (line.id != curveId) continue;
        const SketchPoint* a = sk.getPoint(line.startPointId);
        const SketchPoint* b = sk.getPoint(line.endPointId);
        if (!a || !b) return out;
        const glm::dvec2 dir = glm::dvec2(b->pos.x, b->pos.y) - glm::dvec2(a->pos.x, a->pos.y);
        const double len = glm::length(dir);
        if (len < 1e-12) return out;
        out.tangent = dir / len;
        out.point = glm::dvec2(a->pos.x, a->pos.y) +
                    out.tangent * glm::dot(p - glm::dvec2(a->pos.x, a->pos.y), out.tangent);
        out.curvature = 0.0;
        out.normal = glm::dvec2(0.0);
        out.valid = true;
        return out;
    }
    for (const auto& circle : sk.getCircles()) {
        if (circle.id != curveId) continue;
        const SketchPoint* c = sk.getPoint(circle.centerPointId);
        if (!c || circle.radius <= 0.0) return out;
        glm::dvec2 radial = p - glm::dvec2(c->pos.x, c->pos.y);
        if (glm::length(radial) < 1e-12) radial = glm::dvec2(1.0, 0.0);
        radial = glm::normalize(radial);
        out.point = glm::dvec2(c->pos.x, c->pos.y) + radial * circle.radius;
        out.tangent = glm::dvec2(-radial.y, radial.x);
        out.curvature = 1.0 / circle.radius;
        out.normal = -radial;
        out.valid = true;
        return out;
    }
    for (const auto& arc : sk.getArcs()) {
        if (arc.id != curveId) continue;
        const SketchPoint* c = sk.getPoint(arc.centerPointId);
        if (!c || arc.radius <= 0.0) return out;
        glm::dvec2 radial = p - glm::dvec2(c->pos.x, c->pos.y);
        if (glm::length(radial) < 1e-12) radial = glm::dvec2(1.0, 0.0);
        radial = glm::normalize(radial);
        out.point = glm::dvec2(c->pos.x, c->pos.y) + radial * arc.radius;
        out.tangent = glm::dvec2(-radial.y, radial.x);
        out.curvature = 1.0 / arc.radius;
        out.normal = -radial;
        out.valid = true;
        return out;
    }
    for (const auto& sp : sk.getSplines()) {
        if (sp.id != curveId) continue;
        const auto& ids = sp.controlPointIds;
        const bool closedSp = ids.size() > 2 && ids.front() == ids.back();
        std::vector<glm::vec2> ctrl;
        const size_t nCtrl = ids.size() - (closedSp ? 1 : 0);
        ctrl.reserve(nCtrl);
        for (size_t k = 0; k < nCtrl; ++k) {
            const SketchPoint* cp = sk.getPoint(ids[k]);
            if (cp) ctrl.push_back(cp->pos);
        }
        // Sample free shape without contact conditions to prevent recursion.
        const std::vector<glm::vec2> samp =
            Sketch::interpolate2D(ctrl, 24, closedSp, nullptr, {}, {}, sp.isC2);
        if (samp.size() < 2) return out;
        size_t best = 0;
        double bestD = std::numeric_limits<double>::max();
        for (size_t i = 0; i < samp.size(); ++i) {
            const double d = glm::length(glm::dvec2(samp[i].x, samp[i].y) - p);
            if (d < bestD) { bestD = d; best = i; }
        }
        size_t seg = best;
        glm::dvec2 q(samp[best].x, samp[best].y);
        bestD = glm::length(q - p);
        for (size_t s = (best > 0 ? best - 1 : 0);
             s + 1 < samp.size() && s <= best + 1; ++s) {
            const glm::dvec2 a(samp[s].x, samp[s].y);
            const glm::dvec2 b(samp[s + 1].x, samp[s + 1].y);
            const glm::dvec2 ab = b - a;
            const double len2 = glm::dot(ab, ab);
            if (len2 < 1e-18) continue;
            const double t = std::clamp(glm::dot(p - a, ab) / len2, 0.0, 1.0);
            const glm::dvec2 cand = a + ab * t;
            const double d = glm::length(cand - p);
            if (d < bestD) { bestD = d; seg = s; q = cand; }
        }
        out.point = q;
        out.tangent = glm::dvec2(samp[seg + 1].x - samp[seg].x,
                                 samp[seg + 1].y - samp[seg].y);
        if (glm::length(out.tangent) < 1e-12) return out;
        out.tangent = glm::normalize(out.tangent);
        if (samp.size() >= 3) {
            const size_t mid = std::min(seg + 1, samp.size() - 2);
            const size_t lo = mid > 0 ? mid - 1 : 0;
            const size_t hi = std::min(mid + 1, samp.size() - 1);
            mengerCurvature(glm::dvec2(samp[lo].x, samp[lo].y),
                            glm::dvec2(samp[mid].x, samp[mid].y),
                            glm::dvec2(samp[hi].x, samp[hi].y),
                            out.curvature, out.normal);
        }
        out.valid = true;
        return out;
    }
    return out;
}

int splineContactEnd(const Sketch& sk, int curveId,
                     const SketchPoint* pStart, const SketchPoint* pEnd,
                     CurveContact& outContact) {
    const CurveContact cs = curveContact(sk, curveId, pStart->pos);
    const CurveContact ce = curveContact(sk, curveId, pEnd->pos);
    if (!cs.valid && !ce.valid) return -1;
    const double ds = cs.valid
        ? glm::length(cs.point - glm::dvec2(pStart->pos.x, pStart->pos.y))
        : std::numeric_limits<double>::max();
    const double de = ce.valid
        ? glm::length(ce.point - glm::dvec2(pEnd->pos.x, pEnd->pos.y))
        : std::numeric_limits<double>::max();
    if (cs.valid && ds <= de) { outContact = cs; return pStart->id; }
    outContact = ce;
    return pEnd->id;
}

} // anonymous

void Sketch::splineEndConditions(const SketchSpline& sp,
                                 SplineEndCondition& start,
                                 SplineEndCondition& end) const {
    start = SplineEndCondition();
    end = SplineEndCondition();
    const auto& ids = sp.controlPointIds;
    if (ids.size() < 2) return;
    const bool closedSp = ids.size() > 2 && ids.front() == ids.back();
    if (closedSp) return;
    bool anyContact = false;
    for (const auto& c : m_constraints)
        if ((c.type == ConstraintType::Tangent || c.type == ConstraintType::G2) &&
            c.entityA == sp.id) { anyContact = true; break; }
    if (!anyContact) return;
    const SketchPoint* pStart = getPoint(ids.front());
    const SketchPoint* pEnd = getPoint(ids.back());
    if (!pStart || !pEnd) return;
    std::vector<glm::vec2> ctrl;
    ctrl.reserve(ids.size());
    for (int id : ids) {
        const SketchPoint* cp = getPoint(id);
        if (cp) ctrl.push_back(cp->pos);
    }
    const std::vector<glm::vec2> plain =
        interpolate2D(ctrl, 8, false, nullptr, {}, {}, sp.isC2);
    if (plain.size() < 2) return;
    const glm::dvec2 tanStart(plain[1].x - plain[0].x, plain[1].y - plain[0].y);
    const glm::dvec2 tanEnd(plain.back().x - plain[plain.size() - 2].x,
                            plain.back().y - plain[plain.size() - 2].y);

    for (const auto& c : m_constraints) {
        if (c.type != ConstraintType::Tangent && c.type != ConstraintType::G2)
            continue;
        if (c.entityA != sp.id || c.entityB < 0) continue;
        CurveContact cc;
        const int endId = splineContactEnd(*this, c.entityB, pStart, pEnd, cc);
        if (endId < 0 || !cc.valid) continue;
        const bool atStart = (endId == pStart->id);
        const glm::dvec2& natural = atStart ? tanStart : tanEnd;
        if (glm::length(natural) < 1e-12) continue;
        SplineEndCondition cond;
        cond.active = true;
        cond.g2 = (c.type == ConstraintType::G2);
        cond.dir = cc.tangent;
        if (glm::dot(cond.dir, natural) < 0.0) cond.dir = -cond.dir;
        cond.curvature = cc.curvature;
        cond.normal = cc.normal;
        if (atStart) start = cond;
        else end = cond;
    }
}

void Sketch::enforceSplineContacts() {
    for (auto& c : m_constraints) {
        if (c.type != ConstraintType::Tangent && c.type != ConstraintType::G2)
            continue;
        const SketchSpline* sp = nullptr;
        for (const auto& s : m_splines)
            if (s.id == c.entityA) { sp = &s; break; }
        if (!sp) continue;
        const auto& ids = sp->controlPointIds;
        if (ids.size() < 2 || (ids.size() > 2 && ids.front() == ids.back())) {
            c.isSatisfied = false;
            continue;
        }
        SketchPoint* pStart = findPoint(ids.front());
        SketchPoint* pEnd = findPoint(ids.back());
        if (!pStart || !pEnd) continue;
        CurveContact cc;
        const int endId = splineContactEnd(*this, c.entityB, pStart, pEnd, cc);
        if (endId < 0 || !cc.valid) continue;
        const glm::vec2 contact(static_cast<float>(cc.point.x),
                                static_cast<float>(cc.point.y));
        bool locked = false;
        for (const auto& f : m_constraints)
            if (f.type == ConstraintType::Fixed && f.entityA == endId) {
                locked = true;
                break;
            }
        if (!locked) {
            for (const auto& l : m_lines)
                if (l.id == c.entityB && (l.startPointId == endId || l.endPointId == endId))
                    locked = true;
            for (const auto& a : m_arcs)
                if (a.id == c.entityB && (a.startPointId == endId || a.endPointId == endId))
                    locked = true;
            for (const auto& s : m_splines)
                if (s.id == c.entityB && !s.controlPointIds.empty() &&
                    (s.controlPointIds.front() == endId || s.controlPointIds.back() == endId))
                    locked = true;
        }
        if (!locked) movePoint(endId, contact);
        const SketchPoint* after = getPoint(endId);
        const double dist = glm::length(cc.point - glm::dvec2(after->pos.x, after->pos.y));
        c.isSatisfied = dist < 1e-4;
    }
}

std::vector<fitspline::Constraint> Sketch::worldSplineEndConditions(
    const SketchSpline& sp, const std::vector<glm::dvec3>& pts3) const {
    std::vector<fitspline::Constraint> conds;
    if (pts3.size() < 2) return conds;
    SplineEndCondition sc, ec;
    splineEndConditions(sp, sc, ec);
    if (!sc.active && !ec.active) return conds;
    double chord = 0.0;
    for (size_t k = 1; k < pts3.size(); ++k)
        chord += glm::length(pts3[k] - pts3[k - 1]);
    if (chord < 1e-12) return conds;
    const gp_Ax3& ax = m_plane.Position();
    auto worldDir = [&](const glm::dvec2& d) {
        return glm::dvec3(d.x * ax.XDirection().X() + d.y * ax.YDirection().X(),
                          d.x * ax.XDirection().Y() + d.y * ax.YDirection().Y(),
                          d.x * ax.XDirection().Z() + d.y * ax.YDirection().Z());
    };
    auto push = [&](bool isStart, const SplineEndCondition& c) {
        fitspline::Constraint fc;
        fc.index = isStart ? 0 : static_cast<int>(pts3.size()) - 1;
        fc.d1 = worldDir(c.dir) * chord;
        if (c.g2) fc.d2 = worldDir(c.normal) * (c.curvature * chord * chord);
        conds.push_back(fc);
    };
    if (sc.active) push(true, sc);
    if (ec.active) push(false, ec);
    return conds;
}

Handle(Geom_BSplineCurve) Sketch::splineCurve(std::vector<glm::vec2> samp) const {
    auto world = [&](const std::vector<glm::vec2>& in) {
        std::vector<gp_Pnt> out;
        out.reserve(in.size());
        for (const glm::vec2& q : in) out.push_back(sketchToWorld(q));
        return out;
    };
    const std::vector<gp_Pnt> full = world(samp);
    thinSamplesForFit(samp);
    return curveThroughSamples(full, world(samp));
}

const std::vector<SketchPolygon>& Sketch::getPolygons() const {
    return m_polygons;
}

// Element removal

void Sketch::removeElement(int id) {
    // If `id` already names a live polygon, skip straight to the existing
    // whole-polygon cascade below and skip the ownership scan entirely. This
    // is what makes the redirect below provably terminate in one recursion
    // step: every redirect target is a real m_polygons[i].id, and a call
    // with that id can never re-enter this branch, regardless of what a
    // polygon's centerPointId/vertexPointIds/lineIds claims (self-reference
    // or a cycle between two polygons is normally impossible - ids are
    // unique and machine-generated - but ProjectIO/addRaw*/CombineSketchesOp
    // never validate ids on load or merge, so corrupted/merged data can
    // contain one; without this guard that would stack-overflow instead of
    // just misbehaving).
    bool isPolygonId = std::any_of(m_polygons.begin(), m_polygons.end(),
        [id](const SketchPolygon& p) { return p.id == id; });

    if (!isPolygonId) {
        // A polygon's vertices and edge lines are generated together
        // (addPolygon) and its center point can additionally be an existing,
        // pre-shared point (handlePolygonTool welds onto one via
        // findCoincidentPoint) - either way SketchPolygon (centerPointId +
        // radius + sides) has no valid state for "missing one edge/vertex".
        // Deleting any owned piece by its own id (reachable via ordinary
        // point/line picking - handleSelectTool has no polygon awareness)
        // must delete the whole polygon instead, same as clicking any edge
        // in the Trim tool already does (pickSketchElement's FullDelete
        // case). A point can be the shared center of MORE THAN ONE polygon -
        // collect every owner before touching any of them, so a shared point
        // takes out every polygon that owns it, not just the first found.
        std::vector<int> owningPolygonIds;
        for (const auto& p : m_polygons) {
            bool owned = p.centerPointId == id ||
                std::find(p.vertexPointIds.begin(), p.vertexPointIds.end(), id) !=
                    p.vertexPointIds.end() ||
                std::find(p.lineIds.begin(), p.lineIds.end(), id) !=
                    p.lineIds.end();
            if (owned) owningPolygonIds.push_back(p.id);
        }
        if (!owningPolygonIds.empty()) {
            for (int polyId : owningPolygonIds) removeElement(polyId);
            return;
        }
    }

    m_lines.erase(
        std::remove_if(m_lines.begin(), m_lines.end(),
            [id](const SketchLine& l) { return l.id == id; }),
        m_lines.end());

    m_circles.erase(
        std::remove_if(m_circles.begin(), m_circles.end(),
            [id](const SketchCircle& c) { return c.id == id; }),
        m_circles.end());

    m_arcs.erase(
        std::remove_if(m_arcs.begin(), m_arcs.end(),
            [id](const SketchArc& a) { return a.id == id; }),
        m_arcs.end());

    m_splines.erase(
        std::remove_if(m_splines.begin(), m_splines.end(),
            [id](const SketchSpline& s) { return s.id == id; }),
        m_splines.end());

    // Deleting a polygon must also remove its own edge lines - the renderer
    // draws polygon edges purely via drawLines() over m_lines, so a polygon
    // record erased below with its lines left behind would keep rendering
    // every edge forever.
    for (const auto& p : m_polygons) {
        if (p.id != id) continue;
        std::unordered_set<int> polyLineIds(p.lineIds.begin(), p.lineIds.end());
        m_lines.erase(
            std::remove_if(m_lines.begin(), m_lines.end(),
                [&polyLineIds](const SketchLine& l) { return polyLineIds.count(l.id) != 0; }),
            m_lines.end());
        break;
    }

    m_polygons.erase(
        std::remove_if(m_polygons.begin(), m_polygons.end(),
            [id](const SketchPolygon& p) { return p.id == id; }),
        m_polygons.end());

    m_points.erase(
        std::remove_if(m_points.begin(), m_points.end(),
            [id](const SketchPoint& p) { return p.id == id; }),
        m_points.end());
}

namespace {
// The two lines meeting at `pointId` and nothing else touching it, or false.
struct CornerLines { int l0 = -1, l1 = -1, a = -1, b = -1; };
}

bool Sketch::isRoundableCorner(int pointId) const {
    if (!getPoint(pointId)) return false;
    // Two curve ends meet here: two lines, a line and an arc, or two arcs (#256).
    int n = 0;
    for (const auto& ln : m_lines)
        if (ln.startPointId == pointId || ln.endPointId == pointId) ++n;
    for (const auto& a : m_arcs) {
        if (a.centerPointId == pointId) return false;
        if (a.startPointId == pointId && a.endPointId == pointId) return false;
        if (a.startPointId == pointId || a.endPointId == pointId) ++n;
    }
    if (n != 2) return false;
    for (const auto& c : m_circles)
        if (c.centerPointId == pointId) return false;
    for (const auto& sp : m_splines)
        if (std::find(sp.controlPointIds.begin(), sp.controlPointIds.end(), pointId) != sp.controlPointIds.end())
            return false;
    for (const auto& pg : m_polygons)
        if (pg.centerPointId == pointId) return false;
    return true;
}

bool Sketch::mergePointInto(int dropId, int keepId) {
    if (dropId == keepId || !getPoint(dropId) || !getPoint(keepId)) return false;
    for (const auto& ln : m_lines)
        if ((ln.startPointId == dropId && ln.endPointId == keepId) ||
            (ln.startPointId == keepId && ln.endPointId == dropId)) return false;
    for (const auto& pg : m_polygons) {
        auto owns = [&](int id) {
            return pg.centerPointId == id ||
                   std::find(pg.vertexPointIds.begin(), pg.vertexPointIds.end(), id) !=
                       pg.vertexPointIds.end();
        };
        if (owns(dropId) || owns(keepId)) return false;
    }

    // Constraints between the two points have nothing left to say.
    m_constraints.erase(
        std::remove_if(m_constraints.begin(), m_constraints.end(),
            [&](const Constraint& k) {
                return (k.entityA == dropId && k.entityB == keepId) ||
                       (k.entityA == keepId && k.entityB == dropId);
            }),
        m_constraints.end());

    auto use = [&](int& id) { if (id == dropId) id = keepId; };
    for (auto& ln : m_lines)   { use(ln.startPointId); use(ln.endPointId); }
    for (auto& c  : m_circles) { use(c.centerPointId); }
    for (auto& a  : m_arcs)    { use(a.centerPointId); use(a.startPointId); use(a.endPointId); }
    for (auto& sp : m_splines) { for (int& id : sp.controlPointIds) use(id); }
    for (auto& k  : m_constraints) { use(k.entityA); use(k.entityB); }

    // Two lines that now join the same pair of points are one line.
    std::set<std::pair<int, int>> seen;
    for (auto it = m_lines.begin(); it != m_lines.end();) {
        const auto key = std::minmax(it->startPointId, it->endPointId);
        if (it->startPointId == it->endPointId || !seen.insert(key).second) {
            const int gone = it->id;
            it = m_lines.erase(it);
            m_constraints.erase(
                std::remove_if(m_constraints.begin(), m_constraints.end(),
                    [&](const Constraint& k) { return k.entityA == gone || k.entityB == gone; }),
                m_constraints.end());
        } else ++it;
    }
    // A constraint that now names one thing twice is meaningless.
    m_constraints.erase(
        std::remove_if(m_constraints.begin(), m_constraints.end(),
            [](const Constraint& k) { return k.entityA >= 0 && k.entityA == k.entityB; }),
        m_constraints.end());

    m_points.erase(
        std::remove_if(m_points.begin(), m_points.end(),
            [dropId](const SketchPoint& p) { return p.id == dropId; }),
        m_points.end());
    return true;
}

int Sketch::detachCircleCenter(int circleId, const std::set<int>& selectedCircles) {
    SketchCircle* circ = nullptr;
    for (auto& c : m_circles) if (c.id == circleId) { circ = &c; break; }
    if (!circ) return -1;
    const int centre = circ->centerPointId;
    const SketchPoint* p = getPoint(centre);
    if (!p) return -1;

    bool shared = false;
    for (const auto& c : m_circles)
        if (c.id != circleId && c.centerPointId == centre && !selectedCircles.count(c.id)) shared = true;
    for (const auto& a : m_arcs)
        if (a.centerPointId == centre || a.startPointId == centre || a.endPointId == centre) shared = true;
    for (const auto& l : m_lines)
        if (l.startPointId == centre || l.endPointId == centre) shared = true;
    for (const auto& sp : m_splines)
        for (int id : sp.controlPointIds) if (id == centre) shared = true;
    for (const auto& pg : m_polygons)
        if (pg.centerPointId == centre) shared = true;
    if (!shared) return -1;

    const int fresh = addPoint(p->pos);
    // The circle keeps nothing of the old point's tie to a curve: it is a centre, not a rim point.
    for (auto& c : m_circles) if (c.id == circleId) c.centerPointId = fresh;
    return fresh;
}

int Sketch::mergePointIfCoincident(int pointId, float tol) {
    const SketchPoint* d = getPoint(pointId);
    if (!d) return -1;
    int target = -1;
    float best = tol;
    for (const auto& p : m_points) {
        if (p.id == pointId) continue;
        const float dist = glm::length(p.pos - d->pos);
        if (dist <= best) { best = dist; target = p.id; }
    }
    if (target < 0 || !mergePointInto(pointId, target)) return -1;
    return target;
}

bool Sketch::joinLinesAt(int pointId, int* newLineId) {
    if (!isRoundableCorner(pointId)) return false;

    int l0 = -1, l1 = -1, a = -1, b = -1;
    bool cons0 = false, cons1 = false, text = false;
    for (const auto& ln : m_lines) {
        if (ln.startPointId != pointId && ln.endPointId != pointId) continue;
        const int other = ln.startPointId == pointId ? ln.endPointId : ln.startPointId;
        text = text || ln.fromText;
        if (l0 < 0) { l0 = ln.id; a = other; cons0 = ln.isConstruction; }
        else        { l1 = ln.id; b = other; cons1 = ln.isConstruction; }
    }
    if (l0 < 0 || l1 < 0 || a == b || text) return false;
    // A polygon owns its vertices and edges: deleting one takes the whole polygon,
    // as it always has.
    for (const auto& pg : m_polygons) {
        if (std::find(pg.vertexPointIds.begin(), pg.vertexPointIds.end(), pointId) != pg.vertexPointIds.end() ||
            std::find(pg.lineIds.begin(), pg.lineIds.end(), l0) != pg.lineIds.end() ||
            std::find(pg.lineIds.begin(), pg.lineIds.end(), l1) != pg.lineIds.end())
            return false;
    }
    // The shortcut would double an existing line.
    for (const auto& ln : m_lines)
        if ((ln.startPointId == a && ln.endPointId == b) ||
            (ln.startPointId == b && ln.endPointId == a)) return false;
    if (!getPoint(a) || !getPoint(b)) return false;

    removeElement(l0);
    removeElement(l1);
    removeElement(pointId);
    // Constraints that named the point or either old line are meaningless now.
    {
        std::unordered_set<int> valid;
        for (const auto& pt : m_points)   valid.insert(pt.id);
        for (const auto& l : m_lines)     valid.insert(l.id);
        for (const auto& c : m_circles)   valid.insert(c.id);
        for (const auto& ar : m_arcs)     valid.insert(ar.id);
        for (const auto& sp : m_splines)  valid.insert(sp.id);
        for (const auto& pg : m_polygons) valid.insert(pg.id);
        m_constraints.erase(
            std::remove_if(m_constraints.begin(), m_constraints.end(),
                [&](const Constraint& k) {
                    return (k.entityA >= 0 && valid.find(k.entityA) == valid.end()) ||
                           (k.entityB >= 0 && valid.find(k.entityB) == valid.end());
                }),
            m_constraints.end());
    }
    const int joined = addLine(a, b);
    if (cons0 && cons1) setElementConstruction(joined, true);
    if (newLineId) *newLineId = joined;
    return true;
}

bool Sketch::roundCorner(int pointId, double size, bool chamfer, std::vector<int>* createdIds) {
    if (!(size > 0.0) || !isRoundableCorner(pointId)) return false;
    for (const auto& a : m_arcs)
        if (a.startPointId == pointId || a.endPointId == pointId)
            return roundCurvedCorner(pointId, size, chamfer, createdIds);

    CornerLines cl;
    bool cons0 = false, cons1 = false;
    for (const auto& ln : m_lines) {
        if (ln.startPointId != pointId && ln.endPointId != pointId) continue;
        const int other = ln.startPointId == pointId ? ln.endPointId : ln.startPointId;
        if (cl.l0 < 0) { cl.l0 = ln.id; cl.a = other; cons0 = ln.isConstruction; }
        else           { cl.l1 = ln.id; cl.b = other; cons1 = ln.isConstruction; }
    }
    const SketchPoint* P = getPoint(pointId);
    const SketchPoint* A = getPoint(cl.a);
    const SketchPoint* B = getPoint(cl.b);
    if (!P || !A || !B || cl.a == cl.b) return false;

    const glm::dvec2 p(P->pos), a(A->pos), b(B->pos);
    glm::dvec2 u1 = a - p, u2 = b - p;
    const double len1 = glm::length(u1), len2 = glm::length(u2);
    if (len1 < 1e-6 || len2 < 1e-6) return false;
    u1 /= len1; u2 /= len2;
    const double theta = std::acos(std::clamp(glm::dot(u1, u2), -1.0, 1.0));
    if (theta < 0.02 || theta > M_PI - 0.02) return false;   // (nearly) straight through, or folded back

    // Setback from the corner to each tangent point.
    const double t = chamfer ? size : size / std::tan(theta * 0.5);
    // The cut may use the whole line: a side already trimmed at its far end by
    // a neighbouring corner can still take exactly what is left. Only past the
    // end is it refused.
    constexpr double kFit = 1e-4;
    if (t > len1 + kFit || t > len2 + kFit) return false;
    // Spending the whole line puts the tangent point ON the far endpoint; that
    // endpoint is reused instead of leaving a zero-length line beside it.
    const bool eat1 = t >= len1 - kFit, eat2 = t >= len2 - kFit;

    const glm::dvec2 t1 = eat1 ? a : p + u1 * t;
    const glm::dvec2 t2 = eat2 ? b : p + u2 * t;

    // A polygon's corner: the polygon record has no valid state with one corner
    // cut, so it becomes plain lines first.
    for (const auto& pg : m_polygons) {
        if (std::find(pg.vertexPointIds.begin(), pg.vertexPointIds.end(), pointId) != pg.vertexPointIds.end()) {
            explodePolygon(pg.id);
            break;
        }
    }

    removeElement(cl.l0);
    removeElement(cl.l1);
    removeElement(pointId);
    // Constraints that named the corner or its two lines are meaningless now.
    {
        std::unordered_set<int> valid;
        for (const auto& pt : m_points)   valid.insert(pt.id);
        for (const auto& l : m_lines)     valid.insert(l.id);
        for (const auto& c : m_circles)   valid.insert(c.id);
        for (const auto& ar : m_arcs)     valid.insert(ar.id);
        for (const auto& sp : m_splines)  valid.insert(sp.id);
        for (const auto& pg : m_polygons) valid.insert(pg.id);
        m_constraints.erase(
            std::remove_if(m_constraints.begin(), m_constraints.end(),
                [&](const Constraint& k) {
                    return (k.entityA >= 0 && valid.find(k.entityA) == valid.end()) ||
                           (k.entityB >= 0 && valid.find(k.entityB) == valid.end());
                }),
            m_constraints.end());
    }

    std::vector<int> made;
    const int T1 = eat1 ? cl.a : addPoint(glm::vec2(t1));
    const int T2 = eat2 ? cl.b : addPoint(glm::vec2(t2));
    if (!eat1) made.push_back(T1);
    if (!eat2) made.push_back(T2);
    if (!eat1) {
        const int n1 = addLine(cl.a, T1);
        if (cons0) setElementConstruction(n1, true);
        made.push_back(n1);
    }
    if (!eat2) {
        const int n2 = addLine(T2, cl.b);
        if (cons1) setElementConstruction(n2, true);
        made.push_back(n2);
    }

    if (chamfer) {
        const int bevel = addLine(T1, T2);
        if (cons0 && cons1) setElementConstruction(bevel, true);
        made.push_back(bevel);
    } else {
        const glm::dvec2 bis = glm::normalize(u1 + u2);
        const glm::dvec2 c = p + bis * (size / std::sin(theta * 0.5));
        const int C = addPoint(glm::vec2(c));
        // Arcs run CCW from start to end; the fillet is the short way round.
        const glm::dvec2 r1 = t1 - c, r2 = t2 - c;
        const bool t1First = (r1.x * r2.y - r1.y * r2.x) > 0.0;
        const int arc = t1First ? addArc(C, T1, T2, size) : addArc(C, T2, T1, size);
        if (cons0 && cons1) setElementConstruction(arc, true);
        made.push_back(C); made.push_back(arc);
    }
    if (createdIds) *createdIds = std::move(made);
    return true;
}

// A corner where one side or both are arcs (#256). Same result as two lines: each
// side is cut back to a tangent point (fillet) or a setback point (chamfer) and an
// arc or a line joins the two. A line is shortened as before; an arc keeps its id
// and centre and only its end at the corner moves along it, so its constraints
// stay. The chamfer setback on an arc is the straight distance from the corner.
bool Sketch::roundCurvedCorner(int pointId, double size, bool chamfer,
                               std::vector<int>* createdIds) {
    struct Side {
        bool arc = false;
        int id = -1;           // the line or arc
        int farEnd = -1;       // its other end
        bool atStart = false;  // arc: the corner is its start point
        bool cons = false;
        glm::dvec2 o{0.0};     // arc: centre
        double R = 0.0;        // arc: radius
        double reach = 0.0;    // how far the side goes: line length, arc sweep (rad)
        glm::dvec2 u{0.0};     // unit tangent at the corner, pointing along the side
    };
    const SketchPoint* P = getPoint(pointId);
    if (!P) return false;
    const glm::dvec2 p(P->pos);

    std::vector<Side> sides;
    for (const auto& ln : m_lines) {
        if (ln.startPointId != pointId && ln.endPointId != pointId) continue;
        Side s;
        s.id = ln.id;
        s.farEnd = ln.startPointId == pointId ? ln.endPointId : ln.startPointId;
        s.cons = ln.isConstruction;
        const SketchPoint* F = getPoint(s.farEnd);
        if (!F) return false;
        const glm::dvec2 d = glm::dvec2(F->pos) - p;
        s.reach = glm::length(d);
        if (s.reach < 1e-6) return false;
        s.u = d / s.reach;
        sides.push_back(s);
    }
    for (const auto& a : m_arcs) {
        if (a.startPointId != pointId && a.endPointId != pointId) continue;
        Side s;
        s.arc = true;
        s.id = a.id;
        s.atStart = a.startPointId == pointId;
        s.farEnd = s.atStart ? a.endPointId : a.startPointId;
        s.cons = a.isConstruction;
        const SketchPoint* O = getPoint(a.centerPointId);
        const SketchPoint* S = getPoint(a.startPointId);
        const SketchPoint* E = getPoint(a.endPointId);
        if (!O || !S || !E || !(a.radius > 1e-6)) return false;
        s.o = glm::dvec2(O->pos);
        s.R = a.radius;
        // Arcs run CCW from start to end.
        double sw = std::atan2(double(E->pos.y) - s.o.y, double(E->pos.x) - s.o.x) -
                    std::atan2(double(S->pos.y) - s.o.y, double(S->pos.x) - s.o.x);
        while (sw <= 0.0) sw += 2.0 * M_PI;
        while (sw > 2.0 * M_PI) sw -= 2.0 * M_PI;
        s.reach = sw;
        const glm::dvec2 r = p - s.o;
        const double rl = glm::length(r);
        if (rl < 1e-9) return false;
        // Leaving the start goes CCW, leaving the end goes CW.
        s.u = s.atStart ? glm::dvec2(-r.y, r.x) / rl : glm::dvec2(r.y, -r.x) / rl;
        sides.push_back(s);
    }
    if (sides.size() != 2) return false;
    const Side& s1 = sides[0];
    const Side& s2 = sides[1];

    // Tangent where they meet (a smooth join): there is no corner to round.
    const double theta = std::acos(std::clamp(glm::dot(s1.u, s2.u), -1.0, 1.0));
    if (theta < 0.02 || theta > M_PI - 0.02) return false;

    constexpr double kFit = 1e-4;
    // How far along a side a point on it lies, from the corner: a distance on a
    // line, an angle on an arc.
    auto along = [&](const Side& s, glm::dvec2 q) -> double {
        if (!s.arc) return glm::dot(q - p, s.u);
        const double a0 = std::atan2(p.y - s.o.y, p.x - s.o.x);
        const double a1 = std::atan2(q.y - s.o.y, q.x - s.o.x);
        double d = s.atStart ? a1 - a0 : a0 - a1;
        while (d < 0.0) d += 2.0 * M_PI;
        while (d >= 2.0 * M_PI) d -= 2.0 * M_PI;
        return d;
    };
    auto tolOf = [&](const Side& s) { return s.arc ? kFit / s.R : kFit; };

    glm::dvec2 t1, t2, c(0.0);
    if (chamfer) {
        auto setback = [&](const Side& s, glm::dvec2& t) -> bool {
            if (!s.arc) { t = p + s.u * size; return true; }
            if (size > 2.0 * s.R) return false;
            const double phi = 2.0 * std::asin(size / (2.0 * s.R));
            const double a0 = std::atan2(p.y - s.o.y, p.x - s.o.x);
            const double a = s.atStart ? a0 + phi : a0 - phi;
            t = s.o + s.R * glm::dvec2(std::cos(a), std::sin(a));
            return true;
        };
        if (!setback(s1, t1) || !setback(s2, t2)) return false;
    } else {
        // The fillet's centre is `size` from both sides, on the inside of the
        // corner: where the two sides' offset curves (a parallel line, a
        // concentric circle) cross. Of the crossings, the one nearest where a
        // two-line fillet would put it.
        struct Off { bool circ = false; glm::dvec2 q{0.0}; glm::dvec2 d{0.0}; double rho = 0.0; };
        auto offsetOf = [&](const Side& s, const Side& other, Off& f) -> bool {
            glm::dvec2 n(-s.u.y, s.u.x);
            if (glm::dot(n, other.u) < 0.0) n = -n;     // toward the inside
            if (!s.arc) { f.circ = false; f.q = p + n * size; f.d = s.u; return true; }
            const bool outward = glm::dot(n, p - s.o) > 0.0;
            f.circ = true;
            f.q = s.o;
            f.rho = outward ? s.R + size : s.R - size;
            return f.rho > 1e-9;
        };
        Off f1, f2;
        if (!offsetOf(s1, s2, f1) || !offsetOf(s2, s1, f2)) return false;
        auto cross2 = [](glm::dvec2 a, glm::dvec2 b) { return a.x * b.y - a.y * b.x; };
        std::vector<glm::dvec2> cand;
        auto lineCircle = [&](const Off& ln, const Off& ci) {
            const glm::dvec2 w = ln.q - ci.q;
            const double b = glm::dot(ln.d, w);
            const double disc = b * b - (glm::dot(w, w) - ci.rho * ci.rho);
            if (disc < -1e-12) return;
            const double r = std::sqrt(std::max(0.0, disc));
            cand.push_back(ln.q + ln.d * (-b + r));
            cand.push_back(ln.q + ln.d * (-b - r));
        };
        if (!f1.circ && !f2.circ) {
            const double den = cross2(f1.d, f2.d);
            if (std::abs(den) > 1e-12)
                cand.push_back(f1.q + f1.d * (cross2(f2.q - f1.q, f2.d) / den));
        } else if (f1.circ != f2.circ) {
            lineCircle(f1.circ ? f2 : f1, f1.circ ? f1 : f2);
        } else {
            const glm::dvec2 dv = f2.q - f1.q;
            const double D = glm::length(dv);
            if (D > 1e-12 && D <= f1.rho + f2.rho + 1e-9 && D >= std::abs(f1.rho - f2.rho) - 1e-9) {
                const double a = (f1.rho * f1.rho - f2.rho * f2.rho + D * D) / (2.0 * D);
                const double h = std::sqrt(std::max(0.0, f1.rho * f1.rho - a * a));
                const glm::dvec2 m = f1.q + dv * (a / D);
                const glm::dvec2 perp(-dv.y / D, dv.x / D);
                cand.push_back(m + perp * h);
                cand.push_back(m - perp * h);
            }
        }
        if (cand.empty()) return false;
        const glm::dvec2 est = p + glm::normalize(s1.u + s2.u) * (size / std::sin(theta * 0.5));
        c = cand.front();
        for (const auto& q : cand)
            if (glm::length(q - est) < glm::length(c - est)) c = q;
        auto foot = [&](const Side& s) {
            if (!s.arc) return p + s.u * glm::dot(c - p, s.u);
            return s.o + s.R * glm::normalize(c - s.o);
        };
        t1 = foot(s1);
        t2 = foot(s2);
    }

    // Each cut has to land on its side, between the corner and the far end. All
    // of a side may go (the far end is then reused), not more.
    auto fits = [&](const Side& s, glm::dvec2 t, bool& eat) {
        const double at = along(s, t), tol = tolOf(s);
        if (!(at > tol) || at > s.reach + tol) return false;
        eat = at >= s.reach - tol;
        return true;
    };
    bool eat1 = false, eat2 = false;
    if (!fits(s1, t1, eat1) || !fits(s2, t2, eat2)) return false;
    if (eat1 && eat2 && s1.farEnd == s2.farEnd) return false;

    for (const auto& pg : m_polygons) {
        if (std::find(pg.vertexPointIds.begin(), pg.vertexPointIds.end(), pointId) != pg.vertexPointIds.end()) {
            explodePolygon(pg.id);
            break;
        }
    }

    std::vector<int> made;
    auto cut = [&](const Side& s, glm::dvec2 t, bool eat) -> int {
        const int T = eat ? s.farEnd : addPoint(glm::vec2(t));
        if (!eat) made.push_back(T);
        if (!s.arc) {
            removeElement(s.id);
            if (!eat) {
                const int nl = addLine(s.farEnd, T);
                if (s.cons) setElementConstruction(nl, true);
                made.push_back(nl);
            }
        } else if (eat) {
            removeElement(s.id);
        } else {
            for (auto& a : m_arcs) {
                if (a.id != s.id) continue;
                if (s.atStart) a.startPointId = T; else a.endPointId = T;
            }
        }
        return T;
    };
    const int T1 = cut(s1, t1, eat1);
    const int T2 = cut(s2, t2, eat2);
    removeElement(pointId);
    // Constraints that named the corner or a side that went are meaningless now.
    {
        std::unordered_set<int> valid;
        for (const auto& pt : m_points)   valid.insert(pt.id);
        for (const auto& l : m_lines)     valid.insert(l.id);
        for (const auto& ci : m_circles)  valid.insert(ci.id);
        for (const auto& ar : m_arcs)     valid.insert(ar.id);
        for (const auto& sp : m_splines)  valid.insert(sp.id);
        for (const auto& pg : m_polygons) valid.insert(pg.id);
        m_constraints.erase(
            std::remove_if(m_constraints.begin(), m_constraints.end(),
                [&](const Constraint& k) {
                    return (k.entityA >= 0 && valid.find(k.entityA) == valid.end()) ||
                           (k.entityB >= 0 && valid.find(k.entityB) == valid.end());
                }),
            m_constraints.end());
    }

    const bool consBoth = s1.cons && s2.cons;
    if (chamfer) {
        const int bevel = addLine(T1, T2);
        if (consBoth) setElementConstruction(bevel, true);
        made.push_back(bevel);
    } else {
        const int C = addPoint(glm::vec2(c));
        const glm::dvec2 r1 = t1 - c, r2 = t2 - c;
        const bool t1First = (r1.x * r2.y - r1.y * r2.x) > 0.0;   // the short way round
        const int arc = t1First ? addArc(C, T1, T2, size) : addArc(C, T2, T1, size);
        if (consBoth) setElementConstruction(arc, true);
        made.push_back(C);
        made.push_back(arc);
    }
    if (createdIds) *createdIds = std::move(made);
    return true;
}

bool Sketch::explodePolygon(int id) {
    auto it = std::find_if(m_polygons.begin(), m_polygons.end(),
        [id](const SketchPolygon& p) { return p.id == id; });
    if (it == m_polygons.end()) return false;
    m_polygons.erase(it);
    return true;
}

void Sketch::removeElements(const std::vector<int>& idsIn) {
    // A point can't be deleted out from under the geometry that uses it: a line
    // left pointing at a missing point stays in the sketch but drops out of
    // every profile (the loop it closed no longer closes, and the body built
    // from it stops following the sketch). Take the lines, arcs and circles
    // anchored on a deleted point with it, and shorten a spline that loses a
    // control point rather than deleting the whole curve.
    std::vector<int> ids = idsIn;
    {
        // A polygon's vertices and centre are not erased by this call at all -
        // the polygon cascades instead, and a point other geometry still uses
        // survives it - so they have nothing to take along.
        std::unordered_set<int> polygonPoints;
        for (const auto& pg : m_polygons) {
            polygonPoints.insert(pg.centerPointId);
            polygonPoints.insert(pg.vertexPointIds.begin(), pg.vertexPointIds.end());
        }
        std::unordered_set<int> gone;
        for (int id : idsIn)
            if (getPoint(id) && !polygonPoints.count(id)) gone.insert(id);
        if (!gone.empty()) {
            auto has = [&](int pid) { return gone.count(pid) != 0; };
            for (const auto& l : m_lines)
                if (has(l.startPointId) || has(l.endPointId)) ids.push_back(l.id);
            for (const auto& a : m_arcs)
                if (has(a.centerPointId) || has(a.startPointId) || has(a.endPointId))
                    ids.push_back(a.id);
            for (const auto& c : m_circles)
                if (has(c.centerPointId)) ids.push_back(c.id);
            for (auto& sp : m_splines) {
                auto& cp = sp.controlPointIds;
                if (std::none_of(cp.begin(), cp.end(), has)) continue;
                cp.erase(std::remove_if(cp.begin(), cp.end(), has), cp.end());
                if (cp.size() < 2) ids.push_back(sp.id);
            }
        }
    }
    // Resolve every polygon touched by ANY id in this batch against the
    // sketch's state BEFORE deleting anything. A batch selection can contain
    // more than one piece of the same polygon (two vertices, an edge plus a
    // vertex, ...) - deleting the first piece's owning polygon (see
    // removeElement) would make a later piece from the SAME polygon
    // undetectable as polygon-owned by the time its turn comes, and it would
    // fall through to plain, unconditional erasure - corrupting any OTHER,
    // unselected geometry still sharing that point. Resolving the whole
    // batch up front and skipping ids already covered by a polygon's own
    // cascade closes that window for any size/order of batch.
    std::unordered_set<int> polygonOwnedIds;
    std::vector<int> polygonsToDelete;
    for (int id : ids) {
        for (const auto& p : m_polygons) {
            bool owned = p.centerPointId == id ||
                std::find(p.vertexPointIds.begin(), p.vertexPointIds.end(), id) !=
                    p.vertexPointIds.end() ||
                std::find(p.lineIds.begin(), p.lineIds.end(), id) !=
                    p.lineIds.end();
            if (!owned) continue;
            polygonOwnedIds.insert(id);
            if (std::find(polygonsToDelete.begin(), polygonsToDelete.end(), p.id) ==
                polygonsToDelete.end())
                polygonsToDelete.push_back(p.id);
        }
    }
    for (int polyId : polygonsToDelete) removeElement(polyId);
    for (int id : ids) {
        if (polygonOwnedIds.count(id)) continue; // handled via its polygon above
        removeElement(id);
    }
}

int Sketch::pruneOrphanPoints() {
    // Every point id still referenced by some geometry element.
    std::unordered_set<int> used;
    for (const auto& l : m_lines) { used.insert(l.startPointId); used.insert(l.endPointId); }
    for (const auto& c : m_circles) used.insert(c.centerPointId);
    for (const auto& a : m_arcs) {
        used.insert(a.centerPointId); used.insert(a.startPointId); used.insert(a.endPointId);
    }
    for (const auto& s : m_splines)
        for (int id : s.controlPointIds) used.insert(id);
    for (const auto& g : m_polygons) {
        used.insert(g.centerPointId);
        for (int id : g.vertexPointIds) used.insert(id);
    }

    // Drop points referenced by nothing (a deleted line's stranded endpoints).
    size_t before = m_points.size();
    m_points.erase(
        std::remove_if(m_points.begin(), m_points.end(),
            [&](const SketchPoint& p) { return used.find(p.id) == used.end(); }),
        m_points.end());
    int pruned = static_cast<int>(before - m_points.size());

    // Drop constraints whose referenced entity (a point or an element) no longer
    // exists - deleting geometry would otherwise leave the solver chasing ghosts.
    std::unordered_set<int> valid;
    for (const auto& p : m_points)   valid.insert(p.id);
    for (const auto& l : m_lines)    valid.insert(l.id);
    for (const auto& c : m_circles)  valid.insert(c.id);
    for (const auto& a : m_arcs)     valid.insert(a.id);
    for (const auto& s : m_splines)  valid.insert(s.id);
    for (const auto& g : m_polygons) valid.insert(g.id);
    m_constraints.erase(
        std::remove_if(m_constraints.begin(), m_constraints.end(),
            [&](const Constraint& k) {
                return (k.entityA >= 0 && valid.find(k.entityA) == valid.end()) ||
                       (k.entityB >= 0 && valid.find(k.entityB) == valid.end());
            }),
        m_constraints.end());

    return pruned;
}

void Sketch::clear() {
    m_points.clear();
    m_lines.clear();
    m_circles.clear();
    m_arcs.clear();
    m_splines.clear();
    m_polygons.clear();
    m_constraints.clear();
    m_fillAnchors.clear();
    m_origin.clear();
    m_nextId = 1;
    m_nextConstraintId = 1;
}

bool constraintIsArcRadius(const Sketch& sk, const Constraint& c) {
    if (c.type != ConstraintType::Radius) return false;
    for (const auto& circ : sk.getCircles())
        if (circ.id == c.entityA) return false;   // a circle wins
    for (const auto& arc : sk.getArcs())
        if (arc.id == c.entityA) return true;
    return false;
}

void Sketch::rotatePointsAbout(const std::vector<std::pair<int, glm::vec2>>& originals,
                               glm::vec2 center, double rad,
                               const std::vector<Constraint>& baseConstraints) {
    const double ca = std::cos(rad), sa = std::sin(rad);
    auto rot = [&](glm::vec2 d) {
        return glm::vec2(float(d.x * ca - d.y * sa), float(d.x * sa + d.y * ca));
    };

    std::set<int> inSet;
    for (const auto& o : originals) inSet.insert(o.first);

    // Start from the constraints as they were, with ids that cannot collide
    // with the ones this call adds.
    m_constraints = baseConstraints;
    int maxId = 0;
    for (const auto& c : m_constraints) maxId = std::max(maxId, c.id);
    m_nextConstraintId = std::max(maxId + 1, 1);

    const double halfPi = 1.5707963267948966;
    const double q = std::round(rad / halfPi);
    const bool quarterTurn = std::abs(rad - q * halfPi) < 1e-4;
    const bool oddQuarter  = quarterTurn && (std::llround(q) % 2 != 0);

    std::map<int, const SketchLine*> lineById;
    for (const auto& l : m_lines) lineById[l.id] = &l;
    auto wholeLine = [&](int lineId) {
        auto it = lineById.find(lineId);
        return it != lineById.end() &&
               inSet.count(it->second->startPointId) &&
               inSet.count(it->second->endPointId);
    };

    std::vector<int> hLines, vLines;
    if (!(quarterTurn && !oddQuarter)) {
        for (auto& c : m_constraints) {
            if ((c.type == ConstraintType::Horizontal || c.type == ConstraintType::Vertical)
                && wholeLine(c.entityA)) {
                if (oddQuarter) {
                    c.type = (c.type == ConstraintType::Horizontal)
                                 ? ConstraintType::Vertical : ConstraintType::Horizontal;
                } else if (c.type == ConstraintType::Horizontal) {
                    hLines.push_back(c.entityA);
                } else {
                    vLines.push_back(c.entityA);
                }
            }
        }
    }
    if (!quarterTurn && (!hLines.empty() || !vLines.empty())) {
        std::set<int> dropIds;
        for (const auto& c : m_constraints)
            if ((c.type == ConstraintType::Horizontal || c.type == ConstraintType::Vertical)
                && wholeLine(c.entityA))
                dropIds.insert(c.id);
        m_constraints.erase(
            std::remove_if(m_constraints.begin(), m_constraints.end(),
                           [&](const Constraint& c) { return dropIds.count(c.id) > 0; }),
            m_constraints.end());
        auto add = [&](ConstraintType t, int a, int b) {
            Constraint c; c.id = 0; c.type = t; c.entityA = a; c.entityB = b;
            c.isSatisfied = true;
            addConstraint(c);
        };
        for (size_t i = 1; i < hLines.size(); ++i) add(ConstraintType::Parallel, hLines[0], hLines[i]);
        for (size_t i = 1; i < vLines.size(); ++i) add(ConstraintType::Parallel, vLines[0], vLines[i]);
        if (!hLines.empty() && !vLines.empty())
            add(ConstraintType::Perpendicular, hLines[0], vLines[0]);
    }

    // Move the points, remembering where each landed for the Fixed pins.
    std::map<int, glm::vec2> landed;
    for (const auto& [id, orig] : originals) {
        glm::vec2 np = center + rot(orig - center);
        landed[id] = np;
        movePoint(id, np);
    }
    for (auto& c : m_constraints) {
        if (c.type == ConstraintType::Fixed) {
            auto it = landed.find(c.entityA);
            if (it != landed.end()) { c.value = it->second.x; c.valueY = it->second.y; }
        } else if (c.type == ConstraintType::Distance &&
                   inSet.count(c.entityA) && inSet.count(c.entityB) &&
                   (c.orientX != 0.0 || c.orientY != 0.0)) {
            const double ox = c.orientX, oy = c.orientY;
            c.orientX = ox * ca - oy * sa;
            c.orientY = ox * sa + oy * ca;
        }
    }
}

int Sketch::addConstraint(const Constraint& c) {
    Constraint copy = c;
    copy.id = m_nextConstraintId++;
    m_constraints.push_back(copy);
    return copy.id;
}

void Sketch::removeConstraint(int id) {
    m_constraints.erase(
        std::remove_if(m_constraints.begin(), m_constraints.end(),
            [id](const Constraint& c) { return c.id == id; }),
        m_constraints.end());
}

// Build OCCT wires from closed profiles.
//
// Adjacency graph spans lines AND arc-segments-of-circles. A circle that has no
// sketch points on its perimeter contributes a standalone full-circle wire. A
// circle that *does* have points on it gets split into arc segments at those
// points so the DFS can find closed loops mixing straight and curved edges.

// The longest OPEN chain in the sketch - see the header note. Each element
// becomes a run of 2D sample points; chains are walked from degree-1 nodes so
// closed loops (which buildWires owns) never qualify.
bool Sketch::hasConstructionGeometry() const {
    for (const auto& l : m_lines)    if (l.isConstruction) return true;
    for (const auto& c : m_circles)  if (c.isConstruction) return true;
    for (const auto& a : m_arcs)     if (a.isConstruction) return true;
    for (const auto& s : m_splines)  if (s.isConstruction) return true;
    for (const auto& g : m_polygons) if (g.isConstruction) return true;
    return false;
}

bool Sketch::isConstructionElement(int id) const {
    for (const auto& l : m_lines)    if (l.id == id) return l.isConstruction;
    for (const auto& c : m_circles)  if (c.id == id) return c.isConstruction;
    for (const auto& a : m_arcs)     if (a.id == id) return a.isConstruction;
    for (const auto& s : m_splines)  if (s.id == id) return s.isConstruction;
    for (const auto& g : m_polygons) if (g.id == id) return g.isConstruction;
    return false;
}

bool Sketch::setElementConstruction(int id, bool on) {
    // An edge of a polygon stands for the polygon (see the header).
    for (const auto& g : m_polygons) {
        if (std::find(g.lineIds.begin(), g.lineIds.end(), id) != g.lineIds.end()) {
            id = g.id;
            break;
        }
    }
    for (auto& g : m_polygons) {
        if (g.id != id) continue;
        g.isConstruction = on;
        for (int lid : g.lineIds)
            for (auto& l : m_lines) if (l.id == lid) l.isConstruction = on;
        return true;
    }
    for (auto& l : m_lines)   if (l.id == id) { l.isConstruction = on; return true; }
    for (auto& c : m_circles) if (c.id == id) { c.isConstruction = on; return true; }
    for (auto& a : m_arcs)    if (a.id == id) { a.isConstruction = on; return true; }
    for (auto& s : m_splines) if (s.id == id) { s.isConstruction = on; return true; }
    return false;
}

void Sketch::setConstructionSince(int firstId, bool on) {
    for (auto& l : m_lines)    if (l.id >= firstId) l.isConstruction = on;
    for (auto& c : m_circles)  if (c.id >= firstId) c.isConstruction = on;
    for (auto& a : m_arcs)     if (a.id >= firstId) a.isConstruction = on;
    for (auto& s : m_splines)  if (s.id >= firstId) s.isConstruction = on;
    for (auto& g : m_polygons) if (g.id >= firstId) g.isConstruction = on;
}

Sketch Sketch::withoutConstruction() const {
    Sketch out = *this;
    // The copy carries this sketch's memo of regions built FROM the full
    // geometry; it must not answer for the reduced one.
    out.m_regionCacheValid = false;
    out.m_filledIdxValid = false;

    auto drop = [](auto& v) {
        v.erase(std::remove_if(v.begin(), v.end(),
                               [](const auto& e) { return e.isConstruction; }),
                v.end());
    };
    drop(out.m_lines);
    drop(out.m_circles);
    drop(out.m_arcs);
    drop(out.m_splines);
    drop(out.m_polygons);

    // A point that only construction geometry used must go too, or it would
    // still split a real line it happens to sit on (the profile builder turns
    // any point lying on a line into a vertex). Points the REAL geometry also
    // uses - a construction line started at a corner - stay, and so does a
    // point nothing references (the Point tool's standalone points).
    std::unordered_set<int> usedByReal, usedByConstruction;
    auto use = [](std::unordered_set<int>& s, int id) { s.insert(id); };
    for (const auto& l : out.m_lines) { use(usedByReal, l.startPointId); use(usedByReal, l.endPointId); }
    for (const auto& c : out.m_circles) use(usedByReal, c.centerPointId);
    for (const auto& a : out.m_arcs) {
        use(usedByReal, a.centerPointId); use(usedByReal, a.startPointId); use(usedByReal, a.endPointId);
    }
    for (const auto& s : out.m_splines) for (int p : s.controlPointIds) use(usedByReal, p);
    for (const auto& g : out.m_polygons) {
        use(usedByReal, g.centerPointId);
        for (int p : g.vertexPointIds) use(usedByReal, p);
    }
    for (const auto& l : m_lines) if (l.isConstruction) { use(usedByConstruction, l.startPointId); use(usedByConstruction, l.endPointId); }
    for (const auto& c : m_circles) if (c.isConstruction) use(usedByConstruction, c.centerPointId);
    for (const auto& a : m_arcs) if (a.isConstruction) {
        use(usedByConstruction, a.centerPointId); use(usedByConstruction, a.startPointId); use(usedByConstruction, a.endPointId);
    }
    for (const auto& s : m_splines) if (s.isConstruction) for (int p : s.controlPointIds) use(usedByConstruction, p);
    for (const auto& g : m_polygons) if (g.isConstruction) {
        use(usedByConstruction, g.centerPointId);
        for (int p : g.vertexPointIds) use(usedByConstruction, p);
    }
    out.m_points.erase(
        std::remove_if(out.m_points.begin(), out.m_points.end(),
            [&](const SketchPoint& p) {
                return usedByConstruction.count(p.id) && !usedByReal.count(p.id);
            }),
        out.m_points.end());
    return out;
}

std::vector<TopoDS_Wire> Sketch::buildCurveWires() const {
    if (hasConstructionGeometry()) return withoutConstruction().buildCurveWires();
    Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape();
    auto addEdge = [&](const TopoDS_Edge& e) {
        if (!e.IsNull()) edges->Append(e);
    };
    try {
        for (const auto& l : m_lines) {
            if (l.isConstruction) continue;
            const SketchPoint* a = getPoint(l.startPointId);
            const SketchPoint* b = getPoint(l.endPointId);
            if (!a || !b) continue;
            const gp_Pnt p1 = sketchToWorld(a->pos), p2 = sketchToWorld(b->pos);
            if (p1.Distance(p2) < 1e-6) continue;
            BRepBuilderAPI_MakeEdge mk(p1, p2);
            if (mk.IsDone()) addEdge(mk.Edge());
        }
        const gp_Dir normal = m_plane.Position().Direction();
        for (const auto& c : m_circles) {
            if (c.isConstruction || c.radius < 1e-6) continue;
            const SketchPoint* ctr = getPoint(c.centerPointId);
            if (!ctr) continue;
            BRepBuilderAPI_MakeEdge mk(gp_Circ(gp_Ax2(sketchToWorld(ctr->pos), normal), c.radius));
            if (mk.IsDone()) addEdge(mk.Edge());
        }
        for (const auto& a : m_arcs) {
            if (a.isConstruction || a.radius < 1e-6) continue;
            const SketchPoint* ctr = getPoint(a.centerPointId);
            const SketchPoint* s = getPoint(a.startPointId);
            const SketchPoint* e = getPoint(a.endPointId);
            if (!ctr || !s || !e) continue;
            double a0 = std::atan2(s->pos.y - ctr->pos.y, s->pos.x - ctr->pos.x);
            double a1 = std::atan2(e->pos.y - ctr->pos.y, e->pos.x - ctr->pos.x);
            if (a1 <= a0) a1 += 2.0 * M_PI;
            const gp_Ax3& ax = m_plane.Position();
            gp_Ax2 ax2(sketchToWorld(ctr->pos), normal, ax.XDirection());
            BRepBuilderAPI_MakeEdge mk(gp_Circ(ax2, a.radius), a0, a1);
            if (mk.IsDone()) addEdge(mk.Edge());
        }
        for (const auto& sp : m_splines) {
            if (sp.isConstruction) continue;
            const auto& ids = sp.controlPointIds;
            const bool closedSp = ids.size() > 2 && ids.front() == ids.back();
            std::vector<glm::vec2> ctrl;
            const size_t nCtrl = ids.size() - (closedSp ? 1 : 0);
            for (size_t k = 0; k < nCtrl; ++k) {
                const SketchPoint* cp = getPoint(ids[k]);
                if (cp) ctrl.push_back(cp->pos);
            }
            if (ctrl.size() < 2) continue;
            SplineEndCondition sc, ec;
            splineEndConditions(sp, sc, ec);
            Handle(Geom_BSplineCurve) curve;
            if (sp.isC2 || (!closedSp && (sc.active || ec.active))) {
                std::vector<glm::dvec3> pts3;
                pts3.reserve(ctrl.size());
                for (const glm::vec2& p : ctrl) {
                    const gp_Pnt w = sketchToWorld(p);
                    pts3.emplace_back(w.X(), w.Y(), w.Z());
                }
                const std::vector<fitspline::Constraint> conds =
                    closedSp ? std::vector<fitspline::Constraint>{}
                             : worldSplineEndConditions(sp, pts3);
                std::vector<double> params;
                curve = exactSplineInterpolant(
                    pts3, closedSp, params, conds.empty() ? nullptr : &conds);
                if (!curve.IsNull())
                    curve = Handle(Geom_BSplineCurve)::DownCast(curve->Copy());
            } else {
                std::vector<glm::vec2> pts = interpolate2D(ctrl, 16, closedSp);
                curve = splineCurve(pts);
            }
            if (curve.IsNull()) continue;
            BRepBuilderAPI_MakeEdge mk(curve);
            if (mk.IsDone()) addEdge(mk.Edge());
        }
    } catch (...) {}
    std::vector<TopoDS_Wire> out;
    if (edges->IsEmpty()) return out;
    try {
        Handle(TopTools_HSequenceOfShape) wires;
        ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-4, Standard_False, wires);
        if (!wires.IsNull())
            for (int i = 1; i <= wires->Length(); ++i)
                out.push_back(TopoDS::Wire(wires->Value(i)));
    } catch (...) {}
    return out;
}

TopoDS_Wire Sketch::buildCurveWire(int elementId) const {
    if (elementId < 0) return TopoDS_Wire();
    try {
        for (const auto& l : m_lines) {
            if (l.id != elementId || l.isConstruction) continue;
            const SketchPoint* a = getPoint(l.startPointId);
            const SketchPoint* b = getPoint(l.endPointId);
            if (!a || !b) return TopoDS_Wire();
            const gp_Pnt p1 = sketchToWorld(a->pos), p2 = sketchToWorld(b->pos);
            if (p1.Distance(p2) < 1e-6) return TopoDS_Wire();
            BRepBuilderAPI_MakeEdge me(p1, p2);
            if (!me.IsDone()) return TopoDS_Wire();
            BRepBuilderAPI_MakeWire mw(me.Edge());
            return mw.IsDone() ? mw.Wire() : TopoDS_Wire();
        }
        const gp_Dir normal = m_plane.Position().Direction();
        const gp_Ax3& ax = m_plane.Position();
        for (const auto& c : m_circles) {
            if (c.id != elementId || c.isConstruction || c.radius < 1e-6) continue;
            const SketchPoint* ctr = getPoint(c.centerPointId);
            if (!ctr) return TopoDS_Wire();
            BRepBuilderAPI_MakeEdge me(gp_Circ(gp_Ax2(sketchToWorld(ctr->pos), normal), c.radius));
            if (!me.IsDone()) return TopoDS_Wire();
            BRepBuilderAPI_MakeWire mw(me.Edge());
            return mw.IsDone() ? mw.Wire() : TopoDS_Wire();
        }
        for (const auto& a : m_arcs) {
            if (a.id != elementId || a.isConstruction || a.radius < 1e-6) continue;
            const SketchPoint* ctr = getPoint(a.centerPointId);
            const SketchPoint* s = getPoint(a.startPointId);
            const SketchPoint* e = getPoint(a.endPointId);
            if (!ctr || !s || !e) return TopoDS_Wire();
            double a0 = std::atan2(s->pos.y - ctr->pos.y, s->pos.x - ctr->pos.x);
            double a1 = std::atan2(e->pos.y - ctr->pos.y, e->pos.x - ctr->pos.x);
            if (a1 <= a0) a1 += 2.0 * M_PI;
            gp_Ax2 ax2(sketchToWorld(ctr->pos), normal, ax.XDirection());
            BRepBuilderAPI_MakeEdge me(gp_Circ(ax2, a.radius), a0, a1);
            if (!me.IsDone()) return TopoDS_Wire();
            BRepBuilderAPI_MakeWire mw(me.Edge());
            return mw.IsDone() ? mw.Wire() : TopoDS_Wire();
        }
        for (const auto& sp : m_splines) {
            if (sp.id != elementId || sp.isConstruction) continue;
            const auto& ids = sp.controlPointIds;
            const bool closedSp = ids.size() > 2 && ids.front() == ids.back();
            std::vector<glm::vec2> ctrl;
            const size_t nCtrl = ids.size() - (closedSp ? 1 : 0);
            for (size_t k = 0; k < nCtrl; ++k) {
                const SketchPoint* cp = getPoint(ids[k]);
                if (cp) ctrl.push_back(cp->pos);
            }
            if (ctrl.size() < 2) return TopoDS_Wire();
            SplineEndCondition sc, ec;
            splineEndConditions(sp, sc, ec);
            Handle(Geom_BSplineCurve) curve;
            if (sp.isC2 || (!closedSp && (sc.active || ec.active))) {
                std::vector<glm::dvec3> pts3;
                pts3.reserve(ctrl.size());
                for (const glm::vec2& p : ctrl) {
                    const gp_Pnt w = sketchToWorld(p);
                    pts3.emplace_back(w.X(), w.Y(), w.Z());
                }
                const std::vector<fitspline::Constraint> conds =
                    closedSp ? std::vector<fitspline::Constraint>{}
                             : worldSplineEndConditions(sp, pts3);
                std::vector<double> params;
                curve = exactSplineInterpolant(
                    pts3, closedSp, params, conds.empty() ? nullptr : &conds);
                if (!curve.IsNull())
                    curve = Handle(Geom_BSplineCurve)::DownCast(curve->Copy());
            } else {
                std::vector<glm::vec2> pts = interpolate2D(ctrl, 16, closedSp);
                curve = splineCurve(pts);
            }
            if (curve.IsNull()) return TopoDS_Wire();
            BRepBuilderAPI_MakeEdge me(curve);
            if (!me.IsDone()) return TopoDS_Wire();
            BRepBuilderAPI_MakeWire mw(me.Edge());
            return mw.IsDone() ? mw.Wire() : TopoDS_Wire();
        }
    } catch (...) {}
    return TopoDS_Wire();
}

int Sketch::pickCurve2D(const glm::vec2& p, float tolMm) const {
    float bestD = tolMm;
    int bestId = -1;
    auto segDist = [&](glm::vec2 a, glm::vec2 b) {
        const glm::vec2 ab = b - a;
        const float l2 = glm::dot(ab, ab);
        if (l2 < 1e-12f) return glm::length(p - a);
        const float t = std::clamp(glm::dot(p - a, ab) / l2, 0.0f, 1.0f);
        return glm::length(p - (a + ab * t));
    };
    for (const auto& l : m_lines) {
        if (l.isConstruction) continue;
        const SketchPoint* a = getPoint(l.startPointId);
        const SketchPoint* b = getPoint(l.endPointId);
        if (!a || !b) continue;
        const float d = segDist(a->pos, b->pos);
        if (d < bestD) { bestD = d; bestId = l.id; }
    }
    for (const auto& c : m_circles) {
        if (c.isConstruction || c.radius < 1e-6) continue;
        const SketchPoint* ctr = getPoint(c.centerPointId);
        if (!ctr) continue;
        const float d = std::abs(glm::length(p - ctr->pos) - static_cast<float>(c.radius));
        if (d < bestD) { bestD = d; bestId = c.id; }
    }
    for (const auto& a : m_arcs) {
        if (a.isConstruction || a.radius < 1e-6) continue;
        const SketchPoint* ctr = getPoint(a.centerPointId);
        const SketchPoint* s = getPoint(a.startPointId);
        const SketchPoint* e = getPoint(a.endPointId);
        if (!ctr || !s || !e) continue;
        const float a0 = std::atan2(s->pos.y - ctr->pos.y, s->pos.x - ctr->pos.x);
        float a1 = std::atan2(e->pos.y - ctr->pos.y, e->pos.x - ctr->pos.x);
        if (a1 <= a0) a1 += 2.0f * static_cast<float>(M_PI);
        float ap = std::atan2(p.y - ctr->pos.y, p.x - ctr->pos.x);
        while (ap < a0) ap += 2.0f * static_cast<float>(M_PI);
        float d = (ap <= a1)
            ? std::abs(glm::length(p - ctr->pos) - static_cast<float>(a.radius))
            : std::min(glm::length(p - s->pos), glm::length(p - e->pos));
        if (d < bestD) { bestD = d; bestId = a.id; }
    }
    for (const auto& sp : m_splines) {
        if (sp.isConstruction) continue;
        const std::vector<glm::vec2> samp = sampleSpline2D(sp, 12);
        for (size_t i = 0; i + 1 < samp.size(); ++i) {
            const float d = segDist(samp[i], samp[i + 1]);
            if (d < bestD) { bestD = d; bestId = sp.id; }
        }
    }
    return bestId;
}

Sketch::CurveFrame Sketch::curveFrame(int elementId) const {
    CurveFrame f;
    if (elementId < 0) return f;
    const gp_Dir sn = m_plane.Position().Direction();
    f.sketchNormal = sn;
    auto worldDir = [&](const glm::vec2& d) -> gp_Dir {
        const gp_Pnt o = sketchToWorld(glm::vec2(0.0f));
        const gp_Pnt p = sketchToWorld(d);
        return gp_Dir(gp_Vec(o, p));
    };
    for (const auto& l : m_lines) {
        if (l.id != elementId || l.isConstruction) continue;
        const SketchPoint* a = getPoint(l.startPointId);
        const SketchPoint* b = getPoint(l.endPointId);
        if (!a || !b) return f;
        const glm::vec2 d = b->pos - a->pos;
        if (glm::length(d) < 1e-6f) return f;
        f.start = sketchToWorld(a->pos);
        f.end = sketchToWorld(b->pos);
        f.mid = sketchToWorld((a->pos + b->pos) * 0.5f);
        f.tangent = worldDir(d);
        f.isStraight = true;
        f.valid = true;
        return f;
    }
    for (const auto& c : m_circles) {
        if (c.id != elementId || c.isConstruction || c.radius < 1e-6) continue;
        const SketchPoint* ctr = getPoint(c.centerPointId);
        if (!ctr) return f;
        const float r = static_cast<float>(c.radius);
        f.start = sketchToWorld(ctr->pos + glm::vec2(r, 0.0f));
        f.mid = sketchToWorld(ctr->pos + glm::vec2(0.0f, r));
        f.end = sketchToWorld(ctr->pos + glm::vec2(-r, 0.0f));
        f.tangent = worldDir(glm::vec2(-1.0f, 0.0f));
        f.valid = true;
        return f;
    }
    for (const auto& a : m_arcs) {
        if (a.id != elementId || a.isConstruction || a.radius < 1e-6) continue;
        const SketchPoint* ctr = getPoint(a.centerPointId);
        const SketchPoint* s = getPoint(a.startPointId);
        const SketchPoint* e = getPoint(a.endPointId);
        if (!ctr || !s || !e) return f;
        const float a0 = std::atan2(s->pos.y - ctr->pos.y, s->pos.x - ctr->pos.x);
        float a1 = std::atan2(e->pos.y - ctr->pos.y, e->pos.x - ctr->pos.x);
        if (a1 <= a0) a1 += 2.0f * static_cast<float>(M_PI);
        const float am = 0.5f * (a0 + a1);
        const float r = static_cast<float>(a.radius);
        f.start = sketchToWorld(s->pos);
        f.end = sketchToWorld(e->pos);
        f.mid = sketchToWorld(ctr->pos + glm::vec2(r * std::cos(am), r * std::sin(am)));
        f.tangent = worldDir(glm::vec2(-std::sin(am), std::cos(am)));
        f.valid = true;
        return f;
    }
    for (const auto& sp : m_splines) {
        if (sp.id != elementId || sp.isConstruction) continue;
        const std::vector<glm::vec2> samp = sampleSpline2D(sp, 12);
        if (samp.size() < 2) return f;
        const size_t mi = samp.size() / 2;
        const size_t i0 = mi > 0 ? mi - 1 : 0;
        const size_t i1 = std::min(mi + 1, samp.size() - 1);
        const glm::vec2 d = samp[i1] - samp[i0];
        if (glm::length(d) < 1e-6f) return f;
        f.start = sketchToWorld(samp.front());
        f.mid = sketchToWorld(samp[mi]);
        f.end = sketchToWorld(samp.back());
        f.tangent = worldDir(d);
        f.valid = true;
        return f;
    }
    return f;
}

TopoDS_Wire Sketch::buildOpenWire(bool exact) const {
    if (hasConstructionGeometry()) return withoutConstruction().buildOpenWire(exact);
    struct ChainEdge {
        int a = -1, b = -1;                 // endpoint point-ids
        std::vector<glm::vec2> pts;         // samples a → b (inclusive)
        bool used = false;
        double len = 0.0;
        int kind = 0;                       // 0 line, 1 arc, 2 spline (exact mode)
        int idx = -1;                       // index into m_lines / m_arcs / m_splines
        float sA = 0.0f, eA = 0.0f;         // arc angles, CCW from sA
    };
    std::vector<ChainEdge> edges;

    auto pushEdge = [&](int a, int b, std::vector<glm::vec2> pts, int kind, int idx,
                        float sA = 0.0f, float eA = 0.0f) {
        if (pts.size() < 2) return;
        ChainEdge e;
        e.a = a; e.b = b; e.pts = std::move(pts);
        e.kind = kind; e.idx = idx; e.sA = sA; e.eA = eA;
        for (size_t i = 1; i < e.pts.size(); ++i)
            e.len += glm::length(e.pts[i] - e.pts[i - 1]);
        if (e.len > 1e-9) edges.push_back(std::move(e));
    };

    for (size_t li = 0; li < m_lines.size(); ++li) {
        const auto& ln = m_lines[li];
        if (ln.isConstruction) continue;
        const SketchPoint* a = getPoint(ln.startPointId);
        const SketchPoint* b = getPoint(ln.endPointId);
        if (!a || !b) continue;
        pushEdge(ln.startPointId, ln.endPointId, {a->pos, b->pos}, 0, static_cast<int>(li));
    }
    for (size_t ai = 0; ai < m_arcs.size(); ++ai) {
        const auto& arc = m_arcs[ai];
        if (arc.isConstruction) continue;
        const SketchPoint* c = getPoint(arc.centerPointId);
        const SketchPoint* a = getPoint(arc.startPointId);
        const SketchPoint* b = getPoint(arc.endPointId);
        if (!c || !a || !b) continue;
        float sA = std::atan2(a->pos.y - c->pos.y, a->pos.x - c->pos.x);
        float eA = std::atan2(b->pos.y - c->pos.y, b->pos.x - c->pos.x);
        if (eA <= sA) eA += 2.0f * static_cast<float>(M_PI); // CCW convention
        const int N = 24;
        std::vector<glm::vec2> pts;
        pts.reserve(N + 1);
        for (int k = 0; k <= N; ++k) {
            float ang = sA + (eA - sA) * (static_cast<float>(k) / N);
            pts.emplace_back(c->pos.x + std::cos(ang) * static_cast<float>(arc.radius),
                             c->pos.y + std::sin(ang) * static_cast<float>(arc.radius));
        }
        pushEdge(arc.startPointId, arc.endPointId, std::move(pts), 1, static_cast<int>(ai), sA, eA);
    }
    for (size_t si = 0; si < m_splines.size(); ++si) {
        const auto& sp = m_splines[si];
        if (sp.isConstruction || sp.controlPointIds.size() < 2) continue;
        // Closed splines belong to the region machinery, not rails.
        if (sp.controlPointIds.front() == sp.controlPointIds.back()) continue;
        auto pts = sampleSpline2D(sp);
        pushEdge(sp.controlPointIds.front(), sp.controlPointIds.back(),
                 std::move(pts), 2, static_cast<int>(si));
    }
    if (edges.empty()) return {};

    // Endpoint degrees.
    std::unordered_map<int, int> degree;
    for (const auto& e : edges) { ++degree[e.a]; ++degree[e.b]; }

    // Walk from every degree-1 node, following unused edges; keep the longest
    // chain by 2D length.
    std::vector<glm::vec2> best;
    std::vector<std::pair<const ChainEdge*, int>> bestSeq;   // edge, point it is entered from
    double bestLen = -1.0;
    for (const auto& [startPt, deg] : degree) {
        if (deg != 1) continue;
        for (auto& e : edges) e.used = false;
        std::vector<glm::vec2> chain;
        std::vector<std::pair<const ChainEdge*, int>> seq;
        double len = 0.0;
        int at = startPt;
        for (;;) {
            ChainEdge* next = nullptr;
            for (auto& e : edges)
                if (!e.used && (e.a == at || e.b == at)) { next = &e; break; }
            if (!next) break;
            next->used = true;
            seq.emplace_back(next, at);
            len += next->len;
            std::vector<glm::vec2> run = next->pts;
            if (next->b == at) std::reverse(run.begin(), run.end());
            if (chain.empty()) chain = std::move(run);
            else chain.insert(chain.end(), run.begin() + 1, run.end());
            at = (next->a == at) ? next->b : next->a;
        }
        if (chain.size() >= 2 && len > bestLen) {
            bestLen = len;
            best = std::move(chain);
            bestSeq = std::move(seq);
        }
    }
    if (best.size() < 2) return {};

    if (exact) {
        // Real edges, walked in chain order from the end the chain starts at.
        BRepBuilderAPI_MakeWire wm;
        for (const auto& [e, from] : bestSeq) {
            const bool rev = (from == e->b);
            try {
                if (e->kind == 0) {
                    const SketchLine& ln = m_lines[e->idx];
                    const SketchPoint* pa = getPoint(ln.startPointId);
                    const SketchPoint* pb = getPoint(ln.endPointId);
                    gp_Pnt p1 = sketchToWorld(rev ? pb->pos : pa->pos);
                    gp_Pnt p2 = sketchToWorld(rev ? pa->pos : pb->pos);
                    BRepBuilderAPI_MakeEdge mk(p1, p2);
                    if (!mk.IsDone()) return {};
                    wm.Add(mk.Edge());
                } else if (e->kind == 1) {
                    const SketchArc& arc = m_arcs[e->idx];
                    const SketchPoint* c0 = getPoint(arc.centerPointId);
                    const SketchPoint* pa = getPoint(arc.startPointId);
                    const SketchPoint* pb = getPoint(arc.endPointId);
                    const float aMid = 0.5f * (e->sA + e->eA);
                    gp_Pnt mid = sketchToWorld(glm::vec2(
                        c0->pos.x + std::cos(aMid) * static_cast<float>(arc.radius),
                        c0->pos.y + std::sin(aMid) * static_cast<float>(arc.radius)));
                    GC_MakeArcOfCircle am(sketchToWorld(rev ? pb->pos : pa->pos), mid,
                                          sketchToWorld(rev ? pa->pos : pb->pos));
                    if (!am.IsDone()) return {};
                    BRepBuilderAPI_MakeEdge mk(am.Value());
                    if (!mk.IsDone()) return {};
                    wm.Add(mk.Edge());
                } else {
                    std::vector<glm::vec2> samp = e->pts;
                    if (rev) std::reverse(samp.begin(), samp.end());
                    const Handle(Geom_BSplineCurve) curve = splineCurve(samp);
                    if (curve.IsNull()) return {};
                    BRepBuilderAPI_MakeEdge mk(curve);
                    if (!mk.IsDone()) return {};
                    wm.Add(mk.Edge());
                }
            } catch (...) { return {}; }
        }
        return wm.IsDone() ? wm.Wire() : TopoDS_Wire();
    }

    BRepBuilderAPI_MakePolygon poly;
    for (const auto& p2 : best) poly.Add(sketchToWorld(p2));
    if (!poly.IsDone()) return {};
    return poly.Wire();
}

std::vector<TopoDS_Wire> Sketch::buildWires() const {
    if (hasConstructionGeometry()) return withoutConstruction().buildWires();
    std::vector<TopoDS_Wire> wires;

    // Helper edge spec used by the adjacency walker
    struct EdgeSpec {
        bool isArc = false;
        int startPtId = -1;
        int endPtId = -1;
        // Arc-only fields:
        int circleId = -1;           // index into m_circles
        float startAngle = 0.0f;     // radians, around circle center
        float endAngle = 0.0f;       // radians, CCW from startAngle (may exceed 2pi)
        // Spline-only: index into m_splines. A spline participates in
        // adjacency as a single edge between its first and last control
        // points; emitOcctEdge interpolates a smooth B-spline through ALL
        // its control points.
        int splineIdx = -1;
        // Spline sub-edge: when a point lands on the spline and splits it, a
        // sub-edge emits only samp[splineSampStart..splineSampEnd] of the sampled
        // curve (sample density must match emitOcctEdge). -1/-1 = whole spline.
        int splineSampStart = -1;
        int splineSampEnd = -1;
    };
    std::vector<EdgeSpec> edges;

    // Coordinate table for every adjacency node: real sketch points plus the
    // synthetic crossing points generated just below. Keyed by id. Synthetic
    // ids start well past the live id counter so they can't collide with real
    // ones. emitOcctEdge() and the splitting loops below resolve coordinates
    // through this table rather than getPoint(), so synthetic nodes work too.
    std::unordered_map<int, glm::vec2> coord;
    for (const auto& pt : m_points) coord[pt.id] = pt.pos;
    int nextSynthId = m_nextId + 100000;

    const float onLineTol = 1e-2f;

    // Register a synthetic point at each proper line-line crossing (an
    // intersection strictly interior to BOTH segments). This lets closed shapes
    // formed by *crossing* lines be detected even when the user never placed a
    // vertex at the crossing - matching what the trim tool produces, but without
    // requiring a trim first. Crossings at shared endpoints are excluded (the
    // interior-parameter test rejects them), so already-working profiles like a
    // plain rectangle are untouched.
    {
        auto cross2 = [](glm::vec2 p, glm::vec2 q) { return p.x * q.y - p.y * q.x; };
        const int nL = static_cast<int>(m_lines.size());
        std::vector<glm::vec2> A(nL), B(nL);
        std::vector<bool> ok(nL, false);
        for (int i = 0; i < nL; ++i) {
            auto ia = coord.find(m_lines[i].startPointId);
            auto ib = coord.find(m_lines[i].endPointId);
            if (ia != coord.end() && ib != coord.end()) {
                A[i] = ia->second; B[i] = ib->second; ok[i] = true;
            }
        }
        const float pe = 1e-4f; // keep crossings off the segment endpoints
        for (int i = 0; i < nL; ++i) {
            if (!ok[i]) continue;
            for (int j = i + 1; j < nL; ++j) {
                if (!ok[j]) continue;
                glm::vec2 di = B[i] - A[i];
                glm::vec2 dj = B[j] - A[j];
                float den = cross2(di, dj);
                if (std::abs(den) < 1e-9f) continue; // parallel / collinear
                glm::vec2 off = A[j] - A[i];
                float t = cross2(off, dj) / den;
                float u = cross2(off, di) / den;
                if (t < pe || t > 1.0f - pe || u < pe || u > 1.0f - pe) continue;
                glm::vec2 ip = A[i] + t * di;
                // Reuse a nearby existing node (real or synthetic) so three lines
                // meeting at one point share a single graph node.
                bool dup = false;
                for (const auto& kv : coord) {
                    if (glm::length(kv.second - ip) < onLineTol) { dup = true; break; }
                }
                if (!dup) coord[nextSynthId++] = ip;
            }
        }
    }

    // Add line edges. If any point (real sketch point OR synthetic crossing)
    // lies on the interior of a line, emit sub-edges so adjacency can route
    // through that point. Without this, the line stays one edge from corner to
    // corner and any element ending mid-line can never form a closed region.
    for (const auto& line : m_lines) {
        auto ai = coord.find(line.startPointId);
        auto bi = coord.find(line.endPointId);
        if (ai == coord.end() || bi == coord.end()) {
            edges.push_back({false, line.startPointId, line.endPointId, -1, 0, 0});
            continue;
        }
        glm::vec2 aPos = ai->second;
        glm::vec2 dir = bi->second - aPos;
        float len2 = glm::dot(dir, dir);
        if (len2 < 1e-12f) {
            edges.push_back({false, line.startPointId, line.endPointId, -1, 0, 0});
            continue;
        }

        struct Onseg { float t; int id; };
        std::vector<Onseg> onseg;
        onseg.push_back({0.0f, line.startPointId});
        onseg.push_back({1.0f, line.endPointId});
        for (const auto& kv : coord) {
            if (kv.first == line.startPointId || kv.first == line.endPointId) continue;
            glm::vec2 v = kv.second - aPos;
            float t = glm::dot(v, dir) / len2;
            if (t < 1e-3f || t > 1.0f - 1e-3f) continue;
            glm::vec2 proj = aPos + t * dir;
            if (glm::length(kv.second - proj) > onLineTol) continue;
            onseg.push_back({t, kv.first});
        }
        std::sort(onseg.begin(), onseg.end(),
                  [](const Onseg& x, const Onseg& y) { return x.t < y.t; });
        for (size_t i = 0; i + 1 < onseg.size(); ++i) {
            edges.push_back({false, onseg[i].id, onseg[i + 1].id, -1, 0, 0});
        }
    }

    // For each circle, check for points lying on its perimeter
    const float perimeterEpsilon = 1e-3f;
    for (size_t ci = 0; ci < m_circles.size(); ++ci) {
        const auto& circle = m_circles[ci];
        const SketchPoint* center = getPoint(circle.centerPointId);
        if (!center) continue;

        struct OnPerim { int ptId; float angle; };
        std::vector<OnPerim> onPerim;
        for (const auto& pt : m_points) {
            if (pt.id == circle.centerPointId) continue;
            float d = glm::length(pt.pos - center->pos);
            if (std::abs(d - static_cast<float>(circle.radius)) < perimeterEpsilon) {
                float a = std::atan2(pt.pos.y - center->pos.y, pt.pos.x - center->pos.x);
                if (a < 0.0f) a += 2.0f * static_cast<float>(M_PI);
                onPerim.push_back({pt.id, a});
            }
        }

        if (onPerim.size() < 2) {
            // A circle needs at least TWO perimeter junctions to be split into
            // arcs that route through them. With zero (a standalone circle) or
            // ONE (a stray point sitting on the rim - e.g. a line's endpoint,
            // or the circle's own drag-release point), splitting would emit a
            // degenerate point->itself 360° arc that never closes into a wire,
            // so the loop - and any region it bounds, like a concentric
            // annulus - silently vanished. Emit the clean full-circle wire.
            gp_Pnt center3d = sketchToWorld(center->pos);
            gp_Dir normal = m_plane.Position().Direction();
            gp_Circ gpCircle(gp_Ax2(center3d, normal), circle.radius);
            BRepBuilderAPI_MakeEdge edgeMaker(gpCircle);
            if (edgeMaker.IsDone()) {
                BRepBuilderAPI_MakeWire wireMaker(edgeMaker.Edge());
                if (wireMaker.IsDone()) wires.push_back(wireMaker.Wire());
            }
            continue;
        }

        // Split the circle into arc segments at perimeter points (CCW)
        std::sort(onPerim.begin(), onPerim.end(),
                  [](const OnPerim& a, const OnPerim& b){ return a.angle < b.angle; });
        for (size_t i = 0; i < onPerim.size(); ++i) {
            const OnPerim& cur = onPerim[i];
            const OnPerim& nxt = onPerim[(i + 1) % onPerim.size()];
            float endAng = nxt.angle;
            if (endAng <= cur.angle) endAng += 2.0f * static_cast<float>(M_PI);
            edges.push_back({true, cur.ptId, nxt.ptId, static_cast<int>(ci), cur.angle, endAng});
        }
    }

    // Existing arcs: include them in adjacency too. Same intermediate-point
    // split as for lines - any sketch point lying on the arc's perimeter
    // inside the arc's angle range becomes a virtual split, so adjacency can
    // route through it.
    for (const auto& arc : m_arcs) {
        const SketchPoint* center = getPoint(arc.centerPointId);
        const SketchPoint* s = getPoint(arc.startPointId);
        const SketchPoint* e = getPoint(arc.endPointId);
        if (!center || !s || !e) continue;
        float sA = std::atan2(s->pos.y - center->pos.y, s->pos.x - center->pos.x);
        float eA = std::atan2(e->pos.y - center->pos.y, e->pos.x - center->pos.x);
        if (sA < 0.0f) sA += 2.0f * static_cast<float>(M_PI);
        if (eA < 0.0f) eA += 2.0f * static_cast<float>(M_PI);
        if (eA <= sA) eA += 2.0f * static_cast<float>(M_PI);
        int arcEncoded = -2 - static_cast<int>(&arc - &m_arcs[0]);

        struct Onarc { float angle; int id; };
        std::vector<Onarc> onarc;
        onarc.push_back({sA, arc.startPointId});
        onarc.push_back({eA, arc.endPointId});
        for (const auto& pt : m_points) {
            if (pt.id == arc.startPointId || pt.id == arc.endPointId ||
                pt.id == arc.centerPointId) continue;
            float d = glm::length(pt.pos - center->pos);
            if (std::abs(d - static_cast<float>(arc.radius)) > perimeterEpsilon) continue;
            float a = std::atan2(pt.pos.y - center->pos.y, pt.pos.x - center->pos.x);
            if (a < 0.0f) a += 2.0f * static_cast<float>(M_PI);
            // Bring `a` into the [sA, sA + 2π) range so it can be compared against eA.
            while (a < sA - 1e-4f) a += 2.0f * static_cast<float>(M_PI);
            if (a < sA + 1e-3f || a > eA - 1e-3f) continue;
            onarc.push_back({a, pt.id});
        }
        std::sort(onarc.begin(), onarc.end(),
                  [](const Onarc& x, const Onarc& y) { return x.angle < y.angle; });
        for (size_t i = 0; i + 1 < onarc.size(); ++i) {
            edges.push_back({true, onarc[i].id, onarc[i + 1].id, arcEncoded,
                              onarc[i].angle, onarc[i + 1].angle});
        }
    }

    // Splines: one adjacency edge from first to last control point. A
    // CLOSED spline (first == last point, e.g. the user finished by
    // clicking the start point) forms a loop on its own and the walker
    // closes it immediately.
    for (size_t si = 0; si < m_splines.size(); ++si) {
        const auto& sp = m_splines[si];
        if (sp.isConstruction) continue;
        if (sp.controlPointIds.size() < 2) continue;
        const bool closedSp = sp.controlPointIds.size() > 2 &&
                              sp.controlPointIds.front() == sp.controlPointIds.back();
        // Sample the curve (density MUST match emitOcctEdge's sampleSpline2D) and
        // find any adjacency node lying ON it other than the spline's own control
        // points - a line endpoint landed there, and the spline must split so the
        // loop-walker (and a dividing line) can route through that point.
        std::vector<glm::vec2> samp = sampleSpline2D(sp, 24);
        const int ns = static_cast<int>(samp.size());
        std::unordered_set<int> ownCtrl(sp.controlPointIds.begin(), sp.controlPointIds.end());
        // A landed point sits ANYWHERE on the curve (between samples), so project
        // each candidate onto the sample SEGMENTS, not just the vertices - a
        // vertex-only test misses a point on a chord and the loop never closes.
        struct SplineSplit { int seg; float t; int ptId; };   // on segment [seg, seg+1]
        std::vector<SplineSplit> splits;
        if (ns >= 3) {
            for (const auto& kv : coord) {
                if (ownCtrl.count(kv.first)) continue;
                int bestSeg = -1; float bestT = 0.0f, bestD = onLineTol;
                for (int i = 0; i + 1 < ns; ++i) {
                    glm::vec2 a = samp[i], ab = samp[i + 1] - a;
                    float len2 = glm::dot(ab, ab);
                    if (len2 < 1e-12f) continue;
                    float t = glm::clamp(glm::dot(kv.second - a, ab) / len2, 0.0f, 1.0f);
                    float d = glm::length(kv.second - (a + ab * t));
                    if (d < bestD) { bestD = d; bestSeg = i; bestT = t; }
                }
                if (bestSeg >= 0) splits.push_back({bestSeg, bestT, kv.first});
            }
            std::sort(splits.begin(), splits.end(),
                      [](const SplineSplit& a, const SplineSplit& b) {
                          return a.seg != b.seg ? a.seg < b.seg : a.t < b.t; });
        }
        if (splits.empty()) {
            EdgeSpec es;
            es.splineIdx = static_cast<int>(si);
            es.startPtId = sp.controlPointIds.front();
            es.endPtId = sp.controlPointIds.back();
            edges.push_back(es);
            continue;
        }
        // Contiguous sub-edges front -> cut0 -> ... -> back. A cut on segment s
        // ends the previous sub-edge at sample s and starts the next at sample
        // s+1; the exact cut point is pinned in emitOcctEdge.
        int prevStart = 0, prevPt = sp.controlPointIds.front();
        for (const auto& s : splits) {
            EdgeSpec es;
            es.splineIdx = static_cast<int>(si);
            es.startPtId = prevPt; es.endPtId = s.ptId;
            es.splineSampStart = prevStart; es.splineSampEnd = s.seg;
            edges.push_back(es);
            prevStart = s.seg + 1; prevPt = s.ptId;
        }
        EdgeSpec es;
        es.splineIdx = static_cast<int>(si);
        es.startPtId = prevPt;
        es.endPtId = closedSp ? sp.controlPointIds.front() : sp.controlPointIds.back();
        es.splineSampStart = prevStart; es.splineSampEnd = ns - 1;
        edges.push_back(es);
    }

    if (edges.empty()) return wires;

    // Prune dangling edges. An edge hanging off a free end - a vertex touched by
    // only one edge - can never be part of a closed loop, so iteratively drop
    // such edges until only the cycle core remains. This keeps the greedy walker
    // below from wandering down a tail, marking its edges used, failing to
    // close, and rolling back: e.g. a triangle drawn with three *crossing* lines
    // has six dangling tails past the corners that would otherwise trap it.
    // Profiles with no free ends (a plain rectangle, a circle) are unaffected.
    std::vector<bool> alive(edges.size(), true);
    {
        bool changed = true;
        while (changed) {
            changed = false;
            std::unordered_map<int, int> degree;
            for (size_t i = 0; i < edges.size(); ++i) {
                if (!alive[i]) continue;
                degree[edges[i].startPtId]++;
                degree[edges[i].endPtId]++;
            }
            for (size_t i = 0; i < edges.size(); ++i) {
                if (!alive[i]) continue;
                if (degree[edges[i].startPtId] < 2 || degree[edges[i].endPtId] < 2) {
                    alive[i] = false;
                    changed = true;
                }
            }
        }
    }

    auto emitOcctEdge = [&](const EdgeSpec& es, int fromPt, BRepBuilderAPI_MakeWire& wm) -> bool {
        // Resolve through the coord table so synthetic crossing nodes (which have
        // no SketchPoint) work alongside real points.
        auto sc = coord.find(es.startPtId);
        auto ec = coord.find(es.endPtId);
        if (sc == coord.end() || ec == coord.end()) return false;
        gp_Pnt p1 = sketchToWorld(sc->second);
        gp_Pnt p2 = sketchToWorld(ec->second);
        if (p1.Distance(p2) < 1e-10 && !es.isArc && es.splineIdx < 0)
            return false; // (a CLOSED spline legitimately starts where it ends)

        if (es.splineIdx >= 0) {
            // The SAME centripetal Catmull-Rom curve the renderer draws, densely
            // sampled and fitted with a B-spline - what you see is what extrudes.
            // A sub-edge (splineSampStart/End set, from a point landing on the
            // spline and splitting it) emits only that slice, with its ends pinned
            // to the shared points so the pieces + the landing line meet exactly.
            const SketchSpline& sp = m_splines[es.splineIdx];
            std::vector<glm::vec2> full = sampleSpline2D(sp, 24); // density matches adjacency
            const bool subEdge = (es.splineSampStart >= 0 && es.splineSampEnd >= 0);
            std::vector<glm::vec2> samp;
            if (subEdge) {
                int a = std::max(0, es.splineSampStart);
                int b = std::min(static_cast<int>(full.size()) - 1, es.splineSampEnd);
                samp.push_back(sc->second);                     // exact start (pinned)
                for (int i = a; i <= b; ++i) samp.push_back(full[i]);
                samp.push_back(ec->second);                     // exact end (pinned)
                // Drop a duplicate where a pinned end coincides with its sample
                // (front/back sub-edges begin/end ON a control-point sample).
                std::vector<glm::vec2> ded;
                for (const auto& q : samp)
                    if (ded.empty() || glm::length(q - ded.back()) > 1e-6f) ded.push_back(q);
                samp.swap(ded);
            } else {
                samp = std::move(full);
            }
            if (samp.size() < 2) return false;
            bool closedSp = !subEdge && sp.controlPointIds.size() > 2 &&
                            sp.controlPointIds.front() == sp.controlPointIds.back();
            if (fromPt == es.endPtId && !closedSp)
                std::reverse(samp.begin(), samp.end());
            try {
                Handle(Geom_BSplineCurve) curve;
                if (!subEdge) {
                    SplineEndCondition sc, ec;
                    splineEndConditions(sp, sc, ec);
                    if (sp.isC2 || (!closedSp && (sc.active || ec.active))) {
                        std::vector<glm::dvec3> pts3;
                        const size_t nCtrl = sp.controlPointIds.size() - (closedSp ? 1 : 0);
                        pts3.reserve(nCtrl);
                        for (size_t k = 0; k < nCtrl; ++k) {
                            const SketchPoint* cp = getPoint(sp.controlPointIds[k]);
                            if (!cp) continue;
                            const gp_Pnt w = sketchToWorld(cp->pos);
                            pts3.emplace_back(w.X(), w.Y(), w.Z());
                        }
                        const std::vector<fitspline::Constraint> fwdConds =
                            closedSp ? std::vector<fitspline::Constraint>{}
                                     : worldSplineEndConditions(sp, pts3);
                        std::vector<fitspline::Constraint> conds = fwdConds;
                        if (fromPt == es.endPtId && !closedSp) {
                            std::reverse(pts3.begin(), pts3.end());
                            const int lastIdx = static_cast<int>(pts3.size()) - 1;
                            for (auto& fc : conds) {
                                fc.index = lastIdx - fc.index;
                                fc.d1 = -fc.d1;
                            }
                        }
                        std::vector<double> params;
                        curve = exactSplineInterpolant(
                            pts3, closedSp, params, conds.empty() ? nullptr : &conds);
                        if (!curve.IsNull())
                            curve = Handle(Geom_BSplineCurve)::DownCast(curve->Copy());
                    }
                }
                if (curve.IsNull()) curve = splineCurve(samp);
                if (curve.IsNull()) return false;
                BRepBuilderAPI_MakeEdge mk(curve);
                if (!mk.IsDone()) return false;
                wm.Add(mk.Edge());
                // An edge that does not touch the wire is left out of it, and the next
                // one that does clears the error: the outline came back with a side
                // missing and was used all the same (#222).
                return wm.Error() != BRepBuilderAPI_DisconnectedWire;
            } catch (...) { return false; }
        }

        if (!es.isArc) {
            BRepBuilderAPI_MakeEdge mk(p1, p2);
            if (!mk.IsDone()) return false;
            wm.Add(mk.Edge());
            return true;
        }

        // Arc segment: figure out center/radius from either a circle index or an arc index
        glm::vec2 center2d(0); double radius = 0.0;
        if (es.circleId >= 0 && es.circleId < static_cast<int>(m_circles.size())) {
            const SketchCircle& c = m_circles[es.circleId];
            const SketchPoint* cp = getPoint(c.centerPointId);
            if (!cp) return false;
            center2d = cp->pos;
            radius = c.radius;
        } else {
            int arcIdx = -es.circleId - 2;
            if (arcIdx < 0 || arcIdx >= static_cast<int>(m_arcs.size())) return false;
            const SketchArc& a = m_arcs[arcIdx];
            const SketchPoint* cp = getPoint(a.centerPointId);
            if (!cp) return false;
            center2d = cp->pos;
            radius = a.radius;
        }

        // Walk direction: if we're entering from startPtId go CCW (start->end angles),
        // otherwise go the other way.
        float aStart = es.startAngle;
        float aEnd = es.endAngle;
        if (fromPt == es.endPtId) std::swap(aStart, aEnd);
        float aMid = 0.5f * (aStart + aEnd);
        glm::vec2 mid2d(center2d.x + std::cos(aMid) * static_cast<float>(radius),
                        center2d.y + std::sin(aMid) * static_cast<float>(radius));
        gp_Pnt mid3d = sketchToWorld(mid2d);

        // p1 must correspond to fromPt and p2 to the other end
        gp_Pnt fromPnt = (fromPt == es.startPtId) ? p1 : p2;
        gp_Pnt toPnt   = (fromPt == es.startPtId) ? p2 : p1;

        GC_MakeArcOfCircle arcMaker(fromPnt, mid3d, toPnt);
        if (!arcMaker.IsDone()) return false;
        BRepBuilderAPI_MakeEdge mk(arcMaker.Value());
        if (!mk.IsDone()) return false;
        wm.Add(mk.Edge());
        return true;
    };

    // ── Planar face traversal ──────────────────────────────────────────────
    // Trace every minimal face of the planar graph via half-edges: each
    // undirected edge becomes two directed half-edges, and at each vertex the
    // face turns to the next edge in angular order. Every DIRECTED half-edge is
    // used once, so two faces can share an edge - a bump attached to a loop, or
    // a region split by a chord - which the old one-use-per-edge greedy walker
    // could not (it consumed the shared edge for one face and starved the other,
    // merging the bump or breaking the main loop). The unbounded outer face
    // comes out clockwise and is dropped by its signed area.

    // A self-loop edge (a closed spline with no split points) is already a
    // complete closed wire - emit it directly and keep it out of the graph.
    std::vector<bool> edgeDead(edges.size(), false);
    for (size_t i = 0; i < edges.size(); ++i) {
        if (!alive[i]) { edgeDead[i] = true; continue; }
        if (edges[i].startPtId == edges[i].endPtId) {
            edgeDead[i] = true;
            BRepBuilderAPI_MakeWire wm;
            if (emitOcctEdge(edges[i], edges[i].startPtId, wm) && wm.IsDone())
                wires.push_back(wm.Wire());
        }
    }

    // COINCIDENT STRAIGHT EDGES collapse to one. Drawing a rectangle whose side
    // lands on an existing line - inevitable on a busy face, and what the 0.3mm
    // point snap encourages - produces two edges between the SAME pair of nodes.
    // The half-edge walker then sees two outgoing half-edges at an identical
    // angle, so nextHE's "clockwise of the twin" can pick the duplicate instead
    // of turning the corner: the walk escapes along the twin, the enclosed area
    // never closes as its own face, and its half-edges are absorbed into the
    // surrounding one. The visible result is a rectangle with NO selectable
    // region, so clicking inside it picks the whole surrounding face - and a
    // push/pull there cut an entire box wall away (Steve's antenna tracker).
    //
    // Curves are excluded: two arcs (or an arc and a line) between the same two
    // points are genuinely different edges bounding real area between them.
    {
        std::set<std::pair<int, int>> seenStraight;
        for (size_t i = 0; i < edges.size(); ++i) {
            if (edgeDead[i]) continue;
            const EdgeSpec& e = edges[i];
            if (e.isArc || e.splineIdx >= 0) continue;
            const int lo = std::min(e.startPtId, e.endPtId);
            const int hi = std::max(e.startPtId, e.endPtId);
            if (!seenStraight.insert({lo, hi}).second) edgeDead[i] = true;
        }
    }

    // 2D polyline of an edge from its `from` endpoint to its `to` endpoint,
    // curves sampled - used both for the outgoing tangent (so a spline's two
    // sub-arcs leaving a shared point are ordered right) and for the face's TRUE
    // signed area (a corners-only polygon has ~zero area for a 2-spline loop).
    auto edgePolyline = [&](const EdgeSpec& es, int fromPt) -> std::vector<glm::vec2> {
        std::vector<glm::vec2> pts;
        auto sc = coord.find(es.startPtId), ec = coord.find(es.endPtId);
        glm::vec2 sPos = (sc != coord.end()) ? sc->second : glm::vec2(0.0f);
        glm::vec2 ePos = (ec != coord.end()) ? ec->second : glm::vec2(0.0f);
        if (es.splineIdx >= 0) {
            const SketchSpline& sp = m_splines[es.splineIdx];
            std::vector<glm::vec2> full = sampleSpline2D(sp, 24);
            if (es.splineSampStart >= 0 && es.splineSampEnd >= 0 && !full.empty()) {
                int a = std::max(0, es.splineSampStart);
                int b = std::min(static_cast<int>(full.size()) - 1, es.splineSampEnd);
                pts.push_back(sPos);
                for (int i = a; i <= b; ++i) pts.push_back(full[i]);
                pts.push_back(ePos);
                std::vector<glm::vec2> ded;
                for (const auto& q : pts)
                    if (ded.empty() || glm::length(q - ded.back()) > 1e-6f) ded.push_back(q);
                pts.swap(ded);
            } else {
                pts = full;
            }
        } else if (es.isArc) {
            glm::vec2 center(0); double radius = 0; bool ok = false;
            if (es.circleId >= 0 && es.circleId < static_cast<int>(m_circles.size())) {
                if (const SketchPoint* cp = getPoint(m_circles[es.circleId].centerPointId)) {
                    center = cp->pos; radius = m_circles[es.circleId].radius; ok = true; }
            } else {
                int ai = -es.circleId - 2;
                if (ai >= 0 && ai < static_cast<int>(m_arcs.size()))
                    if (const SketchPoint* cp = getPoint(m_arcs[ai].centerPointId)) {
                        center = cp->pos; radius = m_arcs[ai].radius; ok = true; }
            }
            if (ok && radius > 1e-9) {
                const int N = 12;
                for (int k = 0; k <= N; ++k) {
                    float ang = es.startAngle + (es.endAngle - es.startAngle) * (static_cast<float>(k) / N);
                    pts.push_back(center + glm::vec2(std::cos(ang), std::sin(ang)) * static_cast<float>(radius));
                }
            }
        }
        if (pts.size() < 2) pts = {sPos, ePos};
        if (fromPt == es.endPtId) std::reverse(pts.begin(), pts.end());
        return pts;
    };
    auto outgoingDir = [&](const EdgeSpec& es, int vpt) -> glm::vec2 {
        std::vector<glm::vec2> poly = edgePolyline(es, vpt);
        if (poly.size() < 2) return glm::vec2(1.0f, 0.0f);
        glm::vec2 d = poly[1] - poly[0];
        float l = glm::length(d);
        return l > 1e-9f ? d / l : glm::vec2(1.0f, 0.0f);
    };

    // Half-edges: 2*i = start->end, 2*i+1 = end->start (twin = index ^ 1).
    struct HE { int edge; int from; int to; float ang; };
    std::vector<HE> he(edges.size() * 2, HE{-1, -1, -1, 0.0f});
    for (size_t i = 0; i < edges.size(); ++i) {
        if (edgeDead[i]) continue;
        glm::vec2 ds = outgoingDir(edges[i], edges[i].startPtId);
        glm::vec2 de = outgoingDir(edges[i], edges[i].endPtId);
        he[2 * i]     = {static_cast<int>(i), edges[i].startPtId, edges[i].endPtId, std::atan2(ds.y, ds.x)};
        he[2 * i + 1] = {static_cast<int>(i), edges[i].endPtId, edges[i].startPtId, std::atan2(de.y, de.x)};
    }
    std::unordered_map<int, std::vector<int>> outHE;
    for (int i = 0; i < static_cast<int>(he.size()); ++i)
        if (he[i].edge >= 0) outHE[he[i].from].push_back(i);
    for (auto& kv : outHE)
        std::sort(kv.second.begin(), kv.second.end(),
                  [&](int a, int b) { return he[a].ang < he[b].ang; });

    // Face's next half-edge: at the arrival vertex, the edge immediately
    // clockwise of the twin in the CCW angular order.
    auto nextHE = [&](int h) -> int {
        int v = he[h].to, t = h ^ 1;       // twin is an outgoing half-edge at v
        auto it = outHE.find(v);
        if (it == outHE.end()) return -1;
        const auto& lst = it->second;
        int pos = -1, n = static_cast<int>(lst.size());
        for (int i = 0; i < n; ++i) if (lst[i] == t) { pos = i; break; }
        if (pos < 0) return -1;
        return lst[(pos - 1 + n) % n];
    };

    std::vector<bool> heUsed(he.size(), false);
    for (int h0 = 0; h0 < static_cast<int>(he.size()); ++h0) {
        if (he[h0].edge < 0 || heUsed[h0]) continue;
        std::vector<int> face;
        int h = h0; bool closed = false;
        for (int step = 0; step <= static_cast<int>(he.size()); ++step) {
            if (h < 0 || heUsed[h]) break;
            heUsed[h] = true; face.push_back(h);
            int nh = nextHE(h);
            if (nh == h0) { closed = true; break; }
            h = nh;
        }
        if (!closed || face.empty()) continue;
        // TRUE signed area from the sampled face outline (a corners-only polygon
        // is ~zero for a 2-spline loop): keep CCW interior faces, drop the CW
        // unbounded outer face and any zero-area degenerate.
        std::vector<glm::vec2> poly;
        for (int hh : face) {
            std::vector<glm::vec2> ep = edgePolyline(edges[he[hh].edge], he[hh].from);
            for (size_t k = (poly.empty() ? 0 : 1); k < ep.size(); ++k) poly.push_back(ep[k]);
        }
        double area2 = 0;
        for (size_t k = 0; k < poly.size(); ++k) {
            const glm::vec2& A = poly[k];
            const glm::vec2& B = poly[(k + 1) % poly.size()];
            area2 += static_cast<double>(A.x) * B.y - static_cast<double>(B.x) * A.y;
        }
        if (area2 <= 1e-7) continue;
        BRepBuilderAPI_MakeWire wireMaker;
        bool valid = true;
        for (int hh : face) {
            const EdgeSpec& es = edges[he[hh].edge];
            // Skip a zero-length line (degenerate duplicate points) rather than
            // failing the whole wire (that used to drop SVG circles).
            if (!es.isArc && es.splineIdx < 0) {
                auto sc = coord.find(es.startPtId), ec = coord.find(es.endPtId);
                if (sc != coord.end() && ec != coord.end() &&
                    glm::length(sc->second - ec->second) < 1e-6f) continue;
            }
            if (!emitOcctEdge(es, he[hh].from, wireMaker)) { valid = false; break; }
        }
        if (valid && wireMaker.IsDone()) wires.push_back(wireMaker.Wire());
    }

    return wires;
}

namespace {

// Sample a 2D point on a wire (used as a "representative" for containment tests).
// We pick the midpoint of the first edge in sketch-plane coordinates.
glm::vec2 sampleWirePoint(const TopoDS_Wire& wire, const gp_Pln& plane) {
    gp_Ax3 ax = plane.Position();
    gp_Pnt origin = ax.Location();
    gp_Dir xd = ax.XDirection();
    gp_Dir yd = ax.YDirection();

    auto toSketch2D = [&](const gp_Pnt& w) {
        gp_Vec v(origin, w);
        return glm::vec2(static_cast<float>(v.Dot(gp_Vec(xd))),
                         static_cast<float>(v.Dot(gp_Vec(yd))));
    };

    BRepTools_WireExplorer ex(wire);
    if (!ex.More()) return glm::vec2(0);
    TopoDS_Edge edge = TopoDS::Edge(ex.Current());
    double f, l;
    Handle(Geom_Curve) curve = BRep_Tool::Curve(edge, f, l);
    if (curve.IsNull()) return glm::vec2(0);
    gp_Pnt mid;
    curve->D0((f + l) * 0.5, mid);
    return toSketch2D(mid);
}

// Densely sample a wire's perimeter into 2D sketch-plane points.
void densifyWire2D(const TopoDS_Wire& wire, const gp_Pln& plane,
                   std::vector<glm::vec2>& out, int samplesPerEdge = 32) {
    gp_Ax3 ax = plane.Position();
    gp_Pnt origin = ax.Location();
    gp_Dir xd = ax.XDirection();
    gp_Dir yd = ax.YDirection();
    auto toSketch2D = [&](const gp_Pnt& w) {
        gp_Vec v(origin, w);
        return glm::vec2(static_cast<float>(v.Dot(gp_Vec(xd))),
                         static_cast<float>(v.Dot(gp_Vec(yd))));
    };

    for (BRepTools_WireExplorer ex(wire); ex.More(); ex.Next()) {
        TopoDS_Edge edge = TopoDS::Edge(ex.Current());
        double f, l;
        Handle(Geom_Curve) curve = BRep_Tool::Curve(edge, f, l);
        if (curve.IsNull()) continue;
        // Sample in the WIRE's traversal direction, not the curve's natural
        // f->l one. BRepTools_WireExplorer walks edges head-to-tail, but a
        // TopAbs_REVERSED edge (which the BOP region-builder routinely emits
        // for multi-loop sketches) runs opposite to its curve parameter - so
        // sampling f->l appends its points backwards, producing a self-
        // intersecting polygon that makes the even-odd point-in-polygon test
        // miscount. Honouring the orientation keeps the polygon simple so
        // interior clicks land. (Same scramble noted in getSourceFaceCentroid.)
        const bool rev = (ex.Orientation() == TopAbs_REVERSED);
        // One edge can be a whole outline (a long spline); a fixed count cuts its
        // corners, and a click there lands on the wrong side of it (#222).
        int count = samplesPerEdge;
        const BRepAdaptor_Curve shape(edge);
        if (shape.GetType() == GeomAbs_BSplineCurve)
            count = std::clamp(2 * shape.NbPoles(), samplesPerEdge, 1024);
        for (int i = 0; i < count; ++i) {
            double frac = double(i) / count;
            double t = rev ? l - (l - f) * frac : f + (l - f) * frac;
            gp_Pnt p;
            curve->D0(t, p);
            out.push_back(toSketch2D(p));
        }
    }
}

// Standard ray-cast point-in-polygon (winding-independent, counts crossings).
//
// A point STRICTLY inside a region (outer wire minus holes), for the cases where
// the area centroid is not: a ring's lies in its hole, a crescent's outside its
// own band. Horizontal scanlines through the densified loops; the midpoint of
// the widest span between an entry and an exit (even-odd across outer and hole
// loops alike) is as far from the boundary as the sampling can find. Returns
// false for a degenerate region with no span.
bool interiorPoint2D(const std::vector<std::vector<glm::vec2>>& loops, glm::vec2& out) {
    float ymin = 1e30f, ymax = -1e30f;
    for (const auto& l : loops)
        for (const auto& p : l) { ymin = std::min(ymin, p.y); ymax = std::max(ymax, p.y); }
    if (!(ymax > ymin)) return false;
    float bestW = 0.0f;
    constexpr int kScanlines = 24;
    std::vector<float> xs;
    for (int k = 0; k < kScanlines; ++k) {
        const float y = ymin + (ymax - ymin) * (static_cast<float>(k) + 0.5f) / kScanlines;
        xs.clear();
        for (const auto& l : loops) {
            const size_t n = l.size();
            for (size_t i = 0, j = n - 1; i < n; j = i++) {
                const glm::vec2& a = l[i];
                const glm::vec2& b = l[j];
                if ((a.y > y) == (b.y > y)) continue;
                xs.push_back(a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y));
            }
        }
        std::sort(xs.begin(), xs.end());
        for (size_t i = 0; i + 1 < xs.size(); i += 2) {
            const float w = xs[i + 1] - xs[i];
            if (w > bestW) { bestW = w; out = glm::vec2(0.5f * (xs[i] + xs[i + 1]), y); }
        }
    }
    return bestW > 1e-6f;
}

// Tolerance (mm) the region build treats two edges as coincident at. Sketch
// points are float32, so a sketch line drawn along a host-face edge lands a
// few 1e-6 mm to 1e-4 mm off it - not exactly on it, which is the one case
// OCCT's edge-edge intersection handles badly. On a lofted B-spline plate
// that cost 25 s of intersection recursion (minutes on a tablet), produced
// 194 sliver regions (< 0.01 mm^2) beside the 5 real ones, and made a Push/Pull
// cut through the plate remove 3.5 mm^3 instead of ~1138 mm^3. 1e-3 mm is
// ~16x float32 resolution at 1000 mm, and far below anything a print or a
// drawing resolves. 2e-4 left 29 regions on that part; 5e-4 and up gave the 5.
constexpr double kRegionFuzzMm = 1.0e-3;

bool pointInPolygon2D(const std::vector<glm::vec2>& poly, glm::vec2 p) {
    bool inside = false;
    size_t n = poly.size();
    if (n < 3) return false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const auto& a = poly[i];
        const auto& b = poly[j];
        bool intersect = ((a.y > p.y) != (b.y > p.y)) &&
            (p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y + 1e-30f) + a.x);
        if (intersect) inside = !inside;
    }
    return inside;
}

} // anonymous

std::vector<Sketch::Region> Sketch::buildRegions() const {
    const uint64_t h = geometryHash();
    if (m_regionCacheValid && h == m_regionHash) return m_regionCache;
    m_regionCache = buildRegionsUncached(Message_ProgressRange());
    m_regionHash = h;
    m_regionCacheValid = true;
    return m_regionCache;
}

bool Sketch::regionBuildIsHeavy() const {
    constexpr size_t kHeavySplinePoints = 100;
    for (const auto& sp : m_splines)
        if (sp.controlPointIds.size() > kHeavySplinePoints) return true;
    return false;
}

int Sketch::regionAtAnchor(const std::vector<Region>& regions, glm::vec2 anchor) const {
    // Regions partition the plane, so a point inside one is inside only it.
    for (size_t i = 0; i < regions.size(); ++i)
        if (isPointInRegion(regions[i], anchor)) return static_cast<int>(i);
    // A representative point that had to sit ON the outer wire (an annulus whose
    // centroid is in the hole) is not strictly inside: accept a hair of slack,
    // but only when exactly one region claims it.
    int hit = -1;
    for (size_t i = 0; i < regions.size(); ++i) {
        if (!isPointInOrNearRegion(regions[i], anchor, 1.0e-3f)) continue;
        if (hit >= 0) return -1;
        hit = static_cast<int>(i);
    }
    return hit;
}

bool Sketch::toggleFill(const std::vector<Region>& regions, int regionIndex) {
    if (regionIndex < 0 || regionIndex >= static_cast<int>(regions.size())) return false;
    // Drop EVERY anchor resolving to this region, not just the first: two
    // regions merged by an edit (a dividing line deleted) leave both their
    // anchors in the one survivor, and a single click must still clear it.
    const size_t before = m_fillAnchors.size();
    m_fillAnchors.erase(
        std::remove_if(m_fillAnchors.begin(), m_fillAnchors.end(),
                       [&](glm::vec2 a) { return regionAtAnchor(regions, a) == regionIndex; }),
        m_fillAnchors.end());
    if (m_fillAnchors.size() != before) return false;
    m_fillAnchors.push_back(regions[regionIndex].representativePoint);
    return true;
}

std::vector<int> Sketch::filledRegions(const std::vector<Region>& regions) const {
    std::vector<int> out;
    for (glm::vec2 a : m_fillAnchors) {
        const int idx = regionAtAnchor(regions, a);
        if (idx >= 0) out.push_back(idx);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<int> Sketch::filledRegionsCached() const {
    if (m_fillAnchors.empty() || !regionsCached()) return {};
    uint64_t key = geometryHash();
    for (glm::vec2 a : m_fillAnchors) {
        uint32_t b[2];
        std::memcpy(b, &a, sizeof b);
        key = (key ^ b[0]) * 1099511628211ull;
        key = (key ^ b[1]) * 1099511628211ull;
    }
    key ^= m_fillAnchors.size();
    if (!m_filledIdxValid || m_filledIdxKey != key) {
        m_filledIdxCache = filledRegions(m_regionCache);
        m_filledIdxKey = key;
        m_filledIdxValid = true;
    }
    return m_filledIdxCache;
}

std::vector<std::vector<glm::vec2>> Sketch::regionLoops2D(const Region& region) const {
    const gp_Ax3& ax = m_plane.Position();
    const gp_Pnt origin = ax.Location();
    const gp_Vec xd(ax.XDirection()), yd(ax.YDirection());
    auto loopOf = [&](const TopoDS_Wire& wire) {
        std::vector<glm::vec2> pts;
        for (BRepTools_WireExplorer ex(wire); ex.More(); ex.Next()) {
            const TopoDS_Edge& edge = ex.Current();
            BRepAdaptor_Curve c(edge);
            const double f = c.FirstParameter(), l = c.LastParameter();
            // Each edge contributes its START (in wire order) up to, not
            // including, its end - the next edge starts there. Orientation as
            // in densifyWire2D: a REVERSED edge runs against its parameter.
            const bool rev = (ex.Orientation() == TopAbs_REVERSED);
            int n = 1;
            if (c.GetType() != GeomAbs_Line) {
                // ~0.2 mm chords: on a 1 mm radius that is a 0.005 mm sag.
                double len = 0.0;
                try { len = GCPnts_AbscissaPoint::Length(c); } catch (...) {}
                n = std::clamp(static_cast<int>(len / 0.2) + 1, 16, 1024);
            }
            for (int i = 0; i < n; ++i) {
                const double frac = static_cast<double>(i) / n;
                const gp_Vec v(origin, c.Value(rev ? l - (l - f) * frac : f + (l - f) * frac));
                pts.emplace_back(static_cast<float>(v.Dot(xd)), static_cast<float>(v.Dot(yd)));
            }
        }
        return pts;
    };
    std::vector<std::vector<glm::vec2>> loops;
    auto outer = loopOf(region.outerWire);
    if (outer.size() < 3) return loops;
    loops.push_back(std::move(outer));
    for (const auto& h : region.holeWires) {
        auto hole = loopOf(h);
        if (hole.size() >= 3) loops.push_back(std::move(hole));
    }
    return loops;
}

bool Sketch::regionsCached() const {
    return m_regionCacheValid && geometryHash() == m_regionHash;
}

bool Sketch::adoptRegions(uint64_t key, std::vector<Region> regions) const {
    if (key != geometryHash()) return false;
    m_regionCache = std::move(regions);
    m_regionHash = key;
    m_regionCacheValid = true;
    return true;
}

// FNV-1a over everything region construction depends on. ~10 µs on a text
// sketch - noise next to the general fuse this guards (tens of ms).
uint64_t Sketch::geometryHash() const {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](const void* data, size_t n) {
        const unsigned char* b = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < n; ++i) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
    };
    auto mixI = [&](int v) { mix(&v, sizeof v); };
    auto mixF = [&](float v) { mix(&v, sizeof v); };
    auto mixD = [&](double v) { mix(&v, sizeof v); };

    const gp_Ax3& ax = m_plane.Position();
    mixD(ax.Location().X()); mixD(ax.Location().Y()); mixD(ax.Location().Z());
    mixD(ax.Direction().X()); mixD(ax.Direction().Y()); mixD(ax.Direction().Z());
    mixD(ax.XDirection().X()); mixD(ax.XDirection().Y()); mixD(ax.XDirection().Z());

    for (const auto& p : m_points) {
        mixI(p.id); mixF(p.pos.x); mixF(p.pos.y);
        mixI(p.isConstruction ? 1 : 0);
    }
    for (const auto& l : m_lines) {
        mixI(l.id); mixI(l.startPointId); mixI(l.endPointId);
        mixI(l.isConstruction ? 1 : 0);
    }
    for (const auto& c : m_circles) {
        mixI(c.id); mixI(c.centerPointId); mixD(c.radius);
        mixI(c.isConstruction ? 1 : 0);
    }
    for (const auto& a : m_arcs) {
        mixI(a.id); mixI(a.centerPointId); mixI(a.startPointId);
        mixI(a.endPointId); mixD(a.radius);
        mixI(a.isConstruction ? 1 : 0);
    }
    for (const auto& s : m_splines) {
        mixI(s.id);
        for (int id : s.controlPointIds) mixI(id);
        mixI(s.isConstruction ? 1 : 0);
    }
    for (const auto& g : m_polygons) {
        mixI(g.id); mixI(g.centerPointId); mixD(g.radius); mixI(g.sides);
        mixI(g.isConstruction ? 1 : 0);
    }
    mixI(m_sourceBodyId);
    // Source face identity: the TShape pointer changes whenever the host
    // body is regenerated, which is exactly when grafted holes can change.
    const void* tsh =
        m_sourceFace.IsNull() ? nullptr : m_sourceFace.TShape().get();
    mix(&tsh, sizeof tsh);
    // Plane pose: the 2D geometry projects to 3D through the plane, so the
    // cached 3D regions must rebuild when the sketch moves (e.g. Move Face
    // translates the plane) even though the 2D ids are unchanged.
    {
        gp_Pnt o = m_plane.Location();
        gp_Dir z = m_plane.Axis().Direction();
        gp_Dir x = m_plane.XAxis().Direction();
        double pv[9] = { o.X(), o.Y(), o.Z(), z.X(), z.Y(), z.Z(),
                         x.X(), x.Y(), x.Z() };
        mix(pv, sizeof pv);
    }
    return h;
}

TopoDS_Shape Sketch::buildProfileShape() const {
    if (hasConstructionGeometry()) return withoutConstruction().buildProfileShape();
    auto wires = buildWires();
    if (wires.empty()) return TopoDS_Shape();
    const size_t n = wires.size();

    // Containment matrix from densified 2D polygons. n is small (a busy
    // SVG is a few dozen wires); the n² point-in-polygon pass is trivial
    // next to the boolean work below.
    std::vector<std::vector<glm::vec2>> polys(n);
    for (size_t i = 0; i < n; ++i)
        densifyWire2D(wires[i], m_plane, polys[i]);

    std::vector<std::vector<bool>> inside(n, std::vector<bool>(n, false));
    std::vector<int> depth(n, 0);
    for (size_t i = 0; i < n; ++i) {
        if (polys[i].size() < 3) continue;
        const size_t stepI = std::max<size_t>(1, polys[i].size() / 24);
        for (size_t j = 0; j < n; ++j) {
            if (i == j || polys[j].size() < 3) continue;
            // i ⊂ j  iff MOST of i's boundary points lie inside j. The old test
            // used a single vertex (polys[i][0]), which flips on float luck when
            // a counter grazes its glyph's edge - that's why A/R counters were
            // detected inconsistently. Sampling many points is robust, and keeps
            // concentric rings right (an outer ring's points sit OUTSIDE its
            // own counter, so it's never nested in its own hole).
            size_t in = 0, tested = 0;
            for (size_t k = 0; k < polys[i].size(); k += stepI) {
                ++tested;
                if (pointInPolygon2D(polys[j], polys[i][k])) ++in;
            }
            if (tested && in * 2 > tested) { inside[i][j] = true; depth[i]++; }
        }
    }
    // Direct parent of an odd-depth wire: its container one level up.
    std::vector<int> parent(n, -1);
    for (size_t i = 0; i < n; ++i) {
        if (depth[i] % 2 == 0) continue;
        for (size_t j = 0; j < n; ++j) {
            if (inside[i][j] && depth[j] == depth[i] - 1) {
                parent[i] = static_cast<int>(j);
                break;
            }
        }
    }

    // One face per island; holes removed by boolean cut (no wire-winding
    // coordination - the lesson from the projection op's aperture bug).
    auto wireFace = [&](TopoDS_Wire w) -> TopoDS_Face {
        for (int attempt = 0; attempt < 2; ++attempt) {
            BRepBuilderAPI_MakeFace mf(m_plane, w);
            if (!mf.IsDone()) return TopoDS_Face();
            // The fixer can throw on an outline that crosses itself. This runs
            // straight from a menu click with nothing above it to catch, so that
            // closed the program (#222). No face is the honest answer, and the
            // caller already tells the user there is nothing to extrude.
            TopoDS_Face cand;
            try {
                ShapeFix_Face fix(mf.Face());
                fix.FixOrientationMode() = 1;
                fix.FixWireMode() = 1;
                // An edge that crosses ITSELF is not repairable here: trying took
                // 20 s on a figure of eight and threw on others.
                fix.FixWireTool()->FixSelfIntersectingEdgeMode() = 0;
                fix.Perform();
                cand = fix.Face();
            } catch (...) { return TopoDS_Face(); }
            if (cand.IsNull()) return TopoDS_Face();
            GProp_GProps g;
            BRepGProp::SurfaceProperties(cand, g);
            if (g.Mass() > 0.0 && BRepCheck_Analyzer(cand).IsValid())
                return cand;
            w.Reverse();
        }
        return TopoDS_Face();
    };

    TopoDS_Compound comp;
    BRep_Builder bb;
    bb.MakeCompound(comp);
    int islands = 0;
    for (size_t i = 0; i < n; ++i) {
        if (depth[i] % 2 != 0) continue; // hole, consumed by its parent
        // #60: an even-depth island nested >=2 levels deep floats inside
        // another island's hole - a "plug" (e.g. the inner circle of a
        // stepped/counterbore hole, which sits inside both the part outline
        // AND the counterbore circle). Even-odd parity fills it solid, but a
        // single extruded profile must be connected material: sweeping a
        // floating plug drops a disconnected lump into the body. Skip it - the
        // hole stays open, matching the intent of a stepped hole.
        if (depth[i] >= 2) continue;
        TopoDS_Face outer = wireFace(wires[i]);
        if (outer.IsNull()) continue;
        TopTools_ListOfShape holeFaces;
        for (size_t j = 0; j < n; ++j) {
            if (parent[j] != static_cast<int>(i)) continue;
            TopoDS_Face hf = wireFace(wires[j]);
            if (!hf.IsNull()) holeFaces.Append(hf);
        }
        TopoDS_Shape island = outer;
        if (!holeFaces.IsEmpty()) {
            try {
                BRepAlgoAPI_Cut cut;
                TopTools_ListOfShape args;
                args.Append(outer);
                cut.SetArguments(args);
                cut.SetTools(holeFaces);
                cut.Build();
                if (cut.IsDone() && !cut.Shape().IsNull())
                    island = cut.Shape();
            } catch (...) {}
        }
        for (TopExp_Explorer fx(island, TopAbs_FACE); fx.More(); fx.Next()) {
            bb.Add(comp, fx.Current());
            islands++;
        }
    }
    if (islands == 0) return TopoDS_Shape();
    return comp;
}

std::vector<Sketch::Region> Sketch::buildRegionsUncached(
    const Message_ProgressRange& range) const {
    if (hasConstructionGeometry())
        return withoutConstruction().buildRegionsUncached(range);
    std::vector<Region> regions;
    // Two steps, the only two that run long: the general fuse, then the
    // open-curve splitter. Both poll the range, so an off-thread build that
    // has been superseded stops inside the boolean (SketchRegionWorker).
    Message_ProgressScope steps(range, nullptr, 2);

    // Build a planar face from every closed wire the sketch forms. Each
    // sketch face is then augmented with any holes from the source face
    // that fall fully inside it - BOPAlgo_Builder doesn't split coplanar
    // faces when their edges don't intersect, so a sketch drawn AROUND an
    // existing hole would otherwise come out as a solid disk and a
    // push/pull would yield a solid bar instead of a tube.
    auto wires = buildWires();
    std::vector<TopoDS_Wire> sourceHoleWires;
    TopoDS_Wire sourceOuterWire;
    if (!m_sourceFace.IsNull()) {
        sourceOuterWire = BRepTools::OuterWire(m_sourceFace);
        for (TopExp_Explorer we(m_sourceFace, TopAbs_WIRE); we.More(); we.Next()) {
            TopoDS_Wire w = TopoDS::Wire(we.Current());
            if (!sourceOuterWire.IsNull() && !w.IsSame(sourceOuterWire)) {
                sourceHoleWires.push_back(w);
            }
        }
    }
    // Densify a wire to 2D sketch-plane points so we can do polygon-in-polygon tests.
    auto wireTo2D = [&](const TopoDS_Wire& w) -> std::vector<glm::vec2> {
        std::vector<glm::vec2> poly;
        densifyWire2D(w, m_plane, poly);
        return poly;
    };
    std::vector<std::vector<glm::vec2>> holePolys;
    holePolys.reserve(sourceHoleWires.size());
    for (const auto& hw : sourceHoleWires) holePolys.push_back(wireTo2D(hw));

    std::vector<TopoDS_Face> faces;
    for (const auto& w : wires) {
        BRepBuilderAPI_MakeFace mf(m_plane, w);
        if (!mf.IsDone()) continue;
        TopoDS_Face f = mf.Face();
        // Subtract any source-face holes that lie fully inside this sketch face.
        std::vector<glm::vec2> outerPoly = wireTo2D(w);
        int grafted = 0;
        for (size_t i = 0; i < sourceHoleWires.size(); ++i) {
            const auto& holePoly = holePolys[i];
            if (holePoly.empty()) continue;
            // Sample test: every densified point of the hole must lie inside
            // the sketch's outer polygon. (densifyWire2D produces enough
            // samples that a clean "all inside" check is reliable.)
            bool allInside = true;
            for (const auto& p : holePoly) {
                if (!pointInPolygon2D(outerPoly, p)) { allInside = false; break; }
            }
            if (!allInside) continue;
            // Graft this hole into the sketch face as an inner wire.
            BRepBuilderAPI_MakeFace addHole(f);
            addHole.Add(TopoDS::Wire(sourceHoleWires[i].Reversed()));
            if (addHole.IsDone()) {
                f = addHole.Face();
                ++grafted;
            }
        }
        faces.push_back(f);
        (void)grafted; // counter retained in case a debug log is re-added later
    }
    // Include the source face so leftover area outside the drawn shapes
    // (but inside the host face) is also selectable.
    if (!m_sourceFace.IsNull()) {
        faces.push_back(m_sourceFace);
    }

    if (faces.empty()) return regions;

    // Partition the union of all faces into atomic, non-overlapping regions.
    // General-fusing the faces splits every overlap into its own face - the lens
    // where two shapes cross, the surrounding crescents, an annulus where one
    // shape sits inside another - so each piece can be selected and push/pulled
    // independently. (This is what makes intersecting shapes selectable.) A lone
    // face has nothing to fuse, and a one-argument general fuse is invalid, so
    // use it directly in that case.
    std::vector<TopoDS_Face> atomic;
    if (faces.size() == 1) {
        atomic.push_back(faces.front());
    } else {
        try {
            BOPAlgo_Builder gf;
            for (const auto& f : faces) gf.AddArgument(f);
            gf.SetFuzzyValue(kRegionFuzzMm);
            gf.Perform(steps.Next());
            if (!gf.HasErrors()) {
                for (TopExp_Explorer ex(gf.Shape(), TopAbs_FACE); ex.More(); ex.Next())
                    atomic.push_back(TopoDS::Face(ex.Current()));
            }
        } catch (...) {}
        if (atomic.empty()) atomic = faces; // fall back to the un-fused faces
    }

    // Split those faces by every open sketch curve, so an interior curve that
    // divides a region (e.g. a wall splitting a room) yields separate selectable
    // cells. Curves that merely trace a face boundary are no-ops here; only those
    // crossing a face's interior actually subdivide it. (GF above handles closed
    // overlaps/holes; this handles open dividing lines, ARCS and splines - the
    // greedy wire-walker in buildWires can miss interior bands bounded by two
    // arcs, so feeding the arcs to the splitter recovers those cells.)
    {
        TopTools_ListOfShape toolEdges;
        // A tool curve should only SUBDIVIDE a face when it crosses the interior;
        // one that merely traces the boundary must be a no-op. BOPAlgo honours
        // that for straight edges, but a boundary ARC gets imprinted and carves a
        // thin sliver off each rounded corner (newly visible once SVG import
        // recovers real arcs). So only feed a curve whose midpoint has face
        // interior on BOTH sides - true for an interior divider, false for a
        // boundary edge.
        std::vector<std::vector<glm::vec2>> atomicPolys;
        for (const auto& f : atomic) {
            std::vector<glm::vec2> poly;
            densifyWire2D(BRepTools::OuterWire(f), m_plane, poly);
            if (!poly.empty()) atomicPolys.push_back(std::move(poly));
        }
        glm::vec2 abMin(0.0f), abMax(0.0f); bool haveAB = false;
        for (const auto& poly : atomicPolys)
            for (const auto& q : poly) {
                if (!haveAB) { abMin = abMax = q; haveAB = true; }
                else { abMin.x = std::min(abMin.x, q.x); abMin.y = std::min(abMin.y, q.y);
                       abMax.x = std::max(abMax.x, q.x); abMax.y = std::max(abMax.y, q.y); }
            }
        const float divEps = std::max(1e-4f,
            0.01f * glm::length(abMax - abMin));
        auto insideAny = [&](glm::vec2 p) {
            for (const auto& poly : atomicPolys)
                if (pointInPolygon2D(poly, p)) return true;
            return false;
        };
        auto isDivider = [&](glm::vec2 mid, glm::vec2 nrm) {
            float nl = glm::length(nrm);
            if (nl < 1e-9f) return true;           // degenerate: leave as-is
            nrm /= nl;
            return insideAny(mid + nrm * divEps) && insideAny(mid - nrm * divEps);
        };
        for (const auto& line : m_lines) {
            const SketchPoint* a = getPoint(line.startPointId);
            const SketchPoint* b = getPoint(line.endPointId);
            if (!a || !b) continue;
            gp_Pnt p1 = sketchToWorld(a->pos);
            gp_Pnt p2 = sketchToWorld(b->pos);
            if (p1.Distance(p2) < 1e-9) continue;
            glm::vec2 mid = 0.5f * (a->pos + b->pos);
            glm::vec2 nrm(-(b->pos.y - a->pos.y), b->pos.x - a->pos.x);
            if (!isDivider(mid, nrm)) continue;
            BRepBuilderAPI_MakeEdge mk(p1, p2);
            if (mk.IsDone()) toolEdges.Append(mk.Edge());
        }
        // Arcs as dividing tools - same three-point construction as emitOcctEdge.
        for (const auto& arc : m_arcs) {
            const SketchPoint* c = getPoint(arc.centerPointId);
            const SketchPoint* s = getPoint(arc.startPointId);
            const SketchPoint* e = getPoint(arc.endPointId);
            if (!c || !s || !e) continue;
            float sA = std::atan2(s->pos.y - c->pos.y, s->pos.x - c->pos.x);
            float eA = std::atan2(e->pos.y - c->pos.y, e->pos.x - c->pos.x);
            if (eA <= sA) eA += 2.0f * static_cast<float>(M_PI);
            float midA = 0.5f * (sA + eA);
            glm::vec2 mid2d(c->pos.x + std::cos(midA) * static_cast<float>(arc.radius),
                            c->pos.y + std::sin(midA) * static_cast<float>(arc.radius));
            gp_Pnt p1 = sketchToWorld(s->pos);
            gp_Pnt pm = sketchToWorld(mid2d);
            gp_Pnt p2 = sketchToWorld(e->pos);
            if (p1.Distance(p2) < 1e-9 && p1.Distance(pm) < 1e-9) continue;
            if (!isDivider(mid2d, glm::vec2(mid2d.x - c->pos.x, mid2d.y - c->pos.y)))
                continue;
            try {
                GC_MakeArcOfCircle arcMaker(p1, pm, p2);
                if (!arcMaker.IsDone()) continue;
                BRepBuilderAPI_MakeEdge mk(arcMaker.Value());
                if (mk.IsDone()) toolEdges.Append(mk.Edge());
            } catch (...) {}
        }
        // Splines as dividing tools - same B-spline fit as emitOcctEdge.
        for (const auto& sp : m_splines) {
            if (sp.isConstruction || sp.controlPointIds.size() < 2) continue;
            std::vector<glm::vec2> samp = sampleSpline2D(sp, 24);
            if (samp.size() < 2) continue;
            {   // boundary splines (e.g. an imported outline) must not sliver
                size_t mi = samp.size() / 2;
                size_t lo = mi > 0 ? mi - 1 : mi;
                size_t hiK = mi + 1 < samp.size() ? mi + 1 : mi;
                glm::vec2 tang = samp[hiK] - samp[lo];
                if (!isDivider(samp[mi], glm::vec2(-tang.y, tang.x))) continue;
            }
            try {
                const Handle(Geom_BSplineCurve) curve = splineCurve(samp);
                if (curve.IsNull()) continue;
                BRepBuilderAPI_MakeEdge mk(curve);
                if (mk.IsDone()) toolEdges.Append(mk.Edge());
            } catch (...) {}
        }
        if (!toolEdges.IsEmpty() && !atomic.empty()) {
            try {
                BRepAlgoAPI_Splitter sp;
                TopTools_ListOfShape args;
                for (const auto& f : atomic) args.Append(f);
                sp.SetArguments(args);
                sp.SetTools(toolEdges);
                sp.SetFuzzyValue(kRegionFuzzMm);
                sp.Build(steps.Next());
                if (!sp.HasErrors()) {
                    std::vector<TopoDS_Face> split;
                    for (TopExp_Explorer ex(sp.Shape(), TopAbs_FACE); ex.More(); ex.Next())
                        split.push_back(TopoDS::Face(ex.Current()));
                    if (!split.empty()) atomic.swap(split);
                }
            } catch (...) {}
        }
    }

    // BOPAlgo_Builder (and, before it, the splitter) can hand back a
    // multiply-connected face whose hole wire is wound wrong relative to its
    // outer wire for THIS surface - individually each wire/edge checks out,
    // but BRepCheck_Analyzer flags the face itself as BadOrientationOfSubshape.
    // A prism swept from that face comes out invalid (a Push/Pull on the
    // region never gets a clean tube: a boolean merge later rejects the
    // result and the raw, invalid prism is what's left on screen).
    //
    // Coaxing ShapeFix_Face into fixing the orientation in place is a trap:
    // it satisfies BRepCheck by flipping WHICHEVER wire it judges wrong, and
    // it isn't obliged to pick the one that keeps the hole a hole - it can
    // just as validly flip the outer wire instead, netting a face whose
    // "hole" no longer subtracts (a Push/Pull then swept a solid disc, not a
    // tube). buildProfileShape() sidesteps the whole question the same way
    // it always has here: rebuild the outer face from its own wire alone and
    // remove each hole with a boolean cut, so no wire-orientation coordination
    // between outer and hole is ever required. Do the same for the
    // interactively-picked region, only when the face actually needs it.
    for (auto& f : atomic) {
        if (f.IsNull() || BRepCheck_Analyzer(f).IsValid()) continue;
        try {
            TopoDS_Wire outerW = BRepTools::OuterWire(f);
            if (outerW.IsNull()) continue;
            BRepBuilderAPI_MakeFace mkOuter(m_plane, outerW);
            if (!mkOuter.IsDone()) continue;
            TopoDS_Shape rebuilt = mkOuter.Face();
            TopTools_ListOfShape holeFaces;
            for (TopExp_Explorer wex(f, TopAbs_WIRE); wex.More(); wex.Next()) {
                TopoDS_Wire w = TopoDS::Wire(wex.Current());
                if (w.IsSame(outerW)) continue;
                BRepBuilderAPI_MakeFace mkHole(m_plane, w);
                if (mkHole.IsDone()) holeFaces.Append(mkHole.Face());
            }
            if (!holeFaces.IsEmpty()) {
                BRepAlgoAPI_Cut cut;
                TopTools_ListOfShape args;
                args.Append(rebuilt);
                cut.SetArguments(args);
                cut.SetTools(holeFaces);
                cut.Build();
                if (cut.IsDone() && !cut.Shape().IsNull()) rebuilt = cut.Shape();
            }
            TopExp_Explorer fx(rebuilt, TopAbs_FACE);
            if (fx.More()) {
                TopoDS_Face cand = TopoDS::Face(fx.Current());
                if (BRepCheck_Analyzer(cand).IsValid()) f = cand;
            }
        } catch (...) {}
    }

    // Project a 3D point onto sketch-plane 2D coordinates.
    const gp_Ax3& ax = m_plane.Position();
    gp_Pnt planeOrigin = ax.Location();
    gp_Dir xd = ax.XDirection();
    gp_Dir yd = ax.YDirection();
    auto toSketch2D = [&](const gp_Pnt& w) {
        gp_Vec v(planeOrigin, w);
        return glm::vec2(static_cast<float>(v.Dot(gp_Vec(xd))),
                         static_cast<float>(v.Dot(gp_Vec(yd))));
    };

    for (const auto& f : atomic) {
        Region region;
        region.face = f;
        region.outerWire = BRepTools::OuterWire(f);
        for (TopExp_Explorer wexp(f, TopAbs_WIRE); wexp.More(); wexp.Next()) {
            TopoDS_Wire w = TopoDS::Wire(wexp.Current());
            if (!region.outerWire.IsNull() && !w.IsSame(region.outerWire))
                region.holeWires.push_back(w);
        }

        // Representative point: the face's area centroid in 2D. For a ring/annulus
        // the centroid can fall in the hole, so fall back to a point on the outer
        // wire when the centroid isn't actually inside the region.
        glm::vec2 rep(0);
        try {
            GProp_GProps props;
            BRepGProp::SurfaceProperties(f, props);
            rep = toSketch2D(props.CentreOfMass());
        } catch (...) {}
        if (region.outerWire.IsNull() || !isPointInRegion(region, rep)) {
            if (!region.outerWire.IsNull()) {
                // A point ON the outer wire was the fallback, and a thin crescent's
                // first edge is its end cap: the point sat exactly on the boundary,
                // where the containment tests disagree with themselves - so
                // drawnRegions() lost the region (Sketch 2 of 11-3-26 b2_2 got one
                // tint of two). Prefer a point genuinely inside.
                std::vector<std::vector<glm::vec2>> loops(1);
                densifyWire2D(region.outerWire, m_plane, loops[0]);
                for (const auto& hw : region.holeWires) {
                    loops.emplace_back();
                    densifyWire2D(hw, m_plane, loops.back());
                }
                glm::vec2 inside(0);
                if (loops[0].size() >= 3 && interiorPoint2D(loops, inside) &&
                    isPointInRegion(region, inside))
                    rep = inside;
                else
                    rep = sampleWirePoint(region.outerWire, m_plane);
            }
        }
        region.representativePoint = rep;

        regions.push_back(std::move(region));
    }

    return regions;
}

std::vector<int> Sketch::drawnRegions(const std::vector<Region>& regions) const {
    std::vector<int> out;
    if (regions.empty()) return out;
    std::vector<std::vector<glm::vec2>> loops;
    for (const auto& w : buildWires()) {
        std::vector<glm::vec2> poly;
        densifyWire2D(w, m_plane, poly);
        if (poly.size() >= 3) loops.push_back(std::move(poly));
    }
    for (int i = 0; i < static_cast<int>(regions.size()); ++i) {
        for (const auto& poly : loops) {
            if (pointInPolygon2D(poly, regions[i].representativePoint)) {
                out.push_back(i);
                break;
            }
        }
    }
    return out;
}

namespace {
// Outer loop + hole loops of a region, densified once for repeated tests.
struct RegionPolys {
    std::vector<glm::vec2> outer;
    std::vector<std::vector<glm::vec2>> holes;
    bool contains(glm::vec2 p) const {
        if (!pointInPolygon2D(outer, p)) return false;
        for (const auto& h : holes)
            if (pointInPolygon2D(h, p)) return false;
        return true;
    }
};
RegionPolys regionPolys(const Sketch::Region& r, const gp_Pln& pln) {
    RegionPolys rp;
    densifyWire2D(r.outerWire, pln, rp.outer);
    for (const auto& h : r.holeWires) {
        rp.holes.emplace_back();
        densifyWire2D(h, pln, rp.holes.back());
    }
    return rp;
}
} // namespace

std::vector<glm::vec2> Sketch::drawnRegionSamples(const std::vector<Region>& regions,
                                                  int perRegion, size_t maxRegions) const {
    std::vector<glm::vec2> out;
    if (regions.empty() || regions.size() > maxRegions) return out;
    const double fr[5] = {0.5, 0.25, 0.75, 0.125, 0.875};
    for (int idx : drawnRegions(regions)) {
        const Region& r = regions[idx];
        const RegionPolys rp = regionPolys(r, m_plane);
        if (rp.outer.size() < 3) continue;
        glm::vec2 lo = rp.outer[0], hi = rp.outer[0];
        for (const auto& q : rp.outer) { lo = glm::min(lo, q); hi = glm::max(hi, q); }
        int added = 0;
        if (rp.contains(r.representativePoint)) { out.push_back(r.representativePoint); ++added; }
        for (double a : fr)
            for (double b : fr) {
                if (added >= perRegion) break;
                const glm::vec2 p(lo.x + (hi.x - lo.x) * static_cast<float>(a),
                                  lo.y + (hi.y - lo.y) * static_cast<float>(b));
                if (rp.contains(p)) { out.push_back(p); ++added; }
            }
    }
    return out;
}

void Sketch::setElementOrigin(int newId, int srcId) {
    if (newId == srcId) return;
    m_origin[newId] = elementRoot(srcId);
}

int Sketch::elementRoot(int id) const {
    auto it = m_origin.find(id);
    return it != m_origin.end() ? it->second : id;
}

std::vector<int> Sketch::faceRootSignature(const TopoDS_Face& face) const {
    std::set<int> roots;
    for (int id : faceElements(face)) roots.insert(elementRoot(id));
    return std::vector<int>(roots.begin(), roots.end());
}

std::vector<int> Sketch::faceElements(const TopoDS_Face& face) const {
    std::vector<int> out;
    if (face.IsNull()) return out;

    const gp_Ax3 ax = m_plane.Position();
    const gp_Pnt origin = ax.Location();
    const gp_Dir xd = ax.XDirection(), yd = ax.YDirection();
    auto to2D = [&](const gp_Pnt& w) {
        gp_Vec v(origin, w);
        return glm::vec2(static_cast<float>(v.Dot(gp_Vec(xd))),
                         static_cast<float>(v.Dot(gp_Vec(yd))));
    };

    // One candidate per sketch curve, tested against a 2D point.
    struct Cand { int id; std::function<bool(glm::vec2)> on; };
    std::vector<Cand> cands;
    constexpr float kTol = 1e-2f;   // the region builder's own on-line tolerance
    auto distSeg = [](glm::vec2 q, glm::vec2 a, glm::vec2 b) {
        const glm::vec2 ab = b - a;
        const float l2 = glm::dot(ab, ab);
        const float t = l2 > 1e-12f ? glm::clamp(glm::dot(q - a, ab) / l2, 0.0f, 1.0f) : 0.0f;
        return glm::length(q - (a + t * ab));
    };
    for (const auto& l : m_lines) {
        if (l.isConstruction) continue;
        const SketchPoint* a = getPoint(l.startPointId);
        const SketchPoint* b = getPoint(l.endPointId);
        if (!a || !b) continue;
        const glm::vec2 pa = a->pos, pb = b->pos;
        cands.push_back({l.id, [=](glm::vec2 q) { return distSeg(q, pa, pb) < kTol; }});
    }
    for (const auto& c : m_circles) {
        if (c.isConstruction) continue;
        const SketchPoint* ctr = getPoint(c.centerPointId);
        if (!ctr) continue;
        const glm::vec2 cp = ctr->pos;
        const float r = static_cast<float>(c.radius);
        cands.push_back({c.id, [=](glm::vec2 q) {
            return std::abs(glm::length(q - cp) - r) < kTol; }});
    }
    for (const auto& a : m_arcs) {
        if (a.isConstruction) continue;
        const SketchPoint* ctr = getPoint(a.centerPointId);
        const SketchPoint* s = getPoint(a.startPointId);
        const SketchPoint* e = getPoint(a.endPointId);
        if (!ctr || !s || !e) continue;
        const glm::vec2 cp = ctr->pos;
        const float r = static_cast<float>(a.radius);
        const float twoPi = 6.28318530718f;
        const float a0 = std::atan2(s->pos.y - cp.y, s->pos.x - cp.x);
        float span = std::atan2(e->pos.y - cp.y, e->pos.x - cp.x) - a0;
        while (span < 0.0f) span += twoPi;
        // Arcs run counter-clockwise from start to end. The slack covers the
        // sample sitting right at an endpoint.
        const float slack = (kTol * 2.0f) / std::max(r, 1e-3f);
        cands.push_back({a.id, [=](glm::vec2 q) {
            if (std::abs(glm::length(q - cp) - r) >= kTol) return false;
            float d = std::atan2(q.y - cp.y, q.x - cp.x) - a0;
            while (d < 0.0f) d += twoPi;
            while (d >= twoPi) d -= twoPi;
            return d <= span + slack || d >= twoPi - slack;
        }});
    }
    for (const auto& sp : m_splines) {
        if (sp.isConstruction) continue;
        std::vector<glm::vec2> poly = sampleSpline2D(sp);
        if (poly.size() < 2) continue;
        // The B-spline the fuse emits and this polyline agree to well inside the
        // chord sag, which is looser than a straight line's tolerance.
        cands.push_back({sp.id, [poly = std::move(poly), distSeg](glm::vec2 q) {
            for (size_t i = 0; i + 1 < poly.size(); ++i)
                if (distSeg(q, poly[i], poly[i + 1]) < 0.05f) return true;
            return false;
        }});
    }
    if (cands.empty() || cands.size() > 2000) return out;

    std::set<int> found;
    try {
        for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
            BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
            const double f = c.FirstParameter(), l = c.LastParameter();
            const double fr[3] = {0.25, 0.5, 0.75};
            glm::vec2 pts[3];
            for (int i = 0; i < 3; ++i) pts[i] = to2D(c.Value(f + (l - f) * fr[i]));
            for (const Cand& cd : cands) {
                int hit = 0;
                for (const auto& q : pts) if (cd.on(q)) ++hit;
                if (hit >= 2) found.insert(cd.id);
            }
        }
    } catch (...) {
        return {};
    }
    out.assign(found.begin(), found.end());
    return out;
}

std::vector<int> Sketch::regionsMissingFrom(const std::vector<Region>& regions,
                                            const std::vector<glm::vec2>& known) const {
    std::vector<int> fresh;
    for (int idx : drawnRegions(regions)) {
        const RegionPolys rp = regionPolys(regions[idx], m_plane);
        if (rp.outer.size() < 3) continue;
        bool held = false;
        for (const auto& k : known)
            if (rp.contains(k)) { held = true; break; }
        if (!held) fresh.push_back(idx);
    }
    return fresh;
}

bool Sketch::isPointInRegion(const Region& region, glm::vec2 p) const {
    std::vector<glm::vec2> outerPoly;
    densifyWire2D(region.outerWire, m_plane, outerPoly);
    if (!pointInPolygon2D(outerPoly, p)) return false;
    for (const auto& h : region.holeWires) {
        std::vector<glm::vec2> holePoly;
        densifyWire2D(h, m_plane, holePoly);
        if (pointInPolygon2D(holePoly, p)) return false;
    }
    return true;
}

bool Sketch::isPointInOrNearRegion(const Region& region, glm::vec2 p, float tol) const {
    if (isPointInRegion(region, p)) return true;
    if (tol <= 0.0f) return false;

    auto distToSeg = [](glm::vec2 q, glm::vec2 a, glm::vec2 b) {
        glm::vec2 ab = b - a;
        float len2 = glm::dot(ab, ab);
        float t = len2 > 1e-12f ? glm::clamp(glm::dot(q - a, ab) / len2, 0.0f, 1.0f) : 0.0f;
        return glm::length(q - (a + t * ab));
    };
    auto nearWire = [&](const TopoDS_Wire& w) {
        std::vector<glm::vec2> poly;
        densifyWire2D(w, m_plane, poly);
        for (size_t i = 0; i + 1 < poly.size(); ++i) {
            if (distToSeg(p, poly[i], poly[i + 1]) <= tol) return true;
        }
        return false;
    };
    if (nearWire(region.outerWire)) return true;
    for (const auto& h : region.holeWires) {
        if (nearWire(h)) return true;
    }
    return false;
}

bool Sketch::getSourceFaceCentroid(glm::vec2& out) const {
    if (m_sourceFace.IsNull()) return false;

    // Let OCCT compute the true area centroid (centre of mass for a uniform
    // density surface). Doing this ourselves from densified polygon vertices is
    // fragile for faces whose outer wire has any reversed edges - the resulting
    // vertex sequence is scrambled and the polygon-area formula returns garbage.
    //
    // NOTE this is the centroid of the TRIMMED face, so holes count: an
    // off-centre pocket pulls the point away from itself. That is what a centre
    // of mass means, and it is what the green centre marker shows.
    if (!m_centroid3dValid) {
        try {
            GProp_GProps props;
            BRepGProp::SurfaceProperties(m_sourceFace, props);
            if (props.Mass() <= 0.0) return false;
            m_centroid3d = props.CentreOfMass();
            m_centroid3dValid = true;
        } catch (...) { return false; }
    }

    // Project to sketch-plane 2D on every call rather than caching the 2D
    // result. The centroid belongs to the face, so its world position holds
    // until the face is replaced (setSourceFace clears the cache) - but its
    // 2D coordinates are relative to the PLANE, and the plane moves whenever
    // the sketch is moved. Caching the 2D value left the centre marker (and
    // the snap that follows it) behind by exactly the distance moved, since
    // setPlane has no way to know the cache existed. Two dot products per call
    // is nothing next to the BRepGProp pass this still avoids.
    const gp_Ax3& ax = m_plane.Position();
    gp_Vec v(ax.Location(), m_centroid3d);
    out = glm::vec2(static_cast<float>(v.Dot(gp_Vec(ax.XDirection()))),
                    static_cast<float>(v.Dot(gp_Vec(ax.YDirection()))));
    return true;
}

int Sketch::elementCount() const {
    return static_cast<int>(m_lines.size() + m_circles.size() + m_arcs.size() +
                            m_splines.size() + m_polygons.size());
}

int Sketch::pointCount() const {
    return static_cast<int>(m_points.size());
}

bool recoverSketchLoop(Sketch* sk, const std::vector<glm::vec2>& P, bool closed) {
    const int n = static_cast<int>(P.size());
    if (n < 2) return false;

    auto emitPolyline = [&]() {
        std::vector<int> ids; ids.reserve(P.size());
        for (const auto& q : P) ids.push_back(sk->addPoint(q, /*fromText=*/true));
        for (size_t i = 0; i + 1 < ids.size(); ++i)
            sk->addLine(ids[i], ids[i + 1], /*fromText=*/true);
        if (closed && ids.size() >= 3)
            sk->addLine(ids.back(), ids.front(), /*fromText=*/true);
    };
    if (n < 4 || n > 8000) { emitPolyline(); return true; }

    glm::vec2 mn = P[0], mx = P[0];
    for (const auto& q : P) { mn = glm::min(mn, q); mx = glm::max(mx, q); }
    const double diag = glm::length(mx - mn);
    if (diag < 1e-9) { emitPolyline(); return true; }

    const double circTol = 0.004 * diag;    // whole-loop circle acceptance
    const double dpTol   = 0.0016 * diag;   // Douglas-Peucker fidelity (spline / line)
    const double CORNER  = 0.52;   // ~30 deg: a sharper turn splits a segment (curves stay smooth)

    // Cyclic accessor: wraps for closed loops; also handles negative indices.
    auto at = [&](int k) -> glm::vec2 { return P[((k % n) + n) % n]; };

    // Whole closed loop that is one circle -> SketchCircle (Kasa fit).
    if (closed && n >= 8) {
        double Sx=0,Sy=0,Sxx=0,Syy=0,Sxy=0,Sz=0,Sxz=0,Syz=0;
        for (int k = 0; k < n; ++k) { glm::vec2 p = at(k); double x=p.x,y=p.y,z=x*x+y*y;
            Sx+=x;Sy+=y;Sxx+=x*x;Syy+=y*y;Sxy+=x*y;Sz+=z;Sxz+=x*z;Syz+=y*z; }
        const double md = n;
        double det = Sxx*(Syy*md-Sy*Sy) - Sxy*(Sxy*md-Sy*Sx) + Sx*(Sxy*Sy-Syy*Sx);
        if (std::abs(det) > 1e-12) {
            double b1=-Sxz,b2=-Syz,b3=-Sz;
            double D=( b1*(Syy*md-Sy*Sy) - Sxy*(b2*md-Sy*b3) + Sx*(b2*Sy-Syy*b3))/det;
            double E=( Sxx*(b2*md-Sy*b3) - b1*(Sxy*md-Sy*Sx) + Sx*(Sxy*b3-b2*Sx))/det;
            double F=( Sxx*(Syy*b3-b2*Sy) - Sxy*(Sxy*b3-b2*Sx) + b1*(Sxy*Sy-Syy*Sx))/det;
            glm::vec2 C(static_cast<float>(-D*0.5), static_cast<float>(-E*0.5));
            double r2 = (D*D+E*E)*0.25 - F;
            if (r2 > 0) {
                double R = std::sqrt(r2);
                if (std::isfinite(R) && R > 1e-6 && R < 60.0*diag) {
                    double maxErr = 0;
                    for (int k = 0; k < n; ++k)
                        maxErr = std::max(maxErr,
                                          std::abs(static_cast<double>(glm::length(at(k)-C)) - R));
                    if (maxErr < circTol) { sk->addCircle(sk->addPoint(C, false), R); return true; }
                }
            }
        }
    }

    // Otherwise: split at sharp corners (so straight edges stay straight),
    // then each run becomes a single line or a spline that passes THROUGH the
    // samples. Centripetal Catmull-Rom interpolates its control points, so a
    // spline joins its neighbours exactly - no gaps, and truer to the curve
    // than an arc fit would be.
    auto turnAt = [&](int i) -> double {
        glm::vec2 v1 = at(i) - at(i-1), v2 = at(i+1) - at(i);
        if (glm::length(v1) < 1e-9f || glm::length(v2) < 1e-9f) return 0.0;
        double cr = static_cast<double>(v1.x)*v2.y - static_cast<double>(v1.y)*v2.x;
        double dt = static_cast<double>(v1.x)*v2.x + static_cast<double>(v1.y)*v2.y;
        return std::atan2(cr, dt);
    };
    // A corner is simply a sample whose turn exceeds the threshold. (An earlier
    // "concentration" test - turn must beat its neighbours combined - was meant
    // to keep tight rounded tips smooth, but small text has corners spaced only
    // a sample or two apart, so a corner's neighbour is another corner and the
    // test wrongly rejected it, rounding whole letters into comic-sans. The tip
    // stays smooth without it: a smooth curve's per-sample turn is below the
    // threshold, a sharp vertex's is above.)
    auto isCorner = [&](int i) -> bool {
        return std::abs(turnAt(i)) > CORNER;
    };
    std::vector<int> corners;
    if (closed) { for (int i = 0; i < n; ++i)     if (isCorner(i)) corners.push_back(i); }
    else        { for (int i = 1; i < n - 1; ++i) if (isCorner(i)) corners.push_back(i); }
    if (static_cast<int>(corners.size()) > n / 2) { emitPolyline(); return true; } // jagged

    // Douglas-Peucker over global indices [a..b] inclusive; appends kept indices.
    auto dp = [&](int a, int b, std::vector<int>& kept) {
        const int m = b - a;
        std::vector<glm::vec2> rp(m + 1);
        for (int k = 0; k <= m; ++k) rp[k] = at(a + k);
        std::vector<char> keep(m + 1, 0); keep[0] = keep[m] = 1;
        std::vector<std::pair<int,int>> stk; stk.push_back({0, m});
        while (!stk.empty()) {
            int lo = stk.back().first, hiK = stk.back().second; stk.pop_back();
            if (hiK <= lo + 1) continue;
            glm::vec2 A = rp[lo], B = rp[hiK], AB = B - A;
            double L = glm::length(AB);
            double best = -1.0; int bi = -1;
            for (int k = lo + 1; k < hiK; ++k) {
                glm::vec2 w = rp[k] - A;
                double d = (L < 1e-12) ? static_cast<double>(glm::length(w))
                    : std::abs(static_cast<double>(w.x)*AB.y - static_cast<double>(w.y)*AB.x) / L;
                if (d > best) { best = d; bi = k; }
            }
            if (best > dpTol && bi > lo) { keep[bi] = 1;
                stk.push_back({lo, bi}); stk.push_back({bi, hiK}); }
        }
        for (int k = 0; k <= m; ++k) if (keep[k]) kept.push_back(a + k);
    };

    // Shared corner/boundary points snap; spline-internal points stay fromText.
    std::vector<int> cornerPid(n, -1);
    auto cornerId = [&](int gi) -> int { int kk = ((gi % n) + n) % n;
        if (cornerPid[kk] < 0) cornerPid[kk] = sk->addPoint(at(kk), /*fromText=*/false);
        return cornerPid[kk]; };
    auto internalId = [&](int gi) -> int { return sk->addPoint(at(gi), /*fromText=*/true); };

    auto emitRun = [&](int a, int b) {
        std::vector<int> kept; dp(a, b, kept);
        if (kept.size() <= 2) {                     // straight run -> single line
            sk->addLine(cornerId(a), cornerId(b), /*fromText=*/true);
            return;
        }
        std::vector<int> ctrl; ctrl.reserve(kept.size());
        for (size_t k = 0; k < kept.size(); ++k)
            ctrl.push_back((k == 0 || k + 1 == kept.size()) ? cornerId(kept[k])
                                                            : internalId(kept[k]));
        sk->addSpline(ctrl);
    };

    if (closed && corners.empty()) {
        // Smooth closed loop that isn't a circle -> one closed spline.
        std::vector<int> kept; dp(0, n, kept);          // at(n) == at(0)
        if (kept.size() >= 4) {
            int firstId = cornerId(0);
            std::vector<int> ctrl; ctrl.push_back(firstId);
            for (size_t k = 1; k + 1 < kept.size(); ++k) ctrl.push_back(internalId(kept[k]));
            ctrl.push_back(firstId);                    // first == last -> closed spline
            sk->addSpline(ctrl);
        } else {
            emitPolyline();
        }
    } else if (closed) {
        const int m = static_cast<int>(corners.size());
        for (int k = 0; k < m; ++k)
            emitRun(corners[k], (k + 1 < m) ? corners[k + 1] : corners[0] + n);
    } else {
        std::vector<int> bnd; bnd.push_back(0);
        for (int c : corners) bnd.push_back(c);
        bnd.push_back(n - 1);
        for (size_t k = 0; k + 1 < bnd.size(); ++k) emitRun(bnd[k], bnd[k + 1]);
    }
    return true;
}

} // namespace materializr
