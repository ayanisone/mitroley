// Time stretch (Stretch.swift): a sound made longer or shorter with its pitch left as it was. (Speed, in the clip's
// panel, changes both together, like tape.) The stretched sound is written as a new take, so the original is one click
// away. Rendered with FFmpeg's atempo filter (libavfilter, LGPL).
#pragma once
#include "Base/Base.h"

namespace mt::TimeStretch {

/// Writes `source` stretched to `factor` times its length (2 = twice as long) into `out`, a 24-bit WAV at 48 kHz
/// stereo. Returns the new length in seconds. Throws std::runtime_error.
double render (const Path& source, double factor, const Path& out);

/// The atempo chain for a tempo (1 / factor): each stage kept within 0.5…2, e.g. "atempo=2,atempo=1.5".
std::string chain (double tempo);

} // namespace mt::TimeStretch
