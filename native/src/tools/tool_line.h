// tools/tool_line -- the permanent tool line (DX.2): one sentence that says what the next click does while a tool is active, with the keys of that step.
// Pure functions of the tool state; the main window fills a ToolLineInfo from it and joins the keymap bindings behind it (toolLine).
// Thread: any (pure). Spec: native_rewrite/15_DEVELOPER_EXPERIENCE.md 3.2.
#pragma once

#include <string>

#include "tools/mesh/topology.h"

namespace native::tools {

// The step the tool is in: what the next click does.
enum class ToolStep { Select, Mesh, BoxStart, BoxRect, BoxHeight, Extrude, Outline, Hull, Decal, Clipper, Measure, Knife, Transform, Uv };

// The state a step text is made from (only the fields of the step in question are read).
struct ToolLineInfo {
    int points = 0;                                  // Clipper / Measure / Knife: points placed so far; Extrude: faces
    double w = 0, d = 0, h = 0;                      // BoxRect: w, d; BoxHeight: w, d, h (metres, absolute values)
    double decalW = 0, decalH = 0;                   // Decal size
    mesh::SelMode element = mesh::SelMode::Face;     // Mesh
    std::string label;                               // Transform: the session label ("Move", "Drag face" ...)
    std::string filter;                              // Select: "brushes" / "entities" / "faces" while a selection filter is on
    bool sharedPivot = false;                        // Select / Transform: several objects, turned and scaled about the middle of all (BR.8)
};

// What the next click does, one sentence, starting with the tool name and a colon. Numbers through shortNumber.
std::string toolStepText(ToolStep step, const ToolLineInfo& info);
// The keymap context whose bindings go with the step: Clipper "brush:clipper", Measure "tool:measure", Knife "mesh:knife",
// Mesh "mode:mesh", Transform "modal:transform", Box* "tool:box", Decal "tool:decal", Select "tool:select".
std::string toolStepContext(ToolStep step);
// "<step text>  ·  <keys>" (UTF-8 middle dot as hintFor uses), or the step text alone when `keys` is empty.
std::string toolLine(const std::string& stepText, const std::string& keys);

} // namespace native::tools
