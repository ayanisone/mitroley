#include "DubSheet.h"
#include "Services/Secrets.h"
#include <thread>

namespace mt {

namespace {
constexpr float kWidth = 480;
std::vector<ops::DubJob> snapshot() {
    auto& j = DubSheet::jobs();
    std::lock_guard g (j.lock);
    return j.list;
}
bool busy() {
    auto& j = DubSheet::jobs();
    std::lock_guard g (j.lock);
    return j.working;
}
}

DubSheet::Jobs& DubSheet::jobs() {
    static Jobs j;
    return j;
}

/// The languages in three columns, filtered by the search; click one to choose it.
class DubSheet::Languages : public visage::Frame {
public:
    explicit Languages (DubSheet& o) : owner (o) {}
    static constexpr float cell = 28, gap = 6;
    std::vector<const Dubbing::Language*> shown() const {
        std::vector<const Dubbing::Language*> out;
        auto q = lower (trim (owner.search.text()));
        for (auto& l : Dubbing::languages()) if (q.empty() || lower (l.name).find (q) != std::string::npos) out.push_back (&l);
        return out;
    }
    visage::Bounds cellAt (size_t i) const {
        const float w = (width() - 2 * gap) / 3;
        return { (float) (i % 3) * (w + gap), (float) (i / 3) * (cell + gap) - offset, w, cell };
    }
    void draw (visage::Canvas& c) override {
        auto list = shown();
        for (size_t i = 0; i < list.size(); ++i) {
            auto b = cellAt (i);
            if (b.bottom() < 0 || b.y() > height()) continue;
            const bool on = owner.chosen.count (list[i]->code) > 0;
            c.setColor (on ? vc (Theme::accent().opacity (0.14)) : ((int) i == hover ? white (0.09f) : vc (Theme::raised())));
            c.roundedRectangle (b.x(), b.y(), b.width(), b.height(), 7);
            const float cx = b.x() + 14, cy = b.y() + cell / 2;
            c.setColor (on ? vc (Theme::accent()) : vc (Theme::tertiary()));
            if (on) c.circle (cx - 6, cy - 6, 12); else c.ring (cx - 6, cy - 6, 12, 1.3f);
            drawText (c, list[i]->name, 12, on, white (1), b.x() + 26, b.y(), b.width() - 30, cell);
        }
    }
    int at (visage::Point p) const {
        auto list = shown();
        for (size_t i = 0; i < list.size(); ++i) if (cellAt (i).contains (p)) return (int) i;
        return -1;
    }
    void mouseMove (const visage::MouseEvent& e) override { int h = at (e.position); if (h != hover) { hover = h; redraw(); } }
    void mouseExit (const visage::MouseEvent&) override { hover = -1; redraw(); }
    void mouseDown (const visage::MouseEvent& e) override {
        int i = at (e.position);
        if (i < 0) return;
        std::string code = shown()[(size_t) i]->code;
        if (owner.chosen.count (code)) owner.chosen.erase (code); else owner.chosen.insert (code);
        owner.refresh();
    }
    bool mouseWheel (const visage::MouseEvent& e) override {
        const float total = std::ceil ((float) shown().size() / 3) * (cell + gap);
        offset = std::clamp (offset - e.precise_wheel_delta_y * 100, 0.0f, std::max (0.0f, total - height()));
        redraw();
        return true;
    }
    DubSheet& owner;
    float offset = 0;
    int hover = -1;
};

/// One line per language being dubbed: a mark (working, done or failed), its name and what it is doing.
class DubSheet::JobList : public visage::Frame {
public:
    static constexpr float line = 34, gap = 5;
    static float idealHeight() { auto n = snapshot().size(); return n ? (float) n * (line + gap) - gap : 0; }
    void draw (visage::Canvas& c) override {
        auto list = snapshot();
        float y = 0;
        for (auto& j : list) {
            c.setColor (vc (Theme::raised()));
            c.roundedRectangle (0, y, width(), line, 9);
            const float cx = 18, cy = y + line / 2;
            if (j.done) {
                c.setColor (vc (Colour::hex (0x4dd980)));
                c.circle (cx - 7, cy - 7, 14);
                c.setColor (vc (Theme::current().panel));
                c.segment (cx - 3.5f, cy, cx - 1, cy + 3, 2, true);
                c.segment (cx - 1, cy + 3, cx + 4, cy - 3, 2, true);
            } else if (j.failed) {
                c.setColor (vc (Theme::danger()));
                c.triangle (cx, cy - 7, cx + 7, cy + 6, cx - 7, cy + 6);
            } else {
                // A small arc that turns with the clock while the job runs.
                const double t = (double) std::chrono::steady_clock::now().time_since_epoch().count() / 1e9;
                c.setColor (vc (Theme::secondary()));
                c.arc (cx - 7, cy - 7, 14, 1.6f, (float) std::fmod (t * 6, 6.283), 2.0f, true);
            }
            drawText (c, Dubbing::name (j.language), 12.5f, true, white (1), 34, y, 140, line);
            drawText (c, j.state, 11.5f, false, j.failed ? vc (Theme::danger()) : vc (Theme::secondary()), 170, y, width() - 180, line, visage::Font::kRight);
            y += line + gap;
        }
        if (busy()) redraw();
    }
};

DubSheet::DubSheet (Store& s) : Sheet (s, kWidth), languages (std::make_unique<Languages> (*this)), list (std::make_unique<JobList>()) {
    sources = ops::dubSources (s.project);
    if (! sources.empty()) source = sources.front().first;
    std::vector<Picker::Option> options;
    for (size_t i = 0; i < sources.size(); ++i) options.push_back ({ std::to_string (i), sources[i].second });
    from = std::make_unique<Picker> (options, [this] {
        for (size_t i = 0; i < sources.size(); ++i) if (sources[i].first == source) return std::to_string (i);
        return std::string ("0");
    }, [this] (const std::string& v) { size_t i = (size_t) std::stoul (v); if (i < sources.size()) source = sources[i].first; refresh(); });
    search.editor.onTextChange() = [this] { languages->offset = 0; refresh(); };
    search.editor.onEnterKey() = [this] { confirm(); };
    search.editor.onEscapeKey() = [this] { if (dismiss) dismiss(); };
    close.onClick = [this] { if (dismiss) dismiss(); };
    go.onClick = [this] { confirm(); };
    buttons.addChild (&close);
    buttons.addChild (&go);
    buttons.onResize() += [this] {
        const float w = buttons.width(), gw = std::max (110.0f, go.idealWidth());
        go.setBounds (w - gw, 0, gw, PillButton::kHeight);
        close.setBounds (w - gw - 8 - 80, 0, 80, PillButton::kHeight);
    };

    auto picking = [] {
        auto j = snapshot();
        if (j.empty()) return true;
        if (busy()) return false;
        for (auto& x : j) if (! x.done) return false;
        return true;
    };
    title ("Dub");
    text ("ElevenLabs re-voices the speech in each language you pick, keeping the timing and the speakers' voices. Each language arrives on its own Voice-over track.");
    if (sources.empty())
        text ([] { return std::string ("There is nothing to dub yet. Import a video with speech, or put a voice on a Voice-over track."); },
              [] { return vc (Theme::danger()); });
    else labelled ("Dub from", *from, PillButton::kHeight, kWidth - 2 * pad - 120);
    control (search, 28).shown = [picking, this] { return picking() && (snapshot().empty() || chosen.empty()); };
    control (*languages, 230).shown = [picking, this] { return picking() && (snapshot().empty() || chosen.empty()); };
    text ("Each language is charged separately by ElevenLabs, by the length of the speech.").colour = [] { return vc (Theme::tertiary()); };
    control (*list, 0).shown = [] { return ! snapshot().empty(); };
    text ([] { return std::string (busy() ? "This takes a few minutes. You can close this and keep working." : ""); }, [] { return vc (Theme::tertiary()); });
    control (buttons, PillButton::kHeight);
    token = store.listen ([this] { refresh(); });
    refresh();
}

DubSheet::~DubSheet() { store.unlisten (token); }

void DubSheet::refresh() {
    auto j = snapshot();
    const bool working = busy();
    close.setText (working || ! j.empty() ? "Close" : "Cancel");
    if (j.empty()) {
        go.setText ("Dub " + std::to_string (chosen.size()) + " Language" + (chosen.size() == 1 ? "" : "s"));
        go.setEnabled (! chosen.empty() && ! sources.empty());
        go.setVisible (true);
    } else {
        go.setText ("Dub More");
        go.setEnabled (true);
        go.setVisible (! working);
    }
    // The job list's height follows the number of jobs.
    for (auto& r : rows) if (r.frame == list.get()) r.height = JobList::idealHeight();
    if (from) from->refresh();
    languages->redraw();
    list->redraw();
    buttons.resized();
    relayout();
}

void DubSheet::confirm() {
    auto j = snapshot();
    if (! j.empty()) {
        if (busy()) return;
        { std::lock_guard g (jobs().lock); jobs().list.clear(); }
        chosen.clear();
        refresh();
        return;
    }
    if (chosen.empty() || sources.empty()) return;
    start();
}

void DubSheet::start() {
    if (! Secrets::has (Secrets::Key::elevenLabs)) {
        store.say ("Add your ElevenLabs API key in Settings first.", true);
        store.showSettings = true;
        store.changed();
        return;
    }
    std::vector<std::string> langs;
    for (auto& l : Dubbing::languages()) if (chosen.count (l.code)) langs.push_back (l.code);
    {
        std::lock_guard g (jobs().lock);
        jobs().working = true;
        jobs().list.clear();
        for (auto& l : langs) jobs().list.push_back ({ l, "Starting", false, false });
    }
    Store* st = &store;
    auto from = source;
    std::thread ([st, from, langs] {
        try {
            ops::dub (*st, from, langs, [st] (const std::vector<ops::DubJob>& now) {
                { std::lock_guard g (jobs().lock); jobs().list = now; }
                visage::runOnEventThread ([st] { st->changed(); });
            });
        } catch (const std::exception& e) {
            std::string why = e.what();
            visage::runOnEventThread ([st, why] { st->say (why, true); });
        }
        { std::lock_guard g (jobs().lock); jobs().working = false; }
        visage::runOnEventThread ([st] { st->changed(); });
    }).detach();
    refresh();
}

} // namespace mt
