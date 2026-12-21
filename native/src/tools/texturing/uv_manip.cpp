// tools/texturing/uv_manip -- see uv_manip.h.
#include "tools/texturing/uv_manip.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace native::tools::tex {

namespace tp = core::texplan;

namespace {

constexpr double kPi = 3.14159265358979323846;

V3 add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 mul(const V3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V3 unit(const V3& a) {
    const double l = std::sqrt(dot(a, a));
    return l > 1e-12 ? mul(a, 1 / l) : a;
}
double snapTo(double v, double step) { return step > 0 ? std::round(v / step) * step : v; }

std::vector<V3> corners(const core::Brush& b, const core::BrushFace& f) {
    std::vector<V3> out;
    for (uint32_t i : f.loop)
        if (i < b.vertices.size()) out.push_back(tp::v3(b.vertices[i]));
    return out;
}

bool samePlane(const V3& na, const V3& pa, const V3& nb, const V3& pb) {
    const V3 d = sub(na, nb);
    return dot(d, d) <= 1e-8 && std::fabs(dot(na, sub(pb, pa))) <= 1e-3;
}

bool sameParameters(const Projection& a, const Projection& b) {
    const auto close = [](double x, double y) { return std::fabs(x - y) < 1e-9; };
    if (a.kind != b.kind || !close(a.scale[0], b.scale[0]) || !close(a.scale[1], b.scale[1]) || !close(a.rotate, b.rotate) || !close(a.shear, b.shear)) return false;
    if (a.basis.has_value() != b.basis.has_value()) return false;
    if (a.basis)
        for (size_t i = 0; i < 2; ++i)
            for (size_t k = 0; k < 3; ++k)
                if (!close((*a.basis)[i][k], (*b.basis)[i][k])) return false;
    return true;
}

// Two faces continue each other across an edge: the same two points, and the same texture point there (whole repeats apart at most).
bool continuous(const core::Brush& a, const core::BrushFace& fa, const core::Brush& b, const core::BrushFace& fb, const InfoFn& info) {
    if (fa.texture != fb.texture) return false;
    const std::vector<V3> pa = corners(a, fa), pb = corners(b, fb);
    const auto ua = tp::faceUvAt(a, fa, info), ub = tp::faceUvAt(b, fb, info);
    std::vector<V3> shared;
    for (const V3& p : pa)
        for (const V3& q : pb) {
            const V3 d = sub(p, q);
            if (dot(d, d) < 1e-8) {
                shared.push_back(p);
                break;
            }
        }
    if (shared.size() < 2) return false;
    const V2 x = ua(shared[0]), y = ub(shared[0]);
    const V2 whole{std::round(x[0] - y[0]), std::round(x[1] - y[1])};
    for (size_t i = 0; i < 2; ++i) {
        const V2 s = ua(shared[i]), t = ub(shared[i]);
        if (std::fabs(s[0] - t[0] - whole[0]) > 1e-3 || std::fabs(s[1] - t[1] - whole[1]) > 1e-3) return false;
    }
    return true;
}

} // namespace

std::optional<UvPlane> uvPlaneOf(const doc::DocumentVersion& d, const FaceRef& ref, const InfoFn& info) {
    const core::Brush* b = findBrushOf(d, ref);
    const core::BrushFace* f = findFace(d, ref);
    if (!b || !f || f->loop.size() < 3) return std::nullopt;
    UvPlane out;
    out.normal = tp::faceNormalOf(*b, *f);
    const std::vector<V3> pts = corners(*b, *f);
    if (pts.size() < 3) return std::nullopt;
    out.origin = pts[0];
    out.t1 = unit(sub(pts[1], pts[0]));
    out.t2 = cross(out.normal, out.t1);
    out.projection = projectionOfFace(*f, info);
    out.texels = surfaceBasis(*f, info).texels;
    return out;
}

V2 placedAt(const UvPlane& plane, const V3& world) { return placedCoords(plane.normal, world, plane.projection); }

V2 uvAt(const UvPlane& plane, const Projection& p, const V3& world) {
    const V2 c = placedCoords(plane.normal, world, p);
    return {c[0] / p.scale[0] + p.shift[0], c[1] / p.scale[1] + p.shift[1]};
}

std::optional<V3> worldAt(const UvPlane& plane, const V2& c) {
    const V2 o = placedAt(plane, plane.origin), a = placedAt(plane, add(plane.origin, plane.t1)), b = placedAt(plane, add(plane.origin, plane.t2));
    const double m00 = a[0] - o[0], m10 = a[1] - o[1], m01 = b[0] - o[0], m11 = b[1] - o[1];
    const double det = m00 * m11 - m01 * m10;
    if (std::fabs(det) < 1e-9) return std::nullopt;
    const double x = c[0] - o[0], y = c[1] - o[1];
    return add(plane.origin, add(mul(plane.t1, (x * m11 - m01 * y) / det), mul(plane.t2, (m00 * y - x * m10) / det)));
}

std::optional<V3> UvBox::handle(const UvPlane& plane, int u, int v) const {
    const V2 c{u < 0 ? lo[0] : u > 0 ? hi[0] : (lo[0] + hi[0]) / 2, v < 0 ? lo[1] : v > 0 ? hi[1] : (lo[1] + hi[1]) / 2};
    return worldAt(plane, c);
}

std::optional<UvBox> uvBox(const doc::DocumentVersion& d, const UvPlane& plane, const std::vector<FaceRef>& faces) {
    UvBox box;
    box.lo = {1e300, 1e300};
    box.hi = {-1e300, -1e300};
    for (const FaceRef& ref : faces) {
        const core::Brush* b = findBrushOf(d, ref);
        const core::BrushFace* f = findFace(d, ref);
        if (!b || !f) continue;
        const std::vector<V3> pts = corners(*b, *f);
        if (pts.empty() || !samePlane(plane.normal, plane.origin, tp::faceNormalOf(*b, *f), pts[0])) continue;   // the box lies in the plane
        for (const V3& q : pts) {
            const V2 c = placedAt(plane, q);
            for (size_t k = 0; k < 2; ++k) {
                box.lo[k] = std::min(box.lo[k], c[k]);
                box.hi[k] = std::max(box.hi[k], c[k]);
            }
        }
    }
    if (box.lo[0] > box.hi[0]) return std::nullopt;
    const auto centre = worldAt(plane, {(box.lo[0] + box.hi[0]) / 2, (box.lo[1] + box.hi[1]) / 2});
    if (!centre) return std::nullopt;
    box.centre = *centre;
    return box;
}

Projection uvDrag(const UvPlane& plane, const UvBox& box, const UvGrab& grab, const V3& from, const V3& to, const UvModifiers& mods, std::string* readout) {
    const Projection& p = plane.projection;
    Projection out = p;
    char text[64] = {};
    // keeps the texture point of `fixed` where it is, for the new scale / rotation of `out`
    const auto pin = [&](const V3& fixed) {
        const V2 was = uvAt(plane, p, fixed), c = placedCoords(plane.normal, fixed, out);
        out.shift = {was[0] - c[0] / out.scale[0], was[1] - c[1] / out.scale[1]};
    };
    if (grab.kind == UvGrabKind::Shift) {
        const V2 a = placedAt(plane, from), b = placedAt(plane, to);
        const double step = mods.free ? 0 : mods.fine ? 0.125 : 1;
        V2 texels{};
        for (size_t k = 0; k < 2; ++k) {
            texels[k] = snapTo((a[k] - b[k]) / p.scale[k] * plane.texels[k], step);   // the texture follows the pointer
            out.shift[k] = p.shift[k] + texels[k] / plane.texels[k];
        }
        std::snprintf(text, sizeof text, "shift %.3g, %.3g px", texels[0], texels[1]);
    } else if (grab.kind == UvGrabKind::Rotate) {
        const V3 a = sub(from, box.centre), b = sub(to, box.centre);
        double degrees = std::atan2(dot(cross(a, b), plane.normal), dot(a, b)) * 180 / kPi;
        degrees = snapTo(degrees, mods.free ? 0 : mods.fine ? 1 : 15);
        // which way the parameter turns depends on the projection (and mirroring): take the one that carries the texture along with the pointer
        const double r = degrees * kPi / 180;
        const V3 at = add(box.centre, plane.t1), turned = add(box.centre, add(mul(plane.t1, std::cos(r)), mul(plane.t2, std::sin(r))));
        double best = 1e300;
        Projection picked = p;
        for (const double sign : {1.0, -1.0}) {
            out = p;
            out.rotate = p.rotate + sign * degrees;
            pin(box.centre);
            const V2 want = uvAt(plane, p, at), got = uvAt(plane, out, turned);
            const double error = std::hypot(want[0] - got[0], want[1] - got[1]);
            if (error < best) {
                best = error;
                picked = out;
            }
        }
        out = picked;
        out.rotate = std::remainder(out.rotate, 360.0);
        std::snprintf(text, sizeof text, "rotate %.3g", degrees);
    } else {
        const V2 a = placedAt(plane, from), b = placedAt(plane, to);
        V2 anchor{(box.lo[0] + box.hi[0]) / 2, (box.lo[1] + box.hi[1]) / 2};
        const int side[2] = {grab.u, grab.v};
        double factor[2] = {1, 1};
        for (size_t k = 0; k < 2; ++k) {
            if (side[k] == 0) continue;
            anchor[k] = side[k] > 0 ? box.lo[k] : box.hi[k];   // the opposite side stays
            if (std::fabs(a[k] - anchor[k]) < 1e-9) continue;
            double f = (b[k] - anchor[k]) / (a[k] - anchor[k]);
            f = snapTo(f, mods.free ? 0 : mods.fine ? 0.01 : 0.05);
            if (std::fabs(f) < 0.05) f = f < 0 ? -0.05 : 0.05;
            factor[k] = f;
        }
        if (mods.uniform) {
            const size_t lead = grab.u == 0 ? 1u : grab.v == 0 ? 0u : std::fabs(std::log(std::fabs(factor[0]))) >= std::fabs(std::log(std::fabs(factor[1]))) ? 0u : 1u;
            factor[0] = factor[1] = factor[lead];
        }
        out.scale = {p.scale[0] * factor[0], p.scale[1] * factor[1]};
        if (const auto fixed = worldAt(plane, anchor)) pin(*fixed);
        std::snprintf(text, sizeof text, "scale %.2f x %.2f", factor[0], factor[1]);
    }
    if (readout) *readout = text;
    return out;
}

std::vector<FaceRef> uvGroup(const doc::DocumentVersion& d, const FaceRef& primary, const std::vector<FaceRef>& targets, const InfoFn& info) {
    std::vector<FaceRef> group{primary};
    std::vector<bool> taken(targets.size(), false);
    for (size_t i = 0; i < targets.size(); ++i) taken[i] = targets[i] == primary;
    for (size_t g = 0; g < group.size(); ++g) {   // grows while faces are found
        const core::Brush* a = findBrushOf(d, group[g]);
        const core::BrushFace* fa = findFace(d, group[g]);
        if (!a || !fa) continue;
        const std::vector<V3> pa = corners(*a, *fa);
        for (size_t i = 0; i < targets.size(); ++i) {
            if (taken[i]) continue;
            const core::Brush* b = findBrushOf(d, targets[i]);
            const core::BrushFace* fb = findFace(d, targets[i]);
            if (!b || !fb) continue;
            const std::vector<V3> pb = corners(*b, *fb);
            if (pa.empty() || pb.empty()) continue;
            if (!samePlane(tp::faceNormalOf(*a, *fa), pa[0], tp::faceNormalOf(*b, *fb), pb[0]) && !continuous(*a, *fa, *b, *fb, info)) continue;
            taken[i] = true;
            group.push_back(targets[i]);
        }
    }
    return group;
}

BrushEdit uvEditGroup(const std::shared_ptr<const doc::DocumentVersion>& base, const FaceRef& primary, const std::vector<FaceRef>& group, const Projection& changed,
                      const InfoFn& info) {
    if (!base) return {};
    const auto plane = uvPlaneOf(*base, primary, info);
    if (!plane) return {};
    // the change in texture space, uv' = F(uv): measured on three points of the primary face's plane
    const V3 q[3] = {plane->origin, add(plane->origin, plane->t1), add(plane->origin, plane->t2)};
    V2 u[3], w[3];
    for (int i = 0; i < 3; ++i) {
        u[i] = uvAt(*plane, plane->projection, q[i]);
        w[i] = uvAt(*plane, changed, q[i]);
    }
    const double a = u[1][0] - u[0][0], b = u[2][0] - u[0][0], c = u[1][1] - u[0][1], e = u[2][1] - u[0][1];
    const double det = a * e - b * c;
    if (std::fabs(det) < 1e-12) return {};
    const auto F = [&](const V2& uv) {
        const double x = uv[0] - u[0][0], y = uv[1] - u[0][1];
        const double s = (x * e - b * y) / det, t = (a * y - x * c) / det;
        return V2{w[0][0] + s * (w[1][0] - w[0][0]) + t * (w[2][0] - w[0][0]), w[0][1] + s * (w[1][1] - w[0][1]) + t * (w[2][1] - w[0][1])};
    };
    const Projection first = plane->projection;
    const V3 firstNormal = plane->normal, firstOrigin = plane->origin;
    return mapFaces(base, group, "Edit texture", [&](const core::Brush& brush, const core::BrushFace& face) {
        const std::vector<V3> pts = corners(brush, face);
        if (pts.size() < 3 || pts.size() != face.loop.size()) return face;
        const auto drawn = tp::faceUvAt(brush, face, info);
        std::vector<V2> uvs;
        uvs.reserve(pts.size());
        for (const V3& p : pts) uvs.push_back(F(drawn(p)));
        const V3 n = tp::faceNormalOf(brush, face);
        const Projection own = projectionOfFace(face, info);
        Projection next = own;
        if (samePlane(firstNormal, firstOrigin, n, pts[0]) && sameParameters(own, first)) {   // the same kind of projection: its own shift
            next = changed;
            const V2 c = placedCoords(n, pts[0], changed);
            next.shift = {uvs[0][0] - c[0] / changed.scale[0], uvs[0][1] - c[1] / changed.scale[1]};
        } else if (const auto map = tp::affineFromCorners(pts, uvs, n)) {
            const V3 gu{map->u[0], map->u[1], map->u[2]}, gv{map->v[0], map->v[1], map->v[2]};
            if (const auto fitted = projectionFromAffine(n, gu, gv, map->u[3], map->v[3])) next = *fitted;
        }
        return withProjectionUvs(face, next, uvs);
    });
}

BrushEdit wrapTexture(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, bool sphere, const InfoFn& info) {
    if (!base) return {};
    constexpr double kTau = 6.283185307179586;
    const std::vector<FaceRef> targets = faceTargets(*base, sels);
    V3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    std::vector<V3> all;
    Projection first;
    bool haveFirst = false;
    for (const FaceRef& ref : targets) {
        const core::Brush* brush = findBrushOf(*base, ref);
        const core::BrushFace* face = findFace(*base, ref);
        if (!brush || !face) continue;
        if (!haveFirst) first = projectionOfFace(*face, info), haveFirst = true;
        for (const V3& p : corners(*brush, *face)) {
            all.push_back(p);
            for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
        }
    }
    if (all.empty()) return {};
    const V3 mid{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
    double radius = 0;
    for (const V3& p : all)
        radius += sphere ? std::sqrt(dot(sub(p, mid), sub(p, mid))) : std::hypot(p[0] - mid[0], p[2] - mid[2]);
    radius /= static_cast<double>(all.size());
    const double scaleU = std::fabs(first.scale[0]) > 1e-6 ? std::fabs(first.scale[0]) : 1.0;
    const double scaleV = std::fabs(first.scale[1]) > 1e-6 ? std::fabs(first.scale[1]) : 1.0;
    const double repeatsU = std::max(1.0, std::round(kTau * radius / scaleU));
    const double repeatsV = std::max(1.0, std::round(kTau / 2 * radius / scaleV));

    return mapFaces(base, targets, sphere ? "Spherical mapping" : "Cylindrical mapping", [&](const core::Brush& brush, const core::BrushFace& face) {
        const std::vector<V3> pts = corners(brush, face);
        if (pts.size() < 3 || pts.size() != face.loop.size()) return face;
        const V3 n = tp::faceNormalOf(brush, face);
        if (!sphere && std::fabs(n[1]) > 0.95) return face;   // a cap
        V3 centre{0, 0, 0};
        for (const V3& p : pts) centre = add(centre, p);
        centre = mul(centre, 1.0 / static_cast<double>(pts.size()));
        const double off = std::hypot(centre[0] - mid[0], centre[2] - mid[2]);
        const double at = off > 1e-9 ? std::atan2(centre[0] - mid[0], centre[2] - mid[2]) : std::atan2(n[0], n[2]);
        std::vector<V2> uvs;
        uvs.reserve(pts.size());
        for (const V3& p : pts) {
            const double x = p[0] - mid[0], y = p[1] - mid[1], z = p[2] - mid[2];
            const double flat = std::hypot(x, z);
            double turn = flat > 1e-9 ? std::atan2(x, z) : at;   // a pole has no angle of its own: the face's
            turn = at + std::remainder(turn - at, kTau);         // one face never straddles the seam
            const double u = turn / kTau * repeatsU;
            const double v = sphere ? -std::atan2(y, flat) / (kTau / 2) * repeatsV : -p[1] / scaleV;
            uvs.push_back({u, v});
        }
        Projection next = projectionOfFace(face, info);
        if (const auto map = tp::affineFromCorners(pts, uvs, n)) {
            const V3 gu{map->u[0], map->u[1], map->u[2]}, gv{map->v[0], map->v[1], map->v[2]};
            if (const auto fitted = projectionFromAffine(n, gu, gv, map->u[3], map->v[3])) next = *fitted;
        }
        return withProjectionUvs(face, next, uvs);
    });
}

} // namespace native::tools::tex
