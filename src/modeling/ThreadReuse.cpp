#include "ThreadReuse.h"
#include "../core/Verbose.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <gp_Mat.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace materializr {
namespace {

// Two shapes with the same size, centre and spread are the same shape here:
// they come from one body, before and after an operation.
struct Print {
    double size = 0.0;
    gp_Pnt centre;
    gp_Mat spread;
};

Print printOf(const GProp_GProps& g) {
    return {g.Mass(), g.CentreOfMass(), g.MatrixOfInertia()};
}

bool samePrint(const Print& a, const Print& b) {
    constexpr double kLen = 1.0e-5;   // mm
    constexpr double kRel = 1.0e-6;
    const double size = std::max(std::abs(a.size), std::abs(b.size));
    if (std::abs(a.size - b.size) > kLen + kRel * size) return false;
    if (a.centre.Distance(b.centre) > kLen) return false;
    double big = 0.0, off = 0.0;
    for (int r = 1; r <= 3; ++r)
        for (int c = 1; c <= 3; ++c) {
            big = std::max(big, std::abs(a.spread(r, c)));
            off = std::max(off, std::abs(a.spread(r, c) - b.spread(r, c)));
        }
    return off <= kLen + 10.0 * kRel * big;
}

struct WireInfo {
    TopoDS_Wire wire;
    Print print;
};

struct FaceInfo {
    TopoDS_Face face;
    GeomAbs_SurfaceType type = GeomAbs_OtherSurface;
    Print print;
    std::vector<WireInfo> wires;
};

std::vector<FaceInfo> facesOf(const TopoDS_Shape& s) {
    std::vector<FaceInfo> out;
    for (TopExp_Explorer fx(s, TopAbs_FACE); fx.More(); fx.Next()) {
        FaceInfo f;
        f.face = TopoDS::Face(fx.Current());
        f.type = BRepAdaptor_Surface(f.face, Standard_False).GetType();
        GProp_GProps g;
        BRepGProp::SurfaceProperties(f.face, g);
        f.print = printOf(g);
        for (TopExp_Explorer wx(f.face, TopAbs_WIRE); wx.More(); wx.Next()) {
            GProp_GProps lg;
            BRepGProp::LinearProperties(wx.Current(), lg);
            f.wires.push_back({TopoDS::Wire(wx.Current()), printOf(lg)});
        }
        out.push_back(std::move(f));
    }
    return out;
}

const WireInfo* findWire(const std::vector<WireInfo>& in, const WireInfo& w) {
    for (const WireInfo& c : in)
        if (samePrint(c.print, w.print)) return &c;
    return nullptr;
}

bool sameFace(const FaceInfo& a, const FaceInfo& b) {
    if (a.type != b.type || a.wires.size() != b.wires.size() ||
        !samePrint(a.print, b.print))
        return false;
    for (const WireInfo& w : a.wires)
        if (!findWire(b.wires, w)) return false;
    return true;
}

// Index in `in` of the face equal to `f`, or -1.
int findFace(const std::vector<FaceInfo>& in, const FaceInfo& f) {
    for (size_t i = 0; i < in.size(); ++i)
        if (sameFace(in[i], f)) return static_cast<int>(i);
    return -1;
}

bool samePlane(const FaceInfo& a, const FaceInfo& b) {
    if (a.type != GeomAbs_Plane || b.type != GeomAbs_Plane) return false;
    const gp_Pln p = BRepAdaptor_Surface(a.face, Standard_False).Plane();
    const gp_Pln q = BRepAdaptor_Surface(b.face, Standard_False).Plane();
    // Outward normals, so the two sides of a thin wall never pair up.
    auto normal = [](const gp_Pln& pl, const TopoDS_Face& f) {
        gp_Dir n = pl.Position().Direct() ? pl.Axis().Direction()
                                          : pl.Axis().Direction().Reversed();
        return f.Orientation() == TopAbs_REVERSED ? n.Reversed() : n;
    };
    return normal(p, a.face).Dot(normal(q, b.face)) > 1.0 - 1.0e-10 &&
           p.Distance(q.Location()) < 1.0e-6;
}

// The only unmatched face of `in` on f's plane, or -1 if none or several.
int onlyOnPlane(const std::vector<FaceInfo>& in, const std::vector<int>& match,
                const FaceInfo& f) {
    int found = -1;
    for (size_t i = 0; i < in.size(); ++i) {
        if (match[i] >= 0 || !samePlane(in[i], f)) continue;
        if (found >= 0) return -1;
        found = static_cast<int>(i);
    }
    return found;
}

int count(const TopoDS_Shape& s, TopAbs_ShapeEnum what) {
    int n = 0;
    for (TopExp_Explorer x(s, what); x.More(); x.Next()) ++n;
    return n;
}

double volumeOf(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

TopoDS_Shape decline(const char* why) {
    if (isVerbose()) std::fprintf(stderr, "[Thread] reuse declined: %s\n", why);
    return {};
}

TopoDS_Shape reuseImpl(const TopoDS_Shape& plain, const TopoDS_Shape& threaded,
                       const TopoDS_Shape& edited, const ThreadZone& zone) {
    for (const TopoDS_Shape* s : {&plain, &threaded, &edited})
        if (s->IsNull() || count(*s, TopAbs_SOLID) != 1 ||
            count(*s, TopAbs_SHELL) != 1)
            return decline("not a single plain solid");
    if (zone.radius <= 0.0 || zone.vHi <= zone.vLo) return decline("no zone");

    const std::vector<FaceInfo> A = facesOf(plain);
    const std::vector<FaceInfo> T = facesOf(threaded);
    const std::vector<FaceInfo> N = facesOf(edited);

    std::vector<int> aInT(A.size(), -1), aInN(A.size(), -1);
    std::vector<int> tInA(T.size(), -1), nInA(N.size(), -1);
    for (size_t i = 0; i < A.size(); ++i) {
        if ((aInT[i] = findFace(T, A[i])) >= 0) tInA[aInT[i]] = int(i);
        if ((aInN[i] = findFace(N, A[i])) >= 0) nInA[aInN[i]] = int(i);
    }

    // Everything the edit touched, for the clearance check below.
    std::vector<TopoDS_Shape> touched;
    std::vector<char> aMerged(A.size(), 0), nMerged(N.size(), 0);
    std::vector<char> dropN(N.size(), 0), dropT(T.size(), 0);
    std::vector<TopoDS_Shape> parts;

    for (size_t i = 0; i < A.size(); ++i) {
        if (aInT[i] >= 0) continue;              // the thread left it alone
        if (aInN[i] >= 0) { dropN[aInN[i]] = 1; continue; }
        // Changed by both. A flat face can still be put together when each
        // changed a different outline of it: a shoulder whose rim was
        // filleted while the thread ran out at its root.
        const int n = onlyOnPlane(N, nInA, A[i]);
        const int t = onlyOnPlane(T, tInA, A[i]);
        if (n < 0 || t < 0 || nMerged[n] || dropT[t])
            return decline("the edit changed a threaded face");
        for (const WireInfo& w : A[i].wires) {
            const bool inN = findWire(N[n].wires, w) != nullptr;
            const bool inT = findWire(T[t].wires, w) != nullptr;
            if (!inN && !inT) return decline("both changed one outline");
            if (!inN) touched.push_back(w.wire);
        }
        BRep_Builder bb;
        TopoDS_Shape merged = N[n].face.EmptyCopied();
        merged.Orientation(TopAbs_FORWARD);
        const bool flip = N[n].face.Orientation() == TopAbs_REVERSED;
        // Wires explored out of a reversed face come back reversed.
        auto add = [&](TopoDS_Wire w, bool rev) {
            if (rev) w.Reverse();
            bb.Add(merged, w);
        };
        for (const WireInfo& w : N[n].wires) {
            const bool old = findWire(A[i].wires, w) != nullptr;
            if (!old) touched.push_back(w.wire);
            if (!old || findWire(T[t].wires, w)) add(w.wire, flip);
        }
        // The two faces may lie on planes of opposite sense; wires are taken
        // as seen from outside, which samePlane made equal.
        for (const WireInfo& w : T[t].wires)
            if (!findWire(A[i].wires, w)) add(w.wire, flip);
        merged.Orientation(N[n].face.Orientation());
        parts.push_back(merged);
        aMerged[i] = nMerged[n] = 1;
        dropN[n] = dropT[t] = 1;
    }

    for (size_t i = 0; i < A.size(); ++i)
        if (aInN[i] < 0 && !aMerged[i]) touched.push_back(A[i].face);
    for (size_t i = 0; i < N.size(); ++i)
        if (nInA[i] < 0 && !nMerged[i]) touched.push_back(N[i].face);

    // The thread looks at the body around it (free ends, tapers), so an edit
    // anywhere in there can change the cut. Those get a fresh one.
    gp_Ax2 base = zone.axis;
    base.SetLocation(zone.axis.Location().Translated(
        gp_Vec(zone.axis.Direction()) * zone.vLo));
    const TopoDS_Shape zoneSolid =
        BRepPrimAPI_MakeCylinder(base, zone.radius, zone.vHi - zone.vLo).Shape();
    Bnd_Box zoneBox;
    BRepBndLib::Add(zoneSolid, zoneBox);
    for (const TopoDS_Shape& s : touched) {
        Bnd_Box b;
        BRepBndLib::Add(s, b);
        if (b.IsOut(zoneBox)) continue;
        BRepExtrema_DistShapeShape d(s, zoneSolid);
        if (!d.IsDone() || d.Value() < 1.0e-4)
            return decline("the edit is too close to the thread");
    }

    for (size_t i = 0; i < N.size(); ++i)
        if (!dropN[i]) parts.push_back(N[i].face);
    for (size_t i = 0; i < T.size(); ++i)
        if (tInA[i] < 0 && !dropT[i]) parts.push_back(T[i].face);

    BRepBuilderAPI_Sewing sew(1.0e-4);
    for (const TopoDS_Shape& p : parts) sew.Add(p);
    sew.Perform();
    if (sew.NbFreeEdges() != 0 || sew.NbMultipleEdges() != 0)
        return decline("the faces do not close up");
    const TopoDS_Shape sewn = sew.SewedShape();
    if (sewn.IsNull() || count(sewn, TopAbs_SHELL) != 1 ||
        count(sewn, TopAbs_FACE) != static_cast<int>(parts.size()))
        return decline("the faces do not make one shell");
    TopExp_Explorer sx(sewn, TopAbs_SHELL);
    TopoDS_Solid solid =
        BRepBuilderAPI_MakeSolid(TopoDS::Shell(sx.Current())).Solid();
    if (!BRepLib::OrientClosedSolid(solid)) return decline("not closed");
    if (!BRepCheck_Analyzer(solid).IsValid()) return decline("not valid");

    // The thread must take out exactly what it took out before.
    const double cut = volumeOf(plain) - volumeOf(threaded);
    const double now = volumeOf(edited) - volumeOf(solid);
    if (std::abs(now - cut) > 1.0e-3 * std::abs(cut) + 1.0e-6 * volumeOf(edited))
        return decline("the volume does not add up");
    return solid;
}

} // namespace

TopoDS_Shape reuseThread(const TopoDS_Shape& plain, const TopoDS_Shape& threaded,
                         const TopoDS_Shape& edited, const ThreadZone& zone) {
    try {
        return reuseImpl(plain, threaded, edited, zone);
    } catch (const Standard_Failure&) {
        return decline("the kernel threw");
    } catch (...) {
        return decline("something threw");
    }
}

} // namespace materializr
