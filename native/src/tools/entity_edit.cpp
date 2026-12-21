// tools/entity_edit -- see entity_edit.h.
#include "tools/entity_edit.h"

#include "core/entity_class.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "doc/edit.h"
#include "tools/box_tool.h"
#include "tools/properties.h"
#include "tools/transform.h"

namespace native::tools {

namespace {

EditResult refused(std::string why) {
    EditResult r;
    r.error = std::move(why);
    return r;
}

EditResult done(doc::VersionEditor& ed, std::string label, std::vector<doc::SelRef> select = {}) {
    EditResult r;
    r.label = std::move(label);
    if (!ed.changed()) return r;   // nothing to do
    r.version = ed.finish();
    if (!r.version) r.error = ed.error();
    r.select = std::move(select);
    return r;
}

double axisOf(const core::Vec3& v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }
void setAxis(core::Vec3& v, int a, double x) { (a == 0 ? v.x : a == 1 ? v.y : v.z) = x; }

const doc::EntityNode* entityNode(const doc::DocumentVersion& d, const std::string& id) {
    const int i = d.findEntity(id);
    return i < 0 ? nullptr : d.entities[static_cast<size_t>(i)].get();
}

const doc::InstanceNode* instanceNode(const doc::DocumentVersion& d, const std::string& id) {
    for (const auto& p : d.instances)
        if (p->typed.id == id) return p.get();
    return nullptr;
}

// Edits the typed entity (no brushes) and replaces it; nothing changes when `fn` returns false.
template <class Fn>
EditResult editEntity(const BasePtr& base, const std::string& id, std::string label, Fn fn) {
    if (!base) return refused("no document");
    const doc::EntityNode* n = entityNode(*base, id);
    if (!n) return refused("unknown entity " + id);
    core::Entity e = n->typed;
    if (!fn(e)) return {};
    doc::VersionEditor ed(base);
    ed.replaceEntity(e);
    return done(ed, std::move(label));
}

template <class Fn>
EditResult editInstance(const BasePtr& base, const std::string& id, std::string label, Fn fn) {
    if (!base) return refused("no document");
    const doc::InstanceNode* n = instanceNode(*base, id);
    if (!n) return refused("unknown prefab instance " + id);
    core::PrefabInstance p = n->typed;
    if (!fn(p)) return {};
    doc::VersionEditor ed(base);
    ed.replaceInstance(p);
    return done(ed, std::move(label));
}

bool emptyOverride(const core::EntityOverride& o) { return !o.deleted && !o.origin && !o.angles && !o.scale && o.keyvalues.empty() && o.refs.empty(); }

// Edits (creates / removes) the override of `path`; empty overrides disappear.
template <class Fn>
EditResult editOverride(const BasePtr& base, const std::string& instanceId, const std::string& path, std::string label, Fn fn) {
    return editInstance(base, instanceId, std::move(label), [&](core::PrefabInstance& p) {
        const auto it = p.overrides.find(path);
        core::EntityOverride o = it == p.overrides.end() ? core::EntityOverride{} : it->second;
        if (!fn(o)) return false;
        if (emptyOverride(o)) p.overrides.erase(path);
        else p.overrides[path] = o;
        return true;
    });
}

std::string join3(const std::array<double, 3>& v) { return formatNumber(v[0]) + " " + formatNumber(v[1]) + " " + formatNumber(v[2]); }

} // namespace

EditResult setKeyvalue(const BasePtr& base, const std::string& entityId, const std::string& key, const std::optional<std::string>& value) {
    if (key.empty()) return {};
    return editEntity(base, entityId, value ? "Set '" + key + "'" : "Remove '" + key + "'", [&](core::Entity& e) {
        const auto it = e.keyvalues.find(key);
        if (!value) {
            if (it == e.keyvalues.end()) return false;
            e.keyvalues.erase(it);
            return true;
        }
        if (it != e.keyvalues.end() && it->second == *value) return false;
        e.keyvalues[key] = *value;
        return true;
    });
}

EditResult setClassname(const BasePtr& base, const std::string& entityId, const std::string& classname) {
    if (!base || classname.empty()) return {};
    const doc::EntityNode* n = entityNode(*base, entityId);
    if (!n) return refused("unknown entity " + entityId);
    if (n->typed.classname == classname) return {};
    if (core::EntityClassRegistry::requiresConvexBrushes(classname)) {
        for (const auto& b : n->brushes)
            if (const auto problem = b->brush.checkConvexSolid())
                return refused(classname + " needs convex closed solids, but brush '" + b->brush.id + "': " + *problem);
    }
    return editEntity(base, entityId, "Change classname", [&](core::Entity& e) {
        e.classname = classname;
        return true;
    });
}

EditResult setOrigin(const BasePtr& base, const std::string& entityId, int axis, double value) {
    if (!std::isfinite(value) || axis < 0 || axis > 2) return {};
    return editEntity(base, entityId, "Set origin", [&](core::Entity& e) {
        if (axisOf(e.origin, axis) == value) return false;
        setAxis(e.origin, axis, value);
        return true;
    });
}

EditResult setAngle(const BasePtr& base, const std::string& entityId, int axis, double value, const core::EntityDefinitions* defs) {
    if (!std::isfinite(value) || axis < 0 || axis > 2) return {};
    const int index = base ? base->findEntity(entityId) : -1;
    if (index >= 0) {
        const doc::EntityNode& node = *base->entities[static_cast<size_t>(index)];
        const core::Entity& e = node.typed;
        if (!node.brushes.empty() && core::EntityClassRegistry::showsCustomOriginGizmo(e.classname)) {
            if (axisOf(e.angles, axis) == value) return {};
            core::Vec3 next = e.angles;
            setAxis(next, axis, value);
            const Mat3 from = scene::rotationFromAngles({e.angles.x, e.angles.y, e.angles.z});
            const Mat3 to = scene::rotationFromAngles({next.x, next.y, next.z});
            const Mat3 back{from[0], from[3], from[6], from[1], from[4], from[7], from[2], from[5], from[8]};
            Affine turn;
            turn.m = mul3(to, back);
            const V3 o{e.origin.x, e.origin.y, e.origin.z};
            const V3 moved = scene::apply3(turn.m, o);
            turn.t = {o[0] - moved[0], o[1] - moved[1], o[2] - moved[2]};
            const auto turned = transformSelections(base, {doc::SelRef::entity(entityId)}, turn, false, true, defs);
            if (!turned) return {};
            EditResult r = editEntity(turned, entityId, "Turn entity", [&](core::Entity& out) {
                out.angles = next;   // the numbers as typed, not another spelling of the same turn
                return true;
            });
            r.label = "Turn entity";
            return r;
        }
    }
    return editEntity(base, entityId, "Set angles", [&](core::Entity& e) {
        if (axisOf(e.angles, axis) == value) return false;
        setAxis(e.angles, axis, value);
        return true;
    });
}

EditResult setAngles(const BasePtr& base, const std::string& entityId, const core::Vec3& angles) {
    if (!std::isfinite(angles.x) || !std::isfinite(angles.y) || !std::isfinite(angles.z)) return {};
    return editEntity(base, entityId, "Turn entity", [&](core::Entity& e) {
        if (e.angles.x == angles.x && e.angles.y == angles.y && e.angles.z == angles.z) return false;
        e.angles = angles;
        return true;
    });
}

std::optional<core::Vec3> anglesToward(const core::Vec3& current, const core::Vec3& dir, bool keepPitch, double snapDeg) {
    constexpr double kDeg = 180.0 / 3.14159265358979323846;
    const double l = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (l < 1e-9) return std::nullopt;
    const core::Vec3 d{dir.x / l, dir.y / l, dir.z / l};
    const double horiz = std::hypot(d.x, d.z);
    double yaw = horiz > 1e-6 ? std::atan2(d.x, d.z) * kDeg : current.y;
    double pitch = keepPitch ? current.x : std::asin(std::max(-1.0, std::min(1.0, -d.y))) * kDeg;
    if (snapDeg > 0) {
        yaw = std::round(yaw / snapDeg) * snapDeg;
        if (!keepPitch) pitch = std::round(pitch / snapDeg) * snapDeg;
    }
    const auto tidy = [](double x) {
        const double r = std::round(x * 1e6) / 1e6;
        return r == 0 ? 0.0 : r;
    };
    return core::Vec3{tidy(pitch), tidy(yaw), current.z};
}

EditResult setScale(const BasePtr& base, const std::string& entityId, int axis, double value) {
    if (!std::isfinite(value) || value == 0) return refused("Scale cannot be 0");
    if (axis < 0 || axis > 2) return {};
    return editEntity(base, entityId, "Set scale", [&](core::Entity& e) {
        const auto it = e.keyvalues.find("modelscale_vec");
        std::array<double, 3> cur = parseScaleVec(it == e.keyvalues.end() ? std::string() : it->second);
        if (cur[static_cast<size_t>(axis)] == value) return false;
        cur[static_cast<size_t>(axis)] = value;
        if (cur[0] == 1 && cur[1] == 1 && cur[2] == 1) e.keyvalues.erase("modelscale_vec");
        else e.keyvalues["modelscale_vec"] = join3(cur);
        return true;
    });
}

EditResult setRef(const BasePtr& base, const std::string& entityId, const std::string& key, const std::vector<std::string>& paths) {
    return editEntity(base, entityId, paths.empty() ? "Clear " + key : "Set " + key, [&](core::Entity& e) {
        const auto it = e.refs.find(key);
        if (paths.empty()) {
            if (it == e.refs.end()) return false;
            e.refs.erase(it);
            return true;
        }
        if (it != e.refs.end() && it->second.paths == paths) return false;
        e.refs[key] = core::RefTargets(paths);
        return true;
    });
}

EditResult shareTargetName(const BasePtr& base, const std::vector<std::string>& paths) {
    if (!base || paths.empty()) return {};
    const doc::EntityNode* first = entityNode(*base, paths[0]);
    if (!first) return {};
    const auto it = first->typed.keyvalues.find("targetname");
    if (it == first->typed.keyvalues.end() || it->second.empty()) return {};
    const std::string name = it->second;
    doc::VersionEditor ed(base);
    for (size_t i = 1; i < paths.size(); ++i) {
        const doc::EntityNode* n = entityNode(*base, paths[i]);
        if (!n) continue;   // a target inside a prefab instance
        const auto t = n->typed.keyvalues.find("targetname");
        if (t != n->typed.keyvalues.end() && t->second == name) continue;
        core::Entity e = n->typed;
        e.keyvalues["targetname"] = name;
        ed.replaceEntity(e);
    }
    return done(ed, "Share name");
}

EditResult setBrushOp(const BasePtr& base, const std::string& entityId, const std::string& brushId, bool subtract) {
    if (!base) return refused("no document");
    const int ei = base->findEntity(entityId), bi = base->findBrush(entityId, brushId);
    if (ei < 0 || bi < 0) return refused("unknown brush " + brushId);
    core::Brush b = base->entities[static_cast<size_t>(ei)]->brushes[static_cast<size_t>(bi)]->brush;
    const core::BrushOp op = subtract ? core::BrushOp::Subtract : core::BrushOp::Add;
    if (b.op == op) return {};
    b.op = op;
    doc::VersionEditor ed(base);
    ed.replaceBrush(entityId, b);
    return done(ed, subtract ? "Brush -> subtract" : "Brush -> add");
}

EditResult setCarve(const BasePtr& base, const std::string& entityId, const std::string& brushId, CarveKey key, bool value) {
    if (!base) return refused("no document");
    const int ei = base->findEntity(entityId), bi = base->findBrush(entityId, brushId);
    if (ei < 0 || bi < 0) return refused("unknown brush " + brushId);
    core::Brush b = base->entities[static_cast<size_t>(ei)]->brushes[static_cast<size_t>(bi)]->brush;
    bool& flag = key == CarveKey::Self ? b.carve.self : key == CarveKey::Structural ? b.carve.structural : b.carve.nonStructural;
    if (flag == value) return {};
    flag = value;
    doc::VersionEditor ed(base);
    ed.replaceBrush(entityId, b);
    return done(ed, key == CarveKey::Self ? "Carve self" : key == CarveKey::Structural ? "Carve structural" : "Carve nonStructural");
}

std::optional<std::array<double, 3>> defaultLightAngles(const std::string& classname) {
    if (classname == "light_spot" || classname == "light_directional" || classname == "light_rect") return std::array<double, 3>{90, 0, 0};
    return std::nullopt;
}

core::Vec3 restingOrigin(const core::Vec3& point, const core::Vec3& normal, const core::Vec3& boxMin, const core::Vec3& boxMax, double step) {
    const double n[3] = {normal.x, normal.y, normal.z}, lo[3] = {boxMin.x, boxMin.y, boxMin.z}, hi[3] = {boxMax.x, boxMax.y, boxMax.z};
    double o[3] = {point.x, point.y, point.z};
    const int facing = std::fabs(n[0]) >= std::fabs(n[1]) && std::fabs(n[0]) >= std::fabs(n[2]) ? 0 : std::fabs(n[1]) >= std::fabs(n[2]) ? 1 : 2;
    for (int i = 0; i < 3; ++i) {
        if (i != facing && step > 0) o[i] = std::round(o[i] / step) * step;
        if (n[i] > 0.5) o[i] -= lo[i];
        else if (n[i] < -0.5) o[i] -= hi[i];
    }
    return {o[0], o[1], o[2]};
}

EditResult addPointEntity(const BasePtr& base, const std::string& classname, const core::Vec3& origin, const std::vector<std::pair<std::string, std::string>>& keyvalues,
                          const std::optional<core::Vec3>& angles) {
    if (!base) return refused("no document");
    core::Entity e;
    e.id = newEntityId(classname);
    e.classname = classname;
    e.origin = origin;
    for (const auto& [k, v] : keyvalues) e.keyvalues[k] = v;
    if (angles) e.angles = *angles;
    else if (const auto a = defaultLightAngles(classname)) e.angles = {(*a)[0], (*a)[1], (*a)[2]};
    doc::VersionEditor ed(base);
    ed.addEntity(e);
    return done(ed, "Add " + classname, {doc::SelRef::entity(e.id)});
}

EditResult addBrushEntity(const BasePtr& base, const std::string& classname, const core::Vec3& min, const core::Vec3& max, const std::string& texture) {
    if (!base) return refused("no document");
    if (classname.empty()) return refused("Add entity: no class name");
    core::Entity e;
    e.id = newEntityId(classname);
    e.classname = classname;
    e.origin = {(min.x + max.x) / 2, (min.y + max.y) / 2, (min.z + max.z) / 2};   // the pivot is the centre of the box, as Make entity puts it
    e.brushes.push_back(core::Brush::makeBox(newId("b"), min, max, texture));
    doc::VersionEditor ed(base);
    ed.addEntity(e);
    return done(ed, "Add " + classname, {doc::SelRef::entity(e.id)});
}

core::Vec3 decalAnglesFor(const core::Vec3& normal) {
    constexpr double kDeg = 180.0 / 3.14159265358979323846;
    const double len = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    if (len < 1e-9) return {0, 0, 0};
    const core::Vec3 d{-normal.x / len, -normal.y / len, -normal.z / len};   // the projection direction: into the surface
    const double pitch = std::acos(std::max(-1.0, std::min(1.0, -d.y)));
    const double yaw = std::sin(pitch) < 1e-6 ? 0.0 : std::atan2(-d.x, -d.z);
    return {pitch * kDeg, yaw * kDeg, 0};
}

EditResult addDecal(const BasePtr& base, const std::string& texture, const core::Vec3& point, const core::Vec3& normal, double width, double height, double depth) {
    const auto num = [](double v) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.6g", v);
        return std::string(buf);
    };
    return addPointEntity(base, "decal", point, {{"texture", texture}, {"width", num(width)}, {"height", num(height)}, {"depth", num(depth)}}, decalAnglesFor(normal));
}

EditResult spawnInstance(const BasePtr& base, const std::string& file, const core::Vec3& origin) {
    if (!base) return refused("no document");
    core::PrefabInstance p;
    p.id = newId("pi");
    p.name = newInstanceName(*base, file);
    p.file = file;
    p.origin = origin;
    doc::VersionEditor ed(base);
    ed.addInstance(p);
    return done(ed, "Add prefab", {doc::SelRef::instance(p.id)});
}

EditResult renameInstance(const BasePtr& base, const std::string& instanceId, const std::string& rawName) {
    if (!base) return refused("no document");
    std::string name = rawName;
    const size_t a = name.find_first_not_of(" \t"), b = name.find_last_not_of(" \t");
    name = a == std::string::npos ? std::string() : name.substr(a, b - a + 1);
    if (name.empty()) return refused("Rename: a name cannot be empty");
    if (name.find_first_of("|/") != std::string::npos) return refused("Rename: a name may not contain '|' or '/'");
    const std::vector<std::string> names = instanceDisplayNames(*base);
    for (size_t i = 0; i < base->instances.size(); ++i)
        if (base->instances[i]->typed.id != instanceId && names[i] == name) return refused("Rename: another instance is already called '" + name + "'");
    return editInstance(base, instanceId, "Rename prefab instance", [&](core::PrefabInstance& p) {
        if (p.name == name) return false;
        p.name = name;
        return true;
    });
}

EditResult setInstanceVec(const BasePtr& base, const std::string& instanceId, InstanceVec field, int axis, double value) {
    if (!std::isfinite(value) || axis < 0 || axis > 2) return {};
    if (field == InstanceVec::Scale && value == 0) return refused("Scale cannot be 0");
    const char* names[] = {"origin", "angles", "scale"};
    return editInstance(base, instanceId, std::string("Set instance ") + names[static_cast<int>(field)], [&](core::PrefabInstance& p) {
        core::Vec3 cur = field == InstanceVec::Origin ? p.origin : field == InstanceVec::Angles ? p.angles : p.scale.value_or(core::Vec3{1, 1, 1});
        if (axisOf(cur, axis) == value) return false;
        setAxis(cur, axis, value);
        if (field == InstanceVec::Origin) p.origin = cur;
        else if (field == InstanceVec::Angles) p.angles = cur;
        else p.scale = cur;
        return true;
    });
}

EditResult setOverrideKeyvalue(const BasePtr& base, const std::string& instanceId, const std::string& path, const std::string& key, const std::optional<std::string>& value) {
    return editOverride(base, instanceId, path, value ? "Override keyvalue" : "Revert override", [&](core::EntityOverride& o) {
        const auto it = o.keyvalues.find(key);
        if (!value) {
            if (it == o.keyvalues.end()) return false;
            o.keyvalues.erase(it);
            return true;
        }
        if (it != o.keyvalues.end() && it->second == *value) return false;
        o.keyvalues[key] = *value;
        return true;
    });
}

EditResult setOverrideField(const BasePtr& base, const std::string& instanceId, const std::string& path, OverrideField field, const std::optional<std::array<double, 3>>& value) {
    return editOverride(base, instanceId, path, value ? "Override entity" : "Revert override", [&](core::EntityOverride& o) {
        const auto v = value ? std::optional<core::Vec3>(core::Vec3{(*value)[0], (*value)[1], (*value)[2]}) : std::nullopt;
        switch (field) {
            case OverrideField::Origin: if (o.origin.has_value() == v.has_value() && (!v || (o.origin->x == v->x && o.origin->y == v->y && o.origin->z == v->z))) return false; o.origin = v; return true;
            case OverrideField::Angles: if (o.angles.has_value() == v.has_value() && (!v || (o.angles->x == v->x && o.angles->y == v->y && o.angles->z == v->z))) return false; o.angles = v; return true;
            case OverrideField::Scale: if (o.scale.has_value() == v.has_value() && (!v || (o.scale->x == v->x && o.scale->y == v->y && o.scale->z == v->z))) return false; o.scale = v; return true;
            case OverrideField::Deleted: {
                const bool on = value.has_value();
                if (o.deleted == on) return false;
                o.deleted = on;
                return true;
            }
        }
        return false;
    });
}

EditResult setOverrideRef(const BasePtr& base, const std::string& instanceId, const std::string& path, const std::string& key, const std::vector<std::string>& paths) {
    return editOverride(base, instanceId, path, paths.empty() ? "Revert reference" : "Override " + key, [&](core::EntityOverride& o) {
        const auto it = o.refs.find(key);
        if (paths.empty()) {
            if (it == o.refs.end()) return false;
            o.refs.erase(it);
            return true;
        }
        if (it != o.refs.end() && it->second.paths == paths) return false;
        o.refs[key] = core::RefTargets(paths);
        return true;
    });
}

EditResult revertOverride(const BasePtr& base, const std::string& instanceId, const std::string& path) {
    return editInstance(base, instanceId, "Revert overrides", [&](core::PrefabInstance& p) {
        if (!p.overrides.count(path)) return false;
        p.overrides.erase(path);
        return true;
    });
}

} // namespace native::tools
