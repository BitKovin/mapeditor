// Baked visibility of the rBSP export (VISIBILITY_REWRITE.md).
#include "core/bsp_vis.h"
#include "core/lighting_classes.h"
#include "core/parallel.h"
#include "core/raytrace.h"
#include "gpu_bake.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <future>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <tuple>
#include <unordered_map>

namespace core {

namespace {

using Clock = std::chrono::steady_clock;
double secondsSince(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

constexpr double kPi = 3.14159265358979323846;

// Deterministic random numbers: a hash of three integers (the shaders repeat hashBits exactly).
uint32_t hashBits(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}
double hash01(uint32_t a, uint32_t b, uint32_t c) { return (hashBits(a, b, c) >> 8) * (1.0 / 16777216.0); }
uint32_t hash32(uint32_t a, uint32_t b, uint32_t c) { return hashBits(a, b, c); }

struct Rng {
    uint32_t a, b, n = 0;
    double next() { return hash01(a, b, n++); }
};

using Poly = std::vector<Vec3>;
struct HS { Vec3 n; double d = 0; };  // inside: n . p <= d

// The part of the polygon with n . p <= d.
Poly clipPoly(const Poly& p, const Vec3& n, double d) {
    Poly out;
    if (p.empty()) return out;
    out.reserve(p.size() + 2);
    for (size_t i = 0; i < p.size(); ++i) {
        const Vec3& a = p[i];
        const Vec3& b = p[(i + 1) % p.size()];
        const double da = n.dot(a) - d, db = n.dot(b) - d;
        if (da <= 0) out.push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) out.push_back(a + (b - a) * (da / (da - db)));
    }
    return out;
}

double polyArea(const Poly& p) {
    Vec3 s;
    for (size_t i = 0; i < p.size(); ++i) s = s + p[i].cross(p[(i + 1) % p.size()]);
    return 0.5 * s.length();
}

struct Basis { Vec3 u, v; };
Basis basisOf(const Vec3& n) {
    const Vec3 helper = std::fabs(n.x) < 0.6 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const Vec3 u = n.cross(helper).normalized();
    return {u, n.cross(u)};
}

// The polygon each side of a convex region occupies (empty: it does not touch the region). The region lies within `half` of `center` on every axis.
std::vector<Poly> windingsOf(const std::vector<HS>& s, const Vec3& center, double half) {
    std::vector<Poly> out(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const Vec3& n = s[i].n;
        const Basis b = basisOf(n);
        const Vec3 c0 = center + n * (s[i].d - n.dot(center));
        Poly w = {c0 - b.u * half - b.v * half, c0 + b.u * half - b.v * half, c0 + b.u * half + b.v * half, c0 - b.u * half + b.v * half};
        for (size_t j = 0; j < s.size() && w.size() >= 3; ++j) {
            if (j == i) continue;
            if (s[j].n.dot(n) > 1 - 1e-9 && std::fabs(s[j].d - s[i].d) < 1e-7) {  // the same plane twice: only the first one keeps its polygon
                if (j < i) w.clear();
                continue;
            }
            w = clipPoly(w, s[j].n, s[j].d);
        }
        if (w.size() >= 3 && polyArea(w) > 1e-9) out[i] = std::move(w);
    }
    return out;
}

struct Geom {
    std::vector<HS> sides;
    std::vector<Poly> windows;  // parallel to sides
    std::vector<Vec3> verts;    // distinct corners
    Vec3 mn, mx, centroid;
    double volume = 0;
};

// Trims the sides that do not bound the region; false when it has no volume.
bool makeGeom(const std::vector<HS>& sides, const Vec3& center, double half, Geom& g) {
    const std::vector<Poly> w = windingsOf(sides, center, half);
    g = Geom{};
    double volume = 0;
    Vec3 sum;
    for (size_t i = 0; i < sides.size(); ++i) {
        if (w[i].empty()) continue;
        g.sides.push_back(sides[i]);
        g.windows.push_back(w[i]);
        volume += polyArea(w[i]) * (sides[i].d - sides[i].n.dot(center)) / 3.0;
        for (const Vec3& v : w[i]) {
            bool dup = false;
            for (const Vec3& u : g.verts) if (std::fabs(u.x - v.x) < 1e-6 && std::fabs(u.y - v.y) < 1e-6 && std::fabs(u.z - v.z) < 1e-6) { dup = true; break; }
            if (!dup) { g.verts.push_back(v); sum = sum + v; }
        }
    }
    if (g.sides.size() < 4 || volume <= 1e-9 || g.verts.size() < 4) return false;
    g.volume = volume;
    g.centroid = sum * (1.0 / double(g.verts.size()));
    g.mn = g.mx = g.verts[0];
    for (const Vec3& v : g.verts) {
        g.mn = {std::min(g.mn.x, v.x), std::min(g.mn.y, v.y), std::min(g.mn.z, v.z)};
        g.mx = {std::max(g.mx.x, v.x), std::max(g.mx.y, v.y), std::max(g.mx.z, v.z)};
    }
    return true;
}

// Whether the box touches the zone grown by `tol` (zones overlap or lie less than a metre apart: the cells must not leave a gap between them).
bool zoneHitsBox(const VisZone& z, const Vec3& a, const Vec3& b, double tol = 0) {
    if (a.x > z.mx.x + tol || b.x < z.mn.x - tol || a.y > z.mx.y + tol || b.y < z.mn.y - tol || a.z > z.mx.z + tol || b.z < z.mn.z - tol) return false;
    for (const auto& [n, d] : z.planes) {
        const double m = (n.x >= 0 ? a.x : b.x) * n.x + (n.y >= 0 ? a.y : b.y) * n.y + (n.z >= 0 ? a.z : b.z) * n.z;  // the smallest n . p over the box
        if (m > d + tol + 1e-6) return false;
    }
    return true;
}
constexpr double kNearZone = 64;     // m: a wall this close to a zone may cut a cell (the cells reach beyond the zone)
constexpr double kZoneBridge = 0.5;  // m: zones closer than twice this are one area

// ---- splitter walls ---------------------------------------------------------------------------------------------------------------------------

struct Splitter {
    Vec3 n;
    double d = 0;
    Vec3 mn{1e300, 1e300, 1e300}, mx{-1e300, -1e300, -1e300};
    std::vector<Poly> polys;
    struct Box { Vec3 mn, mx; };
    std::vector<Box> boxes;  // of the polygons
};

double hullWidth(std::vector<std::array<double, 2>> pts) {
    if (pts.size() < 3) return 0;
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return 0;
    auto cross = [](const std::array<double, 2>& o, const std::array<double, 2>& a, const std::array<double, 2>& b) {
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
    };
    std::vector<std::array<double, 2>> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0) --k;
        h[k++] = pts[i - 1];
    }
    h.resize(k - 1);
    if (h.size() < 3) return 0;
    double best = 1e300;
    for (size_t i = 0; i < h.size(); ++i) {
        const auto& a = h[i];
        const auto& b = h[(i + 1) % h.size()];
        const double len = std::hypot(b[0] - a[0], b[1] - a[1]);
        if (len < 1e-9) continue;
        double far = 0;
        for (const auto& p : h) far = std::max(far, std::fabs(cross(a, b, p)) / len);
        best = std::min(best, far);
    }
    return best == 1e300 ? 0 : best;
}

std::vector<Splitter> buildSplitters(const std::vector<LightSurface>& occ, const std::vector<VisZone>& zones, double minWidth) {
    std::map<std::array<long long, 4>, std::vector<size_t>> groups;
    for (size_t s = 0; s < occ.size(); ++s) {
        const LightSurface& su = occ[s];
        if (su.verts.size() < 3) continue;
        const Vec3 n = su.normal.normalized();
        const double d = n.dot(su.verts[0]);
        groups[{std::llround(n.x * 1e4), std::llround(n.y * 1e4), std::llround(n.z * 1e4), std::llround(d * 500)}].push_back(s);
    }
    std::vector<Splitter> out;
    for (const auto& [key, idx] : groups) {
        const Vec3 n = occ[idx[0]].normal.normalized();
        const double d = n.dot(occ[idx[0]].verts[0]);
        const Basis b = basisOf(n);
        struct Piece { size_t s; double u0, u1, v0, v1; };
        std::vector<Piece> pieces;
        for (size_t s : idx) {
            Piece p{s, 1e300, -1e300, 1e300, -1e300};
            for (const Vec3& v : occ[s].verts) {
                const double u = v.dot(b.u), w = v.dot(b.v);
                p.u0 = std::min(p.u0, u); p.u1 = std::max(p.u1, u);
                p.v0 = std::min(p.v0, w); p.v1 = std::max(p.v1, w);
            }
            pieces.push_back(p);
        }
        std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& c) { return a.u0 < c.u0 || (a.u0 == c.u0 && a.s < c.s); });
        std::vector<size_t> parent(pieces.size());
        std::iota(parent.begin(), parent.end(), size_t(0));
        std::function<size_t(size_t)> find = [&](size_t i) { while (parent[i] != i) { parent[i] = parent[parent[i]]; i = parent[i]; } return i; };
        constexpr double eps = 0.01;
        std::vector<size_t> active;
        for (size_t i = 0; i < pieces.size(); ++i) {
            active.erase(std::remove_if(active.begin(), active.end(), [&](size_t a) { return pieces[a].u1 < pieces[i].u0 - eps; }), active.end());
            for (size_t a : active)
                if (pieces[a].v1 >= pieces[i].v0 - eps && pieces[i].v1 >= pieces[a].v0 - eps) parent[find(a)] = find(i);
            active.push_back(i);
        }
        std::map<size_t, std::vector<size_t>> comps;
        for (size_t i = 0; i < pieces.size(); ++i) comps[find(i)].push_back(i);
        for (const auto& [root, members] : comps) {
            std::vector<std::array<double, 2>> pts;
            Splitter sp;
            sp.n = n;
            sp.d = d;
            bool relevant = false;
            for (size_t m : members) {
                const LightSurface& su = occ[pieces[m].s];
                Vec3 pmn{1e300, 1e300, 1e300}, pmx{-1e300, -1e300, -1e300};
                for (const Vec3& v : su.verts) {
                    pts.push_back({v.dot(b.u), v.dot(b.v)});
                    pmn = {std::min(pmn.x, v.x), std::min(pmn.y, v.y), std::min(pmn.z, v.z)};
                    pmx = {std::max(pmx.x, v.x), std::max(pmx.y, v.y), std::max(pmx.z, v.z)};
                }
                for (const VisZone& z : zones) if (zoneHitsBox(z, pmn, pmx, kNearZone)) { relevant = true; break; }
                sp.polys.push_back(su.verts);
                sp.boxes.push_back({pmn, pmx});
                sp.mn = {std::min(sp.mn.x, pmn.x), std::min(sp.mn.y, pmn.y), std::min(sp.mn.z, pmn.z)};
                sp.mx = {std::max(sp.mx.x, pmx.x), std::max(sp.mx.y, pmx.y), std::max(sp.mx.z, pmx.z)};
            }
            if (relevant && hullWidth(std::move(pts)) >= minWidth) out.push_back(std::move(sp));
        }
    }
    return out;
}

constexpr double kCoarse = 8;  // m: the lookup grids

uint64_t packKey(int64_t x, int64_t y, int64_t z) {
    constexpr int64_t off = int64_t(1) << 20;
    return (uint64_t(x + off) << 42) | (uint64_t(y + off) << 21) | uint64_t(z + off);
}
int64_t coarseOf(double v) { return static_cast<int64_t>(std::floor(v / kCoarse)); }

struct SplitterIndex {
    std::vector<Splitter> list;
    std::unordered_map<uint64_t, std::vector<int>> grid;
    void build() {
        for (size_t i = 0; i < list.size(); ++i) {
            const Splitter& s = list[i];
            for (const Poly& p : s.polys) {
                Vec3 a{1e300, 1e300, 1e300}, b{-1e300, -1e300, -1e300};
                for (const Vec3& v : p) {
                    a = {std::min(a.x, v.x), std::min(a.y, v.y), std::min(a.z, v.z)};
                    b = {std::max(b.x, v.x), std::max(b.y, v.y), std::max(b.z, v.z)};
                }
                for (int64_t x = coarseOf(a.x); x <= coarseOf(b.x); ++x)
                    for (int64_t y = coarseOf(a.y); y <= coarseOf(b.y); ++y)
                        for (int64_t z = coarseOf(a.z); z <= coarseOf(b.z); ++z) {
                            auto& v = grid[packKey(x, y, z)];
                            if (v.empty() || v.back() != int(i)) v.push_back(int(i));
                        }
            }
        }
    }
};

// area of the splitter's polygons inside the box
double splitterAreaIn(const Splitter& s, const Vec3& a, const Vec3& b) {
    double area = 0;
    for (size_t i = 0; i < s.polys.size(); ++i) {
        const Splitter::Box& o = s.boxes[i];
        if (o.mn.x > b.x || o.mx.x < a.x || o.mn.y > b.y || o.mx.y < a.y || o.mn.z > b.z || o.mx.z < a.z) continue;  // a wall may consist of thousands of faces
        Poly w = clipPoly(s.polys[i], {1, 0, 0}, b.x);
        w = clipPoly(w, {-1, 0, 0}, -a.x);
        w = clipPoly(w, {0, 1, 0}, b.y);
        w = clipPoly(w, {0, -1, 0}, -a.y);
        w = clipPoly(w, {0, 0, 1}, b.z);
        w = clipPoly(w, {0, 0, -1}, -a.z);
        if (w.size() >= 3) area += polyArea(w);
    }
    return area;
}

// Whether nothing blocks the way from p to q. The whole of it counts: cutting a little off the ends (as this did until 2026-12-22) takes points on both sides of a
// wall that lie close enough to it for neighbours.
bool segmentClear(const TriangleBvh& bvh, Vec3 p, Vec3 q) {
    const Vec3 d = q - p;
    return d.length() < 1e-6 || !bvh.occluded(p, d, 1.0);
}

// ---- cells ------------------------------------------------------------------------------------------------------------------------------------

using CellId = std::array<int, 3>;

// The cells (boxes of size c on a grid anchored at the origin) that touch a zone; false when there would be more than `limit` candidates.
bool enumerateCells(const std::vector<VisZone>& zones, const Vec3& c, size_t limit, std::vector<CellId>& out) {
    out.clear();
    double total = 0;
    const double t = kZoneBridge;
    for (const VisZone& z : zones) {
        const double nx = std::floor((z.mx.x + t) / c.x) - std::floor((z.mn.x - t) / c.x) + 1, ny = std::floor((z.mx.y + t) / c.y) - std::floor((z.mn.y - t) / c.y) + 1,
                     nz = std::floor((z.mx.z + t) / c.z) - std::floor((z.mn.z - t) / c.z) + 1;
        total += nx * ny * nz;
    }
    if (total > double(limit)) return false;
    for (const VisZone& z : zones)
        for (int k = int(std::floor((z.mn.z - t) / c.z)); k <= int(std::floor((z.mx.z + t) / c.z)); ++k)
            for (int j = int(std::floor((z.mn.y - t) / c.y)); j <= int(std::floor((z.mx.y + t) / c.y)); ++j)
                for (int i = int(std::floor((z.mn.x - t) / c.x)); i <= int(std::floor((z.mx.x + t) / c.x)); ++i) {
                    const Vec3 a{i * c.x, j * c.y, k * c.z};
                    if (zoneHitsBox(z, a, a + c, t)) out.push_back({i, j, k});
                }
    std::sort(out.begin(), out.end(), [](const CellId& p, const CellId& q) { return std::tie(p[2], p[1], p[0]) < std::tie(q[2], q[1], q[0]); });
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return true;
}

struct FragLeaf {
    Geom g;
    bool solid = true;
    std::vector<Vec3> pts;
};
struct FragNode { Vec3 n; double d = 0; int32_t child[2] = {0, 0}; Vec3 mn, mx; };
struct Frag {
    std::vector<FragNode> nodes;
    std::vector<FragLeaf> leaves;
    int32_t root = -1;  // >= 0 a node, < 0 leaf -(i + 1)
    bool ok = false;
};

// Sample points of a region: its corners, points on its boundary and inside; none inside a solid. No point at all = the region is solid.
// `cornersOnly`: stop at the first corner that is free; no point then only means that the corners do not tell.
void makeSamples(const Geom& g, const SolidSet* solids, int pool, Rng rng, std::vector<Vec3>& out, bool cornersOnly = false) {
    constexpr double pull = 0.01;
    SolidSet::Probe probe;
    auto valid = [&](const Vec3& p) { return !(solids && solids->inside(p, probe)); };
    const size_t half = cornersOnly ? 1 : size_t(std::max(2, pool / 2));
    for (const Vec3& v : g.verts) {
        if (out.size() >= half) break;
        Vec3 toC = g.centroid - v;
        const double l = toC.length();
        const Vec3 p = l > 2 * pull ? v + toC * (pull / l) : g.centroid;
        if (valid(p)) out.push_back(p);
    }
    if (cornersOnly) return;
    std::vector<double> cum;
    double total = 0;
    for (const Poly& w : g.windows) { total += polyArea(w); cum.push_back(total); }
    const int maxAttempts = std::max(8 * pool, 64);
    int attempts = 0;
    while (out.size() < half && attempts++ < maxAttempts && total > 0) {
        const double t = rng.next() * total;
        const size_t wi = size_t(std::lower_bound(cum.begin(), cum.end(), t) - cum.begin());
        if (wi >= g.windows.size()) continue;
        const Poly& w = g.windows[wi];
        // a random triangle of the fan, area weighted, and a random point of it
        std::vector<double> tc;
        double ta = 0;
        for (size_t i = 1; i + 1 < w.size(); ++i) { ta += 0.5 * (w[i] - w[0]).cross(w[i + 1] - w[0]).length(); tc.push_back(ta); }
        const double tt = rng.next() * ta;
        const size_t ti = std::min(size_t(std::lower_bound(tc.begin(), tc.end(), tt) - tc.begin()), tc.size() - 1);
        double r1 = rng.next(), r2 = rng.next();
        if (r1 + r2 > 1) { r1 = 1 - r1; r2 = 1 - r2; }
        const Vec3 p = w[0] + (w[ti + 1] - w[0]) * r1 + (w[ti + 2] - w[0]) * r2 - g.sides[wi].n * pull;
        if (valid(p)) out.push_back(p);
    }
    attempts = 0;
    while (out.size() < size_t(pool) && attempts++ < maxAttempts) {
        const Vec3 p{g.mn.x + rng.next() * (g.mx.x - g.mn.x), g.mn.y + rng.next() * (g.mx.y - g.mn.y), g.mn.z + rng.next() * (g.mx.z - g.mn.z)};
        bool in = true;
        for (const HS& s : g.sides) if (s.n.dot(p) > s.d - 0.005) { in = false; break; }
        if (in && valid(p)) out.push_back(p);
    }
}

// The occluding faces by coarse cell.
struct FaceIndex {
    const std::vector<LightSurface>* faces = nullptr;
    std::unordered_map<uint64_t, std::vector<int>> grid;
    void build(const std::vector<LightSurface>& list) {
        faces = &list;
        for (size_t i = 0; i < list.size(); ++i) {
            if (list[i].verts.size() < 3) continue;
            Vec3 a = list[i].verts[0], b = a;
            for (const Vec3& v : list[i].verts) {
                a = {std::min(a.x, v.x), std::min(a.y, v.y), std::min(a.z, v.z)};
                b = {std::max(b.x, v.x), std::max(b.y, v.y), std::max(b.z, v.z)};
            }
            for (int64_t x = coarseOf(a.x); x <= coarseOf(b.x); ++x)
                for (int64_t y = coarseOf(a.y); y <= coarseOf(b.y); ++y)
                    for (int64_t z = coarseOf(a.z); z <= coarseOf(b.z); ++z) grid[packKey(x, y, z)].push_back(int(i));
        }
    }
    // The faces that go through the region: which one, and the part of it inside.
    void inside(const Geom& g, std::vector<std::pair<int, Poly>>& out) const {
        out.clear();
        std::vector<int> ids;
        for (int64_t x = coarseOf(g.mn.x); x <= coarseOf(g.mx.x); ++x)
            for (int64_t y = coarseOf(g.mn.y); y <= coarseOf(g.mx.y); ++y)
                for (int64_t z = coarseOf(g.mn.z); z <= coarseOf(g.mx.z); ++z)
                    if (const auto it = grid.find(packKey(x, y, z)); it != grid.end()) ids.insert(ids.end(), it->second.begin(), it->second.end());
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        for (int i : ids) {
            Poly w = (*faces)[size_t(i)].verts;
            for (const HS& s : g.sides) { w = clipPoly(w, s.n, s.d); if (w.size() < 3) break; }
            if (w.size() >= 3 && polyArea(w) > 1e-6) out.push_back({i, std::move(w)});
        }
    }
};

struct CellBuilder {
    const SolidSet* solids;
    const FaceIndex* faces;     // null: the regions are taken as they are (every cluster will see every cluster)
    const TriangleBvh* bvh;
    std::atomic<size_t>* rescued;
    std::atomic<size_t>* separated;
    const SplitterIndex* splitters;
    const VisSettings* cfg;
    Vec3 c;

    // Random points hardly ever hit the free part of a region that is almost all solid (the slit under a door, what a wall leaves of a cell), and a region without a point
    // counts as solid: nothing is seen from it or through it. What is free there lies in front of some face, so points are taken there.
    void pointsAtFaces(const Geom& g, std::vector<Vec3>& pts) const {
        std::vector<std::pair<int, Poly>> parts;
        faces->inside(g, parts);
        SolidSet::Probe probe;
        const size_t before = pts.size(), most = size_t(std::max(2, cfg->samplePool));
        for (const double off : {0.01, 0.002}) {
            for (const auto& [id, w] : parts) {
                const Vec3 n = (*faces->faces)[size_t(id)].normal.normalized() * off;
                Vec3 mid;
                for (const Vec3& v : w) mid = mid + v;
                mid = mid * (1.0 / double(w.size()));
                for (size_t k = 0; k <= w.size() * 2 && pts.size() < most; ++k) {  // the middle, towards the corners and close to them
                    const Vec3 p = (k == 0 ? mid : mid + (w[(k - 1) % w.size()] - mid) * (k <= w.size() ? 0.5 : 0.95)) + n;
                    if (std::any_of(g.sides.begin(), g.sides.end(), [&](const HS& s) { return s.n.dot(p) > s.d - 0.001; })) continue;
                    if (!(solids && solids->inside(p, probe))) pts.push_back(p);
                }
            }
            if (pts.size() > before) break;
        }
        if (!before && !pts.empty()) ++*rescued;
    }

    // The air of a region may lie on both sides of a wall that no splitter stands for (narrower than those have to be, or one too many for the cell): then each side is
    // taken to see what the other one does. Finds the plane of a face that keeps the parts apart. A region is convex, so points that nothing stands between are in
    // the same part; `false`: there is only one, or no face lies between them. Small things in a room never get here: the air around them is one.
    bool separate(const Geom& g, Rng rng, Vec3& n, double& d) const {
        SolidSet::Probe probe;
        std::vector<Vec3> pts;
        for (int tries = 0; tries < 512 && pts.size() < 48; ++tries) {
            const Vec3 p{g.mn.x + rng.next() * (g.mx.x - g.mn.x), g.mn.y + rng.next() * (g.mx.y - g.mn.y), g.mn.z + rng.next() * (g.mx.z - g.mn.z)};
            if (std::any_of(g.sides.begin(), g.sides.end(), [&](const HS& s) { return s.n.dot(p) > s.d - 0.005; }) || (solids && solids->inside(p, probe))) continue;
            pts.push_back(p);
        }
        if (pts.size() < 8) return false;
        std::vector<int> part(pts.size());
        std::iota(part.begin(), part.end(), 0);
        const auto root = [&](int i) { while (part[size_t(i)] != i) i = part[size_t(i)] = part[size_t(part[size_t(i)])]; return i; };
        size_t parts = pts.size();
        for (size_t gap = 1; gap < pts.size() && parts > 1; ++gap)
            for (size_t i = 0; i + gap < pts.size() && parts > 1; ++i) {
                const int a = root(int(i)), b = root(int(i + gap));
                if (a != b && segmentClear(*bvh, pts[i], pts[i + gap])) { part[size_t(a)] = b; --parts; }
            }
        if (parts < 2) return false;
        std::vector<int> size(pts.size(), 0);
        for (size_t i = 0; i < pts.size(); ++i) ++size[size_t(root(int(i)))];
        // the plane that keeps the most pairs of points of different parts apart, for the fewest of the same part
        std::vector<std::pair<int, Poly>> cut;
        faces->inside(g, cut);
        double best = 0;
        std::vector<int> front(pts.size());
        for (const auto& [id, w] : cut) {
            const Vec3 fn = (*faces->faces)[size_t(id)].normal.normalized();
            const double fd = fn.dot(w[0]);
            if (std::any_of(g.sides.begin(), g.sides.end(), [&](const HS& s) { return std::fabs(s.n.dot(fn)) > 1 - 1e-9 && std::fabs(s.d - fd * s.n.dot(fn)) < 0.01; })) continue;  // a side of the region
            std::fill(front.begin(), front.end(), 0);
            double f = 0, whole = 0;
            for (size_t i = 0; i < pts.size(); ++i) if (fn.dot(pts[i]) > fd) { ++front[size_t(root(int(i)))]; ++f; }
            for (size_t i = 0; i < pts.size(); ++i) whole += double(front[i]) * (size[i] - front[i]);
            const double score = f * (double(pts.size()) - f) - 3 * whole;  // the pairs apart, those of the same part counted against it
            if (score > best) { best = score; n = fn; d = fd; }
        }
        return best > 0;
    }

    // `quick`: only to count the regions that are not solid (at least so many: the ones a corner tells)
    Frag build(const CellId& id, bool quick = false) const {
        Frag f;
        const Vec3 mn{id[0] * c.x, id[1] * c.y, id[2] * c.z}, mx = mn + c;
        const double reach = 2 * std::max({c.x, c.y, c.z});
        // the splitters through the cell, the biggest part first
        std::vector<int> ids;
        for (int64_t x = coarseOf(mn.x); x <= coarseOf(mx.x); ++x)
            for (int64_t y = coarseOf(mn.y); y <= coarseOf(mx.y); ++y)
                for (int64_t z = coarseOf(mn.z); z <= coarseOf(mx.z); ++z)
                    if (const auto it = splitters->grid.find(packKey(x, y, z)); it != splitters->grid.end()) ids.insert(ids.end(), it->second.begin(), it->second.end());
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        std::vector<std::pair<double, int>> cand;
        for (int s : ids) {
            const Splitter& sp = splitters->list[size_t(s)];
            if (sp.mn.x > mx.x || sp.mx.x < mn.x || sp.mn.y > mx.y || sp.mx.y < mn.y || sp.mn.z > mx.z || sp.mx.z < mn.z) continue;
            const double lo = (sp.n.x >= 0 ? mn.x : mx.x) * sp.n.x + (sp.n.y >= 0 ? mn.y : mx.y) * sp.n.y + (sp.n.z >= 0 ? mn.z : mx.z) * sp.n.z;
            const double hi = (sp.n.x >= 0 ? mx.x : mn.x) * sp.n.x + (sp.n.y >= 0 ? mx.y : mn.y) * sp.n.y + (sp.n.z >= 0 ? mx.z : mn.z) * sp.n.z;
            if (hi <= sp.d + 1e-4 || lo >= sp.d - 1e-4) continue;  // the plane does not cut the cell
            const double a = splitterAreaIn(sp, mn, mx);
            if (a > 1e-4) cand.push_back({a, s});
        }
        std::sort(cand.begin(), cand.end(), [](const auto& p, const auto& q) { return p.first > q.first || (p.first == q.first && p.second < q.second); });
        if (cand.size() > size_t(std::max(0, cfg->maxSplitsPerCell))) cand.resize(size_t(std::max(0, cfg->maxSplitsPerCell)));

        std::vector<HS> box = {{{1, 0, 0}, mx.x}, {{-1, 0, 0}, -mn.x}, {{0, 1, 0}, mx.y}, {{0, -1, 0}, -mn.y}, {{0, 0, 1}, mx.z}, {{0, 0, -1}, -mn.z}};
        Geom g;
        const Vec3 center = (mn + mx) * 0.5;
        if (!makeGeom(box, center, reach, g)) return f;
        const double minVolume = 0.01 * c.x * c.y * c.z;
        const uint32_t cellHash = hash32(uint32_t(id[0]), uint32_t(id[1]), uint32_t(id[2]));

        // `next`: the splitters not tried yet; `more`: how often the region was cut because its air was in several parts
        std::function<int32_t(const Geom&, size_t, int)> rec;
        const auto node = [&](const Vec3& n, double d, const Geom& front, const Geom& back, size_t next, int more) {
            const int32_t me = int32_t(f.nodes.size());
            f.nodes.push_back({});
            const int32_t cf = rec(front, next, more), cb = rec(back, next, more);
            f.nodes[size_t(me)] = {n, d, {cf, cb}, mn, mx};
            return me;
        };
        rec = [&](const Geom& r, size_t next, int more) -> int32_t {
            for (size_t p = next; p < cand.size(); ++p) {
                const Splitter& sp = splitters->list[size_t(cand[p].second)];
                double fmin = 1e300, fmax = -1e300;
                for (const Vec3& v : r.verts) { const double t = sp.n.dot(v) - sp.d; fmin = std::min(fmin, t); fmax = std::max(fmax, t); }
                if (fmax <= 1e-4 || fmin >= -1e-4) continue;
                std::vector<HS> fs = r.sides, bs = r.sides;
                fs.push_back({sp.n * -1.0, -sp.d});
                bs.push_back({sp.n, sp.d});
                Geom fg, bg;
                if (!makeGeom(fs, center, reach, fg) || fg.volume < minVolume) continue;
                if (!makeGeom(bs, center, reach, bg) || bg.volume < minVolume) continue;
                return node(sp.n, sp.d, fg, bg, p + 1, more);
            }
            if (Vec3 n; !quick && faces && more < 4) {
                double d = 0;
                Geom fg, bg;
                if (separate(r, Rng{cellHash ^ 0x5BD1E995u, uint32_t(f.leaves.size() + f.nodes.size())}, n, d)) {
                    std::vector<HS> fs = r.sides, bs = r.sides;
                    fs.push_back({n * -1.0, -d});
                    bs.push_back({n, d});
                    if (makeGeom(fs, center, reach, fg) && makeGeom(bs, center, reach, bg)) {
                        ++*separated;
                        return node(n, d, fg, bg, next, more + 1);
                    }
                }
            }
            FragLeaf leaf;
            leaf.g = r;
            makeSamples(r, solids, cfg->samplePool, Rng{cellHash, uint32_t(f.leaves.size())}, leaf.pts, quick);
            if (!quick && faces && leaf.pts.size() < size_t(cfg->samplePool) / 2) pointsAtFaces(r, leaf.pts);
            leaf.solid = leaf.pts.empty();
            f.leaves.push_back(std::move(leaf));
            return -int32_t(f.leaves.size());
        };
        f.root = rec(g, 0, 0);
        f.ok = true;
        return f;
    }
};

// ---- the tree ---------------------------------------------------------------------------------------------------------------------------------

struct Built {
    VisResult r;
    std::vector<Vec3> pts;                  // sample points, cluster after cluster
    std::vector<uint32_t> ptsFirst, ptsCount;  // per cluster
    std::vector<int> leafOfCluster;
};

// Fills `b` for cell size c; false when the clusters do not fit `maxClusters`.
bool buildTree(const VisInput& in, const SplitterIndex& splitters, const FaceIndex* faces, const TriangleBvh* bvh, const Vec3& c, int maxClusters, Built& b, std::vector<CellId>& cells, VisStats& stats) {
    const VisSettings& cfg = in.settings;
    std::vector<Frag> frags(cells.size());
    std::atomic<size_t> rescued{0}, separated{0};
    CellBuilder cb{in.solids, faces, bvh, &rescued, &separated, &splitters, &cfg, c};
    // A big level is tried at several cell sizes, and all but the last one give too many clusters: that shows long before every region has its samples.
    for (const bool quick : {true, false}) {
        if (quick && cells.size() < size_t(maxClusters) / 2) continue;  // most likely fits
        std::atomic<size_t> regions{0};
        parallelFor(cells.size(), 16, [&](size_t i0, size_t i1) {
            for (size_t i = i0; i < i1 && regions.load(std::memory_order_relaxed) + 1 <= size_t(maxClusters); ++i) {
                Frag f = cb.build(cells[i], quick);
                size_t open = 0;
                for (const FragLeaf& l : f.leaves) open += l.solid ? 0 : 1;
                regions += open;
                if (!quick) frags[i] = std::move(f);
            }
        });
        if (regions + 1 > size_t(maxClusters)) return false;
    }

    VisResult& r = b.r;
    r = VisResult{};
    r.cellSize = c;
    VisLeaf outside;
    outside.cluster = 0;
    r.leafs.push_back(outside);  // leaf 0
    b.ptsFirst.assign(1, 0);
    b.ptsCount.assign(1, 0);
    b.leafOfCluster.assign(1, 0);
    stats.splitPlanes = 0;
    stats.solidRegions = 0;

    // bounds of the cells
    Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    for (const CellId& id : cells) {
        lo = {std::min(lo.x, id[0] * c.x), std::min(lo.y, id[1] * c.y), std::min(lo.z, id[2] * c.z)};
        hi = {std::max(hi.x, (id[0] + 1) * c.x), std::max(hi.y, (id[1] + 1) * c.y), std::max(hi.z, (id[2] + 1) * c.z)};
    }
    if (cells.empty()) { lo = {0, 0, 0}; hi = c; }

    // six nodes around the cells (outside the box: cluster 0), then the tree of the cells
    r.nodes.resize(6);
    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const double los[3] = {lo.x, lo.y, lo.z}, his[3] = {hi.x, hi.y, hi.z};
    for (int k = 0; k < 6; ++k) {
        const int a = k / 2;
        VisNode& nd = r.nodes[size_t(k)];
        nd.normal = axes[a];
        nd.dist = (k % 2 == 0) ? his[a] : los[a];
        nd.mn = lo - Vec3{1, 1, 1};
        nd.mx = hi + Vec3{1, 1, 1};
        if (k % 2 == 0) { nd.children[0] = -1; nd.children[1] = k + 1; }
        else { nd.children[0] = k + 1; nd.children[1] = -1; }
    }
    int nextCluster = 1;
    auto attach = [&](size_t ci) -> int32_t {
        const Frag& f = frags[ci];
        if (!f.ok) return -1;
        const int32_t nodeBase = int32_t(r.nodes.size());
        std::vector<int32_t> leafRef(f.leaves.size());
        for (size_t li = 0; li < f.leaves.size(); ++li) {
            const FragLeaf& fl = f.leaves[li];
            VisLeaf leaf;
            leaf.mn = fl.g.mn;
            leaf.mx = fl.g.mx;
            leaf.centroid = fl.g.centroid;
            if (fl.solid) {
                leaf.cluster = -1;
                ++stats.solidRegions;
            } else {
                leaf.cluster = nextCluster++;
                for (const HS& s : fl.g.sides) leaf.sides.push_back({s.n, s.d});
                b.ptsFirst.push_back(uint32_t(b.pts.size()));
                b.ptsCount.push_back(uint32_t(fl.pts.size()));
                b.pts.insert(b.pts.end(), fl.pts.begin(), fl.pts.end());
                b.leafOfCluster.push_back(int(r.leafs.size()));
            }
            leafRef[li] = -int32_t(r.leafs.size()) - 1;
            r.leafs.push_back(std::move(leaf));
        }
        auto remap = [&](int32_t ref) { return ref >= 0 ? nodeBase + ref : leafRef[size_t(-ref - 1)]; };
        for (const FragNode& fn : f.nodes) {
            VisNode nd;
            nd.normal = fn.n;
            nd.dist = fn.d;
            nd.children[0] = remap(fn.child[0]);
            nd.children[1] = remap(fn.child[1]);
            nd.mn = fn.mn;
            nd.mx = fn.mx;
            r.nodes.push_back(nd);
            ++stats.splitPlanes;
        }
        return remap(f.root);
    };
    std::function<int32_t(std::vector<size_t>&, CellId, CellId)> kd = [&](std::vector<size_t>& ids, CellId a, CellId z) -> int32_t {
        if (ids.empty()) return -1;
        if (a == z) return attach(ids[0]);
        int axis = 0;
        for (int k = 1; k < 3; ++k) if (z[k] - a[k] > z[axis] - a[axis]) axis = k;
        const int mid = a[axis] + (z[axis] - a[axis] + 1) / 2;
        std::vector<size_t> front, back;
        for (size_t i : ids) (cells[i][axis] >= mid ? front : back).push_back(i);
        const int32_t me = int32_t(r.nodes.size());
        r.nodes.push_back({});
        CellId fa = a, bz = z;
        fa[axis] = mid;
        bz[axis] = mid - 1;
        const int32_t fc = kd(front, fa, z), bc = kd(back, a, bz);
        VisNode& nd = r.nodes[size_t(me)];
        nd.normal = axes[axis];
        nd.dist = mid * (axis == 0 ? c.x : axis == 1 ? c.y : c.z);
        nd.children[0] = fc;
        nd.children[1] = bc;
        nd.mn = {a[0] * c.x, a[1] * c.y, a[2] * c.z};
        nd.mx = {(z[0] + 1) * c.x, (z[1] + 1) * c.y, (z[2] + 1) * c.z};
        return me;
    };
    int32_t inner = -1;
    if (!cells.empty()) {
        CellId a = cells[0], z = cells[0];
        for (const CellId& id : cells) for (int k = 0; k < 3; ++k) { a[k] = std::min(a[k], id[k]); z[k] = std::max(z[k], id[k]); }
        std::vector<size_t> ids(cells.size());
        std::iota(ids.begin(), ids.end(), size_t(0));
        inner = kd(ids, a, z);
    }
    r.nodes[5].children[0] = inner;
    r.clusters = nextCluster;
    r.leafs[0].mn = lo;
    r.leafs[0].mx = hi;
    stats.regions = size_t(nextCluster - 1);
    stats.rescued = rescued.load();
    stats.separated = separated.load();
    stats.cells = cells.size();
    return true;
}

}  // namespace

// ---- VisResult --------------------------------------------------------------------------------------------------------------------------------

int VisResult::leafAt(const Vec3& p) const {
    int32_t i = 0;
    for (size_t guard = 0; i >= 0 && guard < nodes.size() + 8; ++guard) {
        const VisNode& n = nodes[size_t(i)];
        i = n.children[n.normal.dot(p) - n.dist >= 0 ? 0 : 1];
    }
    return i < 0 ? int(-i - 1) : 0;
}

void VisResult::buildIndex() {
    std::map<uint64_t, std::vector<int>> grid;
    for (size_t li = 0; li < leafs.size(); ++li) {
        const VisLeaf& l = leafs[li];
        if (l.cluster < 1) continue;
        for (int64_t x = coarseOf(l.mn.x - 0.1); x <= coarseOf(l.mx.x + 0.1); ++x)
            for (int64_t y = coarseOf(l.mn.y - 0.1); y <= coarseOf(l.mx.y + 0.1); ++y)
                for (int64_t z = coarseOf(l.mn.z - 0.1); z <= coarseOf(l.mx.z + 0.1); ++z) grid[packKey(x, y, z)].push_back(int(li));
    }
    index.assign(grid.begin(), grid.end());
}

const std::vector<int>* VisResult::indexAt(int64_t x, int64_t y, int64_t z) const {
    const uint64_t key = packKey(x, y, z);
    const auto it = std::lower_bound(index.begin(), index.end(), key, [](const auto& e, uint64_t k) { return e.first < k; });
    return it != index.end() && it->first == key ? &it->second : nullptr;
}

void VisResult::leavesForBox(const Vec3& mn, const Vec3& mx, std::vector<int>& out, double tolerance) const {
    out.clear();
    const double g = tolerance;
    for (int64_t x = coarseOf(mn.x - g); x <= coarseOf(mx.x + g); ++x)
        for (int64_t y = coarseOf(mn.y - g); y <= coarseOf(mx.y + g); ++y)
            for (int64_t z = coarseOf(mn.z - g); z <= coarseOf(mx.z + g); ++z)
                if (const auto* v = indexAt(x, y, z)) out.insert(out.end(), v->begin(), v->end());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    out.erase(std::remove_if(out.begin(), out.end(), [&](int li) {
        const VisLeaf& l = leafs[size_t(li)];
        return l.mn.x > mx.x + g || l.mx.x < mn.x - g || l.mn.y > mx.y + g || l.mx.y < mn.y - g || l.mn.z > mx.z + g || l.mx.z < mn.z - g;
    }), out.end());
}

bool VisResult::seen(const std::vector<Vec3>& polygon) const {
    std::vector<int> out;
    bool outside = false;
    leavesFor(polygon, out, outside, 0.0);  // a leaf that only touches an edge of the polygon does not see it
    if (outside) return true;
    for (int li : out) {
        const int c = leafs[size_t(li)].cluster;
        if (c >= 0 && size_t(c / 64) < playableSees.size() && ((playableSees[size_t(c) / 64] >> (c % 64)) & 1)) return true;
    }
    return false;
}

void VisResult::leavesFor(const std::vector<Vec3>& polygon, std::vector<int>& out, bool& outside, double tolerance) const {
    outside = false;
    out.clear();
    if (polygon.size() < 3) return;
    Vec3 mn = polygon[0], mx = polygon[0];
    for (const Vec3& v : polygon) {
        mn = {std::min(mn.x, v.x), std::min(mn.y, v.y), std::min(mn.z, v.z)};
        mx = {std::max(mx.x, v.x), std::max(mx.y, v.y), std::max(mx.z, v.z)};
    }
    // which leaves it touches
    std::vector<int> cand;
    leavesForBox(mn, mx, cand, tolerance);
    const double g = tolerance;
    for (int li : cand) {
        const VisLeaf& l = leafs[size_t(li)];
        Poly w = polygon;
        for (const VisHalfSpace& s : l.sides) {
            w = clipPoly(w, s.n, s.d + g);
            if (w.empty()) break;
        }
        if (w.size() >= 3 && polyArea(w) > 1e-9) out.push_back(li);
    }
    // does part of it lie outside the cells: points over the polygon (a lattice per fan triangle) in a leaf of cluster 0
    const double spacing = std::max(0.5, std::min({cellSize.x, cellSize.y, cellSize.z}) * 0.5);
    for (size_t t = 1; t + 1 < polygon.size() && !outside; ++t) {
        const Vec3 &a = polygon[0], &b = polygon[t], &c = polygon[t + 1];
        const double longest = std::max({(b - a).length(), (c - b).length(), (a - c).length()});
        const int k = std::clamp(int(std::ceil(longest / spacing)), 1, 48);
        for (int i = 0; i <= k && !outside; ++i)
            for (int j = 0; i + j <= k; ++j) {
                const double u = double(i) / k, v = double(j) / k;
                const Vec3 p = a + (b - a) * u + (c - a) * v;
                if (leafs[size_t(leafAt(p))].cluster == 0) { outside = true; break; }
            }
    }
}

// ---- the passes -------------------------------------------------------------------------------------------------------------------------------

namespace {

struct Matrix {
    size_t n = 0, words = 0;
    std::vector<uint64_t> bits;
    void init(size_t clusters) { n = clusters; words = (clusters + 63) / 64; bits.assign(n * words, 0); }
    void set(size_t r, size_t c) { bits[r * words + c / 64] |= uint64_t(1) << (c % 64); }
    bool get(size_t r, size_t c) const { return (bits[r * words + c / 64] >> (c % 64)) & 1; }
};

// 64 x 64 bits, turned over: bit c of row r becomes bit r of row c.
void transpose64(uint64_t* a) {
    uint64_t mask = 0x00000000FFFFFFFFull;
    for (int j = 32; j; j >>= 1, mask ^= mask << j)
        for (int k = 0; k < 64; k = ((k | j) + 1) & ~j) {
            const uint64_t t = ((a[k] >> j) ^ a[k | j]) & mask;
            a[k] ^= t << j;
            a[k | j] ^= t;
        }
}

// V |= V^T, in blocks of 64 x 64 (block (i, j) and block (j, i) belong to one step, so the threads never meet)
void symmetrize(Matrix& m) {
    parallelFor(m.words, 1, [&](size_t i0, size_t i1) {
        uint64_t a[64], b[64];
        for (size_t i = i0; i < i1; ++i) {
            const size_t ni = std::min<size_t>(64, m.n - i * 64);
            for (size_t j = i; j < m.words; ++j) {
                const size_t nj = std::min<size_t>(64, m.n - j * 64);
                uint64_t any = 0;
                for (size_t k = 0; k < 64; ++k) any |= a[k] = k < ni ? m.bits[(i * 64 + k) * m.words + j] : 0;
                if (j != i) for (size_t k = 0; k < 64; ++k) any |= b[k] = k < nj ? m.bits[(j * 64 + k) * m.words + i] : 0;
                if (!any) continue;
                if (j == i) {
                    std::copy(a, a + 64, b);
                    transpose64(b);
                    for (size_t k = 0; k < ni; ++k) m.bits[(i * 64 + k) * m.words + j] = a[k] | b[k];
                    continue;
                }
                transpose64(b);
                for (size_t k = 0; k < 64; ++k) a[k] |= b[k];
                for (size_t k = 0; k < ni; ++k) m.bits[(i * 64 + k) * m.words + j] = a[k];
                transpose64(a);
                for (size_t k = 0; k < nj; ++k) m.bits[(j * 64 + k) * m.words + i] = a[k];
            }
        }
    });
}

// The triangle that stopped the last segment between two clusters mostly stops the next ones too, and asking it costs far less than the hierarchy. It only
// answers when the segment goes through it well away from its edges and its ends, by more than any rounding: then the hierarchy finds a hit as well.
struct Blocker {  // the shader has the same
    Vec3 v0, n, e1, m0, m1, m2;  // a corner, the normal, the second corner - v0, the directions into the triangle from its edges
    bool valid = false;
    Blocker() = default;
    explicit Blocker(const float* t) {
        v0 = {t[0], t[1], t[2]};
        e1 = Vec3{t[3], t[4], t[5]} - v0;
        const Vec3 e2 = Vec3{t[6], t[7], t[8]} - v0, e3 = e2 - e1, c = e1.cross(e2);
        const double area = c.length(), l1 = e1.length(), l2 = e2.length(), l3 = e3.length(), longest = std::max({l1, l2, l3});
        valid = area > longest * std::max(0.02, longest * 0.01);  // not a sliver
        if (!valid) return;
        n = c * (1 / area);
        m0 = n.cross(e1) * (1 / l1);
        m1 = n.cross(e3) * (1 / l3);
        m2 = e2.cross(n) * (1 / l2);
    }
    bool blocks(const Vec3& o, const Vec3& d, double* at = nullptr) const {  // `at`: where along d
        constexpr double kNear = 1e-3;
        Vec3 r = o - v0;
        const double da = n.dot(r), db = da + n.dot(d);
        if (da * db >= 0 || std::min(std::fabs(da), std::fabs(db)) < kNear) return false;
        const double t = da / (da - db);
        if (at) *at = t;
        r = r + d * t;
        return m0.dot(r) > kNear && m1.dot(r - e1) > kNear && m2.dot(r) > kNear;
    }
};

// V^T
Matrix transposed(const Matrix& m) {
    Matrix out;
    out.init(m.n);
    parallelFor(m.words, 1, [&](size_t i0, size_t i1) {
        uint64_t a[64];
        for (size_t i = i0; i < i1; ++i)  // rows i * 64 .. of m become the words i of the result
            for (size_t j = 0; j < m.words; ++j) {
                uint64_t any = 0;
                for (size_t k = 0; k < 64; ++k) any |= a[k] = i * 64 + k < m.n ? m.bits[(i * 64 + k) * m.words + j] : 0;
                if (!any) continue;
                transpose64(a);
                for (size_t k = 0; k < 64 && j * 64 + k < m.n; ++k) out.bits[(j * 64 + k) * m.words + i] = a[k];
            }
    });
    return out;
}

// The same for many segments that lie close together: the triangles that stopped the last ones are asked first.
struct Blockers {
    std::array<Blocker, 8> list;  // the last one that helped is the first
    size_t next = 0;
};
bool segmentClear(const TriangleBvh& bvh, Vec3 p, Vec3 q, Blockers& known) {
    const Vec3 d = q - p;
    if (d.length() < 1e-6) return true;
    for (size_t i = 0; i < known.list.size(); ++i)
        if (known.list[i].valid && known.list[i].blocks(p, d)) {
            if (i) std::swap(known.list[i], known.list[0]);
            return false;
        }
    const float* t = nullptr;
    if (!bvh.occluded(p, d, 1.0, t)) return true;
    if (t) {
        known.next = known.next % (known.list.size() - 1) + 1;  // the first one stays
        known.list[known.next] = Blocker(t);
        std::swap(known.list[known.next], known.list[0]);
    }
    return false;
}

// ---- narrow openings ---------------------------------------------------------------------------------------------------------------------------

// Marks the clusters along a clear line: every one of them sees every other. Made for tens of millions of lines a pass, so only the half of the table above
// the diagonal is written: symmetrize() completes it before anything reads the other half.
class LineMarker {
public:
    LineMarker(const VisResult& r, Matrix& m) : m_(m), seen_(new std::atomic<uint64_t>[kSeen]()) {
        const auto refOf = [&](int32_t child) {  // a node, or ~cluster (0: a leaf no line is credited to)
            return child >= 0 ? child : ~std::max(0, int32_t(r.leafs[size_t(-child - 1)].cluster));
        };
        nodes_.reserve(r.nodes.size());
        for (const VisNode& n : r.nodes) {
            const int axis = n.normal.y == 0 && n.normal.z == 0 && n.normal.x == 1 ? 0 : n.normal.x == 0 && n.normal.z == 0 && n.normal.y == 1 ? 1 : n.normal.x == 0 && n.normal.y == 0 && n.normal.z == 1 ? 2 : 3;
            nodes_.push_back({n.normal, n.dist, {refOf(n.children[0]), refOf(n.children[1])}, axis});
        }
    }
    struct Scratch {
        struct Rest { int32_t ref; Vec3 b; };       // the part of the line behind a plane: from where the walk is then, to `b`
        struct Bits { size_t word; uint64_t mask; };
        std::vector<int> clusters;
        std::vector<Rest> rest;
        std::vector<Bits> bits;
    };
    // the segment a -> b (the tree walked along it)
    void mark(Vec3 a, Vec3 b, Scratch& sc) {
        std::vector<int>& cl = sc.clusters;
        cl.clear();
        sc.rest.clear();
        uint64_t sig = 0;  // of the set of clusters, whatever their order (every leaf has a cluster of its own and is met once)
        for (int32_t ref = 0;;) {
            while (ref >= 0) {
                const Node& n = nodes_[size_t(ref)];
                const double da = (n.axis == 0 ? a.x : n.axis == 1 ? a.y : n.axis == 2 ? a.z : n.normal.dot(a)) - n.dist;
                const double db = (n.axis == 0 ? b.x : n.axis == 1 ? b.y : n.axis == 2 ? b.z : n.normal.dot(b)) - n.dist;
                const int first = da >= 0 ? 0 : 1;
                if ((da >= 0) != (db >= 0)) {
                    const Vec3 mid = a + (b - a) * (da / (da - db));
                    sc.rest.push_back({n.child[1 - first], b});
                    b = mid;
                }
                ref = n.child[first];
            }
            if (const int c = ~ref) {
                cl.push_back(c);
                sig += mix(uint64_t(c));
            }
            if (sc.rest.empty()) break;
            a = b;  // the crossing
            ref = sc.rest.back().ref;
            b = sc.rest.back().b;
            sc.rest.pop_back();
        }
        if (cl.size() < 2 || !fresh(sig)) return;
        std::sort(cl.begin(), cl.end());
        sc.bits.clear();
        for (int c : cl) {
            const size_t w = size_t(c) / 64;
            if (sc.bits.empty() || sc.bits.back().word != w) sc.bits.push_back({w, 0});
            sc.bits.back().mask |= uint64_t(1) << (c % 64);
        }
        size_t own = 0;  // the word that holds the cluster itself
        for (int c : cl) {
            uint64_t* row = &m_.bits[size_t(c) * m_.words];
            while (sc.bits[own].word != size_t(c) / 64) ++own;
            for (size_t i = own; i < sc.bits.size(); ++i) {
                const uint64_t mask = i == own ? sc.bits[i].mask & (~uint64_t(1) << (c % 64)) : sc.bits[i].mask;
                std::atomic_ref<uint64_t> word(row[sc.bits[i].word]);
                if ((word.load(std::memory_order_relaxed) & mask) != mask) word.fetch_or(mask, std::memory_order_relaxed);
            }
        }
    }

private:
    struct Node { Vec3 normal; double dist; int32_t child[2]; int axis; };
    static uint64_t mix(uint64_t x) {
        x += 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return x ^ (x >> 31);
    }
    // Whether these clusters were not joined yet. Only saves work: when the table is full they are joined once more.
    bool fresh(uint64_t sig) {
        if (!sig) sig = 1;
        size_t i = size_t(sig) & (kSeen - 1);
        for (int probe = 0; probe < 8; ++probe, i = (i + 1) & (kSeen - 1)) {
            uint64_t cur = seen_[i].load(std::memory_order_relaxed);
            if (cur == sig) return false;
            if (cur == 0 && seen_[i].compare_exchange_strong(cur, sig)) return true;
            if (cur == sig) return false;
        }
        return true;
    }
    static constexpr size_t kSeen = size_t(1) << 22;
    Matrix& m_;
    std::vector<Node> nodes_;
    std::unique_ptr<std::atomic<uint64_t>[]> seen_;
};

using TraceFn = std::function<void(const std::vector<float>&, size_t, std::vector<float>&)>;

// Cracks, slits and small holes: random segments hardly ever thread them, so rays are aimed through them. A point just beyond the edge of a face (a wall
// edge with something less than `apertureMax` behind it) is the middle of a gap; lines through it in many directions, traced to what stops them, show
// which clusters see each other along the line.
void aperturePass(const VisInput& in, const std::vector<LightSurface>& occ, const VisResult& r, Matrix& m, const TraceFn& trace, VisStats& stats) {
    const double maxGap = in.settings.apertureMax;
    if (maxGap <= 0 || in.zones.empty()) return;
    Vec3 zmn = in.zones[0].mn, zmx = in.zones[0].mx;
    for (const VisZone& z : in.zones) {
        zmn = {std::min(zmn.x, z.mn.x), std::min(zmn.y, z.mn.y), std::min(zmn.z, z.mn.z)};
        zmx = {std::max(zmx.x, z.mx.x), std::max(zmx.y, z.mx.y), std::max(zmx.z, z.mx.z)};
    }
    const double reach = (zmx - zmn).length() + 10;
    struct Cand { Vec3 c, w, n, e; };
    std::vector<std::vector<Cand>> per(occ.size());
    parallelFor(occ.size(), 16, [&](size_t i0, size_t i1) {
        for (size_t s = i0; s < i1; ++s) {
            const LightSurface& su = occ[s];
            if (su.verts.size() < 3) continue;
            Vec3 pmn = su.verts[0], pmx = su.verts[0];
            for (const Vec3& v : su.verts) {
                pmn = {std::min(pmn.x, v.x), std::min(pmn.y, v.y), std::min(pmn.z, v.z)};
                pmx = {std::max(pmx.x, v.x), std::max(pmx.y, v.y), std::max(pmx.z, v.z)};
            }
            bool near = false;
            for (const VisZone& z : in.zones) if (zoneHitsBox(z, pmn, pmx, 16.0)) { near = true; break; }
            if (!near) continue;
            const Vec3 n = su.normal.normalized();
            for (size_t i = 0; i < su.verts.size(); ++i) {
                const Vec3 &a = su.verts[i], &b = su.verts[(i + 1) % su.verts.size()];
                const double len = (b - a).length();
                if (len < 0.02) continue;
                const Vec3 e = (b - a) * (1.0 / len), w = e.cross(n).normalized();  // w: in the plane of the face, away from it
                const int count = std::clamp(int(std::ceil(len / 0.1)), 1, 256);
                for (int j = 0; j < count; ++j) {
                    const Vec3 c = a + (b - a) * ((j + 0.5) / count) + w * 0.0005 - n * 0.01;
                    if (in.solids && in.solids->inside(c)) continue;  // the face goes on (another brush), or the edge is inside a solid
                    per[s].push_back({c, w, n, e});
                }
            }
        }
    });
    std::vector<Cand> cands;
    for (auto& v : per) cands.insert(cands.end(), v.begin(), v.end());
    per.clear();
    {   // one candidate per 3 cm cell and side
        struct Key { uint64_t hi, lo; size_t i; };
        std::vector<Key> keys(cands.size());
        parallelFor(cands.size(), 4096, [&](size_t i0, size_t i1) {
            const auto cell = [](double x) { return uint64_t(std::clamp(std::llround(x * 33), -(1ll << 30), 1ll << 30) + (1ll << 30)); };
            for (size_t i = i0; i < i1; ++i) keys[i] = {cell(cands[i].c.x) << 32 | cell(cands[i].c.y), cell(cands[i].c.z) << 1 | (cands[i].w.x > 0 ? 1u : 0u), i};
        });
        std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo; });
        std::vector<Cand> kept;
        for (size_t i = 0; i < keys.size(); ++i) if (i == 0 || keys[i].hi != keys[i - 1].hi || keys[i].lo != keys[i - 1].lo) kept.push_back(cands[keys[i].i]);
        cands = std::move(kept);
    }
    if (cands.empty()) return;

    // how wide is the gap: the distance to what is on the other side
    struct Aperture { Vec3 mid, w, n, e; double gap; };
    std::vector<Aperture> aps;
    {
        std::vector<float> rays(cands.size() * 8), t;
        for (size_t i = 0; i < cands.size(); ++i) {
            const Cand& c = cands[i];
            const float v[8] = {float(c.c.x), float(c.c.y), float(c.c.z), float(maxGap), float(c.w.x), float(c.w.y), float(c.w.z), 0.f};
            std::copy(v, v + 8, &rays[i * 8]);
        }
        trace(rays, cands.size(), t);
        for (size_t i = 0; i < cands.size(); ++i)
            if (t[i] >= 1e-3f) aps.push_back({cands[i].c + cands[i].w * (t[i] * 0.5), cands[i].w, cands[i].n, cands[i].e, t[i] + 0.0005});
    }
    stats.apertures = aps.size();
    if (aps.empty()) return;

    LineMarker lines(r, m);
    const size_t perAp = size_t(std::clamp(2.0e7 / double(aps.size()), 24.0, 192.0));
    const size_t fan = perAp * 2 / 3;
    const size_t block = std::max<size_t>(1, 1000000 / perAp);
    std::vector<std::array<double, 2>> fanDir(fan);  // cosine and sine of the fan's angles
    for (size_t j = 0; j < fan; ++j) {
        const double th = (-89.0 + 178.0 * (double(j) + 0.5) / double(fan)) * kPi / 180;
        fanDir[j] = {std::cos(th), std::sin(th)};
    }
    std::vector<float> rays, t;
    std::vector<Vec3> dirs;
    for (size_t base = 0; base < aps.size(); base += block) {
        const size_t count = std::min(block, aps.size() - base);
        rays.resize(count * perAp * 2 * 8);
        dirs.resize(count * perAp);
        parallelFor(count, 64, [&](size_t i0, size_t i1) {
            for (size_t i = i0; i < i1; ++i) {
                const Aperture& ap = aps[base + i];
                for (size_t j = 0; j < perAp; ++j) {
                    Vec3 d;
                    if (j < fan) {
                        d = ap.n * fanDir[j][0] + ap.e * fanDir[j][1];
                    } else {
                        const double u1 = hash01(uint32_t(base + i), uint32_t(j), 0), u2 = hash01(uint32_t(base + i), uint32_t(j), 1);
                        d = (ap.n + ap.e * ((2 * u1 - 1) * 0.577) + ap.w * ((2 * u2 - 1) * std::min(0.5, ap.gap / 0.1))).normalized();
                    }
                    dirs[i * perAp + j] = d;
                    for (int side = 0; side < 2; ++side) {
                        const Vec3 dd = side ? d * -1.0 : d;
                        const float v[8] = {float(ap.mid.x), float(ap.mid.y), float(ap.mid.z), float(reach), float(dd.x), float(dd.y), float(dd.z), 0.f};
                        std::copy(v, v + 8, &rays[((i * perAp + j) * 2 + size_t(side)) * 8]);
                    }
                }
            }
        });
        trace(rays, count * perAp * 2, t);
        parallelFor(count, 64, [&](size_t i0, size_t i1) {
            LineMarker::Scratch sc;
            for (size_t i = i0; i < i1; ++i)
                for (size_t j = 0; j < perAp; ++j) {
                    const Aperture& ap = aps[base + i];
                    const size_t li = i * perAp + j;
                    const double t1 = t[li * 2] < 0 ? reach : t[li * 2], t2 = t[li * 2 + 1] < 0 ? reach : t[li * 2 + 1];
                    // stop short of the faces it hits: they often lie on the plane between two clusters, and the one behind such a wall is not seen
                    lines.mark(ap.mid - dirs[li] * std::max(0.0, t2 - 0.002), ap.mid + dirs[li] * std::max(0.0, t1 - 0.002), sc);
                }
        });
        stats.apertureLines += count * perAp;
    }
}

// ---- views through the windows of the clusters -------------------------------------------------------------------------------------------------------

// The pair pass aims at nothing, so it misses the views through a slit or through several openings in a row: of all the segments between two such clusters one in a
// thousand to one in a million is clear. This pass finds them, from two facts:
//   - A line that is clear is clear along every part of it. It leaves A by a window (a part of the boundary that nothing closes) into a neighbour and comes into B by
//     a window from a neighbour, so that neighbour of A sees B and A sees that neighbour of B. Only the hidden pairs with both can be wrong (one in fifty), and only
//     segments between those windows need to be tried. Whatever is found makes new pairs of that kind, round after round until nothing is found: a view through any
//     number of openings grows one cluster at a time.
//   - A line that nearly gets through lies near one that does. So half of the segments look around, and the other half vary the one with the shortest blocked part. How
//     short it got also tells whether it pays to go on: below 20 cm one pair in six turns out to be visible, above 2 m one in three hundred.
// The windows of the clusters: the parts of their boundaries that nothing closes, as triangles, in the layout the shader reads (vis.comp, mode 2).
struct Windows {
    std::vector<uint32_t> first, count;                     // the triangles of each cluster
    std::vector<float> tris;                                // 16 floats each: (corner, open area) (edge 1, neighbour, 0 = outside) (edge 2, first point) (step into the cluster, points)
    std::vector<float> pts;                                 // 4 floats each: the box of every cluster (centre, half size), then the open points of the triangles
    struct Side { Vec3 n; double d; int neighbor; };        // a neighbour and the plane between, for the choice of the pairs
    std::vector<std::vector<Side>> sides;
    std::vector<std::vector<int>> neighbors;                // the clusters behind the windows, sorted, without the outside
    bool open(size_t c) const { return count[c] > 0; }
};
constexpr double kWindowStep = 0.001;   // the points lie this far inside their cluster (the shader has it too)

Windows buildWindows(const VisInput& in, const VisResult& r, const Built& b, const TriangleBvh& bvh) {
    const size_t N = size_t(r.clusters);
    struct Tri { int cluster, neighbor; Vec3 a, e1, e2, n; double open; uint32_t firstPt, points; };
    struct Own { std::vector<Tri> tris; std::vector<Vec3> pts; std::vector<uint32_t> uv; };
    std::vector<Own> own(N);
    parallelFor(N - 1, 8, [&](size_t i0, size_t i1) {
        std::vector<int> cand;
        SolidSet::Probe pi, po;
        for (size_t ci = i0 + 1; ci < i1 + 1; ++ci) {
            const VisLeaf& A = r.leafs[size_t(b.leafOfCluster[ci])];
            Own& o = own[ci];
            std::vector<HS> hs;
            for (const auto& h : A.sides) hs.push_back({h.n, h.d});
            const std::vector<Poly> win = windingsOf(hs, A.centroid, 2 * std::max({r.cellSize.x, r.cellSize.y, r.cellSize.z}));
            const auto add = [&](const Poly& w, const Vec3& n, int neighbor) {
                double longest = 0;
                for (size_t i = 0; i < w.size(); ++i) for (size_t j = i + 1; j < w.size(); ++j) longest = std::max(longest, (w[i] - w[j]).length());
                if (polyArea(w) < 5e-4 * longest) return;  // the two only touch along an edge
                for (size_t t = 1; t + 1 < w.size(); ++t) {
                    Tri tr{int(ci), neighbor, w[0], w[t] - w[0], w[t + 1] - w[0], n, 0, uint32_t(o.pts.size()), 0};
                    const double area = 0.5 * tr.e1.cross(tr.e2).length();
                    if (area < 1e-6) continue;
                    const int some = std::clamp(int(std::ceil(area * 16)), 16, 64), most = 512;
                    int tried = 0;
                    for (; tried < (tr.points < 4 ? most : some) && tr.points < 32; ++tried) {
                        double u = 0.5 + 0.7548776662466927 * tried, v = 0.5 + 0.5698402909980532 * tried;  // evenly spread (the R2 sequence)
                        u -= std::floor(u);
                        v -= std::floor(v);
                        if (u + v > 1) { u = 1 - u; v = 1 - v; }
                        const Vec3 p = tr.a + tr.e1 * u + tr.e2 * v, i = p - n * kWindowStep, x = p + n * kWindowStep;
                        if (in.solids && (in.solids->inside(i, pi) || in.solids->inside(x, po))) continue;
                        if (bvh.occluded(i, x - i, 1.0)) continue;
                        o.pts.push_back(p);
                        o.uv.push_back(uint32_t(std::lround(u * 65535)) | uint32_t(std::lround(v * 65535)) << 16);
                        ++tr.points;
                    }
                    if (!tr.points) continue;  // closed
                    tr.open = area * tr.points / tried;
                    o.tris.push_back(tr);
                }
            };
            r.leavesForBox(A.mn, A.mx, cand);
            for (size_t si = 0; si < win.size(); ++si) {
                if (win[si].empty()) continue;
                Vec3 cen;
                for (const Vec3& v : win[si]) cen = cen + v;
                cen = cen * (1.0 / double(win[si].size()));
                if (r.leafs[size_t(r.leafAt(cen + hs[si].n * 0.01))].cluster == 0) { add(win[si], hs[si].n, 0); continue; }
                for (int li : cand) {
                    const VisLeaf& B = r.leafs[size_t(li)];
                    if (B.cluster <= A.cluster) continue;  // each window once, for both
                    Poly w = win[si];
                    for (const VisHalfSpace& s : B.sides) { w = clipPoly(w, s.n, s.d + 1e-6); if (w.empty()) break; }
                    if (w.size() >= 3) add(w, hs[si].n, B.cluster);
                }
            }
        }
    });
    Windows out;
    out.first.assign(N, 0);
    out.count.assign(N, 0);
    out.sides.resize(N);
    out.neighbors.resize(N);
    size_t points = 0;
    for (const Own& o : own) {
        for (const Tri& t : o.tris) { ++out.count[size_t(t.cluster)]; points += t.points; if (t.neighbor) { ++out.count[size_t(t.neighbor)]; points += t.points; } }
    }
    for (size_t ci = 1; ci < N; ++ci) out.first[ci] = out.first[ci - 1] + out.count[ci - 1];
    out.tris.assign((size_t(out.first[N - 1]) + out.count[N - 1]) * 16, 0.f);
    out.pts.reserve((2 * N + points) * 4);
    const auto putPoint = [&](const Vec3& p, uint32_t w = 0) { for (double v : {p.x, p.y, p.z}) out.pts.push_back(float(v)); out.pts.push_back(std::bit_cast<float>(w)); };
    for (size_t ci = 0; ci < N; ++ci) {
        const VisLeaf& L = r.leafs[size_t(b.leafOfCluster[ci])];
        putPoint((L.mn + L.mx) * 0.5);
        putPoint((L.mx - L.mn) * 0.5);
    }
    std::vector<uint32_t> next = out.first;
    for (const Own& o : own)
        for (const Tri& t : o.tris)
            for (int side = 0; side < (t.neighbor ? 2 : 1); ++side) {
                const int c = side ? t.neighbor : t.cluster, neighbor = side ? t.cluster : t.neighbor;
                const Vec3 outward = side ? t.n * -1.0 : t.n, step = outward * -kWindowStep;
                const float v[16] = {float(t.a.x), float(t.a.y), float(t.a.z), float(t.open), float(t.e1.x), float(t.e1.y), float(t.e1.z), std::bit_cast<float>(uint32_t(neighbor)),
                                     float(t.e2.x), float(t.e2.y), float(t.e2.z), std::bit_cast<float>(uint32_t(out.pts.size() / 4)), float(step.x), float(step.y), float(step.z),
                                     std::bit_cast<float>(t.points)};
                std::copy(v, v + 16, &out.tris[size_t(next[size_t(c)]++) * 16]);
                for (uint32_t k = 0; k < t.points; ++k) putPoint(o.pts[t.firstPt + k] + step, o.uv[t.firstPt + k]);
                std::vector<Windows::Side>& s = out.sides[size_t(c)];
                const double d = outward.dot(t.a);
                if (std::none_of(s.begin(), s.end(), [&](const Windows::Side& x) { return x.neighbor == neighbor && x.n.dot(outward) > 1 - 1e-9 && std::fabs(x.d - d) < 1e-5; })) s.push_back({outward, d, neighbor});
                if (neighbor) out.neighbors[size_t(c)].push_back(neighbor);
            }
    for (auto& v : out.neighbors) { std::sort(v.begin(), v.end()); v.erase(std::unique(v.begin(), v.end()), v.end()); }
    return out;
}

constexpr uint32_t kWindowSlots = 32, kWindowTurns = 16, kWindowBlock = 512, kWindowLook = 256;  // vis.comp has the same

// MUST equal slotsOf() in vis.comp.
uint32_t slotsOf(const Windows& win, const Matrix& m, uint32_t c, uint32_t other, uint32_t block, uint32_t* slots) {
    const float* box = &win.pts[size_t(other) * 8];
    const uint32_t t0 = win.first[c], t1 = t0 + win.count[c];
    const auto useful = [&](uint32_t t) {
        const float* v = &win.tris[size_t(t) * 16];
        const uint32_t neighbour = std::bit_cast<uint32_t>(v[7]);
        if (neighbour && !m.get(neighbour, other)) return false;
        double side = 0;
        for (int k = 0; k < 3; ++k) {
            const double n = v[12 + k] / kWindowStep;
            side += n * (double(box[k]) - v[k]) - std::fabs(n) * box[4 + k];
        }
        return side < -0.0005;
    };
    double total = 0;
    uint32_t n = 0;
    for (uint32_t t = t0; t < t1; ++t) if (useful(t)) { total += win.tris[size_t(t) * 16 + 3]; ++n; }
    if (!n) return 0;
    const uint32_t turns = std::min(n, kWindowTurns), start = n > kWindowTurns ? (block * kWindowTurns) % n : 0;
    const double each = total / double(kWindowSlots - turns);
    double next = each * hash01(c, other, block), sum = 0;
    uint32_t used = 0, i = 0;
    for (uint32_t t = t0; t < t1; ++t) {
        if (!useful(t)) continue;
        if ((i++ + n - start) % n < turns && used < kWindowSlots) slots[used++] = t;
        sum += win.tris[size_t(t) * 16 + 3];
        while (next < sum && used < kWindowSlots) { slots[used++] = t; next += each; }
    }
    return used;
}

// `segments` segments between the windows of a and b, from number `seed` on (both multiples of kWindowBlock): 1 when one of them is clear, else minus the shortest
// blocked part in m. MUST equal mode 2 of vis.comp.
double throughWindows(const Windows& win, const Matrix& m, const TriangleBvh& bvh, uint32_t a, uint32_t b, uint32_t segments, uint32_t seed) {
    double nearest = 1e9;
    for (uint32_t block = seed / kWindowBlock; block < (seed + segments) / kWindowBlock; ++block) {
        uint32_t sa[kWindowSlots], sb[kWindowSlots];
        const uint32_t na = slotsOf(win, m, a, b, block, sa), nb = slotsOf(win, m, b, a, block, sb);
        if (!na || !nb) break;
        struct Place { double x = 0, y = 0; };
        const auto place = [](uint32_t bits) { return Place{(bits & 0xFFFFu) / 65535.0, (bits >> 16) / 65535.0}; };
        const auto at = [&](uint32_t t, const Place& w) {
            const float* v = &win.tris[size_t(t) * 16];
            return Vec3{v[0] + v[4] * w.x + v[8] * w.y + v[12], v[1] + v[5] * w.x + v[9] * w.y + v[13], v[2] + v[6] * w.x + v[10] * w.y + v[14]};
        };
        uint32_t wp = 0, wq = 0;
        Place bp, bq;
        double best = 1e9;
        Blocker first, last;  // the triangles the last line hit first and last: where both block another one, all of it between them is blocked
        for (uint32_t step = 0; step < kWindowBlock; ++step) {
            const uint32_t k = block * kWindowBlock + step, h1 = hashBits(a, b, k), h2 = hashBits(b, a, k), h3 = hashBits(h1, h2, k);
            uint32_t tp, tq;
            Place u, v;
            if (step < kWindowLook || best > 1e8) {
                tp = sa[(h1 >> 24) % na];
                tq = sb[(h2 >> 24) % nb];
                if (step & 1) std::swap(tp, tq);
                const float* w = &win.tris[size_t(tp) * 16];
                u = place(std::bit_cast<uint32_t>(win.pts[size_t(std::bit_cast<uint32_t>(w[11]) + (h1 & 0xFFFFFFu) % std::bit_cast<uint32_t>(w[15])) * 4 + 3]));
                v = place(h3);
                if (v.x + v.y > 1) v = {1 - v.x, 1 - v.y};
            } else {
                tp = wp;
                tq = wq;
                const double reach = std::ldexp(0.5, -int((h3 >> 8) & 7));
                const uint32_t ends = h3 & 3;
                const Place r1 = place(h1), r2 = place(h2);
                u = ends == 1 ? bp : Place{bp.x + (r1.x * 2 - 1) * reach, bp.y + (r1.y * 2 - 1) * reach};
                v = ends == 2 ? bq : Place{bq.x + (r2.x * 2 - 1) * reach, bq.y + (r2.y * 2 - 1) * reach};
                if (std::min({u.x, u.y, v.x, v.y}) < 0 || std::max(u.x + u.y, v.x + v.y) > 1) continue;
            }
            const Vec3 p = at(tp, u), q = at(tq, v), d = q - p;
            const double len = d.length();
            if (len < 1e-6) continue;
            double t1 = 0, t2 = 0;
            if (first.valid && last.valid && first.blocks(p, d, &t1) && last.blocks(p, d, &t2) && std::fabs(t1 - t2) * len >= best) continue;
            const float *tri1 = nullptr, *tri2 = nullptr;
            const double fwd = bvh.closestDistance(p, d, 1.0, &tri1);
            if (fwd < 0) return 1;
            const double back = bvh.closestDistance(q, d * -1.0, 1.0, &tri2);
            first = tri1 ? Blocker(tri1) : Blocker();
            last = tri2 ? Blocker(tri2) : Blocker();
            const double blocked = std::max((1 - fwd - std::max(back, 0.0)) * len, 1e-6);
            if (blocked >= best || back * len < 0.01 || fwd * len < 0.01) continue;
            best = blocked;
            wp = tp;
            wq = tq;
            bp = u;
            bq = v;
        }
        nearest = std::min(nearest, best);
    }
    return -nearest;
}

void windowPass(const VisInput& in, const Windows& win, const TriangleBvh& bvh, Matrix& m, gpu::VisGpu* gpuVis, VisStats& stats, std::vector<std::string>& warnings) {
    const size_t N = m.n;
    if (in.settings.windowSegments <= 0) return;
    if (gpuVis && !gpuVis->setWindows(win.pts, win.tris, win.first, win.count, m.words)) {
        warnings.push_back("visibility: the GPU path failed (" + gpuVis->error() + "), the CPU looked through the windows");
        gpuVis = nullptr;
    }
    // what the neighbours of each cluster see; the outside sees everything (`outside`)
    const auto spread = [&](const Matrix& v, bool outside) {
        Matrix d;
        d.init(N);
        parallelFor(N, 16, [&](size_t i0, size_t i1) {
            for (size_t c = i0; c < i1; ++c) {
                uint64_t* o = &d.bits[c * d.words];
                if (outside && std::any_of(win.sides[c].begin(), win.sides[c].end(), [](const Windows::Side& s) { return !s.neighbor; })) { std::fill_n(o, d.words, ~uint64_t(0)); continue; }
                for (int n : win.neighbors[c]) for (size_t w = 0; w < d.words; ++w) o[w] |= v.bits[size_t(n) * d.words + w];
            }
        });
        return d;
    };
    // a view from a to b can leave a: by a window that part of b lies beyond and whose neighbour sees b
    const auto leaves = [&](size_t a, size_t b) {
        const float* box = &win.pts[b * 8];
        for (const Windows::Side& s : win.sides[a]) {
            if (s.neighbor && !m.get(size_t(s.neighbor), b)) continue;
            if (s.n.x * box[0] + s.n.y * box[1] + s.n.z * box[2] + std::fabs(s.n.x) * box[4] + std::fabs(s.n.y) * box[5] + std::fabs(s.n.z) * box[6] > s.d + 0.0005) return true;
        }
        return false;
    };
    uint32_t most = 0;
    Matrix fresh = m;  // the pairs found by the round before: only what they are a part of can be new
    bool all = true;   // the first round, or the GPU failed: look at every pair
    for (uint32_t round = 0; round < 1024; ++round) {
        const Matrix d = spread(m, true), dNew = spread(fresh, all), dT = transposed(d), dNewT = transposed(dNew);
        std::vector<std::vector<uint32_t>> per(N);
        parallelFor(N, 16, [&](size_t i0, size_t i1) {
            for (size_t a = std::max<size_t>(i0, 1); a < i1; ++a)
                for (size_t w = a / 64; w < m.words; ++w) {
                    const size_t i = a * m.words + w;
                    uint64_t x = d.bits[i] & dT.bits[i] & (dNew.bits[i] | dNewT.bits[i]) & ~m.bits[i];
                    if (w == a / 64) x &= ~uint64_t(1) << (a % 64);
                    for (; x; x &= x - 1) {
                        const size_t b = w * 64 + size_t(std::countr_zero(x));
                        if (b < N && leaves(a, b) && leaves(b, a)) { per[a].push_back(uint32_t(a)); per[a].push_back(uint32_t(b)); }
                    }
                }
        });
        std::vector<uint32_t> list;
        for (const auto& v : per) list.insert(list.end(), v.begin(), v.end());
        if (list.empty()) break;
        if (!most) {
            // Ray tracing hardware does all of it in a second or two. Without it a big level gets as much as fits into a fixed amount of work, but never less than what
            // finds most views; a small one gets everything all the same.
            const double work = !gpuVis ? 1e8 : gpuVis->rayQuery() ? 1e300 : 3e8;
            most = uint32_t(in.settings.windowSegments);
            while (most > kWindowBlock && double(most) * double(list.size() / 2) > work) most /= 2;
            stats.windowSegments = most;
        }
        const auto whole = [](uint32_t s) { return (s + kWindowBlock - 1) / kWindowBlock * kWindowBlock; };
        const struct { uint32_t until; double blocked; } tiers[3] = {{whole(most / 16), 1e10}, {whole(most / 4), 2.0}, {whole(most), 0.5}};  // how far a pair gets whose best line is blocked for so long
        const std::vector<uint64_t> before = m.bits;  // every tier looks at the same state
        Matrix known;
        std::fill(fresh.bits.begin(), fresh.bits.end(), 0);
        stats.windowTested += list.size() / 2;
        size_t hits = 0;
        uint32_t done = 0;
        bool failed = false;
        for (const auto& tier : tiers) {
            if (list.empty() || tier.until <= done) continue;
            const uint32_t segments = tier.until - done, seed = round * whole(most) + done;
            std::vector<float> found;
            if (gpuVis && !gpuVis->throughWindows(list, segments, seed, before.data(), found)) {
                warnings.push_back("visibility: the GPU path failed (" + gpuVis->error() + "), the CPU looked through the windows");
                gpuVis = nullptr;
                failed = true;
                break;
            }
            if (!gpuVis) {
                if (!known.n) { known.init(N); known.bits = before; }
                found.assign(list.size() / 2, 0.f);
                parallelFor(found.size(), 8, [&](size_t i0, size_t i1) {
                    for (size_t i = i0; i < i1; ++i) found[i] = float(throughWindows(win, known, bvh, list[i * 2], list[i * 2 + 1], segments, seed));
                });
            }
            done = tier.until;
            size_t kept = 0;
            for (size_t i = 0; i < found.size(); ++i) {
                const uint32_t a = list[i * 2], b = list[i * 2 + 1];
                if (found[i] > 0) {
                    ++hits;
                    for (Matrix* x : {&m, &fresh}) { x->set(a, b); x->set(b, a); }
                } else {
                    list[kept * 2] = a;
                    list[kept * 2 + 1] = b;
                    // the next tier only goes on with the ones that came close
                    const double limit = done == tiers[0].until ? tiers[1].blocked : tiers[2].blocked;
                    if (-found[i] < limit) ++kept;
                }
            }
            list.resize(kept * 2);
        }
        ++stats.windowRounds;
        stats.windowPairs += hits;
        all = failed;
        if (failed) {  // the CPU starts over from what is known by now, with as much work as it can do
            fresh = m;
            most = 0;
        } else if (!hits) {
            break;
        }
    }
}

}  // namespace

VisResult buildVisibility(const VisInput& in, const VisProgress& progress) {
    const auto t0 = Clock::now();
    auto stage = [&](const char* s, double f) { if (progress) progress(s, f); };
    const VisSettings& cfg = in.settings;
    VisStats stats;

    // the biggest cluster count whose visibility table fits
    int maxClusters = 2;
    while (8 + size_t(maxClusters + 1) * size_t((maxClusters + 8) / 8) <= cfg.maxBytes && maxClusters < 65000) ++maxClusters;

    std::vector<LightSurface> noOcc;
    const std::vector<LightSurface>& occ = in.occluders ? *in.occluders : noOcc;
    SplitterIndex splitters;
    splitters.list = buildSplitters(occ, in.zones, cfg.splitMinWidth);
    splitters.build();

    // the occluders, and on the GPU when there is enough work for it (and a device): creating that takes as long as the CPU work before its first use
    OccluderMesh mesh;
    std::optional<TriangleBvh> occluders;
    const auto makeOccluders = [&] {
        if (occluders) return;
        LightingClasses occClasses;
        occClasses.castShadows = {"worldspawn"};
        std::vector<LightSurface> named = occ;
        for (LightSurface& s : named) s.classname = "worldspawn";
        mesh = buildOccluders(named, occClasses);
        occluders.emplace(mesh);
    };
    VisDevice device = cfg.device;
    if (const char* envDevice = std::getenv("MAPEDITOR_VIS_DEVICE")) {
        const std::string e = envDevice;
        device = e == "cpu" ? VisDevice::Cpu : e == "compute" ? VisDevice::Compute : e == "rayquery" ? VisDevice::RayQuery : VisDevice::Auto;
    }
    std::unique_ptr<gpu::VisGpu> gpuVis;
    std::string gpuNote;
    std::future<std::unique_ptr<gpu::VisGpu>> gpuStart;  // the last one here: its thread reads the others
    const auto startGpu = [&] {
        if (gpuStart.valid()) return;
        gpuStart = std::async(std::launch::async, [&mesh, &occluders, &gpuNote, device] {
            std::vector<float> nodes, bvhTris;
            if (device != VisDevice::RayQuery) occluders->exportGpu(nodes, bvhTris);
            return gpu::createVisGpu(mesh.tris, nodes, bvhTris, device != VisDevice::Compute, gpuNote);
        });
    };
    const auto dropGpu = [&] {
        if (!gpuStart.valid()) return;
        gpuStart.get().reset();
        gpuNote.clear();
    };

    Built b;
    std::vector<CellId> cells;
    FaceIndex faces;
    if (in.trace) {
        makeOccluders();
        faces.build(occ);
    }
    Vec3 c{std::max(cfg.cell.x, 0.25), std::max(cfg.cell.y, 0.25), std::max(cfg.cell.z, 0.25)};
    stage("cells", 0.0);
    for (int attempt = 0; attempt < 80; ++attempt) {
        if (!enumerateCells(in.zones, c, size_t(maxClusters) * 6, cells)) { c = c * 1.15; continue; }
        if (in.trace && device != VisDevice::Cpu && cells.size() * cells.size() / 16 >= cfg.gpuMinPairs) {  // sure to be used
            startGpu();
        }
        if (buildTree(in, splitters, in.trace ? &faces : nullptr, in.trace ? &*occluders : nullptr, c, maxClusters, b, cells, stats)) break;
        c = c * 1.15;
    }
    stats.cell = c;
    stats.secondsTree = secondsSince(t0);
    VisResult& r = b.r;
    if (r.nodes.empty()) {  // could not fit even at the biggest size: a single outside cluster
        r.leafs.assign(1, VisLeaf{});
        r.leafs[0].cluster = 0;
        r.nodes.resize(1);
        r.nodes[0].children[0] = r.nodes[0].children[1] = -1;
        r.clusters = 1;
    }
    r.buildIndex();
    const size_t N = size_t(r.clusters);
    Matrix m;
    m.init(N);

    if (!in.trace || N <= 1) {
        std::fill(m.bits.begin(), m.bits.end(), ~uint64_t(0));
    } else {
        // the occluders
        stage("visibility", 0.1);
        stats.pairs = N * (N - 1) / 2;
        if (device != VisDevice::Cpu && (device != VisDevice::Auto || stats.pairs >= cfg.gpuMinPairs)) startGpu();
        else dropGpu();
        const TriangleBvh& bvh = *occluders;
        const auto haveGpu = [&] { if (gpuStart.valid()) gpuVis = gpuStart.get(); };
        // closest hits along rays (8 floats each: origin, tmax, direction, 0) on the GPU or the CPU
        auto traceClosest = [&](const std::vector<float>& rays, size_t count, std::vector<float>& t) {
            haveGpu();
            if (gpuVis && gpuVis->closest(rays, count, t)) return;
            t.assign(count, -1.f);
            parallelFor(count, 2048, [&](size_t i0, size_t i1) {
                for (size_t i = i0; i < i1; ++i) {
                    const float* q = &rays[i * 8];
                    t[i] = float(bvh.closestDistance(Vec3{q[0], q[1], q[2]}, Vec3{q[4], q[5], q[6]}, q[3]));
                }
            });
        };

        // clusters with an open window between them see each other
        const auto tWin = Clock::now();
        const Windows windows = buildWindows(in, r, b, bvh);
        for (size_t ci = 1; ci < N; ++ci)
            for (int o : windows.neighbors[ci]) { m.set(ci, size_t(o)); ++stats.adjacent; }
        stats.secondsWindows += secondsSince(tWin);

        // narrow openings: lines through the gaps between faces and what is behind them
        stage("visibility", 0.2);
        const auto tAp = Clock::now();
        aperturePass(in, occ, r, m, traceClosest, stats);
        stats.secondsAperture = secondsSince(tAp);

        // all pairs: segments between sample points
        stage("visibility", 0.3);
        const auto tPairs = Clock::now();
        const int M = std::max(1, cfg.pairSegments);
        bool onGpu = false;
        haveGpu();
        if (gpuVis) {
            std::vector<float> fpts(b.pts.size() * 4, 0.f);
            for (size_t i = 0; i < b.pts.size(); ++i) { fpts[i * 4] = float(b.pts[i].x); fpts[i * 4 + 1] = float(b.pts[i].y); fpts[i * 4 + 2] = float(b.pts[i].z); }
            onGpu = gpuVis->pairs(fpts, b.ptsFirst, b.ptsCount, uint32_t(M), m.words, m.bits.data());
            if (onGpu) stats.device = gpuVis->device();
            else gpuNote = gpuVis->error();
        }
        if (!onGpu) {
            if (!gpuNote.empty()) r.warnings.push_back("visibility: the GPU path failed (" + gpuNote + "), the CPU traced the segments");
            parallelFor(N - 1, 1, [&](size_t i0, size_t i1) {
                Blockers blockers;
                for (size_t ai = i0 + 1; ai < i1 + 1; ++ai) {
                    const uint32_t na = b.ptsCount[ai];
                    if (!na) continue;
                    const Vec3* pa = b.pts.data() + b.ptsFirst[ai];
                    for (size_t bi = ai + 1; bi < N; ++bi) {
                        const uint32_t nb = b.ptsCount[bi];
                        if (!nb || m.get(ai, bi)) continue;
                        const Vec3* pb = b.pts.data() + b.ptsFirst[bi];
                        for (int k = 0; k < M; ++k) {
                            const Vec3& p = pa[hash32(uint32_t(ai), uint32_t(bi), uint32_t(k)) % na];
                            const Vec3& q = pb[hash32(uint32_t(bi), uint32_t(ai), uint32_t(k)) % nb];
                            if (segmentClear(bvh, p, q, blockers)) { m.set(ai, bi); break; }
                        }
                    }
                }
            });
            stats.device = "cpu";
        }
        stats.secondsPairs = secondsSince(tPairs);

        symmetrize(m);

        for (size_t ci = 0; ci < N; ++ci) m.set(ci, ci);

        // the views the random segments missed: through the windows
        stage("visibility", 0.6);
        const auto tThrough = Clock::now();
        windowPass(in, windows, bvh, m, onGpu ? gpuVis.get() : nullptr, stats, r.warnings);
        stats.secondsWindows += secondsSince(tThrough);

        // view of the neighbours: symmetric, one ring of open neighbours, symmetric again
        stage("visibility", 0.9);
        const auto tDil = Clock::now();
        if (cfg.dilate) {
        Matrix d = m;
        parallelFor(N, 16, [&](size_t i0, size_t i1) {
            for (size_t ci = i0; ci < i1; ++ci)
                for (int o : windows.neighbors[ci])
                    for (size_t w = 0; w < m.words; ++w) d.bits[ci * m.words + w] |= m.bits[size_t(o) * m.words + w];
        });
        m = std::move(d);
        symmetrize(m);
        }
        stats.secondsDilate += secondsSince(tDil);
        // a check of the result: random segments between points of the zones that nothing blocks must join clusters that see each other
        size_t checks = cfg.selfCheck;
        if (const char* e = std::getenv("MAPEDITOR_VIS_CHECK")) checks = size_t(std::strtoull(e, nullptr, 10));
        if (checks > 0) {
            std::mt19937_64 rng(12345);
            std::vector<double> volume;
            double total = 0;
            for (const VisZone& z : in.zones) {
                total += std::max(1e-6, (z.mx.x - z.mn.x) * (z.mx.y - z.mn.y) * (z.mx.z - z.mn.z));
                volume.push_back(total);
            }
            auto uni = [&]() { return std::uniform_real_distribution<double>(0.0, 1.0)(rng); };
            auto pointInZones = [&](Vec3& p) {
                for (int tries = 0; tries < 64; ++tries) {
                    const double t = uni() * total;
                    const size_t zi = size_t(std::lower_bound(volume.begin(), volume.end(), t) - volume.begin());
                    if (zi >= in.zones.size()) continue;
                    const VisZone& z = in.zones[zi];
                    p = {z.mn.x + uni() * (z.mx.x - z.mn.x), z.mn.y + uni() * (z.mx.y - z.mn.y), z.mn.z + uni() * (z.mx.z - z.mn.z)};
                    bool ok = true;
                    for (const auto& [n, d] : z.planes) if (n.dot(p) > d) { ok = false; break; }
                    if (ok && !(in.solids && in.solids->inside(p))) return true;
                }
                return false;
            };
            auto inZones = [&](const Vec3& p) {
                for (const VisZone& z : in.zones) {
                    if (p.x < z.mn.x || p.x > z.mx.x || p.y < z.mn.y || p.y > z.mx.y || p.z < z.mn.z || p.z > z.mx.z) continue;
                    bool ok = true;
                    for (const auto& [n, d] : z.planes) if (n.dot(p) > d) { ok = false; break; }
                    if (ok) return !(in.solids && in.solids->inside(p));
                }
                return false;
            };
            std::vector<std::pair<Vec3, Vec3>> segs;
            segs.reserve(checks);
            for (size_t i = 0; i < checks; ++i) {
                Vec3 p, q;
                if (!pointInZones(p)) continue;
                if (i % 2 == 0) {  // anywhere in the zones
                    if (!pointInZones(q)) continue;
                } else {           // a segment of 3 to 43 m in a random direction (the pairs that are more often clear)
                    const double z = 2 * uni() - 1, phi = 2 * kPi * uni(), rr = std::sqrt(std::max(0.0, 1 - z * z)), len = 3 + 40 * uni();
                    q = p + Vec3{rr * std::cos(phi), z, rr * std::sin(phi)} * len;
                    if (!inZones(q)) continue;
                }
                const int a = r.leafs[size_t(r.leafAt(p))].cluster, o = r.leafs[size_t(r.leafAt(q))].cluster;
                if (a < 1 || o < 1 || a == o || m.get(size_t(a), size_t(o))) continue;  // only the pairs that are reported hidden can be wrong
                segs.push_back({p, q});
            }
            std::vector<char> clear(segs.size(), 0);
            parallelFor(segs.size(), 256, [&](size_t i0, size_t i1) {
                for (size_t i = i0; i < i1; ++i) clear[i] = segmentClear(bvh, segs[i].first, segs[i].second) ? 1 : 0;
            });
            stats.checked = checks;
            for (size_t i = 0; i < segs.size(); ++i)
                if (clear[i]) {
                    ++stats.misses;
                    if (stats.misses <= 5) {
                        const Vec3 &p = segs[i].first, &q = segs[i].second;
                        r.warnings.push_back("visibility check: (" + std::to_string(p.x) + " " + std::to_string(p.y) + " " + std::to_string(p.z) + ") sees (" + std::to_string(q.x) + " " +
                                             std::to_string(q.y) + " " + std::to_string(q.z) + ") but their clusters do not");
                    }
                }
        }
    }
    // the outside sees and is seen by every cluster
    for (size_t ci = 0; ci < N; ++ci) { m.set(0, ci); m.set(ci, 0); }

    // what the playable zones see: the rows of the clusters that have a sample point inside a zone
    r.playableSees.assign(m.words, 0);
    r.playableSees[0] |= 1;
    for (size_t ci = 1; ci < N; ++ci) {
        bool inside = false;
        if (!in.trace || N <= 1) inside = true;
        else
            for (uint32_t k = 0; k < b.ptsCount[ci] && !inside; ++k) {
                const Vec3& p = b.pts[b.ptsFirst[ci] + k];
                for (const VisZone& z : in.zones) {
                    if (p.x < z.mn.x || p.x > z.mx.x || p.y < z.mn.y || p.y > z.mx.y || p.z < z.mn.z || p.z > z.mx.z) continue;
                    bool ok = true;
                    for (const auto& [n, d] : z.planes) if (n.dot(p) > d) { ok = false; break; }
                    if (ok) { inside = true; break; }
                }
            }
        if (inside) for (size_t w = 0; w < m.words; ++w) r.playableSees[w] |= m.bits[ci * m.words + w];
    }
    r.words = m.words;
    r.bits = std::move(m.bits);
    stats.bytes = 8 + N * ((N + 7) / 8);
    stats.seconds = secondsSince(t0);
    if (stats.device.empty()) stats.device = "none";
    r.stats = stats;
    return r;
}

}  // namespace core
