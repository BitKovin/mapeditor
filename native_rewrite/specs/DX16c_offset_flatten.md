# DX.16c — Prefab flatten / export transforms the offset keys (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.5 ("Keeping the values right when the entity or its prefab is transformed").
Part c of DX.16 (a: tools/offsets + editor transforms, b: ghost — both done). Goal: a door inside a turned, mirrored or scaled prefab
instance gets the right `positionOffset` / `rotationOffset` values when the instance is expanded, flattened or exported, by the same
rule the editor uses (native/src/tools/offsets.cpp `mapEntityOffsets`).

## Facts about the current code

- core/src/prefab.cpp: `walkAll(root, loader, maxDepth, rootPath)` (static) builds every resolved entity; the per-entity part (lines
  ~120-170) applies the instance overrides, then "transform into root space": `e.origin = xf.apply(e.origin)`, angles through
  `xf.rot`, brush vertices through `xf.apply`, mirrored loops reversed (`xf.lin.det() < 0`), decal sizes and `modelscale_vec` for
  scales. `xf.lin` is the linear part (Mat3, rotation × scale), `xf.scale` the per-axis scale. Both `resolvePrefabs(root, loader, opts,
  rootPath)` (`ResolveOptions { int maxDepth; }`) and `flattenForCompile(root, loader, opts, rootPath)` (`FlattenOptions { maxDepth,
  nameKey }`) call `walkAll` (core/include/core/prefab.h:31 and :60). Overrides are applied before the transform, so an override is
  in the instance's frame and gets transformed too — keep that.
- `core::EntityDefinitions` (core/include/core/entdef.h:58, a struct) → `find(classname)` → `const EntClass*` → `keys` (`EntKey { key,
  type, ... }`, type = the XML element name as written, e.g. `positionOffset`).
- The rule (same as native/src/tools/offsets.cpp, DX.16a): for the linear part m:
  `T' = m·T`; for Roff: `Q = rotationFromAngles(Roff)` → axis a, angle θ ∈ [0, π]; `a' = normalize(m·a)`, `θ' = (det m < 0 ? −θ : θ)`;
  `Roff' = anglesFromRotation(rotation about a' by θ')`. When m is a positive uniform scale (identity included) the Roff text is left
  as it is (no "0 270 0" → "0 -90 0" rewrite); when m is the identity nothing is touched. Keys of the four spellings
  `positionOffset` / `positionoffset` / `rotationOffset` / `rotationoffset`; a key that is unset or not three numbers is left as it
  is. Core's own `rotationFromAngles` / `anglesFromRotation` / `Mat3` (used right there in prefab.cpp) must give the same convention
  as `scene::rotationFromAngles` (Ry(yaw)·Rx(pitch)·Rz(roll)) — check; if they differ, say so in your summary and use Core's
  (the angles key already goes through Core's).
- Callers to pass definitions: core/src/bsp_export.cpp:84 (`flattenForCompile`) and :87 (`resolvePrefabs`) — `scene.entityDefinitions()`
  is available there; core/src/scene.cpp:163 and :266 (`defs_`); native/src/doc/prefabs.cpp:246 in `PrefabResolver::resolveOne`
  (`core::ResolveOptions opts`).
- native/src/doc/prefabs.h `PrefabResolver` (cache keyed by instance node; `expand(version)`); `MainWindow::loadEntityDefinitions()`
  loads `entityDefs_` (a `std::shared_ptr<const core::EntityDefinitions>` or similar — check) and the window owns `prefabResolver_`.

## What to build

1. **core/include/core/prefab.h**: `ResolveOptions` and `FlattenOptions` each get `const EntityDefinitions* definitions = nullptr;`
   (forward-declare `struct EntityDefinitions;` in the header or include core/entdef.h). Document it in one comment line: "the classes
   whose positionOffset / rotationOffset keys are transformed with the instance (null: they are copied as they are)".
2. **core/src/prefab.cpp**: `walkAll` takes the definitions pointer (both callers pass `opts.definitions`); in the "transform into
   root space" block, after the angles, apply the rule above to every offset key of the entity's class (static helpers in the
   anonymous namespace of prefab.cpp: axis-angle of a Mat3 incl. the near-π case, Rodrigues, the two map functions). Format the numbers
   with the same `fmt` / `fmtVec` helpers the block already uses.
3. **Callers**: bsp_export.cpp passes `&scene.entityDefinitions()` in both option structs; scene.cpp passes `&defs_` at both calls.
4. **native PrefabResolver**: `void setDefinitions(std::shared_ptr<const core::EntityDefinitions> defs);` (stored under the mutex; it
   clears the cache so every instance resolves again) and `resolveOne` sets `opts.definitions = defs_.get()`. MainWindow calls it
   from `loadEntityDefinitions()` with the loaded definitions (adapt to how `entityDefs_` is held; if it is not a shared_ptr, hold a
   shared copy) and then `updatePrefabs()`.

## Tests

- Core: add test cases to a NEW file `core/tests/test_prefab_offsets.cpp` and add it to the core test target in core/CMakeLists.txt
  **only if** that target lists test files explicitly; it is fine instead to put these cases in `native/tests/test_doc_prefab_offsets.cpp`
  (add to native_tests in native/CMakeLists.txt) — native_tests links core. Names start with `prefab offsets:`.
  Build a prefab `Document` in memory (an in-memory `DocumentLoader` map as core/tests/test_prefab.cpp does) with one point entity of
  a class `mover_test` (`core::parseEntityDefinitions` with `<positionOffset key="targetLocation">` and `<rotationOffset
  key="rotationOffset">`), targetLocation "0 2 0", rotationOffset "0 90 0", and a root document with one instance of it:
  - instance angles yaw 90: the resolved entity's targetLocation equals `rot·T`, its rotationOffset equals the mapped turn; the end
    pose (`pivot + R(1)(v + T − pivot)`, use `native::tools::posePoint` in the native test) of a point near the entity equals the
    instance transform applied to the prefab's end pose of that point;
  - instance scale (-1, 1, 1) (mirror): same end-pose check;
  - instance scale (2, 2, 2): targetLocation doubled, rotationOffset text unchanged;
  - no instance transform (identity): both texts unchanged;
  - `definitions = nullptr`: both texts unchanged under yaw 90 (old behaviour);
  - an instance override of targetLocation ("0 0 3") is transformed too;
  - `flattenForCompile` with the definitions gives the same values as `resolvePrefabs`.
- native: `PrefabResolver` with `setDefinitions` resolves the turned instance with transformed offsets (a test in the same native file).

Do not edit or delete existing test cases.

## Constraints

- Allowed to change in core: core/include/core/prefab.h, core/src/prefab.cpp, core/src/bsp_export.cpp, core/src/scene.cpp, and
  core/tests/ / core/CMakeLists.txt only to add a test file. Nothing else in core; never `core/assets/**`.
- Do not touch `native/src/render/`, `native/src/scene/`, shaders, `native_rewrite/**`, `native/assets/**`, `native/third_party/**`,
  `native/src/app/**`, `native/src/graph/**`, `native/src/tools/offsets.*`.
- Keep the file style. Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change system settings,
  environment variables or the registry; do not touch G:\Qwen. Never run the compiler by hand; only build_native.bat (it builds
  core_lib too). Do not create files outside native/ and core/tests/.
- If `native\build\mapeditor_native.exe` is locked, rename it to `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_doc_prefab*,*test_tools_offsets.cpp,*test_ui_prefab_drag.cpp,*test_ui_offset_ghost.cpp,*test_tools_prefabize.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "prefab offsets*" 5` → exit 0
