// 1.8.0-beta.4 tester (11-7-26): a Loft / Guided Loft built from sketches must
// follow them when they are edited (it used to store baked wires and ignore the
// sketches entirely), and keep following after a save round-trip.
#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "modeling/GuidedLoftOp.h"
#include "modeling/LoftOp.h"
#include "modeling/Sketch.h"
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <gp_Ax3.hxx>
#include <gtest/gtest.h>
#include <memory>
using namespace materializr;

static double vol(const TopoDS_Shape& s) {
    GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass();
}
static std::shared_ptr<Sketch> rect(double z, double half, int pid[4]) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, z), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    pid[0] = sk->addPoint({(float)-half, (float)-half});
    pid[1] = sk->addPoint({(float)half, (float)-half});
    pid[2] = sk->addPoint({(float)half, (float)half});
    pid[3] = sk->addPoint({(float)-half, (float)half});
    for (int i = 0; i < 4; ++i) sk->addLine(pid[i], pid[(i + 1) % 4]);
    return sk;
}
static bool followSketch(History& h, Document& doc, int sid) {
    int matched = 0;
    int earliest = rederiveSketchDrivenOps(h, doc, sid, &matched);
    if (earliest < 0) return false;
    if (auto sk = doc.getSketch(sid))
        doc.setCascadeSketchOverride(sid, std::make_shared<Sketch>(*sk));
    const bool ok = h.editStep(earliest, doc, true);
    doc.clearCascadeSketchOverrides();
    return ok;
}

TEST(LoftFollowsSketch, SectionLoftRebuildsAndRoundTrips) {
    Document doc; History hist;
    int pa[4], pb[4];
    auto a = rect(0, 5, pa), b = rect(20, 5, pb);
    const int ia = doc.addSketch(a), ib = doc.addSketch(b);
    auto op = std::make_unique<LoftOp>();
    for (int sid : {ia, ib}) {
        std::vector<TopoDS_Wire> holes;
        bool closed = false;
        auto w = LoftOp::sectionFromSketch(doc.getSketch(sid).get(), holes, &closed);
        ASSERT_TRUE(closed);
        op->addProfile(w, holes, sid, false);
    }
    LoftOp* raw = op.get();
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    const int body = doc.getAllBodyIds().front();
    EXPECT_NEAR(vol(doc.getBody(body)), 10 * 10 * 20, 1.0);

    // widen the top section to 20 x 20: a frustum
    b->movePoint(pb[0], {-10, -10}); b->movePoint(pb[1], {10, -10});
    b->movePoint(pb[2], {10, 10});   b->movePoint(pb[3], {-10, 10});
    ASSERT_TRUE(followSketch(hist, doc, ib));
    const double frustum = 20.0 / 3.0 * (100 + 400 + std::sqrt(100.0 * 400));
    EXPECT_NEAR(vol(doc.getBody(body)), frustum, 5.0);

    // survives a save round-trip (the sketch ids are persisted)
    LoftOp copy;
    ASSERT_TRUE(copy.deserializeParams(raw->serializeParams()));
    EXPECT_TRUE(copy.usesSketch(ia));
    EXPECT_TRUE(copy.usesSketch(ib));
}

TEST(LoftFollowsSketch, GuidedLoftFollowsRailAndBase) {
    Document doc; History hist;
    int pb[4];
    auto base = rect(0, 5, pb);
    auto rail = std::make_shared<Sketch>();
    rail->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0))));
    const int r0 = rail->addPoint({5, 0}), r1 = rail->addPoint({2.5f, 20});
    rail->addLine(r0, r1);
    const int ib = doc.addSketch(base), ir = doc.addSketch(rail);
    std::vector<TopoDS_Wire> holes; bool closed = false;
    auto w = LoftOp::sectionFromSketch(base.get(), holes, &closed);
    ASSERT_TRUE(closed);
    auto op = std::make_unique<GuidedLoftOp>();
    op->setBase(w, base->getPlane());
    op->setBaseSketch(ib);
    op->addRail(rail->buildOpenWire(), ir);
    GuidedLoftOp* raw = op.get();
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    const int body = doc.getAllBodyIds().front();
    const double v0 = vol(doc.getBody(body));
    ASSERT_GT(v0, 100.0);

    rail->movePoint(r1, {1.0f, 20});   // steeper taper
    ASSERT_TRUE(followSketch(hist, doc, ir));
    const double v1 = vol(doc.getBody(body));
    EXPECT_LT(v1, v0 - 10.0) << "the body must follow the edited rail";

    GuidedLoftOp copy;
    ASSERT_TRUE(copy.deserializeParams(raw->serializeParams()));
    EXPECT_TRUE(copy.usesSketch(ib));
    EXPECT_TRUE(copy.usesSketch(ir));
}
