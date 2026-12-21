// tools/prefab_inner -- see prefab_inner.h.
#include "tools/prefab_inner.h"

#include <cmath>
#include <vector>

#include "tools/entity_edit.h"

namespace native::tools {

namespace {

constexpr char kSep = '/';

std::string joined(const std::vector<std::string>& parts, size_t from, const std::string& last) {
    std::string out;
    for (size_t i = from; i < parts.size(); ++i) out += parts[i] + kSep;
    return out + last;
}

scene::V3 v3(const core::Vec3& v) { return {v.x, v.y, v.z}; }
core::Vec3 vec(const scene::V3& v) { return {v[0], v[1], v[2]}; }

scene::Mat3 inverse(const scene::Mat3& m) {
    const double d = det3(m);
    if (std::abs(d) < 1e-12) return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const auto c = [&](int a, int b, int e, int f) { return (m[static_cast<size_t>(a)] * m[static_cast<size_t>(b)] - m[static_cast<size_t>(e)] * m[static_cast<size_t>(f)]) / d; };
    return {c(4, 8, 5, 7), c(2, 7, 1, 8), c(1, 5, 2, 4), c(5, 6, 3, 8), c(0, 8, 2, 6), c(2, 3, 0, 5), c(3, 7, 4, 6), c(1, 6, 0, 7), c(0, 4, 1, 3)};
}

void applyOverride(core::Entity& e, const core::EntityOverride& o) {
    for (const auto& [k, v] : o.keyvalues) e.keyvalues[k] = v;
    for (const auto& [k, v] : o.refs) e.refs[k] = v;
    if (o.origin) e.origin = *o.origin;
    if (o.angles) e.angles = *o.angles;
}

} // namespace

bool isInner(const doc::SelRef& sel) { return !sel.instancePath.empty() && !sel.entityId.empty() && sel.brushId.empty() && !sel.faceId; }

std::string innerPath(const doc::SelRef& sel) {
    if (sel.instancePath.empty() || sel.entityId.empty()) return {};
    return joined(sel.instancePath, 1, sel.entityId);
}

doc::SelRef innerRef(const std::string& instanceId, const std::string& path) {
    doc::SelRef out = doc::SelRef::instance(instanceId);
    size_t from = 0;
    for (size_t to = path.find(kSep); to != std::string::npos; from = to + 1, to = path.find(kSep, from)) out.instancePath.push_back(path.substr(from, to - from));
    out.entityId = path.substr(from);
    return out;
}

scene::V3 InnerEntity::worldOrigin() const {
    const scene::V3 p = scene::apply3(lin, v3(local.origin));
    return {p[0] + t[0], p[1] + t[1], p[2] + t[2]};
}

scene::Mat3 InnerEntity::worldRotation() const { return mul3(rot, scene::rotationFromAngles(v3(local.angles))); }

std::optional<InnerEntity> innerEntity(const doc::DocumentVersion& doc, doc::PrefabLibrary& library, const doc::SelRef& sel) {
    if (sel.instancePath.empty() || sel.entityId.empty()) return std::nullopt;
    const core::PrefabInstance* top = nullptr;
    for (const auto& n : doc.instances)
        if (n->typed.id == sel.instancePath[0]) top = &n->typed;
    if (!top) return std::nullopt;

    InnerEntity out;
    out.instanceId = top->id;
    out.path = innerPath(sel);
    // the chain of instances down to the file that holds the entity; the files are held while they are read
    std::vector<const core::PrefabInstance*> chain{top};
    std::vector<std::shared_ptr<const doc::PrefabFile>> files;
    for (size_t i = 0;; ++i) {
        const core::PrefabInstance& inst = *chain.back();
        const scene::Mat3 turn = scene::rotationFromAngles(v3(inst.angles));
        const core::Vec3 s = inst.scale.value_or(core::Vec3{1, 1, 1});
        const scene::Mat3 stretch{s.x, 0, 0, 0, s.y, 0, 0, 0, s.z};
        const scene::V3 at = scene::apply3(out.lin, v3(inst.origin));
        out.t = {out.t[0] + at[0], out.t[1] + at[1], out.t[2] + at[2]};
        out.lin = mul3(out.lin, mul3(turn, stretch));
        out.rot = mul3(out.rot, turn);
        files.push_back(library.get(inst.file));
        const core::Document* d = files.back()->doc.get();
        if (!d) return std::nullopt;
        if (i + 1 == sel.instancePath.size()) break;
        const core::PrefabInstance* next = nullptr;
        for (const core::PrefabInstance& p : d->prefabInstances)
            if (p.id == sel.instancePath[i + 1]) next = &p;
        if (!next) return std::nullopt;
        chain.push_back(next);
    }
    const core::Entity* source = files.back()->doc->findEntity(sel.entityId);
    if (!source) return std::nullopt;
    out.file = *source;
    // overrides written inside the prefab files, innermost first, so that an outer one wins
    for (size_t j = chain.size() - 1; j > 0; --j) {
        const std::string key = joined(sel.instancePath, j + 1, sel.entityId);
        if (const auto it = chain[j]->overrides.find(key); it != chain[j]->overrides.end()) applyOverride(out.file, it->second);
    }
    out.local = out.file;
    if (const auto it = top->overrides.find(out.path); it != top->overrides.end()) {
        out.own = it->second;
        applyOverride(out.local, out.own);
    }
    return out;
}

namespace {

EditResult setVec(const std::shared_ptr<const doc::DocumentVersion>& base, const InnerEntity& inner, OverrideField field, const core::Vec3& value, const core::Vec3& prefab) {
    const bool same = std::abs(value.x - prefab.x) < 1e-9 && std::abs(value.y - prefab.y) < 1e-9 && std::abs(value.z - prefab.z) < 1e-9;
    std::optional<std::array<double, 3>> v;
    if (!same) v = std::array<double, 3>{value.x, value.y, value.z};
    return setOverrideField(base, inner.instanceId, inner.path, field, v);
}

double tidy(double v) {   // a move by the grid writes 1.5, not 1.4999999999
    const double r = std::round(v * 1e6) / 1e6;
    return r == 0 ? 0 : r;
}

} // namespace

EditResult moveInner(const std::shared_ptr<const doc::DocumentVersion>& base, const InnerEntity& inner, const scene::V3& world) {
    const scene::V3 p = scene::apply3(inverse(inner.lin), {world[0] - inner.t[0], world[1] - inner.t[1], world[2] - inner.t[2]});
    return setVec(base, inner, OverrideField::Origin, vec({tidy(p[0]), tidy(p[1]), tidy(p[2])}), inner.file.origin);
}

EditResult rotateInner(const std::shared_ptr<const doc::DocumentVersion>& base, const InnerEntity& inner, const scene::Mat3& turn) {
    const scene::V3 a = anglesFromRotation(mul3(inverse(inner.rot), mul3(turn, inner.worldRotation())));
    return setVec(base, inner, OverrideField::Angles, vec({tidy(a[0]), tidy(a[1]), tidy(a[2])}), inner.file.angles);
}

EditResult deleteInner(const std::shared_ptr<const doc::DocumentVersion>& base, const std::string& instanceId, const std::string& path) {
    return setOverrideField(base, instanceId, path, OverrideField::Deleted, std::array<double, 3>{0, 0, 0});
}

} // namespace native::tools
