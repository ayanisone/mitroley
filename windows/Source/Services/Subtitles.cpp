#include "Subtitles.h"
#include "DeepSeek.h"
#include "Secrets.h"
#include <future>
#include <thread>

namespace mt::Subtitles {

std::string toString (SubtitleMode m) {
    switch (m) {
        case SubtitleMode::native: return "native";
        case SubtitleMode::roman: return "roman";
        case SubtitleMode::english: return "english";
        case SubtitleMode::both: return "both";
    }
    return "english";
}

SubtitleMode modeFrom (const std::string& s) {
    for (auto m : modes()) if (toString (m) == s) return m;
    return SubtitleMode::english;
}

std::string title (SubtitleMode m) {
    switch (m) {
        case SubtitleMode::native: return "Original";
        case SubtitleMode::roman: return "Romanised";
        case SubtitleMode::english: return "English";
        case SubtitleMode::both: return "Both";
    }
    return "English";
}

const std::vector<SubtitleMode>& modes() {
    static const std::vector<SubtitleMode> all { SubtitleMode::native, SubtitleMode::roman, SubtitleMode::english, SubtitleMode::both };
    return all;
}

// MARK: - Claude

std::string claudePrompt (const std::vector<std::string>& batch, const std::optional<std::string>& language) {
    std::string numbered;
    for (size_t i = 0; i < batch.size(); ++i) numbered += (i ? "\n" : "") + std::to_string (i + 1) + ". " + batch[i];
    return "These are subtitle lines from a film" + (language ? ", spoken in the language with code \"" + *language + "\"" : std::string()) + ". "
           "The lines may mix languages. For each line give two things:\n"
           "- \"roman\": the same words written in Latin letters the way a speaker would type them in a chat, with no "
           "diacritics. If the line is already in Latin letters, repeat it unchanged.\n"
           "- \"english\": a natural English translation, short enough to read as a subtitle. Keep names as they are. "
           "If the line is already English, repeat it unchanged.\n"
           "Answer with only a JSON array of " + std::to_string (batch.size()) + " objects, in the same order, each {\"roman\": \"...\", \"english\": \"...\"}. "
           "No other text.\n\n" + numbered;
}

net::Request claudeRequest (const std::string& key, const std::vector<std::string>& batch, const std::optional<std::string>& language) {
    net::Request r;
    r.method = "POST";
    r.url = "https://api.anthropic.com/v1/messages";
    r.timeout = 300;
    r.headers = { { "x-api-key", key }, { "anthropic-version", "2023-06-01" }, { "content-type", "application/json" } };
    r.body = Json ({ { "model", claudeModel }, { "max_tokens", 16000 },
                     { "messages", Json::array ({ { { "role", "user" }, { "content", claudePrompt (batch, language) } } }) } }).dump();
    return r;
}

std::vector<Annotated> readClaude (const net::Response& res, size_t count) {
    if (res.status == 0) throw ServiceError (res.error.empty() ? "No response from Anthropic." : res.error);
    auto obj = res.json();
    if (res.status != 200) {
        if (res.status == 401) throw ServiceError ("Anthropic did not accept the API key. Check it in Settings.");
        std::string message = "HTTP " + std::to_string (res.status);
        if (obj.is_object() && obj.contains ("error") && obj["error"].is_object() && obj["error"].contains ("message") && obj["error"]["message"].is_string())
            message = obj["error"]["message"].get<std::string>();
        throw ServiceError ("Translating the subtitles failed: " + message);
    }
    std::string text;
    if (obj.is_object() && obj.contains ("content") && obj["content"].is_array())
        for (auto& c : obj["content"]) if (c.is_object() && c.contains ("text") && c["text"].is_string()) text += c["text"].get<std::string>();
    // The array, wherever it sits in the answer.
    const auto a = text.find ('['), b = text.rfind (']');
    Json rows;
    if (a != std::string::npos && b != std::string::npos && a < b) rows = Json::parse (text.substr (a, b - a + 1), nullptr, false);
    if (! rows.is_array() || rows.size() != count)
        throw ServiceError ("Claude's translation came back in a shape that could not be read. Try again.");
    std::vector<Annotated> out;
    for (auto& r : rows) {
        auto field = [&r] (const char* k) { return r.is_object() && r.contains (k) && r[k].is_string() ? r[k].get<std::string>() : std::string(); };
        out.push_back ({ field ("roman"), field ("english") });
    }
    return out;
}

std::vector<Annotated> readDeepSeek (const std::string& text, size_t count) {
    const auto a = text.find ('['), b = text.rfind (']');
    Json rows;
    if (a != std::string::npos && b != std::string::npos && a < b) rows = Json::parse (text.substr (a, b - a + 1), nullptr, false);
    if (! rows.is_array() || rows.size() != count)
        throw ServiceError ("DeepSeek's translation came back in a shape that could not be read. Try again.");
    std::vector<Annotated> out;
    for (auto& r : rows) {
        auto field = [&r] (const char* k) { return r.is_object() && r.contains (k) && r[k].is_string() ? r[k].get<std::string>() : std::string(); };
        out.push_back ({ field ("roman"), field ("english") });
    }
    return out;
}

std::vector<Annotated> claude (const std::vector<std::string>& lines, const std::optional<std::string>& language, bool deepseekChosen, const std::string& deepseekModel) {
    // DeepSeek does this when it is the assistant chosen in Settings, or when it is the only key there is.
    auto deepKey = Secrets::get (Secrets::Key::deepseek);
    const bool deep = deepKey && (deepseekChosen || ! Secrets::has (Secrets::Key::anthropic));
    auto key = Secrets::get (Secrets::Key::anthropic);
    if (! deep && ! key) throw ServiceError ("Add an Anthropic or DeepSeek API key in Settings to romanise and translate the subtitles.");
    std::vector<Annotated> out;
    for (size_t i = 0; i < lines.size(); i += batchSize) {
        std::vector<std::string> batch (lines.begin() + (ptrdiff_t) i, lines.begin() + (ptrdiff_t) std::min (lines.size(), i + batchSize));
        if (deep) {
            auto part = readDeepSeek (DeepSeek::ask (claudePrompt (batch, language), *deepKey, deepseekModel), batch.size());
            out.insert (out.end(), part.begin(), part.end());
            continue;
        }
        auto part = readClaude (net::send (claudeRequest (*key, batch, language)), batch.size());
        out.insert (out.end(), part.begin(), part.end());
    }
    return out;
}

// MARK: - Sarvam

net::Request sarvamRequest (const std::string& key, const std::string& path, const Json& body) {
    net::Request r;
    r.method = "POST";
    r.url = "https://api.sarvam.ai/" + path;
    r.timeout = 60;
    r.headers = { { "api-subscription-key", key }, { "Content-Type", "application/json" } };
    r.body = body.dump();
    return r;
}

net::Request sarvamTranslateRequest (const std::string& key, const std::string& text) {
    return sarvamRequest (key, "translate", { { "input", text }, { "source_language_code", "auto" }, { "target_language_code", "en-IN" },
                                              { "model", "mayura:v1" }, { "mode", "modern-colloquial" } });
}

net::Request sarvamTransliterateRequest (const std::string& key, const std::string& text) {
    return sarvamRequest (key, "transliterate", { { "input", text }, { "source_language_code", "auto" }, { "target_language_code", "en-IN" } });
}

std::string readSarvam (const net::Response& res, const std::string& field, bool& retry) {
    retry = false;
    if (res.status == 0) throw ServiceError (res.error.empty() ? "No response from Sarvam." : res.error);
    auto obj = res.json();
    if (res.status == 200) return obj.is_object() && obj.contains (field) && obj[field].is_string() ? obj[field].get<std::string>() : std::string();
    std::string message = "HTTP " + std::to_string (res.status);
    if (obj.is_object() && obj.contains ("error") && obj["error"].is_object() && obj["error"].contains ("message") && obj["error"]["message"].is_string())
        message = obj["error"]["message"].get<std::string>();
    if (res.status == 403) throw ServiceError ("Sarvam did not accept the API key. Check it in Settings.");
    // Busy or rate limited: the caller waits a little and asks again.
    if (res.status == 429 || res.status >= 500) retry = true;
    throw ServiceError ("Sarvam: " + message);
}

std::string sarvamCall (const net::Request& req, const std::string& field) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        bool retry = false;
        try { return readSarvam (net::send (req), field, retry); }
        catch (const ServiceError&) {
            if (! retry || attempt >= 2) throw;
        }
        std::this_thread::sleep_for (std::chrono::duration<double> ((1 + attempt * 2) * retryWait));
    }
    return {};
}

namespace {
/// Decodes UTF-8 into code points (bad bytes come out as themselves).
std::u32string codePoints (const std::string& s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char) s[i];
        int n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
        if (i + (size_t) n > s.size()) n = 1;
        char32_t v = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
        for (int k = 1; k < n; ++k) v = (v << 6) | ((unsigned char) s[i + (size_t) k] & 0x3F);
        out += v;
        i += (size_t) n;
    }
    return out;
}
}

bool isLatin (const std::string& s) {
    for (auto c : codePoints (s)) if (c >= 0x250) return false;
    return true;
}

std::string prefix (const std::string& s, size_t n) {
    size_t count = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (((unsigned char) s[i] & 0xC0) == 0x80) continue;
        if (count++ == n) return s.substr (0, i);
    }
    return s;
}

std::vector<Annotated> sarvam (const std::vector<std::string>& lines) {
    auto key = Secrets::get (Secrets::Key::sarvam);
    if (! key) throw ServiceError ("Add your Sarvam API key in Settings to use Sarvam for subtitles.");
    std::vector<Annotated> out;
    for (auto& line : lines) {
        // Lines already in Latin letters need no romanising; anything over the service's limit is cut to fit.
        const auto text = prefix (line, 900);
        const bool latin = isLatin (text);
        // The two asks for a line go together, as the Mac's async lets do.
        auto roman = latin ? std::future<std::string>()
                           : std::async (std::launch::async, [&] { return sarvamCall (sarvamTransliterateRequest (*key, text), "transliterated_text"); });
        auto english = sarvamCall (sarvamTranslateRequest (*key, text), "translated_text");
        out.push_back ({ latin ? text : roman.get(), english });
    }
    return out;
}

// MARK: - On the picture

const SubtitleLine* lineAt (const std::vector<SubtitleLine>& lines, double t) {
    for (auto& l : lines) if (t >= l.start && t <= l.end + 0.15) return &l;
    return nullptr;
}

Words words (const SubtitleLine& l, SubtitleMode mode) {
    switch (mode) {
        case SubtitleMode::native: return { std::nullopt, l.text };
        case SubtitleMode::roman: return { std::nullopt, l.roman.value_or (l.text) };
        case SubtitleMode::english: return { std::nullopt, l.english.value_or (l.text) };
        case SubtitleMode::both: return { l.english ? std::optional<std::string> (l.text) : std::nullopt, l.english.value_or (l.text) };
    }
    return { std::nullopt, l.text };
}

} // namespace mt::Subtitles
