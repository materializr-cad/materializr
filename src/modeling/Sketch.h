#pragma once
#include "SketchConstraints.h"
#include "FitSpline.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>
#include <string>
#include <memory>
#include <map>
#include <functional>
#include <set>
#include <TopoDS_Wire.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <Geom_BSplineCurve.hxx>

// Forward-declared on purpose. Message_ProgressRange.hxx reaches Standard_Mutex.hxx
// and from there <windows.h>, whose far/near macros break any translation unit
// that has a variable of that name (the tests do).
class Message_ProgressRange;

namespace materializr {

enum class SketchElementType { Point, Line, Circle, Arc, Rectangle, Spline, Polygon };

struct SketchPoint {
    int id;
    glm::vec2 pos;
    bool isConstruction = false;
    // Glyph-outline geometry from the Text tool. Still forms regions and is
    // still selectable, but hidden from vertex markers and snap/inference -
    // a five-letter word carries hundreds of vertices, and drawing anywhere
    // near it became impossible when every one was a snap target.
    bool fromText = false;
    // STICKY, not locked: the circle/arc this point was placed on, or -1.
    // Dragging the point (or a line that owns it) slides it ALONG that rim
    // while the drag stays near the rim, and simply lets go once the drag
    // pulls it clear - see SketchTool's drag handling. Deliberately not a
    // solver Constraint: constraints in this sketcher are opt-in and binding,
    // and this is a hint the user can walk away from without ceremony.
    int onCurveId = -1;
};

struct SketchLine {
    int id;
    int startPointId;
    int endPointId;
    bool isConstruction = false;
    bool fromText = false; // see SketchPoint::fromText
};

struct SketchCircle {
    int id;
    int centerPointId;
    double radius;
    bool isConstruction = false;
};

struct SketchArc {
    int id;
    int centerPointId;
    int startPointId;
    int endPointId;
    double radius;
    bool isConstruction = false;
};

struct SketchSpline {
    int id;
    std::vector<int> controlPointIds;
    bool isConstruction = false;
    bool isC2 = false; // Opt-in C2 chord-length interpolant (FitSpline); false keeps Catmull-Rom.
};

// End-derivative condition for the interpolating spline: a Tangent or G2
// constraint snaps a spline END onto another curve.
struct SplineEndCondition {
    bool active = false;
    glm::dvec2 dir{0.0};
    double curvature = 0.0;
    bool g2 = false;
    glm::dvec2 normal{0.0};
};

struct CurvatureCombSample {
    glm::dvec2 point{0.0};
    glm::dvec2 normal{0.0};
    double curvature = 0.0;
};

struct SketchPolygon {
    int id;
    int centerPointId;
    double radius;
    int sides;
    std::vector<int> vertexPointIds; // generated vertices
    std::vector<int> lineIds;        // generated lines
    bool isConstruction = false;
};

class Sketch {
public:
    Sketch();
    ~Sketch() = default;

    // Plane this sketch is on
    void setPlane(const gp_Pln& plane);
    const gp_Pln& getPlane() const;

    // Point management
    int addPoint(glm::vec2 pos, bool fromText = false);
    void movePoint(int id, glm::vec2 pos);
    // Mark (or clear, with -1) the circle/arc a point is stuck to.
    void setPointOnCurve(int pointId, int curveId);
    const SketchPoint* getPoint(int id) const;
    const std::vector<SketchPoint>& getPoints() const;

    // Element creation
    int addLine(int startPtId, int endPtId, bool fromText = false);
    int addCircle(int centerPtId, double radius);
    int addArc(int centerPtId, int startPtId, int endPtId, double radius);
    // A set of sketch elements by id - what Copy and the patterns duplicate.
    struct ElementIds {
        std::set<int> points, lines, circles, arcs, splines;
        // Output only (copyElements): the polygon records it made. A polygon is carried
        // when every edge line of it is in `lines`.
        std::set<int> polygons;
        bool empty() const {
            return points.empty() && lines.empty() && circles.empty() && arcs.empty() &&
                   splines.empty();
        }
    };
    // Every element in the sketch (construction ones too).
    ElementIds allElementIds() const;
    // Duplicate `src` shifted by `offset`: every line, circle, arc and spline in
    // it plus the loose points, with the points they use (centres, arc ends,
    // spline controls) copied once and shared, so connected geometry stays
    // connected. Copies keep their construction flag and element origin. Points
    // are never tied to a rim: a shifted copy must not stay stuck to the
    // original's circle. Returns the ids of everything created.
    ElementIds copyElements(const ElementIds& src, glm::vec2 offset);
    // How far `p` is from the arc ITSELF: from the rim where p lies within the
    // arc's sweep (counter-clockwise start -> end), otherwise from the nearer
    // end point. Picking used the whole circle's rim, so an arc could be hit
    // anywhere along the circle it was cut from (#183). A start point equal to
    // the end point reads as the full circle. Infinity if a point is missing.
    float distanceToArc(const SketchArc& arc, glm::vec2 p) const;
    int addRectangle(glm::vec2 corner1, glm::vec2 corner2); // returns first line id
    // A rectangle at any angle: `corners` in order round the edge. Held square by
    // perpendicular constraints and sized by width / height distances.
    int addRotatedRectangle(const glm::vec2 corners[4]);

    // Spline and polygon creation
    int addSpline(const std::vector<int>& controlPointIds);
    // Incremental spline drawing (the tool commits the spline at 2 points and
    // GROWS it per click, so each undo snapshot holds the spline-so-far and
    // undo shrinks it one point at a time instead of orphaning dots).
    bool appendSplineControlPoint(int splineId, int pointId);
    bool popSplineControlPoint(int splineId);   // false if <2 would remain
    int addPolygon(int centerPtId, double radius, int sides, double rotationRad = 0.0);
    // Polygons whose every edge line is in `lineIds` - the ones a Copy / pattern /
    // mirror of those lines carries WHOLE (a polygon is a record over its lines and
    // vertices; copying only the lines leaves plain lines behind). By value: the
    // caller adds to the sketch while walking them.
    std::vector<SketchPolygon> polygonsMadeOf(const std::set<int>& lineIds) const;
    // The line joining points `a` and `b` (either direction), or -1.
    int lineBetween(int a, int b) const;
    // Re-create each polygon of `src` over the copied geometry: `mapPoint` takes a
    // source point id to its copy (or -1), and the copy's edges are looked up among
    // the sketch's lines. A polygon whose points did not all come across, or whose
    // edges are missing, is skipped (its lines stay plain lines). Sides and radius
    // carry over, so the copy edits as a polygon exactly like the original.
    // Returns the new polygon ids.
    std::vector<int> copyPolygonRecords(const std::vector<SketchPolygon>& src,
                                        const std::function<int(int)>& mapPoint);

    // Element access
    const std::vector<SketchLine>& getLines() const;
    const std::vector<SketchCircle>& getCircles() const;
    const std::vector<SketchArc>& getArcs() const;
    const std::vector<SketchSpline>& getSplines() const;
    const std::vector<SketchPolygon>& getPolygons() const;

    // Sample the smooth interpolated curve of a spline as sketch-2D points
    // (the same B-spline buildWires() emits, so what you see is what
    // extrudes). Falls back to the raw control polyline if interpolation
    // fails. `segsPerSpan` segments between consecutive control points.
    //
    // `ctrlSampleIdx` / `ctrlIds`, when given, report where each control point
    // sits in the returned polyline (an index) and which sketch point it is.
    // One entry per control point actually used, closed splines getting a
    // final entry for the repeat of the first. Trim needs this to turn "cut at
    // sample 37.4" back into "keep control points 3..5".
    std::vector<glm::vec2> sampleSpline2D(const SketchSpline& sp,
                                          int segsPerSpan = 12,
                                          std::vector<int>* ctrlSampleIdx = nullptr,
                                          std::vector<int>* ctrlIds = nullptr) const;
    // The B-spline an edge is built on for a sampled spline (sketch-plane samples
    // in, world curve out). Stays on the samples; null when there is no curve.
    Handle(Geom_BSplineCurve) splineCurve(std::vector<glm::vec2> samples) const;
    // Interpolate a smooth curve through raw 2D positions (no sketch points
    // needed) - used for the live in-progress spline preview. Falls back to
    // the input polyline on failure. Uses Catmull-Rom unless `useC2` is true
    // or a Tangent/G2 end condition is active.
    static std::vector<glm::vec2> interpolate2D(
        const std::vector<glm::vec2>& ctrl, int segsPerSpan = 12,
        bool closed = false, std::vector<int>* spanStartIdx = nullptr,
        const SplineEndCondition& startCond = SplineEndCondition(),
        const SplineEndCondition& endCond = SplineEndCondition(),
        bool useC2 = false);
    // Fill `start`/`end` from the sketch's Tangent/G2 constraints on `sp`.
    void splineEndConditions(const SketchSpline& sp, SplineEndCondition& start,
                             SplineEndCondition& end) const;
    // Post-solver pass for Tangent/G2 constraints with a spline in entityA.
    void enforceSplineContacts();
    // Curvature comb samples along the spline (Catmull-Rom by default, or
    // exact C2 interpolant when `useC2` or end conditions are active).
    static std::vector<CurvatureCombSample> curvatureComb2D(
        const std::vector<glm::vec2>& ctrl, int samplesPerSpan = 16,
        bool closed = false,
        const SplineEndCondition& startCond = SplineEndCondition(),
        const SplineEndCondition& endCond = SplineEndCondition(),
        bool useC2 = false);
    std::vector<CurvatureCombSample> curvatureComb(
        const SketchSpline& sp, int samplesPerSpan = 16) const;

    // The point of `plane` NEAREST `near` whose sketch coordinates are both
    // multiples of `step` - i.e. a point of the snap lattice.
    //
    // Snapping rounds sketch (u,v), measured from the PLANE ORIGIN along the
    // plane's X/Y directions, so the lattice is only defined in that frame.
    // Rounding world XYZ and projecting onto the plane is a different (and
    // wrong) thing: the projection of a world lattice point lands at an
    // arbitrary fraction of a cell in-plane. Anything that has to agree with
    // where clicks land - above all the grid the viewport DRAWS - must round
    // here rather than roll its own.
    // `nearPt`, not `near` - <windef.h> defines `near` as an empty macro, which
    // silently erases the parameter on MSVC. See the definition in Sketch.cpp.
    static gp_Pnt latticeAnchor(const gp_Pln& plane, const gp_Pnt& nearPt,
                                double step);

    // Element removal
    void removeElement(int id);
    // Dissolve a polygon into the plain lines it was made of: the polygon
    // record goes, its edge lines, vertices and centre point stay. Lets Trim
    // cut one edge of a polygon like any other line. False if no such polygon.
    bool explodePolygon(int id);
    // Batch removal: resolves polygon ownership across the WHOLE `ids` list
    // against the sketch's pre-mutation state before deleting anything, so a
    // selection containing more than one piece of the same polygon (two
    // vertices, an edge plus a vertex, ...) can't have a later id lose its
    // owning-polygon protection because an earlier id in the same call
    // already cascaded that polygon away. Prefer this over a loop of
    // removeElement() calls for any caller processing a multi-id selection.
    void removeElements(const std::vector<int>& ids);
    // Remove points that no geometry references any more (e.g. a line's two
    // endpoints after the line itself is deleted), plus any constraint left
    // dangling by the removal. Returns the number of orphan points pruned.
    // Call after deleting elements; removeElement deliberately does NOT prune
    // (some callers remove a point by id directly).
    int pruneOrphanPoints();
    void clear();

    // Round (fillet) or bevel (chamfer) the corner at `pointId` where exactly two
    // straight lines meet and nothing else is attached - or a line and an arc, or
    // two arcs (#256). `size` is the fillet radius, or the chamfer's setback along
    // each side. Both sides are shortened to the tangent points (an arc keeps its
    // id and centre) and joined by an arc (or a straight chamfer line);
    // the corner point goes. A polygon's corner dissolves the polygon into its
    // plain lines first, like Trim does. Returns false - and changes nothing -
    // when the point is not such a corner, the lines are (nearly) collinear, or
    // `size` does not fit on the shorter line. `createdIds`, when given, receives
    // the new points and elements.
    bool roundCorner(int pointId, double size, bool chamfer,
                     std::vector<int>* createdIds = nullptr);
    // Same test without changing anything: is `pointId` a corner roundCorner could act on?
    bool isRoundableCorner(int pointId) const;

    // Delete the point `pointId` where exactly two straight lines meet (and nothing
    // else is attached) WITHOUT losing the line: both lines and the point go, and one
    // line runs between their far ends instead - the same line when the two were
    // collinear, a shortcut across when they were at an angle (#190). Returns false,
    // changing nothing, when the point is not such a join, when it belongs to a
    // polygon or a text outline (those keep their own delete rules), or when the far
    // ends are already joined by a line. `newLineId`, when given, receives the line.
    bool joinLinesAt(int pointId, int* newLineId = nullptr);

    // Join two points that sit at the same place: everything that used `dropId` (lines,
    // arcs, circles, splines, constraints) uses `keepId` instead, and `dropId` goes. A
    // contour whose corner was two separate points at one position is open to the
    // contour builder however closed it looks; dragging a point onto another used to
    // leave exactly that (#203). Refuses, changing nothing, when the two are the ends of
    // one line (it would collapse), when either belongs to a polygon, or when an id is
    // unknown. Constraints that tied the two to each other go with the merge, as do
    // lines it leaves doubled up.
    bool mergePointInto(int dropId, int keepId);
    // The drag form of the above: if `pointId` now sits on (within `tol`) another point,
    // join it into the nearest one. Returns the kept point's id, or -1 when nothing was
    // joined (no point there, or mergePointInto refused). Both ways a point can be moved by
    // hand - the select-drag and the move gizmo - end with this, so a corner let go on
    // another reads as one corner whichever way it was moved (#203, #213).
    int mergePointIfCoincident(int pointId, float tol = 1e-3f);

    // The user moved some points (a drag, the handles, a rotation): let the arcs on them go
    // along. movePoint() alone leaves an arc's centre and radius where they were, so it ends
    // beside its point and an outline that was closed is open (#309). `before` is the sketch
    // before the move, `moved` the points that were moved on purpose.
    //  - An end moved: the arc keeps its swept angle, or its radius when a dimension holds it.
    //  - Its centre belongs to other elements too: the arc stays, the end slides on it.
    //  - Only the centre moved: the ends stay, the centre keeps the same distance to both.
    void refitArcs(const Sketch& before, const std::set<int>& moved);

    // Give a circle a centre point of its own. Two circles drawn from one centre share that
    // point (drawing onto an existing point welds to it), so moving either moves both. When
    // the circle's centre is also used by other geometry, this makes a new point at the same
    // place, points the circle at it, and returns its id; otherwise it returns -1 and
    // changes nothing. `selectedCircles` are circles moving WITH this one, which do not count
    // as "other geometry" - a selection of concentric circles stays concentric.
    int detachCircleCenter(int circleId, const std::set<int>& selectedCircles = {});

    // CONSTRUCTION GEOMETRY: reference lines, circles, arcs and splines that
    // help you draw but are not part of the shape. The contract is that they
    // have NO effect on anything the sketch produces - regions, profile wires,
    // extrusions, SVG/DXF export - so a sketch with construction geometry
    // yields exactly what the same sketch without it would. They stay
    // selectable, snappable and dimensionable, and take part in the solver.
    //
    // That contract is kept in ONE place rather than a skip in every loop:
    // every builder (buildOpenWire, buildWires, buildProfileShape,
    // buildRegions) works from withoutConstruction() when there is any
    // construction geometry, so a builder added later cannot forget it.
    bool hasConstructionGeometry() const;
    bool isConstructionElement(int id) const;
    // Flip one element. A polygon's edge flips the whole polygon, because a
    // polygon has no valid state with one edge missing (see removeElement).
    // Returns false when `id` names no line/circle/arc/spline/polygon.
    bool setElementConstruction(int id, bool on);
    // The next id the sketch will hand out. Elements and points share one
    // counter, so everything a tool creates during one action has an id at or
    // above the value read before it ran.
    int nextElementId() const { return m_nextId; }
    // Mark every element whose id is >= firstId. How a tool in "draw as
    // construction" mode flags what it just made without each of the dozen
    // creation sites knowing about the mode.
    void setConstructionSince(int firstId, bool on);
    // A copy with every construction element - and every point only they use -
    // removed. For builders; it keeps ids, plane and source face.
    Sketch withoutConstruction() const;

    // Convert closed profiles to OCCT wires for extrusion
    std::vector<TopoDS_Wire> buildWires() const;

    // The LONGEST open chain of lines/arcs/splines as one wire, emitted as a
    // dense polyline (arcs and splines are sampled). buildWires() deliberately
    // prunes every non-cycle edge while hunting closed regions, so an open
    // silhouette curve yields nothing there - this walker does the opposite,
    // following degree-1 endpoints. Null wire when the sketch has no open
    // chain. Used for guided-loft rails; consumers resample by height/length,
    // so polyline fidelity is ample.
    //
    // `exact`: build real edges instead - straight lines, circular arcs and
    // B-spline fits through the spline control points, the same curves the
    // closed-region builder emits. A sweep needs this: along a path sampled into
    // dozens of tiny straight segments the pipe builder fails, and a smooth bend
    // should come out smooth.
    TopoDS_Wire buildOpenWire(bool exact = false) const;

    // Every non-construction curve of the sketch as an exact world-space edge
    // (lines, circles, arcs, splines) chained into open or closed wires.
    // Ported from NiCAD (2228d78).
    std::vector<TopoDS_Wire> buildCurveWires() const;

    // A single non-construction curve element (line, circle, arc, spline) as an
    // exact world-space wire. Null wire when `elementId` is missing/construction.
    TopoDS_Wire buildCurveWire(int elementId) const;

    // Nearest non-construction curve element id (line/circle/arc/spline) to
    // sketch-2D point `p` within `tolMm`, or -1 on miss.
    int pickCurve2D(const glm::vec2& p, float tolMm) const;

    // World-space anchor points and tangent direction for a single sketch curve
    // (used to build Construction Axis / Plane Normal vs 90 deg off).
    struct CurveFrame {
        bool valid = false;
        bool isStraight = false;
        gp_Pnt start{0, 0, 0};
        gp_Pnt mid{0, 0, 0};
        gp_Pnt end{0, 0, 0};
        gp_Dir tangent{1, 0, 0};
        gp_Dir sketchNormal{0, 0, 1};
    };
    CurveFrame curveFrame(int elementId) const;

    // Whole-profile shape for "extrude everything this sketch encloses":
    // closed wires grouped even-odd by containment depth - every
    // even-depth wire is an island outer, its directly-contained
    // odd-depth wires are holes. Returns a compound of faces (one per
    // island), or a null shape when no closed wires exist. This replaced
    // the old single-face "largest wire + everything else as holes"
    // construction, which fed OCCT inverted/disjoint holes on multi-shape
    // sketches (SVG imports, text) and extruded non-manifold garbage.
    TopoDS_Shape buildProfileShape() const;

    // A planar region of the sketch (one outer boundary + zero or more holes).
    // Built from the closed wires via 2D containment analysis.
    struct Region {
        TopoDS_Wire outerWire;
        std::vector<TopoDS_Wire> holeWires; // already reversed for Add()
        TopoDS_Face face;                   // planar face on the sketch plane
        glm::vec2 representativePoint;      // a point guaranteed inside the region (2D sketch space)
    };
    // Cached: region construction runs an OCCT general fuse + splitter,
    // far too heavy for the per-frame hover pick that calls it (a text
    // sketch carries hundreds of glyph edges). The cache revalidates via a
    // cheap geometry hash, so the dozens of mutators don't each need to
    // remember an invalidate call.
    std::vector<Region> buildRegions() const;

    // The region containing sketch-plane point `anchor`, or -1. This is a region's
    // identity that survives renumbering: region INDICES change whenever the
    // build changes (a fuzzier tolerance turned 199 regions into 5 on one part),
    // but a region's representativePoint stays inside it. Ops that persist a
    // region store the point next to the index and resolve through this first.
    int regionAtAnchor(const std::vector<Region>& regions, glm::vec2 anchor) const;

    // Indices into `regions` (this sketch's buildRegions()) of the regions the
    // user actually DREW: those inside at least one of the sketch's own closed
    // loops. A sketch started on a body face also carries the leftover of that
    // host face (everything outside the drawn shapes) as a selectable region -
    // handy for a deliberate click, wrong for "act on the whole sketch", which
    // would otherwise take the entire face along with the drawn circle.
    std::vector<int> drawnRegions(const std::vector<Region>& regions) const;

    // Points spread over the inside of every DRAWN region (sketch-plane 2D, up to
    // `perRegion` each; see drawnRegions). An op that records them when it is made
    // can later tell a contour drawn AFTERWARDS - one holding none of them - from
    // the ones that were already there. Empty past `maxRegions` regions (a
    // text / SVG import), where per-region bookkeeping is not worth it.
    std::vector<glm::vec2> drawnRegionSamples(const std::vector<Region>& regions,
                                              int perRegion = 12,
                                              size_t maxRegions = 80) const;
    // Indices of the DRAWN regions holding none of `known` - the contours added
    // since `known` was taken.
    std::vector<int> regionsMissingFrom(const std::vector<Region>& regions,
                                        const std::vector<glm::vec2>& known) const;

    // --- Element provenance ("derived from") -----------------------------
    // Multiply, Mirror and friends write COPIES into the sketch. A feature built
    // from one contour (Subtract on a 10 mm circle) should follow its copies, but
    // not a circle drawn separately - and nothing in the geometry says which is
    // which. So every copy remembers the element it came from.
    //
    // Stored FLATTENED: setElementOrigin(copy, src) records elementRoot(src), so a
    // copy of a copy points at the original directly and stays correct after an
    // intermediate copy (or the original itself) is deleted. Ids are never
    // reused, so a root id that no longer names an element is still a valid key.
    void setElementOrigin(int newId, int srcId);
    // The element `id` was ultimately copied from; `id` itself when it is original.
    int elementRoot(int id) const;
    const std::map<int, int>& getElementOrigins() const { return m_origin; }
    void addRawOrigin(int id, int root) { m_origin[id] = root; }   // ProjectIO

    // The "signature" of a contour: the sorted, de-duplicated ROOT ids of every
    // non-construction sketch element that bounds `face` (outer wire and holes).
    // Two contours with equal, non-empty signatures are copies of each other.
    // Matches by sampling each boundary edge against the sketch's curves, since a
    // region comes out of a general fuse and carries no element ids. Edges that
    // match no element (a host face's own outline) are ignored; empty when none do.
    std::vector<int> faceRootSignature(const TopoDS_Face& face) const;
    // The same with the ids of the elements themselves, so copies differ.
    std::vector<int> faceElements(const TopoDS_Face& face) const;

    // True when buildRegions() would be a cache HIT (valid cache + current
    // geometry hash). Lets the per-frame hover pick skip sketches whose
    // regions would need the heavy OCCT fuse - a freshly-unhidden complex
    // sketch otherwise turns the first hover into a seconds-long stall.
    bool regionsCached() const;
    // True when building this sketch's regions is known to be slow: one spline
    // with a long control polygon (a traced outline) makes OCCT's general fuse
    // take minutes (179 s measured on a 449-point trace). Implicit UI actions -
    // a click-pick, a box-select - must not trigger that build on a cold cache;
    // they fall back to whole-sketch selection instead.
    bool regionBuildIsHeavy() const;

    // --- Off-thread region builds (SketchRegionWorker, #130) ---------------
    // The cache key: buildRegions() is a hit while this is unchanged.
    uint64_t regionKey() const { return geometryHash(); }
    // The uncached build, for a worker running on a PRIVATE copy of this
    // sketch (its host face deep-copied). Polls `range` for a user break, so
    // a superseded build stops early; a broken-off result is meaningless and
    // must be thrown away.
    std::vector<Region> buildRegionsCancellable(const Message_ProgressRange& range) const {
        return buildRegionsUncached(range);
    }
    // Main thread. Install a build's result as the cache, if `key` still
    // matches the current geometry. Returns whether it was installed.
    bool adoptRegions(uint64_t key, std::vector<Region> regions) const;

    // --- Cosmetic region fills (Fill tool) ---------------------------------
    // A fill marks a closed region as solid for DISPLAY and SVG EXPORT only
    // (laser engraving artwork). Nothing in modeling reads it: Extrude,
    // Push/Pull and the sketch-edit cascade see exactly the same sketch with
    // or without fills, and the region cache key ignores them.
    //
    // Stored as anchor points, not region indices - the same identity
    // regionAtAnchor gives persisted region ops, since indices renumber
    // whenever the region build changes. An anchor that no longer lands in
    // any region (its loop was deleted) simply fills nothing.
    const std::vector<glm::vec2>& getFillAnchors() const { return m_fillAnchors; }
    void addRawFillAnchor(glm::vec2 p) { m_fillAnchors.push_back(p); } // ProjectIO
    bool hasFills() const { return !m_fillAnchors.empty(); }
    // Fill region `regionIndex` of `regions` (this sketch's buildRegions()),
    // or unfill it if already filled. Returns the region's new state.
    bool toggleFill(const std::vector<Region>& regions, int regionIndex);
    // Indices into `regions` that are filled, ascending, without duplicates.
    std::vector<int> filledRegions(const std::vector<Region>& regions) const;
    // filledRegions(buildRegions()), memoised on the region key and the
    // anchors: resolving an anchor densifies every candidate region's wires,
    // too slow to repeat per frame on a text sketch. Call only when
    // regionsCached() - it never starts a region build.
    std::vector<int> filledRegionsCached() const;
    // A region's boundary as closed sketch-2D polylines (outer first, then
    // each hole; the closing point is not repeated). Straight edges stay one
    // segment; curves are sampled finely enough for a laser to engrave
    // (chord error well under 0.01 mm at ordinary sizes).
    std::vector<std::vector<glm::vec2>> regionLoops2D(const Region& region) const;

    // 2D point-in-region test (sketch-space coordinates)
    bool isPointInRegion(const Region& region, glm::vec2 p) const;

    // As isPointInRegion, but also returns true when p lies within `tol` of the
    // region's boundary. Used so clicks just on/near the lines still select the
    // region, widening the otherwise pixel-thin boundary catch area.
    bool isPointInOrNearRegion(const Region& region, glm::vec2 p, float tol) const;

    // Originating face / body - set when the sketch was started on a planar face.
    // -1 means the sketch is on a freestanding plane (e.g. world XY).
    void setSourceBody(int bodyId) { m_sourceBodyId = bodyId; }
    int getSourceBody() const { return m_sourceBodyId; }

    // Parametric link state. When true, this sketch no longer drives the body
    // it created - set when the user moves the sketch (or its body) on its own
    // in 3D, deliberately breaking them out of unison. The sketch-edit cascade
    // skips detached sketches, so editing one won't retro-modify the body.
    // Cleared when the sketch and body are moved together (re-linked).
    void setDetachedFromBody(bool d) { m_detached = d; }
    bool isDetachedFromBody() const { return m_detached; }
    void setSourceFace(const TopoDS_Face& face) { m_sourceFace = face; m_centroid3dValid = false; }
    const TopoDS_Face& getSourceFace() const { return m_sourceFace; }

    // Area centroid of the host face's outer wire, projected into sketch-plane
    // 2D. Returns false if there is no source face. Computed once and cached.
    bool getSourceFaceCentroid(glm::vec2& out) const;

    // The host body's TRUE centre in sketch-plane 2D (e.g. the Thread step's
    // axis piercing the plane). NOT serialized - recomputed on every sketch
    // entry (new AND re-edit) by the app. While set, it outranks and
    // SUPPRESSES the area-centroid snap: on a threaded cap the centroid sits
    // just off-axis, and with both live the snap flip-flopped between them.
    void setCenterPoint(glm::vec2 c) { m_centerPoint = c; m_hasCenterPoint = true; }
    void clearCenterPoint() { m_hasCenterPoint = false; }
    bool getCenterPoint(glm::vec2& out) const {
        if (!m_hasCenterPoint) return false;
        out = m_centerPoint;
        return true;
    }

    // Reference geometry pulled from the source face on sketch entry - the
    // face's corner vertices, edge endpoints, edge midpoints, and straight
    // edges (start/end pairs) projected into sketch-plane 2D. The inference
    // snap reads these so the cursor can land on a 3D face's corners/edges
    // even when there are no equivalent sketch elements yet.
    struct FaceReference {
        std::vector<glm::vec2> points;
        std::vector<std::pair<glm::vec2, glm::vec2>> lines;
        // In-plane circular / arc edges (hole rims, fillet arcs) from the host
        // face or any coaxial in-plane neighbour edge. Stored as true circles so
        // the snap engine can land continuously on the perimeter rather than on
        // a handful of sampled points. A full circle has sweep == 2*PI; an arc's
        // live span is [startAngle, startAngle + sweep] measured CCW in the
        // sketch-plane 2D frame.
        struct Circle {
            glm::vec2 center;
            float radius;
            float startAngle;
            float sweep;
        };
        std::vector<Circle> circles;
        // In-plane free-form curves (another sketch's splines, a body's B-spline
        // edges). `control` are the points a copied spline is built through;
        // `poly` is a dense polyline of the same curve for picking / hover.
        struct Spline {
            std::vector<glm::vec2> control;
            std::vector<glm::vec2> poly;
        };
        std::vector<Spline> splines;
    };
    void setFaceReferences(FaceReference refs) { m_faceRefs = std::move(refs); }
    const FaceReference& getFaceReferences() const { return m_faceRefs; }

    // Sketch state
    std::string getName() const { return m_name; }
    void setName(const std::string& name) { m_name = name; }

    int elementCount() const;
    int pointCount() const;

    // World-space axis-aligned bounds of all sketch geometry (points expanded
    // by circle radii). Returns false when the sketch has no points, leaving
    // out* untouched. Used to frame an in-progress sketch - it lives outside
    // the Document, so the usual body-bbox path can't see it.
    bool getWorldBounds(glm::vec3& outMin, glm::vec3& outMax) const;

    // --- Serialization helpers (used by ProjectIO) ---
    // Append elements directly, preserving their stored ids and construction
    // flags, so a sketch can be reloaded exactly as it was saved.
    void addRawPoint(const SketchPoint& p)     { m_points.push_back(p); }
    void addRawLine(const SketchLine& l)       { m_lines.push_back(l); }
    void addRawCircle(const SketchCircle& c)   { m_circles.push_back(c); }
    void addRawArc(const SketchArc& a)         { m_arcs.push_back(a); }
    void addRawSpline(const SketchSpline& s)   { m_splines.push_back(s); }
    void addRawPolygon(const SketchPolygon& p) { m_polygons.push_back(p); }
    void setNextId(int n) { m_nextId = n; }
    int  getNextId() const { return m_nextId; }

    // Mutators used by the constraint solver to apply Radius constraints
    // (the radius lives in the circle / arc struct, not in a point, so the
    // generic movePoint path can't update it).
    void setCircleRadius(int circleId, double r);
    void setArcRadius(int arcId, double r);

    // --- Post-draw size edits (Properties panel) ---------------------------
    // Resize a line to `newLength`, growing/shrinking symmetrically about its
    // midpoint along its current direction. Both endpoints move, so any element
    // sharing those points (chained lines, rectangle corners, arc ends) rides
    // along - that's the "anchored to the ends" behaviour. Arcs whose endpoint
    // moves are repaired to preserve their swept angle (see below).
    void setLineLength(int lineId, double newLength);

    // Resize an arc to `newRadius` keeping its centre fixed and its endpoints'
    // angles fixed (endpoints slide radially). The swept angle is preserved and
    // the endpoints stay exactly on the circle, so shared lines follow cleanly.
    void resizeArc(int arcId, double newRadius);


    // Set an arc's swept angle (radians, CCW from start) keeping centre, radius
    // and start point fixed; the end point moves to the new angle.
    void setArcSweep(int arcId, double sweepRad);

    // Set the straight-line distance between an arc's two endpoints (its chord)
    // keeping the SWEEP ANGLE fixed - i.e. the same arc shape, just scaled. Both
    // endpoints slide radially about the (fixed) centre; the radius adjusts to
    // hit the requested chord. (Equivalent to a Radius edit, parameterised by
    // endpoint distance instead of curvature.)
    void setArcChord(int arcId, double chordLen);

    // Axis-aligned rectangle described by four lines sharing four corner points.
    struct RectInfo {
        glm::vec2 center{0.0f};
        double width = 0.0;     // x-extent
        double height = 0.0;    // y-extent
        int cornerPts[4] = {-1, -1, -1, -1};
        int lineIds[4]   = {-1, -1, -1, -1};
    };
    // If `lineId` is one side of an axis-aligned rectangle (a closed 4-cycle of
    // axis-aligned lines over 4 shared points), fill `out` and return true.
    // Returns false for any non-rectangular / rotated / ambiguous arrangement,
    // so callers fall back to plain line editing.
    bool findAxisAlignedRect(int lineId, RectInfo& out) const;
    // Resize that rectangle to width × height, holding its centre fixed.
    void setRectangleSize(int lineId, double width, double height);

    // Rotate a set of points about `center`, each from its recorded `originals`
    // position, by `rad`. Built for the Rotate gizmo, which re-applies it every
    // frame (and again from the typed angle), so it always starts from
    // `baseConstraints` - the constraints as they stood before the rotation
    // began - rather than from whatever the previous call left behind.
    //
    // The constraints that pin a shape to the sketch axes cannot survive a
    // rotation: a rectangle made of Horizontal/Vertical sides was flattened by
    // the solver the moment the gizmo turned it, because every quarter-turn
    // asked a side to be horizontal and vertical at once. For sides that are
    // rotated whole (both ends in the set):
    //   - a quarter turn swaps Horizontal <-> Vertical;
    //   - any other angle swaps them for the relationships they implied
    //     (sides parallel to each other, the two directions square), which
    //     hold at every angle;
    //   - a Fixed point that is rotated is re-pinned where it lands, and a
    //     Distance between two rotated points turns its remembered direction.
    void rotatePointsAbout(const std::vector<std::pair<int, glm::vec2>>& originals,
                           glm::vec2 center, double rad,
                           const std::vector<Constraint>& baseConstraints);

    // --- Constraints (entirely opt-in; only user-applied constraints land here) ---
    // The solver reads from and writes back to this vector. Constraints persist
    // with the sketch so multiple sketches don't share solver state and project
    // files can round-trip them.
    int addConstraint(const Constraint& c);
    void removeConstraint(int id);
    const std::vector<Constraint>& getConstraints() const { return m_constraints; }
    std::vector<Constraint>& getMutableConstraints() { return m_constraints; }
    // Serialization helper: append a constraint preserving its id (used by ProjectIO).
    void addRawConstraint(const Constraint& c) { m_constraints.push_back(c); }
    void setNextConstraintId(int n) { m_nextConstraintId = n; }
    int  getNextConstraintId() const { return m_nextConstraintId; }

private:
    // fitspline end-derivative rows in world coordinates for exact B-spline edges.
    std::vector<fitspline::Constraint> worldSplineEndConditions(
        const SketchSpline& sp, const std::vector<glm::dvec3>& pts3) const;

    // Move a point that may be an arc endpoint, then recompute each affected
    // arc's centre+radius so the arc keeps its original swept angle with the
    // (unmoved) opposite endpoint. Used by the size-edit mutators above so
    // stretching a line/rectangle that shares a point with an arc bends the arc
    // sensibly instead of leaving its endpoint off the circle.
    void moveEndpointPreservingArcs(int pointId, glm::vec2 newPos);
    // roundCorner for a corner where one side or both are arcs (#256).
    bool roundCurvedCorner(int pointId, double size, bool chamfer, std::vector<int>* createdIds);

    int m_nextId = 1;
    std::string m_name = "Sketch";
    gp_Pln m_plane;
    int m_sourceBodyId = -1;
    bool m_detached = false;   // link to driven body deliberately broken
    TopoDS_Face m_sourceFace;
    glm::vec2 m_centerPoint{0.0f};      // host body's true centre (2D); see
    bool m_hasCenterPoint = false;      // setCenterPoint - session-only

    std::vector<SketchPoint> m_points;
    std::vector<SketchLine> m_lines;
    std::vector<SketchCircle> m_circles;
    std::vector<SketchArc> m_arcs;
    std::vector<SketchSpline> m_splines;
    std::vector<SketchPolygon> m_polygons;
    std::vector<Constraint> m_constraints;
    int m_nextConstraintId = 1;
    std::vector<glm::vec2> m_fillAnchors; // see getFillAnchors
    std::map<int, int> m_origin;          // element id -> root element id (see setElementOrigin)
    FaceReference m_faceRefs;

    // Cached in 3D, deliberately. The centroid belongs to the FACE, so its
    // world position is fixed until the face itself is replaced; only its
    // sketch-2D coordinates depend on the plane. Caching the 2D value meant a
    // plane change silently invalidated it - and setPlane is exactly what
    // moving a sketch does, so the centre marker (and the snap that follows it)
    // stayed behind by the distance moved. Projecting on read is two dot
    // products; recomputing the centroid is a BRepGProp pass over the face.
    mutable bool m_centroid3dValid = false;
    mutable gp_Pnt m_centroid3d;

    // buildRegions cache (see the public declaration for rationale).
    mutable std::vector<Region> m_regionCache;
    mutable uint64_t m_regionHash = 0;
    mutable bool m_regionCacheValid = false;
    // filledRegionsCached() memo.
    mutable std::vector<int> m_filledIdxCache;
    mutable uint64_t m_filledIdxKey = 0;
    mutable bool m_filledIdxValid = false;
    uint64_t geometryHash() const;
    std::vector<Region> buildRegionsUncached(const Message_ProgressRange& range) const;

    int nextId() { return m_nextId++; }
    SketchPoint* findPoint(int id);
    gp_Pnt sketchToWorld(glm::vec2 pt2d) const;
};


// Drafting convention splits the two: an arc is called out by RADIUS ("R 10"),
// a full circle by DIAMETER ("O 20"), while Constraint::value stores a radius
// for both. The label, the edit-popup seed and the commit must all agree on
// which convention applies. This was a file-static in Application_Viewport.cpp,
// so the fourth site that needed it - applyPendingDimension, in another
// translation unit - could not call it, open-coded the scan, and missed the
// unit conversion with it. Shared so that cannot recur.
bool constraintIsArcRadius(const Sketch& sk, const Constraint& c);

// Turns a sampled point sequence (SVG bezier flattening, a raster-traced
// mesh-shadow boundary - any dense polyline in the sketch's own 2D plane
// coords) into native sketch geometry instead of one SketchLine per sample:
// a closed loop that fits a circle becomes a SketchCircle; otherwise the
// loop is split at sharp corners (turn angle > ~30 deg) so real straight
// edges stay straight, and each run is Douglas-Peucker simplified into a
// single SketchLine (2 points left) or a SketchSpline threaded through the
// kept samples (a centripetal Catmull-Rom, so adjacent runs join exactly,
// unlike a fitted arc that doesn't pass through the sampled endpoints).
// Anything jagged or oversized falls back to the original dense polyline as
// plain (fromText) lines - the worst case is the old one-line-per-sample
// behaviour. Shared by SvgImport and mesh-trace's Shadow outline insertion,
// which both start from "loop of sampled points" and want the same result.
// Returns true if anything was placed.
bool recoverSketchLoop(Sketch* sk, const std::vector<glm::vec2>& points, bool closed);

} // namespace materializr
