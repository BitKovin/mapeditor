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
native (strings checked); only the Core-bake performance settings differ: (CPU / GPU texels per step, atlas size, chunk size, passes, denoise): the RT viewport replaced the
chunked bake (12_RT_VIEWPORT.md). Terrain tool and panel: user decision (13 G3). Electron-only items: 13 G7. "Add viewport / max 10":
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
