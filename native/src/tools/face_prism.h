// tools/face_prism -- a new brush from the outline of a face (BR.3 Alt-extrude, BR.5 double click): the outline is the base, the height goes along the
// face's normal (negative = into the brush). The sides and the base keep the face's texture and its projection (axial, so the pattern continues), the cap
// gets the texture given. Thread: any (pure).
#pragma once

#include <core/brush.h>
#include <core/texplan.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace native::tools {

struct FacePrism {
    std::optional<core::Brush> brush;
    std::string error;
};

FacePrism facePrism(const core::Brush& source, uint32_t faceId, double height, const std::string& newId, const std::string& capTexture,
                    const core::texplan::InfoFn& info);
// Line endpoints (x y z, two points a line) of the prism over one outline: the base, and with a height the top and the edges between.
std::vector<float> prismLines(const std::vector<core::Vec3>& outline, const core::Vec3& normal, double height);

} // namespace native::tools
