#include "Console.h"
#include "MixerActions.h"
#include "UI/Look/Controls.h"
#include "Panels.h"

namespace mt::mixer {

namespace {
const char* chosenKey = "consoleStripChosen";
}

/// One strip of the console: a track, a bus or the master. Its frame (Console.swift ConsoleShell) is the colour stripe
/// and name plate on top, then its controls, with a hairline down its right side.
class ConsoleStrip : public visage::Frame {
public:
    enum class Kind { track, bus, master };

    ConsoleStrip (Store& s, Kind k, Uuid i, int n) : store (s), kind (k), id (std::move (i)), number (n) {
        auto add = [this] (visage::Frame& f) { addChild (&f); };
        if (kind == Kind::track) {
            knob.range = { -1, 1 };
            knob.bipolar = true;
            knob.tint = [this] { auto* t = track(); return t ? colour (t->kind) : Theme::accent(); };
            knob.label = [] (double v) { return side (v); };
            knob.g.value = [this] { auto* t = track(); return t ? (t->spatial ? t->position.x : t->pan) : 0.0; };
            knob.g.change = [this] (double v) {
                double x = std::abs (v) < 0.04 ? 0 : v;
                liveTrack (store, id, [x] (Track& t) { if (t.spatial) t.position.x = x; else t.pan = x; });
            };
            knob.g.end = [this] { store.commit(); };
            knob.g.reset = [this] { editTrack (store, id, [] (Track& t) { if (t.spatial) t.position.x = 0; else t.pan = 0; }); };
            add (knob);
            room.spatial = [this] { auto* t = track(); return t && t->spatial; };
            room.pan = [this] { auto* t = track(); return t ? (t->spatial ? t->position.x : t->pan) : 0.0; };
            room.click = [this] (auto&) { openRoomPanel (store, &room, id); };
            add (room);

            k1.label = [] { return std::string ("M"); };
            k1.on = [this] { auto* t = track(); return t && t->mute; };
            k1.tint = [] { return Theme::danger(); };
            k1.click = [this] (auto&) { editTrack (store, id, [] (Track& t) { t.mute = ! t.mute; }); };
            k2.label = [] { return std::string ("S"); };
            k2.on = [this] { auto* t = track(); return t && t->solo; };
            k2.tint = [] { return amber(); };
            k2.click = [this] (auto&) { editTrack (store, id, [] (Track& t) { t.solo = ! t.solo; }); };
            k3.label = [this] { auto* t = track(); return std::string (t && t->fxBeforeFader.value_or (false) ? "PRE" : "PST"); };
            k3.on = [this] { auto* t = track(); return t && t->fxBeforeFader.value_or (false); };
            k3.tint = [] { return grey (0.82); };
            k3.click = [this] (auto&) { editTrack (store, id, [] (Track& t) { if (t.fxBeforeFader.value_or (false)) t.fxBeforeFader.reset(); else t.fxBeforeFader = true; }); };
            k4.label = [] { return std::string ("A"); };
            k4.on = [this] {
                auto* t = track();
                if (! t) return false;
                for (auto& [k, keys] : t->automation) if (! keys.empty()) return true;
                return false;
            };
            k4.click = [this] (auto&) { automationMenu (store, &k4, { 0, k4.height() + 2 }, id); };

            duck.symbol = Icon::duck;
            duck.on = [this] { auto* t = track(); return t && t->duck.has_value(); };
            duck.click = [this] (auto&) { openDuckPanel (store, &duck, id); };
            add (duck);
            out.look = Plate::Look::console;
            out.text = [this] {
                auto* t = track();
                auto* g = t ? store.project.group (t->groupID) : nullptr;
                return g ? g->name : std::string ("Master");
            };
            out.click = [this] (auto&) { outputMenu (store, &out, { 0, out.height() + 2 }, id); };
            add (out);

            fader.g.value = [this] { auto* t = track(); return t ? t->volume : 0.0; };
            fader.g.change = [this] (double v) { liveTrack (store, id, [v] (Track& t) { t.volume = v; }); };
            fader.g.end = [this] { store.commit(); };
            fader.g.reset = [this] { editTrack (store, id, [] (Track& t) { t.volume = 0; }); };
            fader.tint = [this] { auto* t = track(); return t ? colour (t->kind) : white (1); };
            fader.menu = [this] (const visage::MouseEvent& e) {
                faderMenu (store, &fader, e.position, fader.g.value, [this] (double v) { editTrack (store, id, [v] (Track& t) { t.volume = v; }); }, "Reset to 0 dB");
            };
            meterL.level = [this] { return meters (store).track (id); };
        } else if (kind == Kind::bus) {
            k1.label = [] { return std::string ("M"); };
            k1.on = [this] { auto* g = group(); return g && g->mute; };
            k1.tint = [] { return Theme::danger(); };
            k1.click = [this] (auto&) { editGroup (store, id, [] (TrackGroup& g) { g.mute = ! g.mute; }); };
            k2.label = [] { return std::string ("S"); };
            k2.on = [this] { auto* g = group(); return g && g->solo; };
            k2.tint = [] { return amber(); };
            k2.click = [this] (auto&) { editGroup (store, id, [] (TrackGroup& g) { g.solo = ! g.solo; }); };
            k3.label = [] { return std::string ("FX"); };
            k3.on = [this] { auto* g = group(); return g && presetOf (g->plugins).has_value(); };
            k3.click = [this] (auto&) { openPresetList (store, &k3, id); };
            k4.symbol = Icon::ellipsis;
            k4.click = [this] (auto&) { busMenu (store, &k4, { 0, k4.height() + 2 }, id); };
            out.look = Plate::Look::caption;
            out.text = [] { return std::string ("Master"); };
            out.setIgnoresMouseEvents (true, false);
            add (out);

            fader.g.value = [this] { auto* g = group(); return g ? g->volume : 0.0; };
            fader.g.change = [this] (double v) { editGroup (store, id, [v] (TrackGroup& g) { g.volume = v; }, false); };
            fader.g.end = [this] { store.commit(); };
            fader.g.reset = [this] { editGroup (store, id, [] (TrackGroup& g) { g.volume = 0; }); };
            fader.tint = [] { return busColour(); };
            fader.menu = [this] (const visage::MouseEvent& e) {
                faderMenu (store, &fader, e.position, fader.g.value, [this] (double v) { editGroup (store, id, [v] (TrackGroup& g) { g.volume = v; }); }, "Reset to 0 dB");
            };
            meterL.level = [this] {
                float m = 0;
                for (auto& t : store.project.tracks) if (t.groupID == id) m = std::max (m, meters (store).track (t.id));
                return m;
            };
        } else {
            fader.g.value = [this] { return store.project.masterVolume.value_or (0); };
            fader.g.change = [this] (double v) { store.live ([v] (Project& p) { if (std::abs (v) < 0.05) p.masterVolume.reset(); else p.masterVolume = v; }); };
            fader.g.end = [this] { store.commit(); };
            fader.g.reset = [this] { store.mutate ([] (Project& p) { p.masterVolume.reset(); }, false); };
            fader.tint = [] { return white (1); };
            fader.menu = [this] (const visage::MouseEvent& e) {
                faderMenu (store, &fader, e.position, fader.g.value, [this] (double v) { store.mutate ([v] (Project& p) { if (std::abs (v) < 0.05) p.masterVolume.reset(); else p.masterVolume = v; }, false); }, "Reset to 0 dB");
            };
            meterL.level = [this] { return meters (store).master (0); };
            meterR.level = [this] { return meters (store).master (1); };
            add (meterR);
        }
        if (kind != Kind::master) { add (k1); add (k2); add (k3); add (k4); }
        add (scale);
        add (fader);
        add (meterL);
        readout.text = [this] { return decibels (fader.g.value()); };
        readout.setIgnoresMouseEvents (true, false);
        add (readout);
        // The Mac's hover hints (Console.swift).
        if (kind == Kind::track) {
            Hints::attach (knob, "Pan: drag up or down. Double-click for the centre.");
            Hints::attach (room, "Room panner: place this track around and above the listener, as an object");
            Hints::attach (k4, [this] {
                auto* t = track();
                bool any = false;
                if (t) for (auto& [k, keys] : t->automation) if (! keys.empty()) any = true;
                return std::string (any ? "Automation on this track. Click to pick which lane the timeline shows."
                                        : "Automation: none on this track. Click to open a lane on the timeline and draw some.");
            });
            Hints::attach (duck, [this] {
                auto* t = track();
                return t && t->duck ? fmt ("Sidechain is on: this track dips %.0f dB", t->duck->depth) : std::string ("Sidechain: dip this track while another one is heard");
            });
            Hints::attach (out, "Output: straight to the master, or through a bus");
        } else if (kind == Kind::bus) {
            Hints::attach (k3, [this] {
                auto* g = group();
                auto sound = g ? presetOf (g->plugins) : std::nullopt;
                return sound ? "This bus has the " + *sound + " sound. Click to change it." : std::string ("One sound for everything on this bus. Tracks placed as objects in the room skip it.");
            });
            Hints::attach (k4, "Rename or remove this bus. Removing it sends its tracks to the master.");
            Hints::attach (out, "A bus plays into the master");
        }
    }

    const Track* track() const { return findTrack (store.project, id); }
    const TrackGroup* group() const { return findGroup (store.project, id); }

    Colour stripeColour() const {
        if (kind == Kind::track) { auto* t = track(); return t ? colour (t->kind) : white (1); }
        if (kind == Kind::bus) return busColour();
        return white (0.9);
    }
    std::string name() const {
        if (kind == Kind::track) { auto* t = track(); return t ? t->name : std::string(); }
        if (kind == Kind::bus) { auto* g = group(); return g ? g->name : std::string(); }
        return "MASTER";
    }
    bool selected() const {
        if (kind == Kind::track) return store.selection == Selection::of (Selection::Kind::track, id);
        if (kind == Kind::bus) return store.selection == Selection::of (Selection::Kind::group, id);
        return false;
    }
    bool dim() const {
        if (kind == Kind::track) {
            auto* t = track();
            if (! t) return false;
            auto* g = store.project.group (t->groupID);
            return t->mute || (g && g->mute);
        }
        if (kind == Kind::bus) { auto* g = group(); return g && g->mute; }
        return false;
    }

    void update() {
        setAlphaTransparency (dim() ? 0.62f : 1.0f);
        redrawAll();
    }

    void resized() override {
        float W = width(), H = height();
        if (kind == Kind::track) {
            knob.setBounds (W / 2 - 13, 27 + lift, 26, 26);
            room.setBounds (0, 54 + lift, W, 11);
        }
        float kx = std::round ((W - 57) / 2);
        k1.setBounds (kx, 70 + lift, 27, 17);
        k2.setBounds (kx + 30, 70 + lift, 27, 17);
        k3.setBounds (kx, 90 + lift, 27, 17);
        k4.setBounds (kx + 30, 90 + lift, 27, 17);
        float faderTop = 112 + lift, faderBottom = H - 47;
        float rowW = kind == Kind::master ? 59.0f : 51.0f;
        float x0 = std::round ((W - rowW) / 2), fh = std::max (30.0f, faderBottom - faderTop);
        scale.setBounds (x0, faderTop, 16, fh);
        fader.setBounds (x0 + 19, faderTop, 24, fh);
        meterL.setBounds (x0 + 46, faderTop, 5, fh);
        if (kind == Kind::master) meterR.setBounds (x0 + 54, faderTop, 5, fh);
        readout.setBounds (0, H - 42, W, 15);
        if (kind == Kind::track) {
            duck.setBounds (5, H - 22, 18, 17);
            out.setBounds (26, H - 22, W - 31, 17);
        } else if (kind == Kind::bus) out.setBounds (0, H - 22, W, 17);
    }

    void draw (visage::Canvas& c) override {
        float W = width(), H = height();
        bool sel = selected(), d = dim();
        Colour col = stripeColour();
        c.setColor (vc (black (sel ? 0.08 : 0.2)));
        c.fill (0, 0, W, H);
        // The name plate, under a stripe of the strip's colour fading across.
        c.setColor (vc (sel ? col.opacity (0.22) : black (0.2)));
        c.fill (0, 0, W, plate);
        c.setColor (horizontal (col.opacity (d ? 0.35 : 0.95), col.opacity (d ? 0.18 : 0.5)));
        c.fill (0, 0, W, 2);
        // The name is centred in its plate (Console.swift, 0d9310b and 3989371). The track's number, or a small mark on a
        // bus or the master, hangs off the name's left edge at a fixed 4 pt, so it never pulls the name off centre. The
        // side padding of 15 keeps room for it beside a long name.
        auto nf = face (9.0f), tf = face (10.5f, true);
        std::string shown = elide (name(), tf, std::max (10.0f, W - 30));
        float tw = textWidth (shown, tf), x = std::round ((W - tw) / 2);
        c.setColor (vc (Theme::primary()));
        drawText (c, shown, tf, visage::Font::kLeft, x, 2, tw + 2, plate - 2);
        c.setColor (vc (Theme::tertiary()));
        float mid = 2 + (plate - 2) / 2;
        if (kind == Kind::track) {
            std::string num = std::to_string (number);
            float nw = textWidth (num, nf);
            drawText (c, num, nf, visage::Font::kLeft, x - 4 - nw, 2, nw + 2, plate - 2);
        } else if (kind == Kind::bus) {
            icon (c, Icon::merge, x - 4 - 4.5f, mid, 9, Theme::tertiary());
        } else {
            // A small sum sign for the master, drawn in lines (SF Symbol "sum").
            float r = 3.5f, cx = x - 4 - r;
            c.segment (cx + r, mid - r, cx - r, mid - r, 1.1f, true);
            c.segment (cx - r, mid - r, cx + 0.5f, mid, 1.1f, true);
            c.segment (cx + 0.5f, mid, cx - r, mid + r, 1.1f, true);
            c.segment (cx - r, mid + r, cx + r, mid + r, 1.1f, true);
        }
        if (kind == Kind::bus) {
            int members = 0;
            for (auto& t : store.project.tracks) if (t.groupID == id) ++members;
            icon (c, Icon::merge, W / 2, 27 + lift + 13, 12, Theme::secondary());
            c.setColor (vc (Theme::tertiary()));
            drawText (c, std::to_string (members) + (members == 1 ? " track" : " tracks"), face (8.5f), visage::Font::kCenter, 0, 54 + lift, W, 11);
        }
        // The hairline down the right side.
        c.setColor (vc (Theme::line()));
        c.fill (W - 1, 0, 1, H);
    }

    void mouseDown (const visage::MouseEvent& e) override {
        // Double-click the name plate to rename a track or a bus (Console.swift, 3989371). The master keeps its name.
        if (e.repeatClickCount() == 2 && e.position.y < plate && kind != Kind::master) {
            if (auto* h = host (this)) {
                bool isTrack = kind == Kind::track;
                h->ask (this, { 0, 0, width(), plate }, isTrack ? "Rename Track" : "Rename Bus", {}, name(), [this, isTrack] (std::string t) {
                    while (! t.empty() && std::isspace ((unsigned char) t.back())) t.pop_back();
                    while (! t.empty() && std::isspace ((unsigned char) t.front())) t.erase (t.begin());
                    if (t.empty() || t == name()) return;
                    if (isTrack) editTrack (store, id, [t] (Track& x) { x.name = t; });
                    else editGroup (store, id, [t] (TrackGroup& g) { g.name = t; });
                });
            }
            return;
        }
        if (kind == Kind::track) store.selection = Selection::of (Selection::Kind::track, id);
        else if (kind == Kind::bus) store.selection = Selection::of (Selection::Kind::group, id);
        else return;
        store.changed();
    }

    /// The name plate under the colour line: 26 pt (Console.swift), 6 pt taller than before, so all below moves down.
    static constexpr float plate = 28, lift = 6;
    Store& store;
    Kind kind;
    Uuid id;
    int number;
    Knob knob;
    RoomButton room;
    Key k1, k2, k3, k4, duck;
    Plate out;
    Scale scale;
    Fader fader { Fader::Look::console };
    Meter meterL { store, Meter::Look::segments }, meterR { store, Meter::Look::segments };
    Readout readout;
};

/// The line between two strips is a handle: drag it to make every strip wider or narrower; double-click to fill again.
class StripHandle : public visage::Frame {
public:
    explicit StripHandle (ConsoleMixer& m) : mixer (m) {
        Hints::attach (*this, "Drag to make the mixer's strips wider or narrower. Double-click to have them fill the width again.");
    }
    void draw (visage::Canvas& c) override {
        if (! dragging) return;
        c.setColor (vc (Theme::accent().opacity (0.7)));
        c.fill (3, 0, 1, height());
    }
    void mouseEnter (const visage::MouseEvent&) override { setCursorStyle (visage::MouseCursor::HorizontalResize); }
    void mouseExit (const visage::MouseEvent&) override { if (! dragging) setCursorStyle (visage::MouseCursor::Arrow); }
    void mouseDown (const visage::MouseEvent& e) override {
        if (e.repeatClickCount() == 2) { mixer.choose (std::nullopt); return; }
        dragging = true;
        start = mixer.strip();
        startX = e.windowPosition().x;
        redraw();
    }
    void mouseDrag (const visage::MouseEvent& e) override {
        if (! dragging) return;
        float next = std::round (clamp (start + (e.windowPosition().x - startX), ConsoleMixer::minStrip, ConsoleMixer::maxStrip));
        if (! mixer.chosen() || *mixer.chosen() != next) mixer.choose (next);
    }
    void mouseUp (const visage::MouseEvent&) override {
        dragging = false;
        setCursorStyle (visage::MouseCursor::Arrow);
        redraw();
    }
private:
    ConsoleMixer& mixer;
    bool dragging = false;
    float start = 0, startX = 0;
};

// MARK: - ConsoleMixer

ConsoleMixer::ConsoleMixer (Store& s) : store (s) {
    if (store.settings().has (chosenKey)) chosenWidth = (float) store.settings().number (chosenKey, 64);
    addChild (&content);
    cables = std::make_unique<Cables> (store, true);
    cables->geometry = [this] { return PortGeometry { strip(), 0, divider, master() }; };
    bar = std::make_unique<HScroll>();
    bar->moved = [this] (float x) { setScroll (x); };
    addChild (bar.get());
    bar->setOnTop (true);
    sync();
}

ConsoleMixer::~ConsoleMixer() = default;

std::string ConsoleMixer::signature() const {
    std::string s;
    for (auto& t : store.project.tracks) s += t.id + ";";
    s += "|";
    for (auto& g : store.project.groups.value_or (std::vector<TrackGroup> {})) s += g.id + ";";
    return s;
}

float ConsoleMixer::strip() const {
    return std::min (maxStrip, std::max (chosenWidth ? minStrip : fitStrip, chosenWidth.value_or (fitted)));
}

void ConsoleMixer::choose (std::optional<float> w) {
    chosenWidth = w;
    if (w) store.settings().set (chosenKey, *w); else store.settings().remove (chosenKey);
    store.settings().save();
    layout();
    redrawAll();
}

void ConsoleMixer::sync() {
    auto sig = signature();
    if (sig != built) {
        built = sig;
        for (auto& s : strips) content.removeChild (s.get());
        for (auto& h : handles) content.removeChild (h.get());
        if (content.indexOfChild (cables.get()) >= 0) content.removeChild (cables.get());
        strips.clear();
        handles.clear();
        int n = 1;
        for (auto& t : store.project.tracks) strips.push_back (std::make_unique<ConsoleStrip> (store, ConsoleStrip::Kind::track, t.id, n++));
        for (auto& g : store.project.groups.value_or (std::vector<TrackGroup> {})) strips.push_back (std::make_unique<ConsoleStrip> (store, ConsoleStrip::Kind::bus, g.id, 0));
        strips.push_back (std::make_unique<ConsoleStrip> (store, ConsoleStrip::Kind::master, Uuid(), 0));
        for (auto& s : strips) {
            content.addChild (s.get());
            handles.push_back (std::make_unique<StripHandle> (*this));
        }
        for (auto& h : handles) { content.addChild (h.get()); h->setOnTop (true); }
        content.addChild (cables.get());
        layout();
    }
    for (auto& s : strips) s->update();
    if (cablesShown != CablesSwitch::on()) layout();
    if (cablesShown) cables->wake();
    redraw();
}

void ConsoleMixer::resized() { layout(); }

void ConsoleMixer::layout() {
    const auto& p = store.project;
    size_t buses = p.groups ? p.groups->size() : 0;
    // The strips share out the width, so the console runs from one side to the other without being resized by hand.
    float room = width() - 20 - divider * (buses ? 2 : 1) - 20;
    float next = std::floor (room / (float) (p.tracks.size() + buses + 1) * 2) / 2;
    if (std::abs (next - fitted) > 0.2f) fitted = next;
    // The cables switch (3989371): hidden, the strips take their height.
    cablesShown = CablesSwitch::on();
    cables->setVisible (cablesShown);
    float w = strip(), top = 6, cablesH = cablesShown ? cables->preferredHeight() : 0.0f;
    float stripH = std::max (180.0f, height() - top - 2 - cablesH - 8);
    float x = 10;
    size_t i = 0;
    for (auto& s : strips) {
        if (s->kind == ConsoleStrip::Kind::bus && i == p.tracks.size()) x += divider;
        if (s->kind == ConsoleStrip::Kind::master) x += divider;
        float sw = s->kind == ConsoleStrip::Kind::master ? master() : w;
        s->setBounds (x, top, sw, stripH);
        handles[i]->setBounds (x + sw - 4, top, 7, stripH);
        x += sw;
        ++i;
    }
    total = x + 10;
    cables->setBounds (10, top + stripH, total - 20, cablesH);
    content.setBounds (-scroll, 0, std::max (total, width()), height());
    bar->setBounds (6, height() - 7, width() - 12, 5);
    setScroll (scroll);
}

void ConsoleMixer::setScroll (float x) {
    scroll = clamp (x, 0.0f, std::max (0.0f, total - width()));
    content.setTopLeft (-scroll, 0);
    bar->set (total, width(), scroll);
    redraw();
}

bool ConsoleMixer::mouseWheel (const visage::MouseEvent& e) {
    if (total <= width()) return false;
    float d = (std::abs (e.precise_wheel_delta_x) > std::abs (e.precise_wheel_delta_y) ? e.precise_wheel_delta_x : -e.precise_wheel_delta_y) * 60;
    setScroll (scroll + d);
    return true;
}

// MARK: - HScroll

void HScroll::draw (visage::Canvas& c) {
    if (total <= shown) return;
    float w = width(), len = std::max (24.0f, w * shown / total), x = (w - len) * (at / std::max (1.0f, total - shown));
    float h = hover ? height() : 3.0f;
    c.setColor (vc (white (hover ? 0.4 : 0.22)));
    c.roundedRectangle (x, height() - h, len, h, h / 2);
}

void HScroll::mouseDown (const visage::MouseEvent& e) { grabAt = e.position.x; grabFrom = at; }

void HScroll::mouseDrag (const visage::MouseEvent& e) {
    float w = width(), len = std::max (24.0f, w * shown / total);
    float per = (total - shown) / std::max (1.0f, w - len);
    if (moved) moved (grabFrom + (e.position.x - grabAt) * per);
}

} // namespace mt::mixer
