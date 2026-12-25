// A body id that a step of the history still uses must not be given to a new
// body after the project is reopened. The tool of a boolean is the usual case:
// it is not in the document any more, but undo brings it back under its old id.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/BooleanOp.h"
#include "modeling/CopyOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"
#include "test_tmp_path.h"

#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <GProp_GProps.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

using namespace materializr;

namespace {

const glm::vec3 kRed(1.0f, 0.0f, 0.0f);

double volumeOf(const Document& doc, int id) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(doc.getBody(id), g);
    return g.Mass();
}

std::vector<double> volumes(const Document& doc) {
    std::vector<double> v;
    for (int id : doc.getAllBodyIds()) v.push_back(std::round(volumeOf(doc, id)));
    std::sort(v.begin(), v.end());
    return v;
}

void addSquare(Sketch& sk, float x, float y, float w) {
    const int p[4] = {sk.addPoint({x, y}), sk.addPoint({x + w, y}),
                      sk.addPoint({x + w, y + w}), sk.addPoint({x, y + w})};
    for (int i = 0; i < 4; ++i) sk.addLine(p[i], p[(i + 1) % 4]);
}

// Extrude a w x w square at (x, y) into a new body; returns the body id.
int addExtrude(Document& doc, History& hist, float x, float y, float w, double height) {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    addSquare(*sk, x, y, w);
    const int sid = doc.addSketch(sk);
    auto ext = std::make_unique<ExtrudeOp>();
    ext->setSketchSource(sid);
    ext->setDistance(height);
    if (!ext->rebuildProfileFromSketch(doc)) return -1;
    if (!hist.pushOperation(std::move(ext), doc)) return -1;
    return doc.getAllBodyIds().back();
}

bool addSubtract(Document& doc, History& hist, int target, int tool) {
    auto cut = std::make_unique<BooleanOp>();
    cut->setTargetBodyId(target);
    cut->setToolBodyId(tool);
    cut->setMode(BooleanMode::Subtract);
    return hist.pushOperation(std::move(cut), doc);
}

// Save through the real ProjectIO and open again, with every step editable.
// Short form of the walk in test_full_replay.cpp (Application's save and load).
bool reopen(Document& doc, History& hist, Document& doc2, History& hist2) {
    ProjectHistory h;
    h.present = true;
    std::map<int, TopoDS_Shape> cur;
    for (int id : doc.getAllBodyIds()) cur[id] = doc.getBody(id);
    h.steps.resize(hist.currentStep() + 1);
    for (int i = hist.currentStep(); i >= 0; --i) {
        const Operation* op = hist.getStep(i);
        ProjectHistoryStep& st = h.steps[i];
        st.typeId = op->typeId();
        st.name = op->name();
        st.description = op->description();
        st.params = op->serializeForSave();
        st.enabled = op->isEnabled();
        if (!st.enabled) continue;
        const OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) {
            st.changed.push_back({id, cur[id]});
            cur[id] = before;
        }
        for (int id : d.created) {
            st.changed.push_back({id, cur[id]});
            cur.erase(id);
        }
        for (const auto& [id, before] : d.deletedBefore) {
            st.deleted.push_back(id);
            cur[id] = before;
        }
    }
    for (const auto& [id, shape] : cur) h.initialState.push_back({id, shape});

    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    const std::string path =
        mzrtest::tmpPath(std::string("mzr_ids_") + info->name() + ".materializr");
    ProjectHistory in;
    const bool ok = ProjectIO::save(path, doc, &h).success &&
                    ProjectIO::load(path, doc2, &in).success;
    std::remove(path.c_str());
    if (!ok) return false;

    std::map<int, TopoDS_Shape> run;
    for (const auto& [id, shape] : in.initialState) run[id] = shape;
    for (const auto& st : in.steps) {
        Operation::ReloadState rs;
        for (const auto& [id, shape] : st.changed) {
            if (run.count(id)) {
                rs.modifiedBefore.push_back({id, run[id]});
                rs.modifiedAfter.push_back({id, shape});
            } else {
                rs.created.push_back(id);
                rs.createdAfter.push_back({id, shape});
            }
        }
        for (int id : st.deleted) rs.deletedBefore.push_back({id, run[id]});
        for (const auto& [id, shape] : st.changed) run[id] = shape;
        for (int id : st.deleted) run.erase(id);
        auto op = OperationFactory::create(st.typeId);
        if (!op || !op->deserializeParams(st.params)) return false;
        // The app asks a step that is off too.
        if (!op->rehydrateFromReload(rs, doc2) && st.enabled) return false;
        op->setEnabled(st.enabled);
        hist2.pushExecuted(std::move(op));
    }
    return true;
}

// A 20 mm block with a 5 x 5 x 30 cutter taken out of it. Three steps.
void buildCutBlock(Document& doc, History& hist, int& block, int& cutter) {
    block = addExtrude(doc, hist, 0, 0, 20, 20);
    cutter = addExtrude(doc, hist, 5, 5, 5, 30);
    ASSERT_GE(block, 0);
    ASSERT_GE(cutter, 0);
    ASSERT_TRUE(addSubtract(doc, hist, block, cutter));
}

} // namespace

TEST(BodyIdsAfterReopen, NewBodyDoesNotTakeTheIdOfAConsumedTool) {
    Document doc, doc2;
    History hist, hist2;
    int block = -1, cutter = -1;
    buildCutBlock(doc, hist, block, cutter);
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));

    const int lid = addExtrude(doc2, hist2, 50, 0, 10, 10);
    ASSERT_GE(lid, 0);
    EXPECT_NE(lid, cutter);
}

TEST(BodyIdsAfterReopen, UndoBringsTheToolBackWithoutTheColourOfTheNewBody) {
    Document doc, doc2;
    History hist, hist2;
    int block = -1, cutter = -1;
    buildCutBlock(doc, hist, block, cutter);
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));

    const int lid = addExtrude(doc2, hist2, 50, 0, 10, 10);
    ASSERT_GE(lid, 0);
    doc2.setBodyColor(lid, kRed);
    ASSERT_TRUE(hist2.undo(doc2));
    ASSERT_TRUE(hist2.undo(doc2));
    ASSERT_NEAR(volumeOf(doc2, cutter), 750.0, 1.0);
    EXPECT_NE(doc2.getBodyColor(cutter), kRed);
}

// With the boolean off, the tool stays. A new body with the same id replaced it.
TEST(BodyIdsAfterReopen, SwitchingTheBooleanOffKeepsToolAndNewBody) {
    Document doc, doc2;
    History hist, hist2;
    int block = -1, cutter = -1;
    buildCutBlock(doc, hist, block, cutter);
    ASSERT_TRUE(reopen(doc, hist, doc2, hist2));

    ASSERT_GE(addExtrude(doc2, hist2, 50, 0, 10, 10), 0);
    ASSERT_TRUE(hist2.setStepEnabled(2, false, doc2));
    EXPECT_EQ(volumes(doc2), (std::vector<double>{750, 1000, 8000}));
}

// A step that is off changes no body, so the history section of the file does
// not name its body. Switched on again, the step takes its body back.
void copyIsOffThenOnAfterReopen(bool lowCounter) {
    Document doc, low, doc2;
    History hist, hist2;
    const int block = addExtrude(doc, hist, 0, 0, 20, 20);
    ASSERT_GE(block, 0);
    auto copy = std::make_unique<CopyOp>();
    copy->setSourceBodyId(block);
    copy->setOffset(50, 0, 0);
    ASSERT_TRUE(hist.pushOperation(std::move(copy), doc));
    ASSERT_TRUE(hist.setStepEnabled(1, false, doc));
    ASSERT_EQ(volumes(doc), (std::vector<double>{8000}));
    low.putBody(block, doc.getBody(block), "Block");
    for (int id : doc.getAllSketchIds()) low.putSketch(id, doc.getSketch(id), "S");
    ASSERT_TRUE(reopen(lowCounter ? low : doc, hist, doc2, hist2));

    ASSERT_GE(addExtrude(doc2, hist2, 0, 50, 10, 10), 0);
    ASSERT_TRUE(hist2.setStepEnabled(1, true, doc2));
    EXPECT_EQ(volumes(doc2), (std::vector<double>{1000, 8000, 8000}));
}

TEST(BodyIdsAfterReopen, SwitchingACopyOnKeepsTheNewBody) {
    copyIsOffThenOnAfterReopen(false);
}

TEST(BodyIdsAfterReopen, SwitchingACopyOnKeepsTheNewBodyInAFileWithALowCounter) {
    copyIsOffThenOnAfterReopen(true);
}

// Files from before the saved counter: the ids in the history are enough. Saved
// here from a document whose own counter is too low, as after an older reopen.
TEST(BodyIdsAfterReopen, IdsInTheHistoryAreTakenInAFileWithALowCounter) {
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(5, 5, 5).Shape();
    Document doc, doc2;
    doc.putBody(1, box, "Block");
    ProjectHistory h, in;
    h.present = true;
    h.initialState = {{1, box}, {4, box}};
    ProjectHistoryStep made, gone;
    made.typeId = "extrude";
    made.changed = {{7, box}};
    gone.typeId = "delete";
    gone.deleted = {4, 7};
    h.steps = {made, gone};
    const std::string path = mzrtest::tmpPath("mzr_ids_low_counter.materializr");
    ASSERT_TRUE(ProjectIO::save(path, doc, &h).success);
    ASSERT_TRUE(ProjectIO::load(path, doc2, &in).success);
    std::remove(path.c_str());
    EXPECT_EQ(doc2.addBody(box, "New"), 8);
}

// Each way a step writes body ids into its params. The step is off, so the ids
// are nowhere else in the file. The highest is 7.
struct HeldId {
    const char* label;
    const char* type;
    const char* params;
    bool roundTrip;   // false: the step cannot be read back without its shape
};

void PrintTo(const HeldId& h, std::ostream* os) { *os << h.type; }

class BodyIdsInParams : public ::testing::TestWithParam<HeldId> {};

TEST_P(BodyIdsInParams, AreTakenInAFileWithALowCounter) {
    std::string params = GetParam().params;
    if (GetParam().roundTrip) {   // use what the step really writes
        auto op = OperationFactory::create(GetParam().type);
        ASSERT_TRUE(op && op->deserializeParams(params));
        params = op->serializeParams();
    }
    ASSERT_NE(params.find('7'), std::string::npos) << params;

    const TopoDS_Shape box = BRepPrimAPI_MakeBox(5, 5, 5).Shape();
    Document doc, doc2;
    doc.putBody(1, box, "Block");
    ProjectHistory h, in;
    h.present = true;
    h.initialState = {{1, box}};
    ProjectHistoryStep st;
    st.typeId = GetParam().type;
    st.enabled = false;
    st.params = params;
    h.steps = {st};
    const std::string path =
        mzrtest::tmpPath(std::string("mzr_ids_") + GetParam().label + ".materializr");
    ASSERT_TRUE(ProjectIO::save(path, doc, &h).success);
    ASSERT_TRUE(ProjectIO::load(path, doc2, &in).success);
    std::remove(path.c_str());
    EXPECT_EQ(doc2.addBody(box, "New"), 8) << params;
}

INSTANTIATE_TEST_SUITE_P(Steps, BodyIdsInParams, ::testing::Values(
    HeldId{"boolean_target", "boolean", "target=7;tool=2;mode=1", true},
    HeldId{"boolean_tool", "boolean", "target=1;tool=7;mode=1", true},
    HeldId{"delete", "delete", "body=7", true},
    HeldId{"copy_source", "copy", "src=7;created=2;dx=1;dy=0;dz=0", true},
    HeldId{"copy", "copy", "src=1;created=7;dx=1;dy=0;dz=0", true},
    HeldId{"mirror", "mirror",
           "body=1;mirrored=7;keep=1;ox=0;oy=0;oz=0;nx=1;ny=0;nz=0;xx=0;xy=1;xz=0", true},
    HeldId{"split", "split_body",
           "body=1;second=7;ox=0;oy=0;oz=0;nx=1;ny=0;nz=0;xx=0;xy=1;xz=0", true},
    HeldId{"separate", "separate_body", "body=1;new=3,7,4", true},
    HeldId{"sew", "sew", "n=3;ids=1,7,2;solid=1;free=0", true},
    HeldId{"pattern", "pattern", "body=1;type=0;count=2;sx=9;extra=7,2", true},
    HeldId{"batch_move", "batchtransform", "bodies=1,7;g=1,0,0,5,0,1,0,0,0,0,1,0", true},
    HeldId{"pushpull_host", "pushpull", "dist=5;sym=0;cut=0;count=1;s0=1;r0=0;b0=7", true},
    HeldId{"extrude_target", "extrude", "sketch=1;dist=5;mode=1;target=7", true},
    HeldId{"revolve_target", "revolve", "sketch=1;angle=90;mode=1;target=7", true},
    HeldId{"pushpull_made", "pushpull", "dist=5;sym=0;cut=0;count=1;s0=1;r0=0;b0=-1;o0=7", false},
    HeldId{"sweep", "sweep", "created=7;perp=0", false},
    HeldId{"loft", "loft", "solid=1;ruled=0;created=7;np=0", false},
    HeldId{"guided_loft", "guided_loft", "solid=1;created=7", false},
    HeldId{"patch", "patch", "cont=0;created=7", false},
    HeldId{"boundary_fill", "boundary_fill", "created=7;np=0", false}),
    [](const auto& info) { return std::string(info.param.label); });

// Ids stay small and in order when nothing else holds them.
TEST(BodyIdsAfterReopen, NewProjectStillStartsAtOne) {
    Document doc;
    ASSERT_GE(addExtrude(doc, *std::make_unique<History>(), 0, 0, 5, 5), 0);
    doc.clear();
    EXPECT_EQ(doc.addBody(BRepPrimAPI_MakeBox(5, 5, 5).Shape(), "First"), 1);
}

// Opening and saving again and again must not use ids up.
TEST(BodyIdsAfterReopen, SaveAndOpenDoesNotSkipIds) {
    const std::string path = mzrtest::tmpPath("mzr_ids_round_trip.materializr");
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(5, 5, 5).Shape();
    auto doc = std::make_unique<Document>();
    doc->addBody(box, "A");
    for (int i = 0; i < 3; ++i) {
        auto next = std::make_unique<Document>();
        ASSERT_TRUE(ProjectIO::save(path, *doc).success);
        ASSERT_TRUE(ProjectIO::load(path, *next).success);
        doc = std::move(next);
    }
    std::remove(path.c_str());
    EXPECT_EQ(doc->addBody(box, "B"), 2);
}

// The number comes from a file, so it can be anything.
TEST(BodyIdsAfterReopen, ADamagedCounterIsIgnored) {
    const std::string path = mzrtest::tmpPath("mzr_ids_damaged.materializr");
    for (const char* n : {"2147483647", "2147483646", "99999999999", "-5", "x", ""}) {
        std::ofstream(path, std::ios::binary)
            << "MATERIALIZR_PROJECT v3\nBODY_COUNT 0\nBODYID_NEXT " << n << "\nEND\n";
        Document doc;
        ASSERT_TRUE(ProjectIO::load(path, doc).success);
        EXPECT_EQ(doc.addBody(BRepPrimAPI_MakeBox(5, 5, 5).Shape(), "A"), 1) << n;
    }
    std::remove(path.c_str());
}
