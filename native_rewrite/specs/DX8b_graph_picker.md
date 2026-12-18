# DX.8b — Graph Picker window (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.3 ("The Graph Picker window"). Goal: the Details graph row's **Choose…**
opens a window listing every graph of the game folder (name, folder, variables, users in this level, compile state, modified),
with search, **+ New graph** (creates, assigns and opens), **Use graph**, **Open in editor**, and right-click **Duplicate** /
**Rename** (updates every entity of the level that names it) / **Reveal in Explorer**.

## Facts about the current code (DX.8a is committed)

- `graph/graph_info.{h,cpp}`: `enum class CompileState { Compiled, OutOfDate, NotCompiled, Broken, Missing }`,
  `GraphInfo graphInfo(root, rel)` (`state, variables, exposed, error`), `int graphUsers(const std::vector<std::string>& values, rel)`,
  `std::string graphStatusText(info, users)`. The compiled script of `<name>.rgraph.json` is `<name>.g.rscript` beside it, where
  `<name>` is the file name up to its first '.' (graph_panel.cpp:1150, `base.section('.', 0, 0)`).
- `rgraph::Document` (F:/Git/rscript/rgraph/rgraph.h): `id` (module id; graph_panel.cpp:129 makes it with
  `QUuid::createUuid().toString(QUuid::WithoutBraces)`), `name`, `variables` (`symbol, type, defaultText, expose`), `nodes` (`kind`,
  e.g. "event.start"), `Load(text, doc, &err)`, `Save()`.
- `ui/details_panel.cpp` `RowKind::Graph` branch (DX.8a): "choose:<label>" button currently opens `AssetPicker` with
  `{".rgraph.json"}` and applies the chosen path as one undo step; "open:<label>" calls `win_.openGraph(value)`.
- `MainWindow::openGraph(rel)` (main_window_panels.cpp, DX.8a): saves a dirty graph that has a path, refuses a dirty one without,
  shows the graph dock and opens the file.
- `GraphPanel::newGraph()` (graph_panel.cpp:375) makes an empty graph with an "On Start" (`event.start`) node;
  `saveFile(path, &err)` writes it (and the `.g.rscript` when it generates); `dirty()`, `filePath()`.
- Edits: `tools::setKeyvalue(base, entityId, key, value)` (tools/entity_edit.h:21) returns `tools::EditResult{version, select,
  error, label}`; several edits chain by passing `result.version` as the next base; `MainWindow::applyEdit(result)` (main_window.h:938)
  makes ONE undo step of the final version. Entities: `document()->entities`, each `->id`, `->typed.classname`,
  `->typed.keyvalues` (a map). The map file: `document()->path` (may be empty).
- `ui::AssetPicker` (ui/asset_picker.h) is the pattern for a testable dialog (no `exec()` in tests; `setSearch`, `chosen()`).
- New files go into native/CMakeLists.txt module lists (graph 221, ui 223); the new test file into native_tests (249).

## What to build

### 1. `graph/graph_catalog.{h,cpp}` (graph module; Qt core types allowed, no widgets)

```cpp
namespace native::graph {
struct GraphEntry {
    std::string rel;       // "scripts/doors/vault.rgraph.json"
    std::string name;      // "vault"  (file name up to the first '.')
    std::string folder;    // "scripts/doors"
    GraphInfo info;
    int users = 0;
    std::filesystem::file_time_type modified{};
};
// Every *.rgraph.json under <root>/scripts (or under root when there is no scripts folder), folders starting with '.' skipped,
// sorted by rel case-insensitively; users counted with graphUsers(values, rel).
std::vector<GraphEntry> graphCatalog(const std::filesystem::path& root, const std::vector<std::string>& graphValues);
// Entries whose rel contains `search` case-insensitively (empty = all).
std::vector<GraphEntry> filterCatalog(const std::vector<GraphEntry>& all, const std::string& search);
// A file name made of [a-z0-9_] from `text` (lower case, other characters → '_', collapsed, trimmed); "graph" when empty.
std::string graphFileName(const std::string& text);
// "<folder>/<name>.rgraph.json", with "_2", "_3" ... added to name until neither that graph nor its .g.rscript exists under root.
std::string uniqueGraphPath(const std::filesystem::path& root, const std::string& folder, const std::string& name);
// The default name of a new graph: graphFileName(targetname), else "<map>_logic" (map = the map file name up to the first '.'),
// else "logic".
std::string defaultGraphName(const std::string& targetname, const std::string& mapPath);
// Copies <root>/from to <root>/to with a new document id (a new UUID) and name; false + error when from cannot be read or to exists.
bool duplicateGraphFile(const std::filesystem::path& root, const std::string& from, const std::string& to, std::string* error);
// Renames <root>/from to <root>/to and its .g.rscript (when present) to match; false + error when to exists or from is missing.
bool renameGraphFiles(const std::filesystem::path& root, const std::string& from, const std::string& to, std::string* error);
}
```

### 2. `ui/graph_picker.{h,cpp}` — `class GraphPicker : public QDialog`

`GraphPicker(const QString& root, std::vector<graph::GraphEntry> entries, const QString& title, const QString& current, QWidget* parent)`:
- window title = `title` (MainWindow passes `Choose a graph for <classname> "<targetname>"`, or without the quoted name);
- a search `QLineEdit` ("graphSearch"); a `QTreeWidget` ("graphList", columns Name, Folder, Variables, Used, State, Modified;
  State text from `graphStatusText` but only its first part: "compiled", "out of date", "not compiled", "cannot be read");
  the current graph selected; double-click = Use;
- a preview `QLabel` ("graphPreview") for the selected entry: "<variables> variables (<exposed> exposed) · used by N entities" or
  the error of a broken graph;
- buttons: "+ New graph" ("graphNew"), "Open in editor" ("graphOpen"), "Cancel", "Use graph" ("graphUse", default);
  "Use" and "Open" are disabled without a selection;
- right-click menu on the list: "Duplicate" ("graphDuplicate"), "Rename…" ("graphRename"), "Reveal in Explorer"
  ("graphReveal") — build it in a public `QMenu* contextMenuFor(const graph::GraphEntry&)` so tests read it without running it;
- the dialog does not edit anything itself: `enum class Choice { None, Use, Open, New, Duplicate, Rename }`, `Choice choice() const`,
  `QString chosen() const` (the selected rel), and `void setSearch(const QString&)`, `int rowCount() const` for tests. New /
  Duplicate / Rename set the choice and accept; MainWindow does the work and may reopen the picker.

### 3. MainWindow (new file `ui/main_window_graphs.cpp`, declared in main_window.h)

- `bool useGraph(const std::string& entityId, const std::string& key, const std::string& rel)` — one undo step "Set graph"
  (`setKeyvalue`), status "Graph: <rel>".
- `std::optional<std::string> newGraphFor(const std::string& entityId, const std::string& key, const std::string& name = {})` —
  name defaults to `defaultGraphName(targetname of the entity, document()->path)`; path `uniqueGraphPath(root, "scripts", name)`;
  refuses (status message, nullopt) without a game folder, or when the graph panel is dirty without a file path; saves a dirty
  panel that has a path first; `graphPanel()->newGraph()` then `saveFile(<root>/<path>)`; creates the folder when missing; sets the
  key (one undo step "New graph"); shows the graph dock (the panel already holds the new graph). Returns the rel.
- `std::optional<std::string> duplicateGraph(const std::string& rel)` — `uniqueGraphPath` of `<name>_copy` in the same folder,
  `duplicateGraphFile`; status message; no document change.
- `bool renameGraph(const std::string& rel, const std::string& newName)` — `to` = same folder + `graphFileName(newName)`;
  `renameGraphFiles`; then every entity of the document whose keyvalue on any key equals `rel` and whose class defines that key
  with type "graph" — or, simpler and acceptable, any key named "graph" — gets the new path: chained `setKeyvalue`, ONE undo step
  "Rename graph"; if the graph panel has that file open, reopen it from the new path; status message
  "Renamed to <to>; other maps that use <rel> are not changed".
- `void chooseGraph(const std::string& entityId, const std::string& key)` — builds the catalog (graph keyvalues of the document),
  runs `GraphPicker::exec()` in a loop: Use → `useGraph`; Open → `openGraph`; New → `newGraphFor`; Duplicate → `duplicateGraph`
  then reopen the picker with the copy selected; Rename → ask the new name with `QInputDialog::getText` then `renameGraph` and
  reopen; Cancel → stop. (This one function is not unit-tested: it runs modal dialogs.)
- Details "choose:<label>" calls `win_.chooseGraph(<entity id of the row>, <key>)` instead of opening AssetPicker. Find how the
  row knows its entity / key (look at `tools::DetailsEdit` of the row: it carries the entity id(s) and key for keyvalue edits); if
  the row edits several entities, keep the AssetPicker behaviour for that case.

## Tests (doctest, offscreen `native_tests`, no visible windows, never `exec()` a dialog)

New file `native/tests/test_ui_graph_picker.cpp` (add to native_tests); names start with `graph picker:`.
- Catalog: a temp game folder with scripts/a.rgraph.json (2 variables, a newer a.g.rscript), scripts/doors/vault.rgraph.json
  (no script), scripts/.hidden/x.rgraph.json, scripts/notes.json: `graphCatalog(root, {"scripts/a.rgraph.json",
  "scripts/a.rgraph.json"})` → 2 entries sorted, a: Compiled, variables 2, users 2; vault: NotCompiled, folder "scripts/doors";
  `filterCatalog(..., "door")` → 1.
- Names: `graphFileName("Vault Logic!")` == "vault_logic"; `graphFileName("")` == "graph"; `uniqueGraphPath(root, "scripts", "a")`
  == "scripts/a_2.rgraph.json"; `defaultGraphName("", "maps/e1m1.map.json")` == "e1m1_logic"; `defaultGraphName("Door 1", "")` ==
  "door_1".
- Files: `duplicateGraphFile` makes a file with a different `id` and the same variables; `renameGraphFiles` moves the graph and its
  `.g.rscript`; renaming onto an existing file fails with an error.
- Picker: `GraphPicker` with the catalog and current "scripts/a.rgraph.json": `rowCount()` 2, `chosen()` the current one;
  `setSearch("vault")` → 1 row; `contextMenuFor(entry)` has actions "graphDuplicate", "graphRename", "graphReveal".
- MainWindow (a window with definitions, pattern of `WithDefs` in tests/test_ui_context_menu.cpp:196 — do not edit that file — with
  a `logic_graph` class whose key is `<graph key="graph" .../>`, and one logic_graph entity with targetname "vault"):
  `newGraphFor(id, "graph")` returns "scripts/vault.rgraph.json", the file exists and loads with `rgraph::Document::Load`, the key is
  set, one undo removes the key again (the file stays); `useGraph` sets another path in one undo step; with two entities naming
  "scripts/a.rgraph.json", `renameGraph("scripts/a.rgraph.json", "b")` renames the file and both keys to "scripts/b.rgraph.json" in
  ONE undo step.

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/third_party/**`, `native/src/app/**`. In `native/src/graph/**` only add graph_catalog files (no changes to other graph
  files).
- Keep the file style (plain-sentence comments). Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change
  system settings, environment variables or the registry; do not touch G:\Qwen. Never run the compiler by hand; only
  build_native.bat. Do not create files outside native/.
- Build once you are done editing a group of files. If `native\build\mapeditor_native.exe` is locked, rename it to
  `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_graph_picker.cpp,*test_ui_graph_key.cpp,*test_ui_asset_field.cpp,*test_graph.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "graph picker*" 5` → exit 0
