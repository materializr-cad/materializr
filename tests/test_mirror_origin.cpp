// #153: mirror a body about the world origin planes. The popup only offered the
// plane on the body's own bounding-box side, so a part and its twin either side
// of the origin took a manual move afterwards.
#include <gtest/gtest.h>
#include "core/Document.h"
#include "core/History.h"
#include "modeling/MirrorOp.h"
#include <BRepBndLib.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <Bnd_Box.hxx>
#include <memory>
#include <string>

namespace {
Bnd_Box box(const TopoDS_Shape& s) { Bnd_Box b; BRepBndLib::Add(s, b); return b; }
}

TEST(MirrorOrigin, YzPlaneMirrorsAcrossXEqualsZeroAndKeepsTheOriginal) {
    Document doc;
    History hist;
    const int id = doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(10, 0, 0), 10, 5, 5).Shape(), "Box");
    auto op = std::make_unique<MirrorOp>();
    op->setBody(id);
    op->setPlane(MirrorPlane::YZ);
    op->setKeepOriginal(true);
    ASSERT_TRUE(hist.pushOperation(std::move(op), doc));
    ASSERT_EQ(doc.getAllBodyIds().size(), 2u);

    double x0, y0, z0, x1, y1, z1;
    box(doc.getBody(id)).Get(x0, y0, z0, x1, y1, z1);
    EXPECT_NEAR(x0, 10.0, 1e-6);
    int twin = -1;
    for (int b : doc.getAllBodyIds()) if (b != id) twin = b;
    box(doc.getBody(twin)).Get(x0, y0, z0, x1, y1, z1);
    EXPECT_NEAR(x0, -20.0, 1e-6);
    EXPECT_NEAR(x1, -10.0, 1e-6);
    EXPECT_NEAR(y1, 5.0, 1e-6) << "only X flips";

    ASSERT_TRUE(hist.undo(doc));
    EXPECT_EQ(doc.getAllBodyIds().size(), 1u);
}

// The plane of a mirror was not in the project file: every mirror came back as
// "across YZ", and the next edit of an earlier step put the twin somewhere else.
namespace {

struct Mirrored {
    Document doc;
    History hist;
    int source = -1, twin = -1;
    const MirrorOp* op() const { return dynamic_cast<const MirrorOp*>(hist.getStep(0)); }

    Mirrored(MirrorPlane plane, bool keep) {
        source = doc.addBody(BRepPrimAPI_MakeBox(gp_Pnt(10, 20, 30), 10, 5, 7).Shape(), "Box");
        auto m = std::make_unique<MirrorOp>();
        m->setBody(source);
        m->setPlane(plane);
        if (plane == MirrorPlane::Custom)
            m->setCustomPlane(gp_Ax2(gp_Pnt(3, 4, 0), gp_Dir(1, 1, 0)));
        m->setKeepOriginal(keep);
        EXPECT_TRUE(hist.pushOperation(std::move(m), doc));
        twin = keep ? op()->getMirroredBodyId() : source;
    }
};

// The step as it comes back from a file with these settings, run on a wider source.
gp_Pnt cornerAfterReopen(Mirrored& m, const std::string& text, bool keep) {
    MirrorOp fresh;
    EXPECT_TRUE(fresh.deserializeParams(text));
    Operation::ReloadState state;
    const TopoDS_Shape before = BRepPrimAPI_MakeBox(gp_Pnt(10, 20, 30), 10, 5, 7).Shape();
    if (keep) {
        state.created.push_back(m.twin);
        state.createdAfter.push_back({m.twin, m.doc.getBody(m.twin)});
    } else {
        state.modifiedBefore.push_back({m.source, before});
        state.modifiedAfter.push_back({m.source, m.doc.getBody(m.source)});
    }
    EXPECT_TRUE(fresh.rehydrateFromReload(state, m.doc));
    EXPECT_TRUE(fresh.undo(m.doc));
    m.doc.updateBody(m.source, BRepPrimAPI_MakeBox(gp_Pnt(10, 20, 30), 14, 5, 7).Shape());
    EXPECT_TRUE(fresh.execute(m.doc));
    return box(m.doc.getBody(m.twin)).CornerMin();
}

gp_Pnt cornerWithoutReopen(MirrorPlane plane, bool keep) {
    Mirrored m(plane, keep);
    EXPECT_TRUE(m.hist.undo(m.doc));
    m.doc.updateBody(m.source, BRepPrimAPI_MakeBox(gp_Pnt(10, 20, 30), 14, 5, 7).Shape());
    EXPECT_TRUE(m.hist.redo(m.doc));
    return box(m.doc.getBody(m.twin)).CornerMin();
}

std::string withoutPlane(std::string text) {   // as 1.8.1-beta.2 and older wrote it
    const size_t at = text.find("plane=");
    EXPECT_NE(at, std::string::npos);
    return at == std::string::npos ? text : text.erase(at, text.find(';', at) + 1 - at);
}

} // namespace

TEST(MirrorReopen, KeepsItsPlane) {
    for (bool keep : {true, false})
        for (MirrorPlane p : {MirrorPlane::XY, MirrorPlane::XZ, MirrorPlane::YZ, MirrorPlane::Custom}) {
            SCOPED_TRACE(std::to_string(static_cast<int>(p)) + (keep ? " keep" : ""));
            Mirrored m(p, keep);
            const gp_Pnt got = cornerAfterReopen(m, m.op()->serializeForSave(), keep);
            EXPECT_LT(got.Distance(cornerWithoutReopen(p, keep)), 1e-6);
        }
}

TEST(MirrorReopen, FindsThePlaneOfAnOlderFile) {
    for (bool keep : {true, false})
        for (MirrorPlane p : {MirrorPlane::XY, MirrorPlane::XZ, MirrorPlane::YZ, MirrorPlane::Custom}) {
            SCOPED_TRACE(std::to_string(static_cast<int>(p)) + (keep ? " keep" : ""));
            Mirrored m(p, keep);
            const gp_Pnt got = cornerAfterReopen(m, withoutPlane(m.op()->serializeForSave()), keep);
            EXPECT_LT(got.Distance(cornerWithoutReopen(p, keep)), 1e-6);
        }
}

TEST(MirrorReopen, ARefusedEditPutsThePlaneBack) {
    // The History panel writes the old settings back from this text.
    Mirrored m(MirrorPlane::XZ, true);
    MirrorOp live = *m.op();
    const std::string before = live.serializeParams();
    live.setPlane(MirrorPlane::XY);
    ASSERT_TRUE(live.deserializeParams(before));
    EXPECT_EQ(live.getPlane(), MirrorPlane::XZ);
}
