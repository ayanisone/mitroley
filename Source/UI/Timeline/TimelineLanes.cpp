// The lanes (TimelineView.swift TrackLane, ClipView, CrossfadeView, FadeCurves, WaveCanvas, AutomationLane, GridLayer,
// LaneDrop; MoreUI.swift GroupLane; TimelineHost.swift LanesRoot). One frame draws only what is on screen.
#include "TimelinePrivate.h"
#include "TimelineCursor.h"
#include "Media/Media.h"

namespace mt::tl {

namespace {

visage::Color col (Colour c, float a = 1) { return vc (c.opacity (a)); }

/// y = top + h · (1 − gain) from x0 to x1, one point per pixel, only where it can be seen.
visage::Path curve (float x0, float x1, float top, float h, float lo, float hi, const std::function<float (float)>& gain) {
    visage::Path p;
    float a = std::max (x0, lo), b = std::min (x1, hi);
    if (b <= a) return p;
    float x = a;
    p.moveTo (x, top + h * (1 - gain (x)));
    while (x < b) {
        x = std::min (b, x + 1);
        p.lineTo (x, top + h * (1 - gain (x)));
    }
    return p;
}

float autoY (AutoParam p, double v, float top) {
    constexpr float pad = 8;
    return top + pad + (float) (1 - unit (p, v)) * (laneH - 2 * pad);
}

double autoValue (AutoParam p, float y, float top) {
    constexpr float pad = 8;
    return valueAtUnit (p, 1 - (double) ((y - top - pad) / (laneH - 2 * pad)));
}

/// The fade handle under a point inside a clip, if any. Handles win over the trim edges. True = the fade in.
std::optional<bool> fadeHandleAt (const Clip& c, double pps, float w, float x, float y) {
    if (! (w > 40) || y >= 14) return {};
    float inX = std::min (w - 5, std::max (5.0f, (float) (c.fadeIn * pps)));
    float outX = std::min (w - 5, std::max (5.0f, w - (float) (c.fadeOut * pps)));
    float dIn = std::abs (x - inX), dOut = std::abs (x - outX);
    if (std::min (dIn, dOut) >= 9) return {};
    return dIn <= dOut;
}

void dashedH (visage::Canvas& c, float x0, float x1, float y, float thick, float on, float off) {
    for (float x = x0; x < x1; x += on + off) c.fill (x, y, std::min (on, x1 - x), thick);
}

void dashedBox (visage::Canvas& c, float x, float y, float w, float h, float on, float off) {
    dashedH (c, x, x + w, y, 1, on, off);
    dashedH (c, x, x + w, y + h - 1, 1, on, off);
    for (float v = y; v < y + h; v += on + off) {
        c.fill (x, v, 1, std::min (on, y + h - v));
        c.fill (x + w - 1, v, 1, std::min (on, y + h - v));
    }
}

} // namespace

// MARK: - Geometry

Lanes::Lanes (Shared& s) : sh (s) {
    addChild (&playhead);
    playhead.setOnTop (true);
}

std::optional<Uuid> Lanes::trackUnder (float y) const {
    float cy = y - pinnedH + sh.scrollY;
    for (auto& r : sh.layout.rows) if (r.kind == RowBox::Kind::track && cy >= r.y && cy < r.bottom()) return r.id;
    return {};
}

// MARK: - Drawing

void Lanes::draw (visage::Canvas& c) {
    const float w = width(), h = height();
    c.setColor (vc (Theme::panel()));
    c.fill (0, 0, w, h);
    const float right = std::min (w, xOf (0) + sh.contentWidth());
    const float rowsTop = yOf (0);
    if (sh.store.showTimeGrid) drawGrid (c, std::max (0.0f, rowsTop), h, right);

    const auto& p = sh.project();
    for (auto& r : sh.layout.rows) {
        float y = yOf (r.y);
        if (y + r.h < 0 || y > h) continue;
        switch (r.kind) {
            case RowBox::Kind::group: drawGroup (c, r, right); break;
            case RowBox::Kind::track: if (auto* t = sh.track (r)) drawTrack (c, r, *t, right); break;
            case RowBox::Kind::lane: if (auto* t = sh.track (r); t && t->lane) drawLane (c, r, *t, *t->lane, right); break;
            case RowBox::Kind::master: {
                float x0 = std::max (0.0f, xOf (0));
                c.setColor (white (0.045f));
                c.fill (x0, y, right - x0, r.h);
                c.setColor (vc (Theme::line()));
                c.fill (x0, y + r.h - 1, right - x0, 1);
                break;
            }
        }
    }
    (void) p;
}

void Lanes::drawGrid (visage::Canvas& c, float top, float bottom, float right) {
    // Never closer than 7 pt: thin the lines out when zoomed far out.
    double step = sh.store.gridStep();
    int every = 1;
    while (step * every * sh.pps < 7) { every *= every == 1 ? 2 : (every == 2 ? 5 : 2); if (every > 100000) break; }
    step *= every;
    int major = std::max (1, (int) std::lround (1 / step));
    double t0 = std::max (0.0, timeAt (0));
    long long i = std::max (0LL, (long long) std::floor (t0 / step));
    for (; (double) i * step <= sh.reach() + 0.0001; ++i) {
        float x = xOf ((double) i * step);
        if (x > right) break;
        bool strong = step >= 1 || i % major == 0;
        c.setColor (gridColour (strong ? 0.22f : 0.09f));
        c.fill (x, top, 1, bottom - top);
    }
}

void Lanes::drawGroup (visage::Canvas& c, const RowBox& r, float right) {
    const auto& p = sh.project();
    const float y = yOf (r.y), x0 = std::max (0.0f, xOf (0));
    c.setColor (white (0.045f));
    c.fill (x0, y, right - x0, r.h);
    const TrackGroup* g = p.group (r.id);
    std::vector<const Track*> members;
    for (auto& t : p.tracks) if (t.groupID == r.id) members.push_back (&t);
    if (! members.empty()) {
        float row = std::min (5.0f, (r.h - 10) / (float) members.size());
        for (size_t i = 0; i < members.size(); ++i) {
            auto* t = members[i];
            float ty = y + 5 + (float) i * row;
            c.setColor (col (colour (t->kind), (g && g->mute) || t->mute ? 0.25f : 0.7f));
            for (auto& cl : t->clips) {
                float cx = xOf (cl.start), cw = std::max (1.5f, (float) (cl.duration * sh.pps));
                if (cx + cw < 0 || cx > width()) continue;
                c.roundedRectangle (cx, ty, cw, std::max (1.0f, row - 1), 1);
            }
        }
    }
    c.setColor (vc (Theme::line()));
    c.fill (x0, y + r.h - 1, right - x0, 1);
}

void Lanes::drawTrack (visage::Canvas& c, const RowBox& r, const Track& t, float right) {
    const auto& s = sh.store;
    const float y = yOf (r.y), x0 = std::max (0.0f, xOf (0));
    const auto kc = colour (t.kind);
    const bool dropping = sh.fileDrop && sh.fileDrop->track == t.id;
    visage::Color bg = sh.dropTrack == t.id ? col (kc, 0.12f)
                     : dropping ? col (kc, 0.05f)
                     : selected (s, Selection::Kind::track, t.id) ? white (0.045f) : vc (Theme::lane());
    c.setColor (bg);
    c.fill (x0, y, right - x0, r.h);

    // Scene boundaries carried down as guides.
    if (s.showSceneGrid) {
        c.setColor (white (0.1f));
        for (auto& sc : sh.project().scenes)
            if (sc.start > 0.01) { float x = xOf (sc.start); if (x >= 0 && x <= right) c.fill (x, y, 1, r.h); }
    }
    if (sh.tapTrack == t.id) {
        c.setColor (vc (Theme::accent()));
        for (double tap : sh.taps) c.roundedRectangle (xOf (tap) - 1, y + 8, 2, r.h - 16, 1);
    }

    const float ch = r.h - 8;
    for (auto& cl : t.clips) {
        float cx = xOf (cl.start), cw = std::max (4.0f, (float) (cl.duration * sh.pps));
        if (cx + cw < -2 || cx > width() + 2) continue;
        drawClip (c, t, cl, cx, y + 4, cw, ch);
    }
    for (auto& x : t.crossfades()) {
        float cx = xOf (x.start()), cw = std::max (1.0f, (float) (x.length() * sh.pps));
        if (cx + cw < 0 || cx > width()) continue;
        drawCrossfade (c, x, cx, y + 4, cw, ch);
    }
    if (sh.marquee && sh.marquee->track == t.id) {
        double a = std::min (sh.marquee->start, sh.marquee->end), b = std::max (sh.marquee->start, sh.marquee->end);
        float mx = xOf (a), mw = std::max (1.0f, (float) ((b - a) * sh.pps));
        c.setColor (white (0.16f));
        c.fill (mx, y, mw, r.h);
        c.setColor (white (0.8f));
        dashedBox (c, mx, y, mw, r.h, 4, 3);
    }
    c.setColor (vc (Theme::line()));
    c.fill (x0, y + r.h - 1, right - x0, 1);

    // Where a dragged sound will land: its own length drawn at the pointer, with the time it starts at.
    if (dropping) {
        float dx = xOf (sh.fileDrop->at), dw = std::max (3.0f, (float) (sh.fileDrop->length * sh.pps));
        c.setColor (col (kc, 0.28f));
        c.roundedRectangle (dx, y + 3, dw, r.h - 6, 5);
        c.setColor (col (kc));
        c.roundedRectangleBorder (dx, y + 3, dw, r.h - 6, 5, 1.5f);
        auto tc = timecode (sh.fileDrop->at, sh.project().fps);
        float tw = textWidth (tc, 10.5f, true) + 10;
        c.setColor (black (0.75f));
        c.roundedRectangle (dx + 5, y + 6, tw, 16, 4);
        c.setColor (white (1));
        c.text (visage::String (tc), font (10.5f, true), visage::Font::kCenter, dx + 5, y + 6, tw, 16);
        // The sound's name, as the tag under the pointer while it is carried (Library.swift's drag preview).
        if (! sh.fileDrop->name.empty()) {
            const float nw = std::min (260.0f, textWidth (sh.fileDrop->name, 11, true) + 16);
            c.setColor (vc (Theme::current().panel.mix (Colour::hex (0xffffff), 0.1)));
            c.roundedRectangle (dx + 5, y + 25, nw, 18, 9);
            c.setColor (white (0.2f));
            c.roundedRectangleBorder (dx + 5, y + 25, nw, 18, 9, 1);
            drawText (c, sh.fileDrop->name, 11, true, white (1), dx + 13, y + 25, nw - 16, 18);
        }
    }
}

void Lanes::drawClip (visage::Canvas& c, const Track& t, const Clip& cl, float x, float y, float w, float h) {
    const auto& s = sh.store;
    const bool sel = selected (s, Selection::Kind::clip, cl.id);
    const bool empty = cl.takes.empty();
    const bool muted = cl.muted.value_or (false);
    const float a = muted ? 0.32f : 1.0f;
    const auto kc = colour (t.kind);

    c.saveState();
    c.trimClampBounds (x - 1, y - 1, w + 2, h + 2);
    c.setColor (col (kc, (empty ? (sel ? 0.2f : 0.08f) : (sel ? 0.4f : 0.24f)) * a));
    c.roundedRectangle (x, y, w, h, 6);

    if (cl.take()) drawWave (c, cl, col (kc, 0.95f * a), x, y + 15, w, h - 18, a);
    drawFades (c, cl, x, y, w, h, a);

    // The title row: name, takes, loop.
    {
        c.saveState();
        c.trimClampBounds (x, y, w, 15);
        float right = x + w - 6;
        if (cl.loop) {
            Icon::draw (c, Icon::repeat, right - 9, y + 3, 9, white (0.92f * a));
            right -= 13;
        }
        if (cl.takes.size() > 1) {
            auto n = std::to_string (cl.activeTake + 1) + "/" + std::to_string (cl.takes.size());
            float tw = textWidth (n, 9, true) + 8;
            c.setColor (black (0.3f * a));
            c.roundedRectangle (right - tw, y + 2, tw, 11, 5.5f);
            c.setColor (white (0.92f * a));
            c.text (visage::String (n), font (9, true), visage::Font::kCenter, right - tw, y + 2, tw, 11);
            right -= tw + 5;
        }
        auto name = cl.pending > 0 && empty ? std::string ("Generating\xe2\x80\xa6") : cl.name;
        label (c, name, 10.5f, true, white (0.92f * a), x + 6, y, std::max (0.0f, right - x - 6), 15);
        c.restoreState();
    }
    if (cl.error && empty) Icon::draw (c, Icon::warning, x + w / 2 - 6, y + h / 2 - 6, 12, vc (Theme::danger()));

    // The border: dashed while the clip has no sound yet.
    visage::Color edge = sel ? white (0.9f) : col (kc, (empty ? 0.9f : 0.55f) * a);
    c.setColor (edge);
    if (empty) dashedBox (c, x, y, w, h, 4, 3);
    else c.roundedRectangleBorder (x, y, w, h, 6, sel ? 1.5f : 0.75f);
    c.restoreState();

    // Fade handles, over the edge, while hovered or selected.
    if ((hoverClip == cl.id || sel) && w > 40) {
        for (float hx : { std::min (w - 5, std::max (5.0f, (float) (cl.fadeIn * sh.pps))),
                          std::min (w - 5, std::max (5.0f, w - (float) (cl.fadeOut * sh.pps))) }) {
            c.setColor (black (0.35f));
            c.roundedRectangle (x + hx - 5, y + 0.5f, 10, 10, 3);
            c.setColor (white (1));
            c.roundedRectangle (x + hx - 4, y + 1, 8, 8, 2);
        }
    }
    if (muted) Icon::draw (c, Icon::speakerSlash, x + w - 13, y + 4, 9, white (0.9f));
    else if (s.tool == Tool::gain && sel && (std::abs (cl.gain) > 0.01 || (origin && origin->id == cl.id))) {
        auto g = fmt ("%+.1f dB", cl.gain);
        float tw = textWidth (g, 9.5f, true) + 10;
        c.setColor (black (0.55f));
        c.roundedRectangle (x + w - tw - 3, y + 3, tw, 15, 7.5f);
        c.setColor (white (1));
        c.text (visage::String (g), font (9.5f, true), visage::Font::kCenter, x + w - tw - 3, y + 3, tw, 15);
    }
}

/// Draws what will actually be heard: the source from its offset, looped if needed, scaled by gain and fades.
void Lanes::drawWave (visage::Canvas& c, const Clip& cl, visage::Color colour, float x, float y, float w, float h, float) {
    auto* take = cl.take();
    if (! take || h < 2) return;
    auto peaks = PeakCache::shared().peaks (sh.store.urlFor (*take));
    if (! peaks || peaks->size() < 2) return;
    const auto& pk = *peaks;
    const double rate = PeakCache::peaksPerSecond, pps = sh.pps;
    const float gain = (float) dbToLinear (cl.gain);
    const float mid = y + h / 2, half = h / 2;
    const int span = std::max (1, (int) (rate / pps));
    const long long count = (long long) pk.size();
    int from = (int) std::max (0.0f, std::floor (-x)), to = (int) std::min (w, width() - x + 1);
    c.setColor (colour);
    for (int px = from; px <= to; ++px) {
        double rel = px / pps;
        long long idx = (long long) ((cl.offset + rel * cl.speed()) * rate);
        if (cl.loop) idx = ((idx % count) + count) % count;
        else if (idx >= count) break;
        if (idx < 0) continue;
        float m = 0;
        for (int k = 0; k < span; ++k) {
            long long j = cl.loop ? (idx + k) % count : std::min (count - 1, idx + k);
            if (pk[(size_t) j] > m) m = pk[(size_t) j];
        }
        float env = 1;
        if (cl.fadeIn > 0 && rel < cl.fadeIn) env *= fadeGain (cl.inShape(), (float) (rel / cl.fadeIn));
        double left = cl.duration - rel;
        if (cl.fadeOut > 0 && left < cl.fadeOut) env *= fadeGain (cl.outShape(), (float) (std::max (0.0, left) / cl.fadeOut));
        float amp = std::min (1.0f, std::sqrt (m * gain * env));   // sqrt lifts quiet detail into view
        float bar = std::max (0.5f, amp * half);
        c.fill (x + (float) px, mid - bar, 1, bar * 2);
    }
}

/// A clip's fades over its full height: shaded above each curve, with the curve drawn on top.
void Lanes::drawFades (visage::Canvas& c, const Clip& cl, float x, float y, float w, float h, float a) {
    const float fin = std::min (w, (float) (cl.fadeIn * sh.pps)), fout = std::min (w, (float) (cl.fadeOut * sh.pps));
    const float lo = -2, hi = width() + 2;
    if (fin >= 4) {
        auto shape = cl.inShape();
        auto g = [&] (float px) { return fadeGain (shape, (px - x) / fin); };
        auto line = curve (x, x + fin, y, h, lo, hi, g);
        if (line.numPoints() > 1) {
            auto shade = line;
            shade.lineTo (std::max (x, lo), y);
            shade.close();
            c.setColor (black (0.35f * a));
            c.fill (shade);
            c.setColor (white (0.8f * a));
            c.stroke (line, 0, 0, width(), height(), 1.0f);
        }
    }
    if (fout >= 4) {
        auto shape = cl.outShape();
        auto g = [&] (float px) { return fadeGain (shape, (x + w - px) / fout); };
        auto line = curve (x + w - fout, x + w, y, h, lo, hi, g);
        if (line.numPoints() > 1) {
            auto shade = line;
            shade.lineTo (std::min (x + w, hi), y);
            shade.lineTo (std::max (x + w - fout, lo), y);
            shade.close();
            c.setColor (black (0.35f * a));
            c.fill (shade);
            c.setColor (white (0.8f * a));
            c.stroke (line, 0, 0, width(), height(), 1.0f);
        }
    }
}

/// Where two clips overlap: A's fade-out and B's fade-in drawn as an X.
void Lanes::drawCrossfade (visage::Canvas& c, const Crossfade& x, float bx, float by, float bw, float bh) {
    c.setColor (black (0.45f));
    c.roundedRectangle (bx, by, bw, bh, 4);
    const auto& a = x.a; const auto& b = x.b;
    // Positions are in seconds from the overlap's start, so each curve is drawn as it is heard.
    const float aFade = (float) (a.fadeOut * sh.pps), bFade = (float) (b.fadeIn * sh.pps);
    const float aEnd = (float) ((a.end() - x.start()) * sh.pps);
    const float lo = -2, hi = width() + 2;
    auto out = curve (bx, bx + bw, by, bh, lo, hi, [&] (float px) {
        float left = aEnd - (px - bx);
        return aFade > 0 && left < aFade ? fadeGain (a.outShape(), left / aFade) : 1.0f;
    });
    auto into = curve (bx, bx + bw, by, bh, lo, hi, [&] (float px) {
        float in = px - bx;
        return bFade > 0 && in < bFade ? fadeGain (b.inShape(), in / bFade) : 1.0f;
    });
    c.saveState();
    c.trimClampBounds (bx, by, bw, bh);
    c.setColor (white (0.9f));
    c.stroke (out, 0, 0, width(), height(), 1.25f);
    c.stroke (into, 0, 0, width(), height(), 1.25f);
    c.restoreState();
    c.setColor (white (0.5f));
    c.roundedRectangleBorder (bx, by, bw, bh, 4, 0.75f);
}

void Lanes::drawLane (visage::Canvas& c, const RowBox& r, const Track& t, AutoParam param, float right) {
    const float y = yOf (r.y), x0 = std::max (0.0f, xOf (0));
    const auto& keys = t.keys (param);
    const auto kc = colour (t.kind);
    c.setColor (black (0.18f));
    c.fill (x0, y, right - x0, r.h);
    if (keys.empty()) {
        float ly = autoY (param, resting (t, param), y);
        c.setColor (col (kc, 0.4f));
        dashedH (c, xOf (0), right, ly - 0.5f, 1, 4, 4);
        c.saveState();
        c.trimClampBounds (x0, y, right - x0, r.h);
        label (c, "Double-click to add a point", 10.5f, false, vc (Theme::tertiary()), xOf (0) + 10, y + 6, 240, 14);
        c.restoreState();
    } else {
        // Sampled from the same function the engine uses, so holds and eased curves draw as they sound.
        const bool lg = isLog (param);
        float a = std::max (xOf (0), -3.0f), b = std::min (right, width() + 3);
        if (b > a) {
            visage::Path path;
            auto valueAt = [&] (float px) { return interpolate (keys, std::max (0.0, timeAt (px)), lg).value_or (keys[0].value); };
            float px = a;
            path.moveTo (px, autoY (param, valueAt (px), y));
            while (px < b) { px = std::min (b, px + 1.5f); path.lineTo (px, autoY (param, valueAt (px), y)); }
            c.setColor (col (kc));
            c.stroke (path, 0, 0, width(), height(), 1.5f);
        }
        for (auto& k : keys) {
            float kx = xOf (k.time), ky = autoY (param, k.value, y);
            if (kx < -12 || kx > width() + 12) continue;
            bool held = mode == Mode::key && gTrack == t.id && kOrigin && kOrigin->id == k.id;
            float d = held ? 13.0f : 10.0f;
            c.setColor (held ? white (1) : col (kc));
            c.circle (kx - d / 2, ky - d / 2, d);
            c.setColor (white (0.9f));
            c.ring (kx - d / 2, ky - d / 2, d, 1);
        }
    }
    c.setColor (vc (Theme::line()));
    c.fill (x0, y + r.h - 1, right - x0, 1);
}

// MARK: - Hit testing

Lanes::Hit Lanes::hitAt (visage::Point p) const {
    Hit h;
    if (p.x < side || p.y < pinnedH || p.x > xOf (0) + sh.contentWidth()) return h;
    float cy = p.y - pinnedH + sh.scrollY;
    for (auto& r : sh.layout.rows) {
        if (cy < r.y || cy >= r.bottom()) continue;
        h.row = &r;
        const float y = yOf (r.y);
        switch (r.kind) {
            case RowBox::Kind::group: h.kind = Hit::Kind::group; return h;
            case RowBox::Kind::master: h.kind = Hit::Kind::master; return h;
            case RowBox::Kind::lane: {
                h.kind = Hit::Kind::lane;
                auto* t = sh.track (r);
                if (! t || ! t->lane) return h;
                for (auto& k : t->keys (*t->lane)) {
                    float kx = xOf (k.time), ky = autoY (*t->lane, k.value, y);
                    if (std::abs (p.x - kx) <= 11 && std::abs (p.y - ky) <= 11) {
                        h.kind = Hit::Kind::key; h.key = k.id; h.x = kx - 11; h.y = ky - 11; h.w = h.h = 22;
                    }
                }
                return h;
            }
            case RowBox::Kind::track: {
                h.kind = Hit::Kind::track;
                auto* t = sh.track (r);
                if (! t) return h;
                auto xs = t->crossfades();
                for (auto it = xs.rbegin(); it != xs.rend(); ++it) {
                    float bx = xOf (it->start()), bw = std::max (1.0f, (float) (it->length() * sh.pps));
                    if (p.x >= bx && p.x <= bx + bw && p.y >= y + 4 && p.y <= y + r.h - 4) {
                        h.kind = Hit::Kind::crossfade; h.clip = it->a.id; h.clipB = it->b.id;
                        h.x = bx; h.y = y + 4; h.w = bw; h.h = r.h - 8;
                        return h;
                    }
                }
                for (auto it = t->clips.rbegin(); it != t->clips.rend(); ++it) {
                    float bx = xOf (it->start), bw = std::max (4.0f, (float) (it->duration * sh.pps));
                    if (p.x >= bx && p.x <= bx + bw && p.y >= y + 4 && p.y <= y + r.h - 4) {
                        h.kind = Hit::Kind::clip; h.clip = it->id;
                        h.x = bx; h.y = y + 4; h.w = bw; h.h = r.h - 8;
                        return h;
                    }
                }
                return h;
            }
        }
    }
    return h;
}

void Lanes::updateCursor (visage::Point p) {
    auto h = hitAt (p);
    std::optional<Uuid> hover;
    auto cursor = visage::MouseCursor::Arrow;
    if (h.kind == Hit::Kind::clip) {
        hover = h.clip;
        if (auto l = sh.project().locateClip (h.clip); l && sh.store.tool == Tool::pointer) {
            auto& cl = sh.project().tracks[(size_t) l->first].clips[(size_t) l->second];
            float x = p.x - h.x, y = p.y - h.y;
            if (fadeHandleAt (cl, sh.pps, h.w, x, y)) cursor = visage::MouseCursor::Pointing;
            else if (x < 7 || x > h.w - 7) cursor = visage::MouseCursor::HorizontalResize;
        }
    } else if (h.kind == Hit::Kind::crossfade) {
        float x = p.x - h.x, edge = std::min (6.0f, h.w / 3);
        if (x <= edge || x >= h.w - edge) cursor = visage::MouseCursor::HorizontalResize;
    } else if (h.kind == Hit::Kind::key) {
        cursor = visage::MouseCursor::Pointing;
    }
    setCursorStyle (cursor);
    if (hover != hoverClip) { hoverClip = hover; redraw(); }
}

// MARK: - Gestures

void Lanes::mouseMove (const visage::MouseEvent& e) {
    if (mode != Mode::none) return;
    updateCursor (e.position);
    const auto h = hitAt (e.position);
    hoverHint (hint, h.kind == Hit::Kind::crossfade ? "Crossfade: drag an edge to change its length, drag the middle to move it" : "");
}

void Lanes::mouseExit (const visage::MouseEvent&) {
    hoverHint (hint, "");
    if (hoverClip && mode == Mode::none) { hoverClip.reset(); redraw(); }
    setCursorStyle (visage::MouseCursor::Arrow);
}

void Lanes::mouseDown (const visage::MouseEvent& e) {
    if (sh.focus) sh.focus();
    auto& s = sh.store;
    mode = Mode::none;
    moved = false;
    cut.reset();
    origin.reset(); xOrigin.reset(); kOrigin.reset();
    down = e.position;
    menuDown = e.shouldTriggerPopup();
    auto h = hitAt (e.position);
    if (! h.row) return;
    gTrack = h.row->id;
    laneTop = yOf (h.row->y);
    const auto tool = s.tool;

    switch (h.kind) {
        case Hit::Kind::clip: {
            auto l = s.project.locateClip (h.clip);
            if (! l) return;
            if (menuDown) { clipMenu (h.clip, gTrack, e.position); return; }
            origin = s.project.tracks[(size_t) l->first].clips[(size_t) l->second];
            gClip = h.clip;
            select (s, Selection::of (Selection::Kind::clip, h.clip));
            float x = e.position.x - h.x, y = e.position.y - h.y, w = h.w;
            if (freeKey (e) || tool == Tool::scissors) cut = origin->start + x / sh.pps;
            switch (tool) {
                case Tool::pointer:
                    if (auto f = fadeHandleAt (*origin, sh.pps, w, x, y)) mode = *f ? Mode::fadeIn : Mode::fadeOut;
                    else if (x < 7) mode = Mode::left;
                    else if (x > w - 7) mode = Mode::right;
                    else mode = Mode::move;
                    break;
                case Tool::gain: mode = Mode::gain; break;
                case Tool::fade: mode = x < w / 2 ? Mode::fadeIn : Mode::fadeOut; break;
                case Tool::marquee: mode = Mode::marquee; break;
                default: mode = Mode::tool; break;
            }
            return;
        }
        case Hit::Kind::crossfade: {
            if (menuDown) { crossfadeMenu (h.clip, h.clipB, e.position); return; }
            auto la = s.project.locateClip (h.clip), lb = s.project.locateClip (h.clipB);
            if (! la || ! lb) return;
            xOrigin = Crossfade { s.project.tracks[(size_t) la->first].clips[(size_t) la->second], s.project.tracks[(size_t) lb->first].clips[(size_t) lb->second] };
            float x = e.position.x - h.x, edge = std::min (6.0f, h.w / 3);
            mode = x <= edge ? Mode::crossLeft : x >= h.w - edge ? Mode::crossRight : Mode::crossSlide;
            return;
        }
        case Hit::Kind::key: {
            auto* t = sh.track (*h.row);
            if (! t || ! t->lane) return;
            gParam = *t->lane;
            if (menuDown) { keyMenu (gTrack, gParam, h.key, e.position); return; }
            for (auto& k : t->keys (gParam)) if (k.id == h.key) kOrigin = k;
            mode = Mode::key;
            redraw();
            return;
        }
        case Hit::Kind::lane: {
            // Double-click adds a point where it was clicked.
            if (menuDown || e.repeatClickCount() < 2) return;
            auto* t = sh.track (*h.row);
            if (! t || ! t->lane) return;
            Keyframe k;
            k.time = std::max (0.0, timeAt (e.position.x));
            k.value = autoValue (*t->lane, e.position.y, laneTop);
            addKey (s, t->id, *t->lane, k);
            return;
        }
        case Hit::Kind::track:
            if (menuDown) return;
            mode = tool == Tool::marquee ? Mode::marquee : Mode::lane;
            return;
        case Hit::Kind::group:
            if (menuDown) return;
            select (s, Selection::of (Selection::Kind::group, gTrack));
            s.seek (std::max (0.0, timeAt (e.position.x)));
            return;
        case Hit::Kind::master:
        case Hit::Kind::none:
            return;
    }
}

void Lanes::mouseDrag (const visage::MouseEvent& e) {
    auto& s = sh.store;
    const float dx = e.position.x - down.x, dy = e.position.y - down.y;
    const double limit = sh.reach();
    const auto id = gClip;

    if (mode == Mode::marquee) {
        sh.marquee = Marquee { gTrack, std::min (limit, std::max (0.0, timeAt (down.x))), std::min (limit, std::max (0.0, timeAt (e.position.x))) };
        redraw();
        return;
    }
    if (mode == Mode::key && kOrigin) {
        if (! moved && std::hypot (dx, dy) < 1) return;
        moved = true;
        const auto kid = kOrigin->id; const auto param = gParam; const auto track = gTrack;
        double t = std::max (0.0, timeAt (e.position.x)), v = autoValue (param, e.position.y, laneTop);
        s.live ([=] (Project& p) {
            int i = p.trackIndex (track);
            if (i < 0) return;
            auto list = p.tracks[(size_t) i].keys (param);
            for (auto& k : list) if (k.id == kid) { k.time = std::min (p.duration, t); k.value = v; }
            std::stable_sort (list.begin(), list.end(), [] (auto& a, auto& b) { return a.time < b.time; });
            p.tracks[(size_t) i].automation[toString (param)] = list;
        });
        return;
    }
    if (xOrigin && (mode == Mode::crossLeft || mode == Mode::crossRight || mode == Mode::crossSlide)) {
        // Left edge moves B's start, right edge moves A's end, the middle moves both. Fades always match the overlap.
        if (! moved) { if (std::abs (dx) <= 2) return; moved = true; }
        const auto& o = *xOrigin;
        double dt = dx / sh.pps;
        double lo = std::min (o.start(), o.earliestStart()), hi = std::max (o.end(), o.latestEnd());
        double st = o.start(), en = o.end();
        if (mode == Mode::crossLeft) st = std::min (o.end() - 0.005, std::max (lo, o.start() + dt));
        else if (mode == Mode::crossRight) en = std::min (hi, std::max (o.start() + 0.005, o.end() + dt));
        else {
            double d = std::min (hi - o.end(), std::max (lo - o.start(), dt));
            st = o.start() + d; en = o.end() + d;
        }
        auto pair = o.applied (st, en);
        s.live ([pair] (Project& p) { put (pair, p); });
        return;
    }
    if (! origin || mode == Mode::tool || mode == Mode::none || mode == Mode::lane) return;
    const Clip o = *origin;
    if (! moved) {
        if (std::abs (mode == Mode::gain ? dy : dx) <= 2) return;
        moved = true;
        // Everything snapping needs is read before the edit starts.
        snapper.snapped.reset();
        snapper.collect (s, id);
    }
    if (mode == Mode::gain) {
        // Up is louder: 1 dB for every 4 points.
        double db = clamp (o.gain - dy / 4, -48.0, 24.0);
        db = std::round (db * 2) / 2;
        s.live ([=] (Project& p) { if (auto l = p.locateClip (id)) p.tracks[(size_t) l->first].clips[(size_t) l->second].gain = db; });
        return;
    }
    if (s.tool == Tool::fade) {
        // The fade ends (or begins) where the pointer is.
        double at = timeAt (e.position.x);
        const bool fin = mode == Mode::fadeIn;
        s.live ([=] (Project& p) {
            if (auto l = p.locateClip (id)) {
                auto& c = p.tracks[(size_t) l->first].clips[(size_t) l->second];
                if (fin) c.fadeIn = std::min (o.duration - o.fadeOut, std::max (0.0, at - o.start));
                else c.fadeOut = std::min (o.duration - o.fadeIn, std::max (0.0, o.end() - at));
            }
        });
        return;
    }
    const double dt = dx / sh.pps;
    const double source = o.take() ? o.take()->duration : o.duration;
    const bool free = freeKey (e);
    Clip c = o;
    switch (mode) {
        case Mode::move:
            c.start = snapper.snap (s, sh.pps, std::max (0.0, o.start + dt), o.duration, free);
            break;
        case Mode::left: {
            double lowest = o.loop ? 0 : std::max (0.0, o.start - o.offset);
            double st = std::min (o.end() - 0.05, std::max (lowest, snapper.snap (s, sh.pps, o.start + dt, 0, free)));
            double delta = st - o.start;
            c.start = st;
            c.duration = o.duration - delta;
            double off = o.offset + delta;
            if (o.loop && source > 0) { off = std::fmod (off, source); if (off < 0) off += source; }
            c.offset = std::max (0.0, off);
            break;
        }
        case Mode::right: {
            double en = snapper.snap (s, sh.pps, o.end() + dt, 0, free);
            double longest = o.loop ? std::numeric_limits<double>::infinity() : source - o.offset;
            c.duration = std::min (longest, std::max (0.05, en - o.start));
            break;
        }
        case Mode::fadeIn: c.fadeIn = std::min (o.duration - o.fadeOut, std::max (0.0, o.fadeIn + dt)); break;
        case Mode::fadeOut: c.fadeOut = std::min (o.duration - o.fadeIn, std::max (0.0, o.fadeOut - dt)); break;
        default: break;
    }
    std::optional<Uuid> over;
    if (mode == Mode::move) over = trackUnder (e.position.y).value_or (gTrack);
    sh.dropTrack = over;
    s.live ([=] (Project& p) {
        if (auto l = p.locateClip (id)) {
            auto& k = p.tracks[(size_t) l->first].clips[(size_t) l->second];
            k.start = c.start; k.duration = c.duration; k.offset = c.offset; k.fadeIn = c.fadeIn; k.fadeOut = c.fadeOut;
        }
    });
}

void Lanes::mouseUp (const visage::MouseEvent& e) {
    auto& s = sh.store;
    const auto tool = s.tool;
    const float dx = e.position.x - down.x, dy = e.position.y - down.y;
    const auto m = mode;
    mode = Mode::none;
    if (menuDown) { menuDown = false; return; }

    switch (m) {
        case Mode::marquee:
            if (sh.marquee && std::abs (sh.marquee->end - sh.marquee->start) * sh.pps < 3) sh.marquee.reset();
            redraw();
            break;
        case Mode::lane:
            if (tool == Tool::mute) toggleTrack (s, gTrack, false);
            else if (tool == Tool::solo) toggleTrack (s, gTrack, true);
            else if (std::abs (dx) < 4 && std::abs (dy) < 4) {
                select (s, Selection::of (Selection::Kind::track, gTrack));
                s.seek (std::max (0.0, timeAt (e.position.x)));
            }
            break;
        case Mode::key:
            if (moved) s.commit();
            redraw();
            break;
        case Mode::crossLeft: case Mode::crossRight: case Mode::crossSlide:
            if (moved) s.commit();
            break;
        default:
            if (! origin) break;
            // Ctrl-click (or the scissors) without dragging cuts the clip right there.
            if (cut && ! moved) splitClip (s, gClip, *cut);
            if (! moved) {
                if (tool == Tool::mute) toggleClipMute (s, gClip);
                if (tool == Tool::solo) toggleTrack (s, gTrack, true);
            }
            // Dropped on another track: the clip moves there.
            if (m == Mode::move && moved && sh.dropTrack && *sh.dropTrack != gTrack) {
                auto to = *sh.dropTrack; auto id = gClip;
                s.live ([=] (Project& p) { moveClipToTrack (p, id, to); });
            }
            sh.dropTrack.reset();
            if (moved) s.commit();
            break;
    }
    sh.dropTrack.reset();
    origin.reset(); xOrigin.reset(); kOrigin.reset();
    cut.reset();
    moved = false;
    updateCursor (e.position);
}

// MARK: - Menus

void Lanes::clipMenu (const Uuid& id, const Uuid& trackId, visage::Point at) {
    auto& s = sh.store;
    auto l = s.project.locateClip (id);
    if (! l) return;
    const auto clip = s.project.tracks[(size_t) l->first].clips[(size_t) l->second];
    const auto& track = s.project.tracks[(size_t) l->first];
    Menu m;
    if (clip.takes.size() > 1) {
        for (int i = 0; i < (int) clip.takes.size(); ++i)
            m.item ("Take " + std::to_string (i + 1), [&s, id, i] { setActiveTake (s, id, i); }, true, clip.activeTake == i);
        m.separator();
    }
    m.item (clip.loop ? "Stop Looping" : "Loop to Fill", [&s, id] { editClip (s, id, [] (Clip& c) { c.loop = ! c.loop; }); });
    m.item ("Duplicate", [&s, id] { select (s, Selection::of (Selection::Kind::clip, id)); duplicateClip (s); });
    m.item ("Split at Playhead", [&s, id] { splitClip (s, id); });
    m.item (clip.muted.value_or (false) ? "Unmute Clip" : "Mute Clip", [&s, id] { toggleClipMute (s, id); });
    m.item ("Crossfade with Neighbour", [&s, id] { crossfade (s, id); }, track.crossfadePartner (id).has_value());
    Menu fin, fout;
    for (auto shape : { FadeShape::equalPower, FadeShape::linear, FadeShape::sCurve, FadeShape::slow, FadeShape::fast }) {
        fin.item (title (shape), [&s, id, shape] {
            editClip (s, id, [shape] (Clip& c) { if (shape == FadeShape::equalPower) c.fadeInShape.reset(); else c.fadeInShape = shape; });
        }, true, clip.inShape() == shape);
        fout.item (title (shape), [&s, id, shape] {
            editClip (s, id, [shape] (Clip& c) { if (shape == FadeShape::equalPower) c.fadeOutShape.reset(); else c.fadeOutShape = shape; });
        }, true, clip.outShape() == shape);
    }
    m.sub ("Fade In", fin);
    m.sub ("Fade Out", fout);
    m.item ("Remove Fades", [&s, id] { editClip (s, id, [] (Clip& c) { c.fadeIn = 0; c.fadeOut = 0; }); });
    Menu to;
    int others = 0;
    for (auto& t : s.project.tracks)
        if (t.id != trackId) { ++others; to.item (t.name, [&s, id, dest = t.id] { s.mutate ([=] (Project& p) { moveClipToTrack (p, id, dest); }); }); }
    m.sub ("Move to Track", to, others > 0);
    m.separator();
    m.item ("Delete", [&s, id] { select (s, Selection::of (Selection::Kind::clip, id)); deleteSelection (s); });
    m.show (this, at);
}

void Lanes::crossfadeMenu (const Uuid& a, const Uuid& b, visage::Point at) {
    auto& s = sh.store;
    auto la = s.project.locateClip (a), lb = s.project.locateClip (b);
    if (! la || ! lb) return;
    auto outShape = s.project.tracks[(size_t) la->first].clips[(size_t) la->second].outShape();
    auto inShape = s.project.tracks[(size_t) lb->first].clips[(size_t) lb->second].inShape();
    Menu m, shapes;
    for (auto shape : { FadeShape::equalPower, FadeShape::linear, FadeShape::sCurve })
        shapes.item (shape == FadeShape::linear ? std::string ("Equal gain (linear)") : title (shape),
                     [&s, a, b, shape] { setCrossfadeShape (s, a, b, shape); }, true, outShape == shape && inShape == shape);
    m.sub ("Shape", shapes);
    m.item ("Remove Crossfade", [&s, a, b] { removeCrossfade (s, a, b); });
    m.show (this, at);
}

void Lanes::keyMenu (const Uuid& track, AutoParam param, const Uuid& key, visage::Point at) {
    auto& s = sh.store;
    std::optional<std::string> now;
    if (int i = s.project.trackIndex (track); i >= 0)
        for (auto& k : s.project.tracks[(size_t) i].keys (param)) if (k.id == key) now = k.curve;
    const std::pair<const char*, std::optional<std::string>> curves[] = {
        { "Straight line to next", std::nullopt }, { "Hold, then jump", std::string ("hold") }, { "Ease in and out", std::string ("smooth") } };
    Menu m;
    for (auto& [name, curve] : curves)
        m.item (name, [&s, track, param, key, curve = curve] { setKeyCurve (s, track, param, key, curve); }, true, now == curve);
    m.separator();
    m.item ("Delete Point", [&s, track, param, key] { deleteKey (s, track, param, key); });
    m.show (this, at);
}

// MARK: - Files dragged in

void Lanes::dragFilesEnter (const std::vector<std::string>& paths) {
    dragFiles = paths;
    dragLength = 0;
    for (auto& f : paths) if (isAudioFile (pathFrom (f))) { dragLength = Media::duration (pathFrom (f)); break; }
    // Visage says when files enter, not where they are; follow the pointer until they leave or land.
    dropClock.run ([this] (double) { pollDrop(); return ! dragFiles.empty(); });
    pollDrop();
}

void Lanes::pollDrop() {
    std::optional<Shared::Drop> d;
    if (auto w = pointerInWindow (dpiScale())) {
        auto origin = positionInWindow();
        float x = w->first - origin.x, y = w->second - origin.y;
        if (x >= side && y >= pinnedH)
            if (auto track = trackUnder (y)) {
                // Within 7 points of the playhead it lands exactly on it.
                double t = std::max (0.0, timeAt (x));
                if (std::abs (t - sh.playhead()) * sh.pps < 7) t = sh.playhead();
                d = Shared::Drop { *track, t, dragLength, dragFiles.empty() ? std::string() : utf8 (pathFrom (dragFiles.front()).stem()) + (dragFiles.size() > 1 ? fmt ("  +%d", (int) dragFiles.size() - 1) : std::string()) };
            }
    }
    bool same = d.has_value() == sh.fileDrop.has_value() && (! d || (d->track == sh.fileDrop->track && d->at == sh.fileDrop->at));
    if (! same) { sh.fileDrop = d; redraw(); }
}

void Lanes::dragFilesExit() {
    dragFiles.clear();
    dropClock.stop();
    if (sh.fileDrop) { sh.fileDrop.reset(); redraw(); }
}

void Lanes::dropFiles (const std::vector<std::string>& paths) {
    pollDrop();
    auto drop = sh.fileDrop;
    dragFiles.clear();
    dropClock.stop();
    sh.fileDrop.reset();
    redraw();
    if (! drop) return;
    double t = drop->at;
    for (auto& path : paths) {
        auto f = pathFrom (path);
        if (! isAudioFile (f)) continue;
        auto id = importAudio (sh.store, f, drop->track, t);
        if (! id) continue;
        if (auto l = sh.store.project.locateClip (*id)) t += sh.store.project.tracks[(size_t) l->first].clips[(size_t) l->second].duration;
        select (sh.store, Selection::of (Selection::Kind::clip, *id));
    }
}

} // namespace mt::tl
