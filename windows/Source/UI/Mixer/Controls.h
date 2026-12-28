// The mixer's small controls, each its own frame so only what changes is redrawn: console keys, the pan knob, the
// long-throw fader (console and cards), the scale beside it, the meters, the readout, the slim slider and the plates
// that open menus. They read their values through functions every time they draw, so they never hold stale state.
// Ported from Console.swift (KeyFace, Knob, ConsoleFader, FaderScale, ConsoleMeter, Readout), Mixer.swift (Fader,
// LevelBar, StripChip, StripLabel) and DesignSystem.swift (Slide).
#pragma once

#include "MixerCommon.h"

namespace mt::mixer {

/// A frame that answers a click: pressed while held, `click` when released inside, `menu` on a right-click.
class Control : public visage::Frame {
public:
    std::function<void (const visage::MouseEvent&)> click, menu;
    std::string hint;
protected:
    void mouseDown (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
    void mouseEnter (const visage::MouseEvent&) override { hover = true; redraw(); }
    void mouseExit (const visage::MouseEvent&) override { hover = false; redraw(); }
    bool pressed = false, hover = false;
};

/// A small console key (Console.swift ConsoleKey / KeyFace).
class Key : public Control {
public:
    std::function<std::string()> label;
    std::function<bool()> on = [] { return false; };
    std::function<Colour()> tint = [] { return Theme::accent(); };
    std::optional<Icon> symbol;
    void draw (visage::Canvas&) override;
};

/// The cards style's round-cornered chip (Mixer.swift StripChip): M, S, Pre, Post.
class Chip : public Control {
public:
    std::string label;
    std::function<bool()> on = [] { return false; };
    std::function<Colour()> tint = [] { return Theme::accent(); };
    void draw (visage::Canvas&) override;
};

/// A plate with one line of text: the console's output menu, the cards' Duck, Sound and output labels.
class Plate : public Control {
public:
    enum class Look { console, cards, caption };
    Look look = Look::console;
    std::function<std::string()> text;
    std::function<bool()> on = [] { return false; };
    std::function<Colour()> tint = [] { return Theme::accent(); };
    std::optional<Icon> symbol;
    float dim = 1;
    void draw (visage::Canvas&) override;
};

/// The room panner's button under the knob: a cube and where the track sits.
class RoomButton : public Control {
public:
    std::function<bool()> spatial;
    std::function<double()> pan;
    float size = 8.5f;
    void draw (visage::Canvas&) override;
};

/// Something dragged that changes the session: `change` mid-gesture (Store::live), `end` when let go (Store::commit),
/// `reset` on a double-click (one undo step).
struct Gesture {
    std::function<double()> value;
    std::function<void (double)> change;
    std::function<void()> end;
    std::function<void()> reset;
};

/// A rotary control (Console.swift Knob): drag up and down (Shift for fine), double-click to reset.
class Knob : public visage::Frame {
public:
    Gesture g;
    Range range { -1, 1 };
    bool bipolar = true;
    std::function<Colour()> tint = [] { return Theme::accent(); };
    std::function<std::string (double)> label;
    std::function<void (const visage::MouseEvent&)> menu;
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
private:
    bool dragging = false;
    float lastY = 0;
    double held = 0;
};

/// A vertical fader, -48 to +12 dB, with more travel around 0. The console's long throw (cap 26) or the cards' (cap 22).
/// It holds at 0 dB for a moment as it passes (the detent) and flicks a short tick there.
class Fader : public visage::Frame {
public:
    enum class Look { console, cards };
    explicit Fader (Look l) : look (l) {}
    Gesture g;
    std::function<Colour()> tint = [] { return white (1); };
    std::function<void (const visage::MouseEvent&)> menu;
    Look look;
    float cap() const { return look == Look::console ? 26.0f : 22.0f; }
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
private:
    bool dragging = false;
    float grab = 0;
    double tickAt = -10;
    bool inDetent = false;
};

/// The marks beside a console fader: where 0 dB is and the steps either side.
class Scale : public visage::Frame {
public:
    float cap = 26;
    void draw (visage::Canvas&) override;
};

/// A meter on the fader's scale. Console: segmented with a held peak line (ConsoleMeter). Cards: a bar from the bottom
/// (LevelBar). It redraws at display rate only while the meters are running.
class Meter : public visage::Frame {
public:
    enum class Look { segments, bar };
    Meter (Store& s, Look l) : store (s), look (l) {}
    std::function<float()> level;
    float cap = 26;
    void draw (visage::Canvas&) override;
private:
    Store& store;
    Look look;
    float hold = 0;
    double held = -10;
};

/// The level under a console fader, in figures.
class Readout : public visage::Frame {
public:
    std::function<std::string()> text;
    void draw (visage::Canvas&) override;
};

/// A slim horizontal slider that tracks the pointer from where it was grabbed (DesignSystem.swift Slide).
class Slide : public visage::Frame {
public:
    Gesture g;
    Range range { -1, 1 };
    bool log = false;
    std::function<Colour()> tint = [] { return Theme::accent(); };
    std::function<std::string (double)> label;
    std::function<void (const visage::MouseEvent&)> menu;
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
private:
    double unit (double v) const;
    double valueAt (double u) const;
    bool dragging = false;
    float grab = 0;
    static constexpr float knob = 12;
};

/// A pill-shaped button (DesignSystem.swift PillButtonStyle).
class Pill : public Control {
public:
    std::string label;
    std::optional<Icon> symbol;
    std::function<bool()> enabled = [] { return true; };
    void draw (visage::Canvas&) override;
    float preferred() const;
};

/// A small on/off switch, with its label to the right.
class Switch : public Control {
public:
    std::function<bool()> on = [] { return false; };
    std::string label;
    void draw (visage::Canvas&) override;
};

/// A right-click menu: entries, separators, headings and sub-menus, each entry with what it does.
class Menu {
public:
    Menu& item (const std::string& name, std::function<void()> action, bool enabled = true, bool ticked = false);
    Menu& heading (const std::string& name);
    Menu& separator();
    Menu& sub (const std::string& name, Menu menu);
    /// Opens at `at` in `source`'s coordinates.
    void show (visage::Frame* source, visage::Point at);
    bool empty() const { return entries.empty(); }
private:
    struct Entry { std::string name; std::function<void()> action; bool enabled = true, ticked = false, separator = false; std::vector<Entry> sub; };
    std::vector<Entry> entries;
    static visage::PopupMenu build (const std::vector<Entry>&, std::map<int, std::function<void()>>&, int& next);
};

} // namespace mt::mixer
