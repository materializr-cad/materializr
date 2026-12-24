// One memory number pair per platform, taken from the OS so the speed log
// reports what the system actually charges this process. Every failure path
// leaves the value at -1, which the log renders as a missing key instead of a
// misleading zero.

#include "core/ProcessMemory.h"

#include <cstdint>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/task_info.h>
#else
#include <cstdlib>
#include <fstream>
#include <string>
#endif

namespace materializr {

namespace {
// Bytes per megabyte, so each platform converts to the logged unit identically.
constexpr uint64_t MB = 1024ull * 1024ull;
} // namespace

PerfMemory processMemory() {
    PerfMemory mem;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters = {};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
        mem.usedMb = static_cast<int>(counters.WorkingSetSize / MB);
        mem.peakMb = static_cast<int>(counters.PeakWorkingSetSize / MB);
    }
#elif defined(__APPLE__)
    // phys_footprint is what the system charges this process; the ledger peak
    // is its high-water mark, which never drops.
    task_vm_info_data_t info = {};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    const kern_return_t kr =
        task_info(mach_task_self(), TASK_VM_INFO,
                  reinterpret_cast<task_info_t>(&info), &count);
    if (kr == KERN_SUCCESS) {
        mem.usedMb = static_cast<int>(info.phys_footprint / MB);
        // An older system fills a shorter struct and leaves the peak at 0.
        if (info.ledger_phys_footprint_peak > 0)
            mem.peakMb = static_cast<int>(info.ledger_phys_footprint_peak / MB);
    }
#else
    // Linux and Android share the same text file: VmRSS is current resident
    // size and VmHWM its high-water mark, both in kB. A kernel without one of
    // them simply leaves that value at -1.
    std::ifstream in("/proc/self/status");
    std::string line;
    while (std::getline(in, line)) {
        const bool isRss = line.rfind("VmRSS:", 0) == 0;
        const bool isHwm = line.rfind("VmHWM:", 0) == 0;
        if (!isRss && !isHwm) continue;
        const long kb = std::strtol(line.c_str() + 6, nullptr, 10);
        const int mb = static_cast<int>(kb / 1024);   // no kb * 1024: long is 32-bit on some devices
        if (isRss) mem.usedMb = mb; else mem.peakMb = mb;
    }
#endif
    return mem;
}

} // namespace materializr
