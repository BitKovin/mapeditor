// tools/entity_links -- what an entity targets and what targets it (the reference keys, core::Entity::refs), and copying key values from one entity to others.
// Links into prefab instances are listed by their path but lead nowhere in this document.
// Pure. Thread: any.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "doc/document.h"
#include "doc/selection.h"
#include "tools/edit_ops.h"

namespace native::tools {

struct EntityLink {
    std::string key;        // the reference key ("target", ...)
    std::string entityId;   // the other end; a path "inst/.../id" for something inside an instance
    std::string label;      // its targetname or class, and the id
    bool here = false;      // the other end is an entity of this document (it can be jumped to)
};
struct EntityLinks {
    std::vector<EntityLink> out, in;   // what it targets; what targets it
};
EntityLinks entityLinks(const doc::DocumentVersion& doc, const std::string& entityId);

// The key values of `from` that can be given to another entity: all but its targetname.
std::map<std::string, std::string> copiedKeys(const core::Entity& from);
// Writes them on every selected entity (the world left out). One edit; refused when the selection names no entity.
EditResult pasteKeys(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, const std::map<std::string, std::string>& keys);

} // namespace native::tools
