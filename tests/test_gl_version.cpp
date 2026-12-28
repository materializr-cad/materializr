// A computer whose graphics stop at an old OpenGL is told so.
//
// Windows without a graphics driver offers 1.1. The program went on anyway and
// died of an access violation in the first newer call, and as a windowed program
// it had nowhere to say why: it just did not come up.
#include "core/GlVersion.h"

#include <gtest/gtest.h>

using materializr::glVersionAtLeast;

TEST(GlVersion, WhatRealDriversReport) {
    EXPECT_FALSE(glVersionAtLeast("1.1.0", 3, 3));                       // GDI Generic
    EXPECT_FALSE(glVersionAtLeast("2.1 INTEL-18.8.6", 3, 3));            // macOS, legacy
    EXPECT_FALSE(glVersionAtLeast("3.1.0 - Build 9.17.10.4459", 3, 3));  // Intel HD 2000
    EXPECT_TRUE(glVersionAtLeast("3.3.0 - Build 10.18.10.5161", 3, 3));
    EXPECT_TRUE(glVersionAtLeast("3.3 (Core Profile) Mesa 26.2.0", 3, 3));
    EXPECT_TRUE(glVersionAtLeast("4.1 Metal - 88", 3, 3));
    EXPECT_TRUE(glVersionAtLeast("4.6.0 NVIDIA 551.86", 3, 3));
}

TEST(GlVersion, AnUnknownTextIsNoReasonToRefuse) {
    EXPECT_TRUE(glVersionAtLeast(nullptr, 3, 3));
    EXPECT_TRUE(glVersionAtLeast("", 3, 3));
    EXPECT_TRUE(glVersionAtLeast("OpenGL 4.6", 3, 3));
}

TEST(GlVersion, TheReasonNamesWhatThereIs) {
    const materializr::OpenGlTooOld e("1.1.0 (GDI Generic)");
    EXPECT_EQ(e.offered, "1.1.0 (GDI Generic)");
    EXPECT_NE(std::string(e.what()).find("1.1.0"), std::string::npos);
}
