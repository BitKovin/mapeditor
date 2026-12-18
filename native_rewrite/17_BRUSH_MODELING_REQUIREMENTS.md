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

**Rule.** In the *select* tool and the *brush* tool the default keymap is NRC's, key for key, taken from the file above. The *mesh*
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
| `Q` | Drag / select tool | `≠` native `V` is the select tool |
| `W` | Translate gizmo | `=` (`gizmo.mode move`) |
| `R` | Rotate gizmo | `≠` `R` is the modal rotate, the gizmo is `E` |
| `Shift+R` / `Ctrl+Shift+S` | Arbitrary rotation / scale (dialogs with numbers) | `✘` |
| `G` | **UV mode** | `≠` `G` is the modal grab |
| `B` | **Brush (build) mode** | `≈` `B` picks the box shape, no double-press toggle |
| `V` `E` `F` | Drag vertices / edges / faces of a brush in place (component modes) | `≠` `V` select, `E` gizmo rotate, `F` fill (mesh); mesh mode is reached by `Tab` and `1 2 3` |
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
| `Tab` | **Focus the camera on the selection** (`` ` `` focuses the 2D views) | `≠` `Tab` toggles mesh mode (see decision D1) |
| `End` / `Ctrl+Shift+Tab` | Center view / center the 2D view | `✘` (PG.13 Frame) |
| `F12` / `F11` | Maximize the view / fullscreen | `≈` (viewport header button; no keys) |
| `Ctrl+Tab`, `Shift+[` `Shift+]` | Next view; previous / next camera mode | `✘` |
| `Num 7 / 1 / 3` | Top / front / side view | `=` |
| `[` `]` | Grid down / up | `=` |
| `1`..`9` | Grid 1, 2, 4, 8, 16, 32, 64, 128, 256 | `✘` (`grid.set` exists, no keys; `1 2 3` are mesh elements in mesh mode only) |
| `0` | Toggle grid | `✘` |
| `S` | Surface inspector | `≠` `S` is modal scale |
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

**Decisions to confirm (D).**
- **D1** `Tab`: NRC uses it to focus the selection. Native's `Tab` toggles mesh mode. With `V`, `E`, `F` entering the component modes (as NRC) `Tab`
  is free for **Frame selection**, and `Shift+Tab` (or `Ctrl+Tab`?) can keep a mesh toggle. Proposal: `Tab` = Frame selection, mesh mode through `V` / `E` / `F`.
- **D2** The Blender keys `G R S` in select mode: NRC uses `G` for UV and `R` for the rotate tool, so the Blender modal keys move to the second
  profile and stay always on inside mesh mode. Proposal: confirm.
- **D3** `1`..`9` are grid sizes in NRC, element modes in native's mesh mode: proposal: grid in select / brush mode, elements in mesh mode (the contexts already differ).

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

### BR.5 Double-click a face to take its shape, then stretch it with Alt

In brush mode, **double-click on a brush face** creates a new brush with **that face's shape** (its outline polygon), one grid step thick, lying on the face
on its outer side, and leaves the tool in the stretch state. While **Alt is held**, the pointer moves the new brush's far side along the face normal
(the same stretch as BR.3, the preview updates every move); a click or Enter confirms, `Esc` removes it. Without Alt the brush stays one step thick
and can be left as it is (a floor tile, a trim). Texturing as BR.3. (TrenchBroom does this with the double-clicked face; **check the exact TB gesture**
in the installed TB before the job.)

### BR.6 UV editing mode (`G`, as NRC's `MouseUV`)

A tool mode of its own, entered with `G` (BR.2) or from the tool bar, left with `G` again, `Q` or `Esc`:
1. The faces selected in the viewport (single, several, or all faces of a selected brush) get an **on-surface manipulator** in the 3D view and the 2D views:
   drag inside = **shift** the texture (follows the pointer exactly, in texels, snapped to the texture grid; `Shift` = free, `Alt` = fine), a ring or corner
   handle = **rotate** (snapped to 15°, `Shift` free), edge / corner handles = **scale** (`Ctrl` = uniform), with the numbers shown live next to the pointer.
2. **All selected faces move as one** when they share a plane or are connected through a continuous texture (a floor made of several brushes), by
   transforming in the first face's texture space and mapping into each face; the Surface panel shows the same numbers (shift / scale / rotate stay in sync).
3. Honours **texture lock** (`Shift+T`), face-aligned vs world-aligned projection, and mirrored faces; one undo step per drag.
4. Keys inside the mode are NRC's (`Shift+arrows` shift, `Ctrl+arrows` scale, `Shift+PgUp/PgDn` rotate, `Ctrl+F` fit, `Shift+N` reset, `Alt` = fine,
   `Shift+T` lock), a `Ctrl+click` = pick the texture (lift) and `Ctrl+Shift+click` = apply it (NRC / Radiant convention, **check**), and the fast texture tool
   (`Shift+Q`) stays as the flat window version.
5. The face under the pointer is highlighted before the drag; faces of the selected brush that are hidden behind others are reachable as in BR.1.
- **Check against NRC** before the job: what `MouseUV` shows and how it maps the mouse (I only know the key `G` from the ini file).
- Tests: the pure part (pointer delta in face space to projection change, with lock on and off, mirrored face, rotated face, several coplanar faces) and one window test.

### BR.7 Terrain is not needed (decision)

Recorded in 13_CUTOVER_CHECKLIST.md G3 and 16_PARITY_GAPS.md §6.2.

## 2. Order and size

| Order | Item | Size | Needs |
|---|---|---|---|
| 1 | BR.2 keymap profile + double-press toggles + table test | medium (many small action changes, the test is the safety net) | D1-D3 answered |
| 2 | BR.1 Alt picks only the selection's faces, hidden ones too | small-medium | none (renderer overlay without depth: the DX.16b ghost / line overlay path) |
| 3 | BR.3 Alt-extrude any face, BR.5 double-click face shape | medium | BR.1 |
| 4 | BR.4 point placement (outline + hull) | medium | snap marker (DX.3) is nice to have |
| 5 | BR.6 UV mode | large | NRC check, texture lock rules from 16 PG.4/PG.6 |

Each runs through the executor flow (spec in `native_rewrite/specs`, one job, build, offscreen tests, my review); the pure functions come first, the window glue second.

## 3. Things I need from the user (small)

- D1, D2, D3 above (a yes on the proposals is enough).
- Whether the TrenchBroom gesture for BR.5 should be copied exactly (I will read TB's source / manual if allowed to download or open the installed TB).
