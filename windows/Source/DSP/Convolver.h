// Stereo convolution reverb for a space whose room is an impulse response. A port of Convolver.swift.
#pragma once

#include "Common.h"
#include "FFT.h"
#include <memory>

namespace mt {

/// An impulse response cut into blocks and transformed, ready for the convolver.
class IRData {
public:
    /// `left` and `right` are the response at 48 kHz. Silence at the end is dropped, anything past six seconds is cut,
    /// and the level is set so a steady sound comes back about as loud as it went in. nullptr if it is silent.
    static std::shared_ptr<IRData> make (const std::vector<float>& left, const std::vector<float>& right);
    static std::shared_ptr<IRData> fromFile (const Path&);

    int parts = 0;
    double seconds = 0;
    std::vector<float> re[2], im[2];    // per channel, parts × Convolver::size
};

/// Left through the response's left channel, right through its right. Works in blocks of 512 samples, so what comes
/// out is 512 samples (about 11 ms) behind what went in. Nothing is allocated while it runs.
class Convolver {
public:
    static constexpr int block = 512, size = 1024;
    static constexpr int maxParts = 563;   // six seconds

    Convolver();
    /// Swaps in a new response (nullptr = silence). Call from any thread but the audio thread.
    void set (std::shared_ptr<IRData>);
    /// In place, two channels.
    void process (float* const* ch, int frames);

private:
    SpinLock lock;
    std::shared_ptr<IRData> ir;
    FFT fft { size };
    std::vector<float> input[2], output[2], lineRe[2], lineIm[2];
    std::vector<float> accRe, accIm, tmpRe, tmpIm;
    int fill = 0, slot = 0;
};

} // namespace mt
