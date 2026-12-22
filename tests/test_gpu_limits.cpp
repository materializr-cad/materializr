// #123: Intel Arc draws the grid as static above 2x multisampling.
#include "viewport/GpuLimits.h"

#include <gtest/gtest.h>

using materializr::usableSamples;

TEST(GpuLimits, IntelArcStopsAtTwo) {
    const char* arc = "Intel(R) Arc(TM) B580 Graphics";
    EXPECT_EQ(usableSamples(0, arc), 0);
    EXPECT_EQ(usableSamples(2, arc), 2);
    EXPECT_EQ(usableSamples(4, arc), 2);
    EXPECT_EQ(usableSamples(8, arc), 2);
}

TEST(GpuLimits, OthersKeepWhatWasAsked) {
    for (const char* r : {"NVIDIA GeForce RTX 3090/PCIe/SSE2", "Intel(R) HD Graphics 4600",
                          "Mali-G715", "AMD Radeon RX 6700 XT (radeonsi)"})
        EXPECT_EQ(usableSamples(8, r), 8) << r;
    EXPECT_EQ(usableSamples(4, nullptr), 4);
}
