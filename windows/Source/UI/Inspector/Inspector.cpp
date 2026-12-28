#include "Inspector.h"
#include "StoreEdits.h"
#include "UI/Mixer/Panels.h"
#include "UI/Timeline/TimelineEdits.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif

namespace mt {

using namespace insp;

// MARK: - The popover layer

/// A mixer panel floating over the whole window, closed by a click outside it or Escape (as the mixer's own).
class InspectorView::Layer : public visage::Frame, public mixer::Host {
public:
    Layer (InspectorView& o, visage::Bounds a, std::unique_ptr<visage::Frame> p) : owner (o), anchor (a), panel (std::move (p)) {
        addChild (panel.get());
        if (auto* pp = dynamic_cast<mixer::Panel*> (panel.get())) pp->refit = [this] { place(); };
        setAcceptsKeystrokes (true);
    }
    void resized() override { place(); }
    void place() {
        float w = 260, h = 200;
        if (auto* pp = dynamic_cast<mixer::Panel*> (panel.get())) { w = pp->preferredWidth; h = pp->preferredHeight; }
        // Beside the inspector, to its left, level with the control (arrowEdge: .leading).
        float x = anchor.x() - w - 8, y = anchor.y() + anchor.height() / 2 - h / 2;
        if (x < 8) x = clamp (anchor.x() + anchor.width() / 2 - w / 2, 8.0f, std::max (8.0f, width() - w - 8));
        y = clamp (y, 8.0f, std::max (8.0f, height() - h - 8));
        panel->setBounds (x, y, w, h);
    }
    void mouseDown (const visage::MouseEvent& e) override { if (! panel->bounds().contains (e.position)) owner.closePopover(); }
    bool mouseWheel (const visage::MouseEvent&) override { return true; }
    bool keyPress (const visage::KeyEvent& k) override {
        if (k.keyCode() != visage::KeyCode::Escape) return false;
        owner.closePopover();
        return true;
    }
    void showBubble (const visage::Frame*, const std::string&, visage::Point) override {}
    void popover (const visage::Frame* f, visage::Bounds a, std::unique_ptr<visage::Frame> p) override { owner.popover (f, a, std::move (p)); }
    void closePopover() override { owner.closePopover(); }
    void ask (const visage::Frame* f, visage::Bounds a, const std::string& t, const std::string& i, const std::string& v, std::function<void (std::string)> fn) override {
        owner.ask (f, a, t, i, v, std::move (fn));
    }
    visage::Frame* content() const { return panel.get(); }
private:
    InspectorView& owner;
    visage::Bounds anchor;
    std::unique_ptr<visage::Frame> panel;
};

// MARK: - The view

InspectorView::InspectorView (Store& s) : store (s) {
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
    // The boxes draw their own raised plate; the editor itself is clear.
    palette.setColor (visage::TextEditor::TextEditorBackground, visage::Color (0));
    palette.setColor (visage::TextEditor::TextEditorBorder, visage::Color (0));
    palette.setColor (visage::TextEditor::TextEditorSelection, vc (Theme::accent().opacity (0.35)));
    palette.setColor (visage::TextEditor::TextEditorDefaultText, vc (Theme::tertiary()));
    palette.setColor (visage::TextEditor::TextEditorText, vc (Theme::primary()));
    palette.setColor (visage::TextEditor::TextEditorCaret, vc (Theme::primary()));
    palette.setValue (visage::TextEditor::TextEditorRounding, 7);
    setPalette (&palette);
    addChild (&scroll);
    scroll.onScroll = [] {};
    token = store.listen ([this] { storeChanged(); });
    rebuild();
}

InspectorView::~InspectorView() {
    store.unlisten (token);
    closePopover();
}

void InspectorView::resized() {
    scroll.setBounds (localBounds());
    layoutForm();
}

void InspectorView::layoutForm() {
    if (! form) return;
    formHeight = form->layout (width());
    scroll.setContentSize (width(), formHeight);
}

std::string InspectorView::shape() const {
    const auto& sel = store.selection;
    using K = Selection::Kind;
    switch (sel.kind) {
        case K::clip:  if (edits::clip (store.project, sel.id)) return "clip|" + clipShape (store, sel.id, local); break;
        case K::track: if (edits::track (store.project, sel.id)) return "track|" + trackShape (store, sel.id, local); break;
        case K::scene: if (edits::scene (store.project, sel.id)) return "scene|" + sceneShape (store, sel.id); break;
        case K::space: if (edits::space (store.project, sel.id)) return "space|" + spaceShape (store, sel.id); break;
        case K::group: if (edits::group (store.project, sel.id)) return "group|" + groupShape (store, sel.id); break;
        case K::none: break;
    }
    return "session|" + sessionShape (store);
}

void InspectorView::storeChanged() {
    if (shape() != built) { rebuildSoon(); return; }
    if (form) { form->sync(); layoutForm(); }
}

void InspectorView::rebuildSoon() {
    if (pending) return;
    pending = true;
    visage::runOnEventThread ([this] { pending = false; rebuild(); });
}

void InspectorView::rebuild() {
    auto s = shape();
    bool same = s.substr (0, s.find ('|')) == built.substr (0, built.find ('|')) && store.selection.id == lastId;
    built = s;
    lastId = store.selection.id;
    float keep = same ? scroll.scrollY() : 0;
    auto f = std::make_unique<Form>();
    f->relayout = [this] { layoutForm(); };
    const auto& sel = store.selection;
    using K = Selection::Kind;
    auto kind = s.substr (0, s.find ('|'));
    if (kind == "clip") clipPanel (*this, *f, sel.id);
    else if (kind == "track") trackPanel (*this, *f, sel.id);
    else if (kind == "scene") scenePanel (*this, *f, sel.id);
    else if (kind == "space") spacePanel (*this, *f, sel.id);
    else if (kind == "group") groupPanel (*this, *f, sel.id);
    else sessionPanel (*this, *f);
    (void) K::none;
    // The old panel may be in the middle of the click that changed things: let it go once that is over.
    if (form) { auto* old = form.release(); old->setVisible (false); visage::runOnEventThread ([old] { delete old; }); }
    form = std::move (f);
    scroll.setContent (form.get());
    layoutForm();
    scroll.scrollTo (0, std::min (keep, std::max (0.0f, formHeight - height())));
    form->redrawAll();
}

void InspectorView::notReady (const std::string& what) { store.say (what + " is not ready yet in momolay.", true); }

double InspectorView::setting (const std::string& key, double fallback) { return store.settings().number (key, fallback); }
void InspectorView::setSetting (const std::string& key, double v) { store.settings().set (key, v); }

void InspectorView::showBubble (const visage::Frame*, const std::string&, visage::Point) {}

void InspectorView::popover (const visage::Frame* from, visage::Bounds anchor, std::unique_ptr<visage::Frame> panel) {
    closePopover();
    auto* top = topParentFrame();
    if (top == nullptr) return;
    auto a = mixer::translate (from, anchor, top);
    layer = std::make_unique<Layer> (*this, a, std::move (panel));
    layer->setPalette (&palette);
    top->addChild (layer.get());
    layer->setOnTop (true);
    layer->setBounds (top->localBounds());
    layer->redrawAll();
    layer->requestKeyboardFocus();
}

void InspectorView::closePopover() {
    if (! layer) return;
    auto* l = layer.release();
    l->setVisible (false);
    visage::runOnEventThread ([l] { delete l; });
    store.changed();
}

void InspectorView::ask (const visage::Frame* from, visage::Bounds anchor, const std::string& title, const std::string& info,
                         const std::string& value, std::function<void (std::string)> answer) {
    popover (from, anchor, mixer::makeAskPanel (title, info, value, std::move (answer)));
    if (layer) mixer::focusAskPanel (layer->content());
}

namespace insp {

Path chooseFile (const wchar_t* filter, const wchar_t* title) {
#ifdef _WIN32
    wchar_t file[MAX_PATH * 4] = {};
    OPENFILENAMEW o {};
    o.lStructSize = sizeof (o);
    o.hwndOwner = (HWND) Look::nativeWindow();
    o.lpstrFilter = filter;
    o.lpstrFile = file;
    o.nMaxFile = (DWORD) std::size (file);
    o.lpstrTitle = title;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW (&o)) return Path (file);
#endif
    return {};
}

void importAudio (InspectorView& v, const Uuid& track) {
    auto file = chooseFile (L"Audio (wav, aif, mp3, m4a, flac)\0*.wav;*.aif;*.aiff;*.mp3;*.m4a;*.flac;*.caf\0All files\0*.*\0", L"Choose a sound");
    if (file.empty()) return;
    if (auto id = tl::importAudio (v.store, file, track, v.store.playhead())) tl::select (v.store, Selection::of (Selection::Kind::clip, *id));
}

} // namespace insp
} // namespace mt
