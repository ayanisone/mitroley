// Small real-time filters the engine and the built-in effects share: RBJ-cookbook biquads with their state per
// channel, a one-pole low-pass, and the coefficient maths. Nothing here allocates.
#pragma once

#include "Common.h"

namespace mt {

/// Normalised biquad coefficients (a0 = 1).
struct BiquadCoefs {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

    static constexpr double pi = 3.14159265358979323846;

    static BiquadCoefs lowpass (double hz, double q, double rate = kRate) {
        hz = std::clamp (hz, 5.0, rate * 0.4999);
        double w = 2 * pi * hz / rate, cosw = std::cos (w), alpha = std::sin (w) / (2 * q), a0 = 1 + alpha;
        return { (1 - cosw) / 2 / a0, (1 - cosw) / a0, (1 - cosw) / 2 / a0, -2 * cosw / a0, (1 - alpha) / a0 };
    }
    static BiquadCoefs highpass (double hz, double q, double rate = kRate) {
        hz = std::clamp (hz, 5.0, rate * 0.4999);
        double w = 2 * pi * hz / rate, cosw = std::cos (w), alpha = std::sin (w) / (2 * q), a0 = 1 + alpha;
        return { (1 + cosw) / 2 / a0, -(1 + cosw) / a0, (1 + cosw) / 2 / a0, -2 * cosw / a0, (1 - alpha) / a0 };
    }
    /// Peaking EQ: `db` at `hz`, bandwidth by Q.
    static BiquadCoefs peak (double hz, double q, double db, double rate = kRate) {
        hz = std::clamp (hz, 5.0, rate * 0.4999);
        double a = std::pow (10.0, db / 40), w = 2 * pi * hz / rate, cosw = std::cos (w), alpha = std::sin (w) / (2 * std::max (0.05, q));
        double a0 = 1 + alpha / a;
        return { (1 + alpha * a) / a0, -2 * cosw / a0, (1 - alpha * a) / a0, -2 * cosw / a0, (1 - alpha / a) / a0 };
    }
    /// Shelves, slope 1.
    static BiquadCoefs lowShelf (double hz, double db, double rate = kRate) {
        hz = std::clamp (hz, 5.0, rate * 0.4999);
        double a = std::pow (10.0, db / 40), w = 2 * pi * hz / rate, cosw = std::cos (w);
        double beta = 2 * std::sqrt (a) * (std::sin (w) / 2 * std::sqrt (2.0));   // 2·√A·α, slope 1
        double a0 = (a + 1) + (a - 1) * cosw + beta;
        return { a * ((a + 1) - (a - 1) * cosw + beta) / a0, 2 * a * ((a - 1) - (a + 1) * cosw) / a0,
                 a * ((a + 1) - (a - 1) * cosw - beta) / a0, -2 * ((a - 1) + (a + 1) * cosw) / a0,
                 ((a + 1) + (a - 1) * cosw - beta) / a0 };
    }
    static BiquadCoefs highShelf (double hz, double db, double rate = kRate) {
        hz = std::clamp (hz, 5.0, rate * 0.4999);
        double a = std::pow (10.0, db / 40), w = 2 * pi * hz / rate, cosw = std::cos (w);
        double beta = 2 * std::sqrt (a) * (std::sin (w) / 2 * std::sqrt (2.0));
        double a0 = (a + 1) - (a - 1) * cosw + beta;
        return { a * ((a + 1) + (a - 1) * cosw + beta) / a0, -2 * a * ((a - 1) + (a + 1) * cosw) / a0,
                 a * ((a + 1) + (a - 1) * cosw - beta) / a0, 2 * ((a - 1) - (a + 1) * cosw) / a0,
                 ((a + 1) - (a - 1) * cosw - beta) / a0 };
    }
};

/// One biquad over two channels, transposed direct form II, double state.
struct StereoBiquad {
    BiquadCoefs c;
    double s1[2] {}, s2[2] {};

    void reset() { s1[0] = s1[1] = s2[0] = s2[1] = 0; }
    inline float step (int ch, float xin) {
        double x = xin, y = c.b0 * x + s1[ch];
        s1[ch] = c.b1 * x - c.a1 * y + s2[ch];
        s2[ch] = c.b2 * x - c.a2 * y;
        return (float) y;
    }
    void process (float* const* ch, int channels, int frames) {
        for (int k = 0; k < std::min (2, channels); ++k)
            for (int i = 0; i < frames; ++i) ch[k][i] = step (k, ch[k][i]);
    }
    /// Flushes denormals so a filter left ringing into silence does not get slow.
    void tidy() { for (int k = 0; k < 2; ++k) { if (std::abs (s1[k]) < 1e-20) s1[k] = 0; if (std::abs (s2[k]) < 1e-20) s2[k] = 0; } }
};

/// One-pole low-pass: y += (x − y)·k.
struct OnePole {
    float k = 1, y = 0;
    void set (double hz, double rate = kRate) { k = (float) (1 - std::exp (-2 * BiquadCoefs::pi * std::clamp (hz, 1.0, rate / 2) / rate)); }
    inline float step (float x) { y += (x - y) * k; return y; }
};

} // namespace mt
