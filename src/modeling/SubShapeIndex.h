#pragma once
#include <TopoDS_Shape.hxx>
#include <TopoDS_Edge.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <string>
#include <vector>

// Persistent sub-shape identity for the save framework (Tier 2b).
//
// OCCT TopoDS handles (the edges a fillet blends, the faces a shell opens)
// don't survive save/load - but BREP write/read round-trips a shape's
// topology byte-identically, so a sub-shape's 1-based position in
// TopExp::MapShapes(shape, type) is stable across sessions FOR THE SAME
// SHAPE. Ops therefore serialise their sub-shape references as indices into
// their step's INPUT shape and re-resolve them on reload against the very
// same shape restored from the file.
//
// The indices are only meaningful against that exact shape: if an upstream
// edit regenerates the input body, resolution fails (or the downstream
// recompute fails) - the documented downstream-edit limitation.
namespace SubShapeIndex {

// 1-based index of `sub` within `shape`'s canonical map of `type` sub-shapes;
// 0 if `sub` isn't part of `shape`.
int indexOf(const TopoDS_Shape& shape, const TopoDS_Shape& sub,
            TopAbs_ShapeEnum type);

// Resolve a 1-based index back to the sub-shape; null shape if out of range.
TopoDS_Shape at(const TopoDS_Shape& shape, int index, TopAbs_ShapeEnum type);

// Comma-joined indices for a list of sub-shapes ("3,17,42"). Sub-shapes that
// don't belong to `shape` are skipped.
std::string serialize(const TopoDS_Shape& shape,
                      const std::vector<TopoDS_Shape>& subs,
                      TopAbs_ShapeEnum type);

// Ordered, orientation-carrying key for a selection: "3F,17R". Unlike
// serialize(), this returns FALSE (clearing `out`) when any sub-shape fails to
// resolve, because a key is a claim about the WHOLE selection: serialize()
// skips strays, so [live, stale] serialises identically to [live], and a cache
// keyed on that would reuse a result computed for a different selection.
// Orientation is encoded because the index map compares with IsSame, which
// ignores it, while an operation reading a face normal does not. All four
// orientations get distinct characters: folding INTERNAL and EXTERNAL into
// FORWARD would let two different selections key identically.
bool orientedKey(const TopoDS_Shape& shape, const std::vector<TopoDS_Shape>& subs,
                 TopAbs_ShapeEnum type, std::string& out);

// Parse "3,17,42" back into indices. Returns empty on malformed input.
std::vector<int> parse(const std::string& csv);

// Resolve a parsed index list against `shape`. Returns false (and clears
// `out`) if ANY index fails to resolve - partial resolution would silently
// operate on the wrong geometry.
bool resolveAll(const TopoDS_Shape& shape, const std::vector<int>& indices,
                TopAbs_ShapeEnum type, std::vector<TopoDS_Shape>& out);

// Geometric re-binding: when an upstream edit regenerates a body, stored
// TopoDS_Edge handles no longer exist in the new shape (fresh TShapes), even
// though the model edge is conceptually still there - possibly trimmed
// differently (e.g. a box edge shortened by a re-filleted neighbour). For
// each edge not present in `shape`, find its successor by underlying carrier
// geometry: same line (direction + point-on-line) or same circle (centre,
// axis, radius), tie-broken by nearest midpoint. Edges already in `shape`
// pass through unchanged. Returns false (leaving `edges` untouched) if ANY
// edge can't be re-bound - e.g. the edge was genuinely consumed.
bool rebindEdges(const TopoDS_Shape& shape, std::vector<TopoDS_Edge>& edges);

// `now` is `was` built again after an earlier step changed. When the change was
// one of SIZE, both have the same faces, edges and vertices, joined the same way
// and facing the same way, and sub-shape 5 of one is sub-shape 5 of the other.
// Finds the counterparts of `subs` (sub-shapes of `was`) that way. Returns false
// (clearing `out`) if the structure is not the same, so never a guess: a new
// hole, a side that disappeared or a body turned by more than some 18 degrees
// is left to the names and the geometry.
bool sameStructure(const TopoDS_Shape& was, const TopoDS_Shape& now);
bool counterparts(const TopoDS_Shape& was, const TopoDS_Shape& now,
                  const std::vector<TopoDS_Shape>& subs, TopAbs_ShapeEnum type,
                  std::vector<TopoDS_Shape>& out);

// For a step that keeps faces without names: bring `faces` (faces of `was`) to
// `now`. A face still in `now` stays; else its counterpart; else the nearest face
// in the same plane. Returns false (leaving `faces` untouched) if one is gone.
bool rebindFaces(const TopoDS_Shape& was, const TopoDS_Shape& now,
                 std::vector<TopoDS_Shape>& faces);

} // namespace SubShapeIndex
