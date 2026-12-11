#pragma once
#include <glm/glm.hpp>

namespace materializr {

// User-facing axis convention, the one CAD tools and slicers use: right-handed, Z up.
// X = left/right, Y = front to back (away from the viewer in the Front view), Z = up.
// The world stays Y-up with +Z toward the viewer, so
//     user (x, y, z)  =  world (x, -z, y)
// which is the rotation the STEP / STL / OBJ / 3MF exporters apply: what the app shows
// is what the exported file holds. Convert only where a value is shown or typed - what
// operations STORE keeps whatever meaning it had, so old projects replay unchanged.
inline glm::vec3 userAxisToWorldVec(int userIdx) {
    switch (userIdx) {
        case 0: return glm::vec3(1.0f, 0.0f, 0.0f);  // user X → world X
        case 1: return glm::vec3(0.0f, 0.0f, -1.0f); // user Y → world -Z
        case 2: return glm::vec3(0.0f, 1.0f, 0.0f);  // user Z → world Y (up)
    }
    return glm::vec3(1.0f, 0.0f, 0.0f);
}

// Which world component a user axis runs along, and which way along it.
inline int userAxisToWorldIdx(int userIdx) {
    switch (userIdx) { case 0: return 0; case 1: return 2; case 2: return 1; }
    return 0;
}
inline float userAxisSign(int userIdx) { return userIdx == 1 ? -1.0f : 1.0f; }

// Points, directions and deltas. (Sizes are not signed: swap their components only.)
inline glm::vec3 worldToUser(const glm::vec3& w) { return glm::vec3(w.x, -w.z, w.y); }
inline glm::vec3 userToWorld(const glm::vec3& u) { return glm::vec3(u.x, u.z, -u.y); }
// -0 would print as "-0".
inline double userYFromWorldZ(double z) { return z == 0.0 ? 0.0 : -z; }

} // namespace materializr
