# Materializr - orientation for coding agents

Read this first. It exists so you never spend a turn rediscovering the basics.

## What this is

Open-source **parametric 3D CAD for makers** - constraint sketches, solid
modeling, threads, SVG/text engraving, and STEP/STL/SVG/DXF/OBJ/3MF exchange.
Desktop app, currently **version 1.8.0** (source of truth: `project(... VERSION)`
in `CMakeLists.txt`, with the Android `versionCode`/`vName` in
`android/app/build.gradle`; the `1.4.2` in `vcpkg.json` is a stale Windows
manifest and is not the app version).

## Stack - do not guess at this

- **C++17**, CMake. Single executable target `materializr`.
- **UI is Dear ImGui** (immediate mode), fetched by CMake. Root `imgui.ini`
  holds saved panel layout.
- **Windowing/input is SDL3 on every platform** - desktop and mobile alike,
  pinned to **3.4.18** (`MZ_SDL3_VERSION` in `CMakeLists.txt`). CMake uses a
  system SDL3 only if it is at least that version, otherwise it downloads and
  builds the pinned release (statically on Windows). Android gets it from
  `android/scripts/setup-deps.sh`, which links it at `android/app/jni/SDL`; the
  Java half under `android/app/src/main/java/org/libsdl/app` must be the same
  release. Platform code goes through `platform_sdl`, not raw SDL calls.
- **Rendering:** OpenGL on desktop, OpenGL ES 3.0 on mobile.
- **Geometry kernel is OpenCASCADE (OCCT), pinned to 7.9.3.** The pin is
  load-bearing: OCCT 8.0.0 hangs long-rod thread generation. Do not bump it.
- Also: GLEW, CURL, ZLIB, GLM.

One codebase, four targets (Linux, Windows, macOS, Android/iOS). **Touch mode is
a runtime setting** (Settings ▸ General ▸ Touch mode), *not* a separate build -
never add a build flag for it.

## Build

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/materializr
```

`build/` already exists, so rebuilds are incremental - don't reconfigure from
scratch unless CMake files changed. Full details per platform in `BUILD.md`.

## Layout (`src/`)

| Path | What lives there |
|---|---|
| `app/` | `Application*.cpp` (split by concern: Dialogs, Viewport, InteractiveOps) and the `*Controller` classes driving interactive operations |
| `core/` | foundational types and document model |
| `modeling/` | geometry/solid-modeling operations over OCCT |
| `io/` | file format import/export |
| `ui/` | ImGui panels and widgets |
| `viewport/` | camera, picking, 3D view |
| `plugin/`, `plugins/` | plugin host + bundled plugins |
| `third_party/` | vendored code - do not edit |
| `android_*.cpp`, `ios_*.mm` | per-platform entry points and shims |

`main.cpp` is the desktop entry point.

## Translations

- `src/i18n.h` - `tr(const char*)` is the entry point; `trf()` is the same thing,
  named to mark printf-style call sites. Returns the input unchanged for English
  or when no translation exists.
- `src/i18n_catalogue.h` - the actual string tables.
- `src/i18n.cpp` - `Cat` catalogue, one row per `Lang` **in enum order**. English
  is index 0 and deliberately empty (key language, lookups pass through).
- Coverage is measured, not assumed: `translatedCount()`, `missingCount()`,
  `missingReport()`.
- Present languages: English, Spanish, Portuguese, French, German, Italian, Simplified Chinese.
- The catalogue carries hand-written hex-escape workarounds for accented
  characters - read the comments there before adding a language.
- The header mentions `tools/i18n_check.py`, which **does not exist**. Stale
  comment; ignore it.

## Conventions

- Match surrounding style; this codebase has consistent house idiom.
- A feature usually spans several files (definition, header, registration, UI
  hook, settings panel). Find the whole edit set before editing any of it.
- Don't add dependencies. The dep list above is deliberate and pinned.
