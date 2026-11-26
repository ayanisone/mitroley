#include "AudioCache.h"
#include "Media/Media.h"

namespace mt {

AudioCache& AudioCache::shared() {
    static AudioCache cache;
    return cache;
}

int64_t AudioCache::stampOf (const Path& p) {
    std::error_code ec;
    auto t = std::filesystem::last_write_time (p, ec);
    if (ec) return 0;
    auto size = std::filesystem::file_size (p, ec);
    // Time and size together: a file replaced within the clock's resolution still differs in length, nearly always.
    return (int64_t) t.time_since_epoch().count() ^ ((int64_t) (ec ? 0 : size) << 40);
}

std::string AudioCache::keyOf (const Path& p) {
    std::error_code ec;
    auto abs = std::filesystem::absolute (p, ec);
    return utf8 (ec ? p : abs.lexically_normal());
}

StereoPtr AudioCache::buffer (const Path& file) {
    if (file.empty()) return nullptr;
    const auto key = keyOf (file);
    const auto stamp = stampOf (file);
    {
        std::lock_guard<std::mutex> g (lock);
        if (auto it = entries.find (key); it != entries.end() && it->second.stamp == stamp && it->second.buffer) return it->second.buffer;
    }
    auto decoded = Media::decodeAudio (file);
    if (! decoded || decoded->left.empty()) return nullptr;
    auto out = std::make_shared<StereoBuffer>();
    out->l = std::move (decoded->left);
    out->r = std::move (decoded->right);
    if (out->r.size() != out->l.size()) out->r = out->l;
    std::lock_guard<std::mutex> g (lock);
    auto& e = entries[key];
    e.buffer = out;
    e.stamp = stamp;
    e.peaks.clear();
    return out;
}

double AudioCache::duration (const Path& file) {
    auto b = buffer (file);
    return b ? (double) b->frames() / sampleRate : 0;
}

std::vector<float> AudioCache::peaks (const Path& file) {
    auto b = buffer (file);
    if (! b) return {};
    const auto key = keyOf (file);
    {
        std::lock_guard<std::mutex> g (lock);
        if (auto it = entries.find (key); it != entries.end() && it->second.buffer == b && ! it->second.peaks.empty()) return it->second.peaks;
    }
    const int64_t n = b->frames(), step = (int64_t) (sampleRate / peaksPerSecond);
    std::vector<float> out ((size_t) std::max<int64_t> (1, n / step), 0.0f);
    for (size_t i = 0; i < out.size(); ++i) {
        float m = 0;
        const int64_t base = (int64_t) i * step;
        for (int64_t j = 0; j < step && base + j < n; j += 4) {
            float v = std::abs (b->l[(size_t) (base + j)] + b->r[(size_t) (base + j)]) * 0.5f;
            if (v > m) m = v;
        }
        out[i] = m;
    }
    std::lock_guard<std::mutex> g (lock);
    if (auto it = entries.find (key); it != entries.end() && it->second.buffer == b) it->second.peaks = out;
    return out;
}

void AudioCache::forget (const Path& file) {
    std::lock_guard<std::mutex> g (lock);
    entries.erase (keyOf (file));
}

} // namespace mt
