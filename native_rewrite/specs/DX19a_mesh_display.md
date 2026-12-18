# DX.19a — Mesh mode shows only the element kind you can pick (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §5.4 ("Display per element mode"). Goal: in mesh mode, vertex mode shows vertex
markers (edges only as a faint wire), edge mode shows edges and no vertex markers, face mode shows each face lightly tinted with a
centre dot (picked faces tinted in the selection colour). The element under the pointer is highlighted (hover).

## Facts about the current code

- native/src/ui/main_window_mesh.cpp: colours `kEdge`, `kSmooth`, `kPicked`, `kVertex` (lines 49-52); `MainWindow::meshEdgeLines()`
  (line ~254) draws every edge (picked edges / edges of picked faces in kPicked, smooth edges in kSmooth); `MainWindow::meshVertexLines
  (size_t panelIndex)` (line ~276) draws a screen-sized cross on every vertex (3 px, 5 px when picked) in every element mode.
  `meshEdgeLines()` feeds `refreshOutline()` (native/src/ui/main_window.cpp:748); `meshVertexLines` is appended to the gizmo lines in
  `gizmoLinesFor` (native/src/ui/main_window_transform.cpp:~494).
- Picking per element mode, as `MainWindow::meshClickAt` (main_window_mesh.cpp:178) does it: Face → `tm::pickFaceId(b, tm::Ray{...})`
  from `rayAt(view, vp->size(), p)`; Vertex → `tm::pickVertex(b, project, x, y)`; Edge → `tm::pickEdge(b, project, x, y)` with
  `project = projector(vp->currentView(), vp->size())`. `tm` = `tools::mesh` (topology.h: `MeshSel {verts, edges, faces(ids)}`,
  `SelMode`, `Edge`, `edgeKey(a, b)`, `buildTopology`).
- `core::BrushFace { uint32_t id; std::vector<uint32_t> loop; ... }` (loop = indices into `Brush::vertices`, counter-clockwise).
- Translucent triangles already exist: `render::EntityOverlay::fills` (native/src/render/entity_overlay.h, three LineVertex a
  triangle, translucent, depth tested with a small depth bias). `MainWindow::refreshOverlays()` (main_window.cpp, right after
  `refreshOutline`) builds the overlay with `render::buildEntityOverlay(...)` and passes it to
  `services_.renderThread->setEntityOverlay(std::make_shared<const render::EntityOverlay>(...))`. The renderer side is done; do not
  touch render/.
- Mouse moves in a viewport reach `MainWindow::routeViewportEventImpl` (main_window_transform.cpp ~397:
  `if (e.type == Type::MouseMove) { if (router_.holding()) { updateAltHover(nullptr, ...); return false; } updateAltHover(vp, ...); ...`).

## What to build

1. **Pure helpers `native/src/ui/mesh_display.{h,cpp}`** (namespace `native::ui`; no widgets, no viewport):
   ```cpp
   struct MeshHover { std::optional<uint32_t> vertex; std::optional<tools::mesh::Edge> edge; std::optional<uint32_t> face;  // face id
                      bool operator==(const MeshHover&) const = default; };
   struct MeshMarker { core::Vec3 at; double halfPx; uint32_t rgba; };
   std::vector<render::LineVertex> meshEdgeLineList(const core::Brush& b, tools::mesh::SelMode mode, const tools::mesh::MeshSel& sel, const MeshHover& hover);
   std::vector<MeshMarker> meshMarkers(const core::Brush& b, tools::mesh::SelMode mode, const tools::mesh::MeshSel& sel, const MeshHover& hover);
   std::vector<render::LineVertex> meshFaceFills(const core::Brush& b, tools::mesh::SelMode mode, const tools::mesh::MeshSel& sel, const MeshHover& hover);
   ```
   Colours (constants in the .h so tests can use them): `kMeshEdge` = (0.55, 0.75, 1.0, 0.9), `kMeshSmooth` = (0.35, 0.9, 0.45, 0.95),
   `kMeshWire` = (0.55, 0.75, 1.0, 0.35), `kMeshSmoothWire` = (0.35, 0.9, 0.45, 0.35), `kMeshPicked` = (1.0, 0.6, 0.1, 1.0),
   `kMeshHover` = (1.0, 0.85, 0.35, 1.0), `kMeshVertex` = (0.85, 0.92, 1.0, 0.9), `kFaceTint` = (0.55, 0.75, 1.0, 0.08),
   `kFaceTintHover` = (0.55, 0.75, 1.0, 0.22), `kFaceTintPicked` = (1.0, 0.6, 0.1, 0.30) (all via `render::packColor`).
   - `meshEdgeLineList`: every edge once (two vertices), as `meshEdgeLines` does today. Colour: picked (in `sel.edges`, or an edge of
     a face in `sel.faces`) → kMeshPicked; else in Edge mode: the hovered edge → kMeshHover, smooth → kMeshSmooth, else kMeshEdge; in
     Vertex and Face mode: smooth → kMeshSmoothWire, else kMeshWire.
   - `meshMarkers`: Vertex mode: one marker per vertex, halfPx 3 (5 when picked or hovered), colour kMeshPicked when picked, else
     kMeshHover when hovered, else kMeshVertex. Face mode: one marker per face at the mean of its loop's vertices, halfPx 2.5 (4 when
     picked or hovered), colour kMeshPicked / kMeshHover / kMeshWire. Edge mode: none.
   - `meshFaceFills`: Face mode only (else empty): each face as a triangle fan of its loop (`loop.size() - 2` triangles, three
     vertices each), colour kFaceTintPicked when picked, else kFaceTintHover when hovered, else kFaceTint.
2. **MainWindow** (main_window_mesh.cpp, main_window.h):
   - `meshEdgeLines()` returns `meshEdgeLineList(brush, meshElement(), meshSelection(), meshHover_)` (empty when no mesh target).
   - `meshVertexLines(index)` turns `meshMarkers(...)` into the screen-sized crosses it draws today (same size formula with
     `halfPx` instead of 3 / 5; update its header comment: vertex markers in vertex mode, face centre dots in face mode).
   - New `std::vector<render::LineVertex> meshFaceFills() const;` (empty when not in mesh mode). In `refreshOverlays()` the overlay is
     built into a local `render::EntityOverlay`, then `meshFaceFills()` is appended to its `fills`, then it is passed on as before.
   - Hover: member `MeshHover meshHover_;`, public `const MeshHover& meshHover() const` and
     `void updateMeshHover(render::ViewportWindow* vp, std::optional<QPointF> p);` — no target / null vp / no point → empty hover;
     otherwise the element under the point for the current element mode (the same picks as `meshClickAt`, without the loop radius).
     When the hover changed: store it, `refreshOutline()` (which also refreshes the overlays) and `refreshGizmos()`.
     Call it in `routeViewportEventImpl`'s MouseMove branch: `updateMeshHover(nullptr, std::nullopt)` where the hold branch clears the
     alt hover, and `if (meshMode() && !transform_) updateMeshHover(vp, QPointF(e.x, e.y));` next to `updateAltHover(vp, ...)`.
     Clear it (empty hover) when mesh mode is left and when the element mode changes (find those places in main_window_mesh.cpp).
   - The old `kEdge` / `kSmooth` / `kPicked` / `kVertex` constants in main_window_mesh.cpp: use the new ones and remove the old ones if
     nothing else uses them.
3. Add the new .cpp/.h to the ui module in native/CMakeLists.txt.

## Tests (doctest, offscreen `native_tests`, no visible windows)

New file `native/tests/test_ui_mesh_display.cpp` (add to native_tests); names start with `mesh display:`. Use a box brush
(6 quad faces, 8 vertices, 12 edges): copy the box fixture from tests/test_ui_mesh.cpp (do not include that file).
- Vertex mode: `meshEdgeLineList` has 24 vertices, all kMeshWire; `meshMarkers` has 8 markers; `meshFaceFills` is empty; a picked
  vertex marker is kMeshPicked with halfPx 5; a hovered one kMeshHover.
- Edge mode: edges kMeshEdge, the hovered edge kMeshHover, a picked edge kMeshPicked; no markers; no fills.
- Face mode: 36 fill vertices (6 faces × 2 triangles × 3), all kFaceTint; picking face id F makes exactly that face's 6 vertices
  kFaceTintPicked and its 4 edges kMeshPicked; hovering another face makes its 6 vertices kFaceTintHover; 6 markers at the face
  centres (check one centre against the mean of its loop).
- MainWindow: after entering mesh mode on the box, `meshFaceFills()` is empty in vertex mode and has 36 vertices after
  `runAction("mesh.element", {{"element", "face"}})`; `meshHover()` is empty; after leaving mesh mode `meshFaceFills()` is empty.

**One existing test must change** (the only existing test you may edit): in tests/test_ui_mesh.cpp, test case
"mesh mode: the overlay lines show every edge, the picked ones in another colour" takes `plain` in vertex mode and compares it with
edge mode, which now differs on every edge (wire vs edge colour). Move the line
`CHECK(f.window.runAction("mesh.element", {{"element", "edge"}}));` to just after `REQUIRE(f.enter());` so `plain` and `lit` are both
taken in edge mode. Change nothing else in that file.

## Constraints

- Do not touch `render/`, `scene/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/third_party/**`, `native/src/app/**`, `native/src/graph/**`, `native/src/tools/**`, `native/src/ui/mesh_actions.cpp`.
- Keep the file style (a header comment naming what the file owns, the thread, and the spec; plain-sentence comments).
  Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change system settings, environment variables or the
  registry; do not touch G:\Qwen. Never run the compiler by hand; only build_native.bat. Do not create files outside native/.
- Build once you are done editing a group of files. If `native\build\mapeditor_native.exe` is locked, rename it to
  `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_mesh_display.cpp,*test_ui_mesh.cpp,*test_ui_mesh_panel.cpp,*test_tools_mesh*"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "mesh display*" 4` → exit 0
