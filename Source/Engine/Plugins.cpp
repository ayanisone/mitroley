#include "Plugins.h"
#include "Reverb.h"
#include "Vst3Host.h"
#include "DSP/Filters.h"

namespace mt {

// MARK: - Parameter tables (Apple's numbers, ranges and defaults)

namespace {
using P = Plugins::Param;
const std::map<uint32_t, std::vector<P>>& tables() {
    static const std::map<uint32_t, std::vector<P>> t {
        { fourCC ("hpas"), { { 0, "Cutoff Frequency", 10, 24000, 6900 }, { 1, "Resonance", -20, 40, 0 } } },
        { fourCC ("lpas"), { { 0, "Cutoff Frequency", 10, 24000, 6900 }, { 1, "Resonance", -20, 40, 0 } } },
        { fourCC ("pmeq"), { { 0, "Center Freq", 20, 24000, 2000 }, { 1, "Q", 0.1f, 20, 1 }, { 2, "Gain", -20, 20, 0 } } },
        { fourCC ("lshf"), { { 0, "Cutoff Frequency", 10, 200, 80 }, { 1, "Gain", -40, 40, 0 } } },
        { fourCC ("dist"), { { 0, "Delay", 0.1f, 500, 0.1f }, { 1, "Decay", 0.1f, 50, 1 }, { 2, "Delay Mix", 0, 100, 50 },
                             { 3, "Decimation", 0, 100, 50 }, { 4, "Rounding", 0, 100, 0 }, { 5, "Decimation Mix", 0, 100, 50 },
                             { 6, "Linear Term", 0, 1, 1 }, { 7, "Squared Term", 0, 20, 0 }, { 8, "Cubic Term", 0, 20, 0 },
                             { 9, "Polynomial Mix", 0, 100, 50 }, { 10, "Ring Mod Freq1", 0.5f, 8000, 100 },
                             { 11, "Ring Mod Freq2", 0.5f, 8000, 100 }, { 12, "Ring Mod Balance", 0, 100, 50 },
                             { 13, "Ring Mod Mix", 0, 100, 0 }, { 14, "Soft Clip Gain", -80, 20, -6 }, { 15, "Final Mix", 0, 100, 50 } } },
        { fourCC ("dely"), { { 0, "Dry/Wet Mix", 0, 100, 50 }, { 1, "Delay Time", 0, 2, 1 }, { 2, "Feedback", -100, 100, 50 },
                             { 3, "Lowpass Cutoff", 10, 24000, 15000 } } },
        { fourCC ("rvb2"), { { 0, "Dry/Wet Mix", 0, 100, 100 }, { 1, "Gain", -20, 20, 0 }, { 2, "Min Delay Time", 0.0001f, 1, 0.008f },
                             { 3, "Max Delay Time", 0.0001f, 1, 0.05f }, { 4, "Decay Time At 0 Hz", 0.001f, 20, 1 },
                             { 5, "Decay Time At Nyquist", 0.001f, 20, 0.5f }, { 6, "Randomize Reflections", 1, 1000, 1 } } },
        { fourCC ("nutp"), { { 0, "Playback Rate", 1.0f / 32, 32, 1 }, { 1, "Pitch", -2400, 2400, 0 }, { 4, "Overlap", 3, 32, 8 },
                             { 6, "Enable Peak Locking", 0, 1, 1 }, { 7, "Enable Spectral Coherence", 0, 1, 0 } } },
        { fourCC ("dcmp"), { { 0, "Threshold", -40, 20, -20 }, { 1, "Head Room", 0.1f, 40, 5 }, { 2, "Expansion Ratio", 1, 50, 2 },
                             { 3, "Expansion Threshold", -120, 0, -100 }, { 4, "Attack Time", 0.0001f, 0.2f, 0.001f },
                             { 5, "Release Time", 0.01f, 3, 0.05f }, { 6, "Master Gain", -40, 40, 0 } } },
        { fourCC ("lmtr"), { { 0, "Attack Time", 0.001f, 0.03f, 0.012f }, { 1, "Decay Time", 0.001f, 0.06f, 0.024f },
                             { 2, "Pre-Gain", -40, 40, 0 } } },
    };
    return t;
}

constexpr int maxParams = 16;

// MARK: - Built-in units

class BuiltIn : public Unit {
public:
    explicit BuiltIn (uint32_t code) {
        type = kTypeEffect;
        subtype = code;
        manufacturer = kMakerApple;
        spec = Plugins::params (code);
        for (auto& v : cur) v = 0;
        if (spec) for (auto& p : *spec) if (p.address < maxParams) { cur[p.address] = p.fallback; target[p.address].store (p.fallback); }
    }
    void configure (const PluginSlot& s) override {
        for (auto& [a, v] : Plugins::values (s)) if (a >= 0 && a < maxParams) target[a].store (v);
        version.fetch_add (1);
        bypass = s.bypass;
    }
    std::string state() const override {
        std::map<int, float> v;
        if (spec) for (auto& p : *spec) if (p.address < maxParams) v[p.address] = target[p.address].load();
        return Plugins::state (subtype, v);
    }
    void process (float* const* ch, int frames) final {
        int v = version.load();
        if (v != seen) {
            seen = v;
            for (int i = 0; i < maxParams; ++i) cur[i] = target[i].load();
            update();
        }
        run (ch, frames);
    }

protected:
    virtual void update() = 0;
    virtual void run (float* const* ch, int frames) = 0;
    float cur[maxParams];

private:
    const std::vector<Plugins::Param>* spec = nullptr;
    std::atomic<float> target[maxParams] {};
    std::atomic<int> version { 0 };
    int seen = -1;
};

/// AUHipass / AULowpass: two-pole resonant filter. Resonance is the peak at the cutoff in dB over a Butterworth.
class PassFilter : public BuiltIn {
public:
    PassFilter (uint32_t code, bool high) : BuiltIn (code), high (high) {}
    void reset() override { f.reset(); }
private:
    void update() override {
        double q = 0.70710678 * std::pow (10.0, cur[1] / 20);
        f.c = high ? BiquadCoefs::highpass (cur[0], q) : BiquadCoefs::lowpass (cur[0], q);
    }
    void run (float* const* ch, int frames) override { f.process (ch, 2, frames); f.tidy(); }
    bool high;
    StereoBiquad f;
};

/// AUParametricEQ: one peaking band.
class ParametricEQ : public BuiltIn {
public:
    ParametricEQ() : BuiltIn (fourCC ("pmeq")) {}
    void reset() override { f.reset(); }
private:
    void update() override { f.c = BiquadCoefs::peak (cur[0], cur[1], cur[2]); }
    void run (float* const* ch, int frames) override { if (std::abs (cur[2]) > 0.001f) { f.process (ch, 2, frames); f.tidy(); } }
    StereoBiquad f;
};

/// AULowShelfFilter.
class LowShelf : public BuiltIn {
public:
    LowShelf() : BuiltIn (fourCC ("lshf")) {}
    void reset() override { f.reset(); }
private:
    void update() override { f.c = BiquadCoefs::lowShelf (cur[0], cur[1]); }
    void run (float* const* ch, int frames) override { f.process (ch, 2, frames); f.tidy(); }
    StereoBiquad f;
};

/// AUDistortion: delay, decimator, ring modulator, polynomial shaper and soft clip, in the order its parameters
/// run, each with its own mix, then the final mix against the dry signal.
class Distortion : public BuiltIn {
public:
    Distortion() : BuiltIn (fourCC ("dist")) {
        for (auto& b : comb) b.assign ((size_t) (0.51 * kRate) + 4, 0.0f);
    }
    void reset() override {
        for (auto& b : comb) std::fill (b.begin(), b.end(), 0.0f);
        held[0] = held[1] = 0; holdCount = 0; phase1 = phase2 = 0;
    }
private:
    void update() override {
        delaySamples = std::clamp ((int) (cur[0] / 1000 * kRate), 1, (int) comb[0].size() - 2);
        // The echo falls 60 dB over the decay time.
        combFb = (float) std::pow (10.0, -3 * (cur[0] / 1000) / std::max (0.0001, (double) cur[1] / 1000));
        combFb = std::min (combFb, 0.95f);
        delayMix = cur[2] / 100;
        holdLength = 1 + cur[3] / 100 * 31;           // 0 % = every sample, 100 % = a 32nd of the rate
        roundingStep = cur[4] > 0 ? std::pow (2.0f, -(16 - cur[4] / 100 * 14)) : 0;
        decimationMix = cur[5] / 100;
        lin = cur[6]; sq = cur[7]; cub = cur[8];
        polyMix = cur[9] / 100;
        inc1 = (float) (2 * pi * cur[10] / kRate);
        inc2 = (float) (2 * pi * cur[11] / kRate);
        balance = cur[12] / 100;
        ringMix = cur[13] / 100;
        clipGain = (float) std::pow (10.0, cur[14] / 20);
        finalMix = cur[15] / 100;
    }
    void run (float* const* ch, int frames) override {
        const int size = (int) comb[0].size();
        for (int n = 0; n < frames; ++n) {
            float ring = (1 - balance) * std::sin (phase1) + balance * std::sin (phase2);
            phase1 += inc1; if (phase1 > 6.2831853f) phase1 -= 6.2831853f;
            phase2 += inc2; if (phase2 > 6.2831853f) phase2 -= 6.2831853f;
            bool take = holdCount <= 0;
            if (take) holdCount += holdLength;
            holdCount -= 1;
            for (int c = 0; c < 2; ++c) {
                float dry = ch[c][n], x = dry;
                // Delay with decay.
                if (delayMix > 0) {
                    int r = combAt - delaySamples; if (r < 0) r += size;
                    float d = comb[c][(size_t) r];
                    comb[c][(size_t) combAt] = x + d * combFb;
                    x = x * (1 - delayMix) + d * delayMix;
                }
                // Decimation and rounding.
                if (decimationMix > 0) {
                    if (take) {
                        float v = x;
                        if (roundingStep > 0) v = std::round (v / roundingStep) * roundingStep;
                        held[c] = v;
                    }
                    x = x * (1 - decimationMix) + held[c] * decimationMix;
                }
                // Ring modulation.
                if (ringMix > 0) x = x * (1 - ringMix) + x * ring * ringMix;
                // Polynomial.
                if (polyMix > 0) {
                    float p = lin * x + sq * x * x + cub * x * x * x;
                    x = x * (1 - polyMix) + p * polyMix;
                }
                // Soft clip.
                float wet = std::tanh (x * clipGain);
                ch[c][n] = dry * (1 - finalMix) + wet * finalMix;
            }
            if (delayMix > 0 && ++combAt >= size) combAt = 0;
        }
    }
    std::vector<float> comb[2];
    int combAt = 0, delaySamples = 5;
    float combFb = 0, delayMix = 0, holdLength = 1, holdCount = 0, roundingStep = 0, decimationMix = 0;
    float lin = 1, sq = 0, cub = 0, polyMix = 0, inc1 = 0, inc2 = 0, balance = 0.5f, ringMix = 0, clipGain = 0.5f, finalMix = 0.5f;
    float phase1 = 0, phase2 = 0, held[2] {};
};

/// AUDelay.
class DelayUnit : public BuiltIn {
public:
    DelayUnit() : BuiltIn (fourCC ("dely")) { echo.prepare (2.05); }
    void reset() override { echo.reset(); }
private:
    void update() override { echo.set (cur[0], cur[1], cur[2], cur[3]); }
    void run (float* const* ch, int frames) override { echo.process (ch[0], ch[1], frames); }
    Echo echo;
};

/// AUReverb2: the engine's FDN with Apple's delay and decay parameters.
class Reverb2 : public BuiltIn {
public:
    Reverb2() : BuiltIn (fourCC ("rvb2")) {
        room.prepare (1.0, 0.01);
        wetL.resize ((size_t) Plugins::maxBlock); wetR.resize ((size_t) Plugins::maxBlock);
    }
    void reset() override { room.reset(); }
private:
    void update() override {
        FDNReverb::Settings s;
        s.minDelay = cur[2]; s.maxDelay = cur[3]; s.decayLow = cur[4]; s.decayHigh = cur[5];
        s.predelay = 0; s.level = 0.7; s.diffusion = 0.55 + 0.15 * std::min (1.0f, (cur[6] - 1) / 100);
        s.tone = 20000;
        room.set (s);
        mix = cur[0] / 100;
        gain = (float) std::pow (10.0, cur[1] / 20);
    }
    void run (float* const* ch, int frames) override {
        std::copy (ch[0], ch[0] + frames, wetL.data());
        std::copy (ch[1], ch[1] + frames, wetR.data());
        room.process (wetL.data(), wetR.data(), frames);
        for (int n = 0; n < frames; ++n) {
            ch[0][n] = (ch[0][n] * (1 - mix) + wetL[(size_t) n] * mix) * gain;
            ch[1][n] = (ch[1][n] * (1 - mix) + wetR[(size_t) n] * mix) * gain;
        }
    }
    FDNReverb room;
    std::vector<float> wetL, wetR;
    float mix = 1, gain = 1;
};

/// AUNewTimePitch, as it runs inside a live graph: pitch only. Two read heads sweep a delay line and cross-fade.
class PitchShift : public BuiltIn {
public:
    PitchShift() : BuiltIn (fourCC ("nutp")) { for (auto& b : buf) b.assign ((size_t) size, 0.0f); }
    void reset() override { for (auto& b : buf) std::fill (b.begin(), b.end(), 0.0f); }
private:
    static constexpr int size = 8192;
    void update() override {
        ratio = (float) std::pow (2.0, cur[1] / 1200.0);
        // Longer windows for bigger overlap settings: smoother, a little more smeared.
        window = std::clamp (0.03f + (cur[4] - 3) / 29 * 0.05f, 0.02f, 0.08f) * (float) kRate;
    }
    void run (float* const* ch, int frames) override {
        if (ratio == 1) return;
        for (int n = 0; n < frames; ++n) {
            for (int c = 0; c < 2; ++c) buf[c][(size_t) at] = ch[c][n];
            // The read point drifts against the write point at (1 − ratio) samples per sample, wrapping each window.
            sweep += 1 - ratio;
            while (sweep < 0) sweep += window;
            while (sweep >= window) sweep -= window;
            float other = std::fmod (sweep + window / 2, window);
            float d1 = sweep + 2, d2 = other + 2;
            float w1 = std::sin ((float) pi * sweep / window);
            float w2 = std::sin ((float) pi * other / window);
            w1 *= w1; w2 *= w2;
            for (int c = 0; c < 2; ++c) ch[c][n] = read (c, d1) * w1 + read (c, d2) * w2;
            at = (at + 1) & (size - 1);
        }
    }
    float read (int c, float d) const {
        float p = (float) at - d;
        while (p < 0) p += size;
        int i0 = (int) p;
        float f = p - (float) i0;
        int i1 = (i0 + 1) & (size - 1);
        return buf[c][(size_t) i0] + (buf[c][(size_t) i1] - buf[c][(size_t) i0]) * f;
    }
    std::vector<float> buf[2];
    int at = 0;
    float ratio = 1, window = 2400, sweep = 0;
};

/// AUDynamicsProcessor: above the threshold the level bends towards threshold + headroom; below the expansion
/// threshold it falls away by the expansion ratio. One detector for both channels.
class Dynamics : public BuiltIn {
public:
    Dynamics() : BuiltIn (fourCC ("dcmp")) {}
    void reset() override { env = -120; }
private:
    void update() override {
        attack = (float) std::exp (-1 / (std::max (0.0001f, cur[4]) * kRate));
        release = (float) std::exp (-1 / (std::max (0.001f, cur[5]) * kRate));
        master = cur[6];
    }
    void run (float* const* ch, int frames) override {
        const float t = cur[0], h = std::max (0.1f, cur[1]), er = std::max (1.0f, cur[2]), et = cur[3];
        for (int n = 0; n < frames; ++n) {
            float pk = std::max (std::abs (ch[0][n]), std::abs (ch[1][n]));
            float lvl = pk > 1e-6f ? 20 * std::log10 (pk) : -120;
            env = lvl > env ? lvl + (env - lvl) * attack : lvl + (env - lvl) * release;
            float out = env;
            if (env > t) out = t + h * (1 - std::exp (-(env - t) / h));
            else if (env < et) out = et - (et - env) * er;
            float g = std::pow (10.0f, (out - env + master) / 20);
            ch[0][n] *= g; ch[1][n] *= g;
        }
    }
    float env = -120, attack = 0, release = 0, master = 0;
};

/// AUPeakLimiter: looks ahead by the attack time and holds peaks under full scale.
class PeakLimiter : public BuiltIn {
public:
    PeakLimiter() : BuiltIn (fourCC ("lmtr")) { for (auto& b : line) b.assign ((size_t) (0.031 * kRate) + 4, 0.0f); }
    void reset() override { for (auto& b : line) std::fill (b.begin(), b.end(), 0.0f); gain = 1; }
private:
    void update() override {
        look = std::clamp ((int) (cur[0] * kRate), 1, (int) line[0].size() - 2);
        attackK = 1 - std::exp (-4.6f / (float) look);
        releaseK = 1 - std::exp (-1 / (std::max (0.001f, cur[1]) * (float) kRate));
        pre = std::pow (10.0f, cur[2] / 20);
    }
    void run (float* const* ch, int frames) override {
        const float ceiling = 0.989f;   // -0.1 dBFS
        const int size = (int) line[0].size();
        for (int n = 0; n < frames; ++n) {
            float l = ch[0][n] * pre, r = ch[1][n] * pre;
            float pk = std::max (std::abs (l), std::abs (r));
            float need = pk > ceiling ? ceiling / pk : 1;
            gain += (need < gain ? attackK : releaseK) * (need - gain);
            line[0][(size_t) at] = l; line[1][(size_t) at] = r;
            int rd = at - look; if (rd < 0) rd += size;
            float g = gain;
            ch[0][n] = std::clamp (line[0][(size_t) rd] * g, -ceiling, ceiling);
            ch[1][n] = std::clamp (line[1][(size_t) rd] * g, -ceiling, ceiling);
            if (++at >= size) at = 0;
        }
    }
    std::vector<float> line[2];
    int at = 0, look = 576;
    float gain = 1, attackK = 0.01f, releaseK = 0.001f, pre = 1;
};

} // namespace

// MARK: - Plugins

const std::vector<Plugins::Param>* Plugins::params (uint32_t subtype) {
    auto& t = tables();
    auto it = t.find (subtype);
    return it == t.end() ? nullptr : &it->second;
}

bool Plugins::isBuiltIn (const PluginSlot& s) {
    return ! s.vst3 && params (s.subtype) != nullptr && (s.manufacturer == kMakerApple || s.manufacturer == 0);
}

bool Plugins::isInstalled (const PluginSlot& s) {
    if (s.vst3) return Vst3::isInstalled (*s.vst3);
    return isBuiltIn (s);
}

std::map<int, float> Plugins::values (const PluginSlot& s) {
    std::map<int, float> out;
    auto* spec = params (s.subtype);
    if (! spec) return out;
    for (auto& p : *spec) out[p.address] = p.fallback;
    auto clampIn = [&] (int address, float v) {
        for (auto& p : *spec) if (p.address == address) { out[address] = std::clamp (v, p.min, p.max); return; }
    };
    if (s.winState && ! s.winState->empty()) {
        if (auto bytes = base64Decode (*s.winState)) {
            try {
                auto v = Json::parse (std::string (bytes->begin(), bytes->end()));
                if (v.is_object() && v.value ("unit", std::string()) == fourCCString (s.subtype)) {
                    if (v.contains ("params") && v["params"].is_object())
                        for (auto& [k, x] : v["params"].items()) if (x.is_number()) clampIn (std::atoi (k.c_str()), x.get<float>());
                    return out;
                }
            } catch (...) {}
        }
    }
    // A slot the Mac made from a sound preset: its settings are in the Mac's own format, so take them from the preset.
    if (s.preset) {
        if (auto* p = SoundPreset::named (*s.preset)) {
            // The link this slot is: by its name ("Phone call: EQ"), else the first link with the slot's code.
            const SoundPreset::Link* pick = nullptr;
            for (auto& link : p->chain)
                if (fourCC (link.code.c_str()) == s.subtype && s.name == p->name + ": " + link.name) { pick = &link; break; }
            if (! pick) for (auto& link : p->chain) if (fourCC (link.code.c_str()) == s.subtype) { pick = &link; break; }
            if (pick) for (auto& [a, v] : pick->set) clampIn (a, v);
        }
    }
    return out;
}

std::string Plugins::state (uint32_t subtype, const std::map<int, float>& v) {
    Json o = Json::object();
    o["unit"] = fourCCString (subtype);
    Json ps = Json::object();
    for (auto& [a, x] : v) ps[std::to_string (a)] = (double) x;
    o["params"] = ps;
    auto text = o.dump();
    return base64Encode ((const uint8_t*) text.data(), text.size());
}

std::string Plugins::state (const Unit& u) { return u.state(); }

void Plugins::restore (const PluginSlot& s, Unit& u) {
    u.restore (s);
    u.bypass = s.bypass;
}

std::unique_ptr<Unit> Plugins::make (const PluginSlot& s, std::string* error, bool offline) {
    std::unique_ptr<Unit> u;
    if (s.vst3) {
        u = Vst3::make (s, error, offline);
        if (! u) return nullptr;
        u->vst3 = *s.vst3;
    } else if (isBuiltIn (s)) {
        auto code = fourCCString (s.subtype);
        if (code == "hpas") u = std::make_unique<PassFilter> (s.subtype, true);
        else if (code == "lpas") u = std::make_unique<PassFilter> (s.subtype, false);
        else if (code == "pmeq") u = std::make_unique<ParametricEQ>();
        else if (code == "lshf") u = std::make_unique<LowShelf>();
        else if (code == "dist") u = std::make_unique<Distortion>();
        else if (code == "dely") u = std::make_unique<DelayUnit>();
        else if (code == "rvb2") u = std::make_unique<Reverb2>();
        else if (code == "nutp") u = std::make_unique<PitchShift>();
        else if (code == "dcmp") u = std::make_unique<Dynamics>();
        else if (code == "lmtr") u = std::make_unique<PeakLimiter>();
    }
    if (! u) { if (error) *error = "Not installed on this computer"; return nullptr; }
    u->slot = s.id;
    u->type = s.type;
    u->subtype = s.subtype;
    u->manufacturer = s.manufacturer;
    u->configure (s);
    u->bypass = s.bypass;
    return u;
}

std::vector<Plugins::Found> Plugins::installed() {
    auto out = Vst3::scan();
    std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.maker != b.maker ? a.maker < b.maker : a.name < b.name; });
    return out;
}

PluginSlot Plugins::slotFor (const Found& f) {
    PluginSlot s;
    s.name = f.name;
    s.maker = f.maker;
    s.type = f.musicEffect ? kTypeMusicEffect : kTypeEffect;
    s.subtype = 0;
    s.manufacturer = 0;
    s.vst3 = f.path + "#" + f.uid;
    return s;
}

// MARK: - Sound presets

namespace {
using Link = SoundPreset::Link;
Link hp (float hz, float res = 0) { return { "hpas", "High-pass", { { 0, hz }, { 1, res } } }; }
Link lp (float hz, float res = 0) { return { "lpas", "Low-pass", { { 0, hz }, { 1, res } } }; }
Link peak (float hz, float q, float db) { return { "pmeq", "EQ", { { 0, hz }, { 1, q }, { 2, db } } }; }
/// Grit: `crush` lowers the sample rate (0…100), `drive` is the soft-clip gain in dB, `mix` how much is heard.
Link grit (float crush = 0, float drive = -6, float mix = 100, float ring = 0, float ringHz = 60) {
    return { "dist", "Distortion", { { 2, 0 }, { 3, crush }, { 4, 0 }, { 5, crush > 0 ? 100.0f : 0.0f }, { 6, 1 }, { 7, 0 }, { 8, 0 }, { 9, 100 },
                                     { 10, ringHz }, { 11, ringHz }, { 12, 50 }, { 13, ring }, { 14, drive }, { 15, mix } } };
}
Link echo (float secs, float feedback, float mix, float tone = 6000) { return { "dely", "Echo", { { 0, mix }, { 1, secs }, { 2, feedback }, { 3, tone } } }; }
Link room (float mix, float low, float high) { return { "rvb2", "Reverb", { { 0, mix }, { 1, 0 }, { 2, 0.008f }, { 3, 0.05f }, { 4, low }, { 5, high }, { 6, 1 } } }; }
Link pitch (float cents) { return { "nutp", "Pitch", { { 1, cents }, { 4, 8 }, { 6, 1 }, { 7, 1 } } }; }
Link squeeze (float threshold, float headroom, float gain = 0, float attack = 0.01f, float release = 0.12f) {
    return { "dcmp", "Compressor", { { 0, threshold }, { 1, headroom }, { 2, 1 }, { 3, -100 }, { 4, attack }, { 5, release }, { 6, gain } } };
}
Link limit (float pre = 0) { return { "lmtr", "Limiter", { { 0, 0.002f }, { 1, 0.02f }, { 2, pre } } }; }
}

const std::vector<SoundPreset>& SoundPreset::all() {
    static const std::vector<SoundPreset> v {
        // Through a device
        { "Phone call", "A voice on a phone line: narrow, a little gritty.", "Through a device",
          { hp (320), lp (3300), peak (1800, 1.2f, 5), grit (18, 3, 55) } },
        { "AM radio", "A small radio: thin, crunchy, squeezed flat.", "Through a device",
          { hp (450), lp (4200), grit (8, 8, 70), squeeze (-28, 6, 4) } },
        { "Walkie-talkie", "Handheld radio: very narrow and overdriven.", "Through a device",
          { hp (600), lp (2700), peak (1500, 2, 7), grit (30, 12, 85), squeeze (-30, 4, 3) } },
        { "Megaphone", "Shouted through a horn, with a short slap off the walls.", "Through a device",
          { hp (500), lp (4000), peak (1600, 2.5f, 9), grit (0, 10, 80), echo (0.09f, 12, 14, 3500) } },
        { "Laptop speaker", "No bass at all, a hard little top end.", "Through a device",
          { hp (380, 3), lp (9000), peak (2600, 1.5f, 4) } },
        { "Old TV", "A boxy set in the corner of the room.", "Through a device",
          { hp (220), lp (5200), peak (900, 1.5f, 5), grit (0, 2, 35) } },
        // Age
        { "Old record", "Worn vinyl: rolled-off, midrange forward, softly distorted. Add a crackle sound on another track if you want the dust.", "Age",
          { hp (180), lp (5800), peak (1200, 1, 3), grit (0, 0, 30) } },
        { "Cassette", "Tape: dull top, thick, gently squeezed.", "Age",
          { hp (60), lp (7500), grit (0, 1, 25), squeeze (-24, 10, 2) } },
        { "Lo-fi", "Crushed and grainy, like a cheap sampler.", "Age",
          { hp (120), lp (5000), grit (42, -2, 90) } },
        // Somewhere else
        { "Underwater", "Everything above a few hundred hertz is gone, with a slow wash.", "Somewhere else",
          { lp (520, 6), room (35, 2.2f, 0.4f) } },
        { "Behind a wall", "Next door: only the low end gets through.", "Somewhere else",
          { lp (700), { "lshf", "Low shelf", { { 0, 160 }, { 1, 4 } } } } },
        { "Far away", "Distant: less bass and top, more room than source.", "Somewhere else",
          { hp (250), lp (4500), room (45, 1.8f, 0.9f) } },
        { "Dream", "Soft and swimming in a long reverb.", "Somewhere else",
          { lp (6500), echo (0.33f, 35, 22, 3500), room (55, 4.5f, 2.2f) } },
        { "Slapback", "One quick repeat, like a tiled corridor.", "Somewhere else",
          { echo (0.11f, 0, 28, 7000) } },
        { "Echo", "Repeats that fade away.", "Somewhere else",
          { echo (0.38f, 42, 30, 4500) } },
        // Creatures and machines
        { "Robot", "A metallic, buzzing voice.", "Creatures and machines",
          { grit (0, -4, 100, 80, 62), hp (150), lp (6000) } },
        { "Monster", "Pitched far down and roughened.", "Creatures and machines",
          { pitch (-800), grit (0, 4, 45), { "lshf", "Low shelf", { { 0, 180 }, { 1, 6 } } } } },
        { "Small voice", "Pitched up: a small creature or a toy.", "Creatures and machines",
          { pitch (700), hp (200) } },
        { "Ghost", "Thin, pitched slightly down, lost in reverb.", "Creatures and machines",
          { pitch (-200), hp (400), room (70, 5, 3.5f) } },
        // Tools
        { "Compressor, gentle", "Evens out loud and quiet moments a little.", "Tools",
          { squeeze (-22, 14, 2, 0.02f, 0.15f) } },
        { "Compressor, firm", "Holds the level steady: good for voice under music.", "Tools",
          { squeeze (-30, 7, 5, 0.008f, 0.1f) } },
        { "Limiter", "Stops peaks from going over.", "Tools", { limit() } },
        { "Punch", "Louder and denser, for hits and impacts.", "Tools",
          { squeeze (-26, 8, 4, 0.03f, 0.08f), limit (3) } },
    };
    return v;
}

std::vector<std::string> SoundPreset::groups() {
    std::vector<std::string> seen;
    for (auto& p : all()) if (std::find (seen.begin(), seen.end(), p.group) == seen.end()) seen.push_back (p.group);
    return seen;
}

const SoundPreset* SoundPreset::named (const std::string& n) {
    for (auto& p : all()) if (p.name == n) return &p;
    return nullptr;
}

std::vector<PluginSlot> SoundPreset::slots() const {
    std::vector<PluginSlot> out;
    for (auto& link : chain) {
        PluginSlot slot;
        slot.name = name + ": " + link.name;
        slot.maker = "Built in";
        slot.type = kTypeEffect;
        slot.subtype = fourCC (link.code.c_str());
        slot.manufacturer = kMakerApple;
        if (! Plugins::isInstalled (slot)) continue;
        // As the Mac does it: load the unit, set each parameter (clamped to its range), keep the unit's whole state.
        auto unit = Plugins::make (slot);
        if (! unit) continue;
        auto* spec = Plugins::params (slot.subtype);
        std::map<int, float> v;
        for (auto& p : *spec) v[p.address] = p.fallback;
        for (auto& [a, x] : link.set)
            for (auto& p : *spec) if (p.address == a) v[a] = std::clamp (x, p.min, p.max);
        slot.winState = Plugins::state (slot.subtype, v);
        Plugins::restore (slot, *unit);
        slot.winState = Plugins::state (*unit);
        if (slot.winState->empty()) slot.winState.reset();
        slot.preset = name;
        out.push_back (slot);
    }
    return out;
}

namespace {
template <typename Owner> void applyPresetTo (const SoundPreset* preset, Owner& owner, bool keepHandAdded) {
    auto fresh = preset ? preset->slots() : std::vector<PluginSlot> {};
    std::vector<PluginSlot> all = fresh;
    if (keepHandAdded && owner.plugins)
        for (auto& s : *owner.plugins) if (! s.preset) all.push_back (s);
    if (all.empty()) owner.plugins.reset(); else owner.plugins = all;
}
}

void applyPreset (const SoundPreset* preset, Track& t) { applyPresetTo (preset, t, true); }
void applyPreset (const SoundPreset* preset, TrackGroup& g) { applyPresetTo (preset, g, false); }

} // namespace mt
