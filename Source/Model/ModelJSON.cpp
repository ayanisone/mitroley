// project.json reading and writing, field for field with the Mac's Codable types.
// Swift's synthesised Codable leaves out a nil optional and requires every non-optional key, so this writes every
// non-optional key, leaves out empty optionals, and reads leniently. Keys this file does not know are kept from `raw`.
#include "Model.h"
#include <charconv>

namespace mt {

namespace {

using juce::var;

struct Obj {
    juce::DynamicObject::Ptr o;
    explicit Obj (const var& raw) {
        if (auto* d = raw.getDynamicObject()) o = d->clone().release();
        else o = new juce::DynamicObject();
    }
    Obj& set (const char* k, const var& v) { o->setProperty (k, v); return *this; }
    template <typename T, typename F> Obj& opt (const char* k, const std::optional<T>& v, F conv) {
        if (v) o->setProperty (k, conv (*v)); else o->removeProperty (k);
        return *this;
    }
    Obj& optD (const char* k, const std::optional<double>& v) { return opt (k, v, [] (double d) { return var (d); }); }
    Obj& optS (const char* k, const std::optional<juce::String>& v) { return opt (k, v, [] (const juce::String& s) { return var (s); }); }
    Obj& optB (const char* k, const std::optional<bool>& v) { return opt (k, v, [] (bool b) { return var (b); }); }
    operator var() const { return var (o.get()); }
};

// Reading helpers
const var& prop (const var& v, const char* k) {
    static const var none;
    if (auto* d = v.getDynamicObject()) if (d->hasProperty (k)) return d->getProperty (k);
    return none;
}
bool has (const var& v, const char* k) { auto& p = prop (v, k); return ! p.isVoid() && ! p.isUndefined(); }
double num (const var& v, const char* k, double fallback) { auto& p = prop (v, k); return (p.isDouble() || p.isInt() || p.isInt64() || p.isBool()) ? (double) p : fallback; }
bool flag (const var& v, const char* k, bool fallback) { auto& p = prop (v, k); return p.isBool() || p.isInt() ? (bool) p : fallback; }
juce::String str (const var& v, const char* k, const juce::String& fallback = {}) { auto& p = prop (v, k); return p.isString() ? p.toString() : fallback; }
std::optional<double> optNum (const var& v, const char* k) { if (! has (v, k)) return {}; return num (v, k, 0); }
std::optional<juce::String> optStr (const var& v, const char* k) { auto& p = prop (v, k); if (p.isString()) return p.toString(); return {}; }
std::optional<bool> optFlag (const var& v, const char* k) { if (! has (v, k)) return {}; return flag (v, k, false); }
template <typename T, typename F> std::vector<T> list (const var& v, const char* k, F read) {
    std::vector<T> out;
    if (auto* a = prop (v, k).getArray()) for (auto& e : *a) out.push_back (read (e));
    return out;
}
template <typename T, typename F> var arr (const std::vector<T>& xs, F write) {
    juce::Array<var> a;
    for (auto& x : xs) a.add (write (x));
    return var (a);
}
std::optional<juce::MemoryBlock> unbase64 (const var& v, const char* k) {
    auto& p = prop (v, k);
    if (! p.isString()) return {};
    juce::MemoryOutputStream out;
    if (! juce::Base64::convertFromBase64 (out, p.toString())) return {};
    return out.getMemoryBlock();
}

// MARK: Types

var write (const Vec3& p) { return Obj ({}).set ("x", p.x).set ("y", p.y).set ("z", p.z); }
Vec3 readVec3 (const var& v) { return { num (v, "x", 0), num (v, "y", 1), num (v, "z", 0) }; }

var write (const Keyframe& k) { return Obj (k.raw).set ("id", k.id).set ("time", k.time).set ("value", k.value).optS ("curve", k.curve); }
Keyframe readKeyframe (const var& v) { Keyframe k; k.raw = v; k.id = str (v, "id", newId()); k.time = num (v, "time", 0); k.value = num (v, "value", 0); k.curve = optStr (v, "curve"); return k; }

var write (const Space& s) {
    return Obj (s.raw).set ("id", s.id).set ("name", s.name).set ("hue", s.hue).set ("reverb", toString (s.reverb)).set ("wet", s.wet).set ("tone", s.tone)
        .set ("echo", s.echo).set ("echoTime", s.echoTime).set ("echoFeedback", s.echoFeedback).set ("muffle", s.muffle).set ("dryTrim", s.dryTrim)
        .set ("ambiencePrompt", s.ambiencePrompt).optD ("size", s.size).optS ("ir", s.ir);
}
Space readSpace (const var& v) {
    Space s; s.raw = v;
    s.id = str (v, "id", newId()); s.name = str (v, "name"); s.hue = num (v, "hue", 0); s.reverb = reverbKindFrom (str (v, "reverb", "mediumRoom"));
    s.wet = num (v, "wet", 0.2); s.tone = num (v, "tone", 9000); s.echo = num (v, "echo", 0); s.echoTime = num (v, "echoTime", 0.18);
    s.echoFeedback = num (v, "echoFeedback", 0.3); s.muffle = num (v, "muffle", 20000); s.dryTrim = num (v, "dryTrim", 0);
    s.ambiencePrompt = str (v, "ambiencePrompt"); s.size = optNum (v, "size"); s.ir = optStr (v, "ir");
    return s;
}

var write (const Take& t) { return Obj (t.raw).set ("id", t.id).set ("file", t.file).set ("duration", t.duration); }
Take readTake (const var& v) { Take t; t.raw = v; t.id = str (v, "id", newId()); t.file = str (v, "file"); t.duration = num (v, "duration", 0); return t; }

var write (const Clip& c) {
    return Obj (c.raw).set ("id", c.id).set ("name", c.name).set ("start", c.start).set ("duration", c.duration).set ("offset", c.offset).set ("gain", c.gain)
        .set ("fadeIn", c.fadeIn).set ("fadeOut", c.fadeOut).set ("loop", c.loop).set ("takes", arr (c.takes, [] (auto& t) { return write (t); }))
        .set ("activeTake", c.activeTake).set ("prompt", c.prompt).set ("pending", c.pending)
        .optS ("error", c.error).optS ("voiceID", c.voiceID).optS ("voiceName", c.voiceName).optB ("muted", c.muted).optD ("rate", c.rate)
        .opt ("fadeInShape", c.fadeInShape, [] (FadeShape s) { return var (toString (s)); })
        .opt ("fadeOutShape", c.fadeOutShape, [] (FadeShape s) { return var (toString (s)); });
}
Clip readClip (const var& v) {
    Clip c; c.raw = v;
    c.id = str (v, "id", newId()); c.name = str (v, "name"); c.start = num (v, "start", 0); c.duration = num (v, "duration", 0);
    c.offset = num (v, "offset", 0); c.gain = num (v, "gain", 0); c.fadeIn = num (v, "fadeIn", 0.01); c.fadeOut = num (v, "fadeOut", 0.05);
    c.loop = flag (v, "loop", false); c.takes = list<Take> (v, "takes", readTake); c.activeTake = (int) num (v, "activeTake", 0);
    c.prompt = str (v, "prompt"); c.pending = (int) num (v, "pending", 0); c.error = optStr (v, "error"); c.voiceID = optStr (v, "voiceID");
    c.voiceName = optStr (v, "voiceName"); c.muted = optFlag (v, "muted"); c.rate = optNum (v, "rate");
    if (auto s = optStr (v, "fadeInShape")) c.fadeInShape = fadeShapeFrom (*s);
    if (auto s = optStr (v, "fadeOutShape")) c.fadeOutShape = fadeShapeFrom (*s);
    return c;
}

var write (const PluginSlot& p) {
    Obj o (p.raw);
    o.set ("id", p.id).set ("name", p.name).set ("maker", p.maker).set ("type", (juce::int64) p.type).set ("subtype", (juce::int64) p.subtype)
     .set ("manufacturer", (juce::int64) p.manufacturer).set ("bypass", p.bypass).optS ("preset", p.preset).optS ("vst3", p.vst3);
    o.opt ("state", p.state, [] (const juce::MemoryBlock& b) { return var (juce::Base64::toBase64 (b.getData(), b.getSize())); });
    o.opt ("winState", p.winState, [] (const juce::MemoryBlock& b) { return var (juce::Base64::toBase64 (b.getData(), b.getSize())); });
    return o;
}
PluginSlot readPluginSlot (const var& v) {
    PluginSlot p; p.raw = v;
    p.id = str (v, "id", newId()); p.name = str (v, "name"); p.maker = str (v, "maker");
    p.type = (uint32_t) (juce::int64) prop (v, "type"); p.subtype = (uint32_t) (juce::int64) prop (v, "subtype"); p.manufacturer = (uint32_t) (juce::int64) prop (v, "manufacturer");
    p.bypass = flag (v, "bypass", false); p.state = unbase64 (v, "state"); p.preset = optStr (v, "preset");
    p.vst3 = optStr (v, "vst3"); p.winState = unbase64 (v, "winState");
    return p;
}

var write (const Duck& d) { return Obj (d.raw).set ("depth", d.depth).optS ("source", d.source); }
Duck readDuck (const var& v) { Duck d; d.raw = v; d.depth = num (v, "depth", 9); d.source = optStr (v, "source"); return d; }

var write (const Track& t) {
    Obj o (t.raw);
    o.set ("id", t.id).set ("name", t.name).set ("kind", toString (t.kind)).set ("volume", t.volume).set ("pan", t.pan).set ("mute", t.mute).set ("solo", t.solo)
     .set ("spaceMode", toString (t.spaceMode)).optS ("fixedSpace", t.fixedSpace).set ("send", t.send).set ("lowCut", t.lowCut).set ("highCut", t.highCut)
     .set ("spatial", t.spatial).set ("position", write (t.position)).set ("clips", arr (t.clips, [] (auto& c) { return write (c); }));
    auto* autoObj = new juce::DynamicObject();
    for (auto& [k, keys] : t.automation) autoObj->setProperty (k, arr (keys, [] (auto& x) { return write (x); }));
    o.set ("automation", var (autoObj));
    o.opt ("lane", t.lane, [] (AutoParam p) { return var (toString (p)); }).optS ("groupID", t.groupID).optD ("height", t.height).optD ("distance", t.distance)
     .opt ("plugins", t.plugins, [] (auto& ps) { return arr (ps, [] (auto& p) { return write (p); }); })
     .opt ("duck", t.duck, [] (auto& d) { return write (d); }).optD ("lfe", t.lfe).optB ("fxBeforeFader", t.fxBeforeFader);
    return o;
}
Track readTrack (const var& v) {
    Track t; t.raw = v;
    t.id = str (v, "id", newId()); t.name = str (v, "name"); t.kind = trackKindFrom (str (v, "kind", "fx"));
    t.volume = num (v, "volume", 0); t.pan = num (v, "pan", 0); t.mute = flag (v, "mute", false); t.solo = flag (v, "solo", false);
    t.spaceMode = spaceModeFrom (str (v, "spaceMode", "follow")); t.fixedSpace = optStr (v, "fixedSpace");
    t.send = num (v, "send", 1); t.lowCut = num (v, "lowCut", 20); t.highCut = num (v, "highCut", 20000); t.spatial = flag (v, "spatial", false);
    if (has (v, "position")) t.position = readVec3 (prop (v, "position"));
    t.clips = list<Clip> (v, "clips", readClip);
    if (auto* a = prop (v, "automation").getDynamicObject())
        for (auto& nv : a->getProperties()) {
            std::vector<Keyframe> keys;
            if (auto* arrK = nv.value.getArray()) for (auto& k : *arrK) keys.push_back (readKeyframe (k));
            t.automation[nv.name.toString()] = keys;
        }
    if (auto s = optStr (v, "lane")) t.lane = autoParamFrom (*s);
    t.groupID = optStr (v, "groupID"); t.height = optNum (v, "height"); t.distance = optNum (v, "distance");
    if (prop (v, "plugins").isArray()) t.plugins = list<PluginSlot> (v, "plugins", readPluginSlot);
    if (has (v, "duck")) t.duck = readDuck (prop (v, "duck"));
    t.lfe = optNum (v, "lfe"); t.fxBeforeFader = optFlag (v, "fxBeforeFader");
    return t;
}

var write (const SceneRegion& s) {
    return Obj (s.raw).set ("id", s.id).set ("start", s.start).set ("end", s.end).set ("name", s.name).optS ("spaceID", s.spaceID)
        .set ("transition", s.transition).set ("note", s.note).optS ("status", s.status);
}
SceneRegion readScene (const var& v) {
    SceneRegion s; s.raw = v;
    s.id = str (v, "id", newId()); s.start = num (v, "start", 0); s.end = num (v, "end", 0); s.name = str (v, "name"); s.spaceID = optStr (v, "spaceID");
    s.transition = num (v, "transition", 0.12); s.note = str (v, "note"); s.status = optStr (v, "status");
    return s;
}

var write (const TrackGroup& g) {
    return Obj (g.raw).set ("id", g.id).set ("name", g.name).set ("volume", g.volume).set ("mute", g.mute).set ("solo", g.solo).set ("collapsed", g.collapsed)
        .opt ("plugins", g.plugins, [] (auto& ps) { return arr (ps, [] (auto& p) { return write (p); }); });
}
TrackGroup readGroup (const var& v) {
    TrackGroup g; g.raw = v;
    g.id = str (v, "id", newId()); g.name = str (v, "name"); g.volume = num (v, "volume", 0); g.mute = flag (v, "mute", false);
    g.solo = flag (v, "solo", false); g.collapsed = flag (v, "collapsed", false);
    if (prop (v, "plugins").isArray()) g.plugins = list<PluginSlot> (v, "plugins", readPluginSlot);
    return g;
}

var write (const MusicOptions& m) {
    return Obj (m.raw).set ("genre", m.genre).set ("mood", m.mood).set ("instruments", m.instruments).set ("avoid", m.avoid)
        .opt ("tempo", m.tempo, [] (int t) { return var (t); }).set ("vocals", m.vocals).set ("lyrics", m.lyrics).set ("followScenes", m.followScenes)
        .set ("loopOnly", m.loopOnly).set ("strict", m.strict).optD ("length", m.length);
}
MusicOptions readMusic (const var& v) {
    MusicOptions m; m.raw = v;
    m.genre = str (v, "genre"); m.mood = str (v, "mood"); m.instruments = str (v, "instruments"); m.avoid = str (v, "avoid");
    if (has (v, "tempo")) m.tempo = (int) num (v, "tempo", 0);
    m.vocals = flag (v, "vocals", false); m.lyrics = str (v, "lyrics"); m.followScenes = flag (v, "followScenes", true);
    m.loopOnly = flag (v, "loopOnly", false); m.strict = flag (v, "strict", true); m.length = optNum (v, "length");
    return m;
}

var write (const Revision& r) {
    return Obj (r.raw).set ("from", r.from)
        .set ("ranges", arr (r.ranges, [] (auto& x) { return (var) Obj (x.raw).set ("id", x.id).set ("start", x.start).set ("end", x.end).set ("kind", x.kind); }))
        .set ("segments", arr (r.segments, [] (auto& x) { return (var) Obj (x.raw).set ("start", x.start).set ("end", x.end).set ("delta", x.delta); }))
        .set ("summary", r.summary);
}
Revision readRevision (const var& v) {
    Revision r; r.raw = v; r.from = str (v, "from"); r.summary = str (v, "summary");
    r.ranges = list<RevisionRange> (v, "ranges", [] (const var& x) { RevisionRange g; g.raw = x; g.id = str (x, "id", newId()); g.start = num (x, "start", 0); g.end = num (x, "end", 0); g.kind = str (x, "kind"); return g; });
    r.segments = list<RevisionSegment> (v, "segments", [] (const var& x) { RevisionSegment s; s.raw = x; s.start = num (x, "start", 0); s.end = num (x, "end", 0); s.delta = num (x, "delta", 0); return s; });
    return r;
}

var write (const VideoRef& r) { return Obj (r.raw).set ("path", r.path).set ("duration", r.duration).set ("fps", r.fps).set ("width", r.width).set ("height", r.height); }
VideoRef readVideo (const var& v) { VideoRef r; r.raw = v; r.path = str (v, "path"); r.duration = num (v, "duration", 0); r.fps = num (v, "fps", 30); r.width = (int) num (v, "width", 0); r.height = (int) num (v, "height", 0); return r; }

var write (const BusDynamics& d) {
    return Obj (d.raw).set ("compressor", d.compressor).set ("threshold", d.threshold).set ("ratio", d.ratio).set ("attack", d.attack).set ("release", d.release)
        .set ("makeup", d.makeup).set ("limiter", d.limiter).set ("ceiling", d.ceiling).set ("limiterRelease", d.limiterRelease);
}
BusDynamics readDynamics (const var& v) {
    BusDynamics d; d.raw = v;
    d.compressor = flag (v, "compressor", false); d.threshold = num (v, "threshold", -18); d.ratio = num (v, "ratio", 3); d.attack = num (v, "attack", 10);
    d.release = num (v, "release", 150); d.makeup = num (v, "makeup", 0); d.limiter = flag (v, "limiter", true); d.ceiling = num (v, "ceiling", -1);
    d.limiterRelease = num (v, "limiterRelease", 120);
    return d;
}

var write (const Effect& e) {
    auto* vals = new juce::DynamicObject();
    for (auto& [k, x] : e.values) vals->setProperty (k, x);
    return Obj (e.raw).set ("id", e.id).set ("kind", toString (e.kind)).set ("on", e.on).set ("values", var (vals));
}
Effect readEffect (const var& v) {
    Effect e; e.raw = v; e.id = str (v, "id", newId()); e.kind = effectKindFrom (str (v, "kind")); e.on = flag (v, "on", true);
    if (auto* o = prop (v, "values").getDynamicObject()) for (auto& nv : o->getProperties()) e.values[nv.name.toString()] = (double) nv.value;
    return e;
}

var write (const VoiceSettings& s) {
    return Obj (s.raw).set ("id", s.id).set ("model", s.model).set ("stability", s.stability).set ("similarity", s.similarity).set ("style", s.style)
        .set ("speed", s.speed).set ("boost", s.boost);
}
VoiceSettings readVoice (const var& v) {
    VoiceSettings s; s.raw = v; s.id = str (v, "id"); s.model = str (v, "model", "eleven_multilingual_v2"); s.stability = num (v, "stability", 0.5);
    s.similarity = num (v, "similarity", 0.75); s.style = num (v, "style", 0); s.speed = num (v, "speed", 1); s.boost = flag (v, "boost", true);
    return s;
}

// MARK: Writer

void escape (juce::String& out, const juce::String& s) {
    out << '"';
    for (auto p = s.getCharPointer(); ! p.isEmpty(); ++p) {
        auto c = *p;
        switch (c) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '/': out << "\\/"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            case '\b': out << "\\b"; break;
            case '\f': out << "\\f"; break;
            default:
                if (c < 0x20) out << "\\u" << juce::String::toHexString ((int) c).paddedLeft ('0', 4);
                else out << juce::String::charToString (c);
        }
    }
    out << '"';
}

void writeNumber (juce::String& out, double d) {
    if (! std::isfinite (d)) { out << "0"; return; }
    if (d == std::floor (d) && std::abs (d) < 1e15) { out << juce::String ((juce::int64) d); return; }
    char buf[64];
    auto r = std::to_chars (buf, buf + sizeof (buf), d);
    out << juce::String (buf, (size_t) (r.ptr - buf));
}

void writeValue (juce::String& out, const var& v, int depth) {
    auto pad = [&] (int n) { for (int i = 0; i < n; ++i) out << "  "; };
    if (auto* o = v.getDynamicObject()) {
        auto& props = o->getProperties();
        if (props.size() == 0) { out << "{\n\n"; pad (depth); out << "}"; return; }
        std::vector<juce::String> keys;
        for (auto& nv : props) keys.push_back (nv.name.toString());
        std::sort (keys.begin(), keys.end(), [] (auto& a, auto& b) { return a.compare (b) < 0; });
        out << "{\n";
        for (size_t i = 0; i < keys.size(); ++i) {
            pad (depth + 1); escape (out, keys[i]); out << " : ";
            writeValue (out, o->getProperty (keys[i]), depth + 1);
            if (i + 1 < keys.size()) out << ",";
            out << "\n";
        }
        pad (depth); out << "}";
    } else if (auto* a = v.getArray()) {
        if (a->isEmpty()) { out << "[\n\n"; pad (depth); out << "]"; return; }
        out << "[\n";
        for (int i = 0; i < a->size(); ++i) {
            pad (depth + 1); writeValue (out, a->getReference (i), depth + 1);
            if (i + 1 < a->size()) out << ",";
            out << "\n";
        }
        pad (depth); out << "]";
    } else if (v.isBool()) out << ((bool) v ? "true" : "false");
    else if (v.isInt() || v.isInt64()) out << juce::String ((juce::int64) v);
    else if (v.isDouble()) writeNumber (out, (double) v);
    else if (v.isString()) escape (out, v.toString());
    else out << "null";
}

} // namespace

juce::String writeJSON (const juce::var& v) { juce::String s; writeValue (s, v, 0); return s; }

juce::var toJSON (const Project& p) {
    Obj o (p.raw);
    o.set ("name", p.name).set ("fps", p.fps).set ("duration", p.duration).opt ("video", p.video, [] (auto& x) { return write (x); })
     .set ("videoVolume", p.videoVolume).set ("tracks", arr (p.tracks, [] (auto& x) { return write (x); }))
     .set ("scenes", arr (p.scenes, [] (auto& x) { return write (x); })).set ("spaces", arr (p.spaces, [] (auto& x) { return write (x); }))
     .set ("storyboard", p.storyboard).set ("storyboardFiles", arr (p.storyboardFiles, [] (auto& s) { return var (s); }))
     .optD ("loopStart", p.loopStart).optD ("loopEnd", p.loopEnd)
     .opt ("groups", p.groups, [] (auto& gs) { return arr (gs, [] (auto& g) { return write (g); }); })
     .optD ("masterVolume", p.masterVolume).optD ("surroundTrim", p.surroundTrim).optD ("heightTrim", p.heightTrim)
     .opt ("dynamics", p.dynamics, [] (auto& d) { return write (d); }).opt ("voice", p.voice, [] (auto& v) { return write (v); })
     .opt ("rack", p.rack, [] (auto& r) { return arr (r, [] (auto& e) { return write (e); }); })
     .opt ("mixFormat", p.mixFormat, [] (MixFormat f) { return var (toString (f)); })
     .opt ("music", p.music, [] (auto& m) { return write (m); }).opt ("revision", p.revision, [] (auto& r) { return write (r); })
     .optS ("previousVersion", p.previousVersion).optS ("nextVersion", p.nextVersion);
    return o;
}

Project projectFromJSON (const juce::var& v) {
    Project p; p.raw = v;
    p.name = str (v, "name", "Untitled"); p.fps = num (v, "fps", 30); p.duration = num (v, "duration", 30);
    if (has (v, "video")) p.video = readVideo (prop (v, "video"));
    p.videoVolume = num (v, "videoVolume", 0);
    p.tracks = list<Track> (v, "tracks", readTrack);
    p.scenes = list<SceneRegion> (v, "scenes", readScene);
    p.spaces = list<Space> (v, "spaces", readSpace);
    p.storyboard = str (v, "storyboard");
    p.storyboardFiles = list<juce::String> (v, "storyboardFiles", [] (const var& s) { return s.toString(); });
    p.loopStart = optNum (v, "loopStart"); p.loopEnd = optNum (v, "loopEnd");
    if (prop (v, "groups").isArray()) p.groups = list<TrackGroup> (v, "groups", readGroup);
    p.masterVolume = optNum (v, "masterVolume"); p.surroundTrim = optNum (v, "surroundTrim"); p.heightTrim = optNum (v, "heightTrim");
    if (has (v, "dynamics")) p.dynamics = readDynamics (prop (v, "dynamics"));
    if (has (v, "voice")) p.voice = readVoice (prop (v, "voice"));
    if (prop (v, "rack").isArray()) p.rack = list<Effect> (v, "rack", readEffect);
    if (auto s = optStr (v, "mixFormat")) p.mixFormat = mixFormatFrom (*s);
    if (has (v, "music")) p.music = readMusic (prop (v, "music"));
    if (has (v, "revision")) p.revision = readRevision (prop (v, "revision"));
    p.previousVersion = optStr (v, "previousVersion"); p.nextVersion = optStr (v, "nextVersion");
    return p;
}

bool saveProject (const Project& p, const juce::File& folder, juce::String* error) {
    if (! folder.createDirectory()) { if (error) *error = "Could not make the folder " + folder.getFullPathName(); return false; }
    auto file = folder.getChildFile ("project.json");
    auto tmp = file.getSiblingFile ("project.json.tmp");
    if (! tmp.replaceWithText (writeJSON (toJSON (p)), false, false, "\n") || ! tmp.moveFileTo (file)) {
        if (error) *error = "Could not write " + file.getFullPathName();
        return false;
    }
    return true;
}

std::optional<Project> loadProject (const juce::File& folder, juce::String* error) {
    auto file = folder.getChildFile ("project.json");
    if (! file.existsAsFile()) { if (error) *error = "No project.json in " + folder.getFullPathName(); return {}; }
    juce::var v;
    auto r = juce::JSON::parse (file.loadFileAsString(), v);
    if (r.failed() || ! v.isObject()) { if (error) *error = "project.json could not be read: " + r.getErrorMessage(); return {}; }
    return projectFromJSON (v);
}

} // namespace mt
