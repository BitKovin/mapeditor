// ui/offset_ghost -- see offset_ghost.h.
#include "ui/offset_ghost.h"

#include <algorithm>
#include <set>
#include <utility>

#include "tools/offsets.h"
#include "tools/properties.h"

namespace native::ui {

namespace {

render::LineVertex vertex(const scene::V3& p, uint32_t rgba) {
    return render::LineVertex{{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])}, rgba};
}

scene::V3 toV3(const core::Vec3& v) { return {v.x, v.y, v.z}; }

// The value of an offset key as three numbers; a missing or malformed value counts as "0 0 0" (a bad component counts as 0).
scene::V3 offsetValue(const core::Entity& e, const std::string& key) {
    scene::V3 out{0, 0, 0};
    if (key.empty()) return out;
    const auto it = e.keyvalues.find(key);
    if (it == e.keyvalues.end()) return out;
    const std::array<std::optional<double>, 3> v = tools::parseVec3(it->second);
    for (int i = 0; i < 3; ++i)
        if (v[static_cast<size_t>(i)]) out[static_cast<size_t>(i)] = *v[static_cast<size_t>(i)];
    return out;
}

bool isZero(const scene::V3& v) {
    return v[0] == 0 && v[1] == 0 && v[2] == 0;
}

// The six faces of the eight box corners as 36 corner indices (12 triangles, wound like the class box outline).
constexpr int kBoxTris[36] = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};

} // namespace

OffsetKeys offsetKeysOf(const core::EntClass* cls) {
    OffsetKeys keys;
    if (!cls) return keys;
    for (const core::EntKey& key : cls->keys) {
        switch (tools::offsetKind(key.type)) {
            case tools::OffsetKind::Position:
                if (keys.position.empty()) keys.position = key.key;
                break;
            case tools::OffsetKind::Rotation:
                if (keys.rotation.empty()) keys.rotation = key.key;
                break;
            case tools::OffsetKind::None:
                break;
        }
    }
    return keys;
}

Ghost offsetGhost(const core::Entity& e, const core::EntClass* cls, const scene::BoxOf& boxOf, double t) {
    Ghost ghost;
    const OffsetKeys keys = offsetKeysOf(cls);
    if (keys.position.empty() && keys.rotation.empty()) return ghost;
    const scene::V3 T = offsetValue(e, keys.position), Roff = offsetValue(e, keys.rotation);
    const bool moved = !isZero(T);
    if (!moved && isZero(Roff)) return ghost;   // nothing to show: the open pose is the rest pose
    const uint32_t kEdge = render::packColor(1.0f, 0.62f, 0.12f, 0.7f);
    const uint32_t kFill = render::packColor(1.0f, 0.62f, 0.12f, 0.18f);
    const scene::V3 pivot{e.origin.x, e.origin.y, e.origin.z};
    const auto pose = [&](const scene::V3& v) { return tools::posePoint(v, pivot, T, Roff, t); };
    if (!e.brushes.empty()) {
        for (const core::Brush& brush : e.brushes) {
            std::set<std::pair<uint32_t, uint32_t>> edges;   // every edge of the brush once
            for (const core::BrushFace& face : brush.faces) {
                const std::vector<uint32_t>& loop = face.loop;
                for (size_t i = 0; i < loop.size(); ++i) {
                    const uint32_t a = loop[i], b = loop[(i + 1) % loop.size()];
                    if (a == b) continue;
                    edges.insert(a < b ? std::make_pair(a, b) : std::make_pair(b, a));
                }
                for (size_t i = 1; i + 1 < loop.size(); ++i)   // triangle fan from the first loop vertex
                    for (uint32_t index : {loop[0], loop[i], loop[i + 1]})
                        ghost.fills.push_back(vertex(pose(toV3(brush.vertices[index])), kFill));
            }
            for (const std::pair<uint32_t, uint32_t>& edge : edges) {
                ghost.lines.push_back(vertex(pose(toV3(brush.vertices[edge.first])), kEdge));
                ghost.lines.push_back(vertex(pose(toV3(brush.vertices[edge.second])), kEdge));
            }
        }
    } else {
        const std::array<scene::V3, 8> corners = scene::worldCorners(scene::pointBox(e, boxOf));
        for (size_t i = 0; i < scene::kBoxEdges.size(); i += 2) {
            ghost.lines.push_back(vertex(pose(corners[static_cast<size_t>(scene::kBoxEdges[i])]), kEdge));
            ghost.lines.push_back(vertex(pose(corners[static_cast<size_t>(scene::kBoxEdges[i + 1])]), kEdge));
        }
        for (int i = 0; i < 36; ++i)
            ghost.fills.push_back(vertex(pose(corners[static_cast<size_t>(kBoxTris[i])]), kFill));
    }
    if (moved) {   // the line from the origin to where the origin ends up (the move itself)
        const uint32_t kMove = render::packColor(1.0f, 0.85f, 0.35f, 0.9f);
        ghost.lines.push_back(vertex(pivot, kMove));
        ghost.lines.push_back(vertex(pose(pivot), kMove));
    }
    return ghost;
}

Ghost placementGhost(const std::vector<core::Entity>& entities, const scene::V3& at, const scene::BoxOf& boxOf) {
    Ghost ghost;
    const uint32_t kEdge = render::packColor(0.45f, 0.85f, 1.0f, 0.8f);
    const uint32_t kFill = render::packColor(0.45f, 0.85f, 1.0f, 0.22f);
    const auto moved = [&](const scene::V3& v) { return scene::V3{v[0] + at[0], v[1] + at[1], v[2] + at[2]}; };
    for (const core::Entity& e : entities) {
        if (!e.brushes.empty()) {
            for (const core::Brush& brush : e.brushes)
                for (const core::BrushFace& face : brush.faces) {
                    const std::vector<uint32_t>& loop = face.loop;
                    for (size_t i = 0; i < loop.size(); ++i) {
                        ghost.lines.push_back(vertex(moved(toV3(brush.vertices[loop[i]])), kEdge));
                        ghost.lines.push_back(vertex(moved(toV3(brush.vertices[loop[(i + 1) % loop.size()]])), kEdge));
                    }
                    for (size_t i = 1; i + 1 < loop.size(); ++i)
                        for (uint32_t index : {loop[0], loop[i], loop[i + 1]}) ghost.fills.push_back(vertex(moved(toV3(brush.vertices[index])), kFill));
                }
            continue;
        }
        const std::array<scene::V3, 8> corners = scene::worldCorners(scene::pointBox(e, boxOf));
        for (size_t i = 0; i < scene::kBoxEdges.size(); ++i) ghost.lines.push_back(vertex(moved(corners[static_cast<size_t>(scene::kBoxEdges[i])]), kEdge));
        for (int i = 0; i < 36; ++i) ghost.fills.push_back(vertex(moved(corners[static_cast<size_t>(kBoxTris[i])]), kFill));
    }
    return ghost;
}

} // namespace native::ui
