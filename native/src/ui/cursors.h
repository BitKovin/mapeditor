// ui/cursors -- the QCursor of every tools::CursorId (DX.1): the standard Qt shapes where they fit, painted 32 x 32 pixmaps (white strokes with a 1 px black
// outline, so they read on any background) for the arrow with a plus, the two crosshairs and the rotate cursor. Cached per (id, device pixel ratio).
// Thread: UI thread only.
// Spec: native_rewrite/15_DEVELOPER_EXPERIENCE.md 3.1.
#pragma once

#include <QCursor>
#include <QPixmap>

#include "tools/cursor_rule.h"

namespace native::ui {

// The cursor for `id` at the given device pixel ratio; cached per (id, dpr).
QCursor cursorFor(tools::CursorId id, qreal devicePixelRatio);
// The painted 32 x 32 (logical) pixmap behind a painted cursor (null for the standard Qt shapes), so a test can check them.
QPixmap cursorPixmap(tools::CursorId id, qreal dpr);

} // namespace native::ui
