#include "NurbsSculpt.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Curve.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <GeomConvert.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_Surface.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Shape.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace materializr {
namespace sculpt {

namespace {

int clampCount(int n) { return std::max(2, std::min(50, n)); }
int degreeForCount(int n) { return std::min(3, n - 1); }

// Clamped uniform flat knot vector on [0, 1] of length n + p + 1.
std::vector<double> makeFlatKnots(int n, int p) {
    const int kDistinct = n - p + 1;
    std::vector<double> flat;
    flat.reserve(static_cast<size_t>(n + p + 1));
    for (int i = 0; i <= p; ++i) flat.push_back(0.0);
    for (int k = 1; k < kDistinct - 1; ++k)
        flat.push_back(static_cast<double>(k) / static_cast<double>(kDistinct - 1));
    for (int i = 0; i <= p; ++i) flat.push_back(1.0);
    return flat;
}

std::vector<double> makeGreville(int n, int p) {
    const auto flat = makeFlatKnots(n, p);
    std::vector<double> g(static_cast<size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) {
        double sum = 0.0;
        for (int r = 1; r <= p; ++r) sum += flat[static_cast<size_t>(i + r)];
        g[static_cast<size_t>(i)] = sum / static_cast<double>(p);
    }
    if (n >= 1) g.front() = 0.0;
    if (n >= 2) g.back() = 1.0;
    return g;
}

// Evaluate all `n` B-spline basis functions of degree `p` at `t in [0, 1]`.
std::vector<double> evalBasis(int n, int p, const std::vector<double>& U, double t) {
    std::vector<double> N(static_cast<size_t>(n), 0.0);
    if (t <= 0.0) { N.front() = 1.0; return N; }
    if (t >= 1.0) { N.back() = 1.0; return N; }
    for (int i = 0; i < n; ++i) {
        if (t >= U[static_cast<size_t>(i)] && t < U[static_cast<size_t>(i + 1)])
            N[static_cast<size_t>(i)] = 1.0;
    }
    for (int d = 1; d <= p; ++d) {
        std::vector<double> next(static_cast<size_t>(n), 0.0);
        for (int i = 0; i < n; ++i) {
            double v = 0.0;
            const double d1 = U[static_cast<size_t>(i + d)] - U[static_cast<size_t>(i)];
            if (d1 > 1e-14)
                v += ((t - U[static_cast<size_t>(i)]) / d1) * N[static_cast<size_t>(i)];
            const double d2 = U[static_cast<size_t>(i + d + 1)] - U[static_cast<size_t>(i + 1)];
            if (d2 > 1e-14 && i + 1 < n)
                v += ((U[static_cast<size_t>(i + d + 1)] - t) / d2) * N[static_cast<size_t>(i + 1)];
            next[static_cast<size_t>(i)] = v;
        }
        N.swap(next);
    }
    return N;
}

// Invert a small n x n matrix via Gauss-Jordan elimination with partial pivoting.
bool invertMatrix(int n, std::vector<double> A, std::vector<double>& inv) {
    inv.assign(static_cast<size_t>(n * n), 0.0);
    for (int i = 0; i < n; ++i) inv[static_cast<size_t>(i * n + i)] = 1.0;

    for (int col = 0; col < n; ++col) {
        int piv = col;
        double best = std::abs(A[static_cast<size_t>(col * n + col)]);
        for (int r = col + 1; r < n; ++r) {
            double v = std::abs(A[static_cast<size_t>(r * n + col)]);
            if (v > best) { best = v; piv = r; }
        }
        if (best < 1e-13) return false;
        if (piv != col) {
            for (int c = 0; c < n; ++c) {
                std::swap(A[static_cast<size_t>(col * n + c)], A[static_cast<size_t>(piv * n + c)]);
                std::swap(inv[static_cast<size_t>(col * n + c)], inv[static_cast<size_t>(piv * n + c)]);
            }
        }
        const double diag = A[static_cast<size_t>(col * n + col)];
        for (int c = 0; c < n; ++c) {
            A[static_cast<size_t>(col * n + c)] /= diag;
            inv[static_cast<size_t>(col * n + c)] /= diag;
        }
        for (int r = 0; r < n; ++r) {
            if (r == col) continue;
            const double f = A[static_cast<size_t>(r * n + col)];
            if (std::abs(f) < 1e-16) continue;
            for (int c = 0; c < n; ++c) {
                A[static_cast<size_t>(r * n + c)] -= f * A[static_cast<size_t>(col * n + c)];
                inv[static_cast<size_t>(r * n + c)] -= f * inv[static_cast<size_t>(col * n + c)];
            }
        }
    }
    return true;
}

// Build an OCCT Geom_BSplineSurface from an nu x nv pole grid over
// [uMin, uMax] x [vMin, vMax] with clamped uniform knots.
Handle(Geom_BSplineSurface) makeUniformBSpline(
    int nu, int nv,
    const std::vector<gp_Pnt>& poles,
    double uMin, double uMax, double vMin, double vMax)
{
    const int pu = degreeForCount(nu);
    const int pv = degreeForCount(nv);
    const int ku = nu - pu + 1;
    const int kv = nv - pv + 1;

    TColgp_Array2OfPnt arr(1, nu, 1, nv);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j)
            arr.SetValue(i + 1, j + 1, poles[static_cast<size_t>(i * nv + j)]);

    TColStd_Array1OfReal uKnots(1, ku);
    TColStd_Array1OfInteger uMults(1, ku);
    for (int k = 0; k < ku; ++k) {
        const double t = (ku > 1) ? static_cast<double>(k) / (ku - 1) : 0.0;
        uKnots.SetValue(k + 1, uMin + t * (uMax - uMin));
        uMults.SetValue(k + 1, (k == 0 || k == ku - 1) ? (pu + 1) : 1);
    }

    TColStd_Array1OfReal vKnots(1, kv);
    TColStd_Array1OfInteger vMults(1, kv);
    for (int k = 0; k < kv; ++k) {
        const double t = (kv > 1) ? static_cast<double>(k) / (kv - 1) : 0.0;
        vKnots.SetValue(k + 1, vMin + t * (vMax - vMin));
        vMults.SetValue(k + 1, (k == 0 || k == kv - 1) ? (pv + 1) : 1);
    }

    return new Geom_BSplineSurface(arr, uKnots, vKnots, uMults, vMults, pu, pv);
}

// Fit a clamped uniform nu x nv BSpline surface interpolating `samples[i*nv + j]`
// given at the Greville abscissae on [uMin, uMax] x [vMin, vMax].
bool fitGrevillePoles(int nu, int nv, const std::vector<gp_XYZ>& samples,
                      std::vector<gp_XYZ>& outPoles)
{
    const int pu = degreeForCount(nu);
    const int pv = degreeForCount(nv);
    const auto flatU = makeFlatKnots(nu, pu);
    const auto flatV = makeFlatKnots(nv, pv);
    const auto gU = makeGreville(nu, pu);
    const auto gV = makeGreville(nv, pv);

    std::vector<double> Bu(static_cast<size_t>(nu * nu), 0.0);
    for (int i = 0; i < nu; ++i) {
        const auto row = evalBasis(nu, pu, flatU, gU[static_cast<size_t>(i)]);
        for (int c = 0; c < nu; ++c) Bu[static_cast<size_t>(i * nu + c)] = row[static_cast<size_t>(c)];
    }
    std::vector<double> Bv(static_cast<size_t>(nv * nv), 0.0);
    for (int j = 0; j < nv; ++j) {
        const auto row = evalBasis(nv, pv, flatV, gV[static_cast<size_t>(j)]);
        for (int c = 0; c < nv; ++c) Bv[static_cast<size_t>(j * nv + c)] = row[static_cast<size_t>(c)];
    }

    std::vector<double> invU, invV;
    if (!invertMatrix(nu, Bu, invU) || !invertMatrix(nv, Bv, invV)) return false;

    // Step 1: tmp = invU * samples
    std::vector<gp_XYZ> tmp(static_cast<size_t>(nu * nv), gp_XYZ(0.0, 0.0, 0.0));
    for (int i = 0; i < nu; ++i) {
        for (int j = 0; j < nv; ++j) {
            gp_XYZ acc(0.0, 0.0, 0.0);
            for (int k = 0; k < nu; ++k) {
                const double w = invU[static_cast<size_t>(i * nu + k)];
                if (w != 0.0) acc += samples[static_cast<size_t>(k * nv + j)] * w;
            }
            tmp[static_cast<size_t>(i * nv + j)] = acc;
        }
    }

    // Step 2: outPoles = tmp * invV^T
    outPoles.assign(static_cast<size_t>(nu * nv), gp_XYZ(0.0, 0.0, 0.0));
    for (int i = 0; i < nu; ++i) {
        for (int j = 0; j < nv; ++j) {
            gp_XYZ acc(0.0, 0.0, 0.0);
            for (int k = 0; k < nv; ++k) {
                const double w = invV[static_cast<size_t>(j * nv + k)];
                if (w != 0.0) acc += tmp[static_cast<size_t>(i * nv + k)] * w;
            }
            outPoles[static_cast<size_t>(i * nv + j)] = acc;
        }
    }
    return true;
}

// Evaluate a displacement grid directly at normalized (u, v) in [0, 1]^2
// using precomputed flat knot vectors (keeps high-density resamples fast).
gp_Vec evalDeltaNormalized(int nu, int nv, int pu, int pv,
                           const std::vector<double>& flatU,
                           const std::vector<double>& flatV,
                           const std::vector<gp_Vec>& deltas,
                           double uNorm, double vNorm)
{
    const auto Nu = evalBasis(nu, pu, flatU, uNorm);
    const auto Nv = evalBasis(nv, pv, flatV, vNorm);
    gp_XYZ acc(0.0, 0.0, 0.0);
    for (int i = 0; i < nu; ++i) {
        if (Nu[static_cast<size_t>(i)] == 0.0) continue;
        for (int j = 0; j < nv; ++j) {
            const double w = Nu[static_cast<size_t>(i)] * Nv[static_cast<size_t>(j)];
            if (w != 0.0) acc += deltas[static_cast<size_t>(i * nv + j)].XYZ() * w;
        }
    }
    return gp_Vec(acc);
}

// True if `face` has a single outer wire whose edges all lie on the 4 UV
// parameter boundaries (no inner holes, no interior trim curves).
bool isUntrimmedRectangular(const TopoDS_Face& face) {
    double u1, u2, v1, v2;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    const double du = std::max(1e-9, u2 - u1);
    const double dv = std::max(1e-9, v2 - v1);

    int wireCount = 0;
    for (TopExp_Explorer wx(face, TopAbs_WIRE); wx.More(); wx.Next()) ++wireCount;
    if (wireCount != 1) return false;

    int sidesHit = 0;
    for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
        const TopoDS_Edge e = TopoDS::Edge(ex.Current());
        if (BRep_Tool::Degenerated(e)) continue;
        double f0, f1;
        Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, face, f0, f1);
        if (pc.IsNull()) return false;
        // Check 5 sample points along the edge; all must stay on one UV side.
        bool onSide[4] = {true, true, true, true};
        const double tolU = 1e-3 * du;
        const double tolV = 1e-3 * dv;
        for (int s = 0; s <= 4; ++s) {
            const double t = f0 + (f1 - f0) * (s / 4.0);
            const gp_Pnt2d p = pc->Value(t);
            if (std::abs(p.X() - u1) > tolU) onSide[0] = false;
            if (std::abs(p.X() - u2) > tolU) onSide[1] = false;
            if (std::abs(p.Y() - v1) > tolV) onSide[2] = false;
            if (std::abs(p.Y() - v2) > tolV) onSide[3] = false;
        }
        int matched = -1;
        for (int k = 0; k < 4; ++k) if (onSide[k]) { matched = k; break; }
        if (matched < 0) return false;
        sidesHit |= (1 << matched);
    }
    return sidesHit == 0xF;
}

// Add a BSpline displacement surface `deltaBS` (defined on [uMin, uMax] x [vMin, vMax])
// onto `origSurf` over [uMin, uMax] x [vMin, vMax].
// Non-rational surfaces use exact knot-unified pole addition (machine precision).
// Rational surfaces (cylinders/spheres/cones/tori) use 21x21 Greville surface
// interpolation preserving the exact UV domain [uMin, uMax] x [vMin, vMax].
Handle(Geom_BSplineSurface) addDeltaToSurface(
    const Handle(Geom_Surface)& origSurf,
    double uMin, double uMax, double vMin, double vMax,
    const Handle(Geom_BSplineSurface)& deltaBS)
{
    if (origSurf.IsNull() || deltaBS.IsNull()) return Handle(Geom_BSplineSurface)();
    try {
        Handle(Geom_RectangularTrimmedSurface) trimmed =
            new Geom_RectangularTrimmedSurface(origSurf, uMin, uMax, vMin, vMax);
        Handle(Geom_BSplineSurface) origBS = GeomConvert::SurfaceToBSplineSurface(trimmed);
        if (!origBS.IsNull() && !origBS->IsURational() && !origBS->IsVRational()) {
            Handle(Geom_BSplineSurface) outBS =
                Handle(Geom_BSplineSurface)::DownCast(origBS->Copy());
            Handle(Geom_BSplineSurface) dBS =
                Handle(Geom_BSplineSurface)::DownCast(deltaBS->Copy());

            const int degU = std::max(outBS->UDegree(), dBS->UDegree());
            const int degV = std::max(outBS->VDegree(), dBS->VDegree());
            outBS->IncreaseDegree(degU, degV);
            dBS->IncreaseDegree(degU, degV);

            // Insert knots mutually so both surfaces share identical knot vectors.
            auto syncKnots = [](Handle(Geom_BSplineSurface)& a,
                                Handle(Geom_BSplineSurface)& b) {
                {
                    TColStd_Array1OfReal kuA(1, a->NbUKnots());
                    TColStd_Array1OfInteger muA(1, a->NbUKnots());
                    a->UKnots(kuA); a->UMultiplicities(muA);
                    TColStd_Array1OfReal kuB(1, b->NbUKnots());
                    TColStd_Array1OfInteger muB(1, b->NbUKnots());
                    b->UKnots(kuB); b->UMultiplicities(muB);
                    a->InsertUKnots(kuB, muB, 1e-9, Standard_False);
                    b->InsertUKnots(kuA, muA, 1e-9, Standard_False);
                }
                {
                    TColStd_Array1OfReal kvA(1, a->NbVKnots());
                    TColStd_Array1OfInteger mvA(1, a->NbVKnots());
                    a->VKnots(kvA); a->VMultiplicities(mvA);
                    TColStd_Array1OfReal kvB(1, b->NbVKnots());
                    TColStd_Array1OfInteger mvB(1, b->NbVKnots());
                    b->VKnots(kvB); b->VMultiplicities(mvB);
                    a->InsertVKnots(kvB, mvB, 1e-9, Standard_False);
                    b->InsertVKnots(kvA, mvA, 1e-9, Standard_False);
                }
            };
            syncKnots(outBS, dBS);

            if (outBS->NbUPoles() == dBS->NbUPoles() &&
                outBS->NbVPoles() == dBS->NbVPoles()) {
                for (int i = 1; i <= outBS->NbUPoles(); ++i) {
                    for (int j = 1; j <= outBS->NbVPoles(); ++j) {
                        const gp_Pnt p = outBS->Pole(i, j);
                        const gp_Pnt d = dBS->Pole(i, j);
                        outBS->SetPole(i, j, p.Translated(gp_Vec(d.XYZ())));
                    }
                }
                return outBS;
            }
        }
    } catch (...) {
        // Fall through to rational/sampled path.
    }

    // Rational or fallback path: uniform 21x21 Greville interpolation on [uMin, uMax] x [vMin, vMax]
    // keeps exact 1-to-1 UV parameterization with origSurf.
    try {
        const int nU = 21;
        const int nV = 21;
        const auto gU = makeGreville(nU, 3);
        const auto gV = makeGreville(nV, 3);
        std::vector<gp_XYZ> samples(static_cast<size_t>(nU * nV));
        for (int i = 0; i < nU; ++i) {
            const double u = uMin + gU[static_cast<size_t>(i)] * (uMax - uMin);
            for (int j = 0; j < nV; ++j) {
                const double v = vMin + gV[static_cast<size_t>(j)] * (vMax - vMin);
                const gp_Pnt p0 = origSurf->Value(u, v);
                const gp_Pnt dp = deltaBS->Value(u, v);
                samples[static_cast<size_t>(i * nV + j)] = p0.XYZ() + dp.XYZ();
            }
        }
        std::vector<gp_XYZ> polesXYZ;
        if (!fitGrevillePoles(nU, nV, samples, polesXYZ)) return Handle(Geom_BSplineSurface)();
        std::vector<gp_Pnt> poles;
        poles.reserve(polesXYZ.size());
        for (const auto& q : polesXYZ) poles.emplace_back(q);
        return makeUniformBSpline(nU, nV, poles, uMin, uMax, vMin, vMax);
    } catch (...) {
        return Handle(Geom_BSplineSurface)();
    }
}

// Rebuild `origFace` onto `newSurf` preserving trim wires (for trimmed faces)
// or using exact UV bounds (for untrimmed rectangular faces) and orientation.
TopoDS_Face rebuildFaceOnSurface(const TopoDS_Face& origFace,
                                 const Handle(Geom_BSplineSurface)& newSurf,
                                 bool untrimmed)
{
    if (newSurf.IsNull()) return TopoDS_Face();
    if (untrimmed) {
        BRepBuilderAPI_MakeFace mk(newSurf, 1e-6);
        if (!mk.IsDone()) return TopoDS_Face();
        TopoDS_Face nf = mk.Face();
        if (origFace.Orientation() == TopAbs_REVERSED) nf.Reverse();
        return nf;
    }

    // Trimmed face: map every wire's 2D pcurves onto `newSurf` and build 3D curves.
    try {
        TopoDS_Wire outerOrig = BRepTools::OuterWire(origFace);
        auto mapWire = [&](const TopoDS_Wire& w) -> TopoDS_Wire {
            BRepBuilderAPI_MakeWire mw;
            for (TopExp_Explorer ex(w, TopAbs_EDGE); ex.More(); ex.Next()) {
                const TopoDS_Edge e = TopoDS::Edge(ex.Current());
                if (BRep_Tool::Degenerated(e)) continue;
                double f0, f1;
                Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, origFace, f0, f1);
                if (pc.IsNull()) continue;
                Handle(Geom2d_Curve) pcCopy = Handle(Geom2d_Curve)::DownCast(pc->Copy());
                BRepBuilderAPI_MakeEdge me(pcCopy, newSurf, f0, f1);
                if (!me.IsDone()) continue;
                TopoDS_Edge ne = me.Edge();
                if (e.Orientation() == TopAbs_REVERSED) ne.Reverse();
                mw.Add(ne);
            }
            if (!mw.IsDone()) return TopoDS_Wire();
            return mw.Wire();
        };

        TopoDS_Wire newOuter = mapWire(outerOrig);
        if (newOuter.IsNull()) return TopoDS_Face();

        BRepBuilderAPI_MakeFace mk(newSurf, newOuter, Standard_True);
        if (!mk.IsDone()) return TopoDS_Face();
        for (TopExp_Explorer wx(origFace, TopAbs_WIRE); wx.More(); wx.Next()) {
            const TopoDS_Wire w = TopoDS::Wire(wx.Current());
            if (w.IsSame(outerOrig)) continue;
            TopoDS_Wire nw = mapWire(w);
            if (!nw.IsNull()) mk.Add(nw);
        }
        TopoDS_Face nf = mk.Face();
        BRepLib::BuildCurves3d(nf);
        ShapeFix_Face sff(nf);
        sff.Perform();
        nf = sff.Face();
        if (origFace.Orientation() == TopAbs_REVERSED) nf.Reverse();
        return nf;
    } catch (...) {
        return TopoDS_Face();
    }
}

// Compute the 3D displacement of `targetFace` at a point along one of its
// boundary edges `edge` at edge parameter `t`.
bool evalDeltaOnTargetEdge(const TopoDS_Edge& edge, const TopoDS_Face& targetFace,
                           const Handle(Geom_BSplineSurface)& deltaBS,
                           double t, gp_Vec& outDisp)
{
    double f0, f1;
    Handle(Geom2d_Curve) pcA = BRep_Tool::CurveOnSurface(edge, targetFace, f0, f1);
    if (pcA.IsNull()) return false;
    const double tc = std::max(f0, std::min(f1, t));
    const gp_Pnt2d uv = pcA->Value(tc);
    outDisp = gp_Vec(deltaBS->Value(uv.X(), uv.Y()).XYZ());
    return true;
}

// Deform a 4-sided untrimmed neighbor face `nbFace` using exact Coons boundary
// displacement blending from moved edges/vertices of `targetFace`.
TopoDS_Face deformUntrimmedNeighbor(
    const TopoDS_Face& nbFace,
    const TopoDS_Face& targetFace,
    const Handle(Geom_BSplineSurface)& deltaBS,
    const TopTools_IndexedMapOfShape& movedEdges,
    const std::map<int, gp_Vec>& movedVertDisps,
    const TopTools_IndexedMapOfShape& bodyVerts,
    int gridHint)
{
    double bu1, bu2, bv1, bv2;
    BRepTools::UVBounds(nbFace, bu1, bu2, bv1, bv2);
    const double du = bu2 - bu1;
    const double dv = bv2 - bv1;
    if (du < 1e-9 || dv < 1e-9) return TopoDS_Face();

    Handle(Geom_Surface) nbSurf = BRep_Tool::Surface(nbFace);
    if (nbSurf.IsNull()) return TopoDS_Face();

    // Classify each edge of `nbFace` to one of the 4 UV sides:
    // 0: u = bu1, 1: u = bu2, 2: v = bv1, 3: v = bv2.
    struct SideEdge {
        TopoDS_Edge edge;
        Handle(Geom2d_Curve) pcB;
        double f0 = 0.0, f1 = 1.0;
        double s0 = 0.0, s1 = 1.0;  // normalized parameter along that side
        bool sharedWithTarget = false;
    };
    std::vector<SideEdge> sideEdges[4];
    gp_Vec cornerDisp[4] = {gp_Vec(0,0,0), gp_Vec(0,0,0), gp_Vec(0,0,0), gp_Vec(0,0,0)};
    // corner indices: 0=(0,0), 1=(1,0), 2=(0,1), 3=(1,1)

    const double tolU = 1e-3 * du;
    const double tolV = 1e-3 * dv;

    for (TopExp_Explorer ex(nbFace, TopAbs_EDGE); ex.More(); ex.Next()) {
        const TopoDS_Edge e = TopoDS::Edge(ex.Current());
        if (BRep_Tool::Degenerated(e)) continue;
        double f0, f1;
        Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, nbFace, f0, f1);
        if (pc.IsNull()) continue;

        const gp_Pnt2d pStart = pc->Value(f0);
        const gp_Pnt2d pMid   = pc->Value(0.5 * (f0 + f1));
        const gp_Pnt2d pEnd   = pc->Value(f1);

        int side = -1;
        if (std::abs(pMid.X() - bu1) <= tolU && std::abs(pStart.X() - bu1) <= tolU && std::abs(pEnd.X() - bu1) <= tolU) side = 0;
        else if (std::abs(pMid.X() - bu2) <= tolU && std::abs(pStart.X() - bu2) <= tolU && std::abs(pEnd.X() - bu2) <= tolU) side = 1;
        else if (std::abs(pMid.Y() - bv1) <= tolV && std::abs(pStart.Y() - bv1) <= tolV && std::abs(pEnd.Y() - bv1) <= tolV) side = 2;
        else if (std::abs(pMid.Y() - bv2) <= tolV && std::abs(pStart.Y() - bv2) <= tolV && std::abs(pEnd.Y() - bv2) <= tolV) side = 3;
        if (side < 0) continue;

        SideEdge se;
        se.edge = e;
        se.pcB = pc;
        se.f0 = f0;
        se.f1 = f1;
        if (side < 2) {
            se.s0 = (pStart.Y() - bv1) / dv;
            se.s1 = (pEnd.Y()   - bv1) / dv;
        } else {
            se.s0 = (pStart.X() - bu1) / du;
            se.s1 = (pEnd.X()   - bu1) / du;
        }
        se.sharedWithTarget = movedEdges.Contains(e);
        sideEdges[side].push_back(se);

        // Record vertex displacements at whichever UV corners this edge touches.
        TopoDS_Vertex vFirst, vLast;
        TopExp::Vertices(e, vFirst, vLast, Standard_False); // ignore edge orientation: matches f0, f1
        auto checkCorner = [&](const gp_Pnt2d& p2d, const TopoDS_Vertex& v) {
            const int vIdx = bodyVerts.FindIndex(v);
            if (vIdx <= 0) return;
            auto it = movedVertDisps.find(vIdx);
            if (it == movedVertDisps.end()) return;
            const double un = (p2d.X() - bu1) / du;
            const double vn = (p2d.Y() - bv1) / dv;
            if (std::abs(un) < 1e-2 && std::abs(vn) < 1e-2) cornerDisp[0] = it->second;
            if (std::abs(un - 1.0) < 1e-2 && std::abs(vn) < 1e-2) cornerDisp[1] = it->second;
            if (std::abs(un) < 1e-2 && std::abs(vn - 1.0) < 1e-2) cornerDisp[2] = it->second;
            if (std::abs(un - 1.0) < 1e-2 && std::abs(vn - 1.0) < 1e-2) cornerDisp[3] = it->second;
        };
        checkCorner(pStart, vFirst);
        checkCorner(pEnd, vLast);
    }

    // Evaluate displacement along side `k` at normalized coordinate `s in [0, 1]`.
    auto evalSide = [&](int side, double s) -> gp_Vec {
        for (const auto& se : sideEdges[side]) {
            if (!se.sharedWithTarget) continue;
            const double lo = std::min(se.s0, se.s1);
            const double hi = std::max(se.s0, se.s1);
            if (s < lo - 1e-4 || s > hi + 1e-4) continue;
            // Invert s -> edge parameter t along se.pcB via bisection (handles
            // non-linear parameterizations and reversed edge orientations).
            double a = se.f0, b = se.f1;
            const bool increasing = (se.s1 >= se.s0);
            const double targetCoord = (side < 2) ? (bv1 + s * dv) : (bu1 + s * du);
            for (int iter = 0; iter < 24; ++iter) {
                const double mid = 0.5 * (a + b);
                const gp_Pnt2d pm = se.pcB->Value(mid);
                const double coord = (side < 2) ? pm.Y() : pm.X();
                if ((coord < targetCoord) == increasing) a = mid;
                else b = mid;
            }
            gp_Vec d(0, 0, 0);
            if (evalDeltaOnTargetEdge(se.edge, targetFace, deltaBS, 0.5 * (a + b), d))
                return d;
        }
        // Not a shared moved edge: linearly blend between this side's two corners.
        gp_Vec cA, cB;
        if (side == 0)      { cA = cornerDisp[0]; cB = cornerDisp[2]; }
        else if (side == 1) { cA = cornerDisp[1]; cB = cornerDisp[3]; }
        else if (side == 2) { cA = cornerDisp[0]; cB = cornerDisp[1]; }
        else                { cA = cornerDisp[2]; cB = cornerDisp[3]; }
        return cA * (1.0 - s) + cB * s;
    };

    const int M = std::max(9, std::min(25, gridHint + 2));
    const auto gM = makeGreville(M, 3);
    std::vector<gp_XYZ> samples(static_cast<size_t>(M * M));
    for (int i = 0; i < M; ++i) {
        const double u = gM[static_cast<size_t>(i)];
        const gp_Vec dv0 = evalSide(2, u);
        const gp_Vec dv1 = evalSide(3, u);
        for (int j = 0; j < M; ++j) {
            const double v = gM[static_cast<size_t>(j)];
            const gp_Vec du0 = evalSide(0, v);
            const gp_Vec du1 = evalSide(1, v);
            const gp_Vec bil = cornerDisp[0] * ((1.0 - u) * (1.0 - v))
                             + cornerDisp[1] * (u * (1.0 - v))
                             + cornerDisp[2] * ((1.0 - u) * v)
                             + cornerDisp[3] * (u * v);
            const gp_Vec coons = dv0 * (1.0 - v) + dv1 * v + du0 * (1.0 - u) + du1 * u - bil;
            samples[static_cast<size_t>(i * M + j)] = coons.XYZ();
        }
    }

    std::vector<gp_XYZ> polesXYZ;
    if (!fitGrevillePoles(M, M, samples, polesXYZ)) return TopoDS_Face();
    std::vector<gp_Pnt> poles;
    poles.reserve(polesXYZ.size());
    for (const auto& q : polesXYZ) poles.emplace_back(q);

    Handle(Geom_BSplineSurface) nbDelta = makeUniformBSpline(M, M, poles, bu1, bu2, bv1, bv2);
    Handle(Geom_BSplineSurface) nbNewSurf = addDeltaToSurface(nbSurf, bu1, bu2, bv1, bv2, nbDelta);
    if (nbNewSurf.IsNull()) return TopoDS_Face();
    return rebuildFaceOnSurface(nbFace, nbNewSurf, /*untrimmed=*/true);
}

// Fallback deformation for trimmed / non-4-sided neighbors: update boundary
// edges and refit with BRepOffsetAPI_MakeFilling.
TopoDS_Face deformTrimmedNeighbor(
    const TopoDS_Face& nbFace,
    const TopoDS_Face& targetFace,
    const Handle(Geom_BSplineSurface)& targetNewSurf,
    const TopTools_IndexedMapOfShape& movedEdges,
    const std::map<int, gp_Vec>& movedVertDisps,
    const TopTools_IndexedMapOfShape& bodyVerts)
{
    try {
        BRepOffsetAPI_MakeFilling fill(/*Degree=*/3, /*NbPtsOnCur=*/15, /*NbIter=*/2,
                                       /*Anisotropie=*/Standard_False,
                                       /*Tol2d=*/1e-4, /*Tol3d=*/1e-3);
        TopoDS_Wire outer = BRepTools::OuterWire(nbFace);
        int added = 0;
        for (TopExp_Explorer ex(outer, TopAbs_EDGE); ex.More(); ex.Next()) {
            const TopoDS_Edge e = TopoDS::Edge(ex.Current());
            if (BRep_Tool::Degenerated(e)) continue;

            if (movedEdges.Contains(e)) {
                double f0, f1;
                Handle(Geom2d_Curve) pcA = BRep_Tool::CurveOnSurface(e, targetFace, f0, f1);
                if (pcA.IsNull()) return TopoDS_Face();
                BRepBuilderAPI_MakeEdge me(Handle(Geom2d_Curve)::DownCast(pcA->Copy()),
                                           targetNewSurf, f0, f1);
                if (!me.IsDone()) return TopoDS_Face();
                TopoDS_Edge ne = me.Edge();
                BRepLib::BuildCurve3d(ne);
                fill.Add(ne, GeomAbs_C0);
                ++added;
            } else {
                TopoDS_Vertex vFirst, vLast;
                TopExp::Vertices(e, vFirst, vLast, Standard_False);
                const int i1 = bodyVerts.FindIndex(vFirst);
                const int i2 = bodyVerts.FindIndex(vLast);
                const auto it1 = movedVertDisps.find(i1);
                const auto it2 = movedVertDisps.find(i2);
                const bool m1 = (it1 != movedVertDisps.end());
                const bool m2 = (it2 != movedVertDisps.end());
                if (!m1 && !m2) {
                    fill.Add(e, GeomAbs_C0);
                    ++added;
                } else {
                    const gp_Vec d1 = m1 ? it1->second : gp_Vec(0, 0, 0);
                    const gp_Vec d2 = m2 ? it2->second : gp_Vec(0, 0, 0);
                    BRepAdaptor_Curve ac(e);
                    const double f0 = ac.FirstParameter();
                    const double f1 = ac.LastParameter();
                    const int N = 13;
                    TColgp_Array1OfPnt pts(1, N);
                    for (int k = 0; k < N; ++k) {
                        const double s = static_cast<double>(k) / (N - 1);
                        const gp_Pnt p = ac.Value(f0 + s * (f1 - f0));
                        pts.SetValue(k + 1, p.Translated(d1 * (1.0 - s) + d2 * s));
                    }
                    GeomAPI_PointsToBSpline fit(pts, 1, 3);
                    if (!fit.IsDone()) return TopoDS_Face();
                    BRepBuilderAPI_MakeEdge me(fit.Curve());
                    if (!me.IsDone()) return TopoDS_Face();
                    fill.Add(me.Edge(), GeomAbs_C0);
                    ++added;
                }
            }
        }
        if (added < 2) return TopoDS_Face();
        fill.Build();
        if (!fill.IsDone()) return TopoDS_Face();
        TopoDS_Face nf = TopoDS::Face(fill.Shape());

        // Match original normal direction near the face midpoint.
        double bu1, bu2, bv1, bv2;
        BRepTools::UVBounds(nbFace, bu1, bu2, bv1, bv2);
        gp_Pnt pOld, pNew;
        gp_Vec nOld, nNew;
        BRepGProp_Face(nbFace).Normal(0.5 * (bu1 + bu2), 0.5 * (bv1 + bv2), pOld, nOld);
        double nu1, nu2, nv1, nv2;
        BRepTools::UVBounds(nf, nu1, nu2, nv1, nv2);
        BRepGProp_Face(nf).Normal(0.5 * (nu1 + nu2), 0.5 * (nv1 + nv2), pNew, nNew);
        if (nOld.Magnitude() > 1e-9 && nNew.Magnitude() > 1e-9 && nOld.Dot(nNew) < 0.0)
            nf.Reverse();
        return nf;
    } catch (...) {
        return TopoDS_Face();
    }
}

bool shellIsClosed(const TopoDS_Shell& shell) {
    TopTools_IndexedDataMapOfShapeListOfShape e2f;
    TopExp::MapShapesAndAncestors(shell, TopAbs_EDGE, TopAbs_FACE, e2f);
    int edgeCount = 0;
    for (int i = 1; i <= e2f.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(e2f.FindKey(i));
        if (BRep_Tool::Degenerated(e)) continue;
        ++edgeCount;
        if (e2f.FindFromIndex(i).Extent() < 2) return false;
    }
    return edgeCount > 0;
}

} // namespace

bool GridState::hasAnyDelta() const {
    for (const auto& d : deltas) {
        if (d.SquareMagnitude() > 1e-12) return true;
    }
    return false;
}

glm::mat3 computeFaceFrame(const TopoDS_Face& face) {
    if (face.IsNull()) return glm::mat3(1.0f);
    double u1, u2, v1, v2;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    Handle(Geom_Surface) surf = BRep_Tool::Surface(face);
    if (surf.IsNull() || (u2 - u1) < 1e-9 || (v2 - v1) < 1e-9) return glm::mat3(1.0f);

    BRepGProp_Face prop(face);
    BRepClass_FaceClassifier clf;
    gp_Vec sumN(0, 0, 0), sumU(0, 0, 0);
    gp_Vec sumNAll(0, 0, 0), sumUAll(0, 0, 0);
    int insideCount = 0;

    for (int i = 0; i < 7; ++i) {
        const double u = u1 + (u2 - u1) * (i + 0.5) / 7.0;
        for (int j = 0; j < 7; ++j) {
            const double v = v1 + (v2 - v1) * (j + 0.5) / 7.0;
            gp_Pnt p;
            gp_Vec n, dU, dV;
            prop.Normal(u, v, p, n);
            surf->D1(u, v, p, dU, dV);
            const bool nOk = n.Magnitude() > 1e-9;
            const bool uOk = dU.Magnitude() > 1e-9;
            if (nOk) sumNAll += n.Normalized();
            if (uOk) sumUAll += dU.Normalized();

            clf.Perform(face, gp_Pnt2d(u, v), 1e-6);
            if (clf.State() == TopAbs_IN || clf.State() == TopAbs_ON) {
                ++insideCount;
                if (nOk) sumN += n.Normalized();
                if (uOk) sumU += dU.Normalized();
            }
        }
    }

    gp_Vec zVec = (insideCount > 0 && sumN.Magnitude() > 1e-9) ? sumN : sumNAll;
    gp_Vec uVec = (insideCount > 0 && sumU.Magnitude() > 1e-9) ? sumU : sumUAll;

    if (zVec.Magnitude() < 1e-9) zVec = gp_Vec(0, 1, 0);
    else zVec.Normalize();

    // Project average U tangent perpendicular to Z.
    uVec = uVec - zVec * uVec.Dot(zVec);
    if (uVec.Magnitude() < 1e-6) {
        gp_Vec ref = (std::abs(zVec.X()) < 0.9) ? gp_Vec(1, 0, 0) : gp_Vec(0, 0, 1);
        uVec = ref - zVec * ref.Dot(zVec);
    }
    uVec.Normalize();
    gp_Vec vVec = zVec.Crossed(uVec).Normalized();

    glm::mat3 m(1.0f);
    m[0] = glm::vec3(static_cast<float>(uVec.X()), static_cast<float>(uVec.Y()), static_cast<float>(uVec.Z()));
    m[1] = glm::vec3(static_cast<float>(vVec.X()), static_cast<float>(vVec.Y()), static_cast<float>(vVec.Z()));
    m[2] = glm::vec3(static_cast<float>(zVec.X()), static_cast<float>(zVec.Y()), static_cast<float>(zVec.Z()));
    return m;
}

void updateLockMask(const TopoDS_Shape& body, const TopoDS_Face& face, GridState& state) {
    const int nu = state.uCount;
    const int nv = state.vCount;
    state.locked.assign(static_cast<size_t>(nu * nv), 0);

    if (state.perimeter == PerimeterMode::Unlocked) return;

    const int ring = (state.perimeter == PerimeterMode::SmoothEdgeG1) ? 2 : 1;
    for (int i = 0; i < nu; ++i) {
        for (int j = 0; j < nv; ++j) {
            if (i < ring || i >= nu - ring || j < ring || j >= nv - ring) {
                state.locked[static_cast<size_t>(state.index(i, j))] = 1;
            }
        }
    }

    // On a trimmed face inside a multi-face body, also lock poles whose B-spline
    // support touches any shared interior trim curve so the solid stays watertight.
    if (state.isTrimmed && !body.IsNull()) {
        int faceCount = 0;
        TopTools_IndexedMapOfShape fMap;
        TopExp::MapShapes(body, TopAbs_FACE, fMap);
        faceCount = fMap.Extent();
        if (faceCount > 1) {
            TopTools_IndexedDataMapOfShapeListOfShape e2f;
            TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, e2f);
            const int pu = degreeForCount(nu);
            const int pv = degreeForCount(nv);
            const auto flatU = makeFlatKnots(nu, pu);
            const auto flatV = makeFlatKnots(nv, pv);
            const double du = std::max(1e-9, state.uMax - state.uMin);
            const double dv = std::max(1e-9, state.vMax - state.vMin);

            for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
                const TopoDS_Edge e = TopoDS::Edge(ex.Current());
                if (BRep_Tool::Degenerated(e) || !e2f.Contains(e)) continue;
                if (e2f.FindFromKey(e).Extent() < 2) continue; // free edge
                double f0, f1;
                Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, face, f0, f1);
                if (pc.IsNull()) continue;
                for (int s = 0; s <= 16; ++s) {
                    const gp_Pnt2d p = pc->Value(f0 + (f1 - f0) * (s / 16.0));
                    const double un = std::max(0.0, std::min(1.0, (p.X() - state.uMin) / du));
                    const double vn = std::max(0.0, std::min(1.0, (p.Y() - state.vMin) / dv));
                    if (un < 1e-3 || un > 1.0 - 1e-3 || vn < 1e-3 || vn > 1.0 - 1e-3)
                        continue; // already locked by outer ring
                    const auto Nu = evalBasis(nu, pu, flatU, un);
                    const auto Nv = evalBasis(nv, pv, flatV, vn);
                    for (int i = 0; i < nu; ++i) {
                        if (Nu[static_cast<size_t>(i)] < 1e-5) continue;
                        for (int j = 0; j < nv; ++j) {
                            if (Nv[static_cast<size_t>(j)] < 1e-5) continue;
                            state.locked[static_cast<size_t>(state.index(i, j))] = 1;
                        }
                    }
                }
            }
        }
    }

    // Clamp locked poles back to zero displacement.
    for (int idx = 0; idx < state.count(); ++idx) {
        if (state.locked[static_cast<size_t>(idx)]) {
            state.deltas[static_cast<size_t>(idx)] = gp_Vec(0, 0, 0);
        }
    }
}

bool initGrid(const TopoDS_Shape& body, const TopoDS_Face& face,
              int uCount, int vCount, PerimeterMode mode, GridState& out)
{
    if (face.IsNull()) return false;
    Handle(Geom_Surface) surf = BRep_Tool::Surface(face);
    if (surf.IsNull()) return false;

    double u1, u2, v1, v2;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    if ((u2 - u1) < 1e-9 || (v2 - v1) < 1e-9) return false;

    out = GridState{};
    out.uCount = clampCount(uCount);
    out.vCount = clampCount(vCount);
    out.perimeter = mode;
    out.uMin = u1; out.uMax = u2;
    out.vMin = v1; out.vMax = v2;
    out.isTrimmed = !isUntrimmedRectangular(face);
    out.localFrame = computeFaceFrame(face);

    const int pu = degreeForCount(out.uCount);
    const int pv = degreeForCount(out.vCount);
    out.grevilleU = makeGreville(out.uCount, pu);
    out.grevilleV = makeGreville(out.vCount, pv);

    out.basePoints.resize(static_cast<size_t>(out.count()));
    out.deltas.assign(static_cast<size_t>(out.count()), gp_Vec(0, 0, 0));

    for (int i = 0; i < out.uCount; ++i) {
        const double u = u1 + out.grevilleU[static_cast<size_t>(i)] * (u2 - u1);
        for (int j = 0; j < out.vCount; ++j) {
            const double v = v1 + out.grevilleV[static_cast<size_t>(j)] * (v2 - v1);
            out.basePoints[static_cast<size_t>(out.index(i, j))] = surf->Value(u, v);
        }
    }

    updateLockMask(body, face, out);
    return true;
}

bool resampleGrid(const TopoDS_Shape& body, const TopoDS_Face& face,
                  int newUCount, int newVCount, GridState& state)
{
    newUCount = clampCount(newUCount);
    newVCount = clampCount(newVCount);
    if (newUCount == state.uCount && newVCount == state.vCount) return true;

    const int oldU = state.uCount;
    const int oldV = state.vCount;
    const auto oldDeltas = state.deltas;
    const bool hadSculpt = state.hasAnyDelta();
    const PerimeterMode mode = state.perimeter;

    GridState next;
    if (!initGrid(body, face, newUCount, newVCount, mode, next)) return false;

    if (hadSculpt) {
        // Sample the existing displacement surface at the new Greville points
        // and solve for the new pole deltas so the sculpted shape is preserved.
        const int oldPU = degreeForCount(oldU);
        const int oldPV = degreeForCount(oldV);
        const auto oldFlatU = makeFlatKnots(oldU, oldPU);
        const auto oldFlatV = makeFlatKnots(oldV, oldPV);
        std::vector<gp_XYZ> samples(static_cast<size_t>(newUCount * newVCount));
        for (int i = 0; i < newUCount; ++i) {
            for (int j = 0; j < newVCount; ++j) {
                const gp_Vec d = evalDeltaNormalized(oldU, oldV, oldPU, oldPV,
                                                     oldFlatU, oldFlatV, oldDeltas,
                                                     next.grevilleU[static_cast<size_t>(i)],
                                                     next.grevilleV[static_cast<size_t>(j)]);
                samples[static_cast<size_t>(i * newVCount + j)] = d.XYZ();
            }
        }
        std::vector<gp_XYZ> fitted;
        if (fitGrevillePoles(newUCount, newVCount, samples, fitted)) {
            for (int idx = 0; idx < next.count(); ++idx) {
                next.deltas[static_cast<size_t>(idx)] = gp_Vec(fitted[static_cast<size_t>(idx)]);
            }
        }
        updateLockMask(body, face, next);
    }

    state = std::move(next);
    return true;
}

void applyDragDelta(GridState& state, const std::vector<int>& selectedIndices,
                    const gp_Vec& delta, float softFalloff)
{
    if (selectedIndices.empty() || delta.SquareMagnitude() < 1e-18) return;

    std::vector<uint8_t> isSel(static_cast<size_t>(state.count()), 0);
    for (int idx : selectedIndices) {
        if (idx >= 0 && idx < state.count() && !state.isLocked(idx))
            isSel[static_cast<size_t>(idx)] = 1;
    }

    for (int i = 0; i < state.uCount; ++i) {
        for (int j = 0; j < state.vCount; ++j) {
            const int idx = state.index(i, j);
            if (state.isLocked(idx)) continue;

            double w = 0.0;
            if (isSel[static_cast<size_t>(idx)]) {
                w = 1.0;
            } else if (softFalloff > 1e-4f) {
                double bestDist = 1e9;
                const double u0 = state.grevilleU[static_cast<size_t>(i)];
                const double v0 = state.grevilleV[static_cast<size_t>(j)];
                for (int sIdx : selectedIndices) {
                    if (sIdx < 0 || sIdx >= state.count() || state.isLocked(sIdx)) continue;
                    const int si = sIdx / state.vCount;
                    const int sj = sIdx % state.vCount;
                    const double du = u0 - state.grevilleU[static_cast<size_t>(si)];
                    const double dv = v0 - state.grevilleV[static_cast<size_t>(sj)];
                    bestDist = std::min(bestDist, std::hypot(du, dv));
                }
                if (bestDist < static_cast<double>(softFalloff)) {
                    w = 0.5 * (1.0 + std::cos(M_PI * bestDist / static_cast<double>(softFalloff)));
                }
            }
            if (w > 1e-9) {
                state.deltas[static_cast<size_t>(idx)] += delta * w;
            }
        }
    }
}

Handle(Geom_BSplineSurface) buildDeltaSurface(const GridState& state) {
    std::vector<gp_Pnt> poles;
    poles.reserve(static_cast<size_t>(state.count()));
    for (int idx = 0; idx < state.count(); ++idx) {
        poles.emplace_back(state.deltas[static_cast<size_t>(idx)].XYZ());
    }
    return makeUniformBSpline(state.uCount, state.vCount, poles,
                              state.uMin, state.uMax, state.vMin, state.vMax);
}

ApplyResult applySculpt(const TopoDS_Shape& body, const TopoDS_Face& face,
                        const GridState& state)
{
    ApplyResult res;
    if (body.IsNull() || face.IsNull()) {
        res.message = "Missing target body or face.";
        return res;
    }
    if (!state.hasAnyDelta()) {
        res.shape = body;
        res.ok = true;
        return res;
    }

    Handle(Geom_Surface) origSurf = BRep_Tool::Surface(face);
    if (origSurf.IsNull()) {
        res.message = "Face has no underlying surface.";
        return res;
    }

    Handle(Geom_BSplineSurface) deltaBS = buildDeltaSurface(state);
    Handle(Geom_BSplineSurface) newSurf =
        addDeltaToSurface(origSurf, state.uMin, state.uMax, state.vMin, state.vMax, deltaBS);
    if (newSurf.IsNull()) {
        res.message = "Could not build sculpted NURBS surface.";
        return res;
    }

    TopoDS_Face newTarget = rebuildFaceOnSurface(face, newSurf, !state.isTrimmed);
    if (newTarget.IsNull()) {
        res.message = "Could not rebuild face topology on sculpted surface.";
        return res;
    }

    // Collect unique faces in body.
    TopTools_IndexedMapOfShape allFaces;
    TopExp::MapShapes(body, TopAbs_FACE, allFaces);
    if (allFaces.Extent() <= 1) {
        res.shape = newTarget;
        res.ok = true;
        return res;
    }

    const bool inputWasSolid = TopExp_Explorer(body, TopAbs_SOLID).More();

    // Detect which edges/vertices of `face` actually moved (only possible when Unlocked).
    TopTools_IndexedMapOfShape bodyVerts;
    TopExp::MapShapes(body, TopAbs_VERTEX, bodyVerts);
    TopTools_IndexedMapOfShape movedEdges;
    std::map<int, gp_Vec> movedVertDisps;

    if (state.perimeter == PerimeterMode::Unlocked) {
        for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
            const TopoDS_Edge e = TopoDS::Edge(ex.Current());
            if (BRep_Tool::Degenerated(e)) continue;
            double f0, f1;
            Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, face, f0, f1);
            if (pc.IsNull()) continue;
            double maxMag = 0.0;
            for (int s = 0; s <= 12; ++s) {
                const gp_Pnt2d uv = pc->Value(f0 + (f1 - f0) * (s / 12.0));
                const gp_Vec d(deltaBS->Value(uv.X(), uv.Y()).XYZ());
                maxMag = std::max(maxMag, d.Magnitude());
            }
            if (maxMag > 1e-6) movedEdges.Add(e);

            TopoDS_Vertex vFirst, vLast;
            TopExp::Vertices(e, vFirst, vLast, Standard_False);
            auto recordVert = [&](const TopoDS_Vertex& v, double t) {
                const gp_Pnt2d uv = pc->Value(t);
                const gp_Vec d(deltaBS->Value(uv.X(), uv.Y()).XYZ());
                if (d.Magnitude() > 1e-6) {
                    const int vi = bodyVerts.FindIndex(v);
                    if (vi > 0) movedVertDisps[vi] = d;
                }
            };
            recordVert(vFirst, f0);
            recordVert(vLast, f1);
        }
    }

    const bool deformNeighbors = !movedEdges.IsEmpty() || !movedVertDisps.empty();

    std::vector<TopoDS_Face> outFaces;
    outFaces.reserve(static_cast<size_t>(allFaces.Extent()));
    for (int i = 1; i <= allFaces.Extent(); ++i) {
        const TopoDS_Face f = TopoDS::Face(allFaces(i));
        if (f.IsSame(face)) {
            outFaces.push_back(newTarget);
            continue;
        }
        if (!deformNeighbors) {
            outFaces.push_back(f);
            continue;
        }

        // Check if this face touches any moved edge or moved vertex.
        bool touches = false;
        for (TopExp_Explorer ex(f, TopAbs_EDGE); ex.More() && !touches; ex.Next()) {
            if (movedEdges.Contains(ex.Current())) touches = true;
        }
        for (TopExp_Explorer vx(f, TopAbs_VERTEX); vx.More() && !touches; vx.Next()) {
            const int vi = bodyVerts.FindIndex(vx.Current());
            if (vi > 0 && movedVertDisps.count(vi)) touches = true;
        }
        if (!touches) {
            outFaces.push_back(f);
            continue;
        }

        TopoDS_Face deformed;
        if (isUntrimmedRectangular(f)) {
            deformed = deformUntrimmedNeighbor(f, face, deltaBS, movedEdges,
                                               movedVertDisps, bodyVerts,
                                               std::max(state.uCount, state.vCount));
        } else {
            deformed = deformTrimmedNeighbor(f, face, newSurf, movedEdges,
                                             movedVertDisps, bodyVerts);
        }
        if (!deformed.IsNull()) {
            outFaces.push_back(deformed);
        } else {
            // Keep original face so sewing still produces a usable shell and warns.
            outFaces.push_back(f);
        }
    }

    // Sew all faces back together (tight tolerance first, then relaxed if needed).
    auto trySew = [&](double tol) -> TopoDS_Shape {
        BRepBuilderAPI_Sewing sew(tol);
        for (const TopoDS_Face& f : outFaces) sew.Add(f);
        sew.Perform();
        return sew.SewedShape();
    };

    TopoDS_Shape sewn = trySew(1e-4);
    if (inputWasSolid && (sewn.IsNull() || sewn.ShapeType() != TopAbs_SHELL ||
                          !shellIsClosed(TopoDS::Shell(sewn)))) {
        TopoDS_Shape looser = trySew(2e-3);
        if (!looser.IsNull()) sewn = looser;
    }
    if (sewn.IsNull()) {
        res.message = "Sewing sculpted faces failed.";
        return res;
    }

    if (inputWasSolid) {
        if (sewn.ShapeType() == TopAbs_SHELL && shellIsClosed(TopoDS::Shell(sewn))) {
            try {
                BRepBuilderAPI_MakeSolid ms(TopoDS::Shell(sewn));
                if (ms.IsDone()) {
                    TopoDS_Solid sol = ms.Solid();
                    BRepLib::OrientClosedSolid(sol);
                    GProp_GProps props;
                    BRepGProp::VolumeProperties(sol, props);
                    if (props.Mass() < 0.0) sol.Reverse();
                    res.shape = sol;
                    res.ok = true;
                    res.openedShell = false;
                    return res;
                }
            } catch (...) {}
        }
        res.shape = sewn;
        res.ok = true;
        res.openedShell = true;
        res.message = "Perimeter edit opened the solid into a surface shell.";
        return res;
    }

    res.shape = sewn;
    res.ok = true;
    res.openedShell = false;
    return res;
}

} // namespace sculpt
} // namespace materializr
