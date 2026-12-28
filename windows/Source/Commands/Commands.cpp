#include "Commands.h"
#include "Services/DeepSeek.h"
#include "Session.h"
#include "Frames.h"
#include "Services/Secrets.h"
#include "DSP/AudioCache.h"
#include "DSP/Library.h"
#include "Engine/Exporter.h"
#include "Engine/Plugins.h"
#include "UI/Mixer/MixerActions.h"
#include "UI/Timeline/TimelineEdits.h"
#include "UI/Sheets/Versions.h"
#include <future>

namespace mt {

// MARK: - Helpers

namespace cmd {

void onUi (const std::function<void()>& f) {
    if (! post || std::this_thread::get_id() == uiThread) { f(); return; }
    std::promise<void> done;
    auto result = done.get_future();
    post ([&] {
        try { f(); done.set_value(); } catch (...) { done.set_exception (std::current_exception()); }
    });
    result.get();
}

std::optional<double> num (const Json& a, const char* k) {
    if (! a.is_object() || ! a.contains (k)) return {};
    auto& v = a[k];
    if (v.is_number()) return v.get<double>();
    if (v.is_boolean()) return v.get<bool>() ? 1.0 : 0.0;
    if (v.is_string()) {
        try { size_t used = 0; double d = std::stod (v.get<std::string>(), &used); if (used > 0) return d; } catch (...) {}
    }
    return {};
}

std::optional<std::string> str (const Json& a, const char* k) {
    if (! a.is_object() || ! a.contains (k) || ! a[k].is_string()) return {};
    return a[k].get<std::string>();
}

std::optional<bool> flag (const Json& a, const char* k) {
    if (! a.is_object() || ! a.contains (k)) return {};
    auto& v = a[k];
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number()) return v.get<double>() != 0;
    return {};
}

Json r (double v) {
    double x = std::round (v * 1000) / 1000;
    if (x == std::floor (x) && std::abs (x) < 1e15) return (int64_t) x;
    return x;
}

} // namespace cmd

using namespace cmd;

namespace {
Json number (double v) { return v == std::floor (v) && std::abs (v) < 1e15 ? Json ((int64_t) v) : Json (v); }
std::vector<double> numbers (const Json& a, const char* k) {
    std::vector<double> out;
    if (a.is_object() && a.contains (k) && a[k].is_array())
        for (auto& v : a[k]) if (v.is_number()) out.push_back (v.get<double>());
    return out;
}
Path expand (const std::string& path) {
    if (startsWith (path, "~")) {
        char* home = nullptr; size_t n = 0;
        std::string h;
        if (_dupenv_s (&home, &n, "USERPROFILE") == 0 && home) { h = home; free (home); }
        return pathFrom (h + path.substr (1));
    }
    return pathFrom (path);
}
Clip* findClip (Project& p, const Uuid& id) {
    auto l = p.locateClip (id);
    return l ? &p.tracks[(size_t) l->first].clips[(size_t) l->second] : nullptr;
}
std::string join (const std::vector<std::string>& v, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) out += (i ? sep : "") + v[i];
    return out;
}
std::string prefixChars (const std::string& s, size_t n) {
    size_t i = 0, count = 0;
    while (i < s.size() && count < n) { ++i; while (i < s.size() && ((unsigned char) s[i] & 0xC0) == 0x80) ++i; ++count; }
    return s.substr (0, i);
}
std::optional<FadeShape> fadeShape (const std::string& v) {
    for (auto s : { FadeShape::equalPower, FadeShape::linear, FadeShape::sCurve, FadeShape::slow, FadeShape::fast })
        if (toString (s) == v) return s;
    return {};
}
std::optional<TrackKind> trackKind (const std::string& v) {
    for (auto k : allTrackKinds()) if (toString (k) == v) return k;
    return {};
}
std::optional<SpaceMode> spaceMode (const std::string& v) {
    for (auto m : { SpaceMode::follow, SpaceMode::fixed, SpaceMode::dry }) if (toString (m) == v) return m;
    return {};
}
std::optional<ReverbKind> reverbKind (const std::string& v) {
    for (auto k : allReverbKinds()) if (toString (k) == v) return k;
    return {};
}
std::optional<EffectKind> effectKind (const std::string& v) {
    for (auto k : allEffectKinds()) if (toString (k) == v) return k;
    return {};
}
}

// The monitor stays as the user last picked it: the Mac's Player starts in Stereo and only setFormat or the user
// changes it, so opening a 7.1.4 session does not switch the listening to Spatial.
Commands::Commands (Store& s) : store (s) {}
Commands::~Commands() = default;

Path Commands::sessionsFolder() { return sessionsOverride.empty() ? documentsFolder() / "momolay" : sessionsOverride; }

int Commands::trackIndex (const Json& a) {
    auto key = str (a, "track");
    if (! key) throw CommandError ("track is required.");
    auto& p = store.project;
    if (int i = p.trackIndex (*key); i >= 0) return i;
    for (size_t i = 0; i < p.tracks.size(); ++i) if (equalsIgnoringCase (p.tracks[i].name, *key)) return (int) i;
    std::vector<std::string> names;
    for (auto& t : p.tracks) names.push_back (t.name);
    throw CommandError ("No track named \"" + *key + "\". Tracks: " + join (names, ", ") + ".");
}

Uuid Commands::spaceID (const std::string& name) {
    if (auto* s = store.project.spaceNamed (name)) return s->id;
    if (auto* t = SpaceTemplate::named (name)) return ops::addSpace (store, *t);
    std::vector<std::string> names;
    for (auto& t : SpaceTemplate::all()) names.push_back (t.name);
    throw CommandError ("No space named \"" + name + "\". Define it first with define_space, or use a template: " + join (names, ", ") + ".");
}

void Commands::waitWhileBusy() {
    // The listening and carving run on their own threads and land on the interface thread when done.
    if (! post) return;
    for (int i = 0; i < 6000; ++i) {
        bool busy = true;
        onUi ([&] { busy = ! store.busy.empty(); });
        if (! busy) return;
        std::this_thread::sleep_for (std::chrono::milliseconds (100));
    }
}

// MARK: - Dispatch

CommandResult Commands::call (const std::string& name, const Json& a) {
    // What waits on the network, a render or the picture runs here on the caller's thread; the rest on the interface thread.
    if (name == "check_keys") {
        Json out = { { "elevenlabs_saved", Secrets::has (Secrets::Key::elevenLabs) }, { "anthropic_saved", Secrets::has (Secrets::Key::anthropic) }, { "deepseek_saved", Secrets::has (Secrets::Key::deepseek) } };
        if (auto k = Secrets::get (Secrets::Key::elevenLabs)) {
            auto v = ElevenLabs::verify (*k);
            out["elevenlabs_ok"] = v.first;
            out["elevenlabs_message"] = v.second;
        }
        if (auto k = Secrets::get (Secrets::Key::anthropic)) if (auto pr = Secrets::problem (*k)) out["anthropic_problem"] = *pr;
        if (flag (a, "open_settings") == true) onUi ([&] { store.showSettings = true; store.changed(); });
        return { out };
    }
    if (name == "debug_agents") {
        // Not listed as a tool: which Claude conversations the open session has.
        Json out;
        onUi ([&] { out = { { "session", store.project.name }, { "agents", store.agentsReport ? store.agentsReport() : Json::array() } }; });
        return { out };
    }
    if (name == "debug_deepseek") {
        // Not listed as a tool: a sample conversation and a sample answer put through the DeepSeek conversion. Nothing is sent.
        Json history = Json::parse (R"([
            {"role":"user","content":[{"type":"text","text":"Attached picture: a.png"},{"type":"image","source":{"type":"base64","media_type":"image/png","data":"AAAA"}},{"type":"text","text":"Fit the sound."}]},
            {"role":"assistant","content":[{"type":"reasoning","text":"plan"},{"type":"text","text":"Reading."},{"type":"tool_use","id":"c1","name":"get_project","input":{"full":true}}]},
            {"role":"user","content":[{"type":"tool_result","tool_use_id":"c1","content":[{"type":"text","text":"{\"tracks\":2}"},{"type":"image","source":{"type":"base64","media_type":"image/jpeg","data":"BBBB"}}]}]}
        ])");
        Json sent = DeepSeek::converted (history, "SYSTEM");
        for (auto& m : sent) if (m.value ("role", "") == "system") m["content"] = m["content"].get<std::string>().substr (0, 40);
        Json answer = DeepSeek::shaped (Json::parse (R"({"choices":[{"finish_reason":"tool_calls","message":{"content":"","reasoning_content":"think",
            "tool_calls":[{"id":"x9","type":"function","function":{"name":"add_track","arguments":"{\"name\":\"Foley\"}"}}]}}]})"));
        Json fns = DeepSeek::convertedTools (Commands::tools());
        const Json first = fns.empty() ? Json::object() : fns[0]["function"];
        return { { { "sent", sent }, { "answer", answer }, { "tools", fns.size() }, { "first_tool", first.value ("name", "") },
                   { "first_tool_has_parameters", first.contains ("parameters") && first["parameters"].is_object() } } };
    }
    if (name == "import_video") return importVideo (a);
    if (name == "analyze_video") return analyze (a);
    if (name == "get_frames") return getFrames (a);
    if (name == "generate_sfx") {
        int ti = 0;
        Uuid track;
        onUi ([&] { ti = trackIndex (a); track = store.project.tracks[(size_t) ti].id; });
        auto prompt = str (a, "prompt");
        auto start = num (a, "start"), duration = num (a, "duration");
        if (! prompt || ! start || ! duration || *duration <= 0) throw CommandError ("prompt, start and duration are required.");
        const bool loop = flag (a, "loop").value_or (false);
        if (! Secrets::has (Secrets::Key::elevenLabs)) {
            // No key yet: keep the cue with its prompt and timing so it can be generated later in one go.
            Uuid id;
            onUi ([&] {
                id = ops::addCue (store, *prompt, track, std::max (0.0, *start), *duration, loop || *duration > 30, str (a, "name"),
                                  num (a, "fade_in").value_or (0.01), num (a, "fade_out").value_or (0.05), num (a, "gain_db").value_or (0));
            });
            return { { { "ok", true }, { "clip_id", id }, { "placeholder", true },
                       { "note", "No ElevenLabs API key is set in momolay, so this cue was placed without audio. It will be generated by generate_missing, or by the Generate button in the app, once the key is added in Settings." } } };
        }
        auto id = ops::generate (store, *prompt, track, std::max (0.0, *start), *duration, std::min (4, std::max (1, (int) num (a, "takes").value_or (3))),
                                 loop || *duration > 30, num (a, "prompt_influence").value_or (0.3), str (a, "name"),
                                 num (a, "fade_in").value_or (0.01), num (a, "fade_out").value_or (0.05), num (a, "gain_db").value_or (0));
        CommandResult out;
        onUi ([&] {
            auto* c = findClip (store.project, id);
            if (! c) throw CommandError ("The clip disappeared.");
            if (c->takes.empty()) throw CommandError (c->error ? *c->error : "ElevenLabs returned no audio.");
            out.json = { { "ok", true }, { "clip", clipJSON (*c) } };
        });
        return out;
    }
    if (name == "generate_missing") {
        if (! Secrets::has (Secrets::Key::elevenLabs)) {
            size_t n = 0;
            onUi ([&] { n = ops::missingCues (store.project).size(); });
            throw CommandError ("No ElevenLabs API key is set in momolay's Settings. " + std::to_string (n) + " cues are waiting.");
        }
        auto [done, failed] = ops::generateMissing (store, std::min (4, std::max (1, (int) num (a, "takes").value_or (2))));
        size_t still = 0;
        onUi ([&] { still = ops::missingCues (store.project).size(); });
        return { { { "ok", true }, { "generated", done }, { "failed", failed }, { "still_missing", still } } };
    }
    if (name == "compose_music") {
        if (! Secrets::has (Secrets::Key::elevenLabs)) throw CommandError ("No ElevenLabs API key is set in momolay's Settings, so music cannot be composed.");
        MusicOptions o;
        std::optional<std::vector<ops::MusicSection>> sections;
        std::optional<Uuid> track;
        onUi ([&] {
            o = store.project.music.value_or (MusicOptions {});
            if (auto v = str (a, "genre")) o.genre = *v;
            if (auto v = str (a, "mood")) o.mood = *v;
            if (auto v = str (a, "instruments")) o.instruments = *v;
            if (auto v = str (a, "avoid")) o.avoid = *v;
            if (auto v = num (a, "tempo_bpm")) o.tempo = std::min (220, std::max (40, (int) *v));
            o.vocals = flag (a, "vocals").value_or (false);
            if (auto v = str (a, "lyrics")) o.lyrics = *v;
            o.loopOnly = false;
            if (a.contains ("sections") && a["sections"].is_array() && ! a["sections"].empty()) {
                sections.emplace();
                for (auto& s : a["sections"]) {
                    auto st = num (s, "start"), en = num (s, "end");
                    if (! st || ! en || *en <= *st) continue;
                    ops::MusicSection m { *st, *en, str (s, "cue").value_or (""), {} };
                    if (s.contains ("styles") && s["styles"].is_array()) for (auto& x : s["styles"]) if (x.is_string()) m.styles.push_back (x.get<std::string>());
                    sections->push_back (m);
                }
            } else if (auto st = num (a, "start"), en = num (a, "end"); st && en && *en > *st) {
                auto sc = store.project.scenes;
                std::stable_sort (sc.begin(), sc.end(), [] (auto& x, auto& y) { return x.start < y.start; });
                sections.emplace();
                for (auto& x : sc) if (x.end > *st && x.start < *en) sections->push_back ({ std::max (*st, x.start), std::min (*en, x.end), x.name, {} });
            }
            if (str (a, "track")) track = store.project.tracks[(size_t) trackIndex (a)].id;
        });
        auto style = str (a, "style").value_or ("");
        if ((style + o.genre + o.mood + o.instruments).empty()) throw CommandError ("Give at least a genre, a mood or a style.");
        auto id = ops::composeMusic (store, style, sections, track, o);
        CommandResult out;
        onUi ([&] {
            auto l = store.project.locateClip (id);
            if (! l) throw CommandError ("The clip disappeared.");
            auto& t = store.project.tracks[(size_t) l->first];
            out.json = { { "ok", true }, { "clip", clipJSON (t.clips[(size_t) l->second]) }, { "track", t.name } };
        });
        return out;
    }
    if (name == "import_revised_video") {
        // Conform.swift: the two cuts matched shot by shot, a new session for the new cut with every sound moved.
        auto path = str (a, "path");
        if (! path || ! std::filesystem::exists (pathFrom (*path))) throw CommandError ("No video at that path.");
        auto why = Versions::importRevisionNow (store, pathFrom (*path), [] (const std::function<void()>& f) { onUi (f); });
        if (! why.empty()) throw CommandError (why);
        Json out { { "ok", true } };
        onUi ([&] {
            out["folder"] = utf8 (store.folder);
            Json todo = Json::array();
            if (auto& r = store.project.revision) {
                out["summary"] = r->summary;
                for (auto& x : r->ranges) todo.push_back ({ { "start", x.start }, { "end", x.end }, { "kind", x.kind } });
            }
            out["to_sound"] = todo;
        });
        return { out };
    }
    if (name == "place_steps") {
        Uuid track;
        std::optional<Uuid> source;
        onUi ([&] {
            track = store.project.tracks[(size_t) trackIndex (a)].id;
            if (auto key = str (a, "source_clip")) {
                if (! store.project.locateClip (*key)) throw CommandError ("No clip with the id given as source_clip.");
                source = *key;
            }
        });
        auto times = numbers (a, "times");
        if (times.empty()) throw CommandError ("times is required: the time of every footfall.");
        std::optional<std::pair<double, double>> replace;
        if (auto f = num (a, "replace_from"), t = num (a, "replace_to"); f && t && *t > *f) replace = std::make_pair (*f, *t);
        int n = ops::placeSteps (store, track, times, str (a, "prompt").value_or ("shoes on a hard floor"), source, num (a, "gain_db").value_or (0),
                                 clamp (num (a, "variation").value_or (0.5), 0.0, 1.0), replace);
        return { { { "ok", true }, { "steps_placed", n }, { "note", "Each step starts on its time. Check a few against the picture with get_frames." } } };
    }
    if (name == "original_sound") {
        if (str (a, "mode") == "stems") {
            auto names = ops::splitOriginalSound (store);
            return { { { "ok", true }, { "stems", names }, { "note", "The stems are in a muted group called Original sound. Cut the parts worth keeping out of them and move those to other tracks." } } };
        }
        auto id = ops::addOriginalSound (store);
        return { { { "ok", true }, { "track_id", id }, { "note", "The track is muted. Trim copies of the clip down to the moments worth keeping." } } };
    }
    if (name == "transcribe_voices") {
        auto lines = flag (a, "place") == true ? ops::transcribeToTrack (store) : ops::transcribe (store);
        Json list = Json::array();
        for (auto& l : lines) list.push_back ({ { "speaker", l.speaker }, { "text", l.text }, { "start", r (l.start) }, { "end", r (l.end) } });
        return { { { "lines", list }, { "note", lines.empty() ? "No speech was found." : "Times are where each line is spoken in the film. Look at those moments with get_frames to see who is speaking." } } };
    }
    if (name == "list_voices") {
        auto list = ElevenLabs::voices (str (a, "search"));
        if (flag (a, "library") == true) for (auto& v : ElevenLabs::sharedVoices (str (a, "search"), str (a, "accent"), str (a, "gender"))) list.push_back (v);
        if (auto acc = str (a, "accent"); acc && ! acc->empty()) {
            auto x = lower (*acc);
            std::erase_if (list, [&] (const Voice& v) { return ! v.owner && lower (v.accent).find (x) == std::string::npos; });
        }
        if (auto g = str (a, "gender"); g && ! g->empty()) {
            auto x = lower (*g);
            std::erase_if (list, [&] (const Voice& v) { return ! v.owner && lower (v.gender) != x; });
        }
        lastVoices = list;
        Json out = Json::array();
        for (size_t i = 0; i < list.size() && i < 60; ++i) {
            auto& v = list[i];
            out.push_back ({ { "id", v.id }, { "name", v.name }, { "accent", v.accent }, { "gender", v.gender }, { "age", v.age },
                             { "about", prefixChars (v.about, 160) }, { "in_account", ! v.owner.has_value() } });
        }
        return { { { "voices", out } } };
    }
    if (name == "speak_line") {
        auto text = str (a, "text"), key = str (a, "voice");
        auto start = num (a, "start");
        if (! text || text->empty() || ! key || ! start) throw CommandError ("text, voice and start are required.");
        auto matches = [&] (const Voice& v) { return v.id == *key || equalsIgnoringCase (v.name, *key); };
        auto known = lastVoices;
        if (std::none_of (known.begin(), known.end(), matches)) known = ElevenLabs::voices();
        const Voice* voice = nullptr;
        for (auto& v : known) if (v.id == *key) { voice = &v; break; }
        if (! voice) for (auto& v : known) if (equalsIgnoringCase (v.name, *key)) { voice = &v; break; }
        if (! voice) throw CommandError ("No voice \"" + *key + "\". Call list_voices and use an id from it.");
        Uuid track;
        onUi ([&] {
            if (str (a, "track")) track = store.project.tracks[(size_t) trackIndex (a)].id;
            else {
                for (auto& t : store.project.tracks) if (t.kind == TrackKind::dialogue) { track = t.id; break; }
                if (track.empty()) track = ops::addTrack (store, TrackKind::dialogue, "Voice-over");
            }
        });
        auto id = ops::speak (store, *text, *voice, track, *start, std::min (3, std::max (1, (int) num (a, "takes").value_or (2))), str (a, "name"),
                              num (a, "gain_db").value_or (0));
        CommandResult out;
        onUi ([&] {
            auto l = store.project.locateClip (id);
            if (! l) throw CommandError ("The clip disappeared.");
            auto& t = store.project.tracks[(size_t) l->first];
            out.json = { { "ok", true }, { "clip", clipJSON (t.clips[(size_t) l->second]) }, { "track", t.name } };
        });
        return out;
    }
    if (name == "measure_takes") {
        std::optional<Uuid> only;
        Project p;
        onUi ([&] { if (str (a, "track")) only = store.project.tracks[(size_t) trackIndex (a)].id; p = store.project; });
        Json rows = Json::array();
        for (auto& t : p.tracks) {
            if (only && t.id != *only) continue;
            auto clips = t.clips;
            std::stable_sort (clips.begin(), clips.end(), [] (auto& x, auto& y) { return x.start < y.start; });
            for (auto& c : clips)
                for (size_t i = 0; i < c.takes.size(); ++i) {
                    auto m = measure (isAbsolute (c.takes[i].file) ? pathFrom (c.takes[i].file) : store.folder / pathFrom (c.takes[i].file));
                    if (! m) continue;
                    Json row = { { "track", t.name }, { "clip", c.id }, { "name", c.name }, { "clip_start", r (c.start) }, { "take", i }, { "active", (int) i == c.activeTake } };
                    for (auto& [k, v] : *m) row[k] = number (std::round (v * 100) / 100);
                    rows.push_back (row);
                }
        }
        return { { { "takes", rows }, { "note", "onset and peak_at are seconds into the file. steady_db is the typical level of a 50 ms slice; when it is far below loudest_db the sound is a short hit with silence around it." } } };
    }
    if (name == "search_library") {
        Library lib;
        lib.load();
        if (lib.items.empty()) { lib.folders = { Library::home() }; lib.scan(); lib.save(); }
        auto shape = SoundItem::shapeFrom (str (a, "shape").value_or (""));
        auto tone = SoundItem::toneFrom (str (a, "tone").value_or (""));
        auto found = lib.find (str (a, "text").value_or (""), shape, tone, num (a, "min_seconds").value_or (0),
                               num (a, "max_seconds").value_or (std::numeric_limits<double>::infinity()));
        const size_t limit = (size_t) std::min (60, std::max (1, (int) num (a, "limit").value_or (20)));
        Json sounds = Json::array();
        for (size_t i = 0; i < found.size() && i < limit; ++i) {
            auto& x = found[i];
            Json d = { { "path", x.path }, { "name", x.name }, { "folder", x.folder }, { "seconds", r (x.duration) },
                       { "shape", SoundItem::toString (x.shape) }, { "tone", SoundItem::toString (x.tone) }, { "peak_db", r (x.peakDB) } };
            if (x.note) d["note"] = *x.note;
            sounds.push_back (d);
        }
        return { { { "library_size", lib.items.size() }, { "matches", found.size() }, { "sounds", sounds },
                   { "note", lib.items.empty() ? "The library is empty. The person can add sounds in the Library window." : "" } } };
    }
    if (name == "carve_for_voice") {
        int ti = 0;
        std::vector<size_t> before;
        Uuid id;
        onUi ([&] {
            ti = trackIndex (a);
            id = store.project.tracks[(size_t) ti].id;
            for (auto& c : store.project.tracks[(size_t) ti].clips) before.push_back (c.takes.size());
            if (! mixer::Hooks::carveForVoice) throw CommandError ("Making room for the voice is not available in this build.");
            mixer::Hooks::carveForVoice (store, id, clamp (num (a, "max_cut_db").value_or (9), 3.0, 18.0), std::nullopt);
        });
        waitWhileBusy();
        int changed = 0;
        onUi ([&] {
            int i = store.project.trackIndex (id);
            if (i < 0) return;
            auto& clips = store.project.tracks[(size_t) i].clips;
            for (size_t k = 0; k < std::min (before.size(), clips.size()); ++k) if (clips[k].takes.size() != before[k]) ++changed;
        });
        return { { { "ok", true }, { "clips_changed", changed } } };
    }
    if (name == "check_cuts") {
        auto found = ops::checkCuts (store);
        size_t scenes = 0;
        onUi ([&] { scenes = store.project.scenes.size(); });
        Json list = Json::array();
        for (auto& f : found) list.push_back ({ { "kind", CutFinding::name (f.kind) }, { "time", r (f.time) }, { "what", f.title }, { "detail", f.detail } });
        return { { { "cuts_checked", scenes }, { "findings", list } } };
    }
    if (name == "measure_mix") {
        Project p;
        Path folder;
        onUi ([&] { store.capturePluginStates(); p = store.project; folder = store.folder; });
        Json rows = Json::array();
        for (auto& m : Exporter::measure (p, resolverFor (folder)))
            rows.push_back ({ { "format", m.name }, { "lufs", m.lufs ? r (*m.lufs) : Json (nullptr) }, { "true_peak_dbtp", r (m.truePeak) } });
        return { { { "formats", rows }, { "target", "-14 LUFS integrated, -1 dBTP" } } };
    }
    if (name == "export") {
        auto f = exportFormatFrom (str (a, "format").value_or (""));
        if (! f) throw CommandError ("Unknown format.");
        Project p;
        Path folder, video, out;
        onUi ([&] {
            store.capturePluginStates();
            p = store.project;
            folder = store.folder;
            video = ops::videoURL (store);
            if (auto path = str (a, "path")) out = expand (*path);
            else out = ops::subfolder (store, "Exports") / pathFrom (isFolder (*f) ? p.name + " " + suffix (*f) : p.name + "." + suffix (*f) + "." + extension (*f));
            store.busy = "Exporting " + lower (title (*f));
            store.changed();
        });
        std::string summary;
        try { summary = Exporter::run (p, *f, out, video, resolverFor (folder)); }
        catch (...) { ops::setBusy (store, ""); throw; }
        ops::setBusy (store, "");
        return { { { "ok", true }, { "path", utf8 (out) }, { "summary", summary } } };
    }
    CommandResult out;
    onUi ([&] { out = quick (name, a); });
    return out;
}

// MARK: - On the interface thread

CommandResult Commands::quick (const std::string& name, const Json& a) {
    auto& p = store.project;
    if (name == "get_project") return { describe() };
    if (name == "new_session") {
        const auto n = safeFileName (str (a, "name").value_or ("Untitled"));   // short, and a name Windows takes
        store.save();
        auto dir = sessionsFolder();
        auto url = dir / pathFrom (n);
        for (int k = 2; std::filesystem::exists (url); ++k) url = dir / pathFrom (n + " " + std::to_string (k));
        store.newSession (url);
        store.project.name = utf8 (url.filename());
        store.save();
        return { { { "ok", true }, { "name", store.project.name }, { "folder", utf8 (store.folder) } } };
    }
    if (name == "list_space_templates") {
        Json list = Json::array();
        for (auto& t : SpaceTemplate::all()) list.push_back (spaceJSON (t.space));
        return { { { "templates", list } } };
    }
    if (name == "define_space") return defineSpace (a);
    if (name == "set_scenes") return setScenes (a);
    if (name == "add_track") {
        auto n = str (a, "name");
        auto kind = trackKind (str (a, "kind").value_or (""));
        if (! n || ! kind) throw CommandError ("name and a valid kind are required.");
        auto id = ops::addTrack (store, *kind, *n);
        Json rest = a;
        rest["track"] = id;
        rest.erase ("name");
        updateTrack (rest, false);
        return { { { "ok", true }, { "track_id", id } } };
    }
    if (name == "update_track") return updateTrack (a, false);
    if (name == "set_automation") {
        int ti = trackIndex (a);
        auto param = autoParamFrom (str (a, "param").value_or (""));
        if (! param) throw CommandError ("Unknown param.");
        auto rg = range (*param);
        std::vector<Keyframe> keys;
        if (a.contains ("keyframes") && a["keyframes"].is_array())
            for (auto& k : a["keyframes"]) {
                auto t = num (k, "time"), v = num (k, "value");
                if (! t || ! v) continue;
                Keyframe kf;
                kf.time = std::max (0.0, *t);
                kf.value = std::min (rg.hi, std::max (rg.lo, *v));
                auto curve = str (k, "curve");
                if (curve == "hold" || curve == "smooth") kf.curve = *curve;
                keys.push_back (kf);
            }
        size_t total = 0;
        const auto from = num (a, "from"), to = num (a, "to");
        store.mutate ([&] (Project& q) {
            auto list = keys;
            auto& t = q.tracks[(size_t) ti];
            if (from && to && *to > *from)
                for (auto& k : t.keys (*param)) if (k.time < *from || k.time > *to) list.push_back (k);
            std::stable_sort (list.begin(), list.end(), [] (auto& x, auto& y) { return x.time < y.time; });
            total = list.size();
            if (list.empty()) t.automation.erase (toString (*param)); else t.automation[toString (*param)] = list;
            if (! list.empty()) t.lane = *param;
        });
        return { { { "ok", true }, { "keyframes_written", keys.size() }, { "keyframes_in_lane", total } } };
    }
    if (name == "get_revision") {
        if (! p.revision) throw CommandError ("This session was not made from a revised cut.");
        return { revisionJSON() };
    }
    if (name == "set_group") {
        std::vector<Uuid> ids;
        if (a.contains ("tracks") && a["tracks"].is_array())
            for (auto& k : a["tracks"]) if (k.is_string()) ids.push_back (p.tracks[(size_t) trackIndex (Json { { "track", k } })].id);
        if (ids.empty()) throw CommandError ("tracks is required.");
        auto gid = mixer::setGroup (store, str (a, "group"), ids);
        if (gid)
            mixer::editGroup (store, *gid, [&] (TrackGroup& g) {
                if (auto v = num (a, "volume_db")) g.volume = std::min (12.0, std::max (-60.0, *v));
                if (auto v = flag (a, "mute")) g.mute = *v;
                if (auto v = flag (a, "solo")) g.solo = *v;
                if (auto v = flag (a, "collapsed")) g.collapsed = *v;
            });
        return { { { "ok", true }, { "groups", groupsJSON() } } };
    }
    if (name == "add_audio_clip") {
        int ti = trackIndex (a);
        auto file = str (a, "file");
        auto start = num (a, "start");
        if (! file || ! start) throw CommandError ("file and start are required.");
        auto url = expand (*file);
        if (! std::filesystem::exists (url)) throw CommandError ("No file at " + *file + ".");
        auto id = tl::importAudio (store, url, p.tracks[(size_t) ti].id, std::max (0.0, *start));
        if (! id) throw CommandError ("That file could not be read as audio.");
        if (auto n = str (a, "name")) store.live ([&] (Project& q) { if (auto* c = findClip (q, *id)) c->name = *n; });
        Json rest = a;
        rest["clip"] = *id;
        rest.erase ("track"); rest.erase ("start"); rest.erase ("name");
        return updateClip (rest);
    }
    if (name == "update_clip") return updateClip (a);
    if (name == "crossfade") {
        auto id = str (a, "clip");
        if (! id) id = str (a, "clip_id");
        if (! id || ! p.locateClip (*id)) throw CommandError ("No clip with that id.");
        std::optional<FadeShape> shape;
        if (auto v = str (a, "shape")) {
            shape = fadeShape (*v);
            if (! shape) throw CommandError ("Unknown shape " + *v + ". Use equalPower, linear or sCurve.");
        }
        auto l = p.locateClip (*id);
        if (! p.tracks[(size_t) l->first].crossfadePartner (*id))
            throw CommandError ("That clip has no neighbour on its track to crossfade with. Move the other clip so its edge is within 0.05 s of this one, then try again.");
        std::optional<double> length;
        if (auto v = num (a, "length")) length = std::max (0.005, *v);
        if (! ops::crossfade (store, *id, length, shape))
            throw CommandError ("Neither clip has spare audio to overlap. Trim one of them back (shorten the first clip's end or move the second clip's start later), then crossfade.");
        auto now = store.project.locateClip (*id);
        auto x = now ? store.project.tracks[(size_t) now->first].crossfade (*id) : std::nullopt;
        if (! x) throw CommandError ("The crossfade could not be made.");
        return { { { "ok", true }, { "start", r (x->start()) }, { "end", r (x->end()) }, { "length", r (x->length()) },
                   { "first", clipJSON (x->a) }, { "second", clipJSON (x->b) } } };
    }
    if (name == "delete_clip") {
        auto id = str (a, "clip");
        if (! id || ! p.locateClip (*id)) throw CommandError ("No clip with that id.");
        store.mutate ([&] (Project& q) { if (auto l = q.locateClip (*id)) q.tracks[(size_t) l->first].clips.erase (q.tracks[(size_t) l->first].clips.begin() + l->second); });
        return { { { "ok", true } } };
    }
    if (name == "delete_track") {
        int ti = trackIndex (a);
        store.mutate ([&] (Project& q) { q.tracks.erase (q.tracks.begin() + ti); });
        return { { { "ok", true } } };
    }
    if (name == "transport") {
        auto action = str (a, "action").value_or ("");
        auto& e = store.engine();
        if (action == "play") {
            if (auto t = num (a, "time")) store.seek (*t);
            if (! e.isPlaying()) store.togglePlay();
        } else if (action == "pause") {
            if (e.isPlaying()) store.togglePlay();
        } else if (action == "seek") store.seek (num (a, "time").value_or (0));
        else throw CommandError ("action must be play, pause or seek.");
        return { { { "ok", true }, { "time", r (store.playhead()) }, { "playing", e.isPlaying() } } };
    }
    if (name == "focus") {
        if (auto id = str (a, "clip"); id && p.locateClip (*id)) {
            auto l = p.locateClip (*id);
            tl::select (store, Selection::of (Selection::Kind::clip, *id));
            store.seek (p.tracks[(size_t) l->first].clips[(size_t) l->second].start);
        } else if (str (a, "track")) {
            tl::select (store, Selection::of (Selection::Kind::track, p.tracks[(size_t) trackIndex (a)].id));
        } else if (auto n = str (a, "scene"); n && std::any_of (p.scenes.begin(), p.scenes.end(), [&] (auto& s) { return equalsIgnoringCase (s.name, *n); })) {
            for (auto& s : p.scenes) if (equalsIgnoringCase (s.name, *n)) { tl::select (store, Selection::of (Selection::Kind::scene, s.id)); store.seek (s.start); break; }
        } else if (auto sp = str (a, "space"); sp && p.spaceNamed (*sp)) {
            tl::select (store, Selection::of (Selection::Kind::space, p.spaceNamed (*sp)->id));
        } else {
            throw CommandError ("Nothing matched. Pass a clip id, or a track, scene or space name.");
        }
        store.showClaude = false;
        store.changed();
        return { { { "ok", true } } };
    }
    if (name == "set_loop") {
        auto s = num (a, "start"), e = num (a, "end");
        if (flag (a, "clear") == true) ops::clearLoop (store);
        else if (s && e && *e > *s) ops::setLoop (store, *s, *e);
        else throw CommandError ("Pass start and end, or clear.");
        return { { { "ok", true } } };
    }
    if (name == "set_monitor") {
        auto f = str (a, "format"), mode = str (a, "mode");
        if (! f && ! mode) throw CommandError ("Pass mode, format or both.");
        if (f) {
            auto format = mixFormatFrom (*f);
            if (! format) throw CommandError ("format must be 7.1.4, 5.1, binaural or stereo.");
            ops::setFormat (store, *format);
        }
        if (mode) {
            if (*mode != "stereo" && *mode != "spatial") throw CommandError ("mode must be stereo or spatial.");
            store.setMonitor (*mode == "stereo" ? MonitorMode::stereo : MonitorMode::spatial);
        }
        return { { { "ok", true }, { "format", toString (store.project.format()) }, { "monitor", store.monitor == MonitorMode::stereo ? "stereo" : "spatial" } } };
    }
    if (name == "set_preset") {
        int ti = trackIndex (a);
        auto want = lower (str (a, "preset").value_or (""));
        auto id = p.tracks[(size_t) ti].id;
        auto put = [&] (const SoundPreset* preset) {
            store.mutate ([&] (Project& q) { int i = q.trackIndex (id); if (i >= 0) applyPreset (preset, q.tracks[(size_t) i]); });
        };
        if (want == "none" || want.empty()) { put (nullptr); return { { { "ok", true }, { "preset", "none" } } }; }
        const SoundPreset* preset = nullptr;
        for (auto& s : SoundPreset::all()) if (lower (s.name) == want) { preset = &s; break; }
        if (! preset) for (auto& s : SoundPreset::all()) if (lower (s.name).find (want) != std::string::npos) { preset = &s; break; }
        if (! preset) {
            std::vector<std::string> names;
            for (auto& s : SoundPreset::all()) names.push_back (s.name);
            throw CommandError ("No preset called " + want + ". Presets: " + join (names, ", "));
        }
        put (preset);
        Json chain = Json::array();
        for (auto& l : preset->chain) chain.push_back (l.name);
        return { { { "ok", true }, { "preset", preset->name }, { "effects", chain } } };
    }
    if (name == "set_master") {
        store.mutate ([&] (Project& q) {
            auto set = [&] (EffectKind kind, const std::string& key, const char* arg) {
                auto v = num (a, arg);
                if (! v) return;
                for (auto& spec : params (kind))
                    if (spec.key == key) { mixer::withEffect (q, kind, [&] (Effect& e) { e.values[key] = std::min (spec.range.hi, std::max (spec.range.lo, *v)); }); return; }
            };
            for (auto [kind, arg] : std::vector<std::pair<EffectKind, const char*>> { { EffectKind::compressor, "compressor" }, { EffectKind::limiter, "limiter" },
                                                                                      { EffectKind::surroundReverb, "surround_reverb" }, { EffectKind::loudness, "loudness_meter" } })
                if (auto v = flag (a, arg)) mixer::withEffect (q, kind, [&] (Effect& e) { e.on = *v; });
            set (EffectKind::compressor, "threshold", "threshold_db"); set (EffectKind::compressor, "ratio", "ratio"); set (EffectKind::compressor, "attack", "attack_ms");
            set (EffectKind::compressor, "release", "release_ms"); set (EffectKind::compressor, "makeup", "makeup_db");
            set (EffectKind::limiter, "ceiling", "ceiling_dbtp"); set (EffectKind::limiter, "release", "limiter_release_ms");
            set (EffectKind::surroundReverb, "spread", "surround_spread");
            set (EffectKind::trims, "surround", "surround_trim_db"); set (EffectKind::trims, "height", "height_trim_db");
            if (a.contains ("remove") && a["remove"].is_array())
                for (auto& n : a["remove"]) if (n.is_string()) if (auto k = effectKind (n.get<std::string>())) mixer::removeEffect (q, *k);
        });
        return { { { "ok", true }, { "master", masterJSON (store.project) } } };
    }
    throw CommandError ("Unknown tool " + name + ".");
}

CommandResult Commands::defineSpace (const Json& a) {
    auto name = str (a, "name");
    if (! name || name->empty()) throw CommandError ("name is required.");
    Space s;
    const Space* existing = store.project.spaceNamed (*name);
    const SpaceTemplate* tmpl = nullptr;
    if (auto t = str (a, "template")) tmpl = SpaceTemplate::named (*t);
    if (existing) s = *existing;
    else if (auto* t = tmpl ? tmpl : SpaceTemplate::named (*name)) { s = t->space; s.id = newId(); s.name = *name; }
    else { s.name = *name; s.hue = (double) (std::hash<std::string> {} (*name) % 100) / 100; }
    if (existing && tmpl) {
        auto id = s.id; auto hue = s.hue;
        s = tmpl->space; s.id = id; s.hue = hue; s.name = *name;
    }
    if (auto v = str (a, "reverb")) if (auto k = reverbKind (*v)) s.reverb = *k;
    if (auto v = num (a, "wet")) s.wet = clamp (*v, 0.0, 1.0);
    if (auto v = num (a, "size")) s.size = clamp (*v, 0.0, 1.0);
    if (auto v = num (a, "tone_hz")) s.tone = clamp (*v, 300.0, 20000.0);
    if (auto v = num (a, "echo")) s.echo = clamp (*v, 0.0, 1.0);
    if (auto v = num (a, "echo_time")) s.echoTime = clamp (*v, 0.05, 1.0);
    if (auto v = num (a, "echo_feedback")) s.echoFeedback = clamp (*v, 0.0, 0.9);
    if (auto v = num (a, "muffle_hz")) s.muffle = clamp (*v, 200.0, 20000.0);
    if (auto v = num (a, "dry_trim_db")) s.dryTrim = clamp (*v, -40.0, 6.0);
    if (auto v = str (a, "ambience_prompt")) s.ambiencePrompt = *v;
    if (str (a, "impulse_response") == "") s.ir.reset();
    const Space final = s;
    store.mutate ([&] (Project& q) {
        for (auto& x : q.spaces) if (x.id == final.id) { x = final; return; }
        q.spaces.push_back (final);
    });
    if (auto path = str (a, "impulse_response"); path && ! path->empty()) ops::importIR (store, expand (*path), final.id);
    return { { { "ok", true }, { "space", spaceJSON (final) } } };
}

CommandResult Commands::setScenes (const Json& a) {
    if (! a.contains ("scenes") || ! a["scenes"].is_array() || a["scenes"].empty()) throw CommandError ("scenes must be a non-empty list.");
    std::vector<SceneRegion> out;
    for (auto& s : a["scenes"]) {
        auto start = num (s, "start"), end = num (s, "end");
        if (! start || ! end || *end <= *start) throw CommandError ("Every scene needs start < end.");
        SceneRegion region;
        region.start = std::max (0.0, *start);
        region.end = std::min (store.project.duration, *end);
        region.name = str (s, "name").value_or ("Scene");
        if (auto sp = str (s, "space"); sp && ! sp->empty()) region.spaceID = spaceID (*sp);
        region.transition = clamp (num (s, "transition").value_or (0.12), 0.02, 8.0);
        region.note = str (s, "note").value_or ("");
        out.push_back (region);
    }
    std::stable_sort (out.begin(), out.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    // Close small gaps and overlaps so crossfades line up.
    for (size_t i = 1; i < out.size(); ++i) out[i - 1].end = out[i].start;
    store.mutate ([&] (Project& q) { q.scenes = out; });
    return { { { "ok", true }, { "scenes", out.size() } } };
}

CommandResult Commands::updateTrack (const Json& a, bool) {
    int ti = trackIndex (a);
    const Uuid id = store.project.tracks[(size_t) ti].id;
    std::optional<Uuid> fixed;
    if (auto n = str (a, "fixed_space")) fixed = spaceID (*n);
    store.mutate ([&] (Project& q) {
        int i = q.trackIndex (id);
        if (i < 0) return;
        auto& t = q.tracks[(size_t) i];
        if (auto v = str (a, "name")) t.name = *v;
        if (auto v = num (a, "volume_db")) t.volume = clamp (*v, -60.0, 12.0);
        if (auto v = num (a, "pan")) t.pan = clamp (*v, -1.0, 1.0);
        if (auto v = flag (a, "mute")) t.mute = *v;
        if (auto v = flag (a, "solo")) t.solo = *v;
        if (auto v = str (a, "space_mode")) if (auto m = spaceMode (*v)) t.spaceMode = *m;
        if (fixed) t.fixedSpace = *fixed;
        if (auto v = num (a, "space_amount")) t.send = clamp (*v, 0.0, 1.0);
        if (auto v = num (a, "low_cut_hz")) t.lowCut = clamp (*v, 20.0, 2000.0);
        if (auto v = num (a, "high_cut_hz")) t.highCut = clamp (*v, 200.0, 20000.0);
        if (auto v = num (a, "lfe_send")) t.setLfeSend (clamp (*v, 0.0, 1.0));
        if (auto v = flag (a, "spatial")) t.spatial = *v;
        if (a.contains ("position") && a["position"].is_object()) {
            auto& pos = a["position"];
            if (auto x = num (pos, "x")) t.position.x = clamp (*x, -1.0, 1.0);
            if (auto y = num (pos, "y")) t.position.y = clamp (*y, -1.0, 1.0);
            if (auto z = num (pos, "z")) t.position.z = clamp (*z, 0.0, 1.0);
        }
        if (auto v = num (a, "index")) ops::moveTrackTo (q, id, (int) std::lround (*v));
    });
    auto findTrack = [&] () -> const Track* { int i = store.project.trackIndex (id); return i < 0 ? nullptr : &store.project.tracks[(size_t) i]; };
    if (auto on = flag (a, "duck_under_voice")) {
        auto* t = findTrack();
        if (! t || t->kind != TrackKind::music) throw CommandError ("duck_under_voice is for music tracks.");
        mixer::setDucking (store, id, *on, num (a, "duck_depth_db"));
    } else if (auto d = num (a, "duck_depth_db")) {
        if (auto* t = findTrack(); t && t->duck) mixer::setDucking (store, id, true, *d);
    }
    // Ducking listens on its own thread and writes the Volume lane when it is done (the result below is from before).
    int now = store.project.trackIndex (id);
    if (now < 0) throw CommandError ("That track no longer exists.");
    return { { { "ok", true }, { "index", now }, { "track", trackJSON (store.project.tracks[(size_t) now]) } } };
}

CommandResult Commands::updateClip (const Json& a) {
    auto id = str (a, "clip");
    if (! id || ! store.project.locateClip (*id)) throw CommandError ("No clip with that id.");
    std::optional<int> destination;
    if (str (a, "track")) destination = trackIndex (a);
    store.mutate ([&] (Project& q) {
        auto l = q.locateClip (*id);
        if (! l) return;
        if (destination && *destination != l->first) {
            auto& from = q.tracks[(size_t) l->first].clips;
            Clip c = from[(size_t) l->second];
            from.erase (from.begin() + l->second);
            q.tracks[(size_t) *destination].clips.push_back (c);
            l = std::make_pair (*destination, (int) q.tracks[(size_t) *destination].clips.size() - 1);
        }
        auto& c = q.tracks[(size_t) l->first].clips[(size_t) l->second];
        if (auto v = num (a, "start")) c.start = std::max (0.0, *v);
        if (auto v = num (a, "duration"); v && *v > 0.02) c.duration = *v;
        if (auto v = num (a, "offset")) c.offset = std::max (0.0, *v);
        if (auto v = num (a, "gain_db")) c.gain = clamp (*v, -60.0, 24.0);
        if (auto v = num (a, "fade_in")) c.fadeIn = std::max (0.0, *v);
        if (auto v = num (a, "fade_out")) c.fadeOut = std::max (0.0, *v);
        if (auto v = str (a, "fade_in_shape")) if (auto s = fadeShape (*v)) { if (*s == FadeShape::equalPower) c.fadeInShape.reset(); else c.fadeInShape = *s; }
        if (auto v = str (a, "fade_out_shape")) if (auto s = fadeShape (*v)) { if (*s == FadeShape::equalPower) c.fadeOutShape.reset(); else c.fadeOutShape = *s; }
        if (auto v = flag (a, "loop")) c.loop = *v;
        if (auto v = num (a, "speed")) { if (std::abs (*v - 1) < 0.01) c.rate.reset(); else c.rate = clamp (*v, 0.5, 2.0); }
        if (auto v = num (a, "active_take"); v && *v >= 0 && (size_t) *v < c.takes.size()) c.activeTake = (int) *v;
        if (auto v = str (a, "name")) c.name = *v;
    });
    auto* c = findClip (store.project, *id);
    if (! c) throw CommandError ("The clip disappeared.");
    return { { { "ok", true }, { "clip", clipJSON (*c) } } };
}

// MARK: - The picture

CommandResult Commands::importVideo (const Json& a) {
    auto path = str (a, "path");
    if (! path) throw CommandError ("path is required.");
    auto url = expand (*path);
    if (! std::filesystem::exists (url)) throw CommandError ("No file at " + *path + ".");
    Path dest;
    onUi ([&] { dest = ops::subfolder (store, "Video") / url.filename(); store.busy = "Reading video"; store.changed(); });
    struct Clear { Store& s; ~Clear() { ops::setBusy (s, ""); } } clear { store };
    std::error_code ec;
    if (! std::filesystem::equivalent (url, dest, ec)) {
        std::filesystem::remove (dest, ec);
        std::filesystem::copy_file (url, dest, ec);
        if (ec) throw CommandError ("Could not copy " + utf8 (url.filename()) + ".");
    }
    auto info = frames::info (dest);
    info.path = "Video/" + utf8 (dest.filename());
    ops::setBusy (store, "Finding shots");
    auto cuts = frames::detectCuts (dest);
    CommandResult out;
    onUi ([&] {
        store.mutate ([&] (Project& q) {
            Json raw = q.video ? q.video->raw : Json();
            q.video = info;
            q.video->raw = raw;
            q.duration = info.duration;
            q.fps = info.fps;
            if (startsWith (q.name, "Untitled")) q.name = utf8 (url.stem());
            if (q.scenes.empty()) q.scenes = frames::scenes (cuts, info.duration);
        });
        store.seek (0);
        Json shots = Json::array();
        for (auto& s : store.project.scenes) shots.push_back ({ { "start", r (s.start) }, { "end", r (s.end) }, { "name", s.name } });
        out.json = { { "ok", true }, { "duration", number (store.project.duration) }, { "fps", number (store.project.fps) }, { "shots", shots } };
    });
    return out;
}

CommandResult Commands::getFrames (const Json& a) {
    Path video, folder;
    onUi ([&] { video = ops::videoURL (store); folder = store.folder; });
    if (video.empty()) throw CommandError ("There is no video in the session yet.");
    auto times = numbers (a, "times");
    if (times.size() > 12) times.resize (12);
    auto box = numbers (a, "region");
    CommandResult out;
    Json list = Json::array();
    if (box.size() == 4 && box[2] > 0 && box[3] > 0) {
        auto got = frames::writeRegion (video, folder, times, std::min (0.95, std::max (0.0, box[0])), std::min (0.95, std::max (0.0, box[1])),
                                        std::min (1.0, box[2]), std::min (1.0, box[3]));
        Json region = Json::array();
        for (double v : box) region.push_back (number (v));
        for (auto& f : got) {
            list.push_back ({ { "time", r (f.time) }, { "path", f.path } });
            out.images.push_back ({ fmt ("Enlarged part of the frame at %.2f s", f.time), f.path });
        }
        out.json = { { "frames", list }, { "region", region } };
        return out;
    }
    for (auto& f : frames::writeFrames (video, folder, times)) {
        list.push_back ({ { "time", r (f.time) }, { "path", f.path } });
        out.images.push_back ({ fmt ("Frame at %.2f s", f.time), f.path });
    }
    out.json = { { "frames", list } };
    return out;
}

CommandResult Commands::analyze (const Json& a) {
    Path url, folder;
    std::optional<VideoRef> video;
    onUi ([&] { url = ops::videoURL (store); video = store.project.video; folder = store.folder; });
    if (url.empty() || ! video) throw CommandError ("There is no video in the session yet. Use import_video first.");
    auto shots = frames::scenes (frames::detectCuts (url), video->duration);
    Json shotList = Json::array();
    for (size_t i = 0; i < shots.size(); ++i) shotList.push_back ({ { "shot", i + 1 }, { "start", r (shots[i].start) }, { "end", r (shots[i].end) } });
    // The first look at a film: every shot as a strip of moments, so what moves inside each shot is visible.
    if (! num (a, "start") && ! num (a, "end") && ! num (a, "interval") && shots.size() <= 60) {
        std::vector<std::pair<double, double>> spans;
        for (auto& s : shots) spans.push_back ({ s.start, s.end });
        auto strips = frames::writeStrips (url, folder, spans);
        if (! strips.empty()) {
            CommandResult out;
            Json list = Json::array();
            for (auto& s : strips) {
                Json times = Json::array();
                std::string labels;
                for (double t : s.times) { times.push_back (r (t)); labels += (labels.empty() ? "" : ", ") + fmt ("%.2f", t); }
                list.push_back ({ { "shot", s.shot }, { "times", times }, { "path", s.path } });
                out.images.push_back ({ fmt ("Shot %d, %.2f to %.2f s. Moments at ", s.shot, shots[(size_t) s.shot - 1].start, shots[(size_t) s.shot - 1].end) + labels + " s", s.path });
            }
            out.json = { { "duration", r (video->duration) }, { "fps", number (video->fps) }, { "width", video->width }, { "height", video->height },
                         { "shots", shotList }, { "strips", list },
                         { "note", "Each picture is one shot: several moments of it side by side, left to right then the next row, each with its time on it. Compare the cells to see what moves. Small actions on controls (a foot on a gear lever or pedal, a hand on a throttle, clutch or brake lever, a thumb on a switch) are easy to miss and each needs its own sound: where a shot is a close-up of a body part on a control, look again with get_frames and a region, or analyze_video with start and end, before deciding nothing happens. Cuts are detected from picture changes; dissolves are not cuts." } };
            return out;
        }
    }
    const int maxFrames = std::min (40, std::max (4, (int) num (a, "max_frames").value_or (24)));
    double interval = num (a, "interval").value_or (1.0);
    const double from = num (a, "start").value_or (0), to = num (a, "end").value_or (video->duration);
    if ((num (a, "start") || num (a, "end")) && ! num (a, "interval")) interval = std::max (0.1, (to - from) / maxFrames);
    std::vector<double> times;
    // Widen the interval until the frame count fits.
    for (int k = 0; k < 16; ++k) {
        times.clear();
        for (auto& s : shots)
            for (double t = s.start + std::min (0.12, (s.end - s.start) / 4); t < s.end - 0.05; t += interval)
                if (t >= from && t <= to) times.push_back (t);
        if ((int) times.size() <= maxFrames) break;
        interval *= 1.35;
    }
    if ((int) times.size() > maxFrames) times.resize ((size_t) maxFrames);
    auto got = frames::writeFrames (url, folder, times, 640);
    auto shotOf = [&] (double t) {
        for (size_t i = 0; i < shots.size(); ++i) if (t >= shots[i].start && t < shots[i].end) return (int) i + 1;
        return 1;
    };
    CommandResult out;
    Json list = Json::array();
    for (auto& f : got) {
        list.push_back ({ { "time", r (f.time) }, { "shot", shotOf (f.time) }, { "path", f.path } });
        out.images.push_back ({ fmt ("Shot %d, %.2f s", shotOf (f.time), f.time), f.path });
    }
    out.json = { { "duration", r (video->duration) }, { "fps", number (video->fps) }, { "width", video->width }, { "height", video->height },
                 { "shots", shotList }, { "frames", list },
                 { "note", "Cuts are detected from picture changes; dissolves and moves between rooms inside one shot are not cuts. Use get_frames for a closer look." } };
    return out;
}

// MARK: - Measuring

std::optional<std::map<std::string, double>> Commands::measure (const Path& url) {
    auto buf = AudioCache::shared().buffer (url);
    if (! buf || buf->frames() <= 0) return {};
    const size_t n = (size_t) buf->frames();
    auto& l = buf->l;
    auto& rt = buf->r;
    float peak = 0;
    size_t peakAt = 0;
    double sum = 0;
    for (size_t i = 0; i < n; ++i) {
        float v = std::abs (l[i] + rt[i]) * 0.5f;
        if (v > peak) { peak = v; peakAt = i; }
        sum += (double) v * v;
    }
    if (peak <= 0) return std::map<std::string, double> { { "duration", (double) n / 48000 }, { "onset", 0 }, { "peak_at", 0 }, { "peak_db", -90 },
                                                          { "average_db", -90 }, { "loudest_db", -90 }, { "steady_db", -90 } };
    const float threshold = std::max (peak * 0.12f, 0.002f);
    size_t onset = 0;
    for (size_t i = 0; i < n; ++i) if (std::abs (l[i] + rt[i]) * 0.5f > threshold) { onset = i; break; }
    constexpr size_t block = 2400;
    std::vector<double> blocks;
    for (size_t i = 0; i + block <= n; i += block) {
        double s = 0;
        for (size_t j = i; j < i + block; ++j) { double v = (double) (l[j] + rt[j]) * 0.5; s += v * v; }
        blocks.push_back (std::sqrt (s / block));
    }
    std::sort (blocks.begin(), blocks.end());
    const double rms = std::sqrt (sum / (double) n);
    return std::map<std::string, double> { { "duration", (double) n / 48000 }, { "onset", (double) onset / 48000 }, { "peak_at", (double) peakAt / 48000 },
                                           { "peak_db", linearToDb ((double) peak) }, { "average_db", linearToDb (rms) },
                                           { "loudest_db", linearToDb (blocks.empty() ? rms : blocks.back()) },
                                           { "steady_db", linearToDb (blocks.empty() ? rms : blocks[blocks.size() / 2]) } };
}

// MARK: - Describing state

Json Commands::groupsJSON() {
    Json out = Json::array();
    if (! store.project.groups) return out;
    for (auto& g : *store.project.groups) {
        Json names = Json::array();
        for (auto& t : store.project.tracks) if (t.groupID == g.id) names.push_back (t.name);
        out.push_back ({ { "name", g.name }, { "volume_db", r (g.volume) }, { "mute", g.mute }, { "solo", g.solo }, { "collapsed", g.collapsed }, { "tracks", names } });
    }
    return out;
}

Json Commands::revisionJSON() {
    auto& rev = store.project.revision;
    if (! rev) return Json::object();
    Json ranges = Json::array();
    for (auto& x : rev->ranges) ranges.push_back ({ { "start", r (x.start) }, { "end", r (x.end) }, { "kind", x.kind } });
    return { { "made_from", rev->from }, { "summary", rev->summary }, { "needs_sound", ranges },
             { "note", "Only the needs_sound stretches lack sound. Look at them with analyze_video (start, end), give new scenes a space, and add cues there. Leave the rest as it is." } };
}

Json Commands::spaceJSON (const Space& s) {
    return { { "name", s.name }, { "reverb", toString (s.reverb) }, { "wet", r (s.wet) }, { "tone_hz", r (s.tone) }, { "echo", r (s.echo) },
             { "echo_time", r (s.echoTime) }, { "echo_feedback", r (s.echoFeedback) }, { "muffle_hz", r (s.muffle) }, { "dry_trim_db", r (s.dryTrim) },
             { "ambience_prompt", s.ambiencePrompt }, { "size", s.size ? r (*s.size) : Json (nullptr) } };
}

Json Commands::clipJSON (const Clip& c) {
    Json takes = Json::array();
    for (size_t i = 0; i < c.takes.size(); ++i) takes.push_back ({ { "index", i }, { "file", utf8 (store.urlFor (c.takes[i])) }, { "duration", r (c.takes[i].duration) } });
    Json d = { { "id", c.id }, { "name", c.name }, { "start", r (c.start) }, { "duration", r (c.duration) }, { "offset", r (c.offset) },
               { "gain_db", r (c.gain) }, { "fade_in", r (c.fadeIn) }, { "fade_out", r (c.fadeOut) },
               { "fade_in_shape", toString (c.inShape()) }, { "fade_out_shape", toString (c.outShape()) }, { "loop", c.loop }, { "prompt", c.prompt },
               { "active_take", c.activeTake }, { "speed", r (c.speed()) }, { "takes", takes } };
    if (c.error) d["error"] = *c.error;
    if (c.voiceName) d["voice"] = *c.voiceName;
    return d;
}

Json Commands::trackJSON (const Track& t) {
    auto clips = t.clips;
    std::stable_sort (clips.begin(), clips.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    Json list = Json::array();
    for (auto& c : clips) list.push_back (clipJSON (c));
    Json d = { { "id", t.id }, { "name", t.name }, { "kind", toString (t.kind) }, { "volume_db", r (t.volume) }, { "pan", r (t.pan) },
               { "mute", t.mute }, { "solo", t.solo }, { "space_mode", toString (t.spaceMode) }, { "space_amount", r (t.send) },
               { "low_cut_hz", r (t.lowCut) }, { "high_cut_hz", r (t.highCut) }, { "lfe_send", r (t.lfeSend()) }, { "spatial", t.spatial },
               { "position", { { "x", r (t.position.x) }, { "y", r (t.position.y) }, { "z", r (t.position.z) } } },
               { "clips", list } };
    if (auto* s = store.project.space (t.fixedSpace)) d["fixed_space"] = s->name;
    if (auto* g = store.project.group (t.groupID)) d["group"] = g->name;
    Json autom = Json::object();
    for (auto& [k, keys] : t.automation) {
        if (keys.empty()) continue;
        Json l = Json::array();
        for (auto& x : keys) l.push_back ({ { "time", r (x.time) }, { "value", r (x.value) } });
        autom[k] = l;
    }
    if (! autom.empty()) d["automation"] = autom;
    return d;
}

Json Commands::masterJSON (const Project& p) {
    Json out = Json::array();
    for (auto& e : p.effects()) {
        Json values = Json::object();
        for (auto& spec : params (e.kind)) values[spec.key] = r (e.value (spec.key));
        out.push_back ({ { "effect", toString (e.kind) }, { "on", e.on }, { "values", values } });
    }
    return out;
}

Json Commands::describe() {
    auto& p = store.project;
    Json spaces = Json::array();
    for (auto& s : p.spaces) spaces.push_back (spaceJSON (s));
    auto sorted = p.scenes;
    std::stable_sort (sorted.begin(), sorted.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    Json scenes = Json::array();
    for (auto& s : sorted) {
        auto* sp = p.space (s.spaceID);
        Json o = { { "start", r (s.start) }, { "end", r (s.end) }, { "name", s.name }, { "space", sp ? sp->name : "" },
                   { "transition", r (s.transition) }, { "note", s.note } };
        if (s.status) o["revised"] = *s.status;
        scenes.push_back (o);
    }
    Json tracks = Json::array();
    for (auto& t : p.tracks) tracks.push_back (trackJSON (t));
    Json loop = Json::object();
    if (auto l = p.loopRange()) loop = { { "start", r (l->lo) }, { "end", r (l->hi) } };
    Json d = { { "name", p.name }, { "folder", utf8 (store.folder) }, { "duration", r (p.duration) }, { "fps", number (p.fps) },
               { "storyboard", p.storyboard }, { "storyboard_files", p.storyboardFiles }, { "spaces", spaces }, { "scenes", scenes }, { "tracks", tracks },
               { "monitor", store.monitor == MonitorMode::stereo ? "stereo" : "spatial" }, { "mix_format", toString (p.format()) }, { "master", masterJSON (p) },
               { "loop", loop }, { "playhead", r (store.playhead()) },
               { "elevenlabs_key_set", Secrets::has (Secrets::Key::elevenLabs) }, { "cues_without_sound", ops::missingCues (p).size() } };
    if (p.groups) d["groups"] = groupsJSON();
    if (p.revision) d["revision"] = revisionJSON();
    if (p.video) {
        auto url = ops::videoURL (store);
        d["video"] = { { "path", utf8 (url) }, { "duration", r (p.video->duration) }, { "fps", number (p.video->fps) }, { "width", p.video->width }, { "height", p.video->height } };
    }
    return d;
}

} // namespace mt
