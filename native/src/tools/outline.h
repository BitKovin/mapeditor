// tools/outline -- a brush drawn from placed points (BR.4): the outline on the working plane (checks, the split of a concave one into convex pieces) and the
// prism over it. The hull of free points is brush_ops::hullBrush. Thread: any (pure).
#pragma once

#include <core/brush.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace native::tools {

using Point2 = std::array<double, 2>;

// Why the outline cannot be closed ("" = it can): fewer than 3 points, all on one line, edges that cross, or (when `convexOnly`) concave.
std::string outlineProblem(const std::vector<Point2>& outline, bool convexOnly = true);
bool isConvexOutline(const std::vector<Point2>& outline);
// A simple polygon as convex pieces (ears, merged while they stay convex), counter-clockwise; empty when the outline is not simple.
std::vector<std::vector<Point2>> splitConvex(const std::vector<Point2>& outline);

// The prism over a planar convex outline given in space, `height` along `normal` (negative = the other way). Nullopt when it would not be a solid.
std::optional<core::Brush> prismFromOutline(const std::string& id, const std::vector<core::Vec3>& outline, const core::Vec3& normal, double height,
                                            const std::string& texture);

} // namespace native::tools
