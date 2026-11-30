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

PeakCache::Waves PeakCache::wave (const Path& f, double rate) {
    auto key = utf8 (f) + "@" + std::to_string ((int) rate);
    std::lock_guard<std::mutex> g (lock);
    if (auto it = ready.find (key); it != ready.end()) return it->second;
    if (working.insert (key).second) workers.add ([this, f, rate, key] { build (f, rate, key); });
    return nullptr;
}

void PeakCache::forget (const Path& f) {
    std::lock_guard<std::mutex> g (lock);
    auto prefix = utf8 (f) + "@";
    for (auto it = ready.begin(); it != ready.end();) it = it->first.rfind (prefix, 0) == 0 ? ready.erase (it) : std::next (it);
}

void PeakCache::build (Path f, double rate, std::string key) {
    auto out = std::make_shared<Wave>();
    out->rate = rate;
    if (auto b = AudioCache::shared().buffer (f); b && b->frames() > 0) {
        out->buffer = b;
        const size_t n = (size_t) b->frames(), step = std::max<size_t> (4, (size_t) (AudioCache::sampleRate / rate));
        const size_t count = std::max<size_t> (1, n / step);
        out->lo.assign (count, 0); out->hi.assign (count, 0); out->bands.assign (count, { 0, 0, 0 });
        // Two gentle filters split the sound into lows, middle and highs (AudioCache.bands).
        const float a1 = (float) (1 - std::exp (-2 * 3.14159265358979 * 200 / AudioCache::sampleRate));
        const float a2 = (float) (1 - std::exp (-2 * 3.14159265358979 * 2500 / AudioCache::sampleRate));
        float lp1 = 0, lp2 = 0;
        for (size_t i = 0; i < count; ++i) {
            float lo = std::numeric_limits<float>::max(), hi = -lo;
            std::array<float, 3> m { 0, 0, 0 };
            const size_t base = i * step;
            for (size_t j = 0; j < step && base + j < n; ++j) {
                float x = (b->l[base + j] + b->r[base + j]) * 0.5f;
                lo = std::min (lo, x); hi = std::max (hi, x);
                lp1 += a1 * (x - lp1);
                lp2 += a2 * (x - lp2);
                m[0] = std::max (m[0], std::abs (lp1)); m[1] = std::max (m[1], std::abs (lp2 - lp1)); m[2] = std::max (m[2], std::abs (x - lp2));
            }
            if (lo > hi) lo = hi = 0;
            out->lo[i] = lo; out->hi[i] = hi; out->bands[i] = m;
        }
    }
    {
        std::lock_guard<std::mutex> g (lock);
        ready[key] = out;
        working.erase (key);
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
