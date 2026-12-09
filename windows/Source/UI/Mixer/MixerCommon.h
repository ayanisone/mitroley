// What every part of the mixer shares: colours, faces, number formats, the fader's travel, the settings it keeps,
// the meters (read once per frame from the engine, or a made-up source to see them move) and small drawing helpers.
// A port of the shared bits of Console.swift, Mixer.swift and DesignSystem.swift (Slide.decibels, Slide.side).
#pragma once

#include "Store.h"
#include "UI/MainWindow.h"
#include <visage/ui.h>

namespace mt::mixer {

// MARK: - Colours

inline Colour white (double a) { return Colour::rgb (1, 1, 1, a); }
inline Colour black (double a) { return Colour::rgb (0, 0, 0, a); }
inline Colour grey (double w, double a = 1) { return Colour::rgb (w, w, w, a); }
/// Console.swift's ConsoleMetrics.green and .amber: the meter's colours below the top.
inline Colour green() { return Colour::rgb (0.36, 0.80, 0.56); }
inline Colour amber() { return Colour::rgb (0.94, 0.74, 0.32); }
/// Mixer.swift's LevelBar green.
inline Colour cardGreen() { return Colour::rgb (0.3, 0.85, 0.5); }
/// What a bus is drawn in.
inline Colour busColour() { return grey (0.78); }
inline visage::Brush solid (Colour c) { return visage::Brush::solid (vc (c)); }
inline visage::Brush vertical (Colour top, Colour bottom) { return visage::Brush::vertical (vc (top), vc (bottom)); }
inline visage::Brush horizontal (Colour left, Colour right) { return visage::Brush::horizontal (vc (left), vc (right)); }
inline visage::Brush linear (Colour a, Colour b, visage::Point from, visage::Point to) { return visage::Brush::linear (vc (a), vc (b), from, to); }
/// A gradient through several stops, as SwiftUI's Gradient(stops:).
visage::Gradient stops (std::initializer_list<std::pair<float, Colour>>);

// MARK: - Text

/// Medium and semibold faces of the window's font, sized in points.
visage::Font face (float size, bool semibold = false);
/// Cuts text with an ellipsis so it fits in `width`.
std::string elide (const std::string& text, const visage::Font&, float width);
float textWidth (const std::string& text, const visage::Font&);
void drawText (visage::Canvas&, const std::string&, const visage::Font&, visage::Font::Justification, float x, float y, float w, float h);
/// Breaks text into lines that fit `width`, at spaces.
std::vector<std::string> wrap (const std::string& text, const visage::Font&, float width);
/// Draws wrapped text from (x, y), left aligned. Returns the height it took.
float paragraph (visage::Canvas&, const std::string&, const visage::Font&, float x, float y, float width, float lineHeight);
inline float paragraphHeight (const std::string& s, const visage::Font& f, float width, float lineHeight) { return (float) wrap (s, f, width).size() * lineHeight; }

// MARK: - Numbers

/// "Off" at the bottom of the fader, else "+1.5 dB".
std::string decibels (double v);
/// "Centre", "L 30", "R 30".
std::string side (double v);
/// Typed numbers: commas for points, the minus sign, stray letters. Empty when no number is there.
std::optional<double> parseNumber (std::string);

/// The long-throw fader's travel (ConsoleFader.unit/db): half of it covers -12 to +12 dB, the rest -48 to -12.
double faderUnit (double db);
double faderDb (double u);
/// The 0 dB detent: inside this many dB of 0 the fader holds at 0.
constexpr double detent = 0.45;

// MARK: - Settings kept between launches

std::string style (Store&);                       // "console" (default) or "classic"
void setStyle (Store&, const std::string&);
int cableShape (Store&);                          // 0 hanging, 2 stepped
int cableLook (Store&);                           // 0 fading, 1 dotted, 2 flat colour
void setCableShape (Store&, int);
void setCableLook (Store&, int);

// MARK: - Meters

/// Levels for the meters, read from the engine once per frame however many meters show them, with a short fall so a
/// meter never flickers between reads. MOMOLAY_FAKE_METERS=1 in the environment turns on a made-up source instead,
/// so the meters can be seen moving while the engine is silent; it is off by default.
class Meters {
public:
    explicit Meters (Store& s) : store (s) {}
    /// True while the meters need redrawing at display rate: playing, or the made-up source is on.
    bool running();
    float track (const Uuid&);
    float master (int side);
    /// Reads the engine (at most once every few milliseconds).
    void poll();
    static bool fake();

private:
    Store& store;
    double last = 0;
    std::map<Uuid, float> levels;
    float masterL = 0, masterR = 0;
};
Meters& meters (Store&);

// MARK: - Drawing

/// A circle by its centre.
inline void dot (visage::Canvas& c, float cx, float cy, float r) { c.circle (cx - r, cy - r, r * 2); }
/// An arc between two angles in degrees, SwiftUI's convention: 0 points right, angles grow clockwise.
visage::Path arcPath (float cx, float cy, float r, float fromDeg, float toDeg);
void strokePath (visage::Canvas&, const visage::Path&, float width, std::vector<float> dash = {}, bool roundCaps = true);

/// Small icons drawn in lines, in the current colour, centred in a box (SF Symbols the mixer uses).
enum class Icon { plus, duck, cube, cubeFill, merge, ellipsis, arrowRight, wand, sliders, levels };
void icon (visage::Canvas&, Icon, float cx, float cy, float size, Colour);

/// The face of a small console key (Console.swift KeyFace): quiet when off, filled with its colour when on.
void keyFace (visage::Canvas&, float x, float y, float w, float h, const std::string& label, std::optional<Icon>, bool on, Colour tint, bool pressed);

/// A value riding under a control while it is dragged: a dark capsule with white figures.
void bubble (visage::Canvas&, const std::string& text, float cx, float top);

/// The mixer's root frame. Controls find it through their parents to show a value bubble over everything (their own
/// frames clip what they draw) and to open popovers.
class Host {
public:
    virtual ~Host() = default;
    /// Shows `text` centred under `at`, a point in `from`'s own coordinates. Empty text hides it.
    virtual void showBubble (const visage::Frame* from, const std::string& text, visage::Point at) = 0;
    /// Opens a panel next to `anchor` (a rectangle in `from`'s coordinates). The host owns it until it closes.
    virtual void popover (const visage::Frame* from, visage::Bounds anchor, std::unique_ptr<visage::Frame> panel) = 0;
    virtual void closePopover() = 0;
    /// A one-line question in a small panel next to `anchor` (Mixer.swift Ask.text): calls `answer` with the trimmed
    /// text when it is confirmed, never when it is cancelled or left empty.
    virtual void ask (const visage::Frame* from, visage::Bounds anchor, const std::string& title, const std::string& info,
                      const std::string& value, std::function<void (std::string)> answer) = 0;
};
Host* host (const visage::Frame*);
/// Where `b` (in `from`'s coordinates) is in `to`'s coordinates.
visage::Bounds translate (const visage::Frame* from, visage::Bounds b, const visage::Frame* to);

} // namespace mt::mixer
