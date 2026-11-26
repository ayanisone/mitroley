#include "Controls.h"

namespace mt::mixer {

// MARK: - Control

void Control::mouseDown (const visage::MouseEvent& e) {
    if (e.isRightButton()) { if (menu) menu (e); return; }
    pressed = true;
    redraw();
}

void Control::mouseUp (const visage::MouseEvent& e) {
    if (! pressed) return;
    pressed = false;
    redraw();
    if (localBounds().contains (e.position) && click) click (e);
}

void Key::draw (visage::Canvas& c) {
    keyFace (c, 0, 0, width(), height(), label ? label() : std::string(), symbol, on(), tint(), pressed);
}

void Chip::draw (visage::Canvas& c) {
    bool lit = on();
    float o = pressed ? 0.75f : 1.0f, inset = pressed ? 0.04f : 0;
    float x = width() * inset, y = height() * inset, w = width() * (1 - 2 * inset), h = height() * (1 - 2 * inset);
    c.setColor (vc (lit ? tint().opacity (o) : white (0.07 * o)));
    c.roundedRectangle (x, y, w, h, 6);
    c.setColor (vc (lit ? black (0.85) : Theme::secondary()));
    drawText (c, label, face (10, true), visage::Font::kCenter, x, y, w, h);
}

void Plate::draw (visage::Canvas& c) {
    std::string s = text ? text() : std::string();
    float o = (pressed ? 0.75f : 1.0f) * dim;
    if (look == Look::caption) {
        c.setColor (vc (Theme::tertiary().opacity (o)));
        drawText (c, s, face (9), visage::Font::kCenter, 0, 0, width(), height());
        return;
    }
    if (look == Look::console) {
        c.setColor (vc (black (0.32 * o)));
        c.roundedRectangle (0, 0, width(), height(), 3);
        if (hover) { c.setColor (vc (white (0.05))); c.roundedRectangle (0, 0, width(), height(), 3); }
        auto f = face (9);
        c.setColor (vc (Theme::secondary().opacity (o)));
        drawText (c, elide (s, f, width() - 6), f, visage::Font::kCenter, 3, 0, width() - 6, height());
        return;
    }
    // Cards: one line on a quiet plate, lit when on.
    bool lit = on();
    c.setColor (vc (lit ? tint().opacity (o) : white (0.07 * o)));
    c.roundedRectangle (0, 0, width(), height(), 6);
    Colour ink = lit ? black (0.85) : Theme::secondary().opacity (o);
    auto f = face (10.5f, true);
    float iconW = symbol ? 11.0f : 0.0f;
    float room = width() - 10 - iconW - (symbol ? 3.0f : 0.0f);
    std::string shown = elide (s, f, room);
    float tw = textWidth (shown, f), total = iconW + (symbol ? 3.0f : 0.0f) + tw;
    float x = (width() - total) / 2;
    if (symbol) icon (c, *symbol, x + iconW / 2, height() / 2, 8.5f, ink);
    c.setColor (vc (ink));
    drawText (c, shown, f, visage::Font::kLeft, x + iconW + (symbol ? 3.0f : 0.0f), 0, tw + 2, height());
}

void RoomButton::draw (visage::Canvas& c) {
    bool sp = spatial && spatial();
    Colour ink = sp ? Theme::accent() : Theme::tertiary();
    if (pressed) ink = ink.opacity (0.75);
    auto f = face (size);
    std::string s = side (pan ? pan() : 0);
    float iconW = size - 1, tw = textWidth (s, f), total = iconW + 2 + tw;
    float x = (width() - total) / 2;
    icon (c, sp ? Icon::cubeFill : Icon::cube, x + iconW / 2, height() / 2, iconW, ink);
    c.setColor (vc (ink));
    drawText (c, s, f, visage::Font::kLeft, x + iconW + 2, 0, tw + 2, height());
}

// MARK: - Knob

void Knob::draw (visage::Canvas& c) {
    double v = g.value ? g.value() : 0;
    double u = (clamp (v, range.lo, range.hi) - range.lo) / range.length();
    float s = std::min (width(), height()) * (dragging ? 1.0f : 0.95f);
    float cx = width() / 2, cy = height() / 2, r = s / 2 - 1.5f;
    // 270 degrees of travel, from seven-thirty round the top to four-thirty.
    float angle = 135 + 270 * (float) u;
    c.setColor (vc (white (0.12)));
    strokePath (c, arcPath (cx, cy, r, 135, 405), 2);
    float from = bipolar ? 270.0f : 135.0f;
    if (std::abs (angle - from) > 0.5f) {
        c.setColor (vc (tint().opacity (dragging ? 1 : 0.8)));
        strokePath (c, arcPath (cx, cy, r, std::min (from, angle), std::max (from, angle)), 2);
    }
    float br = r - 3.5f;
    c.setColor (vertical (grey (0.34), grey (0.1)));
    dot (c, cx, cy, br);
    c.setColor (vc (black (0.6)));
    c.ring (cx - br, cy - br, br * 2, 0.5f);
    float a = angle * (float) pi / 180;
    c.setColor (vc (white (0.92)));
    c.segment (cx + std::cos (a) * (r - 9), cy + std::sin (a) * (r - 9), cx + std::cos (a) * (r - 4.5f), cy + std::sin (a) * (r - 4.5f), 1.6f, true);
}

void Knob::mouseDown (const visage::MouseEvent& e) {
    if (e.isRightButton()) { if (menu) menu (e); return; }
    if (e.repeatClickCount() == 2) { if (g.reset) g.reset(); return; }
    dragging = true;
    lastY = e.position.y;
    held = g.value ? g.value() : 0;
    if (auto* h = host (this); h && label) h->showBubble (this, label (held), { width() / 2, height() + 4 });
    redraw();
}

void Knob::mouseDrag (const visage::MouseEvent& e) {
    if (! dragging) return;
    double fine = e.isShiftDown() ? 0.25 : 1;
    held = clamp (held - (double) (e.position.y - lastY) / 140 * range.length() * fine, range.lo, range.hi);
    lastY = e.position.y;
    if (g.change) g.change (held);
    if (auto* h = host (this); h && label) h->showBubble (this, label (g.value ? g.value() : held), { width() / 2, height() + 4 });
    redraw();
}

void Knob::mouseUp (const visage::MouseEvent&) {
    if (! dragging) return;
    dragging = false;
    if (auto* h = host (this)) h->showBubble (this, {}, {});
    if (g.end) g.end();
    redraw();
}

// MARK: - Fader

void Fader::draw (visage::Canvas& c) {
    double v = g.value ? g.value() : 0;
    float h = height(), cp = cap(), travel = std::max (1.0f, h - cp);
    float y = (1 - (float) faderUnit (v)) * travel;
    float cx = width() / 2;
    Colour t = tint();
    double since = nowSeconds() - tickAt;
    float tick = since < 0.28 ? (float) (1 - since / 0.28) : 0.0f;
    if (look == Look::console) {
        // The slot the cap rides in.
        float pad = cp / 2 - 3;
        c.setColor (vc (black (0.6)));
        c.roundedRectangle (cx - 2, pad, 4, h - 2 * pad, 2);
        c.setColor (vc (white (0.08)));
        c.roundedRectangleBorder (cx - 2, pad, 4, h - 2 * pad, 2, 0.5f);
        // A thread of the track's colour from the cap down: how far up the fader is, at a glance.
        float th = std::max (0.0f, h - y - cp);
        if (th > 0) {
            c.setColor (vertical (t.opacity (0.7), t.opacity (0.08)));
            c.roundedRectangle (cx - 1, y + cp - 3, 2, th, 1);
        }
        float capW = 20;
        c.setColor (vc (black (0.55)));
        c.roundedRectangleShadow (cx - capW / 2, y + (dragging ? 3.0f : 1.5f), capW, cp, 3, dragging ? 8.0f : 5.0f);
        c.setColor (visage::Brush::vertical (stops ({ { 0, grey (0.95) }, { 0.44f, grey (0.72) }, { 0.5f, grey (0.5) }, { 0.56f, grey (0.8) }, { 1, grey (0.58) } })));
        c.roundedRectangle (cx - capW / 2, y, capW, cp, 3);
        c.setColor (vc (black (0.75).mix (Theme::accent(), tick)));
        c.fill (cx - capW / 2, y + cp / 2 - 0.75f, capW, 1.5f);
        c.setColor (vc (black (0.55)));
        c.roundedRectangleBorder (cx - capW / 2, y, capW, cp, 3, 0.5f);
    } else {
        c.setColor (vc (white (0.1)));
        c.roundedRectangle (cx - 2, 0, 4, h, 2);
        float zero = (1 - (float) faderUnit (0)) * travel + cp / 2;
        c.setColor (vc (white (0.35).mix (Theme::accent(), tick)));
        c.fill (cx - 7, zero, 14, 1);
        float fh = std::max (0.0f, h - y - cp / 2);
        if (fh > 0) {
            if (Theme::controls() == "classic") c.setColor (vc (t.opacity (0.85)));
            else c.setColor (vertical (t.opacity (0.95), t.opacity (0.3)));
            c.roundedRectangle (cx - 2, y + cp / 2, 4, fh, 2);
        }
        float s = dragging ? 1.06f : 1.0f, w = 26 * s, ch = cp * s;
        float top = y + (cp - ch) / 2;
        c.setColor (vc (black (0.45)));
        c.roundedRectangleShadow (cx - w / 2, top + 1, w, ch, 4, 4);
        c.setColor (vc (grey (0.93)));
        c.roundedRectangle (cx - w / 2, top, w, ch, 4);
        c.setColor (vc (black (0.55).mix (Theme::accent(), tick)));
        c.fill (cx - 9, top + ch / 2 - 0.75f, 18, 1.5f);
    }
    if (tick > 0) redraw();
}

void Fader::mouseDown (const visage::MouseEvent& e) {
    if (e.isRightButton()) { if (menu) menu (e); return; }
    if (e.repeatClickCount() == 2) { if (g.reset) g.reset(); return; }
    float cp = cap(), travel = std::max (1.0f, height() - cp);
    float y = (1 - (float) faderUnit (g.value ? g.value() : 0)) * travel;
    float centre = y + cp / 2;
    grab = std::abs (e.position.y - centre) <= cp ? e.position.y - centre : 0;
    dragging = true;
    inDetent = std::abs (g.value ? g.value() : 0) < 1e-9;
    mouseDrag (e);
}

void Fader::mouseDrag (const visage::MouseEvent& e) {
    if (! dragging) return;
    float cp = cap(), travel = std::max (1.0f, height() - cp);
    float capTop = e.position.y - grab - cp / 2;
    double target = faderDb (1 - (double) (capTop / travel));
    double value = g.value ? g.value() : 0;
    // Shift: a quarter of the movement, for fine trims (console only, as on the Mac).
    bool fine = look == Look::console && e.isShiftDown();
    double v = fine ? value + (target - value) * 0.25 : target;
    v = std::round (v * 10) / 10;
    // The detent: the cap holds at 0 dB while the hand is within a few points of it, and a short tick shows it caught.
    // Shift passes through it, for the small trims either side.
    float zeroTop = (1 - (float) faderUnit (0)) * travel;
    bool held = fine ? std::abs (v) < 0.05 : (std::abs (capTop - zeroTop) <= 3.0f || std::abs (v) < detent);
    if (held) {
        v = 0;
        if (! inDetent) { inDetent = true; tickAt = nowSeconds(); }
    } else inDetent = false;
    if (g.change) g.change (v);
    redraw();
}

void Fader::mouseUp (const visage::MouseEvent&) {
    if (! dragging) return;
    dragging = false;
    if (g.end) g.end();
    redraw();
}

void Scale::draw (visage::Canvas& c) {
    float travel = std::max (1.0f, height() - cap), w = width();
    auto f = face (7);
    for (auto [db, strong] : std::initializer_list<std::pair<double, bool>> { { 12, true }, { 6, false }, { 0, true }, { -6, false }, { -12, true }, { -24, true }, { -36, false }, { -48, true } }) {
        float y = (1 - (float) faderUnit (db)) * travel + cap / 2;
        c.setColor (vc (white (db == 0 ? 0.6 : 0.22)));
        float tw = strong ? 5.0f : 3.0f;
        c.fill (w - tw, y - 0.5f, tw, 1);
        if (strong) {
            c.setColor (vc (white (db == 0 ? 0.7 : 0.34)));
            drawText (c, db == 0 ? "0" : fmt ("%.0f", std::abs (db)), f, visage::Font::kRight, 0, y - 5, w - 7, 10);
        }
    }
}

// MARK: - Meters

void Meter::draw (visage::Canvas& c) {
    auto& m = meters (store);
    bool running = m.running();
    float lv = running && level ? level() : 0.0f;
    float h = height(), w = width();
    if (look == Look::bar) {
        double db = linearToDb (lv);
        float u = (float) clamp ((db + 54) / 54, 0.0, 1.0);
        c.setColor (vc (white (0.1)));
        c.roundedRectangle (0, 0, w, h, w / 2);
        if (u > 0) {
            c.setColor (vc (db > -1 ? Theme::danger() : (db > -9 ? Theme::accent() : cardGreen())));
            c.roundedRectangle (0, h - h * u, w, h * u, w / 2);
        }
    } else {
        float travel = std::max (1.0f, h - cap), base = cap / 2;
        auto yOf = [&] (double db) { return (1 - (float) faderUnit (db)) * travel + base; };
        // A line that holds the last peak for a moment.
        double now = nowSeconds();
        if (lv >= hold) { hold = lv; held = now; }
        else if (now - held > 1.2) hold = lv < 0.0006f ? 0 : std::max (lv, hold * 0.88f);
        double level = linearToDb (std::max (lv, 0.000001f));
        for (float py = yOf (-48); py > yOf (12); py -= 3) {
            // What level this segment stands for, read back off the scale.
            double db = faderDb (1 - (double) ((py - base) / travel));
            Colour col = db > -1 ? Theme::danger() : (db > -12 ? amber() : green());
            c.setColor (vc (db <= level && lv > 0.0006f ? col.opacity (0.95) : white (0.07)));
            c.fill (0, py - 2, w, 2);
        }
        if (hold > 0.0006f) {
            double hdb = linearToDb (hold);
            c.setColor (vc (hdb > -1 ? Theme::danger() : white (0.8)));
            c.fill (0, yOf (clamp (hdb, -48.0, 12.0)) - 1, w, 1.5f);
        }
    }
    // Only while something plays (or the made-up source is on) does the meter ask for the next frame.
    if (running) redraw();
    else { hold = 0; }
}

void Readout::draw (visage::Canvas& c) {
    float x = 5, w = width() - 10;
    c.setColor (vc (black (0.4)));
    c.roundedRectangle (x, 0, w, height(), 3);
    auto f = face (9.5f);
    c.setColor (vc (white (0.88)));
    drawText (c, elide (text ? text() : std::string(), f, w - 2), f, visage::Font::kCenter, x, 0, w, height());
}

// MARK: - Slide

double Slide::unit (double v) const {
    double c = clamp (v, range.lo, range.hi);
    if (log) return (std::log (c) - std::log (range.lo)) / (std::log (range.hi) - std::log (range.lo));
    return (c - range.lo) / range.length();
}

double Slide::valueAt (double u) const {
    double c = clamp (u, 0.0, 1.0);
    if (log) return std::exp (std::log (range.lo) + c * (std::log (range.hi) - std::log (range.lo)));
    return range.lo + c * range.length();
}

void Slide::draw (visage::Canvas& c) {
    double v = g.value ? g.value() : 0;
    float w = width(), cy = height() / 2;
    float x = (float) unit (v) * (w - knob);
    std::string look = Theme::controls();
    if (look == "classic") {
        c.setColor (vc (white (0.1)));
        c.roundedRectangle (0, cy - 1.5f, w, 3, 1.5f);
        c.setColor (vc (tint().opacity (0.9)));
        c.roundedRectangle (0, cy - 1.5f, x + knob / 2, 3, 1.5f);
    } else {
        // A groove cut into the panel, and the colour fading in along it instead of one flat bar.
        Colour colour = look == "accent" ? Theme::accent() : tint();
        c.setColor (vc (black (0.38)));
        c.roundedRectangle (0, cy - 2, w, 4, 2);
        c.setColor (vc (white (0.07)));
        c.roundedRectangleBorder (0, cy - 2, w, 4, 2, 0.5f);
        if (x + knob / 2 > 1) {
            c.setColor (linear (colour.opacity (0.12), colour.opacity (dragging ? 0.95 : 0.7), { 0, cy }, { x + knob / 2, cy }));
            c.roundedRectangle (0, cy - 2, x + knob / 2, 4, 2);
        }
    }
    float s = dragging ? knob * 1.15f : knob, kx = x + knob / 2 - s / 2, ky = cy - s / 2;
    c.setColor (vc (black (0.45)));
    c.roundedRectangleShadow (kx, ky + 1, s, s, s / 2, 4);
    if (look == "classic") c.setColor (vc (white (1)));
    else c.setColor (vertical (grey (0.96), grey (0.66)));
    dot (c, kx + s / 2, ky + s / 2, s / 2);
    if (look != "classic") { c.setColor (vc (black (0.35))); c.ring (kx, ky, s, 0.5f); }
}

void Slide::mouseDown (const visage::MouseEvent& e) {
    if (e.isRightButton()) { if (menu) menu (e); return; }
    if (e.repeatClickCount() == 2) { if (g.reset) g.reset(); return; }
    dragging = true;
    // Grabbing the knob keeps the offset; clicking the track jumps to the pointer.
    float x = (float) unit (g.value ? g.value() : 0) * (width() - knob), centre = x + knob / 2;
    grab = std::abs (e.position.x - centre) <= knob ? e.position.x - centre : 0;
    mouseDrag (e);
}

void Slide::mouseDrag (const visage::MouseEvent& e) {
    if (! dragging) return;
    double v = valueAt ((double) ((e.position.x - grab - knob / 2) / std::max (1.0f, width() - knob)));
    if (g.change) g.change (v);
    if (auto* h = host (this); h && label) h->showBubble (this, label (g.value ? g.value() : v), { (float) unit (g.value ? g.value() : v) * (width() - knob) + knob / 2, height() / 2 + 10 });
    redraw();
}

void Slide::mouseUp (const visage::MouseEvent&) {
    if (! dragging) return;
    dragging = false;
    if (auto* h = host (this)) h->showBubble (this, {}, {});
    if (g.end) g.end();
    redraw();
}

// MARK: - Pill and Switch

void Pill::draw (visage::Canvas& c) {
    float o = enabled() ? 1.0f : 0.4f;
    float inset = pressed ? 0.02f : 0;
    float x = width() * inset, y = height() * inset, w = width() - 2 * x, h = height() - 2 * y;
    c.setColor (vc (Theme::raised().mix (black (1), pressed ? 0.08 : 0).opacity (o)));
    c.roundedRectangle (x, y, w, h, h / 2);
    if (hover && enabled()) { c.setColor (vc (white (0.05))); c.roundedRectangle (x, y, w, h, h / 2); }
    auto f = face (12, true);
    float tw = textWidth (label, f), iw = symbol ? 14.0f : 0.0f, tx = x + (w - tw - iw) / 2;
    if (symbol) icon (c, *symbol, tx + 5, y + h / 2, 9, white (o));
    c.setColor (vc (white (o)));
    drawText (c, label, f, visage::Font::kLeft, tx + iw, y, tw + 2, h);
}

float Pill::preferred() const { return textWidth (label, face (12, true)) + 24 + (symbol ? 14.0f : 0.0f); }

void Switch::draw (visage::Canvas& c) {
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

// MARK: - Menu

Menu& Menu::item (const std::string& name, std::function<void()> action, bool enabled, bool ticked) {
    entries.push_back ({ name, std::move (action), enabled, ticked });
    return *this;
}

Menu& Menu::heading (const std::string& name) { entries.push_back ({ name, nullptr, false }); return *this; }
Menu& Menu::separator() { Entry e; e.separator = true; entries.push_back (e); return *this; }
Menu& Menu::sub (const std::string& name, Menu m) { Entry e; e.name = name; e.sub = std::move (m.entries); entries.push_back (std::move (e)); return *this; }

visage::PopupMenu Menu::build (const std::vector<Entry>& list, std::map<int, std::function<void()>>& actions, int& next) {
    visage::PopupMenu menu;
    bool anyTick = std::any_of (list.begin(), list.end(), [] (const Entry& e) { return e.ticked; });
    for (auto& e : list) {
        if (e.separator) { menu.addBreak(); continue; }
        if (! e.sub.empty()) {
            auto sub = build (e.sub, actions, next);
            visage::PopupMenu named (e.name, -1, std::vector<visage::PopupMenu> (sub.options()));
            menu.addSubMenu (named);
            continue;
        }
        // A tick for the chosen one, as a menu of choices shows it.
        std::string name = anyTick ? (e.ticked ? "\xe2\x9c\x93  " : "      ") + e.name : e.name;
        int id = next++;
        if (e.action) actions[id] = e.action;
        menu.addOption (id, name).enable (e.enabled && e.action != nullptr);
    }
    return menu;
}

void Menu::show (visage::Frame* source, visage::Point at) {
    auto actions = std::make_shared<std::map<int, std::function<void()>>>();
    int next = 1;
    auto menu = build (entries, *actions, next);
    menu.withFont (face (12.5f));
    menu.onSelection() = [actions] (int id) {
        auto it = actions->find (id);
        if (it == actions->end()) return;
        auto action = it->second;   // the menu may go away while this runs
        visage::runOnEventThread (action);
    };
    menu.show (source, at);
}

} // namespace mt::mixer
