// ui/mesh_display -- the pure display helpers of mesh mode (DX.19a): which edges, markers and face fills the mode shows for the current element kind, the mesh
// selection and the element under the pointer. Vertex mode: vertex markers, the edges only as a faint wire. Edge mode: the edges in full, no markers. Face mode:
// every face lightly tinted with a centre dot (picked faces tinted in the selection colour); the hovered element stands out in all three.
// Thread: any (pure functions of the brush, the selection and the hover). Spec: native_rewrite/15_DEVELOPER_EXPERIENCE.md section 5.4.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "core/brush.h"
#include "render/line_vertex.h"
#include "tools/mesh/topology.h"

namespace native::ui {

namespace tm = tools::mesh;

// The element under the pointer in mesh mode (only the current element kind is picked).
struct MeshHover {
    std::optional<uint32_t> vertex;   // vertex index
    std::optional<tm::Edge> edge;
    std::optional<uint32_t> face;     // face id
    bool operator==(const MeshHover&) const = default;
};

// A screen-sized marker: a cross on a vertex (vertex mode) or a dot at a face centre (face mode); halfPx is the half size in logical pixels.
struct MeshMarker {
    core::Vec3 at;
    double halfPx = 0;
    uint32_t rgba = 0;
};

// The colours of the mesh display (render::packColor: r | g << 8 | b << 16 | a << 24).
inline const uint32_t kMeshEdge = render::packColor(0.55f, 0.75f, 1.0f, 0.9f);
inline const uint32_t kMeshSmooth = render::packColor(0.35f, 0.9f, 0.45f, 0.95f);
inline const uint32_t kMeshWire = render::packColor(0.55f, 0.75f, 1.0f, 0.35f);
inline const uint32_t kMeshSmoothWire = render::packColor(0.35f, 0.9f, 0.45f, 0.35f);
inline const uint32_t kMeshPicked = render::packColor(1.0f, 0.6f, 0.1f, 1.0f);
inline const uint32_t kMeshHover = render::packColor(1.0f, 0.85f, 0.35f, 1.0f);
inline const uint32_t kMeshVertex = render::packColor(0.85f, 0.92f, 1.0f, 0.9f);
inline const uint32_t kFaceTint = render::packColor(0.55f, 0.75f, 1.0f, 0.08f);
inline const uint32_t kFaceTintHover = render::packColor(0.55f, 0.75f, 1.0f, 0.22f);
inline const uint32_t kFaceTintPicked = render::packColor(1.0f, 0.6f, 0.1f, 0.30f);

// Every edge of the brush once, two vertices a line: picked (in `sel`, or an edge of a face in `sel`) in kMeshPicked; in edge mode the hovered edge in kMeshHover,
// smooth edges in kMeshSmooth, the rest in kMeshEdge; in vertex and face mode smooth edges in kMeshSmoothWire, the rest in kMeshWire.
std::vector<render::LineVertex> meshEdgeLineList(const core::Brush& b, tm::SelMode mode, const tm::MeshSel& sel, const MeshHover& hover);
// Vertex mode: one marker per vertex (halfPx 3, 5 when picked or hovered). Face mode: one marker at the mean of the face's loop (halfPx 2.5, 4 when picked or
// hovered). Edge mode: none.
std::vector<MeshMarker> meshMarkers(const core::Brush& b, tm::SelMode mode, const tm::MeshSel& sel, const MeshHover& hover);
// Face mode only (else empty): each face as a triangle fan of its loop, tinted (picked in kFaceTintPicked, hovered in kFaceTintHover, else kFaceTint).
std::vector<render::LineVertex> meshFaceFills(const core::Brush& b, tm::SelMode mode, const tm::MeshSel& sel, const MeshHover& hover);

} // namespace native::ui
