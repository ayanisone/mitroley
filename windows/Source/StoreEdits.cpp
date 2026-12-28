#include "StoreEdits.h"
#include "Engine/Plugins.h"
#include <cmath>

namespace mt::edits {

const Clip* clip (const Project& p, const Uuid& id) {
    auto l = p.locateClip (id);
    return l ? &p.tracks[(size_t) l->first].clips[(size_t) l->second] : nullptr;
}
const Track* trackOf (const Project& p, const Uuid& id) {
    auto l = p.locateClip (id);
    return l ? &p.tracks[(size_t) l->first] : nullptr;
}
const Track* track (const Project& p, const Uuid& id) {
    int i = p.trackIndex (id);
    return i >= 0 ? &p.tracks[(size_t) i] : nullptr;
}
const SceneRegion* scene (const Project& p, const Uuid& id) {
    for (auto& s : p.scenes) if (s.id == id) return &s;
    return nullptr;
}
const Space* space (const Project& p, const Uuid& id) { return p.space (id); }
const TrackGroup* group (const Project& p, const Uuid& id) { return p.group (id); }

static void apply (Store& s, bool undoable, const std::function<void (Project&)>& f) {
    if (undoable) s.mutate (f); else s.live (f);
}

void clip (Store& s, const Uuid& id, const std::function<void (Clip&)>& f, bool undoable) {
    apply (s, undoable, [&] (Project& p) { if (auto l = p.locateClip (id)) f (p.tracks[(size_t) l->first].clips[(size_t) l->second]); });
}
void track (Store& s, const Uuid& id, const std::function<void (Track&)>& f, bool undoable) {
    apply (s, undoable, [&] (Project& p) { int i = p.trackIndex (id); if (i >= 0) f (p.tracks[(size_t) i]); });
}
void scene (Store& s, const Uuid& id, const std::function<void (SceneRegion&)>& f, bool undoable) {
    apply (s, undoable, [&] (Project& p) { for (auto& x : p.scenes) if (x.id == id) f (x); });
}
void space (Store& s, const Uuid& id, const std::function<void (Space&)>& f, bool undoable) {
    apply (s, undoable, [&] (Project& p) { for (auto& x : p.spaces) if (x.id == id) f (x); });
}
void music (Store& s, const std::function<void (MusicOptions&)>& f, bool undoable) {
    apply (s, undoable, [&] (Project& p) { auto o = p.music.value_or (MusicOptions {}); f (o); p.music = o; });
}
void voice (Store& s, const std::function<void (VoiceSettings&)>& f, bool undoable) {
    apply (s, undoable, [&] (Project& p) { auto v = p.voice.value_or (VoiceSettings {}); f (v); p.voice = v; });
}

Uuid addSpace (Store& s, const SpaceTemplate& t) {
    if (auto* existing = s.project.spaceNamed (t.name)) return existing->id;
    Space sp = t.space;
    sp.id = newId();
    s.mutate ([&] (Project& p) { p.spaces.push_back (sp); });
    return sp.id;
}

void setCrossfadeLength (Store& s, const Uuid& a, const Uuid& b, double length, bool live) {
    auto* t = trackOf (s.project, a);
    if (! t) return;
    auto x = t->crossfade (a);
    if (! x || x->a.id != a || x->b.id != b) return;
    auto fit = x->fitted (length, x->centre());
    if (! fit) return;
    auto pair = x->applied (fit->first, fit->second);
    auto put = [pair] (Project& p) {
        for (auto* c : { &pair.first, &pair.second })
            if (auto l = p.locateClip (c->id)) p.tracks[(size_t) l->first].clips[(size_t) l->second] = *c;
    };
    if (live) s.live (put); else s.mutate (put);
}

std::optional<std::string> presetOf (const Track& t) {
    if (t.plugins) for (auto& p : *t.plugins) if (p.preset) return p.preset;
    return {};
}

void applyPreset (Store& s, const Uuid& id, const std::string& name) {
    s.capturePluginStates();
    auto* preset = name.empty() ? nullptr : SoundPreset::named (name);
    track (s, id, [preset] (Track& t) { mt::applyPreset (preset, t); });
}

void setPluginBypass (Store& s, const Uuid& id, const Uuid& slot, bool bypass) {
    s.capturePluginStates();
    track (s, id, [&] (Track& t) { if (t.plugins) for (auto& p : *t.plugins) if (p.id == slot) p.bypass = bypass; });
}

void removePlugin (Store& s, const Uuid& id, const Uuid& slot) {
    s.capturePluginStates();
    track (s, id, [&] (Track& t) {
        if (! t.plugins) return;
        std::erase_if (*t.plugins, [&] (const PluginSlot& p) { return p.id == slot; });
        if (t.plugins->empty()) t.plugins.reset();
    });
}

void setDuckDepth (Store& s, const Uuid& id, double v) {
    auto* t0 = track (s.project, id);
    if (! t0 || ! t0->duck) return;
    double old = t0->duck->depth;
    s.live ([&] (Project& p) {
        int i = p.trackIndex (id);
        if (i < 0) return;
        auto& t = p.tracks[(size_t) i];
        if (t.duck) t.duck->depth = v;
        auto it = t.automation.find (toString (AutoParam::volume));
        if (it != t.automation.end())
            for (auto& k : it->second) if (std::abs (k.value + old) < 0.01) k.value = -v;
    });
}

void setVoiceDistance (Store& s, const Uuid& id, double v) {
    track (s, id, [v] (Track& t) {
        if (v < 0.01) t.distance.reset(); else t.distance = v;
        t.volume = -14 * v;
        t.highCut = 20000 * std::pow (2500.0 / 20000, v);
        if (t.spaceMode != SpaceMode::dry) t.send = std::min (1.0, 0.25 + 0.75 * v);
    }, false);
}

const std::vector<VoiceFilter>& voiceFilters() {
    static const std::vector<VoiceFilter> f { { "None", 20, 20000 }, { "Phone", 300, 3400 }, { "Radio", 500, 5000 },
                                              { "Behind a wall", 20, 1100 }, { "Thin", 450, 20000 }, { "Warm", 20, 6500 } };
    return f;
}

} // namespace mt::edits
