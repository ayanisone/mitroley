// The Store methods the commands use that the Windows Store does not have yet (Store.swift, Store+More.swift,
// Voice.swift, Dubbing.swift, CutCheck.swift): generating takes, cues, music, footsteps, the film's own sound,
// voices, dubbing and the session helpers around them. The blocking ones are for a worker thread and touch the store
// only through cmd::onUi; the others are for the interface thread.
#pragma once

#include "Commands.h"
#include "DSP/Analysis.h"

namespace mt::ops {

// Interface thread
Path subfolder (Store&, const std::string& name);
Path videoURL (const Store&);
Uuid addTrack (Store&, TrackKind, std::optional<std::string> name = {});
Uuid addSpace (Store&, const SpaceTemplate&);
Uuid addCue (Store&, const std::string& prompt, const Uuid& track, double start, double duration, bool loop, std::optional<std::string> name,
             double fadeIn, double fadeOut, double gain);
std::vector<Uuid> missingCues (const Project&);
/// Overlaps a clip with its neighbour and fades one into the other (Store.crossfade with a length and shape).
bool crossfade (Store&, const Uuid& clip, std::optional<double> length, std::optional<FadeShape> shape);
/// Moves a track to `position` in the list (Project.moveTrack(_:to:) in TrackOrder.swift).
void moveTrackTo (Project&, const Uuid&, int position);
void setFormat (Store&, MixFormat);
void setLoop (Store&, double start, double end);
void clearLoop (Store&);
void importIR (Store&, const Path& source, const Uuid& space);
/// A change that makes no undo step of its own (a take arriving): undo takes it back with the step before.
void quiet (Store&, const std::function<void (Project&)>&);
void setBusy (Store&, const std::string&);

// Worker thread
/// Asks ElevenLabs for `count` takes of a clip (sound or, with a voice, speech), in parallel.
void fetchTakes (Store&, const Uuid& clip, int count, double influence, bool marked);
void moreTakes (Store&, const Uuid& clip, int count, double influence = 0.3, std::optional<double> duration = {});
Uuid generate (Store&, const std::string& prompt, const Uuid& track, double start, double duration, int takes, bool loop, double influence,
               std::optional<std::string> name, double fadeIn, double fadeOut, double gain);
std::pair<int, int> generateMissing (Store&, int takes);

struct MusicSection { double start = 0, end = 0; std::string cue; std::vector<std::string> styles; };
/// The composition plan sent to ElevenLabs for a piece (Store.composeMusic): the chunks, where it starts and its length.
struct MusicPlan { Json chunks = Json::array(); double start = 0, length = 0; std::string prompt; };
MusicPlan musicPlan (const Project&, const std::string& style, std::optional<std::vector<MusicSection>> sections, const MusicOptions&, double playhead);
/// `into`: an existing music clip that gets the new piece as another take. `from`: where a piece of a hand-set length starts.
Uuid composeMusic (Store&, const std::string& style, std::optional<std::vector<MusicSection>> sections, std::optional<Uuid> track, const MusicOptions&,
                   std::optional<Uuid> into = {}, std::optional<double> from = {});
/// Another version of a music clip from its description (Store.recompose). `length` unset: the whole film from its start.
void recompose (Store&, const Uuid& clip, std::optional<double> length);

/// The stretches a space's ambience bed covers (Store.fillAmbience): runs of its scenes, overlapping by the transitions.
struct AmbienceRange { double start = 0, end = 0, fadeIn = 0, fadeOut = 0; };
std::vector<AmbienceRange> ambienceRanges (const Project&, const Uuid& space);
/// A looping bed for every run of scenes that uses a space. Returns how many beds were asked for.
int fillAmbience (Store&, const Uuid& space);

int placeSteps (Store&, const Uuid& track, std::vector<double> times, const std::string& prompt, std::optional<Uuid> source, double gain,
                double variation, std::optional<std::pair<double, double>> replace);
/// The prompt sent for a walk (placeSteps).
std::string stepsPrompt (const std::string& prompt);

Path extractOriginalAudio (Store&);
Uuid addOriginalSound (Store&);
std::vector<std::string> splitOriginalSound (Store&);
/// Splits one clip into stems on new tracks in a group and mutes the clip (Store.splitClipIntoStems).
std::vector<std::string> splitClipIntoStems (Store&, const Uuid& clip);

std::vector<SpokenLine> transcribe (Store&);
std::vector<SpokenLine> transcribeToTrack (Store&, std::optional<Uuid> track = {});
Uuid speak (Store&, const std::string& text, Voice, const Uuid& track, double start, int takes, std::optional<std::string> name, double gain);
void fitVoice (Store&, const Uuid& clip);

std::vector<CutFinding> checkCuts (Store&);

/// Dubbing (Dubbing.swift): what can be dubbed, and one job per language.
struct DubJob { std::string language, state; bool failed = false, done = false; };
std::vector<std::pair<std::optional<Uuid>, std::string>> dubSources (const Project&);
/// Runs every language at once and returns when all are done. `progress` is told about every change (any thread).
void dub (Store&, std::optional<Uuid> source, const std::vector<std::string>& languages, std::function<void (const std::vector<DubJob>&)> progress);

} // namespace mt::ops
