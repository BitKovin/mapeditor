// tools/measure -- see measure.h.
#include "tools/measure.h"

#include <cmath>
#include <cstdio>

namespace native::tools {

Measurement measure(const core::Vec3& a, const core::Vec3& b) {
    Measurement m;
    m.dx = b.x - a.x;
    m.dy = b.y - a.y;
    m.dz = b.z - a.z;
    m.distance = std::sqrt(m.dx * m.dx + m.dy * m.dy + m.dz * m.dz);
    m.ground = std::sqrt(m.dx * m.dx + m.dz * m.dz);
    return m;
}

std::string measureText(const Measurement& m) {
    char buf[200];
    // -0.00 would read oddly: a tiny negative delta is shown as 0.00
    const auto z = [](double v) { return std::fabs(v) < 0.005 ? 0.0 : v; };
    std::snprintf(buf, sizeof buf, "%.2f m   dX %.2f   dY %.2f (up)   dZ %.2f   ground %.2f m", m.distance, z(m.dx), z(m.dy), z(m.dz), m.ground);
    return buf;
}

std::vector<float> scaleFigureLines(const core::Vec3& feet, const core::Vec3& right, double width, double height) {
    const double len = std::sqrt(right.x * right.x + right.z * right.z);
    const core::Vec3 r = len > 1e-9 ? core::Vec3{right.x / len, 0, right.z / len} : core::Vec3{1, 0, 0};
    std::vector<float> out;
    const auto at = [&](double side, double up) {   // side: in half widths, up: in heights
        return core::Vec3{feet.x + r.x * side * width * 0.5, feet.y + up * height, feet.z + r.z * side * width * 0.5};
    };
    const auto line = [&](const core::Vec3& a, const core::Vec3& b) {
        for (const core::Vec3& p : {a, b}) {
            out.push_back(static_cast<float>(p.x));
            out.push_back(static_cast<float>(p.y));
            out.push_back(static_cast<float>(p.z));
        }
    };
    // head: an octagon from 0.82 to 1.0 of the height
    constexpr int kSides = 8;
    const double radius = height * 0.09;
    const auto head = [&](int i) {
        const double a = i * 6.283185307179586 / kSides;
        const core::Vec3 c = at(0, 0.91);
        return core::Vec3{c.x + r.x * radius * std::sin(a), c.y + radius * std::cos(a), c.z + r.z * radius * std::sin(a)};
    };
    for (int i = 0; i < kSides; ++i) line(head(i), head(i + 1));
    line(at(0, 0.82), at(0, 0.45));       // torso
    line(at(-1, 0.75), at(1, 0.75));      // shoulders
    line(at(-1, 0.75), at(-1, 0.42));     // arms
    line(at(1, 0.75), at(1, 0.42));
    line(at(0, 0.45), at(-0.55, 0));      // legs
    line(at(0, 0.45), at(0.55, 0));
    const double half = width * 0.5;      // footprint
    const core::Vec3 q[4] = {{feet.x - half, feet.y, feet.z - half}, {feet.x + half, feet.y, feet.z - half}, {feet.x + half, feet.y, feet.z + half}, {feet.x - half, feet.y, feet.z + half}};
    for (int i = 0; i < 4; ++i) line(q[i], q[(i + 1) % 4]);
    return out;
}

} // namespace native::tools
