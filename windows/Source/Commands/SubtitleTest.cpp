// The offline checks of the subtitles and the voice isolator (Subtitles.swift, the Services.swift additions): part of
// `momolay --commandtest`. Every request is built and inspected and answered from canned JSON; nothing is sent.
#include "SubtitleTest.h"
#include "SubtitleOps.h"
#include "Services/Secrets.h"
#include "UI/Look/SubtitlePlate.h"

namespace mt::CommandTest {

namespace {
const char* key = "offline-test-key-not-a-real-one-000";

Json word (const std::string& text, double start, double end, const std::string& speaker = "speaker_0") {
    return { { "text", text }, { "start", start }, { "end", end }, { "type", "word" }, { "speaker_id", speaker } };
}

/// A speech-to-text answer that exercises every rule of the line cutting.
Json heardAnswer() {
    Json w = Json::array();
    // A full stop too early to close a line, then one that does.
    w.push_back (word ("Hello", 0.0, 0.3));
    w.push_back (word ("there.", 0.35, 0.6));
    w.push_back ({ { "text", " " }, { "start", 0.6 }, { "end", 0.7 }, { "type", "spacing" } });
    w.push_back (word ("How", 0.7, 0.9));
    w.push_back (word ("are", 0.95, 1.1));
    w.push_back (word ("you?", 1.15, 1.4));
    w.push_back (word ("Fine", 1.5, 1.7));
    // A pause of 0.7 s or more.
    w.push_back (word ("thanks", 2.5, 2.8));
    // Another speaker, in Devanagari, ending on a danda.
    for (auto& [t, a, b] : std::vector<std::tuple<std::string, double, double>> {
             { "Namaste", 2.9, 3.0 }, { "\xe0\xa4\xa6\xe0\xa5\x8b\xe0\xa4\xb8\xe0\xa5\x8d\xe0\xa4\xa4", 3.05, 3.2 },
             { "\xe0\xa4\xae\xe0\xa5\x88\xe0\xa4\x82", 3.25, 3.4 }, { "\xe0\xa4\xa0\xe0\xa5\x80\xe0\xa4\x95", 3.45, 3.6 },
             { "\xe0\xa4\xb9\xe0\xa5\x82\xe0\xa4\x81\xe0\xa5\xa4", 3.65, 3.8 }, { "Next", 3.85, 4.0 } })
        w.push_back (word (t, a, b, "speaker_1"));
    // No line runs past about six seconds...
    for (int i = 0; i < 12; ++i) w.push_back (word ("word", 10 + 0.6 * i, 10 + 0.6 * i + 0.5));
    // ...or two lines of a subtitle.
    for (int i = 0; i < 7; ++i) w.push_back (word ("abcdefghij", 20 + 0.2 * i, 20 + 0.2 * i + 0.15));
    return { { "language_code", "hin" }, { "words", w } };
}

std::string repeat (const std::string& s, int n) {
    std::string out;
    for (int i = 0; i < n; ++i) out += (i ? " " : "") + s;
    return out;
}

/// Claude's answer to a subtitle batch: the rows for the numbered lines in the prompt, with talk around the array.
net::Response claudeAnswer (const net::Request& r) {
    auto prompt = Json::parse (r.body)["messages"][0]["content"].get<std::string>();
    Json rows = Json::array();
    auto list = prompt.substr (prompt.find ("\n\n") + 2);
    for (auto& line : split (list, '\n')) {
        auto text = line.substr (line.find (". ") + 2);
        rows.push_back ({ { "roman", "r:" + text }, { "english", "e:" + text } });
    }
    Json answer = { { "content", Json::array ({ { { "type", "text" }, { "text", "Here they are:\n" + rows.dump() + "\nThat is all." } } }) } };
    return { 200, answer.dump(), "" };
}
}

void subtitleChecks (Store& store, const Check& report, std::vector<net::Request>& sent, std::function<net::Response (const net::Request&)>& answer,
                     const Path& testdata) {
    auto check = [&report] (const std::string& n, bool ok, const std::string& d = {}) { report (n, ok, d); };
    // The model: subtitles and their language survive a round trip, fields only the Mac knows stay, none when unset.
    {
        Project p;
        SubtitleLine a;
        a.start = 1.5; a.end = 3.25; a.speaker = "Speaker 1"; a.text = "\xe0\xa4\xa8\xe0\xa4\xae\xe0\xa4\xb8\xe0\xa5\x8d\xe0\xa4\xa4\xe0\xa5\x87";
        a.roman = "namaste"; a.english = "hello";
        SubtitleLine b;
        b.start = 4; b.end = 5; b.speaker = "Speaker 2"; b.text = "plain";
        b.raw = { { "macOnly", 7 } };
        p.subtitles = std::vector<SubtitleLine> { a, b };
        p.subtitleLanguage = "hin";
        auto j = toJSON (p);
        auto back = projectFromJSON (Json::parse (writeJSON (j)));
        auto bare = toJSON (Project {});
        bool same = back.subtitles && back.subtitles->size() == 2 && back.subtitleLanguage == std::string ("hin");
        if (same) {
            auto& x = (*back.subtitles)[0];
            auto& y = (*back.subtitles)[1];
            same = x.id == a.id && x.start == 1.5 && x.end == 3.25 && x.speaker == "Speaker 1" && x.text == a.text && x.roman == std::string ("namaste")
                   && x.english == std::string ("hello") && y.id == b.id && ! y.roman && ! y.english && toJSON (back)["subtitles"][1]["macOnly"] == 7
                   && ! j["subtitles"][1].contains ("roman");
        }
        check ("subtitles: the model round trip", same && ! bare.contains ("subtitles") && ! bare.contains ("subtitleLanguage"), j["subtitles"][0].dump());
    }

    // Line cutting from a canned speech-to-text answer.
    {
        auto c = ElevenLabs::captionLines (heardAnswer());
        std::vector<std::string> texts;
        for (auto& l : c.lines) texts.push_back (l.text);
        const std::vector<std::string> want {
            "Hello there. How are you?", "Fine", "thanks",
            "Namaste \xe0\xa4\xa6\xe0\xa5\x8b\xe0\xa4\xb8\xe0\xa5\x8d\xe0\xa4\xa4 \xe0\xa4\xae\xe0\xa5\x88\xe0\xa4\x82 \xe0\xa4\xa0\xe0\xa5\x80\xe0\xa4\x95 \xe0\xa4\xb9\xe0\xa5\x82\xe0\xa4\x81\xe0\xa5\xa4",
            "Next", repeat ("word", 10), repeat ("word", 2), repeat ("abcdefghij", 5), repeat ("abcdefghij", 2) };
        bool timed = c.lines.size() == want.size() && c.lines[0].start == 0 && c.lines[0].end == 1.4 && c.lines[0].speaker == "Speaker 1"
                     && c.lines[3].speaker == "Speaker 2" && c.lines[4].speaker == "Speaker 2" && c.lines[5].speaker == "Speaker 1"
                     && std::abs (c.lines[5].end - 15.9) < 1e-9 && std::abs (c.lines[6].start - 16) < 1e-9;
        std::string got;
        for (auto& t : texts) got += "[" + t + "]";
        check ("subtitles: lines end at a pause, a full stop, a new speaker, six seconds or 64 characters", texts == want && timed, got);
        check ("subtitles: the language comes with them", c.language == std::string ("hin") && ! ElevenLabs::captionLines (Json { { "language_code", "" } }).language);
    }

    // Which line shows when, and which words.
    {
        std::vector<SubtitleLine> ls (2);
        ls[0].start = 1; ls[0].end = 2; ls[0].text = "orig"; ls[0].roman = "rom"; ls[0].english = "eng";
        ls[1].start = 2.5; ls[1].end = 3; ls[1].text = "only";
        using S = Subtitles::Words;
        auto w = [&] (int i, SubtitleMode m) { return Subtitles::words (ls[(size_t) i], m); };
        auto is = [] (const S& x, std::optional<std::string> top, const std::string& main) { return x.top == top && x.main == main; };
        check ("subtitles: a line shows from its start to 0.15 s past its end",
               ! Subtitles::lineAt (ls, 0.99) && Subtitles::lineAt (ls, 1) == &ls[0] && Subtitles::lineAt (ls, 2.149) == &ls[0]
                   && ! Subtitles::lineAt (ls, 2.2) && Subtitles::lineAt (ls, 3.1) == &ls[1] && ! Subtitles::lineAt (ls, 3.2));
        check ("subtitles: the words for each mode", is (w (0, SubtitleMode::native), {}, "orig") && is (w (0, SubtitleMode::roman), {}, "rom")
                   && is (w (0, SubtitleMode::english), {}, "eng") && is (w (0, SubtitleMode::both), std::string ("orig"), "eng")
                   && is (w (1, SubtitleMode::roman), {}, "only") && is (w (1, SubtitleMode::both), {}, "only")
                   && Subtitles::modeFrom ("roman") == SubtitleMode::roman && Subtitles::modeFrom ("nonsense") == SubtitleMode::english);
    }

    // Where the plate stands: a tall picture in a wide space, so the sides are empty.
    {
        visage::Bounds space { 12, 12, 1000, 500 }, pic { 362, 12, 300, 500 };
        auto at = [&] (const char* where) { return SubtitlePlate::placeIn (where, 200, 40, space, pic, 0.25f, 0.5f); };
        auto is = [] (visage::Bounds b, float x, float y) { return b.x() == x && b.y() == y && b.width() == 200 && b.height() == 40; };
        check ("subtitles: placed at the bottom, the top, beside the picture or where dragged",
               is (at ("bottom"), 412, 472) && is (at ("top"), 412, 12) && is (at ("left"), 150, 242) && is (at ("right"), 674, 242) && is (at ("free"), 162, 242),
               std::to_string (at ("left").x()) + ", " + std::to_string (at ("right").x()));
    }

    // Claude: the request, a batch read from an answer with talk around it, and what goes wrong.
    {
        auto r = Subtitles::claudeRequest (key, { "\xe0\xa4\xa8\xe0\xa4\xae\xe0\xa4\xb8\xe0\xa5\x8d\xe0\xa4\xa4\xe0\xa5\x87", "Good morning" }, std::string ("hin"));
        auto body = Json::parse (r.body);
        auto prompt = body["messages"][0]["content"].get<std::string>();
        check ("subtitles: Claude request", r.method == "POST" && r.url == "https://api.anthropic.com/v1/messages" && r.header ("x-api-key") == key
                   && r.header ("anthropic-version") == "2023-06-01" && r.header ("content-type") == "application/json" && r.timeout == 300
                   && body["model"] == "claude-sonnet-5-5" && body["max_tokens"] == 16000 && body["messages"].size() == 1 && body["messages"][0]["role"] == "user"
                   && body.size() == 3 && prompt.find ("spoken in the language with code \"hin\". The lines may mix languages.") != std::string::npos
                   && prompt.find ("a JSON array of 2 objects") != std::string::npos && prompt.find ("\n\n1. \xe0\xa4\xa8") != std::string::npos
                   && prompt.find ("\n2. Good morning") != std::string::npos
                   && Subtitles::claudePrompt ({ "a" }, std::nullopt).find ("from a film. The lines") != std::string::npos);
        auto good = Subtitles::readClaude (claudeAnswer (r), 2);
        auto fails = [] (net::Response res, size_t n) {
            try { Subtitles::readClaude (res, n); } catch (const ServiceError& e) { return std::string (e.what()); }
            return std::string();
        };
        check ("subtitles: Claude's answer is read wherever the array sits", good.size() == 2 && good[1].roman == "r:Good morning" && good[1].english == "e:Good morning");
        check ("subtitles: Claude's errors", fails (claudeAnswer (r), 3) == "Claude's translation came back in a shape that could not be read. Try again."
                   && fails ({ 401, "{}", "" }, 1) == "Anthropic did not accept the API key. Check it in Settings."
                   && fails ({ 529, R"({"error":{"message":"Overloaded"}})", "" }, 1) == "Translating the subtitles failed: Overloaded"
                   && fails ({ 500, "", "" }, 1) == "Translating the subtitles failed: HTTP 500"
                   && fails ({ 200, R"({"content":[{"type":"text","text":"Sorry, no."}]})", "" }, 1).find ("could not be read") != std::string::npos);
        // A long film goes in batches of 60.
        Secrets::overrideKeys = { { "anthropic", key } };
        sent.clear();
        answer = claudeAnswer;
        std::vector<std::string> many;
        for (int i = 0; i < 61; ++i) many.push_back ("line " + std::to_string (i));
        auto all = Subtitles::claude (many, std::nullopt);
        answer = nullptr;
        check ("subtitles: Claude is asked 60 lines at a time", sent.size() == 2 && all.size() == 61 && all[60].english == "e:line 60"
                   && Json::parse (sent[1].body)["messages"][0]["content"].get<std::string>().find ("array of 1 objects") != std::string::npos);
    }

    // Sarvam: the two requests, reading the answers, and asking again when busy.
    {
        auto t = Subtitles::sarvamTranslateRequest (key, "x");
        auto l = Subtitles::sarvamTransliterateRequest (key, "y");
        auto tb = Json::parse (t.body), lb = Json::parse (l.body);
        check ("subtitles: Sarvam requests", t.url == "https://api.sarvam.ai/translate" && l.url == "https://api.sarvam.ai/transliterate" && t.method == "POST"
                   && t.header ("api-subscription-key") == key && t.header ("Content-Type") == "application/json" && t.timeout == 60
                   && tb == Json ({ { "input", "x" }, { "source_language_code", "auto" }, { "target_language_code", "en-IN" }, { "model", "mayura:v1" }, { "mode", "modern-colloquial" } })
                   && lb == Json ({ { "input", "y" }, { "source_language_code", "auto" }, { "target_language_code", "en-IN" } }));
        bool retry = false, retried = false, keyRefused = false;
        auto ok = Subtitles::readSarvam ({ 200, R"({"translated_text":"hi"})", "" }, "translated_text", retry);
        try { Subtitles::readSarvam ({ 429, R"({"error":{"message":"Slow down"}})", "" }, "translated_text", retried); } catch (const ServiceError& e) { retried = retried && std::string (e.what()) == "Sarvam: Slow down"; }
        try { Subtitles::readSarvam ({ 403, "{}", "" }, "translated_text", retry); } catch (const ServiceError& e) { keyRefused = std::string (e.what()) == "Sarvam did not accept the API key. Check it in Settings."; }
        check ("subtitles: Sarvam answers and errors", ok == "hi" && retried && keyRefused);
        check ("subtitles: Latin lines and the 900-character limit", Subtitles::isLatin ("Caf\xc3\xa9 na\xc3\xafve") && ! Subtitles::isLatin ("ok \xe0\xa4\xa8")
                   && Subtitles::prefix ("\xe0\xa4\xa8\xe0\xa4\xae" "ab", 3) == "\xe0\xa4\xa8\xe0\xa4\xae" "a" && Subtitles::prefix ("abc", 900) == "abc"
                   && Subtitles::prefix (std::string (1000, 'x'), 900).size() == 900);
        Subtitles::retryWait = 0;
        int asked = 0;
        sent.clear();
        answer = [&] (const net::Request&) {
            ++asked;
            return asked == 1 ? net::Response { 429, "{}", "" } : asked == 2 ? net::Response { 503, "{}", "" } : net::Response { 200, R"({"translated_text":"third time"})", "" };
        };
        auto third = Subtitles::sarvamCall (t, "translated_text");
        asked = 0;
        answer = [&] (const net::Request&) { ++asked; return net::Response { 500, R"({"error":{"message":"Down"}})", "" }; };
        std::string gaveUp;
        try { Subtitles::sarvamCall (t, "translated_text"); } catch (const ServiceError& e) { gaveUp = e.what(); }
        answer = nullptr;
        Subtitles::retryWait = 1;
        check ("subtitles: Sarvam is asked again when busy, three times at most", third == "third time" && gaveUp == "Sarvam: Down" && asked == 3);
    }

    // Making the subtitles end to end, from the session's film, with Claude and then Sarvam.
    // The test film is silent: its extracted sound is put in place first (extractOriginalAudio reuses it).
    {
        std::error_code ec;
        auto video = ops::videoURL (store);
        std::filesystem::copy_file (testdata / "noise.wav", ops::subfolder (store, "Audio") / pathFrom ("original-" + utf8 (video.stem()) + ".wav"),
                                    std::filesystem::copy_options::overwrite_existing, ec);
    }
    const bool wasOn = store.settings().flag ("subtitlesOn", false), hadOn = store.settings().has ("subtitlesOn");
    {
        Secrets::overrideKeys = { { "elevenlabs", key }, { "anthropic", key } };
        sent.clear();
        answer = [] (const net::Request& r) {
            if (r.url == "https://api.elevenlabs.io/v1/speech-to-text") return net::Response { 200, heardAnswer().dump(), "" };
            if (r.url == "https://api.anthropic.com/v1/messages") return claudeAnswer (r);
            return net::Response { 500, "{}", "" };
        };
        store.project.subtitles.reset();
        ops::makeSubtitles (store);
        auto& subs = store.project.subtitles;
        bool made = subs && subs->size() == 9 && store.project.subtitleLanguage == std::string ("hin") && (*subs)[0].text == "Hello there. How are you?"
                    && (*subs)[0].english == std::string ("e:Hello there. How are you?") && (*subs)[3].roman && ops::subtitlesOn (store);
        bool asked = sent.size() == 2 && sent[0].url.find ("speech-to-text") != std::string::npos && sent[0].body.find ("scribe_v2") != std::string::npos
                     && sent[1].url == "https://api.anthropic.com/v1/messages";
        check ("subtitles: made from the film's sound, then romanised and put into English by Claude", made && asked && store.toast
                   && store.toast->text == "Subtitles are ready: 9 lines, in the original, romanised and English.",
               store.toast ? store.toast->text : std::string ("no toast"));

        // Sarvam, when only its key is saved: every line translated, only the one in Devanagari transliterated.
        Secrets::overrideKeys = { { "elevenlabs", key }, { "sarvam", key } };
        sent.clear();
        answer = [] (const net::Request& r) {
            auto in = Json::parse (r.body)["input"].get<std::string>();
            if (r.url == "https://api.sarvam.ai/translate") return net::Response { 200, Json ({ { "translated_text", "en:" + in } }).dump(), "" };
            if (r.url == "https://api.sarvam.ai/transliterate") return net::Response { 200, Json ({ { "transliterated_text", "ro:" + in } }).dump(), "" };
            return net::Response { 500, "{}", "" };
        };
        const bool sarvam = ops::useSarvam (store);
        ops::translateSubtitles (store);
        int translate = 0, transliterate = 0;
        for (auto& r : sent) { translate += r.url.ends_with ("/translate"); transliterate += r.url.ends_with ("/transliterate"); }
        check ("subtitles: Sarvam when it is the only key, romanising only what is not in Latin letters",
               sarvam && translate == 9 && transliterate == 1 && (*subs)[0].roman == std::string ("Hello there. How are you?")
                   && (*subs)[0].english == std::string ("en:Hello there. How are you?") && (*subs)[3].roman && startsWith (*(*subs)[3].roman, "ro:Namaste"),
               std::to_string (translate) + " translated, " + std::to_string (transliterate) + " transliterated");

        // No key: says so and sends nothing.
        Secrets::overrideKeys.clear();
        sent.clear();
        ops::makeSubtitles (store);
        check ("subtitles: with no ElevenLabs key it says so", sent.empty() && store.toast && store.toast->text == "Add your ElevenLabs API key in Settings to make subtitles.");
        answer = nullptr;
    }
    if (hadOn) store.settings().set ("subtitlesOn", wasOn); else store.settings().remove ("subtitlesOn");
    store.settings().save();

    // The voice isolator, on a clip and on the film.
    {
        Secrets::overrideKeys = { { "elevenlabs", key } };
        auto voice = net::fileBytes (testdata / "click.wav").value_or ("");
        sent.clear();
        answer = [&] (const net::Request& r) {
            if (r.url == "https://api.elevenlabs.io/v1/audio-isolation") return net::Response { 200, voice, "" };
            return net::Response { 500, "{}", "" };
        };
        auto req = ElevenLabs::isolateRequest (key, "BYTES", "WAV", "b0");
        check ("voice isolator request", req.method == "POST" && req.url == "https://api.elevenlabs.io/v1/audio-isolation" && req.header ("xi-api-key") == key
                   && req.header ("Content-Type") == "multipart/form-data; boundary=b0"
                   && req.body == "--b0\r\nContent-Disposition: form-data; name=\"audio\"; filename=\"sound.wav\"\r\nContent-Type: audio/wav\r\n\r\nBYTES\r\n--b0--\r\n"
                   && ElevenLabs::isolateRequest (key, "", "", "b").body.find ("filename=\"sound.m4a\"\r\nContent-Type: audio/mp4") != std::string::npos
                   && ElevenLabs::isolateRequest (key, "", "mp3", "b").body.find ("audio/mpeg") != std::string::npos);
        std::optional<Uuid> clip;
        for (auto& t : store.project.tracks) for (auto& c : t.clips) if (! clip && c.take()) clip = c.id;
        size_t takesBefore = 0;
        if (clip) if (auto l = store.project.locateClip (*clip)) takesBefore = store.project.tracks[(size_t) l->first].clips[(size_t) l->second].takes.size();
        std::string why;
        try { if (clip) ops::isolateVoice (store, *clip); } catch (const std::exception& e) { why = e.what(); }
        bool added = false;
        if (clip) if (auto l = store.project.locateClip (*clip)) {
            auto& c = store.project.tracks[(size_t) l->first].clips[(size_t) l->second];
            added = c.takes.size() == takesBefore + 1 && c.activeTake == (int) takesBefore && startsWith (c.takes.back().file, "Audio/voice-")
                    && std::filesystem::exists (store.urlFor (c.takes.back())) && c.takes.back().duration > 0;
        }
        check ("isolate the voice in a clip: a new take, played", voice.size() > 500 && clip && added && sent.size() == 1
                   && sent[0].body.find ("name=\"audio\"") != std::string::npos, why);
        const auto tracksBefore = store.project.tracks.size();
        why.clear();
        Uuid id;
        try { id = ops::isolateFilmVoice (store); } catch (const std::exception& e) { why = e.what(); }
        int i = store.project.trackIndex (id);
        bool track = i >= 0 && store.project.tracks.size() == tracksBefore + 1 && store.project.tracks[(size_t) i].kind == TrackKind::dialogue
                     && store.project.tracks[(size_t) i].name == "Film voices" && store.project.tracks[(size_t) i].clips.size() == 1
                     && store.project.tracks[(size_t) i].clips[0].start == 0;
        check ("isolate the film's voices: on a voice track of their own", track && sent.size() == 2, why);
        // A short answer is an error, not a sound.
        answer = [] (const net::Request&) { return net::Response { 200, "tiny", "" }; };
        why.clear();
        try { if (clip) ops::isolateVoice (store, *clip); } catch (const std::exception& e) { why = e.what(); }
        check ("isolate the voice: a short answer is an error", startsWith (why, "ElevenLabs voice isolator: "), why);
        answer = nullptr;
        Secrets::overrideKeys.clear();
    }
}

} // namespace mt::CommandTest
