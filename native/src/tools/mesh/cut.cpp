#include "tools/mesh/cut.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_set>

namespace native::tools::mesh {

using core::Brush;
using core::BrushFace;
using core::Vec3;

namespace {

OpResult fail(const std::string& message) {
    OpResult r;
    r.error = message;
    return r;
}

bool has(const std::vector<uint32_t>& v, uint32_t x) { return std::find(v.begin(), v.end(), x) != v.end(); }

// Rebuilds the brush with every face replaced by its pieces and finishes with the UV maps kept per piece.
OpResult rebuild(const Brush& b, std::vector<Vec3> vertices, const std::function<std::vector<BrushFace>(const BrushFace&, const std::function<uint32_t()>&)>& perFace,
                 const std::function<std::vector<Edge>(const Brush&)>& selEdges, const tp::InfoFn& info) {
    uint32_t next = nextFaceId(b);
    const std::function<uint32_t()> newId = [&next] { return next++; };
    std::map<uint32_t, uint32_t> splitFrom;
    Brush nb = b;
    nb.vertices = std::move(vertices);
    nb.faces.clear();
    for (const BrushFace& f : b.faces) {
        std::vector<BrushFace> pieces = perFace(f, newId);
        for (const BrushFace& p : pieces)
            if (p.id != f.id) splitFrom[p.id] = f.id;
        for (BrushFace& p : pieces) nb.faces.push_back(std::move(p));
    }
    Cleaned c = finish(nb, selFromEdges(nb, selEdges(nb)), info, &b, splitFrom);
    OpResult r;
    r.brush = std::move(c.brush);
    r.sel = std::move(c.sel);
    return r;
}

void addUnique(std::vector<Edge>& list, const Edge& e) {
    if (std::find(list.begin(), list.end(), e) == list.end()) list.push_back(e);
}

// ---- flat geometry of one face: (u, v) with the loop counter-clockwise ----

struct P2 {
    double x = 0, y = 0;
};
double turn(const P2& a, const P2& b, const P2& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
constexpr double kFlat = 1e-9;

bool convexLoop(const std::vector<uint32_t>& loop, const std::map<uint32_t, P2>& at) {
    for (size_t i = 0; i < loop.size(); ++i)
        if (turn(at.at(loop[i]), at.at(loop[(i + 1) % loop.size()]), at.at(loop[(i + 2) % loop.size()])) < -kFlat) return false;
    return true;
}

bool insidePolygon(const P2& p, const std::vector<uint32_t>& loop, const std::map<uint32_t, P2>& at) {
    bool in = false;
    for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        const P2 &a = at.at(loop[i]), &b = at.at(loop[j]);
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

bool segmentsCross(const P2& a, const P2& b, const P2& c, const P2& d) {
    const double s = turn(a, b, c), t = turn(a, b, d), u = turn(c, d, a), v = turn(c, d, b);
    return ((s > kFlat && t < -kFlat) || (s < -kFlat && t > kFlat)) && ((u > kFlat && v < -kFlat) || (u < -kFlat && v > kFlat));
}

// Divides a simple polygon into convex ones: ears are cut off, then neighbours are joined again while the union stays convex.
std::vector<std::vector<uint32_t>> convexPieces(const std::vector<uint32_t>& loop, const std::map<uint32_t, P2>& at) {
    if (convexLoop(loop, at)) return {loop};
    std::vector<std::vector<uint32_t>> pieces;
    std::vector<uint32_t> rest = loop;
    while (rest.size() > 3) {
        const size_t n = rest.size();
        size_t ear = n;
        for (size_t i = 0; i < n && ear == n; ++i) {
            const uint32_t a = rest[(i + n - 1) % n], b = rest[i], c = rest[(i + 1) % n];
            if (turn(at.at(a), at.at(b), at.at(c)) <= kFlat) continue;
            bool blocked = false;
            for (uint32_t v : rest) {
                if (v == a || v == b || v == c) continue;
                const P2& p = at.at(v);
                if (turn(at.at(a), at.at(b), p) >= -kFlat && turn(at.at(b), at.at(c), p) >= -kFlat && turn(at.at(c), at.at(a), p) >= -kFlat) {
                    blocked = true;
                    break;
                }
            }
            if (!blocked) ear = i;
        }
        if (ear == n) return {};   // not a simple polygon
        pieces.push_back({rest[(ear + n - 1) % n], rest[ear], rest[(ear + 1) % n]});
        rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(ear));
    }
    pieces.push_back(rest);
    for (bool merged = true; merged;) {
        merged = false;
        for (size_t x = 0; x < pieces.size() && !merged; ++x)
            for (size_t y = 0; y < pieces.size() && !merged; ++y) {
                if (x == y) continue;
                const std::vector<uint32_t>&A = pieces[x], &B = pieces[y];
                for (size_t i = 0; i < A.size() && !merged; ++i) {
                    const uint32_t u = A[i], v = A[(i + 1) % A.size()];
                    for (size_t j = 0; j < B.size(); ++j) {
                        if (B[j] != v || B[(j + 1) % B.size()] != u) continue;
                        std::vector<uint32_t> joined;
                        for (size_t k = 0; k < A.size(); ++k) joined.push_back(A[(i + 1 + k) % A.size()]);   // v ... u
                        for (size_t k = 2; k < B.size(); ++k) joined.push_back(B[(j + k) % B.size()]);        // B's others, after u
                        if (!convexLoop(joined, at)) break;
                        pieces[x] = std::move(joined);
                        pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(y));
                        merged = true;
                        break;
                    }
                }
            }
    }
    return pieces;
}

// Cuts the piece that holds both ends of `path` (a, inner..., b) along it. False when the path does not run inside it.
bool splitAlong(std::vector<BrushFace>& pieces, const std::vector<uint32_t>& path, const std::map<uint32_t, P2>& at, const std::function<uint32_t()>& newId) {
    const uint32_t a = path.front(), b = path.back();
    if (a == b) return false;
    for (size_t k = 0; k < pieces.size(); ++k) {
        const BrushFace p = pieces[k];
        const size_t n = p.loop.size();
        const size_t i = static_cast<size_t>(std::find(p.loop.begin(), p.loop.end(), a) - p.loop.begin());
        const size_t j = static_cast<size_t>(std::find(p.loop.begin(), p.loop.end(), b) - p.loop.begin());
        if (i >= n || j >= n) continue;
        bool inside = true;
        for (size_t x = 1; x + 1 < path.size(); ++x) inside = inside && insidePolygon(at.at(path[x]), p.loop, at);
        for (size_t x = 0; x + 1 < path.size() && inside; ++x) {
            for (size_t e = 0; e < n && inside; ++e)
                if (segmentsCross(at.at(path[x]), at.at(path[x + 1]), at.at(p.loop[e]), at.at(p.loop[(e + 1) % n]))) inside = false;
            for (size_t y = x + 2; y + 1 < path.size() && inside; ++y)
                if (segmentsCross(at.at(path[x]), at.at(path[x + 1]), at.at(path[y]), at.at(path[y + 1]))) inside = false;
        }
        if (!inside) continue;
        const auto arc = [&](size_t from, size_t to) {
            std::vector<uint32_t> loop;
            for (size_t x = from;; x = (x + 1) % n) {
                loop.push_back(p.loop[x]);
                if (x == to) break;
            }
            return loop;
        };
        std::vector<uint32_t> first = arc(i, j), second = arc(j, i);
        first.insert(first.end(), path.rbegin() + 1, path.rend() - 1);
        second.insert(second.end(), path.begin() + 1, path.end() - 1);
        std::vector<std::vector<uint32_t>> loops = convexPieces(first, at);
        const std::vector<std::vector<uint32_t>> other = convexPieces(second, at);
        if (loops.empty() || other.empty()) return false;
        loops.insert(loops.end(), other.begin(), other.end());
        std::vector<BrushFace> made;
        for (size_t x = 0; x < loops.size(); ++x) {
            if (x == 0) {
                BrushFace f = p;
                f.loop = loops[x];
                made.push_back(std::move(f));
            } else {
                made.push_back(cloneFace(p, newId(), loops[x]));
            }
        }
        pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(k));
        pieces.insert(pieces.begin() + static_cast<std::ptrdiff_t>(k), made.begin(), made.end());
        return true;
    }
    return false;
}

} // namespace

SplitPieces splitFace(const BrushFace& f, const std::vector<std::pair<uint32_t, uint32_t>>& chords, const std::function<uint32_t()>& newId) {
    SplitPieces out;
    out.pieces.push_back(f);
    for (const auto& [a, c] : chords) {
        size_t k = out.pieces.size();
        for (size_t x = 0; x < out.pieces.size(); ++x)
            if (has(out.pieces[x].loop, a) && has(out.pieces[x].loop, c)) {
                k = x;
                break;
            }
        if (k >= out.pieces.size()) continue;
        const BrushFace p = out.pieces[k];
        const size_t n = p.loop.size();
        const size_t i = static_cast<size_t>(std::find(p.loop.begin(), p.loop.end(), a) - p.loop.begin());
        const size_t j = static_cast<size_t>(std::find(p.loop.begin(), p.loop.end(), c) - p.loop.begin());
        if ((i + 1) % n == j || (j + 1) % n == i || i == j) continue;
        auto arc = [&](size_t from, size_t to) {
            std::vector<uint32_t> loop;
            for (size_t x = from;; x = (x + 1) % n) {
                loop.push_back(p.loop[x]);
                if (x == to) break;
            }
            return loop;
        };
        BrushFace first = p;
        first.loop = arc(i, j);
        BrushFace second = cloneFace(p, newId(), arc(j, i));
        out.pieces[k] = std::move(first);
        out.pieces.insert(out.pieces.begin() + static_cast<std::ptrdiff_t>(k) + 1, std::move(second));
        out.made.push_back({a, c});
    }
    return out;
}

OpResult connectVerts(const Brush& b, const std::vector<uint32_t>& verts, const tp::InfoFn& info) {
    const std::unordered_set<uint32_t> vs(verts.begin(), verts.end());
    if (vs.size() < 2) return fail("Connect: select two or more vertices that share a face");
    std::vector<Edge> chords;
    OpResult r = rebuild(b, b.vertices, [&](const BrushFace& f, const std::function<uint32_t()>& newId) {
        std::vector<uint32_t> at;
        for (uint32_t v : f.loop)
            if (vs.count(v)) at.push_back(v);
        if (at.size() < 2) return std::vector<BrushFace>{f};
        std::vector<std::pair<uint32_t, uint32_t>> pairs;
        if (at.size() == 2) pairs.push_back({at[0], at[1]});
        else
            for (size_t i = 0; i < at.size(); ++i) pairs.push_back({at[i], at[(i + 1) % at.size()]});
        SplitPieces s = splitFace(f, pairs, newId);
        for (const auto& [a, c] : s.made) chords.push_back(edgeKey(a, c));
        return s.pieces;
    }, [&](const Brush&) { return chords; }, info);
    if (chords.empty()) return fail("Connect: no face holds two selected vertices that are not already joined by an edge");
    return r;
}

OpResult subdivideEdges(const Brush& b, const std::vector<Edge>& edgeKeys, int cuts, const tp::InfoFn& info) {
    std::vector<Edge> es;
    for (const Edge& e : edgeKeys) addUnique(es, e);
    if (es.empty()) return fail("Subdivide: select one or more edges");
    cuts = std::max(1, std::min(64, cuts));
    std::vector<Vec3> vertices = b.vertices;
    std::map<Edge, std::vector<uint32_t>> along;   // edge -> the new vertices from its lower index to its higher
    std::vector<uint32_t> fresh;
    for (const Edge& k : es) {
        if (k.a >= b.vertices.size() || k.b >= b.vertices.size()) continue;
        std::vector<uint32_t> ids;
        for (int i = 1; i <= cuts; ++i) {
            ids.push_back(static_cast<uint32_t>(vertices.size()));
            fresh.push_back(ids.back());
            vertices.push_back(b.vertices[k.a] + (b.vertices[k.b] - b.vertices[k.a]) * (static_cast<double>(i) / (cuts + 1)));
        }
        along[k] = ids;
    }
    std::vector<Edge> chords;
    return [&] {
        OpResult r = rebuild(b, vertices, [&](const BrushFace& f, const std::function<uint32_t()>& newId) {
            std::vector<uint32_t> loop;
            std::vector<std::vector<uint32_t>> runs;
            for (size_t i = 0; i < f.loop.size(); ++i) {
                const uint32_t v = f.loop[i], w = f.loop[(i + 1) % f.loop.size()];
                loop.push_back(v);
                const auto it = along.find(edgeKey(v, w));
                if (it == along.end()) continue;
                std::vector<uint32_t> run = it->second;
                if (!(v < w)) std::reverse(run.begin(), run.end());
                loop.insert(loop.end(), run.begin(), run.end());
                runs.push_back(run);
            }
            if (runs.empty()) return std::vector<BrushFace>{f};
            BrushFace g = f;
            g.loop = loop;
            g.uvs.clear();   // re-evaluated from the face's map by finish
            std::vector<std::pair<uint32_t, uint32_t>> pairs;
            if (runs.size() == 2) {
                for (size_t i = 0; i < runs[0].size(); ++i) pairs.push_back({runs[0][i], runs[1][runs[1].size() - 1 - i]});
            } else if (runs.size() > 2 && cuts == 1) {
                for (size_t i = 0; i < runs.size(); ++i) pairs.push_back({runs[i][0], runs[(i + 1) % runs.size()][0]});
            }
            SplitPieces s = splitFace(g, pairs, newId);
            for (const auto& [a, c] : s.made) chords.push_back(edgeKey(a, c));
            return s.pieces;
        }, [&](const Brush& nb) {
            if (!chords.empty()) return chords;
            const std::unordered_set<uint32_t> freshSet(fresh.begin(), fresh.end());
            std::vector<uint32_t> all = fresh;
            for (const Edge& e : es) {
                all.push_back(e.a);
                all.push_back(e.b);
            }
            std::vector<Edge> out;
            for (const Edge& e : selFromVerts(nb, all).edges)
                if (freshSet.count(e.a) || freshSet.count(e.b)) out.push_back(e);
            return out;
        }, info);
        return r;
    }();
}

Vec3 knifePos(const Brush& b, const KnifePoint& p) {
    if (p.inFace) return p.pos;
    if (p.onVertex) return b.vertices[p.vertex];
    return b.vertices[p.edge.a] + (b.vertices[p.edge.b] - b.vertices[p.edge.a]) * p.t;
}

OpResult knifeCut(const Brush& b, const std::vector<KnifePoint>& points, const tp::InfoFn& info) {
    if (points.size() < 2) return fail("Knife: click at least two points on edges or vertices");
    std::vector<Vec3> vertices = b.vertices;
    struct Cut {
        double t;
        uint32_t v;
    };
    std::map<Edge, std::vector<Cut>> onEdge;   // edge -> the new vertices sorted by t
    std::vector<uint32_t> ids;
    std::map<uint32_t, uint32_t> innerFace;   // a new vertex inside a face -> that face
    for (const KnifePoint& p : points) {
        if (p.inFace) {
            innerFace[static_cast<uint32_t>(vertices.size())] = p.face;
            ids.push_back(static_cast<uint32_t>(vertices.size()));
            vertices.push_back(p.pos);
            continue;
        }
        if (p.onVertex) {
            ids.push_back(p.vertex);
            continue;
        }
        const double t = std::min(1.0, std::max(0.0, p.t));
        if (t < 1e-6) {
            ids.push_back(p.edge.a);
            continue;
        }
        if (t > 1 - 1e-6) {
            ids.push_back(p.edge.b);
            continue;
        }
        std::vector<Cut>& list = onEdge[p.edge];
        auto hit = std::find_if(list.begin(), list.end(), [&](const Cut& x) { return std::abs(x.t - t) < 1e-6; });
        if (hit == list.end()) {
            list.push_back({t, static_cast<uint32_t>(vertices.size())});
            vertices.push_back(knifePos(b, KnifePoint::onEdge(p.edge, t)));
            std::sort(list.begin(), list.end(), [](const Cut& x, const Cut& y) { return x.t < y.t; });
            hit = std::find_if(list.begin(), list.end(), [&](const Cut& x) { return std::abs(x.t - t) < 1e-6; });
        }
        ids.push_back(hit->v);
    }
    std::vector<Edge> chords;
    OpResult r = rebuild(b, vertices, [&](const BrushFace& f, const std::function<uint32_t()>& newId) {
        std::vector<uint32_t> loop;
        for (size_t i = 0; i < f.loop.size(); ++i) {
            const uint32_t v = f.loop[i], w = f.loop[(i + 1) % f.loop.size()];
            loop.push_back(v);
            const auto it = onEdge.find(edgeKey(v, w));
            if (it == onEdge.end()) continue;
            std::vector<Cut> list = it->second;
            if (!(v < w)) std::reverse(list.begin(), list.end());
            for (const Cut& c : list) loop.push_back(c.v);
        }
        BrushFace g = f;
        g.loop = loop;
        if (loop.size() != f.loop.size()) g.uvs.clear();   // re-evaluated from the face's map by finish
        std::vector<std::pair<uint32_t, uint32_t>> pairs;
        for (size_t i = 1; i < ids.size(); ++i)
            if (has(loop, ids[i - 1]) && has(loop, ids[i]) && ids[i - 1] != ids[i]) pairs.push_back({ids[i - 1], ids[i]});
        // bent cuts: from a point of the outline over points inside this face to the next point of the outline
        std::vector<std::vector<uint32_t>> paths;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (!has(loop, ids[i])) continue;
            std::vector<uint32_t> path{ids[i]};
            size_t j = i + 1;
            for (; j < ids.size(); ++j) {
                const auto in = innerFace.find(ids[j]);
                if (in == innerFace.end() || in->second != f.id) break;
                path.push_back(ids[j]);
            }
            if (path.size() > 1 && j < ids.size() && has(loop, ids[j])) {
                path.push_back(ids[j]);
                paths.push_back(std::move(path));
            }
        }
        if (pairs.empty() && paths.empty()) return std::vector<BrushFace>{loop.size() == f.loop.size() ? f : g};
        SplitPieces s = splitFace(g, pairs, newId);
        for (const auto& [a, c] : s.made) chords.push_back(edgeKey(a, c));
        if (!paths.empty()) {
            const Vec3 n = b.faceNormal(f);
            const Vec3 helper = std::fabs(n.y) < 0.9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
            Vec3 u{helper.y * n.z - helper.z * n.y, helper.z * n.x - helper.x * n.z, helper.x * n.y - helper.y * n.x};
            u = u * (1.0 / std::sqrt(u.x * u.x + u.y * u.y + u.z * u.z));
            const Vec3 v{n.y * u.z - n.z * u.y, n.z * u.x - n.x * u.z, n.x * u.y - n.y * u.x};
            std::map<uint32_t, P2> flat;
            const auto place = [&](uint32_t id) {
                const Vec3& q = vertices[id];
                flat[id] = {q.x * u.x + q.y * u.y + q.z * u.z, q.x * v.x + q.y * v.y + q.z * v.z};
            };
            for (uint32_t id : loop) place(id);
            for (const auto& path : paths)
                for (uint32_t id : path) place(id);
            for (const auto& path : paths)
                if (splitAlong(s.pieces, path, flat, newId)) {
                    s.pieces.front().uvs.clear();
                    for (BrushFace& piece : s.pieces) piece.uvs.clear();
                    for (size_t x = 1; x < path.size(); ++x) chords.push_back(edgeKey(path[x - 1], path[x]));
                }
        }
        return s.pieces;
    }, [&](const Brush&) { return chords; }, info);
    if (chords.empty()) return fail("Knife: no two consecutive points lie on the same face across it");
    return r;
}

} // namespace native::tools::mesh
