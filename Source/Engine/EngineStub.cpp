// A silent engine that keeps time, so the interface runs before the real engine exists.
// Delete this file once MixEngine.cpp defines makeEngine().
#include "EngineAPI.h"

namespace mt {

namespace {
class SilentEngine : public Engine {
public:
    void update (const Project&, const juce::File&, bool) override {}
    void play (double from) override { startTime = from; startMs = juce::Time::getMillisecondCounterHiRes(); playing = true; }
    void stop() override { startTime = time(); playing = false; }
    bool isPlaying() const override { return playing; }
    double time() const override { return playing ? startTime + (juce::Time::getMillisecondCounterHiRes() - startMs) / 1000.0 : startTime; }
    void seek (double t) override { startTime = t; startMs = juce::Time::getMillisecondCounterHiRes(); }
    void setMonitor (MonitorMode) override {}
    Meter trackMeter (const Uuid&) override { return {}; }
    Meter masterMeter() override { return {}; }
    void audition (const juce::File&, double) override {}
private:
    bool playing = false;
    double startTime = 0, startMs = 0;
};
}

std::unique_ptr<Engine> makeEngine() { return std::make_unique<SilentEngine>(); }

} // namespace mt
