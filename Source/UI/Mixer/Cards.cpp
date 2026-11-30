#include "Cards.h"
#include "MixerActions.h"
#include "UI/Look/Controls.h"
#include "Panels.h"

namespace mt::mixer {

/// One card: a track, a bus or the master (StripShell with StripLayout, compact).
class CardStrip : public visage::Frame {
public:
    enum class Kind { track, bus, master };

    CardStrip (Store& s, Kind k, Uuid i) : store (s), kind (k), id (std::move (i)) {
        auto add = [this] (visage::Frame& f) { addChild (&f); };
        if (kind == Kind::track) {
            pan.range = { -1, 1 };
            pan.tint = [] { return Theme::secondary(); };
            pan.label = [] (double v) { return side (v); };
            pan.g.value = [this] { auto* t = track(); return t ? (t->spatial ? t->position.x : t->pan) : 0.0; };
            pan.g.change = [this] (double v) {
                double x = std::abs (v) < 0.04 ? 0 : v;
                liveTrack (store, id, [x] (Track& t) { if (t.spatial) t.position.x = x; else t.pan = x; });
            };
            pan.g.end = [this] { store.commit(); };
            pan.g.reset = [this] { editTrack (store, id, [] (Track& t) { if (t.spatial) t.position.x = 0; else t.pan = 0; }); };
            add (pan);
            room.size = 10;
            room.spatial = [this] { auto* t = track(); return t && t->spatial; };
            room.pan = [this] { auto* t = track(); return t ? (t->spatial ? t->position.x : t->pan) : 0.0; };
            room.click = [this] (auto&) { openRoomPanel (store, &room, id); };
            add (room);
            c1.label = "M"; c1.tint = [] { return Theme::danger(); };
            c1.on = [this] { auto* t = track(); return t && t->mute; };
            c1.click = [this] (auto&) { editTrack (store, id, [] (Track& t) { t.mute = ! t.mute; }); };
            c2.label = "S";
            c2.on = [this] { auto* t = track(); return t && t->solo; };
            c2.click = [this] (auto&) { editTrack (store, id, [] (Track& t) { t.solo = ! t.solo; }); };
            c3.label = "Pre";
            c3.on = [this] { auto* t = track(); return t && t->fxBeforeFader.value_or (false); };
            c3.click = [this] (auto&) { editTrack (store, id, [] (Track& t) { t.fxBeforeFader = true; }); };
            c4.label = "Post"; c4.tint = [] { return white (0.75); };
            c4.on = [this] { auto* t = track(); return t && ! t->fxBeforeFader.value_or (false); };
            c4.click = [this] (auto&) { editTrack (store, id, [] (Track& t) { t.fxBeforeFader.reset(); }); };
            for (auto* c : { &c1, &c2, &c3, &c4 }) add (*c);
            p1.symbol = Icon::duck;
            p1.text = [this] { auto* t = track(); return t && t->duck ? fmt ("Duck %.0f", t->duck->depth) : std::string ("Duck"); };
            p1.on = [this] { auto* t = track(); return t && t->duck.has_value(); };
            p1.click = [this] (auto&) { openDuckPanel (store, &p1, id); };
            p2.symbol = Icon::arrowRight;
            p2.text = [this] {
                auto* t = track();
                auto* g = t ? store.project.group (t->groupID) : nullptr;
                return g ? g->name : std::string ("Master");
            };
            p2.click = [this] (auto&) { outputMenu (store, &p2, { 0, p2.height() + 2 }, id); };
            fader.g.value = [this] { auto* t = track(); return t ? t->volume : 0.0; };
            fader.g.change = [this] (double v) { liveTrack (store, id, [v] (Track& t) { t.volume = v; }); };
            fader.g.end = [this] { store.commit(); };
            fader.g.reset = [this] { editTrack (store, id, [] (Track& t) { t.volume = 0; }); };
            fader.tint = [this] { auto* t = track(); return t ? colour (t->kind) : white (1); };
            fader.menu = [this] (const visage::MouseEvent& e) {
                faderMenu (store, &fader, e.position, fader.g.value, [this] (double v) { editTrack (store, id, [v] (Track& t) { t.volume = v; }); }, "Reset");
            };
            meterL.level = [this] { return meters (store).track (id); };
        } else if (kind == Kind::bus) {
            c1.label = "M"; c1.tint = [] { return Theme::danger(); };
            c1.on = [this] { auto* g = group(); return g && g->mute; };
            c1.click = [this] (auto&) { editGroup (store, id, [] (TrackGroup& g) { g.mute = ! g.mute; }); };
            c2.label = "S";
            c2.on = [this] { auto* g = group(); return g && g->solo; };
            c2.click = [this] (auto&) { editGroup (store, id, [] (TrackGroup& g) { g.solo = ! g.solo; }); };
            add (c1); add (c2);
            p1.symbol = Icon::wand;
            p1.text = [this] { auto* g = group(); return (g ? presetOf (g->plugins) : std::nullopt).value_or ("Sound"); };
            p1.on = [this] { auto* g = group(); return g && presetOf (g->plugins).has_value(); };
            p1.click = [this] (auto&) { openPresetList (store, &p1, id); };
            p2.symbol = Icon::ellipsis;
            p2.text = [] { return std::string ("Bus"); };
            p2.click = [this] (auto&) { busMenu (store, &p2, { 0, p2.height() + 2 }, id); };
            p3.look = Plate::Look::cards;
            p3.symbol = Icon::arrowRight;
            p3.text = [] { return std::string ("Master"); };
            p3.dim = 0.55f;
            p3.setIgnoresMouseEvents (true, false);
            add (p3);
            fader.g.value = [this] { auto* g = group(); return g ? g->volume : 0.0; };
            fader.g.change = [this] (double v) { editGroup (store, id, [v] (TrackGroup& g) { g.volume = v; }, false); };
            fader.g.end = [this] { store.commit(); };
            fader.g.reset = [this] { editGroup (store, id, [] (TrackGroup& g) { g.volume = 0; }); };
            fader.tint = [] { return busColour(); };
            fader.menu = [this] (const visage::MouseEvent& e) {
                faderMenu (store, &fader, e.position, fader.g.value, [this] (double v) { editGroup (store, id, [v] (TrackGroup& g) { g.volume = v; }); }, "Reset");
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
                faderMenu (store, &fader, e.position, fader.g.value, [this] (double v) { store.mutate ([v] (Project& p) { if (std::abs (v) < 0.05) p.masterVolume.reset(); else p.masterVolume = v; }, false); }, "Reset");
            };
            meterL.level = [this] { return meters (store).master (0); };
            meterR.level = [this] { return meters (store).master (1); };
            add (meterR);
        }
        for (auto* p : { &p1, &p2 }) { p->look = Plate::Look::cards; if (kind != Kind::master) add (*p); }
        add (fader);
        add (meterL);
        // The Mac's hover hints (Mixer.swift).
        if (kind == Kind::track) {
            Hints::attach (room, "Room panner: place this track around and above the listener, as an object");
            Hints::attach (p1, "Sidechain: dip this track while another one is heard");
            Hints::attach (p2, "Output: straight to the master, or through a bus");
        } else if (kind == Kind::bus) {
            Hints::attach (p1, "One sound for everything on this bus. Tracks placed as objects in the room skip it.");
            Hints::attach (p2, "Rename or remove this bus. Removing it sends its tracks to the master.");
        }
    }

    const Track* track() const { return findTrack (store.project, id); }
    const TrackGroup* group() const { return findGroup (store.project, id); }

    Colour colourOf() const {
        if (kind == Kind::track) { auto* t = track(); return t ? colour (t->kind) : white (1); }
        if (kind == Kind::bus) return busColour();
        return white (0.85);
    }
    std::string name() const {
        if (kind == Kind::track) { auto* t = track(); return t ? t->name : std::string(); }
        if (kind == Kind::bus) { auto* g = group(); return g ? g->name : std::string(); }
        return "Master";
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
    void update() { setAlphaTransparency (dim() ? 0.6f : 1.0f); redrawAll(); }

    void resized() override { if (tall) layoutTall(); else layoutCompact(); }

    /// Tall (StripLayout, not compact): everything in one column, 7 apart. Cap, symbol, name, the pan block (34),
    /// the keys, the fader and meter taking what is left, the reading, then three rows.
    void layoutTall() {
        float W = width(), H = height();
        const float s = 7, row = CardsMixer::rowHeight, cw = CardsMixer::stripWidth - 14, pw = CardsMixer::stripWidth - 20;
        nameY = 8 + 3 + s + 14 + s;
        float y = nameY + 30 + s;
        if (kind == Kind::track) {
            pan.setBounds ((W - pw) / 2, y, pw, 18);
            room.setBounds ((W - pw) / 2, y + 21, pw, 13);
        }
        y += 34 + s;
        const float chipX = std::round ((W - 66) / 2);
        c1.setBounds (chipX, y, 30, row);
        c2.setBounds (chipX + 36, y, 30, row);
        y += row + s;
        const float rowsTop = H - 8 - 3 * row - 2 * s;
        dbY = rowsTop - s - 14;
        const float faderH = std::max (30.0f, dbY - s - y);
        const float group = kind == Kind::master ? 30 + 7 + 5 + 7 + 5 : 30 + 7 + 5;
        const float fx = std::round ((W - group) / 2);
        fader.setBounds (fx, y, 30, faderH);
        meterL.setBounds (fx + 37, y, 5, faderH);
        if (kind == Kind::master) meterR.setBounds (fx + 49, y, 5, faderH);
        float r = rowsTop;
        const float x = (W - cw) / 2;
        if (kind == Kind::track) {
            c3.setBounds (chipX, r, 30, row);
            c4.setBounds (chipX + 36, r, 30, row);
            r += row + s;
        }
        p1.setBounds (x, r, cw, row);
        r += row + s;
        p2.setBounds (x, r, cw, row);
        r += row + s;
        p3.setBounds (x, r, cw, row);
    }

    void layoutCompact() {
        float W = width(), H = height();
        float top = 41, bottom = H - 8;
        float faderH = std::max (40.0f, bottom - top - 5 - 14);
        fader.setBounds (7, top, 30, faderH);
        meterL.setBounds (7 + 37, top, 5, faderH);
        if (kind == Kind::master) meterR.setBounds (7 + 49, top, 5, faderH);
        dbY = top + faderH + 5;
        float x = W - 7 - CardsMixer::stripWidth + 14, cw = CardsMixer::stripWidth - 14;
        float y = top;
        if (kind == Kind::track) {
            pan.setBounds (x + 3, y, cw - 6, 18);
            room.setBounds (x + 3, y + 20, cw - 6, 13);
        }
        y += 34 + 6;
        float chipX = x + (cw - 66) / 2;
        c1.setBounds (chipX, y, 30, 22);
        c2.setBounds (chipX + 36, y, 30, 22);
        y += 22 + 6;
        if (kind == Kind::track) {
            c3.setBounds (chipX, y, 30, 22);
            c4.setBounds (chipX + 36, y, 30, 22);
            y += 22 + 6;
        }
        p1.setBounds (x, y, cw, 22);
        y += 22 + 6;
        p2.setBounds (x, y, cw, 22);
        y += 22 + 6;
        p3.setBounds (x, y, cw, 22);
    }

    void draw (visage::Canvas& c) override {
        float W = width(), H = height();
        bool sel = selected();
        Colour col = colourOf();
        c.setColor (vc (sel ? white (0.07) : Theme::raised()));
        c.roundedRectangle (0, 0, W, H, 10);
        // Glass wants a thin light edge to read as a surface; a selected card takes its track's colour instead.
        if (sel || Theme::glass()) {
            c.setColor (vc (sel ? col.opacity (0.6) : white (0.12)));
            c.roundedRectangleBorder (0, 0, W, H, 10, 1);
        }
        // The colour bar, fading across.
        c.setColor (horizontal (col, col.opacity (0.45)));
        c.roundedRectangle (7, 8, W - 14, 3, 1.5f);
        // Its symbol and name on one line.
        Icon sym = kind == Kind::track ? Icon::levels : kind == Kind::bus ? Icon::merge : Icon::sliders;
        if (kind == Kind::track) {
            auto* t = track();
            if (t) sym = t->kind == TrackKind::dialogue ? Icon::levels : Icon::levels;
        }
        auto f = face (11.5f, true);
        auto df = face (10.5f);
        if (tall) {
            // The symbol, then the name centred over up to two lines.
            icon (c, sym, W / 2, 18 + 7, 11, col);
            auto lines = wrapText (name(), 11.5f, W - 12, true);
            if (lines.size() > 2) {
                std::string rest;
                for (size_t i = 1; i < lines.size(); ++i) rest += (i > 1 ? " " : "") + lines[i];
                lines.resize (2);
                lines[1] = rest;
            }
            for (auto& l : lines) l = elide (l, f, W - 12);
            c.setColor (vc (Theme::primary()));
            const float lh = 14, y0 = nameY + (30 - lh * (float) lines.size()) / 2;
            for (size_t i = 0; i < lines.size(); ++i) drawText (c, lines[i], f, visage::Font::kCenter, 6, y0 + lh * (float) i, W - 12, lh);
            c.setColor (vc (white (0.85)));
            drawText (c, decibels (fader.g.value()), df, visage::Font::kCenter, 0, dbY, W, 14);
            if (kind == Kind::bus) {
                int members = 0;
                for (auto& t : store.project.tracks) if (t.groupID == id) ++members;
                c.setColor (vc (Theme::tertiary()));
                drawText (c, std::to_string (members) + (members == 1 ? " track" : " tracks"), face (10), visage::Font::kCenter, 0, nameY + 30 + 7, W, 34);
            }
            return;
        }
        icon (c, sym, 7 + 6, 18 + 8, 10, col);
        c.setColor (vc (Theme::primary()));
        drawText (c, elide (name(), f, W - 14 - 17), f, visage::Font::kLeft, 7 + 17, 18, W - 14 - 17, 16);
        // The level under the fader.
        c.setColor (vc (white (0.85)));
        drawText (c, decibels (fader.g.value()), df, visage::Font::kCenter, 0, dbY, 7 + 42 + (kind == Kind::master ? 12.0f : 0.0f) + 7, 14);
        if (kind == Kind::bus) {
            int members = 0;
            for (auto& t : store.project.tracks) if (t.groupID == id) ++members;
            float x = W - 7 - CardsMixer::stripWidth + 14;
            c.setColor (vc (Theme::tertiary()));
            drawText (c, std::to_string (members) + (members == 1 ? " track" : " tracks"), face (10), visage::Font::kCenter, x, 41, CardsMixer::stripWidth - 14, 34);
        }
    }

    void mouseDown (const visage::MouseEvent&) override {
        if (kind == Kind::track) store.selection = Selection::of (Selection::Kind::track, id);
        else if (kind == Kind::bus) store.selection = Selection::of (Selection::Kind::group, id);
        else return;
        store.changed();
    }

    Store& store;
    Kind kind;
    Uuid id;
    Slide pan;
    RoomButton room;
    Chip c1, c2, c3, c4;
    Plate p1, p2, p3;
    Fader fader { Fader::Look::cards };
    Meter meterL { store, Meter::Look::bar }, meterR { store, Meter::Look::bar };
    float dbY = 0, nameY = 0;
    bool tall = false;
};

// MARK: - CardsMixer

CardsMixer::CardsMixer (Store& s) : store (s) {
    addChild (&content);
    // The hairlines between the tracks, the buses and the master.
    content.onDraw() = [this] (visage::Canvas& c) {
        c.setColor (vc (Theme::line()));
        for (float x : dividers) c.fill (x, 10 + 6, 1, std::max (0.0f, (strips.empty() ? 0 : strips.front()->height()) - 12));
    };
    cables = std::make_unique<Cables> (store, false);
    cables->geometry = [this] { return PortGeometry { cardWidth(), gap, 9, masterWidth() }; };
    bar = std::make_unique<HScroll>();
    bar->moved = [this] (float x) { setScroll (x); };
    addChild (bar.get());
    bar->setOnTop (true);
    sync();
}

CardsMixer::~CardsMixer() = default;

std::string CardsMixer::signature() const {
    std::string s;
    for (auto& t : store.project.tracks) s += t.id + ";";
    s += "|";
    for (auto& g : store.project.groups.value_or (std::vector<TrackGroup> {})) s += g.id + ";";
    return s;
}

void CardsMixer::sync() {
    auto sig = signature();
    if (sig != built) {
        built = sig;
        for (auto& s : strips) content.removeChild (s.get());
        if (content.indexOfChild (cables.get()) >= 0) content.removeChild (cables.get());
        strips.clear();
        for (auto& t : store.project.tracks) strips.push_back (std::make_unique<CardStrip> (store, CardStrip::Kind::track, t.id));
        for (auto& g : store.project.groups.value_or (std::vector<TrackGroup> {})) strips.push_back (std::make_unique<CardStrip> (store, CardStrip::Kind::bus, g.id));
        strips.push_back (std::make_unique<CardStrip> (store, CardStrip::Kind::master, Uuid()));
        for (auto& s : strips) { s->tall = tall; content.addChild (s.get()); }
        content.addChild (cables.get());
        layout();
    }
    for (auto& s : strips) s->update();
    if (cablesShown != CablesSwitch::on()) layout();
    if (cablesShown) cables->wake();
    redraw();
}

void CardsMixer::resized() { layout(); }

void CardsMixer::layout() {
    const auto& p = store.project;
    // The cables switch (3989371): hidden, the cards take their height.
    cablesShown = CablesSwitch::on();
    cables->setVisible (cablesShown);
    const float pad = tall ? 14 : 10, cablesH = cablesShown ? cables->preferredHeight() : 0.0f, area = height() - (tall ? footer : 0);
    float stripH = std::max (tall ? 300.0f : 200.0f, area - 2 * pad - 4 - cablesH);
    float x = pad;
    dividers.clear();
    for (size_t i = 0; i < strips.size(); ++i) {
        auto& s = strips[i];
        bool firstBus = s->kind == CardStrip::Kind::bus && i == p.tracks.size();
        if (firstBus || s->kind == CardStrip::Kind::master) { dividers.push_back (x); x += 1 + gap; }
        float w = s->kind == CardStrip::Kind::master ? masterWidth() : cardWidth();
        s->setBounds (x, pad, w, stripH);
        x += w + gap;
    }
    total = x - gap + pad;
    cables->setBounds (pad, pad + stripH + 4, total - 2 * pad, cablesH);
    content.setBounds (-scroll, 0, std::max (total, width()), area);
    bar->setBounds (6, area - 7, width() - 12, 5);
    setScroll (scroll);
    content.redraw();
}

void CardsMixer::draw (visage::Canvas& c) {
    if (! tall) return;
    // The footer of the mixer's own window: the count, and how to use it.
    const auto& p = store.project;
    const size_t buses = p.groups ? p.groups->size() : 0;
    const float y = height() - footer;
    c.setColor (vc (Theme::line()));
    c.fill (0, y, width(), 1);
    std::string count = std::to_string (p.tracks.size()) + (p.tracks.size() == 1 ? " track" : " tracks");
    if (buses) count += ", " + std::to_string (buses) + (buses == 1 ? " bus" : " buses");
    auto f = face (11.5f);
    c.setColor (vc (Theme::secondary()));
    drawText (c, count, f, visage::Font::kLeft, 16, y + 1, width() - 32, footer - 1);
    const std::string hint = "Drag a cable from a track's socket to a bus, the master or another track \xc2\xb7 double-click a fader to reset";
    const float room = width() - 32 - textWidth (count, f) - 24;
    if (room > 80) {
        c.setColor (vc (Theme::tertiary()));
        drawText (c, elide (hint, f, room), f, visage::Font::kRight, width() - 16 - room, y + 1, room, footer - 1);
    }
}

void CardsMixer::setTall (bool t) {
    if (t == tall) return;
    tall = t;
    for (auto& s : strips) s->tall = tall;
    layout();
    for (auto& s : strips) s->resized();
    redrawAll();
}

void CardsMixer::setScroll (float x) {
    scroll = clamp (x, 0.0f, std::max (0.0f, total - width()));
    content.setTopLeft (-scroll, 0);
    bar->set (total, width(), scroll);
    redraw();
}

bool CardsMixer::mouseWheel (const visage::MouseEvent& e) {
    if (total <= width()) return false;
    float d = (std::abs (e.precise_wheel_delta_x) > std::abs (e.precise_wheel_delta_y) ? e.precise_wheel_delta_x : -e.precise_wheel_delta_y) * 60;
    setScroll (scroll + d);
    return true;
}

} // namespace mt::mixer
