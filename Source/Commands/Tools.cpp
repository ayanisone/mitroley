// The tool definitions (Commands.tools in Commands.swift): every tool Claude can call, with its JSON Schema.
// Text as on the Mac; "the Mac" reads "the computer" and the app is momolay.
#include "Commands.h"
#include "DSP/Library.h"
#include "Engine/Exporter.h"
#include "Engine/Plugins.h"

namespace mt {

namespace {
Json tool (const std::string& name, const std::string& description, Json props = Json::object(), std::vector<std::string> required = {}) {
    return { { "name", name }, { "description", description },
             { "input_schema", { { "type", "object" }, { "properties", props }, { "required", required } } } };
}
Json p (const std::string& type, const std::string& description, Json extra = Json::object()) {
    Json d = { { "type", type }, { "description", description } };
    for (auto& [k, v] : extra.items()) d[k] = v;
    return d;
}
template <typename T, typename F> Json names (const std::vector<T>& all, F f) {
    Json out = Json::array();
    for (auto& x : all) out.push_back (f (x));
    return out;
}
Json enumOf (Json values) { return { { "enum", values } }; }
}

const Json& Commands::tools() {
    static const Json list = [] {
        const Json position = {
            { "type", "object" },
            { "description", "Room position. x: -1 left \xe2\x80\xa6 1 right. y: -1 behind \xe2\x80\xa6 1 in front of the listener. z: 0 ear level \xe2\x80\xa6 1 overhead." },
            { "properties", { { "x", { { "type", "number" } } }, { "y", { { "type", "number" } } }, { "z", { { "type", "number" } } } } },
        };
        const Json reverbs = names (allReverbKinds(), [] (ReverbKind k) { return toString (k); });
        const Json kinds = names (allTrackKinds(), [] (TrackKind k) { return toString (k); });
        const Json modes = Json::array ({ "follow", "fixed", "dry" });
        const Json params = names (allAutoParams(), [] (AutoParam k) { return toString (k); });
        const Json fades = Json::array ({ "equalPower", "linear", "sCurve", "slow", "fast" });
        const Json formats = Json::array ({ "7.1.4", "5.1", "binaural", "stereo" });
        const Json exports = names (allExportFormats(), [] (ExportFormat f) { return toString (f); });
        const Json shapes = names (SoundItem::allShapes(), [] (SoundItem::Shape s) { return SoundItem::toString (s); });
        const Json tones = Json::array ({ "low", "mid", "bright" });
        const Json effects = names (allEffectKinds(), [] (EffectKind k) { return toString (k); });
        std::string presets;
        for (auto& s : SoundPreset::all()) presets += (presets.empty() ? "" : " ") + s.name + " (" + s.about + ")";

        Json t = Json::array();
        t.push_back (tool ("get_project", "Returns the whole session: video, storyboard, spaces, scenes, tracks, clips, takes and automation. Call this first."));
        t.push_back (tool ("new_session", "Starts a new, empty session and makes it the open one. The previous session is saved and stays on disk.",
                           { { "name", p ("string", "Session name.") } }, { "name" }));
        t.push_back (tool ("import_video", "Loads a video file into the session. The timeline takes the video's length and shots are detected automatically.",
                           { { "path", p ("string", "Absolute path to the video file.") } }, { "path" }));
        t.push_back (tool ("analyze_video", "Detects shot cuts and shows you the picture. With no arguments: one strip per shot, each strip being up to six moments of that shot side by side with its time written on it (read left to right, then the next row), so you see what moves inside the shot and not just what is in it. Compare the cells of a strip: a foot pressing a lever, a hand turning a grip, a finger on a switch, a door starting to move are small changes between cells, and each is a sound. With start and end: single full frames of that stretch, for exact timing.",
                           { { "start", p ("number", "Only look from this time. Use with end to study one stretch closely, e.g. 4 frames a second inside a shot to follow something moving.") },
                             { "end", p ("number", "Only look up to this time.") },
                             { "interval", p ("number", "Seconds between sampled frames. Default: about 1 s, widened until the frames fit max_frames.") },
                             { "max_frames", p ("integer", "Upper limit on frames returned. Default 24, maximum 40.") } }));
        t.push_back (tool ("get_frames", "Returns still frames at exact times, for a closer look at a moment (a door closing, a foot landing, a character crossing a doorway). Pass region to enlarge one part of the picture when the thing that matters is small in frame: a boot on a gear lever, a hand on a control, a latch.",
                           { { "times", { { "type", "array" }, { "items", { { "type", "number" } } }, { "description", "Times in seconds. Up to 12." } } },
                             { "region", { { "type", "array" }, { "items", { { "type", "number" } } }, { "description", "Part of the picture to enlarge: x, y, width, height as fractions of the frame from the top left, e.g. [0.1, 0, 0.45, 0.6] for the upper left." } } } },
                           { "times" }));
        t.push_back (tool ("list_space_templates", "Lists the built-in acoustic spaces (Living Room, Cave, Street, Next Room \xe2\x80\xa6) with their settings."));
        t.push_back (tool ("define_space", "Creates or updates an acoustic space by name. A space is what a place sounds like: its reverb, echo, how dark the reflections are, and how muffled or quiet direct sound becomes there. Start from a template and adjust only what differs.",
                           { { "name", p ("string", "Name shown in the scene lane, e.g. \"Dining room\".") },
                             { "template", p ("string", "Built-in space to start from, e.g. \"Living Room\", \"Cave\", \"Next Room\".") },
                             { "reverb", p ("string", "Reverb character.", enumOf (reverbs)) },
                             { "wet", p ("number", "0\xe2\x80\xa6" "1. How much sound goes into the room's reverb. Furnished room \xe2\x89\x88 0.15, tiled bathroom \xe2\x89\x88 0.4, cave \xe2\x89\x88 0.45, outdoors \xe2\x89\x88 0.03.") },
                             { "size", p ("number", "0\xe2\x80\xa6" "1, small room to large, overriding the reverb type's own size.") },
                             { "tone_hz", p ("number", "Low-pass on the reverb return, 300\xe2\x80\xa6" "20000. Soft furnishings \xe2\x89\x88 6000, hard bright room \xe2\x89\x88 12000, cave \xe2\x89\x88 4000.") },
                             { "echo", p ("number", "0\xe2\x80\xa6" "1. Discrete echo before the reverb, for caves, tunnels, canyons.") },
                             { "echo_time", p ("number", "Echo delay in seconds, 0.05\xe2\x80\xa6" "1.") },
                             { "echo_feedback", p ("number", "0\xe2\x80\xa6" "0.9. How many times the echo repeats.") },
                             { "muffle_hz", p ("number", "Low-pass applied to the direct sound while in this space, 200\xe2\x80\xa6" "20000. 20000 = none. Use for sound heard through a wall, from inside a car, or underwater.") },
                             { "dry_trim_db", p ("number", "dB applied to the direct sound while in this space, e.g. -6 when the source is in the next room.") },
                             { "ambience_prompt", p ("string", "A sound-effect prompt for this place's background sound.") },
                             { "impulse_response", p ("string", "Path to an audio file with an impulse response of a real room. The space then uses it (IR reverb) instead of the built-in reverb; reverb and size no longer apply. Pass an empty string to go back to the built-in reverb.") } },
                           { "name" }));
        t.push_back (tool ("set_scenes", "Replaces the scene lane. Scenes are the time regions that tell every scene-following track which space it is in. Cover the whole timeline without gaps. Split wherever the acoustic space changes, which is not always at a cut: a character walking from one room to another inside one shot needs two scenes with a long transition.",
                           { { "scenes", { { "type", "array" }, { "items", {
                               { "type", "object" },
                               { "properties", { { "start", { { "type", "number" } } }, { "end", { { "type", "number" } } },
                                                 { "name", p ("string", "Short label, e.g. \"Kitchen, wide\".") },
                                                 { "space", p ("string", "Name of a space defined with define_space or a template name. Omit for no acoustics.") },
                                                 { "transition", p ("number", "Seconds of crossfade into this scene. 0.1 for a hard cut, 1\xe2\x80\x93" "3 when the camera or character moves between spaces.") },
                                                 { "note", p ("string", "What happens, for the humans reading the session.") } } },
                               { "required", { "start", "end", "name" } } } } } } },
                           { "scenes" }));
        t.push_back (tool ("add_track", "Adds a track.",
                           { { "name", p ("string", "Track name.") },
                             { "kind", p ("string", "What the track holds.", enumOf (kinds)) },
                             { "space_mode", p ("string", "follow = takes on the space of the current scene (foley, fx, usually ambience). fixed = always in one space. dry = no space (music, voice-over).", enumOf (modes)) },
                             { "fixed_space", p ("string", "Space name when space_mode is fixed.") },
                             { "spatial", p ("boolean", "true = a point source with a room position (an Atmos object). false = a stereo bed.") },
                             { "position", position } },
                           { "name", "kind" }));
        t.push_back (tool ("update_track", "Changes a track's mix settings, or moves it with index. Only the fields you pass change.",
                           { { "track", p ("string", "Track name or id.") },
                             { "name", p ("string", "New name.") },
                             { "volume_db", p ("number", "Fader in dB, -60\xe2\x80\xa6" "12.") },
                             { "pan", p ("number", "-1\xe2\x80\xa6" "1, for stereo-bed tracks.") },
                             { "mute", p ("boolean", "Mute.") }, { "solo", p ("boolean", "Solo.") },
                             { "space_mode", p ("string", "follow, fixed or dry.", enumOf (modes)) },
                             { "fixed_space", p ("string", "Space name when space_mode is fixed.") },
                             { "space_amount", p ("number", "0\xe2\x80\xa6" "1. How strongly spaces apply to this track.") },
                             { "low_cut_hz", p ("number", "High-pass, 20\xe2\x80\xa6" "2000.") },
                             { "high_cut_hz", p ("number", "Low-pass, 200\xe2\x80\xa6" "20000.") },
                             { "lfe_send", p ("number", "0\xe2\x80\xa6" "1. How much of the track's low end (below 120 Hz) also goes to the sub channel in the 7.1.4 and Atmos exports. Use for thunder, explosions, impacts, heavy landings, deep rumbles; 0.5\xe2\x80\x93" "1 for the big ones. Leave at 0 for footsteps, voices, light effects and most music.") },
                             { "spatial", p ("boolean", "Point source with a room position, or stereo bed.") },
                             { "position", position },
                             { "duck_under_voice", p ("boolean", "Music tracks only. true = find where someone speaks (on voice-over tracks, and in the film's own sound when it is turned up) and write a Volume lane that dips the music under them. false = remove those dips. Off unless asked for.") },
                             { "duck_depth_db", p ("number", "How far the music dips, 3\xe2\x80\xa6" "18 dB. 9 by default.") },
                             { "index", p ("integer", "Moves the track to this place in the track list, 0 = top (the order get_project lists them in). It joins a group when it lands between two tracks of that group, keeps its own group when it lands at that group's edge, and otherwise leaves its group.") } },
                           { "track" }));
        t.push_back (tool ("set_automation", "Writes automation on a track. Without from/to it replaces the whole lane; with from and to it replaces only the keyframes inside that time range and leaves the rest, so you can work scene by scene. Pass an empty list to clear. Parameters: volume (dB added to the fader), highCut (Hz, lower = more muffled or further away), lowCut (Hz, higher = thinner, smaller), send (0\xe2\x80\xa6" "1 how much of the scene's space is heard), x (left-right; on stereo-bed tracks this is the pan), y (depth), z (height). Each keyframe's curve says how the value travels to the next one: omit for a straight line, \"hold\" to stay put and jump at the next keyframe (use at cuts), \"smooth\" to ease in and out (use for moves).",
                           { { "track", p ("string", "Track name or id.") },
                             { "param", p ("string", "Which parameter.", enumOf (params)) },
                             { "from", p ("number", "Start of the range to replace.") },
                             { "to", p ("number", "End of the range to replace.") },
                             { "keyframes", { { "type", "array" }, { "items", { { "type", "object" },
                                 { "properties", { { "time", { { "type", "number" } } }, { "value", { { "type", "number" } } },
                                                   { "curve", { { "type", "string" }, { "enum", { "linear", "hold", "smooth" } } } } } },
                                 { "required", Json::array ({ "time", "value" }) } } } } } },
                           { "track", "param", "keyframes" }));
        t.push_back (tool ("generate_sfx", "Generates a sound effect with ElevenLabs and places it on a track as a clip with several takes to choose from. Waits for the takes. Prompts work best when they describe the sound itself, the material and the perspective, without the room (the space adds the room): \"single leather shoe footstep on a wooden floor, close, dry\". ElevenLabs makes 0.5\xe2\x80\x93" "30 s; for longer ambience set loop true and any duration.",
                           { { "track", p ("string", "Track name or id.") },
                             { "prompt", p ("string", "Description of the sound.") },
                             { "start", p ("number", "Timeline position in seconds.") },
                             { "duration", p ("number", "Clip length in seconds.") },
                             { "takes", p ("integer", "How many alternatives to generate, 1\xe2\x80\x93" "4. Default 3.") },
                             { "loop", p ("boolean", "Seamless loop, tiled to fill the clip. For ambience and steady textures.") },
                             { "prompt_influence", p ("number", "0\xe2\x80\xa6" "1. Higher follows the prompt more literally with less variety. Default 0.3.") },
                             { "name", p ("string", "Clip name.") },
                             { "fade_in", p ("number", "Seconds.") }, { "fade_out", p ("number", "Seconds.") },
                             { "gain_db", p ("number", "Clip gain in dB.") } },
                           { "track", "prompt", "start", "duration" }));
        t.push_back (tool ("generate_missing", "Generates audio for every cue that has a prompt but no sound yet (placeholders). Cues with identical prompts share one generation. Waits until done.",
                           { { "takes", p ("integer", "Takes per cue, 1\xe2\x80\x93" "4. Default 2.") } }));
        t.push_back (tool ("compose_music", "Composes one piece of music for the film with ElevenLabs and places it on a music track. The piece is built from sections that follow the picture, so the music changes where the film does. Write the sections yourself after watching the video: one per scene or group of shots, each with styles that say how the music should feel there (mood, energy, instrumentation: \"tense\", \"sparse\", \"low strings\", \"full orchestra hit\"). Sections must be 3 s to 2 min each; shorter ones are merged with a neighbour. Give genre, mood, instruments and tempo for the whole piece. Never name artists, bands or existing songs. Instrumental unless vocals is true. Costs credits and takes a minute or more. Call it again for another take.",
                           { { "style", p ("string", "Extra overall style terms, comma-separated.") },
                             { "genre", p ("string", "Genre, e.g. cinematic orchestral, lo-fi, synthwave, Indian classical fusion.") },
                             { "mood", p ("string", "Mood, e.g. hopeful, tense, playful.") },
                             { "instruments", p ("string", "Lead instruments, comma-separated.") },
                             { "tempo_bpm", p ("integer", "Tempo in BPM. Omit to let the music decide.") },
                             { "avoid", p ("string", "What must not be in it, comma-separated, e.g. drums, electric guitar.") },
                             { "vocals", p ("boolean", "true = sung, with lyrics. Default false (instrumental).") },
                             { "lyrics", p ("string", "Lyrics, one line per row, when vocals is true. Original words only.") },
                             { "start", p ("number", "Score only from this time.") }, { "end", p ("number", "Score only up to this time.") },
                             { "sections", { { "type", "array" }, { "description", "Sections in order, covering the stretch to score. Omit to use the scene lane as it is." }, { "items", {
                                 { "type", "object" },
                                 { "properties", { { "start", { { "type", "number" } } }, { "end", { { "type", "number" } } },
                                                   { "cue", p ("string", "Short label for the section, e.g. \"Storm builds\".") },
                                                   { "styles", { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "How the music feels here: mood, energy, instrumentation." } } } } },
                                 { "required", Json::array ({ "start", "end" }) } } } } },
                             { "track", p ("string", "Music track name or id. Defaults to the first music track, created if needed.") } }));
        t.push_back (tool ("import_revised_video", "Loads a revised cut of the film that is already in the session. The app compares the two cuts shot by shot, makes a new session for the new cut, and moves every sound, keyframe and scene with its picture. Nothing is regenerated. Returns the stretches that are new or longer and so have no sound yet: work only on those.",
                           { { "path", p ("string", "Absolute path to the revised video file.") } }, { "path" }));
        t.push_back (tool ("get_revision", "For a session made from a revised cut: the stretches of picture that are new (\"new\") or where a shot runs longer than before (\"longer\"). Everything outside them already has its sound from the previous cut and should be left alone unless the user asks."));
        t.push_back (tool ("set_group", "Puts tracks into a group (one fader, mute and solo for all of them, and they fold away together), or takes them out. The group is created by name if it does not exist.",
                           { { "tracks", { { "type", "array" }, { "items", { { "type", "string" } } }, { "description", "Track names or ids." } } },
                             { "group", p ("string", "Group name, e.g. SFX, Ambience, Music. Omit to remove the tracks from their group.") },
                             { "volume_db", p ("number", "Group fader in dB, added to every track in it.") },
                             { "mute", p ("boolean", "Mute the whole group.") }, { "solo", p ("boolean", "Solo the whole group.") },
                             { "collapsed", p ("boolean", "Fold the group's tracks away in the timeline.") } },
                           { "tracks" }));
        t.push_back (tool ("place_steps", "Places footsteps one footfall at a time, so they match the walk on screen. First find the frame of every footfall: step through the walking shot with analyze_video (start, end, interval 0.1 or less) and note the time each foot lands. Then call this with those times. The app records a walk on the surface you describe, cuts it into single steps, and puts a different step on every time, each varied a little in level and pitch. Use this instead of one long footsteps clip. Uses two generations however many steps there are; pass source_clip to cut the steps from a footsteps clip that already exists and spend nothing.",
                           { { "track", p ("string", "Foley track name or id.") },
                             { "times", { { "type", "array" }, { "items", { { "type", "number" } } }, { "description", "Time in seconds of every footfall, in order." } } },
                             { "prompt", p ("string", "Shoe and surface, e.g. \"heavy boots on packed snow\", \"bare feet on wet stone\".") },
                             { "source_clip", p ("string", "Id of an existing footsteps clip to cut the steps from, instead of generating.") },
                             { "gain_db", p ("number", "Level for all steps, dB.") },
                             { "variation", p ("number", "0\xe2\x80\xa6" "1 how much each step differs in level and pitch. Default 0.5.") },
                             { "replace_from", p ("number", "With replace_to: first remove the clips on the track that start in this range (the old footsteps).") },
                             { "replace_to", p ("number", "End of the range to clear.") } },
                           { "track", "times" }));
        t.push_back (tool ("original_sound", "Brings the film's own soundtrack into the session so parts of it can be reused. mode \"track\" puts the whole soundtrack on one muted track (instant, free). mode \"stems\" splits it with ElevenLabs into voice, drums, bass, guitar, piano and other, each on its own track in a muted group (costs credits, takes a minute). There is no clean effects-only stem: sound effects mostly land in \"other\", percussive ones in \"drums\".",
                           { { "mode", p ("string", "track or stems.", enumOf (Json::array ({ "track", "stems" }))) } }, { "mode" }));
        t.push_back (tool ("transcribe_voices", "Listens to the film's own soundtrack and returns every spoken line with its speaker and start and end time. Use it to find voice-over or dialogue in the video. With place true, each line is also put on a voice track as a cue waiting for a voice. Costs a few credits.",
                           { { "place", p ("boolean", "Also place the lines as cues on a voice track. Default false.") } }));
        t.push_back (tool ("list_voices", "Lists ElevenLabs voices that can speak a line, with accent, gender, age and a description. First the voices in the user's account; with library true, also voices from ElevenLabs' shared library that match. Pick voices that fit the characters on screen: look at who is speaking (age, gender, where they are from) and match accent and age.",
                           { { "search", p ("string", "Words to match in the name or description.") },
                             { "accent", p ("string", "Accent, e.g. indian, british, american.") },
                             { "gender", p ("string", "male or female.") },
                             { "library", p ("boolean", "Also search the shared voice library. A library voice is added to the user's account the first time it speaks.") } }));
        t.push_back (tool ("speak_line", "Has an ElevenLabs voice say a line and places it on a voice track at a time. Use it to re-record voice-over found with transcribe_voices: same words, same start time. Returns the takes with their length; if a take is longer than the original line, tighten it with update_clip speed (up to about 1.15) or start it slightly earlier. For a group speaking together, call this once per voice with the same text and start, three or four different voices, each a few dB lower, and nudge their starts 20 to 60 ms apart so it sounds like a crowd and not a chorus effect. You cannot hear the result, so tell the user which voices you chose and why.",
                           { { "text", p ("string", "The words to say. Punctuation shapes the delivery.") },
                             { "voice", p ("string", "Voice id or exact name from list_voices.") },
                             { "start", p ("number", "Timeline position in seconds.") },
                             { "track", p ("string", "Voice track name or id. Defaults to the first voice track, created if needed.") },
                             { "takes", p ("integer", "Alternatives to generate, 1\xe2\x80\x93" "3. Default 2.") },
                             { "name", p ("string", "Clip name.") },
                             { "gain_db", p ("number", "Clip gain in dB.") } },
                           { "text", "voice", "start" }));
        t.push_back (tool ("add_audio_clip", "Places an existing audio file on a track.",
                           { { "track", p ("string", "Track name or id.") },
                             { "file", p ("string", "Absolute path to a wav, mp3, m4a or aiff file.") },
                             { "start", p ("number", "Timeline position in seconds.") },
                             { "name", p ("string", "Clip name.") },
                             { "duration", p ("number", "Clip length. Defaults to the file's length.") },
                             { "offset", p ("number", "Seconds into the file to start from.") },
                             { "loop", p ("boolean", "Tile the file to fill the clip.") },
                             { "fade_in", p ("number", "Seconds.") }, { "fade_out", p ("number", "Seconds.") },
                             { "gain_db", p ("number", "Clip gain in dB.") } },
                           { "track", "file", "start" }));
        t.push_back (tool ("update_clip", "Moves, trims or adjusts a clip, or switches its take. Only the fields you pass change.",
                           { { "clip", p ("string", "Clip id.") },
                             { "track", p ("string", "Move the clip to this track (name or id).") },
                             { "start", p ("number", "Seconds.") }, { "duration", p ("number", "Seconds.") }, { "offset", p ("number", "Seconds into the source.") },
                             { "gain_db", p ("number", "dB.") }, { "fade_in", p ("number", "Seconds.") }, { "fade_out", p ("number", "Seconds.") },
                             { "loop", p ("boolean", "Tile the source.") }, { "active_take", p ("integer", "Zero-based take index.") },
                             { "speed", p ("number", "Playback speed 0.5\xe2\x80\xa6" "2. Below 1 is slower and lower in pitch (heavier, bigger), above 1 faster and higher (lighter, smaller). 1 = as recorded.") },
                             { "fade_in_shape", p ("string", "Curve of the fade-in: equalPower (default, smooth for most sounds), linear, sCurve (gentle at both ends), slow (stays quiet, then rises), fast (rises quickly, then eases).", enumOf (fades)) },
                             { "fade_out_shape", p ("string", "Curve of the fade-out, same choices as fade_in_shape.", enumOf (fades)) },
                             { "name", p ("string", "Clip name.") } },
                           { "clip" }));
        t.push_back (tool ("crossfade", "Crossfades a clip with its neighbour on the same track: the clip it already overlaps, else the nearest clip whose edge is within 0.05 s of its own (the following clip first). The overlap is centred on the join and limited by the audio each clip has to spare; the first clip fades out while the second fades in. Use it to join two takes or two pieces of ambience without a click or a gap.",
                           { { "clip", p ("string", "Clip id. Either clip of the pair works.") },
                             { "length", p ("number", "Seconds of overlap. Defaults to the existing overlap, else 0.1. 0.01\xe2\x80\x93" "0.05 hides an edit, 0.5\xe2\x80\x93" "2 blends two beds.") },
                             { "shape", p ("string", "equalPower (default, for different sounds), linear (for two copies of the same sound), sCurve.", enumOf (Json::array ({ "equalPower", "linear", "sCurve" }))) } },
                           { "clip" }));
        t.push_back (tool ("delete_clip", "Removes a clip.", { { "clip", p ("string", "Clip id.") } }, { "clip" }));
        t.push_back (tool ("delete_track", "Removes a track and its clips.", { { "track", p ("string", "Track name or id.") } }, { "track" }));
        t.push_back (tool ("transport", "Controls playback in the app so the person at the computer can watch and listen.",
                           { { "action", p ("string", "What to do.", enumOf (Json::array ({ "play", "pause", "seek" }))) },
                             { "time", p ("number", "Seconds, for seek (optional for play).") } },
                           { "action" }));
        t.push_back (tool ("focus", "Selects something in the app so the person at the computer sees it in the inspector, and moves the playhead to it. Pass one of clip, track, scene or space.",
                           { { "clip", p ("string", "Clip id.") }, { "track", p ("string", "Track name or id.") },
                             { "scene", p ("string", "Scene name.") }, { "space", p ("string", "Space name.") } }));
        t.push_back (tool ("measure_takes", "Measures the audio of every take, since you cannot hear it: where the sound actually starts inside the file (onset), where its loudest moment is, its peak and average level in dBFS, and how steady it is. Use it to land hits on their frame (set the clip's offset to the onset so the sound starts when the clip does), to choose between takes, and to set gain_db so levels are balanced. Pass a track to limit the result.",
                           { { "track", p ("string", "Only this track (name or id).") } }));
        t.push_back (tool ("set_loop", "Marks a section of the timeline to loop during playback, or clears it. Useful to point the person at a moment you changed.",
                           { { "start", p ("number", "Seconds.") }, { "end", p ("number", "Seconds.") }, { "clear", p ("boolean", "Remove the loop region.") } }));
        t.push_back (tool ("set_monitor", "Switches live monitoring between plain stereo and the spatial (binaural / Atmos-style) render, and/or sets what the session is mixed for. The format decides which speakers the Room window shows and which export is offered first; every format can still be exported.",
                           { { "mode", p ("string", "stereo or spatial.", enumOf (Json::array ({ "stereo", "spatial" }))) },
                             { "format", p ("string", "Session mix format.", enumOf (formats)) } }));
        t.push_back (tool ("search_library", "Searches the person's own sound library (files on this computer, measured once). Look here FIRST for interface sounds (clicks, ticks, pops, notifications), abstract or designed sounds (whooshes, risers, hits, stingers) and anything that does not depend on the place in the picture: a sound that already exists costs nothing and is consistent across films. Place a result with add_audio_clip using its path. Generate only what the library does not have.",
                           { { "text", p ("string", "Words to match in the sound's name or folder, e.g. \"click\", \"whoosh\".") },
                             { "shape", p ("string", "How its loudness moves: click (very short), hit (loud then dies), rise (builds to the end), swell (builds then falls), steady (a bed), pulsing (repeats), mixed.", enumOf (shapes)) },
                             { "tone", p ("string", "Where its weight sits.", enumOf (tones)) },
                             { "min_seconds", p ("number", "Shortest length.") }, { "max_seconds", p ("number", "Longest length.") },
                             { "limit", p ("integer", "How many to return. Default 20, maximum 60.") } }));
        t.push_back (tool ("carve_for_voice", "Makes room for the voice inside the music on a music track (a side-chained EQ): at each moment only the frequencies the voice is using are lowered, and only while it speaks, so the music keeps its bass and its air. Better than lowering the whole track when the music should stay present under speech. Each clip gets a new take; the original stays as the take before it. Finds the voice on Voice-over tracks and in the film's own sound when that is turned up.",
                           { { "track", p ("string", "The music track's name or id.") }, { "max_cut_db", p ("number", "The most any frequency is lowered, 3\xe2\x80\xa6" "18 dB. Default 9.") } },
                           { "track" }));
        t.push_back (tool ("set_preset", "Gives a track a ready-made sound: a short chain of built-in effects, already set, that runs live and in every export. Use it when the picture says the sound comes through something or from somewhere: a voice on a phone, a radio in the room, music from next door, a scene underwater. Replaces any preset already on the track. Presets: " + presets + " Pass \"none\" to remove it.",
                           { { "track", p ("string", "Track name or id.") }, { "preset", p ("string", "The preset's name, or none.") } },
                           { "track", "preset" }));
        t.push_back (tool ("set_master", "Edits the master effects rack. Nothing is applied to the mix unless an effect is in the rack and on; a new session has an empty rack. Passing any setting of an effect adds that effect. compressor and limiter are linked across every channel (one gain from the loudest channel, applied to all, so the image never shifts and no channel clips) and run live and in every export except stems. surround_reverb gives side, rear and height speakers their own decorrelated copy of each space's reverb in surround exports. trims set surround and height levels in fold-downs. loudness is a meter only. Only the fields you pass change.",
                           { { "compressor", p ("boolean", "Add and switch on, or switch off.") },
                             { "threshold_db", p ("number", "-48\xe2\x80\xa6" "0.") }, { "ratio", p ("number", "1\xe2\x80\xa6" "12.") },
                             { "attack_ms", p ("number", "0.5\xe2\x80\xa6" "120.") }, { "release_ms", p ("number", "20\xe2\x80\xa6" "1200.") }, { "makeup_db", p ("number", "0\xe2\x80\xa6" "18.") },
                             { "limiter", p ("boolean", "Add and switch on, or switch off.") },
                             { "ceiling_dbtp", p ("number", "-6\xe2\x80\xa6" "0. True-peak ceiling.") }, { "limiter_release_ms", p ("number", "20\xe2\x80\xa6" "800.") },
                             { "surround_reverb", p ("boolean", "Add and switch on, or switch off.") },
                             { "surround_spread", p ("number", "0\xe2\x80\xa6" "1. How different the surround copies of the reverb are from the front's.") },
                             { "surround_trim_db", p ("number", "-12\xe2\x80\xa6" "6. Level of the surround speakers when the 7.1.4 mix is folded to fewer speakers.") },
                             { "height_trim_db", p ("number", "-12\xe2\x80\xa6" "6. Level of the height speakers in those folds.") },
                             { "loudness_meter", p ("boolean", "Show or hide the loudness meter in the rack.") },
                             { "remove", p ("array", "Effects to take out of the rack.", { { "items", { { "type", "string" }, { "enum", effects } } } }) } }));
        t.push_back (tool ("check_cuts", "Renders the mix once and looks for faults a viewer hears as mistakes: the background level jumping 8 dB or more across a cut, total silence for a third of a second or more, peaks over -1 dBFS, and sound still playing at the film's last frame. Returns each finding with its time. Changes nothing. Run it after a pass, and fix what it finds."));
        t.push_back (tool ("measure_mix", "Renders the whole session once and returns integrated loudness (LUFS, BS.1770-4) and true peak (dBTP) of the 7.1.4, the 5.1, the stereo fold-down and the laptop-and-phone stereo. Use it to check a mix against a delivery spec such as -14 LUFS, -1 dBTP. It renders the whole session, so it can take a minute or two."));
        t.push_back (tool ("export", "Renders the session to a file and returns its path. movie = the video with the stereo mix. stereo and binaural = WAV. stems = a folder with one WAV per track; groupStems = one WAV per group. bed714 = 12-channel 7.1.4 WAV. surround51 = 6-channel 5.1 WAV folded from the 7.1.4. stereoFold = the standard Lo/Ro stereo fold-down of that 5.1 (what a TV does with a surround mix). speakers = stereo for laptop and phone speakers, folded from the 7.1.4 with widened surrounds, a height cue and bass harmonics, -14 LUFS, -1 dBTP, checked in mono. mixdowns = a folder with the 7.1.4, 5.1, stereo fold-down, laptop-and-phone stereo, its mono sum and a text file with the loudness of each. adm = ADM BWF with a 7.1.2 bed and one object per spatial track, for Atmos workflows.",
                           { { "format", p ("string", "Output format.", enumOf (exports)) },
                             { "path", p ("string", "Absolute output path. Defaults to the session's Exports folder.") } },
                           { "format" }));
        return t;
    }();
    return list;
}

} // namespace mt
