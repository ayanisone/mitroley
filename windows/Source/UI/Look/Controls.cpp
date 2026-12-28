#include "Controls.h"
#include "UI/Platform.h"
#include <cstring>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
static void MessageBeep (unsigned) {}
#endif

namespace mt {

// MARK: - Value bubble

static ValueBubble* bubbleInstance = nullptr;

ValueBubble::ValueBubble() {
    bubbleInstance = this;
    setIgnoresMouseEvents (true, false);
    setOnTop (true);
    setVisible (false);
}

ValueBubble::~ValueBubble() { if (bubbleInstance == this) bubbleInstance = nullptr; }
ValueBubble* ValueBubble::shared() { return bubbleInstance; }

void ValueBubble::show (visage::Frame& owner, const std::string& text, float cx, float bottom) {
    auto* b = bubbleInstance;
    if (! b || ! b->parent()) return;
    b->owner = &owner;
    b->text = text;
    const float w = std::ceil (textWidth (text, 10.5f, true)) + 14, h = 20;
    auto at = owner.positionInWindow() - b->parent()->positionInWindow();
    // Rides just under the control, clear of what it belongs to.
    b->setBounds (std::round (at.x + cx - w / 2), std::round (at.y + bottom + 4), w, h);
    b->setVisible (true);
    b->redraw();
}

void ValueBubble::hide (visage::Frame& owner) {
    auto* b = bubbleInstance;
    if (! b || b->owner != &owner) return;
    b->owner = nullptr;
    b->setVisible (false);
}

void ValueBubble::draw (visage::Canvas& c) {
    const float w = width(), h = height();
    c.setColor (black (0.45f));
    c.roundedRectangleShadow (1, 3, w - 2, h - 2, (h - 2) / 2, 6);
    c.setColor (grey (0.16f));
    c.roundedRectangle (1, 0, w - 2, h - 2, (h - 2) / 2);
    c.setColor (white (0.14f));
    c.roundedRectangleBorder (1, 0, w - 2, h - 2, (h - 2) / 2, 1);
    drawText (c, text, 10.5f, true, white (1), 0, 0, w, h - 2, visage::Font::kCenter);
}

// MARK: - Pressable

Pressable::Pressable() : clock ([this] (double dt) { bool m = press.step (dt); redraw(); return m; }) {}

void Pressable::mouseDown (const visage::MouseEvent& e) {
    if (! enabled) return;
    if (e.shouldTriggerPopup()) { if (onMenu) onMenu (e); return; }
    held = true;
    press.target = 1;
    clock.kick();
}

void Pressable::mouseUp (const visage::MouseEvent& e) {
    if (! held) return;
    held = false;
    press.target = 0;
    clock.kick();
    if (enabled && localBounds().contains (e.position) && onClick) onClick();
}

// MARK: - Pill button

PillButton::PillButton (std::string t, bool p) : text (std::move (t)), prominent (p) {}

float PillButton::idealWidth() const { return std::ceil (textWidth (text, 12, true)) + 24 + (icon ? 18.0f : 0.0f); }

void PillButton::draw (visage::Canvas& c) {
    const float k = scale(), w = width() * k, h = std::min (height(), PillButton::kHeight) * k;
    const float x = (width() - w) / 2, y = (height() - h) / 2;
    const float a = fade();
    auto fill = prominent ? vc (Theme::accent()) : vc (Theme::raised().mix (Colour::hex (0xffffff), hover ? 0.03 : 0.0));
    c.setColor (fill.withAlpha (fill.alpha() * a));
    c.roundedRectangle (x, y, w, h, h / 2);
    if (held) { c.setColor (black (0.08f)); c.roundedRectangle (x, y, w, h, h / 2); }   // brightness -0.08 while held
    auto ink = prominent ? black (0.85f * a) : white (a);
    float tx = x, tw = w;
    if (icon) {
        Icons::draw (c, *icon, x + 11, y + (h - 12) / 2, 12, 12, ink, 1.3f);
        tx += 16; tw -= 16;
    }
    c.setColor (ink);
    c.text (text, uiFont (12 * k, true), visage::Font::kCenter, tx, y, tw, h);
}

// MARK: - Icon button

void IconButton::draw (visage::Canvas& c) {
    const float k = scale(), a = fade();
    const float w = width(), h = height();
    if (disc) {
        const float d = std::min (w, h) * k;
        c.setColor (disc->withAlpha (disc->alpha() * a * (hover ? 1.25f : 1.0f)));
        c.circle ((w - d) / 2, (h - d) / 2, d);
    } else if (hoverPlate && hover) {
        c.setColor (white (0.08f));
        c.roundedRectangle (0, 0, w, h, 6);
    }
    const float s = size * 1.25f * k;
    Icons::draw (c, icon, (w - s) / 2, (h - s) / 2, s, s, colour.withAlpha (colour.alpha() * a), weight);
}

// MARK: - Chip toggle

void ChipToggle::draw (visage::Canvas& c) {
    const float k = scale(), a = fade();
    const float w = 22 * k, h = 20 * k, x = (width() - w) / 2, y = (height() - h) / 2;
    auto bg = lit ? vc (tint.value_or (Theme::accent())) : vc (Theme::raised());
    c.setColor (bg.withAlpha (bg.alpha() * a));
    c.roundedRectangle (x, y, w, h, 5 * k);
    auto ink = lit ? black (0.85f * a) : vc (Theme::secondary().opacity (a));
    c.setColor (ink);
    c.text (text, uiFont (10 * k, true), visage::Font::kCenter, x, y, w, h);
}

// MARK: - Segmented pill

SegmentedPill::SegmentedPill (std::vector<std::string> l, float seg, float h, float size)
    : labels (std::move (l)), segment (seg), pillHeight (h), textSize (size),
      clock ([this] (double dt) {
          bool m = false;
          if (! drag) m |= x.step (dt);
          m |= press.step (dt);
          for (auto& s : lit) m |= s.step (dt);
          redraw();
          return m;
      }) {
    x.response = 0.3; x.damping = 0.8;
    press.response = 0.22; press.damping = 0.85;
    lit.resize (labels.size());
    for (auto& s : lit) { s.response = 0.12; s.damping = 1; }
    x.snap (centre (0));
    if (! lit.empty()) lit[0].snap (1);
}

int SegmentedPill::indexAt (float px) const {
    return std::clamp ((int) std::floor (px / segment), 0, std::max (0, (int) labels.size() - 1));
}

void SegmentedPill::setSelected (int i, bool animate) {
    i = std::clamp (i, 0, std::max (0, (int) labels.size() - 1));
    if (i == chosen && x.target == centre (i)) return;
    chosen = i;
    x.target = centre (i);
    for (size_t k = 0; k < lit.size(); ++k) lit[k].target = (int) k == i ? 1 : 0;
    if (! animate || Look::reduceMotion()) { x.snap (x.target); for (auto& s : lit) s.snap (s.target); redraw(); }
    else clock.kick();
}

void SegmentedPill::draw (visage::Canvas& c) {
    const float w = idealWidth(), h = idealHeight();
    const float ox = std::round ((width() - w) / 2), oy = std::round ((height() - h) / 2);
    const float a = enabled ? 1.0f : 0.35f;
    c.setColor (white (0.07f * a));
    c.roundedRectangle (ox, oy, w, h, h / 2);
    const float last = centre ((int) labels.size() - 1);
    const float cx = drag ? std::clamp (*drag, segment / 2, last) : (float) x.value;
    const float p = (float) press.value, k = 1 - 0.04f * p;
    c.setColor (white ((0.18f + 0.06f * p) * a));
    c.roundedRectangle (ox + 3 + cx - segment * k / 2, oy + 3 + pillHeight * (1 - k) / 2, segment * k, pillHeight * k, pillHeight * k / 2);
    const int under = drag ? indexAt (cx) : chosen;
    for (size_t i = 0; i < labels.size(); ++i) {
        float l = drag ? ((int) i == under ? 1.0f : 0.0f) : std::clamp ((float) lit[i].value, 0.0f, 1.0f);
        auto ink = vc (Theme::secondary().mix (Colour::hex (0xffffff), l).opacity (a));
        c.setColor (ink);
        c.text (labels[i], uiFont (textSize, true), visage::Font::kCenter, ox + 3 + (float) i * segment, oy + 3, segment, pillHeight);
    }
}

void SegmentedPill::mouseDown (const visage::MouseEvent& e) {
    if (! enabled) return;
    dragging = true;
    downX = e.position.x;
    press.target = 1;
    clock.kick();
}

void SegmentedPill::mouseDrag (const visage::MouseEvent& e) {
    if (! dragging) return;
    const float ox = (width() - idealWidth()) / 2 + 3;
    // A plain click does not move it under the pointer; a drag does.
    if (drag || std::abs (e.position.x - downX) > 3) { drag = e.position.x - ox; redraw(); }
}

void SegmentedPill::mouseUp (const visage::MouseEvent& e) {
    if (! dragging) return;
    dragging = false;
    const float ox = (width() - idealWidth()) / 2 + 3;
    const float last = centre ((int) labels.size() - 1);
    const float at = drag ? *drag : e.position.x - ox;
    const int i = indexAt (std::clamp (at, segment / 2, last));
    if (drag) { x.value = std::clamp (*drag, segment / 2, last); x.velocity = 0; }
    drag.reset();
    press.target = 0;
    const bool changed = i != chosen;
    setSelected (i);
    clock.kick();
    if (changed && onSelect) {
        if (settleFirst) {
            // Let the highlight land, then make the change.
            auto f = onSelect;
            visage::runOnEventThread ([f, i] { f (i); });
        } else onSelect (i);
    }
}

// MARK: - Slide

Slide::Slide (double lo, double hi, bool log) : range { lo, hi }, logScale (log),
    clock ([this] (double dt) { bool m = swell.step (dt); redraw(); return m; }) {
    swell.response = 0.2;
}

std::string Slide::decibels (double v) { return v <= -47.95 ? "Off" : fmt ("%+.1f dB", v); }
std::string Slide::side (double v) {
    int n = (int) std::lround (std::abs (v) * 100);
    return n == 0 ? "Centre" : (v < 0 ? "L " : "R ") + std::to_string (n);
}

double Slide::unit (double v) const {
    double c = std::clamp (v, range.lo, range.hi);
    if (logScale) return (std::log (c) - std::log (range.lo)) / (std::log (range.hi) - std::log (range.lo));
    return (c - range.lo) / std::max (1e-12, range.hi - range.lo);
}

double Slide::valueAt (double u) const {
    double c = std::clamp (u, 0.0, 1.0);
    if (logScale) return std::exp (std::log (range.lo) + c * (std::log (range.hi) - std::log (range.lo)));
    return range.lo + c * (range.hi - range.lo);
}

void Slide::draw (visage::Canvas& c) {
    const float w = width(), cy = height() / 2;
    const float u = (float) unit (value), x = u * (w - knob);
    const auto look = Theme::controls();
    const float a = enabled ? 1.0f : 0.4f;
    if (look == "classic") {
        c.setColor (white (0.1f * a));
        c.roundedRectangle (0, cy - 1.5f, w, 3, 1.5f);
        c.setColor (vc (tint.opacity (0.9 * a)));
        c.roundedRectangle (0, cy - 1.5f, x + knob / 2, 3, 1.5f);
    } else {
        // A groove cut into the panel, and the colour fading in along it instead of one flat bar.
        auto colour = look == "accent" ? Theme::accent() : tint;
        c.setColor (black (0.38f * a));
        c.roundedRectangle (0, cy - 2, w, 4, 2);
        c.setColor (white (0.07f * a));
        c.roundedRectangleBorder (0, cy - 2, w, 4, 2, 0.5f);
        if (x + knob / 2 > 1) {
            c.setColor (visage::Brush::horizontal (vc (colour.opacity (0.12 * a)), vc (colour.opacity ((dragging ? 0.95 : 0.7) * a))));
            c.roundedRectangle (0, cy - 2, x + knob / 2, 4, 2);
        }
    }
    const float s = knob * (1 + 0.15f * (float) swell.value);
    const float kx = x + knob / 2 - s / 2, ky = cy - s / 2;
    c.setColor (black (0.45f * a));
    c.circle (kx - 0.5f, ky + 0.5f, s + 1);
    if (look == "classic") c.setColor (white (a));
    else c.setColor (visage::Brush::vertical (grey (0.96f, a), grey (0.66f, a)));
    c.circle (kx, ky, s);
    if (look != "classic") { c.setColor (black (0.35f * a)); c.ring (kx, ky, s, 0.5f); }
}

void Slide::showBubble() {
    if (! label) return;
    const float x = (float) unit (value) * (width() - knob) + knob / 2;
    ValueBubble::show (*this, label (value), x, height() / 2 + knob / 2 + 6);
}

void Slide::mouseDown (const visage::MouseEvent& e) {
    if (! enabled) return;
    if (e.shouldTriggerPopup()) {
        visage::PopupMenu m;
        m.addOption (1, "Type a Value\xe2\x80\xa6");
        if (reset) m.addOption (2, "Reset");
        m.onSelection() = [this] (int id) {
            if (id == 1) { visage::runOnEventThread ([this] { typeValue(); }); return; }
            if (onBegin) onBegin(); if (onChange) onChange (*reset); if (onEnd) onEnd();
        };
        m.show (this);
        return;
    }
    if (e.repeatClickCount() == 2 && reset) {
        if (onBegin) onBegin();
        if (onChange) onChange (*reset);
        if (onEnd) onEnd();
        return;
    }
    dragging = true;
    swell.target = 1;
    clock.kick();
    if (onBegin) onBegin();
    // Grabbing the knob keeps the offset; clicking the track jumps to the pointer.
    const float centre = (float) unit (value) * (width() - knob) + knob / 2;
    grab = std::abs (e.position.x - centre) <= knob ? e.position.x - centre : 0;
    mouseDrag (e);
}

void Slide::mouseDrag (const visage::MouseEvent& e) {
    if (! dragging) return;
    double v = valueAt ((e.position.x - grab - knob / 2) / std::max (1.0f, width() - knob));
    value = v;
    if (onChange) onChange (v);
    showBubble();
    redraw();
}

void Slide::mouseUp (const visage::MouseEvent&) {
    if (! dragging) return;
    dragging = false;
    swell.target = 0;
    clock.kick();
    ValueBubble::hide (*this);
    if (onEnd) onEnd();
}

// Right-click > Type a Value (DesignSystem.swift typeValue): sliders that run from 0 to 1 or -1 to 1 are typed as
// percent, since that is how they read; "L 30" and "R 30" work for a pan.
void Slide::typeValue() {
    const bool percent = range.lo >= -1 && range.hi <= 1;
    const double k = percent ? 100.0 : 1.0;
    auto tidy = [] (double v) { return v == std::round (v) ? fmt ("%.0f", v) : fmt ("%.2f", v); };
    auto text = Platform::askText ("Type a value", "Between " + tidy (range.lo * k) + " and " + tidy (range.hi * k)
                                   + (percent ? " (percent)." : ".") + " A minus sign is fine.", tidy (value * k));
    if (! text) return;
    std::string s;
    for (char c : *text) s += c == ',' ? '.' : (char) std::tolower ((unsigned char) c);
    if (auto p = s.find ("\xe2\x88\x92"); p != std::string::npos) s.replace (p, 3, "-");
    double sign = 1;
    if (! s.empty() && s[0] == 'l') { sign = -1; s.erase (0, 1); } else if (! s.empty() && s[0] == 'r') s.erase (0, 1);
    std::string digits;
    for (char c : s) if (std::strchr ("0123456789.-+", c)) digits += c;
    char* end = nullptr;
    const double typed = std::strtod (digits.c_str(), &end);
    if (digits.empty() || end == digits.c_str()) { MessageBeep (0); return; }
    const double v = std::clamp (sign * typed / k, range.lo, range.hi);
    if (onBegin) onBegin();
    if (onChange) onChange (v);
    if (onEnd) onEnd();
    // Shown at once, as a drag would; the row's reading beside it too.
    setValue (v);
    if (auto* p = parent()) p->redraw();
}

// MARK: - Knob

Knob::Knob (double lo, double hi, bool bp) : range { lo, hi }, bipolar (bp) {}

void Knob::draw (visage::Canvas& c) {
    const float size = std::min (width(), height()) * (dragging ? 1.06f : 1.0f);
    const float cx = width() / 2, cy = height() / 2, r = size / 2 - 1.5f;
    const double u = (std::clamp (value, range.lo, range.hi) - range.lo) / std::max (1e-12, range.hi - range.lo);
    // 270 degrees of travel, from seven-thirty round the top to four-thirty (angles clockwise from three o'clock).
    const float angle = (float) (135 + 270 * u);
    auto rad = [] (float deg) { return deg * (float) pi / 180; };
    // Visage arcs are given by their centre angle and half their length, counted from twelve o'clock... so draw them as paths.
    auto arc = [&] (float from, float to, visage::Color colour) {
        if (std::abs (to - from) < 0.5f) return;
        visage::Path p;
        const float m = 2;
        float a0 = rad (std::min (from, to)), a1 = rad (std::max (from, to));
        p.moveTo (m + r + r * std::cos (a0), m + r + r * std::sin (a0));
        p.arcTo (r, r, 0, a1 - a0 > (float) pi, true, { m + r + r * std::cos (a1), m + r + r * std::sin (a1) });
        c.setColor (colour);
        c.stroke (p, cx - r - m, cy - r - m, 2 * (r + m), 2 * (r + m), 2.0f);
    };
    arc (135, 405, white (0.12f));
    const float from = bipolar ? 270.0f : 135.0f;
    arc (from, angle, vc (tint.opacity (dragging ? 1.0 : 0.8)));
    const float br = r - 3.5f;
    c.setColor (visage::Brush::vertical (grey (0.34f), grey (0.1f)));
    c.circle (cx - br, cy - br, 2 * br);
    c.setColor (black (0.6f));
    c.ring (cx - br, cy - br, 2 * br, 0.5f);
    const float a = rad (angle);
    c.setColor (white (0.92f));
    c.segment (cx + std::cos (a) * (r - 9), cy + std::sin (a) * (r - 9), cx + std::cos (a) * (r - 4.5f), cy + std::sin (a) * (r - 4.5f), 1.6f, true);
}

void Knob::mouseDown (const visage::MouseEvent& e) {
    if (e.repeatClickCount() == 2 && reset) {
        if (onBegin) onBegin();
        if (onChange) onChange (*reset);
        if (onEnd) onEnd();
        return;
    }
    dragging = true;
    start = value;
    startY = e.position.y;
    if (onBegin) onBegin();
    redraw();
}

void Knob::mouseDrag (const visage::MouseEvent& e) {
    if (! dragging) return;
    const double fine = e.isShiftDown() ? 0.25 : 1;
    double v = start - (e.position.y - startY) / 140.0 * (range.hi - range.lo) * fine;
    value = std::clamp (v, range.lo, range.hi);
    if (onChange) onChange (value);
    if (label) ValueBubble::show (*this, label (value), width() / 2, height());
    redraw();
}

void Knob::mouseUp (const visage::MouseEvent&) {
    if (! dragging) return;
    dragging = false;
    ValueBubble::hide (*this);
    if (onEnd) onEnd();
    redraw();
}

// MARK: - Water drop

void drawWaterDrop (visage::Canvas& c, float cx, float cy, float w, float h, bool pressed) {
    const float x = cx - w / 2, y = cy - h / 2, r = std::min (w, h) / 2, size = std::min (w, h);
    // A shadow underneath.
    c.setColor (black (0.32f));
    c.roundedRectangleShadow (x + 1, y + 3, w - 2, h - 2, r, 8);
    // Almost clear inside, a little more towards the edge.
    c.setColor (visage::Brush::radial (white (0.02f), white (0.08f), { cx, cy }, size * 0.55f));
    c.roundedRectangle (x, y, w, h, r);
    // The edge bends light: a thin band of colour, strongest at the rim.
    visage::Gradient rainbow (visage::Color (0xff8cd9ff), visage::Color (0xffffbfe6), visage::Color (0xfffff2b3), visage::Color (0xffb3ffd9),
                              visage::Color (0xff8cd9ff));
    c.setColor (visage::Brush::linear (rainbow, { x, y }, { x + w, y + h }).withMultipliedAlpha (pressed ? 0.55f : 0.36f));
    c.roundedRectangleBorder (x + 0.5f, y + 0.5f, w - 1, h - 1, r - 0.5f, 2.2f);
    // Light from above catches the top of the rim and fades round it.
    c.setColor (visage::Brush::vertical (visage::Gradient (white (0.9f), white (0.08f), white (0.35f))));
    c.roundedRectangleBorder (x, y, w, h, r, 1.0f);
    // A glint, up and to the left.
    const float gw = size * 0.34f, gh = size * 0.16f;
    c.setColor (white (0.22f));
    c.roundedRectangle (cx - size * 0.16f - gw / 2, cy - size * 0.3f - gh / 2, gw, gh, gh / 2);
}

// MARK: - Cables switch

CablesSwitch::CablesSwitch() {
    onClick = [this] {
        if (auto* p = Look::settings()) { p->set ("showCables", ! on()); p->save(); }
        redraw();
        if (changed) changed();
    };
    Hints::attach (*this, [this] {
        return std::string (on() ? "Hide the cables under the strips. Routing still works from each strip's output menu."
                                 : "Show the cables under the strips, to route by hand.");
    });
}

bool CablesSwitch::on() { auto* p = Look::settings(); return p ? p->flag ("showCables", true) : true; }

float CablesSwitch::idealWidth() const { return std::ceil (textWidth ("Cables", 11)) + 9 * 2 + 15; }

void CablesSwitch::draw (visage::Canvas& c) {
    const bool lit = on();
    const float k = scale(), w = width() * k, h = std::min (height(), 24.0f) * k;
    const float x = (width() - w) / 2, y = (height() - h) / 2, a = fade();
    auto fill = lit ? vc (Theme::accent().opacity (0.3)) : vc (Theme::raised().mix (Colour::hex (0xffffff), hover ? 0.03 : 0.0));
    c.setColor (fill.withAlpha (fill.alpha() * a));
    c.roundedRectangle (x, y, w, h, h / 2);
    auto ink = lit ? white (a) : vc (Theme::tertiary()).withAlpha (a);
    // A small cable: a curve from the top left down to the bottom right, with a plug at each end.
    float ix = x + 9, iy = y + h / 2;
    c.setColor (ink);
    c.circle (ix - 1.2f, iy - 4.7f, 2.4f);
    c.circle (ix + 8.8f, iy + 2.3f, 2.4f);
    c.segment (ix, iy - 3.5f, ix + 5, iy, 1.2f, true);
    c.segment (ix + 5, iy, ix + 10, iy + 3.5f, 1.2f, true);
    c.text ("Cables", uiFont (11 * k, false), visage::Font::kLeft, ix + 15, y, w, h);
}

} // namespace mt
