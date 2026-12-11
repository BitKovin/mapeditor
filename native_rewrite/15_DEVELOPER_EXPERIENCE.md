# 15 — Developer experience: feedback, typed properties, graphs as assets

Status: **plan, waiting for the user's answers in §10.** Nothing here is implemented yet.

The user's report (2026-12-11), in their words: *the cursor doesn't change in draw shape mode; generally it really lacks
feedback; the asset variable type doesn't come with the ability to pick a file; logic_graph isn't natural to place on a
level: make a variable type for node graphs that opens a new window to either select an existing graph or create a new one.*

This document is the feature audit behind that report and the task plan. Added the same day: place an entity with a right-click
on the level, grouped by the first `_` of the class name (§5.1), and Unreal-style graph snapping that keeps Exec wires
straight (§5.2). It sits next to `14_UI_REDESIGN.md`: plan 14 is
about **layout** (fewer panels, a toolbar, viewport headers); this plan is about **what the editor tells you while you work**
and **how a level designer gets content (files, graphs) into a level**. Open plan-14 tasks (T14.5 to T14.12, T14.14) are
not repeated here; §9 says where the two plans meet.

---

## 1. How the audit was done

- Read the code paths of every tool, panel and property editor (`native/src/ui`, `native/src/tools`, `native/src/graph`,
  `render/viewport_window.cpp`), the entity definitions (`core/assets/entities.ent`) and the old Shell UI (`shell/src/ui`)
  for features that existed there.
- Counted patterns that decide how feedback feels: cursor changes, hover states, transient vs permanent messages, modal boxes.
- Not done yet: a hands-on pass in the running editor with screenshots (§8, DX.0). Statements marked *(verify)* come
  from the code only.

---

## 2. Feature inventory

Legend: ✅ good · 🟡 exists, with gaps · 🔴 missing or broken · P1 = hurts every session, P2 = hurts often, P3 = polish.

| Area | State | What exists | Gap | Prio |
|---|---|---|---|---|
| Tool cursors | 🔴 | Only `Qt::BlankCursor` for fly mode (`render/viewport_window.cpp:154`) and the drag-spawn copy cursor | No tool sets a cursor: Box, Clipper, Decal, Measure, Knife, gizmo hover, face drag handles, pan / orbit all show the arrow | P1 |
| Tool explanation | 🟡 | Status-bar hint field built from the keymap; `setTool` shows a one-line explanation (`main_window_box.cpp:41`) | The explanation is a `showMessage` that disappears after a few seconds; `statusBox()` replaces it with just "Box tool" for 2 s | P1 |
| Pre-draw marker (Box / Decal / Clipper) | 🔴 | `boxPreviewLines` once the first press happened | Before the first press nothing shows where the box will start or which grid point it snaps to | P1 |
| Hover highlight (preselection) | 🔴 | Gizmo axis hover, mesh knife / loop-cut hover | Brushes, entities, faces under the pointer are not highlighted before a click; you only learn what you hit after clicking | P1 |
| Pointer position | 🔴 | — | No world / snapped coordinates in the status bar; nothing in 2D views says which grid cell the pointer is in | P2 |
| Live dimensions while drawing / scaling | 🟡 | Size labels on the selection (`scene/size_labels`) | *(verify)* whether the box preview and a running scale show W×D×H live | P2 |
| Action results | 🟡 | 112 `statusBar()->showMessage` calls, Messages dock (U14), History dock | Messages vanish (2–6 s) and sit at the far left, away from the pointer; undo / redo say nothing; "why nothing happened" (no brush for the clipper, nothing to paste) is often a short status line | P2 |
| Modal boxes | 🟡 | 31 `QMessageBox` uses | Plan 14 T14.8 (toasts) not done; graph open / save errors are modal | P2 |
| Asset keys (`asset`, `model`) | 🔴 | `FieldKind::Asset` → plain `QLineEdit` (`ui/details_panel.cpp:403`) | **Regression**: the Shell had a "…" browse button that opened a game-folder file picker (`shell/src/ui/properties.ts:91`). No browse, no "file missing" mark, no preview, no drag-in | P1 |
| Colour keys | ✅ | colour row with `QColorDialog` | — | — |
| Entity references (`target`) | ✅ | picker row with the level's names | — | — |
| Spawnflags | ✅ | checkboxes from `<flag>` | — | — |
| `array` keys | 🔴 | falls through to `FieldKind::Text` | A multi-line value (`requiredKeys`, 2 classes) is edited in a one-line field | P3 |
| Graph keys | 🔴 | `logic_graph.graph` is a `<string>`; exposed graph variables are written as raw `var_<symbol>` keyvalues | No graph field type, no picker, variables untyped in Details (§4) | P1 |
| Placing a logic graph | 🟡 | Graph dock → *Place in level* saves the graph and spawns `logic_graph` (`graph_panel.cpp:1823`, `main_window_panels.cpp:92`) | Backwards from every other entity: you must open the Graph dock first; an entity placed from Place / Shift+A has an empty `graph` key and no way to fill it except typing a path | P1 |
| Add entity at the pointer | 🔴 | Place panel + drag (T13.4); right-click menu has *Make entity* for brush classes of a selection only | No way to put a point entity where you right-click; the class list is flat (Place) | P1 |
| Graph canvas snapping | 🔴 | Canvas draws a 15 / 150 px grid | Nodes never snap; pin pitch 26 px and header-dependent pin heights (40 / 54 px) mean Exec wires are almost never straight | P1 |
| Graph editor window | 🟡 | Graph dock floats itself as 1100×720 when opened in a narrow column | Not its own window; one graph at a time; the level graph and entity graphs share it | P2 |
| `.ent` errors | 🟡 | Parser warns about duplicate / nameless classes | A mismatched close tag is silently accepted: `misc_model.model_path` is `<asset …>…</string>` (`entities.ent:165`); the key's description runs on until the next tag | P3 |
| Map problems | 🔴 | Graph compile chip, runtime faults on graph nodes | No level check: missing textures / models / graph files, targets naming nothing, keys the class does not define, entities outside the level | P2 |
| Autosave / recovery | 🔴 | Recent files (10) | No autosave, no recovery after a crash (the GPU driver crash in the RT path is known, see project notes) | P2 |
| Save state | 🟡 | `*` in the map field of the status bar | Toolbar Save has no dirty dot (T14.3 "not done") | P3 |
| Discoverability | ✅ | Command palette, hold-F1 key help, rebindable keymap, tooltips with bindings | — | — |

---

## 3. Feedback: what the editor should tell you, and where

Principle: **every state the editor is in is visible at the pointer, every action's result is visible where you looked.**
The status bar is a second place, never the only one.

### 3.1 Cursors (DX.1)

`ViewportWindow` is a `QWindow`, so `setCursor` on it works the same as the fly-mode blank cursor today. One function decides
the cursor from (tool, mode, hover target, running operation); MainWindow calls it from the existing mouse hook and whenever
the tool / gizmo / modal state changes.

| Situation | Cursor |
|---|---|
| Select tool, nothing under the pointer | arrow |
| Select tool, over a selectable object | arrow + small "+" (custom, see below) |
| Box / shape draw, Decal, Clipper (placing points) | crosshair |
| Measure | crosshair with a ruler badge |
| Mesh knife | crosshair with a knife badge |
| Gizmo axis / plane hovered | size-all (move), rotate badge (rotate), diagonal size (scale) |
| Face drag arrow, ortho 2D resize handles | `SizeHor` / `SizeVer` / `SizeFDiag` / `SizeBDiag` by the handle's screen direction |
| Modal G / R / S running | size-all / rotate / scale, same as the gizmo |
| Pan (RMB / MMB drag) | closed hand |
| Fly mode | blank (as today) |
| Drag-spawn from Place | copy (as today) |
| Busy (export, map open) | busy arrow over the viewports only |

Custom cursors are 32×32 pixmaps painted from the T14.2 icon set (crosshair + badge) with an explicit hot spot, cached per
DPI. Nothing in `render/` changes.

### 3.2 A permanent tool line (DX.2)

The left part of the status bar becomes the **tool line**: tool name, what the next click does, and key chips, kept while the
tool is active (not a 2–6 s message). It changes with the tool's step:

- Box: *"Box — click and drag on a surface or the grid · Shift square · Ctrl no snap · Esc cancel"* → after the press
  *"drag the footprint · release, then move for the height"* → *"click to finish · W×D×H 2 × 3 × 1 m"*.
- Clipper: *"click 2 or 3 points · Enter cuts · Shift+Enter keeps both · Esc"* with the count of placed points.
- Transient results (`showMessage`) move to the toast area (§3.5) so they never overwrite the tool line.

The texts come from a pure table in `tools/` (one entry per tool step), so tests can check that each step has a line and that
the key chips follow the keymap.

### 3.3 Draw feedback in the viewport (DX.3)

Line overlays only (the existing `FrameOverlays` / line path that the box preview already uses; no new shader):

- **Snap marker**: with Box / Decal / Clipper active, a small 3D cross at the snapped point under the pointer and, in 2D views,
  the grid cell outlined. It moves in steps, so the user sees the snap.
- **Live dimensions** next to the box preview and during scale: `W × D × H` using the size-label code (*verify* first what
  already shows).
- **Clipper plane preview** before Enter (the kept side tinted, the cut side dim) *(verify what exists)*.

### 3.4 Hover highlight (DX.4, renderer: ask)

In the Select tool the object under the pointer gets a thin outline in a hover colour (faces in face mode, elements in mesh
mode). It reuses the selection outline pass with a second, one-object set, throttled to the mouse-move rate. This touches
`render/selection_outline`, so it needs the user's yes (§10 Q2). The cheaper alternative without renderer work is the cursor
"+" badge (§3.1) plus the hovered object's name in the tool line.

### 3.5 Results and errors near the eye (DX.5, together with T14.8)

- Toasts (T14.8) at the bottom of the **active viewport**, not the window: "Undo: Move 3 brushes", "Clipper needs a brush
  selected", "Saved e1m1.map.json". Errors stay until clicked, the rest fade after 3 s. Every toast is also in Messages.
- Undo / redo always toast their label (History already has the labels).
- A disabled menu entry or toolbar button tells why in its tooltip ("needs 2 brushes selected"): actions get an optional
  `whyDisabled()` next to `enabled()` in the registry.
- Pointer coordinates field in the status bar: world position under the pointer and the snapped one (`12.5, 0, -3 → 12, 0, -3`).

---

## 4. Typed properties: asset keys and graph keys

### 4.1 Asset field (DX.6)

`FieldKind::Asset` gets a real editor, the Shell's behaviour plus what was missing there:

- Text field (still editable) + **"…"** button → a **game-folder asset picker** (not a raw `QFileDialog`): opens at the folder of
  the current value, lists only files under the game folder, filtered by the key's kind (`model` → `.obj .gltf .glb`, `asset`
  → everything unless the `.ent` key has a filter attribute, see below), search field, returns the game-relative path with `/`.
  A file outside the game folder is refused with the reason, or offered to be copied in (§10 Q4).
- **Missing mark**: when the path does not resolve, the field gets the error style and a tooltip "file not found in
  <game folder>". The same check feeds the map problems list (§6.2).
- **Reveal** and **Open** entries in the field's right-click menu (Explorer / default program).
- **Drop**: a file dragged from the Textures / Place / asset picker or from Explorer onto the field fills it (game-relative).
- Model keys show a small thumbnail when one exists (`tools/prefab_preview` already renders model icons for Place).
- `.ent` extension, optional and backwards compatible: `<asset key="sound" filter="*.wav;*.ogg" root="sounds" …>`. Old files
  keep working; the Shell ignores the attributes.

### 4.2 `array` field (DX.7, P3)

A small list editor (one row per line, + / − / reorder) storing the lines joined by `\n`, as the `.ent` examples describe.

### 4.3 Graph field type and the Graph Picker window (DX.8 — the user's request)

**New `.ent` type `graph`.** `logic_graph` becomes:

```xml
<point name="logic_graph" color="0.3 0.7 1" box="-8 -8 -8 8 8 8">
    <graph key="graph" name="Graph" value="">The node graph this entity runs (.rgraph.json in the game data).</graph>
    <string key="targetname" name="Name" />
    ...
</point>
```

Any class can use the type (a door with its own behaviour graph, a trigger with a graph), so the feature is not tied to
`logic_graph`. `FieldKind::Graph` is added in `tools/properties`; the Shell treats the unknown type as text, so old editors
still load the file.

**The Details row** for a graph key:

```
Graph   [ scripts/doors/vault.rgraph.json      ] [Choose…] [Open]
        ● compiles · 3 variables · used by 2 entities
```

- `Choose…` opens the **Graph Picker** window. `Open` opens the graph in the graph editor (disabled while empty).
- The status line under it: compile state (from the generated script beside the graph: compiled / warnings / errors / missing),
  number of exposed variables, how many entities in this level use the same file.
- An entity placed with an empty graph key shows the row in the "needs attention" style and `Choose…` is focused, so placing
  a `logic_graph` from Place or Shift+A leads straight into the picker.

**The Graph Picker window** (a new top-level `QDialog`, not a dock; non-modal is not needed, it returns a choice):

```
┌ Choose a graph for logic_graph "vault_logic" ───────────────────────────┐
│ [search…                         ]                     [ + New graph ]   │
│ ┌ Folders ────┐ ┌ Graphs ───────────────────────────────────────────┐   │
│ │ scripts     │ │ vault           doors/   3 vars  used 2×  ✔  2 d  │   │
│ │  doors      │ │ alarm_loop      doors/   0 vars  unused   ⚠  5 h  │   │
│ │  levels     │ │ ...                                               │   │
│ └─────────────┘ └───────────────────────────────────────────────────┘   │
│ Preview: events it listens to · entities it references · variables      │
│                               [Open in editor]  [Cancel]  [Use graph]   │
└──────────────────────────────────────────────────────────────────────────┘
```

- Lists every `*.rgraph.json` under the game folder's `scripts/` (configurable root), with name, folder, exposed variables,
  how many entities in the open level use it, compile state, modified time. Level graphs (`scripts/levels/<map>`) are shown in
  their own folder and marked "level graph".
- Search over names and folders; double-click or Enter = *Use graph*.
- **+ New graph**: asks for a name (default from the entity's targetname, else `<map>_logic`, made unique), the folder
  (default `scripts/`), creates an empty graph from a template (an event node "On Level Start" so it is not blank), saves it,
  fills the key and **opens it in the graph editor** in one step (one undo step for the key).
- **Duplicate** (right-click) for "same behaviour, different tweak"; **Reveal in Explorer**; **Rename** updates every entity of
  the open level that names the file (one undo step) and warns that other maps are not changed.
- The preview reads the graph file with the existing pure `rgraph` model (`graph/rgraph_model`); no API load needed.

**Graph editor as a window.** `GraphPanel` moves into a `GraphWindow` (top-level, remembers its geometry, title "vault —
Graph"). `Open` and *New graph* show it; the Graph dock stays as an option for people who dock it (§10 Q5). When the window is
open for an entity's graph, the panel's "Place in level" becomes "Assign to selected logic_graph" (or is hidden), so the old
backwards flow is no longer the main one.

**Exposed variables become typed rows.** Today *Place in level* writes `var_<symbol>` keyvalues as plain text. The Details
form reads the graph's variables (name, type, default) and shows a **"Graph variables"** section with the matching field kind
(bool → checkbox, number → number field, vector → three fields, entity → the entity picker, asset → the asset field of §4.1),
default shown greyed, reset button as for other keys. Variables that the graph no longer has are listed as "stale" with a
remove button. Unknown graphs (missing file) fall back to plain keyvalues with the missing mark.

**Tests** (offscreen, `native_tests`): `fieldKind("graph")`; the picker model lists a temp game folder's graphs with use counts
and compile state; *New graph* writes a valid file and sets the key as one undo step; Details shows typed variable rows and an
edit writes `var_<symbol>`; renaming a graph updates every referencing entity; the Shell-compatible `.ent` still parses.

---

## 5. Placing and wiring

### 5.1 Add an entity with a right-click on the level (DX.13 — the user's request, 2026-12-11)

Today a right-click in a viewport opens `objectContextMenu` (`tools/context_menu.cpp`): one flat list of brush tools, groups,
UV, hide and the clipboard, with "Make entity" only for brush classes of a selection. Creating a point entity needs the Place
panel (scroll the tabs, find the class, drag). The new menu puts **Add entity ▸** at the top of the right-click menu, wherever
you click on the level (a surface, an object or empty space), in object mode:

```
Add entity  ▸   Recent: light_point, logic_graph, info_player_start   (last 5, full names)
                ─────────
                func        ▸  door, button, rotating, ...
                info        ▸  player_start, null, ...
                light       ▸  point, spot, sky
                logic       ▸  once, graph
                trigger     ▸  once, multiple, ...
                ─────────
                transformPoint                (no "_": listed on its own)
                ─────────
                More…  Shift+A                (the T14.10 search popup)
─────────
(the existing entries)
```

**Grouping rule** (pure, `tools/context_menu`): split each class name at the **first** `_`; the part before it is the group,
the rest is the label (`func_door_rotating` → *func ▸ door_rotating*). A name without `_` stays at the top level. A group with a
single class is not a submenu: the class is listed under its full name. Groups and labels are sorted case-insensitively; the full
class name and the `.ent` description are the entry's tooltip and status text. Point and brush classes come from the loaded
definitions (`entities.ent` of the game profile), so a new class shows up without code changes.

**Where it lands:**
- The position is the pointer at the **right-button press**, not where the menu was clicked (the menu covers that spot).
- On a surface: the pointer ray's hit (`placementPoint` with the pointer ray, as T13.4 drop-spawn), snapped to the grid in the
  surface plane, the class box resting on the surface (pushed out along the normal by the box's extent).
- In empty space in a perspective view: on the grid plane under the pointer if the ray meets it, else at the placement
  distance used by Place today; in 2D views: the pointer's grid point, the depth axis taken from the view centre (Radiant style).
- Brush classes: with brushes selected, the entry ties them to the class (today's *Make entity*); with none selected, a box brush
  of 1 m (or four grid cells when the grid is larger) is made at the point with the class's default texture.
- The new entity is selected, the Details panel shows it, and it is one undo step ("Add light_point"). A `logic_graph` lands
  with the graph row's *Choose…* focused (§4.3).

**Input:** right-click *without* drag opens the menu (the router already tells the click from the RMB camera drag); the press
position and hit are kept until the menu closes. Not in mesh mode (mesh mode keeps its own menu).

**Tests** (offscreen): the grouping of a list of names (first `_`, single-member groups flattened, names without `_` at the top,
sorting, recent first); `entity.add_at` with a stored hit places the origin on the surface with the box resting on it, selects
it, one undo step; in a 2D view the grid point is used; with brushes selected a brush class makes the brush entity.

### 5.2 Graph canvas snapping that keeps Exec wires straight (DX.14 — the user's request, 2026-12-11)

**Today** nodes are placed at any position, and nothing lines pins up:
- the canvas draws a 15 px fine grid and a 150 px coarse grid (QtNodes `GraphicsView::drawBackground`), but nothing snaps to it;
- pin rows are 26 px apart (`look::kRow`), and the first pin sits at a different height depending on the header: 24 + 3 + 13 =
  **40 px** under a one-line header, 38 + 3 + 13 = **54 px** under a header with a subtitle ("Target is Door"), so even two
  nodes with the same top edge have their Exec pins at different heights;
- the grid step (15) does not divide the pin pitch (26), so snapping the node's corner to the drawn grid would not help.

**How Unreal does it:** the node's position snaps to a 16 px grid and the pin rows of every node fall on that grid, so dragging a
node near another's Exec row lands exactly on it and the wire becomes a straight line; `Q` straightens selected wires.

**Proposal:**
1. **One grid unit G for the canvas = half the pin pitch** (13 px with `kRow` = 26), so every pin row is on a grid line. The fine
   grid is drawn at G and the coarse grid at 8 G, so what you see is what it snaps to. (Alternative: G = 16 and `kRow` = 32, the
   Unreal numbers, which makes nodes about 20 % taller; §10 Q9.)
2. **Snap by the pin, not the corner.** While a node is dragged, its x snaps the left edge to G, and its y snaps so that its
   **anchor pin** lands on a grid line: the Exec input if it has one, else its first Exec output, else its first pin. Nodes with a
   one-line and a two-line header therefore line up their Exec pins when they are on the same row. Reroute (knot) nodes snap
   their centre, comment boxes their edges.
3. **Snap everywhere a node gets a position**: drag (live, the node moves in steps), drop from the side list / palette, paste,
   *Align*, B / D / S + click, Group / Ungroup.
4. **New node from a dragged wire lands straight**: the node is placed so the pin the wire connects to is at exactly the source
   pin's height (and x = source node's right edge + 4 G, snapped), so the new Exec wire is straight from the first moment.
5. **Straighten** (`Q`, Unreal's key; also in the node's and the wire's right-click menu): moves the selected nodes vertically so
   their anchor pin is level with the pin that feeds it; on a chain it walks downstream from the first selected node.
6. **Off switch**: hold `Alt` while dragging for a free position; a *Snap* toggle in the graph tool bar (saved in the user's
   settings, default on).
7. **Existing graphs** keep their stored positions when opened (no changed files from just opening); a node snaps when it is
   moved, and *Snap all to grid* (canvas right-click menu, one undo step) tidies a whole graph. Positions only matter to the
   editor: the generated script does not change.

**Where:** `graph/graph_layout` (G, the anchor pin offset of a node from its layout), the node move hook in `graph/graph_scene`
(QtNodes position change; *verify* the hook point), `graph/graph_panel` (drop / paste / wire-created placement, Straighten,
Snap all, the toggle), the grid colours already set in `graph_panel.cpp:213`.

**Tests** (offscreen, `test_graph`): two nodes, one with a subtitle header, dragged to nearby heights end with their Exec pin
centres at the same y; `Alt` drag keeps the exact position; a node made from a dragged Exec wire has its Exec input at the source
pin's y; Straighten on a three-node chain makes both wires horizontal; opening an old graph changes no position; Snap all is one
undo step.

---

## 6. Safety and trust

### 6.1 Autosave and recovery (DX.9)

Every N minutes (default 3) and before Play / Export, the document is written to `<settings dir>/autosave/<map>.autosave.json`
off the UI thread (the immutable `DocumentVersion` makes that safe). On start, a newer autosave than the map offers
"Recover / Discard / Compare" once, as a toast with buttons, not a modal. Open graphs are autosaved beside it.

### 6.2 Map problems (DX.10)

A pure checker in `tools/` run after edits (debounced) and before Play / Export, results in Messages with "select" links:

- missing texture / model / asset files and missing graph files; graphs that do not compile;
- `target` keys naming nothing; duplicate targetnames where the class needs a unique one;
- keys a class does not define (typos such as `modelscale_vect`); values outside the `.ent` range;
- entities outside every brush / far from the level; empty brush entities.

A problem count chip in the status bar (like the graph's compile chip) opens the list. Play with errors asks once.

### 6.3 `.ent` diagnostics (DX.11, P3)

The `.ent` parser warns on a close tag that does not match the open key (the `misc_model` `<asset>…</string>` case) and on
unknown key types; the warnings go to Messages when the profile loads, and the `misc_model` line is fixed.

---

## 7. Smaller items found on the way (DX.12, P3)

- Save button dirty dot (left over from T14.3).
- Remember the graph window and asset picker sizes and last folders per game folder.
- Tooltips of Details rows show the `.ent` description (*verify* how much is shown today) and the key name.
- In the Outliner, `logic_graph` entities show the graph name as a second column and double-click opens the graph.

---

## 8. Tasks

Each task is one commit `native: DX.n …` with offscreen tests (no visible windows, see the testing notes) and a row in
`08_MILESTONES.md` under a new milestone M16.

| Task | Content | Main files | Tests | Needs |
|---|---|---|---|---|
| **DX.0** | Hands-on pass in the running editor: screenshots of each tool step, confirm the *(verify)* items, adjust this plan | — | — | — |
| **DX.1** | Tool cursors (§3.1): pure `tools/cursor_rule` (state → cursor id), `ui/cursors` (pixmaps from icons), calls from the mouse hook and tool / modal changes | `tools/cursor_rule.*`, `ui/cursors.*`, `ui/main_window*.cpp` | rule table per tool / hover / modal; offscreen: the viewport window's cursor after `setTool(Box)` | — |
| **DX.2** | Permanent tool line (§3.2), per-step texts table, transient messages routed elsewhere | `tools/tool_line.*`, `ui/status_bar.cpp`, box / clipper / decal / measure / mesh | each tool step has a line; key chips follow a rebinding | — |
| **DX.3** | Snap marker + live dimensions + clipper preview (§3.3), line overlays only | `ui/main_window_box.cpp`, clipper, `scene/size_labels` | marker lines at the snapped point; dimension text values | — |
| **DX.4** | Hover highlight (§3.4) | `render/selection_outline`, picking | outline pixels for the hovered object (gpu) | **user's yes** (renderer) |
| **DX.5** | Toasts at the active viewport (with T14.8), undo / redo toasts, `whyDisabled`, pointer coordinates field | `ui/notifications.*`, `app/actions/registry.h`, `ui/status_bar.cpp` | toast on undo; disabled tooltip text; coordinate text | — |
| **DX.6** | Asset field: game-folder picker, missing mark, drop, reveal, model thumbnail, optional `filter` / `root` attributes | `tools/asset_picker_model.*`, `ui/asset_picker.*`, `ui/details_panel.cpp`, `core/entdef` | picker model filters and relative paths; missing mark; the button sets the key as one undo step | — |
| **DX.7** | `array` list editor | `ui/details_panel.cpp`, `tools/details.cpp` | lines round-trip | — |
| **DX.8a** | `graph` key type, Details row with status line, `logic_graph` definition updated | `tools/properties.*`, `tools/details.*`, `core/assets/entities.ent` | field kind; status line from a temp graph | — |
| **DX.8b** | Graph Picker window: list, search, use counts, compile state, preview, New / Duplicate / Rename | `tools/graph_catalog.*` (pure), `ui/graph_picker.*` | catalog of a temp folder; New writes a valid graph and sets the key (one undo step); rename updates references | — |
| **DX.8c** | `GraphWindow` (top-level), Open from Details, "Assign to selected" instead of Place in level | `graph/graph_window.*`, `ui/main_window_panels.cpp` | opening from Details loads that file; assign writes the key | §10 Q5 |
| **DX.8d** | Typed "Graph variables" section in Details, stale variables | `tools/details.cpp`, `graph/rgraph_model` reader | typed rows per variable type; edit writes `var_<symbol>` | — |
| **DX.9** | Autosave + recovery offer | `ui/main_window_document.cpp`, `doc/io` | autosave written off-thread; recovery offered for a newer file | §10 Q6 |
| **DX.10** | Map problems checker + status chip | `tools/map_check.*`, `ui/messages_panel.cpp` | each rule on a small document | — |
| **DX.11** | `.ent` diagnostics + `misc_model` tag fix | `core/src/entdef.cpp`, `entities.ent` | mismatched close tag warns | Core change |
| **DX.12** | Small items of §7 | various | per item | — |
| **DX.13** | *Add entity ▸* at the top of the viewport right-click menu, grouped by the first `_`, recent classes, placed at the RMB press point (§5.1) | `tools/context_menu.*` (grouping, pure), `ui/main_window_panels.cpp` / context menu code (`entity.add_at`, stored press hit) | grouping rule; placement on a surface / grid / 2D view; selected; one undo step | — |
| **DX.14** | Graph snapping by the anchor pin, grid drawn at G, wire-created nodes straight, Straighten (`Q`), Alt = free, Snap toggle, Snap all (§5.2) | `graph/graph_layout.*`, `graph/graph_scene.*`, `graph/graph_panel.cpp` | Exec pins level across header kinds; Alt free; wire-created node straight; Straighten; old graphs unchanged | §10 Q9 |

**Suggested order:** DX.0 → DX.1 → DX.2 → DX.13 → DX.14 → DX.6 → DX.8a–d (the things in the reports first, graph work as one
block) → DX.3 → DX.5 → DX.10 → DX.9 → the rest. DX.4 only after the yes.

---

## 9. Relation to plan 14

- T14.5 (one Properties panel) will host the Details sections; DX.6 / DX.8 build the rows as section widgets, so they move
  into T14.5's panel without rework.
- T14.8 (toasts) and DX.5 are one piece of work: do them together.
- T14.10 (Shift+A Add popup): adding a `logic_graph` there should land on the Details graph row with `Choose…` focused (DX.8a).
  DX.13 is the entity part of T14.10's *Add here ▸* (with the grouping by `_` instead of a flat recent list); the Shift+A popup
  becomes its *More…* entry and shares the placement code.
- T14.11 gestures (MMB texture pick, tunnel select) also need cursors: DX.1's rule table gets their rows.

---

## 10. Questions for the user

1. **Order**: start with the three reported items (cursors, asset picker, graph field + picker) as proposed, or a different
   order?
2. **Hover highlight** (DX.4) changes the selection outline renderer. Yes, or only the cursor badge + name in the tool line?
3. **Graph folder**: list graphs from `scripts/` only (where *Place in level* writes them today), or the whole game folder?
4. **Asset outside the game folder**: refuse with a reason, or offer to copy the file into the game folder?
5. **Graph editor**: a separate top-level window only (as asked), or keep the Graph dock as an option too? The level graph
   (`scripts/levels/<map>`) would open in the same window.
6. **Autosave**: interval (3 min proposed) and where (settings folder proposed; beside the map is the other choice)?
7. **Other graph-capable classes**: should doors / triggers get an optional `graph` key now, or only `logic_graph` for now?
8. **Entity labels in grouped submenus** (DX.13): the rest of the name (*light ▸ point*, proposed) or the full class name
   (*light ▸ light_point*)?
9. **Graph grid** (DX.14): G = 13 px with today's node sizes (proposed), or Unreal's 16 px grid with 32 px pin rows (taller nodes)?
