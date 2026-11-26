#include "MainWindow.h"
#ifdef MT_MIXER_PREVIEW
#include "UI/Mixer/MixerView.h"
#endif

namespace mt {

visage::Font uiFont (float size, bool semibold) {
    static const std::string face = [] {
        for (auto f : { "C:/Windows/Fonts/SegUIVar.ttf", "C:/Windows/Fonts/segoeui.ttf" })
            if (std::filesystem::exists (f)) return std::string (f);
        return std::string();
    }();
    static const std::string bold = std::filesystem::exists ("C:/Windows/Fonts/seguisb.ttf") ? "C:/Windows/Fonts/seguisb.ttf" : face;
    return visage::Font (size, semibold ? bold : face);
}

namespace {
/// Stands in for a part of the window that has not been ported yet: a glass panel with its name.
class Placeholder : public visage::Frame {
public:
    explicit Placeholder (std::string n) : name (std::move (n)) {}
    void draw (visage::Canvas& c) override {
        c.setColor (vc (Theme::panel()));
        c.roundedRectangle (3, 3, width() - 6, height() - 6, 10);
        c.setColor (vc (Theme::line()));
        c.roundedRectangleBorder (3, 3, width() - 6, height() - 6, 10, 1);
        c.setColor (vc (Theme::tertiary()));
        c.text (name, uiFont (13), visage::Font::kCenter, 0, 0, width(), height());
    }
    std::string name;
};
}

MainWindow::MainWindow (Store& s) : store (s) {
    Theme::setCurrent (store.theme);
    setTitle ("momolay");
    for (auto [slot, name] : std::initializer_list<std::pair<std::unique_ptr<visage::Frame>*, const char*>> {
             { &browser, "Library" }, { &picture, "Picture" }, { &timeline, "Timeline" }, { &dock, "Mixer" }, { &side, "Inspector" } })
        mount (*slot, std::make_unique<Placeholder> (name));
#ifdef MT_MIXER_PREVIEW
    store.dock = "mixer";
    setDock (std::make_unique<MixerView> (store));
#endif
    listenToken = store.listen ([this] { resized(); redraw(); });
}

MainWindow::~MainWindow() { store.unlisten (listenToken); }

void MainWindow::mount (std::unique_ptr<visage::Frame>& slot, std::unique_ptr<visage::Frame> part) {
    if (slot) removeChild (slot.get());
    slot = std::move (part);
    addChild (slot.get());
    resized();
}

void MainWindow::setTimeline (std::unique_ptr<visage::Frame> f) { mount (timeline, std::move (f)); }
void MainWindow::setDock (std::unique_ptr<visage::Frame> f) { mount (dock, std::move (f)); }
void MainWindow::setBrowser (std::unique_ptr<visage::Frame> f) { mount (browser, std::move (f)); }
void MainWindow::setSide (std::unique_ptr<visage::Frame> f) { mount (side, std::move (f)); }
void MainWindow::setPicture (std::unique_ptr<visage::Frame> f) { mount (picture, std::move (f)); }

void MainWindow::draw (visage::Canvas& c) {
    c.setColor (vc (Theme::bg()));
    c.fill (0, 0, width(), height());
}

void MainWindow::resized() {
    if (! browser || ! picture || ! timeline || ! dock || ! side) return;   // still mounting
    float x = 0, y = 0, w = width(), h = height();
    auto hide = [] (visage::Frame& f) { f.setVisible (false); };
    auto place = [] (visage::Frame& f, float x0, float y0, float w0, float h0) { f.setVisible (true); f.setBounds (x0, y0, w0, h0); };
    if (store.browser) { place (*browser, x, y, 300, h); x += 300; w -= 300; } else hide (*browser);
    if (store.sideOpen()) { place (*side, x + w - Metrics::inspector, y, Metrics::inspector, h); w -= Metrics::inspector; } else hide (*side);
    float pictureH = std::round (h * 0.40f);
    place (*picture, x, y, w, pictureH);
    y += pictureH; h -= pictureH;
#ifdef MT_MIXER_PREVIEW
    // The Mac dock: 360 pt by default, never under 326.
    if (! store.dock.empty()) { float d = std::max (326.0f, std::min (360.0f, h - 120)); place (*dock, x, y + h - d, w, d); h -= d; } else hide (*dock);
#else
    if (! store.dock.empty()) { float d = std::round (h * 0.45f); place (*dock, x, y + h - d, w, d); h -= d; } else hide (*dock);
#endif
    place (*timeline, x, y, w, h);
}

bool MainWindow::keyPress (const visage::KeyEvent& k) {
    if (k.keyCode() == visage::KeyCode::Space) { store.togglePlay(); return true; }
    if (k.isMainModifier() && k.keyCode() == visage::KeyCode::Z) { if (k.isShiftDown()) store.redo(); else store.undo(); return true; }
    return false;
}

} // namespace mt
