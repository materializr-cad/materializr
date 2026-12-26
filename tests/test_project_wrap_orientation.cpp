// A sketch wrapped onto a cylinder must read the same from outside as it does
// in the sketch. The wrap used a fixed u direction, which only holds for one
// relation between the cylinder's axis and the sketch's Y; a standing cylinder
// (axis along the sketch's up) came out mirrored (1.8.0 beta report: engraved
// text mirrored on a Cylinder primitive).
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "modeling/DeleteSketchOp.h"
#include "modeling/ProjectSketchOp.h"
#include "modeling/Sketch.h"

#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <memory>

using namespace materializr;

namespace {
// First moment (mass * centroid) of a solid.
gp_Vec moment(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return gp_Vec(gp_Pnt(0, 0, 0), g.CentreOfMass()) * g.Mass();
}

// Engrave an "L" drawn RIGHT of the sketch origin onto a cylinder whose axis
// runs along `axisDir`; return the x (viewer's right) of the removed material.
double engravedX(const gp_Dir& axisDir, bool mirror = false) {
    Document doc;
    TopoDS_Shape cylShape =
        BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, 0), axisDir), 10.0, 40.0).Shape();
    // Centre the cylinder on the origin so +/- axis both span the sketch.
    gp_Trsf mv;
    mv.SetTranslation(gp_Vec(axisDir) * -20.0);
    cylShape.Move(TopLoc_Location(mv));
    const int body = doc.addBody(cylShape, "Cyl");

    auto sk = std::make_shared<Sketch>();
    // Viewer looks down -Z from z = 30: sketch X is world X (right), Y is world Y (up).
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 30), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const glm::vec2 pts[] = {{2, -4}, {8, -4}, {8, -2}, {4, -2}, {4, 6}, {2, 6}};
    int ids[6];
    for (int i = 0; i < 6; ++i) ids[i] = sk->addPoint(pts[i]);
    for (int i = 0; i < 6; ++i) sk->addLine(ids[i], ids[(i + 1) % 6]);
    const int sid = doc.addSketch(sk, "Sketch 1");

    TopoDS_Face side;
    for (TopExp_Explorer e(doc.getBody(body), TopAbs_FACE); e.More(); e.Next()) {
        BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
        if (a.GetType() == GeomAbs_Cylinder) side = TopoDS::Face(e.Current());
    }
    if (side.IsNull()) return 1e9;

    const gp_Vec before = moment(doc.getBody(body));
    GProp_GProps g0; BRepGProp::VolumeProperties(doc.getBody(body), g0);
    ProjectSketchOp op;
    op.setBody(body);
    op.setTargetFace(side);
    op.setSketchId(sid);
    op.setDepth(1.0);
    op.setMode(ProjectSketchOp::Mode::Engrave);
    op.setMirror(mirror);
    if (!op.execute(doc)) return 1e9;
    const gp_Vec after = moment(doc.getBody(body));
    GProp_GProps g1; BRepGProp::VolumeProperties(doc.getBody(body), g1);
    const double removed = g0.Mass() - g1.Mass();
    if (removed < 1e-6) return 1e9;
    return (before - after).X() / removed;
}
} // namespace

TEST(ProjectWrapOrientation, MarkRightOfOriginStaysRightWhateverTheAxisDirection) {
    EXPECT_GT(engravedX(gp_Dir(0, 1, 0)), 0.5) << "axis along sketch +Y: mirrored";
    EXPECT_GT(engravedX(gp_Dir(0, -1, 0)), 0.5) << "axis along sketch -Y: mirrored";
}

// The wrap can only guess which way round the result should read, so the user
// chooses: "Mirrored" flips the selection about its OWN centre line - it lands
// where it was drawn but reads the other way round (the L's foot points the
// other way, which moves the centre of the removed material the other way).
TEST(ProjectWrapOrientation, MirroredFlipsTheMarkInPlace) {
    const double asDrawn = engravedX(gp_Dir(0, 1, 0), false);
    const double mirrored = engravedX(gp_Dir(0, 1, 0), true);
    ASSERT_LT(std::fabs(asDrawn), 100.0);
    ASSERT_LT(std::fabs(mirrored), 100.0);
    EXPECT_GT(mirrored, 0.5) << "still on the right of the origin, not swung round the body";
    EXPECT_GT(std::fabs(asDrawn - mirrored), 0.3) << "it must actually read the other way";
    EXPECT_NEAR(0.5 * (asDrawn + mirrored), 10.0 * std::sin(0.5), 0.6)
        << "mirrored about the middle of the drawn extent (x = 2..8)";
}

// 11-6-26: an engraving/embossing made with Project did not follow its sketch -
// editing the sketch left it where it was, and deleting the sketch left it in the
// body. It is a sketch-driven step like an extrude: the cascade replays from it,
// and a sketch delete switches it off.
TEST(ProjectCascade, FollowsItsSketchAndGoesWhenTheSketchIsDeleted) {
    Document doc;
    History hist;
    // A standing cylinder (axis along the sketch's up), centred on the origin.
    TopoDS_Shape cylShape =
        BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)), 10.0, 40.0).Shape();
    gp_Trsf mv;
    mv.SetTranslation(gp_Vec(0, -20, 0));
    cylShape.Move(TopLoc_Location(mv));
    const int body = doc.addBody(cylShape, "Cyl");
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 30), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const glm::vec2 pts[] = {{-3, 2}, {3, 2}, {3, 8}, {-3, 8}};
    int ids[4];
    for (int i = 0; i < 4; ++i) ids[i] = sk->addPoint(pts[i]);
    for (int i = 0; i < 4; ++i) sk->addLine(ids[i], ids[(i + 1) % 4]);
    const int sid = doc.addSketch(sk, "Mark");

    TopoDS_Face side;
    for (TopExp_Explorer e(doc.getBody(body), TopAbs_FACE); e.More(); e.Next()) {
        BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
        if (a.GetType() == GeomAbs_Cylinder) side = TopoDS::Face(e.Current());
    }
    ASSERT_FALSE(side.IsNull());
    GProp_GProps g0; BRepGProp::VolumeProperties(doc.getBody(body), g0);
    const double whole = g0.Mass();

    auto pj = std::make_unique<ProjectSketchOp>();
    pj->setBody(body);
    pj->setTargetFace(side);
    pj->setSketchId(sid);
    pj->setDepth(1.0);
    ASSERT_TRUE(hist.pushOperation(std::move(pj), doc));
    GProp_GProps g1; BRepGProp::VolumeProperties(doc.getBody(body), g1);
    const double engraved = g1.Mass();
    ASSERT_LT(engraved, whole - 1e-3);

    int matched = 0;
    EXPECT_EQ(rederiveSketchDrivenOps(hist, doc, sid, &matched), 0);
    EXPECT_EQ(matched, 1);
    EXPECT_TRUE(opBuiltFromSketch(hist.getStep(0), sid));

    // Make the mark twice as tall; the replay engraves the new shape.
    sk->movePoint(ids[2], {3, 14});
    sk->movePoint(ids[3], {-3, 14});
    EXPECT_EQ(rederiveSketchDrivenOps(hist, doc, sid), 0);
    ASSERT_TRUE(hist.editStep(0, doc, /*transactional=*/true));
    GProp_GProps g2; BRepGProp::VolumeProperties(doc.getBody(body), g2);
    EXPECT_LT(g2.Mass(), engraved - 1e-3) << "the engraving followed the edited sketch";

    // Delete the sketch: the engraving goes with it, one Undo brings both back.
    auto del = std::make_unique<DeleteSketchOp>();
    del->setSketchId(sid);
    del->addSuppressedStep(const_cast<Operation*>(hist.getStep(0)));
    ASSERT_TRUE(hist.pushOperation(std::move(del), doc));
    GProp_GProps g3; BRepGProp::VolumeProperties(doc.getBody(body), g3);
    EXPECT_NEAR(g3.Mass(), whole, 1e-6);
    ASSERT_TRUE(hist.undo(doc));
    GProp_GProps g4; BRepGProp::VolumeProperties(doc.getBody(body), g4);
    EXPECT_NEAR(g4.Mass(), g2.Mass(), 1e-6);
}

// ---- Radial walls (cylinders) --------------------------------------------------
// A wrapped mark used to be pushed straight along the sketch's normal, so a wide
// one cut in at a slant toward its sides (the Takuya report: "the edges cut
// diagonally into the side"). With radial walls the stamp is the region between two
// concentric cylinders, so its volume is exact: area * (depth -/+ depth^2 / 2r).
namespace {
struct WrapResult { bool ok = false; double delta = 0.0; bool valid = false; };

WrapResult wrapRect(bool radial, ProjectSketchOp::Mode mode, double depth, bool withHole,
                    bool serializeRoundTrip = false, float halfWidth = 6.0f) {
    WrapResult out;
    Document doc;
    TopoDS_Shape cylShape =
        BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)), 10.0, 40.0).Shape();
    gp_Trsf mv;
    mv.SetTranslation(gp_Vec(0, -20, 0));
    cylShape.Move(TopLoc_Location(mv));
    const int body = doc.addBody(cylShape, "Cyl");
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 30), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    auto rect = [&](float x0, float y0, float x1, float y1) {
        const glm::vec2 p[] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        int id[4];
        for (int i = 0; i < 4; ++i) id[i] = sk->addPoint(p[i]);
        for (int i = 0; i < 4; ++i) sk->addLine(id[i], id[(i + 1) % 4]);
    };
    rect(-halfWidth, 2, halfWidth, 8);     // 12 x 6 = 72, about +/-34 degrees round
    if (withHole) rect(-2, 4, 2, 6);       // 4 x 2 = 8 left out
    const int sid = doc.addSketch(sk, "Mark");

    TopoDS_Face side;
    for (TopExp_Explorer e(doc.getBody(body), TopAbs_FACE); e.More(); e.Next()) {
        BRepAdaptor_Surface a(TopoDS::Face(e.Current()));
        if (a.GetType() == GeomAbs_Cylinder) side = TopoDS::Face(e.Current());
    }
    if (side.IsNull()) return out;
    GProp_GProps g0; BRepGProp::VolumeProperties(doc.getBody(body), g0);

    ProjectSketchOp op;
    op.setBody(body);
    op.setTargetFace(side);
    op.setSketchId(sid);
    op.setDepth(depth);
    op.setMode(mode);
    op.setRadial(radial);
    if (withHole) {
        // Only the region that HAS the hole: the island inside it is a region of
        // its own and would otherwise be engraved too, filling the hole back in.
        const auto regions = sk->buildRegions();
        for (size_t i = 0; i < regions.size(); ++i)
            if (!regions[i].holeWires.empty()) op.setRegionFilter({static_cast<int>(i)});
    }
    if (serializeRoundTrip) {
        ProjectSketchOp copy;
        if (!copy.deserializeParams(op.serializeParams()) || copy.getRadial() != radial) return out;
    }
    if (!op.execute(doc)) return out;
    GProp_GProps g1; BRepGProp::VolumeProperties(doc.getBody(body), g1);
    out.ok = true;
    out.delta = mode == ProjectSketchOp::Mode::Engrave ? g0.Mass() - g1.Mass()
                                                       : g1.Mass() - g0.Mass();
    out.valid = BRepCheck_Analyzer(doc.getBody(body)).IsValid();
    return out;
}
} // namespace

TEST(ProjectRadial, EngraveRemovesTheExactRadialSlab) {
    const auto r = wrapRect(true, ProjectSketchOp::Mode::Engrave, 2.0, false);
    ASSERT_TRUE(r.ok);
    EXPECT_TRUE(r.valid);
    EXPECT_NEAR(r.delta, 72.0 * (2.0 - 4.0 / 20.0), 72.0 * 1.8 * 0.01);
}

TEST(ProjectRadial, EmbossAddsTheExactRadialSlab) {
    const auto r = wrapRect(true, ProjectSketchOp::Mode::Emboss, 2.0, false);
    ASSERT_TRUE(r.ok);
    EXPECT_TRUE(r.valid);
    EXPECT_NEAR(r.delta, 72.0 * (2.0 + 4.0 / 20.0), 72.0 * 2.2 * 0.01);
}

TEST(ProjectRadial, AMarkWithAHoleKeepsTheHoleUntouched) {
    const auto r = wrapRect(true, ProjectSketchOp::Mode::Engrave, 1.5, true);
    ASSERT_TRUE(r.ok);
    EXPECT_TRUE(r.valid);
    EXPECT_NEAR(r.delta, (72.0 - 8.0) * (1.5 - 2.25 / 20.0), 64.0 * 1.4 * 0.01);
}

TEST(ProjectRadial, TheStraightStampIsStillWhatTheOptionOffGives) {
    // Nothing changes for existing projects: the straight push removes a different
    // (larger) amount than the radial one for the same wide mark.
    const auto straight = wrapRect(false, ProjectSketchOp::Mode::Engrave, 2.0, false);
    const auto radial = wrapRect(true, ProjectSketchOp::Mode::Engrave, 2.0, false);
    ASSERT_TRUE(straight.ok);
    ASSERT_TRUE(radial.ok);
    EXPECT_GT(std::fabs(straight.delta - radial.delta), 0.5);
}

TEST(ProjectRadial, TheOptionSurvivesSaveAndReload) {
    ProjectSketchOp op;
    op.setRadial(true);
    ProjectSketchOp copy;
    ASSERT_TRUE(copy.deserializeParams(op.serializeParams()));
    EXPECT_TRUE(copy.getRadial());
    ProjectSketchOp plain, plainCopy;
    ASSERT_TRUE(plainCopy.deserializeParams(plain.serializeParams()));
    EXPECT_FALSE(plainCopy.getRadial()) << "files saved before the option stay as they were";
}

TEST(ProjectRadial, AMarkWiderThanTheSilhouetteWrapsRoundWithSquareEdges) {
    // Takuya's case: lettering wider than the cylinder is across. 35 mm on a 10 mm
    // radius runs 200 degrees round - far past the silhouette, where a straight push
    // cuts in at a slant. The radial stamp still removes the exact slab.
    for (auto mode : {ProjectSketchOp::Mode::Engrave, ProjectSketchOp::Mode::Emboss}) {
        const auto r = wrapRect(true, mode, 1.0, false, false, 17.5f);
        ASSERT_TRUE(r.ok) << (mode == ProjectSketchOp::Mode::Engrave ? "engrave" : "emboss");
        EXPECT_TRUE(r.valid);
        const double k = mode == ProjectSketchOp::Mode::Engrave ? (1.0 - 1.0 / 20.0)
                                                                : (1.0 + 1.0 / 20.0);
        EXPECT_NEAR(r.delta, 35.0 * 6.0 * k, 35.0 * 6.0 * k * 0.01);
    }
}

// #252: a sketch drawn ON the face it is projected onto (its plane is the face's
// plane) engraved nothing - "toward the face" was a dot product of exactly 0, and
// its sign sent the cut out into the air. It must go into the body by the depth
// asked for, whichever way the sketch's normal points.
namespace {
// A 10 mm box; a circle of radius 3 over the middle of its top face (z = 10), in a
// sketch whose plane is at height sketchZ; project it onto the top face by `depth`.
// hostFace: the sketch was drawn on the top face, so it carries that face as its
// host (Sketch on Face does this) - and keeps it when the sketch is moved off.
double volumeChange(const gp_Dir& sketchNormal, ProjectSketchOp::Mode mode,
                    double sketchZ = 10.0, bool hostFace = false, double depth = 5.0) {
    Document doc;
    const int body = doc.addBody(BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape(), "Box");
    TopoDS_Face top;
    for (TopExp_Explorer e(doc.getBody(body), TopAbs_FACE); e.More(); e.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(e.Current(), g);
        if (std::fabs(g.CentreOfMass().Z() - 10.0) < 1e-6) top = TopoDS::Face(e.Current());
    }
    if (top.IsNull()) return 1e9;

    auto sk = std::make_shared<Sketch>();
    // Origin over a corner of the top face, as a sketch on a face is.
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, sketchZ), sketchNormal, gp_Dir(1, 0, 0))));
    if (hostFace) sk->setSourceFace(top);
    const glm::vec2 c = sketchNormal.Z() > 0 ? glm::vec2(5, 5) : glm::vec2(5, -5);
    sk->addCircle(sk->addPoint(c), 3.0);
    const int sid = doc.addSketch(sk, "Sketch 1");

    GProp_GProps g0; BRepGProp::VolumeProperties(doc.getBody(body), g0);
    ProjectSketchOp op;
    op.setBody(body);
    op.setTargetFace(top);
    op.setSketchId(sid);
    op.setDepth(depth);
    op.setMode(mode);
    if (!op.execute(doc)) return 1e9;
    GProp_GProps g1; BRepGProp::VolumeProperties(doc.getBody(body), g1);
    return g1.Mass() - g0.Mass();
}
} // namespace

TEST(ProjectOnItsOwnFace, EngraveCutsInByTheDepth) {
    const double want = M_PI * 9.0 * 5.0;
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Engrave), -want, 0.5);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, -1), ProjectSketchOp::Mode::Engrave), -want, 0.5);
}

TEST(ProjectOnItsOwnFace, EmbossRaisesByTheDepth) {
    const double want = M_PI * 9.0 * 5.0;
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Emboss), want, 0.5);
}

// A sketch BEHIND the face - on the box's base plane, or below the box - projected
// onto the top face. The cut ran along the sketch's normal "toward the face",
// which from behind points out of the body: it started 0.05 mm inside the face and
// went into the air, so an engrave took a 1.4 mm^3 sliver and an emboss sank into
// the solid and added nothing. Engrave goes into the body, emboss out of the face,
// wherever the sketch sits.
TEST(ProjectFromBehindTheFace, EngraveCutsInByTheDepth) {
    const double want = M_PI * 9.0 * 5.0;
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Engrave, 0.0), -want, 0.5);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Engrave, 5.0), -want, 0.5);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, -1), ProjectSketchOp::Mode::Engrave, -4.0), -want, 0.5);
}

TEST(ProjectFromBehindTheFace, EmbossRaisesByTheDepth) {
    const double want = M_PI * 9.0 * 5.0;
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Emboss, 0.0), want, 0.5);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, -1), ProjectSketchOp::Mode::Emboss, -4.0), want, 0.5);
}

// The sketch in front of the face is the case that always worked; it must stay so.
TEST(ProjectFromInFrontOfTheFace, EngraveAndEmbossByTheDepth) {
    const double want = M_PI * 9.0 * 5.0;
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Engrave, 13.0), -want, 0.5);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, -1), ProjectSketchOp::Mode::Engrave, 13.0), -want, 0.5);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Emboss, 13.0), want, 0.5);
}

// #252, second project: a circle sketched on the top face, projected, then the sketch
// moved 3 mm up. The sketch still carried the top face as its host, where it was,
// and "all regions" took that whole face as a region too: the box lost its whole
// top 5 mm, leaving 500 of 1000 mm^3. Only the drawn shapes are projected.
TEST(ProjectSketchWithAHostFace, OnlyTheDrawnShapesAreProjected) {
    const double want = M_PI * 9.0 * 5.0;
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Engrave, 10.0, true), -want, 0.5);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Engrave, 13.0, true), -want, 0.5);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Emboss, 13.0, true), want, 0.5);
}

// #251: the panel lets 0.01 mm be typed. Its depth is a float, and 0.01f widened to
// double is 0.0099999998 - just under the operation's own 0.01 floor, which then
// refused the smallest depth the panel offers. Engrave and emboss at 0.01 mm.
TEST(ProjectSmallestDepth, APointZeroOneMillimetreDepthFromTheFloatPanelIsApplied) {
    const double depth = static_cast<double>(0.01f);
    const double want = M_PI * 9.0 * depth;
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Engrave, 10.0, false, depth),
                -want, want * 0.05);
    EXPECT_NEAR(volumeChange(gp_Dir(0, 0, 1), ProjectSketchOp::Mode::Emboss, 10.0, false, depth),
                want, want * 0.05);
}
