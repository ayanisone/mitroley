// Thin floating scroll bars (GlassScroller.swift): no track, a thin clear capsule with a lit upper edge that floats
// over what it scrolls, thickens a little under the pointer, and fades away when nothing is moving. It takes no room
// of its own. ScrollView puts them on any content.
#pragma once
#include "Look.h"

namespace mt {

class GlassScrollBar : public visage::Frame {
public:
    /// across: a horizontal bar along the bottom edge; otherwise vertical along the right edge.
    explicit GlassScrollBar (bool across = false);
    /// The bar is 11 wide (or high) and floats over the content's edge.
    static constexpr float thickness = 11;

    /// total: the length of the content, visible: how much of it shows, position: where the view starts.
    void setView (double total, double visible, double position);
    /// Shows the bar for a moment (something scrolled).
    void flash();
    /// Called with the new position while the bar is dragged.
    std::function<void (double)> onScroll;
    bool active() const { return total > visible + 0.5; }

    void draw (visage::Canvas&) override;
    void mouseEnter (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;

private:
    struct Knob { float x, y, w, h; };
    Knob knob() const;
    bool across;
    double total = 0, visible = 0, position = 0, grabPosition = 0;
    float grabAt = 0;
    bool over = false, pressed = false;
    double shownAt = -10;
    Spring fat = Spring::quick(), shown = Spring::ui();
    FrameClock clock;
};

/// A frame whose content scrolls under it, with glass bars floating over the right and bottom edges.
/// Give it the content with setContent() and the content's full size with setContentSize().
class ScrollView : public visage::Frame {
public:
    ScrollView();
    void setContent (visage::Frame* content);
    void setContentSize (float w, float h);
    void scrollTo (float x, float y);
    float scrollX() const { return sx; }
    float scrollY() const { return sy; }
    std::function<void()> onScroll;

    void resized() override;
    bool mouseWheel (const visage::MouseEvent&) override;

private:
    void apply();
    visage::Frame* content = nullptr;
    float cw = 0, ch = 0, sx = 0, sy = 0;
    GlassScrollBar down { false }, across { true };
};

} // namespace mt
