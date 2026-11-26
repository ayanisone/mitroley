// Small drawing pieces the timeline's parts share: colours and text, icons (the SF Symbols the Mac uses, drawn by hand),
// DesignSystem.swift's ChipToggle and Slide, menus, and the frame clock that runs only while something moves.
#pragma once

#include "UI/MainWindow.h"
#include <visage/ui.h>
#include <visage/widgets.h>
#include "TimelineEdits.h"

namespace mt::tl {

inline visage::Color white (float a) { return visage::Color (a, 1.0f, 1.0f, 1.0f); }
inline visage::Color black (float a) { return visage::Color (a, 0.0f, 0.0f, 0.0f); }
inline visage::Color gridColour (float a) { return vc (Colour::rgb (0.42, 0.72, 1.0, a)); }

/// The window's face at a size (Segoe UI Variable, the nearest to SF Pro).
const visage::Font& font (float size, bool semibold = false);
/// Width of a line of text in logical pixels.
float textWidth (const std::string&, float size, bool semibold = false);
/// The text cut to fit a width, with an ellipsis where it was cut.
std::string fitText (const std::string&, float size, bool semibold, float width);
/// One line of text, left, centre or right in a box, cut to fit the box's width.
void label (visage::Canvas&, const std::string&, float size, bool semibold, visage::Color, float x, float y, float w, float h,
            visage::Font::Justification = visage::Font::kLeft);

// MARK: - Icons

namespace Icon {
    enum Kind { wind, shoeprints, sparkles, musicNote, waveform, move3d, speakerSlash, repeat, warning, scissors, grid,
                chevron, xmark, plus, sliders, headphones };
    /// Draws an icon in a square box with its top left at (x, y), in the canvas's current colour.
    void draw (visage::Canvas&, Kind, float x, float y, float size, visage::Color);
    Kind of (TrackKind);
}

// MARK: - Controls

/// ChipToggle: a small square key (M, S), 22 × 20.
void chip (visage::Canvas&, float x, float y, const std::string& text, bool on, visage::Color tint);

/// Slide: a slim slider that tracks the pointer 1:1 from where it was grabbed. Double-click resets.
struct Slide {
    double lo = -48, hi = 12;
    bool log = false;
    visage::Color tint;
    std::optional<double> reset;
    std::function<std::string (double)> text;
    static constexpr float knob = 12;
    bool dragging = false;
    float grab = 0;

    double unit (double v) const;
    double value (double u) const;
    /// Draws in a box 18 tall; the value bubble rides under the knob while it is held.
    void draw (visage::Canvas&, float x, float y, float w, double v) const;
    /// Pointer down at px inside a box starting at x, w wide. Returns the new value.
    double press (float x, float w, double v, float px);
    double drag (float x, float w, float px) const;
    static std::string decibels (double v);
    static std::string side (double v);
};

// MARK: - Menus

/// A context menu in the window's own look, each item with what it does.
class Menu {
public:
    Menu();
    /// Items given a checked state get a tick column (Visage menus draw none of their own).
    Menu& item (const std::string& name, std::function<void()> action, bool enabled = true, std::optional<bool> checked = {});
    Menu& sub (const std::string& name, Menu sub, bool enabled = true);
    Menu& separator();
    bool empty() const { return menu.size() == 0; }
    /// Opens at a point in the source frame's coordinates.
    void show (visage::Frame* source, visage::Point at);
private:
    visage::PopupMenu menu;
    std::shared_ptr<std::vector<std::function<void()>>> actions;
};

/// The palette the timeline's menus and text boxes read (denser than Visage's defaults, in the theme's colours).
visage::Palette& timelinePalette();

// MARK: - Frame clock

/// Calls a step function about 60 times a second until it says it is done, then stops: a settled timeline costs nothing.
class Clock : public visage::EventTimer {
public:
    /// step (dt) returns true while it wants more frames.
    void run (std::function<bool (double)> step);
    void stop() { stopTimer(); }
    bool running() const { return isRunning(); }
private:
    void timerCallback() override;
    std::function<bool (double)> fn;
    double last = 0;
};

} // namespace mt::tl
