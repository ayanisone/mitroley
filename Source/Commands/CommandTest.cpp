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
#include "Engine/Exporter.h"
#include <cstdio>

#ifdef _WIN32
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
    auto xf = call (c, "crossfade", { { "clip", whoosh }, { "length", 0.4 }, { "shape", "linear" } });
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
    auto fr = call (c, "get_frames", { { "times", Json::array ({ 1, 2.5 }) } });
    bool jpeg = false;
    if (fr.is_object() && fr["frames"].size() == 2) {
        auto b = net::fileBytes (pathFrom (fr["frames"][0].value ("path", "")));
        jpeg = b && b->size() > 500 && (unsigned char) (*b)[0] == 0xFF && (unsigned char) (*b)[1] == 0xD8;
    }
    check ("get_frames writes JPEG stills", jpeg, fr.is_object() ? fr["frames"].dump().substr (0, 90) : err);
    auto zoom = call (c, "get_frames", { { "times", Json::array ({ 1 }) }, { "region", Json::array ({ 0.25, 0.25, 0.5, 0.5 }) } });
    check ("get_frames enlarges a region", zoom.is_object() && zoom["frames"].size() == 1 && zoom["region"].size() == 4
               && endsWith (zoom["frames"][0].value ("path", ""), "zoom_0001.00s.jpg"));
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
