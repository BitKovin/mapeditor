# DX.6 — Asset field: game-folder picker, missing mark, drop, reveal (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.1. Goal: an `asset` / `model` key in Details has a "…" button that opens a
picker of the files under the game folder, the field shows when its file does not exist, a file dropped from Explorer fills it,
and its right-click menu can reveal / open the file. Out of scope here (later): model thumbnails, the `.ent` `filter` / `root`
attributes (a core parser change), copying an outside file into the game folder.

## Facts about the current code

- `tools/properties.h:18` `enum class FieldKind { Ref, Asset, ... }`; `fieldKind(type, hasItems)` (properties.cpp:59) maps the `.ent`
  types "asset" and "model" to `FieldKind::Asset`.
- `tools/details.cpp:188`: `case FieldKind::Asset: r.kind = RowKind::Asset; return r;` (the row is built from a `core::EntKey k`
  with `k.key` (the key name) and `k.type`). `tools::DetailsRow` is in tools/details.h:78 (fields `label, tip, value, readOnly,
  edit, reset, ...`). It does not carry the key's type.
- `ui/details_panel.cpp:403-430`: `RowKind::Text` and `RowKind::Asset` share one branch: a plain `QLineEdit` (objectName from
  `objectNameOf(row)`), `editingFinished` → `apply(r.edit, v)` with `v.text` (one undo step through `DetailsPanel::apply`,
  details_panel.cpp:170), plus an optional reset button. The panel holds `MainWindow& win_`; `win_.assetsRoot()` is the game folder
  (std::string, "" when none).
- In `core/assets/entities.ent` model keys look like `<model key="model" ...>` and `misc_model` has
  `<asset key="model_path" ...>` (an .obj).
- Offscreen tests reach the panel through `window.details()` (ui/main_window.h:683). A window with entity definitions:
  see `struct WithDefs` in tests/test_ui_context_menu.cpp:196 (writes `entities.ent` into a QTemporaryDir, `setAssetsRoot`,
  `loadEntityDefinitions()`, `setDocument(...)`). Copy that pattern (do not edit that file).
- New .cpp/.h files go into the module lists of `native/CMakeLists.txt` (`native_module(tools SOURCES ...)` line 219,
  `native_module(ui SOURCES ...)` line 223); a new test file goes into `add_executable(native_tests ...)` (line 249).

## What to build

### 1. `tools/asset_picker_model.{h,cpp}` (no Qt; std::filesystem)

```cpp
namespace native::tools {
// The file extensions an asset key accepts (lower case, with the dot); empty = every file. Model keys (type "model", or the key
// "model", or a key ending in "model_path") → {".obj", ".gltf", ".glb"}.
std::vector<std::string> assetExtensions(const std::string& type, const std::string& key);
// `file` relative to `root` with '/' separators ("models/props/crate.obj"); nullopt when it is not inside root (compare
// weakly_canonical paths; case-insensitive on Windows is not needed).
std::optional<std::string> gameRelative(const std::filesystem::path& root, const std::filesystem::path& file);
// True when `value` is empty or names a regular file under root (root / value). False when root is empty and value is not.
bool assetExists(const std::filesystem::path& root, const std::string& value);
// Every file under root (recursive, folders whose name starts with '.' skipped) whose extension is in `exts` (case-insensitive;
// empty = all) and whose relative path contains `search` (case-insensitive; empty = all); relative '/' paths sorted
// case-insensitively; at most `limit` entries.
std::vector<std::string> listAssets(const std::filesystem::path& root, const std::vector<std::string>& exts,
                                    const std::string& search, size_t limit = 5000);
}
```

### 2. `tools::DetailsRow`

Add `std::string assetType, assetKey;` (Asset rows: the `.ent` type and key name). Set them in details.cpp's `FieldKind::Asset`
case from `k.type` / `k.key`.

### 3. `ui/asset_picker.{h,cpp}`

`class AssetPicker : public QDialog` — `AssetPicker(const QString& root, const std::vector<std::string>& exts, const QString& current, QWidget* parent)`:
- title "Pick a file from the game folder"; a search `QLineEdit` (objectName "assetSearch", placeholder "Search"), a `QListWidget`
  (objectName "assetList") filled from `listAssets(root, exts, search)` and refilled on every search edit; the current value's item is
  selected and scrolled to; a "Browse…" button (objectName "assetBrowse") opening `QFileDialog::getOpenFileName` at the game folder;
  a file outside the game folder is refused: a label (objectName "assetError") says
  "That file is outside the game folder (<root>). Put it under the game folder first." and the dialog stays open;
  OK / Cancel (`QDialogButtonBox`); a double-click on an item accepts.
- `QString chosen() const` (the selected relative path, or the browsed file made relative); `void setSearch(const QString&)` for tests.
- When root is empty the list is empty and the error label says "No game folder is set (Settings)".

### 4. Details asset row (ui/details_panel.cpp)

Give `RowKind::Asset` its own branch (Text keeps the current one unchanged):
- The same `QLineEdit` behaviour as now (editingFinished → one undo step), plus a `QToolButton` "…" (objectName
  `"browse:" + label`, tooltip "Pick a file from the game folder") that opens `AssetPicker` with
  `tools::assetExtensions(row.assetType, row.assetKey)` and the current text; on Accepted with a non-empty `chosen()` different from
  the value: set the field's text and `apply(r.edit, v)` (one undo step).
- Missing mark: when `!tools::assetExists(win_.assetsRoot(), row.value)`: `e->setProperty("missing", true)`, a red border style
  on that one field (`e->setStyleSheet("QLineEdit { border: 1px solid #d0473f; }")`) and the tooltip
  "File not found in <game folder>"; else the tooltip is the full path under the game folder.
- Drop: the field accepts drags with file URLs (an event filter on the line edit for DragEnter / Drop): the first local file
  made game-relative with `gameRelative` fills the field and applies (one undo step); a file outside the game folder is refused
  with `win_.statusBar()->showMessage("<file> is outside the game folder", 5000)`. Text drops keep the default behaviour.
- Context menu: the line edit's standard menu (`createStandardContextMenu`) plus a separator, "Reveal in Explorer" (objectName
  "assetReveal": `QProcess::startDetached("explorer", {"/select,", QDir::toNativeSeparators(full)})`) and "Open" (objectName
  "assetOpen": `QDesktopServices::openUrl(QUrl::fromLocalFile(full))`), both enabled only when the file exists. Build the menu in
  a separate public function `QMenu* assetContextMenu(QLineEdit* field, const QString& fullPath)` (static or free, in the panel)
  so a test can read its actions without running them. Tests must never trigger Reveal / Open.

## Tests (doctest, offscreen `native_tests`, no visible windows, never `exec()` a dialog)

Names start with `asset field:`. Put them in a new file `native/tests/test_ui_asset_field.cpp` (add it to native_tests in
CMakeLists.txt), with a `services()` helper like the other test_ui_* files.
- Model: `assetExtensions("model", "model")`, `("asset", "model_path")` → the 3 model extensions; `("asset", "sound")` → empty.
  `gameRelative(root, root/"models/a.obj")` == "models/a.obj"; a file outside root → nullopt. `assetExists`: "" → true; an existing
  file → true; a missing one → false. `listAssets` over a temp tree {models/a.obj, models/b.GLB, models/c.txt, .git/x.obj,
  sounds/s.wav}: model exts → {"models/a.obj", "models/b.GLB"}; search "b" with model exts → {"models/b.GLB"}; all → 4 entries
  (.git skipped).
- Picker: `AssetPicker` on that tree with model exts and current "models/b.GLB": "assetList" has 2 items, the selected one is
  "models/b.GLB"; `setSearch("a")` → 1 item; `chosen()` returns the selected item's text.
- Details: a window with definitions (pattern of WithDefs) where a point class has `<model key="model" name="Model" value="" />`,
  one entity of it selected, `model` set to "models/missing.obj": the Details panel has a `QToolButton` named "browse:Model" (or the
  row's label) and the asset `QLineEdit` has property "missing" == true; after creating `models/here.obj` under the game folder and
  setting the key to "models/here.obj" (through the line edit's text + `editingFinished`), the rebuilt field has no "missing"
  property (or false) and undo restores "models/missing.obj".
- `assetContextMenu(field, existingFile)` has actions named "assetReveal" and "assetOpen", enabled; with a missing file both are
  disabled.

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/src/graph/**`, `native/third_party/**`, `native/src/app/**`.
- Keep the file style (plain-sentence comments). Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change
  system settings, environment variables or the registry; do not touch G:\Qwen.
- Build once you are done editing a group of files (a header change can take a long build). If
  `native\build\mapeditor_native.exe` is locked, rename it to `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` (full path: this machine sets NoDefaultCurrentDirectoryInExePath) → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_asset_field.cpp,*test_tools_details.cpp,*test_tools_properties.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "asset field*" 4` → exit 0
