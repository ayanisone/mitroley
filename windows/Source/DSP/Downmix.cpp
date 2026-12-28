#include "Downmix.h"

namespace mt::Downmix {

const std::vector<double> weights714 { 1, 1, 1, 0, 1, 1, 1.41, 1.41, 1, 1, 1, 1 };
const std::vector<double> weights51 { 1, 1, 1, 0, 1.41, 1.41 };

// MARK: 5.1 and Lo/Ro

Channels trimmed (const Channels& c, const Project& p) {
    auto t = p.foldTrims();
    float s = (float) dbToLinear (t.first), h = (float) dbToLinear (t.second);
    if (c.size() != 12 || (s == 1 && h == 1)) return c;
    auto o = c;
    if (s != 1) for (int i = 4; i < 8; ++i) scale (o[(size_t) i], s);
    if (h != 1) for (int i = 8; i < 12; ++i) scale (o[(size_t) i], h);
    return o;
}

Channels fold51 (const Channels& c) {
    auto l = c[0], r = c[1], ls = c[6], rs = c[7];
    // Top fronts into L/R at −3 dB, Dolby's default height fold.
    add (c[8], l, minus3); add (c[9], r, minus3);
    // Sides at 0 dB, rears and top rears at −3 dB (not 0 dB): a deliberate choice so the surrounds do not build up.
    add (c[4], ls, minus3); add (c[5], rs, minus3);
    add (c[10], ls, minus3); add (c[11], rs, minus3);
    return { l, r, c[2], c[3], ls, rs };
}

Channels loRo (const Channels& s) {
    auto lo = s[0], ro = s[1];
    add (s[2], lo, minus3); add (s[2], ro, minus3);
    add (s[4], lo, minus3); add (s[5], ro, minus3);
    return { lo, ro };
}

// MARK: Stereo for laptop and phone speakers

std::string Speakers::summary() const {
    std::string s = (lufs ? fmt ("%.1f LUFS, ", *lufs) : std::string())
        + fmt ("%.1f dBTP, mono loses %.1f dB, correlation %.2f", truePeak, monoLoss, correlation);
    if (widening < 1) s += fmt (". Widening cut to %.0f%% to keep the mono loss within 3 dB", widening * 100);
    if (widening == 0 && monoLoss >= Tune::maxMonoLoss + 0.05) s += "; the mix itself is wider than that";
    if (shortBy > 0.3) s += fmt (". %.1f LU short of -14 LUFS: louder would need more than 12 dB of limiting", shortBy);
    return s + ".";
}

Speakers speakers (const Channels& c) {
    auto n = c[0].size();
    // Front and centre, as Lo/Ro.
    auto l = c[0], r = c[1];
    add (c[2], l, minus3); add (c[2], r, minus3);
    // Surrounds into their own side; rears duller first.
    std::vector<float> sl (n, 0.0f), sR (n, 0.0f);
    {
        auto rl = c[4], rr = c[5];
        highShelf (rl, Tune::rearShelfHz, Tune::rearShelfDb);
        highShelf (rr, Tune::rearShelfHz, Tune::rearShelfDb);
        add (c[6], sl, Tune::side); add (rl, sl, Tune::rear);
        add (c[7], sR, Tune::side); add (rr, sR, Tune::rear);
    }
    add (sl, l, 1); add (sR, r, 1);
    // Heights into their own side, brighter.
    {
        auto hl = c[8], hr = c[9];
        add (c[10], hl, 1); add (c[11], hr, 1);
        highShelf (hl, Tune::heightShelfHz, Tune::heightShelfDb);
        highShelf (hr, Tune::heightShelfHz, Tune::heightShelfDb);
        add (hl, l, Tune::height); add (hr, r, Tune::height);
    }
    add (c[3], l, Tune::lfe); add (c[3], r, Tune::lfe);
    // Bass small speakers cannot play, heard through its harmonics. The original lows stay for headphones and TVs.
    {
        auto mid = l;
        add (r, mid, 1);
        auto h = bassHarmonics (mid, 0.5f);
        add (h, l, Tune::harmonics); add (h, r, Tune::harmonics);
    }
    // Widening: the right surrounds go into the left inverted, and the other way round.
    int d = (int) std::round (Tune::crossDelay * sr);
    auto wl = sR, wr = sl;
    delay (wl, d); bandpass (wl, Tune::crossLow, Tune::crossHigh);
    delay (wr, d); bandpass (wr, Tune::crossLow, Tune::crossHigh);
    sl.clear(); sR.clear();

    // Mono safety: less widening until the mono sum loses at most 3 dB.
    Channels out { l, r };
    double widening = 0;
    for (double w : { 1.0, 0.7, 0.5, 0.35, 0.2, 0.0 }) {
        auto a = l, b = r;
        add (wl, a, -Tune::cross * (float) w); add (wr, b, -Tune::cross * (float) w);
        out = { std::move (a), std::move (b) };
        widening = w;
        if (monoLoss (out[0], out[1]) < Tune::maxMonoLoss + 0.05) break;
    }
    l.clear(); r.clear(); wl.clear(); wr.clear();

    auto fin = normalise (out);
    // The limiter works from 4× oversampled peaks; a last check catches what its smoothing let past.
    double tp = truePeak (out), trim = 0;
    if (tp > Tune::ceiling) {
        trim = tp - Tune::ceiling + 0.02;
        float k = (float) std::pow (10.0, -trim / 20);
        for (auto& ch : out) scale (ch, k);
        tp = truePeak (out);
    }
    auto lufs = trim > 0 ? loudness (out) : fin.first;
    Speakers s;
    s.left = std::move (out[0]); s.right = std::move (out[1]);
    s.lufs = lufs;
    s.truePeak = tp;
    s.monoLoss = monoLoss (s.left, s.right);
    s.correlation = correlation (s.left, s.right);
    s.widening = widening;
    s.limiting = fin.second;
    s.shortBy = std::max (0.0, Tune::target - lufs.value_or (Tune::target));
    s.trimmed = trim;
    return s;
}

std::vector<float> bassHarmonics (const std::vector<float>& x, float s) {
    auto low = x;
    lowpass (low, Tune::bassSplit); lowpass (low, Tune::bassSplit);
    const double fall = std::exp (-1 / (0.03 * sr)), k = 4.0, norm = std::tanh (4.0);
    double env = 0;
    std::vector<float> h (low.size(), 0.0f);
    for (size_t i = 0; i < low.size(); ++i) {
        double v = (double) (low[i] * s);
        env = std::max (std::abs (v), env * fall);
        if (! (env > 1e-7)) continue;
        // The rectified wave minus its average (2/π of the peak), so the envelope itself adds little.
        h[i] = (float) (env * std::tanh (k * v / env) / norm + 0.6 * (std::abs (v) - 0.6366 * env));
    }
    highpass (h, Tune::harmonicLow); highpass (h, Tune::harmonicLow);
    lowpass (h, Tune::harmonicHigh); lowpass (h, Tune::harmonicHigh);
    return h;
}

std::pair<std::optional<double>, double> normalise (Channels& ch) {
    auto start = loudness (ch);
    if (! start) return { std::nullopt, 0 };
    auto peaks = peakEnvelope (ch);
    double top = peaks.empty() ? 0 : (double) *std::max_element (peaks.begin(), peaks.end());
    if (! (top > 0)) return { start, 0 };
    double ceiling = Tune::ceiling - 0.1;                       // margin for the gain smoothing between oversampled points
    double cap = ceiling + Tune::maxLimiting - 20 * std::log10 (top);
    double gain = std::min (Tune::target - *start, cap);
    Channels result = ch;
    double limiting = 0;
    std::optional<double> lufs = start;
    for (int it = 0; it < 5; ++it) {
        auto y = ch;
        limiting = limit (y, peaks, gain, ceiling);
        result = y;
        lufs = loudness (y);
        if (! lufs) break;
        double got = *lufs;
        double next = std::min (gain + (Tune::target - got), cap);
        if (std::abs (Tune::target - got) < 0.05 || std::abs (next - gain) < 0.01) break;
        gain = next;
    }
    ch = std::move (result);
    return { lufs, limiting };
}

double limit (Channels& ch, const std::vector<float>& peaks, double gain, double ceiling) {
    const int n = (int) peaks.size();
    const double g = std::pow (10.0, gain / 20), c = std::pow (10.0, ceiling / 20);
    std::vector<float> need ((size_t) n, 1.0f);
    for (int i = 0; i < n; ++i) {
        double p = (double) peaks[(size_t) i] * g;
        if (p > c) need[(size_t) i] = (float) (c / p);
    }
    const int look = (int) (0.002 * sr);
    // 1. Each sample takes the lowest gain any of the next 2 ms needs.
    auto gr = aheadMin (need, look);
    // 2. Drop at once, recover over ~80 ms.
    const float rel = (float) (1 - std::exp (-1 / (0.08 * sr)));
    float cur = 1;
    for (int i = 0; i < n; ++i) {
        float t = gr[(size_t) i];
        cur = t < cur ? t : cur + (t - cur) * rel;
        gr[(size_t) i] = cur;
    }
    // 3. Spread each drop over the 2 ms before it, so the full reduction is there when the peak arrives.
    std::vector<float> smooth ((size_t) n, 1.0f);
    double sum = 0;
    float deepest = 1;
    for (int i = 0; i < n; ++i) {
        sum += (double) gr[(size_t) i];
        if (i >= look) sum -= (double) gr[(size_t) (i - look)];
        smooth[(size_t) i] = (float) (sum / (double) std::min (i + 1, look));
        deepest = std::min (deepest, smooth[(size_t) i]);
    }
    const float gf = (float) g;
    for (auto& x : ch) {
        int m = std::min ((int) x.size(), n);
        for (int i = 0; i < m; ++i) x[(size_t) i] *= gf * smooth[(size_t) i];
    }
    return deepest < 1 ? -20 * std::log10 ((double) deepest) : 0;
}

std::vector<float> aheadMin (const std::vector<float>& x, int w) {
    const int n = (int) x.size();
    std::vector<float> out ((size_t) n, 1.0f);
    std::vector<int> dq ((size_t) std::max (1, n), 0);
    int head = 0, tail = 0;
    for (int j = 0; j < n + w - 1; ++j) {
        if (j < n) {
            while (tail > head && x[(size_t) dq[(size_t) (tail - 1)]] >= x[(size_t) j]) --tail;
            dq[(size_t) tail] = j; ++tail;
        }
        int i = j - w + 1;
        if (i >= 0) {
            while (dq[(size_t) head] < i) ++head;
            out[(size_t) i] = x[(size_t) dq[(size_t) head]];
        }
    }
    return out;
}

// MARK: Meters

std::optional<double> loudness (const Channels& ch, const std::vector<double>& weights) { return loudness (ch, &weights); }

std::optional<double> loudness (const Channels& ch, const std::vector<double>* weights) {
    const int hop = (int) (sr / 10);
    const int n = ch.empty() ? 0 : (int) ch[0].size();
    const int subs = n / hop;
    if (subs < 4) return std::nullopt;
    std::vector<double> ms ((size_t) subs, 0.0);
    auto kw = kWeighting();
    for (size_t c = 0; c < ch.size(); ++c) {
        double w = weights && c < weights->size() ? (*weights)[c] : 1;
        if (! (w > 0)) continue;
        auto f1 = kw.first, f2 = kw.second;
        const float* p = ch[c].data();
        for (int s = 0; s < subs; ++s) {
            double acc = 0;
            for (int i = s * hop; i < (s + 1) * hop; ++i) {
                double y = f2.step (f1.step ((double) p[i]));
                acc += y * y;
            }
            ms[(size_t) s] += w * acc / (double) hop;
        }
    }
    auto lufs = [] (double z) { return -0.691 + 10 * std::log10 (z); };
    std::vector<double> loud;
    for (int s = 0; s < subs - 3; ++s) {
        double b = (ms[(size_t) s] + ms[(size_t) s + 1] + ms[(size_t) s + 2] + ms[(size_t) s + 3]) / 4;
        if (b > 0 && lufs (b) > -70) loud.push_back (b);
    }
    if (loud.empty()) return std::nullopt;
    double sum = 0;
    for (auto b : loud) sum += b;
    double relative = lufs (sum / (double) loud.size()) - 10;
    double gsum = 0;
    int count = 0;
    for (auto b : loud) if (lufs (b) > relative) { gsum += b; ++count; }
    if (count == 0) return std::nullopt;
    return lufs (gsum / (double) count);
}

std::pair<Biquad, Biquad> kWeighting() {
    const double f0 = 1681.974450955533, gdb = 3.999843853973347, q = 0.7071752369554196;
    double k = std::tan (mt::pi * f0 / sr);
    double vh = std::pow (10.0, gdb / 20), vb = std::pow (vh, 0.4996667741545416);
    double a0 = 1 + k / q + k * k;
    Biquad shelf ((vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                  2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0);
    const double f1 = 38.13547087602444, q1 = 0.5003270373238773;
    k = std::tan (mt::pi * f1 / sr);
    a0 = 1 + k / q1 + k * k;
    return { shelf, Biquad (1, -2, 1, 2 * (k * k - 1) / a0, (1 - k / q1 + k * k) / a0) };
}

double monoLoss (const std::vector<float>& l, const std::vector<float>& r) {
    auto stereo = loudness ({ l, r });
    if (! stereo) return 0;
    auto m = l;
    add (r, m, 1);
    scale (m, 0.5f);
    // Weight 2 = the mono sum on both speakers.
    std::vector<double> w { 2 };
    auto mono = loudness ({ m }, &w);
    if (! mono) return 99;
    return *stereo - *mono;
}

double correlation (const std::vector<float>& l, const std::vector<float>& r) {
    double lr = 0, ll = 0, rr = 0;
    size_t n = std::min (l.size(), r.size());
    for (size_t i = 0; i < n; ++i) {
        double x = l[i], y = r[i];
        lr += x * y; ll += x * x; rr += y * y;
    }
    return ll > 0 && rr > 0 ? lr / std::sqrt (ll * rr) : 0;
}

double truePeak (const Channels& ch) {
    float top = 0;
    for (auto& x : ch) for (auto v : interSample (x)) top = std::max (top, v);
    return top > 0 ? 20 * std::log10 ((double) top) : -120;
}

std::vector<float> peakEnvelope (const Channels& ch) {
    size_t n = ch.empty() ? 0 : ch[0].size();
    std::vector<float> env (n, 0.0f);
    for (auto& x : ch) {
        auto seg = interSample (x);
        for (size_t i = 0; i < n; ++i) env[i] = std::max ({ env[i], seg[i], i > 0 ? seg[i - 1] : 0.0f });
    }
    return env;
}

std::vector<float> interSample (const std::vector<float>& x) { return interSample (x.data(), (int) x.size()); }

std::vector<float> interSample (const float* p, int n) {
    const int half = tpHalf;
    std::vector<float> seg ((size_t) std::max (0, n), 0.0f);
    const double* h = tpTaps().data();
    for (int i = 0; i < n; ++i) {
        float m = std::abs (p[i]);
        int lo = std::max (0, i - (half - 1)), hi = std::min (n - 1, i + half);
        for (int k = 0; k < 3; ++k) {
            double acc = 0;
            int base = k * 2 * half + half - 1 - i;
            for (int j = lo; j <= hi; ++j) acc += (double) p[j] * h[base + j];
            m = std::max (m, (float) std::abs (acc));
        }
        seg[(size_t) i] = m;
    }
    return seg;
}

const std::vector<double>& tpTaps() {
    static const std::vector<double> t = [] {
        auto i0 = [] (double x) {
            double s = 1, term = 1;
            for (int k = 1; k <= 30; ++k) { term *= (x / 2 / k) * (x / 2 / k); s += term; }
            return s;
        };
        const double beta = 7.0, half = tpHalf, pi = mt::pi;
        std::vector<double> out;
        for (int k = 1; k <= 3; ++k) {
            double f = k / 4.0;
            std::vector<double> h;
            for (int m = -(tpHalf - 1); m <= tpHalf; ++m) {
                double d = f - m, r = d / half;
                h.push_back (std::sin (pi * d) / (pi * d) * i0 (beta * std::sqrt (std::max (0.0, 1 - r * r))) / i0 (beta));
            }
            double sum = 0;
            for (auto v : h) sum += v;
            for (auto v : h) out.push_back (v / sum);
        }
        return out;
    }();
    return t;
}

// MARK: Filters and helpers

void lowpass (std::vector<float>& x, double hz) {
    double w = 2 * mt::pi * hz / sr, cosw = std::cos (w), alpha = std::sin (w) / (2 * 0.7071), a0 = 1 + alpha;
    Biquad ((1 - cosw) / 2 / a0, (1 - cosw) / a0, (1 - cosw) / 2 / a0, -2 * cosw / a0, (1 - alpha) / a0).run (x);
}

void highpass (std::vector<float>& x, double hz) {
    double w = 2 * mt::pi * hz / sr, cosw = std::cos (w), alpha = std::sin (w) / (2 * 0.7071), a0 = 1 + alpha;
    Biquad ((1 + cosw) / 2 / a0, -(1 + cosw) / a0, (1 + cosw) / 2 / a0, -2 * cosw / a0, (1 - alpha) / a0).run (x);
}

void bandpass (std::vector<float>& x, double low, double high) {
    highpass (x, low); lowpass (x, high);
}

void highShelf (std::vector<float>& x, double hz, double db) {
    double a = std::pow (10.0, db / 40), w = 2 * mt::pi * hz / sr, cosw = std::cos (w);
    double beta = 2 * std::sqrt (a) * std::sin (w) / 2 * std::sqrt (2.0);
    double a0 = (a + 1) - (a - 1) * cosw + beta;
    Biquad (a * ((a + 1) + (a - 1) * cosw + beta) / a0, -2 * a * ((a - 1) + (a + 1) * cosw) / a0,
            a * ((a + 1) + (a - 1) * cosw - beta) / a0,
            2 * ((a - 1) - (a + 1) * cosw) / a0, ((a + 1) - (a - 1) * cosw - beta) / a0).run (x);
}

void delay (std::vector<float>& x, int d) {
    if (d <= 0 || d >= (int) x.size()) return;
    std::move_backward (x.begin(), x.end() - d, x.end());
    std::fill (x.begin(), x.begin() + d, 0.0f);
}

void add (const std::vector<float>& src, std::vector<float>& dst, float gain) {
    if (gain == 0) return;
    size_t n = std::min (dst.size(), src.size());
    for (size_t i = 0; i < n; ++i) dst[i] += src[i] * gain;
}

void scale (std::vector<float>& x, float k) {
    for (auto& v : x) v *= k;
}

std::string levels (const Channels& ch, const std::vector<double>* weights) {
    auto l = loudness (ch, weights);
    return (l ? fmt ("%.1f LUFS, ", *l) : std::string()) + fmt ("%.1f dBTP", truePeak (ch));
}

} // namespace mt::Downmix
