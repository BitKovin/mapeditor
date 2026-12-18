// tools/cursor_rule -- the cursor priority rule (DX.1); see the header.
#include "tools/cursor_rule.h"

namespace native::tools {

CursorId cursorOf(ResizeCursor r) {
    switch (r) {
        case ResizeCursor::Horizontal: return CursorId::SizeHor;
        case ResizeCursor::Vertical: return CursorId::SizeVer;
        case ResizeCursor::DiagonalDown: return CursorId::SizeFDiag;
        case ResizeCursor::DiagonalUp: return CursorId::SizeBDiag;
    }
    return CursorId::Arrow;
}

ResizeCursor resizeCursorOfHandle(int h, int v) {
    if (h != 0 && v == 0) return ResizeCursor::Horizontal;
    if (h == 0) return ResizeCursor::Vertical;
    return h * v > 0 ? ResizeCursor::DiagonalUp : ResizeCursor::DiagonalDown;
}

CursorId cursorFor(const CursorState& s) {
    switch (s.op) {   // 1. a running transform owns the pointer
        case CursorState::Op::Move: return CursorId::Move;
        case CursorState::Op::Rotate: return CursorId::Rotate;
        case CursorState::Op::Scale: return CursorId::Scale;
        case CursorState::Op::Mesh: return CursorId::Move;
        case CursorState::Op::Angle: return CursorId::Rotate;
        case CursorState::Op::FaceDrag:
        case CursorState::Op::Resize: return s.opDirection ? cursorOf(*s.opDirection) : CursorId::Move;
        case CursorState::Op::None: break;
    }
    if (s.altHover) return *s.altHover;   // 2. the Alt face hover (DX.15a)
    if (s.knife) return CursorId::CrosshairKnife;   // 3. the point tools
    if (s.measure) return CursorId::CrosshairRuler;
    if (s.clipper) return CursorId::Crosshair;
    if (s.tool == CursorState::Tool::Box || s.tool == CursorState::Tool::Decal) return CursorId::Crosshair;   // 4. the drawing tools
    switch (s.gizmoHover) {   // 5. a gizmo handle under the pointer
        case CursorState::Gizmo::Move: return CursorId::Move;
        case CursorState::Gizmo::Rotate: return CursorId::Rotate;
        case CursorState::Gizmo::Scale: return CursorId::Scale;
        case CursorState::Gizmo::None: break;
    }
    if (s.handleHover) return cursorOf(*s.handleHover);   // 6. the face arrow or a 2D resize handle
    if (s.busy) return CursorId::Busy;   // 7. a load or a save runs
    if (s.overSelectable) return CursorId::ArrowPlus;   // 8. the plain arrow, or with a plus over something pickable
    return CursorId::Arrow;
}

} // namespace native::tools
