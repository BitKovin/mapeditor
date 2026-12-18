# DX.18a — Prefab instances update while they are dragged (executor spec)

Plan: `native_rewrite/15_DEVELOPER_EXPERIENCE.md` §5.3 ("Prefabs react late"). Goal: moving / turning a prefab instance with the
gizmo updates it during the drag, like a brush, instead of only when the drag stops.

## Facts about the current code

- `MainWindow::updatePrefabs()` (native/src/ui/main_window_document.cpp:329) runs after every document version (history listener,
  native/src/ui/main_window.cpp:206-219). Each call does `const uint64_t serial = ++expandSerial_;` and starts a background job
  (`runBackground(work, done)`, main_window_document.cpp:165) that calls `prefabResolver_->expand(*version)`. The done callback runs on
  the UI thread (drained by `completedTimer_`, every 25 ms) and **throws the result away when `serial != expandSerial_`**. During a
  gizmo drag every mouse move is a new version, so every result is discarded and the instance only catches up when the drag stops.
  Many expansions are also queued on the pool at once.
- When a result is applied: `expansion_ = *result; emit prefabExpansionChanged();`. The handler (main_window.cpp:221-235) submits a
  ChangeSet with **every** instance of the document (`ce.instance = id; ce.kinds = doc::Prefab;`) to `submitScene`.
- `doc::Expansion` (native/src/doc/prefabs.h:85): `documentVersion`, `instances` (one `std::shared_ptr<const InstanceExpansion>` per
  instance of the version, in document order; `InstanceExpansion::instanceId`). `PrefabResolver::expand` reuses the cached
  `InstanceExpansion` object (same pointer) for an instance whose node and files did not change, so pointer equality means "unchanged".
- Consumers find instances by `instanceId`, not by position (scene builder, outliner, tests).
- `runBackground` runs work and done at once when `services_.jobs` is null (most offscreen tests); with a `base::JobPool` the done
  callback only runs from the event loop.
- `pollPrefabs()` (same file) handles files changed on disk; leave its behaviour as it is.

## What to build

1. **Pure helpers in native/src/doc/prefabs.{h,cpp}** (namespace `native::doc`):
   - `std::vector<std::string> instanceIds(const Expansion& e);` — the instance ids in order.
   - `std::vector<std::string> changedInstances(const Expansion* before, const Expansion& after);` — the ids of `after`'s instances
     whose `InstanceExpansion` pointer differs from `before`'s for the same id, or that `before` does not have, plus the ids `before`
     has and `after` does not (removed). `before == nullptr` → every id of `after`.
2. **One expansion at a time, newest wins without starving** (main_window_document.cpp `updatePrefabs`, members in main_window.h):
   - New members: `bool expandRunning_ = false; bool expandAgain_ = false; uint64_t expandsStarted_ = 0;` and a public read-only
     test hook `uint64_t prefabExpansionsStarted() const { return expandsStarted_; }`.
   - Keep the early-return branches (no document / no instances) as they are, but they also set `expandAgain_ = false`.
   - If `expandRunning_` is true: set `expandAgain_ = true` and return (no second job).
   - Otherwise start the job as today (`++expandsStarted_`, `expandRunning_ = true`). In the done callback: `expandRunning_ = false`;
     the result is **applied if** it is for the current document version, **or** its `instanceIds` equal the ids of the current
     document's instances in the same order (an instance moved or edited, none added or removed). Otherwise it is not applied.
     Applying = compute `changedInstances(expansion_.get(), *result)` into a new member `std::vector<std::string> expansionChanged_`,
     then `expansion_ = result`, `emit prefabExpansionChanged()`, then the problems loop as today.
     After that, if `expandAgain_` or the result was not for the current document version: `expandAgain_ = false;` and call
     `updatePrefabs()` again (for the newest version).
   - Remove `expandSerial_` if nothing else needs it (the `!document_` branch used it to cancel; with the new rule a result whose
     version is not current and whose ids differ is not applied anyway — check that closing the document while an expansion runs
     still leaves `expansion_` null: in the done callback, do nothing but `expandRunning_ = false` when `document_` is null).
3. **Rebuild only what changed** (main_window.cpp handler of `prefabExpansionChanged`): the ChangeSet lists only the ids in
   `expansionChanged_` (for an id still in the document: `before`/`after` = its origin as today; for a removed id: skip it, the
   history change already removed its objects). If the list is empty, do not submit. `pollPrefabs` emits `prefabExpansionChanged`
   too: before it does, it sets `expansionChanged_` with `changedInstances(old, new)`, so files changed on disk still rebuild their
   instances.

## Tests (doctest, offscreen `native_tests`, no visible windows)

New file `native/tests/test_ui_prefab_drag.cpp` (add to native_tests in native/CMakeLists.txt); names start with `prefab drag:`.
Copy the small helpers you need from tests/test_gui_document.cpp (Assets, docServices, waitUntil) into the new file instead of
including that file (it is a GUI test; never edit or run it). Use prefab files from `NATIVE_CORE_ASSETS_DIR "/prefabs"` copied into a
temporary assets root as that test does. Never call `window.show()`.
- Pure: `changedInstances(nullptr, e)` lists every id; with a second Expansion that reuses one pointer and replaces another, only the
  replaced one is listed; an id only in `before` is listed; `instanceIds` keeps the order.
- With a `base::JobPool jobs(2)` in the services: add an instance (commit), wait until it is expanded. Then commit 10 versions in a
  row that each move the instance by 16 units on x (`doc::VersionEditor::replaceInstance` with a changed `origin` + `window.commitEdit`), **without processing events between
  them**. Record `prefabExpansionsStarted()` before the 10 commits; right after them, it grew by at most 1. Then `waitUntil` the
  expansion's entity of our instance has the final origin (the expansion is for the newest version); afterwards, the started count
  grew by at most 2 in total, and `prefabExpansionChanged` was emitted at least once before the final expansion (connect a counter
  that records `prefabExpansion()->documentVersion` on each signal: at least one recorded version is older than the final one, i.e.
  an intermediate result was applied, not discarded).
- Without a job pool (`services.jobs = nullptr`): adding an instance and moving it updates `prefabExpansion()` at once (the
  synchronous path still works).
- Removing the instance while it is expanded: after the expansion settles, `prefabExpansion()` has no instance with that id.

Do not edit or delete existing test cases.

## Constraints

- Do not touch `render/`, `scene/`, shaders, `core/` (including `core/assets/**`), `native_rewrite/**`, `native/assets/**`,
  `native/third_party/**`, `native/src/app/**`, `native/src/graph/**`, `native/src/tools/**`.
- Keep the file style (plain-sentence comments; update the comment above `prefabExpansion()` in main_window.h if it changes meaning).
  Do not commit. Do not run `native_gui_tests`. Never kill processes. Do not change system settings, environment variables or the
  registry; do not touch G:\Qwen. Never run the compiler by hand; only build_native.bat. Do not create files outside native/.
- Build once you are done editing a group of files. If `native\build\mapeditor_native.exe` is locked, rename it to
  `mapeditor_native.old.exe` and build again.

## Acceptance (run from F:\Git\mapeditor)

1. `cmd /c "F:\Git\mapeditor\build_native.bat" Release` → exit 0
2. `native\build\native_tests.exe -sf="*test_ui_prefab_drag.cpp,*test_doc_prefabs.cpp,*test_tools_outliner.cpp,*test_tools_details.cpp,*test_ui_prefabize.cpp,*test_tools_prefab_preview.cpp"` → exit 0
3. `py -3.12 -I C:/Users/bogda_/AppData/Local/Temp/claude/s/661715702625/scratchpad/check_min_cases.py "prefab drag*" 4` → exit 0
