// What the bug hunter can do to a part. A new step of the app gets an entry here; the test
// HuntKnowsEveryStep fails until it has one. docs/bug-hunt.md says how.
#include "Hunt.h"

#include "modeling/AlignOp.h"
#include "modeling/BooleanOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/ConstructionAxisOp.h"
#include "modeling/ConstructionPlaneOp.h"
#include "modeling/CopyOp.h"
#include "modeling/DefeatureOp.h"
#include "modeling/OffsetFaceOp.h"
#include "modeling/SurfaceEditOps.h"
#include "modeling/SurfaceExtrudeOp.h"
#include "modeling/TrimSurfaceOp.h"
#include "modeling/DeleteOp.h"
#include "modeling/DuplicateSketchOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FaceTweakOp.h"
#include "modeling/FilletOp.h"
#include "modeling/LoftOp.h"
#include "modeling/MirrorOp.h"
#include "modeling/MoveFaceOp.h"
#include "modeling/MoveHoleOp.h"
#include "modeling/PatternOp.h"
#include "modeling/PrimitiveOp.h"
#include "modeling/ProjectSketchOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/ResizeCylindricalOp.h"
#include "modeling/RevolveOp.h"
#include "modeling/ScaleFaceOp.h"
#include "modeling/SeparateBodyOp.h"
#include "modeling/ShellOp.h"
#include "modeling/Sketch.h"
#include "modeling/SplitBodyOp.h"
#include "modeling/SweepOp.h"
#include "modeling/TaperOp.h"
#include "modeling/ThreadOp.h"
#include "modeling/TransformOp.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>

using namespace materializr;

namespace hunt {
namespace {

using Step = std::unique_ptr<Operation>;

std::string text(const char* format, ...) {
    char out[200];
    va_list args;
    va_start(args, format);
    std::vsnprintf(out, sizeof(out), format, args);
    va_end(args);
    return out;
}

// ---- Finding something to work on ---------------------------------------------------------

gp_Pnt centreOf(const TopoDS_Shape& face) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(face, g);
    return g.CentreOfMass();
}

// By place, not in the order of the kernel: that can be another one after a rebuild.
template <class T>
std::vector<T> byPlace(std::vector<std::pair<gp_Pnt, T>> found) {
    auto key = [](const gp_Pnt& p) {
        return std::array<double, 3>{std::round(p.X() * 1e3), std::round(p.Y() * 1e3),
                                     std::round(p.Z() * 1e3)};
    };
    std::stable_sort(found.begin(), found.end(),
                     [&](const auto& a, const auto& b) { return key(a.first) < key(b.first); });
    std::vector<T> out;
    for (auto& [place, thing] : found) out.push_back(thing);
    return out;
}

std::vector<TopoDS_Edge> straightEdges(const TopoDS_Shape& body) {
    std::vector<std::pair<gp_Pnt, TopoDS_Edge>> found;
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(body, TopAbs_EDGE, all);
    for (int i = 1; i <= all.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(all(i));
        if (BRep_Tool::Degenerated(edge)) continue;
        const BRepAdaptor_Curve curve(edge);
        if (curve.GetType() != GeomAbs_Line) continue;
        found.push_back({curve.Value((curve.FirstParameter() + curve.LastParameter()) / 2), edge});
    }
    return byPlace(std::move(found));
}

std::vector<TopoDS_Face> faces(const TopoDS_Shape& body, bool flat) {
    std::vector<std::pair<gp_Pnt, TopoDS_Face>> found;
    TopTools_IndexedMapOfShape all;
    TopExp::MapShapes(body, TopAbs_FACE, all);
    for (int i = 1; i <= all.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(all(i));
        if ((BRepAdaptor_Surface(face).GetType() == GeomAbs_Plane) == flat)
            found.push_back({centreOf(face), face});
    }
    return byPlace(std::move(found));
}

struct Cylinder {
    TopoDS_Face wall;
    gp_Ax2 axis;   // at its lower end
    double radius, height;
    bool hole;
};

std::vector<Cylinder> cylinders(const TopoDS_Shape& body) {
    std::vector<Cylinder> out;
    for (const TopoDS_Face& face : faces(body, /*flat=*/false)) {
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Cylinder) continue;
        double u0, u1, v0, v1;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        if (u1 - u0 < 6.2 || v1 - v0 < 0.5) continue;   // not all the way round
        const gp_Cylinder c = surface.Cylinder();
        gp_Pnt at;
        gp_Vec outward;
        BRepGProp_Face(face).Normal((u0 + u1) / 2, (v0 + v1) / 2, at, outward);
        const gp_Vec along(c.Axis().Direction());
        gp_Vec away(c.Location(), at);
        away -= along * away.Dot(along);
        out.push_back({face, gp_Ax2(c.Location().Translated(along * v0), c.Axis().Direction(),
                                    c.XAxis().Direction()),
                       c.Radius(), v1 - v0, outward.Dot(away) < 0});
    }
    return out;
}

gp_Pnt middleOf(const TopoDS_Shape& body) {
    Bnd_Box box;
    BRepBndLib::Add(body, box);
    return gp_Pnt((box.CornerMin().XYZ() + box.CornerMax().XYZ()) * 0.5);
}

template <class T> const T* any(const std::vector<T>& all, Dice& dice, int* number = nullptr) {
    if (all.empty()) return nullptr;
    const int i = dice.below(static_cast<int>(all.size()));
    if (number) *number = i;
    return &all[i];
}

// ---- Sketches --------------------------------------------------------------------------------

std::shared_ptr<Sketch> sketchOn(const gp_Pnt& at, const gp_Dir& normal, const gp_Dir& right) {
    auto sketch = std::make_shared<Sketch>();
    sketch->setPlane(gp_Pln(gp_Ax3(at, normal, right)));
    return sketch;
}
std::shared_ptr<Sketch> flatSketch(double height) {
    return sketchOn(gp_Pnt(0, 0, height), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0));
}
void rectangle(Sketch& sketch, double x, double y, double wide, double deep) {
    sketch.addRectangle({static_cast<float>(x), static_cast<float>(y)},
                        {static_cast<float>(x + wide), static_cast<float>(y + deep)});
}
void circle(Sketch& sketch, double x, double y, double radius) {
    sketch.addCircle(sketch.addPoint({static_cast<float>(x), static_cast<float>(y)}),
                     static_cast<float>(radius));
}

// A place and a size on a coarse grid, so that parts often touch, overlap and line up.
struct Block {
    double x, y, wide, deep, high;
    explicit Block(Dice& dice)
        : x(15.0 * dice.below(5)), y(15.0 * dice.below(4)), wide(10 + 10.0 * dice.below(4)),
          deep(10 + 10.0 * dice.below(4)), high(5 + 5.0 * dice.below(5)) {}
};

// ---- The steps -----------------------------------------------------------------------------

Step extrude(World& w, int body, Dice& dice, std::string& what) {
    const Block b(dice);
    auto op = std::make_unique<ExtrudeOp>();
    if (body < 0 || dice.below(5) < 2) {
        auto sketch = flatSketch(15.0 * dice.below(3));
        rectangle(*sketch, b.x, b.y, b.wide, b.deep);
        op->setSketchSource(w.doc->addSketch(sketch));
        op->setDistance(b.high);
        const bool symmetric = dice.below(4) == 0, draft = dice.below(4) == 0;
        if (symmetric) op->setDirection(ExtrudeDirection::Symmetric);
        if (draft) op->setDraftAngle(5);
        what = text("extrude %gx%gx%g at %g,%g%s%s", b.wide, b.deep, b.high, b.x, b.y,
                    symmetric ? " symmetric" : "", draft ? " with a draft" : "");
    } else {
        const int kind = dice.below(3);
        auto sketch = flatSketch(kind == 2 ? -1 : 2);
        if (kind == 2) {   // a round hole right through
            const gp_Pnt middle = middleOf(w.doc->getBody(body));
            circle(*sketch, middle.X(), middle.Y(), 2.5);
            what = text("round hole through body %d", body);
        } else {
            rectangle(*sketch, b.x + 3, b.y + 3, b.wide / 2, b.deep / 2);
            what = text("extrude %s body %d, %gx%gx%g at %g,%g", kind ? "joined to" : "cut from",
                        body, b.wide / 2, b.deep / 2, b.high + 4, b.x + 3, b.y + 3);
        }
        sketch->setSourceBody(body);
        op->setSketchSource(w.doc->addSketch(sketch));
        op->setDistance(kind == 2 ? 80 : b.high + 4);
        op->setMode(kind == 1 ? ExtrudeMode::Union : ExtrudeMode::Subtract);
        op->setTargetBody(body);
    }
    return op->rebuildProfileFromSketch(*w.doc) ? std::move(op) : nullptr;
}

Step loft(World& w, int, Dice& dice, std::string& what) {
    const Block b(dice);
    const bool round = dice.maybe(), ruled = dice.maybe();
    auto lower = flatSketch(0), upper = flatSketch(b.high + 10);
    rectangle(*lower, b.x, b.y, b.wide, b.deep);
    if (round) circle(*upper, b.x + b.wide / 2, b.y + b.deep / 2, b.wide / 3);
    else rectangle(*upper, b.x + 2, b.y + 3, b.wide - 5, b.deep - 5);
    auto op = std::make_unique<LoftOp>();
    for (const auto& sketch : {lower, upper}) {
        std::vector<TopoDS_Wire> holes;
        bool closed = false;
        const TopoDS_Wire outline = LoftOp::sectionFromSketch(sketch.get(), holes, &closed);
        if (!closed) return nullptr;
        op->addProfile(outline, holes, w.doc->addSketch(sketch), false);
    }
    op->setSolid(true);
    op->setRuled(ruled);
    what = text("loft %gx%g at %g,%g to a %s, %g high%s", b.wide, b.deep, b.x, b.y,
                round ? "circle" : "rectangle", b.high + 10, ruled ? ", ruled" : "");
    return op;
}

Step sweep(World& w, int, Dice& dice, std::string& what) {
    const Block b(dice);
    const bool round = dice.maybe(), slope = dice.maybe();
    auto profile = sketchOn(gp_Pnt(b.x, b.y, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0));
    if (round) circle(*profile, 0, 0, 2.5);
    else rectangle(*profile, -2, -2, 4, 5);
    auto path = sketchOn(gp_Pnt(b.x, b.y, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0));
    const float up = static_cast<float>(b.high + 10), across = static_cast<float>(b.wide);
    const int start = path->addPoint({0, 0}), corner = path->addPoint({0, up});
    path->addLine(start, corner);
    path->addLine(corner, path->addPoint({across, slope ? up + 8 : up}));
    auto op = std::make_unique<SweepOp>();
    const int profileId = w.doc->addSketch(profile);
    op->setSketchSources(profileId, w.doc->addSketch(path));
    op->setKeepPerpendicular(dice.maybe());
    what = text("sweep a %s at %g,%g", round ? "circle" : "rectangle", b.x, b.y);
    return op->rebuildFromSketches(*w.doc) ? std::move(op) : nullptr;
}

Step revolve(World& w, int body, Dice& dice, std::string& what) {
    const Block b(dice);
    auto profile = sketchOn(gp_Pnt(b.x, b.y, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0));
    rectangle(*profile, dice.maybe() ? 0 : 4, 0, 6, b.high);   // touching the axis, or not
    auto op = std::make_unique<RevolveOp>();
    op->setProfile(RevolveOp::profileFromSketch(*profile));
    const double angle = dice.oneOf({360.0, 90.0, 200.0});
    const int mode = body < 0 ? 0 : dice.below(4);
    if (mode) profile->setSourceBody(body);
    op->setSketchSource(w.doc->addSketch(profile));
    op->setAxis(gp_Ax1(gp_Pnt(b.x, b.y, 0), gp_Dir(0, 0, 1)));
    op->setAngle(angle);
    op->setMode(static_cast<RevolveMode>(mode));
    if (mode) op->setTargetBody(body);
    static const char* const names[] = {"new", "joined to", "cut from", "common with"};
    what = text("lathe at %g,%g by %g, %s", b.x, b.y, angle, names[mode]);
    if (mode) what += text(" body %d", body);
    return op;
}

Step primitive(World&, int, Dice& dice, std::string& what) {
    const Block b(dice);
    static const char* const names[] = {"box", "cylinder", "sphere", "cone", "torus"};
    const int kind = dice.maybe() ? 1 : dice.below(5);
    auto op = std::make_unique<PrimitiveOp>();
    op->setKind(static_cast<PrimitiveOp::Kind>(kind));
    op->setBoxExtents(b.wide, b.deep, b.high);
    op->setRadius(b.wide / 2);
    op->setTopRadius(2);
    op->setMinorRadius(1.5);
    op->setHeight(b.high + 5);
    op->setOrigin(b.x, b.y, 0);
    what = text("%s %gx%gx%g at %g,%g", names[kind], b.wide, b.deep, b.high, b.x, b.y);
    return op;
}

template <class Op> Step onEdge(World& w, int body, Dice& dice, std::string& what) {
    int number = 0;
    const auto edges = straightEdges(w.doc->getBody(body));
    const TopoDS_Edge* edge = any(edges, dice, &number);
    if (!edge) return nullptr;
    const double size = 1 + dice.below(3);
    auto op = std::make_unique<Op>();
    op->setBody(body);
    op->setEdges({*edge});
    if constexpr (std::is_same_v<Op, FilletOp>) op->setRadius(size);
    else op->setDistance(size);
    what = text("%s %g, edge %d of body %d", std::is_same_v<Op, FilletOp> ? "fillet" : "chamfer",
                size, number, body);
    return op;
}

Step boolean(World& w, int body, Dice& dice, std::string& what) {
    const std::vector<int> all = w.bodies();
    const int other = all[dice.below(static_cast<int>(all.size()))];
    if (other == body) return nullptr;
    static const char* const names[] = {"join", "subtract", "intersect"};
    const int mode = dice.below(3);
    auto op = std::make_unique<BooleanOp>();
    op->setTargetBodyId(body);
    op->setToolBodyId(other);
    op->setMode(mode == 0 ? BooleanMode::Union : mode == 1 ? BooleanMode::Subtract
                                                           : BooleanMode::Intersect);
    what = text("%s body %d and body %d", names[mode], body, other);
    return op;
}

Step transform(World&, int body, Dice& dice, std::string& what) {
    auto op = std::make_unique<TransformOp>();
    op->setBodyId(body);
    const int kind = dice.below(4);
    if (kind == 0) {
        const bool uneven = dice.maybe();
        op->setType(TransformType::Scale);
        if (uneven) op->setScaleXYZ(1.5, 1, 0.8);
        else op->setScale(1.5);
        op->setCenter(5, 6, 7);
        what = text("scale body %d%s", body, uneven ? " unevenly" : "");
    } else if (kind == 1) {
        const double x = 15.0 * dice.below(5) - 20;
        op->setType(TransformType::Translate);
        op->setTranslation(x, 15, 3);
        what = text("move step: body %d by %g,15,3", body, x);
    } else {
        const int angle = 30 + 30 * dice.below(4), tilt = dice.below(2);
        op->setType(TransformType::Rotate);
        op->setRotation(tilt, 0, 1, angle);
        op->setCenter(10, 5, 0);
        what = text("turn step: body %d by %d about %d,0,1", body, angle, tilt);
    }
    return op;
}

Step mirror(World&, int body, Dice& dice, std::string& what) {
    const int plane = dice.below(4);
    const bool keep = dice.maybe();
    auto op = std::make_unique<MirrorOp>();
    op->setBody(body);
    op->setPlane(static_cast<MirrorPlane>(plane));
    if (plane == 3) op->setCustomPlane(gp_Ax2(gp_Pnt(5, 7, 0), gp_Dir(1, 1, 0)));
    op->setKeepOriginal(keep);
    what = text("mirror body %d in plane %d%s", body, plane, keep ? ", keep it" : "");
    return op;
}

Step pattern(World&, int body, Dice& dice, std::string& what) {
    const bool round = dice.maybe();
    const int count = 2 + dice.below(3);
    auto op = std::make_unique<PatternOp>();
    op->setBody(body);
    op->setCount(count);
    op->setType(round ? PatternType::Radial : PatternType::Linear);
    if (round) {
        op->setRadialAxis(0, 0, 1);
        op->setRadialOrigin(-10, -20, 0);
        op->setTotalAngle(180);
    } else {
        op->setLinearSpacing(0, 0, 40);
    }
    what = text("%s pattern of body %d, %d times", round ? "round" : "straight", body, count);
    return op;
}

Step shell(World& w, int body, Dice& dice, std::string& what) {
    int number = 0;
    const auto flat = faces(w.doc->getBody(body), true);
    const TopoDS_Face* open = any(flat, dice, &number);
    if (!open) return nullptr;
    const int wall = 1 + dice.below(2);
    auto op = std::make_unique<ShellOp>();
    op->setBody(body);
    op->setThickness(wall);
    op->addFaceToRemove(*open);
    what = text("shell body %d, wall %d, open at face %d", body, wall, number);
    return op;
}

Step split(World& w, int body, Dice& dice, std::string& what) {
    const bool x = dice.maybe();
    auto op = std::make_unique<SplitBodyOp>();
    op->setBody(body);
    op->setSplitPlane(gp_Pln(middleOf(w.doc->getBody(body)), x ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0)));
    what = text("split body %d across %s", body, x ? "x" : "y");
    return op;
}

Step separate(World& w, int body, Dice&, std::string& what) {
    if (SeparateBodyOp::solidCount(w.doc->getBody(body)) < 2) return nullptr;
    auto op = std::make_unique<SeparateBodyOp>();
    op->setBody(body);
    what = text("separate body %d", body);
    return op;
}

Step copyBody(World&, int body, Dice&, std::string& what) {
    auto op = std::make_unique<CopyOp>();
    op->setSourceBodyId(body);
    op->setOffset(0, 60, 0);
    what = text("copy body %d", body);
    return op;
}

Step remove(World& w, int body, Dice&, std::string& what) {
    if (w.bodies().size() < 2) return nullptr;
    auto op = std::make_unique<DeleteOp>();
    op->setBodyId(body);
    what = text("delete body %d", body);
    return op;
}

Step align(World& w, int body, Dice& dice, std::string& what) {
    const std::vector<int> all = w.bodies();
    const int to = all[dice.below(static_cast<int>(all.size()))];
    if (to == body) return nullptr;
    auto op = std::make_unique<AlignOp>();
    op->setBodyId(body);
    op->setSourcePoint(middleOf(w.doc->getBody(body)));
    op->setTargetPoint(middleOf(w.doc->getBody(to)));
    what = text("align body %d with body %d", body, to);
    return op;
}

Step pushPull(World& w, int body, Dice& dice, std::string& what) {
    int number = 0;
    const auto flat = faces(w.doc->getBody(body), true);
    const TopoDS_Face* face = any(flat, dice, &number);
    if (!face) return nullptr;
    const double distance = dice.maybe() ? 4 : -2;
    const bool symmetric = dice.below(4) == 0;
    PushPullOp::Target target;
    target.sourceBodyId = body;
    target.profile = *face;
    auto op = std::make_unique<PushPullOp>();
    op->setTargets({target});
    op->setDistance(distance);
    if (symmetric) op->setSymmetric(true);
    what = text("push/pull %g%s, face %d of body %d", distance, symmetric ? " symmetric" : "",
                number, body);
    return op;
}

Step draft(World& w, int body, Dice& dice, std::string& what) {
    int number = 0;
    const auto flat = faces(w.doc->getBody(body), true);
    const TopoDS_Face* face = any(flat, dice, &number);
    if (!face) return nullptr;
    const int angle = 3 + dice.below(4);
    auto op = std::make_unique<TaperOp>();
    op->setBody(body);
    op->setAngleDeg(angle);
    op->addFace(*face);
    op->setDirection(0, 0, 1);
    op->setNeutralPoint(0, 0, 0);
    what = text("draft %d, face %d of body %d", angle, number, body);
    return op;
}

Step scaleFace(World& w, int body, Dice& dice, std::string& what) {
    int number = 0;
    const auto flat = faces(w.doc->getBody(body), true);
    const TopoDS_Face* face = any(flat, dice, &number);
    if (!face) return nullptr;
    const bool pinch = dice.maybe();
    auto op = std::make_unique<ScaleFaceOp>();
    op->setBody(body);
    op->setFace(*face);
    op->setScaleUV(60 + 10 * dice.below(3), 80);
    op->setLength(3);
    op->setMode(pinch ? ScaleFaceOp::Mode::Pinch : ScaleFaceOp::Mode::Extend);
    what = text("scale face %d of body %d, %s", number, body, pinch ? "pinch" : "extend");
    return op;
}

Step moveFace(World& w, int body, Dice& dice, std::string& what) {
    int number = 0;
    const auto flat = faces(w.doc->getBody(body), true);
    const TopoDS_Face* face = any(flat, dice, &number);
    if (!face) return nullptr;
    static const char* const names[] = {"slide", "tilt", "scale", "twist"};
    const int kind = dice.below(4);
    auto op = std::make_unique<MoveFaceOp>();
    op->setBody(body);
    op->setFace(*face);
    op->setKind(static_cast<MoveFaceOp::Kind>(kind));
    if (kind == 0) op->setMoveVector(gp_Vec(2, 1, 2 * dice.below(2)));
    else if (kind == 1) op->setRotation(gp_Dir(1, 0, 0), 0.12);
    else if (kind == 2) op->setScaleFactor(0.8);
    else op->setTwist(0.2);
    what = text("move face %d of body %d, %s", number, body, names[kind]);
    return op;
}

Step tweakFace(World& w, int body, Dice& dice, std::string& what) {
    int number = 0;
    const auto flat = faces(w.doc->getBody(body), true);
    const TopoDS_Face* face = any(flat, dice, &number);
    if (!face) return nullptr;
    gp_Trsf tilt;
    tilt.SetRotation(gp_Ax1(centreOf(*face), dice.maybe() ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0)), 0.1);
    auto op = std::make_unique<FaceTweakOp>();
    op->setBody(body);
    op->setFace(*face);
    op->setTransform(tilt);
    what = text("tweak face %d of body %d", number, body);
    return op;
}

Step removeFeature(World& w, int body, Dice& dice, std::string& what) {
    int number = 0;
    const auto round = faces(w.doc->getBody(body), false);
    const TopoDS_Face* face = any(round, dice, &number);
    if (!face) return nullptr;
    auto op = std::make_unique<DefeatureOp>();
    op->setBody(body);
    op->addFace(*face);
    what = text("remove round face %d of body %d", number, body);
    return op;
}

Step editDiameter(World& w, int body, Dice& dice, std::string& what) {
    const auto round = cylinders(w.doc->getBody(body));
    const Cylinder* c = any(round, dice);
    if (!c) return nullptr;
    const double lower = c->radius + (dice.maybe() ? 1 : -0.8);
    const double upper = dice.maybe() ? lower : lower * 0.8;
    auto op = std::make_unique<ResizeCylindricalOp>();
    op->setBody(body);
    op->setAxis(c->axis);
    op->setHeight(c->height);
    op->setOldRadii(c->radius, c->radius);
    op->setNewRadii(lower, upper);
    op->setIsHole(c->hole);
    what = text("diameter of a %s in body %d: radius %.2f to %.2f and %.2f", c->hole ? "hole" : "shaft",
                body, c->radius, lower, upper);
    return op;
}

Step moveHole(World& w, int body, Dice& dice, std::string& what) {
    std::vector<Cylinder> holes = cylinders(w.doc->getBody(body));
    holes.erase(std::remove_if(holes.begin(), holes.end(), [](const Cylinder& c) { return !c.hole; }),
                holes.end());
    const Cylinder* hole = any(holes, dice);
    if (!hole) return nullptr;
    const bool tilt = dice.maybe();
    auto op = std::make_unique<MoveHoleOp>();
    op->setBody(body);
    op->setSeedWall(hole->wall);
    op->setMoveVector(gp_Vec(hole->axis.XDirection()) * 1.5);
    op->setMode(tilt ? MoveHoleOp::Mode::Tilt : MoveHoleOp::Mode::Slide);
    what = text("%s a hole of body %d", tilt ? "tilt" : "slide", body);
    return op;
}

Step thread(World& w, int body, Dice& dice, std::string& what) {
    const auto round = cylinders(w.doc->getBody(body));
    const Cylinder* c = any(round, dice);
    if (!c) return nullptr;
    const double pitch = std::max({1.0, c->height / 6, c->radius * (0.2 + 0.05 * dice.below(3))});
    auto op = std::make_unique<ThreadOp>();
    op->setBody(body);
    op->setAxis(c->axis);
    op->setRadius(c->radius);
    op->setLength(c->height);
    op->setPitch(pitch);
    op->setDepth(pitch * 0.4);
    op->setIsHole(c->hole);
    op->setRightHanded(dice.maybe());
    what = text("thread on a %s of body %d, radius %.2f, pitch %.2f", c->hole ? "hole" : "shaft", body,
                c->radius, pitch);
    return op;
}

Step engrave(World& w, int body, Dice& dice, std::string& what) {
    const auto flat = faces(w.doc->getBody(body), true);
    const auto round = cylinders(w.doc->getBody(body));
    const int n = static_cast<int>(flat.size() + round.size());
    if (n == 0) return nullptr;
    const int number = dice.below(n), wall = number - static_cast<int>(flat.size());
    TopoDS_Face face;
    std::shared_ptr<Sketch> sketch;
    if (wall >= 0) {
        const Cylinder& c = round[wall];
        const gp_Dir out = c.axis.XDirection();
        const gp_Vec to = gp_Vec(c.axis.Direction()) * (c.height / 2) + gp_Vec(out) * (c.radius + 5);
        face = c.wall;
        sketch = sketchOn(c.axis.Location().Translated(to), out, c.axis.Direction());
    } else {
        face = flat[number];
        const gp_Ax3 place = BRepAdaptor_Surface(face).Plane().Position();
        gp_Dir out = place.Direction();
        if (face.Orientation() == TopAbs_REVERSED) out.Reverse();
        sketch = sketchOn(centreOf(face), out, place.XDirection());
    }
    const bool mark = dice.maybe(), raise = dice.maybe();
    if (mark) circle(*sketch, 0, 0, 1.8);
    else rectangle(*sketch, -2, -1.5, 4, 3);
    sketch->setSourceBody(body);
    auto op = std::make_unique<ProjectSketchOp>();
    op->setBody(body);
    op->setTargetFace(face);
    op->setSketchId(w.doc->addSketch(sketch));
    op->setDepth(0.6);
    op->setMode(raise ? ProjectSketchOp::Mode::Emboss : ProjectSketchOp::Mode::Engrave);
    what = text("%s a %s on %s face %d of body %d", raise ? "emboss" : "engrave",
                mark ? "circle" : "rectangle", wall >= 0 ? "round" : "flat",
                wall >= 0 ? wall : number, body);
    return op;
}

Step duplicateSketch(World& w, int, Dice& dice, std::string& what) {
    const std::vector<int> all = w.doc->getAllSketchIds();
    const int* id = any(all, dice);
    if (!id) return nullptr;
    auto op = std::make_unique<DuplicateSketchOp>();
    op->setCopy(std::make_shared<Sketch>(*w.doc->getSketch(*id)), *id, "Copy");
    what = text("duplicate sketch %d", *id);
    return op;
}

Step constructionPlane(World&, int, Dice& dice, std::string& what) {
    const double offset = 5 + 10.0 * dice.below(4);
    auto op = std::make_unique<ConstructionPlaneOp>();
    op->setType(PlaneCreationType::XY);
    op->setOffset(offset);
    what = text("construction plane %g above XY", offset);
    return op;
}

Step constructionAxis(World&, int, Dice& dice, std::string& what) {
    const double x = 10.0 * dice.below(4);
    auto op = std::make_unique<ConstructionAxisOp>();
    op->setType(AxisCreationType::TwoPoints);
    op->setPoints(gp_Pnt(x, 0, 0), gp_Pnt(x, 10, 20));
    what = text("construction axis from %g,0,0", x);
    return op;
}

// ---- Another value ----------------------------------------------------------------------------

double small(Dice& dice) { return 0.75 * (1 + dice.below(4)); }

template <class Op, class Set>
std::function<std::string(Operation&, Dice&)> value(Set set) {
    return [set](Operation& op, Dice& dice) { return set(static_cast<Op&>(op), dice); };
}

} // namespace

const std::vector<StepKind>& stepKinds() {
    static const std::vector<StepKind> table = [] {
        std::vector<StepKind> t;
        auto add = [&t](const char* typeId, auto make, std::function<std::string(Operation&, Dice&)> change,
                        bool needsBody = true, bool slow = false) {
            t.push_back({typeId, slow, needsBody, make, std::move(change)});
        };
        add("extrude", extrude, value<ExtrudeOp>([](ExtrudeOp& op, Dice& dice) {
                op.setDistance((op.getDistance() < 0 ? -1 : 1) * (9 + 3 * dice.below(4)));
                return text("extrude distance %g", op.getDistance());
            }), /*needsBody=*/false);
        add("loft", loft, value<LoftOp>([](LoftOp& op, Dice& dice) {
                const bool ruled = dice.maybe();
                op.setRuled(ruled);
                return text("loft ruled %s", ruled ? "on" : "off");
            }), false);
        add("sweep", sweep, {}, false);
        add("revolve", revolve, value<RevolveOp>([](RevolveOp& op, Dice& dice) {
                const double angle = 60 * (1 + dice.below(5));
                op.setAngle(angle);
                return text("lathe angle %g", angle);
            }), false);
        add("primitive", primitive, value<PrimitiveOp>([](PrimitiveOp& op, Dice& dice) {
                const double size = 5 + dice.below(4);
                op.setBoxExtents(3 * size, 10, 12);
                op.setRadius(size);
                op.setHeight(size + 4);
                return text("primitive size %g", size);
            }), false);
        add("fillet", onEdge<FilletOp>, value<FilletOp>([](FilletOp& op, Dice& dice) {
                const double radius = small(dice);
                op.setRadius(radius);
                return text("fillet radius %g", radius);
            }));
        add("chamfer", onEdge<ChamferOp>, value<ChamferOp>([](ChamferOp& op, Dice& dice) {
                const double distance = small(dice);
                op.setDistance(distance);
                return text("chamfer distance %g", distance);
            }));
        add("boolean", boolean, value<BooleanOp>([](BooleanOp& op, Dice& dice) {
                const int mode = dice.below(3);
                op.setMode(mode == 0 ? BooleanMode::Union : mode == 1 ? BooleanMode::Subtract
                                                                      : BooleanMode::Intersect);
                return text("boolean mode %d", mode);
            }));
        add("transform", transform, {});
        add("mirror", mirror, value<MirrorOp>([](MirrorOp& op, Dice& dice) {
                const bool xz = dice.maybe();
                op.setPlane(xz ? MirrorPlane::XZ : MirrorPlane::YZ);
                return text("mirror plane %s", xz ? "XZ" : "YZ");
            }));
        add("pattern", pattern, value<PatternOp>([](PatternOp& op, Dice& dice) {
                const int count = 2 + dice.below(4);
                op.setCount(count);
                return text("pattern count %d", count);
            }));
        add("shell", shell, value<ShellOp>([](ShellOp& op, Dice& dice) {
                const double wall = 0.5 * (1 + dice.below(4));
                op.setThickness(wall);
                return text("shell wall %g", wall);
            }));
        add("split_body", split, {});
        add("separate_body", separate, {});
        add("copy", copyBody, value<CopyOp>([](CopyOp& op, Dice& dice) {
                const double x = 5 * (1 + dice.below(4));
                op.setOffset(x, 60, 0);
                return text("copy offset %g", x);
            }));
        add("delete", remove, {});
        add("align", align, {});
        add("pushpull", pushPull, value<PushPullOp>([](PushPullOp& op, Dice& dice) {
                const double distance = (dice.maybe() ? 1 : -1) * (1 + dice.below(4));
                op.setDistance(distance);
                return text("push/pull distance %g", distance);
            }));
        add("taper", draft, value<TaperOp>([](TaperOp& op, Dice& dice) {
                const int angle = 1 + dice.below(8);
                op.setAngleDeg(angle);
                return text("draft angle %d", angle);
            }));
        add("scale_face", scaleFace, {});
        add("moveface", moveFace, {});
        add("face_tweak", tweakFace, {});
        add("defeature", removeFeature, {});
        add("resize_cylindrical", editDiameter, value<ResizeCylindricalOp>([](ResizeCylindricalOp& op, Dice& dice) {
                const double radius = 4 + dice.below(4);
                op.setNewRadii(radius, radius);
                return text("radius %g", radius);
            }));
        add("move_hole", moveHole, {});
        add("project_sketch", engrave, value<ProjectSketchOp>([](ProjectSketchOp& op, Dice& dice) {
                const double depth = 0.3 * (1 + dice.below(4));
                op.setDepth(depth);
                return text("engraving depth %g", depth);
            }));
        add("thread", thread, value<ThreadOp>([](ThreadOp& op, Dice& dice) {
                const double pitch = 1 + 0.25 * dice.below(4);
                op.setPitch(pitch);
                op.setDepth(pitch * 0.4);
                return text("thread pitch %g", pitch);
            }), true, /*slow=*/true);
        add("duplicate_sketch", duplicateSketch, {}, false);
        add("construction_plane", constructionPlane, {}, false);
        add("construction_axis", constructionAxis, {}, false);
        return t;
    }();
    return table;
}

const StepKind* stepKind(const std::string& typeId) {
    for (const StepKind& kind : stepKinds())
        if (kind.typeId == typeId) return &kind;
    return nullptr;
}

const std::map<std::string, std::string>& notInTheTable() {
    static const std::map<std::string, std::string> reasons{
        {"sketchedit", "an action of its own: change a sketch"},
        {"sketchtransform", "an action of its own: move a body"},
        {"batchtransform", "an action of its own: move a body"},
        {"delete_sketch", "comes back from a file as a step that does nothing, by design"},
        {"delete_construction", "comes back from a file as a step that does nothing, by design"},
        {"mesh_trace_setup", "needs a mesh, and comes back from a file baked, by design"},
        {"plane_transform", "changes no body"},
        {"axis_transform", "changes no body"},
        {"mergefaces", "TODO: needs two faces in one plane that are not one yet"},
        {"combine_sketches", "TODO"},
        {"guided_loft", "TODO: needs a rail that fits its base"},
        {"boundary_fill", "TODO: needs bodies that enclose a space"},
        {"patch", "TODO: needs a body with an opening"},
        {"sew", "TODO: needs open surfaces"},
        {"offset_face", "TODO: NiCAD port (tested by test_offset_face)"},
        {"extend_surface", "TODO: NiCAD surface port (tested by test_surface_ops)"},
        {"offset_surface", "TODO: NiCAD surface port (tested by test_surface_ops)"},
        {"surface_extrude", "TODO: NiCAD surface port (tested by test_surface_ops)"},
        {"trim_surface", "TODO: NiCAD surface port (tested by test_surface_ops)"},
    };
    return reasons;
}

} // namespace hunt
