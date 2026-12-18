// tools/gizmo_overlay -- the transform gizmo as coloured lines (the drawing half of shell/src/render/renderer.ts: axis arrows, rotation rings, scale handles).
// Thread: any (pure).
// Spec: 08_MILESTONES.md T4.1.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "render/line_vertex.h"
#include "render/viewport_settings.h"
#include "tools/gizmo.h"

namespace native::tools {

// The gizmo for `mode` at `pivot` with handles of `length` metres; `active` (-1 = none) is the axis under the cursor or being dragged (drawn yellow).
// Two vertices a line.
std::vector<render::LineVertex> gizmoLines(const Vec3& pivot, double length, render::GizmoMode mode, Axis active);

// The diamond at the tip of a selected point entity's direction arrow (REQUIREMENTS 33 H2); while dragged it is white and the line from the arrow's base is drawn.
std::vector<render::LineVertex> angleHandleLines(const Vec3& base, const Vec3& tip, const Vec3& right, const Vec3& up, double half, bool active);
// The origin handle of a brush entity with a custom origin: a square of half-size `half` metres in the view plane (`right`, `up`), plus a cross; white when
// `active` (the origin is the thing being edited), else amber.
std::vector<render::LineVertex> originHandleLines(const Vec3& origin, const Vec3& right, const Vec3& up, double half, bool active);

// The face under the pointer while Alt is held: its outline (closed polygon, one line per edge) and an arrow from `centre`
// along `normal` of `arrowLength` metres (shaft + 4 head lines, the same shape as MainWindow::faceDragLines draws).
// Two vertices a line: 2 * (polygon.size() + 5) vertices; empty when polygon.size() < 3.
std::vector<render::LineVertex> faceHoverLines(const std::vector<Vec3>& polygon, const Vec3& centre, const Vec3& normal,
                                               double arrowLength, uint32_t color);

// Which resize cursor fits a drag along a direction on screen (pixels, y down). nullopt when the direction is shorter than
// 2 px (the face looks straight at the camera).
enum class ResizeCursor { Horizontal, Vertical, DiagonalDown, DiagonalUp };   // DiagonalDown = "\" (Qt::SizeFDiagCursor), DiagonalUp = "/" (Qt::SizeBDiagCursor)
std::optional<ResizeCursor> resizeCursorFor(double dx, double dy);

} // namespace native::tools
