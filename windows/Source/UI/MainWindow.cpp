#include "MainWindow.h"
#include "UI/Extras.h"
#include "UI/UpdateBar.h"
#include "UI/PluginWindows.h"
#include "UI/Look/ThemePicker.h"
#include "UI/Timeline/TimelineView.h"
#include "UI/Mixer/MixerView.h"
#include "UI/Timeline/TimelineEdits.h"
#include "UI/Wiring.h"
#include "UI/FileMenu.h"
#include "UI/SessionTabs.h"
#include "UI/Library/LibraryView.h"
#include "UI/Inspector/Inspector.h"
#include "UI/Sheets/Sheet.h"
#include "UI/Sheets/RoomWindow.h"
#include "UI/Sheets/Versions.h"
#include "UI/Claude/ClaudePanel.h"
#include "Commands/SubtitleOps.h"

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

namespace mt {

namespace {
/// Stands in for a part of the window that has not been ported yet: its name on the glass.
class Placeholder : public visage::Frame {
public:
    explicit Placeholder (std::string n) : name (std::move (n)) { setIgnoresMouseEvents (true, false); }
    void draw (visage::Canvas& c) override { drawText (c, name, 13, false, vc (Theme::tertiary()), 0, 0, width(), height(), visage::Font::kCenter); }
    std::string name;
};
}

// MARK: - A window of its own

/// The picture, the mixer or the library moved into a window of its own. Closing it gives the part back.
class PopOutWindow : public visage::ApplicationWindow {
public:
    PopOutWindow (const std::string& title, std::unique_ptr<visage::Frame> part, std::function<void()> closed)
        : content (std::move (part)), onClosed (std::move (closed)) {
        setTitle (title);
        if (content) addChild (content.get());
        onCloseRequested().set ([this] {
            auto done = onClosed;
            // Handled after the window has gone, never inside its own close.
            if (done) visage::runOnEventThread (done);
            return true;
        });
    }
    ~PopOutWindow() override { if (content) removeChild (content.get()); }
    std::unique_ptr<visage::Frame> take() {
        if (content) removeChild (content.get());
        return std::move (content);
    }
    void draw (visage::Canvas& c) override {
        if (! styled && window()) { styled = true; Look::styleTitleBar (window()->nativeHandle()); }
        c.setColor (vc (Theme::current().panel));
        c.fill (0, 0, width(), height());
    }
    void resized() override { if (content) content->setBounds (0, 0, width(), height()); }

private:
    std::unique_ptr<visage::Frame> content;
    std::function<void()> onClosed;
    bool styled = false;
};

// MARK: - Resize handles

/// An invisible strip over a hairline that moves it: up and down between picture and timeline, or between timeline
/// and dock, or sideways at the edge of the browser. The drag is measured against the window, never the handle
/// (which moves as it is dragged).
class MainWindow::Handle : public visage::Frame {
public:
    explicit Handle (bool upDown) : vertical (upDown) {}
    std::function<void()> onStart, onReset;
    std::function<void (float)> onDrag;
    /// Moves the grip off the true edge to where the eye sees the line (MainView.swift PaneHandle nudge, 3989371).
    float nudge = 0;
    // A small grip, always faintly there to show where to grab, brighter under the pointer. Nothing else lights up
    // (MainView.swift PaneHandle, 0d9310b).
    void draw (visage::Canvas& c) override {
        const bool lit = hot || down;
        c.setColor (white (lit ? 0.95f : 0.3f));
        if (vertical) c.roundedRectangle (width() / 2 - 20, height() / 2 - 2 + nudge, 40, 4, 2);
        else c.roundedRectangle (width() / 2 - 2 + nudge, height() / 2 - 20, 4, 40, 2);
    }
    void mouseEnter (const visage::MouseEvent&) override { hot = true; redraw(); setCursorStyle (vertical ? visage::MouseCursor::VerticalResize : visage::MouseCursor::HorizontalResize); }
    void mouseExit (const visage::MouseEvent&) override { hot = false; redraw(); if (! down) setCursorStyle (visage::MouseCursor::Arrow); }
    void mouseDown (const visage::MouseEvent& e) override {
        if (e.repeatClickCount() == 2) { if (onReset) onReset(); return; }
        down = true;
        redraw();
        start = vertical ? e.windowPosition().y : e.windowPosition().x;
        if (onStart) onStart();
    }
    void mouseDrag (const visage::MouseEvent& e) override {
        if (down && onDrag) onDrag ((vertical ? e.windowPosition().y : e.windowPosition().x) - start);
    }
    void mouseUp (const visage::MouseEvent&) override { down = false; redraw(); }

private:
    bool vertical, down = false, hot = false;
    float start = 0;
};

// MARK: - Toolbar

/// The window's buttons, a glass capsule at the top right: the mixer, the library, Claude, export, settings and the
/// side panel.
class MainWindow::Toolbar : public GlassPanel {
public:
    explicit Toolbar (Store& s) : GlassPanel (Kind::floating, Shape::capsule), store (s) {
        // The File menu (the Mac's menu bar, which this window does not have).
        add (Icon::chevronDown, "File: new, open, recent, save, import video and sound (Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+I)", [this] {
            FileMenu::show (store, buttons.front().get(), { 0, h });
        });
        add (Icon::sliders, "Mixer under the timeline: faders, buses, routing and sidechain (Ctrl+Alt+M)", [this] { store.toggleDock ("mixer"); });
        add (Icon::sidebarLeft, "Library down the left side: your own sounds, ready to drag onto a track (Ctrl+Alt+L)", [this] {
            store.browser = ! store.browser;
            if (store.browser && store.dock == "library") store.dock.clear();
            store.changed();
        });
        add (Icon::sparkle, "Let Claude fit the sound to the picture (Ctrl+K)", [this] { store.showClaude = ! store.showClaude; store.changed(); });
        add (Icon::cube, "Room: see where every spatial object is and how it moves (Ctrl+R)", [this] { if (onRoom) onRoom(); });
        add (Icon::share, "Export the mix (Ctrl+E)", [this] { store.showExport = true; store.changed(); });
        add (Icon::gear, "Settings (Ctrl+,)", [this] { store.showSettings = true; store.changed(); });
        add (Icon::sidebarRight, "", [this] { store.toggleSide(); });
        Hints::attach (*buttons.back(), [this] {
            return std::string (store.sideOpen() ? "Put the panel on the right away, for more room (Ctrl+Alt+I)" : "Bring back the panel on the right (Ctrl+Alt+I)");
        });
    }
    std::function<void()> onRoom;
    static constexpr float cell = 34, h = 34;
    float idealWidth() const { return cell * (float) buttons.size() + 8; }
    void resized() override {
        GlassPanel::resized();
        for (size_t i = 0; i < buttons.size(); ++i) buttons[i]->setBounds (4 + cell * (float) i, 0, cell, h);
    }
    void refresh() {
        for (auto& b : buttons) b->setColour (white (0.88f));
        // Lit while what it opens is open.
        buttons[1]->setColour (store.dock == "mixer" ? vc (Theme::accent()) : white (0.88f));
        buttons[2]->setColour (store.browser ? vc (Theme::accent()) : white (0.88f));
        buttons[3]->setColour (store.showClaude ? vc (Theme::accent()) : white (0.88f));
    }

private:
    void add (Icon i, const std::string& hint, std::function<void()> f) {
        auto b = std::make_unique<IconButton> (i, 13);
        b->onClick = std::move (f);
        b->setPressScale (0.9f);
        b->setWeight (1.2f);
        if (! hint.empty()) Hints::attach (*b, hint);
        addChild (b.get());
        buttons.push_back (std::move (b));
    }
    Store& store;
    std::vector<std::unique_ptr<IconButton>> buttons;
};

// MARK: - Toast

/// A word from the app, at the top centre for a few seconds (store.say).
class MainWindow::Toast : public visage::Frame, private visage::EventTimer {
public:
    Toast() { setIgnoresMouseEvents (true, false); setOnTop (true); setVisible (false); }
    void show (const mt::Toast& t, float windowWidth) {
        text = t.text; error = t.isError; shownAt = t.at;
        const float w = std::ceil (textWidth (text, 12.5f, true)) + 28, h = 34;
        setBounds (std::round (windowWidth / 2 - w / 2) - 20, 10 - 6, w + 40, h + 32);
        setVisible (true);
        redraw();
        startTimer (250);
    }
    void timerCallback() override {
        if (nowSeconds() - shownAt > 3.0) { setVisible (false); stopTimer(); }
    }
    void draw (visage::Canvas& c) override {
        const float x = 20, y = 6, w = width() - 40, h = 34;
        GlassPanel::drawShadow (c, x, y, w, h, h / 2);
        c.setColor (vc (Theme::current().panel.mix (Colour::hex (0xffffff), 0.06)));
        c.roundedRectangle (x, y, w, h, h / 2);
        c.setColor (visage::Brush::vertical (white (0.22f), white (0.08f)));
        c.roundedRectangleBorder (x, y, w, h, h / 2, 1);
        drawText (c, text, 12.5f, true, error ? vc (Theme::danger()) : white (1), x, y, w, h, visage::Font::kCenter);
    }
    double shownAt = -10;

private:
    std::string text;
    bool error = false;
};

// MARK: - Window

MainWindow::MainWindow (Store& s) : store (s), flag ((Theme::setCurrent (s.theme), Look::init (s), s)), browser (GlassPanel::Kind::panel),
    timeline (GlassPanel::Kind::panel), side (GlassPanel::Kind::panel), picture (s), dock (s),
    pictureHandle (std::make_unique<Handle> (true)), dockHandle (std::make_unique<Handle> (true)), browserHandle (std::make_unique<Handle> (false)),
    toolbar (std::make_unique<Toolbar> (s)), tabs (std::make_unique<SessionTabs> (s)), toast (std::make_unique<Toast>()) {
    theme = store.theme;
    setTitle ("momolay");
    setAcceptsKeystrokes (true);
    browser.setEdges (false, false, true, false);
    timeline.setEdges (false, true, false, false);
    side.setEdges (true, false, false, false);
    side.setInsetTop (toolbarHeight);

    addChild (&flag);
    for (visage::Frame* f : std::initializer_list<visage::Frame*> { &picture, &timeline, &dock, &browser, &side, pictureHandle.get(), dockHandle.get(),
                                                                    browserHandle.get(), toolbar.get(), tabs.get(), toast.get(), &hints, &bubble })
        addChild (f);

    // The library: down the left side, and docked under the timeline. Both drag sounds onto the timeline.
    browser.hold (std::make_unique<LibraryView> (store, false, [this] { return timelinePart; }));
    timeline.hold (std::make_unique<Placeholder> ("Timeline"));
    {
        auto inspector = std::make_unique<InspectorView> (store);
        inspector->chooseVideo = [this] { picture.chooseVideo(); };
        // The side slot shows the inspector, or the Claude panel while store.showClaude is set (Ctrl+K). The agents and
        // the control server for the MCP bridge live as long as the window.
        claude = std::make_unique<ClaudeHost> (store);
        side.hold (claude->makeSide (std::move (inspector)));
    }

    // The timeline and the mixer. The dock draws the mixer's header (its Console / Cards switch), so the mixer has none.
    wireParts (store);
    auto tlv = std::make_unique<TimelineView> (store);
    timelinePart = tlv.get();
    setTimeline (std::move (tlv));
    auto mix = std::make_unique<MixerView> (store, false);
    mixerPart = mix.get();
    setDock (std::move (mix));
    setDockLibrary (std::make_unique<LibraryView> (store, true, [this] { return timelinePart; }));
    // The output meter in the transport opens the master bus panel, as on the Mac.
    transport().onShowMaster = [this] {
        if (! mixerPart) return;
        auto* m = transport().meterFrame();
        mixerPart->openMasterPanel (m, m->localBounds());
    };
    transport().onLoopSelection = [this] { tl::loopSelection (store); };

    picture.onPopOut = [this] (bool out) { popOutPicture (out); };
    dock.onPopOut = [this] (const std::string& w) { popOutDock (w); };

    // One handle resizes picture against timeline.
    auto tlStart = std::make_shared<float> (0.0f);
    pictureHandle->nudge = 1.5f;   // the timeline starts with a 2 pt coloured band
    pictureHandle->onStart = [this, tlStart] { *tlStart = timeline.height() - 1; };
    pictureHandle->onDrag = [this, tlStart] (float d) { timelineHeight = std::max (180.0f, *tlStart - d); layout(); };
    auto dockStart = std::make_shared<float> (0.0f);
    dockHandle->onStart = [this, dockStart] { *dockStart = dock.height() - 1; };
    dockHandle->onDrag = [this, dockStart] (float d) {
        store.settings().set ("dockHeight", std::min (std::max (326.0f, height() - 380), std::max (326.0f, *dockStart - d)));
        layout();
    };
    auto browserStart = std::make_shared<float> (0.0f);
    browserHandle->onStart = [this, browserStart] { *browserStart = browser.width(); };
    browserHandle->onDrag = [this, browserStart] (float d) { store.settings().set ("browserWidth", std::clamp (*browserStart + d, 300.0f, 520.0f)); layout(); };
    browserHandle->onReset = [this] { store.settings().set ("browserWidth", 380); layout(); };

    onCloseRequested().set ([this] {
        // Closing keeps the work: the session is saved first, as Restart Now and switching tabs do.
        store.save();
        // The windows of its own go with the main one.
        if (dockWindow) dockWindow->close();
        if (pictureWindow) pictureWindow->close();
        if (room) room->close();
        return true;
    });

    // The sheets (Settings, Export, Check the Mix) over everything, the A/B/C switch beside the transport, and the Room.
    versions = std::make_unique<VersionSwitch> (store);
    versions->onChange = [this] { layout(); };
    addChild (versions.get());
    sheets = std::make_unique<SheetLayer> (store);
    addChild (sheets.get());
    toolbar->onRoom = [this] { openRoom(); };
    // The opening and, when the last run crashed, the bar about its report (Extras.swift).
    crashBar = std::make_unique<Extras::CrashBar> (store);
    addChild (crashBar.get());
    updateBar = std::make_unique<UpdateBar> (store);
    updateBar->blocked = [this] { return crashBar && crashBar->isVisible(); };
    addChild (updateBar.get());
    splash = std::make_unique<Extras::Splash>();
    addChild (splash.get());
    splash->start (store);

    listenToken = store.listen ([this] { storeChanged(); });
    storeChanged();
}

void MainWindow::openRoom() {
    if (! room) {
        room = std::make_unique<RoomWindow> (store);
        room->onClosed = [this] { room.reset(); };
        room->open();
    } else if (room->window()) {
#ifdef _WIN32
        SetForegroundWindow ((HWND) room->window()->nativeHandle());
#endif
    }
}

MainWindow::~MainWindow() {
    store.unlisten (listenToken);
    PluginWindows::closeAll();
    // The Claude panel in the side slot uses the agents: it goes first.
    side.hold (nullptr);
    claude.reset();
    if (dockWindow) { auto part = dockWindow->take(); dockWindow.reset(); }
    pictureWindow.reset();
    room.reset();
}

void MainWindow::setTimeline (std::unique_ptr<visage::Frame> f) { timeline.hold (std::move (f)); }
void MainWindow::setDock (std::unique_ptr<visage::Frame> f) { dock.setMixer (std::move (f)); }
void MainWindow::setDockLibrary (std::unique_ptr<visage::Frame> f) { dock.setLibrary (std::move (f)); }
void MainWindow::setBrowser (std::unique_ptr<visage::Frame> f) { browser.hold (std::move (f)); }
void MainWindow::setSide (std::unique_ptr<visage::Frame> f) {
    if (claude) claude->setInspector (std::move (f)); else side.hold (std::move (f));
}
void MainWindow::setPicture (std::unique_ptr<visage::Frame> f) { picture.setPicture (std::move (f)); }

void MainWindow::storeChanged() {
    if (store.theme != theme) {
        theme = store.theme;
        Theme::setCurrent (theme);
        store.say ("Backdrop \xc2\xb7 " + Theme::current().name);
        titleStyled = false;
    }
    const bool glass = Theme::glass();
    flag.refresh();
    for (GlassPanel* g : std::initializer_list<GlassPanel*> { &browser, &timeline, &side, &dock, toolbar.get(), tabs.get(), &picture.transport(), &picture.tools() })
        g->refreshLook();
    toolbar->refresh();
    tabs->redraw();
    if (store.toast && store.toast->at != toast->shownAt) toast->show (*store.toast, width());
    auto t = store.project.name.empty() || store.project.name == "Untitled" ? std::string ("momolay") : store.project.name + " \xc2\xb7 momolay";
    if (t != title) { title = t; setTitle (t); }
    layout();
    redraw();
    // The backdrop's picture decides whether panels are glass: every part redraws with the new look.
    if (Theme::glass() != glass) store.changed();
}

void MainWindow::resized() { layout(); }

void MainWindow::layout() {
    const float W = width(), H = height();
    if (W < 1 || H < 1) return;
    flag.setBounds (0, 0, W, H);
    float x = 0, right = W;
    if (store.browser) {
        const float bw = std::clamp ((float) store.settings().number ("browserWidth", 380), 300.0f, 520.0f);
        browser.setVisible (true);
        browser.setBounds (0, 0, bw, H);
        browserHandle->setVisible (true);
        browserHandle->setBounds (bw - 5, 0, 9, H);
        x = bw;
    } else { browser.setVisible (false); browserHandle->setVisible (false); }
    if (store.sideOpen()) {
        side.setVisible (true);
        side.setBounds (W - Metrics::inspector, 0, Metrics::inspector, H);
        right = W - Metrics::inspector;
    } else side.setVisible (false);
    const float cw = std::max (0.0f, right - x);

    // The dock under the timeline takes its height first; the picture always keeps at least 160. With the dock open
    // the timeline may go down to 150, so the picture keeps 230.
    const bool docked = ! store.dock.empty();
    const float least = docked ? 150.0f : 180.0f;
    const float dockH = docked ? std::min (std::max (326.0f, (float) store.settings().number ("dockHeight", 360)), std::max (326.0f, H - 230 - least)) : 0.0f;
    const float maxTimeline = std::max (least, H - (docked ? 230.0f : 220.0f) - dockH);
    const float tl = std::min (maxTimeline, std::max (least, timelineHeight));
    const float pictureH = std::max (0.0f, H - tl - 1 - (docked ? dockH + 1 : 0.0f));

    picture.setBounds (x, 0, cw, pictureH);
    timeline.setBounds (x, pictureH, cw, tl + 1);
    pictureHandle->setBounds (x, pictureH - 4, cw, 9);
    if (docked) {
        dock.setVisible (true);
        dock.setBounds (x, pictureH + 1 + tl, cw, dockH + 1);
        dockHandle->setVisible (true);
        dockHandle->setBounds (x, pictureH + 1 + tl - 4, cw, 9);
    } else { dock.setVisible (false); dockHandle->setVisible (false); }

    // The flag draws itself out of focus behind the panels.
    flag.setPanes (x, right, pictureH);
    const float tw = toolbar->idealWidth();
    toolbar->setBounds (std::round (W - 10 - tw), 6, tw, Toolbar::h);
    // The tabs sit at the top centre of the picture, clear of the toolbar; hidden when there is no room for them.
    {
        const float limit = std::min (right, W - 10 - tw) - 10;
        const float ww = std::min (tabs->idealWidth(), std::max (0.0f, limit - x - 10));
        const float tx = std::clamp (std::round (x + cw / 2 - ww / 2), x + 10, std::max (x + 10, limit - ww));
        tabs->setVisible (! store.tabs.empty() && ww >= 80 && ! store.pictureOut);
        tabs->setBounds (tx, 6, ww, SessionTabs::h);
    }
    hints.place (W, H);
    if (versions) {
        versions->setVisible (versions->wanted() && ! store.pictureOut);
        if (versions->wanted()) {
            auto tb = picture.transport().bounds();
            const float vw = versions->idealWidth();
            versions->setBounds (std::round (x + tb.x() - vw - 8), std::round (tb.y() + (tb.height() - VersionSwitch::h) / 2), vw, VersionSwitch::h);
        }
    }
    if (sheets) sheets->setBounds (0, 0, W, H);
    if (splash) splash->setBounds (0, 0, W, H);
    if (crashBar) crashBar->setBounds (std::round (x + cw / 2 - Extras::CrashBar::kWidth / 2), std::round (pictureH - Extras::CrashBar::kHeight - 14), Extras::CrashBar::kWidth, Extras::CrashBar::kHeight);
    if (updateBar) updateBar->setBounds (std::round (x + cw / 2 - UpdateBar::kWidth / 2), 64, UpdateBar::kWidth, UpdateBar::kHeight);   // under the session tabs, clear of the transport
}

void MainWindow::styleTitleBar() {
#ifdef _WIN32
    if (! window()) return;
    Look::setNativeWindow (window()->nativeHandle());
    if (titleStyled) return;
    titleStyled = true;
    Look::styleTitleBar (window()->nativeHandle());
#endif
}

void MainWindow::draw (visage::Canvas& c) {
    styleTitleBar();
    // Keys work from the start, before anything has been clicked: the window takes them until a part does.
    if (! focusTaken && window()) { focusTaken = true; requestKeyboardFocus(); }
    c.setColor (vc (Theme::bg()));
    c.fill (0, 0, width(), height());
}

void MainWindow::popOutDock (const std::string&) {
    if (dockWindow) return;
    std::string which;
    auto part = dock.takeContent (which);
    store.dock.clear();
    const bool mixer = which != "library";
    if (mixer && mixerPart) mixerPart->setDocked (false);
    dockWindow = std::make_unique<PopOutWindow> (mixer ? "Mixer" : "Library", std::move (part), [this, which] {
        if (! dockWindow) return;
        if (which != "library" && mixerPart) mixerPart->setDocked (true);
        dock.putBack (which, dockWindow->take());
        dockWindow.reset();
        store.changed();
    });
    // The Mac's mixer window opens at 900 by 520 (FoleyApp.swift), tall enough for the tall cards.
    dockWindow->show (visage::Dimension::logicalPixels (900), visage::Dimension::logicalPixels (mixer ? 520 : 420));
    store.changed();
}

void MainWindow::popOutPicture (bool out) {
    if (out && ! pictureWindow) {
        auto view = std::make_unique<FilmView> (store);
        view->setMatte (true);
        view->showSubtitles();
        store.pictureOut = true;
        pictureWindow = std::make_unique<PopOutWindow> ("Picture", std::move (view), [this] {
            pictureWindow.reset();
            store.pictureOut = false;
            store.changed();
        });
        pictureWindow->show (visage::Dimension::logicalPixels (960), visage::Dimension::logicalPixels (540));
        store.changed();
    } else if (! out && pictureWindow) {
        pictureWindow->close();
    }
}

bool MainWindow::keyPress (const visage::KeyEvent& k) {
    using visage::KeyCode;
    const auto key = k.keyCode();
    // A sheet takes every key while it is up.
    if (sheets && sheets->isOpen()) return sheets->keyPress (k);
    // The one place Space, Ctrl+Z and Ctrl+Shift+Z are handled, whichever part has the keyboard.
    if (key == KeyCode::Space && ! k.isShiftDown() && ! k.isMainModifier() && ! k.isAltDown()) { store.togglePlay(); return true; }
    if (k.isMainModifier() && ! k.isAltDown() && key == KeyCode::Z) { if (k.isShiftDown()) store.redo(); else store.undo(); return true; }
    if (k.isMainModifier() && k.isAltDown()) {
        if (key == KeyCode::M) { store.toggleDock ("mixer"); return true; }
        if (key == KeyCode::L) { store.browser = ! store.browser; if (store.browser && store.dock == "library") store.dock.clear(); store.changed(); return true; }
        if (key == KeyCode::I) { store.toggleSide(); return true; }
        if (key == KeyCode::U) { ops::setSubtitlesOn (store, ! ops::subtitlesOn (store)); return true; }   // Show / Hide Subtitles
    }
    if (k.isMainModifier() && k.isAltDown() && key == KeyCode::K) { sheets->open ("cutcheck"); return true; }
    if (k.isMainModifier() && k.isShiftDown() && key == KeyCode::I) { Versions::chooseRevision (store); return true; }
    if (k.isMainModifier() && ! k.isAltDown() && key == KeyCode::R) { openRoom(); return true; }
    if (FileMenu::key (store, k)) return true;
    if (k.isMainModifier() && key == KeyCode::K) { store.showClaude = ! store.showClaude; store.changed(); return true; }
    // Esc puts the assistant away (FoleyApp.swift's key monitor).
    if (key == KeyCode::Escape && store.showClaude && ! store.showExport && ! store.showSettings) { store.showClaude = false; store.changed(); return true; }
    if (k.isMainModifier() && key == KeyCode::E) { store.showExport = true; store.changed(); return true; }
    if (k.isMainModifier() && key == KeyCode::Comma) { store.showSettings = true; store.changed(); return true; }
    if (key == KeyCode::Backslash && ! k.isMainModifier()) { store.setFilmOnly (! store.filmOnly); return true; }
    // Everything else the part with the keyboard left: the timeline's commands (tools, delete, split, nudge, loop...).
    if (timelinePart && timelinePart->handleKey (k)) return true;
    return false;
}

} // namespace mt
