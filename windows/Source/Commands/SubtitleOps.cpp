#include "SubtitleOps.h"
#include "Services/Secrets.h"
#include "Services/DeepSeek.h"
#include "Media/Media.h"
#include <fstream>

namespace mt::ops {

using cmd::onUi;

namespace {
bool writeBytes (const Path& file, const std::string& data) {
    std::error_code ec;
    std::filesystem::create_directories (file.parent_path(), ec);
    std::ofstream f (file, std::ios::binary | std::ios::trunc);
    f.write (data.data(), (std::streamsize) data.size());
    return (bool) f;
}
struct ClearBusy { Store& s; ~ClearBusy() { setBusy (s, ""); } };
}

bool subtitlesOn (Store& s) { return s.settings().flag ("subtitlesOn", false); }

void setSubtitlesOn (Store& s, bool on) {
    s.settings().set ("subtitlesOn", on);
    s.settings().save();
    s.changed();
}

bool useSarvam (Store& s) {
    const bool wantSarvam = s.settings().string ("subtitleBy", "claude") == "sarvam";
    return Secrets::has (Secrets::Key::sarvam) && (wantSarvam || ! Secrets::has (Secrets::Key::anthropic));
}

void makeSubtitles (Store& s) {
    if (! Secrets::has (Secrets::Key::elevenLabs)) {
        onUi ([&] { s.say ("Add your ElevenLabs API key in Settings to make subtitles.", true); });
        return;
    }
    setBusy (s, "Writing down what is said");
    ClearBusy clear { s };
    try {
        auto heard = ElevenLabs::captions (extractOriginalAudio (s));
        if (heard.lines.empty()) { onUi ([&] { s.say ("No speech was found in the film's sound.", true); }); return; }
        onUi ([&] {
            s.mutate ([&] (Project& p) {
                std::vector<SubtitleLine> lines;
                for (auto& l : heard.lines) {
                    SubtitleLine x;
                    x.start = l.start; x.end = l.end; x.speaker = l.speaker; x.text = l.text;
                    lines.push_back (std::move (x));
                }
                p.subtitles = std::move (lines);
                p.subtitleLanguage = heard.language;
            }, false);
            setSubtitlesOn (s, true);
        });
        if (Secrets::has (Secrets::Key::anthropic) || Secrets::has (Secrets::Key::sarvam) || Secrets::has (Secrets::Key::deepseek)) {
            setBusy (s, "Romanising and translating");
            translateSubtitles (s);
            const auto n = heard.lines.size();
            onUi ([&] { s.say ("Subtitles are ready: " + std::to_string (n) + " lines, in the original, romanised and English."); });
        } else {
            onUi ([&] { s.say ("Subtitles are ready in the original language. Add an Anthropic, DeepSeek or Sarvam key in Settings for romanised and English."); });
        }
    } catch (const std::exception& e) {
        std::string why = e.what();
        onUi ([&] { s.say (why, true); });
    }
}

void translateSubtitles (Store& s) {
    std::vector<std::string> texts;
    std::optional<std::string> language;
    bool sarvam = false, deep = false;
    std::string deepModel;
    onUi ([&] {
        if (s.project.subtitles) for (auto& l : *s.project.subtitles) texts.push_back (l.text);
        language = s.project.subtitleLanguage;
        sarvam = useSarvam (s);
        deep = DeepSeek::chosen (s.settings().string ("assistantBackend", "claude"));
        deepModel = s.settings().string ("deepseekModel");
    });
    if (texts.empty()) return;
    auto done = sarvam ? Subtitles::sarvam (texts) : Subtitles::claude (texts, language, deep, deepModel);
    onUi ([&] {
        s.mutate ([&] (Project& p) {
            if (! p.subtitles || p.subtitles->size() != done.size()) return;
            for (size_t i = 0; i < done.size(); ++i) {
                auto& l = (*p.subtitles)[i];
                l.roman = done[i].roman.empty() ? std::nullopt : std::optional<std::string> (done[i].roman);
                l.english = done[i].english.empty() ? std::nullopt : std::optional<std::string> (done[i].english);
            }
        }, false);
    });
}

void isolateVoice (Store& s, const Uuid& id) {
    if (! Secrets::has (Secrets::Key::elevenLabs)) throw ServiceError ("Add your ElevenLabs API key in Settings to isolate a voice.");
    std::string name;
    Path source, audio;
    onUi ([&] {
        if (auto l = s.project.locateClip (id)) {
            auto& c = s.project.tracks[(size_t) l->first].clips[(size_t) l->second];
            if (auto* t = c.take()) { source = s.urlFor (*t); name = c.name; }
        }
        audio = subfolder (s, "Audio");
    });
    if (source.empty()) throw ServiceError ("That clip has no sound yet.");
    setBusy (s, "Isolating the voice in " + name);
    ClearBusy clear { s };
    auto data = ElevenLabs::isolate (source);
    auto file = audio / pathFrom ("voice-" + newId().substr (0, 8) + ".mp3");
    if (! writeBytes (file, data)) throw ServiceError ("The voice could not be written.");
    const double length = Media::duration (file);
    if (length <= 0) throw ServiceError ("ElevenLabs returned a sound that could not be read.");
    onUi ([&] {
        s.mutate ([&] (Project& p) {
            auto l = p.locateClip (id);
            if (! l) return;
            auto& c = p.tracks[(size_t) l->first].clips[(size_t) l->second];
            Take t;
            t.file = "Audio/" + utf8 (file.filename());
            t.duration = length;
            c.takes.push_back (t);
            c.activeTake = (int) c.takes.size() - 1;
        });
        s.say (name + " now plays the voice alone. The sound as it was is the take before it.");
    });
}

Uuid isolateFilmVoice (Store& s) {
    if (! Secrets::has (Secrets::Key::elevenLabs)) throw ServiceError ("Add your ElevenLabs API key in Settings to isolate the voices.");
    setBusy (s, "Isolating the voices in the film");
    ClearBusy clear { s };
    auto data = ElevenLabs::isolate (extractOriginalAudio (s));
    // The Mac writes it to a temporary file and imports it; here it goes straight into the session's Audio folder.
    Path audio;
    onUi ([&] { audio = subfolder (s, "Audio"); });
    auto file = audio / pathFrom ("Film voices-" + newId().substr (0, 8) + ".mp3");
    if (! writeBytes (file, data)) throw ServiceError ("The voices could not be written.");
    const double length = Media::duration (file);
    if (length <= 0) throw ServiceError ("ElevenLabs returned a sound that could not be read.");
    Uuid id;
    onUi ([&] {
        id = addTrack (s, TrackKind::dialogue, "Film voices");
        s.mutate ([&] (Project& p) {
            int i = p.trackIndex (id);
            if (i < 0) return;
            Clip c;
            c.name = "Film voices"; c.start = 0; c.duration = length;
            Take t;
            t.file = "Audio/" + utf8 (file.filename());
            t.duration = length;
            c.takes = { t };
            p.tracks[(size_t) i].clips.push_back (c);
        });
        s.say ("The film's voices are on their own track. Turn the film's own sound down so they are not heard twice.");
    });
    return id;
}

} // namespace mt::ops
