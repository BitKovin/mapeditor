// tools/texturing/uv_manip -- the maths of the UV mode (BR.6, NetRadiant Custom's UV tool): dragging on a face shifts, turns or stretches its texture inside the
// face's own projection kind, and the faces that share its plane (or continue its texture across an edge) get the same change in texture space. Pure.
// Thread: any (pure).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "tools/texturing/face_edit.h"

namespace native::tools::tex {

// One face's plane and projection: points on it have "placed" coordinates c (metres, before scale and shift), uv = c / scale + shift.
struct UvPlane {
    V3 origin{0, 0, 0}, normal{0, 0, 1};
    V3 t1{1, 0, 0}, t2{0, 1, 0};   // in the plane, t1 x t2 = normal
    Projection projection;
    V2 texels{64, 64};             // the texture's size in pixels
};
std::optional<UvPlane> uvPlaneOf(const doc::DocumentVersion& doc, const FaceRef& face, const InfoFn& info);
V2 placedAt(const UvPlane& plane, const V3& world);
V2 uvAt(const UvPlane& plane, const Projection& p, const V3& world);
/// The point of the plane with placed coordinates `c`.
std::optional<V3> worldAt(const UvPlane& plane, const V2& c);

// The manipulator: the rectangle around the faces in placed coordinates, and its centre.
struct UvBox {
    V2 lo{0, 0}, hi{0, 0};
    V3 centre{0, 0, 0};
    /// The handle at (u, v), each -1 / 0 / 1 (low side, middle, high side).
    std::optional<V3> handle(const UvPlane& plane, int u, int v) const;
};
std::optional<UvBox> uvBox(const doc::DocumentVersion& doc, const UvPlane& plane, const std::vector<FaceRef>& faces);

enum class UvGrabKind { Shift, Rotate, Scale };
struct UvGrab {
    UvGrabKind kind = UvGrabKind::Shift;
    int u = 0, v = 0;   // Scale: the handle
};
struct UvModifiers {
    bool free = false;      // Shift: no snapping
    bool fine = false;      // Alt: finer snapping
    bool uniform = false;   // Ctrl: both axes stretch alike
};
/// The projection after dragging from `from` to `to` (both on the plane). `readout` says the numbers ("shift 4, -8 px", "rotate 30", "scale 1.50 x 1.00").
/// Snapping: shift to whole texels (fine: an eighth), rotation to 15 degrees (fine: 1), scale to 0.05 (fine: 0.01).
Projection uvDrag(const UvPlane& plane, const UvBox& box, const UvGrab& grab, const V3& from, const V3& to, const UvModifiers& mods, std::string* readout = nullptr);

/// The faces of `targets` that move with `primary`: those in its plane, and those whose texture runs on across an edge from one already in the group.
std::vector<FaceRef> uvGroup(const doc::DocumentVersion& doc, const FaceRef& primary, const std::vector<FaceRef>& targets, const InfoFn& info);
/// `primary` gets the projection `changed`; every other face of `group` changes the same way in texture space (so what was continuous stays continuous).
BrushEdit uvEditGroup(const std::shared_ptr<const doc::DocumentVersion>& base, const FaceRef& primary, const std::vector<FaceRef>& group, const Projection& changed,
                      const InfoFn& info);

/// Auto-UV around the vertical axis through the middle of the target faces: cylindrical (u around, v down; floors and ceilings are left alone) or spherical
/// (u around, v from the top pole to the bottom one). The texture goes round a whole number of times, so the seam closes; the repeat size follows the first face's scale.
BrushEdit wrapTexture(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, bool sphere, const InfoFn& info);

} // namespace native::tools::tex
