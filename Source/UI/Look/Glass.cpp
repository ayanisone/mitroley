#include "Glass.h"

namespace mt {

bool GlassPanel::panelBlur() {
    return Look::settings() && Look::settings()->string ("panelBlur", "flag") == "backdrop";
}

GlassPanel::GlassPanel (Kind k, Shape s, float r) : kind (k), shape (s), radius (r) {
    if (shape != Shape::rect) {
        // The blur keeps to the panel's outline.
        onDrawMask() = [this] (visage::Canvas& c) {
            c.setColor (0xffffffff);
            c.roundedRectangle (0, 0, width(), height(), cornerRadius());
        };
    }
    refreshLook();
}

GlassPanel::~GlassPanel() {
    if (backdropEffect()) removeBackdropEffect();
}

float GlassPanel::cornerRadius() const {
    if (shape == Shape::capsule) return std::min (width(), height()) / 2;
    if (shape == Shape::rounded) return radius;
    return 0;
}

void GlassPanel::setEdges (bool l, bool t, bool r, bool b) {
    edgeL = l; edgeT = t; edgeR = r; edgeB = b;
    redraw();
}

void GlassPanel::refreshLook() {
    const bool on = Theme::glass();
    // The main panels sit over the part of the flag that draws itself out of focus (Flag.swift FlagLayout), so they
    // need no blur of their own; the "panelBlur" setting gives them Visage's backdrop blur instead.
    const bool wantBlur = on && (kind != Kind::panel || panelBlur());
    if (on != glassOn || wantBlur != (backdropEffect() != nullptr)) {
        glassOn = on;
        if (wantBlur) {
            if (! blur) blur = std::make_unique<visage::BlurPostEffect>();
            // Main panels: the picture well out of focus, as the Mac flag reads its smallest copies behind them.
            // Covers and floating pieces: enough to lose what is under them, not so much that colour turns to mud.
            blur->setBlurRadius (kind == Kind::panel ? 46.0f : kind == Kind::cover ? 30.0f : 26.0f);
            setBackdropEffect (blur.get());
        } else if (backdropEffect()) {
            removeBackdropEffect();
        }
    }
    redraw();
}

void GlassPanel::draw (visage::Canvas& c) {
    const float w = width(), h = height(), r = cornerRadius();
    const auto& pal = Theme::current();
    if (kind == Kind::floating) {
        // Liquid glass, as near as a flat window gets: the blur, a light smoke of the panel colour, a lit rim.
        c.setColor (vc (glassOn ? pal.panel.opacity (0.42) : pal.panel.mix (Colour::hex (0xffffff), 0.06)));
        c.roundedRectangle (0, 0, w, h, r);
        c.setColor (visage::Brush::vertical (white (glassOn ? 0.07f : 0.04f), white (0.0f)));
        c.roundedRectangle (0, 0, w, h * 0.5f, std::min (r, h * 0.25f));
        c.setColor (visage::Brush::vertical (white (0.22f), white (0.08f)));
        c.roundedRectangleBorder (0, 0, w, h, r, 1.0f);
        return;
    }
    if (glassOn) {
        // Behind a panel the Mac holds the picture darker (by a fifth) before the panel colour goes over it. The
        // flag's soft copy is already held darker; a blur of our own is not.
        if (kind != Kind::panel || panelBlur()) {
            c.setColor (black (kind == Kind::panel ? 0.22f : 0.12f));
            c.roundedRectangle (0, 0, w, h, r);
        }
        c.setColor (vc (kind == Kind::panel ? Theme::panel() : pal.panel.opacity (0.62)));
        c.roundedRectangle (0, 0, w, h, r);
    } else {
        c.setColor (vc (pal.panel));
        c.roundedRectangle (0, 0, w, h, r);
    }
    c.setColor (vc (Theme::line()));
    if (edgeL) c.fill (0, 0, 1, h);
    if (edgeR) c.fill (w - 1, 0, 1, h);
    if (edgeT) c.fill (0, 0, w, 1);
    if (edgeB) c.fill (0, h - 1, w, 1);
}

void GlassPanel::drawShadow (visage::Canvas& c, float x, float y, float w, float h, float r) {
    // black 0.35, radius 18, 8 down: the .glass(in:) shadow.
    c.setColor (black (0.32f));
    c.roundedRectangleShadow (x, y + 8, w, h, r, 18);
}

GlassSlot::GlassSlot (Kind k) : GlassPanel (k) {
    cache.setCached (true);
    addChild (&cache);
}

void GlassSlot::hold (std::unique_ptr<visage::Frame> part) {
    if (content) cache.removeChild (content.get());
    content = std::move (part);
    if (content) cache.addChild (content.get());
    resized();
}

void GlassSlot::resized() {
    GlassPanel::resized();
    const float l = edgeL ? 1.0f : 0.0f, r = edgeR ? 1.0f : 0.0f, t = edgeT ? 1.0f : 0.0f, b = edgeB ? 1.0f : 0.0f;
    cache.setBounds (l, t + insetTop, std::max (0.0f, width() - l - r), std::max (0.0f, height() - t - b - insetTop));
    if (content) content->setBounds (0, 0, cache.width(), cache.height());
}

} // namespace mt
