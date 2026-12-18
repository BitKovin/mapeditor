# DX.16d — Convert door angles to rotationOffset (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.5 ("Maps whose doors used `angles` as the turn get a one-time *Convert door angles
to rotationOffset* action, offered when such a map opens; one undo step"). The engine used the entity's angles as the door's turn; it
will read the new `rotationOffset` key instead (core/assets/entities.ent: func_door now has `<positionOffset key="targetLocation">` and
`<rotationOffset key="rotationOffset">`).

## Facts about the current code

- Entities: `doc->entities[i]->typed` is a `core::Entity { id, classname, origin, angles (Vec3, pitch yaw roll), keyvalues }`.
  Edits: `tools::setKeyvalue(base, id, key, value)` and `tools::setAngles(base, id, angles)` (native/src/tools/entity_edit.h) return
  `EditResult {version, select, error, label}`; chain by passing `r.version` as the next base; `MainWindow::applyEdit(result)` makes
  one undo step (see `MainWindow::renameGraph` in native/src/ui/main_window_graphs.cpp for a chained multi-entity edit).
- Definitions: `entityDefinitions()` → `find(classname)` → `keys` (`EntKey { key, type }`); `tools::offsetKind(type)`
  (native/src/tools/offsets.h) says Position / Rotation / None.
- Actions are registered in native/src/ui/app_actions.cpp (e.g. `entity.add_at`, ~line 490: `ActionDef d; d.id; d.label;
  d.category; d.description; d.menu; d.enabled; d.run; add(r, std::move(d));`). tests/test_keymap_edit.cpp:439 holds the list of
  actions that may have no key binding — add the new id there (that one-line edit of that file is allowed).
- Opening a map: `MainWindow::finishOpen` (native/src/ui/main_window_document.cpp:252) calls `setDocument(result.version, true)` and
  shows "Loaded ..." in the status bar for 10 s.

## What to build

1. **Pure model `native/src/tools/door_angles.{h,cpp}`** (namespace `native::tools`):
   ```cpp
   // The entities whose class has a rotationOffset key, whose angles are not all zero and whose rotationOffset key is unset or "0 0 0":
   // their angles were the engine's turn. Ids in document order.
   std::vector<std::string> doorsWithAngleTurns(const doc::DocumentVersion& doc, const core::EntityDefinitions* defs);
   // One edit for all of them: rotationOffset := the angles ("pitch yaw roll", formatNumber style), angles := 0 0 0. Label
   // "Convert door angles". `ok()` false when there is nothing to convert.
   EditResult convertDoorAngles(const BasePtr& base, const core::EntityDefinitions* defs);
   ```
   The rotationOffset key used is the first key of the class whose `offsetKind` is Rotation.
2. **Action** `entity.convert_door_angles` (app_actions.cpp): label "Convert door angles to rotationOffset", category "Edit", menu
   "&Edit", description "Moves the angles of doors (classes with a rotationOffset key) into rotationOffset, which the engine reads as
   the turn, and zeroes the angles; one undo step.", enabled when `doorsWithAngleTurns` is not empty; run: `applyEdit` of
   `convertDoorAngles` and a status message "Converted N door(s)".
3. **Offer on open**: at the end of `finishOpen`, if `doorsWithAngleTurns` is not empty, append to the "Loaded ..." status text
   "  ·  N door(s) use angles as their turn: Edit ▸ Convert door angles to rotationOffset" (no dialog, nothing changes by itself).
4. Add the new .cpp to the tools module in native/CMakeLists.txt.

## Tests (doctest, offscreen `native_tests`)

New file `native/tests/test_tools_door_angles.cpp` (add to native_tests); names start with `door angles:`. Definitions from
`core::parseEntityDefinitions` with a brush class `door_test` having `<rotationOffset key="rotationOffset">` and a class without it.
- A door with angles (0, 90, 0) and no rotationOffset is listed; one with rotationOffset "0 45 0" is not; one with zero angles is not;
  an entity of the other class with angles is not.
- `convertDoorAngles` sets rotationOffset "0 90 0" and angles (0, 0, 0) on the listed door only; a second call is not ok (nothing left).
- MainWindow (offscreen, definitions through a temporary game folder like tests/test_ui_choice_key.cpp): the action is enabled with
  such a door, `runAction("entity.convert_door_angles")` converts it, one `undo()` restores the angles and removes the key, and the
  action is disabled when nothing is left to convert.

Do not edit or delete existing test cases (the one-line allow-list addition in tests/test_keymap_edit.cpp is the exception).

## Constraints

- Do not touch `render/`, `scene/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/third_party/**`, `native/src/app/**`, `native/src/graph/**`, `native/src/tools/offsets.*`.
- Keep the file style. Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change system settings,
  environment variables or the registry; do not touch G:\Qwen. Never run the compiler by hand; only build_native.bat. Do not create
  files outside native/.
- If `native\build\mapeditor_native.exe` is locked, rename it to `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_tools_door_angles.cpp,*test_keymap_edit.cpp,*test_actions.cpp,*test_tools_offsets.cpp,*test_ent_func_door.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "door angles*" 3` → exit 0
