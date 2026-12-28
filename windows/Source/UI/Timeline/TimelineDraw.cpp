#include "TimelineDraw.h"

namespace mt::tl {

// MARK: - Text

const visage::Font& font (float size, bool semibold) {
    static std::map<std::pair<int, bool>, visage::Font> cache;
    auto key = std::make_pair ((int) std::lround (size * 10), semibold);
    auto it = cache.find (key);
    if (it == cache.end()) it = cache.emplace (key, uiFont (size, semibold)).first;
    return it->second;
}

static const visage::Font& measuring (float size, bool semibold) {
    static std::map<std::pair<int, bool>, visage::Font> cache;
    auto key = std::make_pair ((int) std::lround (size * 10), semibold);
    auto it = cache.find (key);
    if (it == cache.end()) it = cache.emplace (key, uiFont (size, semibold).withDpiScale (1.0f)).first;
    return it->second;
}

float textWidth (const std::string& s, float size, bool semibold) {
    return measuring (size, semibold).stringWidth (visage::String (s).toUtf32());
}

std::string fitText (const std::string& s, float size, bool semibold, float width) {
    if (width <= 0) return {};
    auto& f = measuring (size, semibold);
    auto u = visage::String (s).toUtf32();
    if (f.stringWidth (u) <= width) return s;
    const std::u32string dots = U"…";
    float room = width - f.stringWidth (dots);
    if (room <= 0) return {};
    int keep = f.widthOverflowIndex (u.c_str(), (int) u.size(), room);
    keep = std::max (0, std::min ((int) u.size(), keep));
    while (keep > 0 && u[(size_t) keep - 1] == U' ') --keep;
    if (keep == 0) return {};
    return visage::String (u.substr (0, (size_t) keep) + dots).toUtf8();
}

void label (visage::Canvas& c, const std::string& s, float size, bool semibold, visage::Color colour, float x, float y, float w, float h,
            visage::Font::Justification j) {
    auto text = fitText (s, size, semibold, w);
    if (text.empty()) return;
    c.setColor (colour);
    c.text (visage::String (text), font (size, semibold), j, x, y, w, h);
}

// MARK: - Icons

namespace Icon {

Kind of (TrackKind k) {
    switch (k) {
        case TrackKind::ambience: return wind;
        case TrackKind::foley: return shoeprints;
        case TrackKind::fx: return sparkles;
        case TrackKind::music: return musicNote;
        case TrackKind::dialogue: return waveform;
    }
    return sparkles;
}

void draw (visage::Canvas& c, Kind k, float x, float y, float s, visage::Color col) {
    c.setColor (col);
    const float t = std::max (1.1f, s * 0.11f);   // stroke
    auto px = [&] (float u) { return x + u * s; };
    auto py = [&] (float v) { return y + v * s; };
    switch (k) {
        case wind:
            c.segment (px (0.08f), py (0.32f), px (0.62f), py (0.32f), t, true);
            c.quadratic (px (0.62f), py (0.32f), px (0.86f), py (0.30f), px (0.80f), py (0.14f), t);
            c.segment (px (0.08f), py (0.52f), px (0.84f), py (0.52f), t, true);
            c.segment (px (0.08f), py (0.72f), px (0.52f), py (0.72f), t, true);
            c.quadratic (px (0.52f), py (0.72f), px (0.74f), py (0.74f), px (0.66f), py (0.90f), t);
            break;
        case shoeprints:
            c.roundedRectangle (px (0.14f), py (0.10f), s * 0.28f, s * 0.42f, s * 0.14f);
            c.roundedRectangle (px (0.16f), py (0.56f), s * 0.24f, s * 0.16f, s * 0.08f);
            c.roundedRectangle (px (0.58f), py (0.28f), s * 0.28f, s * 0.42f, s * 0.14f);
            c.roundedRectangle (px (0.60f), py (0.74f), s * 0.24f, s * 0.16f, s * 0.08f);
            break;
        case sparkles: {
            auto star = [&] (float cx, float cy, float r) {
                visage::Path p;
                p.moveTo (cx, cy - r);
                p.quadraticTo (cx + r * 0.12f, cy - r * 0.12f, cx + r, cy);
                p.quadraticTo (cx + r * 0.12f, cy + r * 0.12f, cx, cy + r);
                p.quadraticTo (cx - r * 0.12f, cy + r * 0.12f, cx - r, cy);
                p.quadraticTo (cx - r * 0.12f, cy - r * 0.12f, cx, cy - r);
                p.close();
                c.fill (p);
            };
            star (px (0.42f), py (0.56f), s * 0.38f);
            star (px (0.80f), py (0.20f), s * 0.18f);
            break;
        }
        case musicNote:
            c.circle (px (0.16f), py (0.62f), s * 0.30f);
            c.segment (px (0.44f), py (0.76f), px (0.44f), py (0.10f), t, true);
            c.quadratic (px (0.44f), py (0.10f), px (0.58f), py (0.30f), px (0.82f), py (0.34f), t);
            break;
        case waveform: {
            const float h[] = { 0.24f, 0.56f, 0.84f, 0.44f, 0.66f, 0.30f };
            for (int i = 0; i < 6; ++i) {
                float bx = px (0.10f + 0.16f * (float) i);
                c.segment (bx, py (0.5f - h[i] / 2), bx, py (0.5f + h[i] / 2), t, true);
            }
            break;
        }
        case move3d:
            c.segment (px (0.5f), py (0.5f), px (0.5f), py (0.08f), t, true);
            c.segment (px (0.5f), py (0.5f), px (0.12f), py (0.78f), t, true);
            c.segment (px (0.5f), py (0.5f), px (0.88f), py (0.78f), t, true);
            break;
        case speakerSlash:
            c.fill (px (0.10f), py (0.36f), s * 0.18f, s * 0.28f);
            c.triangle (px (0.26f), py (0.36f), px (0.56f), py (0.12f), px (0.26f), py (0.64f));
            c.triangle (px (0.26f), py (0.64f), px (0.56f), py (0.12f), px (0.56f), py (0.88f));
            c.segment (px (0.12f), py (0.10f), px (0.90f), py (0.90f), t, true);
            break;
        case repeat:
            c.segment (px (0.16f), py (0.40f), px (0.16f), py (0.28f), t, true);
            c.segment (px (0.16f), py (0.28f), px (0.80f), py (0.28f), t, true);
            c.triangle (px (0.72f), py (0.14f), px (0.92f), py (0.28f), px (0.72f), py (0.42f));
            c.segment (px (0.84f), py (0.60f), px (0.84f), py (0.72f), t, true);
            c.segment (px (0.84f), py (0.72f), px (0.20f), py (0.72f), t, true);
            c.triangle (px (0.28f), py (0.58f), px (0.08f), py (0.72f), px (0.28f), py (0.86f));
            break;
        case warning:
            c.roundedTriangle (px (0.5f), py (0.08f), px (0.96f), py (0.90f), px (0.04f), py (0.90f), s * 0.08f);
            c.setColor (black (0.85f));
            c.segment (px (0.5f), py (0.38f), px (0.5f), py (0.62f), t, true);
            c.circle (px (0.5f) - t * 0.7f, py (0.72f), t * 1.4f);
            break;
        case scissors:
            c.ring (px (0.06f), py (0.56f), s * 0.34f, t);
            c.ring (px (0.60f), py (0.56f), s * 0.34f, t);
            c.segment (px (0.33f), py (0.60f), px (0.78f), py (0.06f), t, true);
            c.segment (px (0.67f), py (0.60f), px (0.22f), py (0.06f), t, true);
            break;
        case grid:
            c.segment (px (0.36f), py (0.10f), px (0.30f), py (0.90f), t, true);
            c.segment (px (0.70f), py (0.10f), px (0.64f), py (0.90f), t, true);
            c.segment (px (0.10f), py (0.34f), px (0.90f), py (0.34f), t, true);
            c.segment (px (0.10f), py (0.66f), px (0.90f), py (0.66f), t, true);
            break;
        case chevron:   // pointing right
            c.segment (px (0.36f), py (0.18f), px (0.68f), py (0.5f), t * 1.2f, true);
            c.segment (px (0.68f), py (0.5f), px (0.36f), py (0.82f), t * 1.2f, true);
            break;
        case xmark:
            c.segment (px (0.2f), py (0.2f), px (0.8f), py (0.8f), t * 1.2f, true);
            c.segment (px (0.8f), py (0.2f), px (0.2f), py (0.8f), t * 1.2f, true);
            break;
        case plus:
            c.segment (px (0.5f), py (0.14f), px (0.5f), py (0.86f), t, true);
            c.segment (px (0.14f), py (0.5f), px (0.86f), py (0.5f), t, true);
            break;
        case sliders:
            c.segment (px (0.08f), py (0.28f), px (0.92f), py (0.28f), t, true);
            c.segment (px (0.08f), py (0.72f), px (0.92f), py (0.72f), t, true);
            c.circle (px (0.58f), py (0.14f), s * 0.28f);
            c.circle (px (0.16f), py (0.58f), s * 0.28f);
            break;
        case headphones:
            c.roundedArc (px (0.1f), py (0.12f), s * 0.8f, t, -(float) pi / 2, (float) pi * 0.85f);
            c.roundedRectangle (px (0.06f), py (0.52f), s * 0.2f, s * 0.36f, s * 0.08f);
            c.roundedRectangle (px (0.74f), py (0.52f), s * 0.2f, s * 0.36f, s * 0.08f);
            break;
    }
}

} // namespace Icon

// MARK: - Chip

void chip (visage::Canvas& c, float x, float y, const std::string& text, bool on, visage::Color tint) {
    c.setColor (on ? tint : vc (Theme::raised()));
    c.roundedRectangle (x, y, 22, 20, 5);
    c.setColor (on ? black (0.85f) : vc (Theme::secondary()));
    c.text (visage::String (text), font (10, true), visage::Font::kCenter, x, y, 22, 20);
}

// MARK: - Slide

double Slide::unit (double v) const {
    double cl = std::min (hi, std::max (lo, v));
    if (log) return (std::log (cl) - std::log (lo)) / (std::log (hi) - std::log (lo));
    return (cl - lo) / (hi - lo);
}

double Slide::value (double u) const {
    double cl = std::min (1.0, std::max (0.0, u));
    if (log) return std::exp (std::log (lo) + cl * (std::log (hi) - std::log (lo)));
    return lo + cl * (hi - lo);
}

void Slide::draw (visage::Canvas& c, float x, float y, float w, double v) const {
    const float u = (float) unit (v), kx = u * (w - knob), mid = y + 9;
    const auto look = Theme::controls();
    if (look == "classic") {
        c.setColor (white (0.1f));
        c.roundedRectangle (x, mid - 1.5f, w, 3, 1.5f);
        c.setColor (tint.withAlpha (tint.alpha() * 0.9f));
        c.roundedRectangle (x, mid - 1.5f, kx + knob / 2, 3, 1.5f);
    } else {
        // A groove cut into the panel, and the colour fading in along it instead of one flat bar.
        auto colour = look == "accent" ? vc (Theme::accent()) : tint;
        c.setColor (black (0.38f));
        c.roundedRectangle (x, mid - 2, w, 4, 2);
        c.setColor (white (0.07f));
        c.roundedRectangleBorder (x, mid - 2, w, 4, 2, 0.5f);
        if (kx + knob / 2 > 1) {
            c.setColor (visage::Brush::horizontal (colour.withAlpha (colour.alpha() * 0.12f), colour.withAlpha (colour.alpha() * (dragging ? 0.95f : 0.7f))));
            c.roundedRectangle (x, mid - 2, kx + knob / 2, 4, 2);
        }
    }
    const float k = dragging ? knob * 1.15f : knob;
    const float cx = x + kx + knob / 2;
    c.setColor (black (0.3f));
    c.circle (cx - k / 2 - 1, mid - k / 2, k + 2);   // the knob's shadow
    if (look == "classic") c.setColor (white (1));
    else c.setColor (visage::Brush::vertical (visage::Color (1.0f, 0.96f, 0.96f, 0.96f), visage::Color (1.0f, 0.66f, 0.66f, 0.66f)));
    c.circle (cx - k / 2, mid - k / 2 - 0.5f, k);
    if (look != "classic") {
        c.setColor (black (0.35f));
        c.ring (cx - k / 2, mid - k / 2 - 0.5f, k, 0.5f);
    }
    // The value, riding just under the knob while it is held, clear of the track's name.
    if (dragging && text) {
        auto s = text (v);
        float tw = textWidth (s, 10.5f, true) + 12, th = 18;
        float bx = cx - tw / 2, by = mid + 13;
        c.setColor (black (0.45f));
        c.roundedRectangle (bx, by + 2, tw, th, th / 2);
        c.setColor (visage::Color (1.0f, 0.16f, 0.16f, 0.16f));
        c.roundedRectangle (bx, by, tw, th, th / 2);
        c.setColor (white (0.14f));
        c.roundedRectangleBorder (bx, by, tw, th, th / 2, 0.5f);
        c.setColor (white (1));
        c.text (visage::String (s), font (10.5f, true), visage::Font::kCenter, bx, by, tw, th);
    }
}

double Slide::press (float x, float w, double v, float px) {
    dragging = true;
    // Grabbing the knob keeps the offset; clicking the track jumps to the pointer.
    float centre = x + (float) unit (v) * (w - knob) + knob / 2;
    grab = std::abs (px - centre) <= knob ? px - centre : 0;
    return drag (x, w, px);
}

double Slide::drag (float x, float w, float px) const {
    return value ((px - x - grab - knob / 2) / std::max (1.0f, w - knob));
}

std::string Slide::decibels (double v) { return v <= -47.95 ? "Off" : fmt ("%+.1f dB", v); }
std::string Slide::side (double v) {
    int n = (int) std::lround (std::abs (v) * 100);
    return n == 0 ? "Centre" : (v < 0 ? "L " : "R ") + std::to_string (n);
}

// MARK: - Menus

visage::Palette& timelinePalette() {
    static visage::Palette p = [] {
        visage::Palette q;
        using M = visage::PopupMenu;
        q.setValue (M::PopupOptionHeight, 24);
        q.setValue (M::PopupFontSize, 13);
        q.setValue (M::PopupMinWidth, 170);
        q.setValue (M::PopupTextPadding, 12);
        q.setValue (M::PopupVerticalPadding, 5);
        q.setValue (M::PopupRounding, 8);
        q.setValue (M::PopupSelectionPadding, 5);
        q.setValue (M::PopupSelectionRounding, 5);
        q.setValue (M::PopupSeparatorHeight, 9);
        q.setValue (M::PopupShadowWidth, 18);
        q.setColor (M::PopupMenuBackground, visage::Color (0xf01c1c20));
        q.setColor (M::PopupMenuBorder, visage::Color (0x24ffffff));
        q.setColor (M::PopupMenuText, visage::Color (0xffeeeeee));
        q.setColor (M::PopupMenuSelection, vc (Theme::accent().opacity (0.5)));
        return q;
    }();
    return p;
}

Menu::Menu() : actions (std::make_shared<std::vector<std::function<void()>>>()) {}

Menu& Menu::item (const std::string& name, std::function<void()> action, bool enabled, std::optional<bool> checked) {
    int id = (int) actions->size();
    actions->push_back (std::move (action));
    std::string text = ! checked ? name : (*checked ? std::string ("\xe2\x9c\x93 ") : std::string ("\xe2\x80\x82\xe2\x80\x82")) + name;
    menu.addOption (id, visage::String (text)).enable (enabled).select (checked.value_or (false));
    return *this;
}

Menu& Menu::sub (const std::string& name, Menu s, bool enabled) {
    // The submenu's items keep their own ids by moving them into this menu's list.
    int base = (int) actions->size();
    for (auto& a : *s.actions) actions->push_back (a);
    std::function<visage::PopupMenu (const visage::PopupMenu&)> renumber = [&] (const visage::PopupMenu& m) {
        visage::PopupMenu out (m.name(), m.id() >= 0 ? m.id() + base : -1, {}, m.isBreak());
        out.enable (m.enabled()).select (m.selected());
        for (auto& o : m.options()) out.addSubMenu (renumber (o));
        return out;
    };
    visage::PopupMenu copy (visage::String (name), -1);
    for (auto& o : s.menu.options()) copy.addSubMenu (renumber (o));
    copy.enable (enabled);
    menu.addSubMenu (copy);
    return *this;
}

Menu& Menu::separator() { menu.addBreak(); return *this; }

void Menu::show (visage::Frame* source, visage::Point at) {
    auto list = actions;
    menu.withFont (font (13));
    menu.onSelection() = [list] (int id) {
        if (id >= 0 && id < (int) list->size() && (*list)[(size_t) id]) {
            auto f = (*list)[(size_t) id];
            // After the menu has gone, so an action may open another menu or change what made this one.
            visage::runOnEventThread (f);
        }
    };
    menu.show (source, at);
}

// MARK: - Clock

void Clock::run (std::function<bool (double)> step) {
    fn = std::move (step);
    if (isRunning()) return;
    last = nowSeconds();
    startTimer (16);
}

void Clock::timerCallback() {
    double now = nowSeconds();
    double dt = std::min (0.05, std::max (0.001, now - last));
    last = now;
    if (! fn || ! fn (dt)) stopTimer();
}

} // namespace mt::tl
