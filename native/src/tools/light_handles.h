// tools/light_handles -- the drag handles of a selected light: one on the far end of its reach (the `radius` key; point, spot and rect lights) and, for a spot light,
// one on the rim of its outer cone (`outer_angle`). Where they are and what a pointer ray means for them. Pure.
// Thread: any (pure).
#pragma once

#include <optional>
#include <vector>

#include "core/document.h"
#include "scene/light_gizmo.h"

namespace native::tools {

struct LightHandle {
    enum class Which { Radius, Cone };
    Which which = Which::Radius;
    core::Vec3 at;
};

// `viewRight`: the camera's right; a point light's radius handle sits that way from it. Directional and sky lights have none.
std::vector<LightHandle> lightHandles(const core::Entity& e, const scene::LightParams& p, const core::Vec3& viewRight);

// The radius a drag to the ray (origin, unit dir) asks for, rounded to `step` (0 = to 0.01) and kept inside the .ent range; nullopt when the ray cannot say.
// A point light: the distance from the light on the plane facing the viewer (`viewNormal`); a spot / rect light: the place along its axis nearest the ray.
std::optional<double> lightRadiusDrag(const core::Entity& e, const scene::LightParams& p, const core::Vec3& rayOrigin, const core::Vec3& rayDir,
                                      const core::Vec3& viewNormal, double step);
// The outer half angle in degrees of a spot light a drag asks for: the pointer on the plane facing the viewer through the end of the axis. Rounded to `step` degrees.
std::optional<double> lightConeDrag(const core::Entity& e, const scene::LightParams& p, const core::Vec3& rayOrigin, const core::Vec3& rayDir,
                                    const core::Vec3& viewNormal, double step);

} // namespace native::tools
