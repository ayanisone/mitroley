#pragma once
#include "Conform.h"

namespace mt::Conform {
/// momolay --cuts <video> [--verbose]
int cutsCommand (const Path& video, bool verbose);
/// momolay --conform <old video> <new video> [project.json]
int conformCommand (const Path& oldVideo, const Path& newVideo, const std::optional<Path>& projectFile);
}
