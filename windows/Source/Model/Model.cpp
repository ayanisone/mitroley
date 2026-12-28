#include "Model.h"

namespace mt {


// MARK: - Enums

#define MT_ENUM_STRINGS(Type, ...) \
    static const std::vector<std::pair<Type, const char*>>& names##Type() { static const std::vector<std::pair<Type, const char*>> v { __VA_ARGS__ }; return v; } \
    std::string toString (Type t) { for (auto& [k, s] : names##Type()) if (k == t) return s; return {}; }

MT_ENUM_STRINGS (TrackKind, { TrackKind::ambience, "ambience" }, { TrackKind::foley, "foley" }, { TrackKind::fx, "fx" }, { TrackKind::music, "music" }, { TrackKind::dialogue, "dialogue" })
TrackKind trackKindFrom (const std::string& s) { for (auto& [k, n] : namesTrackKind()) if (s == n) return k; return TrackKind::fx; }
const std::vector<TrackKind>& allTrackKinds() { static const std::vector<TrackKind> v { TrackKind::ambience, TrackKind::foley, TrackKind::fx, TrackKind::music, TrackKind::dialogue }; return v; }
std::string title (TrackKind k) {
    switch (k) { case TrackKind::ambience: return "Ambience"; case TrackKind::foley: return "Foley"; case TrackKind::fx: return "FX";
                 case TrackKind::music: return "Music"; case TrackKind::dialogue: return "Dialogue"; }
    return {};
}

MT_ENUM_STRINGS (SpaceMode, { SpaceMode::follow, "follow" }, { SpaceMode::fixed, "fixed" }, { SpaceMode::dry, "dry" })
SpaceMode spaceModeFrom (const std::string& s) { for (auto& [k, n] : namesSpaceMode()) if (s == n) return k; return SpaceMode::follow; }
std::string title (SpaceMode m) {
    switch (m) { case SpaceMode::follow: return "Follows scene"; case SpaceMode::fixed: return "Fixed space"; case SpaceMode::dry: return "Dry"; }
    return {};
}

MT_ENUM_STRINGS (AutoParam, { AutoParam::volume, "volume" }, { AutoParam::highCut, "highCut" }, { AutoParam::lowCut, "lowCut" },
                 { AutoParam::send, "send" }, { AutoParam::x, "x" }, { AutoParam::y, "y" }, { AutoParam::z, "z" })
std::optional<AutoParam> autoParamFrom (const std::string& s) { for (auto& [k, n] : namesAutoParam()) if (s == n) return k; return {}; }
const std::vector<AutoParam>& allAutoParams() { static const std::vector<AutoParam> v { AutoParam::volume, AutoParam::highCut, AutoParam::lowCut, AutoParam::send, AutoParam::x, AutoParam::y, AutoParam::z }; return v; }
std::string title (AutoParam p) {
    switch (p) {
        case AutoParam::volume: return "Volume"; case AutoParam::highCut: return "Muffle"; case AutoParam::lowCut: return "Low cut";
        case AutoParam::send: return "Space amount"; case AutoParam::x: return std::string ("Left\xe2\x80\x93Right");
        case AutoParam::y: return std::string ("Back\xe2\x80\x93" "Front"); case AutoParam::z: return "Height";
    }
    return {};
}
Range range (AutoParam p) {
    switch (p) {
        case AutoParam::volume: return { -36, 12 }; case AutoParam::highCut: return { 200, 20000 }; case AutoParam::lowCut: return { 20, 2000 };
        case AutoParam::send: return { 0, 1 }; case AutoParam::x: case AutoParam::y: return { -1, 1 }; case AutoParam::z: return { 0, 1 };
    }
    return { 0, 1 };
}
bool isLog (AutoParam p) { return p == AutoParam::highCut || p == AutoParam::lowCut; }
std::string format (AutoParam p, double v) {
    switch (p) {
        case AutoParam::volume: return fmt ("%+.1f dB", v);
        case AutoParam::highCut: return v >= 19000 ? "Open" : (v >= 1000 ? fmt ("%.1f kHz", v / 1000) : fmt ("%.0f Hz", v));
        case AutoParam::lowCut: return v <= 25 ? "Off" : fmt ("%.0f Hz", v);
        case AutoParam::send: return fmt ("%.0f%%", v * 100);
        default: return fmt ("%.2f", v);
    }
}
double unit (AutoParam p, double v) {
    auto r = range (p);
    if (isLog (p)) return (std::log (v) - std::log (r.lo)) / (std::log (r.hi) - std::log (r.lo));
    return (v - r.lo) / r.length();
}
double valueAtUnit (AutoParam p, double u) {
    auto r = range (p);
    double c = clamp (u, 0.0, 1.0);
    if (isLog (p)) return std::exp (std::log (r.lo) + c * (std::log (r.hi) - std::log (r.lo)));
    return r.lo + c * r.length();
}

MT_ENUM_STRINGS (ReverbKind, { ReverbKind::smallRoom, "smallRoom" }, { ReverbKind::mediumRoom, "mediumRoom" }, { ReverbKind::largeRoom, "largeRoom" },
                 { ReverbKind::mediumChamber, "mediumChamber" }, { ReverbKind::largeChamber, "largeChamber" }, { ReverbKind::mediumHall, "mediumHall" },
                 { ReverbKind::largeHall, "largeHall" }, { ReverbKind::plate, "plate" }, { ReverbKind::cathedral, "cathedral" })
ReverbKind reverbKindFrom (const std::string& s) { for (auto& [k, n] : namesReverbKind()) if (s == n) return k; return ReverbKind::mediumRoom; }
const std::vector<ReverbKind>& allReverbKinds() { static std::vector<ReverbKind> v; if (v.empty()) for (auto& [k, n] : namesReverbKind()) v.push_back (k); return v; }
std::string title (ReverbKind k) {
    switch (k) {
        case ReverbKind::smallRoom: return "Small room"; case ReverbKind::mediumRoom: return "Medium room"; case ReverbKind::largeRoom: return "Large room";
        case ReverbKind::mediumChamber: return "Chamber"; case ReverbKind::largeChamber: return "Large chamber"; case ReverbKind::mediumHall: return "Hall";
        case ReverbKind::largeHall: return "Large hall"; case ReverbKind::plate: return "Plate"; case ReverbKind::cathedral: return "Cathedral";
    }
    return {};
}

MT_ENUM_STRINGS (FadeShape, { FadeShape::equalPower, "equalPower" }, { FadeShape::linear, "linear" }, { FadeShape::sCurve, "sCurve" },
                 { FadeShape::slow, "slow" }, { FadeShape::fast, "fast" })
FadeShape bentShape (FadeShape s, double points) {
    static const FadeShape byRise[] = { FadeShape::slow, FadeShape::sCurve, FadeShape::linear, FadeShape::equalPower, FadeShape::fast };
    int i = 3;
    for (int k = 0; k < 5; ++k) if (byRise[k] == s) i = k;
    return byRise[std::clamp (i + (int) std::lround (points / 18), 0, 4)];
}
FadeShape fadeShapeFrom (const std::string& s) { for (auto& [k, n] : namesFadeShape()) if (s == n) return k; return FadeShape::equalPower; }
std::string title (FadeShape s) {
    switch (s) { case FadeShape::equalPower: return "Equal power"; case FadeShape::linear: return "Linear"; case FadeShape::sCurve: return "S-curve";
                 case FadeShape::slow: return "Slow start"; case FadeShape::fast: return "Fast start"; }
    return {};
}

MT_ENUM_STRINGS (EffectKind, { EffectKind::compressor, "compressor" }, { EffectKind::limiter, "limiter" }, { EffectKind::surroundReverb, "surroundReverb" },
                 { EffectKind::trims, "trims" }, { EffectKind::loudness, "loudness" })
EffectKind effectKindFrom (const std::string& s) { for (auto& [k, n] : namesEffectKind()) if (s == n) return k; return EffectKind::compressor; }
const std::vector<EffectKind>& allEffectKinds() { static const std::vector<EffectKind> v { EffectKind::compressor, EffectKind::limiter, EffectKind::surroundReverb, EffectKind::trims, EffectKind::loudness }; return v; }
std::string title (EffectKind k) {
    switch (k) { case EffectKind::compressor: return "Compressor"; case EffectKind::limiter: return "Limiter"; case EffectKind::surroundReverb: return "Surround reverb";
                 case EffectKind::trims: return "Fold-down trims"; case EffectKind::loudness: return "Loudness meter"; }
    return {};
}
std::string detail (EffectKind k) {
    switch (k) {
        case EffectKind::compressor: return "Evens out levels. Linked across every channel: it listens to the loudest one and turns all of them down together, so the image never moves.";
        case EffectKind::limiter: return "Stops peaks at a true-peak ceiling on every channel, linked the same way. Also holds the 5.1 and stereo fold-downs under the ceiling.";
        case EffectKind::surroundReverb: return "In surround exports, gives the side, rear and height speakers their own decorrelated copy of each space's reverb, so the room wraps around the listener. Without it, they play the same reverb as the front.";
        case EffectKind::trims: return "How loud the surrounds and heights are when the 7.1.4 mix is folded to 5.1, stereo or laptop and phone. The 7.1.4 itself is not changed.";
        case EffectKind::loudness: return "Momentary, short-term and integrated loudness and true peak of what is playing, and a measurement of the full mix in every format. Changes nothing in the sound.";
    }
    return {};
}
const std::vector<EffectParam>& params (EffectKind k) {
    static const std::vector<EffectParam> comp { { "threshold", "Threshold", { -48, 0 }, -18, false, "%.1f dB" }, { "ratio", "Ratio", { 1, 12 }, 3, false, "%.1f : 1" },
                                                  { "attack", "Attack", { 0.5, 120 }, 10, true, "%.0f ms" }, { "release", "Release", { 20, 1200 }, 150, true, "%.0f ms" },
                                                  { "makeup", "Make-up", { 0, 18 }, 0, false, "%+.1f dB" } };
    static const std::vector<EffectParam> lim { { "ceiling", "Ceiling", { -6, 0 }, -1, false, "%.1f dBTP" }, { "release", "Release", { 20, 800 }, 120, true, "%.0f ms" } };
    static const std::vector<EffectParam> spread { { "spread", "Spread", { 0, 1 }, 1, false, "%.0f%%", 100 } };
    static const std::vector<EffectParam> trims { { "surround", "Surrounds", { -12, 6 }, 0, false, "%+.1f dB" }, { "height", "Heights", { -12, 6 }, 0, false, "%+.1f dB" } };
    static const std::vector<EffectParam> loud { { "target", "Target", { -30, -8 }, -14, false, "%.0f LUFS" } };
    switch (k) { case EffectKind::compressor: return comp; case EffectKind::limiter: return lim; case EffectKind::surroundReverb: return spread;
                 case EffectKind::trims: return trims; case EffectKind::loudness: return loud; }
    return comp;
}
double Effect::value (const std::string& key) const {
    if (auto it = values.find (key); it != values.end()) return it->second;
    for (auto& p : params (kind)) if (p.key == key) return p.fallback;
    return 0;
}

std::string toString (MixFormat f) {
    switch (f) { case MixFormat::atmos714: return "7.1.4"; case MixFormat::surround51: return "5.1"; case MixFormat::binaural: return "binaural"; case MixFormat::stereo: return "stereo"; }
    return {};
}
std::optional<MixFormat> mixFormatFrom (const std::string& s) {
    for (auto f : { MixFormat::atmos714, MixFormat::surround51, MixFormat::binaural, MixFormat::stereo }) if (toString (f) == s) return f;
    return {};
}
std::string title (MixFormat f) {
    switch (f) { case MixFormat::atmos714: return "7.1.4"; case MixFormat::surround51: return "5.1"; case MixFormat::binaural: return "Binaural"; case MixFormat::stereo: return "Stereo"; }
    return {};
}
std::string detail (MixFormat f) {
    switch (f) {
        case MixFormat::atmos714: return "Twelve speakers with height. The master every other format is folded from";
        case MixFormat::surround51: return "Six speakers, no height";
        case MixFormat::binaural: return "Headphones, with sounds placed around the head";
        case MixFormat::stereo: return "Two speakers, left and right only";
    }
    return {};
}
std::vector<int> channels (MixFormat f) {
    switch (f) { case MixFormat::atmos714: return { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }; case MixFormat::surround51: return { 0, 1, 2, 3, 6, 7 }; default: return { 0, 1 }; }
}
std::vector<double> fold (MixFormat f, std::vector<double> p) {
    auto o = p;
    switch (f) {
        case MixFormat::atmos714: break;
        case MixFormat::surround51:
            o[0] += p[8] / 2; o[1] += p[9] / 2;
            o[6] += (p[4] + p[10]) / 2; o[7] += (p[5] + p[11]) / 2;
            for (int c : { 4, 5, 8, 9, 10, 11 }) o[(size_t) c] = 0;
            break;
        case MixFormat::binaural: case MixFormat::stereo:
            o[0] += p[2] / 2 + (p[6] + p[4] / 2 + p[10] / 2) / 2 + p[8] / 2;
            o[1] += p[2] / 2 + (p[7] + p[5] / 2 + p[11] / 2) / 2 + p[9] / 2;
            for (size_t c = 2; c < 12; ++c) o[c] = 0;
            break;
    }
    return o;
}

uint32_t fourCC (const char* s) { return ((uint32_t) (uint8_t) s[0] << 24) | ((uint32_t) (uint8_t) s[1] << 16) | ((uint32_t) (uint8_t) s[2] << 8) | (uint32_t) (uint8_t) s[3]; }
std::string fourCCString (uint32_t c) {
    char s[5] = { (char) (c >> 24), (char) (c >> 16), (char) (c >> 8), (char) c, 0 };
    return std::string (s);
}

// MARK: - Spaces

static SpaceTemplate makeT (const char* name, double hue, ReverbKind r, double wet, double tone, double echo, double echoTime, double echoFeedback,
                            double muffle, double dryTrim, const char* ambience) {
    Space s; s.name = name; s.hue = hue; s.reverb = r; s.wet = wet; s.tone = tone; s.echo = echo; s.echoTime = echoTime; s.echoFeedback = echoFeedback;
    s.muffle = muffle; s.dryTrim = dryTrim; s.ambiencePrompt = ambience;
    return { name, s };
}

const std::vector<SpaceTemplate>& SpaceTemplate::all() {
    using R = ReverbKind;
    static const std::vector<SpaceTemplate> v {
        makeT ("Open Air", 0.33, R::plate, 0.03, 6000, 0, 0.18, 0.3, 20000, 0, "quiet outdoor air, faint distant birds, light breeze"),
        makeT ("Street", 0.58, R::largeRoom, 0.08, 5000, 0.06, 0.11, 0.1, 20000, 0, "city street ambience, distant traffic, occasional passers-by"),
        makeT ("Forest", 0.38, R::mediumHall, 0.10, 4500, 0.05, 0.14, 0.15, 20000, 0, "forest ambience, birdsong, leaves rustling in a soft wind"),
        makeT ("Small Room", 0.08, R::smallRoom, 0.14, 8000, 0, 0.18, 0.3, 20000, 0, "quiet small room tone, faint electrical hum"),
        makeT ("Living Room", 0.10, R::mediumRoom, 0.16, 6500, 0, 0.18, 0.3, 20000, 0, "soft furnished living room tone, a clock ticking, muffled outside world"),
        makeT ("Dining Room", 0.05, R::mediumRoom, 0.24, 9500, 0, 0.18, 0.3, 20000, 0, "dining room tone, hard floors and walls, faint fridge hum from the kitchen"),
        makeT ("Kitchen", 0.14, R::smallRoom, 0.26, 12000, 0, 0.18, 0.3, 20000, 0, "kitchen room tone, refrigerator hum, hard tiled surfaces"),
        makeT ("Bathroom", 0.52, R::smallRoom, 0.42, 14000, 0, 0.18, 0.3, 20000, 0, "tiled bathroom tone, a tap dripping, extractor fan hum"),
        makeT ("Hallway", 0.62, R::mediumChamber, 0.30, 8000, 0, 0.18, 0.3, 20000, 0, "empty corridor tone, faint air conditioning"),
        makeT ("Large Hall", 0.70, R::largeHall, 0.36, 8500, 0, 0.18, 0.3, 20000, 0, "large empty hall room tone, vast quiet air"),
        makeT ("Cathedral", 0.76, R::cathedral, 0.48, 7000, 0, 0.18, 0.3, 20000, 0, "cathedral interior, huge reverberant silence, distant footsteps"),
        makeT ("Cave", 0.80, R::cathedral, 0.45, 4200, 0.28, 0.19, 0.38, 20000, 0, "deep cave ambience, water dripping with long echoes, low rumbling air"),
        makeT ("Tunnel", 0.66, R::largeChamber, 0.40, 5200, 0.22, 0.12, 0.45, 20000, 0, "concrete tunnel ambience, low air movement, distant resonant drone"),
        makeT ("Car Interior", 0.92, R::smallRoom, 0.07, 3500, 0, 0.18, 0.3, 9000, 0, "car interior, steady engine and road noise, muffled outside"),
        makeT ("Next Room", 0.97, R::mediumRoom, 0.12, 2500, 0, 0.18, 0.3, 1100, -7, "muffled sounds through a wall"),
        makeT ("Underwater", 0.55, R::largeChamber, 0.30, 1500, 0, 0.18, 0.3, 650, -3, "underwater ambience, deep muffled rumble, bubbles"),
    };
    return v;
}

const SpaceTemplate* SpaceTemplate::named (const std::string& n) {
    auto key = removeChars (lower (n), " _");
    for (auto& t : all()) if (removeChars (lower (t.name), " ") == key) return &t;
    return nullptr;
}

// MARK: - Clips

const Take* Clip::take() const {
    if (activeTake >= 0 && activeTake < (int) takes.size()) return &takes[(size_t) activeTake];
    return takes.empty() ? nullptr : &takes.front();
}
double Clip::spareAfter() const {
    if (loop) return std::numeric_limits<double>::infinity();
    auto* t = take();
    if (! t) return 0;
    return std::max (0.0, (t->duration - offset) / speed() - duration);
}
double Clip::spareBefore() const { return loop ? std::numeric_limits<double>::infinity() : std::max (0.0, offset / speed()); }
void Clip::setStart (double s) {
    double delta = s - start;
    start = s;
    duration -= delta;
    double off = offset + delta * speed();
    if (loop) if (auto* t = take(); t && t->duration > 0) { off = std::fmod (off, t->duration); if (off < 0) off += t->duration; }
    offset = std::max (0.0, off);
}
std::optional<Clip::StretchSource> Clip::stretchSource() const {
    auto stretched = [] (const Take& t) { return t.file.find ("/stretch-") != std::string::npos || t.file.find ("\\stretch-") != std::string::npos; };
    if (activeTake < 0 || activeTake >= (int) takes.size() || ! stretched (takes[(size_t) activeTake])) return {};
    const Take& t = takes[(size_t) activeTake];
    // Recorded with the stretch when it was made.
    if (t.stretchOf && t.stretchBy && *t.stretchBy > 0)
        for (size_t i = 0; i < takes.size(); ++i)
            if (takes[i].file == *t.stretchOf) return StretchSource { (int) i, *t.stretchBy };
    // A stretch made before that was recorded: with one other take there is no doubt, otherwise the nearest earlier one.
    std::vector<int> others;
    for (int i = 0; i < (int) takes.size(); ++i)
        if (i != activeTake && ! stretched (takes[(size_t) i]) && takes[(size_t) i].duration > 0) others.push_back (i);
    std::optional<int> pick;
    if (others.size() == 1) pick = others.front();
    else for (int i : others) if (i < activeTake) pick = i;
    if (! pick || t.duration <= 0) return {};
    return StretchSource { *pick, t.duration / takes[(size_t) *pick].duration };
}

double Crossfade::latestEnd() const { return std::min (a.end() + a.spareAfter(), b.end() - 0.01); }
double Crossfade::earliestStart() const { return std::max ({ 0.0, a.start + 0.01, b.start - b.spareBefore() }); }
std::optional<std::pair<double, double>> Crossfade::fitted (double target, double m) const {
    double hi = latestEnd(), lo = earliestStart();
    double o = std::min (std::max (0.0, target), hi - lo);
    if (! (o >= 0.005)) return {};
    double s = m - o / 2, e = m + o / 2;
    if (e > hi) { e = hi; s = hi - o; }
    if (s < lo) { s = lo; e = lo + o; }
    return std::make_pair (s, e);
}
std::pair<Clip, Clip> Crossfade::applied (double bStart, double aEnd, std::optional<FadeShape> shape) const {
    Clip na = a, nb = b;
    double o = std::max (0.0, aEnd - bStart);
    na.duration = aEnd - na.start;
    nb.setStart (bStart);
    na.fadeOut = o; nb.fadeIn = o;
    na.fadeIn = std::min (na.fadeIn, std::max (0.0, na.duration - o));
    nb.fadeOut = std::min (nb.fadeOut, std::max (0.0, nb.duration - o));
    if (shape) { na.fadeOutShape = *shape; nb.fadeInShape = *shape; }
    return { na, nb };
}

void crossfadeOverlaps (Project& p, const Uuid& id) {
    auto l = p.locateClip (id);
    if (! l) return;
    for (auto& x : p.tracks[(size_t) l->first].crossfades()) {
        if (! ((x.a.id == id || x.b.id == id) && x.length() > 0.005)) continue;
        auto [na, nb] = x.applied (x.start(), x.end());
        if (auto la = p.locateClip (na.id)) p.tracks[(size_t) la->first].clips[(size_t) la->second] = na;
        if (auto lb = p.locateClip (nb.id)) p.tracks[(size_t) lb->first].clips[(size_t) lb->second] = nb;
    }
}

bool cutAway (Clip& c, double t) {
    if (! (t > c.start + 0.01 && t < c.end() - 0.01)) return false;
    if (t - c.start < c.end() - t) { c.setStart (t); c.fadeIn = std::min (c.fadeIn, 0.01); }
    else { c.duration = t - c.start; c.fadeOut = std::min (c.fadeOut, 0.01); }
    c.fadeIn = std::min (c.fadeIn, c.duration);
    c.fadeOut = std::min (c.fadeOut, std::max (0.0, c.duration - c.fadeIn));
    return true;
}

// MARK: - Tracks

const std::vector<Keyframe>& Track::keys (AutoParam p) const {
    static const std::vector<Keyframe> none;
    auto it = automation.find (toString (p));
    return it == automation.end() ? none : it->second;
}

std::vector<Crossfade> Track::crossfades() const {
    auto sorted = clips;
    std::stable_sort (sorted.begin(), sorted.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    std::vector<Crossfade> out;
    for (size_t i = 0; i < sorted.size(); ++i) {
        auto& a = sorted[i];
        for (size_t j = i + 1; j < sorted.size(); ++j) {
            auto& b = sorted[j];
            if (b.start >= a.end() - 1e-6) break;
            if (b.start > a.start && a.end() < b.end()) out.push_back ({ a, b });
        }
    }
    std::stable_sort (out.begin(), out.end(), [] (auto& x, auto& y) { return x.start() < y.start(); });
    return out;
}

std::optional<Crossfade> Track::crossfade (const Uuid& clipId) const {
    const auto& id = clipId;
    auto all = crossfades();
    for (auto& x : all) if (x.a.id == id) return x;
    for (auto& x : all) if (x.b.id == id) return x;
    return {};
}

std::optional<Crossfade> Track::crossfadePartner (const Uuid& clipId) const {
    const auto& id = clipId;
    if (auto x = crossfade (id)) return x;
    const Clip* c = nullptr;
    for (auto& k : clips) if (k.id == id) c = &k;
    if (! c) return {};
    const double reach = 0.05;
    const Clip* next = nullptr;
    for (auto& k : clips)
        if (k.id != id && k.start > c->start && k.end() > c->end() && std::abs (k.start - c->end()) <= reach)
            if (! next || std::abs (k.start - c->end()) < std::abs (next->start - c->end())) next = &k;
    if (next) return Crossfade { *c, *next };
    const Clip* prev = nullptr;
    for (auto& k : clips)
        if (k.id != id && k.start < c->start && k.end() < c->end() && std::abs (c->start - k.end()) <= reach)
            if (! prev || std::abs (c->start - k.end()) < std::abs (c->start - prev->end())) prev = &k;
    if (prev) return Crossfade { *prev, *c };
    return {};
}

void Track::remove (double a, double b) {
    if (! (b - a > 0.001)) return;
    std::vector<Clip> out;
    for (auto& c : clips) {
        if (c.end() <= a || c.start >= b) { out.push_back (c); continue; }
        double source = c.take() ? c.take()->duration : 0;
        auto tail = [&] (const Clip& k) {
            Clip t = k;
            double delta = b - k.start;
            t.start = b;
            t.duration = k.end() - b;
            t.offset = k.offset + delta * k.speed();
            if (k.loop && source > 0) t.offset = std::fmod (t.offset, source);
            t.fadeIn = std::min (k.fadeIn, 0.01);
            return t;
        };
        if (c.start < a) {
            Clip head = c;
            head.duration = a - c.start;
            head.fadeOut = std::min (c.fadeOut, 0.01);
            out.push_back (head);
            if (c.end() > b) { auto t = tail (c); t.id = newId(); t.raw = Json(); out.push_back (t); }
        } else if (c.end() > b) {
            out.push_back (tail (c));
        }
    }
    clips = out;
}

std::string TimelineRow::id() const {
    if (isGroup) return "g-" + group->id + "-" + first;
    return track->id;
}

// MARK: - Project

double Project::extent() const {
    double m = duration;
    for (auto& t : tracks) for (auto& c : t.clips) m = std::max (m, c.start + c.duration);
    return m;
}
std::optional<Range> Project::loopRange() const {
    if (! loopStart || ! loopEnd || ! (*loopEnd - *loopStart > 0.05)) return {};
    return Range { *loopStart, *loopEnd };
}

Project Project::starter() {
    Project p;
    auto def = std::string(); // the default format for new sessions lives in the app settings
    Track a; a.name = "Ambience"; a.kind = TrackKind::ambience;
    Track f; f.name = "Foley"; f.kind = TrackKind::foley; f.spatial = true;
    Track x; x.name = "FX"; x.kind = TrackKind::fx; x.spatial = true;
    p.tracks = { a, f, x };
    return p;
}

const Space* Project::space (const std::optional<Uuid>& id) const {
    if (! id) return nullptr;
    for (auto& s : spaces) if (s.id == *id) return &s;
    return nullptr;
}
const Space* Project::spaceNamed (const std::string& n) const {
    for (auto& s : spaces) if (equalsIgnoringCase (s.name, n)) return &s;
    return nullptr;
}
int Project::trackIndex (const Uuid& id) const {
    for (size_t i = 0; i < tracks.size(); ++i) if (tracks[i].id == id) return (int) i;
    return -1;
}
std::optional<std::pair<int, int>> Project::locateClip (const Uuid& id) const {
    for (size_t t = 0; t < tracks.size(); ++t)
        for (size_t c = 0; c < tracks[t].clips.size(); ++c)
            if (tracks[t].clips[c].id == id) return std::make_pair ((int) t, (int) c);
    return {};
}
const SceneRegion* Project::sceneAt (double t) const {
    for (auto& s : scenes) if (t >= s.start && t < s.end) return &s;
    return nullptr;
}
const TrackGroup* Project::group (const std::optional<Uuid>& id) const {
    if (! id || ! groups) return nullptr;
    for (auto& g : *groups) if (g.id == *id) return &g;
    return nullptr;
}
bool Project::anySolo() const {
    for (auto& t : tracks) if (t.solo) return true;
    if (groups)
        for (auto& g : *groups)
            if (g.solo) for (auto& t : tracks) if (t.groupID && *t.groupID == g.id) return true;
    return false;
}
std::vector<TimelineRow> Project::rows() const {
    std::vector<TimelineRow> out;
    std::optional<Uuid> last;
    for (auto& t : tracks) {
        auto* g = group (t.groupID);
        if (g && (! last || *last != g->id)) out.push_back ({ true, g, nullptr, t.id });
        if (g) last = g->id; else last.reset();
        if (! g || ! g->collapsed) out.push_back ({ false, nullptr, &t, {} });
    }
    return out;
}
void Project::tidyGroups() {
    std::set<Uuid> known;
    if (groups) for (auto& g : *groups) known.insert (g.id);
    for (auto& t : tracks) if (t.groupID && ! known.count (*t.groupID)) t.groupID.reset();
    std::vector<Track> out;
    std::set<Uuid> done;
    for (auto& t : tracks) {
        if (! t.groupID) { out.push_back (t); continue; }
        if (done.insert (*t.groupID).second)
            for (auto& u : tracks) if (u.groupID == t.groupID) out.push_back (u);
    }
    tracks = out;
    if (groups) {
        std::vector<TrackGroup> keep;
        for (auto& g : *groups) for (auto& t : tracks) if (t.groupID == g.id) { keep.push_back (g); break; }
        groups = keep;
        if (groups->empty()) groups.reset();
    }
}

// MARK: - Mix maths

static double smoothStep (double x) { double c = clamp (x, 0.0, 1.0); return c * c * (3 - 2 * c); }

std::optional<double> interpolate (const std::vector<Keyframe>& keys, double t, bool isLogScale) {
    if (keys.empty()) return {};
    auto& first = keys.front();
    if (keys.size() == 1 || t <= first.time) return first.value;
    auto& last = keys.back();
    if (t >= last.time) return last.value;
    for (size_t i = 1; i < keys.size(); ++i) {
        if (! (t <= keys[i].time)) continue;
        auto& a = keys[i - 1]; auto& b = keys[i];
        if (a.curve && *a.curve == "hold") return a.value;
        double f = b.time > a.time ? (t - a.time) / (b.time - a.time) : 1;
        if (a.curve && *a.curve == "smooth") f = f * f * (3 - 2 * f);
        // A bent stretch: a power curve, so it is smooth, never overshoots, and passes through both keyframes.
        if (a.bend && std::abs (*a.bend) > 0.001) {
            double power = 1 / std::max (0.03, 1 - std::min (0.97, std::abs (*a.bend)));
            f = *a.bend > 0 ? std::pow (f, power) : 1 - std::pow (1 - f, power);
        }
        if (isLogScale && a.value > 0 && b.value > 0) return std::exp (std::log (a.value) + f * (std::log (b.value) - std::log (a.value)));
        return a.value + f * (b.value - a.value);
    }
    return last.value;
}

std::vector<std::pair<const SceneRegion*, double>> Project::sceneWeights (double t) const {
    std::vector<const SceneRegion*> s;
    for (auto& sc : scenes) s.push_back (&sc);
    std::stable_sort (s.begin(), s.end(), [] (auto* a, auto* b) { return a->start < b->start; });
    std::vector<std::pair<const SceneRegion*, double>> out;
    for (size_t i = 0; i < s.size(); ++i) {
        auto& sc = *s[i];
        bool hasPrev = i > 0 && std::abs (s[i - 1]->end - sc.start) < 0.05;
        bool hasNext = i + 1 < s.size() && std::abs (s[i + 1]->start - sc.end) < 0.05;
        double w = 1;
        if (hasPrev) { double d = std::max (0.02, sc.transition); w *= smoothStep ((t - (sc.start - d / 2)) / d); }
        else if (t < sc.start) w = 0;
        if (hasNext) { double d = std::max (0.02, s[i + 1]->transition); w *= 1 - smoothStep ((t - (sc.end - d / 2)) / d); }
        else if (t > sc.end) w = 0;
        if (w > 0.0005) out.push_back ({ &sc, w });
    }
    return out;
}

TrackMix Project::mix (const Track& track, double t, bool solo) const {
    TrackMix m;
    auto* g = group (track.groupID);
    double db = track.volume + (g ? g->volume : 0) + masterVolume.value_or (0) + interpolate (track.keys (AutoParam::volume), t).value_or (0);
    double sendAmount = clamp (interpolate (track.keys (AutoParam::send), t).value_or (track.send), 0.0, 1.0);
    double cut = interpolate (track.keys (AutoParam::highCut), t, true).value_or (track.highCut);
    m.lowCut = interpolate (track.keys (AutoParam::lowCut), t, true).value_or (track.lowCut);
    m.pan = track.spatial ? track.pan : interpolate (track.keys (AutoParam::x), t).value_or (track.pan);
    m.position = { interpolate (track.keys (AutoParam::x), t).value_or (track.position.x),
                   interpolate (track.keys (AutoParam::y), t).value_or (track.position.y),
                   interpolate (track.keys (AutoParam::z), t).value_or (track.position.z) };

    std::vector<std::pair<const Space*, double>> active;
    switch (track.spaceMode) {
        case SpaceMode::dry: break;
        case SpaceMode::fixed: if (auto* sp = space (track.fixedSpace)) active.push_back ({ sp, 1 }); break;
        case SpaceMode::follow:
            for (auto& [sc, w] : sceneWeights (t)) if (auto* sp = space (sc->spaceID)) active.push_back ({ sp, w });
            break;
    }
    double logMuffle = 0, trim = 0, total = 0;
    for (auto& [sp, w] : active) {
        m.sends[sp->id] += w * sp->wet * sendAmount;
        logMuffle += w * std::log (sp->muffle);
        trim += w * sp->dryTrim;
        total += w;
    }
    if (total > 0) {
        double rest = std::max (0.0, 1 - total);
        double muffle = std::exp (logMuffle + rest * std::log (20000.0));
        double applied = std::exp (std::log (20000.0) + sendAmount * (std::log (muffle) - std::log (20000.0)));
        cut = std::min (cut, applied);
        db += trim * sendAmount;
    }
    m.highCut = std::min (20000.0, std::max (120.0, cut));
    bool audible = ! track.mute && ! (g && g->mute) && (! solo || track.solo || (g && g->solo));
    m.gain = audible ? dbToLinear (db) : 0;
    for (auto& [k, v] : m.sends) v = audible ? std::min (1.0, v) : 0;
    return m;
}

// MARK: - Rack

std::vector<Effect> Project::effects() const {
    if (rack) return *rack;
    std::vector<Effect> out;
    if (dynamics) {
        auto& d = *dynamics;
        if (d.compressor) { Effect e; e.kind = EffectKind::compressor; e.values = { { "threshold", d.threshold }, { "ratio", d.ratio }, { "attack", d.attack }, { "release", d.release }, { "makeup", d.makeup } }; out.push_back (e); }
        if (d.limiter) { Effect e; e.kind = EffectKind::limiter; e.values = { { "ceiling", d.ceiling }, { "release", d.limiterRelease } }; out.push_back (e); }
    }
    if (surroundTrim || heightTrim) { Effect e; e.kind = EffectKind::trims; e.values = { { "surround", surroundTrim.value_or (0) }, { "height", heightTrim.value_or (0) } }; out.push_back (e); }
    return out;
}
std::optional<Effect> Project::active (EffectKind k) const {
    for (auto& e : effects()) if (e.kind == k && e.on) return e;
    return {};
}
BusDynamics Project::bus() const {
    BusDynamics d; d.compressor = false; d.limiter = false;
    if (auto c = active (EffectKind::compressor)) {
        d.compressor = true; d.threshold = c->value ("threshold"); d.ratio = c->value ("ratio"); d.attack = c->value ("attack");
        d.release = c->value ("release"); d.makeup = c->value ("makeup");
    }
    if (auto l = active (EffectKind::limiter)) { d.limiter = true; d.ceiling = l->value ("ceiling"); d.limiterRelease = l->value ("release"); }
    return d;
}
double Project::surroundSpread() const { auto e = active (EffectKind::surroundReverb); return e ? e->value ("spread") : 0; }
std::pair<double, double> Project::foldTrims() const { auto t = active (EffectKind::trims); return t ? std::make_pair (t->value ("surround"), t->value ("height")) : std::make_pair (0.0, 0.0); }
void Project::setRack (std::vector<Effect> r) {
    auto order = [] (EffectKind k) { auto& a = allEffectKinds(); return (int) (std::find (a.begin(), a.end(), k) - a.begin()); };
    std::stable_sort (r.begin(), r.end(), [&] (auto& x, auto& y) { return order (x.kind) < order (y.kind); });
    rack = r; dynamics.reset(); surroundTrim.reset(); heightTrim.reset();
}

// MARK: - Formatting

std::string timecode (double t, double fps) {
    int f = (int) std::max (1.0, std::round (fps));
    long long total = (long long) std::floor (std::max (0.0, t) * f);
    int frames = (int) (total % f), secs = (int) ((total / f) % 60), mins = (int) (total / f / 60);
    return fmt ("%02d:%02d:%02d", mins, secs, frames);
}
std::string shortTime (double t) {
    return t < 60 ? fmt ("%.2fs", t) : fmt ("%d:%05.2f", (int) t / 60, std::fmod (t, 60.0));
}

} // namespace mt
