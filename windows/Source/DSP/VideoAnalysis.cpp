#include "VideoAnalysis.h"
#include "Media/Media.h"

namespace mt::VideoAnalysis {

std::optional<VideoRef> info (const Path& p) {
    auto v = Media::probeVideo (p);
    if (! v || v->width <= 0) return {};
    VideoRef r;
    r.path = utf8 (p);
    r.duration = v->duration;
    r.fps = v->fps > 1 ? std::round (v->fps * 1000) / 1000 : 30;
    r.width = v->width;
    r.height = v->height;
    return r;
}

bool thumbnails (const Path& p, const std::function<void (double, const uint8_t*)>& each, const std::function<bool()>& cancel) {
    Media::VideoReader reader (p);
    if (! reader.ok()) return false;
    std::vector<uint8_t> rgb ((size_t) thumbW * thumbH * 3);
    while (! (cancel && cancel())) {
        auto f = reader.next (thumbW, thumbH);
        if (f.empty()) break;
        // Stretched to exactly 64 by 36, as AVAssetReader is asked for on the Mac.
        for (int y = 0; y < thumbH; ++y)
            for (int x = 0; x < thumbW; ++x) {
                const int sx = std::min (f.width - 1, x * f.width / thumbW), sy = std::min (f.height - 1, y * f.height / thumbH);
                const uint8_t* s = &f.rgba[((size_t) sy * f.width + sx) * 4];
                uint8_t* d = &rgb[((size_t) y * thumbW + x) * 3];
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            }
        each (f.time, rgb.data());
    }
    return true;
}

std::vector<Sample> frameDifferences (const Path& p) {
    std::vector<Sample> out;
    std::vector<uint8_t> prev;
    const size_t n = (size_t) thumbW * thumbH * 3;
    thumbnails (p, [&] (double t, const uint8_t* cur) {
        if (! prev.empty()) {
            int64_t sum = 0;
            for (size_t i = 0; i < n; ++i) sum += std::abs ((int) cur[i] - (int) prev[i]);
            out.push_back ({ t, (double) sum / (double) n / 255 });
        }
        prev.assign (cur, cur + n);
    });
    std::sort (out.begin(), out.end(), [] (const Sample& a, const Sample& b) { return a.t < b.t; });
    return out;
}

std::vector<double> cuts (const std::vector<Sample>& s) {
    std::vector<double> out;
    for (size_t i = 0; i < s.size(); ++i) {
        std::vector<double> recent;
        for (size_t j = i >= 8 ? i - 8 : 0; j < i; ++j) recent.push_back (s[j].d);
        std::sort (recent.begin(), recent.end());
        const double median = recent.empty() ? 0 : recent[recent.size() / 2];
        const double d = s[i].d;
        const double before = i > 0 ? s[i - 1].d : 0, after = i + 1 < s.size() ? s[i + 1].d : 0;
        const bool big = d > 0.09 && d > (median + 0.012) * 3;
        const bool isolated = d > 0.035 && d > 3.5 * std::max (before, after) + 0.01;
        if ((big || isolated) && s[i].t - (out.empty() ? 0 : out.back()) > 0.3 && s[i].t > 0.2) out.push_back (s[i].t);
    }
    return out;
}

std::vector<SceneRegion> scenesFrom (const std::vector<double>& cuts, double duration) {
    std::vector<double> edges { 0 };
    for (double c : cuts) if (c > 0.05 && c < duration - 0.05) edges.push_back (c);
    edges.push_back (duration);
    std::vector<SceneRegion> out;
    for (size_t i = 0; i + 1 < edges.size(); ++i) {
        SceneRegion r;
        r.start = edges[i]; r.end = edges[i + 1];
        r.name = "Shot " + std::to_string (i + 1);
        out.push_back (r);
    }
    return out;
}

} // namespace mt::VideoAnalysis
