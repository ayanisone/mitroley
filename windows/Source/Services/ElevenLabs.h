// ElevenLabs (Services.swift, Voice.swift, Dubbing.swift): sound effects, music, stems, speech, voices, transcription
// and dubbing. Each call is split in two: a function that builds the request (checked offline, never sent there)
// and one that sends it and reads the answer. The sending ones block: call them off the interface thread.
#pragma once

#include "Http.h"
#include <stdexcept>

namespace mt {

struct ServiceError : std::runtime_error {
    explicit ServiceError (const std::string& m) : std::runtime_error (m) {}
};

struct Voice {
    std::string id, name, accent, gender, age, about;
    std::optional<std::string> owner;   // set for shared-library voices not in the account yet
    std::string detail() const;
};

struct SpokenLine { std::string speaker, text; double start = 0, end = 0; };

struct VoiceSettings;

namespace ElevenLabs {
    /// Model ids and the output format, from Settings (the Mac's UserDefaults keys). Set by the app; unset = defaults.
    inline std::function<std::string (const std::string& key, const std::string& fallback)> setting;
    std::string outputFormat();     // elevenFormat, "mp3_44100_128"
    std::string model();            // elevenModel, "eleven_text_to_sound_v3"
    std::string musicModel();       // elevenMusic, "music_v2_5"
    std::string voiceModel();       // elevenVoice, "eleven_multilingual_v2"

    /// The saved key, checked; throws ServiceError with `missing` when there is none.
    std::string key (const std::string& missing = "Add your ElevenLabs API key in Settings.");

    struct Audio { std::string data, ext; };

    net::Request soundEffectRequest (const std::string& key, const std::string& prompt, std::optional<double> duration, double influence, bool loop);
    Audio soundEffect (const std::string& prompt, std::optional<double> duration, double influence, bool loop);

    net::Request musicRequest (const std::string& key, const Json& chunks);
    Audio music (const Json& chunks);

    net::Request stemsRequest (const std::string& key, const std::string& fileBytes, const std::string& boundary);
    std::string stems (const Path& file);   // a zip

    net::Request transcribeRequest (const std::string& key, const std::string& model, const std::string& fileBytes, const std::string& filename,
                                    const std::string& type, const std::string& boundary);
    std::vector<SpokenLine> transcribe (const Path& file);
    /// The words of a speech-to-text answer joined into lines (a new line when the speaker changes or after 0.9 s).
    std::vector<SpokenLine> lines (const Json& answer);
    /// What ElevenLabs heard in a recording: the speech-to-text answer (scribe_v2, else scribe_v1).
    Json heard (const Path& file);
    /// The film's speech cut for reading on screen (ElevenLabs.captions): short lines that end at a pause, a full stop
    /// or a change of speaker, none longer than two lines of a subtitle or about six seconds; and the language.
    struct Captions { std::vector<SpokenLine> lines; std::optional<std::string> language; };
    Captions captionLines (const Json& answer);
    Captions captions (const Path& file);

    /// The voice isolator: everything but the voice taken out of a recording. Returns the voice alone, as MP3.
    net::Request isolateRequest (const std::string& key, const std::string& fileBytes, const std::string& ext, const std::string& boundary);
    std::string isolate (const Path& file);

    net::Request voicesRequest (const std::string& key, std::optional<std::string> search, std::optional<std::string> token);
    std::vector<Voice> voices (std::optional<std::string> search = {});
    net::Request sharedVoicesRequest (const std::string& key, std::optional<std::string> search, std::optional<std::string> accent, std::optional<std::string> gender);
    std::vector<Voice> sharedVoices (std::optional<std::string> search, std::optional<std::string> accent, std::optional<std::string> gender);
    std::vector<Voice> parseVoices (const Json&);
    std::vector<Voice> parseSharedVoices (const Json&);
    std::string addShared (const std::string& owner, const std::string& voice, const std::string& name);

    net::Request speechRequest (const std::string& key, const std::string& text, const std::string& voice, const VoiceSettings* settings);
    Audio speech (const std::string& text, const std::string& voice, const VoiceSettings* settings);
    std::vector<std::pair<std::string, std::string>> speechModels();

    /// Asks ElevenLabs whether it accepts a key. Costs nothing.
    std::pair<bool, std::string> verify (const std::string& key);

    /// What went wrong, from an error answer.
    std::string describe (const std::string& body, int status);

    /// A boundary like the Mac's: "mitroley-" and a fresh id (the app's name here).
    std::string boundary();
}

namespace Dubbing {
    struct Language { const char* code; const char* name; };
    const std::vector<Language>& languages();
    std::string name (const std::string& code);
    net::Request startRequest (const std::string& key, const std::string& fileBytes, const std::string& filename, const std::string& language,
                               const std::string& name, const std::string& boundary);
    std::string start (const Path& file, const std::string& language, const std::string& name);
    std::pair<std::string, std::optional<std::string>> status (const std::string& id);
    std::string audio (const std::string& id, const std::string& language);
}

} // namespace mt
