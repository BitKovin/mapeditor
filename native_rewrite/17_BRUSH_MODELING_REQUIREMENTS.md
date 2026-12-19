# 17 — Requirements: brush modeling, selection and UV editing (NetRadiant Custom + TrenchBroom)

Written 2026-12-19 from the user's message. The product statement: **the native editor is the ultimate combination of NetRadiant
Custom (NRC) and TrenchBroom (TB)**, so brush modeling is very easy: NRC's keys, modes and selection logic, TB's
shape-from-face drawing, and the web editor's features on top (16_PARITY_GAPS.md). Terrain is **dropped for good** (user, 2026-12-19);
it is the only feature allowed to be missing.

Status of every row: nothing here is built. Source of the NRC keys: the user's own file
`%APPDATA%\NetRadiantSettings\1.6.0\custom.game\shortcuts.ini` (read 2026-12-19; `Q3.game` has the same size and the same defaults).
Where I describe an NRC or TB mouse behaviour that is **not** in that file, it is the user's words or my reading and is marked
**(check against the real tool)**, to be verified in NRC / TB before the executor job (both are installed: `%APPDATA%\NetRadiantSettings`,
`%APPDATA%\TrenchBroom`).

## 1. The requirements

### BR.1 Alt picks the faces of the selection, also hidden ones, never another entity's

Today (`ui/main_window_facedrag.cpp`, `altFaceFromHit`): Alt picks the **first surface under the pointer**, so with a brush selected
the face of a wall or of another entity in front of it is highlighted and dragged, and a face that is hidden behind other geometry
cannot be reached at all.

Required:
1. With a brush (or several brushes, or faces) selected, **Alt targets only faces of the selected brushes**. A face of any other
   brush or entity is never picked while a selection exists. (With nothing selected Alt picks the face under the pointer as today.)
2. A face of the selection that is **not visible** (behind a wall, the back side, inside a bigger brush) is reachable: the pick
   ignores occluders, and tests, in this order: (a) the pointer ray against the selected brushes' faces, nearest front face first,
   then back faces; (b) if the pointer is **outside the brush's outline on screen**, the face whose outline edge is nearest to the pointer
   within a pick radius (default 24 px, a setting), preferring the face that points most towards the camera. Hovering "beside" the brush
   therefore picks the face on that side, as the NRC 2D view does.
3. The highlight draws on top of occluders (outline plus a tinted overlay, drawn without depth test) so the user sees what is picked;
   the status line names the face direction (as DX.15a).
4. Works in perspective and in the 2D views, with Alt+drag moving the face along its normal (existing behaviour) and as the source of BR.3.
- Tests: a pure pick function (`tools/alt_pick`) with a hidden face behind a wall, a pointer outside the outline, a second selected
  brush, and "another entity's face in front is ignored"; a window test of the highlight state.

### BR.2 The keys of select mode and brush mode match NRC

**Rule.** In the *select* tool and the *brush* tool the default keymap is NRC's, key for key, taken from the file above, **except `G` `R` `S` (D2), `Tab` (D1)**. The *mesh*
mode (Blender keys, `1 2 3 G R S E I K`...) keeps its own keys because it is not an NRC feature. The keymap stays editable (`keymap_edit`);
the NRC set is shipped as the default profile and the old Blender-style object keys as a second profile (*Keymap > Profile*), so nobody loses the old muscle memory.

**Mode keys and the double-press rule.** NRC's mode keys: `Q` drag / select (the neutral mode, `MouseDragOrTransform`), `W` translate,
`R` rotate (`MouseRotate`), `G` **UV mode** (`MouseUV`, BR.6), `B` **brush / build mode** (`MouseBuild`), `V` drag vertices, `E` drag edges,
`F` drag faces, `X` clipper (`ToggleClipper`). **Pressing the key of the active mode a second time returns to the select tool**
(B, G, X, V, E, F, W, R: every mode key toggles; Esc also returns). The tool line (DX.2) shows the active mode and "press B again for Select".

**The table.** `=` same in native today, `≠` native has another key, `✘` native has no such command (a number of these are listed in
16_PARITY_GAPS.md §6.4 as missing anyway).

| NRC key | NRC command | Native now |
|---|---|---|
| `Q` | Drag / select tool | `≠` native `V` is the select tool (`V` becomes drag vertices) |
| `W` | Translate gizmo | `=` (`gizmo.mode move`) |
| `R` | Rotate gizmo | `≠` kept: `R` stays the Blender modal rotate (D2); rotate gizmo = `E` today, `Ctrl+W` after D2 |
| `Shift+R` / `Ctrl+Shift+S` | Arbitrary rotation / scale (dialogs with numbers) | `✘` |
| `G` | **UV mode** | `≠` kept: `G` stays the modal grab (D2); UV mode gets **`U`** |
| `B` | **Brush (build) mode** | `≈` `B` picks the box shape, no double-press toggle |
| `V` `E` `F` | Drag vertices / edges / faces of a brush in place (component modes) | `≠` `V` select, `E` gizmo rotate, `F` fill (mesh); mesh mode is reached by `Tab` and `1 2 3`. After D1: `Tab` still toggles mesh mode and `V` / `E` / `F` enter it with that element (select tool: `Q`) |
| `X` | Clipper on / off | `=` (check that a second `X` leaves) |
| `Enter` / `Shift+Enter` / `Ctrl+Enter` | Clip / split / flip clip side | `≈` (`clip_back` / `clip_both` / `clip_front`: check that the sides match NRC) |
| `Space` / `Shift+Space` | Clone selection / clone and make unique | `≠` `Ctrl+D` |
| `Z`, `Backspace` | Delete | `=` Backspace, `≠` `Z` missing (native `Delete`) |
| `Esc`, `C` | Unselect | `=` Esc, `✘` `C` |
| `I` | Invert selection | `≠` `Ctrl+I` |
| `H` / `Shift+H` | Hide selected / show hidden | `=` `H`, `≠` `Alt+H` |
| `Shift+A` | Select all of the type | `✘` |
| `Ctrl+Shift+A` | Select textured (all with this texture) | `✘` (PG.T list) |
| `Ctrl+E` / `Shift+E` / `Ctrl+Shift+E` | Expand selection to primitives / to entities / select connected entities | `✘` |
| `Ctrl+K` | Connect entities (target link) | `✘` |
| `Alt+arrows` | Nudge the selection one grid step | `≠` plain arrows |
| `Num+` / `Num-`, `PgUp` / `PgDn` | Move selection up / down; camera up / down a floor | `≠` PageUp/PageDown nudge |
| `Ctrl+G` | Snap selection to grid | `≠` `Ctrl+G` is Group |
| `Ctrl+U` / `Shift+U` / `Ctrl+Shift+U` | CSG merge (wrap) / subtract / intersect | `✘` (merge is `Ctrl+M`) |
| `Ctrl+M` | Move primitives to the last entity | `≠` `Ctrl+M` is merge brushes |
| `Alt+D` / `Alt+S` | Make detail / make structural | `✘` (the op exists in Details) |
| `Ctrl+H` | (a filter in NRC; hollow has no key) | `≠` native hollow |
| `Ctrl+R` / `Alt+R` | Repeat transforms / reset transforms | `✘` |
| `Shift+V` / `Ctrl+Shift+V` | Paste to camera / move to camera | `✘` |
| `Ctrl+C` `Ctrl+V` `Ctrl+Z` `Ctrl+Y` `Ctrl+Shift+Z` `Ctrl+O` `Ctrl+S` | file and clipboard | `=` |
| `Tab`, `` ` `` | Focus the camera on the selection (`` ` `` for the 2D views) | `≠` kept: `Tab` stays the mesh toggle (D1); Frame selection = `` ` `` |
| `End` / `Ctrl+Shift+Tab` | Center view / center the 2D view | `✘` (PG.13: **Frame all = `End`**) |
| `F12` / `F11` | Maximize the view / fullscreen | `≈` (viewport header button; no keys) |
| `Ctrl+Tab`, `Shift+[` `Shift+]` | Next view; previous / next camera mode | `✘` |
| `Num 7 / 1 / 3` | Top / front / side view | `=` |
| `[` `]` | Grid down / up | `=` |
| `1`..`9` | Grid 1, 2, 4, 8, 16, 32, 64, 128, 256 | `✘` (`grid.set` exists, no keys; `1 2 3` are mesh elements in mesh mode only) |
| `0` | Toggle grid | `✘` |
| `S` | Surface inspector | `≠` kept: `S` stays modal scale (D2); Surface inspector gets **`Shift+S`** |
| `Shift+T` | Texture lock | `✘` (the action `texture.uv_lock` has no key) |
| `Ctrl+F` | Fit texture | `✘` (action exists) |
| `Shift+N` | Reset / cap texture | `✘` (action exists as Reset) |
| `Shift+arrows` / `Ctrl+arrows` / `Shift+PgUp` `Shift+PgDn` | Texture shift / **scale** / rotate | `=` shift and rotate; `≠` scale is `Ctrl+Shift+arrows` in native, `Ctrl+arrows` in NRC |
| `U` | Show textures in use | `✘` |
| `N` / `T` / `L` / `M` / `O` / `P` / `J` | Entity inspector / textures / entity list / map info / console / preferences / 2D sizes | `≠` `M` is measure; the others `✘` |
| `Alt+1`..`Alt+0`, `Ctrl+D`, `Ctrl+H`, `Ctrl+Shift+D` ... | Filters (world brushes, entities, areaportals, translucent, liquids, caulk, clips, paths, clusterportals, lights; details, hints / skips, structural, triggers, models, decals) | `✘` keys; the Hide dialog (rules per class) exists, and the filters on texture traits (caulk, clip, hint, translucent) need new rules |
| `Ctrl+3`..`Ctrl+9` | N-sided prism brush (3..9 sides) | `✘` (the shapes exist as presets, not as keys) |
| `F4` | Auto caulk selected | `✘` |
| `K` | Entity colour | `✘` (Details has the colour editor) |
| `F5` | Run the last build | `≈` `F5` plays the map |
| `F1` | Manual | native `Hold F1` shows the key help |

Patch commands (`Patch*`, `Ctrl+N` naturalize, `Ctrl+T` thicken), `bobToolz` and the per-game plug-ins of the file are **not** part of this
requirement: the editor has no patch type.

**Decisions (answered by the user, 2026-12-19).**
- **D1 `Tab` stays the mesh-mode toggle** (answer: no). NRC's "focus the camera on the selection" gets no `Tab`: **Frame selection = `` ` ``** (NRC's own
  `XYFocusOnSelected` key) and **Frame all = `End`** (NRC's `CenterView`), plus the header button (PG.13). `F` is NRC's drag-faces key, so the web editor's `F` for
  Frame all goes away (the header button and the menu entry stay).
- **D2 `G` `R` `S` keep the Blender modal tools** (grab / rotate / scale, with a typed number and the axis keys). The NRC features that would take these
  keys are **remapped**. The rule is the requirement: *every conflict is resolved in favour of `G R S`, and the displaced NRC feature gets the nearest free key*.
  Proposed keys (the keymap is editable, the shipped profile and the key help overlay list the final ones):

  | Displaced NRC feature | NRC key | New key |
  |---|---|---|
  | UV mode | `G` | **`U` (confirmed by the user)** |
  | Surface inspector | `S` | `Shift+S` |
  | Rotate gizmo | `R` | `Ctrl+W` (`W` translate, `Shift+W` scale, `Ctrl+W` rotate); native's `E` is taken by NRC's drag edges |
  | Show textures in use | `U` | menu entry only |
- **D3 `1`..`9` = grid sizes in select / brush mode, mesh elements in mesh mode**: not answered, proposal stands (the contexts already differ).

Acceptance: a test loads the shipped keymap and compares every row marked "must match" against a table derived from the NRC ini
(the same file format: `Name=Key`), so a later edit cannot drift; one window test per mode key checks the double press.

### BR.3 Brush mode, Alt held: pick any face and extrude it

In brush (draw) mode, **holding Alt** switches the tool from "draw on a surface" to "**choose a face anywhere**": the face under
the pointer (any visible brush face of any entity, highlighted as in BR.1 but on all brushes) becomes the source. Dragging then
**extrudes a new brush from that face**: the new brush has the face's outline as its base and its depth follows the pointer along the
face normal (grid snapped, `Shift` free, typed distance works), positive outwards, negative into the brush (carving is a normal
subtractive brush when the active operation says so). Release confirms: one undo step, the new brush joins the same entity as the
source brush by default (worldspawn / `func_detail` as the source; a modifier or setting can force worldspawn), sides take the source face's texture and
projection (UV continues), the cap takes the active texture. `Esc` cancels. Works in perspective and 2D views.

### BR.4 Brush mode places points to form a brush

A **Polygon / points** shape next to box, cylinder, wedge, arch, stairs, sphere:
1. **Outline and height** (TB's polygon tool): each click puts a point on the working plane (the plane of the first click: a surface under
   the pointer, or the grid plane at the view's height), snapped to the grid, to vertices and to edges of existing brushes (a snap marker, DX.3);
   a live outline and dimension labels; clicking the first point or `Enter` closes the outline; then the pointer chooses the height and a click
   confirms. `Backspace` removes the last point, `Esc` cancels. The outline must be **convex** (the brush rule); a concave outline is refused with a
   message and, on request (`Ctrl+Enter`), is **split into convex brushes** by the standard decomposition, as one group and one undo step.
2. **Hull of free points**: with `Shift` (or the shape *Points (hull)*) every click puts a point in space (on a surface or on the plane of the camera
   at the first point's depth, `Alt` = move the point along the view ray's axis); four or more points that are not on a plane give the **convex hull** as a
   brush on `Enter`; points can be dragged before confirming.
- Both are pure functions in `tools/` (outline to brush, hull to brush, convex split) with tests of the refusals (collinear, flat hull, concave).

### BR.5 Double-click a face in draw mode: a new shape of that face, then extrude it

Confirmed by the user as TrenchBroom's behaviour: **in draw mode, double-clicking a face makes a new face shape identical to the clicked face**,
which is then **extruded to give it volume**. Example: double-click one face of a hexagonal brush and a hexagon-shaped base appears on that face;
move the pointer to pull the height and click: a hexagonal prism. The point is not having to draw the same outline by hand.

Required behaviour:
1. Double-click on any brush face (any entity, also faces seen at a steep angle) while the draw tool is active: the face's outline polygon (all its vertices, holes ignored) becomes
   the **base of the shape being drawn**, lying on the face's plane, and the tool goes straight to the **height phase** (the same phase as after the second click of a box):
   a live preview of the prism, dimension labels (DX.3), height following the pointer along the face normal, grid snapped, `Shift` free, typed number accepted.
2. Pulling outwards makes a brush on the outside of the face, pulling inwards one inside the clicked brush (a subtractive brush when the operation says so); a click or `Enter` confirms (one undo
   step), `Esc` cancels, `Backspace` returns to a flat base to pick another face.
3. **Holding Alt while pulling** stretches the same way, and **Alt + drag on a face without a double-click** is BR.3 (extrude from any face without the double-click); both end in the same
   preview, so the user may use either.
4. The new brush takes the sides' texture and projection from the clicked face (the UV continues), the cap takes the active texture; it joins the entity of the clicked brush
   (worldspawn / `func_detail`), a setting forces worldspawn.
5. Works on the outline of a **selected face set** too: several selected coplanar faces make one prism per face as one undo step (ties in with PG.3).
- Pure function in `tools/` (face polygon + height to convex brush, with the face's UV frame), tested for a hexagon, a triangle, a slanted face, negative height.

### BR.6 UV editing mode (NRC's `MouseUV`, here on `U`)

A tool mode of its own, entered with **`U`** (NRC uses `G`, which stays the modal grab, D2) or from the tool bar, left with `U` again, `Q` or `Esc`:
1. The faces selected in the viewport (single, several, or all faces of a selected brush) get an **on-surface manipulator** in the 3D view and the 2D views:
   drag inside = **shift** the texture (follows the pointer exactly, in texels, snapped to the texture grid; `Shift` = free, `Alt` = fine), a ring or corner
   handle = **rotate** (snapped to 15°, `Shift` free), edge / corner handles = **scale** (`Ctrl` = uniform), with the numbers shown live next to the pointer.
2. **All selected faces move as one** when they share a plane or are connected through a continuous texture (a floor made of several brushes), by
   transforming in the first face's texture space and mapping into each face; the Surface panel shows the same numbers (shift / scale / rotate stay in sync).
3. Honours **texture lock** (`Shift+T`), face-aligned vs world-aligned projection, and mirrored faces; one undo step per drag.
4. Keys inside the mode are NRC's (`Shift+arrows` shift, `Ctrl+arrows` scale, `Shift+PgUp/PgDn` rotate, `Ctrl+F` fit, `Shift+N` reset, `Alt` = fine,
   `Shift+T` lock; `Shift+S` opens the Surface inspector), a `Ctrl+click` = pick the texture (lift) and `Ctrl+Shift+click` = apply it (NRC / Radiant convention, **check**), and the fast texture tool
   (`Shift+Q`) stays as the flat window version.
5. The face under the pointer is highlighted before the drag; faces of the selected brush that are hidden behind others are reachable as in BR.1.
- **Check against NRC** before the job: what `MouseUV` shows and how it maps the mouse (I only know the key `G` from the ini file).
- Tests: the pure part (pointer delta in face space to projection change, with lock on and off, mirrored face, rotated face, several coplanar faces) and one window test.

### BR.7 Terrain is not needed (decision)

Recorded in 13_CUTOVER_CHECKLIST.md G3 and 16_PARITY_GAPS.md §6.2.

### BR.8 Brush entities rotate around their origin point

A brush entity (door, lift, trigger, `func_*`, anything with its own `origin`) **rotates around its origin point**, not around the centre of its brushes' bounds,
for every way of turning it: the rotate gizmo, the modal `R`, the typed rotation (Details angles), 90-degree rotate, the 2D views, and prefab / instance rotation.
- The origin stays where it is while the brushes turn around it; `angles` is written and the brushes keep their authored positions relative to the origin (as the engine
  does with `MovebleBrush`: a door turns about its entity origin, DX.16).
- **With several objects selected (of any kind: brushes, brush entities, point entities, lights, instances, mixed) the whole selection rotates, and scales, about the
  middle point of the one bounding box that contains all of it** (user, 2026-12-19). Every object is moved and turned rigidly about that point as one body, so the
  arrangement keeps its shape; a brush entity's origin moves with it and its `angles` change by the same turn. A **single** selected brush entity still turns about its own
  origin (above); a single plain brush or point entity as today. No "individual origins" mode.
- The bounding box is the union of the selected objects' bounds (brush vertices, point-entity boxes, instance bounds), in world space; the pivot is drawn at its
  middle while the gizmo or `R` is active, and the tool line says "pivot: middle of the selection".
- Moving the origin with the origin gizmo (click the origin square, `Esc` leaves it, as in the Shell) changes the pivot without moving the brushes, so the author can
  place a hinge; the origin square is drawn for every selected brush entity.
- The same pivot applies to scale, and to the ghost / preview of the door keys (`rotationOffset`, DX.16), so the preview and the engine agree.
- Tests: a door with its origin on a hinge edge turned 90 degrees about Y puts its brushes where the engine formula puts them; the origin keeps its value; undo restores brushes and `angles` in one step.

## 2. Order and size

| Order | Item | Size | Needs |
|---|---|---|---|
| 1 | BR.2 keymap profile + double-press toggles + table test | medium (many small action changes, the test is the safety net) | D1 and D2 answered; D3 proposal stands |
| 2 | BR.1 Alt picks only the selection's faces, hidden ones too | small-medium | none (renderer overlay without depth: the DX.16b ghost / line overlay path) |
| 3 | BR.3 Alt-extrude any face, BR.5 double-click face shape | medium | BR.1 |
| 4 | BR.4 point placement (outline + hull) | medium | snap marker (DX.3) is nice to have |
| 5 | BR.6 UV mode | large | NRC check, texture lock rules from 16 PG.4/PG.6 |

Each runs through the executor flow (spec in `native_rewrite/specs`, one job, build, offscreen tests, my review); the pure functions come first, the window glue second.

## 3. Open questions

- D3 (`1`..`9` as grid sizes outside mesh mode): a yes on the proposal is enough. Everything else is decided.
- BR.6: before the job I check in NetRadiant Custom (installed) what its UV mode does with the mouse; I only know its key from the shortcuts file.
