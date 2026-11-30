// The inspector's edits of the session: the parts of Store.swift, Store+More.swift, SoundPresets.swift, Plugins.swift
// and Voice.swift the inspector panels call, as helpers over Store (Store.* itself is not changed). Every change goes
// through Store::mutate (one undo step) or Store::live (mid-gesture; Store::commit ends it).
// What needs a service (ElevenLabs, Claude, the video analysis) is a hook here, set by the part that provides it.
#pragma once

#include "Store.h"

namespace mt::edits {

// MARK: - Finding things

const Clip* clip (const Project&, const Uuid&);
const Track* trackOf (const Project&, const Uuid& clip);
const Track* track (const Project&, const Uuid&);
const SceneRegion* scene (const Project&, const Uuid&);
const Space* space (const Project&, const Uuid&);
const TrackGroup* group (const Project&, const Uuid&);

// MARK: - Edits by id (undoable = mutate, else live)

void clip (Store&, const Uuid&, const std::function<void (Clip&)>&, bool undoable = true);
void track (Store&, const Uuid&, const std::function<void (Track&)>&, bool undoable = true);
void scene (Store&, const Uuid&, const std::function<void (SceneRegion&)>&, bool undoable = true);
void space (Store&, const Uuid&, const std::function<void (Space&)>&, bool undoable = true);
void music (Store&, const std::function<void (MusicOptions&)>&, bool undoable = false);
void voice (Store&, const std::function<void (VoiceSettings&)>&, bool undoable = false);

/// Store.addSpace(from:): a new space from a template, its name made unique and its hue spread from the others.
Uuid addSpace (Store&, const SpaceTemplate&);

/// Store.setCrossfade(a:b:length:live:): the overlap of two clips set to `length`, about its centre where it can.
void setCrossfadeLength (Store&, const Uuid& a, const Uuid& b, double length, bool live);

/// Store.applyPreset(_:to:): a preset's chain on a track in place of the preset it had; hand-added plug-ins are kept.
void applyPreset (Store&, const Uuid& track, const std::string& preset);   // empty: none
std::optional<std::string> presetOf (const Track&);
void setPluginBypass (Store&, const Uuid& track, const Uuid& slot, bool bypass);
void removePlugin (Store&, const Uuid& track, const Uuid& slot);

/// ScoreSection's Dip slider: moves the duck points already in the Volume lane to the new depth (no new listening).
void setDuckDepth (Store&, const Uuid& track, double depth);

/// VoiceOverSection's Distance: quieter, duller and roomier further away.
void setVoiceDistance (Store&, const Uuid& track, double distance);

/// The VoiceOverSection's filter presets: name, low cut, high cut.
struct VoiceFilter { const char* name; double low, high; };
const std::vector<VoiceFilter>& voiceFilters();

// MARK: - Hooks for what lives in other parts (services, Claude, analysis)

/// Each is unset until the part that provides it sets it; the inspector then tells the user it is not ready.
struct Hooks {
    /// Store.generate(prompt:track:start:duration:takes:loop:influence:): a new clip of generated sound. Returns its id.
    static inline std::function<std::optional<Uuid> (Store&, const std::string& prompt, const Uuid& track, double start,
                                                     double duration, int takes, bool loop, double influence)> generate;
    /// Store.moreTakes(for:count:influence:duration:).
    static inline std::function<void (Store&, const Uuid& clip, int count, double influence, std::optional<double> duration)> moreTakes;
    /// Store.recompose(_:length:): another take of a music clip.
    static inline std::function<void (Store&, const Uuid& clip, std::optional<double> length)> recompose;
    /// Store.composeMusic(style:track:options:): the score. Returns the new clip.
    static inline std::function<std::optional<Uuid> (Store&, const Uuid& track, const MusicOptions&)> composeMusic;
    /// Store.speak(_:voice:track:start:): the VoiceOverSection's Speak at Playhead. Returns the new clip.
    static inline std::function<std::optional<Uuid> (Store&, const std::string& line, const std::string& voiceID, const Uuid& track, double start)> speakVoiceOver;
    /// Store.transcribeToTrack(_:).
    static inline std::function<void (Store&, const Uuid& track)> transcribeToTrack;
    /// The ElevenLabs voices for a dialogue clip's voice menu (Store.voices): id, name, detail, accent.
    struct Voice { std::string id, name, detail, accent; };
    static inline std::function<std::vector<Voice> (Store&)> voices;
    /// Store.fillAmbience(space:).
    static inline std::function<void (Store&, const Uuid& space)> fillAmbience;
    /// Store.placeSteps(track:times:prompt:). Returns how many were placed.
    static inline std::function<int (Store&, const Uuid& track, const std::vector<double>& times, const std::string& prompt)> placeSteps;
    /// Panels.clipStems: split a clip into stems (ElevenLabs).
    static inline std::function<void (Store&, const Uuid& clip)> clipStems;
    /// Panels.originalSound(store, stems:): the film's own sound as a track, or split.
    static inline std::function<void (Store&, bool stems)> originalSound;
    /// Panels.clipVoice: keep only the voice in a clip, as a new take (ElevenLabs voice isolator).
    static inline std::function<void (Store&, const Uuid& clip)> clipVoice;
    /// File > Use the Film's Own Sound > Voices Only, on a Track (Store.isolateFilmVoice).
    static inline std::function<void (Store&)> filmVoices;
    /// Panels.importRevision: load a revised cut (Conform.swift).
    static inline std::function<void (Store&)> importRevision;
    /// Store.chooseIR(space:): load an impulse response into a space.
    static inline std::function<void (Store&, const Uuid& space)> chooseIR;
    /// RevisionSection's "Ask Claude to Sound These", and the Claude panel in general.
    static inline std::function<void (Store&, const std::string& message)> askClaude;
    /// Whether an ElevenLabs key is saved (Secrets.has(.elevenLabs)).
    static inline std::function<bool()> hasElevenLabs;
    /// Footstep tapping: the track being tapped and the marks so far (Store.tapTrack, Store.taps).
    static inline std::optional<Uuid> tapTrack;
    static inline std::vector<double> taps;
};

} // namespace mt::edits
