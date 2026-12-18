# DX.16b — Ghost preview of the open pose, with a progress scrub (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.5 ("Ghost preview"). Part b of three (a is done: tools/offsets; c: prefab
flatten in core, `.ent` changes, angles conversion). Goal: when one entity whose class has a `positionOffset` / `rotationOffset`
key is selected, the viewports show a translucent copy of it at the pose the engine computes for progress `t` (1 = open), plus a
line from the origin to the moved origin; the Details panel has a *Preview* checkbox and a *Progress* slider for those entities.

## Facts about the current code

- native/src/tools/offsets.h (DX.16a): `offsetKind(type)` (Position / Rotation / None), `posePoint(v, pivot, T, RoffDeg, t)`,
  `poseRotation(RoffDeg, t)`. The pivot is the entity origin `core::Entity::origin`. `tools::parseVec3("x y z")` in
  tools/properties.h.
- Translucent triangles and depth-tested lines: `render::EntityOverlay { lines (two LineVertex a line), fills (three a triangle) }`
  (native/src/render/entity_overlay.h). `MainWindow::refreshOverlays()` (native/src/ui/main_window.cpp) builds it into a local
  `overlay`, appends `meshFaceFills()` (DX.19a), and passes it to the render thread. `refreshOutline()` calls `refreshOverlays()`; it
  runs after every document change and selection change.
- Brushes: `core::Brush { vertices, faces (loop = vertex indices) }`; an entity's brushes are in `doc->entities[i]->typed.brushes`
  (world coordinates at the rest pose). A point entity's box: `scene::pointBox(e, scene::classBoxes(defs))` and
  `scene::cornersOf(min, max)` + `scene::toWorld(box, corner)` (native/src/scene/point_box.h).
- Selection: `selection().items()` (`doc::SelRef` with `entityId`; brush selections carry `brushId` too — a brush of the entity also
  counts as that entity being selected). Definitions: `entityDefinitions()` → `core::EntityDefinitions::find(classname)` → `keys`
  with `key` and `type`.
- Selection colour of the outline: `packColor(1.0f, 0.62f, 0.12f)` (render/selection_outline.cpp:48).
- Details panel: native/src/ui/details_panel.{h,cpp}, `refreshNow()`, `editor(label)`; settings through `win_.settings()` or the
  QSettings the window uses for other toggles (find how e.g. "graph/snap" is stored).

## What to build

1. **Pure builder `native/src/ui/offset_ghost.{h,cpp}`** (namespace `native::ui`):
   ```cpp
   struct OffsetKeys { std::string position, rotation; };   // the key names of the class ("" = none)
   OffsetKeys offsetKeysOf(const core::EntClass* cls);       // the first key of each kind in .ent order
   struct Ghost { std::vector<render::LineVertex> lines, fills; };
   // The entity at progress t: every brush's edges (once per edge) and faces (triangle fans), each vertex through posePoint; a point
   // entity without brushes: the 12 edges and 12 triangles of its class box (pointBox corners) through posePoint. Plus one line from
   // the origin to posePoint(origin) (the move) when T is not zero. Empty when the class has neither key or both values are zero / unset.
   Ghost offsetGhost(const core::Entity& e, const core::EntClass* cls, const scene::BoxOf& boxOf, double t);
   ```
   Colours: edges `packColor(1.0f, 0.62f, 0.12f, 0.7f)`, fills `packColor(1.0f, 0.62f, 0.12f, 0.18f)`, the move line
   `packColor(1.0f, 0.85f, 0.35f, 0.9f)`. A missing / malformed key value counts as "0 0 0".
2. **MainWindow**: members `bool offsetPreview_ = true; double offsetProgress_ = 1.0;` with public `bool offsetPreview() const`,
   `void setOffsetPreview(bool)`, `double offsetProgress() const`, `void setOffsetProgress(double t)` (clamped to 0..1; both setters
   call `refreshOverlays()` when the value changed; the preview flag is stored in the settings as "view/offsetPreview" and read at
   start-up like other view toggles), and `Ghost offsetGhostNow() const` — empty unless preview is on and exactly one entity is the
   subject of the selection (all items name the same entityId, not inside a prefab instance) and that entity's class has an offset
   key; otherwise `offsetGhost(entity, cls, scene::classBoxes(entityDefinitions()), offsetProgress_)`. In `refreshOverlays()` append
   its lines to `overlay.lines` and its fills to `overlay.fills` (next to the mesh face fills).
3. **Details panel**: when the selected entity's class has an offset key (use `offsetKeysOf`), add below the class's typed rows a
   row "Preview" with a QCheckBox (objectName `offsetPreview`, checked = `offsetPreview()`, toggling calls `setOffsetPreview`) and a
   QSlider horizontal 0..100 (objectName `offsetProgress`, value = round(progress·100), moving it calls `setOffsetProgress(v / 100.0)`,
   tool tip "Progress of the move: 0 = closed, 100 = open (the engine's lerp and slerp)"). Moving the slider must not rebuild the
   Details panel (the slider would lose the drag) — the setters only refresh the overlays.
4. Add the new files to the ui module in native/CMakeLists.txt.

## Tests (doctest, offscreen `native_tests`)

New file `native/tests/test_ui_offset_ghost.cpp` (add to native_tests); names start with `offset ghost:`. Definitions parsed with
`core::parseEntityDefinitions` holding a brush class `mover_test` with `<positionOffset key="targetLocation">` and
`<rotationOffset key="rotationOffset">` keys and a point class without them.
- `offsetKeysOf`: the two key names; a class without them gives empty names.
- A brush entity with one box brush (`core::Brush::makeBox`), origin at the box's left edge, targetLocation "0 0 2", rotationOffset
  "0 90 0": `offsetGhost(..., 1)` has 12 edges (24 line vertices) + the move line (2) and 12 triangles (36 fill vertices); every
  ghost edge vertex equals `posePoint(v, origin, T, Roff, 1)` of a brush vertex; at t = 0 with T = 0 (only the turn) the ghost vertices
  equal the rest vertices; both keys zero → empty ghost.
- A point entity of the class: the ghost has the 12 box edges at `posePoint(corner)`.
- MainWindow (offscreen, definitions loaded through a temporary game folder `entities.ent` like tests/test_ui_choice_key.cpp does):
  selecting the mover gives a non-empty `offsetGhostNow()`; `setOffsetPreview(false)` empties it; selecting nothing empties it;
  `setOffsetProgress(0.5)` changes the ghost vertices (they differ from t = 1); `setOffsetProgress(7)` clamps to 1.
- Details: with the mover selected and `details()->refreshNow()`, the `offsetPreview` checkbox and `offsetProgress` slider exist;
  setting the slider to 25 makes `offsetProgress()` 0.25 and the slider widget is still the same object afterwards (no rebuild).

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, `scene/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/third_party/**`, `native/src/app/**`, `native/src/graph/**`, `native/src/tools/offsets.*`.
- Keep the file style (a header comment naming what the file owns, the thread, and the spec; plain-sentence comments).
  Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change system settings, environment variables or the
  registry; do not touch G:\Qwen. Never run the compiler by hand; only build_native.bat. Do not create files outside native/.
- Build once you are done editing a group of files. If `native\build\mapeditor_native.exe` is locked, rename it to
  `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_offset_ghost.cpp,*test_tools_offsets.cpp,*test_tools_details.cpp,*test_ui_choice_key.cpp,*test_ui_mesh_display.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "offset ghost*" 5` → exit 0
