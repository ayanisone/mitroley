// What the timeline draws from files, made on background threads so the interface never waits:
// waveform peaks (AudioCache.swift's peaks) and the filmstrip's pictures (Store.swift loadFilmstrip,
// VideoAnalysis.filmstrip). The interface thread only reads what is ready and is told when more is.
#pragma once

#include "Base/Base.h"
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

/// The absolute peak of the mono sum every 1/200 s, per file.
class PeakCache : public Notifier {
public:
    static constexpr double peaksPerSecond = 200;
    static PeakCache& shared();

    using Peaks = std::shared_ptr<const std::vector<float>>;
    /// The peaks of a file, or null while they are being made (listeners hear when they are ready).
    /// An empty list means the file could not be read.
    Peaks peaks (const Path&);
    void forget (const Path&);

private:
    PeakCache() = default;
    void build (Path);
    std::mutex lock;
    std::map<std::string, Peaks> ready;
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
