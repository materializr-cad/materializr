// The axes the app shows are the ones exported files hold: right-handed, Z up.
#include "app/UserAxes.h"

#include <gtest/gtest.h>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include <cmath>

using namespace materializr;

TEST(UserAxes, FrameIsRightHandedWithZUp) {
    const glm::vec3 x = userAxisToWorldVec(0), y = userAxisToWorldVec(1), z = userAxisToWorldVec(2);
    EXPECT_NEAR(glm::length(glm::cross(x, y) - z), 0.0f, 1e-6f) << "X x Y must be Z";
    EXPECT_EQ(z, glm::vec3(0, 1, 0)) << "Z is up";
    EXPECT_EQ(y, glm::vec3(0, 0, -1)) << "+Y goes away from the viewer in the Front view";
    for (int i = 0; i < 3; ++i)
        EXPECT_NEAR(userAxisToWorldVec(i)[userAxisToWorldIdx(i)], userAxisSign(i), 1e-6f) << i;
}

// The same rotation StlExport / StepIO / ObjExport apply: +90 degrees about X.
TEST(UserAxes, MatchesWhatExportWrites) {
    gp_Trsf yUpToZUp;
    yUpToZUp.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), std::acos(-1.0) * 0.5);
    const glm::vec3 w(1.0f, 2.0f, 3.0f);
    const gp_Pnt file = gp_Pnt(w.x, w.y, w.z).Transformed(yUpToZUp);
    const glm::vec3 shown = worldToUser(w);
    EXPECT_NEAR(shown.x, file.X(), 1e-5);
    EXPECT_NEAR(shown.y, file.Y(), 1e-5);
    EXPECT_NEAR(shown.z, file.Z(), 1e-5);
    EXPECT_EQ(userToWorld(shown), w);
}
