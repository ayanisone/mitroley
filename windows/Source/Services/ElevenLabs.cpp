#include "ElevenLabs.h"
#include "Secrets.h"
#include "Model/Model.h"

namespace mt {

std::string Voice::detail() const {
    std::string out;
    for (auto* s : { &gender, &age, &accent })
        if (! s->empty()) out += (out.empty() ? "" : " \xc2\xb7 ") + *s;
    return out;
}

namespace ElevenLabs {

namespace {
std::string pref (const char* key, const char* fallback) { return setting ? setting (key, fallback) : fallback; }

net::Request authed (const std::string& key, const std::string& url, const std::string& method = "GET") {
    net::Request r;
    r.method = method;
    r.url = url;
    r.timeout = 300;
    r.headers.push_back ({ "xi-api-key", key });
    return r;
}

std::string jsonBody (const Json& j) { return j.dump(); }

std::string replaceAll (std::string s, const std::string& a, const std::string& b) {
    for (size_t i = 0; (i = s.find (a, i)) != std::string::npos; i += b.size()) s.replace (i, a.size(), b);
    return s;
}

double num (const Json& j, const char* k, double fallback = std::nan ("")) {
    if (! j.is_object() || ! j.contains (k)) return fallback;
    auto& v = j[k];
    return v.is_number() ? v.get<double>() : fallback;
}
std::string text (const Json& j, const char* k) {
    return j.is_object() && j.contains (k) && j[k].is_string() ? j[k].get<std::string>() : std::string();
}

Json check (const net::Response& r, const std::string& what) {
    if (r.status == 0) throw ServiceError (r.error.empty() ? "No response from ElevenLabs." : r.error);
    if (r.status != 200) throw ServiceError ("ElevenLabs " + what + ": " + describe (r.body, r.status));
    auto j = r.json();
    return j.is_null() ? Json::object() : j;
}
}

std::string outputFormat() { return pref ("elevenFormat", "mp3_44100_128"); }
std::string model() { return pref ("elevenModel", "eleven_text_to_sound_v3"); }
std::string musicModel() { return pref ("elevenMusic", "music_v2_5"); }
std::string voiceModel() { return pref ("elevenVoice", "eleven_multilingual_v2"); }
std::string boundary() { return "momolay-" + newId(); }

std::string key (const std::string& missing) {
    auto k = Secrets::get (Secrets::Key::elevenLabs);
    if (! k) throw ServiceError (missing);
    if (auto p = Secrets::problem (*k)) throw ServiceError ("ElevenLabs key: " + *p);
    return *k;
}

net::Request soundEffectRequest (const std::string& key, const std::string& prompt, std::optional<double> duration, double influence, bool loop) {
    auto r = authed (key, "https://api.elevenlabs.io/v1/sound-generation?output_format=" + outputFormat(), "POST");
    r.timeout = 180;
    r.headers.push_back ({ "Content-Type", "application/json" });
    Json body = { { "text", prompt }, { "prompt_influence", clamp (influence, 0.0, 1.0) }, { "model_id", model() } };
    if (duration) body["duration_seconds"] = clamp (std::round (*duration * 10) / 10, 0.5, 30.0);
    if (loop) body["loop"] = true;
    r.body = jsonBody (body);
    return r;
}

Audio soundEffect (const std::string& prompt, std::optional<double> duration, double influence, bool loop) {
    auto k = key ("Add your ElevenLabs API key in Settings to generate sounds.");
    auto fmt = outputFormat();
    auto res = net::send (soundEffectRequest (k, prompt, duration, influence, loop));
    if (res.status == 0) throw ServiceError ("No response from ElevenLabs.");
    if (res.status != 200) throw ServiceError ("ElevenLabs: " + describe (res.body, res.status));
    std::string ext = startsWith (fmt, "mp3") ? "mp3" : startsWith (fmt, "wav") ? "wav" : startsWith (fmt, "opus") ? "opus" : "mp3";
    return { res.body, ext };
}

net::Request musicRequest (const std::string& key, const Json& chunks) {
    auto r = authed (key, "https://api.elevenlabs.io/v1/music?output_format=auto", "POST");
    r.timeout = 1200;
    r.headers.push_back ({ "Content-Type", "application/json" });
    r.body = jsonBody ({ { "composition_plan", { { "chunks", chunks } } }, { "model_id", musicModel() } });
    return r;
}

Audio music (const Json& chunks) {
    auto k = key ("Add your ElevenLabs API key in Settings to compose music.");
    auto res = net::send (musicRequest (k, chunks));
    if (res.status == 0) throw ServiceError ("No response from ElevenLabs.");
    if (res.status != 200) {
        auto message = describe (res.body, res.status);
        // ElevenLabs sometimes rejects wording (artist names, lyrics) and suggests a replacement.
        auto j = res.json();
        if (j.is_object() && j.contains ("detail") && j["detail"].is_object()) {
            auto& d = j["detail"];
            if (d.contains ("data") && d["data"].is_object() && d["data"].contains ("prompt_suggestion") && d["data"]["prompt_suggestion"].is_string())
                message += " Suggested wording: " + d["data"]["prompt_suggestion"].get<std::string>();
        }
        throw ServiceError ("ElevenLabs music: " + message);
    }
    return { res.body, "mp3" };
}

net::Request stemsRequest (const std::string& key, const std::string& bytes, const std::string& b) {
    auto r = authed (key, "https://api.elevenlabs.io/v1/music/stem-separation?output_format=mp3_44100_192", "POST");
    r.timeout = 1500;
    net::Multipart m (b);
    m.field ("stem_variation_id", "six_stems_v1");
    m.file ("file", "original.wav", "audio/wav", bytes);
    r.headers.push_back ({ "Content-Type", m.contentType() });
    r.body = m.finish();
    return r;
}

std::string stems (const Path& file) {
    auto k = key();
    auto bytes = net::fileBytes (file);
    if (! bytes) throw ServiceError ("The sound to split could not be read.");
    auto res = net::send (stemsRequest (k, *bytes, boundary()));
    if (res.status == 0) throw ServiceError ("No response from ElevenLabs.");
    if (res.status != 200) throw ServiceError ("ElevenLabs stems: " + describe (res.body, res.status));
    return res.body;
}

net::Request transcribeRequest (const std::string& key, const std::string& modelId, const std::string& bytes, const std::string& filename,
                                const std::string& type, const std::string& b) {
    auto r = authed (key, "https://api.elevenlabs.io/v1/speech-to-text", "POST");
    net::Multipart m (b);
    m.field ("model_id", modelId);
    m.field ("diarize", "true");
    m.field ("timestamps_granularity", "word");
    m.field ("tag_audio_events", "false");
    m.file ("file", filename, type, bytes);
    r.headers.push_back ({ "Content-Type", m.contentType() });
    r.body = m.finish();
    return r;
}

std::vector<SpokenLine> lines (const Json& obj) {
    std::vector<SpokenLine> out;
    std::map<std::string, std::string> names;
    if (! obj.is_object() || ! obj.contains ("words") || ! obj["words"].is_array()) return out;
    for (auto& w : obj["words"]) {
        if (text (w, "type") != "word") continue;
        if (! w.contains ("text") || ! w["text"].is_string()) continue;
        double start = num (w, "start"), end = num (w, "end");
        if (std::isnan (start) || std::isnan (end)) continue;
        auto id = text (w, "speaker_id");
        if (id.empty()) id = "speaker_0";
        if (! names.count (id)) names[id] = "Speaker " + std::to_string (names.size() + 1);
        auto speaker = names[id];
        auto word = w["text"].get<std::string>();
        // A new line when the speaker changes or after a pause.
        if (! out.empty() && out.back().speaker == speaker && start - out.back().end < 0.9) {
            out.back().text += " " + word;
            out.back().end = end;
        } else {
            out.push_back ({ speaker, word, start, end });
        }
    }
    return out;
}

Json heard (const Path& file) {
    auto k = key();
    auto bytes = net::fileBytes (file);
    if (! bytes) throw ServiceError ("The film's sound could not be read.");
    auto ext = lower (utf8 (file.extension()));
    auto type = ext == ".wav" ? "audio/wav" : "audio/mp4";
    auto attempt = [&] (const std::string& m) {
        return check (net::send (transcribeRequest (k, m, *bytes, "film" + ext, type, boundary())), "transcription");
    };
    try { return attempt ("scribe_v2"); } catch (const ServiceError&) { return attempt ("scribe_v1"); }
}

std::vector<SpokenLine> transcribe (const Path& file) { return lines (heard (file)); }

namespace {
/// Characters, counted as Swift's String.count roughly does: one for each code point.
size_t characters (const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}
/// The last code point of a UTF-8 string.
char32_t lastCodePoint (const std::string& s) {
    if (s.empty()) return 0;
    size_t i = s.size() - 1;
    while (i > 0 && ((unsigned char) s[i] & 0xC0) == 0x80) --i;
    auto u = (const unsigned char*) s.data() + i;
    const size_t left = s.size() - i;
    if (u[0] < 0x80) return u[0];
    if ((u[0] & 0xE0) == 0xC0 && left >= 2) return (char32_t) (((u[0] & 0x1F) << 6) | (u[1] & 0x3F));
    if ((u[0] & 0xF0) == 0xE0 && left >= 3) return (char32_t) (((u[0] & 0x0F) << 12) | ((u[1] & 0x3F) << 6) | (u[2] & 0x3F));
    if ((u[0] & 0xF8) == 0xF0 && left >= 4) return (char32_t) (((u[0] & 0x07) << 18) | ((u[1] & 0x3F) << 12) | ((u[2] & 0x3F) << 6) | (u[3] & 0x3F));
    return 0;
}
}

Captions captionLines (const Json& obj) {
    Captions out;
    if (! obj.is_object()) return out;
    if (auto l = text (obj, "language_code"); ! l.empty()) out.language = l;
    if (! obj.contains ("words") || ! obj["words"].is_array()) return out;
    auto& lines = out.lines;
    std::map<std::string, std::string> names;
    bool closed = true;
    // The marks that end a sentence: Latin, Devanagari danda and double danda, CJK full stop and full-width ? and !.
    static const std::u32string stops = U".?!।॥。？！";
    for (auto& w : obj["words"]) {
        if (text (w, "type") != "word") continue;
        if (! w.contains ("text") || ! w["text"].is_string()) continue;
        double start = num (w, "start"), end = num (w, "end");
        if (std::isnan (start) || std::isnan (end)) continue;
        auto id = text (w, "speaker_id");
        if (id.empty()) id = "speaker_0";
        if (! names.count (id)) names[id] = "Speaker " + std::to_string (names.size() + 1);
        auto speaker = names[id];
        auto word = w["text"].get<std::string>();
        if (! closed && ! lines.empty() && lines.back().speaker == speaker && start - lines.back().end < 0.7
            && characters (lines.back().text) + characters (word) < 64 && end - lines.back().start < 6) {
            lines.back().text += " " + word;
            lines.back().end = end;
        } else {
            lines.push_back ({ speaker, word, start, end });
        }
        // A sentence that has ended closes the line, once there is enough of it to be worth a line of its own.
        const bool stop = stops.find (lastCodePoint (word)) != std::u32string::npos;
        closed = stop && characters (lines.back().text) > 18;
    }
    return out;
}

Captions captions (const Path& file) { return captionLines (heard (file)); }

net::Request isolateRequest (const std::string& key, const std::string& bytes, const std::string& extIn, const std::string& b) {
    auto r = authed (key, "https://api.elevenlabs.io/v1/audio-isolation", "POST");
    r.timeout = 1500;   // the Mac allows 900 s a request and 1500 s in all
    const auto ext = lower (extIn);
    const std::string type = ext == "wav" ? "audio/wav" : ext == "mp3" ? "audio/mpeg" : "audio/mp4";
    net::Multipart m (b);
    m.file ("audio", "sound." + (ext.empty() ? std::string ("m4a") : ext), type, bytes);
    r.headers.push_back ({ "Content-Type", m.contentType() });
    r.body = m.finish();
    return r;
}

std::string isolate (const Path& file) {
    auto k = key ("Add your ElevenLabs API key in Settings to isolate a voice.");
    auto bytes = net::fileBytes (file);
    if (! bytes) throw ServiceError ("The sound could not be read.");
    auto ext = utf8 (file.extension());
    if (! ext.empty() && ext[0] == '.') ext = ext.substr (1);
    auto res = net::send (isolateRequest (k, *bytes, ext, boundary()));
    if (res.status == 0) throw ServiceError ("No response from ElevenLabs.");
    if (res.status != 200 || res.body.size() <= 500) throw ServiceError ("ElevenLabs voice isolator: " + describe (res.body, res.status));
    return res.body;
}

net::Request voicesRequest (const std::string& key, std::optional<std::string> search, std::optional<std::string> token) {
    return authed (key, "https://api.elevenlabs.io/v2/voices?" + net::query ({ { "next_page_token", token }, { "page_size", "100" }, { "search", search } }));
}

std::vector<Voice> parseVoices (const Json& obj) {
    std::vector<Voice> out;
    if (! obj.is_object() || ! obj.contains ("voices") || ! obj["voices"].is_array()) return out;
    for (auto& v : obj["voices"]) {
        auto id = text (v, "voice_id"), name = text (v, "name");
        if (id.empty() || name.empty()) continue;
        Json l = v.contains ("labels") && v["labels"].is_object() ? v["labels"] : Json::object();
        Voice x { id, name, text (l, "accent"), text (l, "gender"), replaceAll (text (l, "age"), "_", " "), text (v, "description") };
        if (x.about.empty()) x.about = text (l, "description");
        out.push_back (x);
    }
    return out;
}

std::vector<Voice> voices (std::optional<std::string> search) {
    auto k = key();
    std::vector<Voice> out;
    std::optional<std::string> token;
    for (int i = 0; i < 5; ++i) {
        auto obj = check (net::send (voicesRequest (k, search, token)), "voices");
        for (auto& v : parseVoices (obj)) out.push_back (v);
        auto t = text (obj, "next_page_token");
        token = t.empty() ? std::nullopt : std::optional<std::string> (t);
        if (! (obj.contains ("has_more") && obj["has_more"].is_boolean() && obj["has_more"].get<bool>()) || ! token) break;
    }
    std::stable_sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.name < b.name; });
    return out;
}

net::Request sharedVoicesRequest (const std::string& key, std::optional<std::string> search, std::optional<std::string> accent, std::optional<std::string> gender) {
    if (accent) accent = lower (*accent);
    if (gender) gender = lower (*gender);
    return authed (key, "https://api.elevenlabs.io/v1/shared-voices?"
                        + net::query ({ { "accent", accent }, { "gender", gender }, { "language", "en" }, { "page_size", "30" }, { "search", search } }));
}

std::vector<Voice> parseSharedVoices (const Json& obj) {
    std::vector<Voice> out;
    if (! obj.is_object() || ! obj.contains ("voices") || ! obj["voices"].is_array()) return out;
    for (auto& v : obj["voices"]) {
        auto id = text (v, "voice_id"), name = text (v, "name"), owner = text (v, "public_owner_id");
        if (id.empty() || name.empty() || owner.empty()) continue;
        Voice x { id, name, text (v, "accent"), text (v, "gender"), replaceAll (text (v, "age"), "_", " "), text (v, "description"), owner };
        if (x.about.empty()) x.about = text (v, "descriptive");
        out.push_back (x);
    }
    return out;
}

std::vector<Voice> sharedVoices (std::optional<std::string> search, std::optional<std::string> accent, std::optional<std::string> gender) {
    auto k = key();
    return parseSharedVoices (check (net::send (sharedVoicesRequest (k, search, accent, gender)), "voice library"));
}

std::string addShared (const std::string& owner, const std::string& voice, const std::string& name) {
    auto k = key();
    auto r = authed (k, "https://api.elevenlabs.io/v1/voices/add/" + owner + "/" + voice, "POST");
    r.headers.push_back ({ "Content-Type", "application/json" });
    r.body = jsonBody ({ { "new_name", name } });
    auto obj = check (net::send (r), "voice library");
    auto id = text (obj, "voice_id");
    return id.empty() ? voice : id;
}

net::Request speechRequest (const std::string& key, const std::string& text, const std::string& voice, const VoiceSettings* s) {
    auto r = authed (key, "https://api.elevenlabs.io/v1/text-to-speech/" + voice + "?output_format=mp3_44100_128", "POST");
    r.headers.push_back ({ "Content-Type", "application/json" });
    Json body = { { "text", text }, { "model_id", s ? s->model : voiceModel() } };
    if (s) body["voice_settings"] = { { "stability", s->stability }, { "similarity_boost", s->similarity }, { "style", s->style },
                                      { "use_speaker_boost", s->boost }, { "speed", s->speed } };
    r.body = jsonBody (body);
    return r;
}

Audio speech (const std::string& text, const std::string& voice, const VoiceSettings* s) {
    auto k = key();
    auto res = net::send (speechRequest (k, text, voice, s));
    if (res.status == 0) throw ServiceError ("No response from ElevenLabs.");
    if (res.status != 200) throw ServiceError ("ElevenLabs voice: " + describe (res.body, res.status));
    return { res.body, "mp3" };
}

std::vector<std::pair<std::string, std::string>> speechModels() {
    auto k = key();
    auto res = net::send (authed (k, "https://api.elevenlabs.io/v1/models"));
    auto j = res.json();
    if (res.status != 200 || ! j.is_array()) throw ServiceError ("Could not read the list of ElevenLabs models.");
    std::vector<std::pair<std::string, std::string>> out;
    for (auto& m : j) {
        if (! (m.contains ("can_do_text_to_speech") && m["can_do_text_to_speech"].is_boolean() && m["can_do_text_to_speech"].get<bool>())) continue;
        auto id = text (m, "model_id");
        if (id.empty()) continue;
        auto n = text (m, "name");
        out.push_back ({ id, n.empty() ? id : n });
    }
    return out;
}

std::pair<bool, std::string> verify (const std::string& k) {
    if (auto p = Secrets::problem (k)) return { false, *p };
    auto r = authed (k, "https://api.elevenlabs.io/v1/user");
    r.timeout = 20;
    auto res = net::send (r);
    if (res.status == 0) return { false, "Could not reach ElevenLabs to check the key. Check the connection." };
    auto obj = res.json();
    if (res.status == 200) {
        if (obj.is_object() && obj.contains ("subscription") && obj["subscription"].is_object()) {
            auto& sub = obj["subscription"];
            auto tier = text (sub, "tier");
            if (! tier.empty()) tier[0] = (char) std::toupper ((unsigned char) tier[0]);
            if (sub.contains ("character_count") && sub["character_count"].is_number_integer() && sub.contains ("character_limit") && sub["character_limit"].is_number_integer()) {
                auto left = std::max<int64_t> (0, sub["character_limit"].get<int64_t>() - sub["character_count"].get<int64_t>());
                return { true, "ElevenLabs accepted the key. " + tier + " plan, " + std::to_string (left) + " credits left." };
            }
        }
        return { true, "ElevenLabs accepted the key." };
    }
    // A key limited to certain features is still fine for sound effects.
    if (obj.is_object() && obj.contains ("detail") && obj["detail"].is_object() && text (obj["detail"], "status") == "missing_permissions")
        return { true, "ElevenLabs accepted the key. It is a restricted key, so make sure sound effects are allowed on it." };
    return { false, "ElevenLabs: " + describe (res.body, res.status) };
}

std::string describe (const std::string& body, int status) {
    try {
        auto obj = Json::parse (body);
        if (obj.is_object() && obj.contains ("detail")) {
            auto& d = obj["detail"];
            if (d.is_object() && d.contains ("message") && d["message"].is_string()) return d["message"].get<std::string>();
            if (d.is_string()) return d.get<std::string>();
            if (d.is_array() && ! d.empty() && d[0].is_object() && d[0].contains ("msg") && d[0]["msg"].is_string()) return d[0]["msg"].get<std::string>();
        }
    } catch (...) {}
    if (status == 401) return "the API key was not accepted.";
    if (status == 429) return "rate limit or quota reached. Try again in a moment.";
    return "request failed (HTTP " + std::to_string (status) + ").";
}

} // namespace ElevenLabs

namespace Dubbing {

const std::vector<Language>& languages() {
    static const std::vector<Language> list = {
        { "hi", "Hindi" }, { "bn", "Bengali" }, { "ta", "Tamil" }, { "te", "Telugu" }, { "mr", "Marathi" }, { "gu", "Gujarati" }, { "kn", "Kannada" },
        { "ml", "Malayalam" }, { "pa", "Punjabi" }, { "ur", "Urdu" }, { "as", "Assamese" }, { "ne", "Nepali" }, { "sd", "Sindhi" },
        { "en", "English" }, { "es", "Spanish" }, { "fr", "French" }, { "de", "German" }, { "it", "Italian" }, { "pt", "Portuguese" }, { "nl", "Dutch" },
        { "pl", "Polish" }, { "ru", "Russian" }, { "uk", "Ukrainian" }, { "tr", "Turkish" }, { "ar", "Arabic" }, { "he", "Hebrew" }, { "fa", "Persian" },
        { "ja", "Japanese" }, { "ko", "Korean" }, { "zh", "Chinese (Mandarin)" }, { "yue", "Cantonese" }, { "id", "Indonesian" }, { "ms", "Malay" },
        { "fil", "Filipino" }, { "vi", "Vietnamese" }, { "th", "Thai" }, { "my", "Burmese" },
        { "sv", "Swedish" }, { "da", "Danish" }, { "no", "Norwegian" }, { "fi", "Finnish" }, { "is", "Icelandic" }, { "cs", "Czech" }, { "sk", "Slovak" },
        { "hu", "Hungarian" }, { "ro", "Romanian" }, { "bg", "Bulgarian" }, { "el", "Greek" }, { "hr", "Croatian" }, { "bs", "Bosnian" }, { "sl", "Slovenian" },
        { "mk", "Macedonian" }, { "sq", "Albanian" }, { "lt", "Lithuanian" }, { "lv", "Latvian" }, { "et", "Estonian" }, { "ca", "Catalan" }, { "gl", "Galician" },
        { "eu", "Basque" }, { "cy", "Welsh" }, { "af", "Afrikaans" }, { "sw", "Swahili" }, { "am", "Amharic" }, { "ha", "Hausa" }, { "yo", "Yoruba" },
        { "zu", "Zulu" }, { "hy", "Armenian" }, { "ka", "Georgian" }, { "az", "Azerbaijani" }, { "kk", "Kazakh" }, { "uz", "Uzbek" }, { "mn", "Mongolian" },
    };
    return list;
}

std::string name (const std::string& code) {
    for (auto& l : languages()) if (code == l.code) return l.name;
    return code;
}

net::Request startRequest (const std::string& key, const std::string& bytes, const std::string& filename, const std::string& language,
                           const std::string& title, const std::string& b) {
    net::Request r;
    r.method = "POST";
    r.url = "https://api.elevenlabs.io/v1/dubbing";
    r.timeout = 900;
    r.headers.push_back ({ "xi-api-key", key });
    net::Multipart m (b);
    m.field ("name", title);
    m.field ("target_lang", language);
    m.field ("source_lang", "auto");
    m.field ("num_speakers", "0");              // 0 = work out how many people speak
    m.field ("watermark", "false");
    m.field ("drop_background_audio", "true");  // only the voices come back: the sound design here is the background
    auto type = endsWith (lower (filename), ".wav") ? "audio/wav" : "audio/mp4";
    m.file ("file", filename, type, bytes);
    r.headers.push_back ({ "Content-Type", m.contentType() });
    r.body = m.finish();
    return r;
}

std::string start (const Path& file, const std::string& language, const std::string& title) {
    auto k = ElevenLabs::key();
    auto bytes = net::fileBytes (file);
    if (! bytes) throw ServiceError ("The sound to dub could not be read.");
    auto res = net::send (startRequest (k, *bytes, utf8 (file.filename()), language, title, ElevenLabs::boundary()));
    if (res.status < 200 || res.status >= 300) throw ServiceError ("ElevenLabs dubbing: " + ElevenLabs::describe (res.body, res.status));
    auto j = res.json();
    if (! j.is_object() || ! j.contains ("dubbing_id") || ! j["dubbing_id"].is_string()) throw ServiceError ("ElevenLabs did not return a dubbing job.");
    return j["dubbing_id"].get<std::string>();
}

std::pair<std::string, std::optional<std::string>> status (const std::string& id) {
    net::Request r;
    r.url = "https://api.elevenlabs.io/v1/dubbing/" + id;
    r.headers.push_back ({ "xi-api-key", ElevenLabs::key() });
    auto res = net::send (r);
    auto j = res.json();
    if (res.status != 200 || ! j.is_object()) throw ServiceError ("ElevenLabs dubbing: " + ElevenLabs::describe (res.body, res.status));
    std::optional<std::string> err;
    if (j.contains ("error") && j["error"].is_string()) err = j["error"].get<std::string>();
    return { j.contains ("status") && j["status"].is_string() ? j["status"].get<std::string>() : "", err };
}

std::string audio (const std::string& id, const std::string& language) {
    net::Request r;
    r.url = "https://api.elevenlabs.io/v1/dubbing/" + id + "/audio/" + language;
    r.headers.push_back ({ "xi-api-key", ElevenLabs::key() });
    auto res = net::send (r);
    if (res.status != 200 || res.body.size() <= 1000) throw ServiceError ("ElevenLabs dubbing: " + ElevenLabs::describe (res.body, res.status));
    return res.body;
}

} // namespace Dubbing

} // namespace mt
