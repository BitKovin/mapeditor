# DX.8a — `graph` key type: Details row with Choose… / Open and a status line (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.3 (the first part; the Graph Picker window is DX.8b, typed variable rows
DX.8d). Goal: a `graph` key (e.g. `logic_graph`'s `graph`) shows the graph file with **Choose…** (pick an `.rgraph.json` of the
game folder), **Open** (open it in the graph editor) and a status line *"compiled · 3 variables · used by 2 entities"*.

`core/assets/entities.ent` is already changed by the planner: `logic_graph`'s key is now `<graph key="graph" ...>` (do not edit
`core/`).

## Facts about the current code

- `tools/properties.h:18` `enum class FieldKind { Ref, Asset, Boolean, List, Color01, Color255, Integer, Real, Vec3, Text }`;
  `fieldKind(type, hasItems)` in properties.cpp:59 maps type names to kinds (sets of names, e.g. `asset = {"asset", "model"}`).
- `tools/details.h:66` `enum class RowKind { ..., Asset, Ref, ... }`; `tools::DetailsRow` (details.h:78) has `assetType, assetKey`
  (DX.6). details.cpp:188 builds Asset rows from `core::EntKey k`.
- `ui/details_panel.cpp`: the `RowKind::Asset` branch (around line 516, DX.6) builds a QLineEdit + "…" `QToolButton` that opens
  `ui::AssetPicker` (ui/asset_picker.h) and applies the chosen path as one undo step; it has the missing mark (property "missing"),
  the drop filter and the context menu. `tools::listAssets(root, exts, search)` (tools/asset_picker_model.h) filters by
  `path.extension()` — that cannot match ".rgraph.json" (its extension is ".json").
- Graph documents: `rgraph::Document::Load(text, doc, &error)` (F:/Git/rscript/rgraph/rgraph.h:87, linked by the `graph` module:
  `native_module(graph ... DEPENDS rgraph QtNodes Qt6::Widgets)`, CMakeLists.txt:221). `doc.variables` (`symbol, type,
  defaultText, expose`). The compiled script is `<name>.g.rscript` beside `<name>.rgraph.json` (graph_panel.cpp:1148-1152).
  The `tools` module does NOT link rgraph; the `graph` and `ui` modules do.
- MainWindow: `graphPanel()` (`graph::GraphPanel*`), `graphDock()` (`ads::CDockWidget*`, `toggleView(true)` shows it,
  main_window_panels.cpp:259), `assetsRoot()`, `document()` (entities with `typed.classname` and keyvalues),
  `statusBar()`. GraphPanel: `openFile(path, &error)`, `saveFile(path, &error)`, `filePath()`, `dirty()`
  (graph/graph_panel.h:55-185). `maybeSave()` shows a modal dialog: do NOT call it.
- New files go into the module lists of native/CMakeLists.txt (tools 219, graph 221, ui 223); new test file into native_tests (249).

## What to build

1. **FieldKind / RowKind**: add `FieldKind::Graph` (type name "graph") and `RowKind::Graph`. details.cpp builds a Graph row like
   an Asset row (value, edit, reset, assetType/assetKey) with `kind = RowKind::Graph`, plus a new row field
   `std::string graphStatus;` filled by the panel (see 4), not by tools.
2. **listAssets**: match `exts` as case-insensitive **suffixes** of the file name instead of `extension()` (".obj" keeps working,
   ".rgraph.json" now works). Keep the DX.6 tests passing unchanged.
3. **`graph/graph_info.{h,cpp}`** (no Qt widgets; in the graph module):
   ```cpp
   namespace native::graph {
   enum class CompileState { Compiled, OutOfDate, NotCompiled, Broken, Missing };   // Missing: the graph file does not exist
   struct GraphInfo { CompileState state = CompileState::Missing; int variables = 0; int exposed = 0; std::string error; };
   // Reads <root>/<rel>: Missing when absent; Broken when Document::Load fails (error = its message); else Compiled when
   // <name>.g.rscript exists beside it and is not older than the graph, OutOfDate when older, NotCompiled when absent.
   GraphInfo graphInfo(const std::filesystem::path& root, const std::string& rel);
   // How many entities of `doc` have a keyvalue whose value equals `rel` on a key named "graph" (any class).
   int graphUsers(const doc::DocumentVersion& doc, const std::string& rel);
   // "compiled · 3 variables · used by 2 entities" (middle dot U+00B7 with spaces; "1 variable", "used by 1 entity",
   // "not used"), Missing → "file not found", Broken → "cannot be read: <error>", OutOfDate → "out of date", NotCompiled → "not compiled".
   std::string graphStatusText(const GraphInfo& info, int users);
   }
   ```
   (Check how keyvalues are stored on `doc::EntityNode` — look at tools/details.cpp or tools/properties.cpp for how a key's value is
   read — and use the same accessor.) If the graph module cannot depend on `doc`, take a `std::vector<std::string>` of the graph
   key values instead and let MainWindow collect them.
4. **Details Graph row** (ui/details_panel.cpp, its own branch, reusing the Asset helpers): the line edit (editingFinished → one undo
   step; the missing mark when the file does not exist), a **"Choose…"** `QToolButton` (objectName `"choose:" + label`) opening
   `AssetPicker` with exts `{".rgraph.json"}` (the picker title may stay generic), a **"Open"** `QToolButton` (objectName
   `"open:" + label`, disabled when the value is empty or the file is missing) calling `win_.openGraph(value)`, and under the row a
   dim `QLabel` (objectName `"graphStatus:" + label`) with `graphStatusText(graphInfo(root, value), graphUsers(...))`. An empty
   value shows the label "No graph chosen: Choose… picks one" and the line edit gets property "needsGraph" = true.
5. **`bool MainWindow::openGraph(const std::string& rel)`** (main_window_panels.cpp): refuses with a status message when there is
   no game folder or the file is missing; when the graph panel is `dirty()` and has a `filePath()`, saves it there first
   (`saveFile`); when it is dirty without a path, refuses with "Save the open graph first"; else `graphDock()->toggleView(true)`,
   `graphPanel()->openFile(full, &err)` (refusal message on error), status "Opened <rel>". Returns success.

## Tests (doctest, offscreen `native_tests`, no visible windows, never `exec()` a dialog)

New file `native/tests/test_ui_graph_key.cpp` (add to native_tests); names start with `graph key:`.
- `tools::fieldKind("graph", false) == FieldKind::Graph`.
- `listAssets` with {".rgraph.json"} over a temp tree {scripts/a.rgraph.json, scripts/a.g.rscript, scripts/b.json} → only
  "scripts/a.rgraph.json"; {".obj"} still matches "m/x.OBJ".
- `graphInfo` / `graphStatusText`: a valid graph file (write it with `rgraph::Document{}` + 2 variables, `Save()`) without a script
  → NotCompiled, variables 2; with a newer `.g.rscript` beside it → Compiled and the text "compiled · 2 variables · used by 1 entity"
  for users 1; a script older than the graph (set times with `std::filesystem::last_write_time`) → OutOfDate; garbage text →
  Broken; a missing path → Missing / "file not found".
- Details: a window with definitions (pattern of `WithDefs` in tests/test_ui_context_menu.cpp:196; do not edit that file) whose
  `.ent` has `<point name="logic_graph" ...><graph key="graph" name="Graph" value="" /></point>`, one logic_graph entity selected
  with `graph` = "scripts/a.rgraph.json" (file present under the game folder): the panel has `QToolButton`s "choose:Graph" and
  "open:Graph" (Open enabled) and a `QLabel` "graphStatus:Graph" whose text contains "variables"; with an empty value Open is
  disabled and the line edit has property "needsGraph".
- `openGraph("scripts/a.rgraph.json")` returns true and `graphPanel()->filePath()` ends with "a.rgraph.json"; a missing file
  returns false.

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/third_party/**`, `native/src/app/**`. In `native/src/graph/**` only add the new graph_info files (do not change other
  graph files).
- Keep the file style (plain-sentence comments). Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change
  system settings, environment variables or the registry; do not touch G:\Qwen. Do not create files outside native/ (no stray
  compiler runs in the repository root).
- Build once you are done editing a group of files. If `native\build\mapeditor_native.exe` is locked, rename it to
  `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` (full path: this machine sets NoDefaultCurrentDirectoryInExePath) → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_graph_key.cpp,*test_ui_asset_field.cpp,*test_tools_details.cpp,*test_tools_properties.cpp,*test_graph.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "graph key*" 4` → exit 0
