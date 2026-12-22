# 18 — Hand-over: everything that is still to be done in the native editor

Written 2026-12-19 for a new contributor. **This file is the single list.** It collects the open tasks of the developer-experience plan
(`15_DEVELOPER_EXPERIENCE.md`), the gaps against the web editor (`16_PARITY_GAPS.md`), the brush / selection / UV requirements
(`17_BRUSH_MODELING_REQUIREMENTS.md`), the graph-window bugs, and the loose ends in the engine repo. Files 15, 16 and 17 stay as the long-form
reference (their section numbers are quoted below); nothing in them is newer than this file. Read `README.md` of this folder first for the architecture.

The product statement from the owner: **the native editor is the evolution of the web editor (the "Shell", `shell/src`, TypeScript) and of
NetRadiant Custom + TrenchBroom: no feature of the web editor may be missing, and brush modeling must be very easy.** The only feature that may
be missing is **terrain** (dropped for good, 2026-12-19).

---

## Status, 2026-12-22 (read this before the lists below)

**Real-window check, 2026-12-22 (partial):** fixed GB.3 (floating the graph covered the 3D views), the tiny graph window / lost saved size, and a made-up mouse release landing at the viewport corner. Seen working: click select, gizmo move and undo, x-ray, command palette, graph window (no false `*` or errors). Not tried: box / clip / knife / measure tools, UV mode, texture drag, lights handles, walk mode, sound preview, screenshot, export selection, entity links, modifier-key gestures, large-map dragging.

The lists below are kept as written; this section says what is left of them. Commits are `native: <ID> …`, rows in `08_MILESTONES.md` M16.
Last test run (the filter of §0 plus `*test_mesh_*,*test_camera*,*test_modules*,*test_scene*,*test_picking*,*test_input*,*test_level*,*test_automation*`): 906/906 passed.

**Done:** GB.1, PG.1, BR.1–6, BR.8, PG.2–9, PG.11–16, the [S] list, PG.T (all slices but one, below), DX.3, 5, 7, 9–12, 15b, 18b, and most of §5 (EX.1–EX.21).

**Nothing pointer-driven or visual was tried in a real window** (the tests are offscreen). Walk through it in the running editor: all the drags and overlays of
BR / PG / EX, walk mode, sound preview, screenshot, export selection, entity links window.

**Done in code but not confirmed:**
- GB.2: the three candidate causes are fixed; no false error was ever reproduced (the owner's error text is still wanted).
- GB.3: the window change that destroys the native handle is removed; not reproduced, needs a visible window.
- PG.1: not measured on lvl2 in the running editor; the rigid-move fast path (option 3) was not built.

**Not done, needs the owner:**
- DX.0, DX.4 (renderer), DX.8e (engine question), DX.18c (Core document format), PG.10, PG.17 (renderer).
- D3 grid keys; BR.1's tinted highlight without depth test (renderer); extruding inwards as a subtractive brush (BR.3 / BR.5).
- Map notes pinned in the level (needs an entity class or a document key).
- §7: the engine repo's 5 uncommitted, uncompiled edits, converting the door maps, checking the `demo_lit` door direction, and the `misc_model` tag fix in `core/assets/entities.ent`.

**Not built, with the reason:**
- IES / light functions, play from the camera position: need engine or game support.
- Navmesh preview: the editor has no navmesh data.
- Blockout materials: need textures under `core/assets`.
- Cordon region: only *File > Export selection* exists.
- Model browser thumbnails: the asset picker lists models but draws no preview.
- PG.T sky slice: the sky face lookup lives in `shaders/mesh.frag`; testing it needs a GPU pixel test.

New behaviour to know about: every save keeps the previous file beside the map as `<name>.bak`.

---

Export process (2026-12-22): the editor exports in a hidden second process of itself (`mapeditor_native.exe --export-worker`, `native/src/exporting/export_worker.*`) with a memory
limit, so running out of RAM, a crash of the graphics driver or a bug in the compile ends that process and shows an error; the editor goes on.

## 0. Rules for working in this repo

- **Where things are.** Code `native/` (Qt 6 Widgets + Qt ADS docking, Vulkan renderer, `native/src/{app,doc,tools,scene,render,graph,ui,...}`),
  tests `native/tests`, plans `native_rewrite/`, the game folder with example maps `core/assets` (the owner's uncommitted work lives there: **never touch
  `core/assets/**`**, e.g. `core/assets/maps/dungeon.map.json` is theirs), the Shell `shell/src` (reference implementation), the Core libraries `core/`.
- **Build:** `build_native.bat Release` in the repo root (needs VS 2022, Vulkan SDK, Qt 6.8+; see `02_BUILD_AND_TOOLING.md`). From bash:
  `cmd //c "F:\\Git\\mapeditor\\build_native.bat" Release > log.txt 2>&1`. Output `native\build\mapeditor_native.exe`, `native\build\native_tests.exe`.
  If `mapeditor_native.exe` is locked because the owner has it open, **rename it, do not kill it**.
- **Tests:** doctest, run **offscreen** (no visible windows; the owner works while tests run). Never run `native_gui_tests`, never launch the GUI.
  Use a filter, not the whole suite:
  `native\build\native_tests.exe -sf="*test_ui_*,*test_keymap*,*test_tools_*,*test_actions*,*test_palette*,*test_graph*,*test_doc_*,*test_render*,*test_ent_*"` (660/660 passed at the
  last run). Core-only: build the `core_tests` target and filter. Skip the slow CPU lighting tests.
- **Style of a task.** One commit per task: `native: <ID> <what>`, with tests, and a row in `08_MILESTONES.md` under M16. **No AI / co-author attribution in commits or PRs.**
  Pure logic goes in Qt-free `native/src/tools/*` with unit tests; the Qt part (`ui/`) stays thin. Every user action needs feedback (toast / status line / tool line, DX.15b).
  Add an allow-list line in `native/tests/test_keymap_edit.cpp` when you add an action without a default key.
- **Scope.** Do what the task says. No engine, shader or legacy changes beyond it; ask first for renderer overlay passes, Core format changes and anything marked "ask".
- **Processes.** Stop only processes you started, by PID, never by name.
- **Executor flow (optional).** The previous work was done as: write a spec in `native_rewrite/specs/<ID>_*.md` (exact files, behaviour, acceptance commands), run it through the local
  Qwen `qwen-executor` agent, review the diff, rebuild, run the filtered tests, commit. A human can simply implement the spec directly.

---

## 1. Decisions already made (do not reopen)

- Terrain is dropped. Classic IBSP export is not planned. Patches do not exist in this editor.
- Door keys follow the engine's `MovebleBrush`: `positionOffset` key `targetLocation` ("Move by"), `rotationOffset` ("Turn by", degrees pitch yaw roll), pivot = entity origin (done, DX.16).
- A prefab is editable only when opened as a map; instances are read-only, can override anything, and store only the differences.
- The graph editor is **its own window** (minimizable, taskbar entry) with a Dock / Float toggle (done, DX.8c). Graphs are assets placed through `logic_graph` entities, **not** per-level graphs.
- Ghost previews and the face tint in mesh mode are approved renderer items. The DX.4 hover outline still needs the owner's yes.
- **Keys (17, BR.2):** the *select* and *brush* tools use NetRadiant Custom's keys (source file: `native_rewrite/reference/netradiant_custom_shortcuts.ini`, the owner's own export).
  Exceptions: `Tab` stays the mesh-mode toggle; `G` `R` `S` stay the Blender modal grab / rotate / scale (also in select mode); the NRC features that wanted those keys move: **UV mode = `U` (confirmed)**,
  Surface inspector = `Shift+S`, rotate gizmo = `Ctrl+W` (`W` translate, `Shift+W` scale), "textures in use" = menu only. **Frame selection = `` ` ``, Frame all = `End`** (plus the header button).
  Rule for any other conflict: *it is resolved in favour of G R S and the existing mesh-mode keys; the displaced NRC feature gets the nearest free key; the final list is in the shipped keymap and the key help overlay.*
  Mesh mode keeps its Blender keys. The owner's old Blender-style object keys ship as a second keymap profile.
- Pressing a mode key a second time returns to the select tool (`B`, `U`, `X`, `V`, `E`, `F`, `W`; `Esc` also).
- Multi-selection of any kinds rotates and scales about the **middle of the shared bounding box**; a single brush entity turns about its **own origin** (BR.8).
- **Every edit must be visible in real time**, also for huge brushes (see PG.1).

---

## 2. Bugs (do these first)

### GB.1 The graph window title always shows `*`  — verified cause
`GraphPanel::changed()` is emitted only when the graph becomes dirty. `saveFile`, `openFile` and `newGraph` set `dirty_ = false` silently, so `updateGraphTitle` (`ui/main_window_panels.cpp`, connected to `changed` only)
never sees the clean state. The level graph autosaves 800 ms after each edit, so it is clean on disk and `*` stays forever.
Fix: one `setClean()` / `dirtyChanged(bool)` used by the three places and by the autosave; title and status line update from it.
Test: edit → wait for autosave → no `*`; open a graph → no `*`; Save → no `*`. (The DX.8c window tests only checked the title after an edit.)

### GB.2 The graph editor shows errors that do not exist — cause not found yet
Candidates in `graph/graph_panel.cpp`: (a) `syncEntities()` adds "this entity no longer exists in the level" for every `entity.ref` / `event.entity` node whose `id` `document_->findEntity` does not know, on every
`documentEdited`; a level graph from `scripts/levels/<map>.rgraph.json` may hold ids of an older save of the map, or belong to another map; (b) `regenerateNow()` runs before the script API file is loaded (`apiTimer_`
refreshes only while visible, every 2 s), so nodes of the game API read as unknown right after the window is shown; (c) `faults_` / `entityFaults_` are kept across `openFile` and recomputed only at the next `documentEdited`.
**Ask the owner for the text of one false error** (the list shows `error: <node>: <message>`), reproduce with a map and its graph, then fix. Test: a graph whose entity ids exist in the open map shows no error.

### GB.3 Moving the graph from the tab to a window breaks the 3D viewport — cause not found yet
The viewports are `QWindow`s in `QWidget::createWindowContainer` (`ui/main_window.cpp` ~393), i.e. native child windows. `makeStandaloneWindow()` (`ui/graph_window.cpp`) changes window flags of the floating container and
calls `hide()` / `show()` twice and sets `WS_EX_APPWINDOW`; that recreates the native handle of an owned window, and the viewports may be hidden or resized to 0 x 0 at that moment so the render thread loses the swapchain.
Reproduce (needs the owner's permission for a visible window, DX.0), log the viewport's resize / expose / surface events. Likely fix: set the flags once before the floating container is first shown and make it an
ownerless `Qt::Window`; add an offscreen test "viewport size and visibility unchanged after `setFloating()`".

### PG.1 Dragging huge brushes only moves the outline; the brush appears after the move  — hypothesis, measure first
Every pointer move of G / R / S or the gizmo commits a new document version (`ui/main_window_transform.cpp`); `scene::SceneBuilder::submit` cancels running jobs and restarts. A huge brush's one job is longer than the time
between two moves, so it is cancelled over and over and no snapshot is published until the pointer stops. Measure with the bench scenario `brush_move` on the biggest brush of lvl2 (or a 200 m box overlapping a hundred
brushes): `SceneBuilder::stats()` `abandoned` vs `jobs` over a 3 s synthetic drag. Fix options, cheapest first: (1) never cancel a job that already ran longer than ~one frame, publish it, then build from the merged changes
(latest wins, one build in flight); (2) while dragging build the moved brushes without carving and relief and do the full build on a pause / at confirm; (3) **rigid-move fast path** for G / R / S and the gizmo: per-object
matrix on the already built GPU meshes (the RT view's TLAS already has per-instance transforms), full rebuild at confirm; (4) mesh-mode and face drags change the shape, so only 1 and 2 apply.
Acceptance: dragging the biggest brush of lvl2 (recorded move script, 4 viewports) shows the brush at the pointer on every frame, no jump at the end, one undo step.

---

## 3. Brush modeling, selection and UV editing (owner's requirements, 2026-12-19)

All items: pure functions in `native/src/tools/` first (tested), window glue second. Work in this order: BR.2, BR.1, BR.8, BR.3 + BR.5, BR.4, BR.6.

### BR.1 Alt picks the faces of the selection, also hidden ones, never another entity's
Today (`ui/main_window_facedrag.cpp`, `altFaceFromHit`) Alt picks the first surface under the pointer: with a brush selected, a wall or another entity's face in front is highlighted and dragged, and a hidden face cannot be reached.
1. With a brush / brushes / faces selected, Alt targets **only faces of the selected brushes**; nothing else is picked while a selection exists. With no selection Alt picks the face under the pointer as today.
2. Hidden faces (behind a wall, the back side, inside a bigger brush) are reachable: the pick ignores occluders and tests (a) the pointer ray against the selected brushes' faces, nearest front face first, then back faces;
   (b) if the pointer is **outside the brush's outline on screen**, the face whose outline edge is nearest to the pointer within a pick radius (24 px default, a setting), preferring the face most towards the camera.
   Hovering beside the brush picks the face on that side, as NRC's 2D view does.
3. The highlight draws on top of occluders (outline + tinted overlay without depth test) with the face direction in the status line (as DX.15a).
4. Works in perspective and 2D views; Alt+drag moves the face along its normal (existing) and is the source of BR.3.
Tests: pure `tools/alt_pick` (hidden face behind a wall, pointer outside the outline, second selected brush, another entity's face in front ignored) + a window test of the highlight state.

### BR.2 Keymap: NetRadiant Custom for select and brush mode
Ship the NRC bindings as the default profile (the old Blender-style object keys as a second profile, *Keymap > Profile*), apply the decisions in §1, and make every mode key toggle back to select (tool line: "press B again for Select").
Table of NRC key → command → state in native today. `=` same, `≠` different key in native, `✘` no such command (many are also in §5/§6):

| NRC key | Command | Native today / target |
|---|---|---|
| `Q` | Select / drag tool | `≠` native `V` → `Q` is select; `V` becomes drag-vertices |
| `W` / `Shift+W` / `Ctrl+W` | Translate / scale / rotate gizmo | `W` `=`, scale `=`, rotate gizmo moves from `E` to `Ctrl+W` |
| `B` | Brush (draw) mode | `≈` `B` picks the box shape; add the toggle |
| `U` (was NRC `G`) | UV mode (BR.6) | new |
| `V` `E` `F` | Component modes: drag vertices / edges / faces | enter mesh mode with that element (mesh keys keep working); press again = back to select |
| `X`, `Enter`, `Shift+Enter`, `Ctrl+Enter` | Clipper, clip, split, flip side | `=`; check that the sides match NRC (`ClipperClip=Return`, `ClipperSplit=Shift+Return`, `ClipperFlip=Ctrl+Return`) and that a second `X` leaves |
| `Space`, `Shift+Space` | Clone, clone unique | `≠` was `Ctrl+D` (keep `Ctrl+D` too) |
| `Z`, `Backspace` | Delete | `Backspace` `=`, add `Z` |
| `Esc`, `C` | Unselect | add `C` |
| `I` | Invert selection | `≠` was `Ctrl+I` |
| `H`, `Shift+H` | Hide selected, show hidden | `H` `=`, `Alt+H` → `Shift+H` |
| `Shift+A` / `Ctrl+Shift+A` | Select all of the type / select textured | `✘` |
| `Ctrl+E` / `Shift+E` / `Ctrl+Shift+E` | Expand to primitives / to entities / select connected entities | `✘` |
| `Ctrl+K` | Connect entities | `✘` |
| `Alt+arrows`, `Num+`/`Num-`, `PgUp`/`PgDn` | Nudge selection; move up / down; floors | `≠` plain arrows / PageUp nudge today |
| `Ctrl+G` | Snap selection to grid | `≠` `Ctrl+G` is Group today: Group moves to `Alt+G` |
| `Ctrl+U`, `Shift+U`, `Ctrl+Shift+U` | CSG merge / subtract / intersect | `✘`; brush merge `Ctrl+M` moves to `Ctrl+U` |
| `Ctrl+M` | Move primitives to the last entity | `✘` |
| `Alt+D`, `Alt+S` | Make detail / structural | `✘` (the operation exists in Details) |
| `Ctrl+R`, `Alt+R`, `Shift+R`, `Ctrl+Shift+S` | Repeat / reset transforms, arbitrary rotation / scale (dialogs) | `✘` |
| `Shift+V`, `Ctrl+Shift+V` | Paste to camera, move to camera | `✘` |
| `` ` ``, `End`, `Ctrl+Shift+Tab` | Frame selection, Frame all, centre the 2D view | `✘` (PG.13) |
| `Ctrl+Tab`, `Shift+[`, `Shift+]`, `F12`, `F11` | Next view, camera mode prev / next, maximize view, fullscreen | `✘` |
| `1`..`9`, `0`, `[` `]` | Grid 1,2,4,8,16,32,64,128,256; grid on/off; smaller / larger | `[` `]` `=`; the others `✘` (**open question D3: yes proposed**; mesh elements keep `1 2 3` inside mesh mode) |
| `Shift+S`, `Shift+T`, `Ctrl+F`, `Shift+N` | Surface inspector, texture lock, fit, reset | `✘` (actions exist, no keys) |
| `Shift+arrows`, `Ctrl+arrows`, `Shift+PgUp/PgDn` | Texture shift, **scale**, rotate | shift, rotate `=`; scale is `Ctrl+Shift+arrows` today → `Ctrl+arrows` |
| `N`, `T`, `L`, `M`, `O`, `P`, `J` | Entity inspector, textures, entity list, map info, console, preferences, 2D sizes | `≠` `M` is measure today (measure moves; map info = Stats panel); the others `✘` |
| `Alt+1`..`Alt+0`, `Ctrl+D`, `Ctrl+Shift+D`, `Ctrl+Shift+T`, `Shift+M`, `Shift+D` | View filters (world brushes, entities, areaportals, translucent, liquids, caulk, clips, paths, clusterportals, lights; details, structural, triggers, models, decals) | `✘`; map onto the Hide dialog's rules, add texture-trait filters (caulk, clip, hint, translucent) |
| `Ctrl+3`..`Ctrl+9`, `F4`, `K`, `F5`, `F1` | N-sided prism brush, auto caulk, entity colour, run last build, manual | `✘` / `≈` (play = `F5`; key help = hold `F1`) |

`Ctrl+H` (hollow) has no NRC meaning that matters (NRC's is a filter): keep it. Patch commands and the `bobToolz` / per-game plug-in entries of the ini do **not** apply.
Acceptance: a test loads the shipped keymap and compares every row marked "must match" against the table parsed from the ini (the file format is `Name=Key`), so a later edit cannot drift; a window test per mode key checks the double press.

### BR.3 Brush mode + Alt: pick any face and extrude it
In draw mode **holding Alt** switches from "draw on a surface" to "choose a face anywhere": the face under the pointer (any visible brush face of any entity, highlighted as in BR.1 on all brushes) is the source.
Dragging **extrudes a new brush from it**: the face's outline is the base, depth follows the pointer along the normal (grid snapped, `Shift` free, typed distance works), outwards positive, inwards negative
(a subtractive brush when the active operation says so). Release confirms (one undo step); the new brush joins the source brush's entity (worldspawn / `func_detail`; a setting forces worldspawn); the sides take the source
face's texture and projection (UV continues), the cap the active texture. `Esc` cancels. Perspective and 2D views.

### BR.4 Brush mode places points to form a brush
New shape **Polygon / points** next to box, cylinder, wedge, arch, stairs, sphere:
1. *Outline + height* (TrenchBroom's polygon tool): each click puts a point on the working plane (plane of the first click: the surface under the pointer, or the grid plane at the view's height), snapped to the grid, to
   vertices and to edges of existing brushes (snap marker, DX.3), live outline and dimension labels; clicking the first point or `Enter` closes it; the pointer then chooses the height and a click confirms. `Backspace` removes the
   last point, `Esc` cancels. The outline must be convex; a concave outline is refused with a message and, on `Ctrl+Enter`, **split into convex brushes** as one group, one undo step.
2. *Hull of free points*: with `Shift` (or the shape *Points (hull)*) every click puts a point in space (on a surface, or on the plane of the camera at the first point's depth; `Alt` moves it along the view ray); four or more
   non-coplanar points give the **convex hull** as a brush on `Enter`; points can be dragged before confirming.
Pure functions (outline → brush, hull → brush, convex split) with tests of the refusals (collinear, flat hull, concave).

### BR.5 Double-click a face in draw mode: a new shape of that face, then extrude
TrenchBroom behaviour (confirmed by the owner): double-clicking a face in draw mode makes a new face shape **identical to the clicked face**, which is then extruded to get volume (double-click a hexagon face → hexagon-shaped base →
pull the height → hexagonal prism), so the same outline need not be drawn by hand.
1. Double-click on any brush face (any entity, also steep angles): the face's outline polygon becomes the **base of the shape being drawn**, on the face's plane, and the tool goes straight to the **height phase**: live prism preview,
   dimension labels, height follows the pointer along the normal, grid snapped, `Shift` free, typed number accepted.
2. Outwards makes a brush on the outside, inwards one inside the clicked brush (subtractive when the operation says so); click / `Enter` confirms (one undo step), `Esc` cancels, `Backspace` returns to a flat base to pick another face.
3. Holding Alt while pulling stretches too; **Alt + drag on a face without a double-click is BR.3**; both end in the same preview.
4. The new brush takes the sides' texture and projection from the clicked face, the cap the active texture; it joins the clicked brush's entity (worldspawn / `func_detail`; a setting forces worldspawn).
5. With several selected coplanar faces, one prism per face, one undo step.
Pure function (face polygon + height → convex brush with the face's UV frame), tested for a hexagon, a triangle, a slanted face, negative height.

### BR.6 UV editing mode (key `U`; NRC's `MouseUV`)
Tool mode of its own: enter with `U` or the tool bar, leave with `U`, `Q` or `Esc`.
1. Selected faces (one, several, or all faces of a selected brush) get an **on-surface manipulator** in 3D and 2D views: drag inside = shift (follows the pointer exactly, in texels, snapped to the texture grid; `Shift` free, `Alt` fine),
   ring / corner handle = rotate (15° snap, `Shift` free), edge / corner handles = scale (`Ctrl` uniform), numbers shown live at the pointer.
2. **All selected faces move as one** when they share a plane or connect through a continuous texture (floor of several brushes): transform in the first face's texture space and map into each face; the Surface panel numbers stay in sync.
3. Honours texture lock (`Shift+T`), face-aligned vs world-aligned projection, mirrored faces; one undo step per drag.
4. Keys inside: `Shift+arrows` shift, `Ctrl+arrows` scale, `Shift+PgUp/PgDn` rotate, `Ctrl+F` fit, `Shift+N` reset, `Alt` fine, `Shift+T` lock, `Shift+S` Surface inspector; `Ctrl+click` lift the texture and `Ctrl+Shift+click` apply it
   (Radiant convention — **check**). The fast texture tool (`Shift+Q`) stays as the flat window version.
5. The hovered face is highlighted before the drag; hidden faces of the selected brush are reachable as in BR.1.
**Before the job open NetRadiant Custom (installed on the owner's machine, `%APPDATA%\NetRadiantSettings`) and look at what `MouseUV` shows and how it maps the mouse** — only its key is known from the ini.
Tests: pure part (pointer delta in face space → projection change, lock on / off, mirrored, rotated, several coplanar faces) + one window test.

### BR.8 Rotation pivots
- A brush entity (door, lift, trigger, any `func_*` with an `origin`) **rotates about its own origin**: gizmo, modal `R`, typed rotation, 90° rotate, 2D views, prefab / instance rotation. The origin stays, `angles` is written, brushes keep
  their positions relative to the origin (as the engine does in `MovebleBrush`).
- **Several selected objects of any kind** (brushes, brush entities, point entities, lights, instances, mixed) rotate **and scale** about the middle point of the single bounding box containing all of them, as one rigid body; a brush
  entity's origin moves with it and its `angles` change by the same turn. A single plain brush / point entity as today. No "individual origins" mode.
- The pivot is drawn at the middle while the gizmo or `R` is active; tool line: "pivot: middle of the selection".
- Moving the origin with the origin gizmo (click the origin square, `Esc` leaves, as in the Shell) changes the pivot without moving the brushes (hinge placement); the origin square is drawn for every selected brush entity.
- The same pivot drives scale and the door ghost / preview (`rotationOffset`), so preview and engine agree.
Tests: a door with its origin on a hinge edge turned 90° about Y lands where the engine formula puts it; the origin keeps its value; undo restores brushes and `angles` in one step; a mixed selection turns about the box middle.

---

## 4. Features of the web editor that the native editor lacks (16 §4, §6)

Each row names the Shell file to port from (`shell/src/...`). Confidence: [V] verified in both, [S] seen in the Shell, a search of native found nothing — read the native counterpart before building.

| ID | Gap | Shell source | Native today | Size |
|---|---|---|---|---|
| **PG.2** | **Skybox "Choose…" picker** in the Level panel (list of `env/*_cube` with thumbnails; turning Auto sky on picks the first skybox in the same undo step; sky badge tooltip in the texture browser; the `light_sky` key can use it) | `ui/levelSettingsPanel.ts` `pickTexture(env, 'Skybox of the level', …, isCubemapPath)`, `setAutoSky` | `ui/level_settings_panel.cpp` has a text field only [V] | small |
| **PG.3** | **Drag several coplanar faces together** (requested by the owner; the Shell cannot either) | — | single-face drag only | medium, design below |
| **PG.4** | **Texture properties wall preview**: wall of a chosen size built from the same UVs, drag its grips to resize, *Wall (m)* and *Scale x* fields, *Show cuts (invisible vertices)*, *Heat map* with legend, warning "Too many pieces for this wall size" | `ui/texturePropsWindow.ts` | hotspot canvas and info line only [V] | medium |
| **PG.5** | Texture properties: translucent **Tint**, alternate-texture **Phase (repeats)** by dragging the continuation, *Use browser selection*, anchor picked on the picture | same | form fields only [V] | small |
| **PG.6** | **Face texture-group layout section** in the Surface panel: group parameters, *Seed* + **Re-roll**, **Rotate** 0/90/180/270, **flip**, *Edit group…*, *Clear layout*, "group not loaded" warning, "n of m faces" | `ui/layoutSection.ts`, `state/actions.ts` (`setFaceLayout`, `rerollLayoutSeed`, `clearFaceLayout`) | tools exist (`tools/texturing/face_edit.h`), no UI [V] | small-medium |
| **PG.7** | **Reference pipette** (⌖ next to a target / killtarget row: click an entity in the viewport, `Esc` cancels) | `ui/panels.ts` `refRow`, `store.setPipette` | list only; 08 T4.4 lists it as a deviation and 13 wrongly says done [V] | small |
| **PG.8** | Surface panel details: texture thumbnail with "n faces" and the face's px/m next to the authored value, *Fit* with its two repeat counts (Width / Height / Fit N x M), a *Step* field per row (saved), the key hint line | `ui/texturePanel.ts` | main fields only [V] | small |
| **PG.9** | Relief editor: four view presets (front, along the surface, top edge, oblique) and *Fit the tile (F)* | `ui/reliefEditor.ts` | orbit only [V] | small |
| **PG.10** | Fast Texture Tool **lightmap mode** (the faces' place on the lightmap page, density, page index) | `ui/fastTextureTool.ts` | known T11.3h; **ask first** (bake / RT integration) | medium |
| **PG.11** | **Drag a texture from the browser onto a face / brush / viewport** | `ui/contentBrowser.ts`, `ui/dragTypes.ts`, viewport drop | click only | small-medium |
| **PG.12** | **Ghost while dragging from Place** (half-transparent preview at the landing spot) | `viewport.ts` `showGhost` | drop works, no ghost (13 G1); the overlay path exists since DX.16b | small |
| **PG.13** | **Frame all / Frame selection** (keys `End` and `` ` ``, header button, menu) | `viewport.ts` `frameAll()` | camera has `frame()`, only called once after opening a map [V] | small |
| **PG.14** | **Named layout presets**: Save layout preset…, Layout presets, Delete layout preset, **Reset layout** | `app.ts` View menu, `layoutPresets()` | only 1/2/4-viewport layouts; no way back to the default layout [V] | small |
| **PG.15** | **Entity icons in Place** (isometric class box icon, lifted class colour) | `ui/placePanel.ts`, `ui/groupPreview.ts` | colour swatch only (08 T4.4 deviation) [V] | small-medium |
| **PG.16** | Entity angle handle (drag the tip of the direction arrow): confirm it works for every class with a direction (13 G2 says done) | `viewport.ts` `entityHandleMove` | verify | verify |
| **PG.17** | View cube / axis widget | not in the Shell (13 G5) | not built, needs an overlay (ask) | medium |

### PG.3 design — dragging coplanar faces together
- **Select coplanar** (right-click on a face + a key): adds every face whose plane equals the clicked face's (normal within 1e-4, offset within 1 mm) in the same entity, or in the whole map with `Shift`. Faces of several brushes may be selected together.
- **Drag**: one handle at the centre of the selected faces along their common normal; refuse the handle when normals differ. Moving it by *d* applies `tools::dragFace(brush, face, d)` to each selected face of each brush, as **one** live version per pointer move and one
  undo step; if a brush would become invalid the drag stops at the last valid distance for all and the status line names the brush. `Alt`+drag (resize in place), typed distance and grid snap work the same way.
- Tests: pure (two boxes side by side with a shared floor plane: both faces move; an invalid result is refused whole) + a window test.

### [S] items to read natively first
Tile-set editor options (drag pieces between rows; per piece *Exactly once per row*, *Left / Right end only*, *Middle only*; *Selected piece* inspector; right-click menu); texture-browser sky folder with sky badge tooltip, *Rescan*, sky / transparent badges
(`ui/contentBrowser.ts`, `ui/textureThumbs.ts`); outliner search rules (`class id targetname`, brush rows) and terrain-free collapse tooltips; where hide groups are saved (`game_profile.json`, `ui/hideMenu.ts`); *Replace file?* prompts on Import Quake map and
Save prefab as; viewports can float (ADS) — confirm; Level panel hints and reset buttons per numeric field.

### PG.T Port the Shell's tests as native tests (a regression net)
Of the Shell's 1027 test names 770 have no native test with the same words (most are Core behaviours under other names: a checklist, not a bug list). Port these behaviours as native tests, keep the Shell sentence as the test name, **in slices of one Shell test file each**:
- Origin gizmo (`originGizmo`): click the origin square edits the origin alone, arrows move only the origin and the brushes stay, `Esc` leaves origin editing but keeps the entity selected.
- Hide rules and the eye (`hideRules`, `outlinerEye`): a ray passes through a hidden trigger class; a cut wall whose subtractor is hidden is skipped; hiding drops the selection of what got hidden; the eye of a brush row is locked when its entity or a rule hides it; rules are a view setting (no undo step).
- Select inside / touching (`selectVolume`): touching uses the real shape, not the bounding box; "nothing matches" is reported.
- Auto `func_detail` (`instanceActions`): a mesh edit that makes a worldspawn brush concave moves it into a new `func_detail`, the selection follows each drag step and returns when convex again; *Make entity* origin = centre of all selected brushes' bounds; *Move to world* refuses when already there.
- Instances: rotate / scale of an instance writes angles / scale; grab moves only the origin; `modelscale_vec` written, merged, dropped at `1 1 1`; unique spawn names; rename refuses bad characters and says why.
- Texture keys (`surfaceInspector`): `Shift+arrows` shift U/V on **every face of a selected brush**, `Alt` 8x finer, `Ctrl+Shift` scale, `Shift+PgUp/PgDn` rotate, step fields change the step, invalid steps ignored; typing a texture and `Enter` applies at once; re-applying the same texture is **not** an undo step.
- Placement (`entityBox`): rests on a floor, hangs from a ceiling, sits against a wall; snap first then offset; `.ent` Quake box conversion.
- Prefab from selection (`prefabize`): refs between selected entities kept, outside targets dropped, selection becomes one instance at the pivot.
- Level panel (`levelSettings`): every key `levelSettingsOf` reads has a field (fails when Core learns a key the panel lacks); clamped values, whole numbers where needed.
- Sky (`sky`): the six faces' orientation, "skyboxes end in cube", sky behind the geometry only with Auto sky on and a skybox chosen (part of PG.2).
- Face drag (`faceDrag`): refuses to pass the opposite side, drags a corner shared by 3+ faces by re-intersecting planes, keeps the texture on the neighbours.
- Store (`store`): a drag is **one** history entry; an edit after undo drops the redo branch; a rejected update rolls back; pivot = origin for dynamic / point entities and bounds centre for structural brushes.
- Settings (`settings`): dirty / clean across undo and save, assets-relative path joining, the extension is added once and names that could leave the folder are refused.

---

## 5. Tools the owner's editors do not have but the "evolved" editor should (16 §6.4, found by searching native; confidence: "not found by grep")

- **Selection and visibility:** isolate / **hide unselected**; a **selection filter** (brushes / entities / faces only); **select by texture**; **select linked** (an entity and what it targets / what targets it); undo / redo of the selection alone; circle / lasso select; texture **find and replace** across the map and a "textures used / unused / missing" list.
- **Transform and construction:** transform orientation (world / local / face normal / view); temporary pivot and *Set origin to pivot*; 3D cursor; **array / clone with offset** and radial array; **mirror copy**; **paste in place** and at the cursor; align / distribute; vertex-to-vertex snapping when moving whole brushes (check `tools/brush_ops`); auto-UV box / cylindrical / spherical projection; hold-and-drag path selection; knife points inside a face.
- **Entities and logic:** drag handles for light radius / cone angle (NEXT_STEPS: "not done"); IES / light functions; copy / paste of keyvalues between entities; an entity **links / I/O panel** (what targets what, click to jump); map notes pinned in the level; **model and sound browsers** (audio preview).
- **Viewing:** link / sync viewports; a scale figure (player silhouette); pointer coordinates under the cursor; walk mode with collision and gravity; navmesh preview; x-ray of the selection; a screenshot action in the UI.
- **Files and checks:** revert to saved; backup on save; **autosave + recovery** (DX.9); **map problems checker** (DX.10: duplicate `targetname`, missing texture / model, unreachable entity, leaks); play from the camera position; export selection only / cordon.
- Listed as open in the old docs and built in neither editor: patch natural UV (patches do not exist), lightmap UV editing (PG.10), VRAM budget and texture residency, brush contents (triggers, water, clip) in the export, Scythe items "block tool with `Ctrl` = flip grid to camera, `Shift` = place on wall", blockout materials, select edge ring, convert selection between element types (check what `mesh.element` covers).

---

## 6. Open tasks of the developer-experience plan (`15_DEVELOPER_EXPERIENCE.md` §8)

Done already (do not redo): DX.1, 2, 6, 8a, 8b, 8c, 8d, 13, 14, 15a, 16a–d, 17, 18a, 19a, 19b.

| Task | Content | Notes |
|---|---|---|
| **DX.0** | Hands-on pass in the running editor: screenshots of each tool step, confirm every *(verify)* item of the plan, adjust the plan; also reproduce GB.2 and GB.3 | needs the owner's permission for a visible window |
| **DX.3** | Snap marker + live dimensions + clipper preview (line overlays only) | needed by BR.4 |
| **DX.4** | Hover highlight of the object under the pointer (outline pixels) | **needs the owner's yes** (renderer change); otherwise only a cursor badge + name in the tool line |
| **DX.5** | Toasts at the active viewport (with T14.8), undo / redo toasts, `whyDisabled` tooltips, pointer coordinates field | one piece of work with DX.15b |
| **DX.7** | `array` list editor in Details | lines round-trip |
| **DX.8e** | Remove the "level graph" concept: no Level graph button, no auto-open / autosave / publish special cases, migration offer for `scripts/levels/<map>` graphs (places one `logic_graph`) | **blocked on an engine question:** should the game stop auto-running `scripts/levels/<map>.g.rscript`? Also removes the cause of GB.2 (a) and part of GB.1 |
| **DX.9** | Autosave + recovery offer (interval 3 min and the settings folder proposed; beside the map is the other choice — owner's answer to Q6 still open) | written off the UI thread |
| **DX.10** | Map problems checker + status chip (`tools/map_check.*`, `ui/messages_panel.cpp`) | a test per rule |
| **DX.11** | `.ent` diagnostics (mismatched close tag warns) + `misc_model` tag fix | Core change |
| **DX.12** | Small items: Save button dirty dot; remember the graph window and asset picker sizes and last folders per game folder; Details tooltips show the `.ent` description and key name; Outliner shows the graph name for `logic_graph` and double-click opens it; **readable entity ids** (`func_door_sd21sf3` instead of `e_<8 hex>`: `tools::newId("e")` in `tools/edit_ops.cpp`, `tools/box_tool.h`; short lower-case base36 suffix unique in the map; decide whether duplicate / paste / prefab expansion also use the classname; **never rewrite existing ids**, graphs refer to them) | |
| **DX.15b** | No-silent-actions net: observable-state compare in the router, `whyDisabled` / `silentOk` / feedback kind in `ActionDef`, toasts for copy / paste / save / grid / snap / bookmarks; a registry-wide test | with DX.5 |
| **DX.18b** | Prefabs: Outliner children of instances, select-inside, gizmo on inner entities as overrides, prefab values as defaults in Details (`15` §5.3) | tests per §5.3 |
| **DX.18c** | Exposed prefab parameters: storage in the prefab file, *Expose in prefab…*, the instance's Details shows only exposed keys (`15` §5.3) | Core document format change; `15` Q12 |

---

## 7. Engine repo and content loose ends

- **Engine repo `F:\Git\SdlWasmEngine` — 5 uncommitted, uncompiled, untested edits** (the repo has other unrelated dirty files; do not touch them): `source/Engine/Entities/Brushes/MovebleBrush.hpp` (reads `targetLocation` as positionOffset and
  `rotationOffset` instead of angles; removed unused `offsetPointName`) and the `func_door` group of `source/Games/{ShooterGame,SimGame,SlasherGame,StealthAction}/GameData/entities.ent` (new keys, `rotationPointName` removed). **Compile the engine, run a game with a door, then commit
  in that repo.**
- **Maps in those games still turn their doors with `angles`**, which no longer swings after this change: `ShooterGame` / `StealthAction` `lvl2.map.json` (e16 105°, e17 −105°), `SlasherGame` `prefabs/doubleDoor.map.json` (110 / −110), `door_wood_green_prefab.map.json` in ShooterGame and StealthAction (110), `StealthAction` `testgraph.map.json` (two doors),
  the Slasher `demo_lit` door (no angles: the old default yaw 90 turn disappears), the `untitled.map.json` platform. Convert them with the editor's *Edit > Convert door angles* action (`entity.convert_door_angles`, one undo step) and save; the owner's map files are theirs, so ask before writing them.
- **`core/assets/maps/demo_lit.map.json`** door `e_902c5c0f` uses `rotationOffset "0 90 0"` with its origin on the hinge edge; **the swing direction was not verified** (may need `0 -90 0`). Check in the editor with the ghost preview.
- The ghost / progress scrub (DX.16b) and the door formula are unit-tested; nothing was run in the real engine.

---

## 8. Suggested order

1. **GB.1** (one-liner + test), **PG.1** (measure, then fix 1 + 2, then the rigid-move path), GB.2 / GB.3 after DX.0 reproduces them.
2. **BR.2** keymap + double-press toggles, **BR.1**, **BR.8**, **PG.13** Frame all / selection, **PG.2** skybox picker, **PG.7** pipette, **PG.14** layout presets / Reset layout, **PG.6** face layout section.
3. **BR.3 + BR.5**, **BR.4** (with DX.3), **PG.3** coplanar drag, **PG.4 / PG.5** texture properties, **PG.8**, **PG.15**.
4. **BR.6** UV mode (after the NRC check).
5. **PG.T** test-port slices (cheap, finds regressions) in parallel with the above.
6. **DX.15b + DX.5**, DX.10, DX.9, DX.12, DX.7, DX.11, DX.18b–c, then PG.9, PG.11, PG.12, PG.16, the [S] list, then §5 by group.
7. Last: DX.8e (after the engine answer), PG.10, PG.17, DX.4 (after the yes).

## 9. Questions still open for the owner

- **D3:** `1`..`9` as grid sizes outside mesh mode (proposal: yes; mesh keeps `1 2 3` for elements).
- **DX.8e:** may the game stop auto-running `scripts/levels/<map>.g.rscript`?
- **DX.4:** yes / no to the hover-outline renderer change. **PG.17** view cube and **PG.10** lightmap mode of the Fast Texture Tool need a renderer decision.
- **DX.9:** autosave interval and location.
- **GB.2:** the text of one false graph error. **GB.3 / DX.0:** permission to open a visible window for a reproduction.
- **Door maps:** may the contributor convert the game maps listed in §7 and write them?
