#include "Binaural.h"

namespace mt {

void Binaural::reset() {
    std::fill (std::begin (history), std::end (history), 0.0f);
    delay[0] = delay[1] = -1;
    shadowState[0] = shadowState[1] = 0;
    for (auto& s : shelfState) s[0] = s[1] = 0;
}

void Binaural::process (const float* mono, float* outL, float* outR, int frames, const Vec3& pos, float g0, float g1) {
    const double pi = BiquadCoefs::pi;
    // Direction from the listener; nothing there means straight ahead.
    double x = pos.x, y = pos.y, z = pos.z;
    double len = std::sqrt (x * x + y * y + z * z);
    if (len < 1e-6) { x = 0; y = 1; z = 0; len = 1; }
    x /= len; y /= len; z /= len;

    double target[2];
    for (int e = 0; e < 2; ++e) {
        // Angle between the sound and this ear's axis: 0 = straight at the ear.
        double theta = std::acos (std::clamp (e == 0 ? -x : x, -1.0, 1.0));
        // Brown & Duda: the head's shadow. alpha 2 (+6 dB) facing the ear, 0.1 (−20 dB) at 150°.
        const double alphaMin = 0.1, thetaMin = 150.0 / 180.0 * pi;
        double alpha = (1 + alphaMin / 2) + (1 - alphaMin / 2) * std::cos (theta / thetaMin * pi);
        double k = 2 * kRate * headRadius / (2 * sound);     // 2·fs·τ, τ = a / 2c
        double a0 = 1 + k;
        shadow[e] = { (1 + alpha * k) / a0, (1 - alpha * k) / a0, 0, (1 - k) / a0, 0 };
        // Woodworth's delay round a sphere, in samples, plus a common a/c so neither is negative.
        double t = theta < pi / 2 ? -std::cos (theta) : theta - pi / 2;
        target[e] = (headRadius / sound) * (t + 1) * kRate;
    }
    // Behind is duller, above is brighter.
    double shelfDb = -5 * std::max (0.0, -y) + 3 * std::max (0.0, z);
    shelf = BiquadCoefs::highShelf (4000, shelfDb);

    float* out[2] { outL, outR };
    for (int e = 0; e < 2; ++e) if (delay[e] < 0) delay[e] = (float) target[e];
    const float step = frames > 0 ? (g1 - g0) / (float) frames : 0;
    for (int n = 0; n < frames; ++n) {
        history[at] = mono[n];
        const float g = g0 + step * (float) n;
        for (int e = 0; e < 2; ++e) {
            delay[e] += ((float) target[e] - delay[e]) * 0.002f;
            float p = (float) at - delay[e];
            while (p < 0) p += ring;
            int i0 = (int) p;
            float f = p - (float) i0;
            int i1 = (i0 + 1) % ring;
            // Reading a little behind with linear interpolation.
            double v = history[i0] + (history[i1] - history[i0]) * f;
            auto& c = shadow[e];
            double s = c.b0 * v + shadowState[e];
            shadowState[e] = c.b1 * v - c.a1 * s;
            auto& st = shelfState[e];
            double h = shelf.b0 * s + st[0];
            st[0] = shelf.b1 * s - shelf.a1 * h + st[1];
            st[1] = shelf.b2 * s - shelf.a2 * h;
            out[e][n] += (float) h * g;
        }
        at = (at + 1) % ring;
    }
    for (int e = 0; e < 2; ++e) {
        if (std::abs (shadowState[e]) < 1e-20) shadowState[e] = 0;
        for (auto& s : shelfState[e]) if (std::abs (s) < 1e-20) s = 0;
    }
}

} // namespace mt
