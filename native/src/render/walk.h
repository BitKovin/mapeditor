// render/walk -- walk mode of the fly camera: gravity, walls, steps and jumping against whatever the caller can cast rays into. Pure.
// Thread: any (pure).
#pragma once

#include <functional>
#include <optional>

#include "render/view_state.h"

namespace native::render {

// The distance along the unit `dir` from `from` to the first solid thing; nullopt when there is none.
using WalkCast = std::function<std::optional<double>(const Vec3& from, const Vec3& dir)>;

struct WalkState {
    double fallSpeed = 0;   // metres a second, down (negative while a jump rises)
    bool falling = false;   // in the air: it keeps moving without any key
};

struct WalkSize {
    double eye = 1.6, radius = 0.35, step = 0.5, gravity = 9.81, jump = 4.5;
};

// The new eye position after `dt` seconds of wanting to move by `move` (its y is ignored). A wall stops the part of the move that runs into it (the rest slides),
// a ledge up to `step` high is walked onto, and over a floor the eye comes down to `eye` above it. With nothing at all below there is no falling.
Vec3 walkStep(const Vec3& eye, const Vec3& move, bool jump, double dt, WalkState& state, const WalkCast& cast, const WalkSize& size = {});

} // namespace native::render
