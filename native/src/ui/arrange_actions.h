// ui/arrange_actions -- Edit > Arrange: array, radial array, mirrored copy, align, distribute, origin to centre, paste in place (tools/arrange).
// Thread: UI thread.
#pragma once

#include "app/actions/registry.h"

namespace native::ui {

void registerArrangeActions(actions::Registry& registry);

} // namespace native::ui
