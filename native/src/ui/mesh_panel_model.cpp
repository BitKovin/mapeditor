// ui/mesh_panel_model -- see mesh_panel_model.h.
#include "ui/mesh_panel_model.h"

#include <algorithm>
#include <utility>

namespace native::ui {

namespace {

// The mesh actions that are not operations of the panel: the mode switch (the Tab key and the dock itself), the pointer tool (a mouse action) and
// the knife's modal keys (they only mean something while the knife runs).
bool excluded(const std::string& id) {
    return id == "mesh.toggle" || id == "mesh.pick" || id == "mesh.knife_finish" || id == "mesh.knife_cancel";
}

// The button text: the menu labels carry '&' mnemonics ("S&ubdivide edges"), the panel does not.
std::string noMnemonic(const std::string& s) {
    std::string out;
    for (char c : s)
        if (c != '&') out += c;
    return out;
}

// The group of an action, in the order the panel shows them: Select, Add geometry, Cut, Clean up, Normals, Other.
const char* const kGroupNames[] = {"Select", "Add geometry", "Cut", "Clean up", "Normals", "Other"};

int groupRank(const actions::ActionDef& d) {
    const std::string& id = d.id;
    if (id == "mesh.element" || id == "mesh.proportional" || d.menu.rfind("&Mesh/&Select", 0) == 0) return 0;
    if (id == "mesh.extrude" || id == "mesh.inset" || id == "mesh.bevel" || id == "mesh.subdivide" || id == "mesh.fill" ||
        id == "mesh.bridge" || id == "mesh.connect")
        return 1;
    if (id == "mesh.loopcut" || id == "mesh.knife") return 2;
    if (id == "mesh.merge" || id == "mesh.dissolve" || id == "mesh.delete" || id == "mesh.mirror") return 3;
    if (id == "mesh.flip" || id == "mesh.recalc" || id == "mesh.smooth" || id == "mesh.sharp") return 4;
    return 5;
}

} // namespace

std::vector<MeshOp> meshOps(const actions::Registry& r, const actions::Keymap& k) {
    std::vector<std::pair<int, MeshOp>> ranked;
    for (const actions::ActionDef& d : r.all()) {
        if (d.id.rfind("mesh.", 0) != 0 || excluded(d.id)) continue;
        const int rank = groupRank(d);
        if (!d.variants.empty()) {
            for (const actions::MenuVariant& v : d.variants) {
                MeshOp op;
                op.action = d.id;
                op.group = kGroupNames[rank];
                op.params = v.params;
                // the mirror variants are single letters ("X", "Y", "Z"): the button says what they mirror
                op.label = d.id == "mesh.mirror" ? "Mirror " + noMnemonic(v.label) : noMnemonic(v.label);
                op.keys = k.displayText(d.id, v.params);
                op.tip = d.description;
                ranked.emplace_back(rank, std::move(op));
            }
            continue;
        }
        MeshOp op;
        op.action = d.id;
        op.group = kGroupNames[rank];
        op.params = d.params;
        op.label = noMnemonic(d.label);
        op.keys = k.displayText(d.id, op.params);
        if (op.keys.empty() && op.params.is_null()) op.keys = k.displayText(d.id);
        op.tip = d.description;
        ranked.emplace_back(rank, std::move(op));
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<MeshOp> ops;
    ops.reserve(ranked.size());
    for (auto& p : ranked) ops.push_back(std::move(p.second));
    return ops;
}

} // namespace native::ui
