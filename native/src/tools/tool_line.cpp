// tools/tool_line -- see tool_line.h.
#include "tools/tool_line.h"

#include "tools/status_text.h"

namespace native::tools {

std::string toolStepText(ToolStep step, const ToolLineInfo& info) {
    switch (step) {
    case ToolStep::Select:
        return std::string("Select: click an object, drag for a box selection") + (info.filter.empty() ? "" : " (only " + info.filter + ")") +
               (info.sharedPivot ? " (pivot: middle of the selection)" : "");
    case ToolStep::Mesh:
        switch (info.element) {
        case mesh::SelMode::Vertex: return "Mesh: click a vertex, drag for a box selection";
        case mesh::SelMode::Edge: return "Mesh: click an edge, drag for a box selection";
        default: return "Mesh: click a face, drag for a box selection";
        }
    case ToolStep::BoxStart:
        return "Box: press on a surface or the grid and drag the footprint";
    case ToolStep::BoxRect:
        return "Box: release to set the footprint (" + shortNumber(info.w) + " x " + shortNumber(info.d) + " m)";
    case ToolStep::BoxHeight:
        return "Box: move for the height, click to finish (" + shortNumber(info.w) + " x " + shortNumber(info.d) + " x " + shortNumber(info.h) + " m)";
    case ToolStep::Extrude:
        return "Extrude face: move for the height, type it or click to finish (" + shortNumber(info.h) + " m" +
               (info.points > 1 ? ", " + std::to_string(info.points) + " faces" : "") + ")";
    case ToolStep::Outline:
        return "Polygon: click the corners (" + std::to_string(info.points) + " placed), the first point or Enter closes, Backspace removes";
    case ToolStep::Hull:
        return "Points: click 4 or more in space (" + std::to_string(info.points) + " placed), Enter makes the brush, drag a point to move it";
    case ToolStep::Decal:
        return "Decal: click a surface to place a " + shortNumber(info.decalW) + " x " + shortNumber(info.decalH) + " m decal";
    case ToolStep::Clipper:
        if (info.points >= 3) return "Clipper: 3 points placed, Enter cuts";
        if (info.points == 2) return "Clipper: 2 points placed, Enter cuts or click a third";
        return "Clipper: click 2 or 3 points (" + std::to_string(info.points) + " placed)";
    case ToolStep::Measure:
        if (info.points == 0) return "Measure: click the first point";
        if (info.points == 1) return "Measure: click the second point";
        return "Measure: click to start again";
    case ToolStep::Knife:
        if (info.points == 0) return "Knife: click on the edges to cut";
        return "Knife: " + std::to_string(info.points) + " points, Enter cuts";
    case ToolStep::Uv:
        return "UV: drag a face to shift its texture, the ring to turn it, a handle to stretch it (Ctrl+click picks the texture, Ctrl+Shift+click applies it)";
    case ToolStep::Transform:
        return (info.label.empty() ? std::string("Transform") : info.label + ": move the mouse, click to confirm") +
               (info.sharedPivot ? " (pivot: middle of the selection)" : "");
    }
    return {};
}

std::string toolStepContext(ToolStep step) {
    switch (step) {
    case ToolStep::Clipper: return "brush:clipper";
    case ToolStep::Measure: return "tool:measure";
    case ToolStep::Knife: return "mesh:knife";
    case ToolStep::Mesh: return "mode:mesh";
    case ToolStep::Transform: return "modal:transform";
    case ToolStep::BoxStart:
    case ToolStep::BoxRect:
    case ToolStep::BoxHeight: return "tool:box";
    case ToolStep::Extrude: return "tool:box";
    case ToolStep::Outline: return "tool:box";
    case ToolStep::Hull: return "tool:box";
    case ToolStep::Decal: return "tool:decal";
    case ToolStep::Uv: return "tool:uv";
    case ToolStep::Select: return "tool:select";
    }
    return "tool:select";
}

std::string toolLine(const std::string& stepText, const std::string& keys) {
    if (keys.empty()) return stepText;
    return stepText + "  \xC2\xB7  " + keys;
}

} // namespace native::tools
