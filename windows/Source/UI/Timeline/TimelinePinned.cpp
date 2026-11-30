// The strip pinned on top (TimelineView.swift RulerView, FilmstripView, SceneLane, SceneBlock; TimelineHost.swift
// PinnedRoot): ruler with the loop region, the filmstrip, and the scenes with their boundaries.
#include "TimelinePrivate.h"

namespace mt::tl {

namespace {
constexpr float rulerH = Metrics::ruler, filmTop = Metrics::ruler, sceneTop = Metrics::ruler + Metrics::film;
}

Pinned::Pinned (Shared& s) : sh (s) {
    addChild (&playhead);
    playhead.setOnTop (true);
    filmToken = Filmstrip::shared().listen ([this] { redraw(); });
}

Pinned::~Pinned() { Filmstrip::shared().unlisten (filmToken); }

void Pinned::draw (visage::Canvas& c) {
    drawGlass (c, 0, 0, width(), height());
    drawRuler (c);
    drawFilm (c);
    drawScenes (c);
}

// MARK: - Ruler

void Pinned::drawRuler (visage::Canvas& c) {
    const auto& p = sh.project();
    const double pps = sh.pps;
    static const double steps[] = { 0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300 };
    double step = 600;
    for (double s : steps) if (s * pps >= 64) { step = s; break; }
    if (auto r = p.loopRange()) {
        // The loop region: bright while looping is on, faint while it is off.
        bool on = sh.store.loop;
        float x = xOf (r->lo), w = (float) (r->length() * pps);
        c.setColor (vc (Theme::accent().opacity (on ? 0.28 : 0.1)));
        c.fill (x, 0, w, rulerH);
        c.setColor (vc (Theme::accent().opacity (on ? 1 : 0.4)));
        c.fill (x, 0, w, 2);
    }
    double t = std::max (0.0, std::floor (sh.scrollX / pps / step) - 1) * step;
    const auto& f = font (9.5f, false);
    for (; t <= sh.reach() + 0.001; t += step) {
        float x = xOf (t);
        if (x > width()) break;
        c.setColor (white (0.25f));
        c.fill (x, rulerH - 7, 1, 7);
        int whole = (int) t;
        std::string text = step < 1 ? fmt ("%d:%04.1f", whole / 60, std::fmod (t, 60.0)) : fmt ("%d:%02d", whole / 60, whole % 60);
        c.setColor (white (0.45f));
        c.text (visage::String (text), f, visage::Font::kLeft, x + 4, 0, 60, rulerH - 4);
        c.setColor (white (0.14f));
        for (int k = 1; k < 4; ++k) c.fill (xOf (t + step * k / 4), rulerH - 3, 1, 3);
    }
    if (auto pend = sh.store.loopPending) {
        // A loop start waiting for its end: a line with a small flag.
        float x = xOf (*pend);
        c.setColor (vc (Theme::accent()));
        c.fill (x - 1, 0, 2, rulerH);
        c.triangle (x + 1, 0, x + 8, 3.5f, x + 1, 7);
    }
}

std::optional<double> Pinned::loopEdge (float x) const {
    auto r = sh.project().loopRange();
    if (! r) return {};
    float dl = std::abs (x - xOf (r->lo)), du = std::abs (x - xOf (r->hi));
    if (std::min (dl, du) > 6) return {};
    return dl <= du ? r->hi : r->lo;   // the edge that stays put
}

void Pinned::setLoopBetween (double lo0, double hi0) {
    double reach = sh.reach();
    double lo = std::min (lo0, std::max (0.0, reach - 0.05));
    setLoop (sh.store, lo, std::max (hi0, lo + 0.05));
    sh.store.commit();
    sh.store.setLoop (true);
}

/// First Ctrl-click marks a loop start; the second sets the loop. A second click on the mark cancels it.
void Pinned::commandClick (float x) {
    double t = timeAt (x);
    auto& s = sh.store;
    if (! s.loopPending) { s.loopPending = t; s.changed(); return; }
    double pend = *s.loopPending;
    s.loopPending.reset();
    if (std::abs (t - pend) * sh.pps <= 4) { s.changed(); return; }
    setLoopBetween (std::min (pend, t), std::max (pend, t));
}

/// From the context menu: moves one edge of the loop, or starts or finishes one.
void Pinned::setEdge (double t, bool start) {
    auto& s = sh.store;
    if (auto pend = s.loopPending) {
        if (start) { s.loopPending = t; s.changed(); }
        else { s.loopPending.reset(); setLoopBetween (std::min (*pend, t), std::max (*pend, t)); }
    } else if (auto r = s.project.loopRange()) {
        double other = start ? r->hi : r->lo;
        setLoopBetween (std::min (other, t), std::max (other, t));
    } else if (start) {
        s.loopPending = t; s.changed();
    } else {
        double from = s.playhead();
        setLoopBetween (std::min (from, t), std::max (from, t));
    }
}

void Pinned::rulerMenu (visage::Point at) {
    double t = timeAt (at.x);
    auto& s = sh.store;
    Menu m;
    m.item ("Set Loop Start Here", [this, t] { setEdge (t, true); });
    m.item ("Set Loop End Here", [this, t] { setEdge (t, false); });
    m.separator();
    m.item ("Loop Selection", [&s] { loopSelection (s); });
    m.item ("Clear Loop Region", [&s] { clearLoop (s); }, s.project.loopRange().has_value());
    m.show (this, at);
}

// MARK: - Filmstrip

void Pinned::drawFilm (visage::Canvas& c) {
    const auto& p = sh.project();
    const double length = p.video ? (p.video->duration > 0 ? p.video->duration : p.duration) : p.duration;
    const float x0 = xOf (0), w = std::max (1.0f, (float) (length * sh.pps));
    const float h = Metrics::film;
    auto file = videoFile (sh.store);
    if (! file.empty()) {
        auto key = utf8 (file);
        if (key != filmKey || ! film) {
            film = Filmstrip::shared().pictures (file, length);
            if (film) filmKey = key;
        }
    } else { film.reset(); filmKey.clear(); }

    if (! film || film->empty()) {
        c.setColor (vc (Theme::lane().opacity (0.8)));
        c.fill (x0, filmTop, w, h);
        return;
    }
    const auto& frames = *film;
    const float cell = w / (float) frames.size();
    c.saveState();
    c.trimClampBounds (std::max (0.0f, x0), filmTop, std::min (width(), x0 + w) - std::max (0.0f, x0), h);
    for (size_t i = 0; i < frames.size(); ++i) {
        float cx = x0 + cell * (float) i;
        if (cx + cell < 0 || cx > width()) continue;
        auto& f = frames[i];
        // Fills its cell, keeping its shape; whatever overhangs is cut off.
        float scale = std::max (cell / (float) f.width, h / (float) f.height);
        float dw = std::round ((float) f.width * scale), dh = std::round ((float) f.height * scale);
        c.saveState();
        c.trimClampBounds (cx, filmTop, cell, h);
        c.setColor (white (0.8f));
        c.image (f.file.data(), (int) f.file.size(), cx + (cell - dw) / 2, filmTop + (h - dh) / 2, dw, dh);
        c.restoreState();
    }
    c.restoreState();
}

// MARK: - Scenes

void Pinned::drawScenes (visage::Canvas& c) {
    const auto& p = sh.project();
    const float top = sceneTop, h = Metrics::scene;
    c.setColor (black (0.2f));
    c.fill (0, top, width(), h);
    auto scenes = p.scenes;
    std::stable_sort (scenes.begin(), scenes.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    if (scenes.empty())
        label (c, "No scenes yet. Import a video, or split at the playhead with Ctrl+B.", 11, false, vc (Theme::tertiary()),
               xOf (0) + 10, top, std::max (0.0f, width() - xOf (0) - 10), h);
    const auto none = Colour (0xffffffff).opacity (0.35);
    for (size_t i = 0; i < scenes.size(); ++i) {
        const auto& sc = scenes[i];
        float x = xOf (sc.start), w = std::max (2.0f, (float) ((sc.end - sc.start) * sh.pps) - 1);
        if (x + w < 0 || x > width()) continue;
        const Space* space = p.space (sc.spaceID);
        Colour colourOf = space ? colour (*space) : none;
        const SceneRegion* prev = i > 0 ? &scenes[i - 1] : nullptr;
        Colour prevColour = none;
        if (prev) if (auto* ps = p.space (prev->spaceID)) prevColour = colour (*ps);
        bool sel = selected (sh.store, Selection::Kind::scene, sc.id);
        const float by = top + 3, bh = h - 6;
        c.setColor (vc (colourOf.opacity (sel ? 0.5 : 0.26)));
        c.roundedRectangle (x, by, w, bh, 5);
        // The crossfade into this scene, drawn as a blend from the previous scene's colour.
        float blend = prev ? std::min (w * 0.6f, (float) (sc.transition * sh.pps) / 2) : 0;
        if (blend > 3) {
            c.saveState();
            c.trimClampBounds (x, by, blend, bh);
            c.setColor (visage::Brush::horizontal (vc (prevColour.opacity (0.45)), vc (prevColour.opacity (0))));
            c.roundedRectangle (x, by, blend + 6, bh, 5);
            c.restoreState();
        }
        c.saveState();
        c.trimClampBounds (x, by, w, bh);
        float cx = x + 7;
        c.setColor (vc (colourOf));
        c.circle (cx, by + bh / 2 - 3, 6);
        cx += 11;
        if (sc.status) {
            std::string tag = *sc.status == "new" ? "NEW" : "LONGER";
            float tw = textWidth (tag, 8.5f, true) + 9;
            c.setColor (vc (Theme::accent()));
            c.roundedRectangle (cx, by + bh / 2 - 6.5f, tw, 13, 6.5f);
            c.setColor (black (0.85f));
            c.text (visage::String (tag), font (8.5f, true), visage::Font::kCenter, cx, by + bh / 2 - 6.5f, tw, 13);
            cx += tw + 5;
        }
        float nameW = textWidth (sc.name, 11, true);
        label (c, sc.name, 11, true, vc (Theme::primary()), cx, by, x + w - cx - 4, bh);
        cx += nameW + 5;
        if (space && w > 150 && cx < x + w - 10)
            label (c, space->name, 10.5f, false, vc (Theme::secondary()), cx, by, x + w - cx - 4, bh);
        c.restoreState();
        if (sel) {
            c.setColor (white (0.85f));
            c.roundedRectangleBorder (x, by, w, bh, 5, 1);
        }
    }
    c.setColor (vc (Theme::line()));
    c.fill (0, top + h - 1, width(), 1);
}

const SceneRegion* Pinned::sceneAt (visage::Point pt, bool& edge) const {
    edge = false;
    if (pt.y < sceneTop || pt.y > sceneTop + Metrics::scene) return nullptr;
    auto& scenes = sh.project().scenes;
    std::vector<const SceneRegion*> sorted;
    for (auto& s : scenes) sorted.push_back (&s);
    std::stable_sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return a->start < b->start; });
    // The boundary handles first: 9 points wide, sitting over the join with the next scene.
    for (size_t i = 0; i + 1 < sorted.size(); ++i) {
        float end = xOf (sorted[i]->end);
        if (pt.x >= end - 6 && pt.x <= end + 3) { edge = true; return sorted[i]; }
    }
    for (auto* s : sorted) {
        float x = xOf (s->start), w = std::max (2.0f, (float) ((s->end - s->start) * sh.pps) - 1);
        if (pt.x >= x && pt.x <= x + w) return s;
    }
    return nullptr;
}

void Pinned::sceneMenu (const Uuid& id, visage::Point at) {
    auto& s = sh.store;
    const SceneRegion* sc = nullptr;
    for (auto& x : s.project.scenes) if (x.id == id) sc = &x;
    if (! sc) return;
    Menu m;
    m.item ("Split at Playhead", [&s] { splitScene (s, s.playhead()); });
    if (sc->status)
        m.item ("Mark as Done", [&s, id] {
            s.mutate ([id] (Project& p) { for (auto& x : p.scenes) if (x.id == id) x.status.reset(); });
        });
    m.item ("Delete Scene", [&s, id] { deleteScene (s, id); });
    m.show (this, at);
}

// MARK: - Gestures

void Pinned::mouseMove (const visage::MouseEvent& e) {
    hoverX = e.position.x;
    bool edge = false;
    if (e.position.y < rulerH) setCursorStyle (loopEdge (e.position.x) ? visage::MouseCursor::HorizontalResize : visage::MouseCursor::Arrow);
    else if (sceneAt (e.position, edge) && edge) setCursorStyle (visage::MouseCursor::HorizontalResize);
    else setCursorStyle (visage::MouseCursor::Arrow);
    hoverHint (hint, e.position.y < rulerH ? "Drag to move the playhead. Ctrl-click twice, or Shift-drag, to set a loop. Drag a loop edge to resize it, Alt-drag to move it." : "");
}

void Pinned::mouseExit (const visage::MouseEvent&) { hoverHint (hint, ""); setCursorStyle (visage::MouseCursor::Arrow); }

void Pinned::mouseDown (const visage::MouseEvent& e) {
    if (sh.focus) sh.focus();
    auto& s = sh.store;
    down = e.position;
    drag = Drag::none;
    const double t = timeAt (e.position.x);
    if (e.position.y < rulerH) {
        if (e.shouldTriggerPopup()) { rulerMenu (e.position); return; }
        // Drag moves the playhead, Shift-drag marks a loop, a loop edge resizes it, Alt-drag inside it moves it;
        // Ctrl-click twice sets one.
        if (e.isCtrlDown()) { drag = Drag::command; return; }
        if (e.isShiftDown()) { s.loopPending.reset(); drag = Drag::mark; a = t; return; }
        if (e.isAltDown()) if (auto r = s.project.loopRange(); r && r->contains (t)) { drag = Drag::move; a = t - r->lo; b = r->length(); return; }
        if (auto fixed = loopEdge (e.position.x)) { drag = Drag::edge; a = *fixed; return; }
        drag = Drag::scrub;
        s.seek (t);
        return;
    }
    if (e.position.y < sceneTop) {
        if (e.shouldTriggerPopup()) return;
        // Dragging the filmstrip moves the playhead with the pointer.
        drag = Drag::scrub;
        s.seek (std::max (0.0, (e.position.x + sh.scrollX) / sh.pps));
        return;
    }
    bool edge = false;
    auto* sc = sceneAt (e.position, edge);
    if (! sc) return;
    if (e.shouldTriggerPopup()) { sceneMenu (sc->id, e.position); return; }
    if (edge) {
        // The boundary between this scene and the next.
        std::vector<const SceneRegion*> sorted;
        for (auto& x : s.project.scenes) sorted.push_back (&x);
        std::stable_sort (sorted.begin(), sorted.end(), [] (auto* x, auto* y) { return x->start < y->start; });
        for (size_t i = 0; i + 1 < sorted.size(); ++i)
            if (sorted[i]->id == sc->id) {
                scene = sc->id; nextScene = sorted[i + 1]->id;
                sceneStart = sc->start; sceneEnd = sc->end; nextEnd = sorted[i + 1]->end;
                drag = Drag::scene;
                return;
            }
        return;
    }
    scene = sc->id;
    drag = Drag::sceneTap;
}

void Pinned::mouseDrag (const visage::MouseEvent& e) {
    auto& s = sh.store;
    const double t = timeAt (e.position.x);
    switch (drag) {
        case Drag::mark: setLoop (s, std::min (a, t), std::max (a, t)); break;
        case Drag::edge: {
            double lo = std::min (a, t), hi = std::max (a, t);
            if (hi - lo < 0.05) { if (t >= a) hi = lo + 0.05; else lo = hi - 0.05; }
            lo = std::max (0.0, lo); hi = std::min (sh.reach(), hi);
            s.live ([lo, hi] (Project& p) { p.loopStart = lo; p.loopEnd = hi; });
            break;
        }
        case Drag::move: {
            double lo = std::min (std::max (0.0, t - a), std::max (0.0, sh.reach() - b));
            double len = b;
            s.live ([lo, len] (Project& p) { p.loopStart = lo; p.loopEnd = lo + len; });
            break;
        }
        case Drag::scrub: s.seek (std::max (0.0, (e.position.x + sh.scrollX) / sh.pps)); break;
        case Drag::scene: {
            double x = sceneEnd + (e.position.x - down.x) / sh.pps;
            x = std::min (nextEnd - 0.1, std::max (sceneStart + 0.1, x));
            // Within 7 points of the playhead it lands on it.
            double head = s.playhead();
            if (std::abs (x - head) * sh.pps < 7) x = head;
            auto id = scene, next = nextScene;
            s.live ([=] (Project& p) {
                for (auto& sc : p.scenes) { if (sc.id == id) sc.end = x; if (sc.id == next) sc.start = x; }
            });
            break;
        }
        default: break;
    }
}

void Pinned::mouseUp (const visage::MouseEvent& e) {
    auto& s = sh.store;
    switch (drag) {
        case Drag::mark:
            if (! s.project.loopRange()) clearLoop (s); else s.commit();
            break;
        case Drag::command:
            if (std::hypot (e.position.x - down.x, e.position.y - down.y) < 3) commandClick (down.x);
            break;
        case Drag::edge: case Drag::move: case Drag::scene:
            s.commit();
            break;
        case Drag::sceneTap:
            select (s, Selection::of (Selection::Kind::scene, scene));
            break;
        default: break;
    }
    drag = Drag::none;
}

} // namespace mt::tl
