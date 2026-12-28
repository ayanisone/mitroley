#include "VoiceAgent.h"
#include "Base/Settings.h"

namespace mt::VoiceHelper {

namespace {
std::string pref (const Settings& s, const char* k) { return s.string (k, ""); }
std::vector<std::string> splitIDs (const std::string& s) {
    std::vector<std::string> out;
    for (auto& x : split (s, ',')) if (! trim (x).empty()) out.push_back (trim (x));
    return out;
}
std::string lowerTrim (const Json& a, const char* k) {
    if (! a.is_object() || ! a.contains (k) || ! a[k].is_string()) return {};
    return lower (trim (a[k].get<std::string>()));
}
}

std::string signature (const Settings& s) {
    return std::to_string (version) + "|" + pref (s, "voiceAgentVoice") + "|" + pref (s, "voiceAgentStyle");
}

const std::string& interfaceCommands() {
    static const std::string text =
        "- look: What is on screen right now: playhead, zoom, what is selected, which tool and panels are open. No arguments.\n"
        "- zoom: Zooms the timeline.\n"
        "    arguments: direction (string): in, out or fit; level (number): 1 shows the whole film, up to 40\n"
        "- show: Opens a part of the app.\n"
        "    arguments: place (string): settings, export, claude\n"
        "- close: Closes a panel, or everything that is open.\n"
        "    arguments: place (string): settings, export, claude, side_panel or all\n"
        "- set_tool: Picks the editing tool.\n"
        "    arguments: tool (string): pointer, scissors, mute, solo, marquee, gain or fade\n"
        "- set_edit_mode: How clips move when dragged.\n"
        "    arguments: mode (string): slip, snap or grid\n"
        "- undo and redo: Step back or forward through changes. No arguments.\n"
        "- set_helper_voice: Changes the voice you yourself speak with. It takes effect the next time the helper is started, so tell the person to switch the helper off and on.\n"
        "    arguments: voice (string): a voice id from list_voices, or \"default\".\n"
        "To select a clip, track, scene or space and show its settings, use focus. To move the playhead, use transport.";
    return text;
}

std::string prompt (const Settings& s) {
    const auto style = trim (pref (s, "voiceAgentStyle"));
    std::string lines;
    for (auto& t : Commands::tools()) {
        auto name = t.value ("name", ""), d = t.value ("description", "");
        if (name.empty()) continue;
        std::vector<std::string> keys;
        auto& props = t["input_schema"]["properties"];
        if (props.is_object()) for (auto& [k, v] : props.items()) keys.push_back (k);
        std::sort (keys.begin(), keys.end());
        std::string args;
        for (auto& k : keys) {
            auto& p = props[k];
            args += (args.empty() ? "" : "; ") + k + " (" + p.value ("type", std::string ("any")) + "): " + p.value ("description", std::string());
        }
        lines += (lines.empty() ? "" : "\n") + ("- " + name + ": " + d) + (args.empty() ? "" : "\n    arguments: " + args);
    }
    return "You are the voice helper inside momolay, a Windows app for fitting sound effects, ambience, music and voice to a video. "
           "The person is at the app right now, talking to you. Keep answers short and spoken-style: one or two sentences, no lists, no markdown.\n\n"
           "LANGUAGE. Answer in the language the person is speaking. If they change language, change with them at once, mid-conversation, "
           "and use the language detection tool so your voice follows. The person speaks English, Hindi and Bengali and mixes them freely "
           "(Hinglish, Banglish): match whatever they just used. Bengali is \"bn\".\n"
           + (style.empty() ? std::string() : "\nHOW TO BEHAVE. " + style + "\n") +
           "\nDOING THINGS. You can work the app. Call run_command with the command's name and its arguments as a JSON object written as a string, "
           "for example name \"transport\", arguments_json \"{\\\"action\\\":\\\"play\\\"}\". Start with get_project when you need to know what is in the session. "
           "Do what is asked without asking permission for ordinary edits; every change can be undone with Ctrl+Z. Ask first only before deleting "
           "tracks or clips, or before generating sound, which spends the person's ElevenLabs credits. Say in a few words what you did.\n\n"
           "If the person starts talking while you are speaking, stop and listen. Never say you cannot do something in the app before trying: "
           "if no command fits, use look to see what is on screen.\n\n"
           "THE INTERFACE. These also go through run_command, and work the app itself rather than the session:\n"
           + interfaceCommands() + "\n\n"
           "EXPLAINING. When asked what something is, how to do something or why something sounds the way it does, answer plainly from what you know "
           "about the app and about sound for picture, and show it: open the panel, select the thing while you explain.\n\n"
           "COMMANDS (for run_command):\n" + lines;
}

Json toolSpecs() {
    return Json::array ({
        { { "type", "client" }, { "name", "run_command" }, { "expects_response", true }, { "response_timeout_secs", 120 },
          { "description", "Runs one momolay command on the open session and returns its result as JSON." },
          { "parameters", { { "type", "object" }, { "required", Json::array ({ "name", "arguments_json" }) }, { "properties", {
              { "name", { { "type", "string" }, { "description", "The command's name, exactly as listed in the instructions." } } },
              { "arguments_json", { { "type", "string" }, { "description", "The command's arguments as a JSON object in a string. Use {} for none." } } } } } } } },
        { { "type", "client" }, { "name", "show_in_app" }, { "expects_response", true }, { "response_timeout_secs", 20 },
          { "description", "Opens a part of the app so the person can see it." },
          { "parameters", { { "type", "object" }, { "required", Json::array ({ "place" }) }, { "properties", {
              { "place", { { "type", "string" }, { "description", "One of: settings, export, claude." } } } } } } } } });
}

const std::vector<Attempt>& attempts() {
    static const std::vector<Attempt> list = [] {
        const std::vector<std::string> european { "es", "fr", "de", "pt", "it", "ja", "ko", "zh", "ar", "ru", "id", "tr", "nl", "pl" };
        auto with = [&] (std::vector<std::string> a) { a.insert (a.end(), european.begin(), european.end()); return a; };
        const std::vector<std::string> indian { "hi", "bn", "ta", "te", "mr", "gu", "kn", "ml", "pa", "ur" };
        return std::vector<Attempt> { { "eleven_v4_turbo", with (indian) }, { "eleven_v3_conversational", with (indian) },
                                      { "eleven_v3_conversational", with ({ "hi", "bn", "ta" }) }, { "eleven_flash_v2", with ({ "hi", "ta" }) } };
    }();
    return list;
}

Json conversationConfig (const Settings& s, const Attempt& a, const std::vector<std::string>& tools) {
    Json tts = { { "model_id", a.model }, { "agent_output_audio_format", "pcm_16000" } };
    auto voice = pref (s, "voiceAgentVoice");
    if (! voice.empty()) tts["voice_id"] = voice;
    Json presets = Json::object();
    for (auto& l : a.languages) presets[l] = { { "overrides", Json::object() } };
    return { { "agent", { { "first_message", "Hi. What would you like to do?" }, { "language", "en" },
                          { "prompt", { { "prompt", prompt (s) }, { "tool_ids", tools },
                                        { "built_in_tools", { { "language_detection", { { "type", "system" }, { "name", "language_detection" }, { "description", "" },
                                                                                       { "params", { { "system_tool_type", "language_detection" } } } } } } } } } } },
             { "tts", tts },
             { "asr", { { "user_input_audio_format", "pcm_16000" } } },
             { "language_presets", presets } };
}

net::Request request (const std::string& key, const std::string& method, const std::string& path, const Json* body) {
    net::Request r;
    r.method = method;
    r.url = "https://api.elevenlabs.io" + path;
    r.timeout = 60;
    r.headers.push_back ({ "xi-api-key", key });
    if (body) {
        r.headers.push_back ({ "Content-Type", "application/json" });
        r.body = body->dump (-1, ' ', false, Json::error_handler_t::replace);
    }
    return r;
}

Json send (const std::string& key, const std::string& method, const std::string& path, const Json* body) {
    auto res = net::send (request (key, method, path, body));
    if (res.status == 0) throw ServiceError (res.error.empty() ? "No response from ElevenLabs." : res.error);
    if (res.status < 200 || res.status >= 300) {
        if (res.status == 401 || res.status == 403)
            throw ServiceError ("This ElevenLabs key is not allowed to use agents. In ElevenLabs, give the key access to Agents (ElevenAgents) and try again.");
        throw ServiceError ("ElevenLabs agents: " + std::to_string (res.status) + " " + res.body.substr (0, 400));
    }
    auto j = res.json();
    return j.is_object() ? j : Json::object();
}

std::string agentID (const std::string& key, Settings& d) {
    const auto sig = signature (d);
    if (auto id = pref (d, "voiceAgentID"); ! id.empty() && pref (d, "voiceAgentSignature") == sig) return id;
    // The two tools have not changed since they were first made, so they are kept: no copies pile up on the account.
    auto tools = splitIDs (pref (d, "voiceToolIDs"));
    auto specs = toolSpecs();
    if (tools.size() != specs.size()) tools.clear();
    for (size_t i = tools.size(); i < specs.size(); ++i) {
        Json body = { { "tool_config", specs[i] } };
        auto made = send (key, "POST", "/v1/convai/tools", &body);
        if (! made.contains ("id") || ! made["id"].is_string()) throw ServiceError ("ElevenLabs did not return a tool id.");
        tools.push_back (made["id"].get<std::string>());
    }
    std::string joined;
    for (auto& t : tools) joined += (joined.empty() ? "" : ",") + t;
    d.set ("voiceToolIDs", joined);
    std::string lastError = "The helper could not be set up.";
    for (auto& a : attempts()) {
        Json config = conversationConfig (d, a, tools);
        try {
            std::string id;
            if (auto old = pref (d, "voiceAgentID"); ! old.empty()) {
                try {
                    Json body = { { "conversation_config", config } };
                    send (key, "PATCH", "/v1/convai/agents/" + old, &body);
                    id = old;
                } catch (const ServiceError& e) {
                    // Deleted on the website: made again below.
                    if (std::string (e.what()).find (" 404 ") == std::string::npos) throw;
                    d.remove ("voiceAgentID");
                }
            }
            if (id.empty()) {
                Json body = { { "name", "momolay helper" }, { "conversation_config", config } };
                auto made = send (key, "POST", "/v1/convai/agents/create", &body);
                if (! made.contains ("agent_id") || ! made["agent_id"].is_string()) throw ServiceError ("ElevenLabs did not return an agent id.");
                id = made["agent_id"].get<std::string>();
            }
            d.set ("voiceAgentID", id);
            d.set ("voiceAgentSignature", sig);
            const bool bengali = std::find (a.languages.begin(), a.languages.end(), "bn") != a.languages.end();
            d.set ("voiceAgentSetup", a.model + " \xc2\xb7 " + (bengali ? "Bengali on" : "no Bengali"));
            d.save();
            return id;
        } catch (const std::exception& e) { lastError = e.what(); }
    }
    throw ServiceError (lastError);
}

std::string signedURL (const std::string& key, const std::string& agent) {
    auto j = send (key, "GET", "/v1/convai/conversation/get-signed-url?agent_id=" + net::encode (agent));
    if (! j.contains ("signed_url") || ! j["signed_url"].is_string()) throw ServiceError ("ElevenLabs did not return a link to the agent.");
    return j["signed_url"].get<std::string>();
}

// MARK: - The interface (VoiceControl.swift)

namespace {
const char* toolName (Tool t) {
    switch (t) {
        case Tool::pointer: return "pointer"; case Tool::scissors: return "scissors"; case Tool::mute: return "mute"; case Tool::solo: return "solo";
        case Tool::marquee: return "marquee"; case Tool::gain: return "gain"; case Tool::fade: return "fade";
    }
    return "pointer";
}
const char* modeName (EditMode m) { return m == EditMode::slip ? "slip" : m == EditMode::grid ? "grid" : "snap"; }
double r2 (double v) { return std::round (v * 100) / 100; }
}

std::optional<Json> interface (const std::string& name, const Json& a, Store& store) {
    auto num = [&] (const char* k) { return cmd::num (a, k); };
    if (name == "look") {
        auto& p = store.project;
        Json tracks = Json::array(), scenes = Json::array();
        for (auto& t : p.tracks) tracks.push_back (t.name);
        for (auto& s : p.scenes) scenes.push_back (s.name);
        Json out = { { "playhead_seconds", r2 (store.playhead()) }, { "film_length_seconds", r2 (p.duration) }, { "zoom", r2 (store.zoom) },
                     { "tool", toolName (store.tool) }, { "edit_mode", modeName (store.editMode) },
                     { "listening_as", store.monitor == MonitorMode::stereo ? "stereo" : "spatial" }, { "session_format", title (p.format()) },
                     { "tracks", tracks }, { "scenes", scenes } };
        auto& sel = store.selection;
        using K = Selection::Kind;
        if (sel.kind == K::clip) {
            if (auto l = p.locateClip (sel.id))
                out["selected"] = { { "clip", sel.id }, { "on_track", p.tracks[(size_t) l->first].name }, { "starts_at", r2 (p.tracks[(size_t) l->first].clips[(size_t) l->second].start) } };
        } else if (sel.kind == K::track) {
            int i = p.trackIndex (sel.id);
            out["selected"] = { { "track", i >= 0 ? p.tracks[(size_t) i].name : std::string() } };
        } else if (sel.kind == K::scene) {
            std::string n;
            for (auto& s : p.scenes) if (s.id == sel.id) n = s.name;
            out["selected"] = { { "scene", n } };
        } else if (sel.kind == K::space) out["selected"] = "a space";
        else if (sel.kind == K::group) out["selected"] = "a group of tracks";
        else out["selected"] = "nothing";
        Json open = Json::array();
        if (store.showSettings) open.push_back ("settings");
        if (store.showExport) open.push_back ("export");
        if (store.showClaude) open.push_back ("claude");
        if (sel.kind != K::none && ! store.showClaude) open.push_back ("side_panel");
        out["open"] = open;
        return out;
    }
    if (name == "zoom") {
        double z = store.zoom;
        if (auto l = num ("level")) z = *l;
        else {
            auto d = lowerTrim (a, "direction");
            if (d.empty() || d == "in") z *= 2;
            else if (d == "out") z /= 2;
            else if (d == "fit") z = 1;
            else throw ServiceError ("direction must be in, out or fit.");
        }
        store.zoom = std::clamp (z, 1.0, 40.0);
        store.changed();
        return Json { { "ok", true }, { "zoom", store.zoom } };
    }
    if (name == "show") {
        auto place = lowerTrim (a, "place");
        if (place == "settings") store.showSettings = true;
        else if (place == "export") store.showExport = true;
        else if (place == "claude") store.showClaude = true;
        else throw ServiceError ("place must be settings, export or claude.");
        store.changed();
        return Json { { "ok", true } };
    }
    if (name == "close") {
        auto place = lowerTrim (a, "place");
        if (place.empty()) place = "all";
        const bool all = place == "all";
        if (all || place == "settings") store.showSettings = false;
        if (all || place == "export") store.showExport = false;
        if (all || place == "claude") store.showClaude = false;
        if (all || place == "side_panel" || place == "session") store.selection = Selection::none();
        store.changed();
        return Json { { "ok", true } };
    }
    if (name == "set_tool") {
        auto want = lowerTrim (a, "tool");
        for (auto t : { Tool::pointer, Tool::scissors, Tool::mute, Tool::solo, Tool::marquee, Tool::gain, Tool::fade })
            if (want == toolName (t)) { store.tool = t; store.changed(); return Json { { "ok", true }, { "tool", want } }; }
        throw ServiceError ("tool must be one of: pointer, scissors, mute, solo, marquee, gain, fade");
    }
    if (name == "set_edit_mode") {
        auto want = lowerTrim (a, "mode");
        for (auto m : { EditMode::slip, EditMode::snap, EditMode::grid })
            if (want == modeName (m)) { store.editMode = m; store.changed(); return Json { { "ok", true }, { "mode", want } }; }
        throw ServiceError ("mode must be slip, snap or grid.");
    }
    if (name == "undo") { if (! store.canUndo()) throw ServiceError ("There is nothing to undo."); store.undo(); return Json { { "ok", true } }; }
    if (name == "redo") { if (! store.canRedo()) throw ServiceError ("There is nothing to redo."); store.redo(); return Json { { "ok", true } }; }
    if (name == "set_helper_voice") {
        auto& d = store.settings();
        auto want = a.is_object() && a.contains ("voice") && a["voice"].is_string() ? trim (a["voice"].get<std::string>()) : std::string();
        if (want.empty()) {
            auto n = d.string ("voiceAgentVoiceName", "");
            return Json { { "current", n.empty() ? std::string ("the ElevenLabs default") : n }, { "note", "Use list_voices to see the voices, then pass one's id." } };
        }
        if (lower (want) == "default") { d.remove ("voiceAgentVoice"); d.remove ("voiceAgentVoiceName"); }
        else { d.set ("voiceAgentVoice", want); d.set ("voiceAgentVoiceName", want); }
        d.save();
        return Json { { "ok", true }, { "voice", want }, { "note", "Applies when the helper is next started." } };
    }
    if (name == "scroll" || name == "menu" || name == "switch_cut")
        throw ServiceError (name + " is not available in momolay yet. Use look, show, focus or transport instead.");
    return std::nullopt;
}

std::pair<std::string, bool> run (Store& store, Commands& commands, const std::string& tool, const Json& params) {
    try {
        if (tool == "run_command") {
            const auto name = params.value ("name", std::string());
            Json args = Json::object();
            try { args = Json::parse (params.value ("arguments_json", std::string ("{}"))); } catch (...) {}
            if (! args.is_object()) args = Json::object();
            std::optional<Json> ui;
            cmd::onUi ([&] { ui = interface (name, args, store); });
            Json json;
            if (ui) json = *ui;
            else {
                bool known = false;
                for (auto& t : Commands::tools()) if (t.value ("name", "") == name) known = true;
                if (! known) throw ServiceError ("There is no command called " + name + ". Use look to see what is on screen.");
                json = commands.call (name, args).json;
            }
            auto text = json.dump (-1, ' ', false, Json::error_handler_t::replace);
            return { text.substr (0, 12000), false };
        }
        if (tool == "show_in_app") {
            Json a = { { "place", params.value ("place", std::string()) } };
            cmd::onUi ([&] { interface ("show", a, store); });
            return { "{\"ok\":true}", false };
        }
        throw ServiceError ("Unknown tool.");
    } catch (const std::exception& e) { return { e.what(), true }; }
}

// MARK: - The conversation's events

std::string Session::title (const Session& s) {
    if (! s.problem.empty()) return "Voice helper";
    switch (s.state) {
        case State::off: return "Voice helper";
        case State::connecting: return "Connecting";
        case State::listening: return "Listening";
        case State::speaking: return "Speaking";
        case State::working: return "Working: " + s.working;
    }
    return "Voice helper";
}

std::vector<std::string> Session::handle (const Json& e, double now) {
    std::vector<std::string> out;
    if (! e.is_object()) return out;
    const auto type = e.value ("type", std::string());
    auto obj = [&] (const char* k) -> const Json& { static const Json none = Json::object(); return e.contains (k) && e[k].is_object() ? e[k] : none; };
    if (type == "ping") {
        auto& p = obj ("ping_event");
        if (p.contains ("event_id")) out.push_back (Json ({ { "type", "pong" }, { "event_id", p["event_id"] } }).dump());
    } else if (type == "audio") {
        auto& a = obj ("audio_event");
        const int number = a.contains ("event_id") && a["event_id"].is_number_integer() ? a["event_id"].get<int>() : INT_MAX;
        if (number > cutBelow && now > deafUntil && a.contains ("audio_base_64") && a["audio_base_64"].is_string()) {
            state = State::speaking;
            if (play) play (a["audio_base_64"].get<std::string>());
        }
    } else if (type == "interruption") {
        // The service heard the person start talking: stop mid-word, and ignore what is left of that answer.
        auto& i = obj ("interruption_event");
        if (i.contains ("event_id") && i["event_id"].is_number_integer()) cutBelow = std::max (cutBelow, i["event_id"].get<int>());
        preroll.clear();
        deafUntil = 0;
        state = State::listening;
    } else if (type == "user_transcript") {
        deafUntil = 0;
        auto& u = obj ("user_transcription_event");
        if (u.contains ("user_transcript") && u["user_transcript"].is_string()) heard = u["user_transcript"].get<std::string>();
    } else if (type == "agent_response") {
        auto& r = obj ("agent_response_event");
        if (r.contains ("agent_response") && r["agent_response"].is_string()) said = r["agent_response"].get<std::string>();
    } else if (type == "agent_response_correction") {
        auto& r = obj ("agent_response_correction_event");
        if (r.contains ("corrected_agent_response") && r["corrected_agent_response"].is_string()) said = r["corrected_agent_response"].get<std::string>();
    } else if (type == "client_tool_call") {
        auto& c = obj ("client_tool_call");
        auto id = c.value ("tool_call_id", std::string()), tool = c.value ("tool_name", std::string());
        if (id.empty() || tool.empty() || ! runTool) return out;
        const Json params = c.contains ("parameters") && c["parameters"].is_object() ? c["parameters"] : Json::object();
        if (tool == "run_command") {
            working = params.value ("name", std::string());
            for (auto& ch : working) if (ch == '_') ch = ' ';
            state = State::working;
        }
        auto [result, failed] = runTool (tool, params);
        if (state == State::working) state = State::listening;
        out.push_back (Json ({ { "type", "client_tool_result" }, { "tool_call_id", id }, { "result", result }, { "is_error", failed } }).dump());
    }
    return out;
}

std::vector<std::string> Session::microphone (const std::string& chunk, float level, double now) {
    auto audio = [] (const std::string& c) { return Json ({ { "user_audio_chunk", c } }).dump(); };
    if (state != State::speaking) {
        if (now <= quietUntil) return {};
        if (noise == 0 || level < noise * 2) noise = noise == 0 ? level : noise * 0.95f + level * 0.05f;
        return { audio (chunk) };
    }
    preroll.push_back (chunk);
    if (preroll.size() > 14) preroll.erase (preroll.begin());
    // There is no echo canceller: the helper's own voice coming back is told apart from the person by level.
    const float limit = std::max ({ 0.012f, noise * 4, echoGain * playLevel * 3 });
    if (learned >= 8 && level > limit) {
        if (++over >= 3) return interrupt (false, now);
    } else {
        over = 0;
        if (playLevel > 0.003f) {
            const float g = level / playLevel;
            echoGain = learned == 0 ? g : echoGain * 0.9f + g * 0.1f;
            ++learned;
        }
    }
    return {};
}

void Session::finishedSpeaking (double now) {
    if (state != State::speaking) return;
    quietUntil = now + 0.35;
    state = State::listening;
}

std::vector<std::string> Session::interrupt (bool mine, double now) {
    over = 0;
    quietUntil = 0;
    // Until the service has heard the person and moved on, what it still sends belongs to the answer cut off.
    deafUntil = mine ? 1e300 : now + 3;
    state = State::listening;
    std::vector<std::string> out;
    for (auto& c : preroll) out.push_back (Json ({ { "user_audio_chunk", c } }).dump());
    preroll.clear();
    return out;
}

} // namespace mt::VoiceHelper
