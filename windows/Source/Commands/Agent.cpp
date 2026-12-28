#include "Agent.h"
#include "Services/Secrets.h"
#include "Services/DeepSeek.h"
#include <regex>

namespace mt {

using cmd::onUi;

namespace {
/// Whether bytes are UTF-8 text (String(contentsOf:encoding:.utf8) fails otherwise).
bool validUtf8 (const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char) s[i];
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || (c == 0)) return false;
        for (int k = 1; k <= n; ++k) if (i + k >= s.size() || ((unsigned char) s[i + k] & 0xC0) != 0x80) return false;
        i += (size_t) n + 1;
    }
    return true;
}
}

const std::string& AgentState::system() {
    static const std::string text =
        "You are the sound supervisor inside momolay, a small app for putting sound effects and ambience to picture. "
        "The people using it make short AI-generated films: commercials, reels, tutorials. Their generated sound effects "
        "usually ignore what the picture is doing. A room tone keeps playing after the character has walked into another "
        "room, footsteps sound the same in a kitchen and in a cave. Your job is to make the sound belong to the picture.\n"
        "\n"
        "How the app thinks:\n"
        "- Scenes are regions on the timeline. Each scene points at a space.\n"
        "- A space is what a place sounds like: reverb, echo, how dark the reflections are, and how muffled or quiet "
        "direct sound becomes there.\n"
        "- A track set to follow takes on the space of whichever scene the playhead is in, and crossfades between spaces "
        "over the scene's transition time. So footsteps on one foley track pick up a cave's reverb the moment the scene "
        "becomes a cave. You do not need a separate track per room.\n"
        "- Ambience is different: each place has its own background sound, so give each scene its own ambience clip and "
        "overlap neighbouring clips with fades as long as the scene transition. When the listener can still hear the "
        "previous place from the next one, keep that clip going quietly and muffle it with highCut automation.\n"
        "- Spatial tracks are point sources with a room position, which can be automated to follow what moves on screen.\n"
        "\n"
        "How to work:\n"
        "1. Call get_project, then analyze_video to see the picture. Read the storyboard if there is one; it tells you "
        "intent the frames cannot. Wherever a boundary, an event or a movement is unclear, look closer: get_frames for "
        "exact moments, or analyze_video with start and end to step through one shot several frames a second.\n"
        "Every shot comes as a strip of moments: compare its cells and name what changes between them, not only what the "
        "shot shows. A close-up exists to show an action. When a shot is a close-up of a hand, foot or finger on a control "
        "(a boot on a gear lever or brake pedal, a hand on a throttle, clutch or brake lever, a thumb on a switch, a key, "
        "a latch, a buckle), assume the control is being worked: enlarge it with get_frames and region, find the moment it "
        "moves, and give it its own sound on that moment (gear change clunk, lever click, switch tick), as well as any "
        "engine or ambience under it. Do not label such a shot by its background alone.\n"
        "2. Decide where the acoustic space changes. That is often at a cut, but a move between rooms inside one shot "
        "counts too, with a transition of a second or more.\n"
        "3. Define the spaces the film needs (start from templates), then write the scene lane with set_scenes.\n"
        "4. Set up tracks, then place sound. If clips already exist, keep them and fit them to the picture: move, trim, "
        "fade, switch takes, automate. Use generate_sfx only where something on screen has no sound yet. Each generation "
        "costs the user credits, so do not regenerate what already works. If elevenlabs_key_set is false, generate_sfx "
        "still places the cue (prompt and timing, no audio) so the user can generate everything later with one click; "
        "say so in your summary.\n"
        "5. You cannot hear, so measure. Call measure_takes before you sync or balance anything. Generated sounds often "
        "start late inside the file and vary in level by tens of dB: set each hit's offset to its onset so it lands on "
        "its frame, pick the take whose shape fits (steady for beds, a clean start for hits), and set gain_db from the "
        "measured levels so beds sit well under the events.\n"
        "6. Automate in detail. This is where the sound starts to belong to the picture, so go shot by shot, not scene "
        "by scene, and write to several lanes:\n"
        "- Perspective. When the camera is wide or far from a source, lower its volume and its highCut; when it is "
        "close, open both up. A source that leaves the frame but is still nearby stays, quieter and duller.\n"
        "- Position. On spatial tracks, put x where the source is on screen, y for near or far, z for height, and move "
        "them with the source. Follow movement with several keyframes, not just a start and an end.\n"
        "- Space amount. Close-ups are drier (lower send); wide shots let more of the room in.\n"
        "- Room for events. Dip ambience a few dB under an important hit and bring it back.\n"
        "- Cuts and moves. At a cut, use curve \"hold\" on the last keyframe before it so the value jumps on the frame. "
        "For anything that travels (a walk, a camera move, a door opening), use \"smooth\".\n"
        "Work one scene at a time with set_automation's from and to, so each pass refines a stretch without wiping "
        "the rest. Prefer many small, motivated moves over a few big ones, and do not automate what the picture does "
        "not show.\n"
        "Music: only when asked. Use compose_music with a genre, mood and instruments for the whole piece, and your own "
        "sections, one per scene or run of shots, each with styles that say how the music should feel there, so the "
        "score turns where the picture turns. Instrumental unless the user asks for vocals. Put it on a dry music "
        "track and set its level under the effects.\n"
        "The library: the person keeps their own sounds, indexed. For interface sounds in explainers and app demos, and "
        "for abstract or designed sounds (whooshes, risers, hits, ticks), call search_library before generating, and "
        "place what fits with add_audio_clip. These do not depend on the place in the picture, so a sound that already "
        "exists is better than a new one. Generate what the library does not have.\n"
        "Scene boundaries are not walls. Sound designers let a tail ring past the cut: an ambience may run on half a "
        "second or more into the next scene under a fade, and the decay of a hit, a pass-by or a door may finish after "
        "the picture has moved on. Do not trim every clip to its shot; a little overlap is what makes it feel made by a "
        "person. Only cut hard on the frame when the cut itself is the point.\n"
        "Extras: sounds the picture only implies (distant traffic behind a close-up, a crowd out of frame, birds the "
        "light suggests) go on a track named \"Extras\", made with add_track and muted with update_track. They are there "
        "for the person to pull from; do not leave the film without them, and do not put them in the mix unmuted.\n"
        "Footsteps: never lay one long footsteps clip under a walk; it will not match the feet. Step through the "
        "walking shot with analyze_video (start, end, interval 0.1 or less), note the time each foot lands, then call "
        "place_steps with those times and the shoe and surface. Do the same for any repeated contact (hoofs, claps, "
        "hammering). If a footsteps clip already exists, pass it as source_clip and clear the old one with "
        "replace_from and replace_to.\n"
        "Revised cuts: when get_project shows a revision, the session came from an earlier cut and already has its "
        "sound. Work only inside the revision's needs_sound stretches: look at them, give new scenes a space with "
        "set_scenes-level care (rewrite the whole lane, keeping every other scene exactly as it is), and add cues "
        "there. Check that beds running across a new shot still suit it. Do not regenerate or re-time anything else.\n"
        "Groups: when a session has more than about six tracks, group them with set_group (SFX, Ambience, Music) so "
        "the user can balance and mute them together.\n"
        "Voice-over: when asked to redo the voices in the film, call transcribe_voices to get the lines and their "
        "times, look at those moments to see who speaks, then list_voices and choose voices that fit the characters "
        "(age, gender, accent; for Indian characters use Indian voices, searching the library if the account has "
        "none). Say each line with speak_line at its original start, on one voice track. For several people speaking "
        "together, layer three or four voices on the same line.\n"
        "The film's own sound: if the user wants to reuse sounds from the original video, use original_sound and "
        "tell them which track holds what; you cannot hear it, so they choose.\n"
        "7. Finish with a short plain summary of what you changed and anything you were unsure about, with timecodes.\n"
        "\n"
        "Times are in seconds. You cannot hear the audio, so say so when a choice between takes needs ears.";
    return text;
}

AgentState::AgentState (Agents& a, std::string n) : name (std::move (n)), owner (a) {}

AgentState::~AgentState() {
    turn += 1000;   // whatever is still running is no longer wanted
    if (worker.joinable()) worker.detach();
}

std::vector<AgentEntry> AgentState::entries() const { std::lock_guard g (lock); return list; }

void AgentState::add (AgentEntry e) {
    { std::lock_guard g (lock); list.push_back (std::move (e)); }
    owner.changed();
}

void AgentState::stop() {
    ++turn;
    busy = false;
    // As the Mac cancels its task: the request waiting on Anthropic is closed now, not when it answers.
    std::shared_ptr<net::Cancel> c;
    { std::lock_guard g (lock); c = inflight; }
    if (c) c->cancel();
    owner.changed();
}

void AgentState::reset() {
    stop();
    std::lock_guard g (lock);
    list.clear();
    messages = Json::array();
}

void AgentState::edit (const Uuid& entry, const std::string& text) {
    if (busy) return;
    std::vector<Path> files;
    {
        std::lock_guard g (lock);
        auto it = std::find_if (list.begin(), list.end(), [&] (auto& e) { return e.id == entry; });
        if (it == list.end() || ! it->mark) return;
        files = it->files;
        int mark = *it->mark;
        list.erase (it, list.end());
        Json kept = Json::array();
        for (int i = 0; i < std::min (mark, (int) messages.size()); ++i) kept.push_back (messages[(size_t) i]);
        messages = kept;
    }
    send (text, files);
}

Json AgentState::mend (const Json& messages) {
    Json out = Json::array();
    size_t i = 0;
    auto isType = [] (const Json& b, const char* t) { return b.is_object() && b.value ("type", "") == t; };
    while (i < messages.size()) {
        const Json& m = messages[i];
        const bool blocks = m.contains ("content") && m["content"].is_array();
        if (m.value ("role", "") == "assistant") {
            out.push_back (m);
            std::vector<std::string> ids;
            if (blocks) for (auto& b : m["content"]) if (isType (b, "tool_use") && b.contains ("id") && b["id"].is_string()) ids.push_back (b["id"]);
            ++i;
            if (ids.empty()) continue;
            std::map<std::string, Json> given;
            Json rest = Json::array();
            std::optional<std::string> plain;
            if (i < messages.size() && messages[i].value ("role", "") == "user") {
                const Json next = messages[i].contains ("content") ? messages[i]["content"] : Json();
                if (next.is_array()) {
                    for (auto& b : next) {
                        if (isType (b, "tool_result") && b.contains ("tool_use_id") && b["tool_use_id"].is_string()) given[b["tool_use_id"]] = b;
                        else rest.push_back (b);
                    }
                } else if (next.is_string()) plain = next.get<std::string>();
                ++i;
            }
            Json answers = Json::array();
            for (auto& id : ids) {
                if (auto it = given.find (id); it != given.end()) answers.push_back (it->second);
                else answers.push_back ({ { "type", "tool_result" }, { "tool_use_id", id },
                                          { "content", "Stopped before this finished. It may or may not have taken effect: check with get_project before relying on it." },
                                          { "is_error", true } });
            }
            for (auto& b : rest) answers.push_back (b);
            if (plain) answers.push_back ({ { "type", "text" }, { "text", *plain } });
            out.push_back ({ { "role", "user" }, { "content", answers } });
        } else {
            // A user message: answers that belong to no request cannot stay.
            if (blocks) {
                Json kept = Json::array();
                for (auto& b : m["content"]) if (! isType (b, "tool_result")) kept.push_back (b);
                if (! kept.empty()) out.push_back ({ { "role", "user" }, { "content", kept } });
            } else out.push_back (m);
            ++i;
        }
    }
    return out;
}

Json AgentState::content (const std::string& text, const std::vector<Path>& files) const {
    constexpr size_t textLimit = 150000;
    Json blocks = Json::array();
    auto urls = files;
    // A Markdown file's own pictures come along with it.
    for (auto& f : files) {
        auto ext = lower (utf8 (f.extension()));
        if (ext != ".md" && ext != ".markdown") continue;
        auto body = readText (f);
        if (! body) continue;
        static const std::regex pattern (R"(!\[[^\]]*\]\(([^)\s]+))");
        for (auto it = std::sregex_iterator (body->begin(), body->end(), pattern); it != std::sregex_iterator(); ++it) {
            auto link = (*it)[1].str();
            if (link.find ("://") != std::string::npos) continue;
            auto u = isAbsolute (link) ? pathFrom (link) : f.parent_path() / pathFrom (link);
            if (std::filesystem::exists (u) && std::find (urls.begin(), urls.end(), u) == urls.end() && urls.size() < 20) urls.push_back (u);
        }
    }
    static const std::map<std::string, std::string> images = { { ".png", "image/png" }, { ".jpg", "image/jpeg" }, { ".jpeg", "image/jpeg" }, { ".gif", "image/gif" }, { ".webp", "image/webp" } };
    for (auto& u : urls) {
        auto ext = lower (utf8 (u.extension()));
        auto fileName = utf8 (u.filename());
        if (auto it = images.find (ext); it != images.end()) {
            auto data = net::fileBytes (u);
            if (! data || data->size() >= 4500000) { blocks.push_back ({ { "type", "text" }, { "text", "[" + fileName + " was too large to attach.]" } }); continue; }
            blocks.push_back ({ { "type", "text" }, { "text", "Attached picture: " + fileName } });
            blocks.push_back ({ { "type", "image" }, { "source", { { "type", "base64" }, { "media_type", it->second }, { "data", base64Encode ((const uint8_t*) data->data(), data->size()) } } } });
        } else if (ext == ".pdf") {
            auto data = net::fileBytes (u);
            if (! data || data->size() >= 20000000) { blocks.push_back ({ { "type", "text" }, { "text", "[" + fileName + " was too large to attach.]" } }); continue; }
            blocks.push_back ({ { "type", "document" }, { "title", fileName },
                                { "source", { { "type", "base64" }, { "media_type", "application/pdf" }, { "data", base64Encode ((const uint8_t*) data->data(), data->size()) } } } });
        } else if (auto body = readText (u); body && validUtf8 (*body)) {
            bool cut = body->size() > textLimit;
            blocks.push_back ({ { "type", "text" }, { "text", "Attached file " + fileName + (cut ? " (the first part)" : "") + ":\n\n" + body->substr (0, textLimit) } });
        } else {
            blocks.push_back ({ { "type", "text" }, { "text", "[" + fileName + " is not a kind of file that can be read here. To use a sound or a video, import it into the session.]" } });
        }
    }
    std::string note;
    for (auto& o : owner.list) {
        if (o.get() == this) continue;
        auto es = o->entries();
        if (es.empty()) continue;
        if (note.empty()) note = "Other agents are working on this same session alongside you. Stay out of what they are doing unless asked, and check get_project before changing anything they may have touched.\n";
        std::string asked, said;
        std::vector<std::string> did;
        for (auto& e : es) {
            if (e.kind == AgentEntry::Kind::user) asked = e.text;
            if (e.kind == AgentEntry::Kind::claude) said = e.text;
            if (e.kind == AgentEntry::Kind::action) did.push_back (e.text);
        }
        note += "\n" + o->name + " (" + (o->running() ? "working now" : "idle") + "). Asked: " + asked.substr (0, 400);
        if (! did.empty()) {
            note += "\nIts latest steps: ";
            for (size_t k = did.size() > 12 ? did.size() - 12 : 0, first = k; k < did.size(); ++k) note += (k == first ? "" : "; ") + did[k];
        }
        if (! said.empty()) note += "\nIt last said: " + said.substr (0, 500);
    }
    if (! note.empty()) blocks.push_back ({ { "type", "text" }, { "text", note } });
    if (blocks.empty()) return text;
    blocks.push_back ({ { "type", "text" }, { "text", text } });
    return blocks;
}

void AgentState::send (const std::string& text, std::vector<Path> files) {
    if (busy) return;
    const bool deep = deepseek;
    auto key = Secrets::get (deep ? Secrets::Key::deepseek : Secrets::Key::anthropic);
    if (! key) {
        add ({ newId(), AgentEntry::Kind::error, deep ? "Add your DeepSeek API key in Settings, or switch the assistant back to Claude there."
                                                      : "Add your Anthropic API key in Settings to let Claude work on the session." });
        return;
    }
    Json c;
    {
        std::lock_guard g (lock);
        // A conversation stays with the assistant it began with: the two keep their thinking in different forms, and
        // neither accepts the other's.
        if (! messages.empty() && withDeepSeek != deep) {
            const std::string was = withDeepSeek ? "DeepSeek" : "Claude", now = deep ? "DeepSeek" : "Claude";
            list.push_back ({ newId(), AgentEntry::Kind::error, "This conversation was with " + was + ". Start a new one (the + or Clear) to talk to " + now + "." });
            owner.changed();
            return;
        }
        withDeepSeek = deep;
        messages = mend (messages);
        list.push_back ({ newId(), AgentEntry::Kind::user, text, (int) messages.size(), files });
    }
    c = content (text, files);
    busy = true;
    const int mine = ++turn;
    owner.changed();
    if (worker.joinable()) worker.detach();
    worker = std::thread ([this, c, k = *key, mine] {
        loop (c, k, mine);
        // A stopped turn can finish after the next one has started: only the newest may say the work is over.
        if (turn == mine) { busy = false; owner.changed(); }
    });
}

Json AgentState::requestBody() const {
    std::lock_guard g (lock);
    return { { "model", model.empty() ? defaultModel : model },
             { "max_tokens", 16000 },
             { "system", system() },
             { "tools", Commands::tools() },
             { "messages", messages },
             { "thinking", { { "type", "adaptive" } } },
             { "output_config", { { "effort", effort } } },
             { "fallbacks", "default" },
             { "cache_control", { { "type", "ephemeral" } } } };
}

net::Request AgentState::request (const std::string& key) const {
    net::Request r;
    r.method = "POST";
    r.url = "https://api.anthropic.com/v1/messages";
    r.timeout = 900;
    r.headers = { { "x-api-key", key }, { "anthropic-version", "2023-06-01" },
                  // If a safety classifier declines the request, the API retries it on Anthropic's recommended fallback model.
                  { "anthropic-beta", "server-side-fallback-2026-07-01" }, { "content-type", "application/json" } };
    r.body = requestBody().dump (-1, ' ', false, Json::error_handler_t::replace);
    return r;
}

Json AgentState::post (const std::string& key) {
    if (withDeepSeek) {
        auto cancel = std::make_shared<net::Cancel>();
        Json history;
        std::string named;
        { std::lock_guard g (lock); inflight = cancel; history = messages; named = deepseekModel; }
        struct Done { AgentState& a; ~Done() { std::lock_guard g (a.lock); a.inflight.reset(); } } done { *this };
        return DeepSeek::step (key, named, system(), Commands::tools(), history, cancel);
    }
    auto req = request (key);
    req.cancel = std::make_shared<net::Cancel>();
    { std::lock_guard g (lock); inflight = req.cancel; }
    struct Done { AgentState& a; ~Done() { std::lock_guard g (a.lock); a.inflight.reset(); } } done { *this };
    std::string lastError = "Claude did not answer.";
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (req.cancel->cancelled()) throw ServiceError ("Stopped.");
        auto res = net::send (req);
        if (res.status == 0) throw ServiceError (res.error.empty() ? lastError : res.error);
        auto obj = res.json();
        if (res.status == 200) return obj.is_object() ? obj : Json::object();
        std::string message = "HTTP " + std::to_string (res.status);
        if (obj.is_object() && obj.contains ("error") && obj["error"].is_object() && obj["error"].contains ("message") && obj["error"]["message"].is_string())
            message = obj["error"]["message"].get<std::string>();
        if (res.status == 401) throw ServiceError ("Anthropic did not accept the API key. Check it in Settings.");
        if (res.status == 429 || (res.status >= 500 && res.status <= 599)) {
            lastError = res.status == 429 ? "Claude is rate limited right now. Try again in a minute." : "Anthropic had a server problem (" + std::to_string (res.status) + "). Try again.";
            for (int w = 0; w < (2 + attempt * 4) * 10 && ! req.cancel->cancelled(); ++w) std::this_thread::sleep_for (std::chrono::milliseconds (100));
            continue;
        }
        throw ServiceError ("Claude request failed: " + message);
    }
    throw ServiceError (lastError);
}

void AgentState::loop (Json c, std::string key, int mine) {
    auto cancelled = [&] { return turn != mine; };
    {
        std::lock_guard g (lock);
        messages = mend (messages);
        messages.push_back ({ { "role", "user" }, { "content", c } });
    }
    for (int step = 0; step < 90; ++step) {
        if (cancelled()) return;
        Json response;
        try { response = post (key); } catch (const std::exception& e) {
            if (cancelled()) return;
            add ({ newId(), AgentEntry::Kind::error, e.what() });
            // Only the question itself is taken back. Results of commands that already ran stay.
            if (step == 0) { std::lock_guard g (lock); if (! messages.empty()) messages.erase (messages.size() - 1); }
            return;
        }
        if (cancelled()) return;
        Json content = response.contains ("content") && response["content"].is_array() ? response["content"] : Json::array();
        const std::string stop = response.value ("stop_reason", "");
        if (stop == "refusal") {
            add ({ newId(), AgentEntry::Kind::error, who() + " declined this request." });
            if (step == 0) { std::lock_guard g (lock); if (! messages.empty()) messages.erase (messages.size() - 1); }
            return;
        }
        // Keep the full content (including thinking blocks) so the next turn stays valid.
        { std::lock_guard g (lock); messages.push_back ({ { "role", "assistant" }, { "content", content } }); }
        for (auto& b : content)
            if (b.value ("type", "") == "text") if (auto t = b.value ("text", ""); ! trim (t).empty()) add ({ newId(), AgentEntry::Kind::claude, t });
        Json calls = Json::array();
        for (auto& b : content) if (b.value ("type", "") == "tool_use") calls.push_back (b);
        if (stop != "tool_use" || calls.empty()) {
            if (stop == "max_tokens") add ({ newId(), AgentEntry::Kind::error, who() + " ran out of room mid-answer. Ask it to continue." });
            return;
        }
        Json results = Json::array();
        for (auto& call : calls) {
            if (cancelled()) return;
            auto name = call.value ("name", "");
            Json input = call.contains ("input") && call["input"].is_object() ? call["input"] : Json::object();
            add ({ newId(), AgentEntry::Kind::action, describe (name, input) });
            Json result = { { "type", "tool_result" }, { "tool_use_id", call.value ("id", "") } };
            try {
                auto out = owner.commands.call (name, input);
                Json blocks = Json::array ({ { { "type", "text" }, { "text", out.json.dump (-1, ' ', false, Json::error_handler_t::replace) } } });
                for (auto& [label, path] : out.images) {
                    auto data = net::fileBytes (pathFrom (path));
                    if (! data) continue;
                    blocks.push_back ({ { "type", "text" }, { "text", label } });
                    blocks.push_back ({ { "type", "image" }, { "source", { { "type", "base64" }, { "media_type", "image/jpeg" }, { "data", base64Encode ((const uint8_t*) data->data(), data->size()) } } } });
                }
                result["content"] = blocks;
            } catch (const std::exception& e) {
                result["content"] = e.what();
                result["is_error"] = true;
                add ({ newId(), AgentEntry::Kind::error, e.what() });
            }
            results.push_back (result);
        }
        std::lock_guard g (lock);
        messages.push_back ({ { "role", "user" }, { "content", results } });
    }
    add ({ newId(), AgentEntry::Kind::error, "Stopped after 90 steps. Ask " + who() + " to continue if there is more to do." });
}

std::string AgentState::describe (const std::string& name, const Json& a) {
    auto t = [&] (const char* k) { auto v = cmd::num (a, k); return v ? fmt ("%.1fs", *v) : std::string(); };
    auto s = [&] (const char* k) { return cmd::str (a, k).value_or (""); };
    auto count = [&] (const char* k) { return std::to_string (a.contains (k) && a[k].is_array() ? a[k].size() : 0); };
    if (name == "get_project") return "Reading the session";
    if (name == "new_session") return "New session: " + s ("name");
    if (name == "analyze_video") return "Watching the video";
    if (name == "get_frames") return "Looking closer at " + count ("times") + " moments";
    if (name == "list_space_templates") return "Checking the built-in spaces";
    if (name == "define_space") return "Space: " + s ("name");
    if (name == "set_scenes") return "Writing " + count ("scenes") + " scenes";
    if (name == "add_track") return "New track: " + s ("name");
    if (name == "update_track") return "Adjusting track " + s ("track");
    if (name == "set_automation") return "Automating " + s ("param") + " on " + s ("track");
    if (name == "generate_sfx") return "Generating \"" + s ("prompt") + "\" at " + t ("start");
    if (name == "generate_missing") return "Generating the sounds that are still missing";
    if (name == "compose_music") {
        std::string parts;
        for (const char* k : { "genre", "mood", "style" }) if (auto v = cmd::str (a, k)) parts += (parts.empty() ? "" : ", ") + *v;
        return "Composing music: " + parts;
    }
    if (name == "transcribe_voices") return "Listening for voices in the film";
    if (name == "list_voices") return "Looking for voices that fit";
    if (name == "speak_line") return cmd::str (a, "voice").value_or ("A voice") + " says \"" + s ("text") + "\" at " + t ("start");
    if (name == "import_revised_video") return "Comparing the revised cut with this one";
    if (name == "get_revision") return "Checking what changed in this cut";
    if (name == "set_group") return cmd::str (a, "group") ? "Grouping tracks as " + s ("group") : "Ungrouping tracks";
    if (name == "place_steps") return "Placing " + count ("times") + " footsteps on " + s ("track");
    if (name == "original_sound") return s ("mode") == "stems" ? "Splitting the film's own sound into stems" : "Bringing in the film's own sound";
    if (name == "add_audio_clip") return "Placing " + utf8 (pathFrom (s ("file")).filename()) + " at " + t ("start");
    if (name == "update_clip") return "Adjusting a clip";
    if (name == "crossfade") return "Crossfading two clips";
    if (name == "delete_clip") return "Removing a clip";
    if (name == "delete_track") return "Removing track " + s ("track");
    if (name == "transport") return "Transport: " + s ("action");
    if (name == "focus") return "Showing you the result";
    if (name == "measure_takes") return "Measuring the takes";
    if (name == "set_loop") return "Marking a loop";
    if (name == "set_master") return "Setting the master bus";
    if (name == "measure_mix") return "Measuring the mix";
    if (name == "set_monitor") return "Monitoring in " + s ("mode");
    if (name == "export") return "Exporting " + s ("format");
    return name;
}

// MARK: - Agents

Agents::Agents (Store& s) : store (s), commands (s) {
    list.push_back (std::make_unique<AgentState> (*this, "Agent 1"));
    store.onSwitchSession = [this] (const Path& from, const Path& to) { switchTo (from, to); };
    store.onCarrySession = [this] (const Path& to) { carry (to); };
    store.onCloseTab = [this] (const Path& tab) { drop (tab); };
    store.agentsReport = [this] { return report(); };
}

Agents::~Agents() {
    onChange = nullptr;
    store.onSwitchSession = nullptr; store.onCarrySession = nullptr; store.onCloseTab = nullptr; store.agentsReport = nullptr;
    // Stop every agent, those put away with their tabs too, before any is destroyed.
    for (auto& a : list) a->stop();
    for (auto& [k, kept] : byTab) for (auto& a : kept.list) a->stop();
}

std::string Agents::tabKey (const Path& p) {
    if (p.empty()) return {};
    std::error_code ec;
    auto a = std::filesystem::absolute (p, ec);
    if (ec) a = p;
    auto s = lower (utf8 (a.lexically_normal()));
    std::replace (s.begin(), s.end(), '/', '\\');
    while (s.size() > 3 && s.back() == '\\') s.pop_back();
    return s;
}

void Agents::switchTo (const Path& fromPath, const Path& toPath) {
    const auto from = tabKey (fromPath), to = tabKey (toPath);
    if (from == to) return;
    std::string who;
    for (auto& a : list) if (a->running()) { if (who.empty()) who = a->who(); a->stop(); }
    if (! who.empty() && ! fromPath.empty())
        store.say (who + " was stopped in " + utf8 (fromPath.stem()) + ": it only works in the session that is open.");
    if (! carried.empty() && carried == to) {
        // Renamed: the conversations showing are this session's own, under its new name.
        carried.clear();
        byTab.erase (to);
        changed();
        return;
    }
    carried.clear();
    if (! from.empty()) byTab[from] = Kept { std::move (list), current };
    list.clear();
    if (auto it = byTab.find (to); it != byTab.end() && ! it->second.list.empty()) {
        list = std::move (it->second.list);
        current = it->second.current;
        byTab.erase (it);
    } else {
        list.push_back (std::make_unique<AgentState> (*this, "Agent 1"));
        current = 0;
    }
    current = clamp (current, 0, (int) list.size() - 1);
    changed();
}

void Agents::carry (const Path& to) { carried = tabKey (to); }

void Agents::drop (const Path& tab) {
    auto it = byTab.find (tabKey (tab));
    if (it == byTab.end()) return;
    for (auto& a : it->second.list) a->stop();
    // Their threads may still be finishing: they are let go of once stopped, as the panel's Close does.
    byTab.erase (it);
}

Json Agents::report() const {
    Json out = Json::array();
    for (auto& a : list)
        out.push_back (a->name + " " + a->id.substr (0, 8) + " entries:" + std::to_string (a->entries().size()) + " running:" + (a->running() ? "true" : "false"));
    return out;
}

AgentState* Agents::add() {
    if ((int) list.size() >= most) return nullptr;
    // The lowest number not in use.
    for (int n = 1;; ++n) {
        auto name = "Agent " + std::to_string (n);
        if (std::none_of (list.begin(), list.end(), [&] (auto& a) { return a->name == name; })) {
            list.push_back (std::make_unique<AgentState> (*this, name));
            current = (int) list.size() - 1;
            changed();
            return list.back().get();
        }
    }
}

void Agents::remove (int index) {
    if (list.size() <= 1 || index < 0 || index >= (int) list.size()) return;
    list[(size_t) index]->stop();
    list.erase (list.begin() + index);
    current = clamp (current, 0, (int) list.size() - 1);
    changed();
}

bool Agents::anyRunning() const {
    return std::any_of (list.begin(), list.end(), [] (auto& a) { return a->running(); });
}

} // namespace mt
