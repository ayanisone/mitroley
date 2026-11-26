#include "Theme.h"

namespace mt {

static juce::Colour hex (juce::uint32 h) { return juce::Colour (0xff000000 | h); }
static juce::Colour rgb (double r, double g, double b) { return juce::Colour::fromFloatRGBA ((float) r, (float) g, (float) b, 1.0f); }

const std::vector<Palette>& Palette::all() {
    static const std::vector<Palette> v {
        { "ember", "Ember", "The original: near black and amber.", rgb (0.047, 0.047, 0.055), rgb (0.082, 0.082, 0.094), rgb (1.0, 0.62, 0.11),
          rgb (1.0, 0.36, 0.33), juce::Colours::white, { hex (0x3a2410), hex (0xff9e1c), hex (0x7a3b12) } },
        { "lily", "Lily", "Dusty mauve and cream, like pressed flowers.", hex (0x171216), hex (0x231b21), hex (0xd9a0c4), hex (0xe26a78), hex (0xfff4ea),
          { hex (0x5b3f52), hex (0xf1e6c8), hex (0x8d7fb0) }, 0.62f, false },
        { "moth", "Moth", "Teal dark, pale mint and a crimson wing.", hex (0x070e0f), hex (0x0f1a1b), hex (0xc9d5a6), hex (0xd0455f), hex (0xeafff5),
          { hex (0x1c4a48), hex (0xa8324a), hex (0xcfe6d6) }, 0.7f, true },
        { "bloom", "Bloom", "Navy and moss with a sand halftone.", hex (0x090d19), hex (0x111829), hex (0xd6c79a), hex (0xf07f6e), hex (0xfdf6e6),
          { hex (0x2c5a39), hex (0xdcc294), hex (0xe7a9a0) }, 0.72f, false },
        { "cloud", "Cloud", "Ink blue and bone, one colour and its shadow.", hex (0x06090f), hex (0x0e131f), hex (0xe4e0cc), hex (0xf0766a), hex (0xf4f3e6),
          { hex (0x1a2442), hex (0x8fa39c), hex (0xece6c9) }, 0.58f, true },
        { "iris", "Iris", "Oxblood and parchment, with a little olive.", hex (0x140a0c), hex (0x201114), hex (0xd0506a), hex (0xffb14a), hex (0xf6eedb),
          { hex (0x7a1f2b), hex (0xd8cfae), hex (0x76843f) }, 0.46f, false },
        { "seraph", "Seraph", "Black terminal, violet light, an orange rule.", hex (0x050308), hex (0x0e0a15), hex (0xcdb0ff), hex (0xff6a3d), hex (0xf3ecff),
          { hex (0xff6a3d), hex (0xc9a6ff), hex (0xff8fc7) }, 0.55f, false },
    };
    return v;
}

const Palette& Palette::named (const juce::String& id) {
    for (auto& p : all()) if (p.id == id) return p;
    return all().front();
}

namespace Theme {
    static juce::String currentId = "ember";
    static bool glassOn = false;
    static juce::String controlLook = "gradient";

    const Palette& current() { return Palette::named (currentId); }
    void setCurrent (const juce::String& id) { currentId = id; }
    bool glass() { return glassOn; }
    void setGlass (bool g) { glassOn = g; }
    juce::String controls() { return controlLook; }
    void setControls (const juce::String& c) { controlLook = c; }

    juce::Font font (float size, bool semibold, bool bold) {
        // Segoe UI Variable is Windows 11's system face, the nearest match to SF Pro.
        static const juce::String face = juce::Font::findAllTypefaceNames().contains ("Segoe UI Variable Text") ? "Segoe UI Variable Text" : "Segoe UI";
        juce::String style = bold ? "Bold" : (semibold ? "Semibold" : "Regular");
        return juce::Font (juce::FontOptions (face, style, size * 1.0f));
    }
    juce::Font mono (float size, bool semibold) {
        return juce::Font (juce::FontOptions ("Cascadia Mono", semibold ? "SemiBold" : "Regular", size));
    }
}

juce::Colour colour (TrackKind k) {
    switch (k) {
        case TrackKind::ambience: return rgb (0.25, 0.78, 0.74);
        case TrackKind::foley: return rgb (1.0, 0.62, 0.11);
        case TrackKind::fx: return rgb (0.69, 0.49, 1.0);
        case TrackKind::music: return rgb (1.0, 0.42, 0.62);
        case TrackKind::dialogue: return rgb (0.36, 0.66, 1.0);
    }
    return juce::Colours::white;
}

juce::Colour colour (const Space& s) { return juce::Colour::fromHSV ((float) s.hue, 0.52f, 0.86f, 1.0f); }

bool Spring::step (double dt) {
    // Critically damped (damping 1) or under-damped spring with SwiftUI's response/dampingFraction parameterisation.
    const double omega = 2 * juce::MathConstants<double>::pi / std::max (0.01, response);
    const double k = omega * omega, c = 2 * damping * omega;
    // Sub-step for stability at 60 Hz and below.
    int n = std::max (1, (int) std::ceil (dt / (1.0 / 240)));
    double h = dt / n;
    for (int i = 0; i < n; ++i) {
        double a = -k * (value - target) - c * velocity;
        velocity += a * h;
        value += velocity * h;
    }
    if (settled()) { value = target; velocity = 0; return false; }
    return true;
}

} // namespace mt
