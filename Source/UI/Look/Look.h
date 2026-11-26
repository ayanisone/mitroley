// The shared look: colours turned into Visage's, the window's text face, hints, motion levels and the small
// drawing helpers every view uses. A port of the top of DesignSystem.swift and the hint part of Themes.swift.
#pragma once
#include <visage/app.h>
#include <visage/ui.h>
#include "Store.h"
#include "UI/Theme.h"

namespace mt {

/// Turns a theme colour into Visage's.
inline visage::Color vc (Colour c) { return visage::Color (c.argb()); }
/// White (or black) at an opacity, the way SwiftUI writes Color.white.opacity(a).
inline visage::Color white (float a) { return visage::Color (a, 1.0f, 1.0f, 1.0f); }
inline visage::Color black (float a) { return visage::Color (a, 0.0f, 0.0f, 0.0f); }
inline visage::Color grey (float level, float a = 1) { return visage::Color (a, level, level, level); }

/// The window's text face: Segoe UI Variable (Windows 11's system face, the nearest to SF Pro), else Segoe UI.
/// Its figures are all one width, so time and numbers do not jitter.
visage::Font uiFont (float size, bool semibold = false);
/// How wide a line of text is, in logical pixels.
float textWidth (const std::string& text, float size, bool semibold = false);

/// Text drawn on one line, vertically centred in the box.
void drawText (visage::Canvas&, const std::string& text, float size, bool semibold, visage::Color, float x, float y, float w, float h,
               visage::Font::Justification = visage::Font::kLeft);
/// Breaks text into lines no wider than maxWidth, at spaces.
std::vector<std::string> wrapText (const std::string& text, float size, float maxWidth, bool semibold = false);
/// Small capitals with a little tracking (SectionTitle, LUFS under the meter).
void drawTracked (visage::Canvas&, const std::string& text, float size, float tracking, visage::Color, float x, float y, float w, float h,
                  visage::Font::Justification = visage::Font::kLeft);

namespace Look {
    /// Gives the look the settings it keeps (motion level, hint box, pointer on the backdrop).
    void init (Store&);
    Settings* settings();
    /// The main window's native handle (an HWND on Windows), once it is shown. Set by MainWindow.
    void setNativeWindow (void*);
    void* nativeWindow();
    /// A dark title bar in the theme's own dark, so a window reads as one piece.
    void styleTitleBar (void* nativeWindow);

    /// How much the backdrop moves (Flag.swift MotionLevel).
    enum class Motion { automatic, smooth, light, still };
    Motion chosenMotion();
    void setMotion (Motion);
    /// What Automatic comes to on this machine, right now: light on battery or on a machine with four cores or 8 GB or less.
    Motion automaticMotion();
    /// The level in force.
    Motion motion();
    std::string title (Motion);
    std::string about (Motion);

    /// Windows' "Animation effects" switch, read as the Mac's Reduce Motion.
    bool reduceMotion();
    /// True while the machine asks for power to be saved (battery saver), when the backdrop rests.
    bool savingPower();
}

/// What the pointer is resting on, in words. One small box in the corner shows it (Themes.swift Hints).
class Hints {
public:
    static Hints& shared();
    const std::string& text() const { return current; }
    void set (const std::string& t);
    /// Clears the hint only if it is still this one, so moving from one control to the next never blanks it.
    void clear (const std::string& t);
    int listen (std::function<void()> f) { listeners[next] = std::move (f); return next++; }
    void unlisten (int token) { listeners.erase (token); }

    /// Shows these words while the pointer is over the frame (SwiftUI's .hint).
    static void attach (visage::Frame&, std::function<std::string()> text);
    static void attach (visage::Frame& f, const std::string& text) { attach (f, [text] { return text; }); }

private:
    std::string current;
    std::map<int, std::function<void()>> listeners;
    int next = 1;
};

/// A clock that only runs while something moves: views kick it when they start animating and it stops itself
/// when every client says it has settled, so an idle window costs nothing.
class FrameClock : public visage::EventTimer {
public:
    explicit FrameClock (std::function<bool (double dt)> step) : stepFn (std::move (step)) {}
    ~FrameClock() override { stopTimer(); }
    /// Starts ticking (every display frame) if it is not already.
    void kick();
    void stop() { stopTimer(); }
    bool running() const { return isRunning(); }
    void timerCallback() override;

private:
    std::function<bool (double)> stepFn;
    double last = 0;
};

} // namespace mt
