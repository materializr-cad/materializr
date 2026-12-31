#include "android_platform.h"
#include "core/LogCapture.h"

#if defined(__ANDROID__)

#include <SDL3/SDL.h>
#include <android/log.h>
#include <jni.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include <system_error>
#include <unistd.h>
#include <pthread.h>

namespace materializr {
namespace {
namespace fs = std::filesystem;

void logi(const std::string& m) {
    __android_log_print(ANDROID_LOG_INFO, "Materializr", "%s", m.c_str());
}

// SDL does not reliably forward stderr to logcat, and the app logs all its
// diagnostics (shader errors, per-op traces) via fprintf(stderr). Pipe
// stdout+stderr into logcat so they're visible with `adb logcat -s Materializr-io`.
int g_logPipe[2];
void* logPump(void*) {
    char buf[1024];
    ssize_t n;
    while ((n = read(g_logPipe[0], buf, sizeof(buf) - 1)) > 0) {
        materializr::logcapture::append(buf, static_cast<size_t>(n));   // Report a Bug > Log
        if (buf[n - 1] == '\n') --n;
        buf[n] = '\0';
        __android_log_write(ANDROID_LOG_INFO, "Materializr-io", buf);
    }
    return nullptr;
}
void redirectStdioToLogcat() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    if (pipe(g_logPipe) != 0) return;
    dup2(g_logPipe[1], STDOUT_FILENO);
    dup2(g_logPipe[1], STDERR_FILENO);
    pthread_t t;
    pthread_create(&t, nullptr, logPump, nullptr);
    pthread_detach(t);
}

// Copy a file bundled in the APK's assets/ (read via SDL's asset-aware IOStream)
// to an absolute path in writable storage. Idempotent - skips if dest exists.
bool extractAsset(const std::string& assetPath, const std::string& destPath) {
    std::error_code ec;
    if (fs::exists(destPath, ec)) return true;

    SDL_IOStream* in = SDL_IOFromFile(assetPath.c_str(), "rb"); // reads from APK assets
    if (!in) { logi("missing asset: " + assetPath); return false; }
    Sint64 size = SDL_GetIOSize(in);
    std::vector<char> buf(size > 0 ? static_cast<size_t>(size) : 0);
    size_t rd = (size > 0) ? SDL_ReadIO(in, buf.data(), static_cast<size_t>(size)) : 0;
    SDL_CloseIO(in);

    fs::create_directories(fs::path(destPath).parent_path(), ec);
    std::FILE* out = std::fopen(destPath.c_str(), "wb");
    if (!out) return false;
    if (rd > 0) std::fwrite(buf.data(), 1, static_cast<size_t>(rd), out);
    std::fclose(out);
    return true;
}

} // namespace

void androidInitRuntime() {
    redirectStdioToLogcat();   // make fprintf(stderr) diagnostics visible in logcat

    const char* internalC = SDL_GetAndroidInternalStoragePath();
    const std::string internal = internalC ? internalC : ".";

    // (1) Settings: SettingsIO::defaultPath() uses $HOME/.config/materializr.
    setenv("HOME", internal.c_str(), 1);

    // (2) Fonts: chdir here and extract the TTFs so resolveBundledFont()'s
    //     cwd-relative "assets/fonts/<name>" candidate resolves.
    if (chdir(internal.c_str()) != 0) logi("chdir to internal storage failed");
    // MUST list every font the Text-tool picker offers (kFontFiles in
    // Application_Dialogs.cpp) - SDL's asset IOStream can't enumerate a directory,
    // so any font missing here is bundled in the APK but never extracted and
    // shows "font file not found".
    const char* fonts[] = {
        "JetBrainsMono-Regular.ttf", "DejaVuSans.ttf", "DejaVuSerif.ttf",
        "LiberationSerif-Regular.ttf", "LiberationSans-Regular.ttf",
        "Ubuntu-Regular.ttf", "ComicNeue-Regular.ttf",
        "BlackOpsOne-Regular.ttf", "Anton-Regular.ttf", "Pacifico-Regular.ttf",
        "Iconoir.ttf", // UI icon glyphs (im-touch shell), not a Text-tool font
        "NotoSansSC.ttf", // CJK glyphs: Chinese UI + Chinese text engraving
        "NotoSansTC.ttf"  // the same for Traditional Chinese
    };
    for (const char* f : fonts) {
        extractAsset(std::string("fonts/") + f, internal + "/assets/fonts/" + f);
    }

    // (3) OpenCASCADE resources: extract every file listed in the bundled
    //     manifest, then point the CSF_* env vars at the extracted tree.
    const std::string resRoot = internal + "/occt-resources";
    if (SDL_IOStream* list = SDL_IOFromFile("occt-resources.list", "rb")) {
        Sint64 sz = SDL_GetIOSize(list);
        std::string text(sz > 0 ? static_cast<size_t>(sz) : 0, '\0');
        if (sz > 0) SDL_ReadIO(list, text.data(), static_cast<size_t>(sz));
        SDL_CloseIO(list);
        size_t pos = 0, extracted = 0;
        while (pos < text.size()) {
            size_t nl = text.find('\n', pos);
            std::string rel = text.substr(pos, (nl == std::string::npos ? text.size() : nl) - pos);
            pos = (nl == std::string::npos) ? text.size() : nl + 1;
            while (!rel.empty() && (rel.back() == '\r' || rel.back() == ' ')) rel.pop_back();
            if (rel.empty()) continue;
            if (extractAsset("occt-resources/" + rel, resRoot + "/" + rel)) ++extracted;
        }
        logi("extracted " + std::to_string(extracted) + " OCCT resource files");
    }

    auto setres = [&](const char* var, const std::string& sub) {
        setenv(var, (resRoot + "/" + sub).c_str(), 1);
    };
    setres("CSF_StandardDefaults",     "StdResource");
    setres("CSF_StandardLiteDefaults", "StdResource");
    setres("CSF_XCAFDefaults",         "StdResource");
    setres("CSF_PluginDefaults",       "StdResource");
    setres("CSF_TObjMessage",          "TObj");
    setres("CSF_XmlOcafResource",      "XmlOcafResource");
    setres("CSF_XSMessage",            "XSMessage");
    setres("CSF_SHMessage",            "SHMessage");
    setres("CSF_XSTEPDefaults",        "XSTEPResource");
    setres("CSF_STEPDefaults",         "XSTEPResource");
    setres("CSF_IGESDefaults",         "XSTEPResource");
    setres("CSF_MIGRATION_TYPES",      "StdResource/MigrationSheet.txt");

    logi("Materializr Android runtime initialized (home=" + internal + ")");
}

ScreenEdges androidScreenEdges() {
    // They change (rotation, split-screen, freeform resize), so re-ask a few
    // times a second rather than caching forever.
    static ScreenEdges cached;
    static Uint64 lastAskMs = 0;
    const Uint64 now = SDL_GetTicks();
    if (lastAskMs != 0 && now - lastAskMs < 250) return cached;
    lastAskMs = now;

    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject act = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !act) return cached;
    jclass cls = env->GetObjectClass(act);
    if (cls) {
        // Order: see nativeScreenEdges() in MaterializrActivity.java.
        constexpr int kCount = 11;
        jmethodID mid = env->GetStaticMethodID(cls, "nativeScreenEdges", "()[I");
        jintArray arr = mid ? static_cast<jintArray>(env->CallStaticObjectMethod(cls, mid)) : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (arr) {
            jint v[kCount] = {};
            if (env->GetArrayLength(arr) == kCount) {
                env->GetIntArrayRegion(arr, 0, kCount, v);
                ScreenEdges bars;
                bars.left   = static_cast<float>(v[0]);
                bars.top    = static_cast<float>(v[1]);
                bars.right  = static_cast<float>(v[2]);
                bars.bottom = static_cast<float>(v[3]);
                const float radius[4] = {static_cast<float>(v[4]), static_cast<float>(v[5]),
                                         static_cast<float>(v[6]), static_cast<float>(v[7])};
                cached = screenEdges(bars, radius, static_cast<float>(v[8]),
                                     static_cast<float>(v[9]), static_cast<float>(v[10]) / 160.0f);
            }
            env->DeleteLocalRef(arr);
        }
        env->DeleteLocalRef(cls);
    }
    env->DeleteLocalRef(act);
    return cached;
}

int androidPollBackGesture() {
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject act = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !act) return 0;
    int n = 0;
    jclass cls = env->GetObjectClass(act);
    if (cls) {
        jmethodID mid = env->GetStaticMethodID(cls, "pollBackGesture", "()I");
        if (mid) n = static_cast<int>(env->CallStaticIntMethod(cls, mid));
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(cls);
    }
    env->DeleteLocalRef(act);
    return n;
}

void androidSetFullscreen(bool on) {
    static int last = -1;               // -1: never told Java yet
    if (last == (on ? 1 : 0)) return;

    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject act = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !act) return;           // not ready yet - try again next frame
    jclass cls = env->GetObjectClass(act);
    if (cls) {
        jmethodID mid = env->GetStaticMethodID(cls, "nativeSetFullscreen", "(Z)V");
        if (mid) {
            env->CallStaticVoidMethod(cls, mid, static_cast<jboolean>(on));
            last = on ? 1 : 0;
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(cls);
    }
    env->DeleteLocalRef(act);
}

} // namespace materializr

#else  // desktop: nothing to do

namespace materializr {
void androidInitRuntime() {}
ScreenEdges androidScreenEdges() { return {}; }
int androidPollBackGesture() { return 0; }
void androidSetFullscreen(bool) {}
}

#endif
