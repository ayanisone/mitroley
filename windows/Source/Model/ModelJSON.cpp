// project.json reading and writing, field for field with the Mac's Codable types.
// Swift's synthesised Codable leaves out a nil optional and requires every non-optional key, so this writes every
// non-optional key, leaves out empty optionals, and reads leniently. Keys this file does not know are kept from `raw`.
#include "Model.h"
#include <charconv>

namespace mt {

namespace {

struct Obj {
    Json o;
    explicit Obj (const Json& raw) : o (raw.is_object() ? raw : Json::object()) {}
    Obj& set (const char* k, Json v) { o[k] = std::move (v); return *this; }
    template <typename T, typename F> Obj& opt (const char* k, const std::optional<T>& v, F conv) {
        if (v) o[k] = conv (*v); else o.erase (k);
        return *this;
    }
    Obj& optD (const char* k, const std::optional<double>& v) { return opt (k, v, [] (double d) { return Json (d); }); }
    Obj& optS (const char* k, const std::optional<std::string>& v) { return opt (k, v, [] (const std::string& s) { return Json (s); }); }
    Obj& optB (const char* k, const std::optional<bool>& v) { return opt (k, v, [] (bool b) { return Json (b); }); }
    operator Json() const { return o; }
};

const Json& prop (const Json& v, const char* k) {
    static const Json none;
    if (v.is_object()) if (auto it = v.find (k); it != v.end()) return *it;
    return none;
}
bool has (const Json& v, const char* k) { return ! prop (v, k).is_null(); }
double num (const Json& v, const char* k, double fallback) {
    auto& p = prop (v, k);
    if (p.is_number()) return p.get<double>();
    if (p.is_boolean()) return p.get<bool>() ? 1 : 0;
    return fallback;
}
bool flag (const Json& v, const char* k, bool fallback) {
    auto& p = prop (v, k);
    if (p.is_boolean()) return p.get<bool>();
    if (p.is_number()) return p.get<double>() != 0;
    return fallback;
}
std::string str (const Json& v, const char* k, const std::string& fallback = {}) { auto& p = prop (v, k); return p.is_string() ? p.get<std::string>() : fallback; }
std::optional<double> optNum (const Json& v, const char* k) { if (! prop (v, k).is_number()) return {}; return num (v, k, 0); }
std::optional<std::string> optStr (const Json& v, const char* k) { auto& p = prop (v, k); if (p.is_string()) return p.get<std::string>(); return {}; }
std::optional<bool> optFlag (const Json& v, const char* k) { if (! has (v, k)) return {}; return flag (v, k, false); }
uint32_t u32 (const Json& v, const char* k) { auto& p = prop (v, k); return p.is_number() ? (uint32_t) p.get<double>() : 0; }
template <typename T, typename F> std::vector<T> list (const Json& v, const char* k, F read) {
    std::vector<T> out;
    if (auto& a = prop (v, k); a.is_array()) for (auto& e : a) out.push_back (read (e));
    return out;
}
template <typename T, typename F> Json arr (const std::vector<T>& xs, F write) {
    Json a = Json::array();
    for (auto& x : xs) a.push_back (write (x));
    return a;
}

// MARK: Types

Json write (const Vec3& p) { return Obj ({}).set ("x", p.x).set ("y", p.y).set ("z", p.z); }
Vec3 readVec3 (const Json& v) { return { num (v, "x", 0), num (v, "y", 1), num (v, "z", 0) }; }

Json write (const Keyframe& k) { return Obj (k.raw).set ("id", k.id).set ("time", k.time).set ("value", k.value).optS ("curve", k.curve).optD ("bend", k.bend); }
Keyframe readKeyframe (const Json& v) { Keyframe k; k.raw = v; k.id = str (v, "id", newId()); k.time = num (v, "time", 0); k.value = num (v, "value", 0); k.curve = optStr (v, "curve"); k.bend = optNum (v, "bend"); return k; }

Json write (const Space& s) {
    return Obj (s.raw).set ("id", s.id).set ("name", s.name).set ("hue", s.hue).set ("reverb", toString (s.reverb)).set ("wet", s.wet).set ("tone", s.tone)
        .set ("echo", s.echo).set ("echoTime", s.echoTime).set ("echoFeedback", s.echoFeedback).set ("muffle", s.muffle).set ("dryTrim", s.dryTrim)
        .set ("ambiencePrompt", s.ambiencePrompt).optD ("size", s.size).optS ("ir", s.ir);
}
Space readSpace (const Json& v) {
    Space s; s.raw = v;
    s.id = str (v, "id", newId()); s.name = str (v, "name"); s.hue = num (v, "hue", 0); s.reverb = reverbKindFrom (str (v, "reverb", "mediumRoom"));
    s.wet = num (v, "wet", 0.2); s.tone = num (v, "tone", 9000); s.echo = num (v, "echo", 0); s.echoTime = num (v, "echoTime", 0.18);
    s.echoFeedback = num (v, "echoFeedback", 0.3); s.muffle = num (v, "muffle", 20000); s.dryTrim = num (v, "dryTrim", 0);
    s.ambiencePrompt = str (v, "ambiencePrompt"); s.size = optNum (v, "size"); s.ir = optStr (v, "ir");
    return s;
}

Json write (const Take& t) { return Obj (t.raw).set ("id", t.id).set ("file", t.file).set ("duration", t.duration).optS ("stretchOf", t.stretchOf).optD ("stretchBy", t.stretchBy); }
Take readTake (const Json& v) {
    Take t; t.raw = v; t.id = str (v, "id", newId()); t.file = str (v, "file"); t.duration = num (v, "duration", 0);
    t.stretchOf = optStr (v, "stretchOf"); t.stretchBy = optNum (v, "stretchBy");
    return t;
}

Json write (const Clip& c) {
    return Obj (c.raw).set ("id", c.id).set ("name", c.name).set ("start", c.start).set ("duration", c.duration).set ("offset", c.offset).set ("gain", c.gain)
        .set ("fadeIn", c.fadeIn).set ("fadeOut", c.fadeOut).set ("loop", c.loop).set ("takes", arr (c.takes, [] (auto& t) { return write (t); }))
        .set ("activeTake", c.activeTake).set ("prompt", c.prompt).set ("pending", c.pending)
        .optS ("error", c.error).optS ("voiceID", c.voiceID).optS ("voiceName", c.voiceName).optB ("muted", c.muted).optD ("rate", c.rate)
        .opt ("fadeInShape", c.fadeInShape, [] (FadeShape s) { return Json (toString (s)); })
        .opt ("fadeOutShape", c.fadeOutShape, [] (FadeShape s) { return Json (toString (s)); });
}
Clip readClip (const Json& v) {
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

Json write (const PluginSlot& p) {
    return Obj (p.raw).set ("id", p.id).set ("name", p.name).set ("maker", p.maker).set ("type", p.type).set ("subtype", p.subtype)
        .set ("manufacturer", p.manufacturer).set ("bypass", p.bypass).optS ("state", p.state).optS ("preset", p.preset)
        .optS ("vst3", p.vst3).optS ("winState", p.winState);
}
PluginSlot readPluginSlot (const Json& v) {
    PluginSlot p; p.raw = v;
    p.id = str (v, "id", newId()); p.name = str (v, "name"); p.maker = str (v, "maker");
    p.type = u32 (v, "type"); p.subtype = u32 (v, "subtype"); p.manufacturer = u32 (v, "manufacturer");
    p.bypass = flag (v, "bypass", false); p.state = optStr (v, "state"); p.preset = optStr (v, "preset");
    p.vst3 = optStr (v, "vst3"); p.winState = optStr (v, "winState");
    return p;
}

Json write (const Duck& d) { return Obj (d.raw).set ("depth", d.depth).optS ("source", d.source); }
Duck readDuck (const Json& v) { Duck d; d.raw = v; d.depth = num (v, "depth", 9); d.source = optStr (v, "source"); return d; }

Json write (const Track& t) {
    Obj o (t.raw);
    o.set ("id", t.id).set ("name", t.name).set ("kind", toString (t.kind)).set ("volume", t.volume).set ("pan", t.pan).set ("mute", t.mute).set ("solo", t.solo)
     .set ("spaceMode", toString (t.spaceMode)).optS ("fixedSpace", t.fixedSpace).set ("send", t.send).set ("lowCut", t.lowCut).set ("highCut", t.highCut)
     .set ("spatial", t.spatial).set ("position", write (t.position)).set ("clips", arr (t.clips, [] (auto& c) { return write (c); }));
    Json autoObj = Json::object();
    for (auto& [k, keys] : t.automation) autoObj[k] = arr (keys, [] (auto& x) { return write (x); });
    o.set ("automation", autoObj);
    o.opt ("lane", t.lane, [] (AutoParam p) { return Json (toString (p)); }).optS ("groupID", t.groupID).optD ("height", t.height).optD ("distance", t.distance)
     .opt ("plugins", t.plugins, [] (auto& ps) { return arr (ps, [] (auto& p) { return write (p); }); })
     .opt ("duck", t.duck, [] (auto& d) { return write (d); }).optD ("lfe", t.lfe).optB ("fxBeforeFader", t.fxBeforeFader);
    return o;
}
Track readTrack (const Json& v) {
    Track t; t.raw = v;
    t.id = str (v, "id", newId()); t.name = str (v, "name"); t.kind = trackKindFrom (str (v, "kind", "fx"));
    t.volume = num (v, "volume", 0); t.pan = num (v, "pan", 0); t.mute = flag (v, "mute", false); t.solo = flag (v, "solo", false);
    t.spaceMode = spaceModeFrom (str (v, "spaceMode", "follow")); t.fixedSpace = optStr (v, "fixedSpace");
    t.send = num (v, "send", 1); t.lowCut = num (v, "lowCut", 20); t.highCut = num (v, "highCut", 20000); t.spatial = flag (v, "spatial", false);
    if (has (v, "position")) t.position = readVec3 (prop (v, "position"));
    t.clips = list<Clip> (v, "clips", readClip);
    if (auto& a = prop (v, "automation"); a.is_object())
        for (auto& [name, keysJson] : a.items()) {
            std::vector<Keyframe> keys;
            if (keysJson.is_array()) for (auto& k : keysJson) keys.push_back (readKeyframe (k));
            t.automation[name] = keys;
        }
    if (auto s = optStr (v, "lane")) t.lane = autoParamFrom (*s);
    t.groupID = optStr (v, "groupID"); t.height = optNum (v, "height"); t.distance = optNum (v, "distance");
    if (prop (v, "plugins").is_array()) t.plugins = list<PluginSlot> (v, "plugins", readPluginSlot);
    if (has (v, "duck")) t.duck = readDuck (prop (v, "duck"));
    t.lfe = optNum (v, "lfe"); t.fxBeforeFader = optFlag (v, "fxBeforeFader");
    return t;
}

Json write (const SceneRegion& s) {
    return Obj (s.raw).set ("id", s.id).set ("start", s.start).set ("end", s.end).set ("name", s.name).optS ("spaceID", s.spaceID)
        .set ("transition", s.transition).set ("note", s.note).optS ("status", s.status);
}
SceneRegion readScene (const Json& v) {
    SceneRegion s; s.raw = v;
    s.id = str (v, "id", newId()); s.start = num (v, "start", 0); s.end = num (v, "end", 0); s.name = str (v, "name"); s.spaceID = optStr (v, "spaceID");
    s.transition = num (v, "transition", 0.12); s.note = str (v, "note"); s.status = optStr (v, "status");
    return s;
}

Json write (const TrackGroup& g) {
    return Obj (g.raw).set ("id", g.id).set ("name", g.name).set ("volume", g.volume).set ("mute", g.mute).set ("solo", g.solo).set ("collapsed", g.collapsed)
        .opt ("plugins", g.plugins, [] (auto& ps) { return arr (ps, [] (auto& p) { return write (p); }); });
}
TrackGroup readGroup (const Json& v) {
    TrackGroup g; g.raw = v;
    g.id = str (v, "id", newId()); g.name = str (v, "name"); g.volume = num (v, "volume", 0); g.mute = flag (v, "mute", false);
    g.solo = flag (v, "solo", false); g.collapsed = flag (v, "collapsed", false);
    if (prop (v, "plugins").is_array()) g.plugins = list<PluginSlot> (v, "plugins", readPluginSlot);
    return g;
}

Json write (const MusicOptions& m) {
    return Obj (m.raw).set ("genre", m.genre).set ("mood", m.mood).set ("instruments", m.instruments).set ("avoid", m.avoid)
        .opt ("tempo", m.tempo, [] (int t) { return Json (t); }).set ("vocals", m.vocals).set ("lyrics", m.lyrics).set ("followScenes", m.followScenes)
        .set ("loopOnly", m.loopOnly).set ("strict", m.strict).optD ("length", m.length);
}
MusicOptions readMusic (const Json& v) {
    MusicOptions m; m.raw = v;
    m.genre = str (v, "genre"); m.mood = str (v, "mood"); m.instruments = str (v, "instruments"); m.avoid = str (v, "avoid");
    if (prop (v, "tempo").is_number()) m.tempo = (int) num (v, "tempo", 0);
    m.vocals = flag (v, "vocals", false); m.lyrics = str (v, "lyrics"); m.followScenes = flag (v, "followScenes", true);
    m.loopOnly = flag (v, "loopOnly", false); m.strict = flag (v, "strict", true); m.length = optNum (v, "length");
    return m;
}

Json write (const Revision& r) {
    return Obj (r.raw).set ("from", r.from)
        .set ("ranges", arr (r.ranges, [] (auto& x) { return (Json) Obj (x.raw).set ("id", x.id).set ("start", x.start).set ("end", x.end).set ("kind", x.kind); }))
        .set ("segments", arr (r.segments, [] (auto& x) { return (Json) Obj (x.raw).set ("start", x.start).set ("end", x.end).set ("delta", x.delta); }))
        .set ("summary", r.summary);
}
Revision readRevision (const Json& v) {
    Revision r; r.raw = v; r.from = str (v, "from"); r.summary = str (v, "summary");
    r.ranges = list<RevisionRange> (v, "ranges", [] (const Json& x) { RevisionRange g; g.raw = x; g.id = str (x, "id", newId()); g.start = num (x, "start", 0); g.end = num (x, "end", 0); g.kind = str (x, "kind"); return g; });
    r.segments = list<RevisionSegment> (v, "segments", [] (const Json& x) { RevisionSegment s; s.raw = x; s.start = num (x, "start", 0); s.end = num (x, "end", 0); s.delta = num (x, "delta", 0); return s; });
    return r;
}

Json write (const VideoRef& r) { return Obj (r.raw).set ("path", r.path).set ("duration", r.duration).set ("fps", r.fps).set ("width", r.width).set ("height", r.height); }
VideoRef readVideo (const Json& v) { VideoRef r; r.raw = v; r.path = str (v, "path"); r.duration = num (v, "duration", 0); r.fps = num (v, "fps", 30); r.width = (int) num (v, "width", 0); r.height = (int) num (v, "height", 0); return r; }

Json write (const BusDynamics& d) {
    return Obj (d.raw).set ("compressor", d.compressor).set ("threshold", d.threshold).set ("ratio", d.ratio).set ("attack", d.attack).set ("release", d.release)
        .set ("makeup", d.makeup).set ("limiter", d.limiter).set ("ceiling", d.ceiling).set ("limiterRelease", d.limiterRelease);
}
BusDynamics readDynamics (const Json& v) {
    BusDynamics d; d.raw = v;
    d.compressor = flag (v, "compressor", false); d.threshold = num (v, "threshold", -18); d.ratio = num (v, "ratio", 3); d.attack = num (v, "attack", 10);
    d.release = num (v, "release", 150); d.makeup = num (v, "makeup", 0); d.limiter = flag (v, "limiter", true); d.ceiling = num (v, "ceiling", -1);
    d.limiterRelease = num (v, "limiterRelease", 120);
    return d;
}

Json write (const Effect& e) {
    Json vals = Json::object();
    for (auto& [k, x] : e.values) vals[k] = x;
    return Obj (e.raw).set ("id", e.id).set ("kind", toString (e.kind)).set ("on", e.on).set ("values", vals);
}
Effect readEffect (const Json& v) {
    Effect e; e.raw = v; e.id = str (v, "id", newId()); e.kind = effectKindFrom (str (v, "kind")); e.on = flag (v, "on", true);
    if (auto& o = prop (v, "values"); o.is_object()) for (auto& [k, x] : o.items()) if (x.is_number()) e.values[k] = x.get<double>();
    return e;
}

Json write (const VoiceSettings& s) {
    return Obj (s.raw).set ("id", s.id).set ("model", s.model).set ("stability", s.stability).set ("similarity", s.similarity).set ("style", s.style)
        .set ("speed", s.speed).set ("boost", s.boost);
}
VoiceSettings readVoice (const Json& v) {
    VoiceSettings s; s.raw = v; s.id = str (v, "id"); s.model = str (v, "model", "eleven_multilingual_v2"); s.stability = num (v, "stability", 0.5);
    s.similarity = num (v, "similarity", 0.75); s.style = num (v, "style", 0); s.speed = num (v, "speed", 1); s.boost = flag (v, "boost", true);
    return s;
}

// MARK: Writer (Swift's JSONEncoder with [.prettyPrinted, .sortedKeys])

void escape (std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '/': out += "\\/"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) out += fmt ("\\u%04x", (unsigned) c);
                else out += (char) c;   // UTF-8 passes through untouched
        }
    }
    out += '"';
}

void writeNumber (std::string& out, double d) {
    if (! std::isfinite (d)) { out += "0"; return; }
    if (d == std::floor (d) && std::abs (d) < 1e15) { out += std::to_string ((long long) d); return; }
    char buf[64];
    auto r = std::to_chars (buf, buf + sizeof (buf), d);   // shortest form that reads back exactly, as Swift writes it
    out.append (buf, (size_t) (r.ptr - buf));
}

void writeValue (std::string& out, const Json& v, int depth) {
    auto pad = [&] (int n) { out.append ((size_t) n * 2, ' '); };
    if (v.is_object()) {
        if (v.empty()) { out += "{\n\n"; pad (depth); out += "}"; return; }
        out += "{\n";
        size_t i = 0;
        for (auto it = v.begin(); it != v.end(); ++it, ++i) {   // std::map keeps keys sorted
            pad (depth + 1); escape (out, it.key()); out += " : ";
            writeValue (out, it.value(), depth + 1);
            if (i + 1 < v.size()) out += ",";
            out += "\n";
        }
        pad (depth); out += "}";
    } else if (v.is_array()) {
        if (v.empty()) { out += "[\n\n"; pad (depth); out += "]"; return; }
        out += "[\n";
        for (size_t i = 0; i < v.size(); ++i) {
            pad (depth + 1); writeValue (out, v[i], depth + 1);
            if (i + 1 < v.size()) out += ",";
            out += "\n";
        }
        pad (depth); out += "]";
    } else if (v.is_boolean()) out += v.get<bool>() ? "true" : "false";
    else if (v.is_number_integer()) out += std::to_string (v.get<long long>());
    else if (v.is_number_unsigned()) out += std::to_string (v.get<unsigned long long>());
    else if (v.is_number_float()) writeNumber (out, v.get<double>());
    else if (v.is_string()) escape (out, v.get<std::string>());
    else out += "null";
}

} // namespace

std::string writeJSON (const Json& v) { std::string s; writeValue (s, v, 0); return s; }

Json write (const SubtitleLine& l) {
    return Obj (l.raw).set ("id", l.id).set ("start", l.start).set ("end", l.end).set ("speaker", l.speaker).set ("text", l.text)
        .optS ("roman", l.roman).optS ("english", l.english);
}
SubtitleLine readSubtitle (const Json& v) {
    SubtitleLine l; l.raw = v; l.id = str (v, "id", newId()); l.start = num (v, "start", 0); l.end = num (v, "end", 0);
    l.speaker = str (v, "speaker"); l.text = str (v, "text"); l.roman = optStr (v, "roman"); l.english = optStr (v, "english");
    return l;
}

Json toJSON (const Project& p) {
    Obj o (p.raw);
    o.set ("name", p.name).set ("fps", p.fps).set ("duration", p.duration).opt ("video", p.video, [] (auto& x) { return write (x); })
     .set ("videoVolume", p.videoVolume).set ("tracks", arr (p.tracks, [] (auto& x) { return write (x); }))
     .set ("scenes", arr (p.scenes, [] (auto& x) { return write (x); })).set ("spaces", arr (p.spaces, [] (auto& x) { return write (x); }))
     .set ("storyboard", p.storyboard).set ("storyboardFiles", arr (p.storyboardFiles, [] (auto& s) { return Json (s); }))
     .optD ("loopStart", p.loopStart).optD ("loopEnd", p.loopEnd)
     .opt ("groups", p.groups, [] (auto& gs) { return arr (gs, [] (auto& g) { return write (g); }); })
     .optD ("masterVolume", p.masterVolume).optD ("surroundTrim", p.surroundTrim).optD ("heightTrim", p.heightTrim)
     .opt ("dynamics", p.dynamics, [] (auto& d) { return write (d); }).opt ("voice", p.voice, [] (auto& v) { return write (v); })
     .opt ("rack", p.rack, [] (auto& r) { return arr (r, [] (auto& e) { return write (e); }); })
     .opt ("mixFormat", p.mixFormat, [] (MixFormat f) { return Json (toString (f)); })
     .opt ("music", p.music, [] (auto& m) { return write (m); }).opt ("revision", p.revision, [] (auto& r) { return write (r); })
     .optS ("previousVersion", p.previousVersion).optS ("nextVersion", p.nextVersion)
     .opt ("subtitles", p.subtitles, [] (auto& ls) { return arr (ls, [] (auto& l) { return write (l); }); }).optS ("subtitleLanguage", p.subtitleLanguage);
    return o;
}

Project projectFromJSON (const Json& v) {
    Project p; p.raw = v;
    p.name = str (v, "name", "Untitled"); p.fps = num (v, "fps", 30); p.duration = num (v, "duration", 30);
    if (has (v, "video")) p.video = readVideo (prop (v, "video"));
    p.videoVolume = num (v, "videoVolume", 0);
    p.tracks = list<Track> (v, "tracks", readTrack);
    p.scenes = list<SceneRegion> (v, "scenes", readScene);
    p.spaces = list<Space> (v, "spaces", readSpace);
    p.storyboard = str (v, "storyboard");
    p.storyboardFiles = list<std::string> (v, "storyboardFiles", [] (const Json& s) { return s.is_string() ? s.get<std::string>() : std::string(); });
    p.loopStart = optNum (v, "loopStart"); p.loopEnd = optNum (v, "loopEnd");
    if (prop (v, "groups").is_array()) p.groups = list<TrackGroup> (v, "groups", readGroup);
    p.masterVolume = optNum (v, "masterVolume"); p.surroundTrim = optNum (v, "surroundTrim"); p.heightTrim = optNum (v, "heightTrim");
    if (has (v, "dynamics")) p.dynamics = readDynamics (prop (v, "dynamics"));
    if (has (v, "voice")) p.voice = readVoice (prop (v, "voice"));
    if (prop (v, "rack").is_array()) p.rack = list<Effect> (v, "rack", readEffect);
    if (auto s = optStr (v, "mixFormat")) p.mixFormat = mixFormatFrom (*s);
    if (has (v, "music")) p.music = readMusic (prop (v, "music"));
    if (has (v, "revision")) p.revision = readRevision (prop (v, "revision"));
    p.previousVersion = optStr (v, "previousVersion"); p.nextVersion = optStr (v, "nextVersion");
    if (prop (v, "subtitles").is_array()) p.subtitles = list<SubtitleLine> (v, "subtitles", readSubtitle);
    p.subtitleLanguage = optStr (v, "subtitleLanguage");
    return p;
}

bool saveProject (const Project& p, const Path& folder, std::string* error) {
    std::error_code ec;
    std::filesystem::create_directories (folder, ec);
    if (! std::filesystem::is_directory (folder)) { if (error) *error = "Could not make the folder " + utf8 (folder); return false; }
    auto file = folder / "project.json";
    if (! writeTextAtomic (file, writeJSON (toJSON (p)))) { if (error) *error = "Could not write " + utf8 (file); return false; }
    return true;
}

std::optional<Project> loadProject (const Path& folder, std::string* error) {
    auto file = folder / "project.json";
    auto text = readText (file);
    if (! text) { if (error) *error = "No project.json in " + utf8 (folder); return {}; }
    auto v = Json::parse (*text, nullptr, false);
    if (v.is_discarded() || ! v.is_object()) { if (error) *error = "project.json could not be read"; return {}; }
    return projectFromJSON (v);
}

} // namespace mt
