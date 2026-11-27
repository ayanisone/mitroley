// Reading a film for its cuts (VideoAnalysis.swift): the frame-to-frame difference at thumbnail size, and the rule
// that turns it into hard cuts. Used when a video is opened (its shots become the first scenes) and by the conform.
#pragma once

#include "Model/Model.h"

namespace mt::VideoAnalysis {

struct Sample { double t = 0, d = 0; };

/// Length, frame rate and size of a video, as the session stores them (path left as given). Empty without a picture.
std::optional<VideoRef> info (const Path&);

/// The picture at 64 by 36, RGB, for every frame in order, handed to `each` with its time. False if unreadable.
/// Slow: call it off the UI thread. `cancel` is polled between frames.
bool thumbnails (const Path&, const std::function<void (double t, const uint8_t* rgb)>& each, const std::function<bool()>& cancel = {});
constexpr int thumbW = 64, thumbH = 36;

/// Mean absolute colour difference between each frame and the one before it, 0 to 1 (from the second frame on).
std::vector<Sample> frameDifferences (const Path&);

/// A cut is a big jump against recent motion, or a smaller jump that stands alone.
std::vector<double> cuts (const std::vector<Sample>&);
inline std::vector<double> detectCuts (const Path& p) { return cuts (frameDifferences (p)); }

/// One scene per shot, named Shot 1, Shot 2... (Store.scenes(from:duration:)).
std::vector<SceneRegion> scenesFrom (const std::vector<double>& cuts, double duration);

} // namespace mt::VideoAnalysis
