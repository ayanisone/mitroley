// Decodes audio files once into 48 kHz stereo float buffers and keeps waveform peaks for drawing.
// A port of AudioCache.swift; the decoding itself is FFmpeg's, through Media::decodeAudio.
// Entries are keyed by path and remembered with the file's modification time, so a file rewritten on disk
// (a regenerated take, a re-rendered stem) is decoded again instead of playing stale audio.
#pragma once

#include "Common.h"
#include <map>
#include <memory>
#include <mutex>

namespace mt {

/// One decoded file: two channels at 48 kHz. Shared, so a renderer can keep using it after the cache forgets it.
struct StereoBuffer {
    std::vector<float> l, r;
    int64_t frames() const { return (int64_t) l.size(); }
};
using StereoPtr = std::shared_ptr<const StereoBuffer>;

class AudioCache {
public:
    static AudioCache& shared();
    static constexpr double sampleRate = kRate;
    static constexpr double peaksPerSecond = 200;

    /// The decoded file, or nullptr if it cannot be read. Slow the first time: call it off the audio thread.
    StereoPtr buffer (const Path&);
    double duration (const Path&);
    /// Absolute peak per 1/200 s, mono-summed.
    std::vector<float> peaks (const Path&);
    void forget (const Path&);

private:
    struct Entry { StereoPtr buffer; int64_t stamp = 0; std::vector<float> peaks; };
    static int64_t stampOf (const Path&);
    static std::string keyOf (const Path&);
    std::mutex lock;
    std::map<std::string, Entry> entries;
};

} // namespace mt
