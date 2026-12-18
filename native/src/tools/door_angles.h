// tools/door_angles -- DX.16d: maps whose doors used `angles` as the turn get a one-time conversion to the rotationOffset key the engine reads now.
//
// Owns: doorsWithAngleTurns (the entities whose class has a rotationOffset key, whose angles are not all zero and whose rotationOffset key is unset or
// zero: their angles were the engine's turn) and convertDoorAngles (one edit for all of them: rotationOffset := the angles, angles := 0 0 0).
// Thread: any (pure).
// Spec: DX.16d, 15_DEVELOPER_EXPERIENCE.md section 4.5.
#pragma once

#include <string>
#include <vector>

#include "core/entdef.h"
#include "doc/document.h"
#include "tools/entity_edit.h"

namespace native::tools {

// The entities whose class has a rotationOffset key, whose angles are not all zero and whose rotationOffset key is unset or "0 0 0":
// their angles were the engine's turn. Ids in document order.
std::vector<std::string> doorsWithAngleTurns(const doc::DocumentVersion& doc, const core::EntityDefinitions* defs);
// One edit for all of them: rotationOffset := the angles ("pitch yaw roll", formatNumber style), angles := 0 0 0. Label "Convert door angles".
// `ok()` false when there is nothing to convert.
EditResult convertDoorAngles(const BasePtr& base, const core::EntityDefinitions* defs);

} // namespace native::tools
