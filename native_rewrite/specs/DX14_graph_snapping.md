# DX.14 — Graph canvas snapping that keeps Exec wires straight (spec for the executor)

Working directory: `F:\Git\mapeditor`. C++20, Qt 6, the node graph editor in `native/src/graph/`, QtNodes vendored (and already
modified by us) in `native/third_party/qtnodes/`. Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §5.2.

## Facts about the current code

- Node layout: `native/src/graph/graph_layout.{h,cpp}`. `look::kRow = 26` (pin pitch), `kHeader = 24`, `kHeader2 = 38`,
  `kRowsTop = 3`. `layoutNode(model, id)` returns `NodeLayout` with `in` / `out` vectors of `PinSlot` (`exec` flag, `pos` = pin
  centre in node coordinates) and `shape` (Full, Variable, Compact, Knot, Note).
- Node position = its top-left in scene coordinates: `RGraphModel::nodeData(id, NodeRole::Position)` /
  `setNodeData(id, NodeRole::Position, QPointF)` (`native/src/graph/rgraph_model.cpp`). New nodes: `RGraphModel::addPaletteNode(entry, pos)`.
  Loading a file: `RGraphModel::loadNode` (must NOT snap).
- Dragging: `NodeGraphicsObject::mouseMoveEvent` (`third_party/qtnodes/src/NodeGraphicsObject.cpp`) pushes
  `MoveNodeCommand(nodeScene(), diff)` with the incremental mouse delta; the command moves every selected node; commands of one
  drag merge (`MoveNodeCommand::beginMove()` in `mousePressEvent`).
- The canvas grid is drawn in `third_party/qtnodes/src/GraphicsView.cpp` `drawBackground`: `drawGrid(15)` and `drawGrid(150)`.
- Our scene: `native/src/graph/graph_scene.{h,cpp}` (`GraphScene : QtNodes::BasicGraphicsScene`). Panel: `graph_panel.{h,cpp}`
  (`GraphPanel`: `placeEntryImpl`, `addConnectedNodeImpl`, `dropPaletteEntry`, `dropVariable`, `dropEntity`, `placeHeldKeyNode`,
  `insertReroute`, `addNodeUndoable`, `alignSelection`, `canvasKey`, the canvas right-click menu, the tool bar).
- Tests: `native/tests/test_graph.cpp` (offscreen, `native_tests`); look at its existing mouse-driven tests (wire drag, pan) for how
  to drive the view.

## What to build

1. **Grid unit.** `look::kGrid = look::kRow / 2` (13). `GraphicsView` gets `void setGridSteps(double fine, double coarse)` (defaults
   15 / 150 keep other users unchanged); `GraphPanel` sets `kGrid` / `8 * kGrid`.

2. **Anchor pin and snap rule** (pure, in `graph_layout`):
   ```cpp
   // The point of a node that snaps to the grid, in node coordinates: the first Exec input pin, else the first Exec output,
   // else the first input pin, else the first output pin; for a Note (comment box) and a node without pins: (0, 0).
   QPointF anchorOffset(const NodeLayout& layout);
   // Snapped top-left for a node whose layout is `layout` and whose top-left would be `topLeft`:
   // x = round(topLeft.x / grid) * grid;  y = round((topLeft.y + a.y) / grid) * grid - a.y   (a = anchorOffset)
   QPointF snapTopLeft(const NodeLayout& layout, QPointF topLeft, double grid = look::kGrid);
   ```
   Consequence (test it): two nodes, one with a one-line header and one with a subtitle header, snapped to nearby heights, have their
   Exec pins at exactly the same scene y.

3. **Snapping drags.** In QtNodes add to `BasicGraphicsScene` a virtual
   `virtual QPointF snapNodePosition(NodeId id, QPointF desiredTopLeft, Qt::KeyboardModifiers mods) const { return desiredTopLeft; }`.
   In `NodeGraphicsObject`: on press (not on a port, not resizing) remember the press scene position and this node's position; in
   `mouseMoveEvent` (the move branch) compute `desired = startPos + (event->scenePos() - pressScenePos)`,
   `target = nodeScene()->snapNodePosition(_nodeId, desired, event->modifiers())`, `diff = target - currentPos`, and push
   `MoveNodeCommand(nodeScene(), diff)` only when `diff` is not zero. The other selected nodes keep moving by the same diff (their
   relative layout stays). Keep everything else of the move branch (groups, scene rect) as it is.
   `GraphScene` overrides `snapNodePosition`: returns `desired` unchanged when snapping is off or `mods` has `Qt::AltModifier`, else
   `snapTopLeft(layoutNode(model, id), desired)`.

4. **Snapping placement.** Every place where `GraphPanel` gives a NEW node its position (palette double-click / `addNodeUndoable`,
   `placeEntryImpl`, `dropPaletteEntry`, `dropVariable`, `dropEntity`, `placeHeldKeyNode`, `insertReroute`, paste, `alignSelection`)
   snaps it with `snapTopLeft` when snapping is on (Align: snap after aligning, keep them aligned). Loading a file never snaps.

5. **Node from a dragged wire lands straight.** In `addConnectedNodeImpl`: after the node is made and wired, move it so the pin the
   wire connects to has exactly the scene y of the source pin, and x = the source node's right edge + 4 * kGrid when the new node is
   downstream (source is an output), or its right edge = the source node's left edge − 4 * kGrid when upstream; x snapped to kGrid.
   (Pin scene position = node Position + `GraphNodeGeometry::portPosition(id, type, index)`.) Part of the same undo step as the creation.

6. **Straighten (`Q`).** In `canvasKey`: `Q` (no modifiers) straightens the selection. Also a "Straighten" entry in the node
   right-click menu. For each selected node in ascending x order: its anchor input = first Exec input that is connected, else the
   first connected input; the source pin = the other end of that wire; move the node vertically by `sourcePinSceneY − anchorPinSceneY`.
   All moves are one undo step named "Straighten" (`undoStack().beginMacro / endMacro` around `MoveNodeCommand(scene, {id}, diff)`).
   With nothing to straighten it shows the panel's message "Straighten: select nodes with a wire into them" (use the panel's existing
   message / status mechanism).

7. **Snap all to grid.** Canvas right-click menu entry "Snap all to grid": every node gets `snapTopLeft`, one undo step "Snap all to grid".

8. **Toggle.** A checkable "Snap" action in the graph tool bar (tooltip "Snap nodes to the grid (hold Alt while dragging for a free
   position)"), default on. `GraphPanel` gets `bool snapEnabled() const` / `void setSnapEnabled(bool)` and two host callbacks
   `std::function<bool()> snapSetting` and `std::function<void(bool)> rememberSnap` (like `apiFileSetting` / `rememberApiFile`);
   wire them in `native/src/ui/main_window_panels.cpp` to `settings()->value("graph/snap", true)` / `setValue("graph/snap", on)`.

## Tests (doctest in `native/tests/test_graph.cpp`, names start with `graph snap:`; offscreen, no visible windows)

- `snapTopLeft`: a one-line-header node and a subtitle-header node (build two real nodes in a model, e.g. an event and a call with a
  target, check `layoutNode(...).headerH` differs) snapped from top-left y = 100 and 103: their first Exec pins' scene y are equal and a
  multiple of 13; x is a multiple of 13; a Note keeps its corner on the grid.
- A mouse drag of a node on the view (press on the node title, move, release; look at the existing drag tests) ends with its Exec
  pin y on the grid; the same drag with `Qt::AltModifier` on the move / release events keeps the exact unsnapped position.
- A drag of two selected nodes keeps their relative offset.
- A node made from a dragged Exec wire (`addConnectedNode`) has its Exec input y equal to the source Exec output y.
- Straighten on a three-node Exec chain with crooked heights: both wires end level (equal pin y), one undo restores all.
- Opening a graph from JSON with off-grid positions keeps them exactly; "Snap all" changes them and is one undo step.
- Snap off (`setSnapEnabled(false)`): a drag keeps the exact position.

Do not edit or delete existing test cases.

## Constraints

- Only `native/src/graph/**`, `native/third_party/qtnodes/**` (the minimal hooks above), `native/src/ui/main_window_panels.cpp`
  (the two callbacks) and `native/tests/test_graph.cpp`. Nothing in `render/`, shaders, `core/`, `core/assets/**` (the user has
  uncommitted work there), `native_rewrite/**`.
- Saved positions stay plain numbers in `.rgraph.json`; the generated script must not change.
- Do not commit; do not run `native_gui_tests`. If `native\build\mapeditor_native.exe` is locked (the user's editor runs it), rename it
  to `mapeditor_native.old.exe` and build again; never kill processes.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` (full path: this machine sets NoDefaultCurrentDirectoryInExePath, so a bare batch name is not found) → exit 0
2. `native\build\native_tests.exe -sf="*test_graph.cpp"` → exit 0
3. `native\build\native_tests.exe -tc="graph snap*"` → exit 0 and at least 5 test cases ran
