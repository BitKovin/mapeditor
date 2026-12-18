// tools/offsets -- the engine's door formula as pure functions: the positionOffset / rotationOffset keys of a moving entity (DX.16a).
//
// Owns: OffsetKind / offsetKind (which .ent key type is an offset), AxisAngle / axisAngleOf / rotationOf (a rotation as axis and angle, the shortest rotation),
// poseRotation / posePoint (the engine's pose at progress t: R(t) turns by t * angle about the offset axis; a point v of the rest pose ends at
// pivot + R(t) * (v + t * T - pivot)), mapPositionOffset / mapRotationOffset / mapEntityOffsets (what the offset keys become when the entity is mapped by the
// linear part m of an affine map: T' = m * T; the rotation axis is transformed and re-normalised, the angle negated under a mirror).
// Thread: any (pure).
// Spec: DX.16a, 15_DEVELOPER_EXPERIENCE.md section 4.5.
#pragma once

#include <string>

#include "core/document.h"
#include "core/entdef.h"
#include "scene/point_box.h"

namespace native::tools {

using scene::Mat3;
using scene::V3;

// Which kind of offset a .ent key type is ("positionOffset" / "positionoffset" -> Position, "rotationOffset" / "rotationoffset" -> Rotation).
enum class OffsetKind { None, Position, Rotation };
OffsetKind offsetKind(const std::string& type);

// A rotation as axis and angle; the angle is in [0, pi] (the shortest rotation, like the engine's slerp from the identity); identity -> angle 0.
struct AxisAngle {
    V3 axis{0, 0, 1};
    double angle = 0;
};
AxisAngle axisAngleOf(const Mat3& r);
Mat3 rotationOf(const AxisAngle& aa);   // Rodrigues

// The engine's pose at progress t: the rotation R(t) (the offset rotation turned by t * angle about its axis), and where the point v (world, rest pose) ends:
// pivot + R(t) * (v + t * T - pivot).
Mat3 poseRotation(const V3& rotationOffsetDeg, double t);
V3 posePoint(const V3& v, const V3& pivot, const V3& positionOffset, const V3& rotationOffsetDeg, double t);

// The offsets after the entity is mapped by the linear part m of an affine map (rotate / scale / mirror; a translation changes nothing):
// T' = m * T; Roff: axis a' = normalize(m * a), angle' = (det(m) < 0 ? -1 : 1) * angle, back to pitch yaw roll.
V3 mapPositionOffset(const V3& T, const Mat3& m);
V3 mapRotationOffset(const V3& rotationOffsetDeg, const Mat3& m);
// Every positionOffset / rotationOffset key of the entity's class (`defs` may be null: then nothing changes) mapped by m;
// a key that is unset or not three numbers is left as it is. Values are written with formatNumber-style text (as Vec3 rows write).
core::Entity mapEntityOffsets(const core::Entity& e, const Mat3& m, const core::EntityDefinitions* defs);

} // namespace native::tools
