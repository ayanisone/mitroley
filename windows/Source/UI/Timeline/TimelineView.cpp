// The timeline as a whole: scale, scrolling, zoom, the playhead clock and the keyboard (TimelineView.swift,
// TimelineHost.swift, TimelineScroll.swift, and the timeline's commands from FoleyApp.swift).
#include "TimelineView.h"
#include "TimelinePrivate.h"

namespace mt {

using namespace tl;

TimelineView::TimelineView (Store& s) : store (s) {
    setAcceptsKeystrokes (true);
    sh = std::make_unique<Shared> (store);
    sh->redrawAll = [this] {
        lanes->redraw(); pinned->redraw(); headers->redraw(); corner->redraw();
    };
    sh->scrollTo = [this] (float x, float y) { targetX = x; targetY = y; scrollClock->stop(); setScroll (x, y); };
    sh->focus = [this] { requestKeyboardFocus(); };

    lanes = std::make_unique<Lanes> (*sh);
    pinned = std::make_unique<Pinned> (*sh);
    headers = std::make_unique<Headers> (*sh);
    corner = std::make_unique<Corner> (*sh);
    hbar = std::make_unique<GlassBar> (false, [this] (float x) { targetX = x; scrollClock->stop(); setScroll (x, sh->scrollY); });
    vbar = std::make_unique<GlassBar> (true, [this] (float y) { targetY = y; scrollClock->stop(); setScroll (sh->scrollX, y); });
    scrollClock = std::make_unique<Clock>();
    zoomClock = std::make_unique<Clock>();
    playClock = std::make_unique<Clock>();
    fitClock = std::make_unique<Clock>();

    addChild (lanes.get());
    addChild (pinned.get());
    addChild (headers.get());
    addChild (corner.get());
    addChild (hbar.get());
    addChild (vbar.get());
    hbar->setOnTop (true);
    vbar->setOnTop (true);

    zoomTarget = store.zoom;
    vzoomTarget = store.vzoom;
    listenToken = store.listen ([this] { changed(); });
    peakToken = PeakCache::shared().listen ([this] { lanes->redraw(); });
    setPalette (&timelinePalette());
    changed();
}

TimelineView::~TimelineView() {
    store.unlisten (listenToken);
    PeakCache::shared().unlisten (peakToken);
}

void TimelineView::init() {
    visage::Frame::init();
    setPalette (&timelinePalette());
}

void TimelineView::draw (visage::Canvas&) {}

// MARK: - Scale and layout

void TimelineView::updateScale() {
    float visible = std::max (300.0f, width() - side);
    // The timeline is scaled to the width it last settled at, not the width of this instant: while the window or the
    // side panel is being resized it keeps its scale, and is fitted once when the resizing stops.
    float fit = fitWidth > 0 ? fitWidth : visible;
    // Fitting means fitting everything: the film, or the last sound when sound runs on past it.
    double duration = std::max (1.0, store.project.extent());
    // Up to four points for every sample of sound, but never a timeline more than three million points wide.
    zoomCap = std::max (40.0, std::min (192000.0, 3000000.0 / std::max (1.0, store.project.reach())) / std::max (0.001, (fit - 24) / duration));
    if (! std::isfinite (store.zoom) || store.zoom < 1) store.zoom = 1;
    if (store.zoom > zoomCap) store.zoom = zoomCap;
    sh->pps = (fit - 24) / duration * store.zoom;
    Project::viewFloor = fit / sh->pps;
}

void TimelineView::resized() {
    float visible = std::max (300.0f, width() - side);
    if (width() <= side) { updateScale(); layoutParts(); return; }   // not laid out yet
    if (fitWidth == 0) fitWidth = visible;
    else if (visible != fitWidth) {
        pendingFit = visible;
        fitAt = nowSeconds();
        fitClock->run ([this] (double) {
            if (nowSeconds() - fitAt < 0.18) return true;
            fitWidth = pendingFit;
            updateScale();
            clampScroll();
            scrolled();
            return false;
        });
    }
    updateScale();
    layoutParts();
    clampScroll();
    scrolled();
}

void TimelineView::layoutParts() {
    const float w = width(), h = height(), bar = 11;
    lanes->setBounds (0, 0, w, h);
    pinned->setBounds (side, 0, std::max (0.0f, w - side), pinnedH);
    corner->setBounds (0, 0, side, pinnedH);
    headers->setBounds (0, pinnedH, side, std::max (0.0f, h - pinnedH));
    hbar->setBounds (side, std::max (0.0f, h - bar), std::max (0.0f, w - side - bar), bar);
    vbar->setBounds (std::max (0.0f, w - bar), pinnedH, bar, std::max (0.0f, h - pinnedH - bar));
    headers->layoutEditor();
}

void TimelineView::changed() {
    sh->layout = layoutRows (store);
    if (std::abs (store.zoom - zoomTarget) > 1e-9 && ! zoomClock->running()) zoomTarget = store.zoom;
    if (std::abs (store.vzoom - vzoomTarget) > 1e-9) vzoomTarget = store.vzoom;
    if (store.tool != Tool::marquee) sh->marquee.reset();
    updateScale();
    clampScroll();
    for (auto* g : { (Glass*) pinned.get(), (Glass*) headers.get(), (Glass*) corner.get() }) g->syncGlass();
    corner->sync();
    scrolled();
    sh->redrawAll();

    bool now = store.engine().isPlaying();
    if (now && ! playing) {
        playing = true;
        playClock->run ([this] (double dt) {
            followPlayhead();
            headers->meters (dt);
            if (store.engine().isPlaying()) return true;
            playing = false;
            followPlayhead();
            return headers->meters (dt);   // let the meters fall, then stop
        });
    } else if (! now) followPlayhead();
}

// MARK: - Scrolling

void TimelineView::clampScroll() {
    float maxX = std::max (0.0f, side + sh->contentWidth() - width());
    float maxY = std::max (0.0f, pinnedH + std::max (sh->layout.lanesHeight, sh->layout.headersHeight) - height());
    sh->scrollX = clamp (sh->scrollX, 0.0f, maxX);
    sh->scrollY = clamp (sh->scrollY, 0.0f, maxY);
    targetX = clamp (targetX, 0.0f, maxX);
    targetY = clamp (targetY, 0.0f, maxY);
}

void TimelineView::setScroll (float x, float y) {
    float ox = sh->scrollX, oy = sh->scrollY;
    sh->scrollX = x; sh->scrollY = y;
    clampScroll();
    if (sh->scrollX == ox && sh->scrollY == oy) return;
    if (sh->scrollX != ox) { hbar->show(); pinned->redraw(); }
    if (sh->scrollY != oy) { vbar->show(); headers->redraw(); headers->layoutEditor(); }
    lanes->redraw();
    scrolled();
}

/// Puts the things that follow the scroll in place: the bars and the playhead.
void TimelineView::scrolled() {
    float lanesW = std::max (0.0f, width() - side);
    hbar->set (lanesW, sh->contentWidth(), sh->scrollX);
    float lanesH = std::max (0.0f, height() - pinnedH);
    vbar->set (lanesH, std::max (sh->layout.lanesHeight, sh->layout.headersHeight), sh->scrollY);
    lastHead = -1;
    followPlayhead();
}

void TimelineView::followPlayhead() {
    double t = store.playhead();
    if (t == lastHead) return;
    lastHead = t;
    float x = lanes->xOf (t);
    lanes->playhead.setVisible (x >= side - 1 && x <= width() + 2);
    lanes->playhead.setBounds (x - 2, pinnedH, 4, std::max (0.0f, height() - pinnedH));
    float px = pinned->xOf (t);
    pinned->playhead.setVisible (px >= -6 && px <= pinned->width() + 6);
    pinned->playhead.setBounds (px - 5.5f, 0, 11, pinnedH);
}

// A sound dragged out of the library: the lanes follow it as they follow a file dragged in from Explorer.
void TimelineView::dragSound (const std::string& file) { lanes->dragFilesEnter ({ file }); }
void TimelineView::dropSound (const std::string& file) { lanes->dropFiles ({ file }); }
void TimelineView::endSoundDrag() { lanes->dragFilesExit(); }

void TimelineView::scrollToTime (double t) {
    sh->scrollTo ((float) (t * sh->pps), sh->scrollY);
}

bool TimelineView::mouseWheel (const visage::MouseEvent& e) {
    float dx = e.precise_wheel_delta_x != 0 ? e.precise_wheel_delta_x : e.wheel_delta_x;
    float dy = e.precise_wheel_delta_y != 0 ? e.precise_wheel_delta_y : e.wheel_delta_y;
    if (dx == 0 && dy == 0) return false;

    if (e.isCtrlDown()) {
        // Pinch: Ctrl + wheel, which is also what a Windows touchpad sends for a pinch. With Alt it sets track height.
        float d = dy != 0 ? dy : dx;
        if (e.isAltDown()) {
            // Track height, continuously: the row under the pointer stays under the pointer (TimelineView.rowOffset).
            const float py = std::max (0.0f, e.position.y - pinnedH);
            const float before = sh->scrollY + py;
            const double from = store.vzoom;
            vzoomTarget = clamp (vzoomTarget * std::exp (d * 0.12), 0.75, 3.0);
            if (! std::isfinite (vzoomTarget)) vzoomTarget = 1;
            const float after = rowOffset (before, from, vzoomTarget);
            store.vzoom = vzoomTarget;
            changed();
            targetY = after - py;
            scrollClock->stop();
            setScroll (sh->scrollX, targetY);
            return true;
        }
        float x = std::max (0.0f, e.position.x - side);
        zoomX = x;
        zoomTime = (sh->scrollX + x) / sh->pps;
        zoomTarget = clamp (zoomTarget * std::exp (d * 0.18), 1.0, zoomCap);
        if (! std::isfinite (zoomTarget)) zoomTarget = store.zoom;
        // Glides to the zoom the wheel asked for, keeping the moment under the pointer under the pointer.
        zoomClock->run ([this] (double dt) {
            double z = store.zoom;
            double k = 1 - std::exp (-dt / 0.06);
            double next = std::exp (std::log (z) + (std::log (zoomTarget) - std::log (z)) * k);
            bool done = std::abs (std::log (zoomTarget) - std::log (next)) < 0.002;
            if (done) next = zoomTarget;
            zoomAt (next, zoomX);
            if (done) store.changed();   // once settled, for anything else that reads the zoom
            return ! done;
        });
        return true;
    }
    if (e.isShiftDown() && dx == 0) { dx = -dy; dy = 0; }

    // One notch of a mouse wheel moves most of a track, not a sliver of one; a touchpad moves with the fingers.
    const float line = 48;
    bool notch = std::abs (dy - std::round (dy)) < 1e-4 && std::abs (dx - std::round (dx)) < 1e-4;
    if (! notch) {
        targetX = sh->scrollX + dx * line;
        targetY = sh->scrollY - dy * line;
        scrollClock->stop();
        setScroll (targetX, targetY);
        return true;
    }
    if (! scrollClock->running()) { targetX = sh->scrollX; targetY = sh->scrollY; }
    targetX += dx * line * 1.5f;
    targetY -= dy * line * 1.5f;
    clampScroll();
    scrollClock->run ([this] (double dt) {
        float k = (float) (1 - std::exp (-dt / 0.05));
        float x = sh->scrollX + (targetX - sh->scrollX) * k, y = sh->scrollY + (targetY - sh->scrollY) * k;
        bool done = std::abs (targetX - x) < 0.5f && std::abs (targetY - y) < 0.5f;
        if (done) { x = targetX; y = targetY; }
        setScroll (x, y);
        return ! done;
    });
    return true;
}

float TimelineView::rowOffset (float y, double from, double to) const {
    // Only track rows change height (bus rows and automation lanes do not, and tracks stop at a least and a most), so
    // the place is worked out row by row: the same row, the same share of the way down it, before and after.
    auto height = [] (const Track& t, double z) { return (float) std::min (320.0, std::max (46.0, t.height.value_or ((double) Metrics::track) * z)); };
    float before = 0, after = 0;
    auto pass = [&] (float a, float b) -> std::optional<float> {
        if (y < before + a) return after + (y - before) / std::max (1.0f, a) * b;
        before += a; after += b;
        return {};
    };
    for (auto& r : sh->layout.rows) {
        if (r.kind == RowBox::Kind::track) {
            if (auto* t = sh->track (r)) { if (auto v = pass (height (*t, from), height (*t, to))) return *v; continue; }
        }
        if (r.kind == RowBox::Kind::master) break;
        if (auto v = pass (r.h, r.h)) return *v;
    }
    return after + (y - before);
}

void TimelineView::zoomAt (double zoom, float x) {
    store.zoom = zoom;
    updateScale();
    float sx = (float) (zoomTime * sh->pps) - x;
    sh->scrollX = sx;
    targetX = sx;
    clampScroll();
    hbar->show();
    scrolled();
    lanes->redraw(); pinned->redraw();
}

// MARK: - Taps

void TimelineView::tapOn (std::optional<std::string> trackId) {
    sh->tapTrack = trackId;
    sh->taps.clear();
    lanes->redraw();
}

const std::vector<double>& TimelineView::taps() const { return sh->taps; }

// MARK: - Keys

bool TimelineView::keyPress (const visage::KeyEvent& e) { return handleKey (e); }

bool TimelineView::handleKey (const visage::KeyEvent& e) {
    using K = visage::KeyCode;
    auto& s = store;
    const auto k = e.keyCode();
    const bool ctrl = e.isMainModifier(), alt = e.isAltDown(), shift = e.isShiftDown();

    // The menu commands (FoleyApp.swift), Command as Ctrl and Option as Alt.
    if (ctrl && alt) {
        if (k == K::Up || k == K::Down) {
            if (auto id = selectedTrack (s)) moveTrack (s, *id, k == K::Up ? -1 : 1);
            return true;
        }
        return false;
    }
    if (ctrl) {
        switch (k) {
            case K::D: if (shift) return false; duplicateClip (s); return true;
            case K::T: if (shift) return false; splitClip (s); return true;
            case K::F: if (shift) return false; crossfade (s); return true;
            case K::B: if (shift) return false; splitScene (s, s.playhead()); return true;
            case K::L: if (shift) clearLoop (s); else loopSelection (s); return true;
            case K::G: if (shift) return false; groupByKind (s); return true;
            default: return false;
        }
    }
    if (alt) {
        switch (k) {
            case K::Comma: nudge (s, -1); return true;
            case K::Period: nudge (s, 1); return true;
            case K::Number1: s.editMode = EditMode::slip; s.changed(); return true;
            case K::Number2: s.editMode = EditMode::snap; s.changed(); return true;
            case K::Number3: s.editMode = EditMode::grid; s.changed(); return true;
            default: return false;
        }
    }

    // Plain keys (the key monitor in FoleyApp.swift).
    if (! shift && (int) k >= 'a' && (int) k <= 'z' && k != K::T) {
        if (setToolByKey (s, (char) k)) {
            if (s.tool != Tool::marquee && sh->marquee) { sh->marquee.reset(); lanes->redraw(); }
            return true;
        }
    }
    switch (k) {
        case K::Escape:
            if (sh->marquee) { sh->marquee.reset(); lanes->redraw(); return true; }
            if (s.loopPending) { s.loopPending.reset(); s.changed(); return true; }
            return false;
        case K::Delete:
        case K::Backspace:
            if (sh->marquee) { auto m = *sh->marquee; sh->marquee.reset(); deleteMarquee (s, m); return true; }
            deleteSelection (s);
            return true;
        case K::Return:
        case K::Home:
            s.seek (0);
            return true;
        case K::T:
            if (! sh->tapTrack) return false;
            // A tap lands a little after the eye sees the foot: pull it back by a typical reaction lag.
            sh->taps.push_back (std::max (0.0, s.playhead() - (s.engine().isPlaying() ? 0.07 : 0)));
            lanes->redraw();
            s.changed();   // the inspector counts the marks
            return true;
        case K::Comma: if (s.selection.kind == Selection::Kind::none) return false; nudge (s, -1); return true;
        case K::Period: if (s.selection.kind == Selection::Kind::none) return false; nudge (s, 1); return true;
        case K::Left: s.seek (s.playhead() - 1 / std::max (1.0, s.project.fps)); return true;
        case K::Right: s.seek (s.playhead() + 1 / std::max (1.0, s.project.fps)); return true;
        default: break;
    }
    // 1 to 9 pick a take of the selected clip.
    if ((int) k >= '1' && (int) k <= '9') {
        int n = (int) k - '1';
        if (auto id = selectedClip (s)) {
            auto l = *s.project.locateClip (*id);
            if (n < (int) s.project.tracks[(size_t) l.first].clips[(size_t) l.second].takes.size()) {
                setActiveTake (s, *id, n);
                return true;
            }
        }
    }
    return false;
}

} // namespace mt
