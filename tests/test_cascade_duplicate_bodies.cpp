// Issue #257: editing Sketch 1 triggered a failing transactional cascade
// replay. History::editStep(..., transactional=true) restored the Document's
// bodies on failure, but left downstream PushPullOp / PatternOp / BooleanOp
// instances in their post-undo state (empty m_createdBodyIds / cleared
// m_removedToolId). Any subsequent setStepEnabled() or undo() then failed to
// remove the old bodies, wiped m_reuseBodyIds, and allocated fresh duplicate
// bodies on every retry.

#include "core/Document.h"
#include "core/History.h"
#include "core/SketchCascadeTarget.h"
#include "modeling/BooleanOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/PatternOp.h"
#include "modeling/PushPullOp.h"
#include "modeling/Sketch.h"

#include <gtest/gtest.h>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <algorithm>
#include <memory>
#include <set>
#include <vector>

using namespace materializr;

namespace {

int addRectSketch(Document& doc, double x0, double y0, double w, double h) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    int p0 = sk->addPoint({(float)x0, (float)y0});
    int p1 = sk->addPoint({(float)(x0 + w), (float)y0});
    int p2 = sk->addPoint({(float)(x0 + w), (float)(y0 + h)});
    int p3 = sk->addPoint({(float)x0, (float)(y0 + h)});
    sk->addLine(p0, p1);
    sk->addLine(p1, p2);
    sk->addLine(p2, p3);
    sk->addLine(p3, p0);
    return doc.addSketch(sk);
}

int addThreeRectSketch(Document& doc, double startX) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    for (int k = 0; k < 3; ++k) {
        double x0 = startX + k * 20.0;
        int p0 = sk->addPoint({(float)x0, 0.0f});
        int p1 = sk->addPoint({(float)(x0 + 8.0), 0.0f});
        int p2 = sk->addPoint({(float)(x0 + 8.0), 8.0f});
        int p3 = sk->addPoint({(float)x0, 8.0f});
        sk->addLine(p0, p1);
        sk->addLine(p1, p2);
        sk->addLine(p2, p3);
        sk->addLine(p3, p0);
    }
    return doc.addSketch(sk);
}

void shrinkRectSketch(Document& doc, int sketchId, double w, double h) {
    auto sk = doc.getSketch(sketchId);
    ASSERT_NE(sk, nullptr);
    sk->clear();
    int p0 = sk->addPoint({0.0f, 0.0f});
    int p1 = sk->addPoint({(float)w, 0.0f});
    int p2 = sk->addPoint({(float)w, (float)h});
    int p3 = sk->addPoint({0.0f, (float)h});
    sk->addLine(p0, p1);
    sk->addLine(p1, p2);
    sk->addLine(p2, p3);
    sk->addLine(p3, p0);
}

bool pushExtrude(History& hist, Document& doc, int sketchId, double dist) {
    auto ext = std::make_unique<ExtrudeOp>();
    ext->setSketchSource(sketchId);
    ext->setDistance(dist);
    if (!ext->rebuildProfileFromSketch(doc)) return false;
    return hist.pushOperation(std::move(ext), doc);
}

bool pushFilletAllEdges(History& hist, Document& doc, int bodyId, double radius) {
    TopoDS_Shape body = doc.getBody(bodyId);
    std::vector<TopoDS_Edge> edges;
    for (TopExp_Explorer ex(body, TopAbs_EDGE); ex.More(); ex.Next()) {
        edges.push_back(TopoDS::Edge(ex.Current()));
    }
    if (edges.empty()) return false;
    auto fil = std::make_unique<FilletOp>();
    fil->setBody(bodyId);
    fil->setEdges(edges);
    fil->setRadius(radius);
    return hist.pushOperation(std::move(fil), doc);
}

bool pushMultiRegionPushPull(History& hist, Document& doc, int sketchId, double dist) {
    auto sk = doc.getSketch(sketchId);
    if (!sk) return false;
    auto regions = sk->buildRegions();
    if (regions.empty()) return false;
    std::vector<PushPullOp::Target> targets;
    for (const auto& r : regions) {
        PushPullOp::Target t;
        t.profile = r.face;
        t.sourceBodyId = -1;
        targets.push_back(std::move(t));
    }
    auto pp = std::make_unique<PushPullOp>();
    pp->setTargets(std::move(targets));
    pp->setDistance(dist);
    for (size_t i = 0; i < regions.size(); ++i) {
        pp->setSketchSource(static_cast<int>(i), sketchId, static_cast<int>(i),
                            regions[i].representativePoint);
    }
    return hist.pushOperation(std::move(pp), doc);
}

std::set<int> bodyIdSet(const Document& doc) {
    auto ids = doc.getAllBodyIds();
    return std::set<int>(ids.begin(), ids.end());
}

} // namespace

// Exact reproduction of #257's body explosion:
// Step 0: Extrude Sketch 1 (10x10 -> body A)
// Step 1: Fillet body A (R=2.0)
// Step 2: Free-space PushPull of 3 regions (creates 3 bodies)
// Shrink Sketch 1 to 2x2 so step 1 hard-fails during transactional editStep(0),
// then disable step 1 via setStepEnabled(1, false) and re-enable it.
// Body count and IDs must never multiply.
TEST(CascadeDuplicateBodies, FailedTransactionalEditThenSetStepEnabledDoesNotDuplicatePushPull) {
    Document doc;
    History hist;

    const int sk1 = addRectSketch(doc, 0, 0, 10, 10);
    ASSERT_TRUE(pushExtrude(hist, doc, sk1, 10.0));              // step 0
    ASSERT_EQ(doc.getAllBodyIds().size(), 1u);
    const int bodyA = doc.getAllBodyIds().front();

    ASSERT_TRUE(pushFilletAllEdges(hist, doc, bodyA, 2.0));      // step 1

    const int sk2 = addThreeRectSketch(doc, 50.0);
    ASSERT_TRUE(pushMultiRegionPushPull(hist, doc, sk2, 5.0));   // step 2

    const std::set<int> initialIds = bodyIdSet(doc);
    ASSERT_EQ(initialIds.size(), 4u);

    // Shrink Sketch 1 so Fillet R=2.0 on the 2x2 box fails.
    shrinkRectSketch(doc, sk1, 2.0, 2.0);
    const int earliest = rederiveSketchDrivenOps(hist, doc, sk1);
    ASSERT_EQ(earliest, 0);

    EXPECT_FALSE(hist.editStep(earliest, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), 1);
    EXPECT_EQ(bodyIdSet(doc), initialIds) << "transactional rollback must restore exact bodies";

    // Disabling the failing step (and re-enabling it) must NOT leak orphans or
    // allocate brand-new body IDs for the downstream PushPullOp.
    ASSERT_TRUE(hist.setStepEnabled(1, false, doc));
    EXPECT_EQ(bodyIdSet(doc), initialIds)
        << "setStepEnabled(false) after rolled-back editStep duplicated PushPull bodies";

    ASSERT_TRUE(hist.setStepEnabled(1, true, doc));
    EXPECT_EQ(bodyIdSet(doc), initialIds)
        << "setStepEnabled(true) duplicated PushPull bodies";

    // Undoing step 2 must still cleanly remove all 3 PushPull bodies.
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 1u)
        << "undo after rolled-back editStep failed to remove PushPull bodies";
}

// Same rollback-state preservation check for PatternOp and BooleanOp.
TEST(CascadeDuplicateBodies, FailedTransactionalEditPreservesPatternAndBooleanUndoState) {
    Document doc;
    History hist;

    const int sk1 = addRectSketch(doc, 0, 0, 10, 10);
    ASSERT_TRUE(pushExtrude(hist, doc, sk1, 10.0));              // step 0 -> bodyA
    const int bodyA = doc.getAllBodyIds().front();

    const int skTool = addRectSketch(doc, 5, 0, 10, 10);
    ASSERT_TRUE(pushExtrude(hist, doc, skTool, 10.0));           // step 1 -> bodyTool
    int bodyTool = -1;
    for (int id : doc.getAllBodyIds()) if (id != bodyA) bodyTool = id;
    ASSERT_GE(bodyTool, 0);

    ASSERT_TRUE(pushFilletAllEdges(hist, doc, bodyA, 2.0));      // step 2 (will fail)

    // Step 3: Pattern bodyTool (3 total -> 2 new copies)
    {
        auto pat = std::make_unique<PatternOp>();
        pat->setBody(bodyTool);
        pat->setType(PatternType::Linear);
        pat->setCount(3);
        pat->setLinearSpacing(30.0, 0.0, 0.0);
        ASSERT_TRUE(hist.pushOperation(std::move(pat), doc));
    }

    // Step 4: Boolean Union of bodyA with bodyTool (consumes bodyTool)
    {
        auto bop = std::make_unique<BooleanOp>();
        bop->setTargetBodyId(bodyA);
        bop->setToolBodyId(bodyTool);
        bop->setMode(BooleanMode::Union);
        ASSERT_TRUE(hist.pushOperation(std::move(bop), doc));
    }

    // Bodies present: bodyA (fused with bodyTool) + 2 pattern copies = 3 bodies.
    const std::set<int> initialIds = bodyIdSet(doc);
    ASSERT_EQ(initialIds.size(), 3u);

    shrinkRectSketch(doc, sk1, 2.0, 2.0);
    const int earliest = rederiveSketchDrivenOps(hist, doc, sk1);
    ASSERT_EQ(earliest, 0);

    EXPECT_FALSE(hist.editStep(earliest, doc, /*transactional=*/true));
    EXPECT_EQ(hist.lastEditFailStep(), 2);
    EXPECT_EQ(bodyIdSet(doc), initialIds);

    // Undoing step 4 (Boolean) must still restore the consumed tool body.
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 4u)
        << "BooleanOp lost m_removedToolId across rolled-back editStep";

    // Undoing step 3 (Pattern) must still remove both pattern copies.
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 2u)
        << "PatternOp lost m_createdBodyIds across rolled-back editStep";
}

// Cascade retry path using skipSteps: when disabling a failing step lets the
// replay succeed, body IDs stay exact (no duplicates), the skipped step is
// cleanly undone + marked disabled/suspended, and downstream PushPull undo
// still removes its 3 bodies.
TEST(CascadeDuplicateBodies, CascadeRetryWithSkipStepsSucceedsWithoutDuplicatingBodies) {
    Document doc;
    History hist;

    const int sk1 = addRectSketch(doc, 0, 0, 10, 10);
    ASSERT_TRUE(pushExtrude(hist, doc, sk1, 10.0));              // step 0
    const int bodyA = doc.getAllBodyIds().front();

    ASSERT_TRUE(pushFilletAllEdges(hist, doc, bodyA, 2.0));      // step 1

    const int sk2 = addThreeRectSketch(doc, 50.0);
    ASSERT_TRUE(pushMultiRegionPushPull(hist, doc, sk2, 5.0));   // step 2

    const std::set<int> initialIds = bodyIdSet(doc);
    ASSERT_EQ(initialIds.size(), 4u);

    shrinkRectSketch(doc, sk1, 2.0, 2.0);
    const int earliest = rederiveSketchDrivenOps(hist, doc, sk1);
    ASSERT_EQ(earliest, 0);

    std::set<int> skipSteps;
    bool ok = hist.editStep(earliest, doc, /*transactional=*/true);
    ASSERT_FALSE(ok);
    const int bad = hist.lastEditFailStep();
    ASSERT_EQ(bad, 1);

    skipSteps.insert(bad);
    ok = hist.editStep(earliest, doc, /*transactional=*/true, &skipSteps);
    ASSERT_TRUE(ok);

    // Commit disabled + cascade-suspended flag on the skipped step.
    auto* badOp = const_cast<Operation*>(hist.getStep(bad));
    badOp->setEnabled(false);
    badOp->setCascadeSuspended(true);

    EXPECT_EQ(bodyIdSet(doc), initialIds)
        << "skipSteps cascade retry must keep the exact same 4 body IDs";
    EXPECT_FALSE(hist.getStep(1)->isEnabled());
    EXPECT_TRUE(hist.getStep(1)->isCascadeSuspended());

    // Downstream PushPull must still undo cleanly.
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 1u);
}

// Cascade retry path when a retry aborts over budget or still fails: nothing
// is disabled and no duplicate bodies are left behind.
TEST(CascadeDuplicateBodies, CascadeRetryAbortRevertsCleanly) {
    Document doc;
    History hist;

    const int sk1 = addRectSketch(doc, 0, 0, 10, 10);
    ASSERT_TRUE(pushExtrude(hist, doc, sk1, 10.0));              // step 0
    const int bodyA = doc.getAllBodyIds().front();

    ASSERT_TRUE(pushFilletAllEdges(hist, doc, bodyA, 2.0));      // step 1

    const int sk2 = addThreeRectSketch(doc, 50.0);
    ASSERT_TRUE(pushMultiRegionPushPull(hist, doc, sk2, 5.0));   // step 2

    const std::set<int> initialIds = bodyIdSet(doc);
    ASSERT_EQ(initialIds.size(), 4u);

    shrinkRectSketch(doc, sk1, 2.0, 2.0);
    const int earliest = rederiveSketchDrivenOps(hist, doc, sk1);
    ASSERT_EQ(earliest, 0);

    // First attempt fails at step 1.
    ASSERT_FALSE(hist.editStep(earliest, doc, /*transactional=*/true));
    ASSERT_EQ(hist.lastEditFailStep(), 1);

    // Retry with step 1 skipped, but simulate an over-budget abort mid-replay.
    std::set<int> skipSteps{1};
    hist.setEditAbort([]() { return true; });
    const bool ok = hist.editStep(earliest, doc, /*transactional=*/true, &skipSteps);
    hist.setEditAbort({});

    EXPECT_FALSE(ok);
    EXPECT_TRUE(hist.lastEditAborted());
    EXPECT_EQ(bodyIdSet(doc), initialIds)
        << "aborted retry must leave exact original body IDs";
    EXPECT_TRUE(hist.getStep(1)->isEnabled())
        << "aborted retry must not leave any step disabled";

    // Downstream PushPull must still undo cleanly after the aborted retry.
    ASSERT_TRUE(hist.undo(doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 1u);
}
