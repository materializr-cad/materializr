#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "core/ModelDiagnostics.h"
#include "core/MeshParams.h"

#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>

#include <string>

using namespace materializr;

TEST(ModelDiagnostics, ReportsNumbersAndNoNames) {
    Document doc;
    BRepPrimAPI_MakeBox box(20.0, 10.0, 5.0);
    TopoDS_Shape s = box.Shape();
    BRepMesh_IncrementalMesh(s, meshParams(0.1, 0.5, false));   // the viewport's meshing
    doc.addBody(s, "My Secret Part Name");
    BRepPrimAPI_MakeCylinder cyl(3.0, 8.0);
    doc.addBody(cyl.Shape(), "Another Private Name");           // never meshed

    History h;
    const std::string d = modelDiagnostics(doc, &h, "1.7.7", true);

    EXPECT_NE(d.find("project saved by: 1.7.7"), std::string::npos) << d;
    EXPECT_NE(d.find("replayed from sketches on open: yes"), std::string::npos) << d;
    EXPECT_NE(d.find("bodies: 2"), std::string::npos) << d;
    EXPECT_NE(d.find("faces=6 [plane:6]"), std::string::npos) << d;       // the box
    EXPECT_NE(d.find("size=20 x 10 x 5"), std::string::npos) << d;
    EXPECT_NE(d.find("valid=1"), std::string::npos) << d;
    EXPECT_NE(d.find("planarFacesOffPlane=0"), std::string::npos) << d;
    EXPECT_NE(d.find("flatFacesWithTiltedTriangles=0"), std::string::npos) << d;
    EXPECT_NE(d.find("unmeshedFaces=3"), std::string::npos) << "the cylinder was never meshed:\n" << d;

    EXPECT_EQ(d.find("Secret"), std::string::npos) << "body names must never be logged";
    EXPECT_EQ(d.find("Private"), std::string::npos);
}

TEST(ModelDiagnostics, EmptyDocumentAndNewProject) {
    Document doc;
    const std::string d = modelDiagnostics(doc, nullptr, "", false);
    EXPECT_NE(d.find("(not opened from a file this session)"), std::string::npos) << d;
    EXPECT_NE(d.find("bodies: 0"), std::string::npos) << d;
    EXPECT_EQ(d.find("replayed from sketches"), std::string::npos) << d;
}
