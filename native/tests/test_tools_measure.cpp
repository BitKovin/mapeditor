// M11 item 11, U13: the numbers of the Measure tool.
#include <doctest.h>

#include "tools/measure.h"
#include "tools/tool_line.h"

using namespace native;

TEST_CASE("measure: distance, signed deltas and the ground length (Y is up)") {
    const tools::Measurement m = tools::measure({0, 0, 0}, {3, 2, 4});
    CHECK(m.dx == doctest::Approx(3));
    CHECK(m.dy == doctest::Approx(2));
    CHECK(m.dz == doctest::Approx(4));
    CHECK(m.ground == doctest::Approx(5));
    CHECK(m.distance == doctest::Approx(std::sqrt(29.0)));
    const tools::Measurement back = tools::measure({3, 2, 4}, {0, 0, 0});
    CHECK(back.dx == doctest::Approx(-3));
    CHECK(back.distance == doctest::Approx(m.distance));
    CHECK(tools::measure({1, 1, 1}, {1, 1, 1}).distance == 0);
}

TEST_CASE("measure: the status text") {
    CHECK(tools::measureText(tools::measure({0, 0, 0}, {3, 2, 4})) == "5.39 m   dX 3.00   dY 2.00 (up)   dZ 4.00   ground 5.00 m");
    CHECK(tools::measureText(tools::measure({0, 0, 0}, {-0.001, 0, 0})) == "0.00 m   dX 0.00   dY 0.00 (up)   dZ 0.00   ground 0.00 m");   // no "-0.00"
    CHECK(tools::measureText(tools::measure({0, 0, 0}, {0, -1.5, 0})).find("dY -1.50 (up)") != std::string::npos);
}

// DX.2: the permanent tool line (pure part): the step texts, their contexts and the join of the line.
TEST_CASE("tool line: every step text names its tool, starts with it and a colon, and never says draw") {
    struct Expect {
        tools::ToolStep step;
        const char* prefix;
    };
    const Expect expects[] = {
        {tools::ToolStep::Select, "Select:"},
        {tools::ToolStep::Mesh, "Mesh:"},
        {tools::ToolStep::BoxStart, "Box:"},
        {tools::ToolStep::BoxRect, "Box:"},
        {tools::ToolStep::BoxHeight, "Box:"},
        {tools::ToolStep::Decal, "Decal:"},
        {tools::ToolStep::Clipper, "Clipper:"},
        {tools::ToolStep::Measure, "Measure:"},
        {tools::ToolStep::Knife, "Knife:"},
        {tools::ToolStep::Transform, "Move:"},   // the transform text starts with the session label
    };
    for (const Expect& e : expects) {
        tools::ToolLineInfo info;
        info.label = "Move";
        const std::string text = tools::toolStepText(e.step, info);
        CHECK_FALSE(text.empty());
        CHECK(text.rfind(e.prefix, 0) == 0);
        CHECK(text.find("draw") == std::string::npos);
    }
    CHECK(tools::toolStepText(tools::ToolStep::Select, tools::ToolLineInfo{}) == "Select: click an object, drag for a box selection");
    CHECK(tools::toolStepText(tools::ToolStep::Mesh, tools::ToolLineInfo{}) == "Mesh: click a face, drag for a box selection");
    tools::ToolLineInfo vertex;
    vertex.element = tools::mesh::SelMode::Vertex;
    CHECK(tools::toolStepText(tools::ToolStep::Mesh, vertex) == "Mesh: click a vertex, drag for a box selection");
    tools::ToolLineInfo edge;
    edge.element = tools::mesh::SelMode::Edge;
    CHECK(tools::toolStepText(tools::ToolStep::Mesh, edge) == "Mesh: click an edge, drag for a box selection");
    CHECK(tools::toolStepText(tools::ToolStep::BoxStart, tools::ToolLineInfo{}) == "Box: press on a surface or the grid and drag the footprint");
    // the transform without a label is just its name
    CHECK(tools::toolStepText(tools::ToolStep::Transform, tools::ToolLineInfo{}) == "Transform");
}

TEST_CASE("tool line: the box, decal, clipper, measure and knife steps carry their numbers") {
    tools::ToolLineInfo box;
    box.w = 2;
    box.d = 3;
    box.h = 1;
    CHECK(tools::toolStepText(tools::ToolStep::BoxRect, box) == "Box: release to set the footprint (2 x 3 m)");
    CHECK(tools::toolStepText(tools::ToolStep::BoxHeight, box) == "Box: move for the height, click to finish (2 x 3 x 1 m)");
    CHECK(tools::toolStepText(tools::ToolStep::BoxHeight, box).find("2 x 3 x 1 m") != std::string::npos);
    tools::ToolLineInfo decal;
    decal.decalW = 1;
    decal.decalH = 1;
    CHECK(tools::toolStepText(tools::ToolStep::Decal, decal) == "Decal: click a surface to place a 1 x 1 m decal");
    tools::ToolLineInfo clip;
    clip.points = 0;
    CHECK(tools::toolStepText(tools::ToolStep::Clipper, clip) == "Clipper: click 2 or 3 points (0 placed)");
    clip.points = 2;
    CHECK(tools::toolStepText(tools::ToolStep::Clipper, clip) == "Clipper: 2 points placed, Enter cuts or click a third");
    clip.points = 3;
    CHECK(tools::toolStepText(tools::ToolStep::Clipper, clip) == "Clipper: 3 points placed, Enter cuts");
    tools::ToolLineInfo measure;
    CHECK(tools::toolStepText(tools::ToolStep::Measure, measure) == "Measure: click the first point");
    measure.points = 1;
    CHECK(tools::toolStepText(tools::ToolStep::Measure, measure) == "Measure: click the second point");
    measure.points = 2;
    CHECK(tools::toolStepText(tools::ToolStep::Measure, measure) == "Measure: click to start again");
    tools::ToolLineInfo knife;
    CHECK(tools::toolStepText(tools::ToolStep::Knife, knife) == "Knife: click on the edges to cut");
    knife.points = 2;
    CHECK(tools::toolStepText(tools::ToolStep::Knife, knife) == "Knife: 2 points, Enter cuts");
}

TEST_CASE("tool line: the context of every step and the join of the line") {
    CHECK(tools::toolStepContext(tools::ToolStep::Select) == "tool:select");
    CHECK(tools::toolStepContext(tools::ToolStep::Mesh) == "mode:mesh");
    CHECK(tools::toolStepContext(tools::ToolStep::BoxStart) == "tool:box");
    CHECK(tools::toolStepContext(tools::ToolStep::BoxRect) == "tool:box");
    CHECK(tools::toolStepContext(tools::ToolStep::BoxHeight) == "tool:box");
    CHECK(tools::toolStepContext(tools::ToolStep::Decal) == "tool:decal");
    CHECK(tools::toolStepContext(tools::ToolStep::Clipper) == "brush:clipper");
    CHECK(tools::toolStepContext(tools::ToolStep::Measure) == "tool:measure");
    CHECK(tools::toolStepContext(tools::ToolStep::Knife) == "mesh:knife");
    CHECK(tools::toolStepContext(tools::ToolStep::Transform) == "modal:transform");
    CHECK(tools::toolLine("a", "") == "a");
    CHECK(tools::toolLine("a", "b") == "a  \xC2\xB7  b");
}

TEST_CASE("scale figure: stands on its feet, is as tall and wide as asked, and faces the camera") {
    const std::vector<float> lines = tools::scaleFigureLines({1, 2, 3}, {0, 0.5, 1}, 1.0, 2.0);   // right is along Z once flattened
    REQUIRE(lines.size() % 6 == 0);
    REQUIRE_FALSE(lines.empty());
    float lo = 1e9f, hi = -1e9f, zLo = 1e9f, zHi = -1e9f;
    for (size_t i = 0; i + 2 < lines.size(); i += 3) {
        lo = std::min(lo, lines[i + 1]);
        hi = std::max(hi, lines[i + 1]);
        zLo = std::min(zLo, lines[i + 2]);
        zHi = std::max(zHi, lines[i + 2]);
    }
    CHECK(lo == doctest::Approx(2));
    CHECK(hi == doctest::Approx(4));
    CHECK(zLo == doctest::Approx(2.5));
    CHECK(zHi == doctest::Approx(3.5));
}
