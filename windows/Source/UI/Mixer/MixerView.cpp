#include "MixerView.h"
#include "UI/Look/Controls.h"
#include "Cards.h"
#include "Console.h"
#include "Controls.h"
#include "Panels.h"
#include <visage/widgets.h>

namespace mt {
namespace mixer {

/// The value riding under a control while it is dragged, drawn over everything else in the mixer.
class BubbleLayer : public visage::Frame {
public:
    BubbleLayer() { setIgnoresMouseEvents (true, false); }
    void set (const std::string& t, visage::Point p) { textShown = t; at = p; redraw(); }
    void draw (visage::Canvas& c) override { if (! textShown.empty()) bubble (c, textShown, at.x, at.y); }
private:
    std::string textShown;
    visage::Point at;
};

/// A panel floating over the whole window, closed by a click anywhere outside it. It passes requests from the panel
/// (close, another question, a value bubble) to the mixer that opened it.
class PopoverLayer : public visage::Frame, public Host {
public:
    PopoverLayer (Host& h, visage::Bounds a, std::unique_ptr<visage::Frame> p) : owner (h), anchor (a), panel (std::move (p)) {
        addChild (panel.get());
        addChild (&bubbleLayer);
        bubbleLayer.setOnTop (true);
        if (auto* pp = dynamic_cast<Panel*> (panel.get())) pp->refit = [this] { place(); };
        setAcceptsKeystrokes (true);
    }
    void resized() override { place(); bubbleLayer.setBounds (localBounds()); }
    void place() {
        float w = 260, h = 200;
        if (auto* pp = dynamic_cast<Panel*> (panel.get())) { w = pp->preferredWidth; h = pp->preferredHeight; }
        float W = width(), H = height();
        float x = clamp (anchor.x() + anchor.width() / 2 - w / 2, 8.0f, std::max (8.0f, W - w - 8));
        float y = anchor.bottom() + 6;
        if (y + h > H - 8) y = anchor.y() - h - 6;
        y = clamp (y, 8.0f, std::max (8.0f, H - h - 8));
        panel->setBounds (x, y, w, h);
    }
    void mouseDown (const visage::MouseEvent& e) override {
        if (! panel->bounds().contains (e.position)) owner.closePopover();
    }
    bool mouseWheel (const visage::MouseEvent&) override { return true; }
    bool keyPress (const visage::KeyEvent& k) override {
        if (k.keyCode() != visage::KeyCode::Escape) return false;
        owner.closePopover();
        return true;
    }
    void showBubble (const visage::Frame* from, const std::string& t, visage::Point p) override {
        auto b = translate (from, { p.x, p.y, 0, 0 }, this);
        bubbleLayer.set (t, { b.x(), b.y() });
    }
    void popover (const visage::Frame* from, visage::Bounds a, std::unique_ptr<visage::Frame> p) override { owner.popover (from, a, std::move (p)); }
    void closePopover() override { owner.closePopover(); }
    void ask (const visage::Frame* from, visage::Bounds a, const std::string& t, const std::string& i, const std::string& v, std::function<void (std::string)> f) override {
        owner.ask (from, a, t, i, v, std::move (f));
    }
    visage::Frame* content() const { return panel.get(); }
private:
    Host& owner;
    visage::Bounds anchor;
    std::unique_ptr<visage::Frame> panel;
    BubbleLayer bubbleLayer;
};

/// The Console / Cards switch in the header (the Mac dock's).
class StyleSwitch : public Control {
public:
    std::function<std::string()> label;
    void draw (visage::Canvas& c) override {
        float o = pressed ? 0.75f : 1.0f;
        c.setColor (vc (Theme::raised().opacity (o)));
        c.roundedRectangle (0, 0, width(), height(), height() / 2);
        if (hover) { c.setColor (vc (white (0.05))); c.roundedRectangle (0, 0, width(), height(), height() / 2); }
        c.setColor (vc (Theme::secondary().opacity (o)));
        drawText (c, label(), face (11), visage::Font::kCenter, 0, 0, width(), height());
    }
};

} // namespace mixer

using namespace mixer;

MixerView::MixerView (Store& s, bool h) : store (s), header (h) {
    // Menus in the mixer's own type and colours, closer to the Mac's than Visage's defaults.
    palette.initWithDefaults();
    palette.setValue (visage::PopupMenu::PopupOptionHeight, 24);
    palette.setValue (visage::PopupMenu::PopupFontSize, 12.5f);
    palette.setValue (visage::PopupMenu::PopupMinWidth, 170);
    palette.setValue (visage::PopupMenu::PopupRounding, 8);
    palette.setValue (visage::PopupMenu::PopupTextPadding, 12);
    palette.setValue (visage::PopupMenu::PopupVerticalPadding, 5);
    palette.setValue (visage::PopupMenu::PopupSeparatorHeight, 9);
    palette.setColor (visage::PopupMenu::PopupMenuBackground, vc (Theme::current().panel.mix (Theme::bg(), 0.4)));
    palette.setColor (visage::PopupMenu::PopupMenuSelection, vc (Theme::accent().opacity (0.55)));
    palette.setColor (visage::PopupMenu::PopupMenuText, vc (Theme::primary()));
    palette.setColor (visage::PopupMenu::PopupMenuDisabledText, vc (Theme::tertiary()));
    palette.setColor (visage::TextEditor::TextEditorBackground, vc (black (0.35)));
    palette.setColor (visage::TextEditor::TextEditorBorder, vc (white (0.12)));
    palette.setColor (visage::TextEditor::TextEditorSelection, vc (Theme::accent().opacity (0.35)));
    palette.setValue (visage::TextEditor::TextEditorRounding, 6);
    palette.setValue (visage::TextEditor::TextEditorMarginY, 6);

    switcher = std::make_unique<StyleSwitch>();
    switcher->label = [this] { return std::string (style() == "console" ? "Console" : "Cards"); };
    switcher->click = [this] (auto&) { setStyle (style() == "console" ? "classic" : "console"); };
    if (header) addChild (switcher.get());
    // The cables switch beside it (Mixer.swift, 3989371).
    cablesSwitch = std::make_unique<CablesSwitch>();
    cablesSwitch->changed = [this] { store.changed(); };
    if (header) addChild (cablesSwitch.get());
    bubble = std::make_unique<BubbleLayer>();
    applyStyle();
    addChild (bubble.get());
    bubble->setOnTop (true);
    setPalette (&palette);
    token = store.listen ([this] { sync(); });
#ifdef MT_MIXER_PREVIEW
    // MOMOLAY_PREVIEW_MASTER=1 opens the master panel over the master strip, to look at it before the transport has its meter.
    char* v = nullptr;
    size_t n = 0;
    if (_dupenv_s (&v, &n, "MOMOLAY_PREVIEW_MASTER") == 0 && v != nullptr) {
        auto alive = aliveToken();
        visage::runOnEventThread ([this, alive] { if (! alive.expired()) openMasterPanel (this, { width() - 80, height() - 40, 2, 2 }); });
    }
    free (v);
#endif
}

MixerView::~MixerView() {
    store.unlisten (token);
    closePopover();
}

std::string MixerView::style() const { return mixer::style (store); }

void MixerView::setStyle (const std::string& s) {
    mixer::setStyle (store, s);
    applyStyle();
}

void MixerView::setDocked (bool d) {
    docked = d;
    if (cards) cards->setTall (! docked);
    redraw();
}

void MixerView::applyStyle() {
    auto want = style();
    if (want == shown) return;
    shown = want;
    if (console) { removeChild (console.get()); console.reset(); }
    if (cards) { removeChild (cards.get()); cards.reset(); }
    if (want == "console") { console = std::make_unique<ConsoleMixer> (store); addChild (console.get()); }
    else { cards = std::make_unique<CardsMixer> (store); cards->setTall (! docked); addChild (cards.get()); }
    if (bubble) bubble->setOnTop (true);
    setPalette (&palette);
    resized();
    redrawAll();
}

void MixerView::sync() {
    applyStyle();
    bool empty = store.project.tracks.empty();
    if (console) { console->setVisible (! empty); if (! empty) console->sync(); }
    if (cards) { cards->setVisible (! empty); if (! empty) cards->sync(); }
    redraw();
}

void MixerView::resized() {
    float top = header ? 35.0f : 0.0f;
    if (header) {
        switcher->setBounds (width() - 10 - 64, 6, 64, 22);
        float cw = cablesSwitch->idealWidth();
        cablesSwitch->setBounds (width() - 10 - 64 - 8 - cw, 5, cw, 24);
    }
    if (console) console->setBounds (0, top, width(), height() - top);
    if (cards) cards->setBounds (0, top, width(), height() - top);
    if (bubble) bubble->setBounds (localBounds());
    bool empty = store.project.tracks.empty();
    if (console) console->setVisible (! empty);
    if (cards) cards->setVisible (! empty);
}

void MixerView::draw (visage::Canvas& c) {
    c.setColor (vc (Theme::panel()));
    c.fill (0, 0, width(), height());
    const auto& p = store.project;
    size_t buses = p.groups ? p.groups->size() : 0;
    if (header) {
        c.setColor (vc (Theme::primary()));
        auto tf = face (12, true);
        drawText (c, "Mixer", tf, visage::Font::kLeft, 14, 0, 60, 34);
        std::string count = std::to_string (p.tracks.size()) + (p.tracks.size() == 1 ? " track" : " tracks");
        if (buses) count += ", " + std::to_string (buses) + (buses == 1 ? " bus" : " buses");
        c.setColor (vc (Theme::secondary()));
        drawText (c, count, face (11.5f), visage::Font::kLeft, 14 + textWidth ("Mixer", tf) + 10, 0, 300, 34);
        c.setColor (vc (Theme::line()));
        c.fill (0, 34, width(), 1);
    }
    if (p.tracks.empty()) {
        float top = header ? 35.0f : 0.0f, mid = top + (height() - top) / 2;
        for (int i = 0; i < 3; ++i) {
            float x = width() / 2 - 10 + (float) i * 10;
            c.setColor (vc (Theme::tertiary()));
            c.fill (x - 0.75f, mid - 46, 1.5f, 26);
            c.roundedRectangle (x - 4, mid - 46 + 6 + (float) ((i * 7) % 14), 8, 4, 2);
        }
        c.setColor (vc (Theme::primary()));
        drawText (c, "No tracks yet", face (14, true), visage::Font::kCenter, 0, mid - 12, width(), 20);
        c.setColor (vc (Theme::secondary()));
        drawText (c, style() == "console" ? "Add a track on the timeline and its strip appears here." : "Add a track on the timeline and its fader appears here.",
                  face (12), visage::Font::kCenter, 0, mid + 10, width(), 18);
    }
}

std::unique_ptr<visage::Frame> makeMasterPanel (Store& s) { return mixer::makeMasterPanel (s); }

void MixerView::openMasterPanel (const visage::Frame* from, visage::Bounds anchor) { popover (from, anchor, mixer::makeMasterPanel (store)); }

void MixerView::showBubble (const visage::Frame* from, const std::string& t, visage::Point at) {
    auto b = translate (from, { at.x, at.y, 0, 0 }, this);
    bubble->set (t, { b.x(), b.y() });
}

void MixerView::popover (const visage::Frame* from, visage::Bounds anchor, std::unique_ptr<visage::Frame> panel) {
    closePopover();
    auto* top = topParentFrame();
    if (top == nullptr) return;
    auto a = translate (from, anchor, top);
    layer = std::make_unique<PopoverLayer> (*this, a, std::move (panel));
    layer->setPalette (&palette);
    top->addChild (layer.get());
    layer->setOnTop (true);
    layer->setBounds (top->localBounds());
    layer->redrawAll();
    // Escape closes it.
    layer->requestKeyboardFocus();
}

void MixerView::closePopover() {
    if (! layer) return;
    // The panel may be in the middle of handling the click that closed it: hide it now, let it go once that is over.
    auto* l = layer.release();
    l->setVisible (false);
    visage::runOnEventThread ([l] { delete l; });
    store.changed();
}

void MixerView::ask (const visage::Frame* from, visage::Bounds anchor, const std::string& title, const std::string& info,
                     const std::string& value, std::function<void (std::string)> answer) {
    popover (from, anchor, makeAskPanel (title, info, value, std::move (answer)));
    if (layer) focusAskPanel (layer->content());
}

} // namespace mt
