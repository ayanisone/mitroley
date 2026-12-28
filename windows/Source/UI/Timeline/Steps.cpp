#include "Steps.h"
#include "Media/Media.h"

namespace mt::tl::Steps {

std::vector<Slice> slices (const Path& f) {
    auto a = Media::decodeAudio (f);
    if (! a) return {};
    return slices (a->left, a->right);
}

std::vector<Slice> slices (const std::vector<float>& left, const std::vector<float>& right) {
    const size_t n = std::min (left.size(), right.size());
    if (n <= 4800) return {};
    const size_t hop = (size_t) (Media::sampleRate * 0.004);
    // Loudness every 4 ms.
    std::vector<double> env;
    for (size_t i = 0; i + hop <= n; i += hop) {
        double s = 0;
        for (size_t j = i; j < i + hop; ++j) { double v = (double) (left[j] + right[j]) * 0.5; s += v * v; }
        env.push_back (std::sqrt (s / (double) hop));
    }
    if (env.empty()) return {};
    double top = *std::max_element (env.begin(), env.end());
    if (! (top > 0.003)) return {};
    auto sorted = env;
    std::sort (sorted.begin(), sorted.end());
    double floor = sorted[sorted.size() / 5];
    double on = std::max (top * 0.14, floor * 4), off = std::max (top * 0.035, floor * 1.5);
    std::vector<Slice> out;
    const int count = (int) env.size();
    int k = 0;
    while (k < count) {
        if (! (env[(size_t) k] > on)) { ++k; continue; }
        // Walk back to where the hit really begins.
        int a = k;
        while (a > 0 && env[(size_t) a - 1] > off && k - a < 8) --a;
        int b = k, quiet = 0;
        double peak = 0;
        while (b < count) {
            peak = std::max (peak, env[(size_t) b]);
            quiet = env[(size_t) b] < off ? quiet + 1 : 0;
            // The hit ends after 60 ms of quiet, when the next one starts, or after 0.7 s.
            if (quiet >= 15 || b - a > 175) break;
            if (b - k > 20 && env[(size_t) b] > on && env[(size_t) b] > env[(size_t) std::max (0, b - 6)] * 2.2) break;
            ++b;
        }
        double start = std::max (0.0, a * 0.004 - 0.004), end = b * 0.004;
        if (end - start >= 0.05) out.push_back ({ start, end - start, peak });
        k = std::max (b, k + 1);
    }
    // Drop faint blips that are not steps.
    if (out.empty()) return {};
    std::vector<double> peaks;
    for (auto& s : out) peaks.push_back (s.peak);
    std::sort (peaks.begin(), peaks.end());
    double median = peaks[peaks.size() / 2];
    std::vector<Slice> kept;
    for (auto& s : out) if (s.peak >= median * 0.3) kept.push_back (s);
    return kept;
}

} // namespace mt::tl::Steps
