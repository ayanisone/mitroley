// What the interface needs from the audio engine. The engine (MixEngine, a port of MixGraph.swift and Player.swift)
// implements this; the interface never touches audio objects directly.
#pragma once

#include <JuceHeader.h>
#include "Model/Model.h"

namespace mt {

enum class MonitorMode { stereo, spatial };

struct Meter { float peakL = 0, peakR = 0; };   // linear peak since the last read

class Engine {
public:
    virtual ~Engine() = default;
    /// The project changed: rebuild nodes if its shape changed, reload clips if `audio`, push mix settings either way.
    virtual void update (const Project&, const juce::File& folder, bool audio) = 0;
    virtual void play (double from) = 0;
    virtual void stop() = 0;
    virtual bool isPlaying() const = 0;
    virtual double time() const = 0;
    virtual void seek (double t) = 0;
    virtual void setMonitor (MonitorMode) = 0;
    /// Peak per track since the last call, by track id; and the master.
    virtual Meter trackMeter (const Uuid& track) = 0;
    virtual Meter masterMeter() = 0;
    /// Plays one file on its own (library preview, take audition). Empty file stops it.
    virtual void audition (const juce::File& file, double from = 0) = 0;
};

/// The real engine, or a silent one until it exists.
std::unique_ptr<Engine> makeEngine();

} // namespace mt
