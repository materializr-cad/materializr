// A reopened project must not hand out face ids that its saved steps already use.
//
// A fillet finds its edge again by the ids of the two faces beside it. The next free id
// is only written to a file when a body still carries face ids at save time, and the last
// step can drop them (a thread does). Such a project reopened with the counter back at 1,
// so a rebuilt face could get the id of a saved blend, and the second Apply of the same
// thickness edit moved the fillet at the foot of a boss to the rim of the plate.

#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/ChamferOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/Sketch.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>
#include "test_tmp_path.h"

using namespace materializr;

namespace {

constexpr double kThick = 8.0, kThicker = 10.0, kThickest = 12.0, kBossR = 6.0;

struct Project { Document doc; History hist; };

int faceCount(const TopoDS_Shape& s) {
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_FACE, m);
    return m.Extent();
}
double volume(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

std::vector<TopoDS_Edge> edgesWhere(const TopoDS_Shape& s,
                                    const std::function<bool(const BRepAdaptor_Curve&)>& want) {
    std::vector<TopoDS_Edge> out;
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i)
        if (want(BRepAdaptor_Curve(TopoDS::Edge(m(i))))) out.push_back(TopoDS::Edge(m(i)));
    return out;
}

std::shared_ptr<Sketch> xySketch() {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    return sk;
}

enum class Foot { Fillet, Chamfer, TwoDistanceChamfer };
// Square: a square boss on a plate with sharp corners, so no earlier blend holds ids.
enum class Boss { Round, Square };

// Plate with a row of holes, its four corners rounded, a boss on top, and a fillet or a
// chamfer at the foot of the boss. The number of holes moves the ids, so a run over several counts does
// not depend on one lucky or unlucky number.
void build(Project& p, int holes, double thickness, Foot kind, Boss shape) {
    auto plate = xySketch();
    plate->addRectangle({-60, -20}, {60, 20});
    for (int i = 0; i < holes; ++i) plate->addCircle(plate->addPoint({-54.0f + 5.0f * i, -14.0f}), 1.5f);
    const int plateId = p.doc.addSketch(plate, "Plate");
    auto ext = std::make_unique<ExtrudeOp>();
    ext->setSketchSource(plateId);
    ext->setDistance(thickness);
    // The region with the holes in it, not the discs inside the holes.
    double best = 0;
    TopoDS_Face face;
    for (const auto& r : plate->buildRegions()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(r.face, g);
        if (g.Mass() > best) { best = g.Mass(); face = r.face; }
    }
    ext->setProfile(face);
    ASSERT_TRUE(p.hist.pushOperation(std::move(ext), p.doc));
    const int body = p.doc.getAllBodyIds().front();

    if (shape == Boss::Round) {
        auto corners = std::make_unique<FilletOp>();
        corners->setBody(body);
        corners->setRadius(4.0);
        corners->setEdges(edgesWhere(p.doc.getBody(body), [](const BRepAdaptor_Curve& c) {
            return c.GetType() == GeomAbs_Line && std::abs(c.Line().Direction().Z()) > 0.99;
        }));
        ASSERT_TRUE(p.hist.pushOperation(std::move(corners), p.doc));
    }

    auto boss = xySketch();
    if (shape == Boss::Round) boss->addCircle(boss->addPoint({20, 6}), static_cast<float>(kBossR));
    else boss->addRectangle({14, 0}, {26, 12});
    const int bossId = p.doc.addSketch(boss, "Boss");
    auto join = std::make_unique<ExtrudeOp>();
    join->setSketchSource(bossId);
    join->setDistance(25.0);
    join->setMode(ExtrudeMode::Union);
    join->setTargetBody(body);
    ASSERT_TRUE(join->rebuildProfileFromSketch(p.doc));
    ASSERT_TRUE(p.hist.pushOperation(std::move(join), p.doc));

    const auto rim = edgesWhere(p.doc.getBody(body), [&](const BRepAdaptor_Curve& c) {
        if (shape == Boss::Round)
            return c.GetType() == GeomAbs_Circle && std::abs(c.Circle().Radius() - kBossR) < 1e-6 &&
                   std::abs(c.Circle().Location().Z() - thickness) < 1e-6;
        const gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
        const auto onFoot = [&](const gp_Pnt& q) {
            return std::abs(q.Z() - thickness) < 1e-6 && std::abs(q.X() - 20) < 6.001 && std::abs(q.Y() - 6) < 6.001;
        };
        return c.GetType() == GeomAbs_Line && onFoot(a) && onFoot(b);
    });
    ASSERT_EQ(rim.size(), shape == Boss::Round ? 1u : 4u);
    if (kind == Foot::Fillet) {
        auto foot = std::make_unique<FilletOp>();
        foot->setBody(body);
        foot->setRadius(1.5);
        foot->setEdges(rim);
        ASSERT_TRUE(p.hist.pushOperation(std::move(foot), p.doc));
    } else {
        auto foot = std::make_unique<ChamferOp>();
        foot->setBody(body);
        foot->setDistance(1.5);
        // Which face gets which distance is saved by face id too (refid).
        if (kind == Foot::TwoDistanceChamfer) foot->setDistance2(2.5);
        foot->setEdges(rim);
        ASSERT_TRUE(p.hist.pushOperation(std::move(foot), p.doc));
    }
}

ProjectHistory capture(Project& p) {
    ProjectHistory h;
    h.present = true;
    std::map<int, TopoDS_Shape> cur;
    for (int id : p.doc.getAllBodyIds()) cur[id] = p.doc.getBody(id);
    h.steps.resize(p.hist.stepCount());
    for (int i = p.hist.stepCount() - 1; i >= 0; --i) {
        const Operation* op = p.hist.getStep(i);
        h.steps[i].typeId = op->typeId();
        h.steps[i].name = op->name();
        h.steps[i].params = op->serializeParams();
        const OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) {
            h.steps[i].changed.push_back({id, cur[id]});
            cur[id] = before;
        }
        for (int id : d.created) {
            h.steps[i].changed.push_back({id, cur[id]});
            cur.erase(id);
        }
    }
    return h;
}

// Open a file the way Application::rebuildHistoryFromProject does.
void open(const std::string& path, Project& p) {
    ProjectHistory file;
    ASSERT_TRUE(ProjectIO::load(path, p.doc, &file).success);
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
        ASSERT_TRUE(op && op->deserializeParams(st.params) && op->rehydrateFromReload(rs, p.doc))
            << st.name << " reloaded frozen";
        p.hist.pushExecuted(std::move(op), p.doc);
    }
}

// Save and open again. The body's face ids are dropped first, as after a thread.
void reopen(Project& from, Project& to) {
    const ProjectHistory h = capture(from);
    for (int id : from.doc.getAllBodyIds()) from.doc.setBodyFaceIds(id, {});
    const std::string path = mzrtest::tmpPath("face_ids_after_reload.mzr");
    ASSERT_TRUE(ProjectIO::save(path, from.doc, &h).success);
    open(path, to);
    std::remove(path.c_str());
}

// What Apply Changes in the History panel does. Return in the field applies too, so
// "10, Return, Apply Changes" is this twice.
bool applyThickness(Project& p, double t) {
    dynamic_cast<ExtrudeOp&>(*const_cast<Operation*>(p.hist.getStep(0))).setDistance(t);
    return p.hist.editStep(0, p.doc, /*transactional=*/true);
}

const TopoDS_Shape& onlyBody(Project& p) { return p.doc.getBody(p.doc.getAllBodyIds().front()); }

} // namespace

class FaceIdsAfterReload : public ::testing::TestWithParam<std::tuple<int, Foot, Boss>> {
protected:
    void make(Project& p, double thickness) {
        build(p, std::get<0>(GetParam()), thickness, std::get<1>(GetParam()),
              std::get<2>(GetParam()));
    }
};

TEST_P(FaceIdsAfterReload, ApplyingTheSameThicknessTwiceKeepsTheFoot) {
    Project want, made, p;
    make(want, kThicker);
    make(made, kThick);
    if (HasFatalFailure()) return;
    reopen(made, p);
    if (HasFatalFailure()) return;
    for (int i = 1; i <= 2; ++i) {
        ASSERT_TRUE(applyThickness(p, kThicker)) << "apply " << i;
        EXPECT_EQ(faceCount(onlyBody(p)), faceCount(onlyBody(want))) << "apply " << i;
        EXPECT_NEAR(volume(onlyBody(p)), volume(onlyBody(want)), 1e-3) << "apply " << i;
    }
}

// Edited once, saved, opened again, then the same value and a new one applied.
TEST_P(FaceIdsAfterReload, EditSaveReopenEditKeepsTheFoot) {
    Project made, p;
    make(made, kThick);
    if (HasFatalFailure()) return;
    reopen(made, p);
    if (HasFatalFailure()) return;
    ASSERT_TRUE(applyThickness(p, kThicker));
    for (double next : {kThicker, kThickest}) {
        Project want, again;
        make(want, next);
        if (HasFatalFailure()) return;
        reopen(p, again);
        if (HasFatalFailure()) return;
        ASSERT_TRUE(applyThickness(again, next)) << next << " mm";
        EXPECT_EQ(faceCount(onlyBody(again)), faceCount(onlyBody(want))) << next << " mm";
        EXPECT_NEAR(volume(onlyBody(again)), volume(onlyBody(want)), 1e-3) << next << " mm";
    }
}

INSTANTIATE_TEST_SUITE_P(Holes, FaceIdsAfterReload,
                         ::testing::Combine(::testing::Values(0, 5, 16),
                                            ::testing::Values(Foot::Fillet, Foot::Chamfer,
                                                              Foot::TwoDistanceChamfer),
                                            ::testing::Values(Boss::Round, Boss::Square)));

// The project of the report, a sample of docs/speed-test.md.
TEST(FaceIdsAfterReloadSample, SpeedSmallKeepsItsShape) {
    Project p;
    open(std::string(MZR_TEST_DATA_DIR) + "/speed/speed-small.mzr", p);
    if (HasFatalFailure()) return;
    ASSERT_TRUE(applyThickness(p, kThicker));
    EXPECT_EQ(faceCount(onlyBody(p)), 83);
    const double first = volume(onlyBody(p));
    ASSERT_TRUE(applyThickness(p, kThicker));
    EXPECT_EQ(faceCount(onlyBody(p)), 83);
    EXPECT_NEAR(volume(onlyBody(p)), first, 1e-3);
}

// Every id a saved step holds is taken, whichever key it stands in, and also when the step
// itself cannot be rebuilt (the empty reload state here).
TEST(FaceIdsAfterReloadCounter, ReloadedStepsReserveTheirIds) {
    const std::string mint = ";mint=3,90;msig=0:1,0:2";
    for (const char* type : {"fillet", "chamfer"}) {
        std::vector<std::string> blobs = {";genids=4,90", ";edgefaces=90:2", ";edgefaces=2:90", mint};
        if (std::string(type) == "chamfer") blobs.push_back(";refid=90");
        for (const auto& ids : blobs) {
            Document doc;
            auto op = OperationFactory::create(type);
            ASSERT_TRUE(op && op->deserializeParams("body=1" + ids));
            op->rehydrateFromReload({}, doc);
            EXPECT_EQ(doc.faceIdCounter(), 91) << type << ids;
        }
    }
    // Only ever up.
    Document doc;
    doc.setFaceIdCounter(200);
    auto op = OperationFactory::create("fillet");
    ASSERT_TRUE(op->deserializeParams("body=1;genids=90"));
    op->rehydrateFromReload({}, doc);
    EXPECT_EQ(doc.faceIdCounter(), 200);
}
