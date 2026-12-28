// Headphone rendering of one object, in place of AVAudioEnvironmentNode's HRTF: a spherical-head model.
// Each ear gets the time difference of a sphere (Woodworth / Brown-Duda), the head's shadow as a one-pole, one-zero
// filter whose top end rises towards the ear facing the sound and falls away from it, and a shelf that dulls sound
// from behind and brightens it from above. An object at x = +1 is clearly louder and earlier in the right ear.
#pragma once

#include "DSP/Filters.h"
#include "Model/Model.h"

namespace mt {

class Binaural {
public:
    void reset();
    /// Adds the object, `mono`, into `outL`/`outR` at room position `pos` (x right, y front, z up), its level ramping
    /// from `g0` to `g1` across the block.
    void process (const float* mono, float* outL, float* outR, int frames, const Vec3& pos, float g0, float g1);

private:
    static constexpr int ring = 128;
    static constexpr double headRadius = 0.0875, sound = 343.0;
    float history[ring] {};
    int at = 0;
    float delay[2] { -1, -1 };
    BiquadCoefs shadow[2];
    double shadowState[2] {}, shelfState[2][2] {};
    BiquadCoefs shelf;
};

} // namespace mt
