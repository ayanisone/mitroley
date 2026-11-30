// What the interface needs from the audio engine. The engine (a port of MixGraph.swift and Player.swift)
// implements this; the interface never touches audio objects directly.
#pragma once

#include "Model/Model.h"
#include <functional>
#include <map>
#include <optional>

namespace mt {

enum class MonitorMode { stereo, spatial };

struct Meter { float peakL = 0, peakR = 0; };   // linear peak since the last read

class Engine {
public:
    virtual ~Engine() = default;
    /// The project changed: rebuild nodes if its shape changed, reload clips if `audio`, push mix settings either way.
    virtual void update (const Project&, const Path& folder, bool audio) = 0;
    virtual void play (double from) = 0;
    virtual void stop() = 0;
    virtual bool isPlaying() const = 0;
    virtual double time() const = 0;
    virtual void seek (double t) = 0;
    virtual void setMonitor (MonitorMode) = 0;
    /// Peak per track since the last call, by track id; and the master.
    virtual Meter trackMeter (const Uuid& track) = 0;
    virtual Meter masterMeter() = 0;
    /// Plays one file on its own (library preview, take audition). An empty path stops it.
    virtual void audition (const Path& file, double from = 0) = 0;

    /// What the master bus measures while playing (Player.swift's LoudnessMeter): LUFS and dBTP since the last reset,
    /// and the gain the compressor and limiter take off now, in dB (0 or less).
    struct Loudness { std::optional<double> momentary, shortTerm, integrated, truePeak; double compressor = 0, limiter = 0; };
    virtual Loudness loudness() = 0;
    virtual void resetLoudness() = 0;
    /// Player.loop: playback wraps at the project's loop range (Project::loopRange), or at the end when there is none.
    virtual void setLoop (bool) = 0;
    /// Player.filmOnly: only the film's own sound is heard, at full level; the mix made here is silent.
    virtual void setFilmOnly (bool) = 0;
    /// Player.returnOnStop: when playback is stopped, the playhead goes back to where it started from.
    virtual void setReturnOnStop (bool) {}
    /// The current settings of every loaded plug-in, base64, by slot id (Plugins::state), for saving in the project.
    virtual std::map<Uuid, std::string> pluginStates() = 0;
    /// Puts a loaded plug-in's own editor into the native window `parent` and sets its size (PluginWindows.open).
    /// False when the slot is not loaded or has no editor. When the graph is rebuilt the editor moves to the new
    /// unit in the same window; if the slot is gone, `editorLost` is called with it.
    virtual bool openPluginEditor (const Uuid& /*slot*/, void* /*parent*/, int& /*w*/, int& /*h*/) { return false; }
    virtual void closePluginEditor (const Uuid& /*slot*/) {}
    std::function<void (const Uuid&)> editorLost;
    /// Puts the device to rest now, as twenty idle seconds would (the self-test's idle-engine check).
    virtual void rest() {}
    /// How much of the audio callback's time the last callbacks took, 0 to 1 (and more when late), smoothed; -1 when
    /// the device is not running. Read by the resource monitor (Vitals.swift).
    virtual double load() const { return -1; }
};

/// The real engine, or a silent one until it exists.
std::unique_ptr<Engine> makeEngine();

} // namespace mt
