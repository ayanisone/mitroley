#include "Dock.h"

namespace mt {

namespace {
/// Stands in for a part not mounted yet.
class Empty : public visage::Frame {
public:
    explicit Empty (std::string n) : name (std::move (n)) { setIgnoresMouseEvents (true, false); }
    void draw (visage::Canvas& c) override { drawText (c, name, 13, false, vc (Theme::tertiary()), 0, 0, width(), height(), visage::Font::kCenter); }
    std::string name;
};
}

DockPanel::DockPanel (Store& s) : GlassPanel (Kind::panel), store (s) {
    setEdges (false, true, false, false);
    body.setCached (true);
    for (visage::Frame* f : std::initializer_list<visage::Frame*> { &body, &which, &style, &popOut, &close }) addChild (f);
    which.onSelect = [this] (int i) { store.dock = i == 0 ? "mixer" : "library"; if (store.dock == "library") store.browser = false; store.changed(); };
    style.onClick = [this] {
        if (auto* p = Look::settings()) p->set ("mixerStyle", p->string ("mixerStyle", "console") == "console" ? "classic" : "console");
        store.changed();
    };
    Hints::attach (style, "The mixer's look: a console of narrow strips, or the rounded cards it had before. Click to switch.");
    popOut.setColour (vc (Theme::secondary()));
    popOut.setPressScale (0.9f);
    popOut.setHoverPlate (true);
    popOut.onClick = [this] { if (onPopOut) onPopOut (store.dock.empty() ? "mixer" : store.dock); };
    Hints::attach (popOut, "Move this into a window of its own");
    close.setColour (vc (Theme::secondary()));
    close.setPressScale (0.9f);
    close.setHoverPlate (true);
    close.setWeight (1.4f);
    close.onClick = [this] { store.dock.clear(); store.changed(); };
    Hints::attach (close, "Close");
    setMixer (std::make_unique<Empty> ("Mixer"));
    setLibrary (std::make_unique<Empty> ("Library"));
    token = store.listen ([this] { refresh(); });
    refresh();
}

DockPanel::~DockPanel() { store.unlisten (token); }

void DockPanel::setMixer (std::unique_ptr<visage::Frame> f) {
    if (mixer) body.removeChild (mixer.get());
    mixer = std::move (f);
    if (mixer) body.addChild (mixer.get(), false);
    refresh();
}

void DockPanel::setLibrary (std::unique_ptr<visage::Frame> f) {
    if (library) body.removeChild (library.get());
    library = std::move (f);
    if (library) body.addChild (library.get(), false);
    refresh();
}

std::unique_ptr<visage::Frame> DockPanel::takeContent (std::string& w) {
    w = store.dock == "library" ? "library" : "mixer";
    auto& slot = w == "library" ? library : mixer;
    if (slot) body.removeChild (slot.get());
    return std::move (slot);
}

void DockPanel::putBack (const std::string& w, std::unique_ptr<visage::Frame> f) {
    if (w == "library") setLibrary (std::move (f)); else setMixer (std::move (f));
}

void DockPanel::refresh() {
    const bool lib = store.dock == "library";
    which.setSelected (lib ? 1 : 0);
    auto look = Look::settings() ? Look::settings()->string ("mixerStyle", "console") : std::string ("console");
    style.setText (look == "console" ? "Console" : "Cards");
    style.setVisible (! lib);
    if (mixer) mixer->setVisible (! lib);
    if (library) library->setVisible (lib);
    popOut.setColour (vc (Theme::secondary()));
    close.setColour (vc (Theme::secondary()));
    resized();
}

void DockPanel::resized() {
    GlassPanel::resized();
    const float top = 1, cy = top + headerHeight / 2;
    which.setBounds (10, std::round (cy - which.idealHeight() / 2), which.idealWidth(), which.idealHeight());
    float x = width() - 10 - 26;
    close.setBounds (x, cy - 12, 26, 24);
    x -= 26;
    popOut.setBounds (x, cy - 12, 26, 24);
    const float sw = std::ceil (textWidth (style.isVisible() ? (Look::settings() && Look::settings()->string ("mixerStyle", "console") != "console" ? "Cards" : "Console") : "", 11)) + 16;
    style.setBounds (x - 10 - sw, cy - 11, sw, 22);
    const float bodyY = top + headerHeight + 1;
    body.setBounds (0, bodyY, width(), std::max (0.0f, height() - bodyY));
    for (auto* f : { mixer.get(), library.get() })
        if (f) f->setBounds (0, 0, body.width(), body.height());
}

void DockPanel::draw (visage::Canvas& c) {
    GlassPanel::draw (c);
    c.setColor (vc (Theme::line()));
    c.fill (0, 1 + headerHeight, width(), 1);
}

} // namespace mt
