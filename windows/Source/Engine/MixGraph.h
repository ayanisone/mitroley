// The real-time graph: a port of MixGraph.swift without AVAudioEngine.
//
//   track clips → fader → filters → plug-ins ─┬→ dry (stereo bed, pan) ──→ bus (a group with plug-ins) or master
//                                             ├→ dry (mono object) → binaural head ─────────────────→ master
//                                             └→ send per space → echo → reverb or IR → tone ────────→ master
//
// With fxBeforeFader the fader moves from before the filters to the three outputs. The same code runs live
// (LiveEngine, on miniaudio's thread) and offline (Exporter), so exports match playback. Building allocates;
// everything the audio thread touches afterwards is preallocated, and settings cross over through atomics or
// try-locked swaps, so the audio thread never waits.
#pragma once

#include "EngineAPI.h"
#include "Plugins.h"
#include "Reverb.h"
#include "Binaural.h"
#include "DSP/AudioCache.h"
#include "DSP/Convolver.h"
#include "DSP/Filters.h"
#include <atomic>
#include <functional>
#include <mutex>

namespace mt {

/// Which part of the mix a render pass should contain (used to print stems for immersive export).
struct Stem {
    enum class Kind { full, bedDry, reverb, object } kind = Kind::full;
    Uuid object;
    static Stem full() { return {}; }
    static Stem bedDry() { return { Kind::bedDry, {} }; }
    static Stem reverb() { return { Kind::reverb, {} }; }
    static Stem objectOf (const Uuid& id) { return { Kind::object, id }; }
};

/// Maps a take to a file on disk.
using Resolver = std::function<Path (const Take&)>;
/// Takes relative to a session folder, absolute paths as they are (Store.url(for:in:)).
Resolver resolverFor (const Path& folder);

/// A value written on one thread and picked up by the audio thread at its next block, without blocking it.
template <typename T> struct Pending {
    SpinLock lock;
    T value {};
    std::atomic<bool> dirty { false };
    void set (const T& v) { std::lock_guard<SpinLock> g (lock); value = v; dirty = true; }
    bool take (T& out) {
        if (! dirty.load()) return false;
        std::unique_lock<SpinLock> g (lock, std::try_to_lock);
        if (! g.owns_lock()) return false;
        out = value;
        dirty = false;
        return true;
    }
};

struct PreparedClip {
    int64_t start, length, offset, sourceLength;
    bool loop;
    float gain, rate;
    int64_t fadeIn, fadeOut;
    FadeShape fadeInShape, fadeOutShape;
    const float* left;
    const float* right;
};

/// Mixes one track's clips sample-accurately inside the render callback.
class TrackRenderer {
public:
    void set (std::vector<PreparedClip>, std::vector<StereoPtr> keep);
    void snapGain() { gain = targetGain.load(); }
    void render (int64_t pos, int frames, float* l, float* r);

    std::atomic<float> targetGain { 1 }, postGain { 1 }, peak { 0 };

private:
    struct Set { std::vector<PreparedClip> clips; std::vector<StereoPtr> keep; };
    SpinLock lock;
    std::unique_ptr<Set> current;
    float gain = 1;
};

class MixGraph {
public:
    static constexpr int block = Plugins::maxBlock;

    explicit MixGraph (bool offline);
    ~MixGraph();

    static std::string signature (const Project&);
    static std::string busSignature (const Project&);

    /// Builds nodes for the project's tracks, spaces and buses. Call before the graph is handed to the audio thread.
    void build (const Project&);
    const std::string& builtFor() const { return built; }

    void configureSpaces (const Project&);
    void configurePlugins (const Project&);
    /// Hands every track its clips and every IR space its response. Any thread but the audio thread.
    void loadClips (const Project&, const Resolver&);
    /// Pushes the mix for time `t` into the nodes. ~60 times a second live, once per block offline.
    void apply (const Project&, double t, MonitorMode, const Stem& = {}, bool snap = false);

    void seek (double time, bool playing);
    double time() const { return (double) frame.load() / kRate; }
    bool isPlaying() const { return playing.load(); }
    /// The clock and transport of another graph, so a rebuilt graph carries on where the old one was.
    void takeClock (const MixGraph& other);

    /// Renders the next `frames` samples of the master into `l` and `r` (overwritten). Audio thread, or offline.
    void process (float* l, float* r, int frames);

    /// Peak per track since the last call (linear), after its fader.
    float takePeak (const Uuid& track);
    int trackCount() const { return (int) tracks.size(); }
    /// The units of a track or bus, for capturing their states (Store.capturePluginStates). Not the audio thread's.
    std::vector<const Unit*> units (const Uuid& owner) const;
    /// Every track and bus by id with its units, in order.
    std::vector<std::pair<Uuid, std::vector<const Unit*>>> allUnits() const;

private:
    struct TrackNodes;
    struct SpaceNodes;
    struct BusNodes;
    void processBlock (float* l, float* r, int frames);

    const bool offline;
    std::string built;
    std::vector<std::unique_ptr<TrackNodes>> tracks;
    std::vector<std::unique_ptr<SpaceNodes>> spaces;
    std::vector<std::unique_ptr<BusNodes>> buses;
    std::vector<float> monoBuf;

    std::atomic<bool> playing { false };
    std::atomic<int64_t> frame { 0 }, seekFrame { 0 };
    std::atomic<int> generation { 0 };
    int seenGeneration = -1;
    int64_t position = 0;
};

} // namespace mt
