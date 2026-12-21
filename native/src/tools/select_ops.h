// tools/select_ops -- Select all, Invert selection and the arrow-key nudge of the object tool (ports of selectableItems / selectAllItems / invertSelectionItems /
// nudge of shell/src/state/actions.ts and ui/viewport.ts). Pure: the caller picks what to select and commits a nudge.
// Thread: any (pure). Spec: 08_MILESTONES.md M11 item 10 (remaining key bindings).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "doc/document.h"
#include "doc/selection.h"
#include "tools/transform.h"

namespace native::tools {

// Everything that can be selected: each brush of every entity, each point entity (worldspawn and entities with brushes are only their brushes) and each prefab
// instance. Document order.
std::vector<doc::SelRef> selectableItems(const doc::DocumentVersion& doc);

// Everything that is NOT selected now (an entity selected as a whole counts as all of its brushes; a face selection counts as its brush).
std::vector<doc::SelRef> invertedItems(const doc::DocumentVersion& doc, const std::vector<doc::SelRef>& selected);

// Select similar (10_UI_AND_INPUT.md U9): everything that has the same class / texture / prefab file as the selection (the selection itself included).
//   Class: the entities of the classes the selection belongs to (worldspawn brushes count as "worldspawn"): their brushes, or the point entities themselves.
//   Texture: every brush that has a face with a texture of the selection (a selected face counts its own texture, a brush / entity all of its faces).
//   Prefab: the instances of the files of the selected instances.
enum class SimilarKind { Class, Texture, Prefab };
struct SimilarSelect {
    std::vector<doc::SelRef> found;   // empty = nothing to select (see message)
    std::string message;              // what the status bar says
};
SimilarSelect selectSimilar(const doc::DocumentVersion& doc, const std::vector<doc::SelRef>& selected, SimilarKind kind);

// Expand selection (NetRadiant Custom Ctrl+E / Shift+E): every brush of each brush entity a selected brush or face belongs to is selected (which selects
// the entity). World brushes, point entities and instances stay as they are.
std::vector<doc::SelRef> expandedToEntities(const doc::DocumentVersion& doc, const std::vector<doc::SelRef>& selected);

// Select connected (Ctrl+Shift+E): the selection plus every entity linked to a selected one through reference keys (target, killtarget, ...), in either
// direction and over any number of links. References into prefab instances are not followed.
std::vector<doc::SelRef> connectedItems(const doc::DocumentVersion& doc, const std::vector<doc::SelRef>& selected);

// Select coplanar (PG.3): every brush face whose plane is that of one of the selected faces (normals within 1e-4, 1 mm apart at most), in the seed's entity or in
// the whole map. The seeds are part of the result; empty when the selection names no face.
std::vector<doc::SelRef> coplanarFaces(const doc::DocumentVersion& doc, const std::vector<doc::SelRef>& seeds, bool wholeMap);

// The ids of the document entities the selection names (brush, face or whole), in selection order, each once; worldspawn left out.
std::vector<std::string> selectedEntityIds(const doc::DocumentVersion& doc, const std::vector<doc::SelRef>& selected);

// The box of everything selected: brush vertices, point entity and instance origins. False when there is nothing.
bool itemBounds(const doc::DocumentVersion& doc, const std::vector<doc::SelRef>& selected, V3& lo, V3& hi);

// The Radiant arrow nudge: the way a key moves the selection in the world. `right` / `forward` are the camera's axes; the horizontal one of the two that is
// dominant on the ground (+-X or +-Z; Y is up) is taken. key: left, right, up (forward), down (back), pageup (world up), pagedown (world down).
// Empty (zero) for an unknown key.
V3 nudgeDirection(const std::string& key, const V3& right, const V3& forward);

// Undo / redo of the selection alone (the document's own undo is untouched): the selections in the order they were made. Recording the one that is current
// again does nothing; recording a new one after stepping back drops the steps ahead.
class SelectionHistory {
public:
    static constexpr size_t kLimit = 100;
    void record(const std::vector<doc::SelRef>& selection);
    std::optional<std::vector<doc::SelRef>> back();
    std::optional<std::vector<doc::SelRef>> forward();
    void clear();   // another document: nothing is selected

private:
    std::vector<std::vector<doc::SelRef>> states_{1};
    size_t at_ = 0;
};

} // namespace native::tools
