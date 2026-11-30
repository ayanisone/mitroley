#include "MixGraph.h"
#include <cstring>

namespace mt {

Resolver resolverFor (const Path& folder) {
    return [folder] (const Take& t) -> Path {
        if (t.file.empty()) return {};
        if (isAbsolute (t.file)) return pathFrom (t.file);
        return folder / pathFrom (t.file);
    };
}

// MARK: - TrackRenderer

void TrackRenderer::set (std::vector<PreparedClip> clips, std::vector<StereoPtr> keep) {
    auto next = std::make_unique<Set>();
    next->clips = std::move (clips);
    next->keep = std::move (keep);
    {
        std::lock_guard<SpinLock> g (lock);
        std::swap (current, next);
    }
    // The old clips (and the buffers only they held) are freed here, never on the audio thread.
}

void TrackRenderer::render (int64_t pos, int frames, float* l, float* r) {
    std::unique_lock<SpinLock> guard (lock, std::try_to_lock);
    if (! guard.owns_lock()) return;
    const int64_t end = pos + frames;
    if (current) {
        for (auto& clip : current->clips) {
            const int64_t a = std::max (pos, clip.start), b = std::min (end, clip.start + clip.length);
            if (a >= b) continue;
            int64_t i = a;
            if (clip.rate != 1) {
                // Varispeed: read the source at a different rate, interpolating between samples.
                const double n = (double) clip.sourceLength;
                while (i < b) {
                    const int64_t rel = i - clip.start;
                    double p = (double) clip.offset + (double) rel * (double) clip.rate;
                    if (clip.loop) p = std::fmod (p, n); else if (p >= n - 1) break;
                    const int64_t i0 = (int64_t) p;
                    const float f = (float) (p - (double) i0);
                    const int64_t i1 = i0 + 1 < clip.sourceLength ? i0 + 1 : 0;
                    float g = clip.gain;
                    if (rel < clip.fadeIn) g *= fadeGain (clip.fadeInShape, (float) rel / (float) clip.fadeIn);
                    const int64_t left = clip.length - rel;
                    if (left < clip.fadeOut) g *= fadeGain (clip.fadeOutShape, (float) left / (float) clip.fadeOut);
                    const int o = (int) (i - pos);
                    l[o] += (clip.left[i0] + (clip.left[i1] - clip.left[i0]) * f) * g;
                    r[o] += (clip.right[i0] + (clip.right[i1] - clip.right[i0]) * f) * g;
                    ++i;
                }
                continue;
            }
            while (i < b) {
                const int64_t rel = i - clip.start;
                int64_t s = clip.offset + rel;
                if (clip.loop) s %= clip.sourceLength; else if (s >= clip.sourceLength) break;
                float g = clip.gain;
                if (rel < clip.fadeIn) g *= fadeGain (clip.fadeInShape, (float) rel / (float) clip.fadeIn);
                const int64_t left = clip.length - rel;
                if (left < clip.fadeOut) g *= fadeGain (clip.fadeOutShape, (float) left / (float) clip.fadeOut);
                const int o = (int) (i - pos);
                l[o] += clip.left[s] * g;
                r[o] += clip.right[s] * g;
                ++i;
            }
        }
    }
    // Track fader, smoothed per sample so automation never zippers.
    float g = gain, pk = 0;
    const float target = targetGain.load (std::memory_order_relaxed);
    for (int i = 0; i < frames; ++i) {
        g += (target - g) * 0.0025f;
        l[i] *= g;
        r[i] *= g;
        const float m = std::max (std::abs (l[i]), std::abs (r[i]));
        if (m > pk) pk = m;
    }
    gain = g;
    if (pk > peak.load (std::memory_order_relaxed)) peak.store (pk, std::memory_order_relaxed);
}

// MARK: - Nodes

namespace {
/// Below this (-140 dB) a chain's output counts as silence.
constexpr float quiet = 1e-7f;
/// A chain whose input has been silent this long, and whose output has died away for as long, is skipped.
constexpr int64_t restAfter = (int64_t) (0.5 * kRate);

inline bool silent (const float* x, int n) {
    for (int i = 0; i < n; ++i) if (x[i] != 0) return false;
    return true;
}
inline float peakOf (const float* l, const float* r, int n) {
    float m = 0;
    for (int i = 0; i < n; ++i) m = std::max (m, std::max (std::abs (l[i]), std::abs (r[i])));
    return m;
}
/// Counts how long a chain has been fed silence and how long it has been putting out silence.
struct Rest {
    int64_t inputSilent = restAfter * 4, outputQuiet = restAfter * 4;
    bool resting() const { return inputSilent > restAfter && outputQuiet > restAfter; }
    void fed (bool silentIn, int n) { inputSilent = silentIn ? inputSilent + n : 0; }
    void put (float peak, int n) { outputQuiet = peak < quiet ? outputQuiet + n : 0; }
};
}

struct MixGraph::TrackNodes {
    Uuid id;
    int bus = -1;
    TrackRenderer renderer;
    std::atomic<bool> snap { true };
    StereoBiquad hp, lp;
    std::atomic<float> lowCut { 20 }, highCut { 20000 };
    float curLow = -1, curHigh = -1;
    bool hpOn = false, lpOn = false;
    std::vector<std::unique_ptr<Unit>> plugins;
    std::atomic<float> stereoVol { 0 }, pan { 0 }, monoVol { 0 }, px { 0 }, py { 1 }, pz { 0 };
    std::unique_ptr<std::atomic<float>[]> sends;
    std::vector<float> curSends;
    float curStereo = 0, curPan = 0, curMono = 0;
    Binaural binaural;
    std::vector<float> l, r;
    Rest rest;
};

struct SpaceConfig {
    FDNReverb::Settings reverb;
    double echoMix = 0, echoTime = 0.18, echoFeedback = 30, tone = 20000;
    bool toneOn = false;
    bool operator== (const SpaceConfig& o) const { return std::memcmp (this, &o, sizeof (SpaceConfig)) == 0; }
};

struct MixGraph::SpaceNodes {
    Uuid id;
    Echo echo;
    FDNReverb reverb;
    std::unique_ptr<Convolver> conv;
    StereoBiquad tone;
    bool toneOn = false;
    Pending<SpaceConfig> config;
    std::optional<SpaceConfig> last;      // not the audio thread: what was sent
    std::string irKey;                    // not the audio thread: the response loaded
    std::vector<float> l, r;
    Rest rest;
};

struct MixGraph::BusNodes {
    Uuid id;
    std::vector<std::unique_ptr<Unit>> plugins;
    std::vector<float> l, r;
    Rest rest;
};

MixGraph::MixGraph (bool off) : offline (off) {
    monoBuf.assign ((size_t) block, 0.0f);
}

MixGraph::~MixGraph() = default;

std::string MixGraph::signature (const Project& p) {
    std::string out;
    for (size_t i = 0; i < p.tracks.size(); ++i) {
        auto& tr = p.tracks[i];
        if (i) out += ",";
        out += tr.id;
        if (tr.plugins) for (auto& pl : *tr.plugins) out += "+" + pl.id + (pl.vst3 ? "~" + *pl.vst3 : std::string());
    }
    out += "|";
    for (size_t i = 0; i < p.spaces.size(); ++i) {
        if (i) out += ",";
        out += p.spaces[i].id + (p.spaces[i].ir ? "/" + *p.spaces[i].ir : std::string());
    }
    return out + busSignature (p);
}

std::string MixGraph::busSignature (const Project& p) {
    std::vector<std::string> parts;
    if (p.groups)
        for (auto& g : *p.groups) {
            if (! g.plugins || g.plugins->empty()) continue;
            std::string x = g.id;
            for (auto& pl : *g.plugins) x += "+" + pl.id;
            x += "=";
            bool first = true;
            for (auto& tr : p.tracks) if (tr.groupID && *tr.groupID == g.id) { if (! first) x += "&"; x += tr.id; first = false; }
            parts.push_back (x);
        }
    if (parts.empty()) return {};
    std::string out = "|bus:";
    for (size_t i = 0; i < parts.size(); ++i) { if (i) out += ","; out += parts[i]; }
    return out;
}

void MixGraph::build (const Project& p) {
    built = signature (p);
    tracks.clear(); spaces.clear(); buses.clear();

    // A group that has effects of its own: its tracks' stereo signal is summed here, goes through the effects, then to the master.
    if (p.groups)
        for (auto& g : *p.groups) {
            if (! g.plugins) continue;
            auto b = std::make_unique<BusNodes>();
            for (auto& slot : *g.plugins) if (auto u = Plugins::make (slot, nullptr, offline)) b->plugins.push_back (std::move (u));
            if (b->plugins.empty()) continue;
            b->id = g.id;
            b->l.assign ((size_t) block, 0.0f); b->r.assign ((size_t) block, 0.0f);
            buses.push_back (std::move (b));
        }

    for (auto& sp : p.spaces) {
        auto n = std::make_unique<SpaceNodes>();
        n->id = sp.id;
        n->echo.prepare (2.05);
        // This space's reverb is an impulse response: the convolver takes the built-in reverb's place.
        if (sp.ir) n->conv = std::make_unique<Convolver>();
        else n->reverb.prepare (0.26, 0.07);
        n->l.assign ((size_t) block, 0.0f); n->r.assign ((size_t) block, 0.0f);
        spaces.push_back (std::move (n));
    }

    for (auto& tr : p.tracks) {
        auto n = std::make_unique<TrackNodes>();
        n->id = tr.id;
        // The track's plug-ins sit after its filters and before everything it feeds (dry, object, spaces).
        if (tr.plugins) for (auto& slot : *tr.plugins) if (auto u = Plugins::make (slot, nullptr, offline)) n->plugins.push_back (std::move (u));
        n->sends = std::make_unique<std::atomic<float>[]> (spaces.size());
        for (size_t j = 0; j < spaces.size(); ++j) n->sends[j].store (0);
        n->curSends.assign (spaces.size(), 0.0f);
        // Into its bus when the group has effects, else straight to the master.
        for (size_t b = 0; b < buses.size(); ++b) if (tr.groupID && buses[b]->id == *tr.groupID) n->bus = (int) b;
        n->l.assign ((size_t) block, 0.0f); n->r.assign ((size_t) block, 0.0f);
        tracks.push_back (std::move (n));
    }
}

void MixGraph::configurePlugins (const Project& p) {
    for (auto& n : tracks) {
        const int i = p.trackIndex (n->id);
        if (i < 0 || ! p.tracks[(size_t) i].plugins) continue;
        for (auto& u : n->plugins)
            for (auto& s : *p.tracks[(size_t) i].plugins) if (s.id == u->slot) { u->configure (s); break; }
    }
    for (auto& b : buses) {
        auto* g = p.group (b->id);
        if (! g || ! g->plugins) continue;
        for (auto& u : b->plugins)
            for (auto& s : *g->plugins) if (s.id == u->slot) { u->configure (s); break; }
    }
}

void MixGraph::configureSpaces (const Project& p) {
    for (auto& n : spaces) {
        auto* sp = p.space (n->id);
        if (! sp) continue;
        SpaceConfig c;
        c.reverb = FDNReverb::preset (sp->reverb, sp->size);
        c.echoTime = std::clamp (sp->echoTime, 0.01, 2.0);
        c.echoFeedback = std::clamp (sp->echoFeedback * 100, 0.0, 90.0);
        c.echoMix = std::clamp (sp->echo, 0.0, 1.0) * 60;
        c.tone = std::clamp (sp->tone, 300.0, 20000.0);
        c.toneOn = sp->tone < 19000;
        if (n->last && *n->last == c) continue;
        n->last = c;
        n->config.set (c);
    }
}

void MixGraph::loadClips (const Project& p, const Resolver& resolve) {
    const double sr = kRate;
    for (auto& n : spaces) {
        auto* sp = p.space (n->id);
        if (! n->conv || ! sp || ! sp->ir || n->irKey == *sp->ir) continue;
        Take t; t.file = *sp->ir;
        n->conv->set (IRData::fromFile (resolve (t)));
        n->irKey = *sp->ir;
    }
    for (auto& n : tracks) {
        const int ti = p.trackIndex (n->id);
        if (ti < 0) continue;
        auto& tr = p.tracks[(size_t) ti];
        std::vector<PreparedClip> prepared;
        std::vector<StereoPtr> keep;
        for (auto& c : tr.clips) {
            if (c.muted && *c.muted) continue;
            auto* take = c.take();
            if (! take || ! (c.duration > 0)) continue;
            auto file = resolve (*take);
            if (file.empty()) continue;
            auto buf = AudioCache::shared().buffer (file);
            if (! buf || buf->frames() <= 0) continue;
            const int64_t length = (int64_t) (c.duration * sr);
            const int64_t srcLen = buf->frames();
            const int64_t offset = std::min (std::max ((int64_t) 0, (int64_t) (c.offset * sr)), srcLen - 1);
            const int64_t fadeIn = std::min (length, std::max ((int64_t) 48, (int64_t) (c.fadeIn * sr)));
            const int64_t fadeOut = std::min (length, std::max ((int64_t) 48, (int64_t) (c.fadeOut * sr)));
            prepared.push_back ({ (int64_t) (c.start * sr), length, offset, srcLen, c.loop, (float) dbToLinear (c.gain), (float) c.speed(),
                                  fadeIn, fadeOut, c.inShape(), c.outShape(), buf->l.data(), buf->r.data() });
            keep.push_back (buf);
        }
        n->renderer.set (std::move (prepared), std::move (keep));
    }
}

void MixGraph::apply (const Project& p, double t, MonitorMode mode, const Stem& stem, bool snap) {
    const bool anySolo = p.anySolo();
    for (auto& n : tracks) {
        const int ti = p.trackIndex (n->id);
        if (ti < 0) {
            n->renderer.targetGain = 0;
            n->stereoVol = 0; n->monoVol = 0;
            for (size_t j = 0; j < spaces.size(); ++j) n->sends[j] = 0;
            continue;
        }
        auto& tr = p.tracks[(size_t) ti];
        auto m = p.mix (tr, t, anySolo);
        // Effects before the fader: the clips reach the effects at full level and the fader sits on the way out.
        const bool pre = tr.fxBeforeFader && *tr.fxBeforeFader;
        n->renderer.targetGain = pre ? (m.gain > 0 ? 1.0f : 0.0f) : (float) m.gain;
        n->renderer.postGain = pre ? (float) m.gain : 1.0f;
        const float out = pre ? (float) m.gain : 1.0f;

        n->lowCut = (float) m.lowCut;
        n->highCut = (float) m.highCut;

        bool stereoOn = false, monoOn = false, sendsOn = true;
        double pan = tr.spatial ? m.position.x : m.pan;
        switch (stem.kind) {
            case Stem::Kind::full:
                if (tr.spatial && mode == MonitorMode::spatial) monoOn = true; else stereoOn = true;
                break;
            case Stem::Kind::bedDry:
                stereoOn = ! tr.spatial;
                sendsOn = false;
                break;
            case Stem::Kind::reverb:
                break;
            case Stem::Kind::object:
                stereoOn = tr.id == stem.object;
                pan = 0;
                sendsOn = false;
                break;
        }
        n->stereoVol = stereoOn ? out : 0.0f;
        n->pan = (float) std::clamp (pan, -1.0, 1.0);
        n->monoVol = monoOn ? out : 0.0f;
        if (monoOn) { n->px = (float) m.position.x; n->py = (float) m.position.y; n->pz = (float) m.position.z; }
        for (size_t j = 0; j < spaces.size(); ++j) {
            auto it = m.sends.find (spaces[j]->id);
            n->sends[j] = sendsOn && it != m.sends.end() ? (float) it->second * out : 0.0f;
        }
        if (snap) n->snap = true;
    }
}

void MixGraph::seek (double t, bool play) {
    const int64_t f = (int64_t) (std::max (0.0, t) * kRate);
    seekFrame = f;
    frame = f;
    playing = play;
    generation.fetch_add (1);
}

void MixGraph::takeClock (const MixGraph& other) {
    seekFrame = other.frame.load();
    frame = other.frame.load();
    playing = other.playing.load();
    generation.fetch_add (1);
}

float MixGraph::takePeak (const Uuid& id) {
    for (auto& n : tracks)
        if (n->id == id) return n->renderer.peak.exchange (0) * n->renderer.postGain.load();
    return 0;
}

std::vector<const Unit*> MixGraph::units (const Uuid& owner) const {
    std::vector<const Unit*> out;
    for (auto& n : tracks) if (n->id == owner) for (auto& u : n->plugins) out.push_back (u.get());
    for (auto& b : buses) if (b->id == owner) for (auto& u : b->plugins) out.push_back (u.get());
    return out;
}

std::vector<std::pair<Uuid, std::vector<const Unit*>>> MixGraph::allUnits() const {
    std::vector<std::pair<Uuid, std::vector<const Unit*>>> out;
    for (auto& n : tracks) { std::vector<const Unit*> u; for (auto& x : n->plugins) u.push_back (x.get()); out.push_back ({ n->id, u }); }
    for (auto& b : buses) { std::vector<const Unit*> u; for (auto& x : b->plugins) u.push_back (x.get()); out.push_back ({ b->id, u }); }
    return out;
}

void MixGraph::process (float* l, float* r, int frames) {
    NoDenormals noDenormals;
    int done = 0;
    while (done < frames) {
        const int n = std::min (block, frames - done);
        processBlock (l + done, r + done, n);
        done += n;
    }
}

void MixGraph::processBlock (float* outL, float* outR, int n) {
    const bool play = playing.load();
    const int g = generation.load();
    if (g != seenGeneration) { seenGeneration = g; position = seekFrame.load(); }
    const int64_t pos = position;

    std::fill (outL, outL + n, 0.0f);
    std::fill (outR, outR + n, 0.0f);
    for (auto& s : spaces) { std::fill (s->l.begin(), s->l.begin() + n, 0.0f); std::fill (s->r.begin(), s->r.begin() + n, 0.0f); }
    for (auto& b : buses) { std::fill (b->l.begin(), b->l.begin() + n, 0.0f); std::fill (b->r.begin(), b->r.begin() + n, 0.0f); }
    const float step = 1.0f / (float) n;

    for (auto& tp : tracks) {
        auto& t = *tp;
        float* tl = t.l.data();
        float* tr = t.r.data();
        std::fill (tl, tl + n, 0.0f);
        std::fill (tr, tr + n, 0.0f);
        const bool snap = t.snap.exchange (false);
        if (snap) t.renderer.snapGain();
        if (play) t.renderer.render (pos, n, tl, tr);

        // Targets for this block.
        const float stereoT = t.stereoVol.load (std::memory_order_relaxed), panT = t.pan.load (std::memory_order_relaxed);
        const float monoT = t.monoVol.load (std::memory_order_relaxed);
        if (snap) {
            t.curStereo = stereoT; t.curPan = panT; t.curMono = monoT;
            for (size_t j = 0; j < spaces.size(); ++j) t.curSends[j] = t.sends[j].load (std::memory_order_relaxed);
        }

        // Nothing coming in and nothing left ringing in the chain: skip the work.
        t.rest.fed (silent (tl, n) && silent (tr, n), n);
        if (t.rest.resting()) {
            t.curStereo = stereoT; t.curPan = panT; t.curMono = monoT;
            for (size_t j = 0; j < spaces.size(); ++j) t.curSends[j] = t.sends[j].load (std::memory_order_relaxed);
            continue;
        }

        // Filters.
        const float lo = t.lowCut.load (std::memory_order_relaxed), hi = t.highCut.load (std::memory_order_relaxed);
        if (lo != t.curLow) {
            t.curLow = lo;
            const bool on = lo > 25;
            if (on && ! t.hpOn) t.hp.reset();
            t.hpOn = on;
            if (on) t.hp.c = BiquadCoefs::highpass (lo, 0.70710678);
        }
        if (hi != t.curHigh) {
            t.curHigh = hi;
            const bool on = hi < 19500;
            if (on && ! t.lpOn) t.lp.reset();
            t.lpOn = on;
            if (on) t.lp.c = BiquadCoefs::lowpass (hi, 0.70710678);
        }
        float* ch[2] { tl, tr };
        if (t.hpOn) { t.hp.process (ch, 2, n); t.hp.tidy(); }
        if (t.lpOn) { t.lp.process (ch, 2, n); t.lp.tidy(); }
        for (auto& u : t.plugins) if (! u->bypass.load (std::memory_order_relaxed)) u->process (ch, n);
        t.rest.put (peakOf (tl, tr, n), n);

        // Dry stereo, with pan as a balance (a stereo input on Apple's mixer).
        float* dl = t.bus >= 0 ? buses[(size_t) t.bus]->l.data() : outL;
        float* dr = t.bus >= 0 ? buses[(size_t) t.bus]->r.data() : outR;
        if (t.curStereo > 0 || stereoT > 0) {
            const float v0 = t.curStereo, dv = (stereoT - v0) * step, p0 = t.curPan, dp = (panT - p0) * step;
            for (int i = 0; i < n; ++i) {
                const float v = v0 + dv * (float) i, p = p0 + dp * (float) i;
                dl[i] += tl[i] * v * (p > 0 ? 1 - p : 1.0f);
                dr[i] += tr[i] * v * (p < 0 ? 1 + p : 1.0f);
            }
        }
        t.curStereo = stereoT; t.curPan = panT;
        // The object, on the listener's head.
        if (t.curMono > 0 || monoT > 0) {
            for (int i = 0; i < n; ++i) monoBuf[(size_t) i] = (tl[i] + tr[i]) * 0.5f;
            Vec3 at { t.px.load(), t.py.load(), t.pz.load() };
            t.binaural.process (monoBuf.data(), outL, outR, n, at, t.curMono, monoT);
        }
        t.curMono = monoT;
        // Sends.
        for (size_t j = 0; j < spaces.size(); ++j) {
            const float s1 = t.sends[j].load (std::memory_order_relaxed), s0 = t.curSends[j];
            if (s0 > 0 || s1 > 0) {
                const float ds = (s1 - s0) * step;
                float* sl = spaces[j]->l.data();
                float* sr = spaces[j]->r.data();
                for (int i = 0; i < n; ++i) {
                    const float v = s0 + ds * (float) i;
                    sl[i] += tl[i] * v;
                    sr[i] += tr[i] * v;
                }
            }
            t.curSends[j] = s1;
        }
    }

    for (auto& sp : spaces) {
        auto& s = *sp;
        SpaceConfig c;
        if (s.config.take (c)) {
            s.echo.set (c.echoMix, c.echoTime, c.echoFeedback, 5500);
            if (! s.conv) s.reverb.set (c.reverb);
            s.toneOn = c.toneOn;
            if (c.toneOn) s.tone.c = BiquadCoefs::lowpass (c.tone, 0.70710678);
        }
        s.rest.fed (silent (s.l.data(), n) && silent (s.r.data(), n), n);
        // A room left alone long enough has rung out.
        if (s.rest.resting()) continue;
        s.echo.process (s.l.data(), s.r.data(), n);
        if (s.conv) {
            float* ch[2] { s.l.data(), s.r.data() };
            s.conv->process (ch, n);
        } else {
            s.reverb.process (s.l.data(), s.r.data(), n);
        }
        if (s.toneOn) {
            float* ch[2] { s.l.data(), s.r.data() };
            s.tone.process (ch, 2, n);
            s.tone.tidy();
        }
        s.rest.put (peakOf (s.l.data(), s.r.data(), n), n);
        for (int i = 0; i < n; ++i) { outL[i] += s.l[(size_t) i]; outR[i] += s.r[(size_t) i]; }
    }

    for (auto& bp : buses) {
        auto& b = *bp;
        b.rest.fed (silent (b.l.data(), n) && silent (b.r.data(), n), n);
        if (b.rest.resting()) continue;
        float* ch[2] { b.l.data(), b.r.data() };
        for (auto& u : b.plugins) if (! u->bypass.load (std::memory_order_relaxed)) u->process (ch, n);
        b.rest.put (peakOf (b.l.data(), b.r.data(), n), n);
        for (int i = 0; i < n; ++i) { outL[i] += b.l[(size_t) i]; outR[i] += b.r[(size_t) i]; }
    }

    if (play) {
        position += n;
        // A seek (or a new graph taking the clock) while this block rendered has already set the clock: leave it,
        // or the old time would show for a block (the clock read the previous cut's time after switching cuts).
        int64_t expect = pos;
        frame.compare_exchange_strong (expect, position);
    }
}

} // namespace mt
