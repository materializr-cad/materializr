#!/usr/bin/env bash
#
# Reproduce the native prerequisites for the Materializr Android build:
#   * SDL3 source placed at android/app/jni/SDL
#   * FreeType (static) + OpenCASCADE 7.9.3 (shared) cross-compiled for
#     arm64-v8a into $PREFIX
#   * the OCCT .so set copied into the APK's jniLibs
#
# Requires: Android SDK + NDK r26.x (set ANDROID_HOME / ANDROID_NDK), curl,
# cmake, a host C/C++ toolchain. Run from anywhere; paths are derived from the
# repo location. Idempotent-ish: re-running rebuilds from clean build dirs.
set -euo pipefail

# ── Config ───────────────────────────────────────────────────────────────────
ABI="${ABI:-arm64-v8a}"                 # override: ABI=x86_64 bash setup-deps.sh
API=24
# 16 KB page alignment for Android 15+ (Play requirement): OCCT is shipped as
# many shared .so, so each must have 16 KB-aligned LOAD segments. NDK r27+
# defaults to this; on r26 pass the flag explicitly.
LDFLAGS_16K="-Wl,-z,max-page-size=16384"
JOBS="${JOBS:-4}"                       # keep low on RAM-constrained machines
SDL_VER="3.4.18"
FT_VER="2.13.3"
OCCT_TAG="V7_9_3"

ANDROID_HOME="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}}"
# NDK location - accept the various env vars different setups use (F-Droid sets
# ANDROID_NDK_HOME / ANDROID_NDK_ROOT; CI may set ANDROID_NDK), else the newest
# NDK under the SDK. Any NDK with the r26 CMake toolchain works.
NDK="${ANDROID_NDK:-${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-$(ls -d "$ANDROID_HOME"/ndk/* 2>/dev/null | sort -V | tail -1)}}}"
TOOLCHAIN="$NDK/build/cmake/android.toolchain.cmake"
# Prefer whatever cmake is on PATH (F-Droid's buildserver / a distro package);
# fall back to the SDK's bundled cmake. Version isn't pinned - 3.22+ is fine.
CMAKE_BIN="$(command -v cmake || ls "$ANDROID_HOME"/cmake/*/bin/cmake 2>/dev/null | sort -V | tail -1)"
[ -n "$CMAKE_BIN" ] || CMAKE_BIN="$ANDROID_HOME/cmake/3.22.1/bin/cmake"

REPO="$(cd "$(dirname "$0")/../.." && pwd)"      # materializr repo root
WORK="${MATERIALIZR_WORK:-$HOME/Android}"        # downloads + build trees
PREFIX="$WORK/prefix/$ABI"
DL="$WORK/dl"; SRC="$WORK/src"; BUILD="$WORK/build"
mkdir -p "$DL" "$SRC" "$BUILD" "$PREFIX"

echo "NDK:    $NDK"
echo "PREFIX: $PREFIX"
echo "REPO:   $REPO"
[ -f "$TOOLCHAIN" ] || { echo "NDK toolchain not found: $TOOLCHAIN"; exit 1; }

# Expected SHA-256 of each pinned source tarball - verified after download so a
# corrupted mirror or tampered upstream can't slip in (supply-chain integrity;
# also what F-Droid wants for a reproducible build from source).
SDL3_SHA256="9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3"
FT_SHA256="5c3a8e78f7b24c20b25b54ee575d6daa40007a5f4eea2845861c3409b3021747"
OCCT_SHA256="5ecf094ec6b12d5413dfb851d8c3590c354058aee556e32e408bdfbf8c357d57"

fetch() { # url dest sha256
    [ -f "$2" ] || curl -L --fail --retry 3 -o "$2" "$1"
    if [ -n "$3" ]; then
        echo "$3  $2" | sha256sum -c - || {
            echo "ERROR: checksum mismatch for $2 - refusing to build." >&2
            rm -f "$2"; exit 1
        }
    fi
}

# ── SDL3 source -> android/app/jni/SDL ───────────────────────────────────────
# The native half is built from this tree by the app's CMake. Its Java half is
# vendored in android/app/src/main/java/org/libsdl/app and MUST be the same
# release (the JNI entry points are matched by name) - when bumping SDL_VER,
# re-copy android-project/app/src/main/java/org/libsdl/app/*.java from the tarball
# and re-apply the SHOW_FORCED edit in SDLActivity.ShowTextInputTask (see
# android/THIRD-PARTY.md).
fetch "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL3-$SDL_VER.tar.gz" "$DL/sdl3.tar.gz" "$SDL3_SHA256"
[ -d "$SRC/SDL3-$SDL_VER" ] || tar -xzf "$DL/sdl3.tar.gz" -C "$SRC"
ln -sfn "$SRC/SDL3-$SDL_VER" "$REPO/android/app/jni/SDL"
echo "SDL3 linked at android/app/jni/SDL"

# ── FreeType (static) ────────────────────────────────────────────────────────
fetch "https://download.savannah.gnu.org/releases/freetype/freetype-$FT_VER.tar.gz" "$DL/freetype.tar.gz" "$FT_SHA256"
[ -d "$SRC/freetype-$FT_VER" ] || tar -xzf "$DL/freetype.tar.gz" -C "$SRC"
rm -rf "$BUILD/freetype-$ABI"
"$CMAKE_BIN" -S "$SRC/freetype-$FT_VER" -B "$BUILD/freetype-$ABI" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DANDROID_ABI="$ABI" -DANDROID_PLATFORM="android-$API" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
    -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON -DFT_DISABLE_BZIP2=ON \
    -DFT_DISABLE_PNG=ON -DFT_DISABLE_ZLIB=ON
"$CMAKE_BIN" --build "$BUILD/freetype-$ABI" --target install -j"$JOBS"

# ── OpenCASCADE (shared) ─────────────────────────────────────────────────────
fetch "https://github.com/Open-Cascade-SAS/OCCT/archive/refs/tags/$OCCT_TAG.tar.gz" "$DL/occt.tar.gz" "$OCCT_SHA256"
OCCT_DIR="$SRC/OCCT-${OCCT_TAG#V}"
[ -d "$OCCT_DIR" ] || tar -xzf "$DL/occt.tar.gz" -C "$SRC"

# ── OCCT patch: 8-byte-aligned IncAllocator allocations (#229) ───────────────
# NCollection_IncAllocator::AllocateOptimal bumps CurPointer by the exact
# requested size, so one odd-sized allocation (VrmlData_Node::setName("")
# copies 1 byte) leaves every later pointer unaligned. 32-bit ARM faults
# (SIGBUS / BUS_ADRALN) on the STRD/LDRD/LDM that clang emits for 64-bit
# field pairs, which crashed the app at dlopen on armeabi-v7a (#229:
# libTKDEVRML.so's static VrmlData_Scene ctor). The patch rounds every
# allocation up to 8 bytes. Skipped automatically when already applied
# (idempotent re-runs); a failed apply is a hard error, never silent.
OCCT_ALIGN_PATCH="$REPO/android/scripts/patches/occt-incallocator-align8.patch"
INCALLOC_CXX="$OCCT_DIR/src/NCollection/NCollection_IncAllocator.cxx"
if [ -f "$OCCT_ALIGN_PATCH" ]; then
    if ! grep -q "anAlignedSize" "$INCALLOC_CXX"; then
        command -v patch >/dev/null || {
            echo "ERROR: 'patch' not found but $OCCT_ALIGN_PATCH must be applied." >&2
            exit 1
        }
        patch -p1 -d "$OCCT_DIR" --no-backup-if-mismatch < "$OCCT_ALIGN_PATCH" || {
            echo "ERROR: failed to apply $OCCT_ALIGN_PATCH - the OCCT source may" >&2
            echo "       have changed (OCCT_TAG bump?). Re-extract it and retry." >&2
            exit 1
        }
        echo "Applied OCCT patch: $(basename "$OCCT_ALIGN_PATCH")"
    fi
fi

# (No BRepFont patch needed on 7.9.3: upstream switched the offending line to
# `const auto* aTags = &anOutline->tags[...]`, so the char*/unsigned char*
# aliasing clang rejected on arm64 is gone. Re-add a patch here only if a future
# arm64 clang build surfaces a new aliasing/type error.)
#
# NOTE: do NOT bump this to OCCT 8.0.x for the Android (shared, cross-compiled)
# build. 8.0 made several TKernel foundation methods header-inline WITHOUT an
# out-of-line definition (e.g. Standard_Failure::GetMessageString, several
# TCollection_AsciiString / TopLoc_Location / NCollection_* members). On Windows
# `Standard_EXPORT` = __declspec(dllexport) forces those inlines to be emitted +
# exported, but on Android `Standard_EXPORT` is empty, so at -O2 every TU inlines
# them away and NO .so emits them - yet OCCT's own toolkits (e.g. libTKDEGLTF)
# still reference them out-of-line, so the app dies at load with an SDL
# "dlopen failed: cannot locate symbol _ZNK16Standard_Failure16GetMessageStringEv"
# error. Windows (vcpkg) stays on 8.0; Android/desktop stay on 7.9.x.

rm -rf "$BUILD/occt-$ABI"
"$CMAKE_BIN" -S "$OCCT_DIR" -B "$BUILD/occt-$ABI" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DANDROID_ABI="$ABI" -DANDROID_PLATFORM="android-$API" \
    -DCMAKE_SHARED_LINKER_FLAGS="$LDFLAGS_16K" -DCMAKE_MODULE_LINKER_FLAGS="$LDFLAGS_16K" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DCMAKE_FIND_ROOT_PATH="$PREFIX" -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH -DBUILD_LIBRARY_TYPE=Shared \
    -DBUILD_MODULE_Draw=OFF -DBUILD_DOC_Overview=OFF -DBUILD_SAMPLES_QT=OFF \
    -DUSE_FREETYPE=ON -D3RDPARTY_FREETYPE_DIR="$PREFIX" \
    -D3RDPARTY_FREETYPE_INCLUDE_DIR_freetype2="$PREFIX/include/freetype2" \
    -D3RDPARTY_FREETYPE_INCLUDE_DIR_ft2build="$PREFIX/include/freetype2" \
    -D3RDPARTY_FREETYPE_LIBRARY="$PREFIX/lib/libfreetype.a" \
    -D3RDPARTY_FREETYPE_LIBRARY_DIR="$PREFIX/lib" \
    -DUSE_TK=OFF -DUSE_TCL=OFF -DUSE_FREEIMAGE=OFF -DUSE_TBB=OFF -DUSE_VTK=OFF \
    -DUSE_RAPIDJSON=OFF -DUSE_OPENVR=OFF -DUSE_DRACO=OFF -DUSE_FFMPEG=OFF
"$CMAKE_BIN" --build "$BUILD/occt-$ABI" --target install -j"$JOBS"

# ── Stage OCCT + resources into the app ──────────────────────────────────────
bash "$REPO/android/copy-occt-libs.sh" "$ABI"

echo
echo "Done. Native prerequisites are ready:"
echo "  OCCT/FreeType prefix : $PREFIX"
echo "  SDL3 source          : android/app/jni/SDL -> $SRC/SDL3-$SDL_VER"
echo "  OCCT .so staged into  : android/app/src/main/jniLibs/$ABI"
echo "Now build the APK:  cd android && ./gradlew assembleDebug"
