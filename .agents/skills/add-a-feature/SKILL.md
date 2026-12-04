---
name: add-a-feature
description: Add a new capability to Materializr - a modeling operation, a UI panel, a tool, an import/export format, or a new language. Use when building something that does not exist yet, as opposed to repairing existing behavior.
user-invocable: true
---

# Adding a feature to Materializr

## The rule that matters most: find the whole edit set first

A feature here is almost never one file. It typically spans:

1. the **implementation** (`src/modeling/`, `src/core/`, `src/io/`)
2. its **header** declaring the public surface
3. a **registration** point where the app learns it exists
4. a **UI hook** - menu entry, toolbar button, or shortcut
5. a **panel or settings** entry that configures it
6. a **test**, if it lands in the testable half
7. **`tr()` wrapping** on every user-facing string

Editing one or two of those and stopping leaves the build broken or the feature
unreachable. **Before writing any code, find an existing feature that is shaped
like the one you're adding and trace every file it touches.** That trace is your
edit set. Read all of it before editing any of it.

Good analogues to trace: an existing modeling op (`ExtrudeOp`, `FilletOp`,
`ChamferOp`, `BooleanOp` in `src/modeling/`), or an existing panel
(`PropertiesPanel`, `MaterialPanel`, `SectionPanel` in `src/ui/`).

## Where things go

| Adding… | Lives in |
|---|---|
| a modeling operation | `src/modeling/`, plus a `*Controller` in `src/app/` if it's interactive |
| an interactive tool | `src/app/` - follow `ExtrudeController`, `EdgeOpController`, `FaceOpControllers`, all built on `InteractiveOpController` |
| a UI panel | `src/ui/` - one `.cpp`/`.h` pair per panel, ImGui immediate-mode |
| a file format | `src/io/` |
| camera/picking/view behavior | `src/viewport/` |
| a language | see the i18n section below |

## Testability shapes the design

`src/core/`, `src/modeling/`, `src/io/`, and `src/i18n.cpp` compile into the
`materializr_core` library that tests link against. `src/ui/`, `src/app/`, and
`src/viewport/` do not.

So put the real logic in the testable half and keep the UI layer thin. A
modeling operation whose geometry lives in `src/modeling/` can be tested; the
same logic written inline in a panel cannot be.

When you add a new source file to the testable half, add it to the
`add_library(materializr_core ...)` block in `tests/CMakeLists.txt`, then add a
test following the existing pattern:

```cmake
add_executable(test_my_feature test_my_feature.cpp)
target_link_libraries(test_my_feature PRIVATE materializr_core gtest gtest_main)
```

## Every user-facing string goes through tr()

```cpp
ImGui::Text(tr("Extrude"));
ImGui::Text(trf("%d faces"), n);   // trf() marks printf-style call sites
```

`tr()` returns the input unchanged for English, so forgetting it is invisible
in your own testing and silently untranslatable for everyone else. Catalogue
tables live in `src/i18n_catalogue.h`; coverage is measured by
`translatedCount()` / `missingCount()` / `missingReport()`.

**Adding a language** is its own job: one row in the `Cat` catalogue in
`src/i18n.cpp`, **in `Lang` enum order**. English is index 0 and deliberately
empty. Read the existing hex-escape comments there first - the catalogue carries
hand-written workarounds for accented characters, and a CJK language additionally
needs glyph ranges loaded into the ImGui font atlas, which the default atlas does
not include.

## Constraints

- **Don't add dependencies.** The set (SDL3 3.4.18, OpenCASCADE 7.9.3, GLEW, CURL,
  ZLIB, GLM, Dear ImGui) is deliberate and pinned. OCCT in particular must stay
  at 7.9.3 - 8.0.0 hangs long-rod thread generation.
- **Touch mode is a runtime setting**, not a build flag. Don't add a compile-time
  path for mobile; the same binary handles both.
- One codebase serves Linux, Windows, macOS, Android, and iOS. If your feature
  needs platform-specific code, follow the existing `android_*.cpp` / `ios_*.mm`
  split rather than inventing a new mechanism.

## Build and verify

```sh
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure -R my_feature
./build/materializr
```

If you can only find part of the edit set, say what you found and ask - don't
ship a half-wired feature.
