#pragma once

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace materializr {

// What the desktop program was started with. Header-only so tests can feed it.
struct CliOptions {
    bool safeMode = false;
    bool wantHelp = false;
    bool verbose  = false;
    const char* logPath = "/tmp/materializr.log";
    float uiScale = 0.0f;   // desktop UI scale override; 0 = use the saved setting
    bool  forceX11 = false; // Linux: skip native Wayland, use X11/XWayland
    // Files to open. A double-click on a project, or "Open with", starts the program
    // with the file's path. These used to be ignored, and the program came up empty.
    std::vector<std::string> files;
};

inline CliOptions parseArgs(int argc, const char* const* argv) {
    CliOptions o;
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (std::strcmp(a, "--safe-mode")      == 0 ||
            std::strcmp(a, "--safe-graphics")  == 0 ||
            std::strcmp(a, "--low-graphics")   == 0) {
            o.safeMode = true;
        } else if (std::strcmp(a, "--help") == 0 || std::strcmp(a, "-h") == 0) {
            o.wantHelp = true;
        } else if (std::strcmp(a, "--verbose") == 0 || std::strcmp(a, "-v") == 0) {
            o.verbose = true;
        } else if (std::strcmp(a, "--log") == 0 && i + 1 < argc) {
            o.verbose = true;
            o.logPath = argv[++i];
        } else if ((std::strcmp(a, "--ui-scale") == 0 ||
                    std::strcmp(a, "--scale") == 0) && i + 1 < argc) {
            o.uiScale = static_cast<float>(std::atof(argv[++i]));
        } else if (std::strcmp(a, "--x11") == 0) {
            o.forceX11 = true;
        } else if (std::strcmp(a, "--hidpi") == 0) {
            o.uiScale = 2.0f;   // shortcut for the common high-DPI case
        } else if (a[0] != '\0' && a[0] != '-') {
            // Not an unknown option: macOS and launchers add some of their own.
            o.files.emplace_back(a);
        }
    }
    return o;
}

} // namespace materializr
