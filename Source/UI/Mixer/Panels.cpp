#include "Panels.h"
#include "Controls.h"
#include "MixerActions.h"
#include <visage/widgets.h>
#include <deque>

namespace mt::mixer {

// MARK: - Panel

void Panel::draw (visage::Canvas& c) {
    float w = width(), h = height();
    c.setColor (vc (black (0.5)));
    c.roundedRectangleShadow (0, 4, w, h, 12, 22);
    c.setColor (vc (Theme::current().panel.mix (Theme::bg(), 0.35).opacity (0.97)));
    c.roundedRectangle (0, 0, w, h, 12);
    c.setColor (vc (white (0.1)));
    c.roundedRectangleBorder (0, 0, w, h, 12, 1);
}

namespace {

/// A pill-shaped button (DesignSystem.swift PillButtonStyle).
class Pill : public Control {
public:
    std::string label;
    std::function<bool()> enabled = [] { return true; };
    void draw (visage::Canvas& c) override {
        float o = enabled() ? 1.0f : 0.4f;
        float inset = pressed ? 0.02f : 0;
        float x = width() * inset, y = height() * inset, w = width() - 2 * x, h = height() - 2 * y;
        c.setColor (vc (Theme::raised().mix (black (1), pressed ? 0.08 : 0).opacity (o)));
        c.roundedRectangle (x, y, w, h, h / 2);
        if (hover && enabled()) { c.setColor (vc (white (0.05))); c.roundedRectangle (x, y, w, h, h / 2); }
        c.setColor (vc (white (o)));
        drawText (c, label, face (12, true), visage::Font::kCenter, x, y, w, h);
    }
    float preferred() const { return textWidth (label, face (12, true)) + 24; }
};

/// A small on/off switch.
class Switch : public Control {
public:
    std::function<bool()> on = [] { return false; };
    std::string label;
    void draw (visage::Canvas& c) override {
        bool lit = on();
        float w = 30, h = 17, y = (height() - h) / 2;
        c.setColor (vc (lit ? Theme::accent() : white (0.14)));
        c.roundedRectangle (0, y, w, h, h / 2);
        float k = h - 4, kx = lit ? w - k - 2 : 2;
        c.setColor (vc (black (0.3)));
        c.roundedRectangleShadow (kx, y + 2.5f, k, k, k / 2, 3);
        c.setColor (vc (white (1)));
        dot (c, kx + k / 2, y + h / 2, k / 2);
        c.setColor (vc (Theme::primary()));
        drawText (c, label, face (12), visage::Font::kLeft, w + 10, 0, width() - w - 10, height());
    }
};

/// A plate that opens a menu of choices: what is chosen, and the up-down chevron.
class Chooser : public Control {
public:
    std::function<std::string()> value;
    void draw (visage::Canvas& c) override {
        c.setColor (vc (Theme::raised()));
        c.roundedRectangle (0, 0, width(), height(), 8);
        if (hover) { c.setColor (vc (white (0.04))); c.roundedRectangle (0, 0, width(), height(), 8); }
        auto f = face (12.5f);
        c.setColor (vc (white (pressed ? 0.7 : 1)));
        drawText (c, elide (value(), f, width() - 40), f, visage::Font::kLeft, 10, 0, width() - 30, height());
        float cx = width() - 14, cy = height() / 2;
        c.setColor (vc (Theme::tertiary()));
        c.segment (cx - 3, cy - 2, cx, cy - 5, 1.3f, true); c.segment (cx + 3, cy - 2, cx, cy - 5, 1.3f, true);
        c.segment (cx - 3, cy + 2, cx, cy + 5, 1.3f, true); c.segment (cx + 3, cy + 2, cx, cy + 5, 1.3f, true);
    }
};

/// A panel laid out as one column of rows, top to bottom, as the SwiftUI VStacks it ports.
class ColumnPanel : public Panel {
public:
    struct Row {
        enum class Kind { text, frame, field, line, gap } kind = Kind::text;
        std::function<std::string()> str;
        visage::Font font;
        std::function<Colour()> colour = [] { return Theme::primary(); };
        bool wrapped = false;
        float height = 0, lineHeight = 15;
        visage::Frame* frame = nullptr;
        std::function<std::string()> value;      // a field's live value
        std::function<bool()> visible = [] { return true; };
        float y = 0, x = 0, w = 0;
        bool sideBySide = false;                  // sits to the right of the previous frame row
    };

    ColumnPanel (Store& s, float w) : store (s) {
        preferredWidth = w;
        token = store.listen ([this] { relayout(); redrawAll(); });
    }
    ~ColumnPanel() override { store.unlisten (token); }

    Row& title (std::function<std::string()> s) { return add ({ Row::Kind::text, std::move (s), face (13, true) }); }
    Row& small (std::string s) {
        Row r { Row::Kind::text, [s] { return s; }, face (11) };
        r.colour = [] { return Theme::tertiary(); };
        return add (r);
    }
    Row& caption (std::function<std::string()> s) {
        Row r { Row::Kind::text, std::move (s), face (11) };
        r.colour = [] { return Theme::tertiary(); };
        r.wrapped = true;
        return add (r);
    }
    Row& frame (visage::Frame& f, float h, float w = 0) {
        addChild (&f);
        Row r { Row::Kind::frame };
        r.frame = &f; r.height = h; r.w = w;
        return add (r);
    }
    Row& field (const std::string& name, std::function<std::string()> value, visage::Frame& f) {
        addChild (&f);
        Row r { Row::Kind::field, [name] { return name; }, face (11) };
        r.value = std::move (value); r.frame = &f; r.height = 14 + 3 + 18;
        return add (r);
    }
    Row& line() { return add ({ Row::Kind::line }); }

    void relayout() {
        float pad = 16, gap = 10, w = preferredWidth - 2 * pad, y = pad;
        Row* previous = nullptr;
        for (auto& r : rows) {
            bool show = r.visible();
            if (r.frame) r.frame->setVisible (show);
            if (! show) continue;
            if (r.sideBySide && previous && previous->frame) {
                r.y = previous->y;
                r.x = previous->x + previous->w + 8;
                r.frame->setBounds (r.x, r.y, r.w, r.height);
                continue;
            }
            if (previous) y += gap;
            r.y = y; r.x = pad;
            switch (r.kind) {
                case Row::Kind::text:
                    r.height = r.wrapped ? paragraphHeight (r.str(), r.font, w, r.lineHeight) : r.font.lineHeight() + 2;
                    break;
                case Row::Kind::frame:
                    if (r.w <= 0) r.w = w;
                    r.frame->setBounds (pad, y, r.w, r.height);
                    break;
                case Row::Kind::field:
                    r.frame->setBounds (pad, y + 17, w, 18);
                    break;
                case Row::Kind::line: r.height = 1; break;
                case Row::Kind::gap: break;
            }
            y += r.height;
            previous = &r;
        }
        float h = y + pad;
        if (std::abs (h - preferredHeight) > 0.5f) {
            preferredHeight = h;
            if (refit) refit();
        }
    }

    void draw (visage::Canvas& c) override {
        Panel::draw (c);
        float pad = 16, w = preferredWidth - 2 * pad;
        for (auto& r : rows) {
            if (! r.visible() || r.sideBySide) continue;
            switch (r.kind) {
                case Row::Kind::text:
                    c.setColor (vc (r.colour()));
                    if (r.wrapped) paragraph (c, r.str(), r.font, pad, r.y, w, r.lineHeight);
                    else drawText (c, r.str(), r.font, visage::Font::kLeft, pad, r.y, w, r.height);
                    break;
                case Row::Kind::field: {
                    auto f = face (11);
                    c.setColor (vc (Theme::secondary()));
                    drawText (c, r.str(), f, visage::Font::kLeft, pad, r.y, w, 14);
                    c.setColor (vc (white (0.85)));
                    drawText (c, r.value(), f, visage::Font::kRight, pad, r.y, w, 14);
                    break;
                }
                case Row::Kind::line:
                    c.setColor (vc (Theme::line()));
                    c.fill (pad, r.y, w, 1);
                    break;
                default: break;
            }
        }
    }

    template <typename T, typename... A> T* make (A&&... a) {
        auto f = std::make_unique<T> (std::forward<A> (a)...);
        auto* raw = f.get();
        owned.push_back (std::move (f));
        return raw;
    }

protected:
    std::vector<std::unique_ptr<visage::Frame>> owned;
    Row& add (Row r) { rows.push_back (std::move (r)); return rows.back(); }
    Store& store;
    std::deque<Row> rows;
    int token = 0;
};

/// The popover's frame owner: the panel's `refit` is wired by MixerView when it shows it.
void show (visage::Frame* from, std::unique_ptr<ColumnPanel> panel) {
    auto* h = host (from);
    if (! h) return;
    panel->relayout();
    auto* raw = panel.get();
    h->popover (from, from->localBounds(), std::move (panel));
    raw->relayout();
}

// MARK: - The room panner (PannerView.swift)

/// Room-centric amplitude panner, as Exporter.swift's pan714. Output order: L R C LFE Lrs Rrs Lss Rss Ltf Rtf Ltr Rtr.
/// The engine has the same; this copy only draws the panner.
std::array<float, 12> pan714 (Vec3 p) {
    double x = clamp (p.x, -1.0, 1.0), y = clamp (p.y, -1.0, 1.0), z = clamp (p.z, 0.0, 1.0);
    double h = pi / 2, bottom = std::cos (z * h), top = std::sin (z * h), xr = (x + 1) / 2;
    double left = std::cos (xr * h), right = std::sin (xr * h);
    std::array<double, 12> g {};
    double front = 0, sideG = 0, rear = 0;
    if (y >= 0) { front = std::sin (y * h); sideG = std::cos (y * h); } else { sideG = std::cos (-y * h); rear = std::sin (-y * h); }
    if (x < 0) { g[0] = std::sin (-x * h) * front; g[2] = std::cos (-x * h) * front; } else { g[1] = std::sin (x * h) * front; g[2] = std::cos (x * h) * front; }
    g[6] = left * sideG; g[7] = right * sideG;
    g[4] = left * rear; g[5] = right * rear;
    for (int i = 0; i < 8; ++i) g[(size_t) i] *= bottom;
    double fy = (y + 1) / 2;
    g[8] = left * std::sin (fy * h) * top; g[9] = right * std::sin (fy * h) * top;
    g[10] = left * std::cos (fy * h) * top; g[11] = right * std::cos (fy * h) * top;
    std::array<float, 12> out {};
    for (size_t i = 0; i < 12; ++i) out[i] = (float) g[i];
    return out;
}

/// Speaker places in the 7.1.4 order (RoomView.swift Speakers.places).
const std::array<Vec3, 12> places { Vec3 { -1, 1, 0 }, Vec3 { 1, 1, 0 }, Vec3 { 0, 1, 0 }, Vec3 { -0.45, 1, -0.3 },
                                    Vec3 { -1, -1, 0 }, Vec3 { 1, -1, 0 }, Vec3 { -1, 0, 0 }, Vec3 { 1, 0, 0 },
                                    Vec3 { -0.6, 0.5, 1 }, Vec3 { 0.6, 0.5, 1 }, Vec3 { -0.6, -0.5, 1 }, Vec3 { 0.6, -0.5, 1 } };

namespace Pan {
/// Room square (x right, y front, both -1 to 1) to unit disc: the square's corners land on the rim at 45 degrees.
visage::Point disc (double x, double y) {
    double h = std::hypot (x, y);
    if (h < 1e-9) return { 0, 0 };
    double k = std::max (std::abs (x), std::abs (y)) / h;
    return { (float) (x * k), (float) (y * k) };
}
std::pair<double, double> square (visage::Point d) {
    double dx = d.x, dy = d.y, r = std::hypot (dx, dy);
    if (r < 1e-9) return { 0, 0 };
    if (r > 1) { dx /= r; dy /= r; }
    double k = std::min (1.0, r) / std::max (std::abs (dx), std::abs (dy));
    return { clamp (dx * k, -1.0, 1.0), clamp (dy * k, -1.0, 1.0) };
}
double azimuth (double x, double y) {
    auto d = disc (x, y);
    if (std::hypot (d.x, d.y) < 1e-6) return 0;
    return std::atan2 ((double) d.x, (double) d.y) * 180 / pi;
}
double wrapDeg (double a) {
    double v = std::fmod (a, 360.0);
    if (v > 180) v -= 360;
    if (v < -180) v += 360;
    return v;
}
/// Half the width, in degrees, of the lit arc: the energy-weighted spread of the speakers carrying the sound.
double spread (Vec3 p, const std::array<float, 12>& gains) {
    double az = azimuth (p.x, p.y), energy = 0, moment = 0;
    for (size_t i = 0; i < 12; ++i) {
        if (i == 3 || gains[i] <= 0) continue;
        double d = wrapDeg (azimuth (places[i].x, places[i].y) - az), e = (double) gains[i] * gains[i];
        energy += e; moment += e * d * d;
    }
    double half = energy > 0 ? 14 + 1.5 * std::sqrt (moment / energy) : 14;
    auto d = disc (p.x, p.y);
    double r = std::hypot (d.x, d.y);
    if (r < 0.45) { double t = 1 - r / 0.45; half += (180 - half) * t * t * (3 - 2 * t); }
    return clamp (half, 14.0, 180.0);
}
}

/// Top-down surround panner (PanPad and PannerDisc). The puck is the sound; the speakers round the rim light with the
/// signal each gets, a lit arc on the rim shows how widely it is spread, and the glow round the puck grows as it rises.
class PanPad : public visage::Frame {
public:
    PanPad (Store& s, Uuid i) : store (s), id (std::move (i)) {}
    const Track* track() const { return findTrack (store.project, id); }

    struct Geo {
        visage::Point centre; float rim, disc, travel;
        visage::Point point (visage::Point d) const { return { centre.x + d.x * travel, centre.y - d.y * travel }; }
        visage::Point unit (visage::Point p) const { return { (p.x - centre.x) / travel, (centre.y - p.y) / travel }; }
        visage::Point polar (double deg, float r) const { double a = deg * pi / 180; return { centre.x + (float) std::sin (a) * r, centre.y - (float) std::cos (a) * r }; }
    };
    Geo geo() const {
        float top = 34, s = std::min (width(), height() - top);
        Geo g;
        g.centre = { width() / 2, top + s / 2 + 5 };
        g.rim = s / 2 - 12; g.disc = g.rim - 13; g.travel = g.disc - 9;
        return g;
    }

    void draw (visage::Canvas& c) override {
        auto* t = track();
        if (! t) return;
        Vec3 pos = t->position;
        Colour col = colour (t->kind);
        auto g = geo();
        auto gains = pan714 (pos);
        auto d = Pan::disc (pos.x, pos.y);
        double r = std::hypot (d.x, d.y), az = Pan::azimuth (pos.x, pos.y);
        auto puck = g.point (d);
        auto circleAt = [&] (visage::Point p, float rad) { dot (c, p.x, p.y, rad); };
        auto ringAt = [&] (visage::Point p, float rad, float w) { c.ring (p.x - rad - w / 2, p.y - rad - w / 2, (rad + w / 2) * 2, w); };
        // Readouts: angle, distance, elevation.
        std::string angle = r < 0.01 || std::abs (az) < 0.5 ? "0\xc2\xb0" : fmt ("%+.0f\xc2\xb0", az);
        std::array<std::pair<std::string, std::string>, 3> rd { std::pair<std::string, std::string> { "ANGLE", angle }, { "DISTANCE", fmt ("%.0f%%", r * 100) }, { "ELEVATION", fmt ("%.0f\xc2\xb0", pos.z * 90) } };
        float cw = width() / 3;
        for (size_t i = 0; i < 3; ++i) {
            c.setColor (vc (Theme::tertiary()));
            drawText (c, rd[i].first, face (8.5f, true), visage::Font::kCenter, cw * (float) i, 0, cw, 12);
            c.setColor (vc (white (0.9)));
            drawText (c, rd[i].second, face (12.5f), visage::Font::kCenter, cw * (float) i, 13, cw, 16);
        }
        // Floor.
        c.setColor (visage::Brush::radial (vc (white (0.095)), vc (white (0.035)), g.centre, g.disc));
        circleAt (g.centre, g.disc);
        // Speaker band.
        float band = (g.disc + g.rim) / 2;
        c.setColor (vc (black (0.42)));
        ringAt (g.centre, band, g.rim - g.disc);
        c.setColor (vc (white (0.07))); ringAt (g.centre, g.rim, 0.75f);
        c.setColor (vc (white (0.12))); ringAt (g.centre, g.disc, 0.75f);
        // Rings and spokes.
        c.setColor (vc (white (0.06)));
        for (int k = 1; k <= 3; ++k) ringAt (g.centre, g.travel * (float) k / 4, 0.75f);
        c.setColor (vc (white (0.085))); ringAt (g.centre, g.travel, 0.75f);
        for (int k = 0; k < 8; ++k) {
            auto a = g.polar (k * 45.0, 9), b = g.polar (k * 45.0, g.disc);
            c.setColor (vc (white (k % 2 == 0 ? 0.085 : 0.04)));
            c.segment (a.x, a.y, b.x, b.y, 0.75f, false);
        }
        // The ring the sound sits on, lit round the puck, and a line out to it.
        double half = Pan::spread (pos, gains);
        auto arcAt = [&] (double from, double to, float rad) { return arcPath (g.centre.x, g.centre.y, rad, (float) (from - 90), (float) (to - 90)); };
        if (r > 0.06) {
            double inner = std::min (half * 0.55, 150.0);
            c.setColor (vc (col.opacity (0.42)));
            strokePath (c, arcAt (az - inner, az + inner, (float) r * g.travel), 1.25f);
            c.setColor (linear (col.opacity (0), col.opacity (0.4), g.centre, puck));
            c.segment (g.centre.x, g.centre.y, puck.x, puck.y, 1, true);
        }
        // The arc of speakers carrying the sound, on the rim.
        auto rimArc = half >= 179.5 ? arcAt (0, 360, g.disc + 2.5f) : arcAt (az - half, az + half, g.disc + 2.5f);
        for (auto [w, o] : std::initializer_list<std::pair<float, double>> { { 13.0f, 0.07 }, { 7.5f, 0.16 }, { 3.0f, 0.95 } }) {
            c.setColor (vc (col.opacity (o)));
            strokePath (c, rimArc, w);
        }
        // Speakers: brighter the more signal they get.
        std::vector<int> shown;
        auto format = store.project.format();
        if (format == MixFormat::binaural) for (int i = 0; i < 12; ++i) shown.push_back (i);
        else shown = channels (format);
        for (int i : shown) {
            if (i == 3 || i < 0 || i >= 12) continue;
            auto& s = places[(size_t) i];
            bool high = s.z > 0.5;
            double a = Pan::azimuth (s.x, s.y);
            double lit = clamp ((double) gains[(size_t) i], 0.0, 1.0);
            auto at = g.polar (a, high ? g.travel * 0.74f : band + 1.5f);
            visage::Path p;
            p.addRoundedRectangle (-2.6f, -4.6f, 5.2f, 3.6f, 1);
            p.moveTo (-2.2f, -1.4f); p.lineTo (2.2f, -1.4f); p.lineTo (4.6f, 4.2f); p.lineTo (-4.6f, 4.2f); p.close();
            if (high) p.scale (0.72f);
            p.rotate ((float) (a * pi / 180));
            p.translate (at.x, at.y);
            if (lit > 0.02) { c.setColor (vc (col.opacity (lit))); c.fill (p); }
            if (high) { c.setColor (vc (white (0.22 + 0.5 * lit))); strokePath (c, p, 1); }
            else { c.setColor (vc (white (0.2 + 0.45 * lit))); c.fill (p); }
        }
        // The listener, seen from above, facing the screen.
        c.setColor (vc (white (0.3)));
        c.triangle (g.centre.x, g.centre.y - 7.5f, g.centre.x - 2.6f, g.centre.y - 3.6f, g.centre.x + 2.6f, g.centre.y - 3.6f);
        circleAt (g.centre, 4.5f);
        // Glow round the puck; it grows as the sound is lifted off the floor.
        float lift = (float) pos.z, outer = 26 + 26 * lift, near = 13 + 15 * lift;
        c.setColor (visage::Brush::radial (vc (col.opacity (0.2)), vc (col.opacity (0)), puck, outer));
        circleAt (puck, outer);
        c.setColor (visage::Brush::radial (vc (col.opacity (0.5)), vc (col.opacity (0)), puck, near));
        circleAt (puck, near);
        if (lift > 0.02f) { c.setColor (vc (col.opacity (0.55))); ringAt (puck, 9 + 13 * lift, 1); }
        float size = dragging ? 8.0f : 7.0f;
        c.setColor (vc (black (0.35))); circleAt ({ puck.x, puck.y + 1.5f }, size + 0.5f);
        c.setColor (vc (col)); circleAt (puck, size);
        c.setColor (vc (white (0.95))); ringAt (puck, size, 1.5f);
        c.setColor (vc (Theme::tertiary()));
        drawText (c, "SCREEN", face (8.5f, true), visage::Font::kCenter, 0, g.centre.y - g.rim - 16, width(), 12);
    }

    void mouseDown (const visage::MouseEvent& e) override {
        auto* t = track();
        if (! t) return;
        if (e.repeatClickCount() == 2) {
            // A second click in place returns the sound to the middle of the room.
            editTrack (store, id, [] (Track& tr) { tr.position.x = 0; tr.position.y = 0; });
            return;
        }
        auto g = geo();
        auto puck = g.point (Pan::disc (t->position.x, t->position.y));
        dragging = true;
        // Grabbing the puck never makes it jump; clicking elsewhere brings it to the pointer.
        virt = std::hypot (e.position.x - puck.x, e.position.y - puck.y) < 16 ? puck : e.position;
        previous = e.position;
        apply();
    }
    void mouseDrag (const visage::MouseEvent& e) override {
        if (! dragging) return;
        float fine = e.isShiftDown() ? 0.25f : 1.0f;
        virt.x += (e.position.x - previous.x) * fine;
        virt.y += (e.position.y - previous.y) * fine;
        previous = e.position;
        apply();
    }
    void mouseUp (const visage::MouseEvent&) override {
        if (! dragging) return;
        dragging = false;
        store.commit();
        redraw();
    }

private:
    void apply() {
        auto s = Pan::square (geo().unit (virt));
        liveTrack (store, id, [s] (Track& t) { t.position.x = s.first; t.position.y = s.second; });
        redraw();
    }
    Store& store;
    Uuid id;
    bool dragging = false;
    visage::Point virt, previous;
};

// MARK: - The sound list (SoundPresets.swift PresetList)

class PresetList : public Panel {
    struct Row { std::string name, about; bool heading; const SoundPreset* preset; };
public:
    PresetList (Store& s, Uuid g) : store (s), group (std::move (g)) {
        preferredWidth = 380; preferredHeight = 460;
        rows.push_back ({ "None", "The track as it is.", false, nullptr });
        for (auto& name : presetGroups()) {
            rows.push_back ({ name, "", true, nullptr });
            for (auto& p : soundPresets()) if (p.group == name) rows.push_back ({ p.name, p.about, false, &p });
        }
    }
    float rowHeight (const Row& r) const { return r.heading ? 35.0f : 40.0f; }
    float total() const { float h = 12; for (auto& r : rows) h += rowHeight (r); return h; }

    void draw (visage::Canvas& c) override {
        Panel::draw (c);
        auto* g = findGroup (store.project, group);
        auto current = g ? presetOf (g->plugins) : std::nullopt;
        c.saveState();
        c.trimClampBounds (0, 6, width(), height() - 12);
        float y = 6 - offset;
        for (size_t i = 0; i < rows.size(); ++i) {
            auto& r = rows[i];
            float h = rowHeight (r);
            if (y + h >= 0 && y <= height()) {
                if (r.heading) {
                    c.setColor (vc (Theme::line()));
                    c.fill (16, y + 6, width() - 32, 1);
                    c.setColor (vc (Theme::tertiary()));
                    drawText (c, r.name, face (11, true), visage::Font::kLeft, 16, y + 13, width() - 32, 22);
                } else {
                    bool on = r.preset ? current == r.preset->name : ! current.has_value();
                    if ((int) i == hover) { c.setColor (vc (white (0.09))); c.roundedRectangle (6, y, width() - 12, h, 7); }
                    if (on) {
                        c.setColor (vc (Theme::accent()));
                        float cx = 20, cy = y + h / 2;
                        c.segment (cx - 4, cy, cx - 1.5f, cy + 3, 1.6f, true);
                        c.segment (cx - 1.5f, cy + 3, cx + 4, cy - 3.5f, 1.6f, true);
                    }
                    c.setColor (vc (white (1)));
                    drawText (c, r.name, face (13), visage::Font::kLeft, 34, y + 3, width() - 50, 18);
                    auto f = face (11);
                    c.setColor (vc (Theme::secondary()));
                    drawText (c, elide (r.about, f, width() - 50), f, visage::Font::kLeft, 34, y + 20, width() - 50, 15);
                }
            }
            y += h;
        }
        c.restoreState();
        float view = height() - 12, all = total() - 12;
        if (all > view) {
            float len = std::max (30.0f, view * view / all), at = 6 + (view - len) * offset / (all - view);
            c.setColor (vc (white (0.22)));
            c.roundedRectangle (width() - 6, at, 3, len, 1.5f);
        }
    }
    int rowAt (float py) const {
        float y = 6 - offset;
        for (size_t i = 0; i < rows.size(); ++i) {
            float h = rowHeight (rows[i]);
            if (py >= y && py < y + h) return rows[i].heading ? -1 : (int) i;
            y += h;
        }
        return -1;
    }
    void mouseMove (const visage::MouseEvent& e) override { int h = rowAt (e.position.y); if (h != hover) { hover = h; redraw(); } }
    void mouseExit (const visage::MouseEvent&) override { hover = -1; redraw(); }
    void mouseUp (const visage::MouseEvent& e) override {
        int i = rowAt (e.position.y);
        if (i < 0) return;
        applyPresetToGroup (store, group, rows[(size_t) i].preset);
        if (auto* h = host (this)) h->closePopover();
    }
    bool mouseWheel (const visage::MouseEvent& e) override {
        float maxOffset = std::max (0.0f, total() - height());
        offset = clamp (offset - e.precise_wheel_delta_y * 40, 0.0f, maxOffset);
        hover = rowAt (e.position.y);
        redraw();
        return true;
    }
private:
    Store& store;
    Uuid group;
    std::vector<Row> rows;
    float offset = 0;
    int hover = -1;
};

// MARK: - A one-line question (Ask.text)

class AskPanel : public Panel {
public:
    AskPanel (std::string t, std::string i, const std::string& value, std::function<void (std::string)> a)
        : title (std::move (t)), info (std::move (i)), answer (std::move (a)) {
        preferredWidth = 280;
        editor.setFont (face (12.5f));
        editor.setTextFieldEntry();
        editor.setText (value);
        editor.setSelectOnFocus (true);
        editor.onEnterKey() = [this] { confirm(); };
        editor.onEscapeKey() = [this] { if (auto* h = host (this)) h->closePopover(); };
        addChild (&editor);
        ok.label = "OK";
        ok.click = [this] (auto&) { confirm(); };
        cancel.label = "Cancel";
        cancel.click = [this] (auto&) { if (auto* h = host (this)) h->closePopover(); };
        addChild (&ok);
        addChild (&cancel);
        float y = 16 + 18 + 6;
        infoH = info.empty() ? 0 : paragraphHeight (info, face (11), preferredWidth - 32, 15) + 6;
        y += infoH;
        editorY = y;
        preferredHeight = y + 28 + 12 + 28 + 14;
    }
    void resized() override {
        editor.setBounds (16, editorY, width() - 32, 28);
        float bw = 74;
        ok.setBounds (width() - 16 - bw, editorY + 40, bw, 28);
        cancel.setBounds (width() - 16 - 2 * bw - 8, editorY + 40, bw, 28);
    }
    void draw (visage::Canvas& c) override {
        Panel::draw (c);
        c.setColor (vc (Theme::primary()));
        drawText (c, title, face (13, true), visage::Font::kLeft, 16, 16, width() - 32, 18);
        if (! info.empty()) { c.setColor (vc (Theme::secondary())); paragraph (c, info, face (11), 16, 40, width() - 32, 15); }
    }
    void focus() { editor.requestKeyboardFocus(); }
private:
    void confirm() {
        auto t = trim (editor.text().toUtf8());
        auto a = answer;
        if (auto* h = host (this)) h->closePopover();   // this panel is gone after this line
        if (! t.empty() && a) a (t);
    }
    std::string title, info;
    std::function<void (std::string)> answer;
    visage::TextEditor editor;
    Pill ok, cancel;
    float infoH = 0, editorY = 0;
};

} // namespace

std::unique_ptr<visage::Frame> makeAskPanel (const std::string& title, const std::string& info, const std::string& value, std::function<void (std::string)> answer) {
    return std::make_unique<AskPanel> (title, info, value, std::move (answer));
}

void focusAskPanel (visage::Frame* f) { if (auto* a = dynamic_cast<AskPanel*> (f)) a->focus(); }

// MARK: - Panels

void openDuckPanel (Store& store, visage::Frame* from, const Uuid& id) {
    auto* t0 = findTrack (store.project, id);
    if (! t0) return;
    auto panel = std::make_unique<ColumnPanel> (store, 300);
    auto* P = panel.get();
    Store* s = &store;
    auto track = [s, id] { return findTrack (s->project, id); };
    auto carve = std::make_shared<double> (9.0);
    P->title ([track] { auto* t = track(); return "Duck " + (t ? t->name : std::string()); });
    P->small ("Listens to");
    auto* chooser = P->make<Chooser>();
    chooser->value = [s, track] {
        auto* t = track();
        if (! t || ! t->duck) return std::string ("Nothing (off)");
        if (t->duck->source) if (auto* src = findTrack (s->project, *t->duck->source)) return src->name;
        return std::string ("Every voice");
    };
    chooser->click = [s, id, track, chooser] (auto&) {
        auto* t = track();
        if (! t) return;
        auto source = t->duck ? t->duck->source : std::nullopt;
        Menu m;
        m.item ("Nothing (off)", [s, id] { setDucking (*s, id, false); }, true, ! t->duck);
        m.item ("Every voice", [s, id] { setDucking (*s, id, true, std::nullopt, std::optional<std::optional<Uuid>> (std::optional<Uuid>())); }, true, t->duck && ! source);
        bool any = false;
        for (auto& o : s->project.tracks) {
            if (o.id == id) continue;
            if (! any) { m.heading ("One track"); any = true; }
            Uuid oid = o.id;
            m.item (o.name, [s, id, oid] { setDucking (*s, id, true, std::nullopt, std::optional<std::optional<Uuid>> (oid)); }, true, source == oid);
        }
        m.show (chooser, { 0, chooser->height() + 2 });
    };
    P->frame (*chooser, 30);
    auto* dip = P->make<Slide>();
    dip->range = { 3, 18 };
    dip->g.value = [track] { auto* t = track(); return t && t->duck ? t->duck->depth : 9.0; };
    dip->g.change = [s, id, track] (double v) {
        auto* t = track();
        if (! t || ! t->duck) return;
        double old = t->duck->depth;
        liveTrack (*s, id, [v, old] (Track& tr) {
            if (! tr.duck) return;
            tr.duck->depth = v;
            auto key = toString (AutoParam::volume);
            if (auto it = tr.automation.find (key); it != tr.automation.end())
                for (auto& k : it->second) if (std::abs (k.value + old) < 0.01) k.value = -v;
        });
    };
    dip->g.end = [s] { s->commit(); };
    dip->g.reset = [dip] { dip->g.change (9); dip->g.end(); };
    auto hasDuck = [track] { auto* t = track(); return t && t->duck.has_value(); };
    P->field ("Dip", [track] { auto* t = track(); return t && t->duck ? fmt ("%.0f dB", t->duck->depth) : std::string(); }, *dip).visible = hasDuck;
    auto* again = P->make<Pill>();
    again->label = "Listen Again";
    again->click = [s, id] (auto&) { setDucking (*s, id, true); };
    auto& againRow = P->frame (*again, 28, again->preferred());
    againRow.visible = hasDuck;
    P->caption ([] { return std::string ("The whole track dips while the other is heard. The dips are points in its Volume lane, so you can move them. Listen again after the other track changes."); });
    P->line();
    P->small ("Or lower only what clashes");
    auto* most = P->make<Slide>();
    most->range = { 3, 18 };
    most->g.value = [carve] { return *carve; };
    most->g.change = [carve, P] (double v) { *carve = v; P->redrawAll(); };
    most->g.end = [] {};
    most->g.reset = [carve, P] { *carve = 9; P->redrawAll(); };
    P->field ("Most it lowers", [carve] { return fmt ("%.0f dB", *carve); }, *most);
    auto* make = P->make<Pill>();
    make->label = "Make Room with EQ";
    make->click = [s, id, carve, track] (auto&) {
        auto* t = track();
        auto source = t && t->duck ? t->duck->source : std::nullopt;
        if (Hooks::carveForVoice) Hooks::carveForVoice (*s, id, *carve, source);
        else s->say ("Making room with EQ is not in the Windows version yet.", true);
    };
    P->frame (*make, 28, make->preferred());
    P->caption ([s, track] {
        auto* t = track();
        std::string who = "the voice";
        if (t && t->duck && t->duck->source) if (auto* src = findTrack (s->project, *t->duck->source)) who = src->name;
        return "Follows " + who + " moment by moment: many times a second it lowers only the frequencies the other sound is using just then, and leaves the rest alone. Each clip gets a new take; the take before it is the original.";
    });
    show (from, std::move (panel));
}

void openRoomPanel (Store& store, visage::Frame* from, const Uuid& id) {
    if (! findTrack (store.project, id)) return;
    auto panel = std::make_unique<ColumnPanel> (store, 260);
    auto* P = panel.get();
    Store* s = &store;
    auto track = [s, id] { return findTrack (s->project, id); };
    P->title ([track] { auto* t = track(); return "Place " + (t ? t->name : std::string()); });
    auto* toggle = P->make<Switch>();
    toggle->on = [track] { auto* t = track(); return t && t->spatial; };
    toggle->click = [s, id] (auto&) { editTrack (*s, id, [] (Track& t) { t.spatial = ! t.spatial; }); };
    toggle->label = "An object in the room";
    P->frame (*toggle, 20);
    auto spatial = [track] { auto* t = track(); return t && t->spatial; };
    auto* pad = P->make<PanPad> (store, id);
    P->frame (*pad, 228 + 34).visible = spatial;
    auto* height = P->make<Slide>();
    height->range = { 0, 1 };
    height->g.value = [track] { auto* t = track(); return t ? t->position.z : 0.0; };
    height->g.change = [s, id] (double v) { liveTrack (*s, id, [v] (Track& t) { t.position.z = v; }); };
    height->g.end = [s] { s->commit(); };
    height->g.reset = [s, id] { editTrack (*s, id, [] (Track& t) { t.position.z = 0; }); };
    P->field ("Height", [track] { auto* t = track(); return t ? fmt ("%.2f", t->position.z) : std::string(); }, *height).visible = spatial;
    P->caption ([] { return std::string ("Off: the track is part of the stereo bed and only pans left and right. On: it becomes an object you place anywhere around and above the listener, and it is exported as one in the Atmos file."); })
        .visible = [spatial] { return ! spatial(); };
    show (from, std::move (panel));
}

void openPresetList (Store& store, visage::Frame* from, const Uuid& group) {
    auto* h = host (from);
    if (! h) return;
    h->popover (from, from->localBounds(), std::make_unique<PresetList> (store, group));
}

void typeLevel (Store&, visage::Frame* from, visage::Point at, double now, std::function<void (double)> set) {
    auto* h = host (from);
    if (! h) return;
    h->ask (from, { at.x - 1, at.y - 1, 2, 2 }, "Type a level", "In dB, between -48 and 12.", fmt ("%.1f", now), [set] (std::string text) {
        if (auto v = parseNumber (text)) set (clamp (*v, -48.0, 12.0));
    });
}

// MARK: - Menus

void outputMenu (Store& store, visage::Frame* from, visage::Point at, const Uuid& id) {
    auto* t = findTrack (store.project, id);
    if (! t) return;
    Store* s = &store;
    Menu m;
    m.item ("Master", [s, id] { setGroup (*s, std::nullopt, { id }); }, true, ! t->groupID);
    if (store.project.groups && ! store.project.groups->empty()) {
        m.heading ("Buses");
        for (auto& g : *store.project.groups) {
            std::string name = g.name;
            m.item (name, [s, id, name] { setGroup (*s, name, { id }); }, true, t->groupID == g.id);
        }
    }
    m.separator();
    m.item ("New Bus\xe2\x80\xa6", [s, id, from, at] {
        if (auto* h = host (from))
            h->ask (from, { at.x - 1, at.y - 1, 2, 2 }, "Name the bus", "Tracks sent to a bus share one fader, mute and solo, and can share one sound.",
                    nextBusName (s->project), [s, id] (std::string name) { setGroup (*s, name, { id }); });
    });
    m.show (from, at);
}

void automationMenu (Store& store, visage::Frame* from, visage::Point at, const Uuid& id) {
    auto* t = findTrack (store.project, id);
    if (! t) return;
    Store* s = &store;
    bool any = false;
    for (auto p : allAutoParams()) if (! t->keys (p).empty()) any = true;
    Menu m;
    m.heading (any ? "Automation on " + t->name : "No automation on " + t->name + " yet");
    for (auto p : allAutoParams()) {
        size_t n = t->keys (p).size();
        std::string label = title (p) + (n == 0 ? "" : "  \xc2\xb7  " + std::to_string (n) + (n == 1 ? " point" : " points"));
        m.item (label, [s, id, p] {
            editTrack (*s, id, [p] (Track& tr) { if (tr.lane == p) tr.lane.reset(); else tr.lane = p; });
            s->selection = Selection::of (Selection::Kind::track, id);
            s->changed();
        }, true, t->lane == p);
    }
    if (t->lane) {
        m.separator();
        m.item ("Hide the Lane on the Timeline", [s, id] { editTrack (*s, id, [] (Track& tr) { tr.lane.reset(); }); });
    }
    m.show (from, at);
}

void busMenu (Store& store, visage::Frame* from, visage::Point at, const Uuid& id) {
    auto* g = findGroup (store.project, id);
    if (! g) return;
    Store* s = &store;
    std::string name = g->name;
    Menu m;
    m.item ("Rename\xe2\x80\xa6", [s, id, from, at, name] {
        if (auto* h = host (from))
            h->ask (from, { at.x - 1, at.y - 1, 2, 2 }, "Rename the bus", "", name, [s, id] (std::string n) { editGroup (*s, id, [n] (TrackGroup& gr) { gr.name = n; }); });
    });
    m.item ("Remove the Bus", [s, id] { ungroup (*s, id); });
    m.show (from, at);
}

void faderMenu (Store& store, visage::Frame* from, visage::Point at, std::function<double()> get, std::function<void (double)> set, const std::string& resetLabel) {
    Store* s = &store;
    Menu m;
    m.item ("Type a Value\xe2\x80\xa6", [s, from, at, get, set] { typeLevel (*s, from, at, get ? get() : 0, set); });
    m.item (resetLabel, [set] { set (0); });
    m.show (from, at);
}

} // namespace mt::mixer
