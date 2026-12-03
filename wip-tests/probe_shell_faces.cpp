// Which faces of a project's first body can ShellOp open on its own?
// Usage: MZR_PROJ=<file> probe_shell_faces
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/ShellOp.h"
#include <gtest/gtest.h>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <cstdio>
#include <cstdlib>
#include <gp_Vec.hxx>

TEST(ProbeShellFaces, Each) {
    const char* path = std::getenv("MZR_PROJ");
    if (!path) GTEST_SKIP();
    Document doc; materializr::ProjectHistory hist;
    ASSERT_TRUE(materializr::ProjectIO::load(path, doc, &hist).success);
    int id = doc.getAllBodyIds().front();
    TopoDS_Shape body = doc.getBody(id);
    int n = 0;
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next(), ++n) {
        TopoDS_Face f = TopoDS::Face(ex.Current());
        BRepGProp_Face gf(f);
        Standard_Real u0, u1, v0, v1; gf.Bounds(u0, u1, v0, v1);
        gp_Pnt p; gp_Vec nv; gf.Normal((u0 + u1) / 2, (v0 + v1) / 2, p, nv); nv.Normalize();
        Document d2; int b2 = d2.addBody(body, "b");
        ShellOp op; op.setBody(b2); op.setThickness(1.0); op.addFaceToRemove(f);
        bool ok = op.execute(d2);
        GProp_GProps g; BRepGProp::VolumeProperties(d2.getBody(b2), g);
        std::printf("face %d n=(%.2f,%.2f,%.2f) c=(%.1f,%.1f,%.1f): %s vol=%.1f\n", n,
                    nv.X(), nv.Y(), nv.Z(), p.X(), p.Y(), p.Z(), ok ? "OK" : "FAIL", g.Mass());
    }
}
