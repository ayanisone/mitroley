#include "MixerCommon.h"
#include <cstdlib>

namespace mt::mixer {

visage::Gradient stops (std::initializer_list<std::pair<float, Colour>> list) {
    std::vector<std::pair<float, Colour>> s (list);
    return visage::Gradient::fromSampleFunction (48, [s] (float t) {
        if (t <= s.front().first) return vc (s.front().second);
        for (size_t i = 1; i < s.size(); ++i)
            if (t <= s[i].first) {
                float span = std::max (0.0001f, s[i].first - s[i - 1].first);
                return vc (s[i - 1].second.mix (s[i].second, (t - s[i - 1].first) / span));
            }
        return vc (s.back().second);
    });
}

// MARK: - Text

visage::Font face (float size, bool semibold) { return uiFont (size, semibold); }

namespace {
std::u32string utf32 (const std::string& s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        auto c = (unsigned char) s[i];
        char32_t cp = c;
        int n = 1;
        if (c >= 0xf0) { cp = c & 0x07; n = 4; }
        else if (c >= 0xe0) { cp = c & 0x0f; n = 3; }
        else if (c >= 0xc0) { cp = c & 0x1f; n = 2; }
        for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | ((unsigned char) s[i + k] & 0x3f);
        out.push_back (cp);
        i += n;
    }
    return out;
}
std::string utf8of (const std::u32string& s) {
    std::string out;
    for (char32_t c : s) {
        if (c < 0x80) out += (char) c;
        else if (c < 0x800) { out += (char) (0xc0 | (c >> 6)); out += (char) (0x80 | (c & 0x3f)); }
        else if (c < 0x10000) { out += (char) (0xe0 | (c >> 12)); out += (char) (0x80 | ((c >> 6) & 0x3f)); out += (char) (0x80 | (c & 0x3f)); }
        else { out += (char) (0xf0 | (c >> 18)); out += (char) (0x80 | ((c >> 12) & 0x3f)); out += (char) (0x80 | ((c >> 6) & 0x3f)); out += (char) (0x80 | (c & 0x3f)); }
    }
    return out;
}
}

float textWidth (const std::string& t, const visage::Font& f) {
    auto u = utf32 (t);
    return f.stringWidth (u.c_str(), (int) u.size());
}

std::string elide (const std::string& t, const visage::Font& f, float width) {
    if (width <= 0) return {};
    auto u = utf32 (t);
    if (f.stringWidth (u.c_str(), (int) u.size()) <= width) return t;
    std::u32string dots = U"…";
    while (! u.empty()) {
        u.pop_back();
        while (! u.empty() && u.back() == U' ') u.pop_back();
        auto v = u + dots;
        if (f.stringWidth (v.c_str(), (int) v.size()) <= width) return utf8of (v);
    }
    return {};
}

void drawText (visage::Canvas& c, const std::string& s, const visage::Font& f, visage::Font::Justification j, float x, float y, float w, float h) {
    if (s.empty() || w <= 0 || h <= 0) return;
    c.text (visage::String (s), f, j, x, y, w, h);
}

std::vector<std::string> wrap (const std::string& s, const visage::Font& f, float width) {
    std::vector<std::string> lines;
    std::string line, word;
    auto flush = [&] {
        if (word.empty()) return;
        std::string next = line.empty() ? word : line + " " + word;
        if (! line.empty() && textWidth (next, f) > width) { lines.push_back (line); line = word; }
        else line = next;
        word.clear();
    };
    for (char ch : s) {
        if (ch == ' ') flush();
        else if (ch == '\n') { flush(); lines.push_back (line); line.clear(); }
        else word += ch;
    }
    flush();
    if (! line.empty()) lines.push_back (line);
    return lines;
}

float paragraph (visage::Canvas& c, const std::string& s, const visage::Font& f, float x, float y, float width, float lh) {
    auto lines = wrap (s, f, width);
    for (size_t i = 0; i < lines.size(); ++i) drawText (c, lines[i], f, visage::Font::kLeft, x, y + (float) i * lh, width + 4, lh);
    return (float) lines.size() * lh;
}

// MARK: - Numbers

std::string decibels (double v) { return v <= -47.95 ? "Off" : fmt ("%+.1f dB", v); }

std::string side (double v) {
    int n = (int) std::lround (std::abs (v) * 100);
    return n == 0 ? "Centre" : (v < 0 ? "L " : "R ") + std::to_string (n);
}

std::optional<double> parseNumber (std::string s) {
    std::string t;
    for (size_t i = 0; i < s.size(); ++i) {
        // U+2212, the minus sign, is three bytes in UTF-8.
        if (s.compare (i, 3, "\xe2\x88\x92") == 0) { t += '-'; i += 2; continue; }
        char c = s[i] == ',' ? '.' : s[i];
        if (std::string ("0123456789.-+").find (c) != std::string::npos) t += c;
    }
    if (t.empty()) return {};
    try { return std::stod (t); } catch (...) { return {}; }
}

double faderUnit (double db) {
    double d = clamp (db, -48.0, 12.0);
    return d >= -12 ? 0.5 + (d + 12) / 24 * 0.5 : (d + 48) / 36 * 0.5;
}

double faderDb (double u) {
    double c = clamp (u, 0.0, 1.0);
    return c >= 0.5 ? -12 + (c - 0.5) / 0.5 * 24 : -48 + c / 0.5 * 36;
}

// MARK: - Settings

std::string style (Store& s) { return s.settings().string ("mixerStyle", "console") == "classic" ? "classic" : "console"; }
void setStyle (Store& s, const std::string& v) { s.settings().set ("mixerStyle", v); s.settings().save(); }
int cableShape (Store& s) { return (int) s.settings().number ("cableShape", 0) == 2 ? 2 : 0; }   // the taut shape is gone
int cableLook (Store& s) { return clamp ((int) s.settings().number ("cableLook", 0), 0, 2); }
void setCableShape (Store& s, int v) { s.settings().set ("cableShape", v); s.settings().save(); }
void setCableLook (Store& s, int v) { s.settings().set ("cableLook", v); s.settings().save(); }

// MARK: - Meters

bool Meters::fake() {
    static const bool on = [] {
        char* v = nullptr;
        size_t n = 0;
        bool yes = _dupenv_s (&v, &n, "MOMOLAY_FAKE_METERS") == 0 && v != nullptr && std::string (v) != "0" && *v != 0;
        free (v);
        return yes;
    }();
    return on;
}

bool Meters::running() { return fake() || store.engine().isPlaying(); }

void Meters::poll() {
    double now = nowSeconds();
    if (now - last < 0.008) return;
    double dt = last == 0 ? 0 : std::min (0.1, now - last);
    last = now;
    // A meter falls about 26 dB a second once the sound stops, as a console's does.
    float fall = (float) std::pow (10.0, -26.0 * dt / 20);
    auto settle = [&] (float& held, float peak) { held = std::max (peak, held * fall); if (held < 0.00002f) held = 0; };
    const auto& p = store.project;
    if (fake()) {
        // Made up: each track breathes at its own pace around its fader level, now and then a peak.
        float sum = 0;
        for (size_t i = 0; i < p.tracks.size(); ++i) {
            const auto& t = p.tracks[i];
            double phase = now * (0.7 + 0.37 * (double) i) + (double) i * 1.3;
            double wave = 0.5 + 0.5 * std::sin (phase) * std::sin (phase * 0.31 + 2);
            double jitter = std::fmod (std::sin (now * 91.7 + (double) i * 12.9898) * 43758.5453, 1.0);
            double db = -30 + 24 * wave + 6 * std::abs (jitter) + t.volume;
            float peak = t.mute ? 0.0f : (float) dbToLinear (std::min (2.0, db));
            settle (levels[t.id], peak);
            sum += levels[t.id] * 0.4f;
        }
        float m = (float) std::min (1.2, (double) sum * dbToLinear (p.masterVolume.value_or (0)));
        settle (masterL, m * 0.97f);
        settle (masterR, m);
        return;
    }
    auto& e = store.engine();
    for (const auto& t : p.tracks) { auto m = e.trackMeter (t.id); settle (levels[t.id], std::max (m.peakL, m.peakR)); }
    auto m = e.masterMeter();
    settle (masterL, m.peakL);
    settle (masterR, m.peakR);
}

float Meters::track (const Uuid& id) {
    poll();
    auto it = levels.find (id);
    return it == levels.end() ? 0.0f : it->second;
}

float Meters::master (int s) { poll(); return s == 0 ? masterL : masterR; }

Meters& meters (Store& s) {
    static std::map<Store*, std::unique_ptr<Meters>> all;
    auto& m = all[&s];
    if (! m) m = std::make_unique<Meters> (s);
    return *m;
}

// MARK: - Drawing

visage::Path arcPath (float cx, float cy, float r, float fromDeg, float toDeg) {
    visage::Path p;
    int n = std::max (2, (int) std::ceil (std::abs (toDeg - fromDeg) / 4));
    for (int i = 0; i <= n; ++i) {
        float a = (fromDeg + (toDeg - fromDeg) * (float) i / (float) n) * (float) pi / 180;
        float x = cx + std::cos (a) * r, y = cy + std::sin (a) * r;
        if (i == 0) p.moveTo (x, y); else p.lineTo (x, y);
    }
    return p;
}

void strokePath (visage::Canvas& c, const visage::Path& p, float width, std::vector<float> dash, bool roundCaps) {
    if (p.numPoints() == 0) return;
    auto stroked = p.stroke (width, visage::Path::Join::Round, roundCaps ? visage::Path::EndCap::Round : visage::Path::EndCap::Butt, std::move (dash));
    c.fill (stroked);
}

void icon (visage::Canvas& c, Icon which, float cx, float cy, float s, Colour col) {
    c.setColor (vc (col));
    float u = s / 10;   // the icons are drawn on a 10 by 10 grid
    auto line = [&] (float x0, float y0, float x1, float y1, float w = 1.2f) { c.segment (cx + x0 * u, cy + y0 * u, cx + x1 * u, cy + y1 * u, w * std::max (1.0f, u), true); };
    switch (which) {
        case Icon::plus:
            line (-3.5f, 0, 3.5f, 0, 1.4f); line (0, -3.5f, 0, 3.5f, 1.4f);
            break;
        case Icon::duck:   // arrow.down.to.line.compact
            line (0, -4, 0, 1.4f);
            line (-2.4f, -1, 0, 1.6f);
            line (2.4f, -1, 0, 1.6f);
            line (-3.6f, 4, 3.6f, 4);
            break;
        case Icon::cube:
        case Icon::cubeFill: {
            visage::Path p;
            p.moveTo (cx, cy - 4.6f * u); p.lineTo (cx + 4 * u, cy - 2.4f * u); p.lineTo (cx + 4 * u, cy + 2.4f * u);
            p.lineTo (cx, cy + 4.6f * u); p.lineTo (cx - 4 * u, cy + 2.4f * u); p.lineTo (cx - 4 * u, cy - 2.4f * u); p.close();
            if (which == Icon::cubeFill) c.fill (p);
            else strokePath (c, p, 0.9f * std::max (1.0f, u));
            c.setColor (vc (which == Icon::cubeFill ? black (0.45) : col));
            line (-4, -2.4f, 0, -0.2f, 0.8f); line (4, -2.4f, 0, -0.2f, 0.8f); line (0, -0.2f, 0, 4.6f, 0.8f);
            break;
        }
        case Icon::merge:   // arrow.triangle.merge
            line (-3.5f, 4, -3.5f, 0.5f); line (3.5f, 4, 3.5f, 0.5f);
            line (-3.5f, 0.5f, 0, -2.2f); line (3.5f, 0.5f, 0, -2.2f);
            line (0, -2.2f, 0, -4.5f);
            line (-1.8f, -2.9f, 0, -4.7f); line (1.8f, -2.9f, 0, -4.7f);
            break;
        case Icon::ellipsis:
            for (float x : { -3.2f, 0.0f, 3.2f }) dot (c, cx + x * u, cy, 0.95f * std::max (1.0f, u));
            break;
        case Icon::arrowRight:
            line (-3.5f, 0, 3.5f, 0); line (1, -2.6f, 3.6f, 0); line (1, 2.6f, 3.6f, 0);
            break;
        case Icon::wand:
            line (-4, 4, 1.5f, -1.5f, 1.4f);
            line (3, -4.5f, 3, -2.5f, 0.9f); line (2, -3.5f, 4, -3.5f, 0.9f);
            line (4.4f, 0.4f, 4.4f, 1.8f, 0.8f); line (3.7f, 1.1f, 5.1f, 1.1f, 0.8f);
            break;
        case Icon::sliders:
            line (-4, -2.5f, 4, -2.5f, 0.9f); line (-4, 2.5f, 4, 2.5f, 0.9f);
            dot (c, cx - 1.5f * u, cy - 2.5f * u, 1.6f * u); dot (c, cx + 1.8f * u, cy + 2.5f * u, 1.6f * u);
            break;
        case Icon::levels:
            for (int i = 0; i < 3; ++i) line (-3 + 3.0f * (float) i, 4, -3 + 3.0f * (float) i, 4 - 3.0f * (float) (i + 1) + 1, 1.4f);
            break;
    }
}

void keyFace (visage::Canvas& c, float x, float y, float w, float h, const std::string& label, std::optional<Icon> sym, bool on, Colour tint, bool pressed) {
    if (pressed) { x += w * 0.02f; y += h * 0.02f; w *= 0.96f; h *= 0.96f; }
    float o = pressed ? 0.75f : 1.0f;
    if (on) c.setColor (vertical (tint.opacity (o), tint.opacity (0.78 * o)));
    else c.setColor (vc (black (0.32 * o)));
    c.roundedRectangle (x, y, w, h, 3);
    c.setColor (vc (white (on ? 0.25 : 0.08)));
    c.roundedRectangleBorder (x, y, w, h, 3, 0.5f);
    Colour ink = on ? black (0.85) : Theme::secondary().opacity (o);
    if (sym) icon (c, *sym, x + w / 2, y + h / 2, 8, ink);
    else {
        c.setColor (vc (ink));
        drawText (c, label, face (8.5f, true), visage::Font::kCenter, x, y, w, h);
    }
}

void bubble (visage::Canvas& c, const std::string& s, float cx, float top) {
    auto f = face (10.5f, true);
    float w = textWidth (s, f) + 12, h = 17;
    float x = cx - w / 2;
    c.setColor (vc (black (0.45)));
    c.roundedRectangleShadow (x, top + 2, w, h, h / 2, 8);
    c.setColor (vc (grey (0.16)));
    c.roundedRectangle (x, top, w, h, h / 2);
    c.setColor (vc (white (0.14)));
    c.roundedRectangleBorder (x, top, w, h, h / 2, 0.5f);
    c.setColor (vc (white (1)));
    drawText (c, s, f, visage::Font::kCenter, x, top, w, h);
}

Host* host (const visage::Frame* f) {
    for (auto* p = f; p != nullptr; p = p->parent())
        if (auto* h = dynamic_cast<Host*> (const_cast<visage::Frame*> (p))) return h;
    return nullptr;
}

visage::Bounds translate (const visage::Frame* from, visage::Bounds b, const visage::Frame* to) {
    auto a = from->positionInWindow(), t = to->positionInWindow();
    return { b.x() + a.x - t.x, b.y() + a.y - t.y, b.width(), b.height() };
}

} // namespace mt::mixer
