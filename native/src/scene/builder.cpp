// scene/builder -- see builder.h.
#include "scene/builder.h"

#include <core/entity_class.h>

#include <algorithm>
#include <chrono>

#include "base/hash.h"
#include "scene/relief.h"
#include "scene/render_mesh.h"

namespace native::scene {

using Clock = std::chrono::steady_clock;

struct SceneBuilder::BrushInfo {
    doc::Box box;
    bool additive = false;     // a solid brush that gets surfaces
    bool cutter = false;       // a subtractive brush that carves
    uint64_t hash = 0;         // content: BrushNode::contentHash, or a hash of the typed brush for prefab brushes
    std::string classname;     // of the owning entity (the carve scope looks at it)
    const core::Brush* brush = nullptr;   // the authored brush (a node of the version / the prefab expansion the build holds)
};

struct SceneBuilder::Build {
    uint64_t generation = 0;
    std::shared_ptr<const doc::DocumentVersion> version;
    std::shared_ptr<const doc::Expansion> prefabs;
    std::shared_ptr<Index> index;                          // every brush of the version (and of the prefab expansion)
    std::vector<ObjectKey> keys;                           // the affected ones: one job each
    std::unordered_map<ObjectKey, ObjectProducts, ObjectKey::Hash> done;
    size_t finished = 0;

    // phase 2 (T3.3): relief, after every surface of the build is known
    int phase = 1;
    bool full = false;          // everything is rebuilt (a load): newer changes cancel it
    bool reliefAll = false;
    ReliefEnv env;
    std::shared_ptr<const SceneSnapshot> baseAtStart;       // the complete snapshot the unaffected objects come from
    std::unordered_map<std::string, const core::Brush*> parents;   // instance + 0x1f + brush id -> the authored brush (nodes held by `version` / `prefabs`)
    std::vector<ObjectKey> reliefKeys;
    std::vector<std::pair<ObjectKey, const BrushInfo*>> solids;    // every solid object: the neighbour search of the relief jobs
    struct ReliefDone {
        std::shared_ptr<const ObjectGeometry> geometry;
        uint64_t hash = 0;
    };
    std::unordered_map<ObjectKey, ReliefDone, ObjectKey::Hash> reliefDone;
    size_t reliefFinished = 0;

    const ObjectProducts* productsOf(const ObjectKey& key) const {
        const auto d = done.find(key);
        if (d != done.end()) return &d->second;
        if (baseAtStart) {
            const auto b = baseAtStart->objects.find(key);
            if (b != baseAtStart->objects.end()) return &b->second;
        }
        return nullptr;
    }
};

namespace {

uint64_t mix(uint64_t h, uint64_t v) { return base::hashCombine(h, v); }
uint64_t mixString(uint64_t h, const std::string& s) { return base::hashCombine(h, base::hashString(s)); }
template <class T>
uint64_t mixVector(uint64_t h, const std::vector<T>& v) {
    return v.empty() ? mix(h, 0) : base::hashCombine(h, base::hashBytes(v.data(), v.size() * sizeof(T)));
}

// A hash of everything a brush's surfaces depend on, from its typed value (prefab brushes have no JSON node).
uint64_t hashBrushTyped(const core::Brush& b) {
    uint64_t h = mixString(0, b.id);
    h = mix(h, b.op == core::BrushOp::Add ? 1 : 2);
    h = mix(h, (b.carve.self ? 1u : 0u) | (b.carve.structural ? 2u : 0u) | (b.carve.nonStructural ? 4u : 0u));
    h = mixVector(h, b.vertices);
    for (const core::BrushFace& f : b.faces) {
        h = mix(h, f.id);
        h = mixVector(h, f.loop);
        h = mixString(h, f.texture);
        h = mixVector(h, f.uvs);
        h = mix(h, f.lookHash);
        h = base::hashCombine(h, base::hashBytes(&f.lightmapScale, sizeof f.lightmapScale));
        h = base::hashCombine(h, base::hashBytes(&f.projection, sizeof f.projection));
    }
    h = mixVector(h, b.smoothEdges);
    return h;
}

size_t bytesOf(const std::vector<core::LightSurface>& s) {
    size_t n = sizeof(s) + s.capacity() * sizeof(core::LightSurface);
    for (const auto& x : s) n += x.verts.capacity() * sizeof(core::Vec3) + x.texture.capacity() + x.entityId.capacity() + x.brushId.capacity();
    return n;
}

constexpr double kEps = 1e-3;
bool overlaps(const doc::Box& a, const doc::Box& b) {
    if (!a.valid() || !b.valid()) return false;
    return a.mn.x <= b.mx.x + kEps && b.mn.x <= a.mx.x + kEps && a.mn.y <= b.mx.y + kEps && b.mn.y <= a.mx.y + kEps && a.mn.z <= b.mx.z + kEps &&
           b.mn.z <= a.mx.z + kEps;
}

void mergeInto(doc::ChangeSet& into, const doc::ChangeSet& more) {
    if (into.fromVersion == 0 && into.toVersion == 0) into.fromVersion = more.fromVersion;
    into.toVersion = more.toVersion;
    into.all = into.all || more.all;
    into.brushes.insert(into.brushes.end(), more.brushes.begin(), more.brushes.end());
    into.entities.insert(into.entities.end(), more.entities.begin(), more.entities.end());
}

const std::shared_ptr<const std::vector<core::LightSurface>>& noSurfaces() {
    static const auto empty = std::make_shared<const std::vector<core::LightSurface>>();
    return empty;
}

// The authored form of a brush of the version, as it is drawn until its products exist; nullopt = no such brush.
std::optional<ObjectProducts> authoredProducts(const doc::DocumentVersion& v, const ObjectKey& key) {
    const int e = v.findEntity(key.entityId);
    const int b = e < 0 ? -1 : v.findBrush(key.entityId, key.brushId);
    if (b < 0) return std::nullopt;
    const doc::EntityNode& en = *v.entities[static_cast<size_t>(e)];
    const core::Brush& brush = en.brushes[static_cast<size_t>(b)]->brush;
    ObjectProducts p;
    p.surfaces = noSurfaces();
    p.bounds = doc::brushBox(brush);
    p.preview = true;
    p.additive = brush.op == core::BrushOp::Add && !core::EntityClassRegistry::isEditorOnly(en.typed.classname);
    if (p.additive) p.raw = buildRawMesh(brush, false);
    else p.render = buildRawMesh(brush, true);
    return p;
}

} // namespace

SceneBuilder::SceneBuilder(base::JobPool& pool, size_t cacheBudgetBytes) : pool_(pool), cache_(cacheBudgetBytes / 4 * 3), reliefCache_(cacheBudgetBytes / 4) {}

SceneBuilder::~SceneBuilder() {
    std::unique_lock<std::mutex> lock(mutex_);
    shuttingDown_ = true;
    ++generation_;   // running jobs stop at their next step
    pending_.reset();
    idleCv_.wait(lock, [&] { return outstanding_ == 0; });
}

void SceneBuilder::setPreviewAfterMs(int ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    previewAfterMs_ = ms;
}

void SceneBuilder::setListener(Listener l) {
    std::lock_guard<std::mutex> lock(mutex_);
    listener_ = std::move(l);
}

std::shared_ptr<const SceneSnapshot> SceneBuilder::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return published_;
}

bool SceneBuilder::idle() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return outstanding_ == 0 && !pending_;
}

bool SceneBuilder::waitIdle(int timeoutMs) {
    std::unique_lock<std::mutex> lock(mutex_);
    return idleCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return outstanding_ == 0 && !pending_; });
}

BuilderStats SceneBuilder::stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    BuilderStats s = stats_;
    s.jobs = jobsDone_;
    s.computed = computed_;
    s.cacheHits = hits_;
    s.abandoned = abandoned_;
    s.reliefJobs = reliefJobs_;
    s.reliefComputed = reliefComputed_;
    s.reliefHits = reliefHits_;
    return s;
}

std::vector<ObjectKey> SceneBuilder::lastAffected() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastAffected_;
}

// ---- submit ------------------------------------------------------------------------------------------------------------------------

void SceneBuilder::submit(std::shared_ptr<const doc::DocumentVersion> version, const doc::ChangeSet& changes,
                          std::shared_ptr<const doc::Expansion> prefabs) {
    std::vector<std::function<void()>> after;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++stats_.submits;
        if (shuttingDown_ || !version) return;
        mergeInto(sincePublish_, changes);
        if (changes.all) preview_.clear();   // another document: nothing shown of the old one carries over
        if (outstanding_ > 0) {
            // Jobs of the running build read the core::Document: the next build starts when the last one is out.
            if (!pending_) pending_ = Pending{std::move(version), std::move(prefabs), changes, false};
            else {
                pending_->version = std::move(version);
                pending_->prefabs = std::move(prefabs);
                mergeInto(pending_->changes, changes);
            }
            if (changes.all || (current_ && current_->full)) ++generation_;   // cancelled; a small build finishes and is shown
            previewLocked(changes, after);
        } else {
            startBuildLocked(Pending{std::move(version), std::move(prefabs), changes}, after);
        }
    }
    for (auto& f : after) f();
}

namespace {
// The first component of a prefab instance string ("a/b" -> "a"): the id of the instance of the document.
std::string topInstance(const std::string& instance) {
    const size_t slash = instance.find('/');
    return slash == std::string::npos ? instance : instance.substr(0, slash);
}
} // namespace

void SceneBuilder::patchCoreDocLocked(const Pending& p, const doc::ChangeSet& sinceApplied) {
    bool full = !appliedVersion_ || sinceApplied.all;
    if (!full)
        for (const auto& ce : sinceApplied.entities)
            if (ce.instance.empty() && (!ce.before.valid() || !ce.after.valid())) full = true;   // an entity came or went
    std::vector<std::string> refresh;
    if (!full) {
        for (const auto& ce : sinceApplied.entities)
            if (ce.instance.empty() && !ce.entityId.empty()) refresh.push_back(ce.entityId);
        for (const auto& cb : sinceApplied.brushes)
            if (cb.instance.empty()) refresh.push_back(cb.entityId);
        std::sort(refresh.begin(), refresh.end());
        refresh.erase(std::unique(refresh.begin(), refresh.end()), refresh.end());
        for (const std::string& id : refresh) {
            const int node = p.version->findEntity(id);
            auto at = coreIndex_.find(id);
            if (node < 0 || at == coreIndex_.end()) {
                full = true;
                break;
            }
            const doc::EntityNode& n = *p.version->entities[static_cast<size_t>(node)];
            core::Entity e = n.typed;
            e.brushes.clear();
            e.brushes.reserve(n.brushes.size());
            for (const auto& b : n.brushes) e.brushes.push_back(b->brush);
            coreDoc_.entities[at->second] = std::move(e);
        }
    }
    if (full) {
        coreDoc_ = doc::toCoreDocument(*p.version);
        coreIndex_.clear();
        for (size_t i = 0; i < coreDoc_.entities.size(); ++i) coreIndex_.emplace(coreDoc_.entities[i].id, i);
    }
    if (!appliedVersion_ || p.prefabs != appliedExpansion_) coreResolved_ = p.prefabs ? p.prefabs->flat() : std::vector<core::ResolvedEntity>();
    appliedVersion_ = p.version;
    appliedExpansion_ = p.prefabs;
}

void SceneBuilder::startBuildLocked(Pending p, std::vector<std::function<void()>>& afterUnlock) {
    ++stats_.builds;
    auto build = std::make_shared<Build>();
    build->generation = ++generation_;
    build->version = p.version;
    build->prefabs = p.prefabs;

    // the index of everything in the new version
    auto index = std::make_shared<Index>();
    const auto addBrush = [&](ObjectKey key, const core::Brush& brush, uint64_t hash, const std::string& classname) {
        BrushInfo info;
        info.box = doc::brushBox(brush);
        const bool editorOnly = core::EntityClassRegistry::isEditorOnly(classname);
        info.additive = brush.op == core::BrushOp::Add && !editorOnly;
        info.cutter = brush.op == core::BrushOp::Subtract && !editorOnly;
        info.hash = hash;
        info.classname = classname;
        info.brush = &brush;
        index->emplace(std::move(key), std::move(info));
    };
    for (const auto& en : p.version->entities)
        for (const auto& bn : en->brushes) addBrush({"", en->typed.id, bn->brush.id}, bn->brush, bn->contentHash, en->typed.classname);
    if (p.prefabs)
        for (const auto& inst : p.prefabs->instances)
            for (const core::ResolvedEntity& re : *inst->entities)
                for (const core::Brush& b : re.entity.brushes)
                    addBrush({core::instanceString(re.instancePath), re.entity.id, b.id}, b, hashBrushTyped(b), re.entity.classname);
    build->index = index;

    // what changed since the last complete snapshot (superseded builds included)
    doc::ChangeSet since = sinceBase_;
    mergeInto(since, p.changes);
    sinceBase_ = since;

    build->full = since.all || !base_;
    buildStart_ = Clock::now();

    // the affected set
    std::unordered_set<ObjectKey, ObjectKey::Hash> affected;
    if (since.all || !base_) {
        for (const auto& [key, info] : *index) affected.insert(key);
    } else {
        struct Dirty {
            ObjectKey key;
            doc::Box before, after;
        };
        std::vector<Dirty> dirty;
        for (const auto& cb : since.brushes) dirty.push_back({{cb.instance, cb.entityId, cb.brushId}, cb.before, cb.after});
        // an entity whose class changed: its brushes carve and are carved by another scope
        for (const auto& ce : since.entities)
            if (ce.instance.empty() && (ce.kinds & doc::Class)) {
                for (const auto* idx : {index.get(), baseIndex_.get()})
                    for (const auto& [key, info] : *idx)
                        if (key.instance.empty() && key.entityId == ce.entityId) dirty.push_back({key, info.box, info.box});
            }
        // a prefab instance whose expansion changed: every brush of it, old and new
        if (p.prefabs != base_->prefabs) {
            std::unordered_set<std::string> changedInstances;
            std::unordered_map<std::string, const doc::InstanceExpansion*> before;
            if (base_->prefabs)
                for (const auto& i : base_->prefabs->instances) before[i->instanceId] = i.get();
            if (p.prefabs)
                for (const auto& i : p.prefabs->instances) {
                    auto it = before.find(i->instanceId);
                    if (it == before.end() || it->second != i.get()) changedInstances.insert(i->instanceId);
                    if (it != before.end()) before.erase(it);
                }
            for (const auto& [id, ptr] : before) changedInstances.insert(id);
            if (!changedInstances.empty())
                for (const auto* idx : {index.get(), baseIndex_.get()})
                    for (const auto& [key, info] : *idx)
                        if (!key.instance.empty() && changedInstances.count(topInstance(key.instance))) dirty.push_back({key, info.box, info.box});
        }
        for (const Dirty& d : dirty) {
            const auto now = index->find(d.key);
            const auto was = baseIndex_->find(d.key);
            if (now != index->end()) affected.insert(d.key);
            const bool cutter = (now != index->end() && now->second.cutter) || (was != baseIndex_->end() && was->second.cutter);
            if (!cutter) continue;
            // a subtractive brush changed (or came, or went): every solid brush it overlaps, at its old and its new place
            for (const auto& [key, info] : *index)
                if (info.additive && (overlaps(info.box, d.before) || overlaps(info.box, d.after))) affected.insert(key);
        }
    }
    build->keys.assign(affected.begin(), affected.end());
    std::sort(build->keys.begin(), build->keys.end());
    lastAffected_ = build->keys;

    patchCoreDocLocked(p, p.changes);

    build->env = env_;
    build->reliefAll = p.reliefAll;
    build->baseAtStart = base_;
    if (build->env) {
        // the authored brushes the texture layout of a piece looks its face up in
        for (const auto& en : p.version->entities)
            for (const auto& bn : en->brushes) build->parents.emplace(std::string() + '\x1f' + bn->brush.id, &bn->brush);
        if (p.prefabs)
            for (const auto& inst : p.prefabs->instances)
                for (const core::ResolvedEntity& re : *inst->entities)
                    for (const core::Brush& b : re.entity.brushes) build->parents.emplace(core::instanceString(re.instancePath) + '\x1f' + b.id, &b);
    }

    current_ = build;
    if (build->keys.empty()) {
        afterSurfacesLocked(build, afterUnlock);
        idleCv_.notify_all();
        return;
    }
    outstanding_ = static_cast<int>(build->keys.size());
    for (size_t i = 0; i < build->keys.size(); ++i) pool_.submit([this, build, i] { runJob(build, i); }, 4);
}

// Every surface of the build is known: the relief wave (objects whose own surfaces or neighbours' changed), or the end of the build.
void SceneBuilder::afterSurfacesLocked(const std::shared_ptr<Build>& build, std::vector<std::function<void()>>& afterUnlock) {
    build->phase = 2;
    {
        const Index& index = *build->index;
        build->solids.reserve(index.size());
        for (const auto& [key, info] : index)
            if (info.additive) build->solids.emplace_back(key, &info);
        std::unordered_set<ObjectKey, ObjectKey::Hash> wanted;
        const bool everything = build->reliefAll || !build->baseAtStart || build->keys.size() * 4 > index.size();
        if (everything) {
            for (const auto& [key, info] : build->solids) wanted.insert(key);
        } else {
            // the changed objects, and the solid objects that touch them (old or new place): their outlines may continue across the edge
            for (const ObjectKey& k : build->keys) {
                const auto now = index.find(k);
                if (now != index.end() && now->second.additive) wanted.insert(k);
                std::vector<doc::Box> boxes;
                if (now != index.end()) boxes.push_back(now->second.box);
                const auto was = baseIndex_->find(k);
                if (was != baseIndex_->end()) boxes.push_back(was->second.box);
                for (const auto& [key, info] : build->solids)
                    for (const doc::Box& b : boxes)
                        if (overlaps(info->box, b)) {
                            wanted.insert(key);
                            break;
                        }
            }
        }
        build->reliefKeys.assign(wanted.begin(), wanted.end());
        std::sort(build->reliefKeys.begin(), build->reliefKeys.end());
    }
    if (build->reliefKeys.empty()) {
        publishLocked(build, true, afterUnlock);
        return;
    }
    outstanding_ += static_cast<int>(build->reliefKeys.size());
    for (size_t i = 0; i < build->reliefKeys.size(); ++i) pool_.submit([this, build, i] { runReliefJob(build, i); }, 3);
}

void SceneBuilder::runReliefJob(const std::shared_ptr<Build>& build, size_t index) {
    const ObjectKey& key = build->reliefKeys[index];
    std::shared_ptr<const ObjectGeometry> list;
    uint64_t hash = 0;
    const bool abandoned = generation_.load() != build->generation;
    if (!abandoned) {
        try {
            const ObjectProducts* own = build->productsOf(key);
            static const std::vector<core::LightSurface> none;
            const std::vector<core::LightSurface>& ownSurfaces = own && own->surfaces ? *own->surfaces : none;
            const doc::Box box = build->index->at(key).box;
            // the solid objects that touch this one: their pieces take part in the outline test
            std::vector<std::pair<const ObjectKey*, const ObjectProducts*>> near;
            for (const auto& entry : build->solids) {
                const ObjectKey& k = entry.first;
                if (k == key || !overlaps(entry.second->box, box)) continue;
                const ObjectProducts* p = build->productsOf(k);
                if (p && p->surfaces && !p->surfaces->empty()) near.emplace_back(&k, p);
            }
            std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return *a.first < *b.first; });
            hash = mix(mix(own ? own->inputsHash : 0, build->env ? build->env.revision : ~uint64_t(0)), ownSurfaces.empty() ? 0 : 1);
            for (const auto& [k, p] : near) hash = mix(mix(hash, ObjectKey::Hash()(*k)), p->inputsHash);
            if (ownSurfaces.empty()) {
                list = std::make_shared<const ObjectGeometry>(ObjectGeometry{std::make_shared<const ReliefList>(), std::make_shared<const RenderMesh>()});
            } else if (auto hit = reliefCache_.get(key, hash)) {
                list = std::move(hit);
                ++reliefHits_;
            } else {
                std::vector<const std::vector<core::LightSurface>*> around;
                around.reserve(near.size());
                for (const auto& [k, p] : near) around.push_back(p->surfaces.get());
                const ParentFaceFn parent = [&](const std::string& inst, const std::string& brush, uint32_t face) {
                    std::pair<const core::Brush*, const core::BrushFace*> r{nullptr, nullptr};
                    const auto it = build->parents.find(inst + '\x1f' + brush);
                    if (it == build->parents.end()) return r;
                    r.first = it->second;
                    for (const core::BrushFace& f : it->second->faces)
                        if (f.id == face) {
                            r.second = &f;
                            break;
                        }
                    return r;
                };
                auto built = std::make_shared<const ObjectGeometry>(buildGeometry(ownSurfaces, around, parent, build->env));
                reliefCache_.put(key, hash, built, reliefBytes(*built->relief) + built->mesh->bytes());
                list = std::move(built);
                ++reliefComputed_;
            }
        } catch (...) {
            list = std::make_shared<const ObjectGeometry>(ObjectGeometry{std::make_shared<const ReliefList>(), std::make_shared<const RenderMesh>()});   // a face the Core cannot lay out: nothing
        }
    }
    reliefJobFinished(build, index, std::move(list), hash, abandoned);
}

void SceneBuilder::reliefJobFinished(const std::shared_ptr<Build>& build, size_t index, std::shared_ptr<const ObjectGeometry> geometry, uint64_t hash, bool abandoned) {
    std::vector<std::function<void()>> after;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (abandoned) {
            ++abandoned_;
        } else {
            ++reliefJobs_;
            build->reliefDone[build->reliefKeys[index]] = Build::ReliefDone{std::move(geometry), hash};
            ++build->reliefFinished;
        }
        --outstanding_;
        if (!abandoned && generation_.load() == build->generation) {
            if (build->reliefFinished == build->reliefKeys.size()) publishLocked(build, true, after);
            else if (Clock::now() - lastPublish_ >= std::chrono::milliseconds(8)) publishLocked(build, false, after);
        }
        finishLocked(after);
    }
    for (auto& f : after) f();
}

// ---- jobs --------------------------------------------------------------------------------------------------------------------------

void SceneBuilder::produce(const Build& build, const ObjectKey& key, ObjectProducts& out) {
    const BrushInfo& info = build.index->at(key);
    out.bounds = info.box;
    out.additive = info.additive;
    if (!info.additive) {
        out.surfaces = noSurfaces();
        out.inputsHash = info.hash;
        if (info.brush) out.render = buildRawMesh(*info.brush, true);   // translucent volume: drawn as authored
        return;
    }
    // inputs hash: the brush, its entity's class, and every subtractive brush that can carve it (sorted: the order they appear in does not matter)
    uint64_t h = mixString(mixString(mixString(0, key.instance), key.entityId), key.brushId);
    h = mix(h, info.hash);
    h = mixString(h, info.classname);
    std::vector<uint64_t> cutters;
    for (const core::BrushRef& c : core::carversOf(coreDoc_, coreResolved_, {key.instance, key.entityId, key.brushId})) {
        const auto it = build.index->find(ObjectKey{c.instance, c.entityId, c.brushId});
        const uint64_t ch = it == build.index->end() ? 0 : it->second.hash;
        cutters.push_back(mix(ch, c.instance == key.instance && c.entityId == key.entityId ? 1 : 0));
    }
    std::sort(cutters.begin(), cutters.end());
    for (uint64_t c : cutters) h = mix(h, c);
    out.inputsHash = h;
    if (info.brush) out.raw = buildRawMesh(*info.brush, false);

    if (auto hit = cache_.get(key, h)) {
        out.surfaces = std::move(hit);
        ++hits_;
        return;
    }
    auto surfaces = std::make_shared<std::vector<core::LightSurface>>(core::collectSurfacesFor(
        coreDoc_, coreResolved_, [&](const std::string& i, const std::string& e, const std::string& b) {
            return i == key.instance && e == key.entityId && b == key.brushId;
        }));
    cache_.put(key, h, surfaces, bytesOf(*surfaces));
    out.surfaces = std::move(surfaces);
    ++computed_;
}

void SceneBuilder::runJob(const std::shared_ptr<Build>& build, size_t index) {
    ObjectProducts products;
    const bool abandoned = generation_.load() != build->generation;
    if (!abandoned) {
        try {
            produce(*build, build->keys[index], products);
        } catch (...) {
            products = ObjectProducts{};   // a brush the Core cannot carve: no surfaces (the raw brush is drawn)
            products.surfaces = noSurfaces();
            const BrushInfo& info = build->index->at(build->keys[index]);
            products.bounds = info.box;
            products.additive = info.additive;
        }
    }
    jobFinished(build, index, std::move(products), abandoned);
}

void SceneBuilder::jobFinished(const std::shared_ptr<Build>& build, size_t index, ObjectProducts products, bool abandoned) {
    std::vector<std::function<void()>> after;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (abandoned) {
            ++abandoned_;
        } else {
            ++jobsDone_;
            build->done[build->keys[index]] = std::move(products);
            ++build->finished;
        }
        --outstanding_;
        if (!abandoned && generation_.load() == build->generation) {
            if (build->finished == build->keys.size()) afterSurfacesLocked(build, after);
            else if (Clock::now() - lastPublish_ >= std::chrono::milliseconds(8)) publishLocked(build, false, after);
        }
        finishLocked(after);
    }
    for (auto& f : after) f();
}

// After a job: when none is left, the next build (the merged submits that arrived meanwhile) starts.
void SceneBuilder::finishLocked(std::vector<std::function<void()>>& after) {
    if (outstanding_ != 0) return;
    current_.reset();
    if (pending_ && !shuttingDown_) {
        Pending next = std::move(*pending_);
        pending_.reset();
        startBuildLocked(std::move(next), after);
    }
    idleCv_.notify_all();
}

void SceneBuilder::setReliefEnv(ReliefEnv env) {
    std::vector<std::function<void()>> after;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool changed = static_cast<bool>(env) != static_cast<bool>(env_) || env.revision != env_.revision;
        env_ = std::move(env);
        if (changed) queueRefreshLocked(after);
    }
    for (auto& f : after) f();
}

void SceneBuilder::refreshRelief() {
    std::vector<std::function<void()>> after;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queueRefreshLocked(after);
    }
    for (auto& f : after) f();
}

void SceneBuilder::queueRefreshLocked(std::vector<std::function<void()>>& after) {
    if (shuttingDown_ || !appliedVersion_) return;
    if (outstanding_ > 0) {
        if (!pending_) pending_ = Pending{appliedVersion_, appliedExpansion_, doc::ChangeSet(), true};
        else pending_->reliefAll = true;
        ++generation_;
        return;
    }
    startBuildLocked(Pending{appliedVersion_, appliedExpansion_, doc::ChangeSet(), true}, after);
}

void SceneBuilder::publishLocked(const std::shared_ptr<Build>& build, bool complete, std::vector<std::function<void()>>& afterUnlock) {
    auto snap = std::make_shared<SceneSnapshot>();
    snap->version = build->version->version;
    snap->doc = build->version;
    snap->prefabs = build->prefabs;
    snap->complete = complete;
    snap->objects.reserve(build->index->size());
    for (const auto& [key, info] : *build->index) {
        const auto d = build->done.find(key);
        const auto r = build->reliefDone.find(key);
        const ObjectProducts* old = nullptr;
        if (base_) {
            const auto b = base_->objects.find(key);
            if (b != base_->objects.end()) old = &b->second;
        }
        if (d != build->done.end()) {
            ObjectProducts p = d->second;
            if (r == build->reliefDone.end() && old && p.additive) {   // new surfaces whose geometry is not rebuilt yet: the previous one
                p.relief = old->relief;
                p.render = old->render;
                p.reliefHash = old->reliefHash;
            }
            snap->objects.emplace(key, std::move(p));
        } else if (old) {
            snap->objects.emplace(key, *old);
        }
        if (r != build->reliefDone.end()) {
            const auto o = snap->objects.find(key);
            if (o != snap->objects.end()) {
                o->second.relief = build->env ? r->second.geometry->relief : nullptr;
                o->second.render = r->second.geometry->mesh;
                o->second.reliefHash = r->second.hash;
            }
        }
    }
    lastPublish_ = Clock::now();
    if (complete) {
        base_ = snap;
        baseIndex_ = build->index;
        sinceBase_ = doc::ChangeSet();
        std::unordered_set<ObjectKey, ObjectKey::Hash> keys;
        keys.reserve(build->index->size());
        for (const auto& [key, info] : *build->index) keys.insert(key);
        cache_.retain(keys);
    }
    if (complete && !pending_) preview_.clear();   // everything shown is the newest version's
    if (preview_.empty()) {
        announceLocked(std::move(snap), afterUnlock);
        return;
    }
    // some brushes have changed since what was just built: they stay as authored, so nothing dragged jumps back
    std::unordered_set<ObjectKey, ObjectKey::Hash> newer;
    if (pending_)
        for (const auto& cb : pending_->changes.brushes)
            if (cb.instance.empty()) newer.insert({"", cb.entityId, cb.brushId});
    auto shown = std::make_shared<SceneSnapshot>(*snap);
    for (const auto& [key, authored] : preview_) {
        if (!authored) {
            shown->objects.erase(key);
            shown->complete = false;
            continue;
        }
        const bool built = !newer.count(key) && (authored->additive ? build->reliefDone.count(key) : build->done.count(key)) != 0;
        if (built) continue;
        shown->objects[key] = *authored;
        shown->complete = false;
    }
    announceLocked(std::move(shown), afterUnlock);
}

void SceneBuilder::previewLocked(const doc::ChangeSet& changes, std::vector<std::function<void()>>& afterUnlock) {
    if (!published_ || !pending_ || changes.all || pending_->changes.all || sinceBase_.all) return;
    const bool entering = preview_.empty();
    if (entering && Clock::now() - buildStart_ < std::chrono::milliseconds(previewAfterMs_)) return;
    bool any = false;
    const auto add = [&](const std::vector<doc::ChangedBrush>& brushes) {
        for (const auto& cb : brushes) {
            if (!cb.instance.empty()) continue;   // prefab content follows with its expansion
            const ObjectKey key{"", cb.entityId, cb.brushId};
            preview_[key] = authoredProducts(*pending_->version, key);
            any = true;
        }
    };
    if (entering) {
        add(sinceBase_.brushes);   // what the running build is still making
        add(pending_->changes.brushes);
    } else {
        add(changes.brushes);
    }
    if (!any) return;
    auto snap = std::make_shared<SceneSnapshot>(*published_);
    snap->version = pending_->version->version;
    snap->doc = pending_->version;
    snap->complete = false;
    for (const auto& [key, authored] : preview_) {
        if (authored) snap->objects[key] = *authored;
        else snap->objects.erase(key);
    }
    ++stats_.previews;
    announceLocked(std::move(snap), afterUnlock);
}

// `snap` is not seen by any reader yet.
void SceneBuilder::announceLocked(std::shared_ptr<SceneSnapshot> snap, std::vector<std::function<void()>>& afterUnlock) {
    snap->sincePrevious = std::move(sincePublish_);
    sincePublish_ = doc::ChangeSet();
    ++stats_.publishes;
    if (!snap->complete) ++stats_.partialPublishes;
    published_ = snap;
    if (listener_) {
        Listener l = listener_;
        std::shared_ptr<const SceneSnapshot> ready = std::move(snap);
        afterUnlock.push_back([l, ready] { l(ready); });
    }
}

} // namespace native::scene
