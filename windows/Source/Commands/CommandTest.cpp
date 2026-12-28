// momolay --commandtest <session folder> <testdata folder>: the offline checks of the command layer. Every command
// runs against a copy of the test session (tools/make_testsession_timeline.py) with the Mac's semantics; the control
// server and momolay-mcp answer over loopback and stdio; the requests to ElevenLabs and Anthropic are built and
// inspected but never sent (net::intercept answers them), so no credits are spent and no key is needed.
// Prints PASS / FAIL lines and ALL PASSED.
#include "CommandTest.h"
#include "Agent.h"
#include "ControlServer.h"
#include "Session.h"
#include "Frames.h"
#include "Services/Secrets.h"
#include "Services/DeepSeek.h"
#include "Services/Subtitles.h"
#include "Engine/Exporter.h"
#include "VoiceAgent.h"
#include "Services/Dictation.h"
#include "SubtitleTest.h"
#include "Services/Update.h"
#include "Services/Http.h"
#include "Base/Settings.h"
#include "DSP/Stretch.h"
#include "Media/Media.h"
#include <cstdio>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <dpapi.h>
#include <aclapi.h>
#endif

namespace mt::CommandTest {

namespace {
int failures = 0, passes = 0;
void check (const std::string& name, bool ok, const std::string& detail = {}) {
    std::printf ("%s  %s%s%s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.empty() ? "" : " - ", detail.c_str());
    std::fflush (stdout);
    (ok ? passes : failures)++;
}
const char* fakeKey = "offline-test-key-not-a-real-one-000";

Json call (Commands& c, const std::string& name, Json args, std::string* error = nullptr) {
    if (error) error->clear();
    try { return c.call (name, args).json; }
    catch (const std::exception& e) { if (error) *error = e.what(); return nullptr; }
}

std::string multipartField (const std::string& body, const std::string& name) {
    auto at = body.find ("name=\"" + name + "\"\r\n\r\n");
    if (at == std::string::npos) return {};
    at += name.size() + 11;
    return body.substr (at, body.find ("\r\n", at) - at);
}

#ifdef _WIN32
/// Runs momolay-mcp with these lines on its stdin and returns what it printed.
std::string runBridge (const Path& exe, const std::string& input) {
    SECURITY_ATTRIBUTES sa { sizeof (sa), nullptr, TRUE };
    HANDLE inR, inW, outR, outW;
    CreatePipe (&inR, &inW, &sa, 0);
    CreatePipe (&outR, &outW, &sa, 0);
    SetHandleInformation (inW, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation (outR, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si { sizeof (si) };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inR;
    si.hStdOutput = outW;
    si.hStdError = outW;
    PROCESS_INFORMATION pi {};
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    if (! CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return {};
    CloseHandle (inR);
    CloseHandle (outW);
    DWORD wrote = 0;
    WriteFile (inW, input.data(), (DWORD) input.size(), &wrote, nullptr);
    CloseHandle (inW);
    std::string out;
    char buf[65536];
    DWORD got = 0;
    while (ReadFile (outR, buf, sizeof (buf), &got, nullptr) && got > 0) out.append (buf, got);
    WaitForSingleObject (pi.hProcess, 60000);
    CloseHandle (pi.hThread);
    CloseHandle (pi.hProcess);
    CloseHandle (outR);
    return out;
}
#endif
}

int run (const std::string& sessionArg, const std::string& testdataArg) {
    const Path source = pathFrom (sessionArg), testdata = pathFrom (testdataArg);
    std::error_code ec;
    const Path work = std::filesystem::temp_directory_path() / pathFrom ("momolay-commandtest-" + newId().substr (0, 8));
    std::filesystem::create_directories (work, ec);
    // The control server's file goes in the work folder, not %APPDATA% where the running app keeps its own.
#ifdef _WIN32
    _wputenv_s (L"MOMOLAY_CONTROL_FILE", (work / L"control.json").c_str());
#endif
    const Path session = work / "Timeline test";
    std::filesystem::copy (source, session, std::filesystem::copy_options::recursive, ec);
    if (ec || ! std::filesystem::exists (session / "project.json")) { std::printf ("FAIL  no test session at %s\n", sessionArg.c_str()); return 1; }
    Commands::sessionsOverride = work / "Sessions";

    // Nothing goes to the network: every request is answered here.
    std::vector<net::Request> sent;
    std::function<net::Response (const net::Request&)> answer;
    net::intercept = [&] (const net::Request& r) {
        sent.push_back (r);
        if (answer) return answer (r);
        return net::Response { 500, "{}", "" };
    };
    Secrets::useOverride = true;
    Secrets::overrideKeys.clear();

    Store store;
    if (! store.open (session)) { std::printf ("FAIL  the test session did not open\n"); return 1; }
    Commands c (store);

    // 1. Tools
    {
        auto& tools = Commands::tools();
        bool shaped = tools.is_array() && tools.size() == 39;
        std::set<std::string> names;
        for (auto& t : tools) {
            names.insert (t.value ("name", ""));
            auto& s = t["input_schema"];
            if (s.value ("type", "") != "object" || ! s["properties"].is_object() || ! s["required"].is_array()) shaped = false;
            for (auto& r : s["required"]) if (! s["properties"].contains (r.get<std::string>())) shaped = false;
        }
        check ("tools: 39 tools, each a JSON Schema object whose required fields are its properties", shaped && names.size() == 39, std::to_string (tools.size()) + " tools");
        Json t7 = tools[7]; auto& sc = t7["input_schema"]["properties"]["scenes"]["items"]["required"];
        check ("tools: nested lists stay lists", t7.value ("name", "") == "set_scenes" && sc.is_array() && sc.size() == 3);
    }

    // 2. Reading the session
    auto project = call (c, "get_project", Json::object());
    check ("get_project describes the session", project.is_object() && project["tracks"].size() == 4 && project["scenes"].size() == 4
               && project["fps"].is_number_integer() && project["elevenlabs_key_set"] == false && project["video"].is_object()
               && project["groups"].is_array() && project["tracks"][0]["automation"]["volume"].size() == 6,
           project.is_object() ? std::to_string (project["tracks"].size()) + " tracks, " + std::to_string (project["scenes"].size()) + " scenes" : "no answer");
    std::string err;
    auto templates = call (c, "list_space_templates", Json::object());
    check ("list_space_templates", templates.is_object() && templates["templates"].size() == SpaceTemplate::all().size());

    // 3. Spaces and scenes
    auto space = call (c, "define_space", { { "name", "Tunnel" }, { "template", "Cave" }, { "wet", 3 }, { "echo_time", 0.01 } });
    check ("define_space starts from a template and clamps", space.is_object() && space["space"]["wet"] == 1 && space["space"]["echo_time"] == 0.05
               && store.project.spaceNamed ("Tunnel") != nullptr);
    auto again = call (c, "define_space", { { "name", "Tunnel" }, { "muffle_hz", 800 } });
    int tunnels = 0;
    for (auto& s : store.project.spaces) if (s.name == "Tunnel") ++tunnels;
    check ("define_space updates the space it named", again.is_object() && again["space"]["muffle_hz"] == 800 && again["space"]["wet"] == 1 && tunnels == 1);
    auto scenes = call (c, "set_scenes", { { "scenes", Json::array ({ { { "start", 10 }, { "end", 30 }, { "name", "Two" }, { "space", "Living Room" } },
                                                                     { { "start", 0 }, { "end", 9 }, { "name", "One" }, { "space", "Tunnel" }, { "transition", 50 } } }) } });
    check ("set_scenes sorts, closes gaps, makes template spaces", scenes.is_object() && store.project.scenes.size() == 2
               && store.project.scenes[0].name == "One" && store.project.scenes[0].end == 10 && store.project.scenes[0].transition == 8
               && store.project.spaceNamed ("Living Room") != nullptr);
    call (c, "set_scenes", { { "scenes", Json::array ({ { { "start", 5 }, { "end", 1 }, { "name", "Bad" } } }) } }, &err);
    check ("set_scenes refuses start after end", err == "Every scene needs start < end.");

    // 4. Tracks
    auto added = call (c, "add_track", { { "name", "Extras" }, { "kind", "fx" }, { "spatial", false }, { "position", { { "x", 4 }, { "z", -1 } } } });
    const auto extras = added.is_object() ? added.value ("track_id", "") : std::string();
    int xi = store.project.trackIndex (extras);
    check ("add_track makes the track and applies the rest", xi >= 0 && store.project.tracks[(size_t) xi].name == "Extras"
               && ! store.project.tracks[(size_t) xi].spatial && store.project.tracks[(size_t) xi].position.x == 1 && store.project.tracks[(size_t) xi].position.z == 0);
    auto moved = call (c, "update_track", { { "track", "extras" }, { "volume_db", 99 }, { "mute", true }, { "index", 0 }, { "lfe_send", 0.5 } });
    check ("update_track finds by name, clamps and moves", moved.is_object() && moved["index"] == 0 && store.project.tracks[0].name == "Extras"
               && store.project.tracks[0].volume == 12 && store.project.tracks[0].mute && moved["track"]["lfe_send"] == 0.5);
    call (c, "update_track", { { "track", "Nobody" } }, &err);
    check ("update_track names the tracks when it cannot find one", startsWith (err, "No track named \"Nobody\". Tracks: Extras, "));
    call (c, "update_track", { { "track", "Extras" }, { "duck_under_voice", true } }, &err);
    check ("duck_under_voice is for music tracks", err == "duck_under_voice is for music tracks.");

    // 5. Automation
    auto ambience = std::string ("Ambience A");
    auto autom = call (c, "set_automation", { { "track", ambience }, { "param", "volume" }, { "from", 8 }, { "to", 20 },
                                              { "keyframes", Json::array ({ { { "time", 10 }, { "value", -99 }, { "curve", "hold" } }, { { "time", 12 }, { "value", 3 }, { "curve", "zigzag" } } }) } });
    const Track* amb = nullptr;
    for (auto& t : store.project.tracks) if (t.name == ambience) amb = &t;
    check ("set_automation replaces only inside from and to", autom.is_object() && autom["keyframes_written"] == 2 && autom["keyframes_in_lane"] == 5
               && amb && amb->keys (AutoParam::volume).size() == 5 && amb->keys (AutoParam::volume)[2].curve == std::optional<std::string> ("hold")
               && ! amb->keys (AutoParam::volume)[3].curve);

    // 6. Sound without a key: cues wait
    const size_t waiting = ops::missingCues (store.project).size();   // the test session has one cue with a prompt and no sound
    auto cue = call (c, "generate_sfx", { { "track", "Foley" }, { "prompt", "single leather shoe footstep on a wooden floor" }, { "start", 2 }, { "duration", 40 } });
    check ("generate_sfx with no key places a cue", cue.is_object() && cue["placeholder"] == true && sent.empty()
               && store.project.locateClip (cue.value ("clip_id", "")) && call (c, "get_project", Json::object())["cues_without_sound"] == waiting + 1);
    call (c, "generate_missing", Json::object(), &err);
    check ("generate_missing with no key says how many wait", err == "No ElevenLabs API key is set in momolay's Settings. " + std::to_string (waiting + 1) + " cues are waiting.", err);

    // 7. Clips
    auto clip = call (c, "add_audio_clip", { { "track", "Foley" }, { "file", utf8 (testdata / "click.wav") }, { "start", 2 }, { "name", "Click" },
                                             { "gain_db", -3 }, { "speed", 1.004 }, { "fade_in_shape", "slow" } });
    const auto clickId = clip.is_object() ? clip["clip"].value ("id", "") : std::string();
    check ("add_audio_clip copies, places and adjusts", clip.is_object() && clip["clip"]["name"] == "Click" && clip["clip"]["gain_db"] == -3
               && clip["clip"]["speed"] == 1 && clip["clip"]["fade_in_shape"] == "slow" && clip["clip"]["takes"].size() == 1
               && std::filesystem::exists (pathFrom (clip["clip"]["takes"][0].value ("file", ""))));
    auto upd = call (c, "update_clip", { { "clip", clickId }, { "track", "score" }, { "start", -4 }, { "speed", 3 }, { "active_take", 7 }, { "fade_out_shape", "equalPower" } });
    int musicIndex = -1;
    for (size_t i = 0; i < store.project.tracks.size(); ++i) if (store.project.tracks[i].kind == TrackKind::music) musicIndex = (int) i;
    auto loc = store.project.locateClip (clickId);
    check ("update_clip moves tracks and clamps", upd.is_object() && loc && loc->first == musicIndex && upd["clip"]["start"] == 0 && upd["clip"]["speed"] == 2
               && upd["clip"]["active_take"] == 0);
    Uuid whoosh;
    for (auto& t : store.project.tracks) for (auto& cl : t.clips) if (cl.name == "Whoosh A") whoosh = cl.id;
    auto xf = call (c, "crossfade", { { "clip", whoosh }, { "length", 0.4 }, { "shape", "linear" } }, &err);
    check ("crossfade overlaps by the length asked", xf.is_object() && std::abs (xf.value ("length", 0.0) - 0.4) < 0.002 && xf["second"]["fade_in_shape"] == "linear",
           xf.is_object() ? xf.dump() .substr (0, 80) : err);
    call (c, "crossfade", { { "clip", clickId } }, &err);
    check ("crossfade says when there is no neighbour", startsWith (err, "That clip has no neighbour on its track"));

    // 8. Groups, presets, master
    auto grp = call (c, "set_group", { { "tracks", Json::array ({ "Foley", "Extras" }) }, { "group", "Sounds" }, { "volume_db", -80 }, { "collapsed", true } });
    bool grouped = false;
    if (grp.is_object()) for (auto& g : grp["groups"]) if (g["name"] == "Sounds" && g["volume_db"] == -60 && g["collapsed"] == true && g["tracks"].size() == 2) grouped = true;
    check ("set_group makes a group by name and edits it", grouped);
    auto preset = call (c, "set_preset", { { "track", "Extras" }, { "preset", SoundPreset::all().front().name } });
    check ("set_preset puts a chain on the track", preset.is_object() && preset["effects"].size() == SoundPreset::all().front().chain.size()
               && store.project.tracks[0].plugins && ! store.project.tracks[0].plugins->empty());
    call (c, "set_preset", { { "track", "Extras" }, { "preset", "kazoo" } }, &err);
    check ("set_preset lists the presets when the name is wrong", startsWith (err, "No preset called kazoo. Presets: "));
    auto master = call (c, "set_master", { { "compressor", true }, { "threshold_db", -100 }, { "ceiling_dbtp", -0.5 } });
    bool comp = false, lim = false;
    if (master.is_object())
        for (auto& e : master["master"]) {
            if (e["effect"] == "compressor" && e["on"] == true && e["values"]["threshold"] == -48) comp = true;
            if (e["effect"] == "limiter" && e["values"]["ceiling"] == -0.5) lim = true;
        }
    check ("set_master adds effects and clamps their settings", comp && lim);
    master = call (c, "set_master", { { "remove", Json::array ({ "limiter" }) } });
    check ("set_master removes", master.is_object() && master["master"].size() == 1);

    // 9. Measuring, transport, loop, monitor, focus
    auto takes = call (c, "measure_takes", { { "track", "Score" } });
    bool measured = false;
    if (takes.is_object()) for (auto& row : takes["takes"]) if (row["clip"] == clickId && row.contains ("onset") && row["peak_db"].get<double>() > -40) measured = true;
    check ("measure_takes measures every take", measured);
    auto tr = call (c, "transport", { { "action", "seek" }, { "time", 5 } });
    check ("transport seeks", tr.is_object() && std::abs (tr.value ("time", 0.0) - 5) < 0.05 && tr["playing"] == false);
    call (c, "set_loop", { { "start", 2 }, { "end", 4 } });
    check ("set_loop marks a loop", store.project.loopRange() && store.project.loopRange()->lo == 2 && store.loop);
    call (c, "set_loop", { { "clear", true } });
    check ("set_loop clears", ! store.project.loopRange() && ! store.loop);
    auto mon = call (c, "set_monitor", { { "format", "stereo" } });
    check ("set_monitor sets the format and listens in stereo", mon.is_object() && mon["format"] == "stereo" && mon["monitor"] == "stereo");
    call (c, "set_monitor", { { "format", "9.1" } }, &err);
    check ("set_monitor refuses an unknown format", err == "format must be 7.1.4, 5.1, binaural or stereo.");
    store.showClaude = true;
    call (c, "focus", { { "scene", "one" } });
    check ("focus selects a scene and puts the assistant away", store.selection.kind == Selection::Kind::scene && ! store.showClaude
               && std::abs (store.playhead()) < 0.05);

    // 10. Undo: every change Claude made is a step
    const size_t before = store.project.tracks.size();
    call (c, "delete_track", { { "track", "Extras" } });
    const bool gone = store.project.tracks.size() == before - 1;
    store.undo();
    check ("delete_track, and Ctrl+Z brings it back", gone && store.project.tracks.size() == before && store.project.tracks[0].name == "Extras");
    call (c, "delete_clip", { { "clip", clickId } });
    check ("delete_clip", ! store.project.locateClip (clickId));

    // 11. The picture
    auto fr = call (c, "get_frames", { { "times", Json::array ({ 1, 2.5 }) } }, &err);
    bool jpeg = false;
    if (fr.is_object() && fr["frames"].size() == 2) {
        auto b = net::fileBytes (pathFrom (fr["frames"][0].value ("path", "")));
        jpeg = b && b->size() > 500 && (unsigned char) (*b)[0] == 0xFF && (unsigned char) (*b)[1] == 0xD8;
    }
    check ("get_frames writes JPEG stills", jpeg, fr.is_object() ? fr["frames"].dump().substr (0, 90) : err);
    auto zoom = call (c, "get_frames", { { "times", Json::array ({ 1 }) }, { "region", Json::array ({ 0.25, 0.25, 0.5, 0.5 }) } }, &err);
    check ("get_frames enlarges a region", zoom.is_object() && zoom["frames"].size() == 1 && zoom["region"].size() == 4
               && endsWith (zoom["frames"][0].value ("path", ""), "zoom_0001.00s.jpg"), zoom.is_object() ? "" : err);
    auto look = call (c, "analyze_video", Json::object(), &err);
    check ("analyze_video shows a strip per shot", look.is_object() && look.contains ("strips") && look["strips"].size() == look["shots"].size()
               && look["strips"][0]["times"].size() >= 2, look.is_object() ? std::to_string (look["shots"].size()) + " shots" : err);
    auto stretch = call (c, "analyze_video", { { "start", 2 }, { "end", 4 }, { "max_frames", 8 } });
    check ("analyze_video with start and end gives frames", stretch.is_object() && stretch["frames"].size() >= 4 && stretch["frames"].size() <= 8);
    {
        frames::Image im { 40, 20, std::vector<uint8_t> (40 * 20 * 3, 0) };
        frames::label (im, "1.25 s", 0, 0, 7);
        int lit = 0;
        for (size_t i = 0; i < im.rgb.size(); i += 3) if (im.rgb[i] == 255) ++lit;
        check ("strip labels are drawn", lit > 30);
        std::vector<std::pair<double, double>> d;
        for (int i = 0; i < 60; ++i) d.push_back ({ i / 25.0, i == 30 ? 0.4 : 0.01 });
        auto cuts = frames::cuts (d);
        check ("cut detection finds a hard cut", cuts.size() == 1 && std::abs (cuts[0] - 1.2) < 1e-9);
    }

    // 12. A new session and a video
    auto fresh = call (c, "new_session", { { "name", "Fresh/Cut" } });
    check ("new_session makes an empty session beside the others", fresh.is_object() && fresh["name"] == "Fresh-Cut"
               && std::filesystem::exists (pathFrom (fresh.value ("folder", "")) / "project.json"));
    auto imported = call (c, "import_video", { { "path", utf8 (testdata / "cuts_a.mp4") } }, &err);
    check ("import_video copies the film and finds its shots", imported.is_object() && imported["shots"].size() >= 2 && store.project.video
               && std::filesystem::exists (store.folder / "Video" / "cuts_a.mp4"),
           imported.is_object() ? std::to_string (imported["shots"].size()) + " shots, " + imported["duration"].dump() + " s" : err);
    auto revised = call (c, "import_revised_video", { { "path", utf8 (testdata / "cuts_b.mp4") } }, &err);
    check ("import_revised_video conforms into a new session", revised.is_object() && revised["to_sound"].is_array()
               && std::filesystem::exists (pathFrom (revised.value ("folder", "")) / "project.json") && store.project.previousVersion.has_value(),
           revised.is_object() ? revised.value ("summary", std::string()) : err);

    // 13. Rendering: check, measure, export (back on the test session)
    store.open (session);
    auto cutsFound = call (c, "check_cuts", Json::object(), &err);
    check ("check_cuts renders and reports", cutsFound.is_object() && cutsFound["findings"].is_array() && cutsFound["cuts_checked"] == store.project.scenes.size(),
           cutsFound.is_object() ? std::to_string (cutsFound["findings"].size()) + " findings" : err);
    auto exported = call (c, "export", { { "format", "stereo" }, { "path", utf8 (work / "out.wav") } }, &err);
    check ("export writes the file", exported.is_object() && std::filesystem::file_size (work / "out.wav", ec) > 100000, exported.is_object() ? exported.value ("summary", "") : err);

    // 14. Requests to ElevenLabs, built and captured, never sent
    Secrets::overrideKeys = { { "elevenlabs", fakeKey }, { "anthropic", fakeKey } };
    {
        auto r = ElevenLabs::soundEffectRequest (fakeKey, "rain on a tin roof", 47.33, 1.6, true);
        auto b = Json::parse (r.body);
        check ("sound-effect request", r.method == "POST" && r.url == "https://api.elevenlabs.io/v1/sound-generation?output_format=mp3_44100_128"
                   && r.header ("xi-api-key") == fakeKey && b["duration_seconds"] == 30 && b["prompt_influence"] == 1 && b["loop"] == true
                   && b["model_id"] == "eleven_text_to_sound_v3");
        auto v = ElevenLabs::voicesRequest (fakeKey, std::string ("old man & co"), std::nullopt);
        check ("voices request encodes the search", v.url == "https://api.elevenlabs.io/v2/voices?page_size=100&search=old%20man%20%26%20co" && v.method == "GET");
        VoiceSettings vs;
        vs.model = "eleven_v3"; vs.speed = 1.1;
        auto sp = Json::parse (ElevenLabs::speechRequest (fakeKey, "Hello.", "VOICE1", &vs).body);
        check ("speech request", sp["model_id"] == "eleven_v3" && sp["voice_settings"]["speed"] == 1.1 && sp["voice_settings"]["similarity_boost"] == 0.75);
        auto st = ElevenLabs::transcribeRequest (fakeKey, "scribe_v2", "RIFFxxxx", "film.wav", "audio/wav", "B0UND");
        check ("transcription request is multipart", st.header ("Content-Type") == "multipart/form-data; boundary=B0UND" && multipartField (st.body, "diarize") == "true"
                   && multipartField (st.body, "model_id") == "scribe_v2" && st.body.find ("filename=\"film.wav\"\r\nContent-Type: audio/wav\r\n\r\nRIFFxxxx\r\n--B0UND--\r\n") != std::string::npos);
        auto dub = Dubbing::startRequest (fakeKey, "RIFF", "dub-source.wav", "hi", "Film hi", "B");
        check ("dubbing request", dub.url == "https://api.elevenlabs.io/v1/dubbing" && multipartField (dub.body, "target_lang") == "hi"
                   && multipartField (dub.body, "drop_background_audio") == "true" && dub.body.find ("audio/wav") != std::string::npos);
        auto lines = ElevenLabs::lines (Json::parse (R"({"words":[{"type":"word","text":"Hello","start":0.1,"end":0.4,"speaker_id":"a"},
            {"type":"spacing","text":" ","start":0.4,"end":0.5},{"type":"word","text":"there","start":0.5,"end":0.8,"speaker_id":"a"},
            {"type":"word","text":"Hi","start":2.0,"end":2.2,"speaker_id":"b"},{"type":"word","text":"again","start":3.5,"end":3.9,"speaker_id":"b"}]})"));
        check ("transcription becomes lines by speaker and pause", lines.size() == 3 && lines[0].text == "Hello there" && lines[0].speaker == "Speaker 1"
                   && lines[1].speaker == "Speaker 2" && lines[2].start == 3.5);
        MusicOptions o;
        o.genre = "cinematic, orchestral"; o.mood = "tense"; o.tempo = 90;
        std::vector<ops::MusicSection> sec = { { 0, 1.5, "Open", { "sparse" } }, { 1.5, 20, "Storm [builds]", { "full orchestra hit" } }, { 20, 30, "After", {} } };
        auto plan = ops::musicPlan (store.project, "", sec, o, 0);
        check ("music plan folds short sections and labels them", plan.chunks.size() == 2 && plan.chunks[0]["duration_ms"] == 20000
                   && plan.chunks[0]["text"] == "[Instrumental]" && plan.chunks[0]["positive_styles"][0] == "cinematic"
                   && plan.chunks[1]["positive_styles"].back() == "instrumental" && plan.chunks[1]["negative_styles"].size() == 5
                   && plan.prompt == "cinematic, orchestral, tense, 90 BPM", plan.chunks.dump().substr (0, 120));
        check ("steps prompt", ops::stepsPrompt ("boots on snow") == "footsteps walking at a slow steady pace, boots on snow, single person, close, dry, clear separate steps, no other sound"
                   && ops::stepsPrompt ("a walk on gravel") == "a walk on gravel");
    }

    // 15. Generating with a key: the whole path, with the answer made here
    {
        auto bytes = net::fileBytes (testdata / "click.wav");
        answer = [&] (const net::Request& r) {
            if (startsWith (r.url, "https://api.elevenlabs.io/v1/sound-generation")) return net::Response { 200, *bytes, "" };
            return net::Response { 500, "{}", "" };
        };
        ElevenLabs::setting = [] (const std::string& key, const std::string& fallback) { return key == "elevenFormat" ? std::string ("wav_44100") : fallback; };
        sent.clear();
        auto made = call (c, "generate_sfx", { { "track", "FX" }, { "prompt", "metal door slam" }, { "start", 1 }, { "duration", 1 }, { "takes", 2 } }, &err);
        check ("generate_sfx with a key asks for each take and places them", made.is_object() && made["clip"]["takes"].size() == 2 && sent.size() == 2
                   && Json::parse (sent[0].body)["duration_seconds"] == 1, made.is_object() ? "" : err);
        sent.clear();
        auto filled = call (c, "generate_missing", { { "takes", 1 } }, &err);
        check ("generate_missing fills every waiting cue", filled.is_object() && filled["still_missing"] == 0, filled.is_object() ? filled.dump() : err);
        answer = [] (const net::Request&) { return net::Response { 401, R"({"detail":{"message":"Invalid API key"}})", "" }; };
        made = call (c, "generate_sfx", { { "track", "FX" }, { "prompt", "thud" }, { "start", 1 }, { "duration", 1 }, { "takes", 1 } }, &err);
        check ("a refused key comes back as the clip's error", ! made.is_object() && err == "ElevenLabs: Invalid API key", err);
        ElevenLabs::setting = nullptr;
    }

    // 15b. The inspector's recompose, Split into Stems and Fill Ambience, with canned answers
    {
        Project p;
        p.duration = 20;
        Space a, b;
        a.name = "Hall"; b.name = "Street";
        p.spaces = { a, b };
        auto scene = [] (double s, double e, const Uuid& sp) { SceneRegion r; r.start = s; r.end = e; r.spaceID = sp; r.transition = 0.2; return r; };
        p.scenes = { scene (15, 20, a.id), scene (0, 5, a.id), scene (5, 10, a.id), scene (10, 15, b.id) };
        auto rs = ops::ambienceRanges (p, a.id);
        auto same = [] (double x, double y) { return std::abs (x - y) < 1e-9; };
        check ("ambience ranges join neighbouring scenes and overlap by the transitions", rs.size() == 2 && same (rs[0].start, 0) && same (rs[0].end, 10.1)
                   && same (rs[0].fadeIn, 0.3) && same (rs[0].fadeOut, 0.2) && same (rs[1].start, 14.9) && same (rs[1].end, 20) && same (rs[1].fadeOut, 0.5));

        // The workers' store changes are taken one at a time, as the interface thread would take them.
        std::mutex uiLock;
        cmd::uiThread = std::this_thread::get_id();
        cmd::post = [&] (std::function<void()> f) { std::lock_guard g (uiLock); f(); };
        auto bytes = net::fileBytes (testdata / "click.wav");
        std::string zipBytes;
#ifdef _WIN32
        {
            auto stage = work / "stemzip";
            std::filesystem::create_directories (stage, ec);
            std::filesystem::copy_file (testdata / "click.wav", stage / "vocals.wav", ec);
            std::filesystem::copy_file (testdata / "click.wav", stage / "drums.wav", ec);
            std::wstring cmdLine = L"tar.exe -a -cf stems.zip vocals.wav drums.wav";
            STARTUPINFOW si { sizeof (si) };
            PROCESS_INFORMATION pi {};
            if (CreateProcessW (nullptr, cmdLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, stage.c_str(), &si, &pi)) {
                WaitForSingleObject (pi.hProcess, 30000);
                CloseHandle (pi.hThread);
                CloseHandle (pi.hProcess);
            }
            zipBytes = net::fileBytes (stage / "stems.zip").value_or ("");
        }
#endif
        answer = [&] (const net::Request& r) {
            if (startsWith (r.url, "https://api.elevenlabs.io/v1/sound-generation") || startsWith (r.url, "https://api.elevenlabs.io/v1/music?"))
                return net::Response { 200, *bytes, "" };
            if (startsWith (r.url, "https://api.elevenlabs.io/v1/music/stem-separation")) return net::Response { 200, zipBytes, "" };
            return net::Response { 500, "{}", "" };
        };
        ElevenLabs::setting = [] (const std::string& key, const std::string& fallback) { return key == "elevenFormat" ? std::string ("wav_44100") : fallback; };

        // Fill Ambience: one looping bed per run of the space's scenes, on the ambience track.
        const Uuid spaceID = store.project.spaces.front().id;
        const std::string spaceName = store.project.spaces.front().name;
        store.mutate ([&] (Project& q) {
            q.spaces.front().ambiencePrompt = "distant traffic hum";
            for (size_t i = 0; i < q.scenes.size(); ++i) q.scenes[i].spaceID = i % 2 == 0 ? std::optional<Uuid> (spaceID) : std::nullopt;
        });
        const auto expected = ops::ambienceRanges (store.project, spaceID).size();
        sent.clear();
        int beds = ops::fillAmbience (store, spaceID);
        int found = 0;
        bool shaped = true;
        for (auto& t : store.project.tracks)
            if (t.kind == TrackKind::ambience)
                for (auto& c : t.clips)
                    if (c.prompt == "distant traffic hum") { ++found; if (! c.loop || c.gain != -6 || c.takes.size() != 2 || c.name != spaceName) shaped = false; }
        bool looped = ! sent.empty();
        for (auto& r : sent) if (Json::parse (r.body).value ("loop", false) != true) looped = false;
        check ("fill ambience lays a looping bed per run of scenes", beds == (int) expected && expected > 0 && found == beds && shaped && looped
                   && sent.size() == expected * 2, std::to_string (beds) + " beds, " + std::to_string (found) + " clips, " + std::to_string (sent.size()) + " requests");

        // Recompose: another take of a music clip, from its own description, made the one that plays.
        int mi = -1;
        for (size_t i = 0; i < store.project.tracks.size(); ++i) if (store.project.tracks[i].kind == TrackKind::music) mi = (int) i;
        Clip score;
        score.name = "Score"; score.start = 2; score.duration = 8; score.prompt = "warm strings";
        Take first; first.file = "Audio/none.wav"; first.duration = 8;
        score.takes = { first };
        if (mi >= 0) store.mutate ([&] (Project& q) { q.tracks[(size_t) mi].clips.push_back (score); });
        sent.clear();
        std::string recomposeError;
        try { ops::recompose (store, score.id, 6.0); } catch (const std::exception& e) { recomposeError = e.what(); }
        const Clip* back = nullptr;
        if (auto l = store.project.locateClip (score.id)) back = &store.project.tracks[(size_t) l->first].clips[(size_t) l->second];
        Json chunks = sent.size() == 1 ? Json::parse (sent[0].body)["composition_plan"]["chunks"] : Json();
        check ("recompose adds a take from the clip's description and plays it", recomposeError.empty() && back && back->takes.size() == 2 && back->activeTake == 1
                   && back->pending == 0 && std::abs (back->start - 2) < 1e-9 && chunks.is_array() && ! chunks.empty()
                   && chunks[0]["positive_styles"][0] == "warm strings",
               ! recomposeError.empty() ? recomposeError : chunks.is_array() ? chunks.dump().substr (0, 120) : std::string ("no request"));

        // Split into Stems: each stem on its own track in a group, the clip muted.
        std::optional<Uuid> source;
        for (auto& t : store.project.tracks) for (auto& c : t.clips) if (! source && c.take() && c.prompt == "distant traffic hum") source = c.id;
        const auto tracksBefore = store.project.tracks.size();
        std::vector<std::string> names;
        std::string why;
        if (source) { try { names = ops::splitClipIntoStems (store, *source); } catch (const std::exception& e) { why = e.what(); } }
        bool muted = false, grouped = false;
        if (source) if (auto l = store.project.locateClip (*source)) muted = store.project.tracks[(size_t) l->first].clips[(size_t) l->second].muted.value_or (false);
        if (store.project.tracks.size() == tracksBefore + 2) {
            auto& t1 = store.project.tracks[tracksBefore];
            auto& t2 = store.project.tracks[tracksBefore + 1];
            grouped = t1.groupID && t1.groupID == t2.groupID && t1.name.find ("Drums") != std::string::npos && t2.kind == TrackKind::dialogue
                      && t2.clips.size() == 1 && t2.clips[0].takes.size() == 1 && std::filesystem::exists (store.urlFor (t2.clips[0].takes[0]));
        }
        check ("split into stems lays each stem on a track in a group and mutes the clip", zipBytes.size() > 100 && names.size() == 2 && muted && grouped,
               why.empty() ? std::to_string (names.size()) + " stems" : why);

        cmd::post = nullptr;
        ElevenLabs::setting = nullptr;
        answer = nullptr;
    }

    // 15c. The voice helper: setting it up on the account, its events and tool calls (no socket, no microphone)
    {
        Settings prefs (work / "voice-prefs.json");
        prefs.set ("voiceAgentStyle", "be brief");
        int toolsMade = 0, agentsMade = 0, patched = 0;
        Json lastConfig;
        answer = [&] (const net::Request& r) {
            if (r.url == "https://api.elevenlabs.io/v1/convai/tools" && r.method == "POST") {
                ++toolsMade;
                return net::Response { 200, Json ({ { "id", "tool" + std::to_string (toolsMade) } }).dump(), "" };
            }
            if (r.url == "https://api.elevenlabs.io/v1/convai/agents/create" && r.method == "POST") {
                ++agentsMade;
                lastConfig = Json::parse (r.body);
                return net::Response { 200, R"({"agent_id":"agent9"})", "" };
            }
            if (startsWith (r.url, "https://api.elevenlabs.io/v1/convai/agents/agent9") && r.method == "PATCH") { ++patched; return net::Response { 200, "{}", "" }; }
            if (startsWith (r.url, "https://api.elevenlabs.io/v1/convai/conversation/get-signed-url?agent_id=agent9"))
                return net::Response { 200, R"({"signed_url":"wss://example.invalid/x"})", "" };
            return net::Response { 500, "{}", "" };
        };
        sent.clear();
        std::string id, again, url, why;
        try {
            id = VoiceHelper::agentID (fakeKey, prefs);
            again = VoiceHelper::agentID (fakeKey, prefs);   // up to date: nothing is sent
            prefs.set ("voiceAgentVoice", "V1");             // a change: the same agent is updated, the tools kept
            VoiceHelper::agentID (fakeKey, prefs);
            url = VoiceHelper::signedURL (fakeKey, id);
        } catch (const std::exception& e) { why = e.what(); }
        auto& cfg = lastConfig["conversation_config"];
        check ("voice helper is made once on the account with its two tools", why.empty() && id == "agent9" && again == id && toolsMade == 2 && agentsMade == 1
                   && patched == 1 && prefs.string ("voiceToolIDs") == "tool1,tool2" && url == "wss://example.invalid/x"
                   && sent.size() == 5 && sent[0].header ("xi-api-key") == fakeKey
                   && cfg["tts"]["model_id"] == "eleven_v4_turbo" && cfg["tts"]["agent_output_audio_format"] == "pcm_16000"
                   && cfg["agent"]["prompt"]["tool_ids"].size() == 2 && cfg["language_presets"].contains ("bn")
                   && cfg["agent"]["prompt"]["prompt"].get<std::string>().find ("HOW TO BEHAVE. be brief") != std::string::npos
                   && cfg["agent"]["prompt"]["prompt"].get<std::string>().find ("- get_project: ") != std::string::npos, why);
        answer = [] (const net::Request&) { return net::Response { 403, "{}", "" }; };
        prefs.set ("voiceAgentVoice", "V2");
        why.clear();
        try { VoiceHelper::agentID (fakeKey, prefs); } catch (const std::exception& e) { why = e.what(); }
        check ("a key without agents says so", why.find ("not allowed to use agents") != std::string::npos, why);
        answer = nullptr;

        VoiceHelper::Session v;
        int played = 0;
        std::vector<std::pair<std::string, Json>> calls;
        v.play = [&] (const std::string&) { ++played; };
        v.runTool = [&] (const std::string& t, const Json& p) { calls.push_back ({ t, p }); return VoiceHelper::run (store, c, t, p); };
        v.state = VoiceHelper::Session::State::listening;
        auto pong = v.handle (Json::parse (R"({"type":"ping","ping_event":{"event_id":7}})"), 1);
        v.handle (Json::parse (R"({"type":"audio","audio_event":{"event_id":3,"audio_base_64":"AAAA"}})"), 1);
        const bool speaking = v.state == VoiceHelper::Session::State::speaking;
        v.handle (Json::parse (R"({"type":"interruption","interruption_event":{"event_id":5}})"), 2);
        v.handle (Json::parse (R"({"type":"audio","audio_event":{"event_id":4,"audio_base_64":"AAAA"}})"), 2);   // part of the cut answer
        v.handle (Json::parse (R"({"type":"user_transcript","user_transcription_event":{"user_transcript":"pick the scissors"}})"), 2);
        auto result = v.handle (Json::parse (R"({"type":"client_tool_call","client_tool_call":{"tool_call_id":"c1","tool_name":"run_command",
            "parameters":{"name":"set_tool","arguments_json":"{\"tool\":\"scissors\"}"}}})"), 3);
        auto bad = v.handle (Json::parse (R"({"type":"client_tool_call","client_tool_call":{"tool_call_id":"c2","tool_name":"run_command",
            "parameters":{"name":"fly","arguments_json":"{}"}}})"), 3);
        auto looked = VoiceHelper::run (store, c, "run_command", { { "name", "look" }, { "arguments_json", "{}" } });
        auto r1 = result.size() == 1 ? Json::parse (result[0]) : Json(), r2 = bad.size() == 1 ? Json::parse (bad[0]) : Json();
        check ("voice helper events: pong, speech, interruption and tool calls", pong.size() == 1 && Json::parse (pong[0])["event_id"] == 7 && speaking
                   && played == 1 && v.heard == "pick the scissors" && store.tool == Tool::scissors && r1["tool_call_id"] == "c1" && r1["is_error"] == false
                   && r2["is_error"] == true && r2["result"].get<std::string>().find ("There is no command called fly") == 0
                   && ! looked.second && Json::parse (looked.first)["tool"] == "scissors" && v.state == VoiceHelper::Session::State::listening);
        store.tool = Tool::pointer;
        // Talking over the helper: its echo is learned, then a louder voice cuts in and the held-back audio is sent.
        VoiceHelper::Session m;
        m.state = VoiceHelper::Session::State::speaking;
        m.playLevel = 0.1f;
        size_t sentBack = 0;
        for (int i = 0; i < 10; ++i) sentBack += m.microphone ("e" + std::to_string (i), 0.02f, 1).size();
        std::vector<std::string> cut;
        for (int i = 0; i < 3 && cut.empty(); ++i) cut = m.microphone ("p" + std::to_string (i), 0.3f, 1);
        check ("talking over the helper interrupts it and sends what it held back", sentBack == 0 && ! cut.empty() && m.state == VoiceHelper::Session::State::listening
                   && Json::parse (cut.back())["user_audio_chunk"] == "p2");
        check ("dictation: the typed text leads, and refusals are explained",
               Dictation::lead ("make it") == "make it " && Dictation::lead ("") == "" && Dictation::lead ("hi ") == "hi "
                   && Dictation::explain ((int32_t) 0x80070005u).find ("Microphone") != std::string::npos
                   && Dictation::explain ((int32_t) 0x80045509u).find ("Online speech recognition") != std::string::npos);
    }

    // 16. Claude: the request, a turn with a tool, and mending a stopped turn
    {
        Agents agents (store);
        auto& a = agents.active();
        auto req = a.request (fakeKey);
        auto body = Json::parse (req.body);
        check ("Anthropic request", req.url == "https://api.anthropic.com/v1/messages" && req.header ("anthropic-version") == "2023-06-01"
                   && req.header ("anthropic-beta") == "server-side-fallback-2026-07-01" && body["model"] == "claude-opus-5-5" && body["max_tokens"] == 16000
                   && body["tools"].size() == 39 && body["thinking"]["type"] == "adaptive" && body["output_config"]["effort"] == "high"
                   && body["cache_control"]["type"] == "ephemeral" && body["fallbacks"] == "default");
        int asked = 0;
        answer = [&] (const net::Request& r) {
            if (r.url != "https://api.anthropic.com/v1/messages") return net::Response { 500, "{}", "" };
            ++asked;
            if (asked == 1)
                return net::Response { 200, R"({"stop_reason":"tool_use","content":[{"type":"text","text":"Looking."},{"type":"tool_use","id":"t1","name":"get_project","input":{}}]})", "" };
            auto b = Json::parse (r.body);
            bool answered = b["messages"].back()["content"][0]["tool_use_id"] == "t1";
            return net::Response { 200, Json ({ { "stop_reason", "end_turn" }, { "content", Json::array ({ { { "type", "text" }, { "text", answered ? "Done." : "No result." } } }) } }).dump(), "" };
        };
        a.send ("Fit the sound to the picture");
        for (int i = 0; i < 400 && a.running(); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (25));
        auto e = a.entries();
        check ("an agent turn: asks, runs the tool, answers", e.size() == 4 && e[1].text == "Looking." && e[2].kind == AgentEntry::Kind::action
                   && e[2].text == "Reading the session" && e[3].text == "Done." && a.conversation().size() == 4);
        Json broken = Json::array ({ { { "role", "user" }, { "content", "hi" } },
                                     { { "role", "assistant" }, { "content", Json::array ({ { { "type", "tool_use" }, { "id", "x" }, { "name", "get_project" }, { "input", Json::object() } } }) } },
                                     { { "role", "user" }, { "content", "next" } } });
        auto mended = AgentState::mend (broken);
        check ("mend answers a request a stop left open", mended.size() == 3 && mended[2]["content"][0]["tool_use_id"] == "x" && mended[2]["content"][0]["is_error"] == true
                   && mended[2]["content"][1]["text"] == "next");
        check ("describe", AgentState::describe ("place_steps", { { "times", Json::array ({ 1, 2, 3 }) }, { "track", "Foley" } }) == "Placing 3 footsteps on Foley"
                   && AgentState::describe ("generate_sfx", { { "prompt", "rain" }, { "start", 2 } }) == "Generating \"rain\" at 2.0s");
        auto* b2 = agents.add();
        auto note = b2 ? b2->content ("Help", {}) : Json();
        check ("a second agent is told what the first is doing", note.is_array() && note[0]["text"].get<std::string>().find ("Agent 1 (idle). Asked: Fit the sound") != std::string::npos);
        answer = nullptr;
    }

    // 16b. Each project tab has its own conversations (Store.swift agentsByTab); one still working is stopped on a switch
    {
        Agents agents (store);
        const Path tabA = store.folder, tabB = work / "Tab B";
        auto* first = &agents.active();
        first->deepseek = true;   // no DeepSeek key yet: an entry, and nothing sent
        Secrets::overrideKeys = { { "elevenlabs", fakeKey }, { "anthropic", fakeKey } };
        first->send ("hello");
        const bool askedForKey = first->entries().size() == 1 && first->entries()[0].text == "Add your DeepSeek API key in Settings, or switch the assistant back to Claude there.";
        first->deepseek = false;
        store.newSession (tabB);
        const bool fresh = agents.list.size() == 1 && agents.active().entries().empty() && &agents.active() != first
                           && agents.byTab.count (Agents::tabKey (tabA)) == 1;
        auto report = c.call ("debug_agents", Json::object()).json;
        const bool reportsB = report["session"] == "Tab B" && report["agents"].size() == 1 && report["agents"][0].get<std::string>().find ("entries:0 running:false") != std::string::npos;
        store.open (tabA);
        const bool back = &agents.active() == first && first->entries().size() == 1 && agents.byTab.count (Agents::tabKey (tabA)) == 0;
        check ("agents: each tab keeps its own conversations, and debug_agents lists them", askedForKey && fresh && reportsB && back
                   && Agents::tabKey (tabA) == Agents::tabKey (pathFrom (utf8 (tabA) + "\\")) && Agents::tabKey (tabA) == lower (Agents::tabKey (tabA)));

        // A turn still waiting on Anthropic when the tab changes is stopped, and the person is told.
        std::atomic<int> waiting { 0 };
        answer = [&] (const net::Request& r) {
            ++waiting;
            for (int i = 0; i < 200 && ! (r.cancel && r.cancel->cancelled()); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (10));
            return net::Response { 500, "{}", "" };
        };
        first->send ("Fit the sound");
        for (int i = 0; i < 200 && waiting == 0; ++i) std::this_thread::sleep_for (std::chrono::milliseconds (10));
        const bool wasWorking = first->running();
        store.open (tabB);
        const bool stopped = ! first->running() && store.toast && store.toast->text == "Claude was stopped in " + utf8 (tabA.stem()) + ": it only works in the session that is open.";
        for (int i = 0; i < 100 && waiting > 0 && first->running(); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (10));
        answer = nullptr;
        check ("agents: Claude is stopped when you switch away while it works", wasWorking && stopped, store.toast ? store.toast->text : "no message");

        // Renamed: the same session under a new name keeps its conversations. Closed: they go.
        auto* inB = &agents.active();
        const Path tabC = work / "Tab C";
        agents.carry (tabC);
        agents.switchTo (tabB, tabC);
        const bool carried = &agents.active() == inB && agents.byTab.count (Agents::tabKey (tabB)) == 0;
        agents.switchTo (tabC, tabA);
        const bool kept = &agents.active() == first && agents.byTab.count (Agents::tabKey (tabC)) == 1;
        store.removeTab (tabC);
        store.removeTab (tabB);
        check ("agents: a renamed tab keeps its conversations, a closed one drops them", carried && kept && agents.byTab.count (Agents::tabKey (tabC)) == 0);
        store.open (session);
    }

    // 16c. DeepSeek in place of Claude (DeepSeek.swift): the requests, the conversion both ways, a whole turn. Nothing is sent.
    {
        DeepSeek::retryWait = 0;
        auto models = DeepSeek::request ("/models", fakeKey, std::nullopt);
        auto chat = DeepSeek::request ("/chat/completions", fakeKey, Json { { "model", "m" } });
        check ("deepseek: requests", models.method == "GET" && models.url == "https://api.deepseek.com/models" && models.body.empty()
                   && chat.method == "POST" && chat.url == "https://api.deepseek.com/chat/completions" && chat.header ("Authorization") == std::string ("Bearer ") + fakeKey
                   && chat.header ("Content-Type") == "application/json");
        auto d = c.call ("debug_deepseek", Json::object()).json;
        const std::string blind = "[A picture was attached here. This model cannot see pictures, so it is not shown.]";
        auto& sentD = d["sent"];
        check ("deepseek: the conversation in OpenAI's shape", sentD.size() == 4 && sentD[0]["role"] == "system" && sentD[0]["content"] == std::string ("SYSTEM\n\nYou cannot see pictures. Where f")
                   && sentD[1]["role"] == "user" && sentD[1]["content"] == "Attached picture: a.png\n" + blind + "\nFit the sound."
                   && sentD[2]["role"] == "assistant" && sentD[2]["content"] == "Reading." && sentD[2]["reasoning_content"] == "plan"
                   && sentD[2]["tool_calls"][0]["id"] == "c1" && sentD[2]["tool_calls"][0]["type"] == "function"
                   && sentD[2]["tool_calls"][0]["function"]["name"] == "get_project" && sentD[2]["tool_calls"][0]["function"]["arguments"] == "{\"full\":true}"
                   && sentD[3]["role"] == "tool" && sentD[3]["tool_call_id"] == "c1" && sentD[3]["content"] == "{\"tracks\":2}\n" + blind,
               sentD.dump());
        check ("deepseek: its answer in Claude's shape, and the commands as functions",
               d["answer"]["stop_reason"] == "tool_use" && d["answer"]["content"].size() == 2 && d["answer"]["content"][0] == Json { { "type", "reasoning" }, { "text", "think" } }
                   && d["answer"]["content"][1]["type"] == "tool_use" && d["answer"]["content"][1]["id"] == "x9" && d["answer"]["content"][1]["name"] == "add_track"
                   && d["answer"]["content"][1]["input"] == Json { { "name", "Foley" } }
                   && d["tools"] == Commands::tools().size() && d["first_tool"] == Commands::tools()[0]["name"] && d["first_tool_has_parameters"] == true
                   && DeepSeek::shaped (Json::parse (R"({"choices":[{"finish_reason":"length","message":{"content":"Part"}}]})"))["stop_reason"] == "max_tokens"
                   && DeepSeek::shaped (Json::parse (R"({"choices":[{"finish_reason":"stop","message":{"content":"Hi"}}]})")) == Json::parse (R"({"content":[{"type":"text","text":"Hi"}],"stop_reason":"end_turn"})")
                   && DeepSeek::shaped (Json::parse (R"({"choices":[{"finish_reason":"content_filter","message":{}}]})"))["stop_reason"] == "refusal",
               d["answer"].dump());

        // A whole turn: the model comes from DeepSeek's own list, a command runs, its result and the reasoning go back.
        Secrets::overrideKeys = { { "elevenlabs", fakeKey }, { "deepseek", fakeKey } };
        int listed = 0, steps = 0, toAnthropic = 0;
        bool secondOk = false;
        answer = [&] (const net::Request& r) {
            if (r.url.find ("anthropic.com") != std::string::npos) ++toAnthropic;
            if (r.url == "https://api.deepseek.com/models") { ++listed; return net::Response { 200, R"({"object":"list","data":[{"id":"deepseek-chat"},{"id":"deepseek-reasoner"}]})", "" }; }
            if (r.url != "https://api.deepseek.com/chat/completions") return net::Response { 500, "{}", "" };
            auto b = Json::parse (r.body);
            if (++steps == 1)
                return net::Response { 200, R"({"choices":[{"finish_reason":"tool_calls","message":{"content":"Looking.","reasoning_content":"why",
                    "tool_calls":[{"id":"t1","type":"function","function":{"name":"get_project","arguments":"{}"}}]}}]})", "" };
            auto& m = b["messages"];
            secondOk = b["model"] == "deepseek-chat" && b["tools"].size() == Commands::tools().size() && m[0]["role"] == "system"
                       && m.back()["role"] == "tool" && m.back()["tool_call_id"] == "t1" && m[m.size() - 2]["reasoning_content"] == "why";
            return net::Response { 200, R"({"choices":[{"finish_reason":"stop","message":{"content":"Done."}}]})", "" };
        };
        Agents agents (store);
        auto& a = agents.active();
        a.deepseek = true;
        a.send ("Fit the sound");
        for (int i = 0; i < 400 && a.running(); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (25));
        auto e = a.entries();
        check ("deepseek: a turn with a command, never touching Anthropic", e.size() == 4 && e[1].text == "Looking." && e[2].text == "Reading the session" && e[3].text == "Done."
                   && listed == 1 && steps == 2 && secondOk && toAnthropic == 0 && a.usesDeepSeek());
        a.deepseek = false;
        Secrets::overrideKeys = { { "elevenlabs", fakeKey }, { "anthropic", fakeKey }, { "deepseek", fakeKey } };
        a.send ("Now with Claude");
        auto e2 = a.entries();
        check ("deepseek: a conversation stays with the assistant it began with", ! a.running() && e2.size() == 5
                   && e2[4].text == "This conversation was with DeepSeek. Start a new one (the + or Clear) to talk to Claude.");

        // Errors in the Mac's words, and asking again when busy.
        int tries = 0;
        answer = [&] (const net::Request&) { ++tries; return tries < 3 ? net::Response { 429, "{}", "" } : net::Response { 200, R"({"choices":[{"message":{"content":"ok"}}]})", "" }; };
        auto ok = DeepSeek::step (fakeKey, "deepseek-chat", "S", Json::array(), Json::array());
        std::string refused, broke;
        answer = [&] (const net::Request&) { return net::Response { 401, "{}", "" }; };
        try { DeepSeek::step (fakeKey, "deepseek-chat", "S", Json::array(), Json::array()); } catch (const std::exception& x) { refused = x.what(); }
        answer = [&] (const net::Request&) { return net::Response { 402, R"({"error":{"message":"Insufficient Balance"}})", "" }; };
        try { DeepSeek::models (fakeKey); } catch (const std::exception& x) { broke = x.what(); }
        check ("deepseek: busy is asked again, a refused key and an empty balance are explained", tries == 3 && ok["content"][0]["text"] == "ok"
                   && refused == "DeepSeek did not accept the API key. Check it in Settings." && broke == "The DeepSeek account has run out of balance.");

        // Subtitles: DeepSeek translates when it is the only key (or chosen).
        Secrets::overrideKeys = { { "elevenlabs", fakeKey }, { "deepseek", fakeKey } };
        std::string prompt;
        answer = [&] (const net::Request& r) {
            prompt = Json::parse (r.body)["messages"][0]["content"].get<std::string>();
            return net::Response { 200, R"({"choices":[{"message":{"content":"Here: [{\"roman\":\"namaste\",\"english\":\"hello\"}]"}}]})", "" };
        };
        auto subs = Subtitles::claude ({ "\xe0\xa4\xa8\xe0\xa4\xae\xe0\xa4\xb8\xe0\xa5\x8d\xe0\xa4\xa4\xe0\xa5\x87" }, std::string ("hi"), false, "deepseek-chat");
        check ("deepseek: subtitles romanised and translated", subs.size() == 1 && subs[0].roman == "namaste" && subs[0].english == "hello"
                   && prompt.find ("\"roman\"") != std::string::npos);
        answer = nullptr;
        Secrets::overrideKeys = { { "elevenlabs", fakeKey }, { "anthropic", fakeKey } };
        DeepSeek::retryWait = 1;
    }

    // 16d. Dictation keeps what was said across pauses (Dictation.swift lead and heard)
    {
        Dictation::Transcript t { Dictation::lead ("make it"), {} };
        auto one = t.hear ("louder");
        t.settle();
        auto two = t.hear ("and darker");
        t.settle (std::string ("and darker please"));
        auto three = t.hear ("this is a much longer stretch of words");
        auto four = t.hear ("then");   // the recogniser began again from a new word: the long stretch is kept
        check ("dictation: what was said stays through pauses", one == "make it louder" && two == "make it louder and darker"
                   && three == "make it louder and darker please this is a much longer stretch of words"
                   && four == "make it louder and darker please this is a much longer stretch of words then"
                   && Dictation::joined ("a\n", "b") == "a\nb" && Dictation::joined ("a", "") == "a" && Dictation::joined ("", "b") == "b",
               four);
    }

    // 17. Keys: DPAPI round trip in a scratch file
    {
        Secrets::useOverride = false;
        Secrets::fileOverride = work / "keys.json";
        Secrets::reload();
        bool wrote = Secrets::set (Secrets::Key::elevenLabs, std::string ("  ") + fakeKey + "\n");
        auto raw = net::fileBytes (work / "keys.json");
        Secrets::reload();
        auto back = Secrets::get (Secrets::Key::elevenLabs);
        bool userOnly = true, legacy = true;
#ifdef _WIN32
        // Only this account may open the file: a protected DACL with one entry.
        {
            PACL dacl = nullptr;
            PSECURITY_DESCRIPTOR sd = nullptr;
            userOnly = GetNamedSecurityInfoW ((work / L"keys.json").c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &sd) == ERROR_SUCCESS
                       && dacl && dacl->AceCount == 1;
            SECURITY_DESCRIPTOR_CONTROL ctl = 0;
            DWORD rev = 0;
            if (sd && GetSecurityDescriptorControl (sd, &ctl, &rev)) userOnly = userOnly && (ctl & SE_DACL_PROTECTED);
            if (sd) LocalFree (sd);
        }
        // An older file, each value sealed on its own (the first Settings sheet), still reads.
        {
            const char* extra = "momolay keys";
            DATA_BLOB in { (DWORD) strlen (fakeKey), (BYTE*) fakeKey }, ent { (DWORD) strlen (extra), (BYTE*) extra }, out {};
            legacy = CryptProtectData (&in, L"momolay", &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
            if (legacy) {
                Secrets::fileOverride = work / "keys-old.json";
                writeTextAtomic (Secrets::fileOverride, Json { { "anthropic", base64Encode (out.pbData, out.cbData) } }.dump());
                LocalFree (out.pbData);
                Secrets::reload();
                legacy = Secrets::get (Secrets::Key::anthropic) == std::string (fakeKey);
                Secrets::fileOverride = work / "keys.json";
                Secrets::reload();
            }
        }
#endif
        check ("keys are saved encrypted and read back", wrote && raw && raw->find (fakeKey) == std::string::npos && back == std::string (fakeKey)
                   && Secrets::hint (Secrets::Key::elevenLabs) == std::string ("Saved key ends in -000 (35 characters).") && userOnly && legacy,
               std::string (userOnly ? "" : "the file is not user-only; ") + (legacy ? "" : "an older file does not read"));
        check ("key shape problems", Secrets::problem ("abc") == std::string ("That looks too short to be an API key (3 characters).")
                   && Secrets::problem ("sk-ant-1234567890 1234567890").value_or ("").find ("1 character") != std::string::npos);
        Secrets::fileOverride.clear();
        Secrets::useOverride = true;
        Secrets::reload();
    }

    // 17b. Subtitles and the voice isolator (SubtitleTest.cpp)
    subtitleChecks (store, [] (const std::string& n, bool ok, const std::string& d) { check (n, ok, d); }, sent, answer, testdata);

    // 17c. Updates from GitHub Releases (Services/Update), all from canned answers
    {
        using namespace Update;
        check ("update: versions compare by number", newer ("0.1.10", "0.1.9") && ! newer ("0.1.9", "0.1.10") && ! newer ("0.2.0", "0.2.0")
                                                       && newer ("0.2", "0.1.99") && ! newer ("0.1.0-dev", "0.1.0") && newer ("1.0.0", "0.9"));
        const Json list = Json::parse (R"([
            {"tag_name":"momolay-v0.1.12","draft":false,"prerelease":false,"html_url":"https://example.test/12","assets":[
                {"name":"momolay-win64.zip","browser_download_url":"https://example.test/12.zip"},
                {"name":"momolay-win64.zip.sha256","browser_download_url":"https://example.test/12.sha"}]},
            {"tag_name":"momolay-v0.1.14","draft":true,"prerelease":false,"assets":[
                {"name":"momolay-win64.zip","browser_download_url":"x"},{"name":"momolay-win64.zip.sha256","browser_download_url":"y"}]},
            {"tag_name":"momolay-v0.1.13","draft":false,"prerelease":false,"assets":[{"name":"momolay-win64.zip","browser_download_url":"z"}]},
            {"tag_name":"v9.0.0","draft":false,"prerelease":false,"assets":[
                {"name":"momolay-win64.zip","browser_download_url":"x"},{"name":"momolay-win64.zip.sha256","browser_download_url":"y"}]}
        ])");
        auto best = pick (list);
        check ("update: picks the newest complete momolay release", best && best->version == "0.1.12" && best->zipUrl == "https://example.test/12.zip"
                                                                       && best->shaUrl == "https://example.test/12.sha",
               best ? best->version : "none");
        check ("update: SHA-256", sha256 ("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", sha256 ("abc"));
        const std::string script = swapScript (4242, pathFrom ("C:\\Temp\\momolay-update-0.1.12-x\\app"), pathFrom ("C:\\Users\\a b\\momolay"));
        check ("update: the swap waits, copies, restarts and cleans up",
               script.find ("PID eq 4242") != std::string::npos && script.find ("robocopy \"C:\\Temp\\momolay-update-0.1.12-x\\app\" \"C:\\Users\\a b\\momolay\" /E") != std::string::npos
                   && script.find ("start \"\" \"C:\\Users\\a b\\momolay\\momolay.exe\"") != std::string::npos
                   && script.find ("rmdir /s /q \"C:\\Temp\\momolay-update-0.1.12-x\"") != std::string::npos);

        // A download that does not match its checksum is refused and leaves nothing behind.
        int asked = 0;
        auto before = net::intercept;
        net::intercept = [&] (const net::Request& r) {
            ++asked;
            net::Response res;
            res.status = 200;
            res.body = r.url.ends_with (".sha") ? std::string (64, '0') + "  momolay-win64.zip\n" : std::string ("not the zip");
            return res;
        };
        Release fake { "0.1.12", "https://example.test/12.zip", "https://example.test/12.sha", "" };
        auto st = download (fake);
        check ("update: a download with the wrong checksum is refused", st.folder.empty() && st.error.find ("checksum") != std::string::npos && asked == 2, st.error);
        asked = 0;
        auto none = Update::check();
        check ("update: a build by hand never asks GitHub", version().find ("-dev") == std::string::npos || (! none && asked == 0), version());
        net::intercept = before;
    }

    // 17d. Session names Windows takes: short, no reserved names or forbidden characters (the stress test made a 3000-character one)
    {
        const std::string longName = safeFileName (std::string (3000, 'a'));
        check ("session names are made safe for Windows", longName.size() == 80 && safeFileName ("CON") == "_CON" && safeFileName ("nul.txt") == "_nul.txt"
                   && safeFileName ("a:b*c?") == "a-b-c-" && safeFileName ("  . ") == "Untitled" && safeFileName ("Scene 1.") == "Scene 1"
                   && safeFileName (std::string (79, 'x') + "\xc3\xa9\xc3\xa9") == std::string (79, 'x') + "\xc3\xa9",
               std::to_string (longName.size()) + " characters");
        const Path before = store.folder;
        auto made = call (c, "new_session", { { "name", std::string (500, 'b') + "?" } });
        check ("new_session keeps a long name short", made.is_object() && made.value ("name", std::string()).size() <= 82, made.value ("name", std::string()).substr (0, 20));
        store.open (before);   // the checks after this one work on the test session
    }

    // 18. The control server and momolay-mcp over stdio
    {
        ControlServer server (c);
        auto health = server.handle ("GET", "/health", {}, "");
        auto denied = server.handle ("GET", "/tools", { { "x-foley-token", "wrong" } }, "");
        auto listed = server.handle ("GET", "/tools", { { "x-foley-token", server.secret() } }, "");
        auto called = server.handle ("POST", "/call", { { "x-foley-token", server.secret() } }, R"({"name":"set_loop","arguments":{}})");
        check ("control server routes and checks the token", health.first == 200 && denied.first == 401 && listed.second["tools"].size() == 39
                   && called.second["ok"] == false && called.second["error"] == "Pass start and end, or clear.");
#ifdef _WIN32
        wchar_t self[MAX_PATH] {};
        GetModuleFileNameW (nullptr, self, MAX_PATH);
        auto bridge = std::filesystem::path (self).parent_path() / L"momolay-mcp.exe";
        net::intercept = nullptr;   // the bridge's own requests go to this process on loopback
        auto out = runBridge (bridge, std::string (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})") + "\n"
                                          + R"({"jsonrpc":"2.0","method":"notifications/initialized"})" + "\n"
                                          + R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})" + "\n"
                                          + R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"get_project","arguments":{}}})" + "\n"
                                          + R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"get_frames","arguments":{"times":[1]}}})" + "\n"
                                          + R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"nope","arguments":{}}})" + "\n"
                                          + R"({"jsonrpc":"2.0","id":6,"method":"bogus"})" + "\n");
        std::map<int, Json> replies;
        for (auto& line : split (out, '\n')) { try { auto j = Json::parse (line); if (j.contains ("id")) replies[j["id"].get<int>()] = j; } catch (...) {} }
        check ("momolay-mcp initialize", replies[1]["result"]["serverInfo"]["name"] == "momolay" && replies[1]["result"]["protocolVersion"] == "2025-06-18"
                   && replies[1]["result"]["capabilities"]["tools"].is_object() && replies.size() == 6, std::to_string (replies.size()) + " replies");
        check ("momolay-mcp tools/list", replies[2]["result"]["tools"].size() == 39 && replies[2]["result"]["tools"][0].contains ("inputSchema"));
        auto text = replies[3]["result"]["content"][0].value ("text", "");
        check ("momolay-mcp tools/call", text.find ("\"name\": \"Timeline test\"") != std::string::npos);
        auto& content = replies[4]["result"]["content"];
        check ("momolay-mcp sends frames as images", content.size() == 3 && content[2]["type"] == "image" && content[2]["mimeType"] == "image/jpeg"
                   && startsWith (content[2].value ("data", ""), "/9j/"));
        check ("momolay-mcp tool errors and unknown methods", replies[5]["result"]["isError"] == true && replies[5]["result"]["content"][0]["text"] == "Unknown tool nope."
                   && replies[6]["error"]["code"] == -32601);
#endif
    }

#ifdef _WIN32
    // 19. Stop closes a request in flight: a loopback listener that never answers, and a cancel from another thread
    {
        net::intercept = nullptr;
        WSADATA wsa;
        WSAStartup (MAKEWORD (2, 2), &wsa);
        SOCKET ls = socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in addr {};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
        addr.sin_port = 0;
        bind (ls, (sockaddr*) &addr, sizeof (addr));
        int len = sizeof (addr);
        getsockname (ls, (sockaddr*) &addr, &len);
        listen (ls, 1);
        net::Request r;
        r.url = "http://127.0.0.1:" + std::to_string (ntohs (addr.sin_port)) + "/never";
        r.timeout = 20;
        r.cancel = std::make_shared<net::Cancel>();
        auto canceller = std::thread ([c = r.cancel] { std::this_thread::sleep_for (std::chrono::milliseconds (400)); c->cancel(); });
        auto t0 = std::chrono::steady_clock::now();
        auto res = net::send (r);
        double took = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        canceller.join();
        auto again = net::send (r);
        closesocket (ls);
        check ("Stop closes a request in flight at once", res.status == 0 && res.error == "Stopped." && took < 5 && again.error == "Stopped.",
               res.error + ", " + std::to_string (took) + " s");
    }
#endif

    // Time stretch (keeps pitch): FFmpeg's atempo renders a file at 1.5 times its length; a clip stretched, then the
    // stretch removed, comes back as it was, and two undos put everything back (debug_stretch, debug_unstretch).
    {
        check ("time stretch chains atempo stages within 0.5..2", TimeStretch::chain (1 / 5.0) == "atempo=0.5,atempo=0.5,atempo=0.8"
                   && TimeStretch::chain (1 / 0.2) == "atempo=2,atempo=2,atempo=1.25" && TimeStretch::chain (1 / 1.5) == "atempo=0.666666667", TimeStretch::chain (1 / 5.0));
        const Path in = testdata / "click.wav", out = work / "stretched.wav";
        double made = -1, was = Media::duration (in);
        std::string why;
        try { made = TimeStretch::render (in, 1.5, out); } catch (const std::exception& e) { why = e.what(); }
        auto back = Media::decodeAudio (out);
        double read = back ? back->duration() : -1;
        check ("time stretch renders a file at 1.5 times its length", was > 0 && std::abs (made - was * 1.5) < 0.01 && std::abs (read - made) < 0.005,
               why.empty() ? fmt ("%.4f s became %.4f s (reads %.4f s)", was, made, read) : why);

        std::optional<Clip> c0;
        for (auto& t : store.project.tracks)
            for (auto& c : t.clips)
                if (! c0 && c.duration > 0.4 && ! c.loop && c.take() && c.take()->duration >= c.offset + c.duration * c.speed() - 1e-6 && std::filesystem::exists (store.urlFor (*c.take()))) c0 = c;
        if (! c0) check ("time stretch: the test session has a clip with sound", false);
        else {
            const Clip o = *c0;
            auto same = [] (const Clip& a, const Clip& b) {
                return std::abs (a.duration - b.duration) < 1e-9 && std::abs (a.offset - b.offset) < 1e-9 && a.activeTake == b.activeTake
                    && a.takes.size() == b.takes.size() && a.rate == b.rate && std::abs (a.fadeIn - b.fadeIn) < 1e-9 && std::abs (a.fadeOut - b.fadeOut) < 1e-9;
            };
            store.stretchClip (o.id, o.duration * 1.5);
            auto st = store.layoutClip (o.id);
            auto src = st ? st->stretchSource() : std::nullopt;
            const Take* tk = st ? st->take() : nullptr;
            check ("stretchClip adds a stretched take 1.5 times as long", st && src && src->take == o.activeTake && std::abs (src->factor - 1.5 / o.speed()) < 1e-6
                       && std::abs (st->duration - o.duration * 1.5) < 0.01 && st->activeTake == (int) o.takes.size() && ! st->rate && store.busy.empty()
                       && tk && std::filesystem::exists (store.urlFor (*tk)) && tk->stretchOf == o.take()->file,
                   st ? fmt ("%.3f s, take %d", st->duration, st->activeTake) : "no clip");
            // The stretch is kept in project.json.
            store.save();
            Store again;
            bool kept = false;
            if (again.open (store.folder))
                if (auto k = again.layoutClip (o.id); k && k->take() && k->take()->stretchBy && std::abs (*k->take()->stretchBy - src.value_or (Clip::StretchSource { 0, 0 }).factor) < 1e-9)
                    kept = k->stretchSource().has_value();
            check ("a stretched take's source and factor are saved in project.json", kept);
            store.removeStretch (o.id);
            auto rm = store.layoutClip (o.id);
            check ("Remove Time Stretch puts the clip back to its own sound and length", rm && rm->activeTake == o.activeTake && std::abs (rm->duration - o.duration) < 0.01
                       && std::abs (rm->offset - o.offset) < 0.01 && ! rm->stretchSource(), rm ? fmt ("%.3f s, take %d", rm->duration, rm->activeTake) : "no clip");
            store.undo(); store.undo();
            auto un = store.layoutClip (o.id);
            check ("two undos after stretch and remove restore the clip", un && same (*un, o));
        }
    }

    net::intercept = nullptr;
    Secrets::useOverride = false;
    store.open (session);   // leaves nothing pending on the work folder
    std::filesystem::remove_all (work, ec);
#ifdef _WIN32
    _wputenv_s (L"MOMOLAY_CONTROL_FILE", L"");
#endif
    std::printf ("%d passed, %d failed\n%s\n", passes, failures, failures == 0 ? "ALL PASSED" : "FAILED");
    return failures == 0 ? 0 : 1;
}

} // namespace mt::CommandTest
