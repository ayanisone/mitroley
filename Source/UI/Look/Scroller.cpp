#include "Scroller.h"

namespace mt {

GlassScrollBar::GlassScrollBar (bool a) : across (a),
    clock ([this] (double dt) {
        bool moving = fat.step (dt);
        // Shown while touched or for a moment after it moved, then it fades.
        const bool hold = over || pressed || nowSeconds() - shownAt < 1.0;
        shown.target = hold ? 1 : 0;
        moving |= shown.step (dt);
        if (moving) redraw();
        // Waits (without drawing) for the moment to pass, unless the pointer holds it.
        return moving || (hold && ! over && ! pressed);
    }) {
    fat.response = 0.18;
    shown.response = 0.3;
    setIgnoresMouseEvents (true, false);
}

void GlassScrollBar::setView (double t, double v, double p) {
    const bool moved = std::abs (p - position) > 0.01 || std::abs (t - total) > 0.5;
    total = t; visible = v; position = p;
    setIgnoresMouseEvents (! active(), false);
    if (moved && active()) flash();
    else redraw();
}

void GlassScrollBar::flash() {
    shownAt = nowSeconds();
    clock.kick();
}

GlassScrollBar::Knob GlassScrollBar::knob() const {
    const float length = across ? width() : height();
    const float thick = 3.5f + 3.5f * (float) fat.value;
    const float slot = std::max (0.0f, length - 4);
    const float size = std::max (22.0f, (float) (slot * visible / std::max (1.0, total)));
    const double range = std::max (1.0, total - visible);
    float at = 2 + (float) (std::clamp (position / range, 0.0, 1.0) * (slot - size));
    at = std::min (at, length - size - 2);
    // Hugs the outer edge, a hair off it.
    if (across) return { at, height() - thick - 2, size, thick };
    return { width() - thick - 2, at, thick, size };
}

void GlassScrollBar::draw (visage::Canvas& c) {
    if (! active()) return;
    const float a = std::clamp ((float) shown.value, 0.0f, 1.0f);
    if (a < 0.01f) return;
    auto k = knob();
    const float r = std::min (k.w, k.h) / 2, f = (float) fat.value;
    // A soft dark rim first, so it still reads over a bright waveform or picture.
    c.setColor (black (0.28f * a));
    c.roundedRectangleBorder (k.x - 0.5f, k.y - 0.5f, k.w + 1, k.h + 1, r + 0.5f, 1.0f);
    // The body: clear glass, brighter along one edge as if lit from above.
    const float lift = 0.10f * f + (pressed ? 0.08f : 0.0f);
    visage::Gradient body (white ((0.46f + lift) * a), white ((0.2f + lift) * a), white ((0.3f + lift) * a));
    c.setColor (across ? visage::Brush::vertical (body) : visage::Brush::horizontal (body));
    c.roundedRectangle (k.x, k.y, k.w, k.h, r);
    // A fine bright line just inside the edge: the glint.
    c.setColor (white ((0.5f + 0.2f * f) * a));
    c.roundedRectangleBorder (k.x + 0.25f, k.y + 0.25f, k.w - 0.5f, k.h - 0.5f, std::max (0.5f, r - 0.25f), 0.5f);
}

void GlassScrollBar::mouseEnter (const visage::MouseEvent&) { over = true; fat.target = 1; flash(); }
void GlassScrollBar::mouseExit (const visage::MouseEvent&) { over = false; fat.target = pressed ? 1 : 0; flash(); }

void GlassScrollBar::mouseDown (const visage::MouseEvent& e) {
    pressed = true;
    fat.target = 1;
    flash();
    auto k = knob();
    const float p = across ? e.position.x : e.position.y;
    const float start = across ? k.x : k.y, size = across ? k.w : k.h;
    if (p < start || p > start + size) {
        // A click on the empty part pages there.
        const double range = std::max (1.0, total - visible);
        const float length = (across ? width() : height()) - 4;
        double to = std::clamp ((p - 2 - size / 2) / std::max (1.0f, length - size), 0.0f, 1.0f) * range;
        if (onScroll) onScroll (to);
    }
    grabAt = p;
    grabPosition = position;
}

void GlassScrollBar::mouseDrag (const visage::MouseEvent& e) {
    if (! pressed) return;
    auto k = knob();
    const float length = (across ? width() : height()) - 4, size = across ? k.w : k.h;
    const double range = std::max (1.0, total - visible);
    const float p = across ? e.position.x : e.position.y;
    double to = grabPosition + (p - grabAt) / std::max (1.0f, length - size) * range;
    if (onScroll) onScroll (std::clamp (to, 0.0, range));
    flash();
}

void GlassScrollBar::mouseUp (const visage::MouseEvent&) {
    pressed = false;
    fat.target = over ? 1 : 0;
    flash();
}

// MARK: - Scroll view

ScrollView::ScrollView() {
    addChild (&down);
    addChild (&across);
    down.setOnTop (true);
    across.setOnTop (true);
    down.onScroll = [this] (double y) { scrollTo (sx, (float) y); };
    across.onScroll = [this] (double x) { scrollTo ((float) x, sy); };
}

void ScrollView::setContent (visage::Frame* c) {
    if (content) removeChild (content);
    content = c;
    if (content) {
        addChild (content);
        // Keep the bars above the content.
        removeChild (&down); removeChild (&across);
        addChild (&down); addChild (&across);
    }
    apply();
}

void ScrollView::setContentSize (float w, float h) { cw = w; ch = h; apply(); }

void ScrollView::scrollTo (float x, float y) {
    float nx = std::clamp (x, 0.0f, std::max (0.0f, cw - width())), ny = std::clamp (y, 0.0f, std::max (0.0f, ch - height()));
    if (nx == sx && ny == sy) return;
    sx = std::round (nx * dpiScale()) / dpiScale();
    sy = std::round (ny * dpiScale()) / dpiScale();
    apply();
    if (onScroll) onScroll();
}

void ScrollView::resized() {
    down.setBounds (width() - GlassScrollBar::thickness, 0, GlassScrollBar::thickness, height());
    across.setBounds (0, height() - GlassScrollBar::thickness, width(), GlassScrollBar::thickness);
    apply();
}

void ScrollView::apply() {
    sx = std::clamp (sx, 0.0f, std::max (0.0f, cw - width()));
    sy = std::clamp (sy, 0.0f, std::max (0.0f, ch - height()));
    if (content) content->setBounds (-sx, -sy, std::max (cw, width()), std::max (ch, height()));
    down.setView (ch, height(), sy);
    across.setView (cw, width(), sx);
}

bool ScrollView::mouseWheel (const visage::MouseEvent& e) {
    float dx = -e.precise_wheel_delta_x * 100, dy = -e.precise_wheel_delta_y * 100;
    if (e.isShiftDown() && dx == 0) std::swap (dx, dy);
    if ((dy != 0 && ch > height()) || (dx != 0 && cw > width())) {
        scrollTo (sx + dx, sy + dy);
        return true;
    }
    return false;
}

} // namespace mt
