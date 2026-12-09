// The session model: a straight port of Sources/Foley/Model.swift and the saved types around it.
// The project.json written here is the same file the Mac app reads and writes. Every object keeps the
// JSON it was read from (`raw`), so fields only the Mac knows about survive a round trip on Windows.
#pragma once

#include "Base/Base.h"
#include <optional>
#include <map>
#include <set>
#include <vector>
#include <cmath>
#include <limits>

namespace mt {

using Uuid = std::string;              // stored as Swift writes UUIDs: upper-case, hyphenated


// MARK: - Primitives

/// Room-centric position, the same convention Dolby Atmos uses.
/// x: -1 left … +1 right · y: -1 back … +1 front · z: 0 ear level … 1 ceiling
struct Vec3 {
    double x = 0, y = 1, z = 0;
    bool operator== (const Vec3&) const = default;
};

struct Keyframe {
    Uuid id = newId();
    double time = 0, value = 0;
    /// nil = straight line, "hold" = stay then jump (cuts), "smooth" = ease in and out.
    std::optional<std::string> curve;
    /// How far the stretch to the next keyframe is bent, -1..1. 0 or nil = straight. Above 0 it stays near this
    /// keyframe's value and moves late; below 0 it moves early and settles into the next one.
    std::optional<double> bend;
    Json raw;
};

enum class TrackKind { ambience, foley, fx, music, dialogue };
std::string toString (TrackKind);
TrackKind trackKindFrom (const std::string&);
std::string title (TrackKind);
const std::vector<TrackKind>& allTrackKinds();

enum class SpaceMode { follow, fixed, dry };
std::string toString (SpaceMode);
SpaceMode spaceModeFrom (const std::string&);
std::string title (SpaceMode);

enum class AutoParam { volume, highCut, lowCut, send, x, y, z };
std::string toString (AutoParam);
std::optional<AutoParam> autoParamFrom (const std::string&);
const std::vector<AutoParam>& allAutoParams();
std::string title (AutoParam);
Range range (AutoParam);
bool isLog (AutoParam);
std::string format (AutoParam, double);
double unit (AutoParam, double v);
double valueAtUnit (AutoParam, double u);

// MARK: - Spaces

enum class ReverbKind { smallRoom, mediumRoom, largeRoom, mediumChamber, largeChamber, mediumHall, largeHall, plate, cathedral };
std::string toString (ReverbKind);
ReverbKind reverbKindFrom (const std::string&);
std::string title (ReverbKind);
const std::vector<ReverbKind>& allReverbKinds();

struct Space {
    Uuid id = newId();
    std::string name;
    double hue = 0;
    ReverbKind reverb = ReverbKind::mediumRoom;
    double wet = 0.2, tone = 9000, echo = 0, echoTime = 0.18, echoFeedback = 0.3, muffle = 20000, dryTrim = 0;
    std::string ambiencePrompt;
    std::optional<double> size;
    std::optional<std::string> ir;
    Json raw;
};

struct SpaceTemplate {
    std::string name;
    Space space;
    static const std::vector<SpaceTemplate>& all();
    static const SpaceTemplate* named (const std::string&);
};

// MARK: - Timeline content

struct Take {
    Uuid id = newId();
    std::string file;
    double duration = 0;
    /// For a time-stretched take: the file it was made from, and how many times longer the stretch made it.
    std::optional<std::string> stretchOf;
    std::optional<double> stretchBy;
    Json raw;
};

enum class FadeShape : uint8_t { equalPower = 0, linear = 1, sCurve = 2, slow = 3, fast = 4 };
std::string toString (FadeShape);
FadeShape fadeShapeFrom (const std::string&);
std::string title (FadeShape);
/// From the curve that stays quiet longest to the one that gets loud soonest, for dragging a fade up or down.
/// `bent` gives the curve `points` of upward drag away from `s` (18 pt a step).
FadeShape bentShape (FadeShape s, double points);
inline float fadeGain (FadeShape s, float t) {
    t = clamp (t, 0.0f, 1.0f);
    switch (s) {
        case FadeShape::equalPower: return std::sin (t * (float) pi / 2);
        case FadeShape::linear: return t;
        case FadeShape::sCurve: return (1 - std::cos ((float) pi * t)) / 2;
        case FadeShape::slow: return t * t;
        case FadeShape::fast: return 1 - (1 - t) * (1 - t);
    }
    return t;
}

struct Clip {
    Uuid id = newId();
    std::string name;
    double start = 0, duration = 0, offset = 0, gain = 0, fadeIn = 0.01, fadeOut = 0.05;
    bool loop = false;
    std::vector<Take> takes;
    int activeTake = 0;
    std::string prompt;
    int pending = 0;
    std::optional<std::string> error, voiceID, voiceName;
    std::optional<bool> muted;
    std::optional<double> rate;
    std::optional<FadeShape> fadeInShape, fadeOutShape;
    Json raw;

    double speed() const { return clamp (rate.value_or (1.0), 0.25, 4.0); }
    FadeShape inShape() const { return fadeInShape.value_or (FadeShape::equalPower); }
    FadeShape outShape() const { return fadeOutShape.value_or (FadeShape::equalPower); }
    double end() const { return start + duration; }
    const Take* take() const;
    double spareAfter() const;
    double spareBefore() const;
    void setStart (double s);
    /// Time stretch (Stretch.swift): the take this clip's stretched take was made from, and how many times longer
    /// the stretch made it. Empty when the take playing is not a stretched one.
    struct StretchSource { int take; double factor; };
    std::optional<StretchSource> stretchSource() const;
};

struct Crossfade {
    Clip a, b;
    double start() const { return b.start; }
    double end() const { return a.end(); }
    double length() const { return end() - start(); }
    double centre() const { return (start() + end()) / 2; }
    double latestEnd() const;
    double earliestStart() const;
    std::optional<std::pair<double, double>> fitted (double target, double around) const;
    std::pair<Clip, Clip> applied (double bStart, double aEnd, std::optional<FadeShape> shape = {}) const;
};

/// One plug-in on a track or bus. On the Mac it is an Audio Unit found by its three codes. On Windows the same codes
/// name a built-in effect (Apple's own units, rebuilt), and `vst3` names a VST3 plug-in. `state` is the plug-in's own
/// settings, base64 in the file; the Mac's state is kept as it was and never read on Windows.
struct PluginSlot {
    Uuid id = newId();
    std::string name, maker;
    uint32_t type = 0, subtype = 0, manufacturer = 0;
    bool bypass = false;
    std::optional<std::string> state;          // the Mac plug-in's settings, base64 as in the file, kept as they are
    std::optional<std::string> preset;
    std::optional<std::string> vst3;           // Windows: path or identifier of a VST3 plug-in
    std::optional<std::string> winState;       // Windows: the VST3's own state, base64
    Json raw;
};
uint32_t fourCC (const char* s);
std::string fourCCString (uint32_t);

struct Duck {
    double depth = 9;
    std::optional<Uuid> source;
    Json raw;
};

struct Track {
    Uuid id = newId();
    std::string name;
    TrackKind kind = TrackKind::fx;
    double volume = 0, pan = 0;
    bool mute = false, solo = false;
    SpaceMode spaceMode = SpaceMode::follow;
    std::optional<Uuid> fixedSpace;
    double send = 1, lowCut = 20, highCut = 20000;
    bool spatial = false;
    Vec3 position;
    std::vector<Clip> clips;
    std::map<std::string, std::vector<Keyframe>> automation;
    std::optional<AutoParam> lane;
    std::optional<Uuid> groupID;
    std::optional<double> height, distance;
    std::optional<std::vector<PluginSlot>> plugins;
    std::optional<Duck> duck;
    std::optional<double> lfe;
    std::optional<bool> fxBeforeFader;
    Json raw;

    const std::vector<Keyframe>& keys (AutoParam p) const;
    std::vector<Crossfade> crossfades() const;
    std::optional<Crossfade> crossfade (const Uuid& involving) const;
    std::optional<Crossfade> crossfadePartner (const Uuid& of) const;
    double lfeSend() const { return lfe.value_or (0); }
    void setLfeSend (double v) { if (v < 0.005) lfe.reset(); else lfe = std::min (1.0, v); }
    /// Marquee delete: takes [a, b) out of every clip on the track.
    void remove (double from, double to);
};

struct SceneRegion {
    Uuid id = newId();
    double start = 0, end = 0;
    std::string name;
    std::optional<Uuid> spaceID;
    double transition = 0.12;
    std::string note;
    std::optional<std::string> status;
    Json raw;
};

struct TrackGroup {
    Uuid id = newId();
    std::string name;
    double volume = 0;
    bool mute = false, solo = false, collapsed = false;
    std::optional<std::vector<PluginSlot>> plugins;
    Json raw;
};

struct MusicOptions {
    std::string genre, mood, instruments, avoid, lyrics;
    std::optional<int> tempo;
    bool vocals = false, followScenes = true, loopOnly = false, strict = true;
    std::optional<double> length;
    Json raw;
};

struct RevisionRange { Uuid id = newId(); double start = 0, end = 0; std::string kind; Json raw; };
struct RevisionSegment { double start = 0, end = 0, delta = 0; Json raw; };
struct Revision {
    std::string from;
    std::vector<RevisionRange> ranges;
    std::vector<RevisionSegment> segments;
    std::string summary;
    Json raw;
};

struct VideoRef { std::string path; double duration = 0, fps = 30; int width = 0, height = 0; Json raw; };

struct BusDynamics {
    bool compressor = false;
    double threshold = -18, ratio = 3, attack = 10, release = 150, makeup = 0;
    bool limiter = true;
    double ceiling = -1, limiterRelease = 120;
    Json raw;
};

enum class EffectKind { compressor, limiter, surroundReverb, trims, loudness };
std::string toString (EffectKind);
EffectKind effectKindFrom (const std::string&);
const std::vector<EffectKind>& allEffectKinds();
std::string title (EffectKind);
std::string detail (EffectKind);
struct EffectParam { std::string key, title; Range range; double fallback; bool log; std::string format; double scale = 1; };
const std::vector<EffectParam>& params (EffectKind);

struct Effect {
    Uuid id = newId();
    EffectKind kind = EffectKind::compressor;
    bool on = true;
    std::map<std::string, double> values;
    Json raw;
    double value (const std::string& key) const;
};

struct VoiceSettings {
    std::string id, model = "eleven_multilingual_v2";
    double stability = 0.5, similarity = 0.75, style = 0, speed = 1;
    bool boost = true;
    Json raw;
};

enum class MixFormat { atmos714, surround51, binaural, stereo };
std::string toString (MixFormat);          // "7.1.4", "5.1", "binaural", "stereo"
std::optional<MixFormat> mixFormatFrom (const std::string&);
std::string title (MixFormat);
std::string detail (MixFormat);
std::vector<int> channels (MixFormat);
std::vector<double> fold (MixFormat, std::vector<double> power);

struct TrackGroup;
struct TimelineRow {
    bool isGroup = false;
    const TrackGroup* group = nullptr;
    const Track* track = nullptr;
    Uuid first;
    std::string id() const;
};

struct TrackMix {
    double gain = 0, pan = 0;
    Vec3 position;
    double lowCut = 20, highCut = 20000;
    std::map<Uuid, double> sends;
};

/// One subtitle (Model.swift SubtitleLine): what was said, when, and the same words in Latin letters and in English
/// once those have been made.
struct SubtitleLine {
    Uuid id = newId();
    double start = 0, end = 0;
    std::string speaker, text;
    std::optional<std::string> roman, english;
    Json raw;
};

struct Project {
    std::string name = "Untitled";
    double fps = 30, duration = 30;
    std::optional<VideoRef> video;
    double videoVolume = 0;
    std::vector<Track> tracks;
    std::vector<SceneRegion> scenes;
    std::vector<Space> spaces;
    std::string storyboard;
    std::vector<std::string> storyboardFiles;
    std::optional<double> loopStart, loopEnd;
    std::optional<std::vector<TrackGroup>> groups;
    std::optional<double> masterVolume, surroundTrim, heightTrim;
    std::optional<BusDynamics> dynamics;
    std::optional<VoiceSettings> voice;
    std::optional<std::vector<Effect>> rack;
    std::optional<MixFormat> mixFormat;
    std::optional<MusicOptions> music;
    std::optional<Revision> revision;
    std::optional<std::string> previousVersion, nextVersion;
    std::optional<std::vector<SubtitleLine>> subtitles;   // what is said in the film, for reading on the picture
    std::optional<std::string> subtitleLanguage;         // the language it was spoken in, as ElevenLabs named it
    Json raw;

    static inline double viewFloor = 0;
    double extent() const;
    double reach() const { return std::max (extent() + std::max (20.0, duration * 0.5), viewFloor); }
    MixFormat format() const { return mixFormat.value_or (MixFormat::atmos714); }
    std::optional<Range> loopRange() const;

    static Project starter();

    const Space* space (const std::optional<Uuid>& id) const;
    const Space* spaceNamed (const std::string&) const;
    int trackIndex (const Uuid&) const;
    std::optional<std::pair<int, int>> locateClip (const Uuid&) const;
    const SceneRegion* sceneAt (double t) const;
    const TrackGroup* group (const std::optional<Uuid>& id) const;
    bool anySolo() const;
    std::vector<TimelineRow> rows() const;
    void tidyGroups();

    std::vector<std::pair<const SceneRegion*, double>> sceneWeights (double t) const;
    TrackMix mix (const Track&, double t, bool anySolo) const;

    // Master rack (Effects.swift)
    std::vector<Effect> effects() const;
    std::optional<Effect> active (EffectKind) const;
    BusDynamics bus() const;
    double surroundSpread() const;
    std::pair<double, double> foldTrims() const;
    void setRack (std::vector<Effect>);
};

// MARK: - Mix maths

inline double dbToLinear (double db) { return db <= -80 ? 0 : std::pow (10.0, db / 20); }
inline double linearToDb (double g) { return g <= 0.0001 ? -80 : 20 * std::log10 (g); }
std::optional<double> interpolate (const std::vector<Keyframe>& keys, double t, bool log = false);
/// Clips on one track that overlap the clip `id` get a crossfade the length of the overlap, keeping their curves
/// (Store.crossfadeOverlaps: a clip moved or trimmed into its neighbour).
void crossfadeOverlaps (Project&, const Uuid& clip);
/// Cuts a clip at `t` and keeps its longer side (Store.cutAway). False when `t` is not inside it.
bool cutAway (Clip&, double t);

std::string timecode (double t, double fps);
std::string shortTime (double t);

// MARK: - JSON (the same project.json as the Mac)

Json toJSON (const Project&);
Project projectFromJSON (const Json&);
/// Pretty-printed with sorted keys, as Swift's JSONEncoder writes it with [.prettyPrinted, .sortedKeys].
std::string writeJSON (const Json&);
bool saveProject (const Project&, const Path& folder, std::string* error = nullptr);
std::optional<Project> loadProject (const Path& folder, std::string* error = nullptr);

} // namespace mt
