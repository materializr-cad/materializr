---
name: fix-a-bug
description: Diagnose and fix a bug in Materializr — geometry/modeling defects, UI and rendering glitches, crashes. Use whenever something behaves wrong and needs to be traced to a cause and repaired, rather than a new capability being added.
user-invocable: true
---

# Fixing a bug in Materializr

## First: which half of the codebase is it in?

This determines everything about how you verify the fix.

**Testable half** — `src/core/`, `src/modeling/`, `src/io/`, `src/i18n.cpp`.
These are compiled into the `materializr_core` static library that the test
suite links against (`tests/CMakeLists.txt`). A bug here can and should be
pinned with a failing unit test before you touch anything.

**Not testable half** — `src/ui/`, `src/app/`, `src/viewport/`. These are NOT
in `materializr_core`. There is no way to unit-test them; you verify by
building and running the app and looking at it. Do not waste turns trying to
write a test for a panel-layout or picking bug.

If you're unsure which half a symptom lives in, that's the first thing to find
out — search for the behavior before theorizing about the cause.

## Reproduce before you diagnose

Do not start editing from a description alone. Establish what actually happens:

- Geometry/modeling bug → write a small test that performs the operation and
  asserts the wrong result. Now you have a red test.
- UI/visual bug → build and run, and say what you expect to see versus what
  appears. Ask the user for a screenshot or exact steps if the repro is unclear.
- Crash → get the actual message. Many OCCT failures surface as
  `Standard_Failure`; see the signals note below before assuming a logic error.

## Build and run

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/materializr
```

`build/` already exists — rebuilds are incremental. Only reconfigure if you
changed CMake files. A full rebuild of this project is slow; don't trigger one
casually.

## Tests

95 files live in `tests/`, split by intent:

- `test_*.cpp` — unit tests asserting specific behavior
- `probe_*.cpp` — coverage probes and fuzzers (`probe_validity_fuzz`,
  `probe_fillet_repair`, …)

Each test is its own executable. To add one, follow the existing pattern in
`tests/CMakeLists.txt` exactly:

```cmake
add_executable(test_my_thing test_my_thing.cpp)
target_link_libraries(test_my_thing PRIVATE materializr_core gtest gtest_main)
```

If the bug is in a source file not yet listed in the `materializr_core`
`add_library(...)` block, add it there — otherwise your test won't link.

Run them:

```sh
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure -R my_thing
```

Run the targeted test first (`-R`), and the full suite only once the fix looks
right. The whole suite is not fast.

## Two traps specific to this codebase

**OCCT signal conversion.** `CMakeLists.txt` (~lines 507–530) configures
`OCC_CONVERT_SIGNALS`, which is what turns `OCC_CATCH_SIGNALS` into a real
handler that converts a signal into a catchable `Standard_Failure`. A Release
AppImage once shipped with this OFF, which changed crash behavior versus a
local build. If a crash reproduces in a packaged build but not locally (or the
reverse), read that block before hunting further.

**OpenCASCADE is pinned to 7.9.3 on purpose.** 8.0.0 hangs long-rod thread
generation. Never "fix" a geometry bug by bumping the kernel.

## Finish the job

- A fix without a regression test, for anything in the testable half, is not
  finished.
- Match the surrounding style. This codebase has a consistent house idiom.
- Don't reformat, rename, or tidy code adjacent to the fix.
- If the root cause is somewhere you were not asked to touch, say so and ask
  before making a wide change.
