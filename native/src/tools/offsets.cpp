// tools/offsets -- see offsets.h.
#include "tools/offsets.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "tools/properties.h"
#include "tools/transform.h"

namespace native::tools {

namespace {

constexpr double kPi = 3.14159265358979323846;

V3 add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 mul(const V3& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double len3(const V3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

std::string lower(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

} // namespace

OffsetKind offsetKind(const std::string& type) {
    const std::string t = lower(type);
    if (t == "positionoffset") return OffsetKind::Position;
    if (t == "rotationoffset") return OffsetKind::Rotation;
    return OffsetKind::None;
}

AxisAngle axisAngleOf(const Mat3& r) {
    AxisAngle aa;
    double c = (r[0] + r[4] + r[8] - 1) / 2;
    c = std::max(-1.0, std::min(1.0, c));
    aa.angle = std::acos(c);
    if (aa.angle < 1e-9) {   // identity: angle 0, the default axis
        aa.angle = 0;
        return aa;
    }
    if (aa.angle > kPi - 1e-6) {   // a turn near pi: the antisymmetric part vanishes; the axis is the fixed direction of R
        const double d[3] = {r[0], r[4], r[8]};
        int best = d[1] > d[0] ? 1 : 0;
        if (d[2] > d[best]) best = 2;
        V3 a{0, 0, 0};
        a[static_cast<size_t>(best)] = std::sqrt(std::max(0.0, (d[static_cast<size_t>(best)] + 1) / 2));
        for (int j = 0; j < 3; ++j)   // the other components' signs from r_best_j = 2 a_best a_j
            if (j != best) a[static_cast<size_t>(j)] = std::fabs(a[static_cast<size_t>(best)]) > 1e-9 ? r[static_cast<size_t>(best * 3 + j)] / (2 * a[static_cast<size_t>(best)]) : 0;
        const double l = len3(a);
        aa.axis = l > 1e-9 ? mul(a, 1 / l) : V3{1, 0, 0};
        return aa;
    }
    const double s = 2 * std::sin(aa.angle);
    aa.axis = {(r[7] - r[5]) / s, (r[2] - r[6]) / s, (r[3] - r[1]) / s};
    return aa;
}

Mat3 rotationOf(const AxisAngle& aa) {
    const double l = len3(aa.axis);
    const V3 k = l > 0 ? mul(aa.axis, 1 / l) : V3{0, 0, 1};
    const double c = std::cos(aa.angle), s = std::sin(aa.angle), oc = 1 - c;
    return {c + k[0] * k[0] * oc,        k[0] * k[1] * oc - k[2] * s, k[0] * k[2] * oc + k[1] * s,
            k[1] * k[0] * oc + k[2] * s, c + k[1] * k[1] * oc,        k[1] * k[2] * oc - k[0] * s,
            k[2] * k[0] * oc - k[1] * s, k[2] * k[1] * oc + k[0] * s, c + k[2] * k[2] * oc};
}

Mat3 poseRotation(const V3& rotationOffsetDeg, double t) {
    const AxisAngle aa = axisAngleOf(scene::rotationFromAngles(rotationOffsetDeg));
    return rotationOf({aa.axis, t * aa.angle});
}

V3 posePoint(const V3& v, const V3& pivot, const V3& positionOffset, const V3& rotationOffsetDeg, double t) {
    const V3 w = {v[0] + t * positionOffset[0] - pivot[0], v[1] + t * positionOffset[1] - pivot[1], v[2] + t * positionOffset[2] - pivot[2]};
    return add(pivot, scene::apply3(poseRotation(rotationOffsetDeg, t), w));
}

V3 mapPositionOffset(const V3& T, const Mat3& m) {
    return scene::apply3(m, T);
}

V3 mapRotationOffset(const V3& rotationOffsetDeg, const Mat3& m) {
    const AxisAngle aa = axisAngleOf(scene::rotationFromAngles(rotationOffsetDeg));
    V3 a = scene::apply3(m, aa.axis);
    const double l = len3(a);
    if (l > 1e-12) a = mul(a, 1 / l);
    const double angle = det3(m) < 0 ? -aa.angle : aa.angle;
    return anglesFromRotation(rotationOf({a, angle}));
}

namespace {

// Is m a positive uniform scale (the identity of a pure move included)? Such a map leaves a turn as it is, so the stored text is not rewritten
// (a round trip through anglesFromRotation would turn "0 270 0" into "0 -90 0").
bool uniformPositiveScale(const Mat3& m) {
    const double s = m[0];
    if (s <= 0) return false;
    const double eps = 1e-9 * std::max(1.0, s);
    return std::fabs(m[4] - s) < eps && std::fabs(m[8] - s) < eps && std::fabs(m[1]) < eps && std::fabs(m[2]) < eps && std::fabs(m[3]) < eps &&
           std::fabs(m[5]) < eps && std::fabs(m[6]) < eps && std::fabs(m[7]) < eps;
}

} // namespace

core::Entity mapEntityOffsets(const core::Entity& e, const Mat3& m, const core::EntityDefinitions* defs) {
    if (!defs) return e;
    const bool keepsTurns = uniformPositiveScale(m);
    const bool identity = keepsTurns && std::fabs(m[0] - 1) < 1e-12;
    const core::EntClass* cls = defs->find(e.classname);
    if (!cls) return e;
    core::Entity out = e;
    for (const core::EntKey& k : cls->keys) {
        const OffsetKind kind = offsetKind(k.type);
        if (kind == OffsetKind::None || identity || (kind == OffsetKind::Rotation && keepsTurns)) continue;
        const auto it = out.keyvalues.find(k.key);
        if (it == out.keyvalues.end()) continue;
        const auto parts = parseVec3(it->second);
        if (!parts[0] || !parts[1] || !parts[2]) continue;   // not three numbers: left as it is
        const V3 v{*parts[0], *parts[1], *parts[2]};
        const V3 next = kind == OffsetKind::Position ? mapPositionOffset(v, m) : mapRotationOffset(v, m);
        out.keyvalues[k.key] = formatNumber(next[0]) + " " + formatNumber(next[1]) + " " + formatNumber(next[2]);
    }
    return out;
}

} // namespace native::tools
