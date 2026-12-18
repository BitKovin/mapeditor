# DX.15a — Alt face highlight (spec for the executor)

Working directory: `F:\Git\mapeditor`. C++20, Qt 6 Widgets, the native editor in `native/`. Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §3.6.

## The problem

In the Select tool, `Alt + left button` on any brush face selects that face and drags it along its normal (the brush is resized).
Code: `MainWindow::beginFaceDrag(render::ViewportWindow* vp, QPointF p, bool alt)` in `native/src/ui/main_window_facedrag.cpp`
(the `if (alt) { ... picker_->pick(ray, pickOptions()) ... }` branch), called from the select-tool mouse hook in
`native/src/ui/main_window_transform.cpp` (line ~406: `if (e.type == Type::MousePress && e.button == 1 && e.mods == actions::kAlt && beginFaceDrag(...))`).
While Alt is only HELD, nothing shows which face will be dragged. Add a preview.

## What to build

### 1. Pure helpers (no Qt) in `native/src/tools/gizmo_overlay.{h,cpp}` (namespace `native::tools`, `Vec3` = `render::Vec3`)

```cpp
// The face under the pointer while Alt is held: its outline (closed polygon, one line per edge) and an arrow from `centre`
// along `normal` of `arrowLength` metres (shaft + 4 head lines, the same shape as MainWindow::faceDragLines draws:
// tip = centre + normal*len, base = tip - normal*(len*0.18), head offsets ±u*(len*0.07), ±v*(len*0.07) with
// u = normalize(cross(normal, ref)), v = cross(normal, u), ref = |normal.y| < 0.9 ? (0,1,0) : (1,0,0)).
// Two vertices a line: 2 * (polygon.size() + 5) vertices; empty when polygon.size() < 3.
std::vector<render::LineVertex> faceHoverLines(const std::vector<Vec3>& polygon, const Vec3& centre, const Vec3& normal,
                                               double arrowLength, uint32_t color);

// Which resize cursor fits a drag along a direction on screen (pixels, y down). nullopt when the direction is shorter than
// 2 px (the face looks straight at the camera).
enum class ResizeCursor { Horizontal, Vertical, DiagonalDown, DiagonalUp };   // DiagonalDown = "\" (Qt::SizeFDiagCursor), DiagonalUp = "/" (Qt::SizeBDiagCursor)
std::optional<ResizeCursor> resizeCursorFor(double dx, double dy);
```
`resizeCursorFor`: fold the angle `atan2(dy, dx)` into [0°, 180°); [0, 22.5) or [157.5, 180) → Horizontal, [67.5, 112.5) → Vertical,
[22.5, 67.5) → DiagonalDown, [112.5, 157.5) → DiagonalUp.

### 2. Pure texts in `native/src/tools/status_text.{h,cpp}`

```cpp
// "+X", "-X", "+Y", "-Y", "+Z", "-Z" when one component of the unit normal is > 0.99 in absolute value, else "slanted".
std::string faceDirectionLabel(double nx, double ny, double nz);
// The line shown while Alt is held over a face that can be dragged: "Alt + drag: resize the brush by this face (+X)".
std::string altFaceHint(const std::string& directionLabel);
// Why Alt + drag cannot start on what is under the pointer ("" = it can):
//   pointEntity -> "Alt + drag resizes brushes: a point entity has no faces"
//   inInstance  -> "Alt + drag resizes brushes: this is inside a prefab instance"
//   !hasFace    -> "Alt + drag resizes brushes: this surface has no editable face"
// (checked in this order)
std::string altFaceRefusal(bool pointEntity, bool inInstance, bool hasFace);
```

### 3. MainWindow (`native/src/ui/main_window.h`, `main_window_facedrag.cpp`, `main_window_transform.cpp`, `main_window.cpp`)

a. **One decision for preview and drag.** Add a public method
```cpp
struct AltFaceTarget { std::optional<FaceHandle> face; std::string refusal; };
AltFaceTarget altFaceFromHit(const render::PickHit& hit) const;
```
It does NOT change the selection. Rules (same as today's alt branch): `!hit.instance.empty()` → refusal (inInstance);
`hit.pointEntity` → refusal (pointEntity); `hit.brushId.empty() || !hit.faceId` → refusal (!hasFace); else find the brush
(`findBrush(*document_, hit.entityId, hit.brushId)` in the anonymous namespace of main_window_facedrag.cpp) and `faceFrame(...)`
→ `face` with entityId, brushId, faceId, pivot, dir. No document → empty target with no refusal.
Change the alt branch of `beginFaceDrag` to use `altFaceFromHit` (keep its behaviour: on a valid face it selects
`doc::SelRef::face(entityId, brushId, faceId)`, calls `refreshOutline()`, then proceeds exactly as now; on a refusal it returns false).
Also on a refusal in the press, show the refusal with `statusBar()->showMessage(text, 4000)` (feedback for the click).

b. **Hover state.** Private members: `struct AltHover { size_t panel = 0; FaceHandle face; }; std::optional<AltHover> altHover_; bool altCursorSet_ = false; render::ViewportWindow* altCursorWindow_ = nullptr;`
Private method `void updateAltHover(render::ViewportWindow* vp, std::optional<QPointF> p, bool altHeld);`:
- Clears the hover (and the cursor / message, see below) when: `!altHeld`, `!vp`, `!p`, `tool_ != Tool::Select`, `meshMode()`,
  `transform_`, `box_ || knife_ || clip_ || measure_`, `router_.holding()`, or no `picker_`.
- Otherwise pick under `p` (`rayAt(vp->currentView(), vp->size(), *p)`, `picker_->pick(ray, pickOptions())`), then `altFaceFromHit`.
  - valid face: `altHover_ = {panelIndexOf(vp), face}`; cursor = the resize cursor of the normal's screen direction:
    `screenOf(view, vp->size(), pivot)` and `screenOf(..., pivot + dir * len)` (len = `tools::gizmoLength(vp->rig().active().distanceTo(pivot))`),
    `resizeCursorFor(dx, dy)` → `Qt::SizeHorCursor / SizeVerCursor / SizeFDiagCursor / SizeBDiagCursor`, nullopt → `Qt::SizeAllCursor`;
    status message `altFaceHint(faceDirectionLabel(dir))` with `statusBar()->showMessage(text)` (no timeout).
  - refusal: no hover lines, `Qt::ForbiddenCursor`, status message = the refusal (no timeout).
  - no hit: no hover lines, no cursor change (restore it), status message "Alt + drag a brush face to resize the brush" (no timeout).
  - Set the cursor with `vp->setCursor(...)` (ViewportWindow is a QWindow) and remember `altCursorSet_ = true`, `altCursorWindow_ = vp`.
- Clearing: `altHover_.reset()`; if `altCursorSet_` then `altCursorWindow_->unsetCursor()` and reset both; clear the status
  message only if this hover had set one (remember the text you set; clear when `statusBar()->currentMessage()` still equals it).
- After every change of `altHover_` (set, moved to another face, cleared) call `refreshGizmos()` so the lines appear / vanish.
  Do not call it when nothing changed (same panel + same entityId/brushId/faceId, or still empty).

c. **Feeding it.**
- In the select-tool mouse hook in `main_window_transform.cpp`, in the `if (e.type == Type::MouseMove)` block: when
  `router_.holding()` call `updateAltHover(nullptr, std::nullopt, false)` before returning false; otherwise call
  `updateAltHover(vp, QPointF(e.x, e.y), e.mods == actions::kAlt)` (before the existing gizmo hover code, which stays as it is).
- In `MainWindow::routeKey` (`main_window.cpp`, next to the existing `if (box_ && (e.key() == Qt::Key_Shift)) updateBoxPreview();`):
  `if (e.key() == Qt::Key_Alt) { render::ViewportWindow* v = viewportUnderCursor(); updateAltHover(v, v ? std::optional<QPointF>(v->mapFromGlobal(QCursor::pos()).toPointF()) : std::nullopt, press); }`
  (if `QWindow::mapFromGlobal(QPoint)` returns QPoint, convert with `QPointF(...)`). Do not change what `routeKey` returns.
- When a drag starts (`beginFaceDrag` returns true) and in `setTool`, call `updateAltHover(nullptr, std::nullopt, false)`.

d. **Drawing.** In `MainWindow::gizmoLinesOnly(size_t index)` (`main_window_transform.cpp`), in the final `else` branch where
`faceDragLines(index)` and `angleHandleLinesFor(index)` are appended to `handle`, also append `altHoverLines(index)`:
new private `std::vector<render::LineVertex> altHoverLines(size_t index) const` → empty unless `altHover_` and
`altHover_->panel == index` and the brush / face still exist (`findBrush` + face with that id and `loop.size() >= 3`).
Polygon = the face's loop vertices (`b.vertices[i]` for `i` in `face.loop`), centre / normal from `faceFrame`,
length = `tools::gizmoLength(vp->rig().active().distanceTo(pivot))`, colour `render::packColor(1.0f, 0.55f, 0.1f, 1.0f)`,
lines = `tools::faceHoverLines(...)`.

## Tests (doctest, `native_tests`, offscreen, no GPU, no visible windows)

Add to `native/tests/test_tools_gizmo.cpp` (pure) — test names start with `alt face:`:
- `faceHoverLines` of a unit square face at x=10 (polygon (10,0,0),(10,1,0),(10,1,1),(10,0,1), centre (10,0.5,0.5), normal +X, len 2):
  2*(4+5)=18 vertices; the 4 edges connect consecutive corners and the last back to the first; the shaft runs from the centre
  to (12,0.5,0.5); every vertex has the given colour; a 2-point polygon gives no lines.
- `resizeCursorFor`: (10,0) and (-10,0) Horizontal; (0,10) and (0,-10) Vertical; (10,10) DiagonalDown; (10,-10) DiagonalUp;
  (-10,-10) DiagonalDown; (1,1) nullopt.
- `faceDirectionLabel`: (1,0,0) "+X", (0,-1,0) "-Y", (0,0,1) "+Z", (0.7,0.7,0) "slanted". `altFaceHint("+X")` exact text;
  `altFaceRefusal` each case exact text and "" for a face.

Add to `native/tests/test_ui_brush.cpp` (uses its `Fixture` / `roomDoc()`), name starts with `alt face:`:
- a `render::PickHit` with entityId "w", brushId "room", faceId 3 → `altFaceFromHit` gives a face with pivot (10,5,5),
  dir (1,0,0) and no refusal, and the selection is unchanged (still empty);
- `pointEntity = true` → no face, refusal = the point-entity text; `instance = "x"` → the prefab text; faceId empty → the
  no-face text; a brushId that does not exist → no face.

Do not edit any other test file, and do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, shaders, `core/`, `core/assets/**` (the user has uncommitted work there), `native_rewrite/**`, keymaps.
- Do not change the behaviour of the non-Alt face drag, the gizmo, the 2D resize handles or the angle handle.
- Keep the code style of the files (comments in plain sentences, `//` style, no new dependencies).
- Do not commit; do not run `native_gui_tests` (it opens windows on the user's desktop).
- A full build after a `main_window.h` change takes up to ~30 min: run the build check once you are done editing, not after every edit.
  If `native\build\mapeditor_native.exe` cannot be written (the user's editor is running it), rename it to
  `mapeditor_native.old.exe` and build again; never kill processes.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` (full path: this machine sets NoDefaultCurrentDirectoryInExePath, so a bare batch name is not found) → exit 0
2. `native\build\native_tests.exe -sf="*test_tools_gizmo.cpp,*test_ui_brush.cpp"` → exit 0 (includes the new `alt face:` cases and the existing ones)
3. `native\build\native_tests.exe -tc="alt face*"` → exit 0 and at least 2 test cases ran
