#include "SubtitlePlate.h"
#include "Commands/SubtitleOps.h"
#include "UI/Sheets/Sheet.h"

namespace mt {

namespace {
std::string pref (Store& s, const char* k, const char* fallback) { return s.settings().string (k, fallback); }
double prefNum (Store& s, const char* k, double fallback) { return s.settings().number (k, fallback); }
}

SubtitlePlate::SubtitlePlate (Store& s) : store (s), clock ([this] (double dt) { return tick (dt); }) {
    setVisible (false);
    Hints::attach (*this, "Drag the subtitle anywhere on or beside the picture. Double-click to put it back at the bottom.");
    token = store.listen ([this] { refresh(); if (store.engine().isPlaying()) clock.kick(); });
}

SubtitlePlate::~SubtitlePlate() { store.unlisten (token); }

bool SubtitlePlate::tick (double) {
    refresh();
    return store.engine().isPlaying();
}

void SubtitlePlate::place (visage::Bounds sp, visage::Bounds pic) {
    space = sp;
    picture = pic;
    shownKey.clear();
    refresh();
}

SubtitlePlate::Layout SubtitlePlate::layoutFor (const std::string& top, const std::string& main, float maxWidth) const {
    Layout l;
    l.size = (float) std::clamp (prefNum (store, "subtitleSize", 20), 12.0, 44.0);
    const float padH = l.size * 0.6f, inner = std::max (40.0f, maxWidth - 2 * padH);
    if (! top.empty()) l.top = wrapText (top, l.size * 0.72f, inner, false);
    l.main = wrapText (main, l.size, inner, true);
    float w = 0;
    for (auto& t : l.top) w = std::max (w, textWidth (t, l.size * 0.72f, false));
    for (auto& t : l.main) w = std::max (w, textWidth (t, l.size, true));
    l.w = std::ceil (std::min (w, inner) + 2 * padH);
    l.h = std::ceil ((float) l.top.size() * l.size * 0.72f * 1.3f + (l.top.empty() ? 0 : 2) + (float) l.main.size() * l.size * 1.3f + 2 * l.size * 0.3f);
    return l;
}

visage::Bounds SubtitlePlate::placeIn (const std::string& where, float w, float h, visage::Bounds sp, visage::Bounds pic, float x, float y) {
    const float cx = sp.x() + sp.width() / 2, cy = sp.y() + sp.height() / 2;
    float left = cx - w / 2, top = sp.bottom() - h;
    if (where == "top") {
        // Its top edge on the picture's top edge.
        top = pic.y();
    } else if (where == "left") {
        // Its right edge a small gap short of the picture's left edge.
        left = sp.x() + std::max (90.0f, pic.x() - sp.x() - gap) - w;
        top = cy - h / 2;
    } else if (where == "right") {
        left = sp.right() - std::max (90.0f, sp.right() - pic.right() - gap);
        top = cy - h / 2;
    } else if (where == "free") {
        left = sp.x() + x * sp.width() - w / 2;
        top = sp.y() + y * sp.height() - h / 2;
    }
    // Otherwise the bottom: its bottom edge on the bottom of the picture's space.
    return { std::round (left), std::round (top), w, h };
}

void SubtitlePlate::refresh() {
    const SubtitleLine* line = nullptr;
    if (ops::subtitlesOn (store) && store.project.subtitles && space.width() > 0)
        line = Subtitles::lineAt (*store.project.subtitles, store.playhead());
    if (! line) {
        if (isVisible()) setVisible (false);
        shownKey.clear();
        return;
    }
    const auto mode = Subtitles::modeFrom (pref (store, "subtitleMode", "english"));
    const auto w = Subtitles::words (*line, mode);
    const std::string where = held ? "free" : pref (store, "subtitlePlace", "bottom");
    const bool beside = where == "left" || where == "right";
    const float maxWidth = beside ? std::max (90.0f, picture.x() - space.x() - gap * 2) : space.width() * 0.9f;
    // Laid out again only when something it depends on changed.
    const std::string key = line->id + "|" + Subtitles::toString (mode) + "|" + where + "|" + std::to_string (maxWidth) + "|"
                            + std::to_string (prefNum (store, "subtitleSize", 20)) + "|" + std::to_string (prefNum (store, "subtitleX", 0.5)) + "|"
                            + std::to_string (prefNum (store, "subtitleY", 0.88)) + "|" + w.main + "|" + w.top.value_or ("");
    if (key == shownKey && isVisible()) return;
    shownKey = key;
    shown = layoutFor (w.top.value_or (""), w.main, maxWidth);
    visage::Bounds b;
    if (held) b = { std::round (held->x - shown.w / 2), std::round (held->y - shown.h / 2), shown.w, shown.h };
    else b = placeIn (where, shown.w, shown.h, space, picture, (float) prefNum (store, "subtitleX", 0.5), (float) prefNum (store, "subtitleY", 0.88));
    setBounds (b);
    if (! isVisible()) setVisible (true);
    redraw();
}

void SubtitlePlate::draw (visage::Canvas& c) {
    const float size = shown.size, radius = std::max (6.0f, size * 0.4f);
    const float back = (float) std::clamp (prefNum (store, "subtitleBack", 0.55), 0.0, 0.9);
    const float ink = (float) std::clamp (prefNum (store, "subtitleInk", 1.0), 0.35, 1.0);
    if (back > 0) {
        c.setColor (black (back));
        c.roundedRectangle (0, 0, width(), height(), radius);
    }
    float y = size * 0.3f;
    // A soft dark edge under the words, so they hold over a bright picture even with the plate turned right down.
    auto line = [&] (const std::string& t, float s, bool semibold, float alpha) {
        const float lh = s * 1.3f;
        drawText (c, t, s, semibold, black (0.85f * alpha), 0, y + 0.6f, width(), lh, visage::Font::kCenter);
        drawText (c, t, s, semibold, white (ink * alpha), 0, y, width(), lh, visage::Font::kCenter);
        y += lh;
    };
    for (auto& t : shown.top) line (t, size * 0.72f, false, 0.82f);
    if (! shown.top.empty()) y += 2;
    for (auto& t : shown.main) line (t, size, true, 1);
}

void SubtitlePlate::mouseDown (const visage::MouseEvent& e) {
    if (e.repeatClickCount() == 2) {
        held.reset();
        store.settings().set ("subtitlePlace", "bottom");
        store.settings().save();
        shownKey.clear();
        refresh();
        return;
    }
    grabOffset = { e.position.x - width() / 2, e.position.y - height() / 2 };
}

void SubtitlePlate::mouseDrag (const visage::MouseEvent& e) {
    if (! parent()) return;
    // The pointer in the parent's coordinates, less where on the plate it was taken.
    const float px = x() + e.position.x - grabOffset.x, py = y() + e.position.y - grabOffset.y;
    held = visage::Point { std::clamp (px, space.x() + 20, std::max (space.x() + 20, space.right() - 20)),
                           std::clamp (py, space.y() + 10, std::max (space.y() + 10, space.bottom() - 10)) };
    refresh();
}

void SubtitlePlate::mouseUp (const visage::MouseEvent&) {
    if (! held) return;
    store.settings().set ("subtitleX", (held->x - space.x()) / std::max (1.0f, space.width()));
    store.settings().set ("subtitleY", (held->y - space.y()) / std::max (1.0f, space.height()));
    store.settings().set ("subtitlePlace", "free");
    store.settings().save();
    held.reset();
    shownKey.clear();
    refresh();
}

// MARK: - Button

SubtitleButton::SubtitleButton (Store& s) : store (s) {
    setPressScale (0.9f);
    onClick = [] { if (SheetLayer::shown) SheetLayer::shown->open ("subtitles"); };
    Hints::attach (*this, "Subtitles: what is said in the film, in its own language, romanised or in English");
}

void SubtitleButton::draw (visage::Canvas& c) {
    const bool on = ops::subtitlesOn (store);
    const float s = scale(), w = width() * s, h = height() * s, x0 = (width() - w) / 2, y0 = (height() - h) / 2;
    c.setColor (black (0.55f));
    c.roundedRectangle (x0, y0, w, h, 6);
    // A captions bubble: a rounded box with two lines of words in it, filled when the subtitles are showing.
    const auto ink = on ? vc (Theme::accent()) : white (1);
    const float bw = 15 * s, bh = 11 * s, bx = width() / 2 - bw / 2, by = height() / 2 - bh / 2 - 0.5f;
    c.setColor (ink);
    if (on) c.roundedRectangle (bx, by, bw, bh, 3 * s);
    else c.roundedRectangleBorder (bx, by, bw, bh, 3 * s, 1.4f);
    c.setColor (on ? black (0.8f) : ink);
    c.rectangle (bx + 3 * s, by + 3.5f * s, 5 * s, 1.4f * s);
    c.rectangle (bx + 9 * s, by + 3.5f * s, 3 * s, 1.4f * s);
    c.rectangle (bx + 3 * s, by + 6.5f * s, 3 * s, 1.4f * s);
    c.rectangle (bx + 7 * s, by + 6.5f * s, 5 * s, 1.4f * s);
}

} // namespace mt
