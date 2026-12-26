// The app asks before it closes a project with changes, and keeps a copy for a
// crash. Both compared only the number of steps, so an edited step counted as
// nothing and was lost without a question.
#include <gtest/gtest.h>
#include "../src/core/Document.h"
#include "../src/core/History.h"
#include "../src/modeling/FilletOp.h"
#include "../src/modeling/PrimitiveOp.h"
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <memory>

using namespace materializr;

namespace {

struct Project {
    Document doc;
    History hist;
    History::ContentMark saved;

    void box(double size) {
        auto op = std::make_unique<PrimitiveOp>();
        op->setKind(PrimitiveOp::Kind::Box);
        op->setBoxExtents(size, size, size);
        ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    }
    void fillet() {
        const int body = doc.getAllBodyIds().front();
        TopTools_IndexedMapOfShape edges;
        TopExp::MapShapes(doc.getBody(body), TopAbs_EDGE, edges);
        auto op = std::make_unique<FilletOp>();
        op->setBody(body);
        op->setEdges({TopoDS::Edge(edges(1))});
        op->setRadius(2);
        ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    }
    template <class Op> Op& step(int i) { return dynamic_cast<Op&>(const_cast<Operation&>(*hist.getStep(i))); }
    void save() { saved = hist.contentMark(); }
    bool unsaved() const { return hist.contentMark() != saved; }
};

} // namespace

TEST(UnsavedMark, NewStepsUndoAndRedo) {
    Project p;
    EXPECT_FALSE(p.unsaved()) << "an empty project";
    p.box(10);
    EXPECT_TRUE(p.unsaved());
    p.box(20);
    p.save();
    ASSERT_TRUE(p.hist.undo(p.doc));
    EXPECT_TRUE(p.unsaved());
    ASSERT_TRUE(p.hist.redo(p.doc));
    EXPECT_FALSE(p.unsaved()) << "back where it was saved";

    ASSERT_TRUE(p.hist.undo(p.doc));
    p.box(30);
    EXPECT_TRUE(p.unsaved()) << "as many steps as saved, but another one";
}

TEST(UnsavedMark, AnEditedStep) {
    Project p;
    p.box(10);
    p.fillet();
    p.save();
    p.step<PrimitiveOp>(0).setBoxExtents(15, 15, 15);
    ASSERT_TRUE(p.hist.editStep(0, p.doc, true));
    EXPECT_TRUE(p.unsaved());
    p.save();

    p.step<FilletOp>(1).setRadius(500);
    ASSERT_FALSE(p.hist.editStep(1, p.doc, true));
    EXPECT_FALSE(p.unsaved()) << "a refused edit changes nothing";
}

TEST(UnsavedMark, OffRemovedAndReplaced) {
    Project p;
    p.box(10);
    p.box(20);
    p.save();
    ASSERT_TRUE(p.hist.setStepEnabled(1, true, p.doc));
    EXPECT_FALSE(p.unsaved()) << "it was on already";
    ASSERT_TRUE(p.hist.setStepEnabled(1, false, p.doc));
    EXPECT_TRUE(p.unsaved());
    p.save();
    ASSERT_TRUE(p.hist.removeStep(0, p.doc));
    p.box(30);
    EXPECT_TRUE(p.unsaved()) << "one removed, one added";
}

TEST(UnsavedMark, CancelAndFollowingRebuildsAreNoEdits) {
    Project p;
    p.box(10);
    p.save();
    const auto steps = p.hist.saveSteps();
    p.step<PrimitiveOp>(0).setBoxExtents(15, 15, 15);
    ASSERT_TRUE(p.hist.editStep(0, p.doc));
    EXPECT_TRUE(p.unsaved());
    ASSERT_TRUE(p.hist.restoreSteps(steps));
    EXPECT_FALSE(p.unsaved()) << "cancelled";

    {
        History::FollowGuard follows(p.hist);
        ASSERT_TRUE(p.hist.editStep(0, p.doc, true));
    }
    EXPECT_FALSE(p.unsaved()) << "the bodies of an edited sketch";
    ASSERT_TRUE(p.hist.editStep(0, p.doc, true));
    EXPECT_TRUE(p.unsaved()) << "the guard is gone";
}
