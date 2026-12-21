// tools/arrange -- copies and placement of whole objects: linear and radial arrays, a mirrored copy, align, distribute, and the origin of a brush entity put
// in the middle of its brushes. An object is a brush, an entity selected as a whole, or a prefab instance. Every call is one edit (one undo step).
// Pure. Thread: any.
#pragma once

#include <memory>
#include <vector>

#include "tools/edit_ops.h"
#include "tools/transform.h"

namespace native::tools {

struct ArrangeContext {
    const core::EntityDefinitions* defs = nullptr;   // offset keys follow turns and mirrors
    bool lockUv = true;
};

// `count` copies, the k-th moved by k * step. The copies are selected.
EditResult arrayCopies(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, int count, const V3& step, const ArrangeContext& ctx);
// `count` copies turned about the axis (0 = x, 1 = y up, 2 = z) through `pivot`, spread over `degrees`: a full turn is divided so that the original and the
// copies are evenly spaced, a smaller angle puts the last copy at `degrees`. The copies are selected.
EditResult radialCopies(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, int count, int axis, double degrees,
                        const V3& pivot, const ArrangeContext& ctx);
// One copy mirrored across the selection's far side on the axis, so it stands next to the original. The copy is selected.
EditResult mirrorCopy(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, int axis, const ArrangeContext& ctx);

enum class AlignTo { Min, Center, Max };
// Moves every object so that its low side / middle / high side on the axis matches that of the box around all of them. Two objects at least.
EditResult alignObjects(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, int axis, AlignTo to, const ArrangeContext& ctx);
// Spaces the middles of the objects evenly along the axis between the first and the last one. Three objects at least.
EditResult distributeObjects(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, int axis, const ArrangeContext& ctx);
// The origin of every selected brush entity (not the world) goes to the middle of its brushes; the brushes stay.
EditResult originToCentre(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels);
// The same, but the origins go to `point` (the temporary pivot).
EditResult originToPoint(const std::shared_ptr<const doc::DocumentVersion>& base, const std::vector<doc::SelRef>& sels, const V3& point);

} // namespace native::tools
