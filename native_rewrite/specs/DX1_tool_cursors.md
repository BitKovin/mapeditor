# DX.1 — Tool cursors (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §3.1. Goal: the cursor over a viewport always says what a click will do.
Today no tool sets a viewport cursor (the Box tool shows the plain arrow); only the Alt face hover (DX.15a) and the fly-mode
pointer lock do.

## Facts about the current code

- `render::ViewportWindow` is a `QWindow`; `setCursor` / `unsetCursor` on it work. While a right / middle drag holds the pointer
  (`pointerGrabbed()`, render/viewport_window.h:70) the window itself hides the cursor (`grabPointer` → `Qt::BlankCursor`,
  `releasePointer` → `unsetCursor`, viewport_window.cpp:151-163). **Do not touch the cursor while `vp->pointerGrabbed()`.**
- Every mouse event of a viewport goes through `MainWindow::routeViewportEvent(size_t index, QEvent*, QPointF delta)`
  (ui/main_window.cpp:633). It tries `boxMouse`, `knifeMouse`, `clipperMouse`, `measureMouse`, `transformMouse`, then the router,
  and returns early from each.
- State on MainWindow (ui/main_window.h): `tool_` (`enum class Tool { Select, Box, Decal }`, line 415), `meshMode()`,
  `clipperActive()` (`clip_`), `measureActive()` (`measure_`), `knifing()` (`knife_`), `transform_` (`std::unique_ptr<TransformSession>`,
  null when nothing runs), `gizmoHover_` (`{size_t panel; int axis}`, axis -1 = none), `gizmoTarget(vp)` → `GizmoTarget{valid, pivot,
  length, render::GizmoMode mode, ...}` (`GizmoMode { Move, Rotate, Scale }`, render/viewport_settings.h:15), `busy()` (line 302),
  `faceHandle()` (the arrow of the selected face: `FaceHandle{entityId, brushId, faceId, pivot, dir}`), `resizeInfo(vp)` (the 2D resize
  box of an ortho view, null when it does not apply), `picker_`, `pickOptions()`, `rayAt(view, size, p)`, `screenOf(view, size, point)`.
- `TransformSession` (ui/transform_session.h:82): `source` (Modal / Gizmo), `kind` (`tools::ModalKind { Grab, Rotate, Scale, Extrude,
  Inset, Bevel, LoopCut }`), `viewport`, `face.active` (face drag), `resize.active` (2D resize), `angle.active` (angle handle),
  `mesh.active` (mesh session).
- Face arrow hit test (main_window_facedrag.cpp, `beginFaceDrag`, the `alt == false` branch):
  `len = tools::gizmoLength(vp->rig().active().distanceTo(h->pivot)); tools::hitDir(ray, h->pivot, h->dir, len * 1.15, len * 0.07)`.
- Resize handle hit test (`beginResizeDrag`, main_window_facedrag.cpp:268): handles from `tools::handles2D(info->min, info->max,
  info->right, info->up)` (`Handle2D{id, int h, int v, pos}`, h -1 left .. 1 right, v -1 bottom .. 1 top), nearest within
  `kResizeHitPx` on screen.
- DX.15a (committed) already has `tools::ResizeCursor { Horizontal, Vertical, DiagonalDown, DiagonalUp }` and
  `tools::resizeCursorFor(dx, dy)` in tools/gizmo_overlay.h, and `MainWindow::updateAltHover` (main_window_facedrag.cpp) which
  calls `vp->setCursor(...)` itself through `altCursorSet_` / `altCursorWindow_`.
- Icons: `ui::iconSvg(name, QColor)` / `ui::icon(name)` (ui/icons.h). Names include "measure", "edge", "rotate", "scale", "move",
  "plus", "clipper", "decal", "box".
- `MainWindow::setTool` is in ui/main_window_box.cpp; `emit transformChanged()` happens when a transform starts / ends
  (main_window_transform.cpp:102, :348, main_window_mesh.cpp:411).
- New .cpp/.h files must be added to the module source lists in `native/CMakeLists.txt` (`native_module(tools SOURCES ...)` line 219,
  `native_module(ui SOURCES ...)` line 223). New test files are NOT needed: add tests to existing files listed below.

## What to build

### 1. `tools/cursor_rule.{h,cpp}` (pure, no Qt)

```cpp
namespace native::tools {
enum class CursorId { Arrow, ArrowPlus, Crosshair, CrosshairRuler, CrosshairKnife, Move, Rotate, Scale,
                      SizeHor, SizeVer, SizeFDiag, SizeBDiag, Forbidden, Busy };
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
CursorId cursorFor(const CursorState& s);
CursorId cursorOf(ResizeCursor r);   // Horizontal→SizeHor, Vertical→SizeVer, DiagonalDown→SizeFDiag, DiagonalUp→SizeBDiag
ResizeCursor resizeCursorOfHandle(int h, int v);   // h≠0,v=0 → Horizontal; h=0 → Vertical; h*v>0 → DiagonalUp ("/"); h*v<0 → DiagonalDown
}
```

`cursorFor` priority, first match wins:
1. `op` Move → Move; Rotate → Rotate; Scale → Scale; Mesh → Move; Angle → Rotate; FaceDrag / Resize → `cursorOf(*opDirection)`
   (no direction → Move).
2. `altHover` → it.
3. knife → CrosshairKnife; measure → CrosshairRuler; clipper → Crosshair.
4. tool Box or Decal → Crosshair.
5. `gizmoHover` Move → Move, Rotate → Rotate, Scale → Scale.
6. `handleHover` → `cursorOf(*handleHover)`.
7. busy → Busy.
8. overSelectable → ArrowPlus; else Arrow.

### 2. `ui/cursors.{h,cpp}`

`QCursor cursorFor(tools::CursorId id, qreal devicePixelRatio)`, cached per (id, dpr):
- Standard Qt shapes: Arrow → `Qt::ArrowCursor`, Crosshair → `Qt::CrossCursor`, Move → `Qt::SizeAllCursor`, Scale →
  `Qt::SizeFDiagCursor`, SizeHor/SizeVer/SizeFDiag/SizeBDiag → the matching `Qt::Size*Cursor`, Forbidden → `Qt::ForbiddenCursor`,
  Busy → `Qt::BusyCursor`.
- Painted 32×32 (logical) pixmaps at `dpr` (`QPixmap(32*dpr, 32*dpr)`, `setDevicePixelRatio(dpr)`), transparent, every stroke white
  with a 1 px black outline so it reads on any background:
  - ArrowPlus: a simple arrow polygon from (0,0) (hot spot 0,0) plus the "plus" icon 12×12 at (16,16).
  - CrosshairRuler / CrosshairKnife: a crosshair (two 2-px lines, gap of 3 px at the centre, hot spot 15,15) plus a 12×12 badge at
    (17,17): "measure" / "edge" icon (`QSvgRenderer` on `ui::iconSvg(name, Qt::white)`; Qt Svg is already linked by ui/icons).
  - Rotate: the "rotate" icon 20×20 centred, hot spot at the centre (15,15).
- Also expose `QPixmap cursorPixmap(tools::CursorId, qreal dpr)` (null for standard shapes) so tests can check painted ones.

### 3. MainWindow wiring

- New private members: `std::optional<tools::CursorId> altCursor_;` (replaces `altCursorSet_` / `altCursorWindow_`), and
  `QPointer<render::ViewportWindow> cursorWindow_; std::optional<tools::CursorId> cursorShown_; QPointF cursorPickAt_{-1e9,-1e9};
  bool cursorPickHit_ = false;`.
- New `void refreshCursor(render::ViewportWindow* vp, std::optional<QPointF> p);` (in a new file `ui/main_window_cursor.cpp`, add it
  to the ui module list):
  - If `vp` is null or `vp->pointerGrabbed()`: return (do not touch).
  - If `cursorWindow_` is a different window than `vp`: `unsetCursor()` on the old one, forget `cursorShown_`.
  - Build `tools::CursorState` from the state listed in Facts: op from `transform_` (only when `transform_->viewport == vp`; Grab /
    Rotate / Scale from `kind` for Modal and Gizmo sources, `mesh.active` → Mesh, `face.active` → FaceDrag with the direction of
    the face normal on screen through `resizeCursorFor`, `resize.active` → Resize with the dragged handle's `resizeCursorOfHandle`
    (store h, v in `ResizeSession` if it does not have them), `angle.active` → Angle); `altHover` from `altCursor_`; gizmo hover from
    `gizmoHover_` (panel == this panel and axis ≥ 0) with the mode of `gizmoTarget(vp)`; `handleHover`: when `p` is given, no
    transform runs and the tool is Select — the face arrow (same hit test as `beginFaceDrag`) → `resizeCursorFor` of the arrow on
    screen, else the nearest 2D resize handle within `kResizeHitPx` → `resizeCursorOfHandle`; `overSelectable`: Select tool, not mesh
    mode, nothing above matched, `p` given: `picker_->pick(rayAt(...), pickOptions()).has_value()`, but re-pick only when `p` moved
    ≥ 3 px from `cursorPickAt_` (else reuse `cursorPickHit_`); `busy()`.
  - `id = tools::cursorFor(state)`; when it differs from `cursorShown_` (or the window changed): `vp->setCursor(ui::cursorFor(id,
    vp->devicePixelRatio()))`; for Arrow use `vp->unsetCursor()` instead. Remember window and id.
- `routeViewportEvent`: rename the existing body to `routeViewportEventImpl` (private) and make `routeViewportEvent` call it, then,
  for MouseMove / MousePress / MouseRelease, call `refreshCursor(vp, QPointF(ev.x, ev.y))` (the result of the impl is returned
  unchanged).
- `setTool`, the end of every place that emits `transformChanged()`, `clipper` / `measure` / `knife` start and stop, and the busy
  counter changes (main_window_document.cpp `++pendingJobs_` / `--pendingJobs_`): call
  `refreshCursor(viewportUnderCursor(), pointer position mapped into it)` (write a small helper
  `void refreshCursorUnderPointer();`).
- DX.15a: `updateAltHover` sets `altCursor_` (the resize cursor id via `tools::cursorOf`, `Forbidden` for a refusal, `Move` for the
  face that looks at the camera, nullopt when the hover clears) and calls `refreshCursor(vp, p)` instead of calling `setCursor` /
  `unsetCursor` itself. Its behaviour (which cursor shows when) must stay the same; its existing tests must still pass unchanged.

## Tests (doctest, offscreen `native_tests`, no visible windows)

Names start with `cursor:`.
- In `native/tests/test_tools_gizmo.cpp`: the priority table — at least: Select idle → Arrow; overSelectable → ArrowPlus; Box →
  Crosshair; Decal → Crosshair; clipper → Crosshair even with tool Select; measure → CrosshairRuler; knife → CrosshairKnife;
  gizmo hover Rotate → Rotate; handleHover DiagonalUp → SizeBDiag; op Scale beats Box tool → Scale; op FaceDrag with direction
  Vertical → SizeVer; altHover Forbidden beats Box → Forbidden; busy with nothing else → Busy; busy with Box → Crosshair.
  `resizeCursorOfHandle`: (1,0)→Horizontal, (0,-1)→Vertical, (1,1)→DiagonalUp, (-1,-1)→DiagonalUp, (1,-1)→DiagonalDown.
- In `native/tests/test_ui_icons.cpp`: `ui::cursorPixmap` of ArrowPlus, CrosshairRuler, CrosshairKnife, Rotate is not null, is
  32×32 logical at dpr 1 and 64×64 device pixels at dpr 2, has opaque pixels; standard ids give a null pixmap.
- In `native/tests/test_ui_brush.cpp` (offscreen MainWindow fixture that test file already uses): after `setTool(Tool::Box)` and a
  call to `refreshCursor(viewport, QPointF(10, 10))` the viewport window's `cursor().shape()` is `Qt::CrossCursor`; back to Select
  → `Qt::ArrowCursor`. If the fixture has no viewport window, test `refreshCursor` through a public test hook
  `tools::CursorState cursorStateFor(render::ViewportWindow*, std::optional<QPointF>)` instead (make `refreshCursor` use it), and
  check the state's tool / op.

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/` (including viewport_window), shaders, `core/`, `core/assets/**`, `native_rewrite/**`, keymaps,
  `native/src/graph/**`, `native/third_party/**`.
- Keep the file style (plain-sentence comments). Do not commit. Do not run `native_gui_tests` (it opens windows on the user's
  desktop). Never kill processes. Do not change system settings, environment variables or the registry; do not touch G:\Qwen.
- A full build after a `main_window.h` change takes up to ~40 min: build once you are done editing a group of files. If
  `native\build\mapeditor_native.exe` is locked (the user's editor is running), rename it to `mapeditor_native.old.exe` and build
  again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` (full path: this machine sets NoDefaultCurrentDirectoryInExePath) → exit 0
2. `native\build\native_tests.exe -sf="*test_tools_gizmo.cpp,*test_ui_icons.cpp,*test_ui_brush.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "cursor*" 3` → exit 0
   (at least 3 `cursor:` test cases ran and passed)
