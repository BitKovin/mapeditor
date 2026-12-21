#include "tools/light_handles.h"

#include <algorithm>
#include <cmath>

#include "scene/point_box.h"

namespace native::tools {

namespace {

constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

double dot(const core::Vec3& a, const core::Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
core::Vec3 add(const core::Vec3& a, const core::Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
core::Vec3 sub(const core::Vec3& a, const core::Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
core::Vec3 mul(const core::Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double len(const core::Vec3& a) { return std::sqrt(dot(a, a)); }

// a column of the entity's rotation: the baker's forward (+Z) and right (+X)
core::Vec3 axis(const core::Entity& e, int column) {
    const scene::Mat3 R = scene::rotationFromAngles({e.angles.x, e.angles.y, e.angles.z});
    const core::Vec3 v{R[static_cast<size_t>(column)], R[static_cast<size_t>(3 + column)], R[static_cast<size_t>(6 + column)]};
    const double n = len(v);
    return n > 1e-9 ? mul(v, 1 / n) : core::Vec3{0, 0, 1};
}

std::optional<core::Vec3> onPlane(const core::Vec3& origin, const core::Vec3& dir, const core::Vec3& point, const core::Vec3& normal) {
    const double d = dot(dir, normal);
    if (std::fabs(d) < 1e-6) return std::nullopt;
    const double t = dot(sub(point, origin), normal) / d;
    if (t <= 0) return std::nullopt;
    return add(origin, mul(dir, t));
}

double rounded(double v, double step) { return std::round(v / step) * step; }

bool reaches(scene::LightKind k) { return k == scene::LightKind::Point || k == scene::LightKind::Spot || k == scene::LightKind::Rect; }

} // namespace

std::vector<LightHandle> lightHandles(const core::Entity& e, const scene::LightParams& p, const core::Vec3& viewRight) {
    std::vector<LightHandle> out;
    if (!reaches(p.kind)) return out;
    const core::Vec3 o = e.origin;
    if (p.kind == scene::LightKind::Point) {
        const double n = len(viewRight);
        out.push_back({LightHandle::Which::Radius, add(o, mul(n > 1e-9 ? mul(viewRight, 1 / n) : core::Vec3{1, 0, 0}, p.radius))});
        return out;
    }
    const core::Vec3 end = add(o, mul(axis(e, 2), p.radius));
    out.push_back({LightHandle::Which::Radius, end});
    if (p.kind == scene::LightKind::Spot) out.push_back({LightHandle::Which::Cone, add(end, mul(axis(e, 0), p.radius * std::tan(p.outerAngle * kDegToRad)))});
    return out;
}

std::optional<double> lightRadiusDrag(const core::Entity& e, const scene::LightParams& p, const core::Vec3& rayOrigin, const core::Vec3& rayDir,
                                      const core::Vec3& viewNormal, double step) {
    if (!reaches(p.kind)) return std::nullopt;
    double r = 0;
    if (p.kind == scene::LightKind::Point) {
        const auto at = onPlane(rayOrigin, rayDir, e.origin, viewNormal);
        if (!at) return std::nullopt;
        r = len(sub(*at, e.origin));
    } else {   // the point of the axis nearest to the ray
        const core::Vec3 f = axis(e, 2), w = sub(e.origin, rayOrigin);
        const double b = dot(f, rayDir), c = dot(rayDir, rayDir), d = dot(f, w), g = dot(rayDir, w);
        const double det = c - b * b;
        if (det < 1e-4) return std::nullopt;   // looking down the axis
        r = (b * g - c * d) / det;
    }
    r = rounded(r, step > 0 ? step : 0.01);
    return std::clamp(r, 0.1, 1000.0);
}

std::optional<double> lightConeDrag(const core::Entity& e, const scene::LightParams& p, const core::Vec3& rayOrigin, const core::Vec3& rayDir,
                                    const core::Vec3& viewNormal, double step) {
    if (p.kind != scene::LightKind::Spot) return std::nullopt;
    const core::Vec3 f = axis(e, 2), end = add(e.origin, mul(f, p.radius));
    const auto at = onPlane(rayOrigin, rayDir, end, viewNormal);
    if (!at) return std::nullopt;
    const core::Vec3 v = sub(*at, e.origin);
    const double along = dot(v, f), across = len(sub(v, mul(f, along)));
    double deg = std::atan2(across, std::max(along, 1e-6)) / kDegToRad;
    deg = rounded(deg, step > 0 ? step : 0.5);
    return std::clamp(deg, 0.1, 89.9);
}

} // namespace native::tools
