// Finds the separate hits inside a recording (each footstep in a walk), so they can be placed one by one (Steps.swift).
#pragma once

#include "Base/Base.h"

namespace mt::tl::Steps {

struct Slice {
    double start = 0, length = 0, peak = 0;
};

/// The hits in a file, in order. Decodes the whole file: call it off the interface thread.
std::vector<Slice> slices (const Path&);

/// The same, from audio already decoded at 48 kHz.
std::vector<Slice> slices (const std::vector<float>& left, const std::vector<float>& right);

} // namespace mt::tl::Steps
