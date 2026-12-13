#pragma once

namespace materializr {

// Whether a sketch hit at ray distance `t` replaces the best hit so far.
//
// Sketches that lie on the same plane (a duplicated sketch) are exactly as near, so a
// strict "nearer wins" rule always kept the first one tested: the original, with the
// lowest id. Its regions then hid the copy's, and extruding "the copy" recorded the
// original's id. A tie now goes to the active sketch when it is the one holding the
// best hit, otherwise to the later (newer) sketch; a clearly nearer sketch still wins.
inline bool sketchHitReplaces(float t, float bestT, bool bestIsActive) {
    const float eps = 1e-5f * (bestT < 1e30f ? bestT : 0.0f) + 1e-6f;
    if (bestIsActive) return t < bestT - eps;   // the active sketch keeps a tie
    return t <= bestT + eps;                    // otherwise the newer sketch takes it
}

}  // namespace materializr
