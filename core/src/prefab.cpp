#include "core/prefab.h"
#include "core/entity_class.h"
#include "core/entdef.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <sstream>
#include <unordered_map>

namespace core {

namespace {

constexpr double kDeg = 3.14159265358979323846 / 180.0;

// ---- small affine algebra (3x3 + translation), double precision ---------------------------------
struct Mat3 {
    double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    Vec3 apply(const Vec3& v) const {
        return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
    }
    Mat3 operator*(const Mat3& o) const {
        Mat3 r;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j];
        return r;
    }
    double det() const {
        return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
               m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    }
};

// Rotation applied to a vector: Ry(yaw) * Rx(pitch) * Rz(roll)  (same as decal.cpp)
Mat3 rotationFromAngles(const Vec3& deg) {
    const double p = deg.x * kDeg, y = deg.y * kDeg, r = deg.z * kDeg;
    const double cp = std::cos(p), sp = std::sin(p), cy = std::cos(y), sy = std::sin(y), cr = std::cos(r), sr = std::sin(r);
    Mat3 R;
    R.m[0][0] = cy * cr + sy * sp * sr; R.m[0][1] = -cy * sr + sy * sp * cr; R.m[0][2] = sy * cp;
    R.m[1][0] = cp * sr;                R.m[1][1] = cp * cr;                 R.m[1][2] = -sp;
    R.m[2][0] = -sy * cr + cy * sp * sr; R.m[2][1] = sy * sr + cy * sp * cr; R.m[2][2] = cy * cp;
    return R;
}

Vec3 anglesFromRotation(const Mat3& R) {
    const double sp = std::clamp(-R.m[1][2], -1.0, 1.0);
    const double pitch = std::asin(sp);
    double yaw, roll;
    if (std::abs(sp) < 1.0 - 1e-9) {
        yaw = std::atan2(R.m[0][2], R.m[2][2]);
        roll = std::atan2(R.m[1][0], R.m[1][1]);
    } else {  // gimbal lock: only yaw -/+ roll is defined; put it all in yaw
        roll = 0;
        yaw = sp > 0 ? std::atan2(R.m[0][1], R.m[0][0]) : std::atan2(-R.m[0][1], R.m[0][0]);
    }
    return {pitch / kDeg, yaw / kDeg, roll / kDeg};
}

struct Xf {
    Mat3 lin;   // rotation * scale (accumulated)
    Mat3 rot;   // rotation only (accumulated)
    Vec3 scale{1, 1, 1};  // accumulated scale (component-wise product)
    Vec3 t{0, 0, 0};
    Vec3 apply(const Vec3& p) const { return lin.apply(p) + t; }
};

Xf compose(const Xf& parent, const PrefabInstance& inst) {
    const Mat3 R = rotationFromAngles(inst.angles);
    const Vec3 s = inst.scale.value_or(Vec3{1, 1, 1});
    Mat3 S;
    S.m[0][0] = s.x; S.m[1][1] = s.y; S.m[2][2] = s.z;
    Xf out;
    out.lin = parent.lin * (R * S);
    out.rot = parent.rot * R;
    out.scale = {parent.scale.x * s.x, parent.scale.y * s.y, parent.scale.z * s.z};
    out.t = parent.apply(inst.origin);
    return out;
}

std::string fmt(double v) {
    std::ostringstream os;
    os.precision(9);
    os << v;
    return os.str();
}
std::string fmtVec(const Vec3& v) { return fmt(v.x) + " " + fmt(v.y) + " " + fmt(v.z); }

bool parseVec(const std::string& s, Vec3& out) {
    std::istringstream is(s);
    return static_cast<bool>(is >> out.x >> out.y >> out.z);
}

// ---- offset keys (DX.16c): positionOffset / rotationOffset transformed with the instance -------
// The same rule as native/src/tools/offsets.cpp: for the instance's linear part m, T' = m.T and a
// rotation offset becomes the conjugated turn m.R.m^-1 (axis m.a, angle +/-theta by the sign of det m).
enum class OffsetKind { None, Position, Rotation };

OffsetKind offsetKindOf(const std::string& type) {
    std::string t = type;
    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (t == "positionoffset") return OffsetKind::Position;
    if (t == "rotationoffset") return OffsetKind::Rotation;
    return OffsetKind::None;
}

struct AxisAngle {
    Vec3 axis{0, 0, 1};
    double angle = 0;
};

AxisAngle axisAngleOf(const Mat3& r) {
    AxisAngle aa;
    double c = (r.m[0][0] + r.m[1][1] + r.m[2][2] - 1) / 2;
    c = std::max(-1.0, std::min(1.0, c));
    aa.angle = std::acos(c);
    if (aa.angle < 1e-9) {  // identity: angle 0, the default axis
        aa.angle = 0;
        return aa;
    }
    if (aa.angle > 180.0 * kDeg - 1e-6) {  // a turn near pi: the antisymmetric part vanishes; the axis is the fixed direction of R
        const double d[3] = {r.m[0][0], r.m[1][1], r.m[2][2]};
        int best = d[1] > d[0] ? 1 : 0;
        if (d[2] > d[best]) best = 2;
        double a[3] = {0, 0, 0};
        a[best] = std::sqrt(std::max(0.0, (d[best] + 1) / 2));
        for (int j = 0; j < 3; ++j)  // the other components' signs from r_best_j = 2 a_best a_j
            if (j != best) a[j] = std::fabs(a[best]) > 1e-9 ? r.m[best][j] / (2 * a[best]) : 0;
        const double l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        aa.axis = l > 1e-9 ? Vec3{a[0] / l, a[1] / l, a[2] / l} : Vec3{1, 0, 0};
        return aa;
    }
    const double s = 2 * std::sin(aa.angle);
    aa.axis = {(r.m[2][1] - r.m[1][2]) / s, (r.m[0][2] - r.m[2][0]) / s, (r.m[1][0] - r.m[0][1]) / s};
    return aa;
}

Mat3 rotationOf(const AxisAngle& aa) {  // Rodrigues
    const double l = std::sqrt(aa.axis.x * aa.axis.x + aa.axis.y * aa.axis.y + aa.axis.z * aa.axis.z);
    const Vec3 k = l > 0 ? Vec3{aa.axis.x / l, aa.axis.y / l, aa.axis.z / l} : Vec3{0, 0, 1};
    const double c = std::cos(aa.angle), s = std::sin(aa.angle), oc = 1 - c;
    Mat3 R;
    R.m[0][0] = c + k.x * k.x * oc;       R.m[0][1] = k.x * k.y * oc - k.z * s; R.m[0][2] = k.x * k.z * oc + k.y * s;
    R.m[1][0] = k.y * k.x * oc + k.z * s; R.m[1][1] = c + k.y * k.y * oc;       R.m[1][2] = k.y * k.z * oc - k.x * s;
    R.m[2][0] = k.z * k.x * oc - k.y * s; R.m[2][1] = k.z * k.y * oc + k.x * s; R.m[2][2] = c + k.z * k.z * oc;
    return R;
}

// Is m a positive uniform scale (the identity of a pure move included)? Such a map leaves a turn as it is, so the stored text is not rewritten.
bool uniformPositiveScale(const Mat3& m) {
    const double s = m.m[0][0];
    if (s <= 0) return false;
    const double eps = 1e-9 * std::max(1.0, s);
    return std::fabs(m.m[1][1] - s) < eps && std::fabs(m.m[2][2] - s) < eps && std::fabs(m.m[0][1]) < eps && std::fabs(m.m[0][2]) < eps &&
           std::fabs(m.m[1][0]) < eps && std::fabs(m.m[2][0]) < eps && std::fabs(m.m[1][2]) < eps && std::fabs(m.m[2][1]) < eps;
}

Vec3 mapPositionOffset(const Vec3& T, const Mat3& m) {
    return m.apply(T);
}

Vec3 mapRotationOffset(const Vec3& deg, const Mat3& m) {
    const AxisAngle aa = axisAngleOf(rotationFromAngles(deg));
    Vec3 a = m.apply(aa.axis);
    const double l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    if (l > 1e-12) a = {a.x / l, a.y / l, a.z / l};
    return anglesFromRotation(rotationOf({a, m.det() < 0 ? -aa.angle : aa.angle}));
}

// Transforms every positionOffset / rotationOffset key of the entity's class with the instance's linear part m
// (a key that is unset or not three numbers is left as it is; with no definitions nothing is touched).
void mapOffsetKeys(Entity& e, const Mat3& m, const EntityDefinitions* defs) {
    if (!defs) return;
    const bool keepsTurns = uniformPositiveScale(m);
    const bool identity = keepsTurns && std::fabs(m.m[0][0] - 1) < 1e-12;
    const EntClass* cls = defs->find(e.classname);
    if (!cls) return;
    for (const EntKey& k : cls->keys) {
        const OffsetKind kind = offsetKindOf(k.type);
        if (kind == OffsetKind::None || identity || (kind == OffsetKind::Rotation && keepsTurns)) continue;
        const auto it = e.keyvalues.find(k.key);
        if (it == e.keyvalues.end()) continue;
        Vec3 v;
        if (!parseVec(it->second, v)) continue;
        it->second = fmtVec(kind == OffsetKind::Position ? mapPositionOffset(v, m) : mapRotationOffset(v, m));
    }
}

// ---- the walker ----------------------------------------------------------------------------------
struct RefSlot {
    std::string key;
    std::vector<std::string> paths;  // one target, or several that are meant to share one name
    size_t scopeLen;  // number of leading instance ids of the entity's chain the path is relative to
};

struct Node {
    Entity entity;
    std::vector<std::string> chainIds;    // instance ids from the root (without "root")
    std::vector<std::string> chainNames;  // effective instance names, same length
    Guid sourceId;
    std::vector<RefSlot> refs;
};

struct Walker {
    const DocumentLoader& loader;
    int maxDepth;
    const EntityDefinitions* defs;
    std::vector<std::string> visited;
    std::vector<Node> out;

    void emit(const Entity& src, const Xf& xf, const std::vector<const PrefabInstance*>& chain,
              const std::vector<std::string>& chainNames) {
        // overrides: inner -> outer so the outer instance wins. Path = ids below that instance + entity id.
        Entity e = src;
        std::vector<RefSlot> refs;
        for (const auto& [k, v] : src.refs) refs.push_back({k, v.paths, chain.size()});
        for (size_t j = chain.size(); j-- > 0;) {
            std::string path;
            for (size_t i = j + 1; i < chain.size(); ++i) path += chain[i]->id + "/";
            path += src.id;
            const auto it = chain[j]->overrides.find(path);
            if (it == chain[j]->overrides.end()) continue;
            const EntityOverride& ov = it->second;
            if (ov.deleted) return;
            for (const auto& [k, v] : ov.keyvalues) e.keyvalues[k] = v;
            for (const auto& [k, v] : ov.refs) {
                refs.erase(std::remove_if(refs.begin(), refs.end(), [&](const RefSlot& r) { return r.key == k; }), refs.end());
                refs.push_back({k, v.paths, j});  // written in instance j's override -> relative to j's parent scope
            }
            if (ov.origin) e.origin = *ov.origin;
            if (ov.angles) e.angles = *ov.angles;
            if (ov.scale) e.keyvalues["modelscale_vec"] = fmtVec(*ov.scale);
        }
        // transform into root space
        const Mat3 localRot = rotationFromAngles(e.angles);
        e.origin = xf.apply(e.origin);
        e.angles = anglesFromRotation(xf.rot * rotationFromAngles(e.angles));
        mapOffsetKeys(e, xf.lin, defs);
        const bool mirrored = xf.lin.det() < 0;
        for (auto& b : e.brushes) {
            for (auto& v : b.vertices) v = xf.apply(v);
            if (mirrored)
                for (auto& f : b.faces) {
                    std::reverse(f.loop.begin(), f.loop.end());
                    std::reverse(f.uvs.begin(), f.uvs.end());
                }
        }
        const bool identityScale = std::abs(xf.scale.x - 1) < 1e-12 && std::abs(xf.scale.y - 1) < 1e-12 && std::abs(xf.scale.z - 1) < 1e-12;
        if (!identityScale && e.classname == "decal" && e.brushes.empty()) {
            // a decal's size lives in width / height / depth along its own axes (x / z / y before `angles`);
            // the instance scale stretches each axis by the length of the transformed axis vector
            const struct { const char* key; Vec3 axis; double dflt; } dims[3] = {{"width", {1, 0, 0}, 1.0}, {"height", {0, 0, 1}, 1.0}, {"depth", {0, 1, 0}, 0.5}};
            for (const auto& d : dims) {
                const Vec3 v = xf.lin.apply(localRot.apply(d.axis));
                double cur = d.dflt;
                const auto it = e.keyvalues.find(d.key);
                if (it != e.keyvalues.end()) { char* end = nullptr; const double x = std::strtod(it->second.c_str(), &end); if (end != it->second.c_str() && x > 1e-6) cur = x; }
                e.keyvalues[d.key] = fmt(cur * std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z));
            }
        } else if (!identityScale && e.brushes.empty()) {
            Vec3 cur{1, 1, 1};
            const auto it = e.keyvalues.find("modelscale_vec");
            if (it != e.keyvalues.end()) parseVec(it->second, cur);
            e.keyvalues["modelscale_vec"] = fmtVec({cur.x * xf.scale.x, cur.y * xf.scale.y, cur.z * xf.scale.z});
        }
        Node n;
        n.entity = std::move(e);
        for (const auto* p : chain) n.chainIds.push_back(p->id);
        n.chainNames = chainNames;
        n.sourceId = src.id;
        n.refs = std::move(refs);
        out.push_back(std::move(n));
    }

    void walk(const Document& doc, const Xf& xf, std::vector<const PrefabInstance*>& chain,
              std::vector<std::string>& chainNames) {
        if (static_cast<int>(chain.size()) + 1 > maxDepth) {
            std::string s;
            for (auto* p : chain) s += p->id + "/";
            throw PrefabResolveError("prefab inclusion exceeds max depth (" + std::to_string(maxDepth) + ") at instance path root/" + s);
        }
        for (const auto& e : doc.entities) emit(e, xf, chain, chainNames);

        const std::vector<std::string> names = effectiveInstanceNames(doc);
        for (size_t i = 0; i < doc.prefabInstances.size(); ++i) {
            const PrefabInstance& inst = doc.prefabInstances[i];
            const std::string key = normalizeAssetPath(inst.file);
            if (std::find(visited.begin(), visited.end(), key) != visited.end()) {
                std::string c;
                for (auto& p : visited) c += p + " -> ";
                throw PrefabResolveError("prefab cycle detected: " + c + key);
            }
            const Document& child = loader(key);
            visited.push_back(key);
            chain.push_back(&inst);
            chainNames.push_back(names[i]);
            walk(child, compose(xf, inst), chain, chainNames);
            chainNames.pop_back();
            chain.pop_back();
            visited.pop_back();
        }
    }
};

std::vector<Node> walkAll(const Document& root, const DocumentLoader& loader, int maxDepth, const std::string& rootPath,
                          const EntityDefinitions* definitions) {
    Walker w{loader, maxDepth, definitions, {}, {}};
    if (!rootPath.empty()) w.visited.push_back(normalizeAssetPath(rootPath));
    std::vector<const PrefabInstance*> chain;
    std::vector<std::string> names;
    w.walk(root, Xf{}, chain, names);
    return std::move(w.out);
}

std::vector<std::string> pathWithRoot(const std::vector<std::string>& ids) {
    std::vector<std::string> p{"root"};
    p.insert(p.end(), ids.begin(), ids.end());
    return p;
}

std::string join(const std::vector<std::string>& v, const char* sep, size_t count) {
    std::string s;
    for (size_t i = 0; i < count && i < v.size(); ++i) s += (i ? sep : "") + v[i];
    return s;
}

}  // namespace

std::string normalizeAssetPath(const std::string& path) {
    return std::filesystem::path(path).lexically_normal().generic_string();
}

std::vector<ResolvedEntity> resolvePrefabs(const Document& root, const DocumentLoader& loader,
                                            const ResolveOptions& opts, const std::string& rootPath) {
    std::vector<ResolvedEntity> out;
    for (auto& n : walkAll(root, loader, opts.maxDepth, rootPath, opts.definitions)) {
        std::map<std::string, size_t> scopes;
        n.entity.refs.clear();
        for (const RefSlot& r : n.refs) {
            n.entity.refs[r.key] = RefTargets(r.paths);
            scopes[r.key] = r.scopeLen;
        }
        out.push_back(ResolvedEntity{std::move(n.entity), pathWithRoot(n.chainIds), n.sourceId, std::move(scopes)});
    }
    return out;
}

FlattenResult flattenForCompile(const Document& root, const DocumentLoader& loader, const FlattenOptions& opts,
                                const std::string& rootPath) {
    std::vector<Node> nodes = walkAll(root, loader, opts.maxDepth, rootPath, opts.definitions);
    FlattenResult res;

    // index: full id path ("inst/inst/entity") -> node
    std::unordered_map<std::string, size_t> index;
    for (size_t i = 0; i < nodes.size(); ++i) {
        std::string full = join(nodes[i].chainIds, "/", nodes[i].chainIds.size());
        full += (full.empty() ? "" : "/") + nodes[i].sourceId;
        index[full] = i;
    }

    std::vector<std::string> resolved(nodes.size());
    auto nameOf = [&](size_t i) -> const std::string& {
        Node& n = nodes[i];
        if (resolved[i].empty()) {
            const auto it = n.entity.keyvalues.find(opts.nameKey);
            const std::string own = it != n.entity.keyvalues.end() ? it->second : "";
            if (!own.empty()) {
                resolved[i] = n.chainNames.empty() ? own : join(n.chainNames, "|", n.chainNames.size()) + "|" + own;
            }
        }
        return resolved[i];
    };

    // 1) every entity's own resolved name
    for (size_t i = 0; i < nodes.size(); ++i) nameOf(i);

    // 2) refs -> resolved names of their targets
    for (size_t i = 0; i < nodes.size(); ++i) {
        Node& n = nodes[i];
        std::sort(n.refs.begin(), n.refs.end(), [](const RefSlot& a, const RefSlot& b) { return a.key < b.key; });
        for (const auto& r : n.refs) {
            const std::string who = "entity '" + (n.chainIds.empty() ? "" : join(n.chainIds, "/", n.chainIds.size()) + "/") + n.sourceId + "'";
            std::vector<size_t> targets;
            for (const std::string& path : r.paths) {
                std::string full = join(n.chainIds, "/", r.scopeLen);
                full += (full.empty() ? "" : "/") + path;
                const auto hit = index.find(full);
                if (hit == index.end()) res.problems.push_back(who + ": ref '" + r.key + "' -> '" + path + "' does not resolve (target missing or deleted)");
                else if (std::find(targets.begin(), targets.end(), hit->second) == targets.end()) targets.push_back(hit->second);
            }
            if (targets.empty()) {
                n.entity.keyvalues.erase(r.key);
                continue;
            }
            // The key holds ONE name, so several targets must share it (a name may belong to any number of entities; every one of them is triggered).
            // The first named target gives the name; an unnamed target joins it; a target with another name cannot be reached through this key.
            size_t named = targets.size();
            for (size_t k = 0; k < targets.size() && named == targets.size(); ++k) if (!nameOf(targets[k]).empty()) named = k;
            if (named == targets.size()) {
                // referenced but unnamed: give it a stable generated name
                const size_t t = targets[0];
                std::string prefix = nodes[t].chainNames.empty() ? "" : join(nodes[t].chainNames, "|", nodes[t].chainNames.size()) + "|";
                resolved[t] = prefix + nodes[t].sourceId;
                res.problems.push_back("entity '" + nodes[t].sourceId + "' is referenced but has no '" + opts.nameKey + "'; generated '" + resolved[t] + "'");
                named = 0;
            }
            const std::string chosen = resolved[targets[named]];
            for (const size_t t : targets) {
                if (resolved[t].empty()) {
                    resolved[t] = chosen;
                    res.problems.push_back("entity '" + nodes[t].sourceId + "' is referenced together with '" + chosen + "' and has no '" + opts.nameKey + "'; it takes that name");
                } else if (resolved[t] != chosen) {
                    res.problems.push_back(who + ": ref '" + r.key + "' has targets with different names ('" + chosen + "', '" + resolved[t] + "'); only '" + chosen + "' is written");
                }
            }
            n.entity.keyvalues[r.key] = chosen;
        }
    }

    // 3) write names, emit (several entities may share a name: that is how one reference triggers many)
    for (size_t i = 0; i < nodes.size(); ++i) {
        Node& n = nodes[i];
        if (!resolved[i].empty()) {
            n.entity.keyvalues[opts.nameKey] = resolved[i];
        }
        n.entity.refs.clear();
        if (EntityClassRegistry::isEditorOnly(n.entity.classname)) continue;  // editor-only volumes never reach the compiler
        res.entities.push_back(FlattenedEntity{std::move(n.entity), resolved[i], n.chainNames, pathWithRoot(n.chainIds), n.sourceId});
    }
    return res;
}

}  // namespace core
