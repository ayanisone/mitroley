// Fits a session to a revised cut of its film (Conform.swift): finds which picture in the new cut is the same as in
// the old one, moves every sound with its picture, and reports the stretches that are new and still need sound.
#pragma once

#include "VideoAnalysis.h"
#include <array>

namespace mt::Conform {

struct Frame {
    double t = 0;
    double diff = 0;                 // change from the frame before, 0 to 1 (used to find cuts)
    std::array<float, 144> print {}; // 16 by 9 brightness pattern with its average removed
};

struct Report {
    int kept = 0, moved = 0, longer = 0, shorter = 0, added = 0, removed = 0;
    int clipsKept = 0, clipsRemoved = 0;
    std::string summary() const;
};

struct Shot { double start = 0, end = 0; };

std::vector<Frame> frames (const Path&, const std::function<bool()>& cancel = {});
std::vector<Shot> shots (const std::vector<Frame>&, double duration);

struct Match { std::vector<RevisionSegment> segments; std::vector<RevisionRange> ranges; Report report; };
/// Same-picture stretches of the new cut, and the stretches with no match.
Match match (const std::vector<Frame>& oldFrames, const std::vector<Frame>& newFrames, const std::vector<Shot>& oldShots,
             const std::vector<Shot>& newShots, float threshold = 0.022f);

/// Rebuilds a project on the new cut's timeline.
std::pair<Project, Report> apply (const Project& old, const VideoRef& video, const std::vector<RevisionSegment>& segments,
                                  const std::vector<RevisionRange>& ranges, Report report);

} // namespace mt::Conform
