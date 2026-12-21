// tools/context_menu -- see context_menu.h.
#include "tools/context_menu.h"

#include <algorithm>
#include <map>

namespace native::tools {

namespace {

MenuEntry item(const char* label, const char* action, nlohmann::json params = nlohmann::json::object()) {
    MenuEntry e;
    e.label = label;
    e.action = action;
    e.params = std::move(params);
    return e;
}

MenuEntry separator() {
    MenuEntry e;
    e.separator = true;
    return e;
}

// Case-insensitive text order (the menu reads as one alphabetical list whatever the game's class names are cased).
bool ciLess(const std::string& a, const std::string& b) {
    const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const char x = low(a[i]), y = low(b[i]);
        if (x != y) return x < y;
    }
    return a.size() < b.size();
}

} // namespace

std::vector<std::string> makeEntityClasses(const std::vector<std::string>& groupClasses) {
    std::vector<std::string> out = groupClasses;
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    if (out.empty()) out = {"func_group", "func_detail", "func_door", "func_button"};
    return out;
}

std::vector<MenuEntry> objectContextMenu(const std::vector<std::string>& groupClasses, size_t hiddenCount) {
    MenuEntry make;
    make.label = "Make entity";
    for (const std::string& c : makeEntityClasses(groupClasses)) {
        MenuEntry e;
        e.label = c;
        e.action = "edit.make_entity";
        e.params = nlohmann::json{{"classname", c}};
        make.sub.push_back(std::move(e));
    }
    MenuEntry unhide = item("Unhide all", "edit.unhide_all");
    if (hiddenCount > 0) unhide.label += " (" + std::to_string(hiddenCount) + ")";
    return {
        make,
        item("Move to world", "edit.ungroup"),
        separator(),
        item("Clipper", "brush.clipper"),
        item("Make hollow", "brush.hollow"),
        item("Merge brushes", "brush.merge"),
        item("Select inside", "brush.select_inside"),
        item("Select touching", "brush.select_touching"),
        separator(),
        item("Group (func_group)", "edit.group"),
        item("Turn into prefab...", "edit.prefabize"),
        item("Ungroup", "edit.ungroup"),
        separator(),
        item("Copy UV", "texture.copy_uv"),
        item("Paste UV", "texture.paste_uv"),
        separator(),
        item("Hide", "edit.hide"),
        unhide,
        item("Properties", "view.properties"),
        separator(),
        item("Cut", "edit.cut"),
        item("Copy", "edit.copy"),
        item("Paste", "edit.paste"),
        item("Duplicate", "edit.duplicate"),
        item("Delete", "edit.delete"),
    };
}

MenuEntry addEntityMenu(const std::vector<std::string>& classes, const std::vector<std::string>& recent,
                        const std::function<std::string(const std::string&)>& describe) {
    MenuEntry root;
    root.label = "Add entity";
    if (classes.empty()) return root;   // no definitions: nothing to add
    // worldspawn is the map itself (one a map): it is never added
    const auto known = [&classes](const std::string& name) { return name != "worldspawn" && std::find(classes.begin(), classes.end(), name) != classes.end(); };
    const auto leaf = [&describe](const std::string& name, const std::string& label) {
        MenuEntry e;
        e.label = label;
        e.action = "entity.add_at";
        e.params = nlohmann::json{{"classname", name}};
        std::string text = describe ? describe(name) : std::string();
        const size_t nl = text.find_first_of("\r\n");   // the first line of the class description
        if (nl != std::string::npos) text.erase(nl);
        e.tooltip = text.empty() ? name : name + ": " + text;
        return e;
    };
    {   // the classes added last come first, as the shortcuts they are
        size_t shown = 0;
        for (const std::string& r : recent) {
            if (shown >= 5) break;
            if (!known(r)) continue;
            bool twice = false;
            for (const MenuEntry& e : root.sub) twice = twice || e.label == r;
            if (twice) continue;
            root.sub.push_back(leaf(r, r));
            ++shown;
        }
        if (!root.sub.empty()) root.sub.push_back(separator());
    }
    {   // the rest, grouped by the text before the first '_'
        std::map<std::string, std::vector<std::string>> groups;
        std::vector<std::string> singles, plain;
        for (const std::string& c : classes) {
            if (c == "worldspawn") continue;
            const size_t us = c.find('_');
            if (us == std::string::npos) plain.push_back(c);
            else groups[c.substr(0, us)].push_back(c);
        }
        std::vector<std::string> names;
        for (const auto& [g, list] : groups) names.push_back(g);
        std::sort(names.begin(), names.end(), ciLess);
        for (const std::string& g : names) {
            std::vector<std::string> list = groups[g];
            std::sort(list.begin(), list.end(), ciLess);
            if (list.size() == 1) {   // a group of one class is not worth a submenu
                singles.push_back(list[0]);
                continue;
            }
            MenuEntry sub;
            sub.label = g;
            for (const std::string& c : list) sub.sub.push_back(leaf(c, c.substr(g.size() + 1)));
            root.sub.push_back(std::move(sub));
        }
        std::sort(singles.begin(), singles.end(), ciLess);
        for (const std::string& c : singles) root.sub.push_back(leaf(c, c));
        if (!plain.empty()) {
            if (!root.sub.empty()) root.sub.push_back(separator());
            std::sort(plain.begin(), plain.end(), ciLess);
            for (const std::string& c : plain) root.sub.push_back(leaf(c, c));
        }
    }
    return root;
}

std::vector<MenuEntry> meshContextMenu() {
    return {
        item("Mark smooth", "mesh.smooth"),
        item("Clear smooth", "mesh.sharp"),
        separator(),
        item("Bridge edge loops", "mesh.bridge"),
        item("Merge", "mesh.merge"),
        item("Dissolve", "mesh.dissolve"),
        item("Flip normals", "mesh.flip"),
        item("Recalculate normals", "mesh.recalc"),
    };
}

std::vector<MenuEntry> coplanarContextMenu(const std::string& entityId, const std::string& brushId, unsigned faceId) {
    const auto face = [&](const char* scope) { return nlohmann::json{{"entityId", entityId}, {"brushId", brushId}, {"faceId", faceId}, {"scope", scope}}; };
    return {
        item("Select coplanar faces", "edit.select_coplanar", face("entity")),
        item("Select coplanar faces in the whole map", "edit.select_coplanar", face("map")),
    };
}

std::vector<MenuEntry> surfaceContextMenu(const std::string& entityId, const std::string& brushId, unsigned faceId) {
    const nlohmann::json face = {{"entityId", entityId}, {"brushId", brushId}, {"faceId", faceId}};
    return {
        item("Copy UV and texture from the selected face", "context.copy_surface", face),
        item("Flow texture from the selected face (follow the shape)", "context.flow_surface", face),
    };
}

} // namespace native::tools
