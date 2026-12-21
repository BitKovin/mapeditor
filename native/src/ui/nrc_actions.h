// ui/nrc_actions -- the actions NetRadiant Custom users expect that the editor had no command for (BR.2): mode keys that toggle, expand / connected
// selection, connect entities, clone unique, move to entity / camera, framing and view cycling. The keys are in assets/keymaps/default.json.
#pragma once

#include "app/actions/registry.h"

namespace native::ui {

void registerNrcActions(actions::Registry& registry);

} // namespace native::ui
