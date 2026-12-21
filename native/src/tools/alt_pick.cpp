// tools/alt_pick -- see alt_pick.h.
#include "tools/alt_pick.h"

#include <algorithm>
#include <cmath>

namespace native::tools {

namespace {

double dot(const core::Vec3& a, const core::Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
core::Vec3 cross(const core::Vec3& a, const core::Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

bool usable(const core::Brush& b, const core::BrushFace& f) {
    if (f.loop.size() < 3) return false;
    for (uint32_t i : f.loop)
        if (i >= b.vertices.size()) return false;
    return true;
}

// The distance along the ray to the triangle (either side), or a negative number.
double rayTriangle(const core::Vec3& o, const core::Vec3& d, const core::Vec3& a, const core::Vec3& b, const core::Vec3& c) {
    const core::Vec3 e1 = b - a, e2 = c - a, p = cross(d, e2);
    const double det = dot(e1, p);
    if (std::fabs(det) < 1e-12) return -1;
    const core::Vec3 s = o - a;
    const double u = dot(s, p) / det;
    if (u < -1e-9 || u > 1 + 1e-9) return -1;
    const core::Vec3 q = cross(s, e1);
    const double v = dot(d, q) / det;
    if (v < -1e-9 || u + v > 1 + 1e-9) return -1;
    return dot(e2, q) / det;
}

} // namespace

std::optional<AltFacePick> pickAltFace(const std::vector<const core::Brush*>& brushes, const core::Vec3& origin, const core::Vec3& dir,
                                       const ScreenOfPoint& screen, double px, double py, double radius) {
    // 1. under the pointer
    std::optional<AltFacePick> front, back;
    double frontT = 0, backT = 0;
    for (size_t i = 0; i < brushes.size(); ++i) {
        const core::Brush& b = *brushes[i];
        for (const core::BrushFace& f : b.faces) {
            if (!usable(b, f)) continue;
            double t = -1;
            for (size_t k = 1; k + 1 < f.loop.size() && t < 0; ++k)
                t = rayTriangle(origin, dir, b.vertices[f.loop[0]], b.vertices[f.loop[k]], b.vertices[f.loop[k + 1]]);
            if (t < 0) continue;
            const bool towards = dot(b.faceNormal(f), dir) < -1e-9;
            auto& best = towards ? front : back;
            double& bestT = towards ? frontT : backT;
            if (!best || t < bestT) {
                best = AltFacePick{i, f.id, false};
                bestT = t;
            }
        }
    }
    if (front) return front;
    if (back) return back;

    // 2. beside the outline: the nearest edge on screen; of the faces that share it, the one turned to the pointer's side
    std::optional<AltFacePick> best;
    double bestDistance = radius, bestSide = -2;
    const double dd = std::max(1e-12, dot(dir, dir));
    for (size_t i = 0; i < brushes.size(); ++i) {
        const core::Brush& b = *brushes[i];
        for (const core::BrushFace& f : b.faces) {
            if (!usable(b, f)) continue;
            const core::Vec3 n = b.faceNormal(f);
            for (size_t k = 0; k < f.loop.size(); ++k) {
                const core::Vec3 a = b.vertices[f.loop[k]], c = b.vertices[f.loop[(k + 1) % f.loop.size()]];
                const auto sa = screen(a), sc = screen(c);
                if (!sa || !sc) continue;
                const double ex = (*sc)[0] - (*sa)[0], ey = (*sc)[1] - (*sa)[1], len = ex * ex + ey * ey;
                const double s = len > 1e-12 ? std::clamp(((px - (*sa)[0]) * ex + (py - (*sa)[1]) * ey) / len, 0.0, 1.0) : 0.0;
                const double distance = std::hypot(px - ((*sa)[0] + ex * s), py - ((*sa)[1] + ey * s));
                if (distance > bestDistance + 0.5) continue;
                // the direction from the edge to the pointer, in the plane facing the viewer
                const core::Vec3 q = a + (c - a) * s;
                const core::Vec3 at = origin + dir * (dot(q - origin, dir) / dd);
                const core::Vec3 out = at - q;
                const double ol = std::sqrt(dot(out, out));
                const double side = ol > 1e-12 ? dot(n, out) / ol : 0.0;
                if (best && distance > bestDistance - 0.5 && side <= bestSide) continue;   // as near: the face more to that side wins
                best = AltFacePick{i, f.id, true};
                bestDistance = std::min(distance, bestDistance);
                bestSide = side;
            }
        }
    }
    return best;
}

} // namespace native::tools
