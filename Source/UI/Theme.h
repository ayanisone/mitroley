// The look every view asks for: a port of Themes.swift (palettes) and the top of DesignSystem.swift (metrics,
// kind colours, motion). Colours follow the chosen palette; read them through Theme:: every time you paint.
#pragma once
#include <JuceHeader.h>
#include "Model/Model.h"

namespace mt {

/// One look for the whole app: the dark it sits on, the colour it speaks in, and the three colours its backdrop moves through.
struct Palette {
    juce::String id, name, about;
    juce::Colour bg, panel, accent, danger, ink;
    std::array<juce::Colour, 3> glow;
    float dim = 0.6f;       // how bright the picture behind the window is kept
    bool pinTop = false;    // which edge the picture hangs from

    static const std::vector<Palette>& all();
    static const Palette& named (const juce::String& id);
};

namespace Theme {
    const Palette& current();
    void setCurrent (const juce::String& id);
    /// True while the theme has a picture behind the window: panels are then smoked glass.
    bool glass();
    void setGlass (bool);
    /// How sliders are coloured: "gradient", "accent" or "classic".
    juce::String controls();
    void setControls (const juce::String&);

    inline juce::Colour bg() { return current().bg; }
    inline juce::Colour panel() { return glass() ? current().panel.withAlpha (0.5f) : current().panel; }
    inline juce::Colour raised() { return current().ink.withAlpha (0.06f); }
    inline juce::Colour lane() { return current().ink.withAlpha (0.028f); }
    inline juce::Colour line() { return current().ink.withAlpha (0.08f); }
    inline juce::Colour primary() { return current().ink; }
    inline juce::Colour secondary() { return current().ink.withAlpha (0.56f); }
    inline juce::Colour tertiary() { return current().ink.withAlpha (0.34f); }
    inline juce::Colour accent() { return current().accent; }
    inline juce::Colour danger() { return current().danger; }

    /// System UI font at a point size and weight, the way SwiftUI's .system(size:weight:) reads on the Mac.
    juce::Font font (float size, bool semibold = false, bool bold = false);
    juce::Font mono (float size, bool semibold = false);
}

namespace Metrics {
    constexpr float header = 216, ruler = 24, film = 40, scene = 30, track = 62, lane = 56, inspector = 308;
}

juce::Colour colour (TrackKind);
juce::Colour colour (const Space&);

/// Springs, critically damped by default; bounce only for things the hand threw (DesignSystem.swift Motion).
/// Step it from a timer or vblank; it stops asking for frames once it has settled, so idle costs nothing.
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
