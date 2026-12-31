#pragma once
// Shared screen-space arrow geometry for touch op handles (Extrude,
// Push/Pull, Offset Face). ONE function computes the arrow's screen segment,
// and both the controller hit-test and viewport overlay draw call it so the
// visible arrow IS the grab target. Ported from NiCAD (a0adff5).
#include "../ui_scale.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

namespace materializr {
namespace toucharrow {

constexpr float kMinArrowDp    = 70.0f;
constexpr float kLineDp        = 5.0f;
constexpr float kLineGrabbedDp = 7.0f;
constexpr float kHeadDp        = 22.0f;
constexpr float kHeadGrabbedDp = 26.0f;
constexpr float kStarterHalfDp = 40.0f;

template <class ToScreen>
bool arrowScreen(const ToScreen& toScreen, const glm::vec3& origin,
                 const glm::vec3& dir, float distance,
                 glm::vec2& a, glm::vec2& b) {
    if (!toScreen(origin, a)) return false;
    glm::vec2 unit;
    if (!toScreen(origin + dir, unit)) return false;
    glm::vec2 sd = unit - a;
    const float dl = glm::length(sd);
    if (dl < 1e-4f) return false;
    sd /= dl;
    float len = dl * std::max(std::abs(distance), 1.0f);
    len = std::max(len, kMinArrowDp * materializr::uiScale());
    b = a + sd * len;
    return true;
}

inline float distToSegment(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
    const glm::vec2 d = b - a;
    const float len2 = glm::dot(d, d);
    glm::vec2 q;
    if (len2 < 1e-6f) q = p - a;
    else {
        const float t = glm::clamp(glm::dot(p - a, d) / len2, 0.0f, 1.0f);
        q = p - (a + t * d);
    }
    return glm::length(q);
}

inline float pickRadiusPx(bool imTouch, float uiScale) {
    return (imTouch ? 48.0f : 20.0f) * uiScale;
}

} // namespace toucharrow
} // namespace materializr
