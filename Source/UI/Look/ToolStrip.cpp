#include "ToolStrip.h"

namespace mt {

const std::vector<ToolStrip::Item>& ToolStrip::items() {
    static const std::vector<Item> v {
        { Tool::pointer, Icon::pointer, "Pointer", "Pointer (V): select, move and trim clips.", 'v' },
        { Tool::scissors, Icon::scissors, "Scissors", "Scissors (C): click a clip to cut it there.", 'c' },
        { Tool::mute, Icon::speakerSlash, "Mute", "Mute (M): click a clip to silence it or bring it back. Click an empty part of a track to mute the track.", 'm' },
        { Tool::solo, Icon::headphones, "Solo", "Solo (S): click a clip or a track to hear that track alone. Click again to let the rest back in.", 's' },
        { Tool::marquee, Icon::marquee, "Marquee", "Marquee (R): drag across a track to select a stretch of time. Delete removes it; Esc lets go.", 'r' },
        { Tool::gain, Icon::gain, "Gain", "Gain (G): drag a clip up or down to make it louder or quieter.", 'g' },
        { Tool::fade, Icon::fade, "Fade", "Fade (F): drag in the first half of a clip to set its fade in, in the second half for its fade out.", 'f' },
    };
    return v;
}

ToolStrip::ToolStrip (Store& s) : GlassPanel (Kind::floating, Shape::capsule), store (s),
    clock ([this] (double dt) {
        bool moving = false;
        if (! drag) moving |= y.step (dt);
        moving |= press.step (dt);
        moving |= stretch.step (dt);
        const float last = centre ((int) items().size() - 1);
        const int under = drag ? indexAt (std::clamp (*drag, cell / 2, last)) : selected;
        for (size_t i = 0; i < lit.size(); ++i) {
            lit[i].target = (int) i == under ? 1 : 0;
            if (Look::reduceMotion()) lit[i].snap (lit[i].target); else moving |= lit[i].step (dt);
        }
        redraw();
        return moving || drag.has_value();
    }) {
    y.response = 0.42; y.damping = 0.78;
    press.response = 0.25; press.damping = 0.8;
    stretch.response = 0.3; stretch.damping = 0.75;
    lit.resize (items().size());
    for (auto& l : lit) { l.response = 0.28; l.damping = 0.7; }
    token = store.listen ([this] { refresh(); });
    refresh();
    y.snap (centre (selected));
    for (size_t i = 0; i < lit.size(); ++i) lit[i].snap ((int) i == selected ? 1 : 0);
}

ToolStrip::~ToolStrip() { store.unlisten (token); }

void ToolStrip::refresh() {
    int i = 0;
    for (size_t k = 0; k < items().size(); ++k) if (items()[k].tool == store.tool) i = (int) k;
    if (i == selected) return;
    selected = i;
    y.target = centre (i);
    if (Look::reduceMotion()) y.snap (y.target);
    clock.kick();
}

visage::Bounds ToolStrip::place (float x, float top, float bottom) {
    const int n = (int) items().size();
    struct Size { float cell, gap; };
    const Size sizes[] = { { 34, 4 }, { 28, 2 }, { 23, 1 }, { 19, 0 } };
    Size s = sizes[3];
    for (auto z : sizes) {
        const float p = z.cell > 24 ? 7.0f : 5.0f;
        if (n * (z.cell + z.gap) - z.gap + 2 * p <= bottom - top) { s = z; break; }
    }
    const bool changed = s.cell != cell;
    cell = s.cell; gap = s.gap; pad = cell > 24 ? 7.0f : 5.0f;
    if (changed) y.snap (centre (selected));
    const float h = std::round (n * step() - gap + 2 * pad), w = std::round (cell + 2 * pad);
    visage::Bounds b (x, std::round ((top + bottom) / 2 - h / 2), w, h);
    setBounds (b);
    return b;
}

int ToolStrip::indexAt (float ly) const { return std::clamp ((int) std::floor (ly / step()), 0, (int) items().size() - 1); }

void ToolStrip::draw (visage::Canvas& c) {
    GlassPanel::draw (c);
    const float x0 = pad, y0 = pad;
    const float iconSize = std::max (9.0f, cell * 0.38f) * 1.3f;
    const float p = (float) press.value;
    // The icons sit underneath; the drop rides over them, so the tool it is on shows through the water.
    for (size_t i = 0; i < items().size(); ++i) {
        const float l = std::clamp ((float) lit[i].value, 0.0f, 1.2f);
        // Under the drop the icon swells a little, as it would through a drop of water.
        const float k = 1 + l * (0.16f + 0.14f * p);
        const float s = iconSize * k;
        auto ink = vc (Theme::secondary().mix (Colour::hex (0xffffff), std::clamp (l, 0.0f, 1.0f)));
        Icons::draw (c, items()[i].icon, x0 + cell / 2 - s / 2, y0 + centre ((int) i) - s / 2, s, s, ink, 1.25f);
    }
    const float last = centre ((int) items().size() - 1);
    const float cy = drag ? std::clamp (*drag, cell / 2, last) : (float) y.value;
    // Moving fast, the drop stretches along its path and thins across it.
    const float st = (float) stretch.value, d = cell * 1.12f * (1 + 0.22f * p);
    drawWaterDrop (c, x0 + cell / 2, y0 + cy, d * (1 - st * 0.45f), d * (1 + st), pressed);
}

void ToolStrip::choose (int i) {
    if (items()[(size_t) i].tool == store.tool) return;
    store.tool = items()[(size_t) i].tool;
    store.changed();
}

void ToolStrip::mouseDown (const visage::MouseEvent& e) {
    pressed = true;
    press.target = 1;
    drag.reset();
    speed = 0;
    downY = lastY = local (e.position.y);
    lastAt = nowSeconds();
    // A press: choose the tool and let the drop glide to it from wherever it was.
    choose (indexAt (lastY));
    clock.kick();
}

void ToolStrip::mouseDrag (const visage::MouseEvent& e) {
    const float ly = local (e.position.y);
    if (! drag && std::abs (ly - downY) < 4) return;
    // A drag: the drop is in the hand now.
    const double now = nowSeconds();
    const float dt = (float) std::max (0.001, now - lastAt);
    speed += ((ly - lastY) / dt - speed) * 0.5f;
    lastY = ly; lastAt = now;
    drag = ly;
    stretch.target = Look::reduceMotion() ? 0 : std::min (0.32f, std::abs (speed) / 2600.0f);
    clock.kick();
}

void ToolStrip::mouseUp (const visage::MouseEvent&) {
    const float last = centre ((int) items().size() - 1);
    if (drag) {
        // Where a flick would carry it, not just where it was let go.
        const float landing = *drag + speed * 0.06f;
        y.value = std::clamp (*drag, cell / 2, last);
        y.velocity = 0;
        drag.reset();
        const int i = indexAt (std::clamp (landing, cell / 2, last));
        selected = i;
        y.target = centre (i);
        choose (i);
    }
    speed = 0;
    stretch.target = 0;
    pressed = false;
    press.target = 0;
    clock.kick();
}

void ToolStrip::mouseMove (const visage::MouseEvent& e) {
    const int i = indexAt (local (e.position.y));
    if (i == hovered) return;
    if (hovered >= 0) Hints::shared().clear (items()[(size_t) hovered].help);
    hovered = i;
    Hints::shared().set (items()[(size_t) i].help);
}

void ToolStrip::mouseExit (const visage::MouseEvent&) {
    if (hovered >= 0) Hints::shared().clear (items()[(size_t) hovered].help);
    hovered = -1;
}

} // namespace mt
