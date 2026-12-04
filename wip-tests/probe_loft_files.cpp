// Probe: load a tester project, rebuild its guided loft from sketch 1 (base) +
// sketch 2 (rail) with the CURRENT code, print bbox/volume, and the same for the
// bodies stored in the file. MZR_PROBE_FILE=<path>
#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/GuidedLoftOp.h"
#include "modeling/LoftOp.h"
#include "modeling/Sketch.h"
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <Bnd_Box.hxx>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
using namespace materializr;
static void stats(const char* tag, const TopoDS_Shape& s) {
    Bnd_Box bb; BRepBndLib::Add(s, bb);
    double a,b,c,d,e,f; bb.Get(a,b,c,d,e,f);
    GProp_GProps vp; BRepGProp::VolumeProperties(s, vp);
    std::printf("%-28s x[%.2f,%.2f] y[%.2f,%.2f] z[%.2f,%.2f] vol=%.2f\n", tag,a,d,b,e,c,f,vp.Mass());
}
TEST(Probe, LoftFile) {
    const char* p = std::getenv("MZR_PROBE_FILE");
    if (!p) GTEST_SKIP() << "set MZR_PROBE_FILE to a project file to run this probe";
    Document doc;
    auto r = ProjectIO::load(p, doc, nullptr);
    ASSERT_TRUE(r.success) << r.errorMessage;
    for (int id : doc.getAllBodyIds()) { char t[64]; std::snprintf(t,sizeof t,"stored body %d", id); stats(t, doc.getBody(id)); }
    auto base = doc.getSketch(1);
    ASSERT_TRUE(base);
    for (int rid = 2; rid <= 3; ++rid) {
        auto rail = doc.getSketch(rid);
        if (!rail) continue;
        std::vector<TopoDS_Wire> holes; bool closed = false;
        auto w = LoftOp::sectionFromSketch(base.get(), holes, &closed);
        TopoDS_Wire rw = rail->buildOpenWire();
        std::printf("sketch %d: base closed=%d rail null=%d\n", rid, (int)closed, (int)rw.IsNull());
        if (rw.IsNull() || !closed) continue;
        Document d2; History h2;
        d2.addSketch(base); d2.addSketch(rail);
        auto op = std::make_unique<GuidedLoftOp>();
        op->setBase(w, base->getPlane()); op->setBaseSketch(1);
        op->addRail(rw, rid);
        bool ok = h2.pushOperation(std::move(op), d2);
        std::printf("rail sketch %d: push ok=%d bodies=%zu\n", rid, (int)ok, d2.getAllBodyIds().size());
        for (int id : d2.getAllBodyIds()) stats("rebuilt", d2.getBody(id));
    }
}
