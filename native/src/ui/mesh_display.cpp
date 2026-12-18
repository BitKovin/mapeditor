// ui/mesh_display -- see mesh_display.h.
#include "ui/mesh_display.h"

#include <algorithm>
#include <set>
#include <utility>

namespace native::ui {

namespace {

void addLine(std::vector<render::LineVertex>& out, const core::Vec3& a, const core::Vec3& b, uint32_t rgba) {
    out.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)}, rgba});
    out.push_back({{static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)}, rgba});
}

void addPoint(std::vector<render::LineVertex>& out, const core::Vec3& a, uint32_t rgba) {
    out.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)}, rgba});
}

// The edges marked smooth: b.smoothEdges holds pairs of the ids of the two faces on either side.
std::set<std::pair<uint32_t, uint32_t>> smoothFacePairs(const core::Brush& b) {
    std::set<std::pair<uint32_t, uint32_t>> out;
    for (const auto& pr : b.smoothEdges) out.insert({std::min(pr.first, pr.second), std::max(pr.first, pr.second)});
    return out;
}

} // namespace

std::vector<render::LineVertex> meshEdgeLineList(const core::Brush& b, tm::SelMode mode, const tm::MeshSel& sel, const MeshHover& hover) {
    std::vector<render::LineVertex> out;
    const tm::Topology topo = tm::buildTopology(b);
    const std::set<tm::Edge> pickedEdges(sel.edges.begin(), sel.edges.end());
    const std::set<uint32_t> pickedFaces(sel.faces.begin(), sel.faces.end());
    const std::set<std::pair<uint32_t, uint32_t>> smooth = smoothFacePairs(b);
    for (const tm::EdgeFaces& e : topo.edgeList) {
        bool picked = pickedEdges.count(tm::Edge{e.a, e.b}) != 0;
        for (size_t f : e.faces)
            if (pickedFaces.count(b.faces[f].id)) picked = true;
        uint32_t color = kMeshPicked;
        if (!picked) {
            const bool isSmooth = e.faces.size() == 2 &&
                                  smooth.count({std::min(b.faces[e.faces[0]].id, b.faces[e.faces[1]].id), std::max(b.faces[e.faces[0]].id, b.faces[e.faces[1]].id)}) != 0;
            if (mode == tm::SelMode::Edge)
                color = (hover.edge && hover.edge->a == e.a && hover.edge->b == e.b) ? kMeshHover : (isSmooth ? kMeshSmooth : kMeshEdge);
            else
                color = isSmooth ? kMeshSmoothWire : kMeshWire;
        }
        addLine(out, b.vertices[e.a], b.vertices[e.b], color);
    }
    return out;
}

std::vector<MeshMarker> meshMarkers(const core::Brush& b, tm::SelMode mode, const tm::MeshSel& sel, const MeshHover& hover) {
    std::vector<MeshMarker> out;
    if (mode == tm::SelMode::Vertex) {
        const std::set<uint32_t> picked(sel.verts.begin(), sel.verts.end());
        for (uint32_t i = 0; i < b.vertices.size(); ++i) {
            const bool isPicked = picked.count(i) != 0;
            const bool isHover = hover.vertex && *hover.vertex == i;
            MeshMarker m;
            m.at = b.vertices[i];
            m.halfPx = isPicked || isHover ? 5.0 : 3.0;
            m.rgba = isPicked ? kMeshPicked : (isHover ? kMeshHover : kMeshVertex);
            out.push_back(m);
        }
    } else if (mode == tm::SelMode::Face) {
        const std::set<uint32_t> picked(sel.faces.begin(), sel.faces.end());
        for (const core::BrushFace& f : b.faces) {
            if (f.loop.empty()) continue;
            core::Vec3 c{0, 0, 0};
            for (uint32_t vi : f.loop) {
                c.x += b.vertices[vi].x;
                c.y += b.vertices[vi].y;
                c.z += b.vertices[vi].z;
            }
            c.x /= static_cast<double>(f.loop.size());
            c.y /= static_cast<double>(f.loop.size());
            c.z /= static_cast<double>(f.loop.size());
            const bool isPicked = picked.count(f.id) != 0;
            const bool isHover = hover.face && *hover.face == f.id;
            MeshMarker m;
            m.at = c;
            m.halfPx = isPicked || isHover ? 4.0 : 2.5;
            m.rgba = isPicked ? kMeshPicked : (isHover ? kMeshHover : kMeshWire);
            out.push_back(m);
        }
    }
    return out;
}

std::vector<render::LineVertex> meshFaceFills(const core::Brush& b, tm::SelMode mode, const tm::MeshSel& sel, const MeshHover& hover) {
    std::vector<render::LineVertex> out;
    if (mode != tm::SelMode::Face) return out;
    const std::set<uint32_t> picked(sel.faces.begin(), sel.faces.end());
    for (const core::BrushFace& f : b.faces) {
        if (f.loop.size() < 3) continue;
        const uint32_t color = picked.count(f.id) ? kFaceTintPicked : (hover.face && *hover.face == f.id ? kFaceTintHover : kFaceTint);
        for (size_t i = 1; i + 1 < f.loop.size(); ++i) {   // a triangle fan from the first loop vertex
            addPoint(out, b.vertices[f.loop[0]], color);
            addPoint(out, b.vertices[f.loop[i]], color);
            addPoint(out, b.vertices[f.loop[i + 1]], color);
        }
    }
    return out;
}

} // namespace native::ui
