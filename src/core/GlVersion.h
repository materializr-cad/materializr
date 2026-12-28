#pragma once
// Is the OpenGL this computer offers new enough? Asked right after the window's
// context exists. Without the answer the program went on and died in the first
// call that an old OpenGL does not have, with an access violation instead of a
// reason: Windows without a graphics driver, some virtual machines and Remote
// Desktop sessions only have OpenGL 1.1.
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace materializr {

// `version` is glGetString(GL_VERSION): "4.6.0 NVIDIA 551.86", "4.1 Metal - 88",
// "3.3 (Core Profile) Mesa 26.2.0", "1.1.0". Text that does not start with a
// number counts as new enough: better a try than a refusal by mistake.
inline bool glVersionAtLeast(const char* version, int major, int minor) {
    if (!version || *version < '0' || *version > '9') return true;
    char* end = nullptr;
    const long ma = std::strtol(version, &end, 10);
    const long mi = (end && *end == '.') ? std::strtol(end + 1, nullptr, 10) : 0;
    return ma > major || (ma == major && mi >= minor);
}

// The start ends here, with the version there is.
struct OpenGlTooOld : std::runtime_error {
    std::string offered;
    explicit OpenGlTooOld(const std::string& version)
        : std::runtime_error("Materializr needs OpenGL 3.3, this computer offers " + version),
          offered(version) {}
};

} // namespace materializr
