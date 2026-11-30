#include "Look.h"

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

namespace mt {

namespace {
const std::string& faceFile (bool semibold) {
    static const std::string regular = [] {
        for (auto f : { "C:/Windows/Fonts/SegUIVar.ttf", "C:/Windows/Fonts/segoeui.ttf" })
            if (std::filesystem::exists (f)) return std::string (f);
        return std::string();
    }();
    static const std::string bold = std::filesystem::exists ("C:/Windows/Fonts/seguisb.ttf") ? std::string ("C:/Windows/Fonts/seguisb.ttf") : regular;
    return semibold ? bold : regular;
}

std::u32string toU32 (const std::string& s) {
    std::u32string out;
    out.reserve (s.size());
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
}

visage::Font uiFont (float size, bool semibold) { return visage::Font (size, faceFile (semibold)); }

float textWidth (const std::string& text, float size, bool semibold) {
    // Measured at a scale of one, which is logical pixels.
    visage::Font f (size, faceFile (semibold), 1.0f);
    return f.stringWidth (toU32 (text));
}

void drawText (visage::Canvas& c, const std::string& text, float size, bool semibold, visage::Color colour, float x, float y, float w, float h,
               visage::Font::Justification j) {
    c.setColor (colour);
    c.text (text, uiFont (size, semibold), j, x, y, w, h);
}

std::vector<std::string> wrapText (const std::string& text, float size, float maxWidth, bool semibold) {
    std::vector<std::string> out;
    std::string line;
    for (auto& word : split (text, ' ')) {
        auto trial = line.empty() ? word : line + " " + word;
        if (! line.empty() && textWidth (trial, size, semibold) > maxWidth) { out.push_back (line); line = word; }
        else line = trial;
    }
    if (! line.empty()) out.push_back (line);
    return out;
}

void drawTracked (visage::Canvas& c, const std::string& text, float size, float tracking, visage::Color colour, float x, float y, float w, float h,
                  visage::Font::Justification j) {
    auto chars = toU32 (text);
    std::vector<float> widths;
    float total = 0;
    visage::Font measure (size, faceFile (true), 1.0f);
    for (auto ch : chars) { widths.push_back (measure.stringWidth (&ch, 1)); total += widths.back(); }
    total += tracking * (float) (chars.empty() ? 0 : chars.size() - 1);
    float cx = x;
    if (j & visage::Font::kRight) cx = x + w - total;
    else if (! (j & visage::Font::kLeft)) cx = x + (w - total) / 2;
    c.setColor (colour);
    auto font = uiFont (size, true);
    for (size_t i = 0; i < chars.size(); ++i) {
        std::u32string one (1, chars[i]);
        c.text (visage::String (one), font, visage::Font::kLeft, cx, y, widths[i] + 4, h);
        cx += widths[i] + tracking;
    }
}

// MARK: - Settings and motion

namespace Look {
    static Settings* prefs = nullptr;
    void init (Store& s) {
        prefs = &s.settings();
        // How sliders are drawn (Settings > Sliders; Themes.swift Look.controls).
        Theme::setControls (prefs->string ("controlLook", "gradient"));
    }
    Settings* settings() { return prefs; }
    static void* native = nullptr;
    void setNativeWindow (void* w) { native = w; }
    void* nativeWindow() { return native; }

    void styleTitleBar (void* w) {
#ifdef _WIN32
        auto hwnd = (HWND) w;
        if (! hwnd) return;
        BOOL dark = TRUE;
        DwmSetWindowAttribute (hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof (dark));
        const auto bg = Theme::bg();
        COLORREF caption = RGB ((int) (bg.red() * 255), (int) (bg.green() * 255), (int) (bg.blue() * 255));
        DwmSetWindowAttribute (hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof (caption));
        const auto ink = Theme::current().ink.opacity (0.56);
        auto mixed = [&] (float i, float b) { return (int) std::lround ((i * ink.alpha() + b * (1 - ink.alpha())) * 255); };
        COLORREF text = RGB (mixed (ink.red(), bg.red()), mixed (ink.green(), bg.green()), mixed (ink.blue(), bg.blue()));
        DwmSetWindowAttribute (hwnd, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof (text));
#endif
    }

    Motion chosenMotion() {
        auto v = prefs ? prefs->string ("motionLevel", "auto") : std::string ("auto");
        if (v == "smooth") return Motion::smooth;
        if (v == "light") return Motion::light;
        if (v == "still") return Motion::still;
        return Motion::automatic;
    }

    void setMotion (Motion m) {
        if (! prefs) return;
        const char* names[] = { "auto", "smooth", "light", "still" };
        prefs->set ("motionLevel", names[(int) m]);
        // Kept at once (Flag.swift Choice, 0d9310b): the tick, the picker and the backdrop change in the same moment.
        prefs->save();
    }

    Motion automaticMotion() {
#ifdef _WIN32
        static const bool modest = [] {
            SYSTEM_INFO si {};
            GetSystemInfo (&si);
            MEMORYSTATUSEX mem { sizeof (MEMORYSTATUSEX) };
            GlobalMemoryStatusEx (&mem);
            return si.dwNumberOfProcessors <= 4 || mem.ullTotalPhys <= 8ull * 1073741824ull;
        }();
        if (modest) return Motion::light;
        SYSTEM_POWER_STATUS ps {};
        if (GetSystemPowerStatus (&ps) && ps.ACLineStatus == 0) return Motion::light;   // on battery
#endif
        return Motion::smooth;
    }

    Motion motion() { auto c = chosenMotion(); return c == Motion::automatic ? automaticMotion() : c; }

    std::string title (Motion m) {
        switch (m) {
            case Motion::automatic: return "Automatic";
            case Motion::smooth: return "Smooth";
            case Motion::light: return "Light";
            case Motion::still: return "Still";
        }
        return {};
    }

    std::string about (Motion m) {
        switch (m) {
            case Motion::automatic: return "Smooth on power with room to spare. Light on battery, or on a computer with four cores or 8 GB or less.";
            case Motion::smooth: return "60 frames a second, whether or not momolay is in front.";
            case Motion::light: return "30 frames a second, the pointer does not stir it, and it rests when another app is in front.";
            case Motion::still: return "The picture hangs still. Nothing is redrawn.";
        }
        return {};
    }

    bool reduceMotion() {
#ifdef _WIN32
        BOOL on = TRUE;
        if (SystemParametersInfoW (SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return ! on;
#endif
        return false;
    }

    bool savingPower() {
#ifdef _WIN32
        SYSTEM_POWER_STATUS ps {};
        if (GetSystemPowerStatus (&ps)) return ps.SystemStatusFlag == 1;
#endif
        return false;
    }
}

// MARK: - Hints

Hints& Hints::shared() { static Hints h; return h; }

void Hints::set (const std::string& t) {
    if (t == current) return;
    current = t;
    auto copy = listeners;
    for (auto& [k, f] : copy) f();
}

void Hints::clear (const std::string& t) { if (current == t) set ({}); }

void Hints::attach (visage::Frame& f, std::function<std::string()> text) {
    auto shown = std::make_shared<std::string>();
    f.onMouseEnter() += [text, shown] (const visage::MouseEvent&) { *shown = text(); shared().set (*shown); };
    f.onMouseExit() += [shown] (const visage::MouseEvent&) { shared().clear (*shown); };
}

// MARK: - Frame clock

void FrameClock::kick() {
    if (isRunning()) return;
    last = nowSeconds();
    startTimer (1);   // checked once per display frame
}

void FrameClock::timerCallback() {
    double now = nowSeconds();
    double dt = std::clamp (now - last, 0.0, 0.1);
    last = now;
    if (! stepFn || ! stepFn (dt)) stopTimer();
}

} // namespace mt
