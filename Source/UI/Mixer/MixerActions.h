// The mixer's edits of the session: the mixer parts of Store+More.swift (groups and buses), Ducking.swift (sidechain:
// a track dips while another is heard, written as points in its Volume lane) and the bus side of SoundPresets.swift.
// Every change goes through Store::mutate or Store::live, so each is one undo step.
#pragma once

#include "Store.h"

namespace mt::mixer {

const Track* findTrack (const Project&, const Uuid&);
const TrackGroup* findGroup (const Project&, const Uuid&);

/// Edits one track as one undo step.
void editTrack (Store&, const Uuid& id, const std::function<void (Track&)>& change);
/// Edits one track mid-gesture (no undo step until Store::commit).
void liveTrack (Store&, const Uuid& id, const std::function<void (Track&)>& change);

/// Puts tracks into a bus, creating it by name if needed (names match without regard to case). No name sends them
/// straight to the master. Returns the bus's id.
std::optional<Uuid> setGroup (Store&, const std::optional<std::string>& name, const std::vector<Uuid>& ids);
void editGroup (Store&, const Uuid& id, const std::function<void (TrackGroup&)>& change, bool undoable = true);
/// Sends everything on a bus to the master; the bus goes away.
void ungroup (Store&, const Uuid& id);
/// "Bus 2" and so on: the next free name.
std::string nextBusName (const Project&);

/// Switches ducking on a track on (listens for where the other sound is heard and writes its Volume lane) or off
/// (clears it). `source`: not given = keep the one it had; given but empty = every voice; given = that track.
/// The listening runs on its own thread; the change lands as one undo step on the UI thread when it is done.
void setDucking (Store&, const Uuid& id, bool on, std::optional<double> depth = {}, std::optional<std::optional<Uuid>> source = {});

/// Where voice is heard in a recording (VoiceActivity in Ducking.swift), in seconds.
std::vector<Range> voiceRegions (const std::vector<float>& left, const std::vector<float>& right, double sampleRate, bool speech);
std::vector<Range> mergeRegions (std::vector<Range>, double gap);
std::vector<Keyframe> duckKeys (const std::vector<Range>& regions, double depth, double duration);

/// A ready-made sound (SoundPresets.swift): a short chain of built-in effects by four-letter code, with the settings
/// by parameter number. On Windows the same codes name the rebuilt built-in effects.
struct SoundPreset {
    struct Link { std::string code, name; std::map<int, float> set; };
    std::string name, about, group;
    std::vector<Link> chain;
};
const std::vector<SoundPreset>& soundPresets();
std::vector<std::string> presetGroups();
const SoundPreset* presetNamed (const std::string&);
/// The preset on a bus's or track's plug-ins, if any.
std::optional<std::string> presetOf (const std::optional<std::vector<PluginSlot>>&);
/// One sound for a whole bus, in place of the one it had (nullptr: none).
void applyPresetToGroup (Store&, const Uuid& group, const SoundPreset*);

/// The master rack (Effects.swift withEffect, removeEffect): changes one effect, adding it if it is not there yet.
void withEffect (Project&, EffectKind, const std::function<void (Effect&)>& change);
void removeEffect (Project&, EffectKind);

/// What the master bus measures while playing (Player.swift's LoudnessMeter), for the master panel.
struct Loudness {
    std::optional<double> integrated, momentary, shortTerm, truePeak;
    double compressor = 0, limiter = 0;   // gain reduction now, dB (0 or less)
};

/// Things the mixer calls that live in other parts of the port. Set them where those parts are wired up.
struct Hooks {
    /// The master bus's loudness and gain reduction. Unset: the panel shows dashes.
    static inline std::function<Loudness()> loudness;
    static inline std::function<void()> resetLoudness;
    /// MasterPanel's "Measure full mix" (Exporter.measure): renders the session and returns one row per format
    /// (name, LUFS or none when silent, true peak). Runs on its own thread; `done` is called on the UI thread.
    /// Unset: the button is not shown.
    struct MixMeasure { std::string name; std::optional<double> lufs; double truePeak = -99; };
    static inline std::function<void (Store&, std::function<void (std::vector<MixMeasure>, std::string problem)> done)> measureMix;
    /// A preset's chain as plug-in slots, each already holding its settings. Unset: slots carrying the codes, names and
    /// preset name, with no state (the engine reads the settings from soundPresets()).
    static inline std::function<std::vector<PluginSlot> (const SoundPreset&)> presetSlots;
    /// EQDuck.swift's "Make Room with EQ" (renders new takes). Unset: the button says it is not ready yet.
    static inline std::function<void (Store&, const Uuid& track, double maxCut, std::optional<Uuid> source)> carveForVoice;
};

} // namespace mt::mixer
