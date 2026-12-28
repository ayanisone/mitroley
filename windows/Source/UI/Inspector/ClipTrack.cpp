// The clip and track panels (Inspector.swift ClipPanel and TrackPanel) and the sections a track shows by kind:
// the score (MoreUI.swift ScoreSection), the voice-over (Voice.swift VoiceOverSection, interface only), footsteps
// (StepsSection), the sound preset (SoundPresets.swift PresetSection) and plug-ins (Plugins.swift PluginSection).
#include "Inspector.h"
#include "StoreEdits.h"
#include "Engine/Plugins.h"
#include "UI/PluginWindows.h"
#include "UI/Mixer/Panels.h"
#include "UI/Mixer/MixerActions.h"
#include <thread>
#include "UI/Timeline/TimelineEdits.h"

namespace mt::insp {

using K = Selection::Kind;
using H = edits::Hooks;

static auto ender (Store& s) { return [&s] { s.commit(); }; }
static Text say (std::string t) { return [t] { return t; }; }
static std::string plural (int n, const std::string& word) { return std::to_string (n) + " " + word + (n == 1 ? "" : "s"); }
static bool blank (const std::string& t) { return trim (t).empty(); }

/// A small stepper: minus and plus beside a count (Stepper).
class Stepper : public visage::Frame {
public:
    Stepper (std::function<int()> g, std::function<void (int)> s, int lo, int hi) : get (std::move (g)), set (std::move (s)), lo (lo), hi (hi) {}
    void draw (visage::Canvas& c) override {
        plate (c, 0, 0, width(), height(), Theme::raised(), 6);
        c.setColor (vc (Theme::line()));
        c.rectangle (width() / 2, 4, 1, height() - 8);
        int v = get();
        auto ink = [] (bool on) { return on ? vc (Theme::primary()) : vc (Theme::tertiary()); };
        drawText (c, "-", 14, true, ink (v > lo), 0, 0, width() / 2, height(), visage::Font::kCenter);
        drawText (c, "+", 14, true, ink (v < hi), width() / 2, 0, width() / 2, height(), visage::Font::kCenter);
    }
    void mouseDown (const visage::MouseEvent& e) override {
        int v = get(), n = clamp (v + (e.position.x < width() / 2 ? -1 : 1), lo, hi);
        if (n != v) { set (n); redraw(); }
    }
private:
    std::function<int()> get;
    std::function<void (int)> set;
    int lo, hi;
};

/// A row with buttons on the left and a stepper or switch at the right (HStack { Button; Stepper }).
class ButtonsAndStepper : public ButtonsRow {
public:
    Stepper* stepper = nullptr;
    void resized() override {
        ButtonsRow::resized();
        if (stepper) stepper->setBounds (width() - 54, 3, 54, 22);
    }
    void sync() override { ButtonsRow::sync(); if (stepper) stepper->redraw(); }
};

// MARK: - Groups menu (MoreUI.swift GroupMenuItems)

static mixer::Menu groupMenu (Store& s, const Uuid& tid) {
    mixer::Menu m;
    auto* t = edits::track (s.project, tid);
    if (! t) return m;
    auto groups = s.project.groups.value_or (std::vector<TrackGroup> {});
    for (auto& g : groups) { auto n = g.name; m.item (g.name, [&s, n, tid] { tl::setGroup (s, n, { tid }); }, true, t->groupID == g.id); }
    for (std::string n : { "SFX", "Ambience", "Music" }) {
        bool there = false;
        for (auto& g : groups) there |= g.name == n;
        if (! there) m.item ("New: " + n, [&s, n, tid] { tl::setGroup (s, n, { tid }); });
    }
    m.item ("New Group", [&s, tid, count = groups.size()] {
        if (auto id = tl::setGroup (s, "Group " + std::to_string (count + 1), { tid })) tl::select (s, Selection::of (K::group, *id));
    });
    if (t->groupID) { m.separator(); m.item ("Remove from Group", [&s, tid] { tl::setGroup (s, std::nullopt, { tid }); }); }
    return m;
}

// MARK: - Clip

std::string clipShape (const Store& s, const Uuid& id, const InspectorView::Local& l) {
    auto* c = edits::clip (s.project, id);
    auto* t = edits::trackOf (s.project, id);
    if (! c || ! t) return id;
    std::string k = id + toString (t->kind);
    k += "t" + std::to_string (c->takes.size()) + "p" + std::to_string (c->pending > 0) + (c->error ? "e" : "");
    k += c->take() ? "a" : "-";
    k += l.clip == id && l.newLength ? "L" : "-";
    if (auto x = t->crossfade (id)) k += "x" + x->a.id + x->b.id;
    else if (auto y = t->crossfadePartner (id)) k += "y" + y->a.id;
    return k;
}

void clipPanel (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto& L = v.local;
    // A length chosen for one clip does not carry over to the next one selected.
    if (L.clip != id) { L.clip = id; L.newLength.reset(); }
    auto get = [&s, id] { return edits::clip (s.project, id); };
    auto trk = [&s, id] { return edits::trackOf (s.project, id); };
    auto live = [&s, id] (std::function<void (Clip&)> c) { edits::clip (s, id, c, false); };
    auto commit = [&s, id] (std::function<void (Clip&)> c) { edits::clip (s, id, c, true); };
    auto tint = [trk] { auto* t = trk(); return t ? colour (t->kind) : Theme::accent(); };
    auto val = [get] (std::function<std::string (const Clip&)> fn) -> Text { return [get, fn] { auto* c = get(); return c ? fn (*c) : std::string(); }; };
    const Clip& c0 = *get();
    const Track& t0 = *trk();
    auto kind = t0.kind;

    f.add<TitleRow> ([trk] { auto* t = trk(); return "Clip \xC2\xB7 " + (t ? t->name : std::string()); }, val ([] (const Clip& c) { return c.name; }));
    f.add<EditRow> ("Name", val ([] (const Clip& c) { return c.name; }), [live] (const std::string& t) { live ([t] (Clip& c) { c.name = t; }); })->done = ender (s);

    // Takes
    f.add<SectionRow> ("Takes");
    if (c0.takes.empty() && c0.pending == 0)
        f.add<TextRow> (val ([] (const Clip& c) { return c.error.value_or ("No audio yet."); }), 12.0f,
                        [get] { auto* c = get(); return c && c->error ? Theme::danger() : Theme::secondary(); });
    for (size_t i = 0; i < c0.takes.size(); ++i) {
        int idx = (int) i;
        Uuid takeId = c0.takes[i].id;
        auto* row = f.add<PlateRow> (36, [get, tint, idx, &L, takeId] (visage::Canvas& c, PlateRow& r) {
            auto* cl = get();
            if (! cl || idx >= (int) cl->takes.size()) return;
            bool active = idx == cl->activeTake;
            plate (c, 0, 0, r.width(), r.height(), active ? tint().opacity (0.16) : Theme::raised());
            drawText (c, fmt ("Take %d", idx + 1), 13, active, vc (Theme::primary()), 40, 0, 100, r.height());
            drawText (c, shortTime (cl->takes[(size_t) idx].duration), 11, false, vc (Theme::tertiary()), 0, 0, r.width() - 34, r.height(), visage::Font::kRight);
            float cx = r.width() - 17, cy = r.height() / 2;
            if (active) { c.setColor (vc (tint())); c.circle (cx - 7, cy - 7, 14); c.setColor (black (0.8f)); c.segment (cx - 3.5f, cy, cx - 1, cy + 2.8f, 1.6f, true); c.segment (cx - 1, cy + 2.8f, cx + 3.8f, cy - 2.8f, 1.6f, true); }
            else { c.setColor (vc (Theme::tertiary())); c.ring (cx - 7, cy - 7, 14, 1.2f); }
            (void) L; (void) takeId;
        });
        auto* play = row->own (std::make_unique<IconButton> (L.auditioning == takeId ? Icon::pause : Icon::play, 10));
        play->setPressScale (0.88f);
        play->setDisc (L.auditioning == takeId ? vc (tint().opacity (0.35)) : white (0.1f));
        play->onClick = [&v, &s, get, idx, takeId, play, tint] {
            auto* cl = get();
            if (! cl || idx >= (int) cl->takes.size()) return;
            if (v.local.auditioning == takeId) { s.engine().audition ({}); v.local.auditioning.reset(); }
            else { s.engine().audition (s.urlFor (cl->takes[(size_t) idx])); v.local.auditioning = takeId; }
            bool on = v.local.auditioning == takeId;
            play->setIcon (on ? Icon::pause : Icon::play);
            play->setDisc (on ? vc (tint().opacity (0.35)) : white (0.1f));
        };
        Hints::attach (*play, [&v, takeId] { return std::string (v.local.auditioning == takeId ? "Stop" : "Listen to this take on its own"); });
        row->place = [play] (PlateRow& r) { play->setBounds (8, (r.height() - 24) / 2, 24, 24); };
        row->click = [&s, id, idx] (const visage::MouseEvent&) { visage::runOnEventThread ([&s, id, idx] { tl::setActiveTake (s, id, idx); }); };
    }
    if (c0.pending > 0)
        f.add<TextRow> (val ([] (const Clip& c) { return "Generating " + plural (c.pending, "take"); }), 12.0f);
    if (c0.takes.size() > 1)
        f.add<TextRow> (val ([] (const Clip& c) { return fmt ("Press 1-%d to switch takes while it plays.", std::min (9, (int) c.takes.size())); }), 11.0f,
                        [] { return Theme::tertiary(); });

    // Prompt
    f.add<SectionRow> (kind == TrackKind::dialogue ? "Line" : "Prompt");
    if (kind == TrackKind::dialogue) {
        f.add<MenuRow> (val ([] (const Clip& c) { return c.voiceName.value_or ("Choose a voice"); }), [&v, &s, commit] {
            mixer::Menu m;
            if (! H::voices) { v.notReady ("The voice list"); return m; }
            auto list = H::voices (s);
            if (list.empty()) { m.item ("Loading voices\xE2\x80\xA6", [] {}, false); return m; }
            auto add = [&] (const H::Voice& x) {
                m.item (x.detail.empty() ? x.name : x.name + ": " + x.detail, [commit, x] { commit ([x] (Clip& c) { c.voiceID = x.id; c.voiceName = x.name; }); });
            };
            bool any = false;
            for (auto& x : list) if (lower (x.accent).find ("indian") != std::string::npos) { if (! any) m.heading ("Indian"); any = true; add (x); }
            m.heading ("All voices");
            for (auto& x : list) if (lower (x.accent).find ("indian") == std::string::npos) add (x);
            return m;
        });
    }
    std::string ph = kind == TrackKind::dialogue ? "What is said" : kind == TrackKind::music ? "Describe the music: genre, mood, instruments" : "Describe the sound to generate more takes";
    f.add<EditRow> (ph, val ([] (const Clip& c) { return c.prompt; }), [live] (const std::string& t) { live ([t] (Clip& c) { c.prompt = t; }); }, 58.0f)->done = ender (s);

    auto promptEmpty = [get] { auto* c = get(); return ! c || blank (c->prompt); };
    if (kind == TrackKind::music) {
        // LengthChoice
        auto* len = f.add<FieldRow> ("Length", [&L] { return L.newLength ? shortTime (*L.newLength) : std::string ("Auto: the whole film"); });
        (void) len;
        double start = std::min (600.0, std::max (3.0, c0.duration));
        f.add<SegmentRow> (std::vector<std::string> { "Auto", "Manual" }, 104.0f, [&L] { return L.newLength ? 1 : 0; },
                           [&v, start] (int manual) { if (manual) v.local.newLength = start; else v.local.newLength.reset(); v.rebuildSoon(); });
        if (L.newLength) {
            auto* r = f.add<FieldRow> ("", Text {});
            r->slider (3, 600, true, [&L] { return L.newLength.value_or (30); },
                       [&v] (double x) { v.local.newLength = x >= 10 ? std::round (x) : std::round (x * 10) / 10; v.store.changed(); }, nullptr, {}, tint);
            r->timeEntry ([&L] { return L.newLength; }, [&v] (std::optional<double> x) { if (x) { v.local.newLength = x; v.store.changed(); } }, { 3, 600 }, 62);
        }
        f.add<TextRow> ([&L] { return std::string (L.newLength ? "The new piece starts where this clip starts. It may run shorter or longer than the film."
                                                                : "The new piece covers the film from start to end."); });
        f.add<ButtonsRow>()->add (val ([] (const Clip& c) { return std::string (c.pending > 0 ? "Composing\xE2\x80\xA6" : "Compose Another Take"); }), [&v, id] {
            if (H::recompose) H::recompose (v.store, id, v.local.newLength); else v.notReady ("Composing music");
        }, true, [get, promptEmpty] { auto* c = get(); return c && ! promptEmpty() && c->pending == 0; });
    } else {
        if (kind != TrackKind::dialogue) {
            auto length = [&L, get] { auto* c = get(); return L.newLength.value_or (std::min (30.0, std::max (0.5, c ? c->duration : 3))); };
            auto* r = f.add<FieldRow> ("Length", [length] { return shortTime (length()); });
            r->slider (0.5, 30, true, length, [&v] (double x) { v.local.newLength = std::round (x * 10) / 10; v.store.changed(); }, nullptr,
                       std::min (30.0, std::max (0.5, c0.duration)), tint);
            r->timeEntry ([length] { return std::optional<double> (length()); }, [&v] (std::optional<double> x) { if (x) { v.local.newLength = x; v.store.changed(); } }, { 0.5, 30 }, 56);
            Hints::attach (*r, "How long the next takes are. ElevenLabs makes sounds from half a second to 30 seconds.");
            auto* inf = f.add<FieldRow> ("Prompt influence", [&v] { return percent (v.setting ("sfxInfluence", 0.3)); });
            inf->slider (0, 1, false, [&v] { return v.setting ("sfxInfluence", 0.3); },
                         [&v] (double x) { v.setSetting ("sfxInfluence", std::round (x * 20) / 20); v.store.changed(); }, nullptr, 0.3, tint);
            Hints::attach (*inf, "How literally ElevenLabs follows the description. Higher is closer to the words with less variety between takes; lower is freer.");
        }
        auto* bs = f.add<ButtonsAndStepper>();
        bs->add ([&L] { return "Generate " + std::to_string (L.moreCount) + " More"; }, [&v, id, kind] {
            if (! H::moreTakes) { v.notReady ("Generating takes"); return; }
            std::optional<double> length = kind == TrackKind::dialogue ? std::nullopt : v.local.newLength;
            H::moreTakes (v.store, id, v.local.moreCount, v.setting ("sfxInfluence", 0.3), length);
        }, true, [get, promptEmpty, kind] { auto* c = get(); return c && ! promptEmpty() && c->pending == 0 && ! (kind == TrackKind::dialogue && ! c->voiceID); });
        auto st = std::make_unique<Stepper> ([&L] { return L.moreCount; }, [&v] (int n) { v.local.moreCount = n; v.store.changed(); }, 1, 4);
        bs->stepper = st.get();
        bs->addChild (std::move (st));
    }

    if (c0.take()) {
        f.add<SectionRow> ("Stems");
        f.add<ButtonsRow>()->add (say ("Split into Stems\xE2\x80\xA6"), [&v, id] { if (H::clipStems) H::clipStems (v.store, id); else v.notReady ("Splitting into stems"); });
        f.add<ButtonsRow>()->add (say ("Isolate the Voiceâ¦"), [&v, id] { if (H::clipVoice) H::clipVoice (v.store, id); else v.notReady ("Isolating the voice"); });
        f.add<TextRow> (say ("ElevenLabs pulls this sound apart into voice, drums, bass, guitar, piano and other, each on its own track at the same place. Made for music. It uses credits."));
    }

    // Level and shape
    f.add<SectionRow> ("Level and shape");
    auto* gain = f.add<FieldRow> ("Gain", val ([] (const Clip& c) { return signedDb (c.gain); }));
    gain->slider (-24, 12, false, [get] { auto* c = get(); return c ? c->gain : 0.0; }, [live] (double x) { live ([x] (Clip& c) { c.gain = x; }); }, ender (s), 0, tint);
    auto* speed = f.add<FieldRow> ("Speed", val ([] (const Clip& c) { return fmt ("%.2f\xC3\x97", c.speed()); }));
    speed->slider (0.5, 2, true, [get] { auto* c = get(); return c ? c->speed() : 1.0; },
                   [live] (double x) { live ([x] (Clip& c) { if (std::abs (x - 1) < 0.02) c.rate.reset(); else c.rate = x; }); }, ender (s), 1, tint);
    // Speed changes the pitch with the length, like tape. Stretch changes the length alone.
    auto* stretch = f.add<MenuRow> (val ([] (const Clip& c) { return std::string (c.stretchSource() ? "Time Stretch (keeps pitch) \xC2\xB7 stretched" : "Time Stretch (keeps pitch)"); }), [&s, get, id] {
        mixer::Menu m;
        auto* c = get();
        if (! c) return m;
        const double d = c->duration;
        for (int pc : { 50, 67, 75, 90, 95, 105, 110, 125, 150, 200 })
            m.item (std::to_string (pc) + "% of its length", [&s, id, d, pc] { s.stretchClip (id, d * pc / 100.0); });
        if (c->stretchSource()) {
            m.separator();
            m.item ("Remove Time Stretch", [&s, id] { s.removeStretch (id); });
        }
        return m;
    });
    Hints::attach (*stretch, "Makes the clip longer or shorter without changing its pitch. Or hold Alt and drag the clip's right edge.");
    double fadeMax = std::max (0.1, std::min (6.0, c0.duration));
    auto* fi = f.add<FieldRow> ("Fade in", val ([] (const Clip& c) { return shortTime (c.fadeIn); }));
    fi->slider (0, fadeMax, false, [get] { auto* c = get(); return c ? c->fadeIn : 0.0; }, [live] (double x) { live ([x] (Clip& c) { c.fadeIn = x; }); }, ender (s), 0.01, tint);
    auto* fo = f.add<FieldRow> ("Fade out", val ([] (const Clip& c) { return shortTime (c.fadeOut); }));
    fo->slider (0, fadeMax, false, [get] { auto* c = get(); return c ? c->fadeOut : 0.0; }, [live] (double x) { live ([x] (Clip& c) { c.fadeOut = x; }); }, ender (s), 0.05, tint);
    auto shapeMenu = [commit] (bool in) {
        mixer::Menu m;
        for (auto sh : { FadeShape::equalPower, FadeShape::linear, FadeShape::sCurve, FadeShape::slow, FadeShape::fast })
            m.item (title (sh), [commit, sh, in] { commit ([sh, in] (Clip& c) {
                auto v = sh == FadeShape::equalPower ? std::optional<FadeShape>() : sh;
                if (in) c.fadeInShape = v; else c.fadeOutShape = v;
            }); });
        return m;
    };
    f.add<FieldRow> ("Fade in shape", Text {});
    f.add<MenuRow> (val ([] (const Clip& c) { return title (c.inShape()); }), [shapeMenu] { return shapeMenu (true); });
    f.add<FieldRow> ("Fade out shape", Text {});
    f.add<MenuRow> (val ([] (const Clip& c) { return title (c.outShape()); }), [shapeMenu] { return shapeMenu (false); });
    f.add<ToggleRow> ("Loop to fill the clip", [get] { auto* c = get(); return c && c->loop; }, [commit] (bool on) { commit ([on] (Clip& c) { c.loop = on; }); });

    // Crossfade
    if (auto x = t0.crossfade (id)) {
        Uuid a = x->a.id, b = x->b.id;
        auto xf = [trk, id] { auto* t = trk(); return t ? t->crossfade (id) : std::nullopt; };
        f.add<SectionRow> ("Crossfade");
        auto* len = f.add<FieldRow> ("Length", [xf] { auto x = xf(); return x ? shortTime (x->length()) : std::string(); });
        len->slider (0.005, 2, false, [xf] { auto x = xf(); return x ? x->length() : 0.1; },
                     [&s, a, b] (double l) { edits::setCrossfadeLength (s, a, b, l, true); }, ender (s), {}, tint);
        f.add<FieldRow> ("Shape", Text {});
        f.add<MenuRow> ([xf] { auto x = xf(); if (! x) return std::string(); auto sh = x->a.outShape(); return sh == FadeShape::linear ? std::string ("Equal gain (linear)") : title (sh); }, [&s, a, b] {
            mixer::Menu m;
            for (auto sh : { FadeShape::equalPower, FadeShape::linear, FadeShape::sCurve })
                m.item (sh == FadeShape::linear ? "Equal gain (linear)" : title (sh), [&s, a, b, sh] { tl::setCrossfadeShape (s, a, b, sh); });
            return m;
        });
        f.add<ButtonsRow>()->add (say ("Remove"), [&s, a, b] { tl::removeCrossfade (s, a, b); });
    } else if (auto y = t0.crossfadePartner (id)) {
        bool next = y->a.id == id;
        f.add<ButtonsRow>()->add (say (next ? "Crossfade with next clip" : "Crossfade with previous clip"), [&s, id] { tl::crossfade (s, id); });
    }

    f.add<TextRow> (val ([] (const Clip& c) { return "Starts " + shortTime (c.start) + " \xC2\xB7 lasts " + shortTime (c.duration); }), 11.0f, [] { return Theme::tertiary(); });
    auto* del = f.add<ButtonsRow>();
    del->above = 4;
    del->add (say ("Delete Clip"), [&s] { tl::deleteSelection (s); });
}

// MARK: - Track sections

static void scoreSection (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto trk = [&s, id] { return edits::track (s.project, id); };
    auto tint = [trk] { auto* t = trk(); return t ? colour (t->kind) : Theme::accent(); };
    auto opts = [&s] { return s.project.music.value_or (MusicOptions {}); };
    auto set = [&s] (std::function<void (MusicOptions&)> c) { edits::music (s, c, false); };
    auto setNow = [&s] (std::function<void (MusicOptions&)> c) { edits::music (s, c, true); };
    using Str = std::string MusicOptions::*;
    auto text = [&f, &s, opts, set] (const std::string& ph, Str m) {
        auto* e = f.add<EditRow> (ph, [opts, m] { return opts().*m; }, [set, m] (const std::string& t) { set ([m, t] (MusicOptions& o) { o.*m = t; }); });
        e->done = ender (s);
        return e;
    };
    static const std::vector<std::string> genres { "Cinematic orchestral", "Epic trailer", "Ambient", "Electronic", "Synthwave", "Lo-fi", "Pop", "Rock", "Hip-hop",
                                                   "Jazz", "Acoustic folk", "Solo piano", "Corporate upbeat", "Indian classical fusion", "Bollywood" };
    static const std::vector<std::string> moods { "Hopeful", "Triumphant", "Tense", "Dark", "Emotional", "Playful", "Calm", "Energetic", "Mysterious" };
    auto choice = [&] (const std::string& title, const std::vector<std::string>& items, Str m) {
        auto* e = text (title, m);
        // The list of common choices sits in a menu at the right end of the box.
        auto btn = std::make_unique<IconButton> (Icon::chevronUpDown, 11);
        btn->setColour (vc (Theme::secondary()));
        auto* b = btn.get();
        b->onClick = [b, items, setNow, m] {
            mixer::Menu menu;
            for (auto& it : items) menu.item (it, [setNow, m, it] { setNow ([m, it] (MusicOptions& o) { o.*m = it; }); });
            menu.show (b, { 0, b->height() + 2 });
        };
        e->addChild (std::move (btn));
        e->onResize() += [e, b] { b->setBounds (e->width() - 28, 0, 28, 28); };
    };

    f.add<SectionRow> ("Score");
    choice ("Genre", genres, &MusicOptions::genre);
    choice ("Mood", moods, &MusicOptions::mood);
    text ("Instruments, e.g. strings, piano, taiko", &MusicOptions::instruments);
    text ("Leave out, e.g. drums, electric guitar", &MusicOptions::avoid);
    auto* tempo = f.add<FieldRow> ("Tempo", [opts] { auto o = opts(); return o.tempo ? std::to_string (*o.tempo) + " BPM" : std::string ("Auto"); });
    tempo->slider (50, 180, false, [opts] { return (double) opts().tempo.value_or (50); },
                   [set] (double x) { set ([x] (MusicOptions& o) { if (x < 54) o.tempo.reset(); else o.tempo = (int) std::round (x / 2) * 2; }); }, ender (s), 50, {});
    // LengthChoice
    auto autoText = [&s, opts] { return std::string (s.project.loopRange() && opts().loopOnly ? "the loop region" : "the whole film"); };
    f.add<FieldRow> ("Length", [opts, autoText] { auto o = opts(); return o.length ? shortTime (*o.length) : "Auto: " + autoText(); });
    f.add<SegmentRow> (std::vector<std::string> { "Auto", "Manual" }, 104.0f, [opts] { return opts().length ? 1 : 0; }, [&s, setNow] (int manual) {
        double start = clamp (s.project.duration, 3.0, 600.0);
        setNow ([manual, start] (MusicOptions& o) { if (manual) o.length = start; else o.length.reset(); });
    });
    if (opts().length) {
        auto* r = f.add<FieldRow> ("", Text {});
        r->slider (3, 600, true, [opts] { return opts().length.value_or (30); },
                   [set] (double x) { double v = x >= 10 ? std::round (x) : std::round (x * 10) / 10; set ([v] (MusicOptions& o) { o.length = v; }); }, ender (s), {}, tint);
        r->timeEntry ([opts] { return opts().length; }, [setNow] (std::optional<double> x) { if (x) setNow ([x] (MusicOptions& o) { o.length = x; }); }, { 3, 600 }, 62);
        f.add<TextRow> (say ("Starts at the playhead, and may run shorter or longer than the film."));
    }
    f.add<SegmentRow> (std::vector<std::string> { "Instrumental", "With vocals" }, 104.0f, [opts] { return opts().vocals ? 1 : 0; },
                       [setNow] (int on) { setNow ([on] (MusicOptions& o) { o.vocals = on == 1; }); });
    if (opts().vocals) {
        auto* ly = f.add<EditRow> ("Lyrics, one line per row. Leave empty to let the singer improvise.", [opts] { return opts().lyrics; },
                                   [set] (const std::string& t) { set ([t] (MusicOptions& o) { o.lyrics = t; }); }, 76.0f);
        ly->done = ender (s);
    }
    f.add<ToggleRow> ("Change with each scene", [opts] { return opts().followScenes; }, [setNow] (bool on) { setNow ([on] (MusicOptions& o) { o.followScenes = on; }); });
    if (s.project.loopRange())
        f.add<ToggleRow> ("Only the loop region", [opts] { return opts().loopOnly; }, [setNow] (bool on) { setNow ([on] (MusicOptions& o) { o.loopOnly = on; }); });
    f.add<TextRow> ([opts] { return std::string (opts().followScenes ? "One piece that turns where the scenes do. Claude can write a mood for every shot: ask it to compose the music."
                                                                      : "One continuous piece in a single mood."); });
    auto* bs = f.add<ButtonsRow>();
    bs->add ([&v] { return std::string (v.local.composing ? "Composing\xE2\x80\xA6" : "Compose Score"); }, [&v, id, opts] {
        if (! H::composeMusic) { v.notReady ("Composing music"); return; }
        v.local.composing = true;
        if (auto c = H::composeMusic (v.store, id, opts())) tl::select (v.store, Selection::of (K::clip, *c));
        v.local.composing = false;
        v.store.changed();
    }, true, [&v, opts] {
        auto o = opts();
        bool any = ! blank (o.genre) || ! blank (o.mood) || ! blank (o.instruments) || ! blank (o.lyrics) || o.tempo;
        return ! v.local.composing && any;
    });
    bs->add (say ("Import\xE2\x80\xA6"), [&v, id] { importAudio (v, id); });

    f.add<SectionRow> ("Room for the voice");
    auto* carve = f.add<FieldRow> ("Most it takes out", [&v] { return fmt ("%.0f dB", v.setting ("carveDepth", 9)); });
    carve->slider (3, 18, false, [&v] { return v.setting ("carveDepth", 9); }, [&v] (double x) { v.setSetting ("carveDepth", std::round (x)); v.store.changed(); }, nullptr, 9, tint);
    f.add<ButtonsRow>()->add (say ("Carve Room for the Voice"), [&v, id] {
        if (mixer::Hooks::carveForVoice) mixer::Hooks::carveForVoice (v.store, id, v.setting ("carveDepth", 9), std::nullopt);
        else v.notReady ("Making room with EQ");
    });
    f.add<TextRow> (say ("Lowers only the frequencies the voice is using, only while it speaks, so the music keeps its bass and air. Each clip gets a new take; the one before it is the original."));

    f.add<SectionRow> ("Follow the film");
    f.add<ToggleRow> ("Duck under voice", [trk] { auto* t = trk(); return t && t->duck; }, [&s, id] (bool on) { mixer::setDucking (s, id, on); });
    if (auto* t = trk(); t && t->duck) {
        auto* dip = f.add<FieldRow> ("Dip", [trk] { auto* t = trk(); return t && t->duck ? fmt ("%.0f dB", t->duck->depth) : std::string(); });
        dip->slider (3, 18, false, [trk] { auto* t = trk(); return t && t->duck ? t->duck->depth : 9.0; },
                     [&s, id] (double x) { edits::setDuckDepth (s, id, x); }, ender (s), 9, {});
        f.add<ButtonsRow>()->add (say ("Listen for voice again"), [&s, id] { mixer::setDucking (s, id, true); });
    }
    f.add<TextRow> ([trk] { auto* t = trk(); return std::string (! t || ! t->duck
        ? "Off: the music plays at one level. On: it finds where someone speaks, on Voice-over tracks and in the film's own sound when that is turned up, and writes a Volume lane that dips under them."
        : "The dips are ordinary points in the Volume lane. Move or delete them as you like; listen again after the voice changes."); });
    f.add<ToggleRow> ("Sit in each scene's space", [trk] { auto* t = trk(); return t && t->spaceMode == SpaceMode::follow; }, [&s, id] (bool on) {
        edits::track (s, id, [on] (Track& t) {
            t.spaceMode = on ? SpaceMode::follow : SpaceMode::dry;
            // Music wants far less room than a footstep does.
            if (on && t.send > 0.5) t.send = 0.3;
        });
    });
    f.add<TextRow> ([trk] { auto* t = trk(); return std::string (t && t->spaceMode == SpaceMode::follow
        ? "The music takes a little of each scene's reverb and muffling, like the effects do: it sounds as if it is playing in the room."
        : "Off: the music stays clean over every scene, as a score normally does."); });
    f.add<ToggleRow> ("Place in the room (spatial)", [trk] { auto* t = trk(); return t && t->spatial; }, [&s, id] (bool on) { edits::track (s, id, [on] (Track& t) { t.spatial = on; }); });
    f.add<TextRow> ([trk] { auto* t = trk(); return std::string (t && t->spatial
        ? "The music is one point in the room: place it with the panner under Position, or automate Left-Right, Depth and Height like any effect. It is heard that way in Spatial monitoring and in the binaural, 5.1, 7.1.4 and Atmos exports. Its left and right are folded into that one point."
        : "Off: the music stays a normal stereo bed in the front left and right speakers of every format."); });
}

static void voiceOverSection (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto trk = [&s, id] { return edits::track (s.project, id); };
    auto tint = [trk] { auto* t = trk(); return t ? colour (t->kind) : Theme::accent(); };
    auto vs = [&s] { return s.project.voice.value_or (VoiceSettings {}); };
    auto set = [&s] (std::function<void (VoiceSettings&)> c) { edits::voice (s, c, false); };
    auto slide = [&] (const std::string& title, double VoiceSettings::* m, double lo, double hi, double reset, bool pct) {
        auto* r = f.add<FieldRow> (title, [vs, m, pct] { return pct ? percent (vs().*m) : fmt ("%.2f\xC3\x97", vs().*m); });
        r->slider (lo, hi, false, [vs, m] { return vs().*m; }, [set, m] (double x) { set ([m, x] (VoiceSettings& o) { o.*m = std::round (x * 100) / 100; }); }, ender (s), reset, tint);
    };

    f.add<SectionRow> ("Voice-over");
    f.add<EditRow> ("A line to say", [&v] { return v.local.line; }, [&v] (const std::string& t) { v.local.line = t; }, 58.0f);
    f.add<EditRow> ("Voice ID from ElevenLabs", [vs] { return vs().id; }, [set] (const std::string& t) { set ([t] (VoiceSettings& o) { o.id = t; }); })->done = ender (s);
    f.add<TextRow> (say ("In ElevenLabs, open the voice's menu and choose Copy voice ID, then paste it here. Any voice in your account or the voice library works."));
    static const std::vector<std::pair<std::string, std::string>> models {
        { "eleven_multilingual_v2", "Multilingual v2" }, { "eleven_v3", "Eleven v3" }, { "eleven_turbo_v2_5", "Turbo v2.5" }, { "eleven_flash_v2_5", "Flash v2.5" } };
    f.add<MenuRow> ([vs] {
        auto m = vs().model;
        for (auto& x : models) if (x.first == m) return "Model: " + x.second;
        return "Model: " + m;
    }, [&s, vs] {
        mixer::Menu m;
        auto cur = vs().model;
        for (auto& x : models) { auto mid = x.first; m.item (x.second, [&s, mid] { edits::voice (s, [mid] (VoiceSettings& o) { o.model = mid; }, true); }, true, mid == cur); }
        return m;
    });
    f.add<EditRow> ("Or type a model ID, e.g. eleven_v3", [vs] { return vs().model; }, [set] (const std::string& t) { set ([t] (VoiceSettings& o) { o.model = trim (t); }); })->done = ender (s);
    slide ("Stability", &VoiceSettings::stability, 0, 1, 0.5, true);
    slide ("Similarity", &VoiceSettings::similarity, 0, 1, 0.75, true);
    slide ("Style", &VoiceSettings::style, 0, 1, 0, true);
    slide ("Speed", &VoiceSettings::speed, 0.7, 1.2, 1, false);
    f.add<ToggleRow> ("Speaker boost", [vs] { return vs().boost; }, [&s] (bool on) { edits::voice (s, [on] (VoiceSettings& o) { o.boost = on; }, true); });
    auto* bs = f.add<ButtonsRow>();
    bs->add ([&v] { return std::string (v.local.speaking ? "Speaking\xE2\x80\xA6" : "Speak at Playhead"); }, [&v, id, vs] {
        // The hook the commands part provides: it makes the line with ElevenLabs and returns the new clip.
        if (! H::speakVoiceOver) { v.notReady ("Speaking a line"); return; }
        v.local.speaking = true;
        auto clip = H::speakVoiceOver (v.store, v.local.line, trim (vs().id), id, v.store.playhead());
        v.local.speaking = false;
        if (clip) tl::select (v.store, Selection::of (K::clip, *clip));
        else v.store.changed();
    }, true, [&v, vs] { return ! v.local.speaking && ! blank (vs().id) && ! blank (v.local.line); });
    bs->add (say ("Import\xE2\x80\xA6"), [&v, id] { importAudio (v, id); });

    f.add<SectionRow> ("Audio effects");
    f.add<MenuRow> ([trk] {
        auto* t = trk();
        if (t) for (auto& x : edits::voiceFilters()) if (std::abs (x.low - t->lowCut) < 1 && std::abs (x.high - t->highCut) < 1) return "Filter: " + std::string (x.name);
        return std::string ("Filter: Custom");
    }, [&s, id] {
        mixer::Menu m;
        for (auto& x : edits::voiceFilters()) { auto lo = x.low, hi = x.high; m.item (x.name, [&s, id, lo, hi] { edits::track (s, id, [lo, hi] (Track& t) { t.lowCut = lo; t.highCut = hi; }); }); }
        return m;
    });
    f.add<MenuRow> ([&s, trk] {
        auto* t = trk();
        if (! t) return std::string();
        if (t->spaceMode == SpaceMode::dry) return std::string ("Space: None");
        if (t->spaceMode == SpaceMode::follow) return std::string ("Space: The scene's");
        auto* sp = s.project.space (t->fixedSpace);
        return "Space: " + (sp ? sp->name : std::string ("Choose"));
    }, [&s, id] {
        mixer::Menu m;
        auto fixed = [&s, id] (Uuid sid) { edits::track (s, id, [sid] (Track& t) { t.spaceMode = SpaceMode::fixed; t.fixedSpace = sid; }); };
        m.item ("None", [&s, id] { edits::track (s, id, [] (Track& t) { t.spaceMode = SpaceMode::dry; }); });
        m.item ("Whichever scene is playing", [&s, id] { edits::track (s, id, [] (Track& t) { t.spaceMode = SpaceMode::follow; }); });
        m.separator();
        for (auto& sp : s.project.spaces) { Uuid sid = sp.id; m.item (sp.name, [fixed, sid] { fixed (sid); }); }
        m.separator();
        for (auto& t : SpaceTemplate::all()) { auto* tp = &t; m.item ("New: " + t.name, [&s, tp, fixed] { fixed (edits::addSpace (s, *tp)); }); }
        return m;
    });
    auto* dist = f.add<FieldRow> ("Distance", [trk] { auto* t = trk(); return percent (t ? t->distance.value_or (0) : 0); });
    dist->slider (0, 1, false, [trk] { auto* t = trk(); return t ? t->distance.value_or (0) : 0.0; }, [&s, id] (double x) { edits::setVoiceDistance (s, id, x); }, ender (s), 0, tint);
    f.add<TextRow> (say ("Filter shapes the voice (phone, radio, behind a wall). Space puts it in a room. Distance makes it quieter, duller and roomier as it goes up. They apply to every line on this track."));
    if (s.project.video) {
        f.add<ButtonsRow>()->add (say ("Transcribe the Film's Voices"), [&v, id] {
            if (H::transcribeToTrack) H::transcribeToTrack (v.store, id); else v.notReady ("Transcribing the film");
        });
        f.add<TextRow> (say ("Writes down what is said in the video and places each line here at its time. Choose a voice for a line to have it spoken again, cleanly."));
    }
}

static void stepsSection (InspectorView& v, Form& f, const Uuid& id) {
    f.add<SectionRow> ("Footsteps");
    f.add<EditRow> ("Shoe and surface, e.g. boots on snow", [&v] { return v.local.surface; }, [&v] (const std::string& t) { v.local.surface = t; });
    auto tapping = [id] { return H::tapTrack == id; };
    f.add<TextRow> ([tapping] { return tapping() ? "Play the film and press T each time a foot lands. " + std::to_string (H::taps.size()) + " marked."
                                                 : std::string ("Mark every footfall, then one walk is recorded and cut into single steps, a different one on each mark."); });
    auto* bs = f.add<ButtonsRow>();
    if (tapping()) {
        bs->add ([&v] { int n = (int) H::taps.size(); return v.local.working ? std::string ("Placing\xE2\x80\xA6") : "Place " + plural (n, "Step"); }, [&v, id] {
            if (! H::placeSteps) { v.notReady ("Placing footsteps"); return; }
            v.local.working = true;
            int n = H::placeSteps (v.store, id, H::taps, v.local.surface);
            v.store.say ("Placed " + plural (n, "step") + ".");
            H::taps.clear(); H::tapTrack.reset();
            v.local.working = false;
            v.store.changed();
        }, true, [&v] { return ! v.local.working && ! H::taps.empty() && ! blank (v.local.surface); });
        bs->add (say ("Cancel"), [&v] { H::taps.clear(); H::tapTrack.reset(); v.store.changed(); });
    } else {
        bs->add (say ("Mark Steps"), [&v, id] { H::taps.clear(); H::tapTrack = id; v.store.changed(); });
    }
}

static void presetSection (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto trk = [&s, id] { return edits::track (s.project, id); };
    auto current = [trk] { auto* t = trk(); return t ? edits::presetOf (*t) : std::nullopt; };
    f.add<SectionRow> ("Sound preset");
    f.add<MenuRow> ([current] { return current().value_or ("None"); }, [&s, id, current] {
        mixer::Menu m;
        auto cur = current();
        m.item ("None", [&s, id] { edits::applyPreset (s, id, {}); }, true, ! cur);
        for (auto& g : SoundPreset::groups()) {
            m.heading (g);
            for (auto& p : SoundPreset::all())
                if (p.group == g) { auto n = p.name; m.item (n, [&s, id, n] { edits::applyPreset (s, id, n); }, true, cur == n); }
        }
        return m;
    });
    f.add<TextRow> ([current] {
        if (auto c = current()) if (auto* p = SoundPreset::named (*c)) return p->about;
        return std::string ("A ready-made sound for this track: phone, radio, underwater, old record and more. Built from effects that come with momolay, so it is light, plays live and is in every export.");
    });
}

static void pluginSection (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto trk = [&s, id] { return edits::track (s.project, id); };
    auto* sec = f.add<SectionRow> ("Plug-ins");
    auto add = std::make_unique<PillButton> ("Add");
    add->setIcon (Icon::plus);
    auto* ab = add.get();
    ab->onClick = [&v, &s, id, ab] {
        // The VST3 effects on this machine, found off the UI thread the first time.
        static std::shared_ptr<std::vector<Plugins::Found>> found;
        static bool looking = false;
        mixer::Menu m;
        if (! found) {
            if (! looking) {
                looking = true;
                std::thread ([] {
                    auto list = std::make_shared<std::vector<Plugins::Found>> (Plugins::installed());
                    visage::runOnEventThread ([list] { found = list; looking = false; });
                }).detach();
            }
            m.item ("Looking for VST3 effects\xE2\x80\xA6", [] {}, false);
        } else if (found->empty()) {
            m.item ("No VST3 effects found", [] {}, false);
        } else {
            std::map<std::string, mixer::Menu> makers;
            for (auto& x : *found) {
                auto slot = Plugins::slotFor (x);
                makers[x.maker.empty() ? std::string ("Other") : x.maker].item (x.name, [&s, id, slot] {
                    s.capturePluginStates();
                    edits::track (s, id, [slot] (Track& t) { if (! t.plugins) t.plugins.emplace(); t.plugins->push_back (slot); });
                    // As on the Mac, a plug-in just added opens its window.
                    const Uuid sid = slot.id;
                    visage::runOnEventThread ([&s, sid] { PluginWindows::open (s, sid); });
                });
            }
            for (auto& [maker, sub] : makers) m.sub (maker, sub);
        }
        (void) v;
        m.show (ab, { 0, ab->height() + 2 });
    };
    sec->setAccessory (std::move (add), 70, 24);
    auto* t0 = trk();
    auto slots = t0 && t0->plugins ? *t0->plugins : std::vector<PluginSlot> {};
    if (slots.empty())
        f.add<TextRow> (say ("VST3 effects installed on this PC. They run on this track after its filters and before its space, in the order listed, live and in every export."));
    for (auto& sl : slots) {
        Uuid sid = sl.id;
        auto slot = [trk, sid] () -> const PluginSlot* { auto* t = trk(); if (t && t->plugins) for (auto& p : *t->plugins) if (p.id == sid) return &p; return nullptr; };
        auto* row = f.add<PlateRow> (44, [slot] (visage::Canvas& c, PlateRow& r) {
            auto* p = slot();
            if (! p) return;
            plate (c, 0, 0, r.width(), r.height(), Theme::raised().opacity (p->bypass ? 0.55 : 1), 9);
            bool missing = ! Plugins::isInstalled (*p);
            float a = p->bypass ? 0.55f : 1;
            drawText (c, p->name, 12, true, vc (Theme::primary().opacity (a)), 10, 7, r.width() - 90, 16);
            drawText (c, missing ? std::string ("Not installed on this PC") : p->maker, 10.5f, false,
                      vc ((missing ? Theme::danger() : Theme::tertiary()).opacity (a)), 10, 23, r.width() - 90, 14);
            // The switch: on when the plug-in is heard.
            bool lit = ! p->bypass;
            float w = 26, h = 15, x = r.width() - 34 - w - 8, y = (r.height() - h) / 2;
            c.setColor (vc (lit ? Theme::accent() : Colour::rgb (1, 1, 1, 0.14)));
            c.roundedRectangle (x, y, w, h, h / 2);
            float k = h - 4, kx = lit ? x + w - k - 2 : x + 2;
            c.setColor (white (1));
            c.circle (kx, y + 2, k);
        });
        auto* rm = row->own (std::make_unique<IconButton> (Icon::xmark, 9.5f));
        rm->setDisc (white (0.07f));
        rm->setColour (vc (Theme::secondary()));
        rm->setPressScale (0.9f);
        rm->onClick = [&s, id, sid] { edits::removePlugin (s, id, sid); };
        Hints::attach (*rm, "Remove from the track");
        row->place = [rm] (PlateRow& r) { rm->setBounds (r.width() - 30, (r.height() - 20) / 2, 20, 20); };
        row->click = [&s, id, sid, slot, row] (const visage::MouseEvent& e) {
            // The switch toggles bypass; anywhere else opens the plug-in's own window (Plugins.swift openPlugin).
            if (e.position.x > row->width() - 76 && e.position.x < row->width() - 34) {
                if (auto* p = slot()) { bool b = ! p->bypass; visage::runOnEventThread ([&s, id, sid, b] { edits::setPluginBypass (s, id, sid, b); }); }
            } else if (e.position.x < row->width() - 76) {
                visage::runOnEventThread ([&s, sid] { PluginWindows::open (s, sid); });
            }
        };
        Hints::attach (*row, [slot] { auto* p = slot(); return std::string (p && p->bypass ? "Switch on" : "Bypass"); });
    }
}

// MARK: - Track

std::string trackShape (const Store& s, const Uuid& id, const InspectorView::Local&) {
    auto* t = edits::track (s.project, id);
    if (! t) return id;
    std::string k = id + toString (t->kind) + toString (t->spaceMode) + (t->spatial ? "S" : "-") + (t->duck ? "D" : "-");
    k += "p" + std::to_string (t->plugins ? t->plugins->size() : 0);
    auto m = s.project.music.value_or (MusicOptions {});
    k += m.length ? "L" : "-";
    k += m.vocals ? "V" : "-";
    k += s.project.loopRange() ? "R" : "-";
    k += s.project.video ? "F" : "-";
    k += H::tapTrack == id ? "T" : "-";
    k += H::hasElevenLabs && H::hasElevenLabs() ? "K" : "-";
    return k;
}

void trackPanel (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto& L = v.local;
    auto trk = [&s, id] { return edits::track (s.project, id); };
    auto live = [&s, id] (std::function<void (Track&)> c) { edits::track (s, id, c, false); };
    auto commit = [&s, id] (std::function<void (Track&)> c) { edits::track (s, id, c, true); };
    auto tint = [trk] { auto* t = trk(); return t ? colour (t->kind) : Theme::accent(); };
    auto val = [trk] (std::function<std::string (const Track&)> fn) -> Text { return [trk, fn] { auto* t = trk(); return t ? fn (*t) : std::string(); }; };
    auto field = [&] (const std::string& title, Text value, double Track::* m, double lo, double hi, bool log, std::optional<double> reset) {
        auto* r = f.add<FieldRow> (title, value);
        r->slider (lo, hi, log, [trk, m] { auto* t = trk(); return t ? t->*m : 0.0; }, [live, m] (double x) { live ([m, x] (Track& t) { t.*m = x; }); }, ender (s), reset, tint);
        return r;
    };
    const Track& t0 = *trk();
    auto kind = t0.kind;
    // .onAppear { loop = track.kind == .ambience }
    if (L.loopFor != id) { L.loopFor = id; L.loop = kind == TrackKind::ambience; L.prompt.clear(); }

    f.add<TitleRow> (val ([] (const Track& t) { return title (t.kind) + " track"; }), val ([] (const Track& t) { return t.name; }));
    f.add<EditRow> ("Name", val ([] (const Track& t) { return t.name; }), [live] (const std::string& x) { live ([x] (Track& t) { t.name = x; }); })->done = ender (s);

    if (kind == TrackKind::music) scoreSection (v, f, id);
    if (kind == TrackKind::dialogue) voiceOverSection (v, f, id);
    if (kind != TrackKind::music && kind != TrackKind::dialogue) {
        f.add<SectionRow> ("New sound");
        f.add<EditRow> ("Describe a sound, e.g. \"single footstep on wet stone, close\"", [&L] { return L.prompt; },
                        [&v] (const std::string& x) { v.local.prompt = x; v.store.changed(); }, 58.0f);
        auto* inf = f.add<FieldRow> ("Prompt influence", [&v] { return percent (v.setting ("sfxInfluence", 0.3)); });
        inf->slider (0, 1, false, [&v] { return v.setting ("sfxInfluence", 0.3); },
                     [&v] (double x) { v.setSetting ("sfxInfluence", std::round (x * 20) / 20); v.store.changed(); }, nullptr, 0.3, tint);
        Hints::attach (*inf, "How literally ElevenLabs follows the description. Higher is closer to the words with less variety between takes; lower is freer.");
        // Takes and Loop on one line.
        auto* opts = f.add<PlateRow> (22, [&L] (visage::Canvas& c, PlateRow& r) {
            drawText (c, plural (L.takes, "take"), 12, false, vc (Theme::primary()), 62, 0, 80, r.height());
            bool lit = L.loop;
            float w = 30, h = 17, x = r.width() - w - 44, y = (r.height() - h) / 2;
            c.setColor (vc (lit ? Theme::accent() : Colour::rgb (1, 1, 1, 0.14)));
            c.roundedRectangle (x, y, w, h, h / 2);
            float k = h - 4, kx = lit ? x + w - k - 2 : x + 2;
            c.setColor (white (1));
            c.circle (kx, y + 2, k);
            drawText (c, "Loop", 12, false, vc (Theme::primary()), r.width() - 36, 0, 36, r.height());
        });
        auto* st = opts->own (std::make_unique<Stepper> ([&L] { return L.takes; }, [&v, opts] (int n) { v.local.takes = n; opts->redraw(); }, 1, 4));
        opts->place = [st] (PlateRow& r) { st->setBounds (0, 0, 54, r.height()); };
        opts->click = [&L, opts] (const visage::MouseEvent& e) { if (e.position.x > opts->width() - 80) { L.loop = ! L.loop; opts->redraw(); } };
        auto* bs = f.add<ButtonsRow>();
        bs->add (say ("Generate at Playhead"), [&v, id, kind] {
            if (! H::generate) { v.notReady ("Generating sound"); return; }
            double length = kind == TrackKind::ambience ? 10 : 3;   // its length is changed on the clip, where more takes are made
            auto c = H::generate (v.store, v.local.prompt, id, v.store.playhead(), length, v.local.takes, v.local.loop, v.setting ("sfxInfluence", 0.3));
            if (c && edits::clip (v.store.project, *c)) tl::select (v.store, Selection::of (K::clip, *c));
        }, true, [&L] { return ! blank (L.prompt); });
        bs->add (say ("Import\xE2\x80\xA6"), [&v, id] { importAudio (v, id); });
    }
    if (kind == TrackKind::foley) stepsSection (v, f, id);
    if (! (H::hasElevenLabs && H::hasElevenLabs())) {
        f.add<LinkRow> (say ("Add an ElevenLabs key to generate"), [&s] { s.showSettings = true; s.changed(); }, [] { return Theme::accent(); }, false, 11.5f);
    }

    f.add<SectionRow> ("Mix");
    field ("Volume", val ([] (const Track& t) { return signedDb (t.volume); }), &Track::volume, -48, 12, false, 0);
    auto* lfe = f.add<FieldRow> ("Sub (LFE)", val ([] (const Track& t) { return t.lfeSend() < 0.005 ? std::string ("Off") : percent (t.lfeSend()); }));
    lfe->slider (0, 1, false, [trk] { auto* t = trk(); return t ? t->lfeSend() : 0.0; }, [live] (double x) { live ([x] (Track& t) { t.setLfeSend (x); }); }, ender (s), 0, tint);
    Hints::attach (*lfe, "Sends this track's low end (below 120 Hz) to the sub channel as well. Heard in the 7.1.4 and Atmos exports; stereo and headphone monitoring are unchanged.");
    f.add<MenuRow> ([&s, trk] { auto* t = trk(); auto* g = t ? s.project.group (t->groupID) : nullptr; return g ? "Group: " + g->name : std::string ("Add to a group"); },
                    [&s, id] { return groupMenu (s, id); });

    f.add<SectionRow> ("Space");
    f.add<SegmentRow> (std::vector<std::string> { "Follow", "Fixed", "Dry" }, 74.0f, [trk] { auto* t = trk(); return t ? (int) t->spaceMode : 0; },
                       [commit] (int i) { commit ([i] (Track& t) { t.spaceMode = (SpaceMode) i; }); });
    f.add<TextRow> ([trk] { auto* t = trk(); auto m = t ? t->spaceMode : SpaceMode::follow;
        return std::string (m == SpaceMode::follow ? "Takes on the acoustics of whichever scene is playing." : m == SpaceMode::fixed ? "Always sounds like one place." : "Ignores spaces. Right for music and voice-over."); });
    if (t0.spaceMode == SpaceMode::fixed) {
        f.add<MenuRow> ([&s, trk] { auto* t = trk(); auto* sp = t ? s.project.space (t->fixedSpace) : nullptr; return sp ? sp->name : std::string ("Choose a space"); }, [&s, commit] {
            mixer::Menu m;
            for (auto& sp : s.project.spaces) { Uuid sid = sp.id; m.item (sp.name, [commit, sid] { commit ([sid] (Track& t) { t.fixedSpace = sid; }); }); }
            m.separator();
            for (auto& t : SpaceTemplate::all()) { auto* tp = &t; m.item ("New: " + t.name, [&s, tp, commit] { auto sid = edits::addSpace (s, *tp); commit ([sid] (Track& t) { t.fixedSpace = sid; }); }); }
            return m;
        });
    }
    if (t0.spaceMode != SpaceMode::dry) field ("Space amount", val ([] (const Track& t) { return percent (t.send); }), &Track::send, 0, 1, false, 1);
    field ("Muffle", val ([] (const Track& t) { return format (AutoParam::highCut, t.highCut); }), &Track::highCut, 200, 20000, true, 20000);
    field ("Low cut", val ([] (const Track& t) { return t.lowCut <= 25 ? std::string ("Off") : fmt ("%.0f Hz", t.lowCut); }), &Track::lowCut, 20, 2000, true, 20);

    presetSection (v, f, id);
    pluginSection (v, f, id);

    f.add<SectionRow> ("Position");
    f.add<ToggleRow> ("Spatial object", [trk] { auto* t = trk(); return t && t->spatial; }, [commit] (bool on) { commit ([on] (Track& t) { t.spatial = on; }); });
    if (t0.spatial) {
        // The room panner is the mixer's own panel (PannerView.swift PanPad), opened beside the inspector.
        auto* pan = f.add<ListItemRow> (val ([] (const Track& t) { return fmt ("Place in the room: %s, %s", t.position.x < -0.05 ? "left" : t.position.x > 0.05 ? "right" : "centre",
                                                                               t.position.y >= 0 ? "front" : "back"); }),
                                        nullptr, [tint] (visage::Canvas& c, float cx, float cy) { Icons::draw (c, Icon::cube, cx - 6, cy - 6, 12, 12, vc (tint()), 1.2f); }, nullptr);
        pan->row.onClick = [&s, id, pan] { mixer::openRoomPanel (s, pan, id); };
        auto* hz = f.add<FieldRow> ("Height", val ([] (const Track& t) { return fmt ("%.2f", t.position.z); }));
        hz->slider (0, 1, false, [trk] { auto* t = trk(); return t ? t->position.z : 0.0; }, [live] (double x) { live ([x] (Track& t) { t.position.z = x; }); }, ender (s), 0, tint);
        f.add<TextRow> (say ("Switch monitoring to Spatial to hear depth and height. In Stereo only left-right is audible."));
    } else {
        field ("Pan", val ([] (const Track& t) { return t.pan == 0 ? std::string ("Centre") : fmt ("%s %.0f", t.pan < 0 ? "L" : "R", std::abs (t.pan) * 100); }), &Track::pan, -1, 1, false, 0);
    }

    f.add<SectionRow> ("Automation");
    f.add<MenuRow> ([trk] { auto* t = trk(); return t && t->lane ? "Showing " + title (*t->lane) : std::string ("Show a lane"); }, [commit] {
        mixer::Menu m;
        m.item ("None", [commit] { commit ([] (Track& t) { t.lane.reset(); }); });
        for (auto p : allAutoParams()) m.item (title (p), [commit, p] { commit ([p] (Track& t) { t.lane = p; }); });
        return m;
    });
    auto* del = f.add<ButtonsRow>();
    del->above = 6;
    del->add (say ("Delete Track"), [&s] { tl::deleteSelection (s); });
}

} // namespace mt::insp
