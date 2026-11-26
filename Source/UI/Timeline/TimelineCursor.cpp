// Where the pointer is while files are dragged in from outside: Visage tells a frame that files entered it, not where
// they are, so the lanes ask the system to show where a dropped sound will land.
#include "TimelineCursor.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace mt::tl {

std::optional<std::pair<float, float>> pointerInWindow (float dpiScale) {
#ifdef _WIN32
    POINT pt;
    if (! GetCursorPos (&pt)) return {};
    HWND w = WindowFromPoint (pt);
    if (! w) return {};
    w = GetAncestor (w, GA_ROOT);
    if (! ScreenToClient (w, &pt)) return {};
    float s = dpiScale > 0 ? dpiScale : 1;
    return std::make_pair ((float) pt.x / s, (float) pt.y / s);
#else
    (void) dpiScale;
    return {};
#endif
}

} // namespace mt::tl
