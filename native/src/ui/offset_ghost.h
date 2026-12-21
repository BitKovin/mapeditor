// ui/offset_ghost -- the translucent preview of the open pose of a moving entity (DX.16b): the brushes / class box of one entity whose .ent class has a
// positionOffset / rotationOffset key, every vertex through tools::posePoint at progress t, plus the line from the origin to the moved origin.
//
// Owns: OffsetKeys / offsetKeysOf (the first positionOffset / rotationOffset key of a class, "" = none) and Ghost / offsetGhost (the coloured line and
// triangle lists of the entity at progress t; empty when the class has neither key or both offset values are zero / unset). Pure maths, no GPU, no Qt.
// Thread: any (pure).
// Spec: DX.16b, 15_DEVELOPER_EXPERIENCE.md section 4.5 ("Ghost preview").
#pragma once

#include <string>
#include <vector>

#include "core/document.h"
#include "core/entdef.h"
#include "render/line_vertex.h"
#include "scene/point_box.h"

namespace native::ui {

// The key names of a class that drive the ghost ("" = the class has no key of that kind).
struct OffsetKeys {
    std::string position, rotation;
};

// The first positionOffset / rotationOffset key of the class in .ent order.
OffsetKeys offsetKeysOf(const core::EntClass* cls);

struct Ghost {
    std::vector<render::LineVertex> lines;   // two vertices a line
    std::vector<render::LineVertex> fills;   // three vertices a triangle
};

// The entity at progress t (1 = open): every brush's edges (once per edge) and faces (triangle fans), each vertex through posePoint; a point entity
// without brushes: the 12 edges and 12 triangles of its class box (pointBox corners) through posePoint. Plus one line from the origin to
// posePoint(origin) (the move) when T is not zero. Empty when the class has neither key or both values are zero / unset.
Ghost offsetGhost(const core::Entity& e, const core::EntClass* cls, const scene::BoxOf& boxOf, double t);

// PG.12: what is being dragged in from Place, at `at` (added to every entity's own position and brushes): the brushes' edges and faces, or the
// class box of a point entity, in a half-transparent colour.
Ghost placementGhost(const std::vector<core::Entity>& entities, const scene::V3& at, const scene::BoxOf& boxOf);

} // namespace native::ui
