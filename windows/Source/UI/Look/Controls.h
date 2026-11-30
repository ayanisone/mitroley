// The shared controls (DesignSystem.swift, Tools.swift, Console.swift's Knob): buttons that answer on pointer-down
// with a small press, the pill button, the chip toggle, the segmented pill with its sliding highlight, the slim
// slider, the knob, and the water-drop selector. Every animation runs on springs from a FrameClock that stops when
// they settle, so a still window costs nothing.
#pragma once
#include "Look.h"
#include "Icons.h"

namespace mt {

/// A value shown in a small capsule just under a control while it is dragged. It floats over everything, so it can
/// sit outside the control. MainWindow owns the one instance.
class ValueBubble : public visage::Frame {
public:
    ValueBubble();
    ~ValueBubble() override;
    static ValueBubble* shared();
    /// Shows text centred under (x, bottom) of `owner`'s local coordinates.
    static void show (visage::Frame& owner, const std::string& text, float centreX, float bottom);
    static void hide (visage::Frame& owner);
    void draw (visage::Canvas&) override;

private:
    std::string text;
    visage::Frame* owner = nullptr;
};

/// The press every button has: it shrinks a little and dims while held (PressStyle), and fires on release inside.
class Pressable : public visage::Frame {
public:
    Pressable();
    std::function<void()> onClick;
    /// Right button (or a long press later): a menu.
    std::function<void (const visage::MouseEvent&)> onMenu;
    void setEnabled (bool e) { enabled = e; redraw(); }
    bool isEnabled() const { return enabled; }
    /// How far it shrinks when held (PressStyle(scale:)).
    void setPressScale (float s) { pressScale = s; }

    void mouseDown (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
    void mouseEnter (const visage::MouseEvent&) override { hover = true; redraw(); }
    void mouseExit (const visage::MouseEvent&) override { hover = false; redraw(); }

protected:
    /// 1 at rest, pressScale while held.
    float scale() const { return 1 - (1 - pressScale) * (float) press.value; }
    /// 1 at rest, 0.75 while held.
    float fade() const { return (enabled ? 1.0f : 0.4f) * (1 - 0.25f * (float) press.value); }
    bool hover = false, held = false, enabled = true;
    float pressScale = 0.96f;
    Spring press = Spring::quick();
    FrameClock clock;
};

/// A capsule with a word on it (PillButtonStyle). Prominent: the theme's colour with dark text.
class PillButton : public Pressable {
public:
    explicit PillButton (std::string text = {}, bool prominent = false);
    void setText (std::string t) { text = std::move (t); redraw(); }
    void setProminent (bool p) { prominent = p; redraw(); }
    void setIcon (std::optional<Icon> i) { icon = i; redraw(); }
    float idealWidth() const;
    static constexpr float kHeight = 28;
    void draw (visage::Canvas&) override;

private:
    std::string text;
    bool prominent = false;
    std::optional<Icon> icon;
};

/// Shows or hides the cables under the mixer's strips (Mixer.swift CablesSwitch, 3989371): the "showCables" setting.
/// Hidden, routing still works from each strip's output menu. `changed` runs after a flip (to tell the store).
class CablesSwitch : public Pressable {
public:
    CablesSwitch();
    static bool on();
    std::function<void()> changed;
    float idealWidth() const;
    void draw (visage::Canvas&) override;
};

/// A symbol you click. With a disc, it sits on a faint circle (the play button).
class IconButton : public Pressable {
public:
    explicit IconButton (Icon i, float iconSize = 13) : icon (i), size (iconSize) {}
    void setIcon (Icon i) { if (i != icon) { icon = i; redraw(); } }
    void setColour (visage::Color c) { colour = c; redraw(); }
    void setDisc (visage::Color c) { disc = c; redraw(); }
    void setWeight (float w) { weight = w; }
    /// A small square behind the symbol, shown while the pointer is over it.
    void setHoverPlate (bool p) { hoverPlate = p; }
    void draw (visage::Canvas&) override;

private:
    Icon icon;
    float size, weight = 1.15f;
    visage::Color colour = 0xffffffff;
    std::optional<visage::Color> disc;
    bool hoverPlate = false;
};

/// Small square toggle for mute, solo and similar switches (ChipToggle), 22 by 20.
class ChipToggle : public Pressable {
public:
    ChipToggle (std::string label, bool on = false) : text (std::move (label)), lit (on) { setPressScale (0.9f); }
    void setOn (bool o) { if (o != lit) { lit = o; redraw(); } }
    bool isOn() const { return lit; }
    void setTint (std::optional<Colour> t) { tint = t; redraw(); }
    void draw (visage::Canvas&) override;

private:
    std::string text;
    bool lit = false;
    std::optional<Colour> tint;
};

/// A two-or-more way switch on an exact grid: equal segments, a 3 pt inset, and one highlight that slides between
/// them. Click and it glides there; press and drag and it follows the pointer, then settles where it is let go.
class SegmentedPill : public visage::Frame {
public:
    SegmentedPill (std::vector<std::string> labels, float segmentWidth = 62, float height = 26, float textSize = 12);
    std::function<void (int)> onSelect;
    void setSelected (int i, bool animate = true);
    int selected() const { return chosen; }
    void setEnabled (bool e) { enabled = e; redraw(); }
    /// For choices that are heavy to apply: the highlight lands first, then onSelect is called.
    void setSettleFirst (bool s) { settleFirst = s; }
    float idealWidth() const { return segment * (float) labels.size() + 6; }
    void setSegmentWidth (float w) { if (w != segment) { segment = w; x.snap (centre (chosen)); redraw(); } }
    float idealHeight() const { return pillHeight + 6; }

    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;

private:
    float centre (int i) const { return (float) i * segment + segment / 2; }
    int indexAt (float x) const;
    std::vector<std::string> labels;
    float segment, pillHeight, textSize;
    int chosen = 0;
    bool enabled = true, settleFirst = false, dragging = false;
    float downX = 0;
    std::optional<float> drag;
    Spring x = Spring::thrown(), press = Spring::quick();
    std::vector<Spring> lit;
    FrameClock clock;
};

/// A slim slider that tracks the pointer one to one from where it was grabbed. Double-click resets.
class Slide : public visage::Frame {
public:
    Slide (double lo = 0, double hi = 1, bool log = false);
    std::function<void()> onBegin;
    std::function<void (double)> onChange;
    std::function<void()> onEnd;
    /// What the value reads as. When set, it is shown under the knob while it is dragged.
    std::function<std::string (double)> label;
    void setValue (double v) { if (v != value) { value = v; redraw(); } }
    double getValue() const { return value; }
    void setRange (double lo, double hi, bool log = false) { range = { lo, hi }; logScale = log; redraw(); }
    void setTint (Colour c) { tint = c; redraw(); }
    void setReset (std::optional<double> r) { reset = r; }
    void setEnabled (bool e) { enabled = e; redraw(); }
    static constexpr float knob = 12, kHeight = 18;

    static std::string decibels (double v);
    static std::string side (double v);

    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;

private:
    double unit (double v) const;
    double valueAt (double u) const;
    void showBubble();
    void typeValue();
    Range range;
    bool logScale = false, enabled = true, dragging = false;
    double value = 0;
    float grab = 0;
    Colour tint = Theme::accent();
    std::optional<double> reset;
    Spring swell = Spring::quick();
    FrameClock clock;
};

/// A rotary control. Drag up and down to turn it (Shift for fine), double-click to reset. 270 degrees of travel.
class Knob : public visage::Frame {
public:
    Knob (double lo = 0, double hi = 1, bool bipolar = false);
    std::function<void()> onBegin;
    std::function<void (double)> onChange;
    std::function<void()> onEnd;
    std::function<std::string (double)> label;
    void setValue (double v) { if (v != value) { value = v; redraw(); } }
    double getValue() const { return value; }
    void setTint (Colour c) { tint = c; redraw(); }
    void setReset (std::optional<double> r) { reset = r; }

    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;

private:
    Range range;
    bool bipolar, dragging = false;
    double value = 0, start = 0;
    float startY = 0;
    Colour tint = Theme::accent();
    std::optional<double> reset;
};

/// A drop of clear water: the selector that rides over tools and switches (Tools.swift WaterDrop). Almost nothing
/// inside, so what is under it shows through; the shape is read from its edge: a bright rim where light catches the
/// top, a faint rainbow where the edge bends it, a soft glint, and a shadow underneath.
void drawWaterDrop (visage::Canvas&, float cx, float cy, float w, float h, bool pressed);

} // namespace mt
