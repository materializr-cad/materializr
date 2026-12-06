#include "ModelDiagnostics.h"

#include "Document.h"
#include "History.h"
#include "Operation.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <Poly_Triangulation.hxx>
#include <ShapeAnalysis_ShapeTolerance.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <utility>
#include <vector>

namespace materializr {
namespace {

const char* surfaceName(GeomAbs_SurfaceType t) {
    switch (t) {
        case GeomAbs_Plane: return "plane";
        case GeomAbs_Cylinder: return "cyl";
        case GeomAbs_Cone: return "cone";
        case GeomAbs_Sphere: return "sphere";
        case GeomAbs_Torus: return "torus";
        case GeomAbs_BezierSurface: return "bezier";
        case GeomAbs_BSplineSurface: return "bspline";
        case GeomAbs_SurfaceOfRevolution: return "revolve";
        case GeomAbs_SurfaceOfExtrusion: return "extrude";
        case GeomAbs_OffsetSurface: return "offset";
        default: return "other";
    }
}

constexpr double kRad2Deg = 57.29577951308232;

#if defined(__GNUC__) || defined(__clang__)
std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
#endif
std::string fmt(const char* f, ...) {
    char b[512];
    va_list ap; va_start(ap, f);
    std::vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    return b;
}

// One body's numbers. `faceBudget` bounds the per-face triangle checks (the validity
// check before them is not counted: it is the slow part on a big body).
std::string bodyLine(int id, const TopoDS_Shape& s, std::chrono::milliseconds faceBudget) {
    int faces = 0, solids = 0;
    for (TopExp_Explorer e(s, TopAbs_SOLID); e.More(); e.Next()) ++solids;
    std::map<std::string, int> types;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
        ++faces;
        try { ++types[surfaceName(BRepAdaptor_Surface(TopoDS::Face(e.Current())).GetType())]; }
        catch (...) { ++types["?"]; }
    }
    std::string typeList;
    for (const auto& [k, v] : types) typeList += (typeList.empty() ? "" : " ") + k + ":" + std::to_string(v);

    bool valid = false;
    double maxTol = 0.0;
    try { valid = BRepCheck_Analyzer(s).IsValid(); } catch (...) {}
    try { maxTol = ShapeAnalysis_ShapeTolerance().Tolerance(s, 1); } catch (...) {}

    double dx = 0, dy = 0, dz = 0;
    try {
        Bnd_Box bb; BRepBndLib::Add(s, bb);
        if (!bb.IsVoid()) { double a, b, c, d, e2, f; bb.Get(a, b, c, d, e2, f); dx = d - a; dy = e2 - b; dz = f - c; }
    } catch (...) {}

    std::string out = fmt("body %d: solids=%d faces=%d [%s] valid=%d maxTol=%.4g size=%.4g x %.4g x %.4g\n",
                          id, solids, faces, typeList.c_str(), valid ? 1 : 0, maxTol, dx, dy, dz);

    // Triangulation health, from the meshes the viewport already built. A face with
    // a flat surface whose triangles do not all face one way is the "strange
    // triangles" symptom; a planar face whose nodes leave its plane is a face
    // that was rebuilt slightly out of true.
    const auto deadline = std::chrono::steady_clock::now() + faceBudget;
    int meshed = 0, unmeshed = 0, planarOff = 0, wobble = 0, checked = 0;
    long tris = 0;
    double worstWobble = 0.0, worstOff = 0.0;
    bool cut = false;
    if (faces <= 6000) {
        for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) {
            if (std::chrono::steady_clock::now() > deadline) { cut = true; break; }
            const TopoDS_Face f = TopoDS::Face(e.Current());
            TopLoc_Location loc;
            Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(f, loc);
            if (t.IsNull() || t->NbTriangles() == 0) { ++unmeshed; continue; }
            ++meshed; tris += t->NbTriangles(); ++checked;
            try {
                BRepAdaptor_Surface a(f);
                if (a.GetType() == GeomAbs_Plane) {
                    gp_Pln pl = a.Plane();
                    double dev = 0;
                    for (int i = 1; i <= t->NbNodes(); ++i)
                        dev = std::max(dev, pl.Distance(t->Node(i).Transformed(loc)));
                    worstOff = std::max(worstOff, dev);
                    if (dev > 1e-3) ++planarOff;
                }
                // Flat surface (sampled normals agree) but triangles disagree.
                // A plane is flat by definition: no need to sample it (most faces).
                const bool isPlane = a.GetType() == GeomAbs_Plane;
                double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
                if (!isPlane) BRepTools::UVBounds(f, u0, u1, v0, v1);
                const int ns = isPlane ? 0 : 3;
                gp_Dir n0; bool have = isPlane; double spread = 0;
                for (int iu = 0; iu < ns; ++iu) for (int iv = 0; iv < ns; ++iv) {
                    BRepLProp_SLProps pr(a, u0 + (u1 - u0) * (iu + 0.5) / ns, v0 + (v1 - v0) * (iv + 0.5) / ns, 1, 1e-9);
                    if (!pr.IsNormalDefined()) continue;
                    const gp_Dir n = pr.Normal();
                    if (!have) { n0 = n; have = true; }
                    else spread = std::max(spread, std::acos(std::min(1.0, std::fabs(n0.Dot(n)))) * kRad2Deg);
                }
                if (have && spread < 0.5) {
                    gp_Vec ref; bool hr = false; double tri = 0;
                    for (int i = 1; i <= t->NbTriangles(); ++i) {
                        int n1, n2, n3; t->Triangle(i).Get(n1, n2, n3);
                        const gp_Pnt p1 = t->Node(n1).Transformed(loc), p2 = t->Node(n2).Transformed(loc),
                                     p3 = t->Node(n3).Transformed(loc);
                        gp_Vec c = gp_Vec(p1, p2).Crossed(gp_Vec(p1, p3));
                        if (c.Magnitude() < 1e-12) continue;
                        c.Normalize();
                        if (!hr) { ref = c; hr = true; }
                        else tri = std::max(tri, std::acos(std::min(1.0, std::fabs(ref.Dot(c)))) * kRad2Deg);
                    }
                    if (tri > 2.0) { ++wobble; worstWobble = std::max(worstWobble, tri); }
                }
            } catch (const Standard_Failure&) {}
        }
        out += fmt("   mesh: meshedFaces=%d unmeshedFaces=%d triangles=%ld planarFacesOffPlane=%d (worst %.3g) flatFacesWithTiltedTriangles=%d (worst %.1f deg)%s\n",
                   meshed, unmeshed, tris, planarOff, worstOff, wobble, worstWobble, cut ? " [stopped at time budget]" : "");
    } else {
        out += "   mesh: not analysed (more than 6000 faces, likely an imported mesh)\n";
    }
    return out;
}

} // namespace

std::string modelDiagnostics(const Document& doc, const History* history,
                             const std::string& loadedSavedBy, bool resyncedAtLoad) {
    std::string out = "---- model diagnostics (numbers only; no names or paths) ----\n";
    out += "project saved by: " + (loadedSavedBy.empty() ? std::string("(not opened from a file this session)") : loadedSavedBy) + "\n";
    if (!loadedSavedBy.empty()) out += std::string("replayed from sketches on open: ") + (resyncedAtLoad ? "yes" : "no") + "\n";

    if (history) {
        std::map<std::string, int> kinds;
        int disabled = 0;
        const int n = history->stepCount();
        for (int i = 0; i < n; ++i) {
            const Operation* op = history->getStep(i);
            if (!op) continue;
            ++kinds[op->typeId()];
            if (!op->isEnabled()) ++disabled;
        }
        std::string list;
        for (const auto& [k, v] : kinds) list += (list.empty() ? "" : " ") + k + ":" + std::to_string(v);
        out += fmt("history: %d steps, current=%d, disabled=%d [%s]\n", n, history->currentStep() + 1, disabled, list.c_str());
    }
    // The ten biggest bodies get a full entry; a model with dozens of bodies would
    // otherwise bury the report. Each gets its own time slice so one heavy body cannot
    // starve the rest, and the whole block stops at a hard cap.
    constexpr int kMaxDetailed = 10;
    constexpr auto kPerBody = std::chrono::milliseconds(120);
    constexpr auto kTotal = std::chrono::milliseconds(1200);
    const auto start = std::chrono::steady_clock::now();
    auto faceCount = [](const TopoDS_Shape& sh) { int n = 0; for (TopExp_Explorer e(sh, TopAbs_FACE); e.More(); e.Next()) ++n; return n; };
    std::vector<std::pair<int, int>> order;   // (faces, id)
    for (int id : doc.getAllBodyIds()) {
        const TopoDS_Shape& sh = doc.getBody(id);
        order.emplace_back(sh.IsNull() ? 0 : faceCount(sh), id);
    }
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    out += fmt("bodies: %d\n", static_cast<int>(order.size()));
    int shown = 0; long restFaces = 0; int restBodies = 0;
    for (const auto& [nf, id] : order) {
        const TopoDS_Shape& sh = doc.getBody(id);
        const auto now = std::chrono::steady_clock::now();
        if (sh.IsNull()) { out += fmt("body %d: (null)\n", id); continue; }
        if (shown >= kMaxDetailed || now - start > kTotal) { ++restBodies; restFaces += nf; continue; }
        ++shown;
        try { out += bodyLine(id, sh, kPerBody); }
        catch (...) { out += fmt("body %d: (analysis failed)\n", id); }
    }
    if (restBodies > 0) out += fmt("... and %d more bodies (%ld faces in total), not listed\n", restBodies, restFaces);
    out += "---- end model diagnostics ----\n";
    return out;
}

} // namespace materializr
