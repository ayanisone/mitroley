#include "Reverb.h"

namespace mt {

// MARK: - FDN reverb

FDNReverb::Settings FDNReverb::preset (ReverbKind k, std::optional<double> size) {
    Settings s;
    using R = ReverbKind;
    // min loop, max loop, decay low, decay high, predelay, level, diffusion, tone
    switch (k) {
        case R::smallRoom:     s = { 0.0035, 0.019, 0.45, 0.28, 0.002, 0.62, 0.65, 11000 }; break;
        case R::mediumRoom:    s = { 0.0050, 0.030, 0.75, 0.42, 0.004, 0.62, 0.65, 10000 }; break;
        case R::largeRoom:     s = { 0.0080, 0.046, 1.20, 0.65, 0.008, 0.62, 0.65, 9000 }; break;
        case R::mediumChamber: s = { 0.0060, 0.034, 1.30, 0.95, 0.006, 0.60, 0.72, 12000 }; break;
        case R::largeChamber:  s = { 0.0090, 0.050, 1.90, 1.30, 0.010, 0.60, 0.72, 11000 }; break;
        case R::mediumHall:    s = { 0.0100, 0.062, 1.90, 1.05, 0.018, 0.58, 0.70, 8000 }; break;
        case R::largeHall:     s = { 0.0140, 0.082, 2.80, 1.45, 0.025, 0.58, 0.70, 7500 }; break;
        case R::plate:         s = { 0.0025, 0.021, 1.60, 1.40, 0.000, 0.58, 0.74, 14000 }; break;
        case R::cathedral:     s = { 0.0200, 0.120, 5.00, 2.40, 0.035, 0.55, 0.70, 6500 }; break;
    }
    if (size) {
        // Apple's parameter blends the room between its small and large versions.
        double z = std::clamp (*size, 0.0, 1.0);
        double t = 0.6 + 0.9 * z, d = 0.7 + 0.7 * z;
        s.decayLow *= t; s.decayHigh *= t;
        s.minDelay *= d; s.maxDelay *= d; s.predelay *= d;
    }
    return s;
}

void FDNReverb::prepare (double maxSeconds, double maxPredelay, double r) {
    rate = r;
    const int maxLen = (int) std::ceil (maxSeconds * rate) + 4;
    for (auto& l : line) l.assign ((size_t) maxLen, 0.0f);
    for (auto& d : diff) d.assign ((size_t) (0.012 * rate) + 4, 0.0f);
    for (auto& p : pre) p.assign ((size_t) (maxPredelay * rate) + 4, 0.0f);
    prepared = true;
    set (now);
}

void FDNReverb::reset() {
    for (auto& l : line) std::fill (l.begin(), l.end(), 0.0f);
    for (auto& d : diff) std::fill (d.begin(), d.end(), 0.0f);
    for (auto& p : pre) std::fill (p.begin(), p.end(), 0.0f);
    for (auto& s : fbState) s = 0;
    toneL.y = toneR.y = 0;
}

void FDNReverb::set (const Settings& s) {
    now = s;
    if (! prepared) return;
    const int maxLen = (int) line[0].size() - 2;
    // Loop lengths spread evenly on a log scale, nudged to odd numbers so no two share a period.
    const double lo = std::max (0.0005, std::min (s.minDelay, s.maxDelay)), hi = std::max (lo * 1.05, std::max (s.minDelay, s.maxDelay));
    double meanDelay = 0;
    for (int i = 0; i < lines; ++i) {
        double f = (double) i / (lines - 1);
        // A little irregular, so the echoes do not line up.
        static const double jitter[lines] { 0, 0.031, -0.022, 0.017, -0.029, 0.024, -0.013, 0 };
        double sec = lo * std::pow (hi / lo, std::clamp (f + jitter[i], 0.0, 1.0));
        int n = std::clamp ((int) (sec * rate), 8, maxLen);
        n |= 1;
        for (int j = 0; j < i; ++j) if (length[j] == n) n += 2;
        n = std::min (n, maxLen);
        length[i] = n;
        if (at[i] >= n) at[i] = 0;
        meanDelay += n / rate;
        // Decay per pass at 0 Hz and at Nyquist, from the two decay times; one-pole between them.
        double gl = std::pow (10.0, -3 * (n / rate) / std::max (0.01, s.decayLow));
        double gh = std::pow (10.0, -3 * (n / rate) / std::max (0.01, s.decayHigh));
        double a = (gl - gh) / (gl + gh);
        fbA[i] = (float) a;
        fbB[i] = (float) (gl * (1 - a));
    }
    meanDelay /= lines;
    // Input diffusers: short allpasses.
    static const double diffMs[diffusers] { 0.00142, 0.00331, 0.00517, 0.00761 };
    for (int i = 0; i < diffusers; ++i) {
        diffLen[i] = std::clamp ((int) (diffMs[i] * rate * (0.6 + 0.6 * std::clamp ((s.maxDelay - 0.02) / 0.1, 0.0, 1.0))), 3, (int) diff[i].size() - 1);
        if (diffAt[i] >= diffLen[i]) diffAt[i] = 0;
    }
    diffG = (float) std::clamp (s.diffusion, 0.0, 0.75);
    preLen = std::clamp ((int) (s.predelay * rate), 1, (int) pre[0].size() - 1);
    if (preAt >= preLen) preAt = 0;
    // A steady input comes back at about `level`: the loop holds energy for 1 / (1 − g²) passes.
    double g = std::pow (10.0, -3 * meanDelay / std::max (0.01, 0.5 * (s.decayLow + s.decayHigh)));
    outGain = (float) (s.level * std::sqrt (std::max (1e-4, 1 - g * g)));
    toneL.set (s.tone, rate); toneR.set (s.tone, rate);
}

void FDNReverb::process (float* l, float* r, int frames) {
    if (! prepared) { std::fill (l, l + frames, 0.0f); std::fill (r, r + frames, 0.0f); return; }
    constexpr float inScale = 0.5f;                    // two inputs into eight lines
    constexpr float outScale = 0.35355339f;            // 1 / √8
    const float house = 2.0f / lines;
    for (int n = 0; n < frames; ++n) {
        // Predelay.
        float xl = pre[0][(size_t) preAt], xr = pre[1][(size_t) preAt];
        pre[0][(size_t) preAt] = l[n]; pre[1][(size_t) preAt] = r[n];
        if (++preAt >= preLen) preAt = 0;
        // Diffusion: allpasses on the mono-ish sum and difference, so the stereo image survives.
        float m = (xl + xr) * 0.5f, d = (xl - xr) * 0.5f;
        for (int i = 0; i < diffusers; ++i) {
            auto& buf = diff[i];
            float delayed = buf[(size_t) diffAt[i]];
            float v = (i % 2 == 0 ? m : d);
            float w = v + diffG * delayed;
            buf[(size_t) diffAt[i]] = w;
            float out = delayed - diffG * w;
            if (++diffAt[i] >= diffLen[i]) diffAt[i] = 0;
            if (i % 2 == 0) m = out; else d = out;
        }
        float il = (m + d) * inScale, ir = (m - d) * inScale;

        // Read the loops, filter, mix through the Householder matrix, write back with the input.
        float y[lines], sum = 0;
        for (int i = 0; i < lines; ++i) {
            float v = line[i][(size_t) at[i]];
            fbState[i] = fbB[i] * v + fbA[i] * fbState[i];
            y[i] = fbState[i];
            sum += y[i];
        }
        float outL = 0, outR = 0;
        for (int i = 0; i < lines; ++i) {
            float back = y[i] - house * sum;
            float in = (i % 2 == 0 ? il : ir) * ((i & 2) ? -1.0f : 1.0f);
            line[i][(size_t) at[i]] = back + in;
            if (++at[i] >= length[i]) at[i] = 0;
            // Each ear hears every loop, with its own signs.
            static const float sl[lines] { 1, -1, 1, 1, -1, 1, -1, -1 };
            static const float sr[lines] { 1, 1, -1, 1, 1, -1, -1, 1 };
            outL += y[i] * sl[i];
            outR += y[i] * sr[i];
        }
        l[n] = toneL.step (outL * outScale * outGain * 2.0f);
        r[n] = toneR.step (outR * outScale * outGain * 2.0f);
    }
    for (auto& s : fbState) if (std::abs (s) < 1e-25f) s = 0;
}

// MARK: - Echo

void Echo::prepare (double maxSeconds, double r) {
    rate = r;
    size = (int) std::ceil (maxSeconds * rate) + 8;
    for (auto& b : buf) b.assign ((size_t) size, 0.0f);
    at = 0;
}

void Echo::reset() {
    for (auto& b : buf) std::fill (b.begin(), b.end(), 0.0f);
    lp[0].y = lp[1].y = 0;
}

void Echo::set (double mix, double seconds, double feedback, double lowpassHz) {
    wet = (float) std::clamp (mix / 100, 0.0, 1.0);
    delay = (float) std::clamp (seconds * rate, 1.0, (double) size - 4);
    fb = (float) std::clamp (feedback / 100, -0.999, 0.999);
    lp[0].set (lowpassHz, rate); lp[1].set (lowpassHz, rate);
}

void Echo::process (float* l, float* r, int frames) {
    if (size == 0) return;
    if (curDelay < 0) curDelay = delay;
    float* ch[2] { l, r };
    for (int n = 0; n < frames; ++n) {
        // Glide to a new time instead of jumping, so a change does not click.
        curDelay += (delay - curDelay) * 0.0005f;
        float pos = (float) at - curDelay;
        while (pos < 0) pos += (float) size;
        int i0 = (int) pos;
        float f = pos - (float) i0;
        int i1 = i0 + 1 == size ? 0 : i0 + 1;
        for (int c = 0; c < 2; ++c) {
            float x = ch[c][n];
            float d = buf[c][(size_t) i0] + (buf[c][(size_t) i1] - buf[c][(size_t) i0]) * f;
            float wetSig = lp[c].step (d);
            buf[c][(size_t) at] = x + wetSig * fb;
            ch[c][n] = x * (1 - wet) + wetSig * wet;
        }
        if (++at >= size) at = 0;
    }
    for (auto& p : lp) if (std::abs (p.y) < 1e-25f) p.y = 0;
}

} // namespace mt
