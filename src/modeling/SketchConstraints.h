#pragma once
#include <glm/glm.hpp>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cfloat>

namespace materializr {

enum class ConstraintType {
    Coincident,    // two points same position
    Horizontal,    // line is horizontal
    Vertical,      // line is vertical
    Distance,      // fixed distance between two points
    Radius,        // fixed radius of circle/arc
    Parallel,      // two lines are parallel
    Perpendicular, // two lines are perpendicular
    Fixed,         // point locked in place
    Tangent,       // arc/circle tangent to line
    Equal,         // two lines have equal length
    Concentric,    // two circles/arcs share same center
    Angle,         // fixed angle (radians) between two lines
    DistancePointLine, // fixed perpendicular distance from a point to a line's infinite carrier
    CircleGap,         // fixed rim-to-rim gap between two circles/arcs (centre dist - rA - rB)
    G2                 // spline end curvature contact (entityA = spline, entityB = reference curve)
};

struct Constraint {
    int id;
    ConstraintType type;
    int entityA = -1;  // point or line id
    int entityB = -1;  // second entity (for Coincident, Parallel, Perpendicular)
    double value = 0.0;  // Distance / Radius / Angle. For Fixed, the X coord.
    double valueY = 0.0; // Y coord of the locked position (Fixed only).
    bool isSatisfied = false;
    // Sketch-space offset of the dimension label from its auto-computed
    // anchor. (0,0) = legacy auto placement (pre-offset files and constraints
    // created without explicit label placement).
    double labelOffX = 0.0;
    double labelOffY = 0.0;

    // Driving (default) = the solver enforces this constraint and it consumes
    // a degree of freedom. Reference/driven = the solver ignores it entirely;
    // it only annotates, re-measuring itself as the geometry moves.
    //
    // Defaults to TRUE so every pre-existing constraint - in memory, in old
    // project files, and every geometric type (Horizontal, Coincident,
    // Tangent, …) for which "reference" is meaningless - keeps driving
    // exactly as before. Only the Dimension tool clears it, so a placed
    // dimension measures without moving anything until the user promotes it
    // in the label's edit popup. See Application::applyPendingDimension.
    bool isDriving = true;

    // Which way round the constraint was placed. Both error terms below are
    // unsigned - a perpendicular distance and a point-to-point length are the
    // same number on either side - so a dimension driven through zero came out
    // the far side and the sketch settled mirrored. These record the
    // arrangement the user placed, so a correction can restore it instead of
    // re-deriving it from geometry that has already crossed over.
    //
    //   DistancePointLine: orientX is the side, +1 or -1, as the sign of
    //     cross(lineDir, point - lineStart). Relative to the line's own
    //     direction, so it survives the line rotating.
    //   Distance: (orientX, orientY) is the unit A->B direction, used only to
    //     break the tie when the two points are coincident and the geometry
    //     itself offers no direction.
    //
    // (0, 0) means "not recorded" - projects written before this existed, and
    // constraints whose geometry was degenerate when they were seeded. Those
    // keep the previous behaviour. Seeded on first solve, not at creation, so
    // the dimension-placement paths did not have to change.
    double orientX = 0.0;
    double orientY = 0.0;
};

// Reference/driven mode is only meaningful for the dimension-bearing types -
// the ones carrying a numeric value the user reads off the drawing. A
// geometric relationship (Horizontal, Parallel, Coincident, …) has no
// measurement to annotate, so it is always driving and the edit popup offers
// no toggle for it.
inline bool constraintSupportsReference(ConstraintType t) {
    return t == ConstraintType::Distance || t == ConstraintType::Radius ||
           t == ConstraintType::Angle || t == ConstraintType::DistancePointLine ||
           t == ConstraintType::CircleGap;
}

// How far a press must travel, in pixels, before it counts as dragging a
// dimension label rather than clicking it. Pixels rather than sketch mm because
// this is a property of the hand, not of the model's scale.
inline constexpr float kDimDragThresholdPx = 3.0f;

// Whether a press that has moved (dx, dy) pixels is a drag yet.
//
// Load-bearing for more than feel: the caller must store NOTHING until this
// turns true. A label's stored offset doubles as the "user placed this" flag,
// so writing one on a plain click converts an automatically positioned label
// into a fixed one - it gains a leader line and stops tracking automatic
// placement, without the user having asked for either.
inline bool dimDragExceedsThreshold(float dx, float dy) {
    return dx * dx + dy * dy > kDimDragThresholdPx * kDimDragThresholdPx;
}

// Label offset for a dimension tag dropped at `want`, measured from its
// geometric anchor.
//
// (0,0) is overloaded: it is also the sentinel for "never placed", which the
// renderer reads as "use the automatic position". A tag dropped exactly on its
// anchor would therefore snap back to auto placement and look like the drag was
// ignored. Nudging by a tenth of a micron is invisible at any usable zoom and
// keeps the placement.
inline void dimLabelOffset(double wantX, double wantY,
                           double anchorX, double anchorY,
                           double& outX, double& outY) {
    outX = wantX - anchorX;
    outY = wantY - anchorY;
    if (outX == 0.0 && outY == 0.0) outX = 1e-4;
}

// Point on a carrier segment at the user's click station: project `click`
// onto ls->le and clamp into the segment. ONE source for "where is the
// click along this line" - the tentative preview's leader origin and
// dimGapStationLabel's commit station both call it, so they can never
// disagree about where the click is (house style: shared dim math lives
// here, headless-testable). Degenerate segment: the click itself.
inline glm::vec2 dimClickStation(const glm::vec2& ls, const glm::vec2& le,
                                 const glm::vec2& click) {
    const glm::vec2 seg = le - ls;
    const float segLen = glm::length(seg);
    if (segLen < 1e-6f) return click;
    const glm::vec2 dirA = seg / segLen;
    const float t = std::min(std::max(glm::dot(click - ls, dirA), 0.0f),
                             segLen);   // same clamp as the renderer
    return ls + dirA * t;
}

// Label position for a line-line gap dimension (DistancePointLine), anchored
// at the user's click station. User-locked semantics: "start the dimension
// where I clicked on the first line, run straight across to the second line,
// measure the gap there - no snapping to an end or the middle."
//
// Mirrors the committed render pass exactly (Application_Viewport.cpp's
// DistancePointLine branch): station along the carrier segment ls->le at
// the click (dimClickStation), then the midpoint of the gap there. The
// renderer derives the drawn dimension line's station FROM the label
// position, so storing this spot as the label puts the whole annotation on
// the click - the line starts at the click point on the carrier and spans
// |sd| (the measured value) straight across - with no renderer or
// file-format change. `dp` is the pinned point on the other line; sd is its
// signed offset from the carrier.
inline glm::vec2 dimGapStationLabel(const glm::vec2& ls, const glm::vec2& le,
                                    const glm::vec2& dp,
                                    const glm::vec2& click) {
    const glm::vec2 seg = le - ls;
    const float segLen = glm::length(seg);
    if (segLen < 1e-6f) return click;   // degenerate carrier: nothing better
    const glm::vec2 dirA = seg / segLen;
    const glm::vec2 nA(-dirA.y, dirA.x);
    const float sd = glm::dot(dp - ls, nA);
    return dimClickStation(ls, le, click) + nA * (sd * 0.5f);
}

// Angle-dimension wedge geometry (#243). The committed render pass and the
// placement preview both need to answer "where is the angle marker?" - the
// vertex, the sweep and the radius of the yellow arc drawn between two
// constrained lines. Keeping that math here, next to the other dimension
// helpers, means the arc, the auto label and the leader can never disagree
// about where the angle is - and it is unit-testable headless.
struct DimAngleArc {
    // Default-initialised: dimAngleArcGeometry() writes `vertex` before its
    // degenerate-leg check, so a false return must not leave the remaining
    // fields indeterminate for any caller that reads them anyway.
    glm::vec2 vertex = glm::vec2(0.0f);  // junction anchor: welded/loose-corner
                                         // midpoint, or the true carrier
                                         // intersection for lines that touch or
                                         // cross without sharing a point ID
    glm::vec2 dirA   = glm::vec2(0.0f);  // unit vector from the vertex toward line A's far end
    glm::vec2 dirB   = glm::vec2(0.0f);  // unit vector from the vertex toward line B's far end
    float arcR = 0.0f;                   // wedge radius: min(lenA,lenB)/4 clamped to [2, 20] mm;
                                         // sub-2-degree sweeps grow it up to 4x the clamp and wide
                                         // sweeps shrink it, keeping the DRAWN ARC inside a readable
                                         // length band (finding 7 + near-straight cap, below)
    float angA = 0.0f;                   // direction of dirA, radians
    float diff = 0.0f;                   // signed sweep angA -> angB wrapped to (-pi, pi]:
                                         // always spans the SHORTER wedge the user reads as
                                         // "the angle"
};

// Fills `out` from the two lines' endpoint positions. Returns false when a
// line degenerates at the meeting point (no direction can be formed); the
// render pass skips the marker in that case.
inline bool dimAngleArcGeometry(glm::vec2 aS, glm::vec2 aE,
                                glm::vec2 bS, glm::vec2 bE,
                                DimAngleArc& out) {
    // Vertex selection, in order of preference:
    // 1. Closest endpoint pair within weld/loose-coincident tolerance -
    //    welded corners and Coincident-loose pairs (a few microns apart).
    // 2. The TRUE intersection of the two carriers when it lands on (or just
    //    past) both segments - lines that touch or cross without sharing a
    //    point ID (T-touch, X-crossing, overshoot past the corner). Anchoring
    //    there keeps the arc on the drawn geometry instead of floating at a
    //    phantom midpoint between unrelated endpoints.
    // 3. Fallback: closest-endpoint-pair midpoint (historic behaviour) when
    //    the carriers only meet far outside both segments.
    const glm::vec2 aEnds[2] = { aS, aE };
    const glm::vec2 bEnds[2] = { bS, bE };
    int ai = 0, bi = 0;
    float minD = FLT_MAX;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            float d = glm::length(aEnds[i] - bEnds[j]);
            if (d < minD) { minD = d; ai = i; bi = j; }
        }
    constexpr float kWeldedEps = 0.05f;   // mm: loose-coincident tier
    constexpr float kExtFrac = 0.25f;     // segment-fraction overshoot window
    const glm::vec2 da = aE - aS, db = bE - bS;
    bool haveVertex = false;
    if (minD < kWeldedEps) {
        // Average so the arc is anchored even when the lines don't quite touch.
        out.vertex = 0.5f * (aEnds[ai] + bEnds[bi]);
        haveVertex = true;
    } else {
        const float denom = da.x * db.y - da.y * db.x;
        if (std::fabs(denom) > 1e-9f) {
            const glm::vec2 r = bS - aS;
            const float tA = (r.x * db.y - r.y * db.x) / denom;
            const float tB = (r.x * da.y - r.y * da.x) / denom;
            if (tA >= -kExtFrac && tA <= 1.0f + kExtFrac &&
                tB >= -kExtFrac && tB <= 1.0f + kExtFrac) {
                out.vertex = aS + da * tA;
                haveVertex = true;
            }
        }
    }
    if (!haveVertex)
        out.vertex = 0.5f * (aEnds[ai] + bEnds[bi]);
    // Anchored vertex (tiers 1-2): rays toward each line's endpoint FARTHER
    // from the vertex - the drawn material side. At a welded corner that is
    // exactly the endpoint not in the closest pair, so historic behaviour is
    // unchanged there. Exact ties (junction at an endpoint's midpoint)
    // resolve to ends[0]; either half is on-geometry and the case is
    // measure-zero in real sketches.
    // Unanchored fallback vertex: a PHANTOM point between two unrelated
    // endpoints. Far-endpoint rays from there do NOT reflect the carriers'
    // directions - near-parallel offset pairs meet kilometres away, tier 2
    // rejects that intersection, and the old rays swept ~24 deg for a 0.3
    // deg kink while the label read 0.3 deg. Aim along the segment
    // directions instead (start->end on both lines), exactly what the
    // resolver measures, so the arc spans the true angle even though its
    // vertex floats between the carriers.
    auto farEnd = [](const glm::vec2 ends[2], const glm::vec2& v) {
        return (glm::length(ends[1] - v) > glm::length(ends[0] - v)) ? ends[1] : ends[0];
    };
    glm::vec2 dirA = haveVertex ? farEnd(aEnds, out.vertex) - out.vertex : da;
    glm::vec2 dirB = haveVertex ? farEnd(bEnds, out.vertex) - out.vertex : db;
    float lenA = glm::length(dirA), lenB = glm::length(dirB);
    if (lenA < 1e-4f || lenB < 1e-4f) return false;
    // Arc radius scales with the shorter line so the arc stays inside the
    // visible angle. Clamped so it never shrinks below 2mm (illegible) or
    // balloons past 20mm (covers neighbouring geometry).
    out.dirA = dirA / lenA;
    out.dirB = dirB / lenB;
    float arcR = std::min(lenA, lenB) * 0.25f;
    out.arcR = std::clamp(arcR, 2.0f, 20.0f);
    out.angA = std::atan2(out.dirA.y, out.dirA.x);
    float angB = std::atan2(out.dirB.y, out.dirB.x);
    // Pick the SHORTER arc between dirA and dirB so the label sits in the
    // same wedge the user sees as "the angle". Signed delta wrapped to
    // (-pi, pi]. Local pi literals rather than M_PI: headers here avoid the
    // _USE_MATH_DEFINES portability guard (see the note in SketchTool.h).
    float d = angB - out.angA;
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;
    while (d >  kPi) d -= kTwoPi;
    while (d < -kPi) d += kTwoPi;
    out.diff = d;

    // Review finding 7: below ~2 deg the stock arc is shorter than a pixel
    // at any sane zoom (arc length = |diff| * arcR; at the 2 mm floor a
    // 0.3 deg sweep spans ~0.01 mm), so the auto-switched angle dim read as
    // an unexplained smudge. Grow the radius so the sweep spans at least
    // kMinTinyArcLen mm of arc, but never more than 4x the stock radius -
    // the marker stays in the corner's neighbourhood instead of floating
    // past short legs. Witness ticks were the other candidate and were
    // rejected on geometry: two marks on legs theta apart sit theta*R apart
    // laterally, so for tiny sweeps they merge into one dash at any radius.
    // Below ~0.3 deg even the grown arc is only a few pixels; there the
    // degree label carries the value, as it always did.
    constexpr float kDimTinySweepRad = 2.0f * kPi / 180.0f;
    constexpr float kMinTinyArcLen = 2.0f;   // mm of visible arc we aim for
    const float absDiff = std::fabs(d);
    if (absDiff > 1e-6f && absDiff < kDimTinySweepRad) {
        out.arcR = std::clamp(kMinTinyArcLen / absDiff, out.arcR,
                              out.arcR * 4.0f);
    }

    // Mirror image at the other end of the sweep range: a near-straight wedge
    // on long legs draws |diff| * arcR mm of curve - at the stock 20 mm clamp
    // a 176.9 deg corner spans ~62 mm and bulges across the whole profile,
    // reading as a stray circle instead of a corner marker (user video,
    // 2026-12-14). Cap the drawn arc length by shrinking the radius. The two
    // rules are mutually exclusive in practice: a tiny sweep would need a
    // >300 mm radius to trip this cap, which the stock clamp never reaches.
    // |d| <= pi always, so the shrunk radius stays >= kMaxWedgeArcLen/pi
    // (~4.8 mm) and the 2 mm floor is never violated.
    constexpr float kMaxWedgeArcLen = 15.0f;   // mm of drawn curve we allow
    if (absDiff > 1e-6f) {
        const float maxR = kMaxWedgeArcLen / absDiff;
        if (maxR < out.arcR) out.arcR = maxR;
    }
    return true;
}

// Point ON the drawn arc at sweep parameter t in [0, 1] (t = 0 lands on
// dirA, t = 1 on dirB).
inline glm::vec2 dimAngleArcPoint(const DimAngleArc& g, float t) {
    float a = g.angA + g.diff * t;
    return g.vertex + glm::vec2(std::cos(a), std::sin(a)) * g.arcR;
}

// Where a placed angle label's leader must start (#243): the arc midpoint,
// a point ON the yellow marker along its bisector. The label's stored
// offset stays relative to dimensionAutoAnchor's Angle anchor (the mean of
// the four endpoints) - changing THAT would drift every saved placement -
// but the leader used to start there too, and the mean is a phantom point
// floating between the lines: leaders stopped short of the arc or pointed
// away from it entirely. Same pattern as DistancePointLine's leaderFrom.
inline glm::vec2 dimAngleLeaderTarget(const DimAngleArc& g) {
    return dimAngleArcPoint(g, 0.5f);
}

// Auto label position: just outside the arc midpoint, along the bisector.
inline glm::vec2 dimAngleAutoLabelPos(const DimAngleArc& g) {
    const glm::vec2 mid = dimAngleArcPoint(g, 0.5f);
    const glm::vec2 bis = (mid - g.vertex) / g.arcR;   // unit; arcR >= 2 always
    return mid + bis * 2.5f;
}

} // namespace materializr
