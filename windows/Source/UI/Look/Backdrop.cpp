#include "Backdrop.h"
#include "Vitals.h"
#include "embedded/momolay_shaders.h"

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

namespace mt {

namespace {

#ifdef _WIN32
/// True when the window cannot be seen: minimised, hidden, or another window lies over all of it.
bool windowHidden (HWND hwnd) {
    if (! hwnd) return false;
    HWND root = GetAncestor (hwnd, GA_ROOT);
    if (! IsWindowVisible (root) || IsIconic (root)) return true;
    RECT mine {};
    if (! GetWindowRect (root, &mine)) return false;
    // Walk the windows above ours: one that is shown, not see-through and covers the whole of ours hides it.
    for (HWND w = GetWindow (root, GW_HWNDPREV); w; w = GetWindow (w, GW_HWNDPREV)) {
        if (! IsWindowVisible (w) || IsIconic (w)) continue;
        BOOL cloaked = FALSE;
        if (SUCCEEDED (DwmGetWindowAttribute (w, DWMWA_CLOAKED, &cloaked, sizeof (cloaked))) && cloaked) continue;
        auto ex = GetWindowLongPtrW (w, GWL_EXSTYLE);
        if (ex & (WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) continue;
        RECT r {};
        if (FAILED (DwmGetWindowAttribute (w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof (r))) && ! GetWindowRect (w, &r)) continue;
        if (r.left <= mine.left + 8 && r.top <= mine.top + 8 && r.right >= mine.right - 8 && r.bottom >= mine.bottom - 8) return true;
    }
    return false;
}

bool appInFront (HWND hwnd) {
    HWND fg = GetForegroundWindow();
    if (! fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId (fg, &pid);
    return pid == GetCurrentProcessId() || GetAncestor (fg, GA_ROOT) == GetAncestor (hwnd, GA_ROOT);
}
#endif

}

// MARK: - One flag

/// One theme's picture as a frame of its own, with the flag shader as its post effect. The frame holds the part of
/// the picture the window shows, cover-fitted and centred, plus room on each side for the cloth to pull in.
class Backdrop::Flag : public visage::Frame {
public:
    /// soft: the copy drawn only behind the panels, from a picture already out of focus (the Metal shader reads a
    /// small mip level there), held darker, without grain.
    Flag (std::shared_ptr<const Pictures::Rgba> p, const Palette& theme, float phaseIn, bool softIn)
        : picture (std::move (p)), effect (shaders::vs_flag, shaders::fs_flag), phase (phaseIn), soft (softIn) {
        dim = theme.dim * 0.78f;   // held a little darker than in the QC Reel: controls sit straight on it
        pinTop = theme.pinTop;
        setIgnoresMouseEvents (true, false);
        setPostEffect (&effect);
    }

    void draw (visage::Canvas& c) override {
        if (! drawn) return;
        c.setColor (0xffffffff);
        c.image (drawn->data(), (int) drawn->size(), 0, 0, width(), height());
    }

    /// Places the frame for a window of w by h logical pixels.
    void layoutIn (float w, float h, float dpi) {
        if (! picture || picture->empty() || w < 1 || h < 1) return;
        const double wn = std::max (1.0, std::round ((double) w * dpi)), hn = std::max (1.0, std::round ((double) h * dpi));
        const double sa = wn / hn, ia = (double) picture->width / picture->height;
        // How much of the picture the window shows (the Metal shader's `a`).
        ax = sa > ia ? 1.0 : sa / ia;
        ay = sa > ia ? ia / sa : 1.0;
        // The cloth bends the picture by up to about a fifth of its size, so keep that much more on every side.
        constexpr double room = 0.2;
        x0 = std::max (0.0, 0.5 - ax / 2 - room); x1 = std::min (1.0, 0.5 + ax / 2 + room);
        y0 = std::max (0.0, 0.5 - ay / 2 - room); y1 = std::min (1.0, 0.5 + ay / 2 + room);
        // One picture pixel per window pixel, as the window shows it.
        const double k = std::max (wn / picture->width, hn / picture->height);
        const double imgW = picture->width * k, imgH = picture->height * k;
        int nx = (int) std::floor (wn / 2 + (x0 - 0.5) * imgW), ny = (int) std::floor (hn / 2 + (y0 - 0.5) * imgH);
        int nw = (int) std::ceil (wn / 2 + (x1 - 0.5) * imgW) - nx, nh = (int) std::ceil (hn / 2 + (y1 - 0.5) * imgH) - ny;
        // Keep within what a texture can hold.
        nw = std::min (nw, 8192); nh = std::min (nh, 8192);
        // The crop matches the whole pixels kept.
        x0 = 0.5 + (nx - wn / 2) / imgW; x1 = 0.5 + (nx + nw - wn / 2) / imgW;
        y0 = 0.5 + (ny - hn / 2) / imgH; y1 = 0.5 + (ny + nh - hn / 2) / imgH;
        resW = (float) wn; resH = (float) hn;
        if (nw != drawnW || nh != drawnH || ! drawn) {
            const double cx0 = std::max (0.0, x0), cy0 = std::max (0.0, y0), cx1 = std::min (1.0, x1), cy1 = std::min (1.0, y1);
            if (soft) {
                // Out of focus: a copy about a twenty-fourth the size (the Metal shader's mip level 4.6), smoothed back up.
                auto little = Pictures::scaled (*picture, cx0, cy0, cx1, cy1, std::max (2, nw / 24), std::max (2, nh / 24));
                drawn = Pictures::tga (little, 0, 0, 1, 1, nw, nh, true);
            } else drawn = Pictures::tga (*picture, cx0, cy0, cx1, cy1, nw, nh);
            drawnW = nw; drawnH = nh;
        }
        setNativeBounds (nx, ny, nw, nh);
        redraw();
    }

    /// Hands this frame's state to the shader.
    void setUniforms (float t, float windOn, float mx, float my, float wx, float wy, float pushAmount, float opacity) {
        effect.setUniformValue ("u_flag_cover", (float) ax, (float) ay, 0, 0);
        effect.setUniformValue ("u_flag_crop", (float) x0, (float) y0, (float) x1, (float) y1);
        effect.setUniformValue ("u_flag_res", resW, resH, t, windOn);
        effect.setUniformValue ("u_flag_pointer", mx, my, wx, wy);
        effect.setUniformValue ("u_flag_look", pushAmount, pinTop ? 1.0f : 0.0f, dim, opacity);
        effect.setUniformValue ("u_flag_extra", phase, soft ? 1.0f : 0.0f, 0, 0);
    }

    /// Where the panels are, in window pixels: the left edge of the picture side, its right edge, and the top of the
    /// panels under it. Only the soft copy draws, and only there.
    void setPanes (float left, float right, float bottom) { effect.setUniformValue ("u_flag_pane", left, right, bottom, 0); }

    std::shared_ptr<const Pictures::Rgba> picture;
    visage::ShaderPostEffect effect;
    Pictures::Bytes drawn;
    int drawnW = 0, drawnH = 0;
    double ax = 1, ay = 1, x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    float resW = 1, resH = 1, dim = 0.6f, phase = 0;
    bool pinTop = false, soft = false;
};

// MARK: - Backdrop

Backdrop::Backdrop (Store& s) : store (s) {
    setIgnoresMouseEvents (true, false);
    t0 = nowSeconds();
    refresh();
}

Backdrop::~Backdrop() { stopTimer(); }

bool Backdrop::hasPicture() const { return current.sharp != nullptr; }

void Backdrop::Hanging::attach (visage::Frame& parent) { for (auto* f : { sharp.get(), soft.get() }) if (f) parent.addChild (f); }
void Backdrop::Hanging::detach (visage::Frame& parent) { for (auto* f : { sharp.get(), soft.get() }) if (f) parent.removeChild (f); }

void Backdrop::setPanes (float left, float right, float bottom) {
    paneL = left; paneR = right; paneB = bottom;
    render (nowSeconds());
}

void Backdrop::refresh() {
    const auto& theme = Theme::current();
    auto k = theme.id + "-" + std::to_string (Backdrops::stamp());
    if (k == key) { wake(); return; }
    const bool first = key.empty();
    key = k;
    Hanging next;
    if (auto bytes = Backdrops::picture (theme.id)) {
        auto rgba = std::make_shared<Pictures::Rgba> (Pictures::decode (bytes->data(), bytes->size()));
        if (! rgba->empty()) {
            const float phase = current.sharp ? (current.sharp->phase == 0 ? 2.1f : 0.0f) : 0.0f;
            next.sharp = std::make_unique<Flag> (rgba, theme, phase, false);
            next.soft = std::make_unique<Flag> (rgba, theme, phase, true);
        }
    }
    // What was showing becomes the one it fades from; the new theme takes its place on top.
    fading.detach (*this);
    fading = std::move (current);
    current = std::move (next);
    current.attach (*this);
    if (first) { fading.detach (*this); fading = {}; mixStart = -10; }
    else mixStart = nowSeconds();
    Theme::setGlass (current.sharp != nullptr);
    resized();
    redraw();
    wake();
}

void Backdrop::resized() {
    for (auto* f : { fading.sharp.get(), fading.soft.get(), current.sharp.get(), current.soft.get() })
        if (f) f->layoutIn (width(), height(), dpiScale());
    render (nowSeconds());
}

void Backdrop::draw (visage::Canvas& c) {
    // A theme without a picture, or the ground under a crossfade: the theme's own dark.
    c.setColor (vc (Theme::bg()));
    c.fill (0, 0, width(), height());
}

void Backdrop::wake() {
    lastLevelCheck = 0;   // the level may have changed
    if (polling || ! isRunning()) {
        polling = false;
        nextDue = nowSeconds();
        startTimer (1);   // checked once per display frame
    }
}

bool Backdrop::allowed() {
#ifdef _WIN32
    auto* w = (HWND) Look::nativeWindow();
    if (! w) return true;
    if (level == Look::Motion::light && ! appInFront (w)) return false;
    if (windowHidden (w)) return false;
#endif
    return ! Look::savingPower();
}

void Backdrop::timerCallback() {
    const double now = nowSeconds();
    // Smooth or light; looked at again every couple of seconds, since power changes under Automatic.
    if (now - lastLevelCheck > 2 || lastLevelCheck == 0) {
        lastLevelCheck = now;
        level = Look::motion();
        wind = level != Look::Motion::still && ! Look::reduceMotion();
    }
    const bool crossfading = now - mixStart < 1.1;
    const bool moving = (wind && current.sharp != nullptr) || crossfading;
    if (! moving) {
        // At rest: one last frame so the final state shows, then no frames at all.
        render (now);
        fading.detach (*this);
        fading = {};
        polling = false;
        stopTimer();
        return;
    }
    // Whether anyone can see it is asked twice a second, not every frame.
    if (polling || now - lastAllowedCheck > 0.5) { lastAllowedCheck = now; canBeSeen = allowed(); }
    if (! canBeSeen) {
        // Nobody can see it: rest, and look twice a second for the window coming back.
        if (! polling) { polling = true; startTimer (500); }
        return;
    }
    if (polling) { polling = false; startTimer (1); nextDue = now; }
    if (now + 0.002 < nextDue) return;
    const double period = level == Look::Motion::light ? 1.0 / 30 : 1.0 / 60;
    nextDue += period;
    if (nextDue < now) nextDue = now + period;
    render (now);
    ++frames;
    ++VitalsBox::frames;
    if (now - statsAt > 2) {
        if (const auto path = envVar ("MOMOLAY_BACKDROP_STATS"); ! path.empty()) {
            FILE* f = nullptr;
            if (fopen_s (&f, path.c_str(), "a") == 0 && f) { fprintf (f, "%.1f fps, level %d\n", frames / (now - statsAt), (int) level); fclose (f); }
        }
        statsAt = now; frames = 0;
    }
}

void Backdrop::feel (double now) {
    float dt = (float) std::clamp (now - lastFeel, 0.001, 0.1);
    lastFeel = now;
    float speed = 0;
    bool pointer = Look::settings() ? Look::settings()->flag ("backdropPointer", true) : true;
#ifdef _WIN32
    auto* hwnd = (HWND) Look::nativeWindow();
    POINT p {};
    RECT rc {};
    if (level != Look::Motion::light && pointer && hwnd && GetCursorPos (&p) && ScreenToClient (hwnd, &p) && GetClientRect (hwnd, &rc)
        && rc.right > 1 && rc.bottom > 1 && p.x >= 0 && p.y >= 0 && p.x < rc.right && p.y < rc.bottom) {
        float ax = (float) p.x / rc.right, ay = 1.0f - (float) p.y / rc.bottom;
        if (mouseX > -1) {
            float dx = ax - mouseX, dy = ay - mouseY;
            speed = std::min (1.0f, std::sqrt (dx * dx + dy * dy) / dt * 0.9f);
            float k = std::min (1.0f, dt * 5);
            wakeX += (mouseX - wakeX) * k;
            wakeY += (mouseY - wakeY) * k;
        } else { wakeX = ax; wakeY = ay; }
        mouseX = ax; mouseY = ay;
    } else { mouseX = mouseY = -9; }
#endif
    // Rises fast with a sweep of the pointer, dies away over about a second.
    push += (speed - push) * std::min (1.0f, dt * (speed > push ? 10.0f : 1.4f));
}

void Backdrop::render (double now) {
    if (! current.sharp && ! fading.sharp) return;
    feel (now);
    const float t = (float) (now - t0);
    const float mixT = (float) std::clamp ((now - mixStart) / 1.1, 0.0, 1.0);
    const float s = mixT * mixT * (3 - 2 * mixT);   // smoothstep
    const float windOn = wind ? 1.0f : 0.0f, pushOn = wind ? push : 0.0f;
    const float dpi = dpiScale();
    for (auto* f : { current.sharp.get(), current.soft.get() })
        if (f) { f->setUniforms (t, windOn, mouseX, mouseY, wakeX, wakeY, pushOn, fading.sharp ? s : 1.0f); f->setPanes (paneL * dpi, paneR * dpi, paneB * dpi); }
    for (auto* f : { fading.sharp.get(), fading.soft.get() })
        if (f) { f->setUniforms (t, windOn, mouseX, mouseY, wakeX, wakeY, pushOn, current.sharp ? 1.0f : 1.0f - s); f->setPanes (paneL * dpi, paneR * dpi, paneB * dpi); }
    // Redrawing the backdrop composites the flags again with the new values; their pictures are not drawn again.
    redraw();
}

} // namespace mt
