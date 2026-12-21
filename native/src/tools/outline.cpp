// tools/outline -- see outline.h.
#include "tools/outline.h"

#include <algorithm>
#include <cmath>

#include "tools/mesh/ops.h"

namespace native::tools {

namespace {

constexpr double kEps = 1e-9;

double cross(const Point2& o, const Point2& a, const Point2& b) { return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]); }

double signedArea(const std::vector<Point2>& p) {
    double s = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const Point2 &a = p[i], &b = p[(i + 1) % p.size()];
        s += a[0] * b[1] - b[0] * a[1];
    }
    return s / 2;
}

bool onSegment(const Point2& a, const Point2& b, const Point2& p) {
    return std::fabs(cross(a, b, p)) < kEps && p[0] >= std::min(a[0], b[0]) - kEps && p[0] <= std::max(a[0], b[0]) + kEps && p[1] >= std::min(a[1], b[1]) - kEps &&
           p[1] <= std::max(a[1], b[1]) + kEps;
}

bool segmentsCross(const Point2& a, const Point2& b, const Point2& c, const Point2& d) {
    const double d1 = cross(c, d, a), d2 = cross(c, d, b), d3 = cross(a, b, c), d4 = cross(a, b, d);
    if (((d1 > kEps && d2 < -kEps) || (d1 < -kEps && d2 > kEps)) && ((d3 > kEps && d4 < -kEps) || (d3 < -kEps && d4 > kEps))) return true;
    return onSegment(c, d, a) || onSegment(c, d, b) || onSegment(a, b, c) || onSegment(a, b, d);
}

bool isSimple(const std::vector<Point2>& p) {
    const size_t n = p.size();
    for (size_t i = 0; i < n; ++i) {
        if (std::hypot(p[i][0] - p[(i + 1) % n][0], p[i][1] - p[(i + 1) % n][1]) < 1e-6) return false;
        for (size_t j = i + 1; j < n; ++j) {
            if (j == i + 1 || (i == 0 && j == n - 1)) continue;   // neighbours share a point
            if (segmentsCross(p[i], p[(i + 1) % n], p[j], p[(j + 1) % n])) return false;
        }
    }
    return true;
}

// Points in the middle of a straight side are dropped, the order made counter-clockwise.
std::vector<Point2> tidyOutline(std::vector<Point2> p) {
    if (signedArea(p) < 0) std::reverse(p.begin(), p.end());
    for (size_t i = 0; p.size() > 3 && i < p.size();) {
        const size_t n = p.size();
        if (std::fabs(cross(p[(i + n - 1) % n], p[i], p[(i + 1) % n])) < kEps) p.erase(p.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
    return p;
}

} // namespace

bool isConvexOutline(const std::vector<Point2>& outline) {
    if (outline.size() < 3) return false;
    const std::vector<Point2> p = tidyOutline(outline);
    for (size_t i = 0; i < p.size(); ++i)
        if (cross(p[i], p[(i + 1) % p.size()], p[(i + 2) % p.size()]) < -kEps) return false;
    return true;
}

std::string outlineProblem(const std::vector<Point2>& outline, bool convexOnly) {
    if (outline.size() < 3) return "Place at least three points";
    bool area = false;
    for (size_t i = 2; i < outline.size() && !area; ++i) area = std::fabs(cross(outline[0], outline[1], outline[i])) > 1e-6;
    if (!area) return "The points are on one line";
    if (!isSimple(outline)) return "The outline crosses itself";
    if (convexOnly && !isConvexOutline(outline)) return "The outline is concave: Ctrl+Enter splits it into convex brushes";
    return {};
}

std::vector<std::vector<Point2>> splitConvex(const std::vector<Point2>& outline) {
    if (!outlineProblem(outline, false).empty()) return {};
    std::vector<Point2> rest = tidyOutline(outline);
    std::vector<std::vector<Point2>> pieces;
    while (rest.size() > 3) {   // cut off ears
        const size_t n = rest.size();
        bool cut = false;
        for (size_t i = 0; i < n && !cut; ++i) {
            const Point2 &a = rest[(i + n - 1) % n], &b = rest[i], &c = rest[(i + 1) % n];
            if (cross(a, b, c) <= kEps) continue;
            bool empty = true;
            for (size_t j = 0; j < n && empty; ++j) {
                if (j == i || j == (i + n - 1) % n || j == (i + 1) % n) continue;
                empty = !(cross(a, b, rest[j]) >= -kEps && cross(b, c, rest[j]) >= -kEps && cross(c, a, rest[j]) >= -kEps);
            }
            if (!empty) continue;
            pieces.push_back({a, b, c});
            rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
            cut = true;
        }
        if (!cut) return {};
    }
    pieces.push_back(rest);
    // join neighbours while the union stays convex
    for (bool joined = true; joined;) {
        joined = false;
        for (size_t x = 0; x < pieces.size() && !joined; ++x)
            for (size_t y = x + 1; y < pieces.size() && !joined; ++y) {
                const std::vector<Point2> &A = pieces[x], &B = pieces[y];
                for (size_t i = 0; i < A.size() && !joined; ++i)
                    for (size_t j = 0; j < B.size() && !joined; ++j) {
                        if (A[i] != B[(j + 1) % B.size()] || A[(i + 1) % A.size()] != B[j]) continue;   // the shared side, run both ways
                        std::vector<Point2> u;
                        for (size_t k = 1; k <= A.size(); ++k) u.push_back(A[(i + k) % A.size()]);       // from the side's end round to its start
                        for (size_t k = 2; k < B.size(); ++k) u.push_back(B[(j + k) % B.size()]);
                        if (!isConvexOutline(u)) continue;
                        pieces[x] = tidyOutline(u);
                        pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(y));
                        joined = true;
                    }
            }
    }
    return pieces;
}

std::optional<core::Brush> prismFromOutline(const std::string& id, const std::vector<core::Vec3>& outline, const core::Vec3& normal, double height, const std::string& texture) {
    const size_t k = outline.size();
    if (k < 3 || std::fabs(height) < 1e-4) return std::nullopt;
    core::Brush b;
    b.id = id;
    b.vertices = outline;
    for (const core::Vec3& p : outline) b.vertices.push_back(p + normal * height);
    for (core::Vec3& v : b.vertices)
        for (double* c : {&v.x, &v.y, &v.z}) {
            *c = std::round(*c * 1e6) / 1e6;
            if (*c == 0) *c = 0;
        }
    const auto face = [&](uint32_t fid, std::vector<uint32_t> loop) {
        core::BrushFace f;
        f.id = fid;
        f.loop = std::move(loop);
        f.texture = texture;
        b.faces.push_back(std::move(f));
    };
    std::vector<uint32_t> bottom, top;
    for (size_t i = 0; i < k; ++i) {
        bottom.push_back(static_cast<uint32_t>(k - 1 - i));
        top.push_back(static_cast<uint32_t>(k + i));
    }
    face(0, std::move(bottom));
    face(1, std::move(top));
    for (size_t i = 0; i < k; ++i) {
        const size_t j = (i + 1) % k;
        face(static_cast<uint32_t>(2 + i), {static_cast<uint32_t>(i), static_cast<uint32_t>(j), static_cast<uint32_t>(k + j), static_cast<uint32_t>(k + i)});
    }
    if (b.signedVolume() < 0)
        for (core::BrushFace& f : b.faces) std::reverse(f.loop.begin(), f.loop.end());
    if (!mesh::isProperSolid(b)) return std::nullopt;
    return b;
}

} // namespace native::tools
