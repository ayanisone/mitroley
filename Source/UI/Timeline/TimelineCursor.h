#pragma once
#include <optional>
#include <utility>

namespace mt::tl {

/// The pointer in the window under it, in logical pixels from the client area's top left. Empty where unknown.
std::optional<std::pair<float, float>> pointerInWindow (float dpiScale);

} // namespace mt::tl
