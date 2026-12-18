// ui/mesh_panel_model -- the pure model of the Mesh operations panel (DX.19b): the list of mesh operations as the buttons of the panel.
//
// Owns: MeshOp (one button: the action and its parameters, the label, the group, the key chip text and the tip) and meshOps(), which walks the action
// registry in order and turns every mesh.* action -- except the mode switch, the pointer tool and the knife's modal keys -- into one op per variant.
// Qt-free; the panel (ui/mesh_panel) builds the widgets from this list.
// Thread: UI thread.
// Spec: 15_DEVELOPER_EXPERIENCE.md §5.4 (DX.19b).
#pragma once

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

#include "app/actions/keymap.h"
#include "app/actions/registry.h"

namespace native::ui {

struct MeshOp {
    std::string action;      // the action id the button runs
    nlohmann::json params;   // its parameters (null = the action default)
    std::string label;       // the button text, without the '&' of the menu labels
    std::string group;       // the panel group: "Select", "Add geometry", "Cut", "Clean up", "Normals" or "Other"
    std::string keys;        // the key chip text from the keymap ("" when the action has no plain-press binding)
    std::string tip;         // the tool tip: the action description
};

// Every mesh operation as a button: the registry order inside each group (the panel orders the groups itself:
// Select, Add geometry, Cut, Clean up, Normals, Other).
std::vector<MeshOp> meshOps(const actions::Registry& r, const actions::Keymap& k);

} // namespace native::ui
