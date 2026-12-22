#pragma once
// Per-GPU limits the driver does not report itself. No GL in here, so it can be
// tested without a context.
#include <cstring>

namespace materializr {

// The multisample count to use on the GPU that GL_RENDERER names.
//
// Intel Arc under Windows draws the grid as static at 4x and 8x (#123). The reporter
// tried it on a B580: off and 2x are clean, and none of three ways of drawing the
// grid differently helped. 2x is as far as it goes there.
inline int usableSamples(int wanted, const char* renderer) {
    const bool arc = renderer && std::strstr(renderer, "Intel") && std::strstr(renderer, "Arc");
    return (arc && wanted > 2) ? 2 : wanted;
}

} // namespace materializr
