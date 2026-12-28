#include "app/Application.h"
#include "app/CliOptions.h"
#include "core/GlVersion.h"
#include "core/LogCapture.h"
#include "core/Verbose.h"
#include "core/WinStdio.h"
#include "i18n.h"

#include <OSD.hxx>
#include <Standard_Failure.hxx>
#include <curl/curl.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#if defined(_WIN32)
#include <SDL3/SDL_messagebox.h>
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#if defined(__linux__)
#include <execinfo.h>
#include <signal.h>
#endif

namespace {

#if defined(__linux__)
// Print a backtrace on a fatal signal, THEN chain to whatever handler was
// already installed (OCCT's, from OSD::SetSignal) so its signal→exception
// conversion still runs. Diagnostic for the drag-over-window crash.
struct sigaction g_prevSegv;
void crashBacktrace(int sig, siginfo_t* info, void* ctx) {
    const char* msg = "\n*** crash backtrace ***\n";
    // The REAL stderr, not fd 2: fd 2 is a pipe into the log-capture tee, and
    // a dying process never gives its reader thread time to forward it.
    const int errFd = materializr::logcapture::originalStderrFd();
    write(errFd, msg, std::strlen(msg));
    void* frames[40];
    int n = backtrace(frames, 40);
    backtrace_symbols_fd(frames, n, errFd); // async-signal-safe
    if (g_prevSegv.sa_flags & SA_SIGINFO) {
        if (g_prevSegv.sa_sigaction) g_prevSegv.sa_sigaction(sig, info, ctx);
    } else if (g_prevSegv.sa_handler && g_prevSegv.sa_handler != SIG_DFL &&
               g_prevSegv.sa_handler != SIG_IGN) {
        g_prevSegv.sa_handler(sig);
    } else {
        _exit(139);
    }
}
void installCrashBacktrace() {
    struct sigaction sa;
    std::memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = crashBacktrace;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, &g_prevSegv);
}
#endif

// Buffer size for the setvbuf calls in main(). It must be a REAL size, not 0:
// glibc treats 0 as "allocate your own buffer", but MSVC's UCRT rejects it for
// _IOLBF/_IOFBF as an invalid parameter and calls __fastfail(FAST_FAIL_INVALID_ARG),
// which killed Materializr on the FIRST LINE of main() with no message at all.
// Windows 1.6.1 and 1.6.2 could not start at all because of it (#82) - the
// console window opened and closed, and there was nothing to see because the
// process died before a single write. Verified on Windows: size 0 exits
// 0xC0000409 in ucrtbase.dll, size 4096 returns 0.
constexpr std::size_t kStdioBufSize = 4096;

void printHelp() {
    std::cout <<
        "Materializr - parametric 3D CAD\n"
        "\n"
        "Usage: materializr [options] [file ...]\n"
        "\n"
        "Each project file opens in its own tab.\n"
        "\n"
        "Options:\n"
        "  --safe-mode | --safe-graphics | --low-graphics\n"
        "      Bring the app up in a known-safe configuration: MSAA off,\n"
        "      mesh quality Low, default lights, autosave off, auto-open\n"
        "      last project off. The safe values are written to the settings\n"
        "      file, so subsequent normal launches stay recovered. Use this\n"
        "      if a previously-saved setting crashes the app at startup or\n"
        "      if a complex auto-opened project hangs a lower-core machine.\n"
        "\n"
        "  -v, --verbose\n"
        "      Redirect stderr to /tmp/materializr.log (truncated each run)\n"
        "      so [Resize], [Push/Pull] etc. diagnostics are captured to a\n"
        "      file that can be inspected after the session.\n"
        "\n"
        "  --log <path>\n"
        "      Implies --verbose and writes the log to <path> instead of the\n"
        "      default /tmp/materializr.log.\n"
        "\n"
        "  --ui-scale <n> | --scale <n>\n"
        "      Desktop interface scale (Linux HiDPI): 1.0 = normal, 2.0 = 2x.\n"
        "      An escape hatch when the UI is too small to read to change it in\n"
        "      Settings. Overrides the saved Appearance setting for this launch.\n"
        "\n"
        "  --hidpi\n"
        "      Shortcut for --ui-scale 2.0.\n"
        "\n"
        "  --x11\n"
        "      Linux: use X11 (XWayland on a Wayland session) instead of native\n"
        "      Wayland. The same as SDL_VIDEO_DRIVER=x11. An escape hatch for a\n"
        "      compositor or graphics driver that misbehaves natively.\n"
        "\n"
        "  -h, --help\n"
        "      Print this help and exit.\n";
}

// libcurl's implicit global init on the first curl_easy_init() call is
// documented as NOT thread-safe. Before the AI Assistant feature, every
// curl user in this app (UpdateChecker) ran on its own single worker thread
// started well after launch, so this was never exercised concurrently.
// AiSessionController's std::async turns can now race UpdateChecker's own
// launch-time check. A static-storage-duration guard runs its constructor
// before main() and its destructor after, on the main thread, before any
// worker thread can exist - covering every exit path (including --help)
// with no per-return cleanup needed.
struct CurlGlobalGuard {
    CurlGlobalGuard() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    ~CurlGlobalGuard() { curl_global_cleanup(); }
} g_curlGlobalGuard;

// Say why the program ends. `shown` is for the user, `detail` for the log.
void reportFatal(const std::string& shown, const std::string& detail) {
    // Straight to the real stderr. std::cerr is a pipe into the log-capture tee,
    // and the process is about to end: the reader thread got as far as "Fatal
    // error:" and the reason itself was lost.
    const std::string line = "Fatal error: " + detail + "\n";
    std::fflush(stderr);
    const int fd = materializr::logcapture::originalStderrFd();
#if defined(_WIN32)
    if (_write(fd, line.data(), static_cast<unsigned>(line.size())) < 0) {}
#else
    if (write(fd, line.data(), line.size()) < 0) {}
#endif
#if defined(_WIN32)
    // Started from Explorer nobody sees that line: the program just did not come
    // up, without a word.
    if (materializr::winstdio::nobodyReadsOutput())
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Materializr", shown.c_str(), nullptr);
#else
    (void)shown;
#endif
}

} // namespace

int main(int argc, char* argv[]) {
#if defined(_WIN32)
    // First thing: this is a GUI-subsystem exe with no console of its own (#188).
    // Hooks up the launching terminal, if any, so --help and the log still show.
    materializr::winstdio::init();
#endif
    // Line-buffer stdout even when it's a pipe (journald, a log file). Block
    // buffering held MINUTES of prints and flushed them in one burst, giving
    // every journal line the same timestamp - which made an input-storm
    // non-bug out of an ordinary session while hiding the real event order.
    // (MSVC treats _IOLBF as full buffering, so that intent is Linux-only -
    // but the call must still pass a valid size there. See kStdioBufSize.)
    std::setvbuf(stdout, nullptr, _IOLBF, kStdioBufSize);
    const materializr::CliOptions opts = materializr::parseArgs(argc, argv);
    if (opts.wantHelp) {
        printHelp();
        return 0;
    }
#if defined(__linux__)
    // Read by SDL when the video subsystem starts (Window constructor).
    if (opts.forceX11) setenv("SDL_VIDEO_DRIVER", "x11", 1);
#endif
    if (opts.verbose) {
        // Flip the per-op log gate so [Resize], etc. fprintf(stderr, ...)
        // calls actually emit. Without this they're no-ops.
        materializr::setVerbose(true);
        // Redirect stderr to a file so diagnostics (fprintf(stderr, ...) calls
        // scattered through the modeling ops) survive past the terminal
        // session. "w" truncates so each run starts clean. Line-buffered so a
        // crash mid-op still flushes recent traces.
        std::FILE* log = std::freopen(opts.logPath, "w", stderr);
        if (log) {
            std::setvbuf(log, nullptr, _IOLBF, kStdioBufSize);
            std::cout << "[verbose] stderr -> " << opts.logPath << std::endl;
            std::fprintf(stderr, "[verbose] materializr log opened\n");
        } else {
            std::cerr << "[verbose] failed to open log " << opts.logPath
                      << " (continuing with stderr to terminal)" << std::endl;
        }
    }
    // Keep a tail of stderr in memory for Help > Report a Bug (after the
    // --verbose redirect above, so a log FILE still receives everything).
    materializr::logcapture::installStderrTee();
    // Convert OCCT internal faults (SIGSEGV/SIGFPE inside the kernel - e.g. a
    // NURBS-convert on degenerate geometry) into catchable Standard_Failure
    // exceptions, so an op's try/catch (with OCC_CATCH_SIGNALS) refuses the
    // operation instead of taking the whole app down.
    OSD::SetSignal(Standard_False);
#if defined(__linux__)
    installCrashBacktrace(); // print a stack trace before OCCT's handler runs
#endif

    // Only what goes wrong before this is a failed start.
    bool started = false;
    using materializr::tr;
    auto driverHint = [&] {
        return started ? std::string()
                       : "\n\n" + std::string(tr("Installing the newest driver for your graphics "
                             "card usually helps. A virtual machine or a remote desktop may not "
                             "have OpenGL 3.3 at all."));
    };
    auto because = [&](const std::string& what) {
        materializr::Application::useSavedLanguage();
        return std::string(tr("Materializr has to close because of an error:")) + "\n" + what +
               driverHint();
    };
    try {
        materializr::Application app(opts.safeMode, opts.uiScale);
        started = true;
        app.openAtStart(opts.files);
        app.run();
    } catch (const materializr::OpenGlTooOld& e) {
        materializr::Application::useSavedLanguage();
        reportFatal(tr("Materializr needs OpenGL 3.3 to start. The graphics of this computer "
                       "only offer:") + ("\n" + e.offered) + driverHint(),
                    e.what());
        return 1;
    } catch (const Standard_Failure& e) {
        // OCCT's exceptions do NOT derive from std::exception, so the catch
        // below never saw them: startup on a machine with no usable OpenGL
        // threw out of Application's constructor and the process died with no
        // message at all -- exit 0xE06D7363 on Windows, silence on Linux.
        // That is what winget's headless validation sandbox reports every
        // release, and what a user with a broken driver sees.
        const char* msg = e.GetMessageString();
        const std::string what = msg && *msg ? msg : e.DynamicType()->Name();
        reportFatal(because(what),
                    what + "\n\nThis is usually a graphics-driver problem: Materializr "
                           "needs OpenGL 3.3.\nTry --safe-mode, or update your graphics "
                           "drivers.");
        return 1;
    } catch (const std::exception& e) {
        reportFatal(because(e.what()), e.what());
        return 1;
    } catch (...) {
        // Last resort: something threw that is neither kind. Still better than
        // an exit code nobody can read.
        reportFatal(because("?"), "unknown exception during startup.");
        return 1;
    }
    return 0;
}
