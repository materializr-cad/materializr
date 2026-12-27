// A lathe body with a spline profile took 8 s to show at High and close to a minute at Ultra
// (#315). A whole turned face is now laid out as a grid. The grid has to stay as close to the
// surface as asked for, share every node with the faces next to it, and leave a face that a
// boolean cut into, or one that reaches the axis, to the general way.
#include "core/MeshParams.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <gp_Trsf.hxx>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace {

// A profile through the given (radius, height) points, closed with straight lines at radius 3.
TopoDS_Shape lathe(double angle, bool toTheAxis = false) {
    std::vector<std::pair<double, double>> at = {{20, 0}, {26, 6}, {14, 13}, {24, 20}, {23, 21}, {12, 30}, {17, 40}};
    if (toTheAxis) at.back() = {0, 40};
    Handle(TColgp_HArray1OfPnt) points = new TColgp_HArray1OfPnt(1, static_cast<int>(at.size()));
    for (std::size_t i = 0; i < at.size(); ++i)
        points->SetValue(static_cast<int>(i) + 1, gp_Pnt(at[i].first, 0, at[i].second));
    GeomAPI_Interpolate through(points, Standard_False, 1e-6);
    through.Perform();
    BRepBuilderAPI_MakeWire wire;
    wire.Add(BRepBuilderAPI_MakeEdge(through.Curve()));
    const double in = toTheAxis ? 0.0 : 3.0;
    if (!toTheAxis) wire.Add(BRepBuilderAPI_MakeEdge(gp_Pnt(17, 0, 40), gp_Pnt(in, 0, 40)));
    wire.Add(BRepBuilderAPI_MakeEdge(gp_Pnt(in, 0, 40), gp_Pnt(in, 0, 0)));
    wire.Add(BRepBuilderAPI_MakeEdge(gp_Pnt(in, 0, 0), gp_Pnt(20, 0, 0)));
    return BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(wire.Wire()).Face(),
                                 gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), angle).Shape();
}

struct Mesh { int triangles = 0, turned = 0, open = 0; double off = 0.0; };

// open: edges of triangles without exactly one partner that runs the other way.
// off: the largest distance to the turned surface, at right angles to it.
Mesh meshed(const TopoDS_Shape& s, double deflection, double angle) {
    materializr::meshWithFallback(s, deflection, angle, false);
    Mesh m;
    using P = std::array<long long, 3>;
    std::map<std::pair<P, P>, int> sides;
    for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
        const TopoDS_Face& f = TopoDS::Face(x.Current());
        TopLoc_Location l;
        const Handle(Poly_Triangulation) t = BRep_Tool::Triangulation(f, l);
        EXPECT_FALSE(t.IsNull());
        if (t.IsNull()) continue;
        m.triangles += t->NbTriangles();
        BRepAdaptor_Surface surface(f, Standard_False);
        const bool turned = surface.GetType() == GeomAbs_SurfaceOfRevolution;
        if (turned) m.turned += t->NbTriangles();
        for (int i = 1; i <= t->NbTriangles(); ++i) {
            int k[3];
            t->Triangle(i).Get(k[0], k[1], k[2]);
            if (turned && t->HasUVNodes()) {
                gp_XYZ middle(0, 0, 0);
                gp_XY uv(0, 0);
                for (int j : k) { middle += t->Node(j).XYZ() / 3.0; uv += t->UVNode(j).XY() / 3.0; }
                gp_Pnt on;
                gp_Vec du, dv;
                surface.D1(uv.X(), uv.Y(), on, du, dv);
                const gp_Vec n = du.Crossed(dv);
                if (n.Magnitude() > 1e-9)
                    m.off = std::max(m.off, std::abs(gp_Vec(on, gp_Pnt(middle).Transformed(
                        l.Transformation())).Dot(n.Normalized())));
            }
            if (f.Orientation() == TopAbs_REVERSED) std::swap(k[0], k[1]);
            P p[3];
            for (int j = 0; j < 3; ++j) {
                const gp_Pnt q = t->Node(k[j]).Transformed(l.Transformation());
                p[j] = {std::llround(q.X() * 1e5), std::llround(q.Y() * 1e5), std::llround(q.Z() * 1e5)};
            }
            if (p[0] == p[1] || p[1] == p[2] || p[2] == p[0]) continue;
            for (int j = 0; j < 3; ++j) {
                const P &a = p[j], &b = p[(j + 1) % 3];
                if (a < b) ++sides[{a, b}]; else --sides[{b, a}];
            }
        }
    }
    for (const auto& side : sides) if (side.second != 0) ++m.open;
    return m;
}

int gridsIn(const TopoDS_Shape& s) {
    int n = 0;
    for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next())
        if (materializr::meshTurnedGrid(TopoDS::Face(x.Current()), 0.03, 0.15)) ++n;
    return n;
}

// Low, Medium, High and Ultra, as in Settings.
const double kQualities[][2] = {{0.5, 0.5}, {0.1, 0.3}, {0.03, 0.15}, {0.01, 0.10}};

} // namespace

TEST(TurnedMesh, IsCloseAndClosedAtEveryQuality) {
    for (const double angle : {2 * M_PI, M_PI / 2, 4.0})
        for (const auto& q : kQualities) {
            const Mesh m = meshed(lathe(angle), q[0], q[1]);
            EXPECT_GT(m.turned, 0);
            EXPECT_EQ(m.open, 0) << "turned " << angle << ", " << q[0];
            EXPECT_LE(m.off, 1.05 * q[0]) << "turned " << angle << ", " << q[0];
        }
}

TEST(TurnedMesh, AWholeTurnedFaceIsAGrid) {
    EXPECT_EQ(gridsIn(lathe(2 * M_PI)), 1);
    EXPECT_EQ(gridsIn(lathe(M_PI / 2)), 1);
}

// The 3D view meshed the body, then an export asks for a finer mesh, or for a coarser one.
TEST(TurnedMesh, AMeshThatIsFineEnoughStays) {
    const TopoDS_Shape s = lathe(2 * M_PI);
    const int medium = meshed(s, 0.1, 0.3).turned;
    const Mesh ultra = meshed(s, 0.01, 0.10);
    EXPECT_GT(ultra.turned, medium);
    EXPECT_EQ(ultra.turned, meshed(lathe(2 * M_PI), 0.01, 0.10).turned);   // the grid, not the slow way
    EXPECT_EQ(ultra.open, 0);
    EXPECT_LE(ultra.off, 1.05 * 0.01);
    EXPECT_EQ(gridsIn(s), 0);
    EXPECT_EQ(meshed(s, 0.1, 0.3).turned, ultra.turned);
}

TEST(TurnedMesh, AMovedBodyIsTheSame) {
    gp_Trsf t;
    t.SetRotation(gp_Ax1(gp_Pnt(5, 5, 5), gp_Dir(1, 2, 3)), 0.7);
    t.SetTranslationPart(gp_Vec(100, -40, 7));
    const TopoDS_Shape moved = lathe(2 * M_PI).Moved(TopLoc_Location(t));
    EXPECT_EQ(gridsIn(moved), 1);
    const Mesh m = meshed(moved, 0.03, 0.15);
    EXPECT_EQ(m.open, 0);
    EXPECT_LE(m.off, 1.05 * 0.03);
}

TEST(TurnedMesh, AFaceWithAHoleOrAtTheAxisGoesTheGeneralWay) {
    const TopoDS_Shape drilled = BRepAlgoAPI_Cut(lathe(2 * M_PI),
        BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, 20), gp_Dir(1, 0, 0)), 4, 50).Shape()).Shape();
    const TopoDS_Shape pointed = lathe(2 * M_PI, true);
    for (const TopoDS_Shape& s : {drilled, pointed}) {
        EXPECT_EQ(gridsIn(s), 0);
        const Mesh m = meshed(s, 0.03, 0.15);
        EXPECT_GT(m.turned, 0);
        EXPECT_LE(m.off, 1.1 * 0.03);
    }
}
