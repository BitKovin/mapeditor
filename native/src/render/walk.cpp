#include "render/walk.h"

#include <algorithm>
#include <cmath>

namespace native::render {

Vec3 walkStep(const Vec3& eye, const Vec3& move, bool jump, double dt, WalkState& state, const WalkCast& cast, const WalkSize& size) {
    Vec3 at = eye;
    const auto slide = [&](double amount, bool alongX) {
        const double length = std::fabs(amount);
        if (length < 1e-9) return;
        const Vec3 dir{alongX ? (amount > 0 ? 1.0 : -1.0) : 0.0, 0.0, alongX ? 0.0 : (amount > 0 ? 1.0 : -1.0)};
        double allowed = length;
        // feet high enough to clear a step, and the head
        for (const double height : {size.step + 0.05, size.eye}) {
            const Vec3 from{at.x, at.y - size.eye + height, at.z};
            const auto d = cast(from, dir);
            if (d && *d < length + size.radius) allowed = std::min(allowed, std::max(0.0, *d - size.radius));
        }
        at = at + dir * allowed;
    };
    slide(move.x, true);
    slide(move.z, false);

    if (state.fallSpeed < 0) {   // a jump going up
        double rise = -state.fallSpeed * dt;
        const auto up = cast(at, {0, 1, 0});
        if (up && *up < rise + 0.1) {
            rise = std::max(0.0, *up - 0.1);
            state.fallSpeed = 0;
        }
        at.y += rise;
        state.fallSpeed += size.gravity * dt;
        state.falling = true;
        return at;
    }
    const auto down = cast(at, {0, -1, 0});
    if (!down) {
        state = {};
        return at;
    }
    const double gap = *down - size.eye;
    if (gap > 1e-3) {
        state.fallSpeed += size.gravity * dt;
        const double drop = std::min(state.fallSpeed * dt, gap);
        at.y -= drop;
        state.falling = gap - drop > 1e-3;
        if (!state.falling) state.fallSpeed = 0;
        return at;
    }
    at.y -= gap;   // onto a step
    state = {};
    if (jump) {
        state.fallSpeed = -size.jump;
        state.falling = true;
    }
    return at;
}

} // namespace native::render
