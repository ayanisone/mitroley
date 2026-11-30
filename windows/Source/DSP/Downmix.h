// Fold-downs of one 7.1.4 render, and the meters they are checked with. A port of Downmix.swift.
// Input channel order is the 7.1.4 export's: L R C LFE Lrs Rrs Lss Rss Ltf Rtf Ltr Rtr.
#pragma once

#include "Common.h"
#include "Model/Model.h"
#include <optional>

namespace mt::Downmix {

constexpr double sr = kRate;
constexpr float minus3 = 0.70710678f;

/// ITU-R BS.1770-4 channel weights: LFE left out, surrounds between 60° and 120° at +1.5 dB.
extern const std::vector<double> weights714;
extern const std::vector<double> weights51;

/// Direct-form-I biquad, normalised (a0 = 1), double state.
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    Biquad() = default;
    Biquad (double B0, double B1, double B2, double A1, double A2) : b0 (B0), b1 (B1), b2 (B2), a1 (A1), a2 (A2) {}
    inline double step (double x) {
        double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
    void run (std::vector<float>& x) const {
        auto f = *this;
        for (auto& v : x) v = (float) f.step (v);
    }
};

/// The 7.1.4 mix with the session's fold-down trims on its surrounds and heights.
Channels trimmed (const Channels& c, const Project& p);
/// 7.1.4 → 5.1 in the ITU side-surround layout: L R C LFE Ls Rs.
Channels fold51 (const Channels& c);
/// 5.1 → Lo/Ro (ITU-R BS.775): centre and surrounds at −3 dB, LFE left out.
Channels loRo (const Channels& s);

/// Every number of the small-speaker stereo in one place.
namespace Tune {
    constexpr float side = 1, rear = 0.84f;
    constexpr double rearShelfHz = 4000, rearShelfDb = -3;
    constexpr float height = 0.71f;
    constexpr double heightShelfHz = 5000, heightShelfDb = 4;
    constexpr float cross = 0.355f;
    constexpr double crossDelay = 4 / 48000.0;
    constexpr double crossLow = 300, crossHigh = 6000;
    constexpr float lfe = 1.58f;
    constexpr double bassSplit = 120, harmonicLow = 120, harmonicHigh = 400;
    constexpr float harmonics = 1.2f;
    constexpr double target = -14, ceiling = -1, maxLimiting = 12, maxMonoLoss = 3;
}

struct Speakers {
    std::vector<float> left, right;
    std::optional<double> lufs;
    double truePeak = -120, monoLoss = 0, correlation = 0;
    double widening = 0;     // 1 = full
    double limiting = 0;     // deepest gain reduction, dB
    double shortBy = 0;      // LU below the target (0 when reached)
    double trimmed = 0;      // extra dB taken off after limiting to hold the ceiling
    std::string summary() const;
};

/// The stereo for laptop and phone speakers, normalised to −14 LUFS with peaks held at −1 dBTP.
Speakers speakers (const Channels& c);
/// Harmonics of everything below 120 Hz, kept to 120–400 Hz.
std::vector<float> bassHarmonics (const std::vector<float>& x, float scale = 1);
/// Gain to the loudness target, then a look-ahead limiter at the true-peak ceiling.
std::pair<std::optional<double>, double> normalise (Channels& ch);
/// Look-ahead peak limiter, linked across channels. Returns the deepest gain reduction in dB.
double limit (Channels& ch, const std::vector<float>& peaks, double gain, double ceiling);
/// out[i] = the smallest of x[i ..< i + w].
std::vector<float> aheadMin (const std::vector<float>& x, int w);

// Meters
/// ITU-R BS.1770-4 integrated loudness. nullopt when nothing passes the gate.
std::optional<double> loudness (const Channels& ch, const std::vector<double>* weights = nullptr);
std::optional<double> loudness (const Channels& ch, const std::vector<double>& weights);
/// BS.1770 K-weighting at 48 kHz.
std::pair<Biquad, Biquad> kWeighting();
double monoLoss (const std::vector<float>& l, const std::vector<float>& r);
double correlation (const std::vector<float>& l, const std::vector<float>& r);
/// True peak in dBTP: 4× oversampled.
double truePeak (const Channels& ch);
std::vector<float> peakEnvelope (const Channels& ch);
std::vector<float> interSample (const std::vector<float>& x);
std::vector<float> interSample (const float* x, int n);
constexpr int tpHalf = 16;
/// Three phases (¼, ½, ¾) of a Kaiser-windowed sinc (β 7), 32 taps each.
const std::vector<double>& tpTaps();

// Filters and helpers
void lowpass (std::vector<float>& x, double hz);
void highpass (std::vector<float>& x, double hz);
void bandpass (std::vector<float>& x, double low, double high);
void highShelf (std::vector<float>& x, double hz, double db);
void delay (std::vector<float>& x, int samples);
void add (const std::vector<float>& src, std::vector<float>& dst, float gain);
void scale (std::vector<float>& x, float k);
/// "-17.2 LUFS, -3.1 dBTP" for a summary line.
std::string levels (const Channels& ch, const std::vector<double>* weights = nullptr);

} // namespace mt::Downmix
