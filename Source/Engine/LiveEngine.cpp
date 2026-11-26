// Live playback: a port of Player.swift's engine side. Owns the audio device (miniaudio, WASAPI shared mode,
// 48 kHz stereo float), the graph, the master bus and the 60 Hz tick that pushes automation into the graph.
// The graph is the same one the exports render with (MixGraph).
//
// Heat: after twenty idle seconds the device is stopped and the tick thread goes to sleep until something plays,
// seeks, changes or auditions, so an open but idle app costs next to nothing.
#include "EngineAPI.h"
#include "MixGraph.h"
#include "DSP/BusDynamics.h"
#include <condition_variable>
#include <mutex>
#include <thread>

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#include "miniaudio.h"

namespace mt {

namespace {

class LiveEngine : public Engine {
public:
    LiveEngine() {
        graph = std::make_unique<MixGraph> (false);
        graph->build (project);
        renderL.assign ((size_t) MixGraph::block, 0.0f);
        renderR.assign ((size_t) MixGraph::block, 0.0f);
        ticker = std::thread ([this] { tickLoop(); });
    }

    ~LiveEngine() override {
        {
            std::lock_guard<std::mutex> g (mutex);
            quitting = true;
        }
        wake.notify_all();
        if (ticker.joinable()) ticker.join();
        closeDevice();
        for (auto& t : filmLoaders) if (t.joinable()) t.join();
    }

    // MARK: Engine

    void update (const Project& p, const Path& folder, bool audio) override {
        std::unique_lock<std::mutex> g (mutex);
        const bool newFolder = folder != sessionFolder;
        project = p;
        sessionFolder = folder;
        resolve = resolverFor (folder);
        if (MixGraph::signature (p) != graph->builtFor()) {
            // Tracks, spaces, plug-ins or buses came or went: build a new graph beside the old one and swap it in.
            auto next = std::make_unique<MixGraph> (false);
            next->build (p);
            next->configureSpaces (p);
            next->configurePlugins (p);
            next->loadClips (p, resolve);
            next->apply (p, graph->time(), monitor, Stem::full(), true);
            next->takeClock (*graph);
            {
                std::lock_guard<SpinLock> s (graphLock);
                std::swap (graph, next);
            }
            next.reset();   // the old graph, freed here
        } else {
            graph->configureSpaces (p);
            graph->configurePlugins (p);
            if (audio || newFolder) graph->loadClips (p, resolve);
        }
        auto d = p.bus();
        d.raw = Json();
        busSettings.set (d);
        updateFilm();
        startDevice();
        applyNow();
        g.unlock();
        wake.notify_all();
    }

    void play (double from) override {
        {
            std::lock_guard<std::mutex> g (mutex);
            double t = std::max (0.0, from);
            if (t >= project.extent() - 0.02) t = 0;
            startDevice();
            graph->apply (project, t, monitor, Stem::full(), true);
            graph->seek (t, true);
        }
        wake.notify_all();
    }

    void stop() override {
        std::lock_guard<std::mutex> g (mutex);
        if (! graph->isPlaying()) return;
        const double t = std::min (project.extent(), graph->time());
        graph->seek (t, false);
    }

    bool isPlaying() const override {
        std::lock_guard<std::mutex> g (mutex);
        return graph->isPlaying();
    }

    double time() const override {
        std::lock_guard<std::mutex> g (mutex);
        return graph->time();
    }

    void seek (double t) override {
        {
            std::lock_guard<std::mutex> g (mutex);
            t = std::clamp (t, 0.0, project.reach());
            graph->seek (t, graph->isPlaying());
            idle = 0;
            applyNow();
        }
        wake.notify_all();
    }

    void setMonitor (MonitorMode m) override {
        {
            std::lock_guard<std::mutex> g (mutex);
            monitor = m;
            applyNow();
        }
        wake.notify_all();
    }

    Meter trackMeter (const Uuid& id) override {
        std::lock_guard<std::mutex> g (mutex);
        const float pk = graph->takePeak (id);
        return { pk, pk };
    }

    Meter masterMeter() override { return { masterL.exchange (0), masterR.exchange (0) }; }

    void audition (const Path& file, double from) override {
        StereoPtr buf;
        std::error_code ec;
        if (! file.empty() && std::filesystem::exists (file, ec)) buf = AudioCache::shared().buffer (file);
        {
            std::lock_guard<SpinLock> s (auditionLock);
            std::swap (auditionBuf, buf);
            auditionPos = auditionBuf ? (int64_t) (std::max (0.0, from) * kRate) : -1;
        }
        buf.reset();
        if (auditionBuf) {
            std::lock_guard<std::mutex> g (mutex);
            startDevice();
        }
        wake.notify_all();
    }

private:
    // MARK: Device

    /// Opens the device if needed and starts it. Holds `mutex`.
    void startDevice() {
        idle = 0;
        if (! deviceReady) {
            ma_device_config config = ma_device_config_init (ma_device_type_playback);
            config.playback.format = ma_format_f32;
            config.playback.channels = 2;
            config.sampleRate = (ma_uint32) kRate;
            config.periodSizeInMilliseconds = 10;
            config.dataCallback = [] (ma_device* d, void* out, const void*, ma_uint32 frames) {
                static_cast<LiveEngine*> (d->pUserData)->render (static_cast<float*> (out), (int) frames);
            };
            config.pUserData = this;
            config.wasapi.noAutoConvertSRC = MA_FALSE;   // shared mode: let Windows convert if the device runs at another rate
            // No output device (or it is busy): nothing plays, and the next play or change tries again.
            if (ma_device_init (nullptr, &config, &device) != MA_SUCCESS) return;
            deviceReady = true;
        }
        if (! deviceRunning) {
            if (ma_device_start (&device) == MA_SUCCESS) deviceRunning = true;
        }
    }

    /// Stops the device (it stays open, ready to start again at once). Holds `mutex`.
    void pauseDevice() {
        if (deviceReady && deviceRunning) {
            ma_device_stop (&device);
            deviceRunning = false;
        }
    }

    void closeDevice() {
        if (deviceReady) {
            ma_device_uninit (&device);
            deviceReady = false;
            deviceRunning = false;
        }
    }

    /// miniaudio's thread: interleaved stereo float at 48 kHz.
    void render (float* out, int frames) {
        int done = 0;
        while (done < frames) {
            const int n = std::min (MixGraph::block, frames - done);
            renderBlock (renderL.data(), renderR.data(), n);
            float* o = out + (size_t) done * 2;
            for (int i = 0; i < n; ++i) { o[2 * i] = renderL[(size_t) i]; o[2 * i + 1] = renderR[(size_t) i]; }
            done += n;
        }
    }

    /// One block of 48 kHz output: the mix, the master bus, the meters, then the film's own sound and any audition.
    void renderBlock (float* l, float* r, int n) {
        NoDenormals noDenormals;
        bool playingNow = false;
        int64_t end = 0;
        {
            std::unique_lock<SpinLock> g (graphLock, std::try_to_lock);
            if (g.owns_lock()) {
                graph->process (l, r, n);
                playingNow = graph->isPlaying();
                end = (int64_t) std::llround (graph->time() * kRate);
            } else {
                std::fill (l, l + n, 0.0f); std::fill (r, r + n, 0.0f);
            }
        }
        BusDynamics d;
        if (busSettings.take (d)) bus.set (d);
        float* ch[2] { l, r };
        bus.process (ch, n);
        float pl = 0, pr = 0;
        for (int i = 0; i < n; ++i) { pl = std::max (pl, std::abs (l[i])); pr = std::max (pr, std::abs (r[i])); }
        if (pl > masterL.load (std::memory_order_relaxed)) masterL.store (pl, std::memory_order_relaxed);
        if (pr > masterR.load (std::memory_order_relaxed)) masterR.store (pr, std::memory_order_relaxed);

        // The film's own sound, as the Mac's video player plays it: beside the mix, not through the master bus.
        {
            std::unique_lock<SpinLock> g (filmLock, std::try_to_lock);
            const float gain = filmGain.load (std::memory_order_relaxed);
            if (g.owns_lock() && film && gain > 0.001f && playingNow) {
                // The graph has already moved on by this block. The master bus delays the mix by its look-ahead.
                const int64_t start = end - n - BusProcessor::latency;
                for (int i = 0; i < n; ++i) {
                    const int64_t s = start + i;
                    if (s < 0 || s >= film->frames()) continue;
                    l[i] += film->l[(size_t) s] * gain;
                    r[i] += film->r[(size_t) s] * gain;
                }
            }
        }
        {
            std::unique_lock<SpinLock> g (auditionLock, std::try_to_lock);
            if (g.owns_lock() && auditionBuf && auditionPos >= 0) {
                const int64_t total = auditionBuf->frames();
                int64_t at = auditionPos.load();
                for (int i = 0; i < n && at < total; ++i, ++at) {
                    l[i] += auditionBuf->l[(size_t) at];
                    r[i] += auditionBuf->r[(size_t) at];
                }
                auditionPos = at >= total ? -1 : at;
            }
        }
    }

    // MARK: Tick

    /// 60 times a second while the device runs; asleep once it has been put to rest.
    void tickLoop() {
        std::unique_lock<std::mutex> g (mutex);
        while (! quitting) {
            if (! deviceRunning) {
                wake.wait (g, [this] { return quitting || deviceRunning; });
                continue;
            }
            wake.wait_for (g, std::chrono::microseconds (16667));
            if (quitting) break;
            tick();
        }
    }

    /// Holds `mutex`.
    void tick() {
        const bool active = graph->isPlaying() || auditionPos.load() >= 0;
        if (active) {
            idle = 0;
        } else if (++idle >= 60 * 20) {
            // Twenty seconds of quiet: the device is put to rest, so an idle app keeps the computer cool. It starts
            // again the instant anything plays or changes.
            pauseDevice();
            idle = 0;
            return;
        }
        if (graph->isPlaying() && graph->time() >= project.extent()) {
            graph->seek (project.extent(), false);
        }
        if (auditionPos.load() < 0 && auditionBuf) {
            StereoPtr old;
            { std::lock_guard<SpinLock> s (auditionLock); std::swap (old, auditionBuf); }
        }
        applyNow();
    }

    void applyNow() { graph->apply (project, graph->time(), monitor); }

    // MARK: Film

    /// Holds `mutex`.
    void updateFilm() {
        filmGain = project.video ? (float) project.videoVolume : 0.0f;
        Path path;
        if (project.video && ! project.video->path.empty()) {
            auto& v = project.video->path;
            path = isAbsolute (v) ? pathFrom (v) : sessionFolder / pathFrom (v);
        }
        if (path == filmPath) return;
        filmPath = path;
        const int generation = ++filmGeneration;
        {
            StereoPtr old;
            { std::lock_guard<SpinLock> s (filmLock); std::swap (old, film); }
        }
        if (path.empty()) return;
        // Decoding a film's sound takes a moment: off the interface's thread.
        filmLoaders.emplace_back ([this, path, generation] {
            auto buf = AudioCache::shared().buffer (path);
            if (generation != filmGeneration.load()) return;
            std::lock_guard<SpinLock> s (filmLock);
            if (generation == filmGeneration.load()) film = buf;
        });
    }

    // MARK: State

    mutable std::mutex mutex;           // the project, the graph pointer and the device, between the interface and the tick
    std::condition_variable wake;
    std::thread ticker;
    bool quitting = false;

    ma_device device {};
    bool deviceReady = false, deviceRunning = false;
    std::vector<float> renderL, renderR;

    std::unique_ptr<MixGraph> graph;
    SpinLock graphLock;                 // the audio thread only try-locks it
    BusProcessor bus { 2 };
    Pending<BusDynamics> busSettings;

    Project project;
    Path sessionFolder;
    Resolver resolve = resolverFor ({});
    MonitorMode monitor = MonitorMode::stereo;
    int idle = 0;
    std::atomic<float> masterL { 0 }, masterR { 0 };

    SpinLock filmLock;
    StereoPtr film;
    std::atomic<float> filmGain { 0 };
    Path filmPath;
    std::atomic<int> filmGeneration { 0 };
    std::vector<std::thread> filmLoaders;

    SpinLock auditionLock;
    StereoPtr auditionBuf;
    std::atomic<int64_t> auditionPos { -1 };
};

} // namespace

std::unique_ptr<Engine> makeEngine() { return std::make_unique<LiveEngine>(); }

} // namespace mt
