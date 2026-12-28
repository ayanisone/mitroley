// The engine's own room and echo, in place of Apple's AVAudioUnitReverb and AVAudioUnitDelay.
// FDNReverb is an eight-line feedback delay network with a Householder matrix, an input diffuser and a decay that
// falls faster at the top than at the bottom; each of Apple's nine factory rooms is a setting of it (ReverbKind).
// Echo is a delay line with feedback and a low-pass in the loop, mixed wet/dry like AUDelay.
// Both allocate only in prepare(); set() and process() are safe on the audio thread.
#pragma once

#include "DSP/Filters.h"
#include "Model/Model.h"

namespace mt {

class FDNReverb {
public:
    static constexpr int lines = 8, diffusers = 4;

    struct Settings {
        double minDelay = 0.008, maxDelay = 0.05;   // s: shortest and longest loop
        double decayLow = 1.0, decayHigh = 0.5;     // s: time to fall 60 dB at 0 Hz and at the top
        double predelay = 0;                        // s
        double level = 0.7;                         // output, against a steady input
        double diffusion = 0.6;                     // 0…0.75: how smeared the onset is
        double tone = 20000;                        // Hz: a gentle low-pass on what comes out
    };

    /// Space presets: the character of Apple's nine factory reverbs, and Space.size (0 small … 1 large) on top.
    static Settings preset (ReverbKind, std::optional<double> size = {});

    /// Allocates for loops up to `maxSeconds` and a predelay up to `maxPredelay`.
    void prepare (double maxSeconds = 1.0, double maxPredelay = 0.1, double rate = kRate);
    void set (const Settings&);
    void reset();
    /// Stereo in, stereo out of the room only (100 % wet), in place.
    void process (float* l, float* r, int frames);

private:
    double rate = kRate;
    Settings now;
    std::vector<float> line[lines];
    int length[lines] {}, at[lines] {};
    float fbA[lines] {}, fbB[lines] {}, fbState[lines] {};
    std::vector<float> diff[diffusers];
    int diffLen[diffusers] {}, diffAt[diffusers] {};
    float diffG = 0.6f;
    std::vector<float> pre[2];
    int preLen = 0, preAt = 0;
    float outGain = 0.5f;
    OnePole toneL, toneR;
    bool prepared = false;
};

/// AUDelay: wet/dry 0…100 %, time 0…2 s, feedback −100…100 %, low-pass in the loop.
class Echo {
public:
    void prepare (double maxSeconds = 2.05, double rate = kRate);
    void set (double mix, double seconds, double feedback, double lowpassHz);
    void reset();
    void process (float* l, float* r, int frames);

private:
    double rate = kRate;
    std::vector<float> buf[2];
    int size = 0, at = 0;
    float wet = 0.5f, delay = 48000, fb = 0.5f, curDelay = -1;
    OnePole lp[2];
};

} // namespace mt
