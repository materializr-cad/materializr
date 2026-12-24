// Tests for the process memory reader behind the speed log's snapshots. A
// live process cannot be compared to fixed numbers, so the checks are the
// invariants every platform must hold: real use is positive, peak never
// falls below current use, and repeated calls keep working.
#include "core/ProcessMemory.h"

#include <gtest/gtest.h>

using materializr::PerfMemory;
using materializr::processMemory;

TEST(ProcessMemory, ReportsLiveUseAndPeak) {
    const PerfMemory mem = processMemory();
    EXPECT_GT(mem.usedMb, 0);
    EXPECT_GT(mem.peakMb, 0);
    // Peak covers every page ever touched, so it can only trail current use
    // by the MB rounding of a freshly started process.
    EXPECT_GE(mem.peakMb, mem.usedMb - 1);
}

TEST(ProcessMemory, IsRepeatable) {
    const PerfMemory first = processMemory();
    const PerfMemory second = processMemory();
    EXPECT_EQ(first.usedMb > 0, second.usedMb > 0);
    EXPECT_EQ(first.peakMb, second.peakMb);
}