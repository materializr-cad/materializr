// Iron47 b862 scene, built IN SESSION: rounded-rect extrude, hosted pocket sketch
// (4 quarter discs) push/pull cut, chamfers on the pocket rim, then move sketch 1.
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "modeling/ChamferOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/Sketch.h"
#include "modeling/SketchTransformOp.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <gtest/gtest.h>
#include <cstdio>
using namespace materializr;
namespace {
bool cascade(History& hist, Document& doc, int sid) {
    auto links = computeSketchBodyLinks(hist);
    std::vector<int> group{sid};
    for (int f : hostedFollowerSketches(links, hist, doc, sid)) group.push_back(f);
    int earliest = -1;
    for (int g : group) { int e = rederiveSketchDrivenOps(hist, doc, g); if (e >= 0 && (earliest < 0 || e < earliest)) earliest = e; }
    return earliest < 0 || hist.editStep(earliest, doc, true);
}
double vol(const TopoDS_Shape& s) { GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }
std::vector<TopoDS_Edge> rimEdgesAt(const TopoDS_Shape& s, double z) {
    std::vector<TopoDS_Edge> out;
    TopTools_IndexedMapOfShape edges; TopExp::MapShapes(s, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
        TopoDS_Edge e = TopoDS::Edge(edges(i));
        BRepAdaptor_Curve c(e);
        gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
        if (std::abs(a.Z() - z) > 1e-6 || std::abs(b.Z() - z) > 1e-6) continue;
        auto outer = [](const gp_Pnt& p) { return std::abs(std::abs(p.X()) - 10) < 1e-6 || std::abs(std::abs(p.Y()) - 10) < 1e-6; };
        if (outer(a) && outer(b) && c.GetType() == GeomAbs_Line) continue;
        out.push_back(e);
    }
    return out;
}
}
TEST(ProbeIron862, Scene) {
    Document doc; History hist;
    auto s1 = std::make_shared<Sketch>();
    s1->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    struct C { float cx, cy; glm::vec2 st, en; };
    C cs[4] = {{8, 8, {10, 8}, {8, 10}}, {-8, 8, {-8, 10}, {-10, 8}}, {-8, -8, {-10, -8}, {-8, -10}}, {8, -8, {8, -10}, {10, -8}}};
    int sp[4], ep[4];
    for (int i = 0; i < 4; ++i) {
        int c = s1->addPoint({cs[i].cx, cs[i].cy});
        sp[i] = s1->addPoint(cs[i].st); ep[i] = s1->addPoint(cs[i].en);
        s1->addArc(c, sp[i], ep[i], 2.0);
    }
    for (int i = 0; i < 4; ++i) s1->addLine(ep[i], sp[(i + 1) % 4]);
    int sid1 = doc.addSketch(s1, "Sketch 1");
    auto e1 = std::make_unique<ExtrudeOp>();
    e1->setSketchSource(sid1); e1->setDistance(20);
    ASSERT_TRUE(e1->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(hist.pushOperation(std::move(e1), doc));
    const int b1 = doc.getAllBodyIds().front();
    std::printf("base vol %.3f\n", vol(doc.getBody(b1)));

    auto s2 = std::make_shared<Sketch>();
    s2->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 20), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    s2->setSourceBody(b1);
    struct Q { float x, y; glm::vec2 a, b; };
    Q qs[4] = {{10, 10, {8, 10}, {10, 8}}, {-10, 10, {-10, 8}, {-8, 10}}, {-10, -10, {-8, -10}, {-10, -8}}, {10, -10, {10, -8}, {8, -10}}};
    for (auto& q : qs) {
        int c = s2->addPoint({q.x, q.y}), a = s2->addPoint(q.a), b = s2->addPoint(q.b);
        s2->addLine(c, a); s2->addLine(c, b);
        // CCW from start to end around the corner
        bool ccw = true;
        (void)ccw;
        s2->addArc(c, a, b, 2.0);
    }
    int sid2 = doc.addSketch(s2, "Sketch 2");
    auto regions = doc.getSketch(sid2)->buildRegions();
    auto drawn = doc.getSketch(sid2)->drawnRegions(regions);
    std::printf("regions=%zu drawn=%zu\n", regions.size(), drawn.size());
    auto pp = std::make_unique<PushPullOp>();
    std::vector<PushPullOp::Target> ts(drawn.size());
    for (auto& t : ts) t.sourceBodyId = b1;
    pp->setTargets(ts);
    pp->setDistance(-12.0);
    pp->setCutIntersecting(true);
    for (size_t i = 0; i < drawn.size(); ++i)
        pp->setSketchSource((int)i, sid2, drawn[i], regions[drawn[i]].representativePoint);
    ASSERT_TRUE(pp->rebuildProfileFromSketch(doc, sid2));
    ASSERT_TRUE(hist.pushOperation(std::move(pp), doc));
    std::printf("after pocket vol %.3f\n", vol(doc.getBody(b1)));

    auto rim = rimEdgesAt(doc.getBody(b1), 20.0);
    std::printf("rim edges at z=20: %zu\n", rim.size());
    auto c1 = std::make_unique<ChamferOp>();
    c1->setBody(b1); c1->setEdges(rim); c1->setDistance(0.8); c1->setSourceSketch(sid1);
    bool ok1 = hist.pushOperation(std::move(c1), doc);
    std::printf("chamfer1 ok=%d vol %.3f\n", (int)ok1, vol(doc.getBody(b1)));
    const double before = vol(doc.getBody(b1));

    auto op = std::make_unique<SketchTransformOp>();
    op->setSketch(sid1);
    gp_Trsf t; t.SetTranslation(gp_Vec(0, 0, -20));
    op->setTransform(t);
    addHostedFollowers(*op, computeSketchBodyLinks(hist), hist, doc, sid1);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    bool ok = cascade(hist, doc, sid1);
    std::printf("cascade ok=%d vol %.3f (before %.3f) valid=%d\n", (int)ok, vol(doc.getBody(b1)), before, (int)BRepCheck_Analyzer(doc.getBody(b1)).IsValid());
    for (int i = 0; i < hist.stepCount(); ++i)
        std::printf("  step %d %s en=%d\n", i, hist.getStep(i)->typeId().c_str(), (int)hist.getStep(i)->isEnabled());
}
