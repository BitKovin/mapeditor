// tools/door_angles -- see door_angles.h.
#include "tools/door_angles.h"

#include "tools/offsets.h"
#include "tools/properties.h"

namespace native::tools {

namespace {

// The class's rotationOffset key: the first key whose type is a rotation offset ("" when the class has none).
std::string rotationKeyOf(const core::EntClass* cls) {
    if (!cls) return {};
    for (const core::EntKey& k : cls->keys)
        if (offsetKind(k.type) == OffsetKind::Rotation) return k.key;
    return {};
}

// The stored rotationOffset counts as no turn: unset, or three zeros.
bool noRotationStored(const core::Entity& e, const std::string& key) {
    const auto it = e.keyvalues.find(key);
    if (it == e.keyvalues.end()) return true;
    const auto v = parseVec3(it->second);
    return v[0] && v[1] && v[2] && *v[0] == 0 && *v[1] == 0 && *v[2] == 0;
}

bool hasAngleTurn(const core::Entity& e) { return e.angles.x != 0 || e.angles.y != 0 || e.angles.z != 0; }

} // namespace

std::vector<std::string> doorsWithAngleTurns(const doc::DocumentVersion& doc, const core::EntityDefinitions* defs) {
    std::vector<std::string> ids;
    if (!defs) return ids;
    for (const auto& node : doc.entities) {
        if (!node) continue;
        const core::Entity& e = node->typed;
        const std::string key = rotationKeyOf(defs->find(e.classname));
        if (key.empty() || !hasAngleTurn(e) || !noRotationStored(e, key)) continue;
        ids.push_back(e.id);
    }
    return ids;
}

EditResult convertDoorAngles(const BasePtr& base, const core::EntityDefinitions* defs) {
    if (!base || !defs) return {};
    const std::vector<std::string> ids = doorsWithAngleTurns(*base, defs);
    if (ids.empty()) return {};
    std::shared_ptr<const doc::DocumentVersion> cur = base;
    for (const std::string& id : ids) {
        const int i = base->findEntity(id);
        if (i < 0) continue;
        const core::Entity& e = base->entities[static_cast<size_t>(i)]->typed;
        const std::string key = rotationKeyOf(defs->find(e.classname));
        const std::string text = formatNumber(e.angles.x) + " " + formatNumber(e.angles.y) + " " + formatNumber(e.angles.z);
        EditResult r = setKeyvalue(cur, id, key, text);
        if (!r.ok()) return r;
        cur = r.version;
        r = setAngles(cur, id, {0, 0, 0});
        if (!r.ok()) return r;
        cur = r.version;
    }
    EditResult out;
    out.version = cur;
    out.label = "Convert door angles";
    return out;
}

} // namespace native::tools
