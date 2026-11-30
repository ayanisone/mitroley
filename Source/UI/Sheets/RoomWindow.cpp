#include <algorithm>
#include <cmath>
#include "RoomWindow.h"
#include "Engine/Exporter.h"
#include "UI/Mixer/MixerCommon.h"
#include "UI/Mixer/MixerActions.h"
#include "Sheet.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace mt {

// MARK: - Speakers

namespace Speakers {
const std::array<const char*, 12> names { "L", "R", "C", "LFE", "Lrs", "Rrs", "Lss", "Rss", "Ltf", "Rtf", "Ltr", "Rtr" };
const std::array<Vec3, 12> places { Vec3 { -1, 1, 0 }, Vec3 { 1, 1, 0 }, Vec3 { 0, 1, 0 }, Vec3 { -0.45, 1, -0.3 },
                                    Vec3 { -1, -1, 0 }, Vec3 { 1, -1, 0 }, Vec3 { -1, 0, 0 }, Vec3 { 1, 0, 0 },
                                    Vec3 { -0.6, 0.5, 1 }, Vec3 { 0.6, 0.5, 1 }, Vec3 { -0.6, -0.5, 1 }, Vec3 { 0.6, -0.5, 1 } };

std::array<double, 12> levels (Store& store) {
    const auto& p = store.project;
    const double t = store.playhead();
    const bool anySolo = p.anySolo();
    auto& m = mixer::meters (store);
    std::vector<double> power (12, 0.0);
    for (auto& tr : p.tracks) {
        const double level = m.track (tr.id);
        if (level <= 0.00005) continue;
        const auto mx = p.mix (tr, t, anySolo);
        std::vector<double> g (12, 0.0);
        if (tr.spatial) {
            auto pan = Exporter::pan714 (mx.position);
            for (size_t c = 0; c < 12 && c < pan.size(); ++c) g[c] = pan[c];
        } else {
            const double a = (std::clamp (mx.pan, -1.0, 1.0) + 1) / 2 * pi / 2;
            g[0] = std::cos (a); g[1] = std::sin (a);
        }
        // The room's reverb wraps around: front, sides, rears and a little overhead.
        double wet = 0;
        for (auto& [id, v] : mx.sends) wet += v;
        wet = std::min (1.0, wet);
        const std::pair<int, double> spread[] { { 0, 0.8 }, { 1, 0.8 }, { 6, 0.45 }, { 7, 0.45 }, { 4, 0.3 }, { 5, 0.3 }, { 8, 0.3 }, { 9, 0.3 }, { 10, 0.2 }, { 11, 0.2 } };
        for (auto [c, k] : spread) g[(size_t) c] += wet * k;
        g[3] += tr.lfeSend() * 0.316;
        for (size_t c = 0; c < 12; ++c) power[c] += std::pow (level * g[c], 2);
    }
    auto folded = fold (p.format(), power);
    std::array<double, 12> out {};
    for (size_t c = 0; c < 12 && c < folded.size(); ++c) out[c] = std::clamp ((linearToDb (std::sqrt (folded[c])) + 54) / 54, 0.0, 1.0);
    return out;
}
}

namespace {

struct Dot {
    Uuid id;
    std::string name;
    Colour colour;
    Vec3 now;
    std::vector<Vec3> past, future;
    double level = 0;
    bool silent = false;
};

std::vector<Dot> dots (Store& store) {
    const auto& p = store.project;
    const double t = store.playhead(), trail = 2.0;
    const bool anySolo = p.anySolo();
    std::vector<Dot> out;
    for (auto& tr : p.tracks) {
        if (! tr.spatial) continue;
        auto pos = [&] (double at) { return p.mix (tr, std::clamp (at, 0.0, p.duration), anySolo).position; };
        Dot d;
        d.id = tr.id; d.name = tr.name; d.colour = colour (tr.kind); d.now = pos (t);
        for (double s = 0; s <= trail + 1e-9; s += 0.08) { d.past.push_back (pos (t - s)); d.future.push_back (pos (t + s)); }
        bool playing = false;
        for (auto& c : tr.clips) if (t >= c.start && t < c.end()) playing = true;
        const double level = mixer::meters (store).track (tr.id);
        d.level = std::clamp ((linearToDb (level) + 54) / 54, 0.0, 1.0);
        d.silent = ! playing || p.mix (tr, t, anySolo).gain <= 0.0001;
        out.push_back (d);
    }
    return out;
}

std::optional<Uuid> selectedTrack (Store& s) {
    if (s.selection.kind == Selection::Kind::track) return s.selection.id;
    return {};
}

// MARK: - The 3D scene

struct V3 { double x = 0, y = 0, z = 0; };
V3 operator- (V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
V3 operator+ (V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
V3 operator* (V3 a, double k) { return { a.x * k, a.y * k, a.z * k }; }
double dot3 (V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross (V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
V3 norm (V3 a) { double l = std::sqrt (dot3 (a, a)); return l > 0 ? a * (1 / l) : a; }

class Scene : public visage::Frame {
public:
    enum class Camera { threeQuarter, front, top, side };
    // Room size in scene units. Ear level is y = 0; the floor sits a little below it.
    static constexpr double half = 2.2, ceiling = 1.7, floorY = -0.75;
    static constexpr V3 target { 0, 0.3, 0 };
    struct Orbit { double azimuth, elevation, distance; };

    static V3 point (const Vec3& v) { return { v.x * half, v.z >= 0 ? v.z * ceiling : v.z * 2.2, -v.y * half }; }
    static Orbit orbitFor (Camera c) {
        const double d = half;
        auto from = [] (double x, double y, double z) {
            const double dy = y - target.y, r = std::sqrt (x * x + dy * dy + z * z);
            return Orbit { std::atan2 (x, z), std::asin (dy / r), r };
        };
        switch (c) {
            case Camera::threeQuarter: return from (d * 1.9, d * 1.35, d * 2.6);
            case Camera::front: return from (0, 0.5, d * 3.4);
            // 89 degrees, not 90: straight down has no defined up and the view would flip.
            case Camera::top: return { 0, 89 * pi / 180, d * 3.6 - target.y };
            case Camera::side: return from (d * 3.4, 0.5, 0);
        }
        return from (d * 1.9, d * 1.35, d * 2.6);
    }

    explicit Scene (Store& s) : store (s), clock ([this] (double dt) { return animate (dt); }) {}

    void setCamera (Camera c) { preset = c; reset(); }
    void reset() {
        from = orbit;
        to = orbitFor (preset);
        blend = 0;
        clock.kick();
    }

    std::vector<Dot> list;
    std::array<double, 12> channels {};
    std::vector<int> shown;

    void draw (visage::Canvas& c) override {
        c.setColor (visage::Color (0xff0c0c0e));
        c.fill (0, 0, width(), height());
        setupCamera();
        const double H = half, top = ceiling, bottom = floorY;

        // Floor, floor grid, the room's edges, the ear-level ring and the screen.
        quad (c, { -H, bottom, -H }, { H, bottom, -H }, { H, bottom, H }, { -H, bottom, H }, white (0.025f));
        for (int i = 0; i <= 8; ++i) {
            const double u = -H + i * H / 4;
            line (c, { u, bottom, -H }, { u, bottom, H }, white (0.09f));
            line (c, { -H, bottom, u }, { H, bottom, u }, white (0.09f));
        }
        for (double y : { bottom, top }) {
            V3 k[4] { { -H, y, -H }, { H, y, -H }, { H, y, H }, { -H, y, H } };
            for (int i = 0; i < 4; ++i) line (c, k[i], k[(i + 1) % 4], white (0.28f));
        }
        const std::pair<double, double> corners[] { { -H, -H }, { H, -H }, { H, H }, { -H, H } };
        for (auto [x, z] : corners) line (c, { x, bottom, z }, { x, top, z }, white (0.28f));
        {
            V3 k[4] { { -H, 0, -H }, { H, 0, -H }, { H, 0, H }, { -H, 0, H } };
            for (int i = 0; i < 4; ++i) line (c, k[i], k[(i + 1) % 4], white (0.1f));
        }
        const double sw = H * 1.25 / 2;
        quad (c, { -sw, 0.35 - 0.575, -H + 0.01 }, { sw, 0.35 - 0.575, -H + 0.01 }, { sw, 0.35 + 0.575, -H + 0.01 }, { -sw, 0.35 + 0.575, -H + 0.01 }, white (0.07f));

        // What stands in the room, drawn far to near.
        struct Item { double depth; std::function<void()> paint; };
        std::vector<Item> items;
        // The listener: a head over a cone.
        items.push_back ({ depth ({ 0, 0, 0 }), [&] {
            if (auto b = project ({ 0, -0.67, 0 }), t = project ({ 0, -0.17, 0 }); b && t) {
                const float rb = (float) (0.2 * b->k), rt = (float) (0.07 * t->k);
                c.setColor (grey (0.4f));
                c.triangle (b->x - rb, b->y, b->x + rb, b->y, t->x, t->y - rt);
            }
            if (auto h = project ({ 0, 0, 0 })) { c.setColor (grey (0.75f)); mixer::dot (c, h->x, h->y, (float) (0.13 * h->k)); }
        } });
        for (int i = 0; i < 12; ++i) {
            if (std::find (shown.begin(), shown.end(), i) == shown.end()) continue;
            const V3 at = point (Speakers::places[(size_t) i]);
            items.push_back ({ depth (at), [this, &c, i, at] {
                auto s = project (at);
                if (! s) return;
                const bool sub = i == 3;
                const float l = (float) channels[(size_t) i];
                const float w = (float) ((sub ? 0.34 : 0.2) * s->k), h = (float) ((sub ? 0.34 : 0.28) * s->k);
                c.setColor (visage::Color (1.0f, 0.22f + 0.78f * l, 0.22f + 0.4f * l, 0.22f - 0.1f * l));
                c.roundedRectangle (s->x - w / 2, s->y - h / 2, w, h, std::max (1.0f, w * 0.15f));
                const double ly = at.y + (Speakers::places[(size_t) i].z >= 1 ? -0.28 : 0.3);
                if (auto lp = project ({ at.x, ly, at.z })) {
                    const float size = std::clamp ((float) (0.13 * lp->k), 8.0f, 13.0f);
                    drawText (c, Speakers::names[(size_t) i], size, true, white (0.5f), lp->x - 30, lp->y - size, 60, size * 1.6f, visage::Font::kCenter);
                }
            } });
        }
        const auto sel = selectedTrack (store);
        for (auto& d : list) {
            const V3 at = point (d.now);
            items.push_back ({ depth (at), [this, &c, &d, at, sel] {
                const auto col = vc (d.colour);
                path (c, d.past, d.colour.opacity (d.silent ? 0.3 : 0.95));
                path (c, d.future, d.colour.opacity (d.silent ? 0.12 : 0.35));
                // A line down to the floor shows where the object is in the room.
                path (c, { d.now, Vec3 { d.now.x, d.now.y, floorY / 2.2 } }, d.colour.opacity (0.3));
                auto s = project (at);
                if (! s) return;
                const bool picked = sel && *sel == d.id;
                const double k = (0.8 + 0.9 * d.level) * (picked ? 1.25 : 1);
                auto fill = picked ? d.colour.mix (Colour::hex (0xffffff), 0.35) : d.colour;
                c.setColor (vc (fill.opacity (d.silent ? 0.35 : 1)));
                mixer::dot (c, s->x, s->y, (float) (0.11 * k * s->k));
                if (auto lp = project (at + V3 { 0, 0.22, 0 })) {
                    const float size = std::clamp ((float) (0.15 * lp->k), 9.0f, 14.0f);
                    drawText (c, d.name, size, true, white (d.silent ? 0.35f : 1), lp->x - 80, lp->y - size, 160, size * 1.6f, visage::Font::kCenter);
                }
                (void) col;
            } });
        }
        std::sort (items.begin(), items.end(), [] (auto& a, auto& b) { return a.depth > b.depth; });
        for (auto& it : items) it.paint();
        drawText (c, caption, 11.5f, false, vc (Theme::tertiary()), 14, 14, width() * 0.6f, 18);
    }
    std::string caption;

    void mouseDown (const visage::MouseEvent& e) override {
        if (e.repeatClickCount() == 2) { reset(); return; }
        last = e.position;
    }
    void mouseDrag (const visage::MouseEvent& e) override {
        const auto d = e.position - last;
        last = e.position;
        clock.stop();
        orbit.azimuth = std::remainder (orbit.azimuth - d.x * 0.008, 2 * pi);
        orbit.elevation = std::clamp (orbit.elevation + d.y * 0.008, -5 * pi / 180, 89 * pi / 180);
        redraw();
    }
    bool mouseWheel (const visage::MouseEvent& e) override {
        const double dy = e.precise_wheel_delta_y;
        if (dy == 0) return false;
        const double nearest = orbitFor (Camera::threeQuarter).distance * 0.6, farthest = orbitFor (Camera::threeQuarter).distance * 1.6;
        orbit.distance = std::clamp (orbit.distance * std::exp (-dy * 0.6), nearest, farthest);
        redraw();
        return true;
    }

private:
    struct P { float x, y; double k; };   // k: pixels per scene unit at that depth
    void setupCamera() {
        const double r = orbit.distance * std::cos (orbit.elevation);
        cam = { target.x + r * std::sin (orbit.azimuth), target.y + orbit.distance * std::sin (orbit.elevation), target.z + r * std::cos (orbit.azimuth) };
        fwd = norm (target - cam);
        right = norm (cross (fwd, { 0, 1, 0 }));
        up = cross (right, fwd);
        focal = (height() / 2) / std::tan (46 * pi / 180 / 2);
    }
    double depth (V3 p) const { return dot3 (p - cam, fwd); }
    std::optional<P> project (V3 p) const {
        const V3 v = p - cam;
        const double z = dot3 (v, fwd);
        if (z < 0.05) return {};
        return P { (float) (width() / 2 + dot3 (v, right) / z * focal), (float) (height() / 2 - dot3 (v, up) / z * focal), focal / z };
    }
    void line (visage::Canvas& c, V3 a, V3 b, visage::Color col) {
        auto pa = project (a), pb = project (b);
        if (! pa || ! pb) return;
        c.setColor (col);
        c.segment (pa->x, pa->y, pb->x, pb->y, 1.0f, false);
    }
    void quad (visage::Canvas& c, V3 a, V3 b, V3 d, V3 e, visage::Color col) {
        auto pa = project (a), pb = project (b), pd = project (d), pe = project (e);
        if (! pa || ! pb || ! pd || ! pe) return;
        c.setColor (col);
        c.triangle (pa->x, pa->y, pb->x, pb->y, pd->x, pd->y);
        c.triangle (pa->x, pa->y, pd->x, pd->y, pe->x, pe->y);
    }
    void path (visage::Canvas& c, const std::vector<Vec3>& pts, Colour col) {
        for (size_t i = 0; i + 1 < pts.size(); ++i) line (c, point (pts[i]), point (pts[i + 1]), vc (col));
    }
    bool animate (double dt) {
        blend = std::min (1.0, blend + dt / 0.35);
        const double e = blend * blend * (3 - 2 * blend);
        double daz = std::remainder (to.azimuth - from.azimuth, 2 * pi);
        orbit = { from.azimuth + daz * e, from.elevation + (to.elevation - from.elevation) * e, from.distance + (to.distance - from.distance) * e };
        redraw();
        return blend < 1;
    }

    Store& store;
    Camera preset = Camera::threeQuarter;
    Orbit orbit = orbitFor (Camera::threeQuarter), from = orbit, to = orbit;
    double blend = 1;
    V3 cam, fwd, right, up;
    double focal = 1;
    visage::Point last;
    FrameClock clock;
};

// MARK: - The strip under the room

/// One meter per speaker of the session's format, on a dB scale, with a peak marker that holds for a moment.
class ChannelMeters : public visage::Frame {
public:
    explicit ChannelMeters (Store& s) : store (s) { Hints::attach (*this, "How much signal each speaker of this session's format is getting, in dB below full scale, worked out with the same panner and fold-downs the exports use. The small bar is the highest level of the last second or so."); }
    std::array<double, 12> levels {}, holds {};
    std::array<double, 12> heldAt {};
    /// Takes new levels; true while a hold still has to fall.
    bool take (const std::array<double, 12>& now) {
        const double t = nowSeconds();
        bool moving = false;
        for (size_t c = 0; c < 12; ++c) {
            if (now[c] >= holds[c]) { holds[c] = now[c]; heldAt[c] = t; }
            else if (t - heldAt[c] > 1.2) holds[c] = std::max (now[c], holds[c] - 0.02);
            moving = moving || holds[c] > 0.001 || now[c] > 0.001;
        }
        levels = now;
        redraw();
        return moving;
    }
    void draw (visage::Canvas& c) override {
        static constexpr std::pair<int, int> order[] { { 0, 0 }, { 2, 0 }, { 1, 0 }, { 6, 1 }, { 7, 1 }, { 4, 2 }, { 5, 2 }, { 8, 3 }, { 9, 3 }, { 10, 3 }, { 11, 3 }, { 3, 4 } };
        const auto form = store.project.format();
        const auto has = channels (form);
        std::vector<std::pair<int, int>> shownList;
        std::set<int> groupSet;
        for (auto o : order) if (std::find (has.begin(), has.end(), o.first) != has.end()) { shownList.push_back (o); groupSet.insert (o.second); }
        const float scale = 26, gap = 12, label = 18;
        const int groups = (int) groupSet.size();
        const float cell = std::min (44.0f, std::max (10.0f, (width() - scale - gap * (float) std::max (0, groups - 1)) / (float) std::max<size_t> (1, shownList.size())));
        const float bar = std::min (14.0f, std::max (4.0f, cell * 0.4f));
        const float h = std::max (20.0f, height() - label);
        const float total = scale + cell * (float) shownList.size() + gap * (float) std::max (0, groups - 1);
        float x = std::round ((width() - total) / 2);
        auto unit = [] (double db) { return (float) std::clamp ((db + 54) / 54, 0.0, 1.0); };
        std::vector<double> marks = h > 150 ? std::vector<double> { 0, -6, -12, -20, -30, -40, -54 } : h > 80 ? std::vector<double> { 0, -12, -30, -54 } : std::vector<double> { 0, -54 };
        for (double m : marks) {
            const float y = std::min (h - 10, std::max (0.0f, h * (1 - unit (m)) - 5));
            drawText (c, mt::fmt ("%.0f", m), 8.5f, false, vc (Theme::tertiary()), x, y, scale - 6, 10, visage::Font::kRight);
        }
        x += scale;
        const visage::Color green (1.0f, 0.36f, 0.82f, 0.32f), yellow (1.0f, 0.93f, 0.78f, 0.2f), orange (1.0f, 0.96f, 0.52f, 0.16f);
        const float y20 = h * (1 - unit (-20)), y6 = h * (1 - unit (-6));
        for (size_t i = 0; i < shownList.size(); ++i) {
            const int ch = shownList[i].first;
            if (i > 0 && shownList[i - 1].second != shownList[i].second) x += gap;
            const float bx = x + cell / 2 - bar / 2;
            auto zones = [&] (float alpha, float from) {
                auto band = [&] (visage::Color col, float a, float b) {
                    a = std::max (a, from);
                    if (b > a) { c.setColor (col.withAlpha (col.alpha() * alpha)); c.rectangle (bx, a, bar, b - a); }
                };
                band (orange, 0, y6); band (yellow, y6, y20); band (green, y20, h);
            };
            zones (0.22f, 0);
            zones (1, h * (1 - (float) levels[(size_t) ch]));
            const double hold = holds[(size_t) ch];
            if (hold > 0.02) {
                const double db = hold * 54 - 54;
                c.setColor (db > -6 ? orange : db > -20 ? yellow : green);
                c.roundedRectangle (bx, h - h * (float) hold, bar, 3, 1);
            }
            if (cell >= 17) {
                std::string n = Speakers::names[(size_t) ch];
                if (form == MixFormat::surround51 && ch == 6) n = "Ls";
                if (form == MixFormat::surround51 && ch == 7) n = "Rs";
                drawText (c, n, cell >= 26 ? 10 : 8.5f, true, levels[(size_t) ch] > 0.02 ? white (1) : vc (Theme::tertiary()), x, h, cell, label, visage::Font::kCenter);
            }
            x += cell;
        }
    }
private:
    Store& store;
};

/// Loudness in the Room window: what is heard now, and the full mix in each format once measured.
class RoomLoudness : public visage::Frame {
public:
    explicit RoomLoudness (Store& s) : store (s) {
        addChild (&measure);
        measure.onClick = [this] { run(); };
        Hints::attach (measure, "Renders the session and reads the loudness of the 7.1.4 (what an Atmos renderer plays), the 5.1 and the stereo versions. Takes about as long as an export.");
        Hints::attach (*this, "Integrated loudness of what you are hearing, in LUFS, and its true peak. Momentary and short-term readings are in the master effects' loudness meter.");
    }
    void resized() override { measure.setBounds (0, 92, std::min (width(), measure.idealWidth()), PillButton::kHeight); }
    void draw (visage::Canvas& c) override {
        const auto m = mixer::Hooks::loudness ? mixer::Hooks::loudness() : Engine::Loudness {};
        drawTracked (c, monitorSpatial ? "BINAURAL" : "STEREO", 9, 0.8f, vc (Theme::tertiary()), 0, 0, width(), 12);
        const auto big = m.integrated ? mt::fmt ("%.1f", *m.integrated) : std::string ("\xe2\x80\x93");
        drawText (c, big, 26, false, white (1), 0, 16, width(), 34);
        drawText (c, "LUFS", 9.5f, true, vc (Theme::tertiary()), textWidth (big, 26) + 5, 30, 40, 16);
        drawText (c, m.truePeak ? mt::fmt ("Peak %.1f dBTP", *m.truePeak) : std::string ("Peak \xe2\x80\x93"), 11, false, vc (Theme::secondary()), 0, 56, width(), 16);
        float y = 92 + PillButton::kHeight + 8;
        if (problem) { drawText (c, *problem, 10.5f, false, vc (Theme::danger()), 0, y, width(), 14); y += 18; }
        for (auto& r : rows) {
            drawText (c, r.name, 11, false, vc (Theme::secondary()), 0, y, width() - 50, 16);
            drawText (c, r.lufs ? mt::fmt ("%.1f", *r.lufs) : std::string ("\xe2\x80\x93"), 11, true, white (1), width() - 50, y, 50, 16, visage::Font::kRight);
            y += 18;
        }
    }
    bool monitorSpatial = false;
private:
    void run() {
        if (measuring || ! mixer::Hooks::measureMix) return;
        measuring = true;
        problem.reset();
        measure.setText ("Measuring");
        measure.setEnabled (false);
        auto flag = alive;
        mixer::Hooks::measureMix (store, [this, flag] (std::vector<mixer::Hooks::MixMeasure> r, std::string why) {
            if (! *flag) return;
            measuring = false;
            measure.setText ("Measure full mix");
            measure.setEnabled (true);
            rows = r;
            if (! why.empty()) problem = why;
            redraw();
        });
        redraw();
    }
public:
    ~RoomLoudness() override { *alive = false; }
private:
    Store& store;
    PillButton measure { "Measure full mix" };
    bool measuring = false;
    std::vector<mixer::Hooks::MixMeasure> rows;
    std::optional<std::string> problem;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
};

/// The list of objects. Click one to select its track.
class DotList : public visage::Frame {
public:
    explicit DotList (Store& s) : store (s) {}
    std::vector<Dot> list;
    void draw (visage::Canvas& c) override {
        const auto sel = selectedTrack (store);
        float y = 0;
        for (auto& d : list) {
            const bool picked = sel && *sel == d.id;
            c.setColor (vc (d.colour.opacity (d.silent ? 0.35 : 1)));
            mixer::dot (c, 4, y + 9, 4);
            drawText (c, d.name, 12, picked, d.silent ? vc (Theme::tertiary()) : white (1), 15, y, width() - 15, 18);
            y += 25;
        }
    }
    void mouseDown (const visage::MouseEvent& e) override {
        const int i = (int) (e.position.y / 25);
        if (i >= 0 && i < (int) list.size()) { store.selection = Selection::of (Selection::Kind::track, list[(size_t) i].id); store.changed(); }
    }
    void mouseMove (const visage::MouseEvent& e) override {
        const int i = (int) (e.position.y / 25);
        if (i >= 0 && i < (int) list.size()) {
            auto& d = list[(size_t) i];
            Hints::shared().set (fmt ("Left to right %+.2f, depth %+.2f, height %.2f", d.now.x, d.now.y, d.now.z));
        }
    }
private:
    Store& store;
};

} // namespace

// MARK: - The view

class RoomView : public visage::Frame {
public:
    explicit RoomView (Store& s) : store (s), scene (s), meters (s), loud (s), objects (s),
        clock ([this] (double) { return tick(); }) {
        for (visage::Frame* f : std::initializer_list<visage::Frame*> { &scene, &meters, &loud, &objects, &resetView, formatPick.get(), &views, &pin }) addChild (f);
        resetView.onClick = [this] { scene.reset(); };
        resetView.setDisc (white (0.07f));
        Hints::attach (resetView, "Reset the view (double-click the room)");
        views.onSelect = [this] (int i) { scene.setCamera ((Scene::Camera) i); };
        pin.onClick = [this] {
            store.settings().set ("roomPinned", ! store.settings().flag ("roomPinned", true));
            store.settings().save();
            applyPin();
        };
        Hints::attach (pin, "Keep the Room in front of the main window");
        Hints::attach (*formatPick, "What the session is mixed for. It decides which speakers and meters are shown here: Stereo and Binaural have two, 5.1 has six, 7.1.4 has twelve.");
        token = store.listen ([this] { refresh(); });
        refresh();
    }
    ~RoomView() override { store.unlisten (token); }

    std::function<void*()> nativeHandle;
    void applyPin() {
        const bool on = store.settings().flag ("roomPinned", true);
        pin.setProminent (on);
#ifdef _WIN32
        // Pinned, the room floats over the main window (owned by it) instead of dropping behind it on the first click there.
        if (nativeHandle && nativeHandle()) SetWindowLongPtrW ((HWND) nativeHandle(), GWLP_HWNDPARENT, on ? (LONG_PTR) Look::nativeWindow() : 0);
#endif
    }

    void resized() override {
        const float W = width(), H = height();
        const float meterH = std::clamp ((float) store.settings().number ("roomMeterHeight", 210), 140.0f, std::max (140.0f, H - 200));
        const float sceneH = H - meterH - 1;
        scene.setBounds (0, 0, W, sceneH);
        // Top right: reset, format, the four views, pin.
        float x = W - 12;
        pin.setBounds (x - 110, 12, 110, PillButton::kHeight); x -= 118;
        views.setBounds (x - views.idealWidth(), 12, views.idealWidth(), views.idealHeight()); x -= views.idealWidth() + 8;
        formatPick->setBounds (x - 96, 12, 96, PillButton::kHeight); x -= 104;
        resetView.setBounds (x - 30, 11, 30, 30);
        // The strip: meters take what the two side columns leave, and never less than 280.
        const float pad = 14, room = std::max (0.0f, W - 280 - 2);
        const float loudW = std::min ((float) store.settings().number ("roomLoudnessWidth", 190), std::max (140.0f, room * 0.55f));
        const float listW = std::min ((float) store.settings().number ("roomListWidth", 170), std::max (110.0f, room - loudW));
        const float top = sceneH + 1;
        const float mw = W - loudW - listW - 2;
        meters.setBounds (pad, top + pad, std::max (0.0f, mw - 2 * pad), meterH - 2 * pad);
        loud.setBounds (mw + 1 + pad, top + pad, loudW - 2 * pad, meterH - 2 * pad);
        objects.setBounds (mw + loudW + 2 + pad, top + pad, listW - 2 * pad, meterH - 2 * pad);
        dividers = { mw, mw + loudW + 1 };
        stripTop = top - 1;
    }
    void draw (visage::Canvas& c) override {
        c.setColor (vc (Theme::bg()));
        c.fill (0, 0, width(), height());
        c.setColor (vc (Theme::current().panel));
        c.fill (0, stripTop, width(), height() - stripTop);
        c.setColor (vc (Theme::line()));
        c.fill (0, stripTop, width(), 1);
        for (float d : dividers) c.fill (d, stripTop, 1, height() - stripTop);
    }

    // The strip's top edge sets its height; the two lines between its columns set the side columns' widths
    // (dragging a line left makes the column on its right wider). Kept in Settings, as @AppStorage does.
    enum class Edge { none, top, loudness, list };
    Edge edgeAt (visage::Point p) const {
        if (std::abs (p.y - stripTop) <= 5) return Edge::top;
        if (p.y > stripTop) for (size_t i = 0; i < dividers.size(); ++i)
            if (std::abs (p.x - dividers[i]) <= 5) return i == 0 ? Edge::loudness : Edge::list;
        return Edge::none;
    }
    static const char* keyOf (Edge e) { return e == Edge::top ? "roomMeterHeight" : e == Edge::loudness ? "roomLoudnessWidth" : "roomListWidth"; }
    void showCursor (Edge e) {
        setCursorStyle (e == Edge::none ? visage::MouseCursor::Arrow : e == Edge::top ? visage::MouseCursor::VerticalResize : visage::MouseCursor::HorizontalResize);
    }
    void mouseMove (const visage::MouseEvent& e) override { if (dragging == Edge::none) showCursor (edgeAt (e.position)); }
    void mouseExit (const visage::MouseEvent&) override { if (dragging == Edge::none) showCursor (Edge::none); }
    void mouseDown (const visage::MouseEvent& e) override {
        dragging = edgeAt (e.position);
        if (dragging == Edge::none) return;
        const double fallback = dragging == Edge::top ? 210 : dragging == Edge::loudness ? 190 : 170;
        // Start from what is shown, which may be less than what is stored when the window is small.
        dragFrom = dragging == Edge::top ? height() - stripTop - 1
                 : dragging == Edge::loudness ? dividers[1] - dividers[0] - 1 : width() - dividers[1] - 1;
        if (dragFrom <= 0) dragFrom = store.settings().number (keyOf (dragging), fallback);
        dragAt = dragging == Edge::top ? e.position.y : e.position.x;
    }
    void mouseDrag (const visage::MouseEvent& e) override {
        if (dragging == Edge::none) return;
        const double moved = (dragging == Edge::top ? e.position.y : e.position.x) - dragAt;
        const double v = dragging == Edge::top ? std::clamp (dragFrom - moved, 140.0, 420.0)
                       : dragging == Edge::loudness ? std::clamp (dragFrom - moved, 140.0, 340.0) : std::clamp (dragFrom - moved, 110.0, 340.0);
        store.settings().set (keyOf (dragging), v);
        resized();
        redraw();
    }
    void mouseUp (const visage::MouseEvent& e) override {
        if (dragging == Edge::none) return;
        dragging = Edge::none;
        store.settings().save();
        showCursor (edgeAt (e.position));
    }

    void refresh() {
        scene.list = dots (store);
        scene.shown = channels (store.project.format());
        objects.list = scene.list;
        loud.monitorSpatial = monitor;
        formatPick->refresh();
        scene.caption = scene.list.empty() ? "No spatial tracks yet. Turn on \"Spatial object\" for a track to see it here."
                                     : "Drag to look around \xc2\xb7 scroll to zoom \xc2\xb7 double-click to reset";
        scene.redraw(); objects.redraw(); loud.redraw();
        tick();
        clock.kick();
    }

    bool monitor = false;

private:
    bool tick() {
        auto& m = mixer::meters (store);
        m.poll();
        const bool playing = store.engine().isPlaying() || m.running();
        if (playing) { scene.list = dots (store); objects.list = scene.list; objects.redraw(); loud.redraw(); }
        scene.channels = Speakers::levels (store);
        const bool falling = meters.take (scene.channels);
        scene.redraw();
        return playing || falling;
    }

    Store& store;
    Scene scene;
    ChannelMeters meters;
    RoomLoudness loud;
    DotList objects;
    IconButton resetView { Icon::repeat, 12 };
    std::unique_ptr<Picker> formatPick = std::make_unique<Picker> (
        std::vector<Picker::Option> { { "7.1.4", "7.1.4" }, { "5.1", "5.1" }, { "binaural", "Binaural" }, { "stereo", "Stereo" } },
        [this] { return toString (store.project.format()); },
        [this] (const std::string& v) { if (auto f = mixFormatFrom (v)) store.mutate ([&] (Project& p) { p.mixFormat = *f; }, false); });
    SegmentedPill views { { "3D", "Front", "Top", "Side" }, 52, 24, 11.5f };
    PillButton pin { "Keep in front" };
    std::vector<float> dividers;
    float stripTop = 0;
    Edge dragging = Edge::none;
    double dragFrom = 0, dragAt = 0;
    int token = 0;
    FrameClock clock;
};

// MARK: - Window

RoomWindow::RoomWindow (Store& s) : store (s), view (std::make_unique<RoomView> (s)) {
    view->nativeHandle = [this] () -> void* { return window() ? window()->nativeHandle() : nullptr; };
    setTitle ("Room");
    addChild (view.get());
    onCloseRequested().set ([this] {
        auto done = onClosed;
        if (done) visage::runOnEventThread (done);
        return true;
    });
}

RoomWindow::~RoomWindow() { removeChild (view.get()); }

void RoomWindow::open() {
    show (visage::Dimension::logicalPixels (980), visage::Dimension::logicalPixels (680));
    view->applyPin();
}

void RoomWindow::resized() { view->setBounds (0, 0, width(), height()); }

void RoomWindow::draw (visage::Canvas& c) {
    if (! styled && window()) { styled = true; Look::styleTitleBar (window()->nativeHandle()); }
    c.setColor (vc (Theme::bg()));
    c.fill (0, 0, width(), height());
}

} // namespace mt
