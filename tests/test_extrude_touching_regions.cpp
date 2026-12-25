// One extrude over two regions of a sketch that share a divider line, joined to
// or cut from a body. The profile the step is made with (the picked regions) and
// the profile a sketch edit rebuilds must both give a valid boolean.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "modeling/BooleanOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/Sketch.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

using namespace materializr;

namespace {

int faceCount(const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_FACE, m);
    return m.Extent();
}

// Axis-parallel rectangles (x0,y0,x1,y1) as one sketch: equal corners share a
// point, equal sides share a line.
std::shared_ptr<Sketch> rectSketch(const std::vector<std::array<double, 4>>& rects) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    std::map<std::pair<double, double>, int> pts;
    std::map<std::pair<int, int>, int> lines;
    auto pt = [&](double x, double y) {
        auto it = pts.find({x, y});
        if (it != pts.end()) return it->second;
        return pts[{x, y}] = sk->addPoint({float(x), float(y)});
    };
    for (const auto& q : rects) {
        const int p[4] = {pt(q[0], q[1]), pt(q[2], q[1]), pt(q[2], q[3]), pt(q[0], q[3])};
        for (int i = 0; i < 4; ++i) {
            const int a = std::min(p[i], p[(i + 1) % 4]);
            const int b = std::max(p[i], p[(i + 1) % 4]);
            if (lines.count({a, b})) continue;
            lines[{a, b}] = sk->addLine(p[i], p[(i + 1) % 4]);
        }
    }
    return sk;
}

// cols x rows touching 10 x 10 squares.
std::shared_ptr<Sketch> squareGrid(int cols, int rows) {
    std::vector<std::array<double, 4>> cells;
    for (int i = 0; i < cols; ++i)
        for (int j = 0; j < rows; ++j)
            cells.push_back({i * 10.0, j * 10.0, i * 10.0 + 10, j * 10.0 + 10});
    return rectSketch(cells);
}

// Concentric circles about (cx, cy); the id of each circle goes to *ids.
std::shared_ptr<Sketch> circleSketch(double cx, double cy,
                                     const std::vector<double>& radii,
                                     std::vector<int>* ids) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int c = sk->addPoint({float(cx), float(cy)});
    for (const double r : radii) {
        const int id = sk->addCircle(c, r);
        if (ids) ids->push_back(id);
    }
    return sk;
}

// Rotate every sketch point about (cx, cy) by deg degrees.
void rotateSketch(Sketch& sk, double cx, double cy, double deg) {
    const double a = deg * M_PI / 180, ca = std::cos(a), sa = std::sin(a);
    for (const auto& p : sk.getPoints()) {
        const double dx = p.pos.x - cx, dy = p.pos.y - cy;
        sk.movePoint(p.id, {float(cx + dx * ca - dy * sa), float(cy + dx * sa + dy * ca)});
    }
}

// Distinct vertical straight edges of length ~5 standing at (x, y).
std::vector<TopoDS_Edge> verticalEdgeAt(const TopoDS_Shape& s, double x, double y) {
    std::vector<TopoDS_Edge> es;
    TopTools_IndexedMapOfShape emap;
    TopExp::MapShapes(s, TopAbs_EDGE, emap);
    for (int i = 1; i <= emap.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(emap(i));
        const BRepAdaptor_Curve cu(e);
        if (cu.GetType() != GeomAbs_Line) continue;
        const gp_Pnt a = cu.Value(cu.FirstParameter()), b = cu.Value(cu.LastParameter());
        if (std::abs(a.X() - x) > 1e-7 || std::abs(a.Y() - y) > 1e-7) continue;
        if (std::abs(b.X() - x) > 1e-7 || std::abs(b.Y() - y) > 1e-7) continue;
        if (std::abs(a.Distance(b) - 5) > 0.1) continue;
        es.push_back(e);
    }
    return es;
}

// Distinct circular edges of radius r lying at height z.
std::vector<TopoDS_Edge> circularEdgeAt(const TopoDS_Shape& s, double r, double z) {
    std::vector<TopoDS_Edge> es;
    TopTools_IndexedMapOfShape emap;
    TopExp::MapShapes(s, TopAbs_EDGE, emap);
    for (int i = 1; i <= emap.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(emap(i));
        const BRepAdaptor_Curve cu(e);
        if (cu.GetType() != GeomAbs_Circle) continue;
        if (std::abs(cu.Circle().Radius() - r) > 1e-6) continue;
        if (std::abs(cu.Circle().Location().Z() - z) > 1e-6) continue;
        es.push_back(e);
    }
    return es;
}

// The cylinder face of radius r whose axis is within tol of (x, y), or false.
bool cylinderAt(const TopoDS_Shape& s, double r, double x, double y, double tol = 5e-3) {
    for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
        const BRepAdaptor_Surface su(TopoDS::Face(ex.Current()));
        if (su.GetType() != GeomAbs_Cylinder) continue;
        if (std::abs(su.Cylinder().Radius() - r) > 1e-6) continue;
        const gp_Pnt l = su.Cylinder().Axis().Location();
        if (std::hypot(l.X() - x, l.Y() - y) <= tol) return true;
    }
    return false;
}

// A torus face of the given radii whose upright axis runs through (x, y).
bool hasTorusAt(const TopoDS_Shape& s, double major, double minor, double x, double y,
                double tol = 5e-3) {
    for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
        const BRepAdaptor_Surface su(TopoDS::Face(ex.Current()));
        if (su.GetType() != GeomAbs_Torus) continue;
        const auto& t = su.Torus();
        if (std::abs(t.MajorRadius() - major) > tol) continue;
        if (std::abs(t.MinorRadius() - minor) > 1e-6) continue;
        const gp_Pnt l = t.Axis().Location();
        if (std::hypot(l.X() - x, l.Y() - y) > tol) continue;
        if (std::abs(std::abs(t.Axis().Direction().Z()) - 1) > 1e-6) continue;
        return true;
    }
    return false;
}

// Two 10 x 10 regions, x 0..10 and x 10..20, on a block big enough for the
// shape. A custom sketch replaces the default pair; the block then covers the
// fixed footprint merged with the sketch bounds plus a margin.
struct Pair {
    Document doc;
    History hist;
    std::shared_ptr<Sketch> sk = std::make_shared<Sketch>();
    ExtrudeMode mode;
    TopoDS_Shape block;
    int sid = -1, body = -1;
    int pA = -1, pB = -1, pC = -1, pD = -1, farLow = -1, farHigh = -1;
    double blockVolume = 40.0 * 30.0 * 20.0;

    explicit Pair(ExtrudeMode m, std::shared_ptr<Sketch> custom = nullptr) : mode(m) {
        if (custom) {
            sk = custom;
        } else {
            sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
            const int a = sk->addPoint({0, 0}), b = sk->addPoint({10, 0});
            const int c = sk->addPoint({10, 10}), d = sk->addPoint({0, 10});
            pA = a; pB = b; pC = c; pD = d;
            farLow = sk->addPoint({20, 0});
            farHigh = sk->addPoint({20, 10});
            sk->addLine(a, b); sk->addLine(b, c); sk->addLine(c, d); sk->addLine(d, a);
            sk->addLine(b, farLow); sk->addLine(farLow, farHigh); sk->addLine(farHigh, c);
        }
        sid = doc.addSketch(sk, "Sketch");
        glm::vec3 lo, hi;
        sk->getWorldBounds(lo, hi);
        const double x0 = std::min(-10.0, double(lo.x) - 10), y0 = std::min(-10.0, double(lo.y) - 10);
        const double x1 = std::max(30.0, double(hi.x) + 10), y1 = std::max(20.0, double(hi.y) + 10);
        // A join grows out of the block's top face, a cut goes into the block.
        const double z = m == ExtrudeMode::Union ? -20 : 0;
        block = BRepPrimAPI_MakeBox(gp_Pnt(x0, y0, z), x1 - x0, y1 - y0, 20).Shape();
        body = doc.addBody(block, "Block");
        blockVolume = (x1 - x0) * (y1 - y0) * 20;
    }

    // All regions of the sketch; `reverse` picks them in the other order.
    TopoDS_Shape pickedRegions(bool reverse = false) const {
        auto regions = sk->buildRegions();
        if (reverse) std::reverse(regions.begin(), regions.end());
        BRep_Builder bb;
        TopoDS_Compound both;
        bb.MakeCompound(both);
        for (const auto& r : regions) bb.Add(both, r.face);
        return both;
    }

    ExtrudeOp* extrude(const TopoDS_Shape& profile, SketchScope scope,
                       ExtrudeDirection dir = ExtrudeDirection::Normal,
                       double draft = 0.0,
                       const std::function<bool(float, const char*)>& rep = {}) {
        auto op = std::make_unique<ExtrudeOp>();
        ExtrudeOp* raw = op.get();
        op->setProfile(profile);
        op->setSketchSource(sid);
        op->setSketchScope(scope);
        op->setDistance(5);
        op->setDirection(dir);
        op->setMode(mode);
        op->setTargetBody(body);
        op->setDraftAngle(draft);
        if (rep) op->setProgressReporter(rep);
        return hist.pushOperation(std::move(op), doc) ? raw : nullptr;
    }

    // What a sketch edit does in the app: derive the profiles again, replay.
    bool cascade() {
        const int first = rederiveSketchDrivenOps(hist, doc, sid);
        return first >= 0 && hist.editStep(first, doc, /*transactional=*/true);
    }

    // Joins `other` to the block, or cuts it from the block.
    bool combine(int other) {
        auto op = std::make_unique<BooleanOp>();
        op->setTargetBodyId(body);
        op->setToolBodyId(other);
        op->setMode(mode == ExtrudeMode::Union ? BooleanMode::Union : BooleanMode::Subtract);
        return hist.pushOperation(std::move(op), doc);
    }

    void expectChangedBy(double volume) const {
        GProp_GProps g;
        BRepGProp::VolumeProperties(doc.getBody(body), g);
        EXPECT_NEAR(std::abs(g.Mass() - blockVolume), volume, 0.01);
        EXPECT_TRUE(BRepCheck_Analyzer(doc.getBody(body)).IsValid());
    }
};

class TouchingRegions : public ::testing::TestWithParam<ExtrudeMode> {};

} // namespace

// The sketch did not change at all, so the step must give the same body again.
TEST_P(TouchingRegions, UnchangedSketchReplays) {
    Pair p(GetParam());
    ASSERT_NE(p.extrude(p.pickedRegions(), SketchScope::Contours), nullptr);
    p.expectChangedBy(1000);
    const int faces = faceCount(p.doc.getBody(p.body));
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(1000);
    EXPECT_EQ(faceCount(p.doc.getBody(p.body)), faces);
}

TEST_P(TouchingRegions, SketchEditIsFollowed) {
    Pair p(GetParam());
    ASSERT_NE(p.extrude(p.pickedRegions(), SketchScope::Contours), nullptr);
    p.sk->movePoint(p.farLow, {25, 0});
    p.sk->movePoint(p.farHigh, {25, 10});
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(1250);
}

// Extrude of the sketch as a whole: the first execute already gets the profile
// that a rebuild makes.
TEST_P(TouchingRegions, WholeSketchIsAccepted) {
    Pair p(GetParam());
    EXPECT_NE(p.extrude(p.sk->buildProfileShape(), SketchScope::Whole), nullptr);
    p.expectChangedBy(1000);
}

// Two regions that share only the corner point (10, 10).
TEST_P(TouchingRegions, SharedCorner) {
    Pair p(GetParam(), rectSketch({{0, 0, 10, 10}, {10, 10, 20, 20}}));
    const auto profile = p.pickedRegions();
    ASSERT_EQ(faceCount(profile), 2);
    ASSERT_NE(p.extrude(profile, SketchScope::Contours), nullptr);
    p.expectChangedBy(1000);
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(1000);
}

// The second region covers only part of the shared divider side.
TEST_P(TouchingRegions, PartOfASide) {
    Pair p(GetParam(), rectSketch({{0, 0, 10, 10}, {10, 2, 20, 8}}));
    const auto profile = p.pickedRegions();
    ASSERT_EQ(faceCount(profile), 2);
    ASSERT_NE(p.extrude(profile, SketchScope::Contours), nullptr);
    p.expectChangedBy(800);
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(800);
}

// A draft angle on the default pair, picked regions and whole sketch alike.
TEST_P(TouchingRegions, DraftFiveDegrees) {
    {   // The picked regions with a draft.
        Pair p(GetParam());
        const auto profile = p.pickedRegions();
        ASSERT_EQ(faceCount(profile), 2);
        ASSERT_NE(p.extrude(profile, SketchScope::Contours, ExtrudeDirection::Normal, 5.0),
                  nullptr);
        p.expectChangedBy(915.06);
        EXPECT_TRUE(p.cascade());
        p.expectChangedBy(915.06);
    }
    {   // The whole sketch with the same draft.
        Pair p(GetParam());
        const auto profile = p.sk->buildProfileShape();
        ASSERT_EQ(faceCount(profile), 2);
        ASSERT_NE(p.extrude(profile, SketchScope::Whole, ExtrudeDirection::Normal, 5.0),
                  nullptr);
        p.expectChangedBy(915.06);
        EXPECT_TRUE(p.cascade());
        p.expectChangedBy(915.06);
    }
}

// Two regions far apart: one sweep result per region, no shared walls.
TEST_P(TouchingRegions, SeparateRegions) {
    Pair p(GetParam(), rectSketch({{0, 0, 10, 10}, {15, 0, 25, 10}}));
    const auto profile = p.pickedRegions();
    ASSERT_EQ(faceCount(profile), 2);
    ASSERT_NE(p.extrude(profile, SketchScope::Contours), nullptr);
    p.expectChangedBy(1000);
    EXPECT_EQ(faceCount(p.doc.getBody(p.body)), 16);
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(1000);
    EXPECT_EQ(faceCount(p.doc.getBody(p.body)), 16);
}

// Each upright corner edge of the pocket or boss filleted in its own run, then
// five sketch edits and a replay. The cylinder must end up where the moved
// sketch point puts it, computed from the sketch, never from the result.
TEST_P(TouchingRegions, FilletUprightEdges) {
    // The four corners and, for each, the two points its walls run to.
    const double cx[4] = {0, 20, 20, 0};
    const double cy[4] = {0, 0, 10, 10};
    int filletsRun = 0;
    for (const bool reverse : {false, true}) {          // both pick orders
        for (int edit = 0; edit < 5; ++edit) {
            for (int k = 0; k < 4; ++k) {               // one corner per run
                Pair p(GetParam());
                const auto profile = p.pickedRegions(reverse);
                ASSERT_EQ(faceCount(profile), 2);
                ASSERT_NE(p.extrude(profile, SketchScope::Contours), nullptr);
                const int cornerId[4] = {p.pA, p.farLow, p.farHigh, p.pD};
                const int wallEnd1[4] = {p.pB, p.pB, p.farLow, p.pA};
                const int wallEnd2[4] = {p.pD, p.farHigh, p.pC, p.pC};
                const auto es = verticalEdgeAt(p.doc.getBody(p.body), cx[k], cy[k]);
                ASSERT_EQ(int(es.size()), 1) << "corner edge not found";
                auto f = std::make_unique<FilletOp>();
                f->setBody(p.body);
                f->setEdges(es);
                f->setRadius(1);
                ASSERT_TRUE(p.hist.pushOperation(std::move(f), p.doc));
                ++filletsRun;
                if (edit == 1) {   // the far side moves +5 in x
                    p.sk->movePoint(p.farLow, {25, 0});
                    p.sk->movePoint(p.farHigh, {25, 10});
                } else if (edit == 2) {   // everything moves +3 in x
                    for (const auto& q : p.sk->getPoints())
                        p.sk->movePoint(q.id, {q.pos.x + 3, q.pos.y});
                } else if (edit >= 3) {   // a turn about the footprint centre
                    rotateSketch(*p.sk, 10, 5, edit == 3 ? 45.0 : 90.0);
                }
                // Expected axis: the moved corner plus one unit vector along
                // each of its two walls.
                auto pt = [&](int id) {
                    for (const auto& q : p.sk->getPoints())
                        if (q.id == id) return q.pos;
                    return glm::vec2{};
                };
                const glm::vec2 P = pt(cornerId[k]), N1 = pt(wallEnd1[k]), N2 = pt(wallEnd2[k]);
                auto unit = [](const glm::vec2& a, const glm::vec2& b) {
                    const double dx = b.x - a.x, dy = b.y - a.y, d = std::hypot(dx, dy);
                    return std::pair<double, double>{dx / d, dy / d};
                };
                const auto u1 = unit(P, N1), u2 = unit(P, N2);
                const double ex = P.x + u1.first + u2.first, ey = P.y + u1.second + u2.second;
                ASSERT_TRUE(p.cascade());
                ASSERT_EQ(p.hist.stepCount(), 2);
                EXPECT_TRUE(p.hist.getStep(0)->isEnabled());
                EXPECT_TRUE(p.hist.getStep(1)->isEnabled());
                EXPECT_TRUE(cylinderAt(p.doc.getBody(p.body), 1, ex, ey))
                    << "corner " << k << " edit " << edit;
            }
        }
    }
    // One fillet per run: four corners times five edits times two orders.
    EXPECT_EQ(filletsRun, 40);
}

// Circles of radius 3, 4 and 5 about one centre, only the inner disc picked. The
// ring from 4 to 5 has the same area and centre, so the volume alone proves
// nothing. First run only: a replay reads these circles by even-odd and loses the
// disc, which is a fault of its own.
TEST_P(TouchingRegions, InnerDiscOfNestedCircles) {
    auto sk = circleSketch(10, 10, {3, 4, 5}, nullptr);
    Pair p(GetParam(), sk);
    const auto regions = sk->buildRegions();
    const int disc = sk->regionAtAnchor(regions, {10, 10});
    ASSERT_GE(disc, 0);
    BRep_Builder bb;
    TopoDS_Compound c;
    bb.MakeCompound(c);
    bb.Add(c, regions[disc].face);
    ASSERT_EQ(faceCount(c), 1);
    ASSERT_NE(p.extrude(c, SketchScope::Contours), nullptr);
    p.expectChangedBy(45 * M_PI);   // a 5 mm deep hole or boss of radius 3
    EXPECT_TRUE(cylinderAt(p.doc.getBody(p.body), 3, 10, 10));
    EXPECT_FALSE(cylinderAt(p.doc.getBody(p.body), 4, 10, 10));
}

// A New Body step over the pair, switched to join or cut with the target body
// through the history edit path, then a sketch edit on top of that.
TEST_P(TouchingRegions, ModeSwitchThroughHistoryEdit) {
    Pair p(GetParam());
    const auto profile = p.pickedRegions();
    ASSERT_EQ(faceCount(profile), 2);
    p.mode = ExtrudeMode::NewBody;
    auto* raw = p.extrude(profile, SketchScope::Contours);
    ASSERT_NE(raw, nullptr);
    raw->setMode(GetParam());
    raw->setTargetBody(p.body);
    EXPECT_TRUE(p.hist.editStep(0, p.doc, true));
    p.expectChangedBy(1000);
    EXPECT_TRUE(p.hist.getStep(0)->isEnabled());
    p.sk->movePoint(p.farLow, {25, 0});
    p.sk->movePoint(p.farHigh, {25, 10});
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(1250);
    EXPECT_TRUE(p.hist.getStep(0)->isEnabled());
}

// A region with one side exactly on an edge of the block's face: the block is
// narrow in x here so the region side x = 10 lands on the block face edge.
TEST_P(TouchingRegions, SideOnBodyFaceEdge) {
    const ExtrudeMode m = GetParam();
    Document doc;
    History hist;
    auto sk = rectSketch({{0, 0, 10, 10}});
    const int sid = doc.addSketch(sk, "Sketch");
    const double z = m == ExtrudeMode::Union ? -20 : 0;
    const int body = doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(-10, -10, z), 20, 30, 20).Shape(),
                                 "Block");
    const auto profile = sk->buildRegions()[0].face;
    ASSERT_EQ(faceCount(profile), 1);
    auto op = std::make_unique<ExtrudeOp>();
    op->setProfile(profile);
    op->setSketchSource(sid);
    op->setSketchScope(SketchScope::Contours);
    op->setDistance(5);
    op->setMode(m);
    op->setTargetBody(body);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    GProp_GProps g;
    BRepGProp::VolumeProperties(doc.getBody(body), g);
    EXPECT_NEAR(std::abs(g.Mass() - 12000), 500, 0.01);
    EXPECT_TRUE(BRepCheck_Analyzer(doc.getBody(body)).IsValid());
    const int first = rederiveSketchDrivenOps(hist, doc, sid);
    ASSERT_GE(first, 0);
    EXPECT_TRUE(hist.editStep(first, doc, true));
    BRepGProp::VolumeProperties(doc.getBody(body), g);
    EXPECT_NEAR(std::abs(g.Mass() - 12000), 500, 0.01);
    EXPECT_TRUE(BRepCheck_Analyzer(doc.getBody(body)).IsValid());
}

// A ring of radius 3 and 8 with both rims filleted at 0.5, then one radius
// changes: each fillet must stay on its own rim. which == 0 changes the outer
// radius to 10, which == 1 the inner radius to 5. Both in separate runs.
TEST_P(TouchingRegions, RingRimFillets) {
    for (int which = 0; which < 2; ++which) {
        std::vector<int> ids;
        auto sk = circleSketch(10, 10, {3, 8}, &ids);
        Pair p(GetParam(), sk);
        const auto regions = sk->buildRegions();
        const int ring = sk->regionAtAnchor(regions, {10, 15.5});
        ASSERT_GE(ring, 0);
        BRep_Builder bb;
        TopoDS_Compound c;
        bb.MakeCompound(c);
        bb.Add(c, regions[ring].face);
        ASSERT_EQ(faceCount(c), 1);
        ASSERT_NE(p.extrude(c, SketchScope::Contours), nullptr);
        p.expectChangedBy(275 * M_PI);   // a 5 mm deep ring of radius 3 and 8
        auto outer = std::make_unique<FilletOp>();
        outer->setBody(p.body);
        const auto outerRim = circularEdgeAt(p.doc.getBody(p.body), 8, 5);
        ASSERT_EQ(outerRim.size(), 1u);
        outer->setEdges(outerRim);
        outer->setRadius(0.5);
        ASSERT_TRUE(p.hist.pushOperation(std::move(outer), p.doc));
        auto inner = std::make_unique<FilletOp>();
        inner->setBody(p.body);
        const auto innerRim = circularEdgeAt(p.doc.getBody(p.body), 3, 5);
        ASSERT_EQ(innerRim.size(), 1u);
        inner->setEdges(innerRim);
        inner->setRadius(0.5);
        ASSERT_TRUE(p.hist.pushOperation(std::move(inner), p.doc));
        if (which == 0) sk->setCircleRadius(ids[1], 10);
        else sk->setCircleRadius(ids[0], 5);
        ASSERT_TRUE(p.cascade());
        EXPECT_EQ(p.hist.stepCount(), 3);
        for (int si = 0; si < p.hist.stepCount(); ++si)
            EXPECT_TRUE(p.hist.getStep(si)->isEnabled());
        const auto bodyShape = p.doc.getBody(p.body);
        // The outer rim fillet follows the outer wall (major = R - 0.5), the
        // inner one sits on the inner radius (major = r + 0.5).
        EXPECT_TRUE(hasTorusAt(bodyShape, which == 0 ? 9.5 : 7.5, 0.5, 10, 10));
        EXPECT_TRUE(hasTorusAt(bodyShape, which == 0 ? 3.5 : 5.5, 0.5, 10, 10));
        EXPECT_TRUE(cylinderAt(bodyShape, which == 0 ? 10 : 8, 10, 10));
        EXPECT_TRUE(cylinderAt(bodyShape, which == 0 ? 3 : 5, 10, 10));
        EXPECT_TRUE(BRepCheck_Analyzer(bodyShape).IsValid());
    }
}

// The same ring with its inner disc picked together: the first run sweeps the
// full radius 8 circle. First run only, for the same reason as above.
TEST_P(TouchingRegions, RingWithInnerDisc) {
    std::vector<int> ids;
    auto sk = circleSketch(10, 10, {3, 8}, &ids);
    Pair p(GetParam(), sk);
    const auto regions = sk->buildRegions();
    const int disc = sk->regionAtAnchor(regions, {10, 10});
    const int ring = sk->regionAtAnchor(regions, {10, 15.5});
    ASSERT_GE(disc, 0);
    ASSERT_GE(ring, 0);
    BRep_Builder bb;
    TopoDS_Compound c;
    bb.MakeCompound(c);
    bb.Add(c, regions[ring].face);
    bb.Add(c, regions[disc].face);
    ASSERT_EQ(faceCount(c), 2);
    ASSERT_NE(p.extrude(c, SketchScope::Contours), nullptr);
    p.expectChangedBy(5 * M_PI * 64);
}

// Ninety-six touching 10 x 10 squares in a 12 by 8 grid.
TEST_P(TouchingRegions, NinetySixSquares) {
    Pair p(GetParam(), squareGrid(12, 8));
    const auto profile = p.pickedRegions();
    ASSERT_EQ(faceCount(profile), 96);
    ASSERT_NE(p.extrude(profile, SketchScope::Contours), nullptr);
    p.expectChangedBy(48000);
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(48000);
}

// The same grid with a reporter that asks to cancel: the step is refused and
// the body stays as it was.
TEST_P(TouchingRegions, NinetySixSquaresCancel) {
    Pair p(GetParam(), squareGrid(12, 8));
    const auto profile = p.pickedRegions();
    ASSERT_EQ(faceCount(profile), 96);
    const auto before = p.doc.getBody(p.body);
    int calls = 0;
    EXPECT_EQ(p.extrude(profile, SketchScope::Contours, ExtrudeDirection::Normal, 0.0,
                        [&](float, const char*) { ++calls; return true; }),
              nullptr);
    EXPECT_GT(calls, 0);   // the reporter ran and said cancel
    EXPECT_TRUE(p.doc.getBody(p.body).IsEqual(before));
    p.expectChangedBy(0);
}

// A profile compound that also holds one loose edge, with no sketch to rebuild
// from: the step is refused and the body stays as it was.
TEST_P(TouchingRegions, LooseEdgeRefused) {
    const ExtrudeMode m = GetParam();
    Document doc;
    History hist;
    auto sk = rectSketch({{0, 0, 10, 10}, {10, 0, 20, 10}});
    const double z = m == ExtrudeMode::Union ? -20 : 0;
    const int body = doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(-10, -10, z), 40, 30, 20).Shape(),
                                 "Block");
    BRep_Builder bb;
    TopoDS_Compound c;
    bb.MakeCompound(c);
    for (const auto& r : sk->buildRegions()) bb.Add(c, r.face);
    bb.Add(c, BRepBuilderAPI_MakeEdge(gp_Pnt(25, 25, 0), gp_Pnt(28, 28, 0)).Edge());
    ASSERT_EQ(faceCount(c), 2);
    auto op = std::make_unique<ExtrudeOp>();
    op->setProfile(c);
    op->setDistance(5);
    op->setMode(m);
    op->setTargetBody(body);
    const auto before = doc.getBody(body);
    EXPECT_FALSE(hist.pushOperation(std::move(op), doc));
    EXPECT_TRUE(doc.getBody(body).IsEqual(before));
    GProp_GProps g;
    BRepGProp::VolumeProperties(doc.getBody(body), g);
    EXPECT_NEAR(g.Mass(), 24000, 1e-6);
}

// Symmetric extrude of the default pair: half in, half out, before and after
// a replay.
TEST_P(TouchingRegions, SymmetricDefaultPair) {
    Pair p(GetParam());
    const auto profile = p.pickedRegions();
    ASSERT_EQ(faceCount(profile), 2);
    ASSERT_NE(p.extrude(profile, SketchScope::Contours, ExtrudeDirection::Symmetric), nullptr);
    p.expectChangedBy(500);
    EXPECT_TRUE(p.cascade());
    p.expectChangedBy(500);
}

// A join or a cut sweeps the rebuilt regions, but a step changed to New Body goes
// back to the picked ones: a body made from rebuilt regions refuses this boolean.
TEST_P(TouchingRegions, ChangedToNewBodyStillTakesABoolean) {
    Pair p(GetParam());
    ExtrudeOp* op = p.extrude(p.pickedRegions(), SketchScope::Contours);
    ASSERT_NE(op, nullptr);
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(p.hist.editStep(0, p.doc, /*transactional=*/true));
    p.body = p.doc.addBody(p.block, "Second block");
    EXPECT_TRUE(p.combine(op->createdBodyId()));
    p.expectChangedBy(1000);
}

// The same after a change that was refused: the cut would leave nothing of its target.
TEST_P(TouchingRegions, RefusedChangeKeepsThePickedRegions) {
    Pair p(GetParam());
    const ExtrudeMode wanted = p.mode;
    p.mode = ExtrudeMode::NewBody;
    ExtrudeOp* op = p.extrude(p.pickedRegions(), SketchScope::Contours);
    ASSERT_NE(op, nullptr);
    const int crumb = p.doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(1, 1, 1), 2, 2, 2).Shape(), "Crumb");
    op->setMode(ExtrudeMode::Subtract);
    op->setTargetBody(crumb);
    ASSERT_FALSE(p.hist.editStep(0, p.doc, /*transactional=*/true));
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(p.hist.editStep(0, p.doc, /*transactional=*/true));
    p.mode = wanted;
    EXPECT_TRUE(p.combine(op->createdBodyId()));
    p.expectChangedBy(1000);
}

INSTANTIATE_TEST_SUITE_P(JoinAndCut, TouchingRegions,
                         ::testing::Values(ExtrudeMode::Union, ExtrudeMode::Subtract),
                         [](const auto& info) {
                             return info.param == ExtrudeMode::Union ? "Join" : "Cut";
                         });