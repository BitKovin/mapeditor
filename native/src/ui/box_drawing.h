// ui/box_drawing -- the state of a box / shape being drawn (T4.2): phase 1 drags the rectangle on a plane, phase 2 chooses the height, a click commits.
// Thread: UI thread.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <core/math3.h>

#include "render/math3d.h"
#include "tools/box_tool.h"

namespace native::render { class ViewportWindow; }

namespace native::ui {

struct BoxDrawing {
    enum class Phase { Rect, Height, Outline, Hull };   // Outline / Hull: points are being placed (BR.4)
    // A face being extruded into a new brush (BR.3 Alt-drag, BR.5 double click): the drawing is then in the Height phase from the start.
    struct Face {
        std::string entityId, brushId;
        uint32_t faceId = 0;
        std::vector<core::Vec3> outline;
        core::Vec3 normal{0, 1, 0};
    };
    std::vector<Face> faces;       // empty = a rectangle / shape as usual
    bool dragging = false;         // Alt-drag: releasing the button finishes
    double startT = 0;             // where along the normal the pointer was at the start
    render::Vec3 centre;           // of the first face
    std::string typed;             // a typed height
    std::vector<render::Vec3> points;          // placed points (Outline / Hull); kept in Height so Backspace goes back
    std::optional<render::Vec3> hover;         // where the next click would put a point
    int dragPoint = -1;                        // Hull: the point being dragged
    render::Vec3 dragOrigin;
    double dragDepth = 0, dragY = 0;
    render::ViewportWindow* viewport = nullptr;
    Phase phase = Phase::Rect;
    tools::DrawPlane plane;
    render::Vec3 start, current;   // phase 1: the drag's start and the point under the pointer on the plane
    tools::Rect rect;              // phase 2: the finished rectangle
    double height = 0;
};

} // namespace native::ui
