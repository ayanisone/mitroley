// Reading media through FFmpeg (LGPL build, see docs/THIRD_PARTY.md): any audio file, or the sound of a video,
// decoded to 48 kHz stereo float (AudioCache.swift's format); and frames of a video as RGBA images.
#pragma once
#include "Base/Base.h"

namespace mt::Media {

constexpr double sampleRate = 48000;

struct Audio {
    std::vector<float> left, right;     // 48 kHz; a mono source is copied to both
    double duration() const { return (double) left.size() / sampleRate; }
};

/// Decodes the first audio stream of a file (wav, aiff, mp3, aac, m4a, flac, ogg, opus, mp4, mov…) at 48 kHz stereo.
/// Empty when the file cannot be read. Slow for long files: call it off the UI and audio threads.
/// `maxSeconds`: stop after that much sound (0 = the whole file).
std::optional<Audio> decodeAudio (const Path&, std::string* error = nullptr, double maxSeconds = 0);

/// Every channel of the first audio stream at 48 kHz, in the file's own channel order (no folding down).
/// `maxSeconds`: stop after that much sound (0 = the whole file). Empty when the file cannot be read.
std::optional<std::vector<std::vector<float>>> decodeChannels (const Path&, double maxSeconds = 0, std::string* error = nullptr);

/// How many channels the first audio stream has, from the header, or 0.
int channelCount (const Path&);

/// Length in seconds without decoding (from the container), or 0.
double duration (const Path&);

struct VideoInfo { double duration = 0, fps = 30; int width = 0, height = 0; bool hasAudio = false; };
std::optional<VideoInfo> probeVideo (const Path&);

/// One picture: 8-bit RGBA, top row first.
struct Frame {
    int width = 0, height = 0;
    double time = 0;                    // seconds, the frame's own presentation time
    std::vector<uint8_t> rgba;
    bool empty() const { return rgba.empty(); }
};

/// Reads frames of one video. Not thread-safe: give each thread its own reader.
class VideoReader {
public:
    explicit VideoReader (const Path&);
    ~VideoReader();
    VideoReader (const VideoReader&) = delete;
    VideoReader& operator= (const VideoReader&) = delete;

    bool ok() const;
    VideoInfo info() const;
    /// The frame showing at time t (the last frame that starts at or before t), scaled to fit in maxWidth × maxHeight
    /// keeping its shape (0 = full size). Frame-accurate: seeks to the key frame before t and decodes forward.
    Frame frameAt (double t, int maxWidth = 0, int maxHeight = 0);
    /// The next frame after the last one returned, for playback. Empty at the end.
    Frame next (int maxWidth = 0, int maxHeight = 0);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace mt::Media
