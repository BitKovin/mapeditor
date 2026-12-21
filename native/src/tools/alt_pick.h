// tools/alt_pick -- which face of the SELECTED brushes Alt means (BR.1). Nothing else is looked at, so what stands in front does not matter:
//   1. the pointer ray against the faces of the selected brushes: the nearest face turned towards the viewer, else the nearest turned away;
//   2. when the ray misses them all, the pointer is outside their outline on screen: of the faces on the nearest outline edge (within `radius`
//      pixels) the one that faces the pointer's side, so hovering beside a box picks that side of it (as NetRadiant's 2D views do).
// Thread: any (pure). Spec: 18_HANDOVER_TODO.md BR.1.
#pragma once

#include <core/brush.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace native::tools {

struct AltFacePick {
    size_t brush = 0;       // index into the brushes given
    uint32_t faceId = 0;
    bool outline = false;   // found beside the outline, not under the pointer
};

// A world point in viewport pixels; nullopt when it cannot be seen (behind the camera).
using ScreenOfPoint = std::function<std::optional<std::array<double, 2>>(const core::Vec3&)>;

std::optional<AltFacePick> pickAltFace(const std::vector<const core::Brush*>& brushes, const core::Vec3& rayOrigin, const core::Vec3& rayDir,
                                       const ScreenOfPoint& screen, double px, double py, double radius);

} // namespace native::tools
