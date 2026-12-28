#include "BusDynamics.h"

namespace mt {

BusProcessor::BusProcessor (int ch, double rate) : channels (ch), sampleRate (rate) {
    lfe = channels > 2 ? 3 : -1;
    const int h = half * 2;
    delayLine.assign ((size_t) (channels * latency), 0.0f);
    history.assign ((size_t) (channels * h), 0.0f);
    for (auto t : Downmix::tpTaps()) taps.push_back ((float) t);
    minValue.assign ((size_t) minCap, 1.0f);
    minIndex.assign ((size_t) minCap, 0);
    box.assign ((size_t) ahead, 1.0f);
    boxSum = (double) ahead;
    set (BusDynamics());
}

void BusProcessor::set (const BusDynamics& d) {
    auto coef = [this] (double ms) { return (float) std::exp (-1 / (std::max (0.05, ms) / 1000 * sampleRate)); };
    compOn = d.compressor;
    limOn = d.limiter;
    threshold = (float) std::min (0.0, std::max (-60.0, d.threshold));
    slope = 1 - 1 / (float) std::min (20.0, std::max (1.0, d.ratio));
    makeup = (float) dbToLinear (std::min (24.0, std::max (-12.0, d.makeup)));
    attackCoef = coef (d.attack);
    releaseCoef = coef (d.release);
    limReleaseCoef = coef (d.limiterRelease);
    // A little under the ceiling: the gain itself moves, and 4× sampling can miss a peak by a fraction of a dB.
    ceiling = (float) dbToLinear (std::min (0.0, std::max (-12.0, d.ceiling)) - 0.15);
}

void BusProcessor::process (float* const* ch, int frames) {
    const int h2 = half * 2;
    float deepestComp = 0, deepestLim = 1;
    for (int n = 0; n < frames; ++n) {
        // Compressor: one detector for all channels.
        float gain = makeup;
        if (compOn) {
            float top = 0;
            for (int c = 0; c < channels; ++c) if (c != lfe) top = std::max (top, std::abs (ch[c][n]));
            float target = top > 1e-6f ? curve (20 * std::log10 (top), threshold, slope) : 0;
            float k = target < compGain ? attackCoef : releaseCoef;
            compGain = target + (compGain - target) * k;
            if (compGain < deepestComp) deepestComp = compGain;
            gain *= std::pow (10.0f, compGain / 20);
        } else if (compGain != 0) {
            compGain = 0;
        }

        // Into the true-peak history and the delay line.
        float peak = 0;
        const int centre = (historyAt + half) % h2;     // the sample `half` back: x[i], with x[i-15…i+16] around it
        for (int c = 0; c < channels; ++c) {
            float x = ch[c][n] * gain;
            float* hist = history.data() + c * h2;
            hist[historyAt] = x;
            float* line = delayLine.data() + c * latency;
            ch[c][n] = line[delayAt];
            line[delayAt] = x;
            if (limOn) {
                float here = std::abs (hist[centre]), next = std::abs (hist[(centre + 1) % h2]);
                float m = here;
                // Between two quiet samples there is no peak worth the arithmetic.
                if (std::max (here, next) > ceiling * 0.35f) {
                    // Oldest sample is the one after historyAt; it is x[i-15].
                    const int first = (historyAt + 1) % h2;
                    for (int p = 0; p < 3; ++p) {
                        float acc = 0;
                        const float* t = taps.data() + p * h2;
                        int j = first;
                        for (int k = 0; k < h2; ++k) {
                            acc += hist[j] * t[k];
                            if (++j == h2) j = 0;
                        }
                        m = std::max (m, std::abs (acc));
                    }
                }
                if (m > peak) peak = m;
            }
        }
        historyAt = (historyAt + 1) % h2;
        delayAt = (delayAt + 1) % latency;

        // Limiter: gain needed now, released slowly, held down from `ahead` samples before each peak.
        float need = peak > ceiling ? ceiling / peak : 1;
        env = std::min (need, 1 - (1 - env) * limReleaseCoef);
        while (minCount > 0 && minValue[(size_t) ((minHead + minCount - 1) % minCap)] >= env) --minCount;
        int at = (minHead + minCount) % minCap;
        minValue[(size_t) at] = env; minIndex[(size_t) at] = clock;
        ++minCount;
        if (minIndex[(size_t) minHead] < clock - ahead) { minHead = (minHead + 1) % minCap; --minCount; }
        float lowest = minValue[(size_t) minHead];
        boxSum += (double) lowest - (double) box[(size_t) boxAt];
        box[(size_t) boxAt] = lowest;
        boxAt = (boxAt + 1) % ahead;
        ++clock;
        if (clock % 48000 == 0) {
            // Rebuild the running sum now and then so rounding cannot drift.
            double s = 0;
            for (int i = 0; i < ahead; ++i) s += (double) box[(size_t) i];
            boxSum = s;
        }
        float g = (float) (boxSum / (double) ahead);
        if (g < 0.99999f) {
            for (int c = 0; c < channels; ++c) ch[c][n] *= g;
            if (g < deepestLim) deepestLim = g;
        }
    }
    if (deepestComp < compressorReduction.load()) compressorReduction = deepestComp;
    if (deepestLim < 1) {
        float db = 20 * std::log10 (deepestLim);
        if (db < limiterReduction.load()) limiterReduction = db;
    }
}

std::pair<double, double> BusProcessor::run (Channels& ch, const BusDynamics& d) {
    if (! (d.compressor || d.limiter) || ch.empty() || ch[0].empty()) return { 0, 0 };
    const int n = (int) ch[0].size();
    BusProcessor bus ((int) ch.size());
    bus.set (d);
    const int total = n + latency;
    std::vector<std::vector<float>> work (ch.size());
    std::vector<float*> ptrs;
    for (size_t c = 0; c < ch.size(); ++c) {
        work[c].assign ((size_t) total, 0.0f);
        std::copy (ch[c].begin(), ch[c].begin() + std::min (n, (int) ch[c].size()), work[c].begin());
        ptrs.push_back (work[c].data());
    }
    bus.process (ptrs.data(), total);
    for (size_t c = 0; c < ch.size(); ++c) ch[c].assign (work[c].begin() + latency, work[c].begin() + latency + n);
    return { (double) bus.compressorReduction.load(), (double) bus.limiterReduction.load() };
}

// MARK: - Loudness

void LoudnessAnalyzer::reset() {
    blocks.clear();
    peak = 0;
}

void LoudnessAnalyzer::feed (const float* left, const float* right, int frames) {
    if (resetRequested.exchange (false)) reset();
    bool published = false;
    for (int i = 0; i < frames; ++i) {
        double l = filters[0].second.step (filters[0].first.step ((double) left[i]));
        double r = filters[1].second.step (filters[1].first.step ((double) right[i]));
        acc += l * l + r * r;
        if (++filled == hop) {
            steps.push_back (acc / (double) hop);
            if (steps.size() > 30) steps.pop_front();
            acc = 0; filled = 0;
            if (steps.size() >= 4) {
                double block = 0;
                for (size_t k = steps.size() - 4; k < steps.size(); ++k) block += steps[k];
                block /= 4;
                if (block > 0 && lufs (block) > -70) blocks.push_back (block);
            }
            published = true;
        }
    }
    // True peak, only where the signal is loud enough to matter.
    const float* src[2] { left, right };
    for (int c = 0; c < 2; ++c) {
        auto x = carry[c];
        x.insert (x.end(), src[c], src[c] + frames);
        bool loud = false;
        for (auto v : x) if (v > 0.05f || v < -0.05f) { loud = true; break; }
        if (loud) {
            auto seg = Downmix::interSample (x);
            // Only where the interpolation has its full context on both sides; the rest is seen with the next buffer.
            int first = carry[c].empty() ? 0 : Downmix::tpHalf, usable = (int) seg.size() - Downmix::tpHalf;
            for (int i = first; i < usable; ++i) if (seg[(size_t) i] > peak) peak = seg[(size_t) i];
        }
        size_t keep = std::min (x.size(), (size_t) Downmix::tpHalf * 2);
        carry[c].assign (x.end() - (long) keep, x.end());
    }
    if (! published) return;
    Reading r;
    if (steps.size() >= 4) {
        double m = 0;
        for (size_t k = steps.size() - 4; k < steps.size(); ++k) m += steps[k];
        m /= 4;
        if (m > 1e-10) r.momentary = lufs (m);
    }
    if (! steps.empty()) {
        double s = 0;
        for (auto v : steps) s += v;
        s /= (double) steps.size();
        if (s > 1e-10) r.shortTerm = lufs (s);
    }
    r.integrated = integrated();
    if (peak > 0) r.truePeak = 20 * std::log10 ((double) peak);
    if (publish) publish (r);
}

std::optional<double> LoudnessAnalyzer::integrated() const {
    if (blocks.empty()) return std::nullopt;
    double sum = 0;
    for (auto b : blocks) sum += b;
    double relative = lufs (sum / (double) blocks.size()) - 10;
    double gsum = 0;
    int count = 0;
    for (auto b : blocks) if (lufs (b) > relative) { gsum += b; ++count; }
    if (count == 0) return std::nullopt;
    return lufs (gsum / (double) count);
}

} // namespace mt
