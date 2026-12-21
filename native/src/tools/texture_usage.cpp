// tools/texture_usage -- see texture_usage.h.
#include "tools/texture_usage.h"

#include <algorithm>
#include <map>
#include <set>

#include "doc/edit.h"

namespace native::tools {

namespace {

std::string decalTexture(const core::Entity& e) {
    if (e.classname != "decal") return {};
    const auto it = e.keyvalues.find("texture");
    return it == e.keyvalues.end() ? std::string() : it->second;
}

} // namespace

std::vector<TextureUse> textureUsage(const doc::DocumentVersion& d) {
    std::map<std::string, TextureUse> by;
    for (const auto& node : d.entities) {
        for (const auto& b : node->brushes)
            for (const core::BrushFace& f : b->brush.faces) ++by[f.texture].faces;
        if (const std::string t = decalTexture(node->typed); !t.empty()) ++by[t].decals;
    }
    std::vector<TextureUse> out;
    for (auto& [name, use] : by) {
        use.texture = name;
        out.push_back(use);
    }
    return out;
}

std::vector<std::string> unusedTextures(const std::vector<TextureUse>& used, const std::vector<std::string>& all) {
    std::set<std::string> have;
    for (const TextureUse& u : used) have.insert(u.texture);
    std::vector<std::string> out;
    for (const std::string& t : all)
        if (!have.count(t)) out.push_back(t);
    return out;
}

std::vector<doc::SelRef> textureUsers(const doc::DocumentVersion& d, const std::string& texture) {
    std::vector<doc::SelRef> out;
    for (const auto& node : d.entities) {
        for (const auto& b : node->brushes)
            for (const core::BrushFace& f : b->brush.faces)
                if (f.texture == texture) {
                    doc::SelRef r = doc::SelRef::brush(node->typed.id, b->brush.id);
                    r.faceId = f.id;
                    out.push_back(std::move(r));
                }
        if (decalTexture(node->typed) == texture) out.push_back(doc::SelRef::entity(node->typed.id));
    }
    return out;
}

EditResult replaceTexture(const std::shared_ptr<const doc::DocumentVersion>& base, const std::string& from, const std::string& to,
                          const std::vector<doc::SelRef>* only) {
    EditResult r;
    if (!base || from.empty() || to.empty() || from == to) return r;
    // whether the scope covers a face / the decal
    const auto covered = [&](const std::string& entity, const std::string& brush, std::optional<uint32_t> face) {
        if (!only) return true;
        return std::any_of(only->begin(), only->end(), [&](const doc::SelRef& s) {
            if (!s.instancePath.empty() || s.entityId != entity) return false;
            if (s.brushId.empty()) return true;
            return s.brushId == brush && (!s.faceId || s.faceId == face);
        });
    };
    doc::VersionEditor ed(base);
    size_t faces = 0, decals = 0;
    for (const auto& node : base->entities) {
        for (const auto& b : node->brushes) {
            core::Brush next = b->brush;
            size_t here = 0;
            for (core::BrushFace& f : next.faces)
                if (f.texture == from && covered(node->typed.id, next.id, f.id)) {
                    f.texture = to;
                    ++here;
                }
            if (!here) continue;
            if (!ed.replaceBrush(node->typed.id, next)) {
                r.error = ed.error();
                return r;
            }
            faces += here;
        }
        if (decalTexture(node->typed) == from && covered(node->typed.id, {}, std::nullopt)) {
            core::Entity e = node->typed;
            e.keyvalues["texture"] = to;
            if (!ed.replaceEntity(e)) {
                r.error = ed.error();
                return r;
            }
            ++decals;
        }
    }
    if (!faces && !decals) {
        r.error = only ? "Nothing in the selection has " + from : "Nothing in the map has " + from;
        return r;
    }
    r.version = ed.finish();
    if (!r.version) r.error = ed.error();
    r.label = "Replace texture " + from + " (" + std::to_string(faces) + " face" + (faces == 1 ? "" : "s") + (decals ? ", " + std::to_string(decals) + " decal" + (decals == 1 ? "" : "s") : "") + ")";
    return r;
}

} // namespace native::tools
