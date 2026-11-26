#include "TimelineMedia.h"
#include "Media/Media.h"
#include <visage/ui.h>

namespace mt::tl {

// MARK: - Notifier

int Notifier::listen (std::function<void()> f) { (*listeners)[next] = std::move (f); return next++; }
void Notifier::unlisten (int token) { listeners->erase (token); }

void Notifier::notify() {
    std::weak_ptr<std::map<int, std::function<void()>>> weak = listeners;
    visage::runOnEventThread ([weak] {
        auto l = weak.lock();
        if (! l) return;
        auto copy = *l;   // a listener may unlisten while being told
        for (auto& [token, f] : copy) if (f) f();
    });
}

// MARK: - Workers

Workers::Workers (int n) {
    for (int i = 0; i < n; ++i)
        threads.emplace_back ([this] {
            for (;;) {
                std::function<void()> job;
                {
                    std::unique_lock<std::mutex> g (lock);
                    wake.wait (g, [this] { return stopping || ! jobs.empty(); });
                    if (stopping) return;
                    job = std::move (jobs.front());
                    jobs.pop_front();
                }
                job();
            }
        });
}

Workers::~Workers() {
    { std::lock_guard<std::mutex> g (lock); stopping = true; jobs.clear(); }
    wake.notify_all();
    for (auto& t : threads) if (t.joinable()) t.join();
}

void Workers::add (std::function<void()> job) {
    { std::lock_guard<std::mutex> g (lock); jobs.push_back (std::move (job)); }
    wake.notify_one();
}

// MARK: - Peaks

PeakCache& PeakCache::shared() { static PeakCache cache; return cache; }

PeakCache::Peaks PeakCache::peaks (const Path& f) {
    auto key = utf8 (f);
    std::lock_guard<std::mutex> g (lock);
    if (auto it = ready.find (key); it != ready.end()) return it->second;
    if (working.insert (key).second) workers.add ([this, f] { build (f); });
    return nullptr;
}

void PeakCache::forget (const Path& f) {
    std::lock_guard<std::mutex> g (lock);
    ready.erase (utf8 (f));
}

void PeakCache::build (Path f) {
    auto out = std::make_shared<std::vector<float>>();
    if (auto a = Media::decodeAudio (f)) {
        // As AudioCache.peaks: every 1/200 s, the loudest of every fourth sample of the mono sum.
        const size_t n = a->left.size(), step = (size_t) (Media::sampleRate / peaksPerSecond);
        out->assign (std::max<size_t> (1, n / step), 0.0f);
        for (size_t i = 0; i < out->size(); ++i) {
            float m = 0;
            const size_t base = i * step;
            for (size_t j = 0; j < step && base + j < n; j += 4) {
                float v = std::abs (a->left[base + j] + a->right[base + j]) * 0.5f;
                if (v > m) m = v;
            }
            (*out)[i] = m;
        }
    }
    {
        std::lock_guard<std::mutex> g (lock);
        ready[utf8 (f)] = out;
        working.erase (utf8 (f));
    }
    notify();
}

// MARK: - Filmstrip

Filmstrip& Filmstrip::shared() { static Filmstrip strip; return strip; }

Filmstrip::Pictures Filmstrip::pictures (const Path& video, double duration) {
    auto key = utf8 (video) + "|" + std::to_string (duration);
    std::lock_guard<std::mutex> g (lock);
    if (auto it = ready.find (key); it != ready.end()) return it->second;
    if (working.insert (key).second) workers.add ([this, video, duration, key] { build (video, duration, key); });
    return nullptr;
}

static std::vector<uint8_t> tga (const Media::Frame& f) {
    std::vector<uint8_t> out (18 + (size_t) f.width * (size_t) f.height * 4);
    out[2] = 2;                                   // uncompressed true colour
    out[12] = (uint8_t) (f.width & 0xff); out[13] = (uint8_t) (f.width >> 8);
    out[14] = (uint8_t) (f.height & 0xff); out[15] = (uint8_t) (f.height >> 8);
    out[16] = 32;
    out[17] = 0x28;                               // 8 bits of alpha, top row first
    auto* d = out.data() + 18;
    const auto* s = f.rgba.data();
    for (size_t i = 0, n = (size_t) f.width * (size_t) f.height; i < n; ++i, d += 4, s += 4) {
        d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255;
    }
    return out;
}

void Filmstrip::build (Path video, double duration, std::string key) {
    auto out = std::make_shared<std::vector<Picture>>();
    Media::VideoReader reader (video);   // one reader for this thread
    if (reader.ok()) {
        if (duration <= 0) duration = reader.info().duration;
        for (int i = 0; i < count; ++i) {
            double t = ((double) i + 0.5) / count * duration;
            auto frame = reader.frameAt (t, 240, 120);
            if (frame.empty()) continue;
            out->push_back ({ tga (frame), frame.width, frame.height });
        }
    }
    {
        std::lock_guard<std::mutex> g (lock);
        ready[key] = out;
        working.erase (key);
        // Kept per video: switching back to a cut shows its filmstrip at once. Six at most.
        order.erase (std::remove (order.begin(), order.end(), key), order.end());
        order.push_back (key);
        while (order.size() > 6) { ready.erase (order.front()); order.erase (order.begin()); }
    }
    notify();
}

} // namespace mt::tl
