// The look every view asks for: a port of Themes.swift (palettes) and the top of DesignSystem.swift (metrics,
// kind colours, motion). Colours follow the chosen palette; read them through Theme:: every time you draw.
// Plain C++: the drawing layer turns a Colour into its own colour type with argb().
#pragma once
#include "Model/Model.h"
#include <array>

namespace mt {

/// 8-bit ARGB, the layout Visage takes directly (0xAARRGGBB).
struct Colour {
    uint32_t value = 0xff000000;
    constexpr Colour() = default;
    constexpr explicit Colour (uint32_t argb) : value (argb) {}
    static Colour rgb (double r, double g, double b, double a = 1);
    static Colour hex (uint32_t rgb) { return Colour (0xff000000u | rgb); }
    /// Hue, saturation and brightness all 0â€¦1, as SwiftUI's Color(hue:saturation:brightness:).
    static Colour hsb (double h, double s, double b, double a = 1);
    constexpr uint32_t argb() const { return value; }
    float alpha() const { return (float) (value >> 24) / 255.0f; }
    float red() const { return (float) ((value >> 16) & 0xff) / 255.0f; }
    float green() const { return (float) ((value >> 8) & 0xff) / 255.0f; }
    float blue() const { return (float) (value & 0xff) / 255.0f; }
    /// The same colour at this opacity (SwiftUI .opacity: multiplies the alpha it already has).
    Colour opacity (double a) const;
    /// Mixes towards another colour, t = 0â€¦1.
    Colour mix (Colour other, double t) const;
    bool operator== (const Colour&) const = default;
};

/// One look for the whole app: the dark it sits on, the colour it speaks in, and the three colours its backdrop moves through.
struct Palette {
    std::string id, name, about;
    Colour bg, panel, accent, danger, ink;
    std::array<Colour, 3> glow;
    float dim = 0.6f;       // how bright the picture behind the window is kept (bright pictures lower)
    bool pinTop = false;    // which edge the picture hangs from

    static const std::vector<Palette>& all();
    static const Palette& named (const std::string& id);
};

namespace Theme {
    const Palette& current();
    void setCurrent (const std::string& id);
    /// True while the theme has a picture behind the window: panels are then smoked glass.
    bool glass();
    void setGlass (bool);
    /// How sliders are coloured: "gradient" (the track's colour, fading in), "accent" or "classic".
    std::string controls();
    void setControls (const std::string&);
    /// The arrangement background choices (Theme.Look.tints): how much the lanes are tinted with the theme's dark,
    /// from see-through to solid. The chosen one is Store::arrangementTint().
    struct Tint { const char* name; double value; };
    inline constexpr std::array<Tint, 5> tints { { { "See-through", 0 }, { "Light Tint", 0.35 }, { "Medium Tint", 0.6 }, { "Dark", 0.85 }, { "Solid", 1 } } };

    inline Colour bg() { return current().bg; }
    /// With a picture hung behind the window the panels are smoked glass, so its movement reads through them.
    inline Colour panel() { return glass() ? current().panel.opacity (0.5) : current().panel; }
    inline Colour raised() { return current().ink.opacity (0.06); }
    inline Colour lane() { return current().ink.opacity (0.028); }
    inline Colour line() { return current().ink.opacity (0.08); }
    inline Colour primary() { return current().ink; }
    inline Colour secondary() { return current().ink.opacity (0.56); }
    inline Colour tertiary() { return current().ink.opacity (0.34); }
    inline Colour accent() { return current().accent; }
    inline Colour danger() { return current().danger; }
}

namespace Metrics {
    constexpr float header = 216, ruler = 24, film = 40, scene = 30, track = 62, lane = 56, inspector = 308;
}

Colour colour (TrackKind);
Colour colour (const Space&);

/// Springs, critically damped by default; bounce only for things the hand threw (DesignSystem.swift Motion).
/// Step it from the frame clock; it stops asking for frames once it has settled, so idle costs nothing.
struct Spring {
    double value = 0, velocity = 0, target = 0;
    double response = 0.34, damping = 1.0;
    /// Advances by dt seconds. Returns true while still moving.
    bool step (double dt);
    void snap (double v) { value = target = v; velocity = 0; }
    bool settled() const { return std::abs (value - target) < 1e-4 && std::abs (velocity) < 1e-3; }
    static Spring ui() { return {}; }
    static Spring quick() { Spring s; s.response = 0.22; return s; }
    static Spring thrown() { Spring s; s.response = 0.3; s.damping = 0.8; return s; }
};

} // namespace mt
