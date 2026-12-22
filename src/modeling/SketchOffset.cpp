#include "SketchOffset.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace materializr {

namespace {

constexpr float kTwoPi = 2.0f * static_cast<float>(M_PI);
constexpr float kTangentTol = 2e-3f;   // |sin| of the turn still "tangent"

float wrap2Pi(float a) {
    while (a < 0.0f)     a += kTwoPi;
    while (a >= kTwoPi)  a -= kTwoPi;
    return a;
}

float distSqPointSegment(glm::vec2 q, glm::vec2 p1, glm::vec2 p2) {
    glm::vec2 d = p2 - p1;
    float len2 = glm::dot(d, d);
    if (len2 < 1e-12f) { glm::vec2 v = q - p1; return glm::dot(v, v); }
    float t = std::clamp(glm::dot(q - p1, d) / len2, 0.0f, 1.0f);
    glm::vec2 v = q - (p1 + t * d);
    return glm::dot(v, v);
}

// True if theta lies within the arc sweeping CCW from startAngle to endAngle -
// the convention every SketchArc stores (see Sketch::addArc and the arc branch
// of SketchTool's commitMirror).
bool angleInArcCCW(float theta, float startAngle, float endAngle) {
    float s = wrap2Pi(startAngle), e = wrap2Pi(endAngle), t = wrap2Pi(theta);
    if (s <= e) return t >= s - 1e-5f && t <= e + 1e-5f;
    return t >= s - 1e-5f || t <= e + 1e-5f;
}

enum class PickKind { None, Line, Arc, Circle, Spline };

// Local pick. pickSketchElement() in SketchTool.cpp is `static` in that TU and
// is deliberately not extracted: there is no test_sketch_trim to protect a
// refactor of Trim's helpers. Splines are picked (not ignored) so that a click
// on one refuses cleanly instead of silently grabbing a line further away.
PickKind pickOffsettable(const Sketch& sk, glm::vec2 pos, float threshold,
                         int& outId, const std::set<int>* only = nullptr) {
    float bestDistSq = threshold * threshold;
    PickKind bestKind = PickKind::None;
    outId = -1;
    // `only`: just these element ids are pickable (the user's own selection).
    auto allowed = [&](int id) { return !only || only->count(id) != 0; };

    for (const auto& ln : sk.getLines()) {
        if (ln.fromText || !allowed(ln.id)) continue;
        const SketchPoint* a = sk.getPoint(ln.startPointId);
        const SketchPoint* b = sk.getPoint(ln.endPointId);
        if (!a || !b) continue;
        float dsq = distSqPointSegment(pos, a->pos, b->pos);
        if (dsq < bestDistSq) { bestDistSq = dsq; outId = ln.id; bestKind = PickKind::Line; }
    }
    for (const auto& ci : sk.getCircles()) {
        if (!allowed(ci.id)) continue;
        const SketchPoint* c = sk.getPoint(ci.centerPointId);
        if (!c) continue;
        float d = glm::length(pos - c->pos) - static_cast<float>(ci.radius);
        if (d * d < bestDistSq) { bestDistSq = d * d; outId = ci.id; bestKind = PickKind::Circle; }
    }
    for (const auto& ar : sk.getArcs()) {
        if (!allowed(ar.id)) continue;
        const SketchPoint* c = sk.getPoint(ar.centerPointId);
        const SketchPoint* s = sk.getPoint(ar.startPointId);
        const SketchPoint* e = sk.getPoint(ar.endPointId);
        if (!c || !s || !e) continue;
        glm::vec2 r = pos - c->pos;
        float theta = std::atan2(r.y, r.x);
        float sa = std::atan2(s->pos.y - c->pos.y, s->pos.x - c->pos.x);
        float ea = std::atan2(e->pos.y - c->pos.y, e->pos.x - c->pos.x);
        if (!angleInArcCCW(theta, sa, ea)) continue;
        float d = glm::length(r) - static_cast<float>(ar.radius);
        if (d * d < bestDistSq) { bestDistSq = d * d; outId = ar.id; bestKind = PickKind::Arc; }
    }
    for (const auto& sp : sk.getSplines()) {
        if (!allowed(sp.id)) continue;
        std::vector<glm::vec2> samp = sk.sampleSpline2D(sp, 24);
        for (size_t i = 0; i + 1 < samp.size(); ++i) {
            float dsq = distSqPointSegment(pos, samp[i], samp[i + 1]);
            if (dsq < bestDistSq) { bestDistSq = dsq; outId = sp.id; bestKind = PickKind::Spline; }
        }
    }
    return bestKind;
}

// An offsettable element reduced to "two endpoint ids", which is all the walk
// needs. Arc centres are NOT endpoints and never take part in adjacency.
enum class ElemKind { Line, Arc, Spline };

struct Elem {
    ElemKind kind = ElemKind::Line;
    int  id = -1;
    int  a = -1, b = -1; // endpoint point ids, in the element's stored order
};

std::vector<Elem> collectElems(const Sketch& sk, const std::set<int>* only = nullptr) {
    std::vector<Elem> out;
    auto allowed = [&](int id) { return !only || only->count(id) != 0; };
    for (const auto& ln : sk.getLines()) {
        if (ln.fromText || !allowed(ln.id)) continue;
        if (ln.startPointId == ln.endPointId) continue; // degenerate
        out.push_back({ElemKind::Line, ln.id, ln.startPointId, ln.endPointId});
    }
    for (const auto& ar : sk.getArcs())
        if (allowed(ar.id))
            out.push_back({ElemKind::Arc, ar.id, ar.startPointId, ar.endPointId});
    // A spline joins the chain by its END control points only. Its interior
    // control points are ordinary sketch points, but nothing "meets" a curve
    // mid-span in this sketcher, so they take no part in adjacency.
    for (const auto& sp : sk.getSplines()) {
        if (sp.controlPointIds.size() < 2 || !allowed(sp.id)) continue;
        out.push_back({ElemKind::Spline, sp.id,
                       sp.controlPointIds.front(), sp.controlPointIds.back()});
    }
    return out;
}

// Build the arc's travel-order OffsetSeg. `forward` = traversed start->end
// (the stored CCW direction); otherwise the sweep is negated.
OffsetSeg makeArcSeg(const Sketch& sk, const SketchArc& ar, bool forward) {
    OffsetSeg s;
    s.kind = OffsetSeg::Kind::Arc;
    s.sourceId = ar.id;
    s.construction = ar.isConstruction;
    const SketchPoint* c = sk.getPoint(ar.centerPointId);
    const SketchPoint* a = sk.getPoint(ar.startPointId);
    const SketchPoint* b = sk.getPoint(ar.endPointId);
    s.c = c ? c->pos : glm::vec2(0.0f);
    s.r = static_cast<float>(ar.radius);
    float sa = a ? std::atan2(a->pos.y - s.c.y, a->pos.x - s.c.x) : 0.0f;
    float ea = b ? std::atan2(b->pos.y - s.c.y, b->pos.x - s.c.x) : 0.0f;
    float ccw = wrap2Pi(ea - sa);
    if (ccw < 1e-6f) ccw = kTwoPi; // coincident ends = full turn, not zero
    if (forward) {
        s.p0 = a ? a->pos : glm::vec2(0.0f);
        s.p1 = b ? b->pos : glm::vec2(0.0f);
        s.a0 = sa;
        s.sweep = ccw;
    } else {
        s.p0 = b ? b->pos : glm::vec2(0.0f);
        s.p1 = a ? a->pos : glm::vec2(0.0f);
        s.a0 = ea;
        s.sweep = -ccw;
    }
    return s;
}

OffsetSeg makeSplineSeg(const Sketch& sk, const SketchSpline& sp, bool forward) {
    OffsetSeg s;
    s.kind = OffsetSeg::Kind::Spline;
    s.sourceId = sp.id;
    s.construction = sp.isConstruction;
    s.srcCtrlCount = static_cast<int>(sp.controlPointIds.size());
    // The same B-spline sampling buildWires() emits, so the offset is measured
    // against the curve the user actually sees and extrudes.
    s.pts = sk.sampleSpline2D(sp, 12);
    if (!forward) std::reverse(s.pts.begin(), s.pts.end());
    if (!s.pts.empty()) { s.p0 = s.pts.front(); s.p1 = s.pts.back(); }
    return s;
}

OffsetSeg makeLineSeg(const Sketch& sk, const SketchLine& ln, bool forward) {
    OffsetSeg s;
    s.kind = OffsetSeg::Kind::Line;
    s.sourceId = ln.id;
    s.construction = ln.isConstruction;
    const SketchPoint* a = sk.getPoint(forward ? ln.startPointId : ln.endPointId);
    const SketchPoint* b = sk.getPoint(forward ? ln.endPointId : ln.startPointId);
    s.p0 = a ? a->pos : glm::vec2(0.0f);
    s.p1 = b ? b->pos : glm::vec2(0.0f);
    return s;
}

const SketchLine* findLine(const Sketch& sk, int id) {
    for (const auto& l : sk.getLines()) if (l.id == id) return &l;
    return nullptr;
}
const SketchArc* findArc(const Sketch& sk, int id) {
    for (const auto& a : sk.getArcs()) if (a.id == id) return &a;
    return nullptr;
}
const SketchSpline* findSpline(const Sketch& sk, int id) {
    for (const auto& s : sk.getSplines()) if (s.id == id) return &s;
    return nullptr;
}

} // anonymous namespace

// --- OffsetSeg ------------------------------------------------------------

namespace {

// Locate arc-length fraction t along a polyline: returns the index of the
// segment containing it and the local fraction within that segment.
void polyLocate(const std::vector<glm::vec2>& pts, float t, size_t& idx, float& frac) {
    idx = 0; frac = 0.0f;
    if (pts.size() < 2) return;
    float total = 0.0f;
    for (size_t i = 0; i + 1 < pts.size(); ++i) total += glm::length(pts[i + 1] - pts[i]);
    if (total < 1e-9f) return;
    float want = std::clamp(t, 0.0f, 1.0f) * total;
    float run = 0.0f;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        float seg = glm::length(pts[i + 1] - pts[i]);
        if (run + seg >= want || i + 2 == pts.size()) {
            idx = i;
            frac = (seg > 1e-9f) ? std::clamp((want - run) / seg, 0.0f, 1.0f) : 0.0f;
            return;
        }
        run += seg;
    }
}

} // anonymous namespace

glm::vec2 OffsetSeg::at(float t) const {
    if (kind == Kind::Line) return p0 + (p1 - p0) * t;
    if (kind == Kind::Spline) {
        if (pts.empty()) return p0;
        if (pts.size() == 1) return pts[0];
        size_t i; float f;
        polyLocate(pts, t, i, f);
        return pts[i] + (pts[i + 1] - pts[i]) * f;
    }
    float ang = a0 + sweep * t;
    return c + glm::vec2(std::cos(ang), std::sin(ang)) * r;
}

glm::vec2 OffsetSeg::tangent(float t) const {
    if (kind == Kind::Line) {
        glm::vec2 d = p1 - p0;
        float L = glm::length(d);
        return (L > 1e-9f) ? d / L : glm::vec2(1.0f, 0.0f);
    }
    if (kind == Kind::Spline) {
        if (pts.size() < 2) return glm::vec2(1.0f, 0.0f);
        size_t i; float f;
        polyLocate(pts, t, i, f);
        (void)f;
        glm::vec2 d = pts[i + 1] - pts[i];
        float L = glm::length(d);
        return (L > 1e-9f) ? d / L : glm::vec2(1.0f, 0.0f);
    }
    float ang = a0 + sweep * t;
    // d/dt of (cos, sin) is (-sin, cos), scaled by the sweep's sign.
    glm::vec2 d(-std::sin(ang), std::cos(ang));
    return (sweep < 0.0f) ? -d : d;
}

float OffsetSeg::length() const {
    if (kind == Kind::Line) return glm::length(p1 - p0);
    if (kind == Kind::Spline) {
        float total = 0.0f;
        for (size_t i = 0; i + 1 < pts.size(); ++i) total += glm::length(pts[i + 1] - pts[i]);
        return total;
    }
    return std::abs(sweep) * r;
}

// --- Chain walk -----------------------------------------------------------

OffsetChain walkOffsetChain(const Sketch& sk, glm::vec2 pos, float threshold,
                            const std::set<int>* only) {
    OffsetChain chain;
    int hitId = -1;
    PickKind kind = pickOffsettable(sk, pos, threshold, hitId, only);
    if (kind == PickKind::None) return chain;

    if (kind == PickKind::Circle) {
        for (const auto& ci : sk.getCircles()) {
            if (ci.id != hitId) continue;
            const SketchPoint* c = sk.getPoint(ci.centerPointId);
            if (!c) return chain;
            OffsetSeg s;
            s.kind = OffsetSeg::Kind::Circle;
            s.sourceId = ci.id;
            s.construction = ci.isConstruction;
            s.c = c->pos;
            s.r = static_cast<float>(ci.radius);
            s.a0 = 0.0f;
            s.sweep = kTwoPi;
            s.p0 = s.p1 = c->pos + glm::vec2(s.r, 0.0f);
            chain.segs.push_back(s);
            chain.closed = true;
            return chain;
        }
        return chain;
    }

    const std::vector<Elem> elems = collectElems(sk, only);

    std::map<int, std::vector<size_t>> atPoint; // point id -> element indices
    for (size_t i = 0; i < elems.size(); ++i) {
        atPoint[elems[i].a].push_back(i);
        atPoint[elems[i].b].push_back(i);
    }

    const ElemKind wantKind = (kind == PickKind::Arc)    ? ElemKind::Arc
                            : (kind == PickKind::Spline) ? ElemKind::Spline
                                                         : ElemKind::Line;
    size_t startIdx = elems.size();
    for (size_t i = 0; i < elems.size(); ++i)
        if (elems[i].id == hitId && elems[i].kind == wantKind) { startIdx = i; break; }
    if (startIdx == elems.size()) return chain;

    // Ordered walk state: element index + whether it is traversed forward
    // (stored order a->b) or backward.
    struct Step { size_t idx; bool forward; };
    std::vector<Step> steps{{startIdx, true}};
    std::set<size_t> visited{startIdx};

    // The endpoint the walk currently sits on, and the element it came from.
    auto otherEnd = [&](const Elem& e, int viaPoint) {
        return (e.a == viaPoint) ? e.b : e.a;
    };

    // Continue from `pt`; returns the next element index, or elems.size() when
    // the walk must stop. Sets `closes` when it arrives back at the start.
    auto advance = [&](int pt, size_t fromIdx, bool& closes) -> size_t {
        closes = false;
        auto it = atPoint.find(pt);
        if (it == atPoint.end()) return elems.size();
        if (it->second.size() != 2) return elems.size();  // free end or branch
        for (size_t cand : it->second) {
            if (cand == fromIdx) continue;
            if (cand == startIdx) { closes = true; return elems.size(); }
            if (visited.count(cand)) return elems.size(); // non-simple loop
            return cand;
        }
        return elems.size();
    };

    // Forward from the start element's `b` end.
    int tailPt = elems[startIdx].b;
    for (;;) {
        bool closes = false;
        size_t next = advance(tailPt, steps.back().idx, closes);
        if (closes) { chain.closed = true; break; }
        if (next == elems.size()) break;
        bool fwd = (elems[next].a == tailPt);
        steps.push_back({next, fwd});
        visited.insert(next);
        tailPt = otherEnd(elems[next], tailPt);
    }

    // Backward from the start element's `a` end (skipped once closed).
    int headPt = elems[startIdx].a;
    if (!chain.closed) {
        for (;;) {
            bool closes = false;
            size_t prev = advance(headPt, steps.front().idx, closes);
            if (closes) { chain.closed = true; break; }
            if (prev == elems.size()) break;
            // Prepended, so it is traversed INTO headPt: forward when its `b`
            // end is the one we are joining at.
            bool fwd = (elems[prev].b == headPt);
            steps.insert(steps.begin(), {prev, fwd});
            visited.insert(prev);
            headPt = otherEnd(elems[prev], headPt);
        }
        // A loop with something else attached at one corner: both walks stop
        // at that corner (three elements meet there, so it counts as a branch)
        // - but they stop at the SAME point, having gone right round. That is
        // still one closed contour, and the corner must be joined like any
        // other, not left open when the offset moves outward.
        // A closed spline is such a loop on its own (it starts and ends on one point).
        if (!chain.closed && headPt == tailPt &&
            (steps.size() >= 2 || elems[startIdx].kind == ElemKind::Spline))
            chain.closed = true;
    }

    for (const Step& st : steps) {
        const Elem& e = elems[st.idx];
        switch (e.kind) {
        case ElemKind::Arc:
            if (const SketchArc* ar = findArc(sk, e.id))
                chain.segs.push_back(makeArcSeg(sk, *ar, st.forward));
            break;
        case ElemKind::Spline:
            if (const SketchSpline* sp = findSpline(sk, e.id)) {
                OffsetSeg seg = makeSplineSeg(sk, *sp, st.forward);
                if (seg.pts.size() >= 2) chain.segs.push_back(std::move(seg));
            }
            break;
        case ElemKind::Line:
            if (const SketchLine* ln = findLine(sk, e.id))
                chain.segs.push_back(makeLineSeg(sk, *ln, st.forward));
            break;
        }
    }
    return chain;
}

// --- Offsetting -----------------------------------------------------------

namespace {

// Right of travel: rotate the tangent by -90 degrees. For a counter-clockwise
// closed chain this points outward, which is why a positive `d` reads as
// "outward" there - but the caller must still take the sign from the cursor,
// because the walk's travel direction is arbitrary.
glm::vec2 rightNormal(glm::vec2 t) { return {t.y, -t.x}; }

// Signed angular delta from `from` to `to`, taken in the direction of `sign`.
float signedDelta(float from, float to, float sign) {
    float d = wrap2Pi(to - from);
    if (d < 1e-6f || kTwoPi - d < 1e-6f) return 0.0f;
    return (sign < 0.0f) ? d - kTwoPi : d;
}

void syncArcEndpoints(OffsetSeg& s) {
    s.p0 = s.c + glm::vec2(std::cos(s.a0), std::sin(s.a0)) * s.r;
    float ae = s.a0 + s.sweep;
    s.p1 = s.c + glm::vec2(std::cos(ae), std::sin(ae)) * s.r;
}

// Move a segment's END onto x, keeping its start put.
void retargetEnd(OffsetSeg& s, glm::vec2 x) {
    if (s.kind == OffsetSeg::Kind::Spline) {
        // Walk back to the sample nearest x and pin the tail there. Trimming a
        // sampled curve is a truncation, not a reparametrisation.
        if (s.pts.size() >= 2) {
            size_t best = s.pts.size() - 1;
            float bd = -1.0f;
            for (size_t i = 0; i < s.pts.size(); ++i) {
                float dd = glm::dot(s.pts[i] - x, s.pts[i] - x);
                if (bd < 0.0f || dd < bd) { bd = dd; best = i; }
            }
            if (best < 1) best = 1;
            s.pts.resize(best + 1);
            s.pts.back() = x;
            s.p1 = x;
        }
        return;
    }
    if (s.kind == OffsetSeg::Kind::Line) { s.p1 = x; return; }
    float ax = std::atan2(x.y - s.c.y, x.x - s.c.x);
    s.sweep = signedDelta(s.a0, ax, s.sweep);
    syncArcEndpoints(s);
}

// Move a segment's START onto x, keeping its end put.
void retargetStart(OffsetSeg& s, glm::vec2 x) {
    if (s.kind == OffsetSeg::Kind::Spline) {
        if (s.pts.size() >= 2) {
            size_t best = 0;
            float bd = -1.0f;
            for (size_t i = 0; i < s.pts.size(); ++i) {
                float dd = glm::dot(s.pts[i] - x, s.pts[i] - x);
                if (bd < 0.0f || dd < bd) { bd = dd; best = i; }
            }
            if (best > s.pts.size() - 2) best = s.pts.size() - 2;
            s.pts.erase(s.pts.begin(), s.pts.begin() + static_cast<long>(best));
            s.pts.front() = x;
            s.p0 = x;
        }
        return;
    }
    if (s.kind == OffsetSeg::Kind::Line) { s.p0 = x; return; }
    float ae = s.a0 + s.sweep;
    float ax = std::atan2(x.y - s.c.y, x.x - s.c.x);
    s.a0 = ax;
    s.sweep = signedDelta(ax, ae, s.sweep);
    syncArcEndpoints(s);
}

// Infinite-line x infinite-line. False when near-parallel.
bool lineLineInf(glm::vec2 a0, glm::vec2 ad, glm::vec2 b0, glm::vec2 bd,
                 glm::vec2& out) {
    float den = ad.x * bd.y - ad.y * bd.x;
    if (std::abs(den) < 1e-9f) return false;
    float t = ((b0.x - a0.x) * bd.y - (b0.y - a0.y) * bd.x) / den;
    out = a0 + ad * t;
    return true;
}

// Infinite line x full circle; appends 0-2 roots.
void lineCircleInf(glm::vec2 p, glm::vec2 dir, glm::vec2 c, float r,
                   std::vector<glm::vec2>& out) {
    glm::vec2 f = p - c;
    float a = glm::dot(dir, dir);
    if (a < 1e-12f) return;
    float b = 2.0f * glm::dot(f, dir);
    float cc = glm::dot(f, f) - r * r;
    float disc = b * b - 4.0f * a * cc;
    if (disc < 0.0f) return;
    disc = std::sqrt(disc);
    out.push_back(p + dir * ((-b - disc) / (2.0f * a)));
    if (disc > 1e-9f) out.push_back(p + dir * ((-b + disc) / (2.0f * a)));
}

void circleCircleInf(glm::vec2 c1, float r1, glm::vec2 c2, float r2,
                     std::vector<glm::vec2>& out) {
    glm::vec2 d = c2 - c1;
    float dist = glm::length(d);
    if (dist < 1e-9f) return;                       // concentric
    if (dist > r1 + r2 + 1e-5f) return;             // apart
    if (dist < std::abs(r1 - r2) - 1e-5f) return;   // nested
    float a = (r1 * r1 - r2 * r2 + dist * dist) / (2.0f * dist);
    float h2 = r1 * r1 - a * a;
    float h = (h2 > 0.0f) ? std::sqrt(h2) : 0.0f;
    glm::vec2 mid = c1 + d * (a / dist);
    glm::vec2 perp(-d.y / dist, d.x / dist);
    out.push_back(mid + perp * h);
    if (h > 1e-9f) out.push_back(mid - perp * h);
}

// The intersection of two offset segments' underlying curves nearest the source
// vertex. Both extending (opening + Sharp) and trimming (closing) reduce to
// this same question.
bool joinPoint(const OffsetSeg& a, const OffsetSeg& b, glm::vec2 v,
               glm::vec2& out) {
    std::vector<glm::vec2> cands;
    // A sampled curve carries no analytic curve to intersect. Rather than
    // invent one, report "no join" - the caller rounds the corner instead,
    // which is exact.
    if (a.kind == OffsetSeg::Kind::Spline || b.kind == OffsetSeg::Kind::Spline)
        return false;
    const bool aLine = a.kind == OffsetSeg::Kind::Line;
    const bool bLine = b.kind == OffsetSeg::Kind::Line;

    if (aLine && bLine) {
        glm::vec2 x;
        if (!lineLineInf(a.p0, a.p1 - a.p0, b.p0, b.p1 - b.p0, x)) return false;
        out = x;
        return true;
    }
    if (aLine)       lineCircleInf(a.p0, a.p1 - a.p0, b.c, b.r, cands);
    else if (bLine)  lineCircleInf(b.p0, b.p1 - b.p0, a.c, a.r, cands);
    else             circleCircleInf(a.c, a.r, b.c, b.r, cands);

    if (cands.empty()) return false;
    float best = -1.0f;
    for (glm::vec2 q : cands) {
        float dd = glm::dot(q - v, q - v);
        if (best < 0.0f || dd < best) { best = dd; out = q; }
    }
    return true;
}

// The round corner: an arc of radius |d| centred on the source vertex, from a
// to b. Both endpoints are already exactly |d| from v, so this is always valid.
OffsetSeg roundCorner(glm::vec2 v, glm::vec2 a, glm::vec2 b, float d,
                      float cross) {
    OffsetSeg s;
    s.kind = OffsetSeg::Kind::Arc;
    s.sourceId = -1;
    s.c = v;
    s.r = std::abs(d);
    s.a0 = std::atan2(a.y - v.y, a.x - v.x);
    float a1 = std::atan2(b.y - v.y, b.x - v.x);
    // The offset normals rotate exactly as the tangents do, so the corner turns
    // the same way as the chain: CCW for a left turn.
    s.sweep = signedDelta(s.a0, a1, cross);
    syncArcEndpoints(s);
    return s;
}

// A corner between a LINE and a sampled SPLINE. A spline carries no analytic curve, so
// joinPoint gives up on it; this joins them on the sampled curve instead.
//   opening + Sharp: extend the spline's last sample along its end direction until it meets
//                    the line's extension (the miter, same as line-to-line).
//   closing:         the two offsets cross; cut both at the first crossing along the spline.
// Without this a closing corner was left to the pruner, which stopped short of the crossing
// and left the contour open, and a Sharp corner against a spline was always rounded (#222).
// On success both segments end exactly on one shared point. False = nothing changed.
bool joinLineSpline(OffsetSeg& a, OffsetSeg& b, bool opening, float d) {
    const bool aSpline = a.kind == OffsetSeg::Kind::Spline;
    OffsetSeg& sp = aSpline ? a : b;
    OffsetSeg& ln = aSpline ? b : a;
    if (sp.kind != OffsetSeg::Kind::Spline || ln.kind != OffsetSeg::Kind::Line) return false;
    if (sp.pts.size() < 2) return false;

    // The spline, read from the corner inward.
    std::vector<glm::vec2> P = sp.pts;
    if (aSpline) std::reverse(P.begin(), P.end());
    // The line's corner end, and the direction its extension runs past that end.
    const glm::vec2 lc = aSpline ? ln.p0 : ln.p1;
    const glm::vec2 lo = aSpline ? ln.p1 : ln.p0;
    glm::vec2 ldir = lc - lo;
    const float llen = glm::length(ldir);
    if (llen < 1e-9f) return false;
    ldir /= llen;

    const float ad = std::abs(d);
    glm::vec2 x;
    std::vector<glm::vec2> Q;                       // the spline's new samples, corner first
    if (opening) {
        const glm::vec2 e = P[0] - P[1];
        const float el = glm::length(e);
        if (el < 1e-9f) return false;
        const glm::vec2 edir = e / el;
        // P[0] + u*edir  meets  lc + t*ldir
        const float den = edir.x * ldir.y - edir.y * ldir.x;
        if (std::abs(den) < 1e-6f) return false;
        const glm::vec2 w = lc - P[0];
        const float u = (w.x * ldir.y - w.y * ldir.x) / den;
        const float t = (w.x * edir.y - w.y * edir.x) / den;
        // Both must run OUT past their ends, and not to the far horizon.
        if (u < -1e-5f || t < -1e-5f || u > 20.0f * ad || t > 20.0f * ad) return false;
        x = P[0] + edir * u;
        Q.push_back(x);
        Q.insert(Q.end(), P.begin(), P.end());
    } else {
        // First crossing of the line (infinite) along the spline, within a few |d| of the corner.
        float walked = 0.0f;
        bool found = false;
        size_t at = 0;
        for (size_t i = 0; i + 1 < P.size() && walked <= 6.0f * ad + 1.0f; ++i) {
            const float s0 = (P[i].x - lc.x) * ldir.y - (P[i].y - lc.y) * ldir.x;
            const float s1 = (P[i + 1].x - lc.x) * ldir.y - (P[i + 1].y - lc.y) * ldir.x;
            walked += glm::length(P[i + 1] - P[i]);
            if ((s0 > 0.0f) == (s1 > 0.0f) && std::abs(s0) > 1e-7f && std::abs(s1) > 1e-7f) continue;
            const float den = s0 - s1;
            const float f = std::abs(den) < 1e-12f ? 0.0f : s0 / den;
            x = P[i] + (P[i + 1] - P[i]) * glm::clamp(f, 0.0f, 1.0f);
            at = i;
            found = true;
            break;
        }
        if (!found) return false;
        // The crossing must lie on the line itself, short of its far end.
        const float along = glm::dot(x - lo, ldir);
        if (along < -1e-4f || along > llen + 1e-4f) return false;
        Q.push_back(x);
        Q.insert(Q.end(), P.begin() + static_cast<long>(at) + 1, P.end());
        if (Q.size() < 2) return false;
    }

    if (aSpline) std::reverse(Q.begin(), Q.end());
    sp.pts = std::move(Q);
    sp.p0 = sp.pts.front();
    sp.p1 = sp.pts.back();
    if (aSpline) ln.p0 = x; else ln.p1 = x;
    return true;
}

} // anonymous namespace

OffsetResult offsetChain(const OffsetChain& ch, float d, OffsetCorners corners) {
    OffsetResult res;
    res.closed = ch.closed;
    res.distance = d;
    if (!ch.valid()) { res.rejectReason = "Nothing to offset"; return res; }
    if (std::abs(d) < 1e-6f) { res.rejectReason = "Offset distance is zero"; return res; }

    // A circle is its own chain: no corners, just a radius change.
    if (ch.segs.size() == 1 && ch.segs[0].kind == OffsetSeg::Kind::Circle) {
        OffsetSeg s = ch.segs[0];
        s.r += d;
        if (s.r <= 1e-4f) {
            res.rejectReason = "Offset distance is larger than the circle";
            return res;
        }
        s.sourceId = -1;
        syncArcEndpoints(s);
        res.segs.push_back(s);
        res.valid = true;
        return res;
    }

    // 1. Offset each segment on its own.
    struct Raw { OffsetSeg seg; bool alive; };
    std::vector<Raw> raw;
    raw.reserve(ch.segs.size());
    for (const OffsetSeg& src : ch.segs) {
        OffsetSeg s = src;
        s.sourceId = -1;
        if (src.kind == OffsetSeg::Kind::Spline) {
            // No exact offset of a B-spline exists, so offset the sampled curve.
            // Along smooth stretches that is point by point along the normal, taken
            // from the ADJACENT segment directions averaged at each sample, which
            // keeps a smooth curve smooth instead of faceting it. At a sample where
            // the curve turns sharply (a tight bend sampled coarsely) averaging the
            // two normals would cut straight across the bend, and the result sits
            // CLOSER to the source than the offset distance - which pruning then
            // condemns, leaving a gap. There the offset is that of the polyline
            // itself: on the opening side a round join (an arc of radius |d| about
            // the sample), on the closing side both end points (the small loop that
            // makes is cut out and rejoined by pruneOffset).
            const std::vector<glm::vec2>& q = src.pts;
            s.pts.clear();
            s.pts.reserve(q.size());
            constexpr float kSmoothTurn = 0.05f;   // rad: gentler than this is smooth
            // A closed spline runs smoothly through its start point, so that sample has
            // a neighbour on both sides like any other. Treated as a loose end, its two
            // offsets came out along two different normals and never met: the offset of
            // a closed spline was always open there (#222). `prev` is the sample before
            // i; the last sample repeats the first and is copied from it below.
            const bool loop = ch.closed && ch.segs.size() == 1 && q.size() > 3 &&
                              glm::length(q.front() - q.back()) < 1e-6f;
            const size_t count = loop ? q.size() - 1 : q.size();
            for (size_t i = 0; i < count; ++i) {
                const glm::vec2 prev = i > 0 ? q[i - 1] : (loop ? q[q.size() - 2] : q[0]);
                const bool hasIn = glm::length(q[i] - prev) > 1e-9f;
                const bool hasOut = i + 1 < q.size() && glm::length(q[i + 1] - q[i]) > 1e-9f;
                glm::vec2 tin = hasIn ? glm::normalize(q[i] - prev) : glm::vec2(0.0f);
                glm::vec2 tout = hasOut ? glm::normalize(q[i + 1] - q[i]) : glm::vec2(0.0f);
                if (hasIn && hasOut) {
                    const float cr = tin.x * tout.y - tin.y * tout.x;
                    const float turn = std::atan2(std::abs(cr), glm::dot(tin, tout));
                    if (turn > kSmoothTurn) {
                        const glm::vec2 n0 = rightNormal(tin), n1 = rightNormal(tout);
                        if (cr * d > 0.0f) {                       // opening: round join
                            const float a0 = std::atan2(n0.y, n0.x);
                            float da = std::atan2(n1.y, n1.x) - a0;
                            while (da > static_cast<float>(M_PI)) da -= kTwoPi;
                            while (da < -static_cast<float>(M_PI)) da += kTwoPi;
                            const int steps = std::max(1, static_cast<int>(std::ceil(std::abs(da) / 0.1f)));
                            for (int k = 0; k <= steps; ++k) {
                                const float a = a0 + da * static_cast<float>(k) / steps;
                                s.pts.push_back(q[i] + glm::vec2(std::cos(a), std::sin(a)) * d);
                            }
                        } else {                                   // closing side
                            // Radius of curvature the sampling implies here. When it is
                            // larger than |d| the true parallel curve is smooth through
                            // this bend, so the chord across it (both end points) would
                            // only leave a false cusp (#222: arches of ~0.8 mm radius
                            // offset by 0.2 mm). Take the one point on the bisector,
                            // pushed out to d/cos(turn/2) so it is exactly d from both
                            // neighbouring chords and pruning keeps it. Only when the
                            // radius is <= |d| is a cusp unavoidable (the offset really
                            // does cross itself) - then keep both ends and let
                            // pruneOffset cut the loop out.
                            const float la = glm::length(q[i] - prev);
                            const float lb = glm::length(q[i + 1] - q[i]);
                            const float radius = 0.5f * (la + lb) / turn;
                            if (radius > std::abs(d) && turn < 1.2f) {
                                glm::vec2 bis = tin + tout;
                                const float bl = glm::length(bis);
                                if (bl > 1e-9f) {
                                    s.pts.push_back(q[i] + rightNormal(bis / bl) * (d / std::cos(0.5f * turn)));
                                    continue;
                                }
                            }
                            s.pts.push_back(q[i] + n0 * d);
                            s.pts.push_back(q[i] + n1 * d);
                        }
                        continue;
                    }
                }
                glm::vec2 t = tin + tout;
                float tl = glm::length(t);
                if (tl < 1e-9f) continue;
                s.pts.push_back(q[i] + rightNormal(t / tl) * d);
            }
            if (loop && !s.pts.empty()) s.pts.push_back(s.pts.front());
            bool alive = s.pts.size() >= 2;
            if (alive) { s.p0 = s.pts.front(); s.p1 = s.pts.back(); }
            raw.push_back({s, alive});
            continue;
        }
        if (src.kind == OffsetSeg::Kind::Line) {
            glm::vec2 n = rightNormal(src.tangent(0.0f));
            s.p0 = src.p0 + n * d;
            s.p1 = src.p1 + n * d;
            raw.push_back({s, glm::length(s.p1 - s.p0) > 1e-6f});
        } else {
            // The right-of-travel normal on a CCW arc points outward, so the
            // offset radius grows; on a CW arc it points inward and shrinks.
            s.r = src.r + d * (src.sweep >= 0.0f ? 1.0f : -1.0f);
            bool alive = s.r > 1e-4f;
            if (alive) syncArcEndpoints(s);
            raw.push_back({s, alive});
        }
    }

    // 2. Fix up each corner. A closed chain also joins last -> first.
    const size_t n = raw.size();
    // A closed spline on its own has no corner: its start was joined up above.
    const bool loneSpline = n == 1 && raw[0].seg.kind == OffsetSeg::Kind::Spline;
    const size_t corner_count = (ch.closed && !loneSpline) ? n : (n > 0 ? n - 1 : 0);
    std::vector<OffsetSeg> inserted(corner_count);   // round-corner arcs
    std::vector<bool>      hasInsert(corner_count, false);

    for (size_t i = 0; i < corner_count; ++i) {
        const size_t j = (i + 1) % n;
        if (!raw[i].alive || !raw[j].alive) continue;

        const glm::vec2 v    = ch.segs[i].p1;                 // source vertex
        const glm::vec2 tin  = ch.segs[i].tangent(1.0f);
        const glm::vec2 tout = ch.segs[j].tangent(0.0f);
        const float cross = tin.x * tout.y - tin.y * tout.x;
        const float dot   = glm::dot(tin, tout);

        // Tangent join: the offsets already meet, nothing to bridge.
        // The tolerance is loose on purpose: a fillet drawn to a pointer sits a
        // few 1e-4 rad off true tangent, and treating that as a corner inserts
        // a spurious round-join arc at every line/arc junction.
        if (std::abs(cross) < kTangentTol && dot > 0.0f) continue;

        const bool opening = (cross * d) > 0.0f;
        // A full reversal (cusp) has no miter - it meets at infinity - so it is
        // always rounded regardless of the requested style.
        const bool reversal = std::abs(cross) < 1e-6f && dot <= 0.0f;

        if (opening && (corners == OffsetCorners::Round || reversal)) {
            inserted[i] = roundCorner(v, raw[i].seg.p1, raw[j].seg.p0, d,
                                      reversal ? d : cross);
            inserted[i].construction = raw[i].seg.construction;
            hasInsert[i] = true;
            continue;
        }

        // A line against a sampled spline: join on the sampled curve (miter when opening
        // and Sharp, crossing when closing). Anything else falls through below.
        if (!reversal && joinLineSpline(raw[i].seg, raw[j].seg, opening, d)) continue;

        glm::vec2 x;
        if (!joinPoint(raw[i].seg, raw[j].seg, v, x)) {
            // No miter exists (parallel), and for a closing corner no crossing
            // exists either. Round what we can; otherwise leave the gap for
            // pruneOffset to resolve.
            if (opening) {
                inserted[i] = roundCorner(v, raw[i].seg.p1, raw[j].seg.p0, d, cross);
                inserted[i].construction = raw[i].seg.construction;
                hasInsert[i] = true;
            }
            continue;
        }
        retargetEnd(raw[i].seg, x);
        retargetStart(raw[j].seg, x);
    }

    // 3. Emit in travel order, dropping collapsed segments.
    for (size_t i = 0; i < n; ++i) {
        if (raw[i].alive) res.segs.push_back(raw[i].seg);
        if (i < corner_count && hasInsert[i]) res.segs.push_back(inserted[i]);
    }

    if (res.segs.empty()) {
        res.rejectReason = "Offset distance is too large for this profile";
        return res;
    }
    res.valid = true;
    return res;
}

// --- Prune ----------------------------------------------------------------

namespace {

float distToSeg(const OffsetSeg& s, glm::vec2 q) {
    if (s.kind == OffsetSeg::Kind::Line) {
        return std::sqrt(distSqPointSegment(q, s.p0, s.p1));
    }
    if (s.kind == OffsetSeg::Kind::Spline) {
        float best = std::numeric_limits<float>::max();
        for (size_t i = 0; i + 1 < s.pts.size(); ++i)
            best = std::min(best, distSqPointSegment(q, s.pts[i], s.pts[i + 1]));
        return (best == std::numeric_limits<float>::max()) ? best : std::sqrt(best);
    }
    const float dc = glm::length(q - s.c);
    if (s.kind == OffsetSeg::Kind::Circle) return std::abs(dc - s.r);

    // Inside the swept span the nearest point is radial; outside it is one of
    // the two ends.
    float rel = wrap2Pi(std::atan2(q.y - s.c.y, q.x - s.c.x) - s.a0);
    bool inSpan = (s.sweep >= 0.0f) ? (rel <= s.sweep + 1e-5f)
                                    : ((rel - kTwoPi) >= s.sweep - 1e-5f);
    if (inSpan) return std::abs(dc - s.r);
    return std::min(glm::length(q - s.p0), glm::length(q - s.p1));
}

// The piece of `s` between parameters t0 and t1.
OffsetSeg subSeg(const OffsetSeg& s, float t0, float t1) {
    OffsetSeg o = s;
    if (s.kind == OffsetSeg::Kind::Line) {
        o.p0 = s.at(t0);
        o.p1 = s.at(t1);
        return o;
    }
    if (s.kind == OffsetSeg::Kind::Spline) {
        // Resample the kept span at the source density so a trimmed curve keeps
        // its fidelity instead of degrading to a chord.
        const int n = std::max(2, static_cast<int>(s.pts.size()));
        o.pts.clear();
        o.pts.reserve(static_cast<size_t>(n) + 1);
        for (int i = 0; i <= n; ++i)
            o.pts.push_back(s.at(t0 + (t1 - t0) * static_cast<float>(i) / n));
        o.p0 = o.pts.front();
        o.p1 = o.pts.back();
        return o;
    }
    // A partially-pruned circle is no longer a circle.
    o.kind = OffsetSeg::Kind::Arc;
    o.a0 = s.a0 + s.sweep * t0;
    o.sweep = s.sweep * (t1 - t0);
    syncArcEndpoints(o);
    return o;
}

} // anonymous namespace

float distanceToChain(const OffsetChain& ch, glm::vec2 q) {
    float best = std::numeric_limits<float>::max();
    for (const OffsetSeg& s : ch.segs) best = std::min(best, distToSeg(s, q));
    return best;
}

float signedDistanceToChain(const OffsetChain& ch, glm::vec2 q) {
    float best = std::numeric_limits<float>::max();
    size_t bi = 0;
    float  bt = 0.0f;

    for (size_t i = 0; i < ch.segs.size(); ++i) {
        const OffsetSeg& s = ch.segs[i];
        float t = 0.0f, dist = 0.0f;
        if (s.kind == OffsetSeg::Kind::Line) {
            glm::vec2 d = s.p1 - s.p0;
            float len2 = glm::dot(d, d);
            t = (len2 < 1e-12f) ? 0.0f
                                : std::clamp(glm::dot(q - s.p0, d) / len2, 0.0f, 1.0f);
            dist = glm::length(q - s.at(t));
        } else if (s.kind == OffsetSeg::Kind::Spline) {
            float bestSq = std::numeric_limits<float>::max();
            size_t bi = 0;
            for (size_t k = 0; k + 1 < s.pts.size(); ++k) {
                float dd = distSqPointSegment(q, s.pts[k], s.pts[k + 1]);
                if (dd < bestSq) { bestSq = dd; bi = k; }
            }
            if (bestSq == std::numeric_limits<float>::max()) continue;
            dist = std::sqrt(bestSq);
            // Arc-length parameter of the containing sample, good enough to
            // pick a tangent for the side test.
            float total = s.length(), run = 0.0f;
            for (size_t k = 0; k < bi; ++k) run += glm::length(s.pts[k + 1] - s.pts[k]);
            t = (total > 1e-9f) ? std::clamp(run / total, 0.0f, 1.0f) : 0.0f;
        } else {
            float rel = wrap2Pi(std::atan2(q.y - s.c.y, q.x - s.c.x) - s.a0);
            bool inSpan = (s.sweep >= 0.0f) ? (rel <= s.sweep + 1e-5f)
                                            : ((rel - kTwoPi) >= s.sweep - 1e-5f);
            if (inSpan && std::abs(s.sweep) > 1e-9f) {
                t = std::clamp(((s.sweep >= 0.0f) ? rel : rel - kTwoPi) / s.sweep,
                               0.0f, 1.0f);
                dist = std::abs(glm::length(q - s.c) - s.r);
            } else {
                float d0 = glm::length(q - s.p0), d1 = glm::length(q - s.p1);
                t = (d0 <= d1) ? 0.0f : 1.0f;
                dist = std::min(d0, d1);
            }
        }
        if (dist < best) { best = dist; bi = i; bt = t; }
    }
    if (ch.segs.empty()) return 0.0f;

    glm::vec2 n = rightNormal(ch.segs[bi].tangent(bt));
    // Nearest to a corner of the chain: the point lies in the wedge beyond the vertex,
    // and one edge's normal alone can put it on the wrong side. For the 60-degree
    // corner of a triangle the outside wedge is 120 degrees wide, so a cursor in part
    // of it read as INSIDE the triangle and the preview jumped to an inward offset
    // (#182). The bisector of the two edges' normals is right anywhere in that wedge.
    const size_t cnt = ch.segs.size();
    const bool atEnd = bt >= 1.0f - 1e-6f, atStart = bt <= 1e-6f;
    if (cnt > 1 && (atEnd || atStart)) {
        const bool hasNeighbour = ch.closed || (atEnd ? bi + 1 < cnt : bi > 0);
        if (hasNeighbour) {
            const size_t nb = atEnd ? (bi + 1) % cnt : (bi + cnt - 1) % cnt;
            const glm::vec2 nn = rightNormal(ch.segs[nb].tangent(atEnd ? 0.0f : 1.0f));
            const glm::vec2 sum = n + nn;
            if (glm::length(sum) > 1e-4f) n = glm::normalize(sum);
        }
    }
    // Sign from the normal, magnitude from the true distance: at a clamped end
    // the offset is not perpendicular, so the projection would understate it.
    return (glm::dot(q - ch.segs[bi].at(bt), n) >= 0.0f) ? best : -best;
}

namespace {

// Proper crossing of two segments: parameters along each, or false.
bool segCross(glm::vec2 a0, glm::vec2 a1, glm::vec2 b0, glm::vec2 b1, float& ua, float& ub) {
    const glm::vec2 r = a1 - a0, q = b1 - b0;
    const float den = r.x * q.y - r.y * q.x;
    if (std::abs(den) < 1e-12f) return false;
    const glm::vec2 w = b0 - a0;
    ua = (w.x * q.y - w.y * q.x) / den;
    ub = (w.x * r.y - w.y * r.x) / den;
    return ua >= 0.0f && ua <= 1.0f && ub >= 0.0f && ub <= 1.0f;
}

// Pruning cuts the invalid LOOP out of an offset - on the inside of a bend tighter
// than the offset distance the raw curve overshoots, loops and crosses itself - and
// keeps the good pieces either side. A general clipper would join them where the
// loop crosses itself; cutting alone leaves them apart, which is the gap that
// moved around as the distance changed on tight curves (#186). Join consecutive
// kept pieces at the crossing of A's tail and B's head, trimming each back to it.
// Where they do not cross within reach (the offset really is too big for the
// profile) the gap is left as it was.
// `closed`: the source is a loop, so the last piece joins the first as well.
void joinAcrossLoops(std::vector<OffsetSeg>& kept, float ad, float weldTol, bool closed) {
    const float step = std::max(0.05f, ad * 0.1f);
    // One piece whose own two ends lie apart: halve it, so the ends belong to two.
    if (closed && kept.size() == 1 && kept[0].kind == OffsetSeg::Kind::Spline &&
        glm::length(kept[0].at(1.0f) - kept[0].at(0.0f)) >= 1e-3f) {
        OffsetSeg second = subSeg(kept[0], 0.5f, 1.0f);
        kept[0] = subSeg(kept[0], 0.0f, 0.5f);
        kept.push_back(std::move(second));
    }
    // Where A's tail crosses B's head nearest to the gap between them, as a parameter
    // along each and the point itself. False when they do not cross within reach.
    auto crossing = [&](const OffsetSeg& A, const OffsetSeg& B, float& bestTa, float& bestTb,
                        glm::vec2& bestX) {
        const float gap = glm::length(A.at(1.0f) - B.at(0.0f));
        const float reach = std::max(10.0f * ad, 3.0f * gap);
        const float la = std::max(A.length(), 1e-6f), lb = std::max(B.length(), 1e-6f);
        // The nearest crossing between two parameter ranges: the loop it cuts out is
        // what A loses past it plus what B loses before it.
        auto nearest = [&](float a0, float a1, int na, float b0, float b1, int nb) {
            std::vector<glm::vec2> pa, pb;
            for (int i = 0; i <= na; ++i) pa.push_back(A.at(a0 + (a1 - a0) * static_cast<float>(i) / na));
            for (int j = 0; j <= nb; ++j) pb.push_back(B.at(b0 + (b1 - b0) * static_cast<float>(j) / nb));
            float bestCost = std::numeric_limits<float>::max();
            for (int i = 0; i < na; ++i)
                for (int j = 0; j < nb; ++j) {
                    float ua, ub;
                    if (!segCross(pa[i], pa[i + 1], pb[j], pb[j + 1], ua, ub)) continue;
                    const float ta = a0 + (a1 - a0) * (static_cast<float>(i) + ua) / na;
                    const float tb = b0 + (b1 - b0) * (static_cast<float>(j) + ub) / nb;
                    const float cost = (1.0f - ta) * la + tb * lb;
                    if (cost < bestCost) {
                        bestCost = cost; bestTa = ta; bestTb = tb;
                        bestX = pa[i] + (pa[i + 1] - pa[i]) * ua;
                    }
                }
            return bestCost < std::numeric_limits<float>::max();
        };
        const float fa = std::min(1.0f, reach / la), fb = std::min(1.0f, reach / lb);
        const int na = std::clamp(static_cast<int>(std::ceil(fa * la / step)), 2, 400);
        const int nb = std::clamp(static_cast<int>(std::ceil(fb * lb / step)), 2, 400);
        if (!nearest(1.0f - fa, 1.0f, na, 0.0f, fb, nb)) return false;
        // That was found on coarse chords, which on a bend sit off the curves; ending
        // the pieces there folds them over each other. Find it again on finer chords
        // just around it.
        float halfA = fa / na, halfB = fb / nb;
        for (int pass = 0; pass < 3; ++pass) {
            constexpr int kSub = 12;
            if (!nearest(std::max(0.0f, bestTa - halfA), std::min(1.0f, bestTa + halfA), kSub,
                         std::max(0.0f, bestTb - halfB), std::min(1.0f, bestTb + halfB), kSub))
                break;
            halfA /= kSub * 0.5f;
            halfB /= kSub * 0.5f;
        }
        return true;
    };
    auto eatsWhole = [](float ta, float tb) { return ta < 1e-3f || tb > 1.0f - 1e-3f; };

    // A sliver can survive INSIDE the loop being cut out (it grazes the band), and
    // joining its two neighbours to it leaves them crossing each other just beyond
    // (#222). When the neighbours cross on their own, the sliver is part of the loop.
    for (size_t k = 0; k < kept.size() && kept.size() >= 3; ) {
        const bool inner = closed || (k > 0 && k + 1 < kept.size());
        if (inner && kept[k].length() < 0.25f * ad) {
            const OffsetSeg& P = kept[(k + kept.size() - 1) % kept.size()];
            const OffsetSeg& Q = kept[(k + 1) % kept.size()];
            float ta = 0.0f, tb = 0.0f;
            glm::vec2 x(0.0f);
            const bool meets = glm::length(P.at(1.0f) - kept[k].at(0.0f)) < 1e-3f &&
                               glm::length(kept[k].at(1.0f) - Q.at(0.0f)) < 1e-3f;
            if (!meets && crossing(P, Q, ta, tb, x) && !eatsWhole(ta, tb)) {
                kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(k));
                continue;
            }
        }
        ++k;
    }

    const size_t joins = kept.size() < 2 ? 0 : (closed ? kept.size() : kept.size() - 1);
    for (size_t k = 0; k < joins; ++k) {
        OffsetSeg& A = kept[k];
        OffsetSeg& B = kept[(k + 1) % kept.size()];
        const float gap = glm::length(A.at(1.0f) - B.at(0.0f));
        if (gap < 1e-3f) continue;                       // already meet
        float bestTa = 0.0f, bestTb = 0.0f;
        glm::vec2 bestX(0.0f);
        const bool crosses = crossing(A, B, bestTa, bestTb, bestX);
        // The pieces all but touch (sampling error at a tangent meeting): close the
        // hairline so they weld into one chain.
        auto closeHairline = [&]() {
            if (gap <= std::max(std::max(0.01f, 0.005f * ad), weldTol)) {
                const glm::vec2 mid = 0.5f * (A.at(1.0f) + B.at(0.0f));
                A.p1 = mid;
                B.p0 = mid;
                if (A.kind == OffsetSeg::Kind::Spline && !A.pts.empty()) A.pts.back() = mid;
                if (B.kind == OffsetSeg::Kind::Spline && !B.pts.empty()) B.pts.front() = mid;
            }
        };
        if (!crosses || eatsWhole(bestTa, bestTb)) {     // or it would eat a whole piece
            closeHairline();
            continue;
        }
        OffsetSeg na2 = subSeg(A, 0.0f, bestTa);
        OffsetSeg nb2 = subSeg(B, bestTb, 1.0f);
        // The far ends are untouched: keep exactly the ends an earlier join gave them.
        na2.p0 = A.p0;
        nb2.p1 = B.p1;
        if (na2.kind == OffsetSeg::Kind::Spline && !na2.pts.empty() && !A.pts.empty())
            na2.pts.front() = A.pts.front();
        if (nb2.kind == OffsetSeg::Kind::Spline && !nb2.pts.empty() && !B.pts.empty())
            nb2.pts.back() = B.pts.back();
        // Both pieces now end / start at exactly the crossing, so they share one point.
        na2.p1 = bestX;
        nb2.p0 = bestX;
        if (na2.kind == OffsetSeg::Kind::Spline && !na2.pts.empty()) na2.pts.back() = bestX;
        if (nb2.kind == OffsetSeg::Kind::Spline && !nb2.pts.empty()) nb2.pts.front() = bestX;
        A = std::move(na2);
        B = std::move(nb2);
    }

    // What is left of a sliver after its joins can be folded back on itself: much
    // longer than the distance it covers. It crosses its neighbours whatever is done
    // with it; the gap it leaves is small enough for pruneOffset to bridge.
    for (size_t k = 0; k < kept.size() && kept.size() >= 3; ) {
        const bool inner = closed || (k > 0 && k + 1 < kept.size());
        const float len = kept[k].length();
        if (inner && kept[k].kind == OffsetSeg::Kind::Spline && len < 0.25f * ad &&
            glm::length(kept[k].at(1.0f) - kept[k].at(0.0f)) < 0.5f * len)
            kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(k));
        else
            ++k;
    }
}

} // anonymous namespace

void pruneOffset(OffsetResult& res, const OffsetChain& src, float d) {
    if (!res.valid) return;
    const float ad = std::abs(d);
    // The invariant can only be enforced to the accuracy of the representation.
    // A line or arc offset is exact, so the band is razor-thin. A SPLINE offset
    // is a sampled approximation whose error goes as curvature x spacing^2 -
    // comfortably more than 1e-3 mm - so an analytic epsilon condemns perfectly
    // good curve and chops one smooth offset into three abutting pieces.
    bool hasSpline = false;
    for (const OffsetSeg& s : src.segs)
        if (s.kind == OffsetSeg::Kind::Spline) { hasSpline = true; break; }
    const float eps = hasSpline ? std::max(0.02f, 0.01f * ad)
                                : std::max(1e-4f, 1e-3f * ad);
    const float floorDist = ad - eps;

    // A closed profile offset INWARD by more than it can take turns inside out,
    // and the flipped edges end up outside the profile yet farther than |d| from
    // it - so distance alone keeps them (#182: a triangle offset by 42 mm gave
    // three stray corners). The offset must also lie on the side the sign asks
    // for: right of travel is outside for a counter-clockwise loop.
    std::vector<glm::vec2> loop;
    bool wantInside = false;
    if (src.closed) {
        std::vector<std::vector<glm::vec2>> runs;
        densifySegs(src.segs, runs);
        if (runs.size() == 1 && runs[0].size() >= 4) {
            loop = std::move(runs[0]);
            double area = 0.0;
            for (size_t i = 0; i + 1 < loop.size(); ++i)
                area += static_cast<double>(loop[i].x) * loop[i + 1].y
                      - static_cast<double>(loop[i + 1].x) * loop[i].y;
            if (std::abs(area) > 1e-9)
                wantInside = (d > 0.0f) ? (area < 0.0) : (area > 0.0);
            else
                loop.clear();
        }
    }
    auto insideLoop = [&](glm::vec2 q) {
        bool in = false;
        for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
            const glm::vec2 a = loop[i], b = loop[j];
            if (((a.y > q.y) != (b.y > q.y)) &&
                (q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x))
                in = !in;
        }
        return in;
    };

    auto ok = [&](const OffsetSeg& s, float t) {
        const glm::vec2 q = s.at(t);
        if (distanceToChain(src, q) < floorDist) return false;
        if (!loop.empty() && insideLoop(q) != wantInside) return false;
        return true;
    };

    std::vector<OffsetSeg> kept;
    bool anyChange = false;

    for (const OffsetSeg& s : res.segs) {
        // Sample density follows the segment's length relative to the offset
        // distance: fine enough to catch a crossing, cheap enough for a
        // per-frame preview.
        const float step = std::max(0.1f, ad * 0.25f);
        int n = static_cast<int>(std::ceil(s.length() / step));
        n = std::clamp(n, 16, 128);
        // A sampled curve is tested at every one of its own points. Where two
        // offset arcs cross under a sharp peak, the valid stretch that joins them
        // can be a few samples long; stepping over it left a gap between the
        // pieces that moved around as the distance changed (#182).
        if (s.kind == OffsetSeg::Kind::Spline && s.pts.size() > 2)
            n = std::clamp(static_cast<int>(s.pts.size()) - 1, n, 2000);

        std::vector<bool> good(n + 1);
        for (int i = 0; i <= n; ++i) good[i] = ok(s, static_cast<float>(i) / n);

        // Refine a valid/invalid boundary between samples i and i+1 to the
        // parameter where the offset crosses the band.
        auto refine = [&](int i, bool wantEndOfValidRun) {
            float lo = static_cast<float>(i) / n;
            float hi = static_cast<float>(i + 1) / n;
            for (int k = 0; k < 12; ++k) {
                float mid = 0.5f * (lo + hi);
                bool m = ok(s, mid);
                if (m == wantEndOfValidRun) lo = mid; else hi = mid;
            }
            return wantEndOfValidRun ? lo : hi;
        };

        int i = 0;
        while (i <= n) {
            if (!good[i]) { ++i; continue; }
            int runStart = i;
            while (i + 1 <= n && good[i + 1]) ++i;
            int runEnd = i;

            float t0 = (runStart == 0) ? 0.0f : refine(runStart - 1, false);
            float t1 = (runEnd == n)   ? 1.0f : refine(runEnd, true);

            if (t1 - t0 > 1e-3f) {
                const bool whole = t0 <= 1e-6f && t1 >= 1.0f - 1e-6f;
                if (!whole) anyChange = true;
                // Nothing was cut: keep the segment as it is. Re-slicing a whole
                // circle would turn it into an arc whose two ends are one point
                // (#222, build 906: "a single point, recorded as an arc").
                kept.push_back(whole && s.kind == OffsetSeg::Kind::Circle ? s : subSeg(s, t0, t1));
            } else {
                anyChange = true; // run too short to be real geometry
            }
            ++i;
        }
    }

    if (kept.size() != res.segs.size()) anyChange = true;
    // Pieces cut at the sampled-distance band stop up to a few bands short of
    // where they would cross; for a sampled curve that is the same size as its error.
    joinAcrossLoops(kept, ad, hasSpline ? 6.0f * eps : 0.0f, src.closed);
    // A sampled spline offset that grazes a swallowtail - the curve turning inside a
    // bend about as tight as the offset distance - can lose a stretch a few tenths of a
    // millimetre long that no crossing of the kept pieces reaches: the loop's own
    // crossings fall inside the band that was cut away. The offset is one unbroken curve
    // there, so bridge the pieces with a straight chord when the gap is small beside
    // the distance (#182). A bigger gap is a real absence and stays one.
    if (hasSpline && kept.size() > 1) {
        std::vector<OffsetSeg> bridged;
        bridged.reserve(kept.size() * 2);
        for (size_t k = 0; k < kept.size(); ++k) {
            bridged.push_back(kept[k]);
            if (k + 1 >= kept.size() && !src.closed) break;
            // The ends the chain is joined on: an arc's stated end, a spline's last sample.
            // at() on an arc is computed from its angles and can sit a few thousandths off.
            auto endOf = [](const OffsetSeg& sg) {
                return (sg.kind == OffsetSeg::Kind::Spline && !sg.pts.empty()) ? sg.pts.back() : sg.p1;
            };
            auto startOf = [](const OffsetSeg& sg) {
                return (sg.kind == OffsetSeg::Kind::Spline && !sg.pts.empty()) ? sg.pts.front() : sg.p0;
            };
            const glm::vec2 a = endOf(kept[k]), b = startOf(kept[(k + 1) % kept.size()]);
            const float gap = glm::length(b - a);
            if (gap > 1e-3f && gap <= 0.35f * ad) {
                OffsetSeg ln;
                ln.kind = OffsetSeg::Kind::Line;
                ln.sourceId = kept[k].sourceId;
                ln.construction = kept[k].construction;
                ln.p0 = a;
                ln.p1 = b;
                bridged.push_back(std::move(ln));
                anyChange = true;
            }
        }
        kept = std::move(bridged);
    }
    res.segs = std::move(kept);

    if (res.segs.empty()) {
        res.valid = false;
        res.closed = false;
        res.rejectReason = "Offset distance is too large for this profile";
        return;
    }
    if (anyChange) res.closed = false;
}

// --- Apply ----------------------------------------------------------------

namespace {

// Distance from q to a polyline.
float distToPolyline(const std::vector<glm::vec2>& poly, glm::vec2 q) {
    float best = std::numeric_limits<float>::max();
    for (size_t i = 0; i + 1 < poly.size(); ++i)
        best = std::min(best, distSqPointSegment(q, poly[i], poly[i + 1]));
    return (best == std::numeric_limits<float>::max()) ? best : std::sqrt(best);
}

// Choose control points for a spline through `curve`.
//
// The offset of a B-spline is not a B-spline, so this is a FIT, not an
// identity: pick control points along the offset curve, interpolate through
// them the way Sketch does, and measure how far that lands from the curve we
// actually want. Start with the source's own control-point count, evenly by
// arc length, so an unremarkable offset reproduces the source's density
// exactly. While the fit is outside `tol`, add a control point where it is
// worst - that puts the extra points on the tight bends that need them
// instead of spreading them over straight stretches (#222: uniform doubling
// ran out of points on 0.8 mm-radius arches and left the curve 0.1 mm off).
std::vector<glm::vec2> fitSplineCtrl(const std::vector<glm::vec2>& curve,
                                     int srcCtrlCount, float tol, int cap,
                                     float looseTol, int hardCap) {
    int n = std::max(3, srcCtrlCount > 0 ? srcCtrlCount : 4);
    if (n > cap) n = cap;

    OffsetSeg probe;                           // reuse the arc-length walker
    probe.kind = OffsetSeg::Kind::Spline;
    probe.pts = curve;

    // Cumulative arc length, to turn a point on the curve back into a parameter.
    std::vector<float> cum(curve.size(), 0.0f);
    for (size_t i = 1; i < curve.size(); ++i) cum[i] = cum[i - 1] + glm::length(curve[i] - curve[i - 1]);
    const float total = cum.empty() ? 0.0f : cum.back();
    auto paramOf = [&](glm::vec2 q) {
        float best = std::numeric_limits<float>::max(), bt = 0.0f;
        for (size_t i = 0; i + 1 < curve.size(); ++i) {
            const glm::vec2 ab = curve[i + 1] - curve[i];
            const float len2 = glm::dot(ab, ab);
            const float u = len2 > 1e-12f ? glm::clamp(glm::dot(q - curve[i], ab) / len2, 0.0f, 1.0f) : 0.0f;
            const float dd = glm::length(q - (curve[i] + ab * u));
            if (dd < best) { best = dd; bt = cum[i] + u * std::sqrt(len2); }
        }
        return total > 1e-9f ? bt / total : 0.0f;
    };

    std::vector<float> ts;
    for (int i = 0; i < n; ++i) ts.push_back(static_cast<float>(i) / (n - 1));

    std::vector<glm::vec2> ctrl;
    for (;;) {
        ctrl.clear();
        for (float t : ts) ctrl.push_back(probe.at(t));
        // How far does the curve Sketch would actually build land from ours?
        std::vector<int> spanStart;
        std::vector<glm::vec2> got = Sketch::interpolate2D(ctrl, 12, false, &spanStart);
        float worst = 0.0f;
        size_t worstIdx = 0;
        for (size_t i = 0; i < got.size(); ++i) {
            const float dd = distToPolyline(curve, got[i]);
            if (dd > worst) { worst = dd; worstIdx = i; }
        }
        if (worst <= tol) break;
        // The cap keeps a gently curving offset from turning into a mass of
        // control points, but it must not leave a visibly wrong curve: past the
        // soft cap, keep adding points until the fit is within looseTol, and
        // stop for good only at hardCap.
        const int cnt = static_cast<int>(ts.size());
        if (cnt >= hardCap) break;
        if (cnt >= cap && worst <= looseTol) break;
        // Split the SPAN the worst sample lies in. (Mapping the sample back to the
        // nearest point of the dense curve picked the wrong place wherever the
        // offset passes close to itself, and the old guard then gave up.)
        size_t span = 0;
        while (span + 1 < ts.size() - 1 && static_cast<size_t>(spanStart[span + 1]) <= worstIdx) ++span;
        if (span + 1 >= ts.size() || ts[span + 1] - ts[span] < 2e-4f) break;
        ts.insert(ts.begin() + span + 1, 0.5f * (ts[span] + ts[span + 1]));
    }
    return ctrl;
}

} // anonymous namespace

void applyOffset(Sketch& sk, const OffsetResult& res,
                 const std::function<int(glm::vec2)>& weld,
                 std::set<int>& outPoints, std::set<int>& outElements,
                 bool invertConstruction) {
    if (!res.valid) return;

    // Segments that meet must share ONE point id, or the committed geometry is
    // a pile of disconnected edges and buildRegions() sees no loop.
    struct Made { glm::vec2 pos; int id; };
    std::vector<Made> made;

    auto ptFor = [&](glm::vec2 p) {
        for (const Made& m : made)
            if (glm::dot(m.pos - p, m.pos - p) < 1e-8f) return m.id;
        int id = weld ? weld(p) : -1;
        if (id < 0) id = sk.addPoint(p);
        made.push_back({p, id});
        outPoints.insert(id);
        return id;
    };

    // Control points for every spline piece, fitted before anything is added.
    //
    // The CAP matters more than the tolerance here. Chasing a very tight fit
    // produced ~40 control points for a 5-point source - a solid mass of vertex
    // markers that is horrible to edit and hides the curve. An offset of a 5-point
    // spline should be about a 5-point spline, so allow at most double the
    // source's density and accept the (sub-0.1 mm) deviation that comes with it.
    const size_t segCount = res.segs.size();
    std::vector<std::vector<glm::vec2>> ctrls(segCount);
    auto isSpline = [&](size_t i) {
        return res.segs[i].kind == OffsetSeg::Kind::Spline && res.segs[i].pts.size() >= 2;
    };
    auto fitPiece = [&](size_t i, bool tight) {
        const OffsetSeg& s = res.segs[i];
        const float tol = tight ? 0.005f : std::max(0.02f, 0.02f * std::abs(res.distance));
        const float looseTol = tight ? tol : 0.05f;
        const int   softCap = std::clamp(2 * std::max(1, s.srcCtrlCount), 8, 48);
        const int   hardCap = std::max(softCap, std::clamp(8 * std::max(1, s.srcCtrlCount), 32, 200));
        ctrls[i] = fitSplineCtrl(s.pts, s.srcCtrlCount, tol, tight ? hardCap : softCap, looseTol, hardCap);
    };
    for (size_t i = 0; i < segCount; ++i)
        if (isSpline(i)) fitPiece(i, false);
    // Two pieces meeting in a sharp point run close beside each other there, and the
    // deviation allowed above is enough to make them cross. A contour that crosses
    // itself has no usable face, so fit such a pair tightly instead (#222).
    for (size_t i = 0; i < segCount && segCount > 1; ++i) {
        const size_t j = (i + 1) % segCount;
        if (!isSpline(i) || !isSpline(j)) continue;
        const glm::vec2 joint = ctrls[i].back();
        if (glm::length(joint - ctrls[j].front()) > 1e-3f) continue;
        const auto a = Sketch::interpolate2D(ctrls[i], 12, false);
        const auto b = Sketch::interpolate2D(ctrls[j], 12, false);
        bool crosses = false;
        for (size_t p = 0; p + 1 < a.size() && !crosses; ++p) {
            const glm::vec2 lo = glm::min(a[p], a[p + 1]), hi = glm::max(a[p], a[p + 1]);
            for (size_t q = 0; q + 1 < b.size() && !crosses; ++q) {
                const glm::vec2 blo = glm::min(b[q], b[q + 1]), bhi = glm::max(b[q], b[q + 1]);
                if (blo.x > hi.x || bhi.x < lo.x || blo.y > hi.y || bhi.y < lo.y) continue;
                float ua, ub;
                if (segCross(a[p], a[p + 1], b[q], b[q + 1], ua, ub) &&
                    glm::length(a[p] + (a[p + 1] - a[p]) * ua - joint) > 1e-3f)
                    crosses = true;
            }
        }
        if (crosses) { fitPiece(i, true); fitPiece(j, true); }
    }

    // Offsetting a whole polygon (sharp corners) gives a polygon again: gathered
    // while the lines go in, turned into a record at the end.
    bool onlyLines = res.closed;
    std::vector<int> lineVerts;       // the offset vertices, in order
    for (size_t si = 0; si < segCount; ++si) {
        const OffsetSeg& s = res.segs[si];
        const bool construction = s.construction != invertConstruction;
        auto made = [&](int id) {
            if (construction) sk.setElementConstruction(id, true);
            outElements.insert(id);
        };
        if (s.kind != OffsetSeg::Kind::Line) onlyLines = false;
        switch (s.kind) {
        case OffsetSeg::Kind::Line: {
            int a = ptFor(s.p0), b = ptFor(s.p1);
            if (a >= 0 && b >= 0 && a != b) made(sk.addLine(a, b));
            else onlyLines = false;
            lineVerts.push_back(a);
            break;
        }
        case OffsetSeg::Kind::Circle: {
            int c = ptFor(s.c);
            if (c >= 0) made(sk.addCircle(c, s.r));
            break;
        }
        case OffsetSeg::Kind::Spline: {
            if (s.pts.size() < 2) break;
            const std::vector<glm::vec2>& ctrl = ctrls[si];
            std::vector<int> ids;
            ids.reserve(ctrl.size());
            for (glm::vec2 q : ctrl) {
                int id = ptFor(q);
                // Consecutive duplicates would make a degenerate span.
                if (ids.empty() || ids.back() != id) ids.push_back(id);
            }
            if (ids.size() >= 2) made(sk.addSpline(ids));
            break;
        }
        case OffsetSeg::Kind::Arc: {
            int c = ptFor(s.c);
            // Sketch arcs are stored sweeping CCW from start to end, so a
            // clockwise-travelled arc is committed with its ends swapped -
            // geometrically the same arc, and arcs are undirected for region
            // building. (Same rule as commitMirror's reflected arcs.)
            glm::vec2 sp = (s.sweep >= 0.0f) ? s.p0 : s.p1;
            glm::vec2 ep = (s.sweep >= 0.0f) ? s.p1 : s.p0;
            // A full turn has the same point at both ends, which an arc cannot
            // hold; it is a circle.
            if (std::abs(s.sweep) >= 2.0f * static_cast<float>(M_PI) - 1e-3f) {
                if (c >= 0) made(sk.addCircle(c, s.r));
                break;
            }
            int a = ptFor(sp), b = ptFor(ep);
            if (c >= 0 && a >= 0 && b >= 0)
                made(sk.addArc(c, a, b, s.r));
            break;
        }
        }
    }

    // Whole regular polygon, all corners mitred: the offset is a regular polygon with
    // the same sides and centre, so keep it as one (it edits by sides and size). The
    // offset segments do not say where they came from, so match by geometry: a
    // polygon with this many sides whose every corner has an offset corner on the
    // same ray from the centre, all at one distance.
    if (onlyLines && lineVerts.size() >= 3) {
        const float kTwoPi = 2.0f * static_cast<float>(M_PI);
        auto angleOf = [](glm::vec2 v) { return std::atan2(v.y, v.x); };
        for (const SketchPolygon& src : sk.getPolygons()) {
            if (src.vertexPointIds.size() != lineVerts.size()) continue;
            const SketchPoint* ctr = sk.getPoint(src.centerPointId);
            if (!ctr) continue;
            const glm::vec2 c = ctr->pos;
            std::vector<glm::vec2> offs;
            double sum = 0.0;
            bool ok = true;
            for (int v : lineVerts) {
                const SketchPoint* vp = (v >= 0) ? sk.getPoint(v) : nullptr;
                if (!vp) { ok = false; break; }
                offs.push_back(vp->pos - c);
                sum += glm::length(offs.back());
            }
            if (!ok) continue;
            const double r = sum / static_cast<double>(offs.size());
            if (r < 1e-6) continue;
            for (const glm::vec2& o : offs)
                if (std::abs(glm::length(o) - r) > 1e-3 * r + 1e-4) ok = false;
            if (!ok) continue;
            // Every source corner must have exactly one offset corner on its ray.
            std::vector<bool> used(offs.size(), false);
            for (int sv : src.vertexPointIds) {
                const SketchPoint* sp = sk.getPoint(sv);
                if (!sp) { ok = false; break; }
                const float sa = angleOf(sp->pos - c);
                bool matched = false;
                for (size_t i = 0; i < offs.size() && !matched; ++i) {
                    if (used[i]) continue;
                    float da = std::fabs(angleOf(offs[i]) - sa);
                    da = std::min(da, kTwoPi - da);
                    if (da < 2e-3f) { used[i] = true; matched = true; }
                }
                if (!matched) { ok = false; break; }
            }
            if (!ok) continue;
            SketchPolygon np;
            // The copy's own centre point, at the same spot. Sharing the original's
            // meant deleting the original (its centre goes with it) deleted the offset
            // polygon too (#222, build 906).
            np.centerPointId = sk.addPoint(c);
            outPoints.insert(np.centerPointId);
            np.radius = r;
            np.sides = static_cast<int>(lineVerts.size());
            np.isConstruction = src.isConstruction != invertConstruction;
            np.vertexPointIds = lineVerts;
            np.lineIds = lineVerts;                   // only its size is read; edges are looked up
            sk.copyPolygonRecords({np}, [](int id) { return id; });
            break;   // (the sketch's polygon list just grew: stop walking it)
        }
    }
}

// --- Densify --------------------------------------------------------------

void densifySegs(const std::vector<OffsetSeg>& segs,
                 std::vector<std::vector<glm::vec2>>& out) {
    out.clear();
    std::vector<glm::vec2> run;
    const float kJoinTol2 = 1e-6f;

    auto flush = [&]() {
        if (run.size() >= 2) out.push_back(run);
        run.clear();
    };

    for (const OffsetSeg& s : segs) {
        // Start a new polyline whenever this segment does not continue the
        // previous one - a pruned offset legitimately has gaps.
        if (!run.empty()) {
            glm::vec2 d = s.p0 - run.back();
            if (glm::dot(d, d) > kJoinTol2) flush();
        }
        // An arc trimmed to a crossing keeps its stated ends (what gets committed);
        // its swept geometry can sit a few microns off them.
        if (run.empty())
            run.push_back(s.kind == OffsetSeg::Kind::Arc ? s.p0 : s.at(0.0f));

        if (s.kind == OffsetSeg::Kind::Line) {
            run.push_back(s.at(1.0f));
        } else if (s.kind == OffsetSeg::Kind::Spline) {
            for (size_t i = 1; i < s.pts.size(); ++i) run.push_back(s.pts[i]);
        } else {
            // One segment per ~7.5 degrees, at least 8 across any arc.
            int n = std::max(8, static_cast<int>(
                        std::ceil(std::abs(s.sweep) / (static_cast<float>(M_PI) / 24.0f))));
            for (int i = 1; i <= n; ++i)
                run.push_back(s.at(static_cast<float>(i) / static_cast<float>(n)));
            if (s.kind == OffsetSeg::Kind::Arc) run.back() = s.p1;
        }
    }
    flush();
}

void densifyChain(const OffsetChain& ch,
                  std::vector<std::vector<glm::vec2>>& out) {
    densifySegs(ch.segs, out);
}

} // namespace materializr
