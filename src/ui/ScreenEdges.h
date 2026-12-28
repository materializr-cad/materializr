#pragma once
// How far the interface stays away from the four edges of the screen: system
// bars, a camera cutout, and the rounded corners of the glass.
//
// Header-inline and free of any platform call, so the arithmetic is testable:
// the numbers themselves only exist on a phone.
#include <algorithm>
#include <cmath>

namespace materializr {

struct ScreenEdges {
    float left = 0, top = 0, right = 0, bottom = 0;
};

// How far in from the side something has to sit so that a rounded corner of this
// radius does not cut it off, when it is `margin` below the top (or above the
// bottom) edge.
inline float roundedCornerInset(float radius, float margin) {
    if (radius <= margin) return 0.0f;
    const float d = radius - std::max(0.0f, margin);
    return radius - std::sqrt(std::max(0.0f, radius * radius - d * d));
}

// `bars`: what bars and a cutout cover at each edge, in pixels. `radius`: the
// corners, top left, top right, bottom right, bottom left (0 = square). `w`, `h`:
// the surface. `dp`: pixels per density-independent pixel.
//
// The corners are kept clear along the LONG side only. That is enough - nothing
// sits in a corner any more - and the short side has no room to give away: a
// phone on its side is about 360 dp high. The layouts keep 12 dp to every edge
// by themselves, which is all a tablet's small corners need, so there this
// changes nothing.
inline ScreenEdges screenEdges(const ScreenEdges& bars, const float radius[4],
                               float w, float h, float dp) {
    ScreenEdges e;
    e.left   = std::max(0.0f, bars.left);
    e.top    = std::max(0.0f, bars.top);
    e.right  = std::max(0.0f, bars.right);
    e.bottom = std::max(0.0f, bars.bottom);

    const float own = 12.0f * dp;                // the layouts' own margin
    auto corner = [&](int a, int b) {
        return std::max(0.0f, roundedCornerInset(std::max(radius[a], radius[b]), own) - own);
    };
    if (w >= h) {
        e.left  = std::max(e.left,  corner(0, 3));
        e.right = std::max(e.right, corner(1, 2));
    } else {
        e.top    = std::max(e.top,    corner(0, 1));
        e.bottom = std::max(e.bottom, corner(2, 3));
    }

    // A wrong report (a window mid-resize) must never leave a useless sliver.
    auto cap = [](float& a, float& b, float size) {
        const float most = size * 0.4f;
        if (a + b > most && a + b > 0.0f) {
            const float k = most / (a + b);
            a *= k;
            b *= k;
        }
    };
    cap(e.left, e.right, w);
    cap(e.top, e.bottom, h);
    return e;
}

} // namespace materializr
