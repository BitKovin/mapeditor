// tools/status_text -- the texts of the permanent status bar fields: tool, grid and snap of the active viewport, what is selected, the game folder and the map.
// The window only puts them into labels. Thread: any (pure).
// Spec: 08_MILESTONES.md T4.5.
#pragma once

#include <array>
#include <string>

#include "doc/document.h"
#include "doc/selection.h"
#include "render/viewport_settings.h"

namespace native::tools {

// "Grid 0.5 m, snap on" / "Grid 1 m, snap off"; the rotation step is added when snapping ("rot 15°").
std::string gridText(const render::ViewportSettings& s);
// "Nothing selected" / "1 brush" / "3 brushes" / "light_point" (one entity: its class) / "2 entities, 1 brush" / "1 face" / "1 prefab instance".
// `doc` may be null (then only the counts are told).
std::string selectionText(const doc::Selection& selection, const doc::DocumentVersion* doc);
// The last folder of the assets root ("GameData"), or "No game folder" when empty.
std::string folderText(const std::string& assetsRoot);
// "untitled" / the map's path, with " *" while it has unsaved changes; "No map" without a document.
std::string mapText(const doc::DocumentVersion* doc, bool dirty);
// The number as short text: 0.5, 2, 22.5 (no trailing zeros).
std::string shortNumber(double v);
// "12.48 0 -3.02  >  12.5 0 -3": the position under the pointer and, when the grid snaps (step > 0) to somewhere else, the snapped one.
std::string coordsText(const std::array<double, 3>& world, double step);
// "+X", "-X", "+Y", "-Y", "+Z", "-Z" when one component of the unit normal is > 0.99 in absolute value, else "slanted".
std::string faceDirectionLabel(double nx, double ny, double nz);
// The line shown while Alt is held over a face that can be dragged: "Alt + drag: resize the brush by this face (+X)".
std::string altFaceHint(const std::string& directionLabel);
// Why Alt + drag cannot start on what is under the pointer ("" = it can):
//   pointEntity -> "Alt + drag resizes brushes: a point entity has no faces"
//   inInstance  -> "Alt + drag resizes brushes: this is inside a prefab instance"
//   !hasFace    -> "Alt + drag resizes brushes: this surface has no editable face"
// (checked in this order)
std::string altFaceRefusal(bool pointEntity, bool inInstance, bool hasFace);

} // namespace native::tools
