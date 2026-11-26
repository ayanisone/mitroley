// The master bus (a linked compressor, then a true-peak limiter) and the streaming loudness meter.
// A port of BusDynamics.swift. BusDynamics, the saved settings, lives in Model.h.
#pragma once

#include "Common.h"
#include "Downmix.h"
#include <functional>
#include <deque>
#include <optional>

namespace mt {

/// The DSP. One instance runs on the live output (two channels); the exports run another over every channel
/// of the mix at once. Nothing is allocated after construction, so `process` is safe on the audio thread.
class BusProcessor {
public:
    /// Samples the audio is delayed by so the limiter can turn down before a peak arrives (5 ms).
    static constexpr int latency = 240;

    explicit BusProcessor (int channels, double sampleRate = kRate);
    void set (const BusDynamics&);

    /// dB of gain the compressor asks for at a level in dB (0 or negative). Soft knee, 6 dB wide.
    static inline float curve (float level, float threshold, float slope) {
        float over = level - threshold;
        if (over <= -knee / 2) return 0;
        if (over >= knee / 2) return -slope * over;
        float k = over + knee / 2;
        return -slope * k * k / (2 * knee);
    }

    /// In place, `frames` samples of every channel. The output is the input `latency` samples late.
    void process (float* const* ch, int frames);

    /// Deepest gain reduction since the UI last read it, in dB (0 or negative). The reader resets them to 0.
    std::atomic<float> compressorReduction { 0 }, limiterReduction { 0 };

    /// The session's limiter without its compressor, for mixes folded from one that has already been through the bus.
    static BusDynamics limiterOnly (const BusDynamics& d) { auto x = d; x.compressor = false; return x; }
    /// Runs whole channels through the bus and lines them back up. Returns the deepest reductions in dB.
    static std::pair<double, double> run (Channels& ch, const BusDynamics& d);

    const int channels;

private:
    static constexpr int half = Downmix::tpHalf;
    static constexpr int ahead = latency - half;
    static constexpr float knee = 6;

    double sampleRate;
    int lfe;
    bool compOn = false, limOn = true;
    float threshold = -18, slope = 1 - 1.0f / 3, makeup = 1;
    float attackCoef = 0, releaseCoef = 0, limReleaseCoef = 0;
    float ceiling = 0.89f;

    float compGain = 0, env = 1;
    std::vector<float> delayLine, history, taps;
    int delayAt = 0, historyAt = 0;
    std::vector<float> minValue;
    std::vector<int64_t> minIndex;
    int minHead = 0, minCount = 0;
    static constexpr int minCap = ahead + 2;
    std::vector<float> box;
    int boxAt = 0;
    double boxSum = 0;
    int64_t clock = 0;
};

/// ITU-R BS.1770-4 on a stream: K-weighting, 100 ms steps, 400 ms blocks, the two gates, and 4× true peak.
/// Fed off the audio thread (the live engine hands it copies through a FIFO).
class LoudnessAnalyzer {
public:
    struct Reading { std::optional<double> momentary, shortTerm, integrated, truePeak; };
    std::function<void (const Reading&)> publish;
    std::atomic<bool> resetRequested { false };

    void reset();
    void feed (const float* left, const float* right, int frames);
    std::optional<double> integrated() const;

private:
    static double lufs (double z) { return -0.691 + 10 * std::log10 (z); }
    const int hop = (int) (kRate / 10);
    std::pair<Downmix::Biquad, Downmix::Biquad> filters[2] { Downmix::kWeighting(), Downmix::kWeighting() };
    double acc = 0;
    int filled = 0;
    std::deque<double> steps;     // mean square of the last 30 steps (3 s)
    std::vector<double> blocks;   // every 400 ms block above the absolute gate
    float peak = 0;
    std::vector<float> carry[2];  // tail of the last buffer, so peaks on the seam are seen
};

} // namespace mt
