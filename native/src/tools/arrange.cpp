// tools/arrange -- see arrange.h.
#include "tools/arrange.h"

#include <algorithm>
#include <set>
#include <string>

#include "tools/select_ops.h"

namespace native::tools {

namespace {

using Base = std::shared_ptr<const doc::DocumentVersion>;

EditResult refusedArrange(std::string why) {
    EditResult r;
    r.error = std::move(why);
    return r;
}

// Whole objects: a face stands for its brush, each object once.
std::vector<doc::SelRef> objectsOf(const std::vector<doc::SelRef>& sels) {
    std::vector<doc::SelRef> out;
    for (doc::SelRef s : sels) {
        s.faceId.reset();
        if (!s.instancePath.empty() && !s.isInstance()) continue;   // inside an instance: its overrides are edited elsewhere
        if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(std::move(s));
    }
    return out;
}

// Duplicates the objects and applies `map` to the copies; `version` and `select` accumulate over calls.
bool addCopy(Base& version, std::vector<doc::SelRef>& select, const std::vector<doc::SelRef>& objects, const Affine& map, bool flip, const ArrangeContext& ctx,
             std::string& error) {
    EditResult copy = duplicateSelection(version, objects);
    if (!copy.ok()) {
        error = copy.error;
        return false;
    }
    const Base moved = transformSelections(copy.version, copy.select, map, flip, ctx.lockUv, ctx.defs);
    if (!moved) {
        error = "A copy would not be a valid brush";
        return false;
    }
    version = moved;
    select.insert(select.end(), copy.select.begin(), copy.select.end());
    return true;
}

struct Bounded {
    doc::SelRef ref;
    V3 lo, hi;
};
std::vector<Bounded> boundedObjects(const doc::DocumentVersion& d, const std::vector<doc::SelRef>& sels) {
    std::vector<Bounded> out;
    for (const doc::SelRef& r : objectsOf(sels)) {
        Bounded b{r, {}, {}};
        if (itemBounds(d, {r}, b.lo, b.hi)) out.push_back(std::move(b));
    }
    return out;
}

EditResult moveObjects(const Base& base, const std::vector<Bounded>& objects, const std::vector<V3>& deltas, const ArrangeContext& ctx, const char* label) {
    EditResult r;
    Base version = base;
    for (size_t i = 0; i < objects.size(); ++i) {
        const V3& d = deltas[i];
        if (std::abs(d[0]) < 1e-9 && std::abs(d[1]) < 1e-9 && std::abs(d[2]) < 1e-9) continue;
        const Base next = transformSelections(version, {objects[i].ref}, translateBy(d), false, ctx.lockUv, ctx.defs);
        if (!next) return refusedArrange("A moved brush would not be valid");
        version = next;
    }
    if (version == base) return r;   // nothing to do
    r.version = version;
    r.label = label;
    return r;
}

} // namespace

EditResult arrayCopies(const Base& base, const std::vector<doc::SelRef>& sels, int count, const V3& step, const ArrangeContext& ctx) {
    const std::vector<doc::SelRef> objects = objectsOf(sels);
    if (!base || objects.empty()) return refusedArrange("Array: select something first");
    if (count < 1 || count > 500) return refusedArrange("Array: between 1 and 500 copies");
    EditResult r;
    Base version = base;
    for (int k = 1; k <= count; ++k)
        if (!addCopy(version, r.select, objects, translateBy({step[0] * k, step[1] * k, step[2] * k}), false, ctx, r.error)) return r;
    r.version = version;
    r.label = "Array of " + std::to_string(count);
    return r;
}

EditResult radialCopies(const Base& base, const std::vector<doc::SelRef>& sels, int count, int axis, double degrees, const V3& pivot, const ArrangeContext& ctx) {
    const std::vector<doc::SelRef> objects = objectsOf(sels);
    if (!base || objects.empty()) return refusedArrange("Radial array: select something first");
    if (count < 1 || count > 500 || axis < 0 || axis > 2) return refusedArrange("Radial array: between 1 and 500 copies");
    const bool full = std::abs(std::abs(degrees) - 360.0) < 1e-9;
    const double each = degrees / (full ? count + 1 : count);
    V3 about{0, 0, 0};
    about[static_cast<size_t>(axis)] = 1;
    EditResult r;
    Base version = base;
    for (int k = 1; k <= count; ++k)
        if (!addCopy(version, r.select, objects, rotateAbout(pivot, about, each * k * 3.14159265358979323846 / 180.0), false, ctx, r.error)) return r;
    r.version = version;
    r.label = "Radial array of " + std::to_string(count);
    return r;
}

EditResult mirrorCopy(const Base& base, const std::vector<doc::SelRef>& sels, int axis, const ArrangeContext& ctx) {
    const std::vector<doc::SelRef> objects = objectsOf(sels);
    V3 lo, hi;
    if (!base || objects.empty() || axis < 0 || axis > 2 || !itemBounds(*base, objects, lo, hi)) return refusedArrange("Mirrored copy: select something first");
    V3 factors{1, 1, 1};
    factors[static_cast<size_t>(axis)] = -1;
    EditResult r;
    Base version = base;
    if (!addCopy(version, r.select, objects, scaleAbout(hi, factors), true, ctx, r.error)) return r;
    r.version = version;
    r.label = "Mirrored copy";
    return r;
}

EditResult alignObjects(const Base& base, const std::vector<doc::SelRef>& sels, int axis, AlignTo to, const ArrangeContext& ctx) {
    if (!base || axis < 0 || axis > 2) return {};
    const std::vector<Bounded> objects = boundedObjects(*base, sels);
    if (objects.size() < 2) return refusedArrange("Align: select two objects or more");
    const size_t a = static_cast<size_t>(axis);
    const auto at = [&](const V3& lo, const V3& hi) { return to == AlignTo::Min ? lo[a] : to == AlignTo::Max ? hi[a] : (lo[a] + hi[a]) / 2; };
    V3 lo = objects[0].lo, hi = objects[0].hi;
    for (const Bounded& o : objects)
        for (size_t k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], o.lo[k]);
            hi[k] = std::max(hi[k], o.hi[k]);
        }
    std::vector<V3> deltas;
    for (const Bounded& o : objects) {
        V3 d{0, 0, 0};
        d[a] = at(lo, hi) - at(o.lo, o.hi);
        deltas.push_back(d);
    }
    return moveObjects(base, objects, deltas, ctx, "Align");
}

EditResult distributeObjects(const Base& base, const std::vector<doc::SelRef>& sels, int axis, const ArrangeContext& ctx) {
    if (!base || axis < 0 || axis > 2) return {};
    std::vector<Bounded> objects = boundedObjects(*base, sels);
    if (objects.size() < 3) return refusedArrange("Distribute: select three objects or more");
    const size_t a = static_cast<size_t>(axis);
    const auto middle = [a](const Bounded& o) { return (o.lo[a] + o.hi[a]) / 2; };
    std::stable_sort(objects.begin(), objects.end(), [&](const Bounded& x, const Bounded& y) { return middle(x) < middle(y); });
    const double first = middle(objects.front()), gap = (middle(objects.back()) - first) / static_cast<double>(objects.size() - 1);
    std::vector<V3> deltas;
    for (size_t i = 0; i < objects.size(); ++i) {
        V3 d{0, 0, 0};
        d[a] = first + gap * static_cast<double>(i) - middle(objects[i]);
        deltas.push_back(d);
    }
    return moveObjects(base, objects, deltas, ctx, "Distribute");
}

namespace {

// Moves the origin of every selected brush entity to `point`, else to the middle of its own brushes.
EditResult moveOrigins(const Base& base, const std::vector<doc::SelRef>& sels, const std::optional<V3>& point, const char* label, const char* refusal) {
    if (!base) return {};
    EditResult r;
    Base version = base;
    std::set<std::string> done;
    for (const doc::SelRef& s : sels) {
        if (!s.instancePath.empty() || !done.insert(s.entityId).second) continue;
        const int ei = base->findEntity(s.entityId);
        if (ei < 0) continue;
        const doc::EntityNode& node = *base->entities[static_cast<size_t>(ei)];
        V3 lo, hi;
        if (node.typed.classname == "worldspawn" || node.brushes.empty() || !itemBounds(*base, {doc::SelRef::entity(s.entityId)}, lo, hi)) continue;
        const core::Vec3 o = node.typed.origin;
        const V3 to = point ? *point : V3{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
        const V3 delta{to[0] - o.x, to[1] - o.y, to[2] - o.z};
        if (std::abs(delta[0]) < 1e-9 && std::abs(delta[1]) < 1e-9 && std::abs(delta[2]) < 1e-9) continue;
        const Base next = moveEntityOrigin(version, s.entityId, delta);
        if (next) version = next;
    }
    if (version == base) return refusedArrange(refusal);
    r.version = version;
    r.label = label;
    return r;
}

} // namespace

EditResult originToCentre(const Base& base, const std::vector<doc::SelRef>& sels) {
    return moveOrigins(base, sels, std::nullopt, "Origin to centre", "Origin to centre: select a brush entity whose origin is elsewhere");
}

EditResult originToPoint(const Base& base, const std::vector<doc::SelRef>& sels, const V3& point) {
    return moveOrigins(base, sels, point, "Origin to pivot", "Origin to pivot: select a brush entity whose origin is elsewhere");
}

} // namespace native::tools
