#include "Transport.h"

namespace mt {

// MARK: - Parts

/// Reads the playhead on its own, so nothing else redraws sixty times a second.
class TransportBar::Timecode : public visage::Frame {
public:
    static constexpr float width = 152;
    Timecode() { setIgnoresMouseEvents (true, false); }
    void set (double t, double duration, double fps) {
        auto a = timecode (t, fps), b = timecode (duration, fps);
        if (a == now && b == total) return;
        now = a; total = b;
        redraw();
    }
    void draw (visage::Canvas& c) override {
        const float big = 20, small = 11;
        const float wBig = textWidth (now, big);
        // Both on one baseline: the small one sits lower by the difference in their heights.
        drawText (c, now, big, false, vc (Theme::primary()), 0, 0, wBig + 4, height());
        drawText (c, total, small, false, vc (Theme::tertiary()), wBig + 6, 3.5f, width - wBig - 6, height());
    }
    std::string now, total;
};

/// The output meter: two bars and the integrated loudness under LUFS. Click it for the master effects.
class TransportBar::Meter : public Pressable {
public:
    static constexpr float width = 72 + 8 + 36;
    explicit Meter (Store& s) : store (s) {
        setPressScale (0.97f);
        Hints::attach (*this, "Output level and integrated loudness. Click for the master effects rack.");
    }
    /// Reads the engine's peaks; returns true while there is anything to show.
    bool tick (bool playing) {
        auto m = store.engine().masterMeter();
        // Rises at once, falls back over about half a second.
        const float l = std::max (m.peakL, levelL * 0.8f), r = std::max (m.peakR, levelR * 0.8f);
        const bool changed = std::abs (l - levelL) > 1e-5f || std::abs (r - levelR) > 1e-5f || playing != wasPlaying;
        levelL = l < 1e-4f && ! playing ? 0 : l;
        levelR = r < 1e-4f && ! playing ? 0 : r;
        wasPlaying = playing;
        if (changed) redraw();
        return playing || levelL > 0 || levelR > 0;
    }
    void draw (visage::Canvas& c) override {
        const float k = scale(), a = fade();
        const float cy = height() / 2;
        auto bar = [&] (float level, float y) {
            const double db = linearToDb (level);
            const float u = (float) std::clamp ((db + 54) / 54, 0.0, 1.0);
            c.setColor (white (0.1f * a));
            c.roundedRectangle (0, y, 72 * k, 4, 2);
            if (u > 0) {
                auto colour = db > -1 ? vc (Theme::danger()) : db > -9 ? vc (Theme::accent()) : visage::Color (1, 0.3f, 0.85f, 0.5f);
                c.setColor (colour.withAlpha (a));
                c.roundedRectangle (0, y, std::max (4.0f, 72 * k * u), 4, 2);
            }
        };
        bar (levelL, cy - 3.5f);
        bar (levelR, cy + 0.5f);
        drawText (c, "\xe2\x80\x93.\xe2\x80\x93", 11.5f, true, wasPlaying ? vc (Theme::primary()) : vc (Theme::secondary()), 80, cy - 10, 36, 14,
                  visage::Font::kRight);
        drawTracked (c, "LUFS", 7.5f, 0.6f, vc (Theme::tertiary()), 80, cy + 3, 36, 9, visage::Font::kRight);
    }
    Store& store;
    float levelL = 0, levelR = 0;
    bool wasPlaying = false;
};

/// The video's own soundtrack: a film frame with a speaker badge. Click to mute it or bring it back.
class TransportBar::FilmButton : public Pressable {
public:
    FilmButton() { setPressScale (0.88f); }
    void draw (visage::Canvas& c) override {
        const float k = scale(), a = fade();
        const float s = 15 * k, cx = width() / 2, cy = height() / 2;
        Icons::draw (c, Icon::film, cx - s / 2, cy - s / 2, s, s, (on ? white (1) : vc (Theme::tertiary())).withAlpha (a * (on ? 1 : Theme::tertiary().alpha())), 1.2f);
        const float b = 9 * k;
        Icons::draw (c, on ? Icon::speaker : Icon::speakerSlash, cx + s / 2 - b / 2 + 1, cy + s / 2 - b / 2 - 1, b, b,
                     (on ? vc (Theme::accent()) : vc (Theme::tertiary())).withAlpha (a * (on ? 1 : Theme::tertiary().alpha())), 1.4f);
    }
    bool on = false;
};

/// What this session is mixed for, with a menu of the four formats.
class TransportBar::FormatButton : public Pressable {
public:
    FormatButton() { setPressScale (0.97f); }
    float idealWidth() const { return std::ceil (textWidth (text, 12, true)) + 4 + 9 + 20; }
    void draw (visage::Canvas& c) override {
        const float k = scale(), a = fade();
        const float w = width() * k, h = 28 * k, x = (width() - w) / 2, y = (height() - h) / 2;
        c.setColor (white ((held ? 0.14f : hover ? 0.1f : 0.08f) * a));
        c.roundedRectangle (x, y, w, h, h / 2);
        drawText (c, text, 12 * k, true, white (a), x + 10, y, w - 20, h);
        Icons::draw (c, Icon::chevronUpDown, x + w - 10 - 9, y + h / 2 - 5, 9, 10, vc (Theme::tertiary().opacity (a)), 1.5f);
    }
    std::string text;
};

// MARK: - The bar

TransportBar::TransportBar (Store& s) : GlassPanel (Kind::floating, Shape::capsule), store (s),
    time (std::make_unique<Timecode>()), filmButton (std::make_unique<FilmButton>()), meter (std::make_unique<Meter> (s)),
    format (std::make_unique<FormatButton>()), clock ([this] (double dt) { return step (dt); }) {
    for (visage::Frame* f : std::initializer_list<visage::Frame*> { &back, &play, time.get(), &loopButton, filmButton.get(), &filmVolume, &mineFilm,
                                                                    meter.get(), format.get(), &monitor })
        addChild (f);

    back.setPressScale (0.88f);
    back.setColour (white (1));
    back.onClick = [this] { store.seek (store.loop ? store.project.loopStart.value_or (0) : 0); };
    Hints::attach (back, "Back to start (Return)");

    play.setDisc (white (0.14f));
    play.setPressScale (0.9f);
    play.onClick = [this] { store.togglePlay(); };
    Hints::attach (play, "Play or pause (Space)");

    loopButton.setPressScale (0.88f);
    loopButton.setWeight (1.4f);
    loopButton.onClick = [this] { store.setLoop (! store.loop); };
    Hints::attach (loopButton, [this] { return std::string (store.project.loopRange() ? "Loop the marked section" : "Loop the whole film. Shift-drag on the ruler to loop a section."); });
    loopButton.onMenu = [this] (const visage::MouseEvent&) {
        visage::PopupMenu m;
        m.addOption (1, "Loop Selection").enable (onLoopSelection != nullptr);
        m.addOption (2, "Clear Loop Region").enable (store.project.loopRange().has_value());
        m.onSelection() = [this] (int id) {
            if (id == 1 && onLoopSelection) onLoopSelection();
            if (id == 2) store.mutate ([] (Project& p) { p.loopStart.reset(); p.loopEnd.reset(); });
        };
        m.show (&loopButton);
    };
    Hints::attach (loopButton, [this] {
        return std::string (store.project.loopRange() ? "Loop the marked section" : "Loop the whole film. Shift-drag on the ruler to loop a section.");
    });

    filmButton->onClick = [this] {
        const double v = store.project.videoVolume;
        store.mutate ([v] (Project& p) { p.videoVolume = v > 0.001 ? 0 : 1; });
    };
    Hints::attach (*filmButton, "The film's own sound. Click to mute it or bring it back.");
    filmVolume.setTint (Theme::secondary());
    filmVolume.setReset (0.0);
    filmVolume.onChange = [this] (double v) { store.live ([v] (Project& p) { p.videoVolume = v; }); };
    filmVolume.onEnd = [this] { store.commit(); };
    filmVolume.label = [] (double v) { return std::to_string ((int) std::lround (v * 100)) + "%"; };
    Hints::attach (filmVolume, "How loud the film's own sound plays under yours");

    mineFilm.onSelect = [this] (int i) { store.setFilmOnly (i == 1); };
    Hints::attach (mineFilm, "Compare: Mine plays the sound made here. Film plays only the video's own sound. Press \\ to flip.");

    meter->onClick = [this] { if (onShowMaster) onShowMaster(); };

    format->onClick = [this] {
        visage::PopupMenu m;
        for (auto f : { MixFormat::atmos714, MixFormat::surround51, MixFormat::binaural, MixFormat::stereo })
            m.addOption ((int) f, title (f) + "    " + detail (f)).select (f == store.project.format());
        m.onSelection() = [this] (int id) {
            auto f = (MixFormat) id;
            if (f != store.project.format()) store.mutate ([f] (Project& p) { p.mixFormat = f; });
        };
        m.show (format.get());
    };
    Hints::attach (*format, "What this session is mixed for. You can still export every other format from it.");

    monitor.onSelect = [this] (int i) { store.setMonitor (i == 1 ? MonitorMode::spatial : MonitorMode::stereo); };
    Hints::attach (monitor, "Spatial renders object tracks around you. Best on headphones.");

    token = store.listen ([this] { refresh(); });
    refresh();
}

TransportBar::~TransportBar() { store.unlisten (token); }

visage::Frame* TransportBar::meterFrame() const { return meter.get(); }

bool TransportBar::step (double) {
    const bool p = store.engine().isPlaying();
    time->set (store.playhead(), store.project.duration, store.project.fps);
    const bool metering = meter->isVisible() && meter->tick (p);
    if (p != playing) refresh();
    return p || metering;
}

void TransportBar::refresh() {
    playing = store.engine().isPlaying();
    play.setIcon (playing ? Icon::pause : Icon::play);
    loopButton.setColour (store.loop ? vc (Theme::accent()) : vc (Theme::secondary()));
    const bool hasVideo = store.project.video.has_value();
    filmButton->on = store.project.videoVolume > 0.001;
    filmButton->setEnabled (hasVideo && ! store.filmOnly);
    filmVolume.setEnabled (hasVideo && ! store.filmOnly);
    mineFilm.setSelected (store.filmOnly ? 1 : 0);
    monitor.setSelected (store.monitor == MonitorMode::spatial ? 1 : 0);
    filmVolume.setValue (store.project.videoVolume);
    filmButton->redraw();
    mineFilm.setEnabled (hasVideo);
    const auto f = title (store.project.format());
    if (f != format->text) { format->text = f; format->redraw(); resized(); }
    time->set (store.playhead(), store.project.duration, store.project.fps);
    if (playing) clock.kick();
    else step (0);
}

float TransportBar::widthFor (int level) const {
    std::vector<float> w { 20, 36, Timecode::width, 20, 1, 24 + (level < 1 ? 8.0f + 64 : 0.0f) };
    if (level < 3) w.push_back (mineFilm.idealWidth());
    if (level < 2) { w.push_back (1); w.push_back (Meter::width); }
    w.push_back (1);
    w.push_back (format->idealWidth());
    w.push_back (monitor.idealWidth());
    float total = 32 + 16 * ((float) w.size() - 1);
    for (auto x : w) total += x;
    return total;
}

visage::Bounds TransportBar::place (float paneX, float paneW, float bottom, float gap) {
    const float avail = paneW - 20;
    tight = 3;
    for (int level = 0; level <= 3; ++level) if (widthFor (level) <= avail) { tight = level; break; }
    const float w = std::round (widthFor (tight));
    visage::Bounds b (std::round (paneX + paneW / 2 - w / 2), std::round (bottom - gap - barHeight), w, barHeight);
    setBounds (b);
    resized();
    return b;
}

void TransportBar::resized() {
    GlassPanel::resized();
    float x = 16;
    const float cy = height() / 2;
    dividers.clear();
    auto put = [&] (visage::Frame& f, float w, float h) {
        f.setVisible (true);
        f.setBounds (x, std::round (cy - h / 2), w, h);
        x += w + 16;
    };
    auto divider = [&] { dividers.push_back (x); x += 1 + 16; };
    put (back, 20, 36);
    put (play, 36, 36);
    put (*time, Timecode::width, 36);
    put (loopButton, 20, 36);
    divider();
    filmButton->setBounds (x, cy - 18, 24, 36);
    x += 24;
    if (tight < 1) { filmVolume.setVisible (true); filmVolume.setBounds (x + 8, cy - 9, 64, 18); x += 8 + 64; }
    else filmVolume.setVisible (false);
    x += 16;
    if (tight < 3) put (mineFilm, mineFilm.idealWidth(), mineFilm.idealHeight()); else mineFilm.setVisible (false);
    if (tight < 2) { divider(); put (*meter, Meter::width, 30); } else meter->setVisible (false);
    divider();
    put (*format, format->idealWidth(), 28);
    put (monitor, monitor.idealWidth(), monitor.idealHeight());
    redraw();
}

void TransportBar::draw (visage::Canvas& c) {
    GlassPanel::draw (c);
    c.setColor (vc (Theme::line()));
    for (auto x : dividers) c.fill (x, height() / 2 - 10, 1, 20);
}

} // namespace mt
