#include "Theme.h"

namespace mt {

static uint8_t byte (double v) { return (uint8_t) std::lround (clamp (v, 0.0, 1.0) * 255); }

Colour Colour::rgb (double r, double g, double b, double a) {
    return Colour ((uint32_t) byte (a) << 24 | (uint32_t) byte (r) << 16 | (uint32_t) byte (g) << 8 | byte (b));
}

Colour Colour::hsb (double h, double s, double v, double a) {
    h = std::fmod (h, 1.0); if (h < 0) h += 1;
    double c = v * s, x = c * (1 - std::abs (std::fmod (h * 6, 2.0) - 1)), m = v - c;
    double r = 0, g = 0, b = 0;
    switch ((int) (h * 6)) {
        case 0: r = c; g = x; break;
        case 1: r = x; g = c; break;
        case 2: g = c; b = x; break;
        case 3: g = x; b = c; break;
        case 4: r = x; b = c; break;
        default: r = c; b = x; break;
    }
    return rgb (r + m, g + m, b + m, a);
}

Colour Colour::opacity (double a) const { return Colour ((value & 0x00ffffffu) | (uint32_t) byte (alpha() * a) << 24); }

Colour Colour::mix (Colour o, double t) const {
    auto l = [t] (float a, float b) { return a + (b - a) * t; };
    return rgb (l (red(), o.red()), l (green(), o.green()), l (blue(), o.blue()), l (alpha(), o.alpha()));
}

const std::vector<Palette>& Palette::all() {
    using C = Colour;
    static const std::vector<Palette> v {
        { "ember", "Ember", "The original: near black and amber.", C::rgb (0.047, 0.047, 0.055), C::rgb (0.082, 0.082, 0.094), C::rgb (1.0, 0.62, 0.11),
          C::rgb (1.0, 0.36, 0.33), C::hex (0xffffff), { C::hex (0x3a2410), C::hex (0xff9e1c), C::hex (0x7a3b12) } },
        { "lily", "Lily", "Dusty mauve and cream, like pressed flowers.", C::hex (0x171216), C::hex (0x231b21), C::hex (0xd9a0c4), C::hex (0xe26a78), C::hex (0xfff4ea),
          { C::hex (0x5b3f52), C::hex (0xf1e6c8), C::hex (0x8d7fb0) }, 0.62f, false },
        { "moth", "Moth", "Teal dark, pale mint and a crimson wing.", C::hex (0x070e0f), C::hex (0x0f1a1b), C::hex (0xc9d5a6), C::hex (0xd0455f), C::hex (0xeafff5),
          { C::hex (0x1c4a48), C::hex (0xa8324a), C::hex (0xcfe6d6) }, 0.7f, true },
        { "bloom", "Bloom", "Navy and moss with a sand halftone.", C::hex (0x090d19), C::hex (0x111829), C::hex (0xd6c79a), C::hex (0xf07f6e), C::hex (0xfdf6e6),
          { C::hex (0x2c5a39), C::hex (0xdcc294), C::hex (0xe7a9a0) }, 0.72f, false },
        { "cloud", "Cloud", "Ink blue and bone, one colour and its shadow.", C::hex (0x06090f), C::hex (0x0e131f), C::hex (0xe4e0cc), C::hex (0xf0766a), C::hex (0xf4f3e6),
          { C::hex (0x1a2442), C::hex (0x8fa39c), C::hex (0xece6c9) }, 0.58f, true },
        { "iris", "Iris", "Oxblood and parchment, with a little olive.", C::hex (0x140a0c), C::hex (0x201114), C::hex (0xd0506a), C::hex (0xffb14a), C::hex (0xf6eedb),
          { C::hex (0x7a1f2b), C::hex (0xd8cfae), C::hex (0x76843f) }, 0.46f, false },
        { "seraph", "Seraph", "Black terminal, violet light, an orange rule.", C::hex (0x050308), C::hex (0x0e0a15), C::hex (0xcdb0ff), C::hex (0xff6a3d), C::hex (0xf3ecff),
          { C::hex (0xff6a3d), C::hex (0xc9a6ff), C::hex (0xff8fc7) }, 0.55f, false },
    };
    return v;
}

const Palette& Palette::named (const std::string& id) {
    for (auto& p : all()) if (p.id == id) return p;
    return all().front();
}

namespace Theme {
    static std::string currentId = "ember";
    static bool glassOn = false;
    static std::string controlLook = "gradient";

    const Palette& current() { return Palette::named (currentId); }
    void setCurrent (const std::string& id) { currentId = id; }
    bool glass() { return glassOn; }
    void setGlass (bool g) { glassOn = g; }
    std::string controls() { return controlLook; }
    void setControls (const std::string& c) { controlLook = c; }
}

Colour colour (TrackKind k) {
    switch (k) {
        case TrackKind::ambience: return Colour::rgb (0.25, 0.78, 0.74);
        case TrackKind::foley: return Colour::rgb (1.0, 0.62, 0.11);
        case TrackKind::fx: return Colour::rgb (0.69, 0.49, 1.0);
        case TrackKind::music: return Colour::rgb (1.0, 0.42, 0.62);
        case TrackKind::dialogue: return Colour::rgb (0.36, 0.66, 1.0);
    }
    return Colour::hex (0xffffff);
}

Colour colour (const Space& s) { return Colour::hsb (s.hue, 0.52, 0.86); }

bool Spring::step (double dt) {
    // SwiftUI's spring(response:dampingFraction:): stiffness from the response, damping as a fraction of critical.
    const double omega = 2 * pi / std::max (0.01, response);
    const double k = omega * omega, c = 2 * damping * omega;
    int n = std::max (1, (int) std::ceil (dt / (1.0 / 240)));   // sub-steps keep it stable at 60 Hz and below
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
