// Glass: translucent panels with whatever lies behind them blurred through (the moving backdrop, or what scrolls
// under a pinned strip), tinted with the panel colour. Without a picture behind the window a panel is the plain panel
// colour and costs nothing. A port of Theme.panel, GlassCover and the .glass(in:) modifier.
#pragma once
#include "Look.h"

namespace mt {

class GlassPanel : public visage::Frame {
public:
    enum class Shape { rect, rounded, capsule };
    /// Which kind of glass: a main panel (the timeline, the dock, the side panels), a cover for pinned strips over
    /// scrolling content, or a floating piece (transport, tool strip, toasts) with a lit rim.
    enum class Kind { panel, cover, floating };

    explicit GlassPanel (Kind = Kind::panel, Shape = Shape::rect, float radius = 0);
    ~GlassPanel() override;

    /// Hairlines on these edges, in Theme::line().
    void setEdges (bool left, bool top, bool right, bool bottom);
    /// Reads the theme again: glass on or off, the tint.
    void refreshLook();
    /// The outline the glass fills, inside the frame.
    float cornerRadius() const;

    void draw (visage::Canvas&) override;
    void resized() override { refreshLook(); }

    /// True when the main panels use Visage's backdrop blur rather than the flag's own soft copy ("panelBlur" setting).
    static bool panelBlur();
    /// The shadow a floating piece casts, drawn by whoever holds it (a frame cannot draw outside itself).
    static void drawShadow (visage::Canvas&, float x, float y, float w, float h, float radius);

protected:
    Kind kind;
    Shape shape;
    float radius;
    bool edgeL = false, edgeT = false, edgeR = false, edgeB = false;

private:
    std::unique_ptr<visage::BlurPostEffect> blur;
    bool glassOn = false;
};

/// A glass panel that holds one part of the window and keeps it filling the panel.
/// The part sits in a cached layer of its own: when the backdrop moves, only the frosted glass behind it is drawn
/// again, never the part, so a busy timeline or mixer costs nothing while the picture moves behind it.
class GlassSlot : public GlassPanel {
public:
    explicit GlassSlot (Kind k = Kind::panel);
    void hold (std::unique_ptr<visage::Frame> part);
    visage::Frame* part() const { return content.get(); }
    void resized() override;
    /// Space kept clear at the top (where the window's own buttons sit over a side panel).
    void setInsetTop (float t) { insetTop = t; resized(); }

private:
    visage::Frame cache;
    std::unique_ptr<visage::Frame> content;
    float insetTop = 0;
};

} // namespace mt
