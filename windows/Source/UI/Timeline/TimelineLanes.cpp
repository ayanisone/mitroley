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
    // The tint chosen for the arrangement (0 lets the picture show through, 1 is solid), under the panel's own glass.
    auto& prefs = sh.store.settings();
    const double tint = std::clamp (prefs.number ("laneTint", 0), 0.0, 1.0);
    if (tint > 0) {
        c.setColor (vc (Theme::current().bg.opacity ((float) tint)));
        c.fill (0, 0, w, h);
    }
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

    // With coloured waveforms the body under the title is dark, as in FL Studio, so the colours read bright and the grid
    // does not show through the sound.
    if (waveColourMode() != 0 && ! empty && h > 20) {
        c.setColor (black (0.62f));
        c.roundedRectangle (x, y + 14, w, h - 14, 6);
        c.fill (x, y + 14, w, std::min (6.0f, h - 14));
    }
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
    // The cut tool's guide: where a click will split the clip. A right click removes the shorter side instead.
    if (s.tool == Tool::scissors && cutHover && cutHover->first == cl.id) {
        float gx = xOf (cutHover->second);
        c.setColor (black (0.5f));
        c.fill (gx - 1.75f, y, 3.5f, h);
        c.setColor (visage::Color (1, 0.35f, 0.62f, 1.0f));
        c.fill (gx - 0.75f, y, 1.5f, h);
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

// MARK: - Waveforms (WaveCanvas in TimelineView.swift)

namespace {

struct Stop { float at; float r, g, b; };
// Bright and clean, in FL Studio's order: warm orange where the sound is low and heavy, green through the middle,
// teal to blue where it is bright.
const Stop strongStops[] = { { 0, 1.00f, 0.36f, 0.14f }, { 0.28f, 0.98f, 0.66f, 0.16f }, { 0.52f, 0.36f, 0.88f, 0.34f },
                             { 0.78f, 0.14f, 0.82f, 0.70f }, { 1, 0.30f, 0.58f, 1.00f } };
// Pale, leaning teal where the sound is low and peach where it is bright.
const Stop paleStops[] = { { 0, 0.40f, 0.68f, 0.63f }, { 0.38f, 0.80f, 0.89f, 0.70f }, { 0.6f, 0.95f, 0.94f, 0.75f }, { 1, 0.93f, 0.72f, 0.52f } };

template <size_t N> visage::Color shade (const Stop (&stops)[N], float t, float alpha) {
    for (size_t i = 1; i < N; ++i)
        if (t <= stops[i].at) {
            float f = (t - stops[i - 1].at) / std::max (0.0001f, stops[i].at - stops[i - 1].at);
            auto& a = stops[i - 1]; auto& b = stops[i];
            return visage::Color (alpha, a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f);
        }
    auto& l = stops[N - 1];
    return visage::Color (alpha, l.r, l.g, l.b);
}

} // namespace

int Lanes::waveColourMode() const { return std::clamp ((int) sh.store.settings().number ("waveColour", 0), 0, 2); }

/// The waveform as it really is, one column for every point across: the lowest and highest the sound reaches inside
/// that column, with its sign kept, so the shape above the centre line and the shape below it are the sound's own.
/// Zoomed out, each column is read from the measured summary; zoomed in, straight from the samples; at three samples
/// a column or fewer it is a single line through the sound's own values. Scaled by gain and fades: what is heard.
void Lanes::drawWave (visage::Canvas& c, const Clip& cl, visage::Color colour, float x, float y, float w, float h, float alpha) {
    auto* take = cl.take();
    if (! take || h < 2) return;
    const auto url = sh.store.urlFor (*take);
    auto wave = PeakCache::shared().wave (url, PeakCache::detail (sh.store.settings().number ("waveDetail", 800)));
    if (! wave || ! wave->buffer || wave->lo.size() < 2) return;
    const auto& buf = *wave->buffer;
    const long long count = buf.frames();
    if (count < 2) return;
    const double fs = AudioCache::sampleRate, pps = sh.pps, speed = std::max (0.01, cl.speed()), rate = wave->rate;
    constexpr float step = 1;
    const double per = fs * speed / pps * step;     // samples in one column
    const bool coarse = per > 400, line = per <= 3;
    const float dx = line ? step / (float) std::max (1.0, std::ceil (per)) : step;
    const long long sumCount = (long long) wave->lo.size();
    const float gain = (float) dbToLinear (cl.gain);
    const float mid = y + h / 2;
    auto yOfV = [&] (float v) { return mid - v * (h / 2 - 1); };
    // Only the part of the clip on screen.
    const float from = std::max (0.0f, std::floor (-(x + 2))), to = std::min (w, width() - x + 2);
    if (to <= from) return;
    auto mono = [&] (long long i) { return (buf.l[(size_t) i] + buf.r[(size_t) i]) * 0.5f; };

    std::vector<std::pair<float, float>> cols;
    const int n = (int) ((to - from) / dx);
    cols.reserve ((size_t) n + 2);
    for (int i = 0; i <= n + 1; ++i) {
        const double rel = (from + (float) i * dx) / pps;
        const double t0 = cl.offset + rel * speed, t1 = t0 + speed / pps * dx;
        float lo = 0, hi = 0;
        if (coarse) {
            long long b0 = (long long) (t0 * rate), b1 = std::max (b0 + 1, (long long) (t1 * rate));
            if (! cl.loop && b0 >= sumCount) break;
            lo = std::numeric_limits<float>::max(); hi = -lo;
            for (; b0 < b1; ++b0) {
                long long j = cl.loop ? ((b0 % sumCount) + sumCount) % sumCount : std::clamp (b0, 0LL, sumCount - 1);
                lo = std::min (lo, wave->lo[(size_t) j]); hi = std::max (hi, wave->hi[(size_t) j]);
            }
        } else if (line) {
            double exact = t0 * fs;
            long long k = (long long) std::floor (exact);
            if (! cl.loop && k >= count - 1) { if (k >= count) break; k = count - 2; }
            float f = (float) (exact - std::floor (exact));
            long long a = cl.loop ? ((k % count) + count) % count : std::max (0LL, k);
            long long b = cl.loop ? (a + 1) % count : std::min (count - 1, a + 1);
            float va = mono (a), vb = mono (b);
            lo = hi = va + (vb - va) * f;
        } else {
            long long k = (long long) (t0 * fs), end = std::max (k + 1, (long long) (t1 * fs));
            if (! cl.loop && k >= count) break;
            lo = std::numeric_limits<float>::max(); hi = -lo;
            for (; k < end; ++k) {
                long long j = cl.loop ? ((k % count) + count) % count : std::clamp (k, 0LL, count - 1);
                float v = mono (j);
                lo = std::min (lo, v); hi = std::max (hi, v);
            }
        }
        float env = 1;
        if (cl.fadeIn > 0 && rel < cl.fadeIn) env *= fadeGain (cl.inShape(), (float) (rel / cl.fadeIn));
        double left = cl.duration - rel;
        if (cl.fadeOut > 0 && left < cl.fadeOut) env *= fadeGain (cl.outShape(), (float) (std::max (0.0, left) / cl.fadeOut));
        // The sound's own level, untouched: a lift for quiet sound squares off every peak.
        const float g = gain * env;
        cols.push_back ({ std::clamp (lo * g, -1.0f, 1.0f), std::clamp (hi * g, -1.0f, 1.0f) });
    }
    if (cols.size() < 2) return;
    if (! line)   // joined up: a column reaches at least to where its neighbour left off, so a fast swing is unbroken
        for (size_t i = 1; i < cols.size(); ++i) {
            if (cols[i].first > cols[i - 1].second) cols[i].first = cols[i - 1].second;
            if (cols[i].second < cols[i - 1].first) cols[i].second = cols[i - 1].first;
        }

    const float x0 = x + from;
    const float span = std::max (1.0f, (float) (cols.size() - 1) * dx);
    const int mode = waveColourMode();
    if (mode == 0) c.setColor (colour);
    else {
        // One waveform, its colour gliding along its length like FL Studio's: read every 12 points from a long stretch
        // of sound around that place, eased between neighbours, and laid on as one gradient.
        const auto& bands = wave->bands;
        const long long bn = (long long) bands.size();
        const double reach = std::max (0.35, 50 / pps) * speed;
        auto tone = [&] (float px) -> float {
            if (bn < 2) return 0.5f;
            double t = cl.offset + (from + px) / pps * speed;
            long long j0 = (long long) ((t - reach) * rate), j1 = (long long) ((t + reach) * rate);
            long long hop = std::max (1LL, (j1 - j0) / 24);
            float v0 = 0, v1 = 0, v2 = 0;
            for (long long j = j0; j <= j1; j += hop) {
                long long k = cl.loop ? ((j % bn) + bn) % bn : std::clamp (j, 0LL, bn - 1);
                v0 += bands[(size_t) k][0]; v1 += bands[(size_t) k][1]; v2 += bands[(size_t) k][2];
            }
            // Highs carry far less level than lows for the same loudness, so they are weighed up.
            float w0 = v0, w1 = v1 * 1.8f, w2 = v2 * 3.6f;
            return std::clamp (((w1 * 0.5f + w2) / std::max (0.000001f, w0 + w1 + w2) - 0.18f) / 0.62f, 0.0f, 1.0f);
        };
        constexpr float every = 12;
        std::vector<float> raw;
        for (float px = 0; px <= span + every; px += every) raw.push_back (tone (px));
        std::vector<float> soft (raw.size());
        for (size_t i = 0; i < raw.size(); ++i)
            soft[i] = (raw[i ? i - 1 : 0] + raw[i] * 2 + raw[std::min (raw.size() - 1, i + 1)]) / 4;
        auto grad = visage::Gradient::fromSampleFunction ((int) std::clamp<size_t> (soft.size() * 2, 2, 512), [&] (float t) {
            float at = t * (float) (soft.size() - 1);
            size_t i = std::min (soft.size() - 1, (size_t) at);
            size_t j = std::min (soft.size() - 1, i + 1);
            float v = soft[i] + (soft[j] - soft[i]) * (at - (float) i);
            return mode == 2 ? shade (strongStops, v, alpha) : shade (paleStops, v, alpha);
        });
        c.setColor (visage::Brush::linear (grad, { x0, 0 }, { x0 + (float) std::max<size_t> (1, soft.size() - 1) * every, 0 }));
    }
    if (line) {
        visage::Path p;
        p.moveTo (x0, yOfV (cols[0].second));
        for (size_t i = 1; i < cols.size(); ++i) p.lineTo (x0 + (float) i * dx, yOfV (cols[i].second));
        c.stroke (p, 0, 0, width(), height(), 1.2f);
    } else {
        // A solid band, one column for every point, never thinner than one.
        for (size_t i = 0; i < cols.size(); ++i) {
            float top = yOfV (cols[i].second), bottom = yOfV (cols[i].first);
            if (bottom - top < 1) { float m = (top + bottom) / 2; top = m - 0.5f; bottom = m + 0.5f; }
            c.fill (x0 + (float) i * dx, top, dx, bottom - top);
        }
    }
    // Zoomed in until samples stand apart: a dot on each one.
    const float apart = (float) (pps / (fs * speed));
    if (apart >= 3) {
        c.setColor (mode == 0 ? colour : white (0.9f * alpha));
        long long i = (long long) std::floor ((cl.offset + from / pps * speed) * fs);
        long long last = (long long) std::ceil ((cl.offset + to / pps * speed) * fs);
        for (; i <= last; ++i) {
            long long j = cl.loop ? ((i % count) + count) % count : i;
            if (j < 0 || j >= count) continue;
            float v = std::clamp (mono (j) * gain, -1.0f, 1.0f);
            double t = ((double) i / fs - cl.offset) / speed;
            c.circle (x + (float) (t * pps) - 1.5f, yOfV (v) - 1.5f, 3);
        }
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
    c.setColor (black (0.1f));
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
        // Sampled from the same function the engine uses, so holds and bent curves draw as they sound.
        const bool lg = isLog (param);
        float a = std::max (xOf (0), -3.0f), b = std::min (right, width() + 3);
        auto valueAt = [&] (double at) { return interpolate (keys, std::max (0.0, at), lg).value_or (keys[0].value); };
        if (b > a) {
            visage::Path path;
            float px = a;
            path.moveTo (px, autoY (param, valueAt (timeAt (px)), y));
            while (px < b) { px = std::min (b, px + 1.5f); path.lineTo (px, autoY (param, valueAt (timeAt (px)), y)); }
            // A faint wash from the line down to the floor of the lane, and one fine line: the shape reads at a glance
            // without a slab of colour over the lane.
            auto under = path;
            under.lineTo (b, y + r.h);
            under.lineTo (a, y + r.h);
            under.close();
            c.setColor (col (kc, 0.07f));
            c.fill (under);
            c.setColor (col (kc, 0.95f));
            c.stroke (path, 0, 0, width(), height(), 1.0f);
        }
        // The middle of each stretch between two points is a small handle: drag it up or down to bend the stretch.
        for (size_t i = 0; i + 1 < keys.size(); ++i) {
            auto& ka = keys[i]; auto& kb = keys[i + 1];
            if ((ka.curve && *ka.curve == "hold") || ! ((kb.time - ka.time) * sh.pps > 26)) continue;
            double m = (ka.time + kb.time) / 2;
            float hx = xOf (m), hy = autoY (param, valueAt (m), y);
            if (hx < -8 || hx > width() + 8) continue;
            c.setColor (black (0.5f));
            c.circle (hx - 3.5f, hy - 3.5f, 7);
            c.setColor (col (kc, bending == ka.id ? 1.0f : 0.7f));
            c.ring (hx - 3.5f, hy - 3.5f, 7, 1);
        }
        for (auto& k : keys) {
            float kx = xOf (k.time), ky = autoY (param, k.value, y);
            if (kx < -12 || kx > width() + 12) continue;
            bool held = mode == Mode::key && gTrack == t.id && kOrigin && kOrigin->id == k.id;
            float d = held ? 9.1f : 7.0f;
            c.setColor (held ? white (1) : col (kc));
            c.circle (kx - d / 2, ky - d / 2, d);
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
                const auto& keys = t->keys (*t->lane);
                for (auto& k : keys) {
                    float kx = xOf (k.time), ky = autoY (*t->lane, k.value, y);
                    if (std::abs (p.x - kx) <= 11 && std::abs (p.y - ky) <= 11) {
                        h.kind = Hit::Kind::key; h.key = k.id; h.x = kx - 11; h.y = ky - 11; h.w = h.h = 22;
                    }
                }
                if (h.kind == Hit::Kind::key) return h;
                for (size_t i = 0; i + 1 < keys.size(); ++i) {
                    auto& ka = keys[i]; auto& kb = keys[i + 1];
                    if ((ka.curve && *ka.curve == "hold") || ! ((kb.time - ka.time) * sh.pps > 26)) continue;
                    double m = (ka.time + kb.time) / 2;
                    float hx = xOf (m), hy = autoY (*t->lane, interpolate (keys, m, isLog (*t->lane)).value_or (ka.value), y);
                    if (std::abs (p.x - hx) <= 9 && std::abs (p.y - hy) <= 9) {
                        h.kind = Hit::Kind::bend; h.key = ka.id; h.x = hx - 9; h.y = hy - 9; h.w = h.h = 18;
                        return h;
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
    } else if (h.kind == Hit::Kind::bend) {
        cursor = visage::MouseCursor::VerticalResize;
    }
    // The cut tool's guide follows the pointer over a clip.
    std::optional<std::pair<Uuid, double>> guide;
    if (h.kind == Hit::Kind::clip && sh.store.tool == Tool::scissors) guide = std::make_pair (h.clip, timeAt (p.x));
    if (guide != cutHover) { cutHover = guide; redraw(); }
    setCursorStyle (cursor);
    if (hover != hoverClip) { hoverClip = hover; redraw(); }
}

// MARK: - Gestures

void Lanes::mouseMove (const visage::MouseEvent& e) {
    if (mode != Mode::none) return;
    updateCursor (e.position);
    const auto h = hitAt (e.position);
    hoverHint (hint, h.kind == Hit::Kind::crossfade ? "Crossfade: drag an edge to change its length, the middle to move it, up or down to bend the curves"
                   : h.kind == Hit::Kind::bend ? "Drag up or down to bend this stretch into a curve. Double-click to straighten it."
                   : h.kind == Hit::Kind::clip && sh.store.tool == Tool::scissors ? "Click to split the clip here. Right-click removes the shorter side."
                   : "");
}

void Lanes::mouseExit (const visage::MouseEvent&) {
    hoverHint (hint, "");
    if ((hoverClip || cutHover) && mode == Mode::none) { hoverClip.reset(); cutHover.reset(); redraw(); }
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
            if (menuDown) {
                // The cut tool's right click removes the shorter side of the clip.
                if (tool == Tool::scissors) { cutAway (s, h.clip, timeAt (e.position.x)); cutHover.reset(); return; }
                clipMenu (h.clip, gTrack, e.position);
                return;
            }
            origin = s.project.tracks[(size_t) l->first].clips[(size_t) l->second];
            gClip = h.clip;
            select (s, Selection::of (Selection::Kind::clip, h.clip));
            float x = e.position.x - h.x, y = e.position.y - h.y, w = h.w;
            if (freeKey (e) || tool == Tool::scissors) cut = origin->start + x / sh.pps;
            switch (tool) {
                case Tool::pointer:
                    if (auto f = fadeHandleAt (*origin, sh.pps, w, x, y)) mode = *f ? Mode::fadeIn : Mode::fadeOut;
                    else if (x < 7) mode = Mode::left;
                    else if (x > w - 7) { mode = Mode::right; stretching = e.isAltDown() && origin->take(); }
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
        case Hit::Kind::bend: {
            auto* t = sh.track (*h.row);
            if (! t || ! t->lane || menuDown) return;
            gParam = *t->lane;
            if (e.repeatClickCount() >= 2) { setKeyBend (s, t->id, gParam, h.key, std::nullopt); return; }
            const auto& keys = t->keys (gParam);
            for (size_t i = 0; i + 1 < keys.size(); ++i)
                if (keys[i].id == h.key) { bendA = keys[i].value; bendB = keys[i + 1].value; }
            bending = h.key;
            mode = Mode::bend;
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
    if (mode == Mode::bend && bending) {
        if (! moved && std::abs (dy) < 1) return;
        moved = true;
        // Where the pointer is between the two values, as the bend that puts the curve's middle there.
        float ya = autoY (gParam, bendA, laneTop), yb = autoY (gParam, bendB, laneTop);
        if (std::abs (yb - ya) <= 2) return;
        double v = bendFor ((e.position.y - ya) / (yb - ya));
        setKeyBend (s, gTrack, gParam, *bending, std::abs (v) < 0.03 ? std::nullopt : std::optional<double> (v), true);
        return;
    }
    if (xOrigin && (mode == Mode::crossLeft || mode == Mode::crossRight || mode == Mode::crossSlide)) {
        // Left edge moves B's start, right edge moves A's end, the middle moves both. Fades always match the overlap.
        if (! moved) { if (std::max (std::abs (dx), std::abs (dy)) <= 2) return; moved = true; }
        const auto& o = *xOrigin;
        // Up and down bends both curves together.
        const auto bent = bentShape (o.a.outShape(), -dy);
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
        if (bent != o.a.outShape()) {
            if (bent == FadeShape::equalPower) { pair.first.fadeOutShape.reset(); pair.second.fadeInShape.reset(); }
            else { pair.first.fadeOutShape = bent; pair.second.fadeInShape = bent; }
        }
        s.live ([pair] (Project& p) { put (pair, p); });
        return;
    }
    if (! origin || mode == Mode::tool || mode == Mode::none || mode == Mode::lane) return;
    const Clip o = *origin;
    if (! moved) {
        const float far = mode == Mode::gain ? std::abs (dy) : mode == Mode::fadeIn || mode == Mode::fadeOut ? std::max (std::abs (dx), std::abs (dy)) : std::abs (dx);
        if (far <= 2) return;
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
                // Sideways sets the length; up and down bends the curve.
                if (fin) {
                    c.fadeIn = std::min (o.duration - o.fadeOut, std::max (0.0, at - o.start));
                    auto bs = bentShape (o.inShape(), -dy);
                    if (bs == FadeShape::equalPower) c.fadeInShape.reset(); else c.fadeInShape = bs;
                } else {
                    c.fadeOut = std::min (o.duration - o.fadeIn, std::max (0.0, o.end() - at));
                    auto bs = bentShape (o.outShape(), -dy);
                    if (bs == FadeShape::equalPower) c.fadeOutShape.reset(); else c.fadeOutShape = bs;
                }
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
            if (stretching) {
                // Alt held: the same sound over a new length. While dragging it is shown by changing the speed; on
                // release it is made again at its own pitch.
                double d = std::min (o.duration * 10, std::max (o.duration / 10, std::max (0.05, en - o.start)));
                c.rate = o.speed() * o.duration / d;
                c.duration = d;
            } else {
                double longest = o.loop ? std::numeric_limits<double>::infinity() : source - o.offset;
                c.duration = std::min (longest, std::max (0.05, en - o.start));
            }
            break;
        }
        case Mode::fadeIn: {
            c.fadeIn = std::min (o.duration - o.fadeOut, std::max (0.0, o.fadeIn + dt));
            // Dragging the handle up or down bends the curve.
            auto b = bentShape (o.inShape(), -dy);
            if (b == FadeShape::equalPower) c.fadeInShape.reset(); else c.fadeInShape = b;
            break;
        }
        case Mode::fadeOut: {
            c.fadeOut = std::min (o.duration - o.fadeIn, std::max (0.0, o.fadeOut - dt));
            auto b = bentShape (o.outShape(), -dy);
            if (b == FadeShape::equalPower) c.fadeOutShape.reset(); else c.fadeOutShape = b;
            break;
        }
        default: break;
    }
    std::optional<Uuid> over;
    if (mode == Mode::move) over = trackUnder (e.position.y).value_or (gTrack);
    sh.dropTrack = over;
    const bool stretch = mode == Mode::right && stretching;
    s.live ([=] (Project& p) {
        if (auto l = p.locateClip (id)) {
            auto& k = p.tracks[(size_t) l->first].clips[(size_t) l->second];
            k.start = c.start; k.duration = c.duration; k.offset = c.offset; k.fadeIn = c.fadeIn; k.fadeOut = c.fadeOut;
            k.fadeInShape = c.fadeInShape; k.fadeOutShape = c.fadeOutShape;
            if (stretch) k.rate = c.rate;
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
        case Mode::bend:
            if (moved) s.commit();
            bending.reset();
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
            // Moved or trimmed into a neighbour on its track: the overlap becomes a crossfade.
            if (moved && (m == Mode::move || m == Mode::left || m == Mode::right)) {
                auto id = gClip;
                s.live ([id] (Project& p) { crossfadeOverlaps (id, p); });
            }
            // Alt-dragged the right edge: the sound is made again at the new length. The stretch ends the gesture, so
            // one undo puts back the clip as it was before the drag.
            if (moved && stretching && m == Mode::right && origin) {
                if (auto now = s.layoutClip (gClip)) { s.stretchClip (gClip, now->duration, origin, false); stretching = false; break; }
            }
            if (moved) s.commit();
            break;
    }
    stretching = false;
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
    if (clip.stretchSource()) m.item ("Remove Time Stretch", [&s, id] { s.removeStretch (id); });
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
