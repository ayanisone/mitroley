// What the timeline draws from files, made on background threads so the interface never waits:
// waveform peaks (AudioCache.swift's peaks) and the filmstrip's pictures (Store.swift loadFilmstrip,
// VideoAnalysis.filmstrip). The interface thread only reads what is ready and is told when more is.
#pragma once

#include "Base/Base.h"
#include "DSP/AudioCache.h"
#include <array>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace mt::tl {

/// Tells whoever is listening, on the interface thread, that something new is ready.
class Notifier {
public:
    int listen (std::function<void()>);
    void unlisten (int token);
protected:
    /// Safe from any thread: the listeners are called later on the interface thread.
    void notify();
private:
    std::shared_ptr<std::map<int, std::function<void()>>> listeners = std::make_shared<std::map<int, std::function<void()>>>();
    int next = 1;
};

/// A few threads working through a queue of jobs.
class Workers {
public:
    explicit Workers (int threads);
    ~Workers();
    void add (std::function<void()> job);
private:
    std::vector<std::thread> threads;
    std::deque<std::function<void()>> jobs;
    std::mutex lock;
    std::condition_variable wake;
    bool stopping = false;
};

/// What a waveform is drawn from (AudioCache.swift's buffer, extremes and bands), per file and detail: the decoded
/// sound itself, for drawing single samples when zoomed far in; the lowest and highest the mono sum reaches in every
/// step, signs kept, for drawing zoomed out; and how much of each step is low, middle and high, for colouring it.
struct Wave {
    StereoPtr buffer;
    double rate = 800;                         // steps a second
    std::vector<float> lo, hi;                 // one of each per step
    std::vector<std::array<float, 3>> bands;   // low (under ~200 Hz), middle, high (over ~2.5 kHz), per step
};

class PeakCache : public Notifier {
public:
    /// The steps a second a waveform is measured at, as chosen in Settings (waveDetail: 200 to 3200, else 800).
    static double detail (double setting) {
        for (double v : { 200.0, 400.0, 800.0, 1600.0, 3200.0 }) if (setting == v) return v;
        return 800;
    }
    static PeakCache& shared();

    using Waves = std::shared_ptr<const Wave>;
    /// A file's waveform at a detail, or null while it is being made (listeners hear when it is ready).
    /// One with no steps means the file could not be read.
    Waves wave (const Path&, double rate);
    void forget (const Path&);

private:
    PeakCache() = default;
    void build (Path, double rate, std::string key);
    std::mutex lock;
    std::map<std::string, Waves> ready;
    std::set<std::string> working;
    Workers workers { 2 };   // last: its threads stop before the maps go
};

/// Twenty-eight pictures across a video, small enough for the filmstrip, kept for the last few videos.
class Filmstrip : public Notifier {
public:
    static constexpr int count = 28;
    static Filmstrip& shared();

    struct Picture {
        std::vector<uint8_t> file;   // an uncompressed TGA, which the drawing layer reads as it reads a PNG
        int width = 0, height = 0;
    };
    using Pictures = std::shared_ptr<const std::vector<Picture>>;
    /// The pictures of a video, or null while they are being made (listeners hear when they are ready).
    Pictures pictures (const Path& video, double duration);

private:
    Filmstrip() = default;
    void build (Path, double duration, std::string key);
    std::mutex lock;
    std::map<std::string, Pictures> ready;
    std::vector<std::string> order;
    std::set<std::string> working;
    Workers workers { 1 };
};

} // namespace mt::tl
