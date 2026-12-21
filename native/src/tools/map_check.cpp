// tools/map_check -- see map_check.h.
#include "tools/map_check.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>

#include "core/textures.h"
#include "tools/asset_picker_model.h"

namespace native::tools {

namespace {

// keys every entity may carry whatever its class says (the editor's and the engine's own)
bool commonKey(const std::string& key) {
    static const std::set<std::string> keys = {"targetname", "target", "killtarget", "graph", "origin", "angle", "angles", "spawnflags", "classname", "model", "modelscale",
                                               "modelscale_vec", "name", "message"};
    return key.empty() || key[0] == '_' || keys.count(key) > 0;
}

std::string named(const core::Entity& e) {
    const auto it = e.keyvalues.find("targetname");
    return (it != e.keyvalues.end() && !it->second.empty() ? it->second : e.classname) + " (" + e.id + ")";
}

bool number(const std::string& s, double& out) {
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end != s.c_str() && *end == '\0';
}

} // namespace

std::vector<MapProblem> checkMap(const doc::DocumentVersion& doc, const MapCheckContext& c) {
    std::vector<MapProblem> out;
    const auto add = [&](bool error, const char* rule, std::string message, std::vector<doc::SelRef> select = {}) {
        out.push_back({error, rule, std::move(message), std::move(select)});
    };
    const bool files = !c.assetsRoot.empty();
    const bool defs = c.definitions && !c.definitions->classes.empty();

    std::map<std::string, std::vector<doc::SelRef>> textureUsers;
    std::set<std::string> ids;
    std::set<std::string> names;
    core::Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    for (const auto& node : doc.entities) {
        ids.insert(node->typed.id);
        if (const auto it = node->typed.keyvalues.find("targetname"); it != node->typed.keyvalues.end()) names.insert(it->second);
        for (const auto& b : node->brushes) {
            std::set<std::string> used;
            for (const core::BrushFace& f : b->brush.faces) used.insert(f.texture);
            for (const std::string& t : used) textureUsers[t].push_back(doc::SelRef::brush(node->typed.id, b->brush.id));
            for (const core::Vec3& v : b->brush.vertices) {
                lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
                hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
            }
        }
    }
    for (const auto& instance : doc.instances) ids.insert(instance->typed.id);

    if (files)
        for (auto& [texture, users] : textureUsers)
            if (!texture.empty() && !core::findTextureFile(c.assetsRoot, c.profile, texture))
                add(true, "texture", "Missing texture " + texture + " (" + std::to_string(users.size()) + (users.size() == 1 ? " brush)" : " brushes)"), users);
    if (files)
        for (const auto& instance : doc.instances)
            if (!assetExists(c.assetsRoot, instance->typed.file))
                add(true, "asset", "Missing prefab file " + instance->typed.file, {doc::SelRef::instance(instance->typed.id)});

    for (const auto& node : doc.entities) {
        const core::Entity& e = node->typed;
        const std::vector<doc::SelRef> self{doc::SelRef::entity(e.id)};
        const bool world = e.classname == "worldspawn";
        const core::EntClass* def = defs ? c.definitions->find(e.classname) : nullptr;

        // references name ids (a path into an instance: its first step is the instance)
        for (const auto& [key, targets] : e.refs)
            for (const std::string& path : targets.paths) {
                const std::string first = path.substr(0, path.find('/'));
                if (!first.empty() && !ids.count(first)) add(true, "reference", named(e) + ": " + key + " points at nothing", self);
            }
        for (const char* key : {"target", "killtarget"})
            if (const auto it = e.keyvalues.find(key); it != e.keyvalues.end() && !it->second.empty() && !e.refs.count(key) && !names.count(it->second))
                add(true, "reference", named(e) + ": " + key + " \"" + it->second + "\" names no entity", self);

        if (c.graph)
            if (const auto it = e.keyvalues.find("graph"); it != e.keyvalues.end() && !it->second.empty())
                if (const MapCheckContext::GraphState g = c.graph(it->second); !g.problem.empty()) add(g.error, "graph", named(e) + ": graph " + it->second + " " + g.problem, self);

        if (world) continue;
        if (defs && !def) add(false, "class", named(e) + ": the class is not defined", self);
        if (def && def->kind == core::EntClass::Kind::Group && node->brushes.empty()) add(true, "empty", named(e) + ": a brush entity without brushes", self);
        for (const auto& [key, value] : e.keyvalues) {
            const core::EntKey* k = nullptr;
            if (def)
                for (const core::EntKey& x : def->keys)
                    if (x.key == key) k = &x;
            const std::string type = k ? k->type : std::string();
            if (files && key != "graph" && !value.empty() && (!assetExtensions(type, key).empty() || type == "sound" || type == "asset") && !assetExists(c.assetsRoot, value))
                add(true, "asset", named(e) + ": missing file " + value, self);
            if (def && !def->keys.empty() && !k && !commonKey(key)) add(false, "key", named(e) + ": the class has no key \"" + key + "\"", self);
            double v = 0;
            if (k && (k->min || k->max) && number(value, v) && ((k->min && v < *k->min) || (k->max && v > *k->max)))
                add(false, "range", named(e) + ": " + key + " = " + value + " is outside the range of the class", self);
        }
        if (node->brushes.empty() && lo.x <= hi.x) {   // a point entity away from everything built
            const double margin = 4;
            const core::Vec3 o = e.origin;
            if (o.x < lo.x - margin || o.y < lo.y - margin || o.z < lo.z - margin || o.x > hi.x + margin || o.y > hi.y + margin || o.z > hi.z + margin)
                add(false, "far", named(e) + " is outside the level", self);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const MapProblem& a, const MapProblem& b) { return a.error && !b.error; });
    return out;
}

std::string problemSummary(const std::vector<MapProblem>& problems) {
    const size_t errors = static_cast<size_t>(std::count_if(problems.begin(), problems.end(), [](const MapProblem& p) { return p.error; }));
    const size_t warnings = problems.size() - errors;
    std::string out;
    if (errors) out = std::to_string(errors) + (errors == 1 ? " error" : " errors");
    if (warnings) out += (out.empty() ? "" : ", ") + std::to_string(warnings) + (warnings == 1 ? " warning" : " warnings");
    return out;
}

} // namespace native::tools
