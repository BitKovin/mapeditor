// tools/entity_links -- see entity_links.h.
#include "tools/entity_links.h"

#include <set>

#include "doc/edit.h"
#include "tools/select_ops.h"

namespace native::tools {

namespace {

std::string labelOf(const doc::DocumentVersion& d, const std::string& id) {
    const int ei = d.findEntity(id);
    if (ei < 0) return id;
    const core::Entity& e = d.entities[static_cast<size_t>(ei)]->typed;
    const auto name = e.keyvalues.find("targetname");
    return (name != e.keyvalues.end() && !name->second.empty() ? "\"" + name->second + "\"" : e.classname) + "  " + id;
}

} // namespace

EntityLinks entityLinks(const doc::DocumentVersion& d, const std::string& entityId) {
    EntityLinks links;
    for (const auto& node : d.entities)
        for (const auto& [key, targets] : node->typed.refs)
            for (const std::string& path : targets.paths) {
                const bool here = path.find('/') == std::string::npos && d.findEntity(path) >= 0;
                if (node->typed.id == entityId) links.out.push_back({key, path, labelOf(d, path), here});
                if (path == entityId) links.in.push_back({key, node->typed.id, labelOf(d, node->typed.id), true});
            }
    return links;
}

std::map<std::string, std::string> copiedKeys(const core::Entity& from) {
    std::map<std::string, std::string> keys(from.keyvalues.begin(), from.keyvalues.end());
    keys.erase("targetname");
    return keys;
}

EditResult pasteKeys(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, const std::map<std::string, std::string>& keys) {
    EditResult r;
    if (!base || keys.empty()) {
        r.error = "Paste keys: copy the keys of an entity first";
        return r;
    }
    doc::VersionEditor ed(base);
    size_t changed = 0, targets = 0;
    for (const std::string& id : selectedEntityIds(*base, sels)) {
        const int ei = base->findEntity(id);
        if (ei < 0) continue;
        core::Entity e = base->entities[static_cast<size_t>(ei)]->typed;
        ++targets;
        bool differs = false;
        for (const auto& [k, v] : keys) {
            const auto it = e.keyvalues.find(k);
            if (it != e.keyvalues.end() && it->second == v) continue;
            e.keyvalues[k] = v;
            differs = true;
        }
        if (!differs) continue;
        if (!ed.replaceEntity(e)) {
            r.error = ed.error();
            return r;
        }
        ++changed;
    }
    if (!changed) {
        r.error = targets ? "Paste keys: the selection already has these values" : "Paste keys: select an entity";
        return r;
    }
    r.version = ed.finish();
    if (!r.version) r.error = ed.error();
    r.label = "Paste keys to " + std::to_string(changed) + (changed == 1 ? " entity" : " entities");
    return r;
}

} // namespace native::tools
