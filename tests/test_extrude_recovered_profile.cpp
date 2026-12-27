// Guards the extrude footprint-recovery fallback. When a sketch-sourced
// extrude's stored region seed fails to re-match on replay (the region moved
// or its topology changed), the rebuild must fall back to the SAVED footprint
// - never to the #53 "ALL regions" catastrophe that sweeps every region of the
// sketch (grabbing unrelated features and corrupting everything downstream).
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "core/Operation.h"
#include "core/SketchCascadeTarget.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/SketchTransformOp.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace materializr;

namespace {
double vol(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}
} // namespace

TEST(ExtrudeRecoveredProfile, SeedMissFallsBackToFootprintNotAllRegions) {
    Document doc;
    // Two DISJOINT square regions in one sketch: A (to extrude) and B (an
    // unrelated feature that must never get swept by this extrude).
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    sk->addRectangle(glm::vec2(0, 0), glm::vec2(10, 10));   // A, area 100
    sk->addRectangle(glm::vec2(20, 0), glm::vec2(30, 10));  // B, area 100
    int sid = doc.addSketch(sk, "Sketch 1");

    // Extrude ONLY A (seed at its centre).
    auto op = std::make_unique<ExtrudeOp>();
    op->setSketchSource(sid);
    op->deserializeParams(
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;regions=5.0:5.0");
    ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
    op->setDistance(5.0);
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(op->execute(doc));
    int bid = -1;
    for (int id : doc.getAllBodyIds()) bid = id;
    ASSERT_GE(bid, 0);
    const TopoDS_Shape aBody = doc.getBody(bid);

    // Simulate a project RELOAD: a fresh op restores its params and rehydrates
    // against the reload state, which is where the saved-footprint recovery
    // populates. (Mirrors ProjectIO.)
    auto rop = std::make_unique<ExtrudeOp>();
    ASSERT_TRUE(rop->deserializeParams(
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;regions=5.0:5.0"));
    rop->setSketchSource(sid);
    Operation::ReloadState rs;
    rs.created.push_back(bid);
    rs.createdAfter.push_back({bid, aBody});
    ASSERT_TRUE(rop->rehydrateFromReload(rs, doc));

    // Now MOVE region A (+40 in x) so the stored seed (5,5) lands in NO face.
    std::vector<int> aCorners;
    for (const auto& p : sk->getPoints())
        if (p.pos.x <= 10.5f && p.pos.y <= 10.5f) aCorners.push_back(p.id);
    ASSERT_EQ(aCorners.size(), 4u);
    for (int id : aCorners) {
        const SketchPoint* p = sk->getPoint(id);
        sk->movePoint(id, glm::vec2(p->pos.x + 40.0f, p->pos.y));
    }

    // Re-derive + re-execute: the seed misses, so the fallback must pick the
    // SAVED footprint (region A alone → body volume ~500), NOT all regions
    // (A + B → ~1000, the catastrophe that would sweep unrelated feature B).
    ASSERT_TRUE(rop->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(rop->execute(doc));
    int rbid = -1;
    for (int id : doc.getAllBodyIds()) rbid = id;
    EXPECT_NEAR(vol(doc.getBody(rbid)), 500.0, 5.0)
        << "seed miss swept the wrong regions (ALL-regions catastrophe): "
           "body volume " << vol(doc.getBody(rbid));
}

// A hole resized in its sketch must be followed by the body. The extrude's
// recorded region points are a grid over the ORIGINAL region; shrinking the
// circle leaves some of them outside every face, and that used to make the
// rebuild fall back to the saved (old-size) footprint - the 8 mm hole stayed
// 8 mm while the sketch said 6.
TEST(ExtrudeRecoveredProfile, ShrinkingARegionIsFollowedNotRefused) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int centre = sk->addPoint({0.0f, 0.0f});
    const int circle = sk->addCircle(centre, 4.0);
    const int sid = doc.addSketch(sk, "Sketch 1");

    // Region points the way a real extrude records them: a grid over the disc,
    // including points between radius 3 and 4.
    const char* params =
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;"
        "regions=0:0,0:2,0:-2,0:3.5,0:-3.5,3.5:0,-3.5:0,2.5:2.5,-2.5:2.5,2.5:-2.5,-2.5:-2.5";
    auto op = std::make_unique<ExtrudeOp>();
    ASSERT_TRUE(op->deserializeParams(params));
    op->setSketchSource(sid);
    ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(op->execute(doc));
    int bid = -1;
    for (int id : doc.getAllBodyIds()) bid = id;
    ASSERT_GE(bid, 0);
    const TopoDS_Shape original = doc.getBody(bid);
    EXPECT_NEAR(vol(original), M_PI * 16.0 * 5.0, 0.5);

    // Reload-style op, with the saved footprint populated.
    auto rop = std::make_unique<ExtrudeOp>();
    ASSERT_TRUE(rop->deserializeParams(params));
    rop->setSketchSource(sid);
    Operation::ReloadState rs;
    rs.created.push_back(bid);
    rs.createdAfter.push_back({bid, original});
    ASSERT_TRUE(rop->rehydrateFromReload(rs, doc));

    sk->setCircleRadius(circle, 3.0);          // 8 mm -> 6 mm
    ASSERT_TRUE(rop->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(rop->execute(doc));
    int rbid = -1;
    for (int id : doc.getAllBodyIds()) rbid = id;
    EXPECT_NEAR(vol(doc.getBody(rbid)), M_PI * 9.0 * 5.0, 0.5)
        << "the body kept the old radius: body volume " << vol(doc.getBody(rbid));
}

// A footprint recovered from a cut through a curved body covers only SOME of
// the cut's regions. The ring of small holes must not be swapped out for it.
TEST(ExtrudeRecoveredProfile, FootprintCoveringOnlyOneRegionDoesNotEraseTheOthers) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    sk->addCircle(sk->addPoint({0.0f, 0.0f}), 4.0);      // the only one the footprint knows
    sk->addCircle(sk->addPoint({20.0f, 0.0f}), 3.0);
    sk->addCircle(sk->addPoint({-20.0f, 0.0f}), 3.0);
    const int sid = doc.addSketch(sk, "Sketch 1");

    // A body whose planar footprint on z=0 is ONLY the central disc (the small
    // holes' caps would lie off the plane on a curved body).
    TopoDS_Shape disc;
    {
        auto one = std::make_shared<Sketch>();
        one->setPlane(sk->getPlane());
        one->addCircle(one->addPoint({0.0f, 0.0f}), 4.0);
        Document d2; const int s2 = d2.addSketch(one, "S");
        auto e = std::make_unique<ExtrudeOp>();
        e->setSketchSource(s2); e->setDistance(5.0); e->setMode(ExtrudeMode::NewBody);
        ASSERT_TRUE(e->rebuildProfileFromSketch(d2));
        ASSERT_TRUE(e->execute(d2));
        for (int id : d2.getAllBodyIds()) disc = d2.getBody(id);
    }

    const char* params =
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;"
        "regions=0:0,0:2,2:0,20:0,19:0,21:0,-20:0,-19:0,-21:0";
    auto rop = std::make_unique<ExtrudeOp>();
    ASSERT_TRUE(rop->deserializeParams(params));
    rop->setSketchSource(sid);
    Operation::ReloadState rs;
    rs.created.push_back(1);
    rs.createdAfter.push_back({1, disc});
    ASSERT_TRUE(rop->rehydrateFromReload(rs, doc));

    ASSERT_TRUE(rop->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(rop->execute(doc));
    int bid = -1;
    for (int id : doc.getAllBodyIds()) bid = id;
    const double expect = (M_PI * 16.0 + 2.0 * M_PI * 9.0) * 5.0;
    EXPECT_NEAR(vol(doc.getBody(bid)), expect, 1.0)
        << "the small circles were swapped for the footprint: " << vol(doc.getBody(bid));
}

// 1.8.0 beta report: a hole edited from 8 to 10 mm (1.56x the area) went back to
// the old 8 mm footprint on redo, because the "area ballooned" guard saw the
// bigger face. A resize replaces the whole boundary, so it must be followed.
TEST(ExtrudeRecoveredProfile, GrowingARegionPastOnePointFiveTimesIsFollowed) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    const int centre = sk->addPoint({0.0f, 0.0f});
    const int circle = sk->addCircle(centre, 4.0);
    const int sid = doc.addSketch(sk, "Sketch 1");

    const char* params =
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;"
        "regions=0:0,0:2,0:-2,0:3.5,0:-3.5,3.5:0,-3.5:0,2.5:2.5,-2.5:2.5,2.5:-2.5,-2.5:-2.5";
    auto op = std::make_unique<ExtrudeOp>();
    ASSERT_TRUE(op->deserializeParams(params));
    op->setSketchSource(sid);
    ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(op->execute(doc));
    int bid = -1;
    for (int id : doc.getAllBodyIds()) bid = id;
    ASSERT_GE(bid, 0);
    const TopoDS_Shape original = doc.getBody(bid);

    auto rop = std::make_unique<ExtrudeOp>();
    ASSERT_TRUE(rop->deserializeParams(params));
    rop->setSketchSource(sid);
    Operation::ReloadState rs;
    rs.created.push_back(bid);
    rs.createdAfter.push_back({bid, original});
    ASSERT_TRUE(rop->rehydrateFromReload(rs, doc));

    sk->setCircleRadius(circle, 5.0);          // 8 mm -> 10 mm, area x1.56
    ASSERT_TRUE(rop->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(rop->execute(doc));
    int rbid = -1;
    for (int id : doc.getAllBodyIds()) rbid = id;
    EXPECT_NEAR(vol(doc.getBody(rbid)), M_PI * 25.0 * 5.0, 0.5)
        << "the body kept the old radius: body volume " << vol(doc.getBody(rbid));
}

// ── The outline is in the file from the FIRST save ──────────────────────────
// Recovering it on load takes a full boolean per joining, cutting or
// intersecting extrude, which was nearly all of the time to open a large
// project. The step already knows its outline when it runs, so the save writes
// it (Operation::serializeForSave) and the load has nothing to work out.
//
// Two rules keep these tests from passing for the wrong reason:
//  - the sketch always holds region B, which no step uses, over the target:
//    falling back to "all regions" then gives a different volume;
//  - to show that the STORED outline is used, the reload gets the uncut body as
//    both "before" and "after", so the recovery boolean can find nothing.
namespace {

constexpr double kDist = 5.0;

// Everything below is in the sketch's own coordinates at the start of the test:
// region A is 10 x 10 at the origin, B is 10 x 10 at x = 70, and the optional
// neighbour of A shares the line x = 10 with it.
struct Rig {
    Document doc;
    History hist;
    std::shared_ptr<Sketch> sk = std::make_shared<Sketch>();
    gp_Pln start;
    TopoDS_Shape uncut;
    ExtrudeMode mode;
    int sid = -1, body = -1, divider = -1;
    int made = -1;                        // the body of a New Body step
    int a = -1, b = -1, c = -1, d = -1;   // corners of A
    int e = -1, f = -1;                   // far corners of the neighbour

    explicit Rig(ExtrudeMode m, bool neighbour = false,
                 const gp_Pln& pln = gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))))
        : start(pln), mode(m) {
        sk->setPlane(pln);
        a = sk->addPoint({0, 0}); b = sk->addPoint({10, 0});
        c = sk->addPoint({10, 10}); d = sk->addPoint({0, 10});
        sk->addLine(a, b); divider = sk->addLine(b, c); sk->addLine(c, d); sk->addLine(d, a);
        if (neighbour) {
            e = sk->addPoint({20, 0}); f = sk->addPoint({20, 10});
            sk->addLine(b, e); sk->addLine(e, f); sk->addLine(f, c);
        }
        sk->addRectangle({70, 0}, {80, 10});
        sid = doc.addSketch(sk, "Sketch");
        // The block has a face on the sketch plane; a join grows out of it, a
        // cut or an intersection goes into it.
        const gp_Ax3 ax = pln.Position();
        const gp_Pnt corner = at(-60, -60, m == ExtrudeMode::Union ? -20 : 0);
        uncut = BRepPrimAPI_MakeBox(gp_Ax2(corner, ax.Direction(), ax.XDirection()), 180, 120, 20).Shape();
        body = doc.addBody(uncut, "Block");
    }

    gp_Pnt at(double x, double y, double z) const {
        const gp_Ax3 ax = start.Position();
        return ax.Location().Translated(gp_Vec(ax.XDirection()) * x + gp_Vec(ax.YDirection()) * y +
                                        gp_Vec(ax.Direction()) * z);
    }
    gp_Pnt local(const gp_Pnt& p) const {
        const gp_Ax3 ax = start.Position();
        const gp_Vec v(ax.Location(), p);
        return gp_Pnt(v.Dot(ax.XDirection()), v.Dot(ax.YDirection()), v.Dot(ax.Direction()));
    }

    TopoDS_Shape regionAt(glm::vec2 p) const {
        for (const auto& r : sk->buildRegions())
            if (sk->isPointInRegion(r, p)) return r.face;
        return {};
    }
    TopoDS_Shape regionA() const { return regionAt({5, 5}); }
    TopoDS_Shape regionAAndNeighbour() const {
        BRep_Builder bb;
        TopoDS_Compound both;
        bb.MakeCompound(both);
        bb.Add(both, regionAt({5, 5}));
        bb.Add(both, regionAt({15, 5}));
        return both;
    }

    // Region A, applied the way a pick in the viewport does it.
    ExtrudeOp* extrudeA() { return extrude(regionA()); }
    ExtrudeOp* extrude(const TopoDS_Shape& profile,
                       ExtrudeDirection dir = ExtrudeDirection::Normal) {
        auto op = std::make_unique<ExtrudeOp>();
        ExtrudeOp* raw = op.get();
        op->setProfile(profile);
        op->setSketchSource(sid);
        op->setDistance(kDist);
        op->setDirection(dir);
        op->setMode(mode);
        if (mode != ExtrudeMode::NewBody) op->setTargetBody(body);
        if (!hist.pushOperation(std::move(op), doc)) return nullptr;
        if (mode == ExtrudeMode::NewBody) made = raw->createdBodyId();
        return raw;
    }
    ExtrudeOp* extrude() {
        for (int i = 0; i < hist.stepCount(); ++i)
            if (auto* e = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(hist.getStep(i)))) return e;
        return nullptr;
    }

    // Region A is deleted and another one drawn beside it: every recorded point misses.
    // (Lines that are only moved take the step along, see test_moved_sketch_reopen.)
    void replaceRegionA() {
        std::vector<int> around;
        for (const auto& line : sk->getLines()) {
            const std::vector<int> corners{a, b, c, d};
            if (std::count(corners.begin(), corners.end(), line.startPointId) &&
                std::count(corners.begin(), corners.end(), line.endPointId))
                around.push_back(line.id);
        }
        for (int id : around) sk->removeElement(id);
        sk->addRectangle({0, 30}, {10, 40});
    }
    void widenA(float w) { sk->movePoint(b, {w, 0}); sk->movePoint(c, {w, 10}); }

    // What a sketch edit does in the app: derive the profiles again, replay.
    bool cascade() {
        const int e = rederiveSketchDrivenOps(hist, doc, sid);
        return e >= 0 && hist.editStep(e, doc, /*transactional=*/true);
    }

    std::unique_ptr<ExtrudeOp> reload(const std::string& text, const TopoDS_Shape& before,
                                      const TopoDS_Shape& after) {
        doc.updateBody(body, after);
        auto op = std::make_unique<ExtrudeOp>();
        EXPECT_TRUE(op->deserializeParams(text));
        Operation::ReloadState rs;
        rs.modifiedBefore.push_back({body, before});
        rs.modifiedAfter.push_back({body, after});
        EXPECT_TRUE(op->rehydrateFromReload(rs, doc));
        return op;
    }
    // Save, close, open: the real bodies before and after the step.
    std::unique_ptr<ExtrudeOp> reopen(const ExtrudeOp& saved) { return reopen(saved.serializeForSave()); }
    std::unique_ptr<ExtrudeOp> reopen(const std::string& text) {
        if (mode != ExtrudeMode::NewBody) return reload(text, uncut, doc.getBody(body));
        return reopenNewBody(text, made);
    }
    std::unique_ptr<ExtrudeOp> reopenNewBody(const std::string& text, int id) {
        auto op = std::make_unique<ExtrudeOp>();
        EXPECT_TRUE(op->deserializeParams(text));
        Operation::ReloadState rs;
        rs.created.push_back(id);
        rs.createdAfter.push_back({id, doc.getBody(id)});
        EXPECT_TRUE(op->rehydrateFromReload(rs, doc));
        return op;
    }
    std::unique_ptr<ExtrudeOp> reloadNothingToRecover(const std::string& text) {
        return reload(text, uncut, uncut);
    }

    void rerun(ExtrudeOp& op) {
        ASSERT_TRUE(op.undo(doc));
        ASSERT_TRUE(op.rebuildProfileFromSketch(doc));
        ASSERT_TRUE(op.execute(doc));
    }

    // Volume and centre (sketch coordinates) of what the step added, removed or kept.
    void expectMade(double volume, double x, double y, double z = kDist / 2) const {
        GProp_GProps now, was;
        const bool newBody = mode == ExtrudeMode::NewBody;
        BRepGProp::VolumeProperties(doc.getBody(newBody ? made : body), now);
        BRepGProp::VolumeProperties(uncut, was);
        const bool whole = newBody || mode == ExtrudeMode::Intersect;
        const double v = whole ? now.Mass() : now.Mass() - was.Mass();
        ASSERT_NEAR(std::abs(v), volume, 0.5);
        gp_XYZ m = now.CentreOfMass().XYZ() * now.Mass();
        if (!whole) m -= was.CentreOfMass().XYZ() * was.Mass();
        const gp_Pnt centre = local(gp_Pnt(m / v));
        EXPECT_NEAR(centre.X(), x, 0.05);
        EXPECT_NEAR(centre.Y(), y, 0.05);
        EXPECT_NEAR(centre.Z(), z, 0.05);
    }
};

// The length-prefixed outline record of a step's text: [begin, payload, end).
bool outlineRecord(const std::string& text, size_t& begin, size_t& payload, size_t& end) {
    begin = text.find(";fp=");
    if (begin == std::string::npos) return false;
    const size_t colon = text.find(':', begin);
    if (colon == std::string::npos) return false;
    payload = colon + 1;
    end = payload + std::strtoul(text.c_str() + begin + 4, nullptr, 10);
    return end <= text.size();
}

double storedOutlineArea(const std::string& text) {
    size_t begin, payload, end;
    if (!outlineRecord(text, begin, payload, end) || end == payload) return 0.0;
    std::istringstream is(text.substr(payload, end - payload));
    BRep_Builder bb;
    TopoDS_Shape s;
    BRepTools::Read(s, is, bb);
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    return std::abs(g.Mass());
}

std::string withoutOutline(std::string text) {
    size_t begin, payload, end;
    if (outlineRecord(text, begin, payload, end)) text.erase(begin, end - begin);
    const size_t f = text.find(";fpf=");
    if (f != std::string::npos) text.erase(f, text.find(';', f + 1) - f);
    return text;
}

class FailOnDemandOp : public OperationOf<FailOnDemandOp> {
public:
    bool fail = false;
    bool execute(Document&) override { return !fail; }
    bool undo(Document&) override { return true; }
    std::string name() const override { return "Fail on demand"; }
    std::string description() const override { return name(); }
    void renderProperties() override {}
    std::string typeId() const override { return "failondemand"; }
};

const ExtrudeMode kAllModes[] = {ExtrudeMode::NewBody, ExtrudeMode::Union, ExtrudeMode::Subtract,
                                 ExtrudeMode::Intersect};
const ExtrudeMode kBooleanModes[] = {ExtrudeMode::Union, ExtrudeMode::Subtract, ExtrudeMode::Intersect};

gp_Pln tiltedPlane() {
    return gp_Pln(gp_Ax3(gp_Pnt(7, -3, 11), gp_Dir(1, 2, 3), gp_Dir(3, 0, -1)));
}

} // namespace

TEST(ExtrudeStoredOutline, FirstSaveHasItAndLiveParamsDoNot) {
    for (ExtrudeMode m : kBooleanModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        rig.expectMade(500, 5, 5);
        const std::string saved = op->serializeForSave();
        EXPECT_NEAR(storedOutlineArea(saved), 100.0, 1e-3);
        EXPECT_NE(saved.find(";fpf="), std::string::npos);
        // The live text is read back into the step after a failed edit; the
        // outline there would switch the fallback on in the middle of a session.
        const std::string live = op->serializeParams();
        EXPECT_EQ(live.find(";fp="), std::string::npos);
        EXPECT_EQ(live.find(";fpf="), std::string::npos);
    }
}

TEST(ExtrudeStoredOutline, StandsInWhenTheRegionIsGone) {
    for (ExtrudeMode m : kBooleanModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        auto re = rig.reloadNothingToRecover(op->serializeForSave());
        rig.replaceRegionA();
        rig.rerun(*re);
        rig.expectMade(500, 5, 5);
    }
}

// Move Sketch before the first save. The replay undoes the move before the
// extrude runs, so the live sketch has the OLD plane while the profile lies on
// the new one; an outline saved with the sketch's plane would move twice.
TEST(ExtrudeStoredOutline, SketchMovedInItsPlaneBeforeTheSave) {
    Rig rig(ExtrudeMode::Subtract);
    ASSERT_NE(rig.extrudeA(), nullptr);
    auto mv = std::make_unique<SketchTransformOp>();
    mv->setSketch(rig.sid);
    gp_Trsf t;
    t.SetTranslation(gp_Vec(20, 0, 0));
    mv->setTransform(t);
    ASSERT_TRUE(rig.hist.pushOperation(std::move(mv), rig.doc));
    ASSERT_TRUE(rig.cascade());
    rig.expectMade(500, 25, 5);

    auto re = rig.reloadNothingToRecover(rig.extrude()->serializeForSave());
    rig.replaceRegionA();
    rig.rerun(*re);
    rig.expectMade(500, 25, 5);
}

TEST(ExtrudeStoredOutline, SketchMovedOutOfATiltedPlaneBeforeTheSave) {
    Rig rig(ExtrudeMode::Subtract, false, tiltedPlane());
    ASSERT_NE(rig.extrudeA(), nullptr);
    auto mv = std::make_unique<SketchTransformOp>();
    mv->setSketch(rig.sid);
    gp_Trsf t;
    t.SetTranslation(gp_Vec(rig.start.Axis().Direction()) * 3.0);
    mv->setTransform(t);
    ASSERT_TRUE(rig.hist.pushOperation(std::move(mv), rig.doc));
    ASSERT_TRUE(rig.cascade());
    rig.expectMade(500, 5, 5, 3 + kDist / 2);

    auto re = rig.reloadNothingToRecover(rig.extrude()->serializeForSave());
    rig.replaceRegionA();
    rig.rerun(*re);
    rig.expectMade(500, 5, 5, 3 + kDist / 2);
}

// #185 with a stored outline: a sketch moved after the reload takes it along.
TEST(ExtrudeStoredOutline, FollowsASketchMovedAfterTheReload) {
    Rig rig(ExtrudeMode::Subtract);
    ExtrudeOp* op = rig.extrudeA();
    ASSERT_NE(op, nullptr);
    auto re = rig.reloadNothingToRecover(op->serializeForSave());
    rig.sk->setPlane(rig.start.Translated(gp_Vec(20, 0, 0)));
    rig.replaceRegionA();
    rig.rerun(*re);
    rig.expectMade(500, 25, 5);
}

// Where the boolean can recover the outline, the stored one gives the same body.
TEST(ExtrudeStoredOutline, SameResultAsTheRecoveredOne) {
    for (ExtrudeMode m : {ExtrudeMode::Union, ExtrudeMode::Subtract})
        for (bool merge : {false, true})
            for (bool stored : {true, false}) {
                SCOPED_TRACE(testing::Message() << "mode " << static_cast<int>(m) << " merge "
                                                << merge << " stored " << stored);
                Rig rig(m, /*neighbour=*/true);
                ExtrudeOp* op = rig.extrudeA();
                ASSERT_NE(op, nullptr);
                std::string text = op->serializeForSave();
                ASSERT_NEAR(storedOutlineArea(text), 100.0, 1e-3);
                if (!stored) text = withoutOutline(text);
                // 10 x 10 becomes 20 x 10 before the load: the file does not agree
                // with its own sketch, which is what the outline is for (#53).
                if (merge) rig.sk->removeElement(rig.divider);
                auto re = rig.reopen(text);
                if (!merge) rig.replaceRegionA();
                rig.rerun(*re);
                rig.expectMade(500, 5, 5);
            }
}

TEST(ExtrudeStoredOutline, EditBeforeTheFirstSaveIsStored) {
    Rig rig(ExtrudeMode::Subtract);
    ASSERT_NE(rig.extrudeA(), nullptr);
    rig.widenA(14);
    ASSERT_TRUE(rig.cascade());
    rig.expectMade(700, 7, 5);
    EXPECT_NEAR(storedOutlineArea(rig.extrude()->serializeForSave()), 140.0, 1e-3);
}

TEST(ExtrudeStoredOutline, EditAfterAReloadIsStored) {
    Rig rig(ExtrudeMode::Subtract);
    ExtrudeOp* op = rig.extrudeA();
    ASSERT_NE(op, nullptr);
    auto re = rig.reload(op->serializeForSave(), rig.uncut, rig.doc.getBody(rig.body));
    rig.widenA(14);
    rig.rerun(*re);
    rig.expectMade(700, 7, 5);
    EXPECT_NEAR(storedOutlineArea(re->serializeForSave()), 140.0, 1e-3);
    rig.widenA(16);
    rig.rerun(*re);
    rig.expectMade(800, 8, 5);
    EXPECT_NEAR(storedOutlineArea(re->serializeForSave()), 160.0, 1e-3);
}

// A later step fails, so the edit is rolled back: the outline goes back with the
// bodies, or the file would hold the outline of an edit that did not happen.
TEST(ExtrudeStoredOutline, RolledBackWithAFailedEdit) {
    Rig rig(ExtrudeMode::Subtract);
    ASSERT_NE(rig.extrudeA(), nullptr);
    auto later = std::make_unique<FailOnDemandOp>();
    FailOnDemandOp* stub = later.get();
    ASSERT_TRUE(rig.hist.pushOperation(std::move(later), rig.doc));
    rig.widenA(14);
    stub->fail = true;
    ASSERT_FALSE(rig.cascade());
    rig.expectMade(500, 5, 5);
    EXPECT_NEAR(storedOutlineArea(rig.extrude()->serializeForSave()), 100.0, 1e-3);
}

TEST(ExtrudeStoredOutline, NotKeptWhenTheStepBecomesANewBody) {
    Rig rig(ExtrudeMode::Subtract);
    ExtrudeOp* op = rig.extrudeA();
    ASSERT_NE(op, nullptr);
    ASSERT_TRUE(op->undo(rig.doc));
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(op->execute(rig.doc));
    EXPECT_EQ(op->serializeForSave().find(";fp="), std::string::npos);
}

// Without region points a stored outline would always be swept and later sketch
// edits ignored. The grid of points misses a ring this thin.
TEST(ExtrudeStoredOutline, NotStoredWithoutRegionPoints) {
    Rig rig(ExtrudeMode::Subtract);
    const int centre = rig.sk->addPoint({0, -30});
    rig.sk->addCircle(centre, 10.0);
    rig.sk->addCircle(centre, 9.5);
    TopoDS_Shape ring;
    for (const auto& r : rig.sk->buildRegions())
        if (rig.sk->isPointInRegion(r, {9.75f, -30})) ring = r.face;
    ASSERT_FALSE(ring.IsNull());
    ExtrudeOp op;
    op.setProfile(ring);
    op.setSketchSource(rig.sid);
    op.setDistance(kDist);
    op.setMode(ExtrudeMode::Subtract);
    op.setTargetBody(rig.body);
    ASSERT_TRUE(op.execute(rig.doc));
    const std::string text = op.serializeForSave();
    ASSERT_EQ(text.find("regions="), std::string::npos) << "the ring was sampled after all";
    EXPECT_EQ(text.find(";fp="), std::string::npos);
}

TEST(ExtrudeStoredOutline, NotStoredWhenTheProfileIsOffTheSketchPlane) {
    Rig rig(ExtrudeMode::Subtract);
    gp_Trsf up;
    up.SetTranslation(gp_Vec(0, 0, 2));
    ExtrudeOp op;
    op.setProfile(BRepBuilderAPI_Transform(rig.regionA(), up, true).Shape());
    op.setSketchSource(rig.sid);
    op.setDistance(kDist);
    op.setMode(ExtrudeMode::Subtract);
    op.setTargetBody(rig.body);
    ASSERT_TRUE(op.execute(rig.doc));
    rig.expectMade(500, 5, 5, 2 + kDist / 2);
    EXPECT_EQ(op.serializeForSave().find(";fp="), std::string::npos);
}

// A load turns the stored faces to agree with the sketch plane, so a profile that
// faces the other way would come back sweeping in the opposite direction.
TEST(ExtrudeStoredOutline, NotStoredWhenTheProfileFacesTheOtherWay) {
    Rig rig(ExtrudeMode::Subtract);
    ExtrudeOp op;
    op.setProfile(rig.regionA().Reversed());
    op.setSketchSource(rig.sid);
    op.setDistance(-kDist);
    op.setMode(ExtrudeMode::Subtract);
    op.setTargetBody(rig.body);
    ASSERT_TRUE(op.execute(rig.doc));
    rig.expectMade(500, 5, 5);
    EXPECT_EQ(op.serializeForSave().find(";fp="), std::string::npos);
}

// A failed edit reads the step's own live text back into it. The step must then
// still follow its sketch, as before.
TEST(ExtrudeStoredOutline, ReadingTheLiveParamsBackChangesNothing) {
    Rig rig(ExtrudeMode::Subtract, /*neighbour=*/true);
    ExtrudeOp* op = rig.extrudeA();
    ASSERT_NE(op, nullptr);
    ASSERT_TRUE(op->deserializeParams(op->serializeParams()));
    rig.sk->removeElement(rig.divider);
    rig.rerun(*op);
    rig.expectMade(1000, 10, 5);
}

// ── A region stretched after a reopen is followed ───────────────────────────
// The saved outline stands in when the sketch no longer matches the body (#53).
// Only a load knows the outline, so a project that was reopened refused an edit
// that the same project followed before it was closed: a 10 x 10 pocket pulled
// to 16 x 10 went back to 10 x 10. When sketch and body agree on load, a later
// difference is an edit and must be followed.

TEST(ExtrudeStretchAfterReopen, StretchIsFollowed) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        auto re = rig.reopen(*op);
        rig.widenA(16);
        rig.rerun(*re);
        rig.expectMade(800, 8, 5);
    }
}

// Also what undoing a saved step that drew the dividing line comes down to.
TEST(ExtrudeStretchAfterReopen, DeletedDividerIsFollowed) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m, /*neighbour=*/true);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        auto re = rig.reopen(*op);
        rig.sk->removeElement(rig.divider);
        rig.rerun(*re);
        rig.expectMade(1000, 10, 5);
    }
}

TEST(ExtrudeStretchAfterReopen, StretchSurvivesASecondReopen) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        auto first = rig.reopen(*op);
        rig.widenA(16);
        rig.rerun(*first);
        rig.expectMade(800, 8, 5);
        auto second = rig.reopen(*first);
        rig.rerun(*second);
        rig.expectMade(800, 8, 5);
        rig.widenA(26);
        rig.rerun(*second);
        rig.expectMade(1300, 13, 5);
    }
}

// The next four hold the protection of old files: sketch and body differ on load.
TEST(ExtrudeStretchAfterReopen, SketchChangedBeforeTheLoadKeepsTheBody) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m, /*neighbour=*/true);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        rig.sk->removeElement(rig.divider);
        auto re = rig.reopen(*op);
        rig.rerun(*re);
        rig.expectMade(500, 5, 5);
        rig.rerun(*re);
        rig.expectMade(500, 5, 5);
    }
}

TEST(ExtrudeStretchAfterReopen, SlightlyChangedBeforeTheLoadIsNotAgreement) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        rig.widenA(14);
        auto re = rig.reopen(*op);
        rig.widenA(20);
        rig.rerun(*re);
        rig.expectMade(500, 5, 5);
    }
}

TEST(ExtrudeStretchAfterReopen, RegionGoneOnLoadIsNotAgreement) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m, /*neighbour=*/true);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        rig.replaceRegionA();
        auto re = rig.reopen(*op);
        rig.sk->movePoint(rig.a, {0, 0});
        rig.sk->movePoint(rig.b, {10, 0});
        rig.sk->movePoint(rig.c, {10, 10});
        rig.sk->movePoint(rig.d, {0, 10});
        rig.sk->removeElement(rig.divider);
        rig.rerun(*re);
        rig.expectMade(500, 5, 5);
    }
}

TEST(ExtrudeStretchAfterReopen, SameAreaInAnotherPlaceIsNotAgreement) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        for (int id : {rig.a, rig.b, rig.c, rig.d}) {
            const glm::vec2 p = rig.sk->getPoint(id)->pos;
            rig.sk->movePoint(id, {p.x + 3, p.y});
        }
        auto re = rig.reopen(*op);
        rig.widenA(23);   // 3 to 23: twice the width
        rig.rerun(*re);
        rig.expectMade(500, 5, 5);
    }
}

TEST(ExtrudeStretchAfterReopen, OutlineStillStandsInWhenTheRegionIsGone) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m);
        ExtrudeOp* op = rig.extrudeA();
        ASSERT_NE(op, nullptr);
        auto re = rig.reopen(*op);
        rig.replaceRegionA();
        rig.rerun(*re);
        rig.expectMade(500, 5, 5);
    }
}

// Two steps on the two sides of the divider: both take the whole, as they do in
// a project that was never closed.
TEST(ExtrudeStretchAfterReopen, TwoStepsBehaveAsInAnOpenProject) {
    auto run = [](bool reopened) {
        Rig rig(ExtrudeMode::NewBody, /*neighbour=*/true);
        ExtrudeOp* one = rig.extrude(rig.regionAt({5, 5}));
        const int idOne = rig.made;
        ExtrudeOp* two = rig.extrude(rig.regionAt({15, 5}));
        const int idTwo = rig.made;
        std::unique_ptr<ExtrudeOp> reOne, reTwo;
        if (reopened) {
            reOne = rig.reopenNewBody(one->serializeForSave(), idOne);
            reTwo = rig.reopenNewBody(two->serializeForSave(), idTwo);
            one = reOne.get();
            two = reTwo.get();
        }
        rig.sk->removeElement(rig.divider);
        rig.rerun(*one);
        rig.rerun(*two);
        rig.made = idOne;
        rig.expectMade(1000, 10, 5);
        rig.made = idTwo;
        rig.expectMade(1000, 10, 5);
    };
    { SCOPED_TRACE("open"); run(false); }
    { SCOPED_TRACE("reopened"); run(true); }
}

// A body extruded to both sides has an end face on each side of the sketch. Its
// outline is one of them, not both on top of each other.
TEST(ExtrudeStretchAfterReopen, BothSidesStretchIsFollowed) {
    Rig rig(ExtrudeMode::NewBody);
    ExtrudeOp* op = rig.extrude(rig.regionA(), ExtrudeDirection::Symmetric);
    ASSERT_NE(op, nullptr);
    GProp_GProps g;
    BRepGProp::VolumeProperties(rig.doc.getBody(rig.made), g);
    auto re = rig.reopen(*op);
    rig.widenA(40);
    rig.rerun(*re);
    rig.expectMade(4 * g.Mass(), 20, 5, 0);
}

TEST(ExtrudeStretchAfterReopen, BothSidesOutlineIsNotDoubled) {
    Rig rig(ExtrudeMode::NewBody);
    ExtrudeOp* op = rig.extrude(rig.regionA(), ExtrudeDirection::Symmetric);
    ASSERT_NE(op, nullptr);
    GProp_GProps g;
    BRepGProp::VolumeProperties(rig.doc.getBody(rig.made), g);
    auto re = rig.reopen(*op);
    rig.replaceRegionA();
    rig.rerun(*re);
    rig.expectMade(g.Mass(), 5, 5, 0);
}

// But a cut can reach different regions on the two sides: here the body is above
// region A and below region B, at the same distance. Both are the outline.
TEST(ExtrudeStretchAfterReopen, BothSidesWithDifferentRegionsKeepsBoth) {
    Rig rig(ExtrudeMode::Subtract);
    BRep_Builder bb;
    TopoDS_Compound body;
    bb.MakeCompound(body);
    bb.Add(body, BRepPrimAPI_MakeBox(gp_Pnt(-5, -5, 1), 20, 60, 19).Shape());
    bb.Add(body, BRepPrimAPI_MakeBox(gp_Pnt(65, -5, -20), 20, 60, 19).Shape());
    rig.uncut = body;
    rig.doc.updateBody(rig.body, body);
    TopoDS_Compound both;
    bb.MakeCompound(both);
    bb.Add(both, rig.regionAt({5, 5}));
    bb.Add(both, rig.regionAt({75, 5}));
    ExtrudeOp* op = rig.extrude(both, ExtrudeDirection::Symmetric);
    ASSERT_NE(op, nullptr);
    GProp_GProps was, now;
    BRepGProp::VolumeProperties(rig.uncut, was);
    BRepGProp::VolumeProperties(rig.doc.getBody(rig.body), now);
    const double removed = was.Mass() - now.Mass();
    ASSERT_GT(removed, 1.0);
    auto re = rig.reopen(withoutOutline(op->serializeForSave()));
    std::vector<int> lines;
    for (const auto& line : rig.sk->getLines()) lines.push_back(line.id);
    for (int id : lines) rig.sk->removeElement(id);
    rig.sk->addRectangle({0, 30}, {10, 40});
    rig.rerun(*re);
    rig.expectMade(removed, 40, 5, 0);
}

// A draft away from the origin tapers the end face on the sketch plane as well.
TEST(ExtrudeStretchAfterReopen, DraftedBodyDoesNotDriftWithEveryReopen) {
    Rig rig(ExtrudeMode::NewBody, false,
            gp_Pln(gp_Ax3(gp_Pnt(0, 0, 30), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    auto drafted = std::make_unique<ExtrudeOp>();
    drafted->setProfile(rig.regionA());
    drafted->setSketchSource(rig.sid);
    drafted->setDistance(kDist);
    drafted->setMode(ExtrudeMode::NewBody);
    drafted->setDraftAngle(3.0);
    ASSERT_TRUE(drafted->execute(rig.doc));
    rig.made = drafted->createdBodyId();
    rig.replaceRegionA();
    std::unique_ptr<ExtrudeOp> last = std::move(drafted);
    double volume[3];
    for (double& v : volume) {
        last = rig.reopen(*last);
        rig.rerun(*last);
        GProp_GProps g;
        BRepGProp::VolumeProperties(rig.doc.getBody(rig.made), g);
        v = g.Mass();
    }
    EXPECT_NEAR(volume[1], volume[0], 1e-3);
    EXPECT_NEAR(volume[2], volume[0], 1e-3);
}

// The outline of a new body is read from the body on every load, together with
// the plane it lies on.
TEST(ExtrudeStretchAfterReopen, NewBodyOutlineFollowsAMovedSketch) {
    Rig rig(ExtrudeMode::NewBody);
    ExtrudeOp* op = rig.extrudeA();
    ASSERT_NE(op, nullptr);
    auto first = rig.reopen(*op);
    rig.sk->setPlane(rig.start.Translated(gp_Vec(20, 0, 0)));
    rig.rerun(*first);
    rig.expectMade(500, 25, 5);
    auto second = rig.reopen(*first);
    rig.replaceRegionA();
    rig.rerun(*second);
    rig.expectMade(500, 25, 5);
}

// Two adjacent regions leave ONE outline face, which must not be counted twice.
TEST(ExtrudeStretchAfterReopen, TwoAdjacentRegionsInOneStep) {
    for (ExtrudeMode m : kAllModes) {
        SCOPED_TRACE(static_cast<int>(m));
        Rig rig(m, /*neighbour=*/true);
        ExtrudeOp* op = rig.extrude(rig.regionAAndNeighbour());
        ASSERT_NE(op, nullptr);
        rig.expectMade(1000, 10, 5);
        auto re = rig.reopen(*op);
        rig.sk->movePoint(rig.e, {50, 0});
        rig.sk->movePoint(rig.f, {50, 10});
        rig.rerun(*re);
        rig.expectMade(2500, 25, 5);
    }
}

namespace {
// Upright edge of `body` at sketch point (x, y).
std::vector<TopoDS_Edge> uprightEdgeAt(const TopoDS_Shape& body, double x, double y) {
    for (TopExp_Explorer ex(body, TopAbs_EDGE); ex.More(); ex.Next()) {
        const BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
        const gp_Pnt p = c.Value(c.FirstParameter()), q = c.Value(c.LastParameter());
        if (std::hypot(p.X() - x, p.Y() - y) < 1e-6 && std::hypot(q.X() - x, q.Y() - y) < 1e-6)
            return {TopoDS::Edge(ex.Current())};
    }
    return {};
}
// Every round face is a 1 mm blend of the corner at (x, y), and there is one.
bool filletOnlyAt(const TopoDS_Shape& body, double x, double y) {
    int blends = 0;
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        const BRepAdaptor_Surface s(TopoDS::Face(ex.Current()));
        if (s.GetType() != GeomAbs_Cylinder) continue;
        const gp_Pnt c = s.Cylinder().Axis().Location();
        if (std::abs(std::abs(c.X() - x) - 1) > 1e-3 || std::abs(std::abs(c.Y() - y) - 1) > 1e-3)
            return false;
        ++blends;
    }
    return blends > 0;
}
} // namespace

// Save, reopen, then stretch the neighbour: a fillet on a corner of the pocket
// stays on that corner.
TEST(ExtrudeStretchAfterReopen, FilletOnTwoAdjacentRegionsStaysOnItsEdge) {
    for (ExtrudeDirection dir : {ExtrudeDirection::Normal, ExtrudeDirection::Symmetric})
        for (double x : {0.0, 20.0})
            for (double y : {0.0, 10.0}) {
                SCOPED_TRACE(::testing::Message() << "direction " << static_cast<int>(dir)
                                                  << ", corner " << x << ", " << y);
                Rig rig(ExtrudeMode::Subtract, /*neighbour=*/true);
                ExtrudeOp* cut = rig.extrude(rig.regionAAndNeighbour(), dir);
                ASSERT_NE(cut, nullptr);
                const TopoDS_Shape pocket = rig.doc.getBody(rig.body);
                const auto edge = uprightEdgeAt(pocket, x, y);
                ASSERT_EQ(edge.size(), 1u);
                auto fillet = std::make_unique<FilletOp>();
                FilletOp* made = fillet.get();
                fillet->setBody(rig.body);
                fillet->setEdges(edge);
                fillet->setRadius(1);
                ASSERT_TRUE(rig.hist.pushOperation(std::move(fillet), rig.doc));
                const TopoDS_Shape rounded = rig.doc.getBody(rig.body);
                const auto ids = *rig.doc.bodyFaceIds(rig.body);

                auto cutAgain = rig.reload(cut->serializeForSave(), rig.uncut, pocket);
                rig.doc.updateBody(rig.body, rounded);
                rig.doc.setBodyFaceIds(rig.body, ids);
                auto filletAgain = std::make_unique<FilletOp>();
                ASSERT_TRUE(filletAgain->deserializeParams(made->serializeForSave()));
                Operation::ReloadState rs;
                rs.modifiedBefore.push_back({rig.body, pocket});
                rs.modifiedAfter.push_back({rig.body, rounded});
                ASSERT_TRUE(filletAgain->rehydrateFromReload(rs, rig.doc));
                History reopened;
                reopened.pushExecuted(std::move(cutAgain), rig.doc);
                reopened.pushExecuted(std::move(filletAgain), rig.doc);

                rig.sk->movePoint(rig.e, {25, 0});
                rig.sk->movePoint(rig.f, {25, 10});
                const int first = rederiveSketchDrivenOps(reopened, rig.doc, rig.sid);
                ASSERT_EQ(first, 0);
                ASSERT_TRUE(reopened.editStep(first, rig.doc, /*transactional=*/true));
                EXPECT_TRUE(filletOnlyAt(rig.doc.getBody(rig.body), x > 0 ? 25 : 0, y));
            }
}

// The same for projects saved by 1.8.0, where the cut was made from the picked
// regions: a block, a 5 mm cut over (0,0)-(10,10) and (10,0)-(20,10), and a 1 mm
// fillet on the pocket's corner at (20,10).
TEST(ExtrudeStretchAfterReopen, FilletInAnOlderProjectStaysOnItsEdge) {
    for (const char* name : {"touching_regions_cut.mzr", "touching_regions_symmetric_cut.mzr"}) {
        SCOPED_TRACE(name);
        Document doc;
        History hist;
        ProjectHistory file;
        ASSERT_TRUE(ProjectIO::load(std::string(MZR_TEST_DATA_DIR) + "/" + name, doc, &file).success);
        ASSERT_EQ(file.steps.size(), 3u);
        std::map<int, TopoDS_Shape> running;
        for (const auto& st : file.steps) {
            Operation::ReloadState rs;
            for (const auto& [id, shape] : st.changed) {
                if (running.count(id)) {
                    rs.modifiedBefore.push_back({id, running[id]});
                    rs.modifiedAfter.push_back({id, shape});
                } else {
                    rs.created.push_back(id);
                    rs.createdAfter.push_back({id, shape});
                }
                running[id] = shape;
            }
            auto op = OperationFactory::create(st.typeId);
            ASSERT_TRUE(op && op->deserializeParams(st.params) && op->rehydrateFromReload(rs, doc))
                << st.name;
            hist.pushExecuted(std::move(op), doc);
        }
        const int body = doc.getAllBodyIds().front();
        ASSERT_TRUE(filletOnlyAt(doc.getBody(body), 20, 10));

        const int sid = dynamic_cast<const ExtrudeOp&>(*hist.getStep(1)).getSketchId();
        auto sk = doc.getSketch(sid);
        const auto points = sk->getPoints();
        int moved = 0;
        for (const auto& p : points)
            if (p.pos.x > 19) { sk->movePoint(p.id, {25, p.pos.y}); ++moved; }
        ASSERT_EQ(moved, 2);
        const int first = rederiveSketchDrivenOps(hist, doc, sid);
        ASSERT_EQ(first, 1);
        ASSERT_TRUE(hist.editStep(first, doc, /*transactional=*/true));
        EXPECT_TRUE(filletOnlyAt(doc.getBody(body), 25, 10));
    }
}

// The limit: a cut that was half over air, from a file without its outline. Only
// the half inside the body can be recovered, so sketch and outline never agree.
TEST(ExtrudeStretchAfterReopen, CutHalfOverAirWithoutAStoredOutlineKeepsTheBody) {
    Rig rig(ExtrudeMode::Subtract);
    rig.uncut = BRepPrimAPI_MakeBox(gp_Pnt(5, -60, 0), 115, 120, 20).Shape();
    rig.doc.updateBody(rig.body, rig.uncut);
    ExtrudeOp* op = rig.extrudeA();
    ASSERT_NE(op, nullptr);
    rig.expectMade(250, 7.5, 5);
    auto re = rig.reopen(withoutOutline(op->serializeForSave()));
    rig.widenA(16);
    rig.rerun(*re);
    rig.expectMade(250, 7.5, 5);
}
