# 16 — Gaps against the web editor (the Shell), and live-drag lag

Written 2026-12-19 after the user said the native editor "still misses a lot of QOL features from the web based editor", gave two
examples (choosing a cubemap skybox from files; selecting several faces that share a plane and dragging them together) and reported
that **dragging huge brushes lags: only the outline moves and the brush appears at the new place after the move ends**.

`13_CUTOVER_CHECKLIST.md` compares at the level of REQUIREMENTS sections and says "done" for whole features. This file compares
**controls and behaviours**: every panel, dialog, menu and key handler of `shell/src/ui/*.ts`, `shell/src/app.ts` and
`shell/src/state/*.ts` was read, and its user-visible strings were diffed against `native/src` (a script, then by hand). What a gap
needs is in the Shell source named in each row, so a port is a read-and-copy job like the earlier ports.

**Confidence tags.** **[V]** verified in both code bases (read the Shell file and the native file or grep result). **[S]** seen in the
Shell, and a search of native found nothing, but I did not read the whole native counterpart (could be reworded). **[N]** not in the
Shell either: a new feature the user asked for.

Not covered: pixel-level look, real-pointer feel, the Terrain panel (not ported by the user's decision), the Core-bake performance
page of the Shell settings (the RT viewport replaced it), Electron-only items (see 13 G7). Nothing here was tried in the running
editor.

## 1. What the user reported

| ID | Item | Tag | Size | Notes |
|---|---|---|---|---|
| **PG.1** | **Huge brushes drag as an outline only; the brush jumps after the move.** Violates "everything real time" | — | medium | See §2: root cause (very likely) and fix options. Measure first. |
| **PG.2** | **Skybox from files.** The Level panel's *Skybox* is a plain text field | [V] | small | Shell: `Choose...` opens `pickTexture(env, 'Skybox of the level', …, isCubemapPath)`, a texture picker with thumbnails limited to `env/*_cube`; turning Auto sky on without a skybox picks the first one in `env/` in the same undo step (`levelSettingsPanel.ts` `setAutoSky`). Native: `ui/level_settings_panel.cpp` has the text field, the "Not a skybox" warning, and no button. Reuse the asset picker (DX.1) or the texture browser as a modal picker. Also: the `light_sky` entity's skybox key and any `texture` key could use the same picker. |
| **PG.3** | **Select several faces and drag them together when they share a plane** | [N] | medium | The Shell cannot do it either (`faceGizmo()` in `ui/viewport.ts` returns null for more than one selected item; `faceDrag.ts` moves one face). Native has the same single-face drag (`ui/main_window_facedrag.cpp`). Design in §3. |

## 2. PG.1 — why a huge brush only shows its outline while dragging

What the code does (read, not measured):

- Every pointer move of G / R / S or the gizmo builds a new `DocumentVersion` and commits it into one open history interaction
  (`ui/main_window_transform.cpp`, header comment: "the scene follows every move"). The selection outline and gizmo are drawn from the
  new version at once; that is the "outline moves" part.
- The **scene** (the brush's triangles) comes from `scene::SceneBuilder` (`scene/builder.h`): one job per affected brush (mesh,
  carving by overlapping subtractive brushes, derived fragments, relief). It publishes a snapshot when all jobs finished, "or earlier
  (every 8 ms while jobs finish)", and **"a submit while jobs run cancels them (they stop at their next step), waits for the last one
  and then starts the next build from the merged changes"**.
- A drag submits on every pointer move (60+ per second). A small brush's job takes a few ms and publishes in between; a **huge brush
  (large, many faces, overlapping many other brushes so carving is expensive) has one job that takes longer than the time between two
  moves, so it is cancelled by the next move, again and again, and never finishes**. The geometry therefore stays at the old place until
  the pointer pauses or the drag ends: exactly the report.
- Earlier gates passed on small brushes (T8.3 `brush_move`, lvl2 `e0_b6`: first frame 8-27 ms after the last edit), so this case was
  never measured.

**Measure first** (an hour of work): in `native_tests` bench scenario `brush_move` use the biggest brush of lvl2 (or a 200 m box
overlapping a hundred brushes); read `SceneBuilder::stats()` (`builds`, `jobs`, `abandoned`) over a 3 s synthetic drag. Expect
`abandoned` close to `builds` and `jobs` near zero if the hypothesis is right. Also time one job of that brush alone.

Fix options, cheapest first (they combine):

1. **Never starve**: do not cancel a job that has already run longer than ~one frame; let it finish, publish, then build from the
   merged changes (latest wins, at most one build in flight). The update rate becomes 1 / job time instead of 0. Local to `SceneBuilder`.
2. **Cheap geometry while dragging**: during a live transform build the moved brushes without carving and without relief (the Shell's
   own fallback: "showing the authored brushes"), and run the full build once at confirm / on a pause. A flag on `submit`.
3. **Rigid-move fast path (the real fix for G / R / S)**: while a Move / Rotate / Scale session is live, do not rebuild geometry; give
   the moved objects a per-object transform (the TLAS already has per-instance transforms for the RT view; the raster path needs a
   per-object matrix in `GpuScene`) and rebuild at confirm. Caveats: carving of neighbours and UV lock change while moving, so neighbours
   update when the drag ends (or per pause); lighting is the RT view's business and follows the transform.
4. Mesh-mode and face drags change the shape, so only 1 and 2 apply to them.

Acceptance: dragging the biggest brush of lvl2 with the mouse (a recorded move script) shows the brush at the pointer on every frame
(first frame after each move within one display frame) with 4 viewports; no jump at the end; one undo step.

## 3. PG.3 — design for dragging coplanar faces together

- **Select**: Shift+click adds faces (exists); new **Select coplanar** (right-click on a face, and a key): adds every face whose plane
  equals the clicked face's plane (normal within 1e-4, offset within 1 mm) in the same entity, or in the whole map with Shift. Faces of
  different brushes may be in one selection (the Shell already allows faces from several brushes; `selectedList`).
- **Drag**: one handle at the centre of the selected faces along their common normal; refuse the handle when the normals differ.
  Moving the handle by *d* applies `tools::dragFace(brush, face, d)` to each selected face of each brush (the same function the
  single-face drag uses), as **one** live document version per pointer move and one undo step. If a brush would become invalid, the
  drag stops at the last valid distance for all (as the single drag does) and the status line names the brush.
- Alt+drag (resize in place) works the same way for the group. Typed distance (as in modal tools) and grid snap apply.
- Tests: pure (two boxes side by side with a shared floor plane; both faces move; an invalid result is refused whole) and a window test.

## 4. Gaps found by the comparison

### 4.1 Confirmed [V]

| ID | Gap | Shell | Native now | Size |
|---|---|---|---|---|
| **PG.4** | **Texture properties: wall preview** (the main way to see what repeat / mirror / anchor / alternate / hotspot do): a picture of a wall of a chosen size built from the same UVs as the viewports, **drag its blue grips to resize the wall**, *Wall (m)* and *Scale x* fields, *Show cuts (invisible vertices)*, *Heat map* with legend (`HEAT_RANGE`, `heatColor`), a warning when a wall needs too many pieces | `ui/texturePropsWindow.ts` (preview canvas, `redraw`, "Wall preview" section) | only the hotspot canvas, an info line ("W x H px, w x h m at ppm") | medium |
| **PG.5** | **Texture properties: smaller controls**: *Tint* of a translucent texture (0 white light … 1 glass colour; opacity row is there, tint is not), alternate texture **Phase (repeats)** by dragging the continuation in the preview and *Use browser selection* for the alternate texture, Keep fixed / anchor picked on the picture | same file, `unit('Tint', …)`, `Phase (repeats)`, `Use browser selection` | Alternate / Anchor / Offset / Fill / Opacity / Cutoff as form fields only | small |
| **PG.6** | **Texture group layout of a face** in the Surface panel: the group's own parameters (bool / choice / number), *Seed* with **Re-roll**, **Rotate** 0/90/180/270 and **flip**, **Edit group...**, **Clear layout**, "group not loaded" warning, "n of m faces" | `ui/layoutSection.ts` (+ `selectedLayout`, `setFaceLayout`, `rerollLayoutSeed`, `clearFaceLayout` in `state/actions.ts`) | the tools exist (`tools/texturing/face_edit.h`: `editLayout`, `clearLayout`, `layoutGroupOf`), **no UI uses them** | small-medium |
| **PG.7** | **Reference pipette**: the ⌖ button next to a target / killtarget row: click an entity in the viewport to set the reference (Esc cancels) | `ui/panels.ts` `refRow`, `store.setPipette`, `pipetteClick` | list only. 08 T4.4 lists it as a deviation, and 13 says "list + pipette: done", which is wrong | small |
| **PG.8** | **Surface panel details**: texture thumbnail with "n faces" and the face's px/m next to the authored value; *Fit* with its two repeat counts (Width / Height / Fit N x M); a *Step* field per row for the spinner increments (saved); the key hint line (Shift+arrows shift, Ctrl+Shift+arrows scale, Shift+PgUp/PgDn rotate, Alt = 8x finer) | `ui/texturePanel.ts` | the main fields, Match Grid, Justify, Project, Repetition, density; no thumbnail, no fit counts, no steps | small |
| **PG.9** | **Relief editor view**: four camera presets (front, along the surface to see the depth profile, down onto the top edge, oblique) and *Fit the tile (F)* | `ui/reliefEditor.ts` | orbit camera (RMB), no presets, no fit | small |
| **PG.10** | **Fast Texture Tool: lightmap mode** (the selected faces' place on the lightmap page, their density, the page index) | `ui/fastTextureTool.ts` | known as T11.3h; needs the bake / RT integration, ask first | medium |
| **PG.11** | **Texture drag-and-drop**: drag a texture tile from the browser onto a face / brush / the viewport to apply it (the Shell also applies on click) | `ui/contentBrowser.ts`, `ui/dragTypes.ts`, `viewport.ts` drop | click only (noted as a deviation in T11.11j) | small-medium |
| **PG.12** | **Drag from Place with the ghost** (half-transparent preview at the landing spot) | `viewport.ts` `showGhost` | the drop works, no ghost (13 G1; the renderer item was approved for the offset ghost, DX.16b, so the overlay path exists now) | small |

### 4.2 Seen in the Shell, not found in native [S] — check by reading the native side before building

- **Tile set editor**: pieces dragged to another row; *Exactly once per row*, *Left / Right end only*, *Middle only* per-piece options;
  *Selected piece* inspector; context menu ("Right-click for more"). Native has lanes, weights ("often / sometimes"), wide / tall,
  *Re-roll*, avoid-repeat, but the strings for these options are absent. `ui/tileSetEditor.ts`.
- **Texture browser**: sky folder entry with its badge tooltip ("Skybox: drawn by direction..."), the *Rescan* tooltip behaviour,
  thumbnail badges for sky / transparent textures. `ui/contentBrowser.ts`, `ui/textureThumbs.ts`.
- **Outliner**: search matches `class id targetname` and brush rows `+ brush / − brush id`; Shell shows a terrain row and the
  *Collapse brushes* twisty tooltips; native has search, fold, eye. Compare matching rules.
- **Hide groups saved into `game_profile.json`** ("Hide groups not saved to game_profile.json" message): check where native keeps hide
  groups. `app.ts` ~588, `ui/hideMenu.ts`.
- **File dialog inside the app** (`ui/fileDialog.ts`: breadcrumb, new-folder-free list, "Replace file?" prompt) is replaced by the
  Qt dialogs; check *Replace file?* on Import Quake map and Save prefab as.
- **Per-viewport popout** (⧉ button, drag a tab out to another monitor): Qt ADS floating docks cover it; confirm viewports can float.
- **Level panel**: field hints and reset buttons for every numeric field; "stored as worldspawn keys" note (native has the fields).
- **Face repetition tooltips and the "Keys:" hint** in Surface (part of PG.8).

### 4.3 Replaced or decided, no work

Settings dialog: folders with browse buttons, Clear recent maps, export format, run-game arguments and the unsaved-changes prompt are all in
native (strings checked); only the Core-bake performance settings (CPU / GPU texels per step, atlas size, chunk size, passes, denoise) differ: the RT viewport
replaced the chunked bake (12_RT_VIEWPORT.md). Terrain tool and panel: user decision (13 G3). Electron-only items: 13 G7. "Add viewport / max 10":
the layout presets cover it. Everything in the viewport *View* menu (grid, selection size, entity origins, direction / link arrows,
light gizmos, face outlines, subtractive shapes, editor volumes, backface culling, lightvol samples, visibility, lightmap density,
texel heat) exists as per-viewport settings in native (`render/viewport_settings.h`). The right-click menu items are all present.
The Details panel (typed keys, references with several targets and *Share first name*, spawnflags, brush operation and carve,
Vertex lit, shape section, prefab instance overrides) is ported item for item.

### 4.4 Already in the DX plan (15), not repeated here

Asset picker, graph picker and window, right-click Add entity, graph snapping, feedback for every action, Alt face highlight,
offset keys, prefab rework, dropdown key, mesh display and operations panel.

## 5. Suggested order

1. **PG.1** measure, then options 1 + 2 (small, unblocks real-time feel), then option 3 for G / R / S.
2. **PG.2** skybox picker, **PG.7** pipette, **PG.6** face layout section (all small, all Shell ports).
3. **PG.3** coplanar multi-face drag (new feature, spec above).
4. **PG.4 / PG.5** texture properties wall preview and the missing fields (the largest Shell-only feature left).
5. **PG.8, PG.9, PG.11, PG.12** and the [S] list after reading the native side.
6. **PG.10** with the renderer decision.

Every item is a Shell-file port with a known source, so each fits the executor flow (spec in `native_rewrite/specs`, one Qwen job,
build + offscreen tests); PG.1's measurement and PG.3's design are mine.

## 6. Second pass (2026-12-19): the rule is "native has no feature the web editor had"

The user's rule: the native editor is the **evolution** of the web editor, so nothing the Shell can do may be missing. That makes
every item the earlier checklist called "replaced" or "decided" a thing to **re-confirm**, and it makes the Shell's *tests* a list of
behaviours to check. The second pass used: the Shell menus (`app.ts`), the whole key handler of `viewport.ts`, the action list of
`state/actions.ts` (every exported function), all Shell test names (1027) against the native tests, the old REQUIREMENTS / DESIGN /
NEXT_STEPS "open" lists, and the 13 checklist's G1-G9.

### 6.1 More Shell features missing in native [V]

| ID | Gap | Shell | Native now | Size |
|---|---|---|---|---|
| **PG.13** | **Frame all** and a header button; (the natural twin) **Frame selection**. Keys decided in 17 (D1): Frame all = `End`, Frame selection = `` ` `` (NRC's), because `F` is NRC's drag-faces key and `Tab` stays the mesh toggle. The web editor's key was `F` | `viewport.ts` `frameAll()`, header button, menu *View > Frame all [F]*, the camera's `frame(min,max)` | the camera has `frame()` but only `main_window_document.cpp:643` calls it, once, after opening a map. No action, key or button. Very noticeable in a big map | small |
| **PG.14** | **Named layout presets**: *Save layout preset...*, *Layout presets* list, *Delete layout preset*, **Reset layout** | `app.ts` menu *View*, `layoutPresets()` | the dock state is restored at start (ADS) and 1/2/4-viewport arrangements exist (`view.layout`), but no named presets, no delete and **no way back to the default layout** after a panel was lost | small |
| **PG.15** | **Entity icons in Place**: the isometric class box per entity class (lifted class colour), so the list is a picture, not text | `placePanel.ts`, `groupPreview.ts`, the "icon box" maths in `entityBox` tests | colour swatch and box size (08 T4.4 deviation, never closed) | small-medium |
| **PG.16** | **Entity angle handle**: drag the tip of the direction arrow in the viewport to set `angles` | `viewport.ts` `entityHandleMove`, the `angle` drag kind | 13 lists G2 as done (T13.2); confirm it works for every entity class with a direction and that the handle shows while hovering | verify |
| **PG.17** | **View cube / axis widget** | not in the Shell (13 G5 is a native plan item) | not built, needs an overlay (ask) | medium |

### 6.2 Decided earlier, to re-confirm now that the rule is "no feature missing"

| Item | Earlier decision | What to ask |
|---|---|---|
| **Terrain tool and panel** | 13 G3: not ported | **Final: dropped (user, 2026-12-19), the only feature allowed to be missing.** The data model (`tools/terrain`) and the stash can stay or go |
| Ghost while dragging from Place (PG.12) | waits for an overlay pass | approve (DX.16b already added the overlay path) |
| Core-bake performance settings | replaced by the RT viewport | fine unless the Lit export bake needs the same controls |
| Single instance of the editor | not implemented (G7) | optional |

### 6.3 Shell behaviours the native tests do not mention (a test-port pass, "PG.T")

Of 1027 Shell test names, 770 have no native test with the same words. Most of those are Core / model behaviours covered by the
Core C++ tests under different names, so this is a **list to check, not a list of bugs**. The ones that describe editor behaviour
and deserve a native test (or a look) because a regression would be felt:

- **Origin gizmo** (`originGizmo`): click the origin square to edit the origin alone, arrows then move only the origin (brushes stay), Esc leaves origin editing but keeps the entity selected (native has `transform.leave_origin`; the other four rules unverified).
- **Hide rules and the eye** (`hideRules`, `outlinerEye`): a ray goes through a hidden trigger class to what is behind it; a cut wall whose subtractor is hidden is skipped; the selection drops what got hidden; the eye of a brush row is locked when its entity is hidden or a rule hides it; rules are a view setting (no undo step).
- **Select inside / touching** (`selectVolume`): touching uses the real shape, not the bounding box; reports "nothing matches".
- **Auto func_detail** (`instanceActions`): a mesh edit that makes a worldspawn brush concave moves it into a new `func_detail`, the selection follows at every drag step and returns when convex again; "Make entity" origin = centre of the bounds of all selected brushes; "Move to world" refuses when already there.
- **Instances** (`instanceActions`): rotate / scale of an instance writes angles / scale; grab moves only the origin; `modelscale_vec` is written, merged and dropped at `1 1 1`; spawn names are unique; rename refuses bad characters and says why.
- **Texture keys** (`surfaceInspector`, `instanceActions`): Shift+arrows shift U/V on **every face of a selected brush**, Alt is 8x finer, Ctrl+Shift scales, Shift+PgUp/PgDn rotates, step fields change the step, invalid steps are ignored; typing a texture name and Enter applies at once; re-applying the same texture is **not** an undo step.
- **Placement** (`entityBox`): entities rest on a floor, hang from a ceiling, sit against a wall; snap first, then offset, so the box still touches; Quake box conversion for `.ent` classes.
- **Prefab from selection** (`prefabize`): refs between selected entities are kept, targets outside are dropped, the selection becomes one instance at the pivot.
- **Level panel** (`levelSettings`): every key `levelSettingsOf` reads has a field (a test that fails when Core learns a key the panel lacks); values clamped, whole numbers where needed.
- **Sky** (`sky`): face orientation of the six faces, "names: skyboxes end in cube" (the engine loads `env/<last part>`), the sky behind the geometry only with Auto sky and a skybox chosen. Part of PG.2.
- **Face drag** (`faceDrag`): refuses to pass the opposite side, drags a corner shared by 3+ faces by re-intersecting planes, keeps the texture where it was on the neighbours.
- **Store** (`store`): a drag is **one** history entry; an edit after undo drops the redo branch; a rejected update rolls back; pivot = origin for dynamic / point entities and bounds centre for structural brushes.
- **Settings** (`settings`): dirty / clean tracking across undo and save, assets-relative path joining, "adds the extension once and refuses names that could leave the folder".

Method: for each bullet write a native test next to the existing one (the executor flow does this per item), keep the Shell sentence as
the test name so the next audit is a plain diff.

### 6.4 Not in the Shell either, but the evolved editor should have them (found by searching native; **[N]**, confidence = "not found by grep")

Grouped by how much the user is likely to feel them. Items already planned elsewhere carry their id.

**Selection and visibility**
- Isolate / **Hide unselected** (the Shell hides only the selection), a **selection filter** (brushes only / entities only / faces only), **Select by texture** ("everything with this texture"), **Select linked** (entity and everything it targets, and what targets it), undo / redo of the **selection** alone, circle / lasso select (13 G6).
- Texture **Find and replace** across the map (and the "textures used / unused / missing" list: `texgroup_editor` has a per-group list only).

**Transform and construction**
- **Transform orientation** (world / local / face normal / view) for the gizmo and G / R / S; **temporary pivot** and *Set origin to pivot* (Scythe items in REQUIREMENTS §3); a **3D cursor** as a pivot and placement point.
- **Array / clone with offset** and radial array (REQUIREMENTS §7 "Spin, array": later), **mirror copy** (mirror the selection and keep both), **paste in place** (same coordinates) and paste at the cursor, **align / distribute** objects, vertex-to-vertex snapping while moving whole brushes (native snaps to the grid and to other brushes' faces only where `brush_ops` says so: check).
- Auto-UV for a whole brush: **box / cylindrical / spherical projection** (DESIGN §9), hold-and-drag path selection and knife points inside a face (REQUIREMENTS §7 "not built").

**Entities and logic**
- **Light handles**: drag the radius / cone angle in the viewport (NEXT_STEPS: "not done"); IES / light functions.
- Copy / paste of **keyvalues** between entities, an entity **I/O or links panel** (what targets what, with click to jump), **map notes** (comments pinned in the level).
- **Model and sound browsers** (DESIGN §8: model / sound / prefab tabs; native has Prefabs and Entities only), audio preview.

**Viewing**
- **Link / sync viewports** (camera follows another), **scale figure** (player silhouette), pointer **coordinates** under the cursor, a **walk mode** with collision and gravity, navmesh preview, an x-ray view of the selection, a screenshot action (the `--screenshot` flag exists only on the command line).

**Files and checks**
- **Revert to saved**, **autosave and recovery** (DX.9), the **problem checker** (DX.10: duplicate `targetname`, missing texture, missing model, unreachable entity, leaks), **play from the camera position**, **export selection only / cordon** (compile a region), backup file on save.

### 6.5 Things the old docs list as open and neither editor has

Patch natural UV (waits for patches), lightmap UV editing (PG.10), classic IBSP (13 G8), VRAM budget and texture residency,
brush contents (triggers, water, clip) in the export, the Scythe wish-list items "block tool with Ctrl = flip grid to camera" and
"Shift = place on wall" (confirm they exist in the box tool), "blockout materials", "Select edge ring", "convert selection between
element types" (confirm: mesh grow / shrink and `mesh.element` exist).

### 6.6 Updated priority (replaces §5 where they differ)

1. PG.1 (drag lag), PG.13 (Frame all / selection), PG.2 (skybox picker), PG.7 (pipette), PG.14 (layout presets and Reset layout), PG.6 (face layout).
2. PG.3 coplanar multi-face drag, PG.4 / PG.5 texture properties wall preview, PG.8 Surface panel details, PG.15 Place icons.
3. **PG.T** test-port pass in slices of one Shell test file each (cheap with the executor, finds real regressions).
4. PG.9, PG.11, PG.12, PG.16, the [S] list of §4.2.
5. §6.4 in the order of the groups (selection and visibility first, files and checks next: DX.9 and DX.10 are already specified).
6. Decide with the user: the ghost (terrain is dropped). Brush, selection and UV requirements are in `17_BRUSH_MODELING_REQUIREMENTS.md` (BR.1-BR.6), from the user's message of 2026-12-19; BR.1 and BR.2 rank with group 1.

## 7. Bugs reported in the graph window (DX.8c), 2026-12-19

Reported by the user: (1) the graph editor shows errors that do not exist, (2) moving it from a tab to a window breaks the 3D viewport,
(3) the title always shows `*` as if the graph were modified and unsaved. Found by reading the code, **not reproduced** (a window run needs
the visible-window permission, DX.0). Fixes are small and wait for a yes.

| ID | Bug | Cause | Fix |
|---|---|---|---|
| **GB.1** | The title keeps `*` (and the status line keeps "unsaved") although the graph is saved | **Verified in code.** `GraphPanel::changed()` is emitted only when something becomes dirty (`markDirty`, `nodePositionUpdated`). `saveFile`, `openFile` and `newGraph` set `dirty_ = false` **without emitting it**, so `updateGraphTitle` (connected only to `changed`) never sees the clean state. The level graph autosaves 800 ms after every edit (`autosaveTimer_`), so it is clean on disk and `*` stays until the next edit, which then shows `*` again. The 5 window tests of DX.8c check the title after an edit, never after a save | emit `changed()` (or a new `dirtyChanged(bool)`) from `setClean()`, one helper used by the three places; test: edit, wait for the autosave, title has no `*`; open a graph, no `*`; Save, no `*` |
| **GB.2** | Errors that do not exist | **Not found by reading; candidates.** (a) `syncEntities()` adds the fault "this entity no longer exists in the level" for every `entity.ref` / `event.entity` node whose `id` `document_->findEntity` does not know, and runs on every `documentEdited`: a level graph loaded from `scripts/levels/<map>.rgraph.json` keeps ids of an older save of the map (ids are regenerated, an entity was renamed), or the graph belongs to another map than the open one. (b) `regenerateNow()` runs before the script API file is loaded (`apiTimer_` only refreshes while `isVisible()` and every 2 s), so nodes of the game API read as unknown right after the window is shown or re-shown. (c) the `faults_` / `entityFaults_` lists are kept across `openFile` and are only recomputed by the next `documentEdited`, so the faults of the previous graph show on the new one. **I need the text of one false error** (the list shows `error: <node>: <message>`) to say which | after seeing the message: recompute the faults on open, load the API before the first generate, and show where the id came from; a test with a level graph whose entity ids exist in the map shows no error |
| **GB.3** | Moving the graph from the tab to a window breaks the 3D viewport | **Not found by reading; candidates.** The viewports are `QWindow`s inside `QWidget::createWindowContainer` (`ui/main_window.cpp:393`), i.e. native child windows. `makeStandaloneWindow()` calls `setWindowFlag(Qt::WindowMinimizeButtonHint)` on the **floating container** and then `hide()` + `show()` twice, and sets `WS_EX_APPWINDOW` on a window that is owned by the main window; changing window flags **recreates the native handle**, and ADS (`CFloatingDockContainer`) is a child of the main window, so the main window's native children (the viewports) can be re-parented, hidden or resized to 0 x 0 in the same moment, and the render thread then loses or never recreates the swapchain (`OUT_OF_DATE` handling on a zero-size surface). Also in the same call chain: the dock leaves the tab area, the area it leaves relayouts, and the graph panel's own `showEvent` runs `openLevelGraph()` | reproduce with the visible-window permission and `read_page`-style logs of the viewport's `resize` / surface events; a likely fix is to set the flags once when the floating container is created (before it is first shown) instead of hiding and showing it later, and to create the floating window as a top-level without an owner (`Qt::Window`, no parent); keep an offscreen test of "viewport size and `visible` unchanged after `setFloating()`" |

**DX.8e (remove the "level graph" concept)** also removes the cause of GB.2 (a) and part of GB.1 (autosave to the level graph file): the
panel would then show one graph, saved only on Save, and `*` would mean what it says. That task still waits for the engine question
(does the game keep running `scripts/levels/<map>.g.rscript` by itself).
