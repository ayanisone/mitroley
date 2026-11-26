#include "Analysis.h"
#include "Downmix.h"
#include "FFT.h"

namespace mt {

// MARK: - EQ ducking

namespace EQDuck {

namespace {
constexpr int bins = size / 2;

/// Frames of `x` centred on each hop, windowed and transformed. `re`/`im` hold frames × (bins + 1) values, bins 0…size/2.
/// Centred on the hop, so the gain found for a frame lines up with the sound it came from.
int analyse (const std::vector<float>& x, const std::vector<float>& window, const FFT& fft, std::vector<float>& re, std::vector<float>& im) {
    const int frames = std::max (1, (int) ((x.size() + hop - 1) / hop));
    const int stride = bins + 1;
    re.assign ((size_t) frames * (size_t) stride, 0.0f);
    im.assign ((size_t) frames * (size_t) stride, 0.0f);
    std::vector<float> fr ((size_t) size), fi ((size_t) size);
    const int64_t count = (int64_t) x.size();
    for (int f = 0; f < frames; ++f) {
        const int64_t start = (int64_t) f * hop - size / 2;
        for (int i = 0; i < size; ++i) {
            const int64_t j = start + i;
            fr[(size_t) i] = (j >= 0 && j < count ? x[(size_t) j] : 0.0f) * window[(size_t) i];
            fi[(size_t) i] = 0;
        }
        fft.forward (fr.data(), fi.data());
        std::copy (fr.begin(), fr.begin() + stride, re.begin() + (ptrdiff_t) f * stride);
        std::copy (fi.begin(), fi.begin() + stride, im.begin() + (ptrdiff_t) f * stride);
    }
    return frames;
}
}

Result process (const Channels& music, const std::vector<float>& voice, double rate, double maxCut) {
    const int n = music.empty() ? 0 : (int) music[0].size();
    if (n <= size || (int) voice.size() <= size) return { music, 0 };
    FFT fft (size);
    // Hann, periodic (vDSP_HANN_DENORM).
    std::vector<float> window ((size_t) size);
    for (int i = 0; i < size; ++i) window[(size_t) i] = (float) (0.5 * (1 - std::cos (2 * pi * i / size)));
    const int stride = bins + 1;

    // The voice's magnitudes, scaled so a full-level sine reads about 1 (the Mac's packed transform is scaled by 2,
    // and a Hann window halves a sine's peak: 2 × 2 / size).
    std::vector<float> vr, vi;
    const int frames = analyse (voice, window, fft, vr, vi);
    std::vector<float> mag ((size_t) frames * (size_t) bins, 0.0f);
    const float k4 = 4.0f / (float) size;
    for (int f = 0; f < frames; ++f)
        for (int b = 1; b < bins; ++b) {
            const float r = vr[(size_t) f * stride + b], i = vi[(size_t) f * stride + b];
            mag[(size_t) f * bins + b] = std::sqrt (r * r + i * i) * k4;
        }

    // How much to take out of each frequency in each frame, 0…1.
    std::vector<float> cut ((size_t) frames * (size_t) bins, 0.0f);
    const double binHz = rate / size;
    for (int f = 0; f < frames; ++f) {
        const float* m = mag.data() + (size_t) f * bins;
        for (int b = 1; b < bins; ++b) {
            const double hz = b * binHz;
            // Speech lives between about 150 Hz and 8 kHz. Below and above, the music is left alone.
            if (! (hz > 120 && hz < 9000)) continue;
            // Spread across about a third of an octave: room is made around the voice's harmonics, not as a comb of notches.
            const int w = std::max (1, (int) (b * 0.12));
            const int lo = std::max (1, b - w), hi = std::min (bins - 1, b + w);
            float top = 0;
            for (int j = lo; j <= hi; ++j) top = std::max (top, m[j]);
            const double db = 20 * std::log10 (std::max (1e-7, (double) top));
            // Nothing below -52 dB, everything by -24 dB.
            cut[(size_t) f * bins + b] = (float) std::min (1.0, std::max (0.0, (db + 52) / 28));
        }
    }
    // In time: the cut arrives a little before the voice (it looks ahead) and lets go slowly, so it never pumps.
    const int ahead = std::max (1, (int) (0.06 * rate / hop));
    const float release = (float) std::exp (-(double) hop / (0.22 * rate));
    std::vector<float> shaped = cut;
    for (int b = 1; b < bins; ++b) {
        float held = 0;
        for (int f = 0; f < frames; ++f) {
            float want = 0;
            const int last = std::min (frames, f + ahead + 1);
            for (int j = f; j < last; ++j) want = std::max (want, cut[(size_t) j * bins + b]);
            held = want > held ? held + (want - held) * 0.5f : std::max (want, held * release);
            shaped[(size_t) f * bins + b] = held;
        }
    }

    float deepest = 0;
    Channels out;
    // Undoes the overlap of four Hann windows squared, and the inverse transform's scale.
    const float k = 1.0f / (1.5f * (float) size);
    std::vector<float> mr, mi, fr ((size_t) size), fi ((size_t) size);
    for (auto& channel : music) {
        const int got = analyse (channel, window, fft, mr, mi);
        std::vector<float> y ((size_t) n, 0.0f);
        const int count = std::min (frames, got);
        for (int f = 0; f < count; ++f) {
            const float* R = mr.data() + (size_t) f * stride;
            const float* I = mi.data() + (size_t) f * stride;
            fr[0] = R[0]; fi[0] = 0;
            fr[(size_t) bins] = R[bins]; fi[(size_t) bins] = 0;
            for (int b = 1; b < bins; ++b) {
                float g = 1;
                const float c = shaped[(size_t) f * bins + b];
                if (c > 0.001f) {
                    g = std::pow (10.0f, -(float) maxCut * c / 20);
                    deepest = std::max (deepest, (float) maxCut * c);
                }
                fr[(size_t) b] = R[b] * g; fi[(size_t) b] = I[b] * g;
                fr[(size_t) (size - b)] = fr[(size_t) b]; fi[(size_t) (size - b)] = -fi[(size_t) b];
            }
            fft.inverse (fr.data(), fi.data());
            const int64_t start = (int64_t) f * hop - size / 2;
            for (int i = 0; i < size; ++i) {
                const int64_t j = start + i;
                if (j >= 0 && j < n) y[(size_t) j] += fr[(size_t) i] * window[(size_t) i] * k;
            }
        }
        out.push_back (std::move (y));
    }
    return { out, (double) deepest };
}

} // namespace EQDuck

// MARK: - Voice activity

namespace VoiceActivity {

std::vector<Range> regions (const std::vector<float>& left, const std::vector<float>& right, double sampleRate, bool speech) {
    const int n = (int) std::min (left.size(), right.size());
    if (n <= (int) (sampleRate / 4)) return {};
    std::vector<float> mono ((size_t) n);
    for (int i = 0; i < n; ++i) mono[(size_t) i] = (left[(size_t) i] + right[(size_t) i]) * 0.5f;
    if (speech) Downmix::bandpass (mono, 300, 3400);
    const int hop = (int) (sampleRate / 50);      // 20 ms
    const int frames = n / hop;
    std::vector<float> level ((size_t) frames);
    float top = 0;
    for (int f = 0; f < frames; ++f) {
        float acc = 0;
        for (int i = f * hop; i < (f + 1) * hop; ++i) acc += mono[(size_t) i] * mono[(size_t) i];
        level[(size_t) f] = std::sqrt (acc / (float) hop);
        top = std::max (top, level[(size_t) f]);
    }
    // Speaking = within 26 dB of the loudest moment, and never below -45 dBFS.
    const float threshold = std::max (top * 0.05f, 0.0056f);
    if (! (top > threshold)) return {};
    std::vector<Range> out;
    int start = -1;
    for (int f = 0; f <= frames; ++f) {
        bool on = f < frames && level[(size_t) f] > threshold;
        if (on && start < 0) start = f;
        if (! on && start >= 0) {
            out.push_back ({ start * 0.02, f * 0.02 });
            start = -1;
        }
    }
    auto merged = merge (out, 0.4);
    std::vector<Range> kept;
    for (auto& r : merged) if (r.upper - r.lower >= 0.15) kept.push_back (r);
    return kept;
}

std::vector<Range> merge (std::vector<Range> r, double gap) {
    std::stable_sort (r.begin(), r.end(), [] (const Range& a, const Range& b) { return a.lower < b.lower; });
    std::vector<Range> out;
    for (auto& x : r) {
        if (! out.empty() && x.lower - out.back().upper < gap) out.back().upper = std::max (out.back().upper, x.upper);
        else out.push_back (x);
    }
    return out;
}

static Keyframe key (double t, double v, const char* curve = nullptr) {
    Keyframe k;
    k.time = t;
    k.value = v;
    if (curve) k.curve = std::string (curve);
    return k;
}

std::vector<Keyframe> keys (const std::vector<Range>& regions, double depth, double duration) {
    const double down = 0.3, up = 0.6;
    std::vector<Keyframe> out;
    for (auto& r : merge (regions, down + up + 0.2)) {
        double a = std::max (0.0, r.lower - down), b = std::min (duration, r.upper + up);
        if (a > 0.01) out.push_back (key (a, 0, "smooth"));
        out.push_back (key (std::max (a, r.lower), -depth));
        out.push_back (key (std::min (b, r.upper), -depth, "smooth"));
        if (b < duration - 0.01) out.push_back (key (b, 0));
    }
    return out;
}

} // namespace VoiceActivity

// MARK: - Cut check

std::string CutFinding::name (Kind k) {
    switch (k) {
        case Kind::jump: return "jump";
        case Kind::silence: return "silence";
        case Kind::peak: return "peak";
        case Kind::chopped: return "chopped";
    }
    return {};
}

namespace CutCheck {

std::vector<float> levels (const std::vector<float>& l, const std::vector<float>& r, double rate) {
    const int hop = (int) (rate / 20);
    const int n = (int) std::min (l.size(), r.size()) / hop;
    std::vector<float> out ((size_t) std::max (0, n), -120.0f);
    for (int f = 0; f < n; ++f) {
        float a = 0, b = 0;
        for (int i = f * hop; i < (f + 1) * hop; ++i) { a += l[(size_t) i] * l[(size_t) i]; b += r[(size_t) i] * r[(size_t) i]; }
        a /= (float) hop; b /= (float) hop;
        out[(size_t) f] = 10 * std::log10 (std::max (1e-12f, (a + b) / 2));
    }
    return out;
}

namespace {
/// The quiet level of a stretch: what stays under the events, which is the room or the ambience. The 20th percentile.
std::optional<float> floorOf (const std::vector<float>& v, int from, int to) {
    if (to - from < 4) return std::nullopt;
    std::vector<float> s (v.begin() + from, v.begin() + to);
    std::sort (s.begin(), s.end());
    return s[s.size() / 5];
}
}

std::vector<CutFinding> run (const std::vector<float>& l, const std::vector<float>& r, double rate, const std::vector<double>& cuts,
                             double duration, double fps, bool limited) {
    auto lv = levels (l, r, rate);
    if (lv.empty()) return {};
    std::vector<CutFinding> out;
    auto tc = [fps] (double t) { return timecode (t, fps); };
    const int filmFrames = std::min ((int) lv.size(), (int) (duration * 20));

    // 1. The background either side of each cut, over the second before and the second after.
    for (double c : cuts) {
        if (! (c > 0.5 && c < duration - 0.5)) continue;
        const int i = (int) (c * 20);
        if (! (i - 20 >= 0 && i + 20 <= (int) lv.size())) continue;
        auto a = floorOf (lv, i - 20, i - 1), b = floorOf (lv, i + 1, i + 20);
        if (! a || ! b) continue;
        // Both sides silent is not a jump, and neither is a cut into or out of silence that is meant.
        if (! (std::max (*a, *b) > -55)) continue;
        float d = *b - *a;
        if (std::abs (d) >= 8)
            out.push_back ({ CutFinding::Kind::jump, c, std::string ("Background ") + (d > 0 ? "jumps up" : "drops") + " " + fmt ("%.0f", (double) std::abs (d)) + " dB at the cut",
                             "At " + tc (c) + " the quiet level goes from " + fmt ("%.0f", (double) *a) + " to " + fmt ("%.0f", (double) *b) + " dBFS. Let the ambience run across the cut, or crossfade it." });
    }

    // 2. Dead air: nothing at all for a third of a second or more, inside the film.
    int start = -1;
    for (int f = 0; f <= filmFrames; ++f) {
        bool silent = f < filmFrames && lv[(size_t) f] < -72;
        if (silent && start < 0) start = f;
        if (! silent && start >= 0) {
            double len = (f - start) / 20.0;
            if (len >= 0.35)
                out.push_back ({ CutFinding::Kind::silence, start / 20.0, "Nothing is heard for " + fmt ("%.1f", len) + " s",
                                 "From " + tc (start / 20.0) + " to " + tc (f / 20.0) + ". Even a quiet scene has room tone; total silence reads as a fault." });
            start = -1;
        }
    }

    // 3. Peaks over -1 dBFS, one finding per second at most.
    const int hop = (int) (rate / 20);
    double last = -10;
    // With a limiter on the master the peaks are already held, so there is nothing to report.
    for (int f = 0; f < (limited ? 0 : (int) lv.size()); ++f) {
        float pl = 0, pr = 0;
        for (int i = f * hop; i < (f + 1) * hop; ++i) { pl = std::max (pl, std::abs (l[(size_t) i])); pr = std::max (pr, std::abs (r[(size_t) i])); }
        double pk = 20 * std::log10 (std::max (1e-9, (double) std::max (pl, pr)));
        double t = f / 20.0;
        if (pk > -1 && t - last >= 1) {
            last = t;
            out.push_back ({ CutFinding::Kind::peak, t, "Peak at " + fmt ("%+.1f", pk) + " dBFS",
                             "At " + tc (t) + ". Over -1 it can distort once it is turned into AAC or MP3. Lower the loudest track here, or add a limiter on the master." });
        }
    }

    // 4. Still sounding where the film ends.
    const int end = (int) (duration * 20);
    if (end >= 2 && end <= (int) lv.size()) {
        float e = std::max (lv[(size_t) end - 2], lv[(size_t) end - 1]);
        if (e > -45)
            out.push_back ({ CutFinding::Kind::chopped, std::max (0.0, duration - 0.5), "Still sounding at the last frame",
                             "The mix is at " + fmt ("%.0f", (double) e) + " dBFS when the film ends, so it is cut off. Fade the last sounds out, or let the export keep its tail." });
    }
    std::stable_sort (out.begin(), out.end(), [] (const CutFinding& a, const CutFinding& b) { return a.time < b.time; });
    return out;
}

} // namespace CutCheck

} // namespace mt
