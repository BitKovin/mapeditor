// tools/texturing/wall_preview -- the picture of the Texture Properties window (port of shell/src/model/texPreview.ts): a flat wall textured with the DRAFT properties
// through the same plan the viewports use (core::texplan::makePlan), so the window shows what the level gets. Pure; the widget only paints the pieces.
// Thread: any (pure).
#pragma once

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <core/texplan.h>

namespace native::tools::tex {

using Point = std::array<double, 2>;

struct PreviewPiece {
    std::string texture;
    std::vector<Point> poly;   // wall metres, y up
    std::vector<Point> uv;     // per vertex, in repeats of `texture`
};
struct WallPicture {
    std::vector<PreviewPiece> pieces;
    bool cut = true;           // false: the wall would need too many cells, drawn as a plain repeat (the window says so)
};

/// `scaleMul` stretches the texture on the wall (1 = natural size); it is what makes the heat map show something.
WallPicture wallPicture(const core::texplan::TexInfo& draft, const core::texplan::InfoFn& lookup, double wallW, double wallH, double scaleMul = 1);

/// The affine map {a, b, c, d, e, f} (x' = a x + c y + e, y' = b x + d y + f) taking texture PIXELS to canvas pixels, from three vertices; nullopt when degenerate.
std::optional<std::array<double, 6>> pieceTransform(const PreviewPiece& piece, const std::function<Point(const Point&)>& toCanvas, double texW, double texH);

/// Dragging the alternate texture: a pointer movement of (dx, dy) wall metres (y up) moves its pattern by that many repeats of the alternate texture.
Point dragAltOffset(const Point& offset, double dxMetres, double dyMetres, const core::texplan::TexInfo& alt, double scaleMul = 1);

} // namespace native::tools::tex
