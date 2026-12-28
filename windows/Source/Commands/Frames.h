// What Claude sees of the film (VideoAnalysis.swift and the frame parts of Store.swift): video info, hard-cut
// detection, single frames, enlarged regions and shot strips, written as JPEG with FFmpeg's own encoder.
#pragma once

#include "Media/Media.h"
#include "Model/Model.h"

namespace mt::frames {

/// The video's length, rate and size, as a VideoRef with `path` set to the file (VideoAnalysis.info). Throws CommandError.
VideoRef info (const Path&);

/// Mean absolute colour difference between each frame and the one before it, 0…1, from 64×36 pictures.
std::vector<std::pair<double, double>> differences (const Path&);
/// A cut is a big jump against recent motion, or a smaller jump that stands alone (VideoAnalysis.cuts).
std::vector<double> cuts (const std::vector<std::pair<double, double>>& samples);
inline std::vector<double> detectCuts (const Path& p) { return cuts (differences (p)); }
/// Shots between the cuts (Store.scenes(from:duration:)).
std::vector<SceneRegion> scenes (const std::vector<double>& cuts, double duration);

/// An RGB picture, top row first.
struct Image { int width = 0, height = 0; std::vector<uint8_t> rgb; bool empty() const { return rgb.empty(); } };

/// The frame at t, fitted in maxSize × maxSize.
Image frame (Media::VideoReader&, double t, int maxSize);
/// Part of the frame (x, y, width, height as fractions from the top left), enlarged.
Image frame (Media::VideoReader&, double t, double x, double y, double w, double h, int maxSize);
/// Several moments side by side, `columns` to a row, each with its time written on it (VideoAnalysis.strip).
Image strip (Media::VideoReader&, const std::vector<double>& times, int columns, int cell);
/// Writes " 1.25 s " in white on a dark box at (x, y), the text `height` pixels tall.
void label (Image&, const std::string& text, int x, int y, int height);

bool writeJPEG (const Image&, const Path&, double quality = 0.8);

struct Written { double time; std::string path; };
/// Stills at the given times in the session's Frames folder: frame_0001.25s.jpg (Store.writeFrames).
std::vector<Written> writeFrames (const Path& video, const Path& folder, const std::vector<double>& times, int maxSize = 768);
std::vector<Written> writeRegion (const Path& video, const Path& folder, const std::vector<double>& times, double x, double y, double w, double h, int maxSize = 768);
struct Strip { int shot; std::vector<double> times; std::string path; };
/// One strip per shot: six moments of it (fewer for a very short shot), shot_001.jpg (Store.writeStrips).
std::vector<Strip> writeStrips (const Path& video, const Path& folder, const std::vector<std::pair<double, double>>& shots);

} // namespace mt::frames
