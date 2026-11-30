// The glass the floating parts sit on, the playhead, and the glass scroll bars (Themes.swift GlassCover,
// TimelineView.swift PlayheadView, GlassScroller.swift).
#include "TimelinePrivate.h"

namespace mt::tl {

// MARK: - Glass

Glass::Glass (bool t) : tint (t) { syncGlass(); }

void Glass::syncGlass() {
    bool want = Theme::glass() && ! tint;
    if (want == frosted) { if (tint) redraw(); return; }
    frosted = want;
    if (want) {
        if (! blur) blur = std::make_unique<visage::BlurPostEffect>();
        blur->setBlurRadius (28);
        setBackdropEffect (blur.get());
    } else {
        removeBackdropEffect();
    }
    redraw();
}

void Glass::drawGlass (visage::Canvas& c, float x, float y, float w, float h) {
    if (tint) {
        // Solid: nothing of the timeline or the picture shows through it.
        if (Theme::glass()) {
            c.setColor (vc (Theme::current().bg));
            c.fill (x, y, w, h);
            c.setColor (vc (Theme::current().panel.opacity (0.9)));
        } else c.setColor (vc (Theme::panel()));
        c.fill (x, y, w, h);
        return;
    }
    c.setColor (vc (frosted ? Theme::current().panel.opacity (0.62) : Theme::panel()));
    c.fill (x, y, w, h);
}

// MARK: - Playhead

void Playhead::draw (visage::Canvas& c) {
    c.setColor (vc (Theme::accent()));
    float cx = width() / 2;
    c.fill (cx - 0.75f, 0, 1.5f, height());
    if (handle) c.roundedRectangle (cx - 5.5f, 0, 11, 13, 2.5f);
}

// MARK: - Glass scroll bars

GlassBar::GlassBar (bool v, std::function<void (float)> f) : vertical (v), onScroll (std::move (f)) {
    alpha.snap (0);
    fat.snap (0);
    setIgnoresMouseEvents (true, false);
}

void GlassBar::set (float vis, float tot, float off) {
    if (vis == visible && tot == total && off == offset) return;
    visible = vis; total = std::max (tot, 1.0f); offset = off;
    setIgnoresMouseEvents (! active(), false);
    redraw();
}

void GlassBar::show() {
    if (! active()) return;
    shownAt = nowSeconds();
    animate();
}

void GlassBar::animate() {
    clock.run ([this] (double dt) {
        double now = nowSeconds();
        bool held = over || pressed;
        bool recent = now - shownAt < 0.9;
        alpha.target = active() && (held || recent) ? 1 : 0;
        fat.target = held ? 1 : 0;
        bool moving = alpha.step (dt);
        moving = fat.step (dt) || moving;
        redraw();
        // Keep the clock while it is waiting to fade out after a scroll.
        return moving || (recent && ! held && alpha.target > 0);
    });
}

visage::Bounds GlassBar::knob() const {
    float along = vertical ? height() : width();
    float len = std::max (22.0f, visible / total * along - 4);
    float room = std::max (0.0f, along - 4 - len);
    float span = std::max (1.0f, total - visible);
    float pos = 2 + clamp (offset / span, 0.0f, 1.0f) * room;
    return vertical ? visage::Bounds (0, pos, width(), len) : visage::Bounds (pos, 0, len, height());
}

void GlassBar::draw (visage::Canvas& c) {
    float a = (float) clamp (alpha.value, 0.0, 1.0);
    if (a <= 0.01f || ! active()) return;
    auto k = knob();
    float f = (float) clamp (fat.value, 0.0, 1.0);
    float thick = 3.5f + 3.5f * f;
    // Hugs the outer edge, a hair off it.
    float x, y, w, h;
    if (vertical) { x = width() - thick - 2; y = k.y(); w = thick; h = k.height(); }
    else { x = k.x(); y = height() - thick - 2; w = k.width(); h = thick; }
    float r = thick / 2;
    // A soft dark rim first, so it still reads over a bright waveform or picture.
    c.setColor (black (0.28f * a));
    c.roundedRectangleBorder (x - 0.5f, y - 0.5f, w + 1, h + 1, r + 0.5f, 1);
    // The body: clear glass, brighter along one edge as if lit from above.
    float lift = 0.10f * f + (pressed ? 0.08f : 0);
    visage::Gradient g (white ((0.46f + lift) * a), white ((0.2f + lift) * a), white ((0.3f + lift) * a));
    c.setColor (vertical ? visage::Brush::horizontal (g) : visage::Brush::vertical (g));
    c.roundedRectangle (x, y, w, h, r);
    // A fine bright line just inside the edge: the glint.
    c.setColor (white ((0.5f + 0.2f * f) * a));
    c.roundedRectangleBorder (x + 0.5f, y + 0.5f, w - 1, h - 1, std::max (0.5f, r - 0.5f), 0.5f);
}

void GlassBar::mouseEnter (const visage::MouseEvent&) { over = true; shownAt = nowSeconds(); animate(); }
void GlassBar::mouseExit (const visage::MouseEvent&) { over = false; shownAt = nowSeconds(); animate(); }

void GlassBar::mouseDown (const visage::MouseEvent& e) {
    pressed = true;
    auto k = knob();
    float p = vertical ? e.position.y : e.position.x;
    float start = vertical ? k.y() : k.x(), len = vertical ? k.height() : k.width();
    // On the knob it keeps where it was grabbed; elsewhere the knob jumps to the pointer.
    grabOffset = p >= start && p <= start + len ? p - start : len / 2;
    mouseDrag (e);
    animate();
}

void GlassBar::mouseDrag (const visage::MouseEvent& e) {
    if (! pressed) return;
    auto k = knob();
    float along = vertical ? height() : width();
    float len = vertical ? k.height() : k.width();
    float room = std::max (1.0f, along - 4 - len);
    float p = (vertical ? e.position.y : e.position.x) - grabOffset - 2;
    float u = clamp (p / room, 0.0f, 1.0f);
    if (onScroll) onScroll (u * std::max (0.0f, total - visible));
    shownAt = nowSeconds();
}

void GlassBar::mouseUp (const visage::MouseEvent&) { pressed = false; shownAt = nowSeconds(); animate(); }

} // namespace mt::tl
