# DX.2 — Permanent tool line (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §3.2. Goal: while a tool is active the status bar always says what the next
click does, with the keys of that step, instead of a 2–10 s message that disappears or gets overwritten.

## Facts about the current code

- `ui/status_bar.{h,cpp}` (`StatusFields`): a permanent label `hint_` (objectName "status:hint", stretch 1) shows
  `MainWindow::hintText()`; `refreshNow()` sets it (status_bar.cpp:121). Refreshes are coalesced through `schedule()` (a 0 ms timer),
  triggered by MainWindow signals listed at status_bar.cpp:60 (`selectionChanged, toolChanged, documentChanged, assetsRootChanged,
  viewportsChanged, entityDefinitionsChanged, keymapChanged, transformChanged`) and `documentEdited`.
- `MainWindow::hintText()` (ui/main_window_help.cpp:41) = `actions::hintFor(registry_, keymap_, modeContext())`; `hintFor`
  (app/actions/palette.cpp:240) joins "<inputs> <hint or label>" for every binding of a context with "  ·  " (UTF-8 middle dot).
  `modeContext()` (main_window_help.cpp:35) returns "modal:transform" / "mode:mesh" / "tool:box" / "tool:decal" / "tool:select";
  **it is also used for the router contexts (main_window.cpp:599): do not change it.**
- Keymap contexts that exist (native/assets/keymaps/default.json): `brush:clipper`, `mesh:knife`, `tool:measure`, `tool:box`,
  `tool:decal`, `tool:select`, `mode:mesh`, `modal:transform`, among others.
- The GUI test `tests/test_gui_palette.cpp:129` (not run by you, keep it true): for the Select tool `hintText()` contains "LMB drag"
  and "select" and does NOT contain "draw"; for Box it contains "draw", "Escape cancel", "T turn shape"; after rebinding box.cancel
  to F9 it contains "F9 cancel"; and `window.hintText() == status.hintText()` must hold (the label shows exactly `hintText()`).
- Tool state: `tool_` (`Tool { Select, Box, Decal }`), `box_` (`std::unique_ptr<BoxDrawing>`, main_window.h:1061; `BoxDrawing` in
  ui/box_drawing.h has `phase` Rect / Height, `rect` (`tools::Rect{origin, du, dv}`), `height`, `start`, `current`; no box_ = the tool
  waits for the first press), `clip_` (`ClipState{pts, drag}`), `measure_` (`MeasureState{pts, hover}`), `knife_`
  (`KnifeState{node, points, hover}`), `meshMode()`, `meshElement()` (`tools::mesh::SelMode { Vertex, Edge, Face }`),
  `decalParams()`, `transform_` (`label`).
- Instruction messages that today go through `statusBar()->showMessage` and become tool-line steps (remove those calls):
  main_window_box.cpp:42 (setTool's "Box tool: drag a rectangle ..." / decal / select texts), main_window_box.cpp:179 (`statusBox`
  "Box tool"), main_window_brush.cpp:130 (Clipper "click 2-3 points ..."), main_window_measure.cpp:35 ("Measure: click two points")
  and :63 ("Measure: click the second point"). Keep every other `showMessage` (results, refusals, readouts) as it is: those move
  to toasts later (DX.5), not in this task.

## What to build

### 1. `tools/tool_line.{h,cpp}` (pure, no Qt; add to the tools module list in native/CMakeLists.txt)

```cpp
namespace native::tools {
enum class ToolStep { Select, Mesh, BoxStart, BoxRect, BoxHeight, Decal, Clipper, Measure, Knife, Transform };
struct ToolLineInfo {
    int points = 0;                          // Clipper / Measure / Knife: points placed so far
    double w = 0, d = 0, h = 0;              // BoxRect: w, d; BoxHeight: w, d, h (metres, absolute values)
    double decalW = 0, decalH = 0;           // Decal size
    mesh::SelMode element = mesh::SelMode::Face;   // Mesh
    std::string label;                       // Transform: the session label ("Move", "Drag face" ...)
};
// What the next click does, one sentence, starting with the tool name and a colon. Numbers through shortNumber (status_text.h).
std::string toolStepText(ToolStep step, const ToolLineInfo& info);
// The keymap context whose bindings go with the step: Clipper "brush:clipper", Measure "tool:measure", Knife "mesh:knife",
// Mesh "mode:mesh", Transform "modal:transform", Box* "tool:box", Decal "tool:decal", Select "tool:select".
std::string toolStepContext(ToolStep step);
// "<step text>  ·  <keys>" (UTF-8 middle dot as hintFor uses), or the step text alone when `keys` is empty.
std::string toolLine(const std::string& stepText, const std::string& keys);
}
```

Texts (exact):
- Select: `Select: click an object, drag for a box selection`
- Mesh: `Mesh: click a face, drag for a box selection` (vertex / edge for the other element modes)
- BoxStart: `Box: press on a surface or the grid and drag the footprint`
- BoxRect: `Box: release to set the footprint (2 x 3 m)` — w, d through shortNumber
- BoxHeight: `Box: move for the height, click to finish (2 x 3 x 1 m)`
- Decal: `Decal: click a surface to place a 1 x 1 m decal`
- Clipper: `Clipper: click 2 or 3 points (0 placed)`; with ≥ 2: `Clipper: 2 points placed, Enter cuts or click a third`
  (3 points: `Clipper: 3 points placed, Enter cuts`)
- Measure: 0 → `Measure: click the first point`; 1 → `Measure: click the second point`; 2 → `Measure: click to start again`
- Knife: 0 → `Knife: click on the edges to cut`; else `Knife: N points, Enter cuts`
- Transform: `<label>: move the mouse, click to confirm` (empty label → `Transform`)

None of the texts may contain the word "draw" (the GUI test above checks the Select hint).

### 2. MainWindow

- `ToolStep toolStep() const` and `ToolLineInfo toolLineInfo() const` (in main_window_help.cpp): the step from the state, in this
  priority: transform_ → Transform; knife_ → Knife; clip_ → Clipper; measure_ → Measure; meshMode() → Mesh; tool Box: no box_ →
  BoxStart, phase Rect → BoxRect, phase Height → BoxHeight; Decal → Decal; else Select. Info fields from the same state
  (`rect.du`/`rect.dv` as w/d, `height` as h, `pts.size()` / `points.size()` as points, `decalParams()` size, `meshElement()`,
  `transform_->label`).
- `hintText()` becomes `tools::toolLine(tools::toolStepText(step, info), actions::hintFor(registry_, keymap_, tools::toolStepContext(step)))`.
  For Select, Box*, Decal, Mesh and Transform the context equals today's `modeContext()`, so the keys part does not change.
- A new signal `void toolLineChanged();` emitted when the box phase or size changes (main_window_box.cpp mouse handling), when a
  clipper / measure / knife point is added, removed or the tool starts / ends, and when the mesh element changes. Coalescing is
  already done by StatusFields, so emitting on each mouse move of the box drag is fine.
- `StatusFields` connects `toolLineChanged` to `schedule()` (add it to the list at status_bar.cpp:60).
- Remove the instruction `showMessage` calls listed in Facts (the tool line says it now). Do not remove other messages.

## Tests (doctest, offscreen `native_tests`, no visible windows)

Names start with `tool line:`.
- In `native/tests/test_tools_measure.cpp` (pure): every `ToolStep` has a non-empty text that starts with its tool name and a colon
  and does not contain "draw"; BoxHeight with w 2, d 3, h 1 → contains "2 x 3 x 1 m"; Clipper with 0 / 2 / 3 points gives the three
  texts above; Measure 0 / 1 / 2; `toolStepContext` for each step; `toolLine("a", "")` == "a" and `toolLine("a", "b")` ==
  "a  \xC2\xB7  b".
- In `native/tests/test_ui_brush.cpp` (offscreen MainWindow fixture): `hintText()` starts with "Select:" for the Select tool and
  contains the Select keys part (`actions::hintFor(window.registry(), window.keymap(), "tool:select")` is a suffix); after
  `setTool(Tool::Box)` it starts with "Box: press"; `window.statusFields()->refreshNow()` then `statusFields()->hintText()` equals
  `QString::fromStdString(window.hintText())` (only if `statusFields()` is non-null in the fixture).
- In `native/tests/test_ui_brush.cpp`: starting the clipper on a selected brush (use the action or method the existing clipper tests
  use) gives a hint starting with "Clipper: click 2 or 3 points"; ending it returns to "Select:".

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, shaders, `core/`, `core/assets/**`, `native_rewrite/**`, keymaps (`native/assets/**`),
  `native/src/graph/**`, `native/third_party/**`, `native/src/app/actions/**`.
- Keep the file style (plain-sentence comments). Do not commit. Do not run `native_gui_tests` (it opens windows on the user's
  desktop). Never kill processes. Do not change system settings, environment variables or the registry; do not touch G:\Qwen.
- A full build after a `main_window.h` change takes up to ~40 min: build once you are done editing a group of files. If
  `native\build\mapeditor_native.exe` is locked, rename it to `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` (full path: this machine sets NoDefaultCurrentDirectoryInExePath) → exit 0
2. `native\build\native_tests.exe -sf="*test_tools_measure.cpp,*test_ui_brush.cpp,*test_ui_toolbar.cpp,*test_ui_context_menu.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "tool line*" 3` → exit 0
