#pragma once
// The speed log reports memory use with every line, so it needs one number
// pair per platform, read from the OS itself rather than estimated. Pure
// declaration: the implementation picks the system call by platform, and
// anything it cannot read comes back as -1 so the log leaves the key out.

#include "core/PerfLog.h"

namespace materializr {

/// Current and peak resident memory of this process, in MB (-1 if unknown).
PerfMemory processMemory();

} // namespace materializr
