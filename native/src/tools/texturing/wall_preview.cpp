// tools/texturing/wall_preview -- see wall_preview.h.
#include "tools/texturing/wall_preview.h"

#include <cmath>

namespace native::tools::tex {

namespace tp = core::texplan;

WallPicture wallPicture(const tp::TexInfo& draft, const tp::InfoFn& lookup, double wallW, double wallH, double scaleMul) {
    WallPicture out;
    const tp::V2 natural = tp::naturalSize(draft);
    const double su = natural[0] * scaleMul, sv = natural[1] * scaleMul;
    if (!(su > 0) || !(sv > 0) || !(wallW > 0) || !(wallH > 0)) return out;
    // image axes: u to the right, v downwards (v = 0 at the top of the wall)
    const tp::UvAffine map{{1 / su, 0, 0, 0}, {0, -1 / sv, 0, wallH / sv}};
    const tp::Extent extent{0, wallW / su, 0, wallH / sv};
    const tp::PlanPtr plan = tp::makePlan(draft, lookup, map, extent);
    const std::array<tp::V3, 4> corners{{{0, 0, 0}, {wallW, 0, 0}, {wallW, wallH, 0}, {0, wallH, 0}}};
    const std::array<std::array<tp::V3, 3>, 2> tris{{{corners[0], corners[1], corners[2]}, {corners[0], corners[2], corners[3]}}};
    out.cut = plan != nullptr;
    for (const auto& t : tris) {
        if (!plan) {
            PreviewPiece p;
            p.texture = draft.path;
            for (const tp::V3& q : t) {
                p.poly.push_back({q[0], q[1]});
                p.uv.push_back({q[0] / su, (wallH - q[1]) / sv});
            }
            out.pieces.push_back(std::move(p));
            continue;
        }
        for (const tp::Piece& piece : plan->pieces(t)) {
            PreviewPiece p;
            p.texture = piece.texture;
            for (const tp::PieceVert& v : piece.verts) {
                p.poly.push_back({v.w[0] * t[0][0] + v.w[1] * t[1][0] + v.w[2] * t[2][0], v.w[0] * t[0][1] + v.w[1] * t[1][1] + v.w[2] * t[2][1]});
                p.uv.push_back({v.uv[0], v.uv[1]});
            }
            if (p.poly.size() >= 3) out.pieces.push_back(std::move(p));
        }
    }
    return out;
}

std::optional<std::array<double, 6>> pieceTransform(const PreviewPiece& piece, const std::function<Point(const Point&)>& toCanvas, double texW, double texH) {
    const size_t n = piece.poly.size();
    if (n < 3 || piece.uv.size() != n) return std::nullopt;
    double best = -1;
    size_t bi = 1, bj = 2;
    for (size_t i = 1; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            const double a = std::fabs((piece.uv[i][0] - piece.uv[0][0]) * (piece.uv[j][1] - piece.uv[0][1]) - (piece.uv[j][0] - piece.uv[0][0]) * (piece.uv[i][1] - piece.uv[0][1]));
            if (a > best) {
                best = a;
                bi = i;
                bj = j;
            }
        }
    if (best < 1e-12) return std::nullopt;
    const size_t ks[3] = {0, bi, bj};
    Point px[3], cv[3];
    for (int k = 0; k < 3; ++k) {
        px[k] = {piece.uv[ks[k]][0] * texW, piece.uv[ks[k]][1] * texH};
        cv[k] = toCanvas(piece.poly[ks[k]]);
    }
    const double d = (px[1][0] - px[0][0]) * (px[2][1] - px[0][1]) - (px[2][0] - px[0][0]) * (px[1][1] - px[0][1]);
    if (std::fabs(d) < 1e-12) return std::nullopt;
    const auto solve = [&](int k) {
        const double d1 = cv[1][static_cast<size_t>(k)] - cv[0][static_cast<size_t>(k)], d2 = cv[2][static_cast<size_t>(k)] - cv[0][static_cast<size_t>(k)];
        const double a = (d1 * (px[2][1] - px[0][1]) - d2 * (px[1][1] - px[0][1])) / d;
        const double b = (d2 * (px[1][0] - px[0][0]) - d1 * (px[2][0] - px[0][0])) / d;
        return std::array<double, 3>{a, b, cv[0][static_cast<size_t>(k)] - a * px[0][0] - b * px[0][1]};
    };
    const auto x = solve(0), y = solve(1);
    return std::array<double, 6>{x[0], y[0], x[1], y[1], x[2], y[2]};
}

Point dragAltOffset(const Point& offset, double dxMetres, double dyMetres, const tp::TexInfo& alt, double scaleMul) {
    const tp::V2 natural = tp::naturalSize(alt);
    if (!(natural[0] > 0) || !(natural[1] > 0) || !(scaleMul > 0)) return offset;
    // the pattern follows the pointer: moving right shifts u backwards; v grows downwards
    return {offset[0] - dxMetres / (natural[0] * scaleMul), offset[1] + dyMetres / (natural[1] * scaleMul)};
}

} // namespace native::tools::tex
