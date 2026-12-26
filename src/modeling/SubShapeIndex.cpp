#include "SubShapeIndex.h"
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <BRep_Tool.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Lin.hxx>
#include <gp_Circ.hxx>
#include <cmath>
#include <cstdlib>

namespace SubShapeIndex {

int indexOf(const TopoDS_Shape& shape, const TopoDS_Shape& sub,
            TopAbs_ShapeEnum type) {
    if (shape.IsNull() || sub.IsNull()) return 0;
    try {
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(shape, type, map);
        return map.FindIndex(sub); // 0 when absent
    } catch (...) {
        return 0;
    }
}

TopoDS_Shape at(const TopoDS_Shape& shape, int index, TopAbs_ShapeEnum type) {
    if (shape.IsNull() || index <= 0) return {};
    try {
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(shape, type, map);
        if (index > map.Extent()) return {};
        return map.FindKey(index);
    } catch (...) {
        return {};
    }
}

std::string serialize(const TopoDS_Shape& shape,
                      const std::vector<TopoDS_Shape>& subs,
                      TopAbs_ShapeEnum type) {
    std::string out;
    if (shape.IsNull()) return out;
    try {
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(shape, type, map);
        for (const auto& s : subs) {
            int idx = map.FindIndex(s);
            if (idx <= 0) continue;
            if (!out.empty()) out += ',';
            out += std::to_string(idx);
        }
    } catch (...) {}
    return out;
}

bool orientedKey(const TopoDS_Shape& shape, const std::vector<TopoDS_Shape>& subs,
                 TopAbs_ShapeEnum type, std::string& out) {
    out.clear();
    if (shape.IsNull() || subs.empty()) return false;
    try {
        // Built once for the whole selection; FindIndex per face would rebuild
        // this map on every call.
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(shape, type, map);
        std::string acc;
        for (const auto& sub : subs) {
            if (sub.IsNull()) return false;
            const int idx = map.FindIndex(sub);
            if (idx <= 0) return false;   // the whole key is void, not shorter
            if (!acc.empty()) acc += ',';
            acc += std::to_string(idx);
            // All four, not just REVERSED: collapsing INTERNAL and EXTERNAL
            // into FORWARD would let two genuinely different selections key
            // the same, which is the whole thing this encoding exists to stop.
            switch (sub.Orientation()) {
                case TopAbs_FORWARD:  acc += 'F'; break;
                case TopAbs_REVERSED: acc += 'R'; break;
                case TopAbs_INTERNAL: acc += 'I'; break;
                case TopAbs_EXTERNAL: acc += 'E'; break;
                default: return false;   // unknown: void the whole key
            }
        }
        out = std::move(acc);
        return true;
    } catch (...) {
        out.clear();
        return false;
    }
}

std::vector<int> parse(const std::string& csv) {
    std::vector<int> out;
    size_t pos = 0;
    while (pos < csv.size()) {
        size_t end = csv.find(',', pos);
        if (end == std::string::npos) end = csv.size();
        int v = std::atoi(csv.substr(pos, end - pos).c_str());
        if (v > 0) out.push_back(v);
        pos = end + 1;
    }
    return out;
}

bool resolveAll(const TopoDS_Shape& shape, const std::vector<int>& indices,
                TopAbs_ShapeEnum type, std::vector<TopoDS_Shape>& out) {
    out.clear();
    if (shape.IsNull() || indices.empty()) return false;
    try {
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(shape, type, map);
        for (int idx : indices) {
            if (idx <= 0 || idx > map.Extent()) { out.clear(); return false; }
            out.push_back(map.FindKey(idx));
        }
        return true;
    } catch (...) {
        out.clear();
        return false;
    }
}

namespace {

bool edgeMidpoint(const TopoDS_Edge& e, gp_Pnt& out) {
    try {
        BRepAdaptor_Curve c(e);
        out = c.Value((c.FirstParameter() + c.LastParameter()) * 0.5);
        return true;
    } catch (...) { return false; }
}

// Find the edge in `map` that lies on the same carrier geometry as `oldEdge`.
// Returns a null edge when no candidate matches.
TopoDS_Edge rebindOne(const TopTools_IndexedMapOfShape& map,
                      const TopoDS_Edge& oldEdge) {
    constexpr double kDistTol = 1e-3;   // mm
    constexpr double kDirTol  = 0.9999; // |dot| ≈ within 0.8°

    BRepAdaptor_Curve oldC;
    try { oldC.Initialize(oldEdge); } catch (...) { return {}; }
    gp_Pnt oldMid;
    if (!edgeMidpoint(oldEdge, oldMid)) return {};

    TopoDS_Edge best;
    double bestMidDist = 1e100;
    for (int i = 1; i <= map.Extent(); ++i) {
        const TopoDS_Edge& cand = TopoDS::Edge(map.FindKey(i));
        try {
            BRepAdaptor_Curve c(cand);
            if (c.GetType() != oldC.GetType()) continue;
            bool carrierMatch = false;
            if (oldC.GetType() == GeomAbs_Line) {
                gp_Lin l0 = oldC.Line(), l1 = c.Line();
                carrierMatch =
                    std::abs(l0.Direction().Dot(l1.Direction())) > kDirTol &&
                    l1.Distance(l0.Location()) < kDistTol;
            } else if (oldC.GetType() == GeomAbs_Circle) {
                gp_Circ c0 = oldC.Circle(), c1 = c.Circle();
                carrierMatch =
                    c0.Location().Distance(c1.Location()) < kDistTol &&
                    std::abs(c0.Axis().Direction().Dot(c1.Axis().Direction())) > kDirTol &&
                    std::abs(c0.Radius() - c1.Radius()) < kDistTol;
            } else {
                // Free-form curves: midpoint proximity only, and tight - a
                // wrong match here would silently blend the wrong edge.
                // (A relaxed unique-winner pass below rescues fragmented /
                // merged curves whose midpoint shifted, #54.)
                gp_Pnt mid;
                carrierMatch = edgeMidpoint(cand, mid) &&
                               mid.Distance(oldMid) < kDistTol;
            }
            if (!carrierMatch) continue;
            gp_Pnt mid;
            if (!edgeMidpoint(cand, mid)) continue;
            double d = mid.Distance(oldMid);
            if (d < bestMidDist) { bestMidDist = d; best = cand; }
        } catch (...) { continue; }
    }
    if (!best.IsNull()) return best;

    // Relaxed second chance (#54): a fragmented or merged curved edge keeps
    // its carrier but shifts its midpoint past the strict tolerance. Accept a
    // same-curve-type candidate within 2 mm ONLY when it wins unambiguously
    // (runner-up at least twice as far) - never a coin-flip re-bind.
    TopoDS_Edge loose;
    double d1 = 1e100, d2 = 1e100;
    for (int i = 1; i <= map.Extent(); ++i) {
        const TopoDS_Edge& cand = TopoDS::Edge(map.FindKey(i));
        try {
            BRepAdaptor_Curve c(cand);
            if (c.GetType() != oldC.GetType()) continue;
            gp_Pnt mid;
            if (!edgeMidpoint(cand, mid)) continue;
            double d = mid.Distance(oldMid);
            if (d < d1) { d2 = d1; d1 = d; loose = cand; }
            else if (d < d2) { d2 = d; }
        } catch (...) { continue; }
    }
    if (!loose.IsNull() && d1 < 2.0 && d2 > d1 * 2.0) return loose;
    return {};
}

} // namespace

bool rebindEdges(const TopoDS_Shape& shape, std::vector<TopoDS_Edge>& edges) {
    if (shape.IsNull() || edges.empty()) return false;
    try {
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(shape, TopAbs_EDGE, map);

        std::vector<TopoDS_Edge> rebound;
        rebound.reserve(edges.size());
        for (const auto& e : edges) {
            if (map.Contains(e)) {          // still a live sub-shape - keep
                rebound.push_back(e);
                continue;
            }
            TopoDS_Edge r = rebindOne(map, e);
            if (r.IsNull()) return false;   // genuinely gone - caller decides
            rebound.push_back(r);
        }
        edges = std::move(rebound);
        return true;
    } catch (...) {
        return false;
    }
}

namespace {

// The way a face looks: a plane's normal out of the body, or the axis of a round
// one. False for the others, which have no single direction.
bool faceDirection(const TopoDS_Face& f, gp_Dir& d, bool& signedDir) {
    BRepAdaptor_Surface s(f, Standard_False);
    switch (s.GetType()) {
        case GeomAbs_Plane:
            d = s.Plane().Axis().Direction();
            if (!s.Plane().Direct()) d.Reverse();
            if (f.Orientation() == TopAbs_REVERSED) d.Reverse();
            signedDir = true;
            return true;
        case GeomAbs_Cylinder: d = s.Cylinder().Axis().Direction(); break;
        case GeomAbs_Cone:     d = s.Cone().Axis().Direction(); break;
        case GeomAbs_Torus:    d = s.Torus().Axis().Direction(); break;
        default: return false;
    }
    signedDir = false;
    return true;
}

bool sameWay(const TopoDS_Face& a, const TopoDS_Face& b) {
    constexpr double kDot = 0.95;   // some 18 degrees: a draft or a turned body
    gp_Dir da, db;
    bool sa = false, sb = false;
    const bool ha = faceDirection(a, da, sa), hb = faceDirection(b, db, sb);
    if (ha != hb) return false;
    if (!ha) return true;
    const double dot = da.Dot(db);
    return (sa ? dot : std::abs(dot)) > kDot;
}

// Same faces and edges, joined the same way and facing the same way.
bool structureMatches(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    TopTools_IndexedMapOfShape va, vb, ea, eb, fa, fb;
    TopExp::MapShapes(a, TopAbs_FACE, fa);
    TopExp::MapShapes(b, TopAbs_FACE, fb);
    if (fa.IsEmpty() || fa.Extent() != fb.Extent()) return false;
    TopExp::MapShapes(a, TopAbs_EDGE, ea);
    TopExp::MapShapes(b, TopAbs_EDGE, eb);
    if (ea.Extent() != eb.Extent()) return false;
    TopExp::MapShapes(a, TopAbs_VERTEX, va);
    TopExp::MapShapes(b, TopAbs_VERTEX, vb);
    if (va.Extent() != vb.Extent()) return false;

    // The members of two parents, one by one, by their place in the whole.
    auto sameParts = [](const TopoDS_Shape& x, const TopoDS_Shape& y, TopAbs_ShapeEnum t,
                        const TopTools_IndexedMapOfShape& mx,
                        const TopTools_IndexedMapOfShape& my) {
        TopExp_Explorer ex(x, t), ey(y, t);
        for (; ex.More() && ey.More(); ex.Next(), ey.Next())
            if (mx.FindIndex(ex.Current()) != my.FindIndex(ey.Current())) return false;
        return !ex.More() && !ey.More();
    };
    for (int i = 1; i <= ea.Extent(); ++i) {
        if (!sameParts(ea(i), eb(i), TopAbs_VERTEX, va, vb)) return false;
        const bool ga = BRep_Tool::Degenerated(TopoDS::Edge(ea(i)));
        if (ga != BRep_Tool::Degenerated(TopoDS::Edge(eb(i)))) return false;
        if (!ga && BRepAdaptor_Curve(TopoDS::Edge(ea(i))).GetType() !=
                   BRepAdaptor_Curve(TopoDS::Edge(eb(i))).GetType())
            return false;
    }
    for (int i = 1; i <= fa.Extent(); ++i) {
        const TopoDS_Face &x = TopoDS::Face(fa(i)), &y = TopoDS::Face(fb(i));
        if (BRepAdaptor_Surface(x, Standard_False).GetType() !=
            BRepAdaptor_Surface(y, Standard_False).GetType())
            return false;
        if (!sameParts(x, y, TopAbs_EDGE, ea, eb) || !sameWay(x, y)) return false;
    }
    return true;
}

} // namespace

bool sameStructure(const TopoDS_Shape& was, const TopoDS_Shape& now) {
    if (was.IsNull() || now.IsNull()) return false;
    if (was.IsSame(now)) return true;
    try { return structureMatches(was, now); } catch (...) { return false; }
}

bool counterparts(const TopoDS_Shape& was, const TopoDS_Shape& now,
                  const std::vector<TopoDS_Shape>& subs, TopAbs_ShapeEnum type,
                  std::vector<TopoDS_Shape>& out) {
    out.clear();
    if (was.IsNull() || now.IsNull() || subs.empty()) return false;
    try {
        TopTools_IndexedMapOfShape mw, mn;
        TopExp::MapShapes(was, type, mw);
        TopExp::MapShapes(now, type, mn);
        if (mw.Extent() != mn.Extent()) return false;
        for (const TopoDS_Shape& s : subs)
            if (s.IsNull() || mw.FindIndex(s) <= 0) return false;
        if (!sameStructure(was, now)) return false;
        for (const TopoDS_Shape& s : subs) out.push_back(mn.FindKey(mw.FindIndex(s)));
        return true;
    } catch (...) {
        out.clear();
        return false;
    }
}

bool rebindFaces(const TopoDS_Shape& was, const TopoDS_Shape& now,
                 std::vector<TopoDS_Shape>& faces) {
    if (now.IsNull() || faces.empty()) return false;
    try {
        TopTools_IndexedMapOfShape map;
        TopExp::MapShapes(now, TopAbs_FACE, map);
        bool live = true;
        for (const TopoDS_Shape& f : faces) live = live && map.Contains(f);
        if (live) return true;

        std::vector<TopoDS_Shape> found;
        if (counterparts(was, now, faces, TopAbs_FACE, found)) {
            faces = std::move(found);
            return true;
        }
        auto centre = [](const TopoDS_Shape& f) {
            GProp_GProps g;
            BRepGProp::SurfaceProperties(f, g);
            return g.CentreOfMass();
        };
        for (const TopoDS_Shape& f : faces) {
            const TopoDS_Face& old = TopoDS::Face(f);
            BRepAdaptor_Surface so(old, Standard_False);
            if (so.GetType() != GeomAbs_Plane) return false;
            const gp_Pnt c = centre(old);
            TopoDS_Shape best;
            double bestD = 1e100;
            for (int i = 1; i <= map.Extent(); ++i) {
                const TopoDS_Face& cand = TopoDS::Face(map(i));
                BRepAdaptor_Surface sc(cand, Standard_False);
                if (sc.GetType() != GeomAbs_Plane || !sameWay(old, cand) ||
                    sc.Plane().Distance(c) > 1e-3 ||
                    !sc.Plane().Axis().IsParallel(so.Plane().Axis(), 1e-4))
                    continue;
                bool taken = false;
                for (const TopoDS_Shape& t : found) taken = taken || t.IsSame(cand);
                const double d = centre(cand).Distance(c);
                if (!taken && d < bestD) { bestD = d; best = cand; }
            }
            if (best.IsNull()) return false;
            found.push_back(best);
        }
        faces = std::move(found);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace SubShapeIndex
