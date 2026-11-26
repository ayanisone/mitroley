// A silent engine that keeps time, so the interface runs before the real engine is in.
// Delete this file once the engine defines makeEngine().
#include "EngineAPI.h"

namespace mt {

namespace {
class SilentEngine : public Engine {
public:
    void update (const Project&, const Path&, bool) override {}
    void play (double from) override { startTime = from; startClock = nowSeconds(); playing = true; }
    void stop() override { startTime = time(); playing = false; }
    bool isPlaying() const override { return playing; }
    double time() const override { return playing ? startTime + (nowSeconds() - startClock) : startTime; }
    void seek (double t) override { startTime = t; startClock = nowSeconds(); }
    void setMonitor (MonitorMode) override {}
    Meter trackMeter (const Uuid&) override { return {}; }
    Meter masterMeter() override { return {}; }
    void audition (const Path&, double) override {}
private:
    bool playing = false;
    double startTime = 0, startClock = 0;
};
}

std::unique_ptr<Engine> makeEngine() { return std::make_unique<SilentEngine>(); }

} // namespace mt
