#!/usr/bin/env bash
# Copy the cross-built OpenCASCADE (+ its runtime deps) .so set into the APK's
# jniLibs so they're packaged and loadable at runtime. Run once after the OCCT
# cross-build completes (and re-run if OCCT is rebuilt).
#
# Only the toolkits the app actually links are staged: the seed list below
# (kept in step with MZ_OCCT_TOOLKITS in android/app/jni/src/CMakeLists.txt)
# plus everything they pull in via DT_NEEDED. Shipping the whole cross-built
# set (~51 libs) bloats the APK and makes the loader dlopen - and run the
# static constructors of - toolkits the app never uses; on armeabi-v7a
# libTKDEVRML.so's static VrmlData_Scene ctor then crashed the app at launch
# (#229). When no readelf is available the script falls back to staging
# everything (the old behavior - safe, just a bigger APK).
set -euo pipefail

ABI="${1:-arm64-v8a}"
PREFIX="${MATERIALIZR_OCCT_PREFIX:-$HOME/Android/prefix/$ABI}"
DEST="$(cd "$(dirname "$0")" && pwd)/app/src/main/jniLibs/$ABI"

# shellcheck disable=SC2086  # intentional word splitting into the queue
MZ_OCCT_SEED="TKernel TKMath TKG3d TKBRep TKGeomBase TKGeomAlgo TKTopAlgo TKPrim TKBool TKBO TKFillet TKOffset TKShHealing TKMesh TKXSBase TKDESTEP TKDEIGES TKDESTL TKBin TKService TKV3d TKG2d TKDE TKHLR TKCAF TKLCAF TKCDF TKBinL TKXCAF TKVCAF"

mkdir -p "$DEST"
# Drop stale libs from earlier runs so toolkits no longer linked don't linger
# in the APK (only libTK*.so; the app's own libs are managed elsewhere).
rm -f "$DEST"/libTK*.so

# readelf: the system one, else the newest NDK's llvm-readelf.
READELF="$(command -v readelf || true)"
if [ -z "$READELF" ]; then
    ANDROID_HOME="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}}"
    READELF="$(ls -d "$ANDROID_HOME"/ndk/*/toolchains/llvm/prebuilt/*/bin/llvm-readelf 2>/dev/null | sort -V | tail -1 || true)"
fi

shopt -s nullglob
if [ -z "$READELF" ]; then
    echo "WARNING: no readelf found - staging ALL OCCT libs (bigger APK, unused" >&2
    echo "         toolkits get loaded at startup; install binutils to trim)." >&2
    libs=("$PREFIX"/lib/libTK*.so)
    [ ${#libs[@]} -gt 0 ] || { echo "No OCCT libraries found in $PREFIX/lib - build OCCT first." >&2; exit 1; }
    cp -v "${libs[@]}" "$DEST"/
    echo "Copied ${#libs[@]} OCCT toolkits to $DEST"
else
    # Closure: seed + transitive DT_NEEDED among libTK*.so in the prefix.
    # Plain space-separated strings (no associative arrays) so this also
    # runs on macOS's bash 3.2.
    selected=""
    queue="$MZ_OCCT_SEED"
    while [ -n "${queue// /}" ]; do
        queue="${queue# }"
        tk="${queue%% *}"
        if [ "$tk" = "$queue" ]; then queue=""; else queue="${queue#* }"; fi
        case " $selected " in *" $tk "*) continue;; esac
        so="$PREFIX/lib/lib${tk}.so"
        if [ ! -f "$so" ]; then
            echo "WARNING: lib${tk}.so not in $PREFIX/lib - skipped (rebuild OCCT?)" >&2
            continue
        fi
        selected="$selected$tk "
        deps="$("$READELF" -d "$so" 2>/dev/null | sed -n 's/.*\[lib\(TK[A-Za-z0-9_]*\)\.so\]/\1/p')"
        # Flatten any newlines in dep names to spaces so the space-based
        # queue popping below can't join two names into one token.
        for d in $deps; do queue="$queue ${d//$'\n'/ }"; done
    done
    [ -n "${selected// /}" ] || { echo "No OCCT libraries found in $PREFIX/lib - build OCCT first." >&2; exit 1; }
    count=0
    for tk in $selected; do
        cp -v "$PREFIX/lib/lib${tk}.so" "$DEST"/
        count=$((count + 1))
    done
    echo "Copied $count OCCT toolkits (used set + DT_NEEDED closure) to $DEST"
fi

# Refresh the bundled OCCT resource tree (units/messages/STEP-IGES config) and
# the extraction manifest the app reads at first launch. Only the dirs OCCT
# actually consults for modeling + data exchange.
RES="$PREFIX/share/opencascade/resources"
ASSETS="$(cd "$(dirname "$0")" && pwd)/app/src/main/assets"
if [ -d "$RES" ]; then
    rm -rf "$ASSETS/occt-resources"
    mkdir -p "$ASSETS/occt-resources"
    for d in UnitsAPI StdResource XSMessage SHMessage XSTEPResource BOPAlgo TObj XmlOcafResource; do
        [ -d "$RES/$d" ] && cp -a "$RES/$d" "$ASSETS/occt-resources/"
    done
    ( cd "$ASSETS/occt-resources" && find . -type f | sed 's#^\./##' | sort ) > "$ASSETS/occt-resources.list"
    echo "Staged $(wc -l < "$ASSETS/occt-resources.list") OCCT resource files into assets"
fi