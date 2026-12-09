#include "SubtitleSheet.h"
#include "Commands/SubtitleOps.h"
#include "Services/Secrets.h"
#include <atomic>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

namespace mt {

namespace {
constexpr float kWidth = 380;
std::atomic<bool> busyNow { false };
const std::vector<std::string> places { "bottom", "top", "left", "right" };

/// The language's name in English, from the code ElevenLabs gave ("hin", "en"), else the code itself.
std::string languageName (const std::string& code) {
#ifdef _WIN32
    std::wstring w (code.begin(), code.end());
    wchar_t name[128] {};
    if (GetLocaleInfoEx (w.c_str(), LOCALE_SENGLISHLANGUAGENAME, name, 128) > 0) {
        std::string out;
        for (wchar_t* p = name; *p; ++p) out += (char) (*p < 128 ? *p : '?');
        if (! out.empty() && out != "Unknown") return out;
    }
#endif
    return code;
}

std::vector<SubtitleLine> lines (Store& s) { return s.project.subtitles.value_or (std::vector<SubtitleLine> {}); }
bool translated (Store& s) {
    for (auto& l : lines (s)) if (l.english) return true;
    return false;
}
}

bool SubtitleSheet::working() { return busyNow; }

SubtitleSheet::SubtitleSheet (Store& s) : Sheet (s, kWidth) {
    Store* st = &s;
    show.label = "Show on the picture";
    show.on = [st] { return ops::subtitlesOn (*st); };
    show.click = [this, st] (const visage::MouseEvent&) { ops::setSubtitlesOn (*st, ! ops::subtitlesOn (*st)); show.redraw(); };

    auto setPref = [st] (const char* key, Json v) { st->settings().set (key, std::move (v)); st->settings().save(); st->changed(); };
    mode.onSelect = [setPref] (int i) { setPref ("subtitleMode", Subtitles::toString (Subtitles::modes()[(size_t) i])); };
    place.onSelect = [setPref] (int i) { setPref ("subtitlePlace", places[(size_t) i]); };
    size.setReset (20);
    back.setReset (0.55);
    ink.setReset (1);
    size.label = [] (double v) { return std::to_string ((int) std::round (v)) + " pt"; };
    back.label = [] (double v) { return std::to_string ((int) std::round (v * 100)) + "%"; };
    ink.label = back.label;
    size.onChange = [setPref] (double v) { setPref ("subtitleSize", std::round (v)); };
    back.onChange = [setPref] (double v) { setPref ("subtitleBack", v); };
    ink.onChange = [setPref] (double v) { setPref ("subtitleInk", v); };

    make.onClick = [this] { run (true); };
    english.onClick = [this] { run (false); };
    close.onClick = [this] { if (dismiss) dismiss(); };
    buttons.addChild (&make);
    buttons.addChild (&english);
    buttons.addChild (&spinner);
    buttons.addChild (&close);
    buttons.onResize() += [this] {
        const float mw = std::max (120.0f, make.idealWidth()), ew = english.idealWidth();
        make.setBounds (0, 0, mw, PillButton::kHeight);
        english.setBounds (mw + 8, 0, ew, PillButton::kHeight);
        const float sx = (english.isVisible() ? mw + 8 + ew : mw) + 10;
        spinner.setBounds (sx, (PillButton::kHeight - 18) / 2, 18, 18);
        close.setBounds (buttons.width() - 80, 0, 80, PillButton::kHeight);
    };

    auto has = [st] { return ! lines (*st).empty(); };
    title ("Subtitles");
    text ("momolay listens to the film's own sound and writes down what is said, in the language it is spoken in. Claude then gives every line in Latin letters and in English.")
        .shown = [has] { return ! has(); };
    control (show, 20).shown = has;
    text ([st] {
        auto n = lines (*st).size();
        std::string out = std::to_string (n) + (n == 1 ? " line" : " lines");
        if (st->project.subtitleLanguage) out += " \xc2\xb7 spoken in " + languageName (*st->project.subtitleLanguage);
        return out;
    }).shown = has;
    labelled ("Show", mode, mode.idealHeight(), mode.idealWidth()).shown = has;
    text ("Only the original is here so far. Romanised and English are made by Claude or Sarvam and need one of their keys in Settings.")
        .shown = [has, st] { return has() && ! translated (*st); };
    labelled ("Size", size, Slide::kHeight, 200).shown = has;
    labelled ("Plate behind", back, Slide::kHeight, 200).shown = has;
    labelled ("Words", ink, Slide::kHeight, 200).shown = has;
    // Ready-made places, for when the words sit on something that matters in the picture. On a tall film the sides are
    // empty, so the words can stand beside the picture and cover nothing.
    labelled ("Place", place, place.idealHeight(), place.idealWidth()).shown = has;
    text ([st] {
        return st->settings().string ("subtitlePlace", "bottom") == "free"
                   ? std::string ("Dragged to a place of its own. Choose one above to put it back.")
                   : std::string ("Bottom and Top sit on the picture's own edges; Left and Right stand just beside it. Or drag the words anywhere.");
    }).shown = has;
    control (buttons, PillButton::kHeight);
    text ("Making subtitles uses ElevenLabs credits for the listening, and a small amount of Claude Sonnet or Sarvam for the romanised and English lines. Choose which in Settings.")
        .colour = [] { return vc (Theme::tertiary()); };
    token = store.listen ([this] { refresh(); });
    refresh();
}

SubtitleSheet::~SubtitleSheet() { store.unlisten (token); }

void SubtitleSheet::refresh() {
    const bool any = ! lines (store).empty(), going = busyNow;
    auto m = Subtitles::modeFrom (store.settings().string ("subtitleMode", "english"));
    for (size_t i = 0; i < Subtitles::modes().size(); ++i) if (Subtitles::modes()[i] == m && mode.selected() != (int) i) mode.setSelected ((int) i, false);
    auto p = store.settings().string ("subtitlePlace", "bottom");
    for (size_t i = 0; i < places.size(); ++i) if (places[i] == p && place.selected() != (int) i) place.setSelected ((int) i, false);
    size.setValue (std::clamp (store.settings().number ("subtitleSize", 20), 12.0, 44.0));
    back.setValue (std::clamp (store.settings().number ("subtitleBack", 0.55), 0.0, 0.9));
    ink.setValue (std::clamp (store.settings().number ("subtitleInk", 1), 0.35, 1.0));
    make.setText (any ? "Make Again" : "Make Subtitles");
    const bool canRun = ! going && store.project.video.has_value();
    make.setEnabled (canRun);
    english.setVisible (any && ! translated (store));
    english.setEnabled (canRun);
    spinner.setVisible (going);
    spinner.setRunning (going);
    show.redraw();
    buttons.resized();
    relayout();
}

void SubtitleSheet::run (bool makeThem) {
    if (busyNow) return;
    if (makeThem && ! Secrets::has (Secrets::Key::elevenLabs)) {
        store.say ("Add your ElevenLabs API key in Settings to make subtitles.", true);
        return;
    }
    busyNow = true;
    refresh();
    Store* st = &store;
    std::thread ([st, makeThem] {
        std::string why;
        try {
            if (makeThem) ops::makeSubtitles (*st);
            else ops::translateSubtitles (*st);
        } catch (const std::exception& e) { why = e.what(); }
        busyNow = false;
        visage::runOnEventThread ([st, why] { if (! why.empty()) st->say (why, true); st->changed(); });
    }).detach();
}

} // namespace mt
