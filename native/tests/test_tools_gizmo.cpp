// Tests of tools/gizmo_overlay: the lines of the three gizmo modes.
#include <doctest.h>

#include <optional>
#include <vector>

#include "tools/cursor_rule.h"
#include "tools/gizmo_overlay.h"
#include "tools/status_text.h"

using namespace native;

TEST_CASE("gizmo overlay: line counts per mode and the active axis is yellow") {
    const render::Vec3 pivot{1, 2, 3};
    const auto move = tools::gizmoLines(pivot, 2.0, render::GizmoMode::Move, -1);
    CHECK(move.size() == 3 * (1 + 4) * 2);           // per axis a shaft and four arrowhead lines
    const auto rot = tools::gizmoLines(pivot, 2.0, render::GizmoMode::Rotate, -1);
    CHECK(rot.size() == 3 * 48 * 2);                  // three rings of 48 segments
    const auto scale = tools::gizmoLines(pivot, 2.0, render::GizmoMode::Scale, -1);
    CHECK(scale.size() == 3 * (1 + 12) * 2);          // a shaft and a cube of 12 edges
    // the move gizmo starts at the pivot
    CHECK(move[0].pos[0] == doctest::Approx(1.0));
    CHECK(move[0].pos[1] == doctest::Approx(2.0));
    CHECK(move[1].pos[0] == doctest::Approx(3.0));
    // the highlighted axis differs in colour from the same axis not highlighted
    const auto hot = tools::gizmoLines(pivot, 2.0, render::GizmoMode::Move, 1);
    CHECK(hot[0].rgba == move[0].rgba);                // x unchanged
    CHECK(hot[10].rgba != move[10].rgba);              // y highlighted (second axis starts at vertex 10)
}

TEST_CASE("alt face: faceHoverLines draws the face outline and the drag arrow") {
    const std::vector<render::Vec3> polygon = {{10, 0, 0}, {10, 1, 0}, {10, 1, 1}, {10, 0, 1}};
    const render::Vec3 centre{10, 0.5, 0.5}, normal{1, 0, 0};
    const uint32_t color = render::packColor(1.0f, 0.55f, 0.1f, 1.0f);
    const auto lines = tools::faceHoverLines(polygon, centre, normal, 2.0, color);
    REQUIRE(lines.size() == 2 * (4 + 5));   // four edges, a shaft and four head lines
    for (const auto& v : lines) CHECK(v.rgba == color);
    // the four edges connect the corners in order, the last back to the first
    const render::Vec3 corners[4] = {{10, 0, 0}, {10, 1, 0}, {10, 1, 1}, {10, 0, 1}};
    for (int i = 0; i < 4; ++i) {
        CHECK(lines[2 * i].pos[0] == doctest::Approx(corners[i].x));
        CHECK(lines[2 * i].pos[1] == doctest::Approx(corners[i].y));
        CHECK(lines[2 * i].pos[2] == doctest::Approx(corners[i].z));
        const render::Vec3& next = corners[(i + 1) % 4];
        CHECK(lines[2 * i + 1].pos[0] == doctest::Approx(next.x));
        CHECK(lines[2 * i + 1].pos[1] == doctest::Approx(next.y));
        CHECK(lines[2 * i + 1].pos[2] == doctest::Approx(next.z));
    }
    // the shaft runs from the centre to centre + normal * 2
    CHECK(lines[8].pos[0] == doctest::Approx(10));
    CHECK(lines[8].pos[1] == doctest::Approx(0.5));
    CHECK(lines[8].pos[2] == doctest::Approx(0.5));
    CHECK(lines[9].pos[0] == doctest::Approx(12));
    CHECK(lines[9].pos[1] == doctest::Approx(0.5));
    CHECK(lines[9].pos[2] == doctest::Approx(0.5));
    // the head: four lines from the tip (12, 0.5, 0.5) back to the square base at 11.64 with offsets +-0.14 in
    // u = (0, 0, 1) and v = (0, -1, 0); every head line starts at the tip
    const render::Vec3 tip{12, 0.5, 0.5};
    const render::Vec3 ends[4] = {{11.64, 0.5, 0.64}, {11.64, 0.5, 0.36}, {11.64, 0.36, 0.5}, {11.64, 0.64, 0.5}};
    for (int i = 0; i < 4; ++i) {
        CHECK(lines[10 + 2 * i].pos[0] == doctest::Approx(tip.x));
        CHECK(lines[10 + 2 * i].pos[1] == doctest::Approx(tip.y));
        CHECK(lines[10 + 2 * i].pos[2] == doctest::Approx(tip.z));
        CHECK(lines[11 + 2 * i].pos[0] == doctest::Approx(ends[i].x));
        CHECK(lines[11 + 2 * i].pos[1] == doctest::Approx(ends[i].y));
        CHECK(lines[11 + 2 * i].pos[2] == doctest::Approx(ends[i].z));
    }
    // a polygon with fewer than three points draws nothing
    CHECK(tools::faceHoverLines({{10, 0, 0}, {10, 1, 0}}, centre, normal, 2.0, color).empty());
}

TEST_CASE("alt face: resizeCursorFor picks the cursor of the screen direction") {
    CHECK(tools::resizeCursorFor(10, 0) == std::optional<tools::ResizeCursor>{tools::ResizeCursor::Horizontal});
    CHECK(tools::resizeCursorFor(-10, 0) == std::optional<tools::ResizeCursor>{tools::ResizeCursor::Horizontal});
    CHECK(tools::resizeCursorFor(0, 10) == std::optional<tools::ResizeCursor>{tools::ResizeCursor::Vertical});
    CHECK(tools::resizeCursorFor(0, -10) == std::optional<tools::ResizeCursor>{tools::ResizeCursor::Vertical});
    CHECK(tools::resizeCursorFor(10, 10) == std::optional<tools::ResizeCursor>{tools::ResizeCursor::DiagonalDown});
    CHECK(tools::resizeCursorFor(10, -10) == std::optional<tools::ResizeCursor>{tools::ResizeCursor::DiagonalUp});
    CHECK(tools::resizeCursorFor(-10, -10) == std::optional<tools::ResizeCursor>{tools::ResizeCursor::DiagonalDown});
    CHECK_FALSE(tools::resizeCursorFor(1, 1).has_value());
}

TEST_CASE("alt face: the direction label, the hint and the refusals") {
    CHECK(tools::faceDirectionLabel(1, 0, 0) == "+X");
    CHECK(tools::faceDirectionLabel(0, -1, 0) == "-Y");
    CHECK(tools::faceDirectionLabel(0, 0, 1) == "+Z");
    CHECK(tools::faceDirectionLabel(0.7, 0.7, 0) == "slanted");
    CHECK(tools::altFaceHint("+X") == "Alt + drag: resize the brush by this face (+X)");
    CHECK(tools::altFaceRefusal(true, false, true) == "Alt + drag resizes brushes: a point entity has no faces");
    CHECK(tools::altFaceRefusal(false, true, true) == "Alt + drag resizes brushes: this is inside a prefab instance");
    CHECK(tools::altFaceRefusal(false, false, false) == "Alt + drag resizes brushes: this surface has no editable face");
    CHECK(tools::altFaceRefusal(false, false, true).empty());
}

TEST_CASE("cursor: the priority table picks the cursor of the state") {
    using namespace tools;
    // the idle select tool: the plain arrow
    CHECK(cursorFor(CursorState{}) == CursorId::Arrow);
    // something pickable under the pointer: the arrow with a plus
    CursorState pickable;
    pickable.overSelectable = true;
    CHECK(cursorFor(pickable) == CursorId::ArrowPlus);
    // the drawing tools
    CursorState box;
    box.tool = CursorState::Tool::Box;
    CHECK(cursorFor(box) == CursorId::Crosshair);
    box.tool = CursorState::Tool::Decal;
    CHECK(cursorFor(box) == CursorId::Crosshair);
    // the clipper keeps the select tool but still shows the crosshair
    CursorState clip;
    clip.clipper = true;
    CHECK(cursorFor(clip) == CursorId::Crosshair);
    CursorState meas;
    meas.measure = true;
    CHECK(cursorFor(meas) == CursorId::CrosshairRuler);
    CursorState kn;
    kn.knife = true;
    CHECK(cursorFor(kn) == CursorId::CrosshairKnife);
    // a gizmo handle under the pointer
    CursorState gz;
    gz.gizmoHover = CursorState::Gizmo::Rotate;
    CHECK(cursorFor(gz) == CursorId::Rotate);
    // the face arrow or a 2D resize handle under the pointer
    CursorState hh;
    hh.handleHover = ResizeCursor::DiagonalUp;
    CHECK(cursorFor(hh) == CursorId::SizeBDiag);
    // a running transform beats the box tool
    CursorState op;
    op.tool = CursorState::Tool::Box;
    op.op = CursorState::Op::Scale;
    CHECK(cursorFor(op) == CursorId::Scale);
    CursorState face;
    face.op = CursorState::Op::FaceDrag;
    face.opDirection = ResizeCursor::Vertical;
    CHECK(cursorFor(face) == CursorId::SizeVer);
    // the Alt hover beats the box tool
    CursorState alt;
    alt.tool = CursorState::Tool::Box;
    alt.altHover = CursorId::Forbidden;
    CHECK(cursorFor(alt) == CursorId::Forbidden);
    // busy, and the box tool beats busy
    CursorState busy;
    busy.busy = true;
    CHECK(cursorFor(busy) == CursorId::Busy);
    busy.tool = CursorState::Tool::Box;
    CHECK(cursorFor(busy) == CursorId::Crosshair);
}

TEST_CASE("cursor: resizeCursorOfHandle and cursorOf map the handles to the resize cursors") {
    using namespace tools;
    CHECK(resizeCursorOfHandle(1, 0) == ResizeCursor::Horizontal);
    CHECK(resizeCursorOfHandle(0, -1) == ResizeCursor::Vertical);
    CHECK(resizeCursorOfHandle(1, 1) == ResizeCursor::DiagonalUp);
    CHECK(resizeCursorOfHandle(-1, -1) == ResizeCursor::DiagonalUp);
    CHECK(resizeCursorOfHandle(1, -1) == ResizeCursor::DiagonalDown);
    CHECK(cursorOf(ResizeCursor::Horizontal) == CursorId::SizeHor);
    CHECK(cursorOf(ResizeCursor::Vertical) == CursorId::SizeVer);
    CHECK(cursorOf(ResizeCursor::DiagonalDown) == CursorId::SizeFDiag);
    CHECK(cursorOf(ResizeCursor::DiagonalUp) == CursorId::SizeBDiag);
}
