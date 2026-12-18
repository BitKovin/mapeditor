// tools/cursor_rule -- which cursor the viewport shows (DX.1): the pure priority rule over the editor state. The cursor over a viewport always says what a click will do:
// a running transform wins over everything, then the Alt face hover, then the active tool (clipper / measure / knife / box / decal), then the gizmo and handle hovers,
// then busy, then the plain arrow or the arrow with a plus over a pickable surface.
// Thread: any (pure).
// Spec: native_rewrite/15_DEVELOPER_EXPERIENCE.md 3.1.
#pragma once

#include <optional>

#include "tools/gizmo_overlay.h"   // ResizeCursor

namespace native::tools {

// Every cursor the editor paints or picks from Qt.
enum class CursorId { Arrow, ArrowPlus, Crosshair, CrosshairRuler, CrosshairKnife, Move, Rotate, Scale,
                      SizeHor, SizeVer, SizeFDiag, SizeBDiag, Forbidden, Busy };

// What the pointer is over and what runs; the input of cursorFor.
struct CursorState {
    enum class Tool { Select, Box, Decal } tool = Tool::Select;
    bool clipper = false, measure = false, knife = false;
    enum class Op { None, Move, Rotate, Scale, Mesh, FaceDrag, Resize, Angle } op = Op::None;   // the running TransformSession
    std::optional<ResizeCursor> opDirection;     // FaceDrag / Resize: the handle's screen direction
    std::optional<CursorId> altHover;            // DX.15a: the cursor the Alt face hover wants (resize / forbidden)
    enum class Gizmo { None, Move, Rotate, Scale } gizmoHover = Gizmo::None;   // a gizmo handle under the pointer
    std::optional<ResizeCursor> handleHover;     // the face arrow or a 2D resize handle under the pointer
    bool overSelectable = false;                 // Select tool: something pickable under the pointer
    bool busy = false;
};

// The cursor for the state; first match of the priority list wins (see the header comment).
CursorId cursorFor(const CursorState& s);
// The resize cursor id of a screen direction (Horizontal -> SizeHor, ...).
CursorId cursorOf(ResizeCursor r);
// The resize cursor of one of the eight 2D resize handles (h -1 left .. 1 right, v -1 bottom .. 1 top).
ResizeCursor resizeCursorOfHandle(int h, int v);

} // namespace native::tools
