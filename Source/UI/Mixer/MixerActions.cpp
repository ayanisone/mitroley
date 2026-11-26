#include "MixerActions.h"
#include "Media/Media.h"
#include <visage/ui.h>
#include <thread>

namespace mt::mixer {

const Track* findTrack (const Project& p, const Uuid& id) {
    int i = p.trackIndex (id);
    return i >= 0 ? &p.tracks[(size_t) i] : nullptr;
}

const TrackGroup* findGroup (const Project& p, const Uuid& id) { return p.group (std::optional<Uuid> (id)); }

void editTrack (Store& s, const Uuid& id, const std::function<void (Track&)>& change) {
    s.mutate ([&] (Project& p) { int i = p.trackIndex (id); if (i >= 0) change (p.tracks[(size_t) i]); }, false);
}

void liveTrack (Store& s, const Uuid& id, const std::function<void (Track&)>& change) {
    s.live ([&] (Project& p) { int i = p.trackIndex (id); if (i >= 0) change (p.tracks[(size_t) i]); });
}

// MARK: - Groups (Store+More.swift)

std::optional<Uuid> setGroup (Store& s, const std::optional<std::string>& name, const std::vector<Uuid>& ids) {
    std::optional<Uuid> gid;
    s.mutate ([&] (Project& p) {
        if (name && ! trim (*name).empty()) {
            auto groups = p.groups.value_or (std::vector<TrackGroup> {});
            for (auto& g : groups) if (equalsIgnoringCase (g.name, *name)) { gid = g.id; break; }
            if (! gid) { TrackGroup g; g.name = trim (*name); gid = g.id; groups.push_back (g); }
            p.groups = groups;
        }
        for (auto& t : p.tracks)
            if (std::find (ids.begin(), ids.end(), t.id) != ids.end()) t.groupID = gid;
        p.tidyGroups();
    }, false);
    return gid;
}

void editGroup (Store& s, const Uuid& id, const std::function<void (TrackGroup&)>& change, bool undoable) {
    auto work = [&] (Project& p) {
        if (! p.groups) return;
        for (auto& g : *p.groups) if (g.id == id) { change (g); return; }
    };
    if (undoable) s.mutate (work, false); else s.live (work);
}

void ungroup (Store& s, const Uuid& id) {
    s.mutate ([&] (Project& p) {
        for (auto& t : p.tracks) if (t.groupID && *t.groupID == id) t.groupID.reset();
        p.tidyGroups();
    }, false);
    s.selection = Selection::none();
    s.changed();
}

std::string nextBusName (const Project& p) { return "Bus " + std::to_string (p.groups.value_or (std::vector<TrackGroup> {}).size() + 1); }

// MARK: - Ducking (Ducking.swift)

namespace {
void biquad (std::vector<float>& x, double b0, double b1, double b2, double a1, double a2) {
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (auto& v : x) {
        double y = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = v; y2 = y1; y1 = y;
        v = (float) y;
    }
}
/// Second-order Butterworth filters, as Downmix.swift's.
void lowpass (std::vector<float>& x, double hz, double sr) {
    double w = 2 * pi * hz / sr, cosw = std::cos (w), alpha = std::sin (w) / (2 * 0.7071), a0 = 1 + alpha;
    biquad (x, (1 - cosw) / 2 / a0, (1 - cosw) / a0, (1 - cosw) / 2 / a0, -2 * cosw / a0, (1 - alpha) / a0);
}
void highpass (std::vector<float>& x, double hz, double sr) {
    double w = 2 * pi * hz / sr, cosw = std::cos (w), alpha = std::sin (w) / (2 * 0.7071), a0 = 1 + alpha;
    biquad (x, (1 + cosw) / 2 / a0, -(1 + cosw) / a0, (1 + cosw) / 2 / a0, -2 * cosw / a0, (1 - alpha) / a0);
}

struct Found { std::vector<Range> regions; bool filmUnreadable = false; };

Path fileFor (const Path& folder, const std::string& path) { return isAbsolute (path) ? pathFrom (path) : folder / pathFrom (path); }

/// Where voice is heard on the timeline: every clip on a voice track, and the film's own sound when it is turned up.
/// With `source`, it listens to that one track instead, whatever is on it.
Found findVoice (const Project& p, const Path& folder, std::optional<Uuid> source) {
    Found out;
    std::vector<Range> all;
    const Track* src = source ? findTrack (p, *source) : nullptr;
    bool speech = ! source || (src != nullptr && src->kind == TrackKind::dialogue);
    std::map<std::string, std::optional<std::vector<Range>>> cache;
    auto regionsOf = [&] (const Path& f) -> const std::optional<std::vector<Range>>& {
        auto key = utf8 (f);
        if (auto it = cache.find (key); it != cache.end()) return it->second;
        auto audio = Media::decodeAudio (f);
        if (! audio || audio->left.empty()) return cache[key] = std::nullopt;
        return cache[key] = voiceRegions (audio->left, audio->right, Media::sampleRate, speech);
    };
    bool anySolo = p.anySolo();
    for (auto& t : p.tracks) {
        bool use = ! source ? (t.kind == TrackKind::dialogue && ! t.mute && (! anySolo || t.solo)) : t.id == *source;
        if (! use) continue;
        for (auto& c : t.clips) {
            if (c.muted.value_or (false)) continue;
            auto* take = c.take();
            if (take == nullptr) continue;
            auto& found = regionsOf (fileFor (folder, take->file));
            if (! found) continue;
            double speed = std::max (0.01, c.speed());
            for (auto& r : *found) {
                // File time to timeline time, kept inside the clip.
                double a = c.start + (r.lo - c.offset) / speed, b = c.start + (r.hi - c.offset) / speed;
                double lo = std::max (c.start, a), hi = std::min (c.end(), b);
                if (hi - lo > 0.1) all.push_back ({ lo, hi });
            }
        }
    }
    if (! source && p.videoVolume > 0.001 && p.video) {
        if (auto& found = regionsOf (fileFor (folder, p.video->path)))
            for (auto& r : *found) { if (r.lo < p.duration) all.push_back (r); }
        else out.filmUnreadable = true;
    }
    out.regions = mergeRegions (all, 0.4);
    return out;
}
} // namespace

std::vector<Range> voiceRegions (const std::vector<float>& left, const std::vector<float>& right, double sr, bool speech) {
    size_t n = std::min (left.size(), right.size());
    if (n <= (size_t) (sr / 4)) return {};
    std::vector<float> mono (n);
    for (size_t i = 0; i < n; ++i) mono[i] = (left[i] + right[i]) * 0.5f;
    if (speech) { highpass (mono, 300, sr); lowpass (mono, 3400, sr); }
    auto hop = (size_t) (sr / 50);   // 20 ms
    size_t frames = n / hop;
    std::vector<float> level (frames);
    float top = 0;
    for (size_t f = 0; f < frames; ++f) {
        float acc = 0;
        for (size_t i = f * hop; i < (f + 1) * hop; ++i) acc += mono[i] * mono[i];
        level[f] = std::sqrt (acc / (float) hop);
        top = std::max (top, level[f]);
    }
    // Speaking = within 26 dB of the loudest moment, and never below -45 dBFS.
    float threshold = std::max (top * 0.05f, 0.0056f);
    if (! (top > threshold)) return {};
    std::vector<Range> out;
    std::optional<size_t> start;
    for (size_t f = 0; f <= frames; ++f) {
        bool on = f < frames && level[f] > threshold;
        if (on && ! start) start = f;
        if (! on && start) { out.push_back ({ (double) *start * 0.02, (double) f * 0.02 }); start.reset(); }
    }
    std::vector<Range> kept;
    for (auto& r : mergeRegions (out, 0.4)) if (r.length() >= 0.15) kept.push_back (r);
    return kept;
}

std::vector<Range> mergeRegions (std::vector<Range> r, double gap) {
    std::sort (r.begin(), r.end(), [] (const Range& a, const Range& b) { return a.lo < b.lo; });
    std::vector<Range> out;
    for (auto& x : r) {
        if (! out.empty() && x.lo - out.back().hi < gap) out.back().hi = std::max (out.back().hi, x.hi);
        else out.push_back (x);
    }
    return out;
}

std::vector<Keyframe> duckKeys (const std::vector<Range>& regions, double depth, double duration) {
    const double down = 0.3, up = 0.6;
    std::vector<Keyframe> keys;
    auto key = [&] (double t, double v, bool smooth) {
        Keyframe k;
        k.time = t; k.value = v;
        if (smooth) k.curve = std::string ("smooth");
        keys.push_back (k);
    };
    for (auto& r : mergeRegions (regions, down + up + 0.2)) {
        double a = std::max (0.0, r.lo - down), b = std::min (duration, r.hi + up);
        if (a > 0.01) key (a, 0, true);
        key (std::max (a, r.lo), -depth, false);
        key (std::min (b, r.hi), -depth, true);
        if (b < duration - 0.01) key (b, 0, false);
    }
    return keys;
}

void setDucking (Store& s, const Uuid& id, bool on, std::optional<double> depth, std::optional<std::optional<Uuid>> source) {
    auto* found = findTrack (s.project, id);
    if (found == nullptr) return;
    const Track track = *found;
    const auto volumeKey = toString (AutoParam::volume);
    if (! on) {
        if (! track.duck) return;
        editTrack (s, id, [&] (Track& t) { t.duck.reset(); t.automation.erase (volumeKey); });
        return;
    }
    double d = clamp (depth.value_or (track.duck ? track.duck->depth : Duck().depth), 2.0, 24.0);
    // The track it listens to: the one asked for, else the one it already had, else every voice. Never itself.
    std::optional<Uuid> from = source ? *source : (track.duck ? track.duck->source : std::nullopt);
    if (from && (*from == id || findTrack (s.project, *from) == nullptr)) from.reset();

    s.busy = from ? "Listening to the other track" : "Listening for voice";
    s.changed();
    Store* store = &s;
    Project p = s.project;
    Path folder = s.folder;
    std::thread ([store, p, folder, from, id, d, track, volumeKey] {
        auto result = findVoice (p, folder, from);
        visage::runOnEventThread ([store, result, from, id, d, track, volumeKey, duration = p.duration] {
            auto& s = *store;
            s.busy.clear();
            if (result.regions.empty()) {
                if (from)
                    if (auto* f = findTrack (s.project, *from)) { s.say ("Nothing is heard on " + f->name + " to duck under.", true); return; }
                s.say (result.filmUnreadable
                           ? "Could not read the film's own sound to find the voice. Put the voice on a Voice-over track, or use File \xe2\x80\xba Use the Film's Own Sound first."
                           : "No voice found to duck under. It looks on Voice-over tracks, and in the film's own sound when that is turned up.", true);
                return;
            }
            auto keys = duckKeys (result.regions, d, duration);
            auto existing = track.automation.find (volumeKey);
            bool replaced = ! track.duck && existing != track.automation.end() && ! existing->second.empty();
            editTrack (s, id, [&] (Track& t) {
                Duck dk;
                dk.depth = d; dk.source = from;
                t.duck = dk;
                t.automation[volumeKey] = keys;
                t.lane = AutoParam::volume;
            });
            int count = (int) mergeRegions (result.regions, 1.1).size();
            std::string of;
            if (from) if (auto* f = findTrack (s.project, *from)) of = " of " + f->name;
            s.say (track.name + " dips " + fmt ("%.0f", d) + " dB under " + std::to_string (count) + " " + (from ? "" : "voice ") + "passage"
                   + (count == 1 ? "" : "s") + of + ". The points are in its Volume lane."
                   + (replaced ? " This replaced the volume automation that was there; Undo brings it back." : ""));
        });
    }).detach();
}

// MARK: - Master rack (Effects.swift)

void withEffect (Project& p, EffectKind kind, const std::function<void (Effect&)>& change) {
    auto r = p.effects();
    auto it = std::find_if (r.begin(), r.end(), [&] (const Effect& e) { return e.kind == kind; });
    if (it != r.end()) change (*it);
    else {
        Effect e;
        e.kind = kind;
        change (e);
        r.push_back (e);
    }
    p.setRack (r);
}

void removeEffect (Project& p, EffectKind kind) {
    auto r = p.effects();
    r.erase (std::remove_if (r.begin(), r.end(), [&] (const Effect& e) { return e.kind == kind; }), r.end());
    p.setRack (r);
}

// MARK: - Presets (SoundPresets.swift)

namespace {
using Link = SoundPreset::Link;
Link hp (float hz, float res = 0) { return { "hpas", "High-pass", { { 0, hz }, { 1, res } } }; }
Link lp (float hz, float res = 0) { return { "lpas", "Low-pass", { { 0, hz }, { 1, res } } }; }
Link peak (float hz, float q, float db) { return { "pmeq", "EQ", { { 0, hz }, { 1, q }, { 2, db } } }; }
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
Link lowShelf (float hz, float db) { return { "lshf", "Low shelf", { { 0, hz }, { 1, db } } }; }
}

const std::vector<SoundPreset>& soundPresets() {
    static const std::vector<SoundPreset> all {
        { "Phone call", "A voice on a phone line: narrow, a little gritty.", "Through a device", { hp (320), lp (3300), peak (1800, 1.2f, 5), grit (18, 3, 55) } },
        { "AM radio", "A small radio: thin, crunchy, squeezed flat.", "Through a device", { hp (450), lp (4200), grit (8, 8, 70), squeeze (-28, 6, 4) } },
        { "Walkie-talkie", "Handheld radio: very narrow and overdriven.", "Through a device", { hp (600), lp (2700), peak (1500, 2, 7), grit (30, 12, 85), squeeze (-30, 4, 3) } },
        { "Megaphone", "Shouted through a horn, with a short slap off the walls.", "Through a device", { hp (500), lp (4000), peak (1600, 2.5f, 9), grit (0, 10, 80), echo (0.09f, 12, 14, 3500) } },
        { "Laptop speaker", "No bass at all, a hard little top end.", "Through a device", { hp (380, 3), lp (9000), peak (2600, 1.5f, 4) } },
        { "Old TV", "A boxy set in the corner of the room.", "Through a device", { hp (220), lp (5200), peak (900, 1.5f, 5), grit (0, 2, 35) } },
        { "Old record", "Worn vinyl: rolled-off, midrange forward, softly distorted. Add a crackle sound on another track if you want the dust.", "Age",
          { hp (180), lp (5800), peak (1200, 1, 3), grit (0, 0, 30) } },
        { "Cassette", "Tape: dull top, thick, gently squeezed.", "Age", { hp (60), lp (7500), grit (0, 1, 25), squeeze (-24, 10, 2) } },
        { "Lo-fi", "Crushed and grainy, like a cheap sampler.", "Age", { hp (120), lp (5000), grit (42, -2, 90) } },
        { "Underwater", "Everything above a few hundred hertz is gone, with a slow wash.", "Somewhere else", { lp (520, 6), room (35, 2.2f, 0.4f) } },
        { "Behind a wall", "Next door: only the low end gets through.", "Somewhere else", { lp (700), lowShelf (160, 4) } },
        { "Far away", "Distant: less bass and top, more room than source.", "Somewhere else", { hp (250), lp (4500), room (45, 1.8f, 0.9f) } },
        { "Dream", "Soft and swimming in a long reverb.", "Somewhere else", { lp (6500), echo (0.33f, 35, 22, 3500), room (55, 4.5f, 2.2f) } },
        { "Slapback", "One quick repeat, like a tiled corridor.", "Somewhere else", { echo (0.11f, 0, 28, 7000) } },
        { "Echo", "Repeats that fade away.", "Somewhere else", { echo (0.38f, 42, 30, 4500) } },
        { "Robot", "A metallic, buzzing voice.", "Creatures and machines", { grit (0, -4, 100, 80, 62), hp (150), lp (6000) } },
        { "Monster", "Pitched far down and roughened.", "Creatures and machines", { pitch (-800), grit (0, 4, 45), lowShelf (180, 6) } },
        { "Small voice", "Pitched up: a small creature or a toy.", "Creatures and machines", { pitch (700), hp (200) } },
        { "Ghost", "Thin, pitched slightly down, lost in reverb.", "Creatures and machines", { pitch (-200), hp (400), room (70, 5, 3.5f) } },
        { "Compressor, gentle", "Evens out loud and quiet moments a little.", "Tools", { squeeze (-22, 14, 2, 0.02f, 0.15f) } },
        { "Compressor, firm", "Holds the level steady: good for voice under music.", "Tools", { squeeze (-30, 7, 5, 0.008f, 0.1f) } },
        { "Limiter", "Stops peaks from going over.", "Tools", { limit() } },
        { "Punch", "Louder and denser, for hits and impacts.", "Tools", { squeeze (-26, 8, 4, 0.03f, 0.08f), limit (3) } },
    };
    return all;
}

std::vector<std::string> presetGroups() {
    std::vector<std::string> out;
    for (auto& p : soundPresets()) if (std::find (out.begin(), out.end(), p.group) == out.end()) out.push_back (p.group);
    return out;
}

const SoundPreset* presetNamed (const std::string& n) {
    for (auto& p : soundPresets()) if (p.name == n) return &p;
    return nullptr;
}

std::optional<std::string> presetOf (const std::optional<std::vector<PluginSlot>>& slots) {
    if (slots) for (auto& s : *slots) if (s.preset) return s.preset;
    return {};
}

void applyPresetToGroup (Store& s, const Uuid& group, const SoundPreset* preset) {
    std::vector<PluginSlot> slots;
    if (preset != nullptr) {
        if (Hooks::presetSlots) slots = Hooks::presetSlots (*preset);
        else
            for (auto& link : preset->chain) {
                PluginSlot slot;
                slot.name = preset->name + ": " + link.name;
                slot.maker = "Built in";
                slot.type = fourCC ("aufx");
                slot.subtype = fourCC (link.code.c_str());
                slot.manufacturer = fourCC ("appl");
                slot.preset = preset->name;
                slots.push_back (slot);
            }
    }
    s.mutate ([&] (Project& p) {
        if (! p.groups) return;
        for (auto& g : *p.groups) if (g.id == group) { if (slots.empty()) g.plugins.reset(); else g.plugins = slots; }
    }, true);
}

} // namespace mt::mixer
