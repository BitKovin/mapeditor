# DX.16a — positionOffset / rotationOffset keys: the math, typed rows, and offsets that follow editor transforms (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.5. This is part a of three (b: ghost preview + progress scrub; c: prefab flatten
in core, `.ent` changes, angles conversion). Goal of part a: the engine's door formula as pure functions, the two `.ent` key types
shown as typed rows, and rotating / mirroring / scaling an entity in the editor transforms its offset keys so the end pose turns
with it.

## The engine's formula (the user's door code; reproduce it exactly)

- `T` = the `positionOffset` key ("x y z", world axes of the rest pose); `Roff` = the `rotationOffset` key ("pitch yaw roll" in
  degrees); `pivot` = the entity origin; `t` = progress 0..1.
- `Q = scene::rotationFromAngles(Roff)` (native/src/scene/point_box.h:40, `Ry(yaw) * Rx(pitch) * Rz(roll)`), as axis `a` and angle
  `θ ∈ [0, π]` (the shortest rotation — the engine slerps from identity with a shortest-path slerp).
- `R(t)` = rotation about `a` by `t·θ`. A point `v` (world, rest pose) ends at `pivot + R(t) · (v + t·T − pivot)`.

## Facts about the current code

- native/src/tools/transform.{h,cpp}: `Affine {Mat3 m (row-major); V3 t}`, `rotateAbout`, `scaleAbout`, `translateBy`,
  `mirrors(factors)`, `mul3`, `det3`, `anglesFromRotation(Mat3)` (inverse of `scene::rotationFromAngles`), `mapEntityProps(e, map)`
  (point entity props besides the origin), `mapEntityPoints(e, hasBrushes, map, yawDeg)`, and
  `transformSelections(base, sels, map, flip, yawDeg, lockUv)` — the one place where the gizmo rotate / scale / grab, rotate 90,
  mirror (scale -1) and nudges apply a map to entities. Callers: native/src/ui/main_window_brush.cpp:84 and :103,
  main_window_edit.cpp:131, main_window_facedrag.cpp:331, main_window_transform.cpp:172 (all have `entityDefinitions()` /
  `entityDefs_` at hand).
- `.ent` key types: `core::EntKey { key, type, name, ... }` (type = the XML element name as written, e.g. `positionOffset`).
  `core::EntityDefinitions::find(classname)` → `const core::EntClass*` with `keys`. native/src/tools/properties.{h,cpp}:
  `fieldKind(type, hasItems)` (sets compared case-sensitively), `FieldKind::Vec3` for "real3", "vector", "vec3", "angles", "origin";
  Vec3 rows have three number fields (tools/details.cpp `typedRow`).

## What to build

1. **Pure math `native/src/tools/offsets.{h,cpp}`** (namespace `native::tools`, uses scene::Mat3 / V3 like transform.h):
   ```cpp
   enum class OffsetKind { None, Position, Rotation };
   OffsetKind offsetKind(const std::string& type);   // "positionOffset"/"positionoffset" -> Position, "rotationOffset"/"rotationoffset" -> Rotation
   struct AxisAngle { V3 axis{0, 0, 1}; double angle = 0; };          // radians, angle in [0, pi]; identity -> angle 0
   AxisAngle axisAngleOf(const Mat3& r);
   Mat3 rotationOf(const AxisAngle& aa);                                // Rodrigues
   // The engine's pose at progress t: the rotation R(t) and where the point v (world, rest pose) ends.
   Mat3 poseRotation(const V3& rotationOffsetDeg, double t);
   V3 posePoint(const V3& v, const V3& pivot, const V3& positionOffset, const V3& rotationOffsetDeg, double t);
   // The offsets after the entity is mapped by the linear part m of an affine map (rotate / scale / mirror; a translation changes nothing):
   // T' = m * T; Roff: axis a' = normalize(m * a), angle' = (det(m) < 0 ? -1 : 1) * angle, back to pitch yaw roll with anglesFromRotation.
   V3 mapPositionOffset(const V3& T, const Mat3& m);
   V3 mapRotationOffset(const V3& rotationOffsetDeg, const Mat3& m);
   // Every positionOffset / rotationOffset key of the entity's class (`defs` may be null: then nothing changes) mapped by m;
   // a key that is unset or not three numbers is left as it is. Values are written with formatNumber-style text (as Vec3 rows write).
   core::Entity mapEntityOffsets(const core::Entity& e, const Mat3& m, const core::EntityDefinitions* defs);
   ```
2. **transformSelections** gets a trailing parameter `const core::EntityDefinitions* defs = nullptr`; every entity it maps (point
   and brush entities, whole entities only — not loose brushes) also goes through `mapEntityOffsets(e, map.m, defs)`. Pass
   `entityDefinitions()` (or `entityDefs_.get()`) from the five callers listed above. Nothing else in transform.cpp changes.
3. **Typed rows**: in properties.cpp `fieldKind`, the four offset spellings map to `FieldKind::Vec3` (no new enumerator), so Details
   shows three number fields. In tools/details.cpp where a Vec3 typed row is built, when `offsetKind(k.type)` is Position append to
   the row tip " (metres, world axes; where the object moves when open)", when Rotation " (pitch yaw roll in degrees, around the
   entity origin, after the move)".
4. Add the new .cpp to the tools module in native/CMakeLists.txt.

## Tests (doctest, offscreen `native_tests`)

New file `native/tests/test_tools_offsets.cpp` (add to native_tests); names start with `offsets:`.
- `offsetKind` for the four spellings and for "real3" (None).
- `axisAngleOf(rotationOf(aa))` round trip for a few axes and angles in (0, pi); identity → angle 0.
- `posePoint` at t = 0 returns v; at t = 1 with T = (0,0,0), Roff = (0, 90, 0), pivot (1,0,0): the point (2,0,0) ends at
  pivot + Ry(90)·(1,0,0) (compute with `scene::rotationFromAngles`); with T = (0,0,2), Roff = 0: (v + T·t) at t = 0.5;
  combined T and Roff at t = 1 equals `pivot + Q·(v + T − pivot)`; at t = 0.5 the rotation is half the angle (compare with
  `rotationOf({a, θ/2})`). Roff = (0, 270, 0) gives θ = 90° (the shortest rotation), axis −y or equivalent.
- Covariance: for a map M that is a rotation (yaw 90 about a pivot, and an arbitrary axis), a mirror (scale -1 0 0... i.e. factors
  (-1,1,1)) and a uniform scale 2: with T' = mapPositionOffset(T, M.m), Roff' = mapRotationOffset(Roff, M.m), pivot' = M(pivot),
  v' = M(v): `posePoint(v', pivot', T', Roff', 1)` ≈ `M(posePoint(v, pivot, T, Roff, 1))` (1e-6), for t = 1 and t = 0.5.
- Non-uniform scale (2,1,1): T is scaled component-wise; the rotation axis is `normalize(m·a)`, the angle unchanged.
- `transformSelections` with defs: a document with a class that has `<positionOffset key="targetLocation">` and
  `<rotationOffset key="rotationOffset">` keys (parse with `core::parseEntityDefinitions`, as tests/test_tools_details.cpp does), a
  point entity of it with targetLocation "0 2 0" and rotationOffset "0 90 0"; rotating it by yaw 90 about its origin
  (`rotateAbout(origin, {0,0,1}... ` use the axis the editor uses for yaw: check `MainWindow::rotate90` in main_window_brush.cpp:103)
  maps targetLocation to `M·T` and rotationOffset to `mapRotationOffset`; without defs both keys are unchanged; a translation leaves
  both unchanged.
- Details: the class above shows targetLocation as a Vec3 row (three fields) with the position tip text.

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, `scene/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/third_party/**`, `native/src/app/**`, `native/src/graph/**`.
- Keep the file style (a header comment naming what the file owns, the thread, and the spec; plain-sentence comments).
  Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change system settings, environment variables or the
  registry; do not touch G:\Qwen. Never run the compiler by hand; only build_native.bat. Do not create files outside native/.
- Build once you are done editing a group of files. If `native\build\mapeditor_native.exe` is locked, rename it to
  `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_tools_offsets.cpp,*test_tools_transform*,*test_tools_details.cpp,*test_tools_properties.cpp,*test_ui_brush.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "offsets:*" 6` → exit 0
