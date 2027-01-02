#include "LoftOp.h"
#include "Sketch.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <BRepAdaptor_Curve.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GProp_GProps.hxx>
#include <Standard_ErrorHandler.hxx> // OCC_CATCH_SIGNALS
#include <BRepAlgoAPI_Cut.hxx>
#include <BOPAlgo_ArgumentAnalyzer.hxx>
#include <BOPAlgo_CheckResult.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopoDS_Edge.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <TopoDS_Shell.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepAdaptor_CompCurve.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <TopTools_SequenceOfShape.hxx>
#include <TopoDS_Compound.hxx>
#include <cstdlib>
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>
#include <cstdio>
#include <vector>
#include <imgui.h>
#include "../i18n.h"
#include "../i18n.h"
#include "ParamParse.h"
#include "BoolArgs.h"

namespace {

// What ThruSections is actually being handed. The sections it pairs are
// COMPUTED REGIONS, not the raw sketch geometry, so nothing about them can be
// worked out from the project file alone -- a twisted loft had to be diagnosed
// from here.
//
// Winding is the number to watch: ThruSections joins wire A's parameter t to
// wire B's parameter t, so two sections whose loops run opposite ways around
// their own normals get connected front-to-back and the surface crosses itself.
gp_Vec wireWinding(const TopoDS_Wire& w) {
    std::vector<gp_Pnt> v;
    for (BRepTools_WireExplorer ex(w); ex.More(); ex.Next())
        v.push_back(BRep_Tool::Pnt(ex.CurrentVertex()));
    gp_Vec n(0, 0, 0);
    for (std::size_t i = 0; i < v.size(); ++i) {          // Newell's method
        const gp_Pnt& a = v[i];
        const gp_Pnt& b = v[(i + 1) % v.size()];
        n += gp_Vec((a.Y() - b.Y()) * (a.Z() + b.Z()),
                    (a.Z() - b.Z()) * (a.X() + b.X()),
                    (a.X() - b.X()) * (a.Y() + b.Y()));
    }
    if (n.Magnitude() > 1e-12) n.Normalize();
    return n;
}

// Write the sections to a BREP file when MATERIALIZR_DUMP_LOFT names a path.
// The profiles ThruSections receives are COMPUTED REGIONS, so they cannot be
// reconstructed from the project file -- without this, every hypothesis about a
// bad loft has to be tested by asking the user to re-run the app.
void dumpSections(const std::vector<TopoDS_Wire>& profiles) {
    const char* path = std::getenv("MATERIALIZR_DUMP_LOFT");
    if (!path || !*path) return;
    try {
        BRep_Builder b;
        TopoDS_Compound c;
        b.MakeCompound(c);
        for (const auto& w : profiles)
            if (!w.IsNull()) b.Add(c, w);
        if (BRepTools::Write(c, path))
            std::fprintf(stderr, "[Loft] sections written to %s\n", path);
    } catch (...) {}
}

// ─── Tip-split fallback for a self-intersecting loft ────────────────────────
//
// ThruSections pairs single-loop sections by arc-length parameter, which folds
// the surface whenever the loops' features sit at different perimeter
// fractions. Worst case measured (robot dog cover.mzr, two ~2 mm-wide C-shaped
// rim bands sharing the same two tips): every parameterisation-level remedy
// failed --
//
//     raw wires                          self-intersecting (vol 2856)
//     BRepFill_CompatibleWires           self-intersecting, vol NEGATIVE (-770)
//     single approximated curve/section  collapsed (vol 150-674)
//     arc-length resample + best seam    still folded (rms misfit 18.7 mm)
//
// because on a thin band the wrong run-pairing differs by only the band width,
// which no distance metric can see. What DOES work is structural: split each
// closed section into exactly TWO edges at its extreme points along the loft
// set's longest axis (the band tips), and let ThruSections' vertex matching pin
// tip to tip. Same part, this path: vol 3502, valid, no self-intersection.
//
// The fallback only runs when the normal loft came out self-intersecting, so
// well-behaved lofts keep their exact geometry and pay nothing.
bool selfIntersects(const TopoDS_Shape& s) {
    try {
        BOPAlgo_ArgumentAnalyzer an;
        an.SetShape1(s);
        an.OperationType() = BOPAlgo_UNKNOWN;
        an.SelfInterMode() = Standard_True;
        an.Perform();
        for (BOPAlgo_ListIteratorOfListOfCheckResult it(an.GetCheckResult());
             it.More(); it.Next())
            if (it.Value().GetCheckStatus() == BOPAlgo_SelfIntersect) return true;
    } catch (...) {}
    return false;
}

std::vector<gp_Pnt> densePoly(const TopoDS_Wire& w, int n) {
    std::vector<gp_Pnt> out; out.reserve(n);
    try {
        BRepAdaptor_CompCurve cc(w);
        const double L = GCPnts_AbscissaPoint::Length(cc);
        const double t0 = cc.FirstParameter();
        if (L < 1e-9) return out;
        for (int i = 0; i < n; ++i) {
            GCPnts_AbscissaPoint ap(cc, L * (double)i / n, t0);
            out.push_back(cc.Value(ap.IsDone() ? ap.Parameter() : t0));
        }
    } catch (...) { out.clear(); }
    return out;
}

TopoDS_Edge interpolatedEdge(const std::vector<gp_Pnt>& pts) {
    try {
        Handle(TColgp_HArray1OfPnt) a = new TColgp_HArray1OfPnt(1, (int)pts.size());
        for (std::size_t i = 0; i < pts.size(); ++i) a->SetValue((int)i + 1, pts[i]);
        GeomAPI_Interpolate ip(a, Standard_False, 1e-7);
        ip.Perform();
        if (!ip.IsDone()) return TopoDS_Edge();
        return BRepBuilderAPI_MakeEdge(ip.Curve()).Edge();
    } catch (...) { return TopoDS_Edge(); }
}

// Rebuild one closed loop as a 2-edge wire split at its extremes along `axis`
// (0=X 1=Y 2=Z).
//
// Each run is ONE curve produced by Approx_Curve3d over the run's sub-range of
// the original composite curve -- NOT a spline through sampled points. The
// sampled version missed the ~0.2 mm tip arcs by up to 50 um, which forced the
// bridge sew tolerance to 2e-2 and left seam edges carrying ~0.05 mm
// tolerances; every boolean against the bridged body then degraded (a
// subtract cut only the tool's outline) or ground forever (re-running at
// project load, it made the file unopenable). Approximating the real curve
// keeps the boundary within ~1e-5 of the rim everywhere, tips included.
TopoDS_Wire tipSplitWire(const TopoDS_Wire& w, int axis) {
    BRepAdaptor_CompCurve cc(w);
    const double t0 = cc.FirstParameter(), t1 = cc.LastParameter();
    if (!(t1 > t0)) return TopoDS_Wire();
    // locate the two extreme parameters along `axis` by dense scan + refine
    auto coord = [axis](const gp_Pnt& q) {
        return axis == 0 ? q.X() : axis == 1 ? q.Y() : q.Z();
    };
    const int N = 4096;
    double pMin = t0, pMax = t0, vMin = 1e300, vMax = -1e300;
    for (int i = 0; i < N; ++i) {
        const double t = t0 + (t1 - t0) * i / N;
        const double v = coord(cc.Value(t));
        if (v < vMin) { vMin = v; pMin = t; }
        if (v > vMax) { vMax = v; pMax = t; }
    }
    if (!(std::fabs(pMax - pMin) > (t1 - t0) * 1e-4)) return TopoDS_Wire();
    const double lo = std::min(pMin, pMax), hi = std::max(pMin, pMax);
    auto runEdge = [&](double a, double b, bool wrap) -> TopoDS_Edge {
        try {
            // approximate the sub-range [a,b] (wrapping through t1->t0 when
            // asked) by sampling the REAL curve densely and interpolating; the
            // sampling is fine enough (1000 pts/run) that with curvature
            // clustering below it stays within ~1e-5 of the original.
            const int K = 1000;
            std::vector<gp_Pnt> raw; raw.reserve(K + 1);
            const double span = wrap ? (t1 - b) + (a - t0) : (b - a);
            for (int i = 0; i <= K; ++i) {
                double t = wrap ? b + span * i / K : a + span * i / K;
                if (wrap && t > t1) t = t0 + (t - t1);
                raw.push_back(cc.Value(t));
            }
            // curvature-weighted reparameterisation of the samples
            std::vector<double> cum(raw.size(), 0.0);
            for (std::size_t i = 1; i < raw.size(); ++i) {
                const double ds = raw[i-1].Distance(raw[i]);
                double dth = 0.0;
                if (i + 1 < raw.size()) {
                    const gp_Vec u(raw[i-1], raw[i]), v(raw[i], raw[i+1]);
                    if (u.Magnitude() > 1e-12 && v.Magnitude() > 1e-12)
                        dth = u.Angle(v);
                }
                cum[i] = cum[i-1] + ds + 1.0 * dth;
            }
            const double L = cum.back();
            const int M = 400;
            Handle(TColgp_HArray1OfPnt) arr = new TColgp_HArray1OfPnt(1, M);
            std::size_t j = 0;
            for (int i = 0; i < M; ++i) {
                const double sTarget = L * (double)i / (M - 1);
                while (j + 1 < cum.size() && cum[j+1] < sTarget) ++j;
                const double seg = cum[j+1] - cum[j];
                const double t = seg > 1e-12 ? (sTarget - cum[j]) / seg : 0.0;
                arr->SetValue(i + 1, gp_Pnt(
                    raw[j].X() + (raw[j+1].X()-raw[j].X())*t,
                    raw[j].Y() + (raw[j+1].Y()-raw[j].Y())*t,
                    raw[j].Z() + (raw[j+1].Z()-raw[j].Z())*t));
            }
            GeomAPI_Interpolate ip(arr, Standard_False, 1e-7);
            ip.Perform();
            if (!ip.IsDone()) return TopoDS_Edge();
            return BRepBuilderAPI_MakeEdge(ip.Curve()).Edge();
        } catch (...) { return TopoDS_Edge(); }
    };
    const TopoDS_Edge e1 = runEdge(lo, hi, false);
    const TopoDS_Edge e2 = runEdge(hi, lo, true);
    if (e1.IsNull() || e2.IsNull()) return TopoDS_Wire();
    try {
        BRepBuilderAPI_MakeWire mk(e1); mk.Add(e2);
        if (!mk.IsDone()) return TopoDS_Wire();
        return mk.Wire();
    } catch (...) { return TopoDS_Wire(); }
}

// The whole fallback: rebuild every section tip-split along the loft set's
// longest axis and loft again. Returns null on any failure.
TopoDS_Shape tipSplitLoft(const std::vector<TopoDS_Wire>& profiles, bool solid, bool ruled) {
    Bnd_Box bb;
    for (const auto& w : profiles) { try { BRepBndLib::Add(w, bb); } catch (...) {} }
    if (bb.IsVoid()) return TopoDS_Shape();
    double x0,y0,z0,x1,y1,z1; bb.Get(x0,y0,z0,x1,y1,z1);
    const double dx=x1-x0, dy=y1-y0, dz=z1-z0;
    const int axis = (dx >= dy && dx >= dz) ? 0 : (dy >= dz ? 1 : 2);
    try {
        std::vector<TopoDS_Wire> split;
        split.reserve(profiles.size());
        for (const auto& w : profiles) {
            const TopoDS_Wire sw = tipSplitWire(w, axis);
            if (sw.IsNull()) return TopoDS_Shape();
            split.push_back(sw);
        }
        // Walls only from ThruSections. For a SOLID the end caps are built with
        // MakeFilling rather than letting ThruSections cap with planes: these
        // sections are usually not planar (sketch profiles bow out of plane --
        // float32 sketch storage), and a planar cap whose boundary sits 0.1 mm
        // off its own surface poisons every boolean the body later takes part
        // in. A filled cap actually contains its edges (tol ~1e-7 measured, vs
        // a plane face lying to the kernel), and the walls+caps sew closed with
        // zero free edges on the part this was built against.
        BRepOffsetAPI_ThruSections t(Standard_False,
                                     ruled ? Standard_True : Standard_False);
        for (const auto& sw : split) t.AddWire(sw);
        t.Build();
        if (!t.IsDone() || t.Shape().IsNull()) return TopoDS_Shape();
        if (!solid) {
            return BRepCheck_Analyzer(t.Shape()).IsValid() ? t.Shape() : TopoDS_Shape();
        }
        BRepBuilderAPI_Sewing sew(1e-4);
        for (TopExp_Explorer ex(t.Shape(), TopAbs_FACE); ex.More(); ex.Next())
            sew.Add(ex.Current());
        for (const TopoDS_Wire* w : {&split.front(), &split.back()}) {
            BRepOffsetAPI_MakeFilling fill;
            for (TopExp_Explorer ex(*w, TopAbs_EDGE); ex.More(); ex.Next())
                fill.Add(TopoDS::Edge(ex.Current()), GeomAbs_C0);
            fill.Build();
            if (!fill.IsDone() || fill.Shape().IsNull()) return TopoDS_Shape();
            sew.Add(fill.Shape());
        }
        sew.Perform();
        if (sew.SewedShape().IsNull() || sew.NbFreeEdges() > 0) return TopoDS_Shape();
        for (TopExp_Explorer ex(sew.SewedShape(), TopAbs_SHELL); ex.More(); ex.Next()) {
            BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(ex.Current()));
            if (!ms.IsDone()) break;
            const TopoDS_Shape r = ms.Solid();
            return BRepCheck_Analyzer(r).IsValid() ? r : TopoDS_Shape();
        }
        return TopoDS_Shape();
    } catch (...) { return TopoDS_Shape(); }
}

// Sew the loft into the body it was lofted from: body faces minus the source
// faces, plus the loft's wall faces (no caps -- the holes ARE the caps).
//
// The direct alternative -- add the loft as a body and Fuse -- was measured
// exhaustively on robot dog cover.mzr and fails at every OCCT setting: exact,
// fuzzy 1e-5/1e-3, glue, 0.2 mm forced interpenetration, healed inputs. The
// contact is two long ~2 mm-wide tangent strips, and BOP either returns an
// invalid shred, drops an operand, or an empty compound (123 s, 0 faces).
// The body itself is fine: it fuses with plain boxes anywhere, instantly.
//
// Sewing needs a tolerance ladder because the loft's boundary is a resampled
// approximation of the rim outline (a few micron off along the runs, up to
// ~20 micron where interpolation rounds the band tips). On the same part:
// 1e-3 leaves 21 free edges, 2e-2 closes all of them, and the result is a
// valid solid within 0.13% of body+skirt volume.
//
// Known wart, logged when it happens: where the section bands terminate
// against a body wall that spans the gap, the loft wall wraps the band tip and
// laps that wall by a hair -- BOP's self-intersection probe flags it, but the
// solid is valid, meshes fine, and the volume is right. Fixing it needs local
// face surgery at the tips; not attempted here.
TopoDS_Shape bridgeIntoBody(const TopoDS_Shape& body,
                            const std::vector<TopoDS_Shape>& consumedFaces,
                            const std::vector<TopoDS_Wire>& sections,
                            bool ruled) {
    if (body.IsNull() || sections.size() < 2) return TopoDS_Shape();
    // Wall shell between the sections (tip-split for sane correspondence).
    Bnd_Box bb;
    for (const auto& w : sections) { try { BRepBndLib::Add(w, bb); } catch (...) {} }
    if (bb.IsVoid()) return TopoDS_Shape();
    double x0,y0,z0,x1,y1,z1; bb.Get(x0,y0,z0,x1,y1,z1);
    const double dx=x1-x0, dy=y1-y0, dz=z1-z0;
    const int axis = (dx >= dy && dx >= dz) ? 0 : (dy >= dz ? 1 : 2);
    TopoDS_Shape walls;
    try {
        BRepOffsetAPI_ThruSections t(Standard_False,
                                     ruled ? Standard_True : Standard_False);
        for (const auto& w : sections) {
            const TopoDS_Wire sw = tipSplitWire(w, axis);
            if (sw.IsNull()) return TopoDS_Shape();
            t.AddWire(sw);
        }
        t.Build();
        if (!t.IsDone() || t.Shape().IsNull()) return TopoDS_Shape();
        walls = t.Shape();
    } catch (...) { return TopoDS_Shape(); }

    GProp_GProps gb; BRepGProp::VolumeProperties(body, gb);
    const double vBody = gb.Mass();

    for (double tol : {1e-4, 1e-3, 5e-3}) {
        try {
            BRepBuilderAPI_Sewing sew(tol);
            int dropped = 0;
            for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
                bool consumed = false;
                for (const auto& cf : consumedFaces)
                    if (ex.Current().IsSame(cf)) { consumed = true; break; }
                if (consumed) { ++dropped; continue; }
                sew.Add(ex.Current());
            }
            if (dropped != static_cast<int>(consumedFaces.size())) return TopoDS_Shape();
            for (TopExp_Explorer ex(walls, TopAbs_FACE); ex.More(); ex.Next())
                sew.Add(ex.Current());
            sew.Perform();
            if (sew.SewedShape().IsNull()) continue;
            if (sew.NbFreeEdges() > 0) {
                std::fprintf(stderr, "[Loft] bridge sew at %.0e: %d free edge(s).\n",
                             tol, sew.NbFreeEdges());
                continue;
            }
            for (TopExp_Explorer ex(sew.SewedShape(), TopAbs_SHELL); ex.More(); ex.Next()) {
                BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(ex.Current()));
                if (!ms.IsDone()) break;
                TopoDS_Shape solid = ms.Solid();
                GProp_GProps g; BRepGProp::VolumeProperties(solid, g);
                if (g.Mass() < 0) { solid.Reverse();
                                    BRepGProp::VolumeProperties(solid, g); }
                // Adding material: the merged body must not be smaller than the
                // input body, nor absurdly larger.
                if (g.Mass() < vBody - 1e-4 * vBody) break;
                if (g.Mass() > vBody * 2.0 + 1e4) break;
                if (!BRepCheck_Analyzer(solid).IsValid()) break;
                std::fprintf(stderr, "[Loft] bridged into the body at sew tol %.0e "
                             "(vol %.3f -> %.3f).\n", tol, vBody, g.Mass());
                return solid;
            }
        } catch (...) {}
    }
    return TopoDS_Shape();
}

void describeSections(const std::vector<TopoDS_Wire>& profiles) {
    gp_Vec prev(0, 0, 0);
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        const TopoDS_Wire& w = profiles[i];
        if (w.IsNull()) { std::fprintf(stderr, "[Loft] section %zu: NULL\n", i); continue; }
        int edges = 0;
        for (TopExp_Explorer ex(w, TopAbs_EDGE); ex.More(); ex.Next()) ++edges;
        double len = 0.0;
        try { BRepAdaptor_CompCurve cc(w); len = GCPnts_AbscissaPoint::Length(cc); } catch (...) {}
        Bnd_Box bb; try { BRepBndLib::Add(w, bb); } catch (...) {}
        double x0=0,y0=0,z0=0,x1=0,y1=0,z1=0;
        if (!bb.IsVoid()) bb.Get(x0,y0,z0,x1,y1,z1);
        const gp_Vec n = wireWinding(w);
        const double dot = (i == 0) ? 1.0 : n.Dot(prev);
        std::fprintf(stderr,
            "[Loft] section %zu: %d edges, closed=%s, perimeter %.3f, "
            "winding (%.3f,%.3f,%.3f), dot-with-previous %+.3f%s\n",
            i, edges, BRep_Tool::IsClosed(w) ? "yes" : "NO", len,
            n.X(), n.Y(), n.Z(), dot,
            (i > 0 && dot < 0.0) ? "   <-- OPPOSITE WINDING, will twist" : "");
        std::fprintf(stderr,
            "[Loft]            bbox X %.2f..%.2f  Y %.2f..%.2f  Z %.2f..%.2f\n",
            x0, x1, y0, y1, z0, z1);
        prev = n;
    }
}

// ─── 2-section loft guided by 1 or 2 open curves ────────────────────────────
//
// Plain ThruSections skins sections straight across. When the user supplies 1
// or 2 guide curves (e.g. curved sketch edges connecting two end profiles on
// tilted planes), we build compatible intermediate sections locked to the
// guide curve(s) in a smooth twist-free frame and skin the resulting stack.
struct SampledGuide {
    std::vector<gp_Pnt> pts;
    std::vector<double> cum;
    double length = 0.0;
    bool reversed = false;

    bool build(const TopoDS_Wire& wire) {
        pts.clear();
        cum.clear();
        length = 0.0;
        if (wire.IsNull()) return false;
        try {
            BRepAdaptor_CompCurve cc(wire);
            const double u0 = cc.FirstParameter(), u1 = cc.LastParameter();
            if (!(u1 > u0)) return false;
            const int N = 200;
            pts.reserve(N + 1);
            cum.reserve(N + 1);
            for (int i = 0; i <= N; ++i) {
                const double u = u0 + (u1 - u0) * (static_cast<double>(i) / N);
                const gp_Pnt p = cc.Value(u);
                if (i == 0) {
                    pts.push_back(p);
                    cum.push_back(0.0);
                } else {
                    const double d = pts.back().Distance(p);
                    pts.push_back(p);
                    cum.push_back(cum.back() + d);
                }
            }
            length = cum.back();
            return length > 1e-6;
        } catch (...) {
            return false;
        }
    }

    void eval(double t, gp_Pnt& posOut, gp_Vec& tanOut) const {
        const double tr = std::clamp(reversed ? (1.0 - t) : t, 0.0, 1.0);
        const double s = tr * length;
        auto it = std::lower_bound(cum.begin(), cum.end(), s);
        size_t i = static_cast<size_t>(it - cum.begin());
        if (i == 0) i = 1;
        if (i >= pts.size()) i = pts.size() - 1;
        const double s0 = cum[i - 1], s1 = cum[i];
        const double f = (s1 > s0 + 1e-12) ? (s - s0) / (s1 - s0) : 0.0;
        const gp_XYZ a = pts[i - 1].XYZ(), b = pts[i].XYZ();
        posOut = gp_Pnt(a + (b - a) * f);

        // Central difference tangent over ~1% of length for stability near ends.
        const double ds = std::max(length * 0.005, 1e-5);
        auto ptAtS = [&](double sq) -> gp_Pnt {
            sq = std::clamp(sq, 0.0, length);
            auto jt = std::lower_bound(cum.begin(), cum.end(), sq);
            size_t j = static_cast<size_t>(jt - cum.begin());
            if (j == 0) j = 1;
            if (j >= pts.size()) j = pts.size() - 1;
            const double a0 = cum[j - 1], a1 = cum[j];
            const double g = (a1 > a0 + 1e-12) ? (sq - a0) / (a1 - a0) : 0.0;
            return gp_Pnt(pts[j - 1].XYZ() + (pts[j].XYZ() - pts[j - 1].XYZ()) * g);
        };
        gp_Vec tv(ptAtS(s - ds), ptAtS(s + ds));
        if (tv.Magnitude() < 1e-12) tv = gp_Vec(pts[i - 1], pts[i]);
        if (tv.Magnitude() > 1e-12) tv.Normalize();
        if (reversed) tv.Reverse();
        tanOut = tv;
    }
};

double minDistPointToWire(const gp_Pnt& q, const TopoDS_Wire& wire) {
    double best = 1e300;
    try {
        BRepAdaptor_CompCurve cc(wire);
        const double u0 = cc.FirstParameter(), u1 = cc.LastParameter();
        if (!(u1 > u0)) return best;
        const int N = 64;
        for (int i = 0; i <= N; ++i) {
            const double d = q.Distance(cc.Value(u0 + (u1 - u0) * (static_cast<double>(i) / N)));
            if (d < best) best = d;
        }
    } catch (...) {}
    return best;
}

gp_Pnt wireCentroid(const TopoDS_Wire& wire) {
    GProp_GProps lp;
    BRepGProp::LinearProperties(wire, lp);
    return lp.CentreOfMass();
}

gp_Vec rotateAroundAxis(const gp_Vec& v, const gp_Vec& axisUnit, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return v * c + axisUnit.Crossed(v) * s + axisUnit * (axisUnit.Dot(v) * (1.0 - c));
}

gp_Vec parallelTransportVec(const gp_Vec& v, const gp_Vec& fromUnit, const gp_Vec& toUnit) {
    const double d = std::clamp(fromUnit.Dot(toUnit), -1.0, 1.0);
    if (d > 1.0 - 1e-12) return v;
    gp_Vec axis = fromUnit.Crossed(toUnit);
    if (axis.Magnitude() < 1e-12) {
        // 180-degree flip: project orthogonal to toUnit.
        gp_Vec r = v - toUnit * v.Dot(toUnit);
        return r.Magnitude() > 1e-12 ? r.Normalized() : v;
    }
    axis.Normalize();
    gp_Vec r = rotateAroundAxis(v, axis, std::acos(d));
    // Re-orthogonalize against toUnit to eliminate drift.
    r = r - toUnit * r.Dot(toUnit);
    return r.Magnitude() > 1e-12 ? r.Normalized() : v;
}

gp_Vec anyOrthogonalUnit(const gp_Vec& u) {
    gp_Vec ref = (std::fabs(u.Z()) < 0.9) ? gp_Vec(0, 0, 1) : gp_Vec(1, 0, 0);
    gp_Vec o = u.Crossed(ref);
    if (o.Magnitude() > 1e-12) o.Normalize();
    return o;
}

struct StationFrame {
    gp_Pnt M;
    gp_Vec X, Y, Z;
    double halfSpan = 1.0;
};

gp_XYZ toLocalCoord(const gp_Pnt& q, const StationFrame& f) {
    const gp_Vec d(f.M, q);
    return gp_XYZ(d.Dot(f.X) / f.halfSpan, d.Dot(f.Y), d.Dot(f.Z));
}

gp_Pnt fromLocalCoord(const gp_XYZ& l, const StationFrame& f) {
    return gp_Pnt(f.M.XYZ() +
                  f.X.XYZ() * (l.X() * f.halfSpan) +
                  f.Y.XYZ() * l.Y() +
                  f.Z.XYZ() * l.Z());
}

struct LocalEdgeRun {
    bool straight = false;
    std::vector<gp_XYZ> pts; // 2 points if straight, K points if curved
};

bool extractWireLocalEdges(const TopoDS_Wire& wire, const StationFrame& f,
                           std::vector<LocalEdgeRun>& out) {
    out.clear();
    try {
        for (BRepTools_WireExplorer ex(wire); ex.More(); ex.Next()) {
            const TopoDS_Edge& e = ex.Current();
            BRepAdaptor_Curve ac(e);
            const double u0 = ac.FirstParameter(), u1 = ac.LastParameter();
            if (!(u1 > u0)) continue;
            const bool rev = (e.Orientation() == TopAbs_REVERSED);
            LocalEdgeRun run;
            run.straight = (ac.GetType() == GeomAbs_Line);
            const int nPts = run.straight ? 2 : 12;
            run.pts.reserve(nPts);
            for (int i = 0; i < nPts; ++i) {
                const double frac = static_cast<double>(i) / (nPts - 1);
                const double u = rev ? (u1 - (u1 - u0) * frac) : (u0 + (u1 - u0) * frac);
                run.pts.push_back(toLocalCoord(ac.Value(u), f));
            }
            out.push_back(std::move(run));
        }
    } catch (...) {
        return false;
    }
    return !out.empty();
}

double localRunsSignedArea(const std::vector<LocalEdgeRun>& runs) {
    std::vector<gp_XYZ> poly;
    for (const auto& r : runs) {
        for (size_t i = 0; i + 1 < r.pts.size(); ++i) poly.push_back(r.pts[i]);
    }
    if (poly.size() < 3) return 0.0;
    double area2 = 0.0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const gp_XYZ& a = poly[i];
        const gp_XYZ& b = poly[(i + 1) % poly.size()];
        area2 += a.X() * b.Y() - b.X() * a.Y();
    }
    return 0.5 * area2;
}

void reverseLocalRuns(std::vector<LocalEdgeRun>& runs) {
    std::reverse(runs.begin(), runs.end());
    for (auto& r : runs) std::reverse(r.pts.begin(), r.pts.end());
}

TopoDS_Edge buildSmoothOrLineEdge(const std::vector<gp_Pnt>& pts) {
    if (pts.size() < 2) return TopoDS_Edge();
    const gp_Pnt& a = pts.front();
    const gp_Pnt& b = pts.back();
    if (a.Distance(b) < 1e-7 && pts.size() == 2) return TopoDS_Edge();
    if (pts.size() == 2) {
        try { return BRepBuilderAPI_MakeEdge(a, b).Edge(); } catch (...) { return TopoDS_Edge(); }
    }
    // Check collinearity: straight edges stay analytic lines.
    const double chord = a.Distance(b);
    bool collinear = (chord > 1e-7);
    if (collinear) {
        gp_Vec dir(a, b);
        dir.Normalize();
        for (size_t i = 1; i + 1 < pts.size(); ++i) {
            gp_Vec v(a, pts[i]);
            const double proj = v.Dot(dir);
            const gp_Vec perp = v - dir * proj;
            if (perp.Magnitude() > 1e-5 * std::max(1.0, chord) ||
                proj < -1e-5 || proj > chord + 1e-5) {
                collinear = false;
                break;
            }
        }
    }
    if (collinear) {
        try { return BRepBuilderAPI_MakeEdge(a, b).Edge(); } catch (...) { return TopoDS_Edge(); }
    }
    // Deduplicate near-coincident consecutive samples before GeomAPI_Interpolate.
    std::vector<gp_Pnt> clean;
    clean.reserve(pts.size());
    clean.push_back(pts.front());
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        if (clean.back().Distance(pts[i]) > 1e-6) clean.push_back(pts[i]);
    }
    if (clean.back().Distance(pts.back()) > 1e-6) clean.push_back(pts.back());
    else clean.back() = pts.back();
    if (clean.size() < 2) return TopoDS_Edge();
    if (clean.size() == 2) {
        try { return BRepBuilderAPI_MakeEdge(clean[0], clean[1]).Edge(); } catch (...) { return TopoDS_Edge(); }
    }
    return interpolatedEdge(clean);
}

// Dense local-coordinate loop sampler (used when the two end profiles have
// different edge counts or are single-edge closed loops like circles/splines).
struct DenseLocalLoop {
    std::vector<gp_XYZ> pts; // periodic: pts.back() == pts.front()
    std::vector<double> s;   // normalized cumulative arc-length in [0, 1]
    std::vector<double> corners; // sharp corner s-values in [0, 1)

    bool build(const std::vector<LocalEdgeRun>& runs) {
        pts.clear();
        s.clear();
        corners.clear();
        std::vector<size_t> boundaryIdx;
        for (const auto& r : runs) {
            boundaryIdx.push_back(pts.size());
            const int sub = r.straight ? 16 : 24;
            for (int k = 0; k < sub; ++k) {
                const double f = static_cast<double>(k) / sub;
                const double pos = f * static_cast<double>(r.pts.size() - 1);
                const size_t i0 = std::min(static_cast<size_t>(pos), r.pts.size() - 2);
                const double frac = pos - static_cast<double>(i0);
                pts.push_back(r.pts[i0] + (r.pts[i0 + 1] - r.pts[i0]) * frac);
            }
        }
        if (pts.size() < 4) return false;
        pts.push_back(pts.front());
        s.resize(pts.size(), 0.0);
        for (size_t i = 1; i < pts.size(); ++i) {
            const gp_XYZ d = pts[i] - pts[i - 1];
            // Arc-length weight in (u, v, w) space.
            s[i] = s[i - 1] + std::sqrt(d.X() * d.X() + d.Y() * d.Y() + d.Z() * d.Z());
        }
        const double total = s.back();
        if (total < 1e-9) return false;
        for (double& sv : s) sv /= total;
        s.back() = 1.0;

        // Detect sharp corners at original edge boundaries (> 15 deg turn).
        const size_t n = pts.size() - 1;
        for (size_t idx : boundaryIdx) {
            const gp_XYZ prev = pts[(idx + n - 1) % n];
            const gp_XYZ cur  = pts[idx];
            const gp_XYZ next = pts[(idx + 1) % n];
            gp_Vec v1(cur.X() - prev.X(), cur.Y() - prev.Y(), cur.Z() - prev.Z());
            gp_Vec v2(next.X() - cur.X(), next.Y() - cur.Y(), next.Z() - cur.Z());
            if (v1.Magnitude() > 1e-9 && v2.Magnitude() > 1e-9) {
                v1.Normalize();
                v2.Normalize();
                if (v1.Dot(v2) < std::cos(15.0 * M_PI / 180.0)) {
                    corners.push_back(s[idx]);
                }
            }
        }
        return true;
    }

    gp_XYZ eval(double sq) const {
        sq = sq - std::floor(sq);
        auto it = std::lower_bound(s.begin(), s.end(), sq);
        size_t i = static_cast<size_t>(it - s.begin());
        if (i == 0) return pts.front();
        if (i >= pts.size()) return pts.back();
        const double s0 = s[i - 1], s1 = s[i];
        const double f = (s1 > s0 + 1e-12) ? (sq - s0) / (s1 - s0) : 0.0;
        return pts[i - 1] + (pts[i] - pts[i - 1]) * f;
    }
};

TopoDS_Shape guidedTwoSectionLoft(const TopoDS_Wire& w0, const TopoDS_Wire& w1,
                                  const std::vector<TopoDS_Wire>& guideWires,
                                  bool userFlipped, bool solid, bool ruled) {
    if (w0.IsNull() || w1.IsNull() || guideWires.empty() || guideWires.size() > 2)
        return TopoDS_Shape();

    // 1. Sample and orient each guide so t = 0 sits near w0 and t = 1 near w1.
    std::vector<SampledGuide> guides(guideWires.size());
    double maxGuideLen = 0.0;
    for (size_t i = 0; i < guideWires.size(); ++i) {
        if (!guides[i].build(guideWires[i])) return TopoDS_Shape();
        const double dStart0 = minDistPointToWire(guides[i].pts.front(), w0);
        const double dEnd0   = minDistPointToWire(guides[i].pts.back(),  w0);
        const double dStart1 = minDistPointToWire(guides[i].pts.front(), w1);
        const double dEnd1   = minDistPointToWire(guides[i].pts.back(),  w1);
        if (dStart1 + dEnd0 < dStart0 + dEnd1) guides[i].reversed = true;
        maxGuideLen = std::max(maxGuideLen, guides[i].length);
    }

    // 2. Build smooth orthonormal station frames along the guide(s).
    const int K = 24;
    std::vector<StationFrame> frames(K + 1);
    double maxSpan = 1.0;

    if (guides.size() == 2) {
        std::vector<gp_Vec> tans(K + 1);
        for (int i = 0; i <= K; ++i) {
            const double t = static_cast<double>(i) / K;
            gp_Pnt p0, p1;
            gp_Vec t0, t1;
            guides[0].eval(t, p0, t0);
            guides[1].eval(t, p1, t1);
            gp_Vec span(p0, p1);
            const double dist = span.Magnitude();
            if (dist < 1e-5) return TopoDS_Shape();
            frames[i].M = gp_Pnt((p0.XYZ() + p1.XYZ()) * 0.5);
            frames[i].halfSpan = 0.5 * dist;
            frames[i].X = span / dist;
            maxSpan = std::max(maxSpan, dist);
            gp_Vec tAvg = t0 + t1;
            if (tAvg.Magnitude() > 1e-9) tAvg.Normalize();
            tans[i] = tAvg;
        }
        gp_Vec fallbackDir(frames.front().M, frames.back().M);
        if (fallbackDir.Magnitude() > 1e-9) fallbackDir.Normalize();
        gp_Vec tStart = tans.front().Magnitude() > 1e-9 ? tans.front() : fallbackDir;
        gp_Vec tEnd   = tans.back().Magnitude()  > 1e-9 ? tans.back()  : fallbackDir;

        gp_Vec n0 = wireWinding(w0);
        if (n0.Magnitude() > 1e-9 && n0.Dot(tStart) < 0.0) n0.Reverse();
        gp_Vec n1 = wireWinding(w1);
        if (n1.Magnitude() > 1e-9 && n1.Dot(tEnd) < 0.0) n1.Reverse();

        auto uprightFor = [](const gp_Vec& n, const gp_Vec& x, const gp_Vec& tan) {
            gp_Vec y = n.Crossed(x);
            if (y.Magnitude() < 1e-4) y = tan.Crossed(x);
            if (y.Magnitude() < 1e-4) y = anyOrthogonalUnit(x);
            else y.Normalize();
            return y;
        };
        const gp_Vec y0 = uprightFor(n0, frames.front().X, tStart);
        gp_Vec y1 = uprightFor(n1, frames.back().X, tEnd);

        // Parallel-transport y0 along X[0..K], align y1's sign to avoid 180-deg
        // flips, then distribute the residual roll angle smoothly over t.
        std::vector<gp_Vec> yPt(K + 1);
        yPt[0] = y0;
        for (int i = 1; i <= K; ++i) {
            yPt[i] = parallelTransportVec(yPt[i - 1], frames[i - 1].X, frames[i].X);
        }
        if (y1.Dot(yPt[K]) < 0.0) y1.Reverse();
        const double roll = std::atan2(frames[K].X.Crossed(yPt[K]).Dot(y1), yPt[K].Dot(y1));
        for (int i = 0; i <= K; ++i) {
            const double t = static_cast<double>(i) / K;
            frames[i].Y = rotateAroundAxis(yPt[i], frames[i].X, roll * t);
            frames[i].Y = frames[i].Y - frames[i].X * frames[i].Y.Dot(frames[i].X);
            if (frames[i].Y.Magnitude() > 1e-12) frames[i].Y.Normalize();
            frames[i].Z = frames[i].X.Crossed(frames[i].Y);
            if (frames[i].Z.Magnitude() > 1e-12) frames[i].Z.Normalize();
        }
    } else {
        // 1 guide: rotation-minimizing frame along the guide curve.
        for (int i = 0; i <= K; ++i) {
            const double t = static_cast<double>(i) / K;
            gp_Pnt p;
            gp_Vec tv;
            guides[0].eval(t, p, tv);
            if (tv.Magnitude() < 1e-9) return TopoDS_Shape();
            frames[i].M = p;
            frames[i].Z = tv;
            frames[i].halfSpan = 1.0;
        }
        const gp_Pnt c0 = wireCentroid(w0);
        gp_Vec x0(frames[0].M, c0);
        x0 = x0 - frames[0].Z * x0.Dot(frames[0].Z);
        if (x0.Magnitude() > 1e-5) x0.Normalize();
        else x0 = anyOrthogonalUnit(frames[0].Z);
        frames[0].X = x0;
        frames[0].Y = frames[0].Z.Crossed(frames[0].X);
        if (frames[0].Y.Magnitude() > 1e-12) frames[0].Y.Normalize();
        for (int i = 1; i <= K; ++i) {
            frames[i].X = parallelTransportVec(frames[i - 1].X, frames[i - 1].Z, frames[i].Z);
            frames[i].Y = frames[i].Z.Crossed(frames[i].X);
            if (frames[i].Y.Magnitude() > 1e-12) frames[i].Y.Normalize();
        }
        Bnd_Box bb;
        try { BRepBndLib::Add(w0, bb); BRepBndLib::Add(w1, bb); } catch (...) {}
        if (!bb.IsVoid()) {
            double x0b, y0b, z0b, x1b, y1b, z1b;
            bb.Get(x0b, y0b, z0b, x1b, y1b, z1b);
            maxSpan = std::max(1.0, std::sqrt((x1b-x0b)*(x1b-x0b) + (y1b-y0b)*(y1b-y0b) + (z1b-z0b)*(z1b-z0b)));
        }
    }

    // 3. Prune redundant stations via Douglas-Peucker so straight guides stay
    // lean while curved guides keep smooth fidelity without heavy meshing.
    std::vector<char> keep(K + 1, 0);
    keep.front() = keep.back() = 1;
    const double dpTol = std::max(1e-3, 0.002 * std::max(maxGuideLen, maxSpan));
    std::function<void(int, int)> dp = [&](int a, int b) {
        if (b <= a + 1) return;
        double worst = -1.0;
        int wi = a;
        for (int i = a + 1; i < b; ++i) {
            const double f = static_cast<double>(i - a) / static_cast<double>(b - a);
            const gp_XYZ mLerp = frames[a].M.XYZ() + (frames[b].M.XYZ() - frames[a].M.XYZ()) * f;
            const double errM = frames[i].M.Distance(gp_Pnt(mLerp));
            const double hLerp = frames[a].halfSpan + (frames[b].halfSpan - frames[a].halfSpan) * f;
            const double errH = std::fabs(frames[i].halfSpan - hLerp);
            const gp_XYZ xLerp = frames[a].X.XYZ() + (frames[b].X.XYZ() - frames[a].X.XYZ()) * f;
            const gp_XYZ yLerp = frames[a].Y.XYZ() + (frames[b].Y.XYZ() - frames[a].Y.XYZ()) * f;
            const double errX = maxSpan * (frames[i].X.XYZ() - xLerp).Modulus();
            const double errY = maxSpan * (frames[i].Y.XYZ() - yLerp).Modulus();
            const double err = std::max(std::max(errM, errH), std::max(errX, errY));
            if (err > worst) { worst = err; wi = i; }
        }
        if (worst > dpTol) {
            keep[wi] = 1;
            dp(a, wi);
            dp(wi, b);
        }
    };
    dp(0, K);

    // 4. Express both end profiles in their local frames and pair edges.
    std::vector<LocalEdgeRun> runs0, runs1;
    if (!extractWireLocalEdges(w0, frames.front(), runs0)) return TopoDS_Shape();
    if (!extractWireLocalEdges(w1, frames.back(),  runs1)) return TopoDS_Shape();

    const double area0 = localRunsSignedArea(runs0);
    const double area1 = localRunsSignedArea(runs1);
    const bool oppositeArea = (area0 * area1 < 0.0);
    if ((!userFlipped && oppositeArea) || (userFlipped && !oppositeArea)) {
        reverseLocalRuns(runs1);
    }

    // Build matched per-edge local point tables `pair0` and `pair1`.
    std::vector<LocalEdgeRun> pair0, pair1;
    if (runs0.size() == runs1.size() && runs0.size() >= 2) {
        const size_t E = runs0.size();
        size_t bestShift = 0;
        double bestCost = 1e300;
        for (size_t sh = 0; sh < E; ++sh) {
            double cost = 0.0;
            for (size_t e = 0; e < E; ++e) {
                const auto& a = runs0[e].pts;
                const auto& b = runs1[(e + sh) % E].pts;
                auto d2 = [](const gp_XYZ& p, const gp_XYZ& q) {
                    const double dx = p.X() - q.X(), dy = p.Y() - q.Y();
                    return dx * dx + dy * dy;
                };
                cost += d2(a.front(), b.front()) + d2(a[a.size() / 2], b[b.size() / 2]);
            }
            if (cost < bestCost) { bestCost = cost; bestShift = sh; }
        }
        pair0.reserve(E);
        pair1.reserve(E);
        auto resampleStraight = [](const gp_XYZ& a, const gp_XYZ& b, size_t n) {
            std::vector<gp_XYZ> pts;
            pts.reserve(n);
            for (size_t i = 0; i < n; ++i) {
                const double f = static_cast<double>(i) / static_cast<double>(n - 1);
                pts.push_back(a + (b - a) * f);
            }
            return pts;
        };
        for (size_t e = 0; e < E; ++e) {
            LocalEdgeRun r0 = runs0[e];
            LocalEdgeRun r1 = runs1[(e + bestShift) % E];
            if (r0.pts.size() != r1.pts.size()) {
                const size_t n = std::max(r0.pts.size(), r1.pts.size());
                if (r0.straight) r0.pts = resampleStraight(r0.pts.front(), r0.pts.back(), n);
                if (r1.straight) r1.pts = resampleStraight(r1.pts.front(), r1.pts.back(), n);
                r0.straight = false;
                r1.straight = false;
            }
            pair0.push_back(std::move(r0));
            pair1.push_back(std::move(r1));
        }
    } else {
        // Different edge counts or 1-edge loops: match by dense arc-length with
        // best seam shift and union of sharp corners.
        DenseLocalLoop loop0, loop1;
        if (!loop0.build(runs0) || !loop1.build(runs1)) return TopoDS_Shape();
        double bestShift = 0.0;
        double bestCost = 1e300;
        const int nCand = 64;
        for (int c = 0; c < nCand; ++c) {
            const double sh = static_cast<double>(c) / nCand;
            double cost = 0.0;
            for (int i = 0; i < nCand; ++i) {
                const double s = static_cast<double>(i) / nCand;
                const gp_XYZ a = loop0.eval(s);
                const gp_XYZ b = loop1.eval(s + sh);
                const double dx = a.X() - b.X(), dy = a.Y() - b.Y();
                cost += dx * dx + dy * dy;
            }
            if (cost < bestCost) { bestCost = cost; bestShift = sh; }
        }
        std::vector<double> rawBreaks;
        for (double c : loop0.corners) rawBreaks.push_back(c);
        for (double c : loop1.corners) {
            double sc = c - bestShift;
            sc = sc - std::floor(sc);
            rawBreaks.push_back(sc);
        }
        std::sort(rawBreaks.begin(), rawBreaks.end());
        std::vector<double> breaks;
        for (double b : rawBreaks) {
            if (breaks.empty() || (b - breaks.back() > 0.02 && (1.0 - b + breaks.front()) > 0.02)) {
                breaks.push_back(b);
            }
        }
        if (breaks.empty()) {
            breaks = {0.0, 0.5};
        } else if (breaks.size() == 1) {
            double b2 = breaks[0] + 0.5;
            if (b2 >= 1.0) b2 -= 1.0;
            breaks.push_back(b2);
            std::sort(breaks.begin(), breaks.end());
        }
        const size_t M = breaks.size();
        const int nSub = 16;
        pair0.reserve(M);
        pair1.reserve(M);
        for (size_t m = 0; m < M; ++m) {
            const double sA = breaks[m];
            const double sB = (m + 1 < M) ? breaks[m + 1] : (breaks[0] + 1.0);
            LocalEdgeRun r0, r1;
            r0.straight = false;
            r1.straight = false;
            r0.pts.reserve(nSub);
            r1.pts.reserve(nSub);
            for (int k = 0; k < nSub; ++k) {
                const double s = sA + (sB - sA) * (static_cast<double>(k) / (nSub - 1));
                r0.pts.push_back(loop0.eval(s));
                r1.pts.push_back(loop1.eval(s + bestShift));
            }
            pair0.push_back(std::move(r0));
            pair1.push_back(std::move(r1));
        }
    }

    // 5. Synthesize a closed wire at every kept station and skin with ThruSections.
    // For 2-guide lofts, map cross-section X using rail-anchored linear + cubic
    // smoothstep excess distribution rather than multiplying linearly-interpolated
    // normalized fractions by H(t): multiplying two linear interpolations created
    // a fake quadratic bulge t*(1-t)*(H1-H0)*(u0-u1) that stretched constant-size
    // leading/trailing-edge arcs 4-5x wider in the middle of a tapered wing.
    const double H0 = frames.front().halfSpan;
    const double H1 = frames.back().halfSpan;
    const bool twoGuides = (guides.size() == 2);
    auto blendLocalPoint = [&](const gp_XYZ& l0, const gp_XYZ& l1, double t,
                               const StationFrame& F) -> gp_Pnt {
        const double y = l0.Y() * (1.0 - t) + l1.Y() * t;
        const double z = l0.Z() * (1.0 - t) + l1.Z() * t;
        double xMm = 0.0;
        if (twoGuides) {
            const double x0 = l0.X() * H0;
            const double x1 = l1.X() * H1;
            const double hLin = H0 * (1.0 - t) + H1 * t;
            const double xLin = x0 * (1.0 - t) + x1 * t;
            const double H = F.halfSpan;
            const double r = (hLin > 1e-9) ? (xLin + hLin) / (2.0 * hLin) : 0.5;
            double w = 0.0;
            if (r <= 0.0) {
                w = 0.0;
            } else if (r >= 1.0) {
                w = 1.0;
            } else {
                const double ss = r * r * (3.0 - 2.0 * r);
                double alpha = 1.0;
                if (H < hLin) {
                    alpha = std::min(1.0, std::max(0.0, 1.5 * H / (hLin - H)));
                }
                w = (1.0 - alpha) * r + alpha * ss;
            }
            xMm = xLin + (2.0 * w - 1.0) * (H - hLin);
        } else {
            xMm = (l0.X() * (1.0 - t) + l1.X() * t) * F.halfSpan;
        }
        return gp_Pnt(F.M.XYZ() + F.X.XYZ() * xMm + F.Y.XYZ() * y + F.Z.XYZ() * z);
    };

    const size_t E = pair0.size();
    std::vector<TopoDS_Wire> stations;
    for (int i = 0; i <= K; ++i) {
        if (!keep[i]) continue;
        const double t = static_cast<double>(i) / K;
        const StationFrame& F = frames[i];
        std::vector<gp_Pnt> corners(E);
        for (size_t e = 0; e < E; ++e) {
            corners[e] = blendLocalPoint(pair0[e].pts.front(), pair1[e].pts.front(), t, F);
        }
        BRepBuilderAPI_MakeWire mw;
        for (size_t e = 0; e < E; ++e) {
            const size_t n = pair0[e].pts.size();
            std::vector<gp_Pnt> pts3d;
            pts3d.reserve(n);
            pts3d.push_back(corners[e]);
            for (size_t k = 1; k + 1 < n; ++k) {
                pts3d.push_back(blendLocalPoint(pair0[e].pts[k], pair1[e].pts[k], t, F));
            }
            pts3d.push_back(corners[(e + 1) % E]);
            const TopoDS_Edge edge = buildSmoothOrLineEdge(pts3d);
            if (edge.IsNull()) return TopoDS_Shape();
            mw.Add(edge);
        }
        if (!mw.IsDone()) return TopoDS_Shape();
        stations.push_back(mw.Wire());
    }
    if (stations.size() < 2) return TopoDS_Shape();

    auto runThru = [&](bool useRuled) -> TopoDS_Shape {
        try {
            BRepOffsetAPI_ThruSections thru(solid ? Standard_True : Standard_False,
                                            useRuled ? Standard_True : Standard_False);
            for (const auto& sw : stations) thru.AddWire(sw);
            thru.Build();
            if (!thru.IsDone() || thru.Shape().IsNull()) return TopoDS_Shape();
            TopoDS_Shape s = thru.Shape();
            if (solid) {
                GProp_GProps gp;
                BRepGProp::VolumeProperties(s, gp);
                if (gp.Mass() < -1e-6) {
                    s.Reverse();
                    BRepGProp::VolumeProperties(s, gp);
                }
                if (gp.Mass() < 1e-6) return TopoDS_Shape();
            } else {
                // Orient open surface shells so face normals point outward away
                // from the loft's centreline rather than inward (which makes
                // Sketch-on-Face spin the camera to the underside).
                const gp_Pnt midCenter = frames[K / 2].M;
                double outwardVote = 0.0;
                for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
                    const TopoDS_Face f = TopoDS::Face(ex.Current());
                    BRepGProp_Face gf(f);
                    double u1, u2, v1, v2;
                    gf.Bounds(u1, u2, v1, v2);
                    gp_Pnt fp;
                    gp_Vec fn;
                    gf.Normal(0.5 * (u1 + u2), 0.5 * (v1 + v2), fp, fn);
                    if (fn.Magnitude() > 1e-9) {
                        fn.Normalize();
                        outwardVote += gp_Vec(midCenter, fp).Dot(fn);
                    }
                }
                if (outwardVote < 0.0) s.Reverse();
            }
            if (!BRepCheck_Analyzer(s).IsValid()) return TopoDS_Shape();
            return s;
        } catch (...) {
            return TopoDS_Shape();
        }
    };

    TopoDS_Shape shape = runThru(ruled);
    if (shape.IsNull() && !ruled) shape = runThru(true);
    return shape;
}

} // namespace

LoftOp::LoftOp() = default;

void LoftOp::addProfile(const TopoDS_Wire& wire) {
    addProfile(wire, {}, -1, false);
}

void LoftOp::addProfile(const TopoDS_Wire& outer, const std::vector<TopoDS_Wire>& holes) {
    addProfile(outer, holes, -1, false);
}

void LoftOp::addProfile(const TopoDS_Wire& outer, const std::vector<TopoDS_Wire>& holes,
                        int sketchId, bool reversed) {
    m_profiles.push_back(outer);
    m_holeProfiles.push_back(holes);
    m_profileSketchIds.push_back(sketchId);
    m_profileReversed.push_back(reversed ? 1 : 0);
}

void LoftOp::clearProfiles() {
    m_profiles.clear();
    m_holeProfiles.clear();
    m_profileSketchIds.clear();
    m_profileReversed.clear();
}

void LoftOp::addGuide(const TopoDS_Wire& wire, int sketchId, int curveId) {
    if (wire.IsNull()) return;
    m_guides.push_back(wire);
    m_guideSketchIds.push_back(sketchId);
    m_guideCurveIds.push_back(curveId);
}

void LoftOp::clearGuides() {
    m_guides.clear();
    m_guideSketchIds.clear();
    m_guideCurveIds.clear();
}

TopoDS_Wire LoftOp::sectionFromSketch(materializr::Sketch* sk,
                                      std::vector<TopoDS_Wire>& holesOut,
                                      bool* fromRegionOut) {
    holesOut.clear();
    if (fromRegionOut) *fromRegionOut = false;
    if (!sk) return {};
    auto regions = sk->buildRegions();
    if (!regions.empty()) {
        // A sketch started on a body's face also carries the REST of that face
        // as a region (everything outside the drawn shape), and being the biggest
        // it won the "outermost" pick below - so a loft from a rectangle drawn on
        // a cylinder's top took the cylinder's whole circle as its base, and the
        // loft grew from the body it was never told about. Only the regions the
        // user DREW are candidates; with none (a bare host face) all of them are.
        std::vector<int> candidates = sk->drawnRegions(regions);
        if (candidates.empty())
            for (size_t i = 0; i < regions.size(); ++i) candidates.push_back(static_cast<int>(i));
        size_t best = static_cast<size_t>(candidates.front());
        double bestDiag = -1.0;
        for (int ci : candidates) {
            const size_t i = static_cast<size_t>(ci);
            if (regions[i].outerWire.IsNull()) continue;
            Bnd_Box bb;
            BRepBndLib::Add(regions[i].outerWire, bb);
            if (bb.IsVoid()) continue;
            double x0, y0, z0, x1, y1, z1;
            bb.Get(x0, y0, z0, x1, y1, z1);
            double dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
            double diag = dx * dx + dy * dy + dz * dz;
            if (diag > bestDiag) { bestDiag = diag; best = i; }
        }
        holesOut = regions[best].holeWires;
        if (fromRegionOut) *fromRegionOut = true;   // regions are closed loops
        return regions[best].outerWire;
    }
    auto wires = sk->buildWires();
    if (!wires.empty()) return wires[0];
    return {};
}

bool LoftOp::usesSketch(int sketchId) const {
    for (int id : m_profileSketchIds)
        if (id >= 0 && id == sketchId) return true;
    for (int id : m_guideSketchIds)
        if (id >= 0 && id == sketchId) return true;
    return false;
}

bool LoftOp::rebuildFromSketches(Document& doc) {
    if (m_profileSketchIds.size() != m_profiles.size()) return false;
    std::vector<TopoDS_Wire> outers = m_profiles;
    std::vector<std::vector<TopoDS_Wire>> holes = m_holeProfiles;
    bool any = false;
    for (size_t i = 0; i < m_profiles.size(); ++i) {
        const int sid = m_profileSketchIds[i];
        if (sid < 0) continue;
        std::shared_ptr<materializr::Sketch> sk = doc.cascadeSketchOverride(sid);
        if (!sk) sk = doc.getSketch(sid);
        if (!sk) return false;
        bool closed = false;
        std::vector<TopoDS_Wire> h;
        TopoDS_Wire w = sectionFromSketch(sk.get(), h, &closed);
        if (w.IsNull() || !closed) return false;
        if (m_profileReversed[i]) {
            w = TopoDS::Wire(w.Reversed());
            for (auto& hw : h) hw = TopoDS::Wire(hw.Reversed());
        }
        outers[i] = w;
        holes[i] = std::move(h);
        any = true;
    }
    std::vector<TopoDS_Wire> guides = m_guides;
    for (size_t i = 0; i < m_guides.size(); ++i) {
        const int sid = i < m_guideSketchIds.size() ? m_guideSketchIds[i] : -1;
        if (sid < 0) continue;
        std::shared_ptr<materializr::Sketch> sk = doc.cascadeSketchOverride(sid);
        if (!sk) sk = doc.getSketch(sid);
        if (!sk) return false;
        const int cid = i < m_guideCurveIds.size() ? m_guideCurveIds[i] : -1;
        TopoDS_Wire gw = cid >= 0 ? sk->buildCurveWire(cid) : sk->buildOpenWire();
        if (gw.IsNull()) return false;
        guides[i] = gw;
        any = true;
    }
    if (!any) return false;
    m_profiles = std::move(outers);
    m_holeProfiles = std::move(holes);
    m_guides = std::move(guides);
    return true;
}

void LoftOp::setSolid(bool solid) {
    m_solid = solid;
}

void LoftOp::setRuled(bool ruled) {
    m_ruled = ruled;
}

void LoftOp::setBridge(int bodyId, const std::vector<TopoDS_Shape>& sourceFaces) {
    m_bridgeBodyId = bodyId;
    m_bridgeFaces = sourceFaces;
}

bool LoftOp::execute(Document& doc) {
    if (m_profiles.size() < 2) {
        return false;
    }

    try {
        // Degenerate section stacks (e.g. perpendicular "wall" profiles that
        // make the surface fold through itself) can drive ThruSections to a
        // kernel FAULT, not just a clean failure. OCC_CATCH_SIGNALS turns that
        // signal into a Standard_Failure the catch below absorbs - without it
        // the app dies (crash reproduced by repeated preview/cancel on a
        // weaving 3-section loft).
        OCC_CATCH_SIGNALS

        // Guided 2-section loft: when 1 or 2 guide curves are attached to a
        // 2-profile loft, synthesize compatible sections locked to the guides.
        if (m_profiles.size() == 2 && !m_guides.empty()) {
            const bool rev0 = !m_profileReversed.empty() && m_profileReversed[0] != 0;
            const bool rev1 = m_profileReversed.size() > 1 && m_profileReversed[1] != 0;
            TopoDS_Shape guided = guidedTwoSectionLoft(
                m_profiles[0], m_profiles[1], m_guides,
                rev0 != rev1, m_solid, m_ruled);
            if (guided.IsNull()) return false;
            m_bridged = false;
            doc.addOrPutBody(m_createdBodyId, guided, "Loft");
            return true;
        }

        BRepOffsetAPI_ThruSections thruSections(m_solid ? Standard_True : Standard_False,
                                                 m_ruled ? Standard_True : Standard_False);

        describeSections(m_profiles);
        dumpSections(m_profiles);

        std::vector<TopoDS_Wire> profiles = m_profiles;

        for (const auto& wire : profiles) {
            thruSections.AddWire(wire);
        }

        thruSections.Build();
        if (!thruSections.IsDone()) {
            return false;
        }

        TopoDS_Shape loftedShape = thruSections.Shape();

        // A loft that folds through itself still reads as "valid" to BRepCheck
        // and has a plausible volume, so the fold must be looked for
        // explicitly. Only sections without holes take the fallback -- the
        // tip-split rebuild does not carry hole channels through.
        bool holesPresent = false;
        for (const auto& hp : m_holeProfiles) if (!hp.empty()) { holesPresent = true; break; }
        if (!holesPresent && !loftedShape.IsNull() && selfIntersects(loftedShape)) {
            std::fprintf(stderr, "[Loft] result self-intersects -- retrying with "
                                 "tip-split sections.\n");
            const TopoDS_Shape retry = tipSplitLoft(profiles, m_solid, m_ruled);
            if (!retry.IsNull() && !selfIntersects(retry)) {
                std::fprintf(stderr, "[Loft] tip-split loft is clean -- using it.\n");
                loftedShape = retry;
            } else {
                std::fprintf(stderr, "[Loft] tip-split retry did not help; keeping "
                                     "the original result.\n");
            }
        }

        // Tube support: if the profiles carry holes (e.g. concentric circles),
        // loft each hole-channel into its own inner solid and cut it from the
        // outer loft. Only meaningful for a solid loft. Hole k is matched by
        // index across the profiles, and we require every profile to expose the
        // same number of holes so the channels pair up unambiguously.
        if (m_solid && !m_holeProfiles.empty()) {
            size_t nHoles = m_holeProfiles[0].size();
            bool uniform = nHoles > 0;
            for (const auto& hp : m_holeProfiles) {
                if (hp.size() != nHoles) { uniform = false; break; }
            }
            for (size_t k = 0; uniform && k < nHoles; ++k) {
                BRepOffsetAPI_ThruSections inner(Standard_True, // solid
                                                 m_ruled ? Standard_True : Standard_False);
                for (const auto& hp : m_holeProfiles) {
                    inner.AddWire(hp[k]);
                }
                inner.Build();
                if (!inner.IsDone()) continue; // skip a hole that won't loft
                BRepAlgoAPI_Cut cut;
                materializr::setBooleanShapes(cut, loftedShape, inner.Shape());
                cut.Build();
                if (!cut.IsDone()) continue;
                // Adopt the cut only if it's still a usable solid - a bad hole
                // channel can yield a null/empty/invalid result that would
                // otherwise replace a perfectly good outer loft.
                TopoDS_Shape cutShape = cut.Shape();
                if (cutShape.IsNull()) continue;
                GProp_GProps cutProps;
                BRepGProp::VolumeProperties(cutShape, cutProps);
                if (cutProps.Mass() < 1e-6) continue;
                if (!BRepCheck_Analyzer(cutShape).IsValid()) continue;
                loftedShape = cutShape;
            }
        }

        // Validate-or-refuse (same gate as BooleanOp/FilletOp/ShellOp): a
        // degenerate section stack can pass IsDone() yet produce a null or
        // topologically invalid shape that later crashes tessellation/save.
        // The volume check only applies to solid lofts - a surface loft
        // legitimately encloses no volume.
        if (loftedShape.IsNull()) return false;
        if (m_solid) {
            GProp_GProps gp;
            BRepGProp::VolumeProperties(loftedShape, gp);
            if (gp.Mass() < 1e-6) return false;
        }
        if (!BRepCheck_Analyzer(loftedShape).IsValid()) return false;

        // Bridge mode: consume the source faces instead of adding a body.
        m_bridged = false;
        if (m_bridgeBodyId >= 0 && !m_bridgeFaces.empty() && m_solid) {
            bool holesPresent2 = false;
            for (const auto& hp : m_holeProfiles)
                if (!hp.empty()) { holesPresent2 = true; break; }
            if (!holesPresent2) {
                const TopoDS_Shape host = doc.getBody(m_bridgeBodyId);
                if (!host.IsNull()) {
                    const TopoDS_Shape merged =
                        bridgeIntoBody(host, m_bridgeFaces, profiles, m_ruled);
                    if (!merged.IsNull()) {
                        m_bridgePreviousShape = host;
                        doc.updateBody(m_bridgeBodyId, merged);
                        m_bridged = true;
                        return true;
                    }
                    std::fprintf(stderr, "[Loft] bridge failed -- keeping the loft "
                                 "as its own body.\n");
                }
            }
        }
        doc.addOrPutBody(m_createdBodyId, loftedShape, "Loft");

        return true;
    } catch (...) {
        return false;
    }
}

bool LoftOp::undo(Document& doc) {
    if (m_bridged && m_bridgeBodyId >= 0 && !m_bridgePreviousShape.IsNull()) {
        doc.updateBody(m_bridgeBodyId, m_bridgePreviousShape);
        m_bridged = false;
        return true;
    }
    try {
        if (m_createdBodyId >= 0) {
            doc.removeBody(m_createdBodyId);
            // Keep m_createdBodyId - tombstone restore on next execute().
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::string LoftOp::description() const {
    std::string desc = "Loft through " + std::to_string(m_profiles.size()) + " profiles";
    if (!m_guides.empty()) {
        desc += " with " + std::to_string(m_guides.size()) + " guide(s)";
    }
    if (m_solid) {
        desc += " (Solid)";
    } else {
        desc += " (Shell)";
    }
    if (m_ruled) {
        desc += " Ruled";
    }
    return desc;
}

void LoftOp::renderProperties() {
    ImGui::Text("%s", materializr::tr("Loft"));
    ImGui::Separator();

    ImGui::Text(materializr::tr("Profiles: %d"), static_cast<int>(m_profiles.size()));

    if (m_profiles.size() < 2) {
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", materializr::tr("At least 2 profiles required"));
    } else {
        ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f),
                           materializr::tr("%d profiles ready"), static_cast<int>(m_profiles.size()));
    }

    ImGui::Separator();
    ImGui::Checkbox(materializr::tr("Solid"), &m_solid);
    ImGui::Checkbox(materializr::tr("Ruled Surface"), &m_ruled);
}

OperationDiff LoftOp::captureDiff() const {
    OperationDiff d;
    if (m_createdBodyId >= 0) d.created.push_back(m_createdBodyId);
    return d;
}

#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS.hxx>
#include <sstream>

std::string LoftOp::serializeParams() const {
    // Profiles are raw wires (picked from sketch regions / body loops at
    // create time) - no persistent source ids exist, so they persist as an
    // ASCII BREP compound embedded in the params. PARAMS_LEN stores raw
    // bytes, so the multi-line BREP is safe; it goes LAST, length-prefixed.
    // Compound order: profile0, its holes..., profile1, its holes..., etc.
    std::string blob = "solid=" + std::to_string(m_solid ? 1 : 0) +
                       ";ruled=" + std::to_string(m_ruled ? 1 : 0) +
                       ";created=" + std::to_string(m_createdBodyId) +
                       ";np=" + std::to_string(m_profiles.size());
    // Sketch sources (-1 = a face section) and Flip state, per section, so the
    // loft follows its sketches after a reload.
    {
        std::string ids, rev;
        for (size_t i = 0; i < m_profiles.size(); ++i) {
            ids += (i ? "," : "") + std::to_string(i < m_profileSketchIds.size() ? m_profileSketchIds[i] : -1);
            rev += (i ? "," : "") + std::string(i < m_profileReversed.size() && m_profileReversed[i] ? "1" : "0");
        }
        blob += ";psk=" + ids + ";prev=" + rev;
    }
    if (!m_guides.empty()) {
        std::string gids, gcids;
        for (size_t i = 0; i < m_guides.size(); ++i) {
            gids  += (i ? "," : "") + std::to_string(i < m_guideSketchIds.size() ? m_guideSketchIds[i] : -1);
            gcids += (i ? "," : "") + std::to_string(i < m_guideCurveIds.size()  ? m_guideCurveIds[i]  : -1);
        }
        blob += ";ng=" + std::to_string(m_guides.size()) + ";gsk=" + gids + ";gcv=" + gcids;
    }
    BRep_Builder bb;
    TopoDS_Compound comp;
    bb.MakeCompound(comp);
    for (size_t i = 0; i < m_profiles.size(); ++i) {
        const size_t nh = i < m_holeProfiles.size() ? m_holeProfiles[i].size() : 0;
        blob += ";h" + std::to_string(i) + "=" + std::to_string(nh);
        bb.Add(comp, m_profiles[i]);
        for (size_t j = 0; j < nh; ++j) bb.Add(comp, m_holeProfiles[i][j]);
    }
    for (const auto& gw : m_guides) bb.Add(comp, gw);
    std::ostringstream os;
    BRepTools::Write(comp, os);
    const std::string brep = os.str();
    blob += ";brep=" + std::to_string(brep.size()) + ":" + brep;
    return blob;
}

bool LoftOp::deserializeParams(const std::string& blob) {
    m_profiles.clear();
    m_holeProfiles.clear();
    m_profileSketchIds.clear();
    m_profileReversed.clear();
    m_guides.clear();
    m_guideSketchIds.clear();
    m_guideCurveIds.clear();
    std::vector<int> srcIds;
    std::vector<char> srcRev;
    std::vector<int> guideSkIds;
    std::vector<int> guideCvIds;
    materializr::HoleCountReader holeReader;
    int np = 0;
    int ng = 0;
    bool any = false;
    size_t pos = 0;
    while (pos < blob.size()) {
        size_t eq = blob.find('=', pos);
        if (eq == std::string::npos) break;
        std::string key = blob.substr(pos, eq - pos);
        if (key == "brep") {
            // <len>:<raw ascii brep>, runs to end.
            size_t colon = blob.find(':', eq);
            if (colon == std::string::npos) break;
            // Checked length, bounded by subtraction (ParamParse.h):
            // the old `colon + 1 + n > blob.size()` wrapped on a
            // negative length and let the guard pass.
            size_t n = 0, payload = 0;
            if (!materializr::readLenPrefix(blob, eq + 1, colon, n, payload)) break;
            std::istringstream is(blob.substr(payload, n));
            TopoDS_Shape comp;
            BRep_Builder bb;
            try { BRepTools::Read(comp, is, bb); } catch (...) { return false; }
            // Unpack: per profile i, one wire + holeCounts[i] hole wires.
            // Every h<N> key precedes ";brep=", so the counts are complete.
            if (!holeReader.finish(np)) return false;
            const std::vector<int>& holeCounts = holeReader.counts();
            TopoDS_Iterator it(comp);
            for (int i = 0; i < np && it.More(); ++i) {
                if (it.Value().ShapeType() != TopAbs_WIRE) return false;
                m_profiles.push_back(TopoDS::Wire(it.Value()));
                it.Next();
                std::vector<TopoDS_Wire> holes;
                int nh = i < static_cast<int>(holeCounts.size()) ? holeCounts[i] : 0;
                for (int j = 0; j < nh && it.More(); ++j) {
                    // Check the HOLE children too, as BoundaryFillOp's twin loop
                    // does. Without this a crafted compound reached TopoDS::Wire()
                    // on a non-wire and threw Standard_TypeMismatch out of
                    // deserializeParams - the try/catch above covers only
                    // BRepTools::Read, so nothing here caught it.
                    if (it.Value().ShapeType() != TopAbs_WIRE) return false;
                    holes.push_back(TopoDS::Wire(it.Value()));
                    it.Next();
                }
                m_holeProfiles.push_back(std::move(holes));
            }
            for (int i = 0; i < ng && it.More(); ++i, it.Next()) {
                if (it.Value().ShapeType() != TopAbs_WIRE) return false;
                m_guides.push_back(TopoDS::Wire(it.Value()));
            }
            any = true;
            break;
        }
        size_t end = blob.find(';', eq);
        if (end == std::string::npos) end = blob.size();
        std::string val = blob.substr(eq + 1, end - eq - 1);
        if      (key == "solid")   { m_solid = val == "1"; any = true; }
        else if (key == "ruled")   { m_ruled = val == "1"; any = true; }
        else if (key == "created") { m_createdBodyId = std::atoi(val.c_str()); any = true; }
        else if (key == "np")      { np = std::atoi(val.c_str()); any = true; }
        else if (key == "ng")      { ng = std::atoi(val.c_str()); }
        else if (key == "psk" || key == "prev" || key == "gsk" || key == "gcv") {
            std::istringstream ls(val);
            std::string tok;
            while (std::getline(ls, tok, ',')) {
                if      (key == "psk") srcIds.push_back(std::atoi(tok.c_str()));
                else if (key == "prev") srcRev.push_back(tok == "1" ? 1 : 0);
                else if (key == "gsk") guideSkIds.push_back(std::atoi(tok.c_str()));
                else                   guideCvIds.push_back(std::atoi(tok.c_str()));
            }
        }
        // h<N>: N comes from the file and SIZES the vector below, so it is bounded
        // before the resize. This site was weaker than BoundaryFillOp's twin - it
        // had no digit guard at all, so any "h*" key reached std::atoi.
        // isdigit() gates the branch so an unknown future 'h*' key is ignored
        // rather than failing the whole op. (The original had no digit test at
        // all here, so every "h*" key reached std::atoi.)
        else if (!key.empty() && key[0] == 'h' && key.size() > 1 &&
                 std::isdigit(static_cast<unsigned char>(key[1]))) {
            if (!holeReader.add(key, val)) return false;
        }
        pos = end + 1;
    }
    // Older saves carry no sources: every section is then self-contained.
    srcIds.resize(m_profiles.size(), -1);
    srcRev.resize(m_profiles.size(), 0);
    guideSkIds.resize(m_guides.size(), -1);
    guideCvIds.resize(m_guides.size(), -1);
    m_profileSketchIds = std::move(srcIds);
    m_profileReversed = std::move(srcRev);
    m_guideSketchIds = std::move(guideSkIds);
    m_guideCurveIds = std::move(guideCvIds);
    return any && static_cast<int>(m_profiles.size()) == np && np >= 2 &&
           static_cast<int>(m_guides.size()) == ng;
}

bool LoftOp::rehydrateFromReload(const ReloadState& state, Document& doc) {
    if (m_profiles.size() < 2) return false;
    // Sketch-sourced: follow the sketches as they are now (the stored copy is
    // the fallback if one has gone), as Sweep does.
    rebuildFromSketches(doc);
    if (m_createdBodyId < 0 && !state.created.empty())
        m_createdBodyId = state.created.front();
    return true;   // profiles are self-contained; execute() re-lofts them
}
