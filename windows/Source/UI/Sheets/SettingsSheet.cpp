#include "SettingsSheet.h"
#include "Services/Secrets.h"
#include "Services/DeepSeek.h"
#include <thread>
#include "UI/Look/ThemePicker.h"

namespace mt {

namespace {
constexpr float kWidth = 460, rowH = 26;

void makeSwitch (mixer::Switch& s, Store& store, const std::string& key, const std::string& label, bool fallback) {
    s.label = label;
    Store* st = &store;
    s.on = [st, key, fallback] { return st->settings().flag (key, fallback); };
    s.click = [st, key, fallback, &s] (const visage::MouseEvent&) {
        st->settings().set (key, ! st->settings().flag (key, fallback));
        st->settings().save();
        s.redraw();
        st->changed();
    };
}
}

SettingsSheet::SettingsSheet (Store& s) : Sheet (s, kWidth) {
    Store* st = &s;
    auto picker = [st] (std::vector<Picker::Option> o, const std::string& key, const std::string& fallback) {
        return std::make_unique<Picker> (std::move (o), [st, key, fallback] { return st->settings().string (key, fallback); },
                                         [st, key] (const std::string& v) { st->settings().set (key, v); st->settings().save(); st->changed(); });
    };
    elevenModel = picker ({ { "eleven_text_to_sound_v2", "Sound effects v2" }, { "eleven_text_to_sound_v3", "Sound effects v3" } }, "elevenModel", "eleven_text_to_sound_v3");
    elevenMusic = picker ({ { "music_v2_5", "Music v2.5" }, { "music_v2", "Music v2" } }, "elevenMusic", "music_v2_5");
    elevenFormat = picker ({ { "mp3_44100_128", "MP3 128 kbps" }, { "mp3_44100_192", "MP3 192 kbps (Creator plan)" }, { "wav_48000", "WAV 48 kHz" } },
                           "elevenFormat", "mp3_44100_128");
    std::vector<Picker::Option> formats;
    for (auto f : { MixFormat::atmos714, MixFormat::surround51, MixFormat::binaural, MixFormat::stereo }) formats.push_back ({ toString (f), mt::title (f) });
    defaultFormat = picker (formats, "defaultMixFormat", toString (MixFormat::atmos714));
    // The number settings are kept as numbers, as UserDefaults keeps them on the Mac.
    autosave = std::make_unique<Picker> (std::vector<Picker::Option> { { "0", "After every change" }, { "60", "Every minute" }, { "300", "Every 5 minutes" }, { "600", "Every 10 minutes" } },
        [st] { return std::to_string ((int) st->settings().number ("autosaveSeconds", 0)); },
        [st] (const std::string& v) { st->settings().set ("autosaveSeconds", std::stod (v)); st->settings().save(); });
    sliders = std::make_unique<Picker> (std::vector<Picker::Option> { { "gradient", "Track colour, fading in" }, { "accent", "Theme colour, fading in" }, { "classic", "Flat colour (as before)" } },
        [st] { return st->settings().string ("controlLook", "gradient"); },
        [st] (const std::string& v) { st->settings().set ("controlLook", v); st->settings().save(); Theme::setControls (v); st->changed(); });
    mixerStyle = picker ({ { "console", "Console" }, { "classic", "Cards (as before)" } }, "mixerStyle", "console");
    cables = std::make_unique<Picker> (std::vector<Picker::Option> { { "0", "Fading into where they go" }, { "1", "Dotted" }, { "2", "Flat colour (as before)" } },
        [st] { return std::to_string ((int) st->settings().number ("cableLook", 0)); },
        [st] (const std::string& v) { st->settings().set ("cableLook", std::stoi (v)); st->settings().save(); st->changed(); });
    {
        // Arrangement background (Panels.swift): kept as a number, as UserDefaults keeps laneTint on the Mac.
        std::vector<Picker::Option> o;
        for (auto& t : Theme::tints) o.push_back ({ std::to_string (t.value), t.name });
        arrangement = std::make_unique<Picker> (std::move (o),
            [st] {
                const double v = st->arrangementTint();
                for (auto& t : Theme::tints) if (std::abs (t.value - v) < 0.01) return std::to_string (t.value);
                return std::to_string (v);
            },
            [st] (const std::string& v) { st->setArrangementTint (std::stod (v)); });
    }
    claudeModel = picker ({ { "claude-opus-5-5", "Claude Opus 5.5" }, { "claude-fable-5-2", "Claude Fable 5.2" }, { "claude-sonnet-5-5", "Claude Sonnet 5.5" } },
                          "claudeModel", "claude-opus-5-5");
    assistant = picker ({ { "claude", "Claude" }, { "deepseek", "DeepSeek" } }, "assistantBackend", "claude");
    deepseekModel = picker ({ { "", "The first one DeepSeek offers" } }, "deepseekModel", "");
    subtitleBy = picker ({ { "claude", "Claude Sonnet" }, { "sarvam", "Sarvam" } }, "subtitleBy", "claude");
    makeSwitch (startupSound, s, "startupSound", "Play a sound when momolay opens", true);
    makeSwitch (pointer, s, "backdropPointer", "The picture reacts to the pointer (experimental)", true);
    makeSwitch (hintBox, s, "hintBox", "Hint box in the corner: says what the pointer is on", true);
    makeSwitch (showCables, s, "showCables", "Cables under the mixer's strips", true);
    makeSwitch (vitals, s, "vitalsOn", "Resource monitor in a corner: processor, memory, audio load, frame rate, session size", false);
    makeSwitch (hoverHelp, s, "hoverHelp", "Show a hint when the pointer rests on a button", true);
    themes = std::make_unique<ThemePicker> (s);

    exportsChoose.onClick = [this] {
        auto now = store.settings().string ("exportsFolder");
        if (auto p = Sheets::chooseFolder ("Choose the folder exports are written to.", now.empty() ? store.folder : pathFrom (now))) {
            store.settings().set ("exportsFolder", utf8 (*p)); store.settings().save(); relayout();
        }
    };
    exportsDefault.onClick = [this] { store.settings().remove ("exportsFolder"); store.settings().save(); relayout(); };
    cancel.onClick = [this] { if (dismiss) dismiss(); };
    saveButton.onClick = [this] { save(); };
    buttons.addChild (&cancel);
    buttons.addChild (&saveButton);
    buttons.onResize() += [this] {
        const float w = buttons.width();
        saveButton.setBounds (w - 74, 0, 74, PillButton::kHeight);
        cancel.setBounds (w - 74 - 8 - 80, 0, 80, PillButton::kHeight);
    };

    title ("Settings");
    section ("ElevenLabs");
    eleven.setPlaceholder (Secrets::has (Secrets::Key::elevenLabs) ? "Paste a new key to replace the saved one" : "API key");
    control (eleven, 28);
    text ([this] { return elevenProblem ? *elevenProblem : Secrets::hint (Secrets::Key::elevenLabs).value_or (""); },
          [this] { return vc (elevenProblem ? Theme::danger() : Theme::secondary()); });
    labelled ("Model", *elevenModel, PillButton::kHeight, 190);
    labelled ("Music", *elevenMusic, PillButton::kHeight, 190);
    labelled ("Quality", *elevenFormat, PillButton::kHeight, 230);

    section ("Mixing");
    labelled ("Format for new sessions", *defaultFormat, PillButton::kHeight, 150);

    section ("Sessions and files");
    auto& ex = labelled ("Exports go in", exportsChoose, PillButton::kHeight, 92);
    ex.text = [this] {
        auto f = store.settings().string ("exportsFolder");
        return "Exports go in   " + (f.empty() ? std::string ("each session's own Exports folder") : Sheets::shortPath (pathFrom (f)));
    };
    control (exportsDefault, PillButton::kHeight, 80).shown = [this] { return ! store.settings().string ("exportsFolder").empty(); };
    rows.back().alignRight = true;
    labelled ("Save automatically", *autosave, PillButton::kHeight, 180);
    control (startupSound, 20);
    text ("Theme");
    control (*themes, 300);
    labelled ("Sliders", *sliders, PillButton::kHeight, 210);
    labelled ("Mixer", *mixerStyle, PillButton::kHeight, 170);
    control (showCables, 20);
    labelled ("Cables", *cables, PillButton::kHeight, 210);
    labelled ("Arrangement background", *arrangement, PillButton::kHeight, 170);
    control (pointer, 20);
    control (vitals, 20);
    control (hintBox, 20);
    control (hoverHelp, 20);
    text ("Hints apply the next time momolay is opened. Ctrl+S saves at any time, and the session is always saved when you quit.");

    section ("Claude");
    anthropic.setPlaceholder (Secrets::has (Secrets::Key::anthropic) ? "Paste a new key to replace the saved one" : "Anthropic API key");
    control (anthropic, 28);
    text ([this] { return anthropicProblem ? *anthropicProblem : Secrets::hint (Secrets::Key::anthropic).value_or (""); },
          [this] { return vc (anthropicProblem ? Theme::danger() : Theme::secondary()); });
    labelled ("Model", *claudeModel, PillButton::kHeight, 170);
    section ("DeepSeek");
    labelled ("Assistant", *assistant, PillButton::kHeight, 150);
    deepseek.setPlaceholder (Secrets::has (Secrets::Key::deepseek) ? "Paste a new key to replace the saved one" : "DeepSeek API key (optional)");
    control (deepseek, 28);
    text ([this] { return deepseekProblem ? *deepseekProblem : Secrets::hint (Secrets::Key::deepseek).value_or (""); },
          [this] { return vc (deepseekProblem ? Theme::danger() : Theme::secondary()); });
    labelled ("Model", *deepseekModel, PillButton::kHeight, 220);
    text ("Use DeepSeek in place of Claude, for example when Claude credits run out. It runs the same commands on the session. It cannot see "
          "pictures, so it works from the session, the scenes, the storyboard and transcripts, not from frames of the film. The model list "
          "comes from DeepSeek once the key is saved; the first one it offers is used until you choose.");
    section ("Sarvam");
    sarvam.setPlaceholder (Secrets::has (Secrets::Key::sarvam) ? "Paste a new key to replace the saved one" : "Sarvam API key (optional)");
    control (sarvam, 28);
    text ([this] { return sarvamProblem ? *sarvamProblem : Secrets::hint (Secrets::Key::sarvam).value_or (""); },
          [this] { return vc (sarvamProblem ? Theme::danger() : Theme::secondary()); });
    labelled ("Subtitles into English by", *subtitleBy, PillButton::kHeight, 150);
    text ("Sarvam is made for Indian languages. It turns subtitle lines into Latin letters and into English. The listening itself is still done by "
          "ElevenLabs, which gives the time of every word; Sarvam's own listening only takes clips under 30 seconds.");
    text ("Keys are stored on this computer in a file only your Windows account can open, and are sent only to the service they belong to. "
          "When Claude works on a session, frames of the video and the storyboard are sent to Anthropic. With DeepSeek as the assistant, the session's "
          "details and the storyboard are sent to DeepSeek, and no pictures.");
    text ([this] { return saved; }, [] { return vc (Colour::hex (0x4dd980)); });
    control (buttons, PillButton::kHeight);
    eleven.editor.onEscapeKey() = [this] { if (dismiss) dismiss(); };
    anthropic.editor.onEscapeKey() = [this] { if (dismiss) dismiss(); };
    sarvam.editor.onEscapeKey() = [this] { if (dismiss) dismiss(); };
    sarvam.editor.onEnterKey() = [this] { save(); };
    deepseek.editor.onEscapeKey() = [this] { if (dismiss) dismiss(); };
    deepseek.editor.onEnterKey() = [this] { save(); };
    eleven.editor.onEnterKey() = [this] { save(); };
    anthropic.editor.onEnterKey() = [this] { save(); };
}

SettingsSheet::~SettingsSheet() { *alive = false; }

void SettingsSheet::listDeepSeekModels() {
    auto key = Secrets::get (Secrets::Key::deepseek);
    if (! key) return;
    auto life = alive;
    std::thread ([this, life, k = *key] {
        std::vector<std::string> list;
        try { list = DeepSeek::models (k); } catch (...) {}
        visage::runOnEventThread ([this, life, list] {
            if (! *life) return;
            std::vector<Picker::Option> o { { "", "The first one DeepSeek offers" } };
            for (auto& m : list) o.push_back ({ m, m });
            // A model named before that this key does not list stays choosable.
            const auto now = store.settings().string ("deepseekModel");
            if (! now.empty() && std::find (list.begin(), list.end(), now) == list.end()) o.push_back ({ now, now });
            deepseekModel->setOptions (std::move (o));
        });
    }).detach();
}

void SettingsSheet::resized() {
    // The theme picker decides its own height at this width.
    for (auto& r : rows) if (r.frame == themes.get()) r.height = themes->idealHeight (sheetWidth - 2 * pad);
    Sheet::resized();
}

void SettingsSheet::opened() {
    listDeepSeekModels();
    for (auto& r : rows) if (r.frame == themes.get()) r.height = themes->idealHeight (sheetWidth - 2 * pad);
    relayout();
}

void SettingsSheet::save() {
    // Keys are checked for their shape before they are stored, so a bad paste is caught here and not at the first request.
    // (The Mac also asks ElevenLabs whether the key works; that call is left out here.)
    const auto e = trim (eleven.text()), a = trim (anthropic.text()), sv = trim (sarvam.text()), ds = trim (deepseek.text());
    deepseekProblem = ds.empty() ? std::nullopt : Secrets::problem (ds);
    elevenProblem = e.empty() ? std::nullopt : Secrets::problem (e);
    anthropicProblem = a.empty() ? std::nullopt : Secrets::problem (a);
    sarvamProblem = sv.empty() ? std::nullopt : Secrets::problem (sv);
    saved.clear();
    if (! elevenProblem && ! e.empty()) {
        if (Secrets::set (Secrets::Key::elevenLabs, e)) { eleven.setText (""); saved = "Key saved."; }
        else elevenProblem = "The key could not be stored.";
    }
    if (! anthropicProblem && ! a.empty()) {
        if (Secrets::set (Secrets::Key::anthropic, a)) { anthropic.setText (""); saved = "Key saved."; }
        else anthropicProblem = "The key could not be stored.";
    }
    if (! sarvamProblem && ! sv.empty()) {
        if (Secrets::set (Secrets::Key::sarvam, sv)) { sarvam.setText (""); saved = "Key saved."; }
        else sarvamProblem = "The key could not be stored.";
    }
    if (! deepseekProblem && ! ds.empty()) {
        if (Secrets::set (Secrets::Key::deepseek, ds)) { deepseek.setText (""); saved = "Key saved."; listDeepSeekModels(); }
        else deepseekProblem = "The key could not be stored.";
    }
    store.settings().save();
    if (! elevenProblem && ! anthropicProblem && ! sarvamProblem && ! deepseekProblem && e.empty() && a.empty() && sv.empty() && ds.empty()) { if (dismiss) dismiss(); return; }
    relayout();
}

std::string SettingsSheet::pref (const std::string& key, const std::string& fallback) const { return store.settings().string (key, fallback); }
void SettingsSheet::setPref (const std::string& key, Json v) { store.settings().set (key, std::move (v)); store.settings().save(); }

} // namespace mt
