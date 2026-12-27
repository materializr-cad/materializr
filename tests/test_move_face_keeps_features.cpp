// Move Face builds the body anew from its loops. What is not part of them got lost without a
// word: a hole or pocket in the sides was filled, a boss was gone, and a block with one fillet
// could shrink to a sliver - or not, the outcome changed from run to run. The move has to keep
// everything, or be refused and change nothing.
#include "core/Document.h"
#include "modeling/MoveFaceOp.h"
#include "modeling/ShellOp.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gtest/gtest.h>

#include <cmath>

namespace {

using Kind = MoveFaceOp::Kind;
const Kind kAll[] = {Kind::Translate, Kind::Rotate, Kind::Scale, Kind::Twist};

double volume(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

int faceCount(const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_FACE, m);
    return m.Extent();
}

// 40 x 20 x 20, its corner at the origin.
TopoDS_Shape block() { return BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 40, 20, 20).Shape(); }

TopoDS_Shape rod(const gp_Pnt& from, const gp_Dir& dir, double length, double radius = 3) {
    return BRepPrimAPI_MakeCylinder(gp_Ax2(from, dir), radius, length).Shape();
}

// The outermost flat face that looks in that direction.
TopoDS_Face faceTowards(const TopoDS_Shape& body, const gp_Dir& dir) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(body, TopAbs_FACE, m);
    TopoDS_Face best;
    double farthest = -1e9;
    for (int i = 1; i <= m.Extent(); ++i) {
        const TopoDS_Face f = TopoDS::Face(m(i));
        const BRepAdaptor_Surface s(f);
        if (s.GetType() != GeomAbs_Plane) continue;
        gp_Dir n = s.Plane().Axis().Direction();
        if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
        const double at = gp_Vec(gp_Pnt(0, 0, 0), s.Plane().Location()).Dot(gp_Vec(dir));
        if (n.IsEqual(dir, 1e-3) && at > farthest) { farthest = at; best = f; }
    }
    return best;
}

struct Outcome {
    bool done = false;
    TopoDS_Shape body;
};

Outcome move(const TopoDS_Shape& body, const TopoDS_Face& face, Kind kind) {
    Document doc;
    const int id = doc.addBody(body, "Body");
    MoveFaceOp op;
    op.setBody(id);
    op.setFace(face);
    op.setKind(kind);
    const gp_Dir n = BRepAdaptor_Surface(face).Plane().Axis().Direction();
    const gp_Dir across = std::abs(n.X()) < 0.9 ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0);
    op.setMoveVector(gp_Vec(across) * 2);
    op.setRotation(across, 0.12);
    op.setScaleFactor(0.8);
    op.setTwist(0.2);
    Outcome out;
    out.done = op.execute(doc);
    out.body = doc.getBody(id);
    return out;
}

void refusedAndUntouched(const TopoDS_Shape& body, const char* what) {
    for (Kind kind : kAll) {
        const Outcome o = move(body, faceTowards(body, gp_Dir(0, 0, 1)), kind);
        EXPECT_FALSE(o.done) << what << ", kind " << static_cast<int>(kind);
        EXPECT_TRUE(o.body.IsSame(body)) << what << ", kind " << static_cast<int>(kind);
    }
}

} // namespace

TEST(MoveFaceKeepsFeatures, AHoleThroughTheSidesIsNotFilled) {
    refusedAndUntouched(
        BRepAlgoAPI_Cut(block(), rod(gp_Pnt(20, -1, 10), gp_Dir(0, 1, 0), 30)).Shape(), "hole");
    // A small one counts as well: 0.02 percent of the block.
    refusedAndUntouched(
        BRepAlgoAPI_Cut(block(), rod(gp_Pnt(20, -1, 10), gp_Dir(0, 1, 0), 5, 0.5)).Shape(),
        "small hole");
    // And a mark of 1 x 0.5 mm, 0.2 mm deep.
    refusedAndUntouched(
        BRepAlgoAPI_Cut(block(), BRepPrimAPI_MakeBox(gp_Pnt(20, 0, 10), 1, 0.2, 0.5).Shape()).Shape(),
        "shallow mark");
}

// The walls inside a hollow box have nothing behind them that could move along. The move
// swept material into the hollow, or took it out of the walls.
TEST(MoveFaceKeepsFeatures, AWallInAHollowDoesNotSweep) {
    for (const double wall : {0.5, 2.0}) {
        Document doc;
        const int id = doc.addBody(block(), "Body");
        ShellOp shell;
        shell.setBody(id);
        shell.setThickness(wall);
        shell.addFaceToRemove(faceTowards(doc.getBody(id), gp_Dir(0, 0, 1)));
        ASSERT_TRUE(shell.execute(doc));
        const TopoDS_Shape body = doc.getBody(id);
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(body, TopAbs_FACE, faces);
        int inside = 0;
        for (int i = 1; i <= faces.Extent(); ++i) {
            const TopoDS_Face face = TopoDS::Face(faces(i));
            Bnd_Box box;
            BRepBndLib::Add(face, box);
            double x0, y0, z0, x1, y1, z1;
            box.Get(x0, y0, z0, x1, y1, z1);
            if (x0 < 0.1 || y0 < 0.1 || x1 > 39.9 || y1 > 19.9) continue;
            ++inside;
            for (Kind kind : kAll) {
                const Outcome o = move(body, face, kind);
                EXPECT_FALSE(o.done) << "wall " << wall << ", face " << i << ", kind "
                                     << static_cast<int>(kind);
                EXPECT_TRUE(o.body.IsSame(body));
            }
        }
        EXPECT_EQ(inside, 5);
    }
}

TEST(MoveFaceKeepsFeatures, APocketOrABossOnTheSideIsNotLost) {
    refusedAndUntouched(
        BRepAlgoAPI_Cut(block(), rod(gp_Pnt(20, -1, 10), gp_Dir(0, 1, 0), 6)).Shape(), "pocket");
    refusedAndUntouched(
        BRepAlgoAPI_Fuse(block(), rod(gp_Pnt(20, 1, 10), gp_Dir(0, -1, 0), 6)).Shape(), "boss");
}

TEST(MoveFaceKeepsFeatures, APocketInTheMovedFaceStays) {
    const TopoDS_Shape body =
        BRepAlgoAPI_Cut(block(), rod(gp_Pnt(12, 10, 21), gp_Dir(0, 0, -1), 6)).Shape();
    ASSERT_EQ(faceCount(body), 8);
    for (Kind kind : {Kind::Translate, Kind::Rotate, Kind::Scale}) {
        const Outcome o = move(body, faceTowards(body, gp_Dir(0, 0, 1)), kind);
        ASSERT_TRUE(o.done) << static_cast<int>(kind);
        EXPECT_EQ(faceCount(o.body), 8) << static_cast<int>(kind);
        EXPECT_TRUE(BRepCheck_Analyzer(o.body).IsValid());
    }
    // The slide keeps the volume, so it shows the pocket.
    const Outcome slid = move(body, faceTowards(body, gp_Dir(0, 0, 1)), Kind::Translate);
    EXPECT_NEAR(volume(slid.body), volume(body), 1e-3 * volume(body));
}

// A block with one vertical edge rounded. Its walls end at the rounding, so they are no prism.
TEST(MoveFaceKeepsFeatures, ARoundedBlockIsNotCrippled) {
    const TopoDS_Shape whole = block();
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(whole, TopAbs_EDGE, edges);
    int rounded = 0;
    for (int i = 1; i <= edges.Extent(); ++i) {
        Bnd_Box box;
        BRepBndLib::Add(edges(i), box);
        double x0, y0, z0, x1, y1, z1;
        box.Get(x0, y0, z0, x1, y1, z1);
        if (z1 - z0 > 10 && x0 > 30 && y0 > 10) rounded = i;
    }
    ASSERT_GT(rounded, 0);
    BRepFilletAPI_MakeFillet fillet(whole);
    fillet.Add(3.0, TopoDS::Edge(edges(rounded)));
    const TopoDS_Shape body = fillet.Shape();
    const double before = volume(body);

    for (const gp_Dir& side : {gp_Dir(1, 0, 0), gp_Dir(-1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, -1, 0)})
        for (Kind kind : {Kind::Scale, Kind::Twist}) {
            const Outcome o = move(body, faceTowards(body, side), kind);
            EXPECT_GT(volume(o.body), 0.7 * before)
                << side.X() << " " << side.Y() << ", kind " << static_cast<int>(kind);
        }

    // Its top is the end of a prism. The twist leaned over, because the height was measured
    // from the middle of the corners to the middle of the area.
    const Outcome twisted = move(body, faceTowards(body, gp_Dir(0, 0, 1)), Kind::Twist);
    ASSERT_TRUE(twisted.done);
    EXPECT_NEAR(volume(twisted.body), before, 0.01 * before);
    GProp_GProps was, is;
    BRepGProp::VolumeProperties(body, was);
    BRepGProp::VolumeProperties(twisted.body, is);
    EXPECT_LT(was.CentreOfMass().Distance(is.CentreOfMass()), 0.1);
}
