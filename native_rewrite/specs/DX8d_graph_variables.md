# DX.8d — Typed "Graph variables" rows in Details (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §4.3 ("Exposed variables become typed rows"). Goal: an entity whose graph key
names a readable graph shows a **"Graph variables"** section with one typed row per exposed variable of that graph (checkbox,
integer, number, text), the graph's default shown when the entity does not override it, a reset button that removes the override,
and the `var_*` keys the graph no longer has listed as **stale** with a remove button.

## Facts about the current code

- Today `var_<symbol>` keyvalues are written as plain text by *Place in level* (graph_panel.cpp:1950:
  `if (v.expose && !v.defaultText.empty()) kv.emplace_back("var_" + v.symbol, v.defaultText);`) and show in Details under
  "Other keyvalues" as `RowKind::KeyValue` rows (tools/details.cpp:420-440).
- **The game reads them** (SdlWasmEngine `LogicGraph::ApplyVariable`): bool ← `"1"` or `"true"`; float / double ← `strtof` /
  `strtod`; string ← the text as is; int ← `strtoll`. Other types (vec3, Entity, arrays) are not read from keyvalues yet.
  Keep these formats: bool writes "1" / "0" (`Kind::KeyvalueBool` already does), numbers through `Kind::KeyvalueNumber`
  (`formatNumber`), strings unquoted.
- Graph variable types (graph_panel.cpp:131): "bool", "int32", "int64", "float", "double", "string", "vec3", "Entity", and arrays
  "int32[]", "float[]", "string[]", "bool[]", "Entity[]". `rgraph::Variable { symbol, type, defaultText, expose }`; `defaultText` is
  an rscript expression ("" = the type's zero value; a string default is quoted, e.g. `"hello"`).
- `tools::DetailsContext` (tools/details.h:115) is filled by ui/details_panel.cpp:160-172, then `tools::buildDetails(ctx)`.
  The tools module does NOT link rgraph; the ui and graph modules do. `graph::graphInfo(root, rel)` (graph/graph_info.h) exists;
  reading a document: `rgraph::Document::Load(text, doc, &err)`.
- Row kinds (tools/details.h:66): `Check` (edit `Kind::KeyvalueBool`, field `checked`), `Integer` / `Real` (edit
  `Kind::KeyvalueNumber`, `value` text, optional `min/max/step`), `Text` (edit `Kind::Keyvalue`), `Section`, `Note`, `KeyValue`.
  `DetailsRow::changed` draws a row as overridden; `reset` + `resettable` + `resetLabel` give the reset button; `reset.remove = true`
  removes the key. `applyDetailsEdit` with `Kind::KeyvalueNumber` clamps only when the class defines the key (it will not for var_
  keys) — fine.
- Graph keys: `FieldKind::Graph` (tools/properties.h) for `.ent` keys of type "graph" (DX.8a).

## What to build

1. **tools/details.h**: `struct GraphVar { std::string symbol, type, defaultText; };` and in `DetailsContext` a provider
   `std::function<std::optional<std::vector<GraphVar>>(const std::string& rel)> graphVars;` — the EXPOSED variables of the graph
   file `rel`, nullopt when it cannot be read (missing / broken); unset provider = feature off.
2. **tools/details.cpp** (entity form, single entity, not read-only instance parts — follow how the typed keys are built): when
   the provider is set and the class has a `FieldKind::Graph` key whose value is not empty and the provider returns variables:
   - a `Section` row "Graph variables" after the class's typed keys (before "Other keyvalues"); if the graph has no exposed
     variables, a `Note` "The graph has no exposed variables".
   - one row per variable, label = symbol, tip = "<type> variable of <rel>", key `var_<symbol>`:
     bool → `Check` (checked from the keyvalue when set, else from the default: "true" or "1" → checked);
     int32 / int64 → `Integer` (step 1); float / double → `Real`; string → `Text` (default shown without the surrounding quotes);
     vec3, Entity and arrays → `Text` with tip "<type> variable of <rel> (the game does not read this type from keyvalues yet)".
     `value` = the keyvalue when set (and `changed = true`), else the default (`changed = false`). Reset: `reset = edit`,
     `reset.remove = true`, `resettable` = the key is set, `resetLabel` = "Back to the graph's default (<default>)".
   - stale keys: every `var_*` keyvalue whose symbol is not among the variables → after a `Section` "Stale graph variables", a
     `KeyValue` row (label = the key, tip "<rel> has no variable <symbol>", reset removes it, resetLabel "Remove the key").
   - the `var_*` keys shown in these two sections are not repeated under "Other keyvalues".
   - when the provider returns nullopt (graph missing or broken), nothing changes: `var_*` keys stay under "Other keyvalues".
3. **ui/details_panel.cpp**: set `ctx.graphVars` to a lambda that reads `<assetsRoot>/<rel>` with `rgraph::Document::Load` and
   returns the exposed variables (nullopt when the game folder is empty, the file is missing or does not load). A small cache keyed
   by (rel, file modification time) inside the panel is fine but optional.

## Tests (doctest, offscreen `native_tests`, no visible windows)

New file `native/tests/test_ui_graph_vars.cpp` (add to native_tests in native/CMakeLists.txt); names start with `graph vars:`.
- Pure (tools only, provider as a lambda returning fixed variables): a document with a `logic_graph`-like class whose key `graph`
  has type "graph" (load an `.ent` text through the same API the other details tests use, or build `core::EntityDefinitions` in
  code), an entity with `graph` = "scripts/a.rgraph.json", `var_speed` = "2.5", `var_old` = "1"; provider returns
  {speed float "1.0"}, {open bool "true"}, {count int32 ""}, {label string "\"door\""}, {pos vec3 ""}:
  the form has a Section "Graph variables" and rows speed (Real, value "2.5", changed), open (Check, checked, not changed),
  count (Integer), label (Text, value "door"), pos (Text, tip mentions "does not read"); a Section "Stale graph variables" with a
  KeyValue row "var_old"; neither `var_speed` nor `var_old` appears under "Other keyvalues".
- Provider returning nullopt → no "Graph variables" section and `var_speed` is a KeyValue row as before.
- Edits: `applyDetailsEdit` of the open row with checked false writes `var_open` = "0"; of speed with 3 writes "3"; the reset of
  speed removes `var_speed`.
- UI (offscreen MainWindow with a game folder in a QTemporaryDir holding `entities.ent` and a graph file written with
  `rgraph::Document` (one exposed float variable `speed`, default "1.5", one non-exposed), pattern of `WithDefs` in
  tests/test_ui_context_menu.cpp:196 — do not edit that file): selecting the entity, `window.details()` shows a widget for the
  speed row (find it by objectName "row:speed" or the number editor the panel makes for Real rows) and no row for the non-exposed
  variable.

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/third_party/**`, `native/src/app/**`, `native/src/graph/**`.
- Keep the file style (plain-sentence comments). Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change
  system settings, environment variables or the registry; do not touch G:\Qwen. Never run the compiler by hand; only
  build_native.bat. Do not create files outside native/.
- Build once you are done editing a group of files. If `native\build\mapeditor_native.exe` is locked, rename it to
  `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_graph_vars.cpp,*test_tools_details.cpp,*test_ui_graph_key.cpp,*test_ui_graph_picker.cpp,*test_ui_asset_field.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "graph vars*" 4` → exit 0
