// Subtitles (Subtitles.swift): what is said in the film, read on the picture. ElevenLabs writes down the words in the
// language they were spoken in (ElevenLabs::captions); Claude Sonnet or Sarvam then gives each line in Latin letters
// and in English. As with the other services, each request is built by a function of its own, so it can be checked
// offline without being sent, and each answer is read by one, so canned answers can be checked too.
#pragma once

#include "ElevenLabs.h"
#include "Model/Model.h"

namespace mt {

/// How subtitles are shown.
enum class SubtitleMode { native, roman, english, both };

namespace Subtitles {
    std::string toString (SubtitleMode);
    SubtitleMode modeFrom (const std::string&);   // English for anything unknown, as the Mac's default
    std::string title (SubtitleMode);             // Original, Romanised, English, Both
    const std::vector<SubtitleMode>& modes();

    /// One line in Latin letters and in English.
    struct Annotated { std::string roman, english; };

    // Claude (Translator)
    inline const char* claudeModel = "claude-sonnet-5-5";
    /// Lines go to Claude 60 at a time, so a long film does not run past what one answer can hold.
    constexpr size_t batchSize = 60;
    std::string claudePrompt (const std::vector<std::string>& batch, const std::optional<std::string>& language);
    net::Request claudeRequest (const std::string& key, const std::vector<std::string>& batch, const std::optional<std::string>& language);
    /// Reads Claude's answer for a batch of `count` lines; throws ServiceError with the Mac's words when it cannot.
    std::vector<Annotated> readClaude (const net::Response&, size_t count);
    /// With Claude, or with DeepSeek when it is the assistant chosen in Settings or the only key saved (Subtitles.swift).
    std::vector<Annotated> claude (const std::vector<std::string>& lines, const std::optional<std::string>& language,
                                   bool deepseekChosen = false, const std::string& deepseekModel = {});
    /// Reads DeepSeek's answer (words with a JSON array in them) for a batch of `count` lines.
    std::vector<Annotated> readDeepSeek (const std::string& text, size_t count);

    // Sarvam: made for Indian languages. Each line is turned into Latin letters and into English, one request for each.
    net::Request sarvamRequest (const std::string& key, const std::string& path, const Json& body);
    net::Request sarvamTranslateRequest (const std::string& key, const std::string& text);
    net::Request sarvamTransliterateRequest (const std::string& key, const std::string& text);
    /// The answer's field, or what went wrong. `retry` is set when the service was busy (429 or 5xx) and may be asked again.
    std::string readSarvam (const net::Response&, const std::string& field, bool& retry);
    /// Sends with up to three tries, waiting 1 s then 3 s when busy (scaled by `retryWait`, which the offline checks set to 0).
    std::string sarvamCall (const net::Request&, const std::string& field);
    inline double retryWait = 1;
    /// True when every code point is below U+0250 (Latin, with its extensions): no romanising needed.
    bool isLatin (const std::string&);
    /// The first `n` code points (Sarvam takes up to 900 characters a line).
    std::string prefix (const std::string&, size_t n);
    std::vector<Annotated> sarvam (const std::vector<std::string>& lines);

    /// The subtitle at t (it stays 0.15 s past its end), or none.
    const SubtitleLine* lineAt (const std::vector<SubtitleLine>&, double t);
    /// What is shown for a line in a mode: the main words, and with Both, the original over the English.
    struct Words { std::optional<std::string> top; std::string main; };
    Words words (const SubtitleLine&, SubtitleMode);
}

} // namespace mt
