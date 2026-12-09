// The master bus (MasterPanel.swift): the effects on the whole mix, a compressor, a limiter, surround reverb, fold-down
// trims and a loudness meter, each switched on or off, set, or taken out; and the loudness of the full mix measured.
#include "Controls.h"
#include "MixerActions.h"
#include "Panels.h"

namespace mt::mixer {

namespace {

const Colour good() { return cardGreen(); }

/// The round "x" that takes an effect out of the rack.
class CloseButton : public Control {
public:
    void draw (visage::Canvas& c) override {
        float s = std::min (width(), height()), cx = width() / 2, cy = height() / 2;
        c.setColor (vc (white (pressed ? 0.12 : hover ? 0.1 : 0.07)));
        dot (c, cx, cy, s / 2);
        c.setColor (vc (Theme::secondary()));
        c.segment (cx - 3, cy - 3, cx + 3, cy + 3, 1.5f, true);
        c.segment (cx - 3, cy + 3, cx + 3, cy - 3, 1.5f, true);
    }
};

/// One effect in the rack, as a card.
class EffectCard : public visage::Frame {
public:
    EffectCard (Store& s, EffectKind k) : store (s), kind (k) {
        Store* st = &store;
        on.on = [this] { auto e = effect(); return e && e->on; };
        on.click = [st, k] (auto&) { st->mutate ([k] (Project& p) { withEffect (p, k, [] (Effect& e) { e.on = ! e.on; }); }, false); };
        addChild (&on);
        close.click = [st, k] (auto&) { st->mutate ([k] (Project& p) { removeEffect (p, k); }, false); };
        addChild (&close);
        for (auto& spec : params (kind)) {
            auto slide = std::make_unique<Slide>();
            std::string key = spec.key;
            double fallback = spec.fallback;
            slide->range = spec.range;
            slide->log = spec.log;
            slide->g.value = [this, key] { auto e = effect(); return e ? e->value (key) : 0.0; };
            slide->g.change = [st, k, key] (double v) { st->live ([k, key, v] (Project& p) { withEffect (p, k, [&] (Effect& e) { e.values[key] = v; }); }); };
            slide->g.end = [st] { st->commit(); };
            slide->g.reset = [st, k, key, fallback] { st->mutate ([k, key, fallback] (Project& p) { withEffect (p, k, [&] (Effect& e) { e.values[key] = fallback; }); }, false); };
            addChild (slide.get());
            slides.push_back (std::move (slide));
        }
        if (kind == EffectKind::loudness) {
            reset.label = "Reset";
            reset.click = [] (auto&) { if (Hooks::resetLoudness) Hooks::resetLoudness(); };
            addChild (&reset);
            measure.label = "Measure full mix";
            measure.enabled = [this] { return ! measuring; };
            measure.click = [this, st] (auto&) {
                if (measuring || ! Hooks::measureMix) return;
                measuring = true;
                problem.clear();
                auto alive = aliveToken();
                Hooks::measureMix (*st, [this, alive, st] (std::vector<Hooks::MixMeasure> r, std::string why) {
                    if (alive.expired()) return;
                    measuring = false;
                    rows = std::move (r);
                    problem = std::move (why);
                    st->changed();
                });
                st->changed();
            };
            if (Hooks::measureMix) addChild (&measure);
        }
    }

    std::optional<Effect> effect() const {
        for (auto& e : store.project.effects()) if (e.kind == kind) return e;
        return {};
    }

    /// Lays the card out for `w` and returns its height.
    float layout (float w) {
        float pad = 12, inner = w - 2 * pad, y = pad;
        on.setBounds (w - pad - 20 - 8 - 30, y, 30, 18);
        close.setBounds (w - pad - 20, y - 1, 20, 20);
        y += 18 + 9;
        detailY = y;
        y += paragraphHeight (detail (kind), face (11), inner, 14) + 9;
        fieldY.clear();
        for (auto& s : slides) {
            fieldY.push_back (y);
            s->setBounds (pad, y + 17, inner, 18);
            y += 35 + 9;
        }
        reductionY = -1;
        if (kind == EffectKind::compressor || kind == EffectKind::limiter) { reductionY = y; y += 16 + 9; }
        if (kind == EffectKind::loudness) {
            readoutY = y;
            y += 66 + 9;
            reset.setBounds (pad, y, reset.preferred(), 28);
            measure.setBounds (pad + reset.preferred() + 8, y, measure.preferred(), 28);
            y += 28 + 9;
            noteY = y;
            if (measuring) y += 15 + 9;
            if (! problem.empty()) y += paragraphHeight (problem, face (11.5f), inner, 15) + 9;
            if (! rows.empty()) y += 20 + (float) rows.size() * 20 + 9;
        }
        float h = y - 9 + pad;
        return h;
    }

    void draw (visage::Canvas& c) override {
        auto e = effect();
        if (! e) return;
        float pad = 12, w = width(), inner = w - 2 * pad;
        float o = e->on ? 1.0f : 0.4f;
        c.setColor (vc (Theme::raised()));
        c.roundedRectangle (0, 0, w, height(), 12);
        c.setColor (vc (Theme::primary()));
        drawText (c, title (kind), face (13, true), visage::Font::kLeft, pad, pad, inner - 70, 18);
        c.setColor (vc (Theme::tertiary()));
        paragraph (c, detail (kind), face (11), pad, detailY, inner, 14);
        auto& specs = params (kind);
        auto f = face (11);
        for (size_t i = 0; i < specs.size() && i < fieldY.size(); ++i) {
            auto& spec = specs[i];
            c.setColor (vc (Theme::secondary().opacity (o)));
            drawText (c, spec.title, f, visage::Font::kLeft, pad, fieldY[i], inner, 14);
            c.setColor (vc (white (0.85 * o)));
            drawText (c, fmt (spec.format.c_str(), e->value (spec.key) * spec.scale), f, visage::Font::kRight, pad, fieldY[i], inner, 14);
        }
        for (auto& s : slides) { s->setAlphaTransparency (o); s->setIgnoresMouseEvents (! e->on, false); }
        Loudness m = Hooks::loudness ? Hooks::loudness() : Loudness {};
        if (reductionY >= 0) {
            // Gain reduction: fills from the right as the bus turns the mix down.
            double db = std::max (0.0, 0.0 - (kind == EffectKind::compressor ? m.compressor : m.limiter));
            c.setColor (vc (Theme::secondary().opacity (o)));
            drawText (c, "Reduction", face (11.5f), visage::Font::kLeft, pad, reductionY, 70, 16);
            float bx = pad + 70, bw = inner - 70 - 60;
            c.setColor (vc (white (0.08 * o)));
            c.roundedRectangle (bx, reductionY + 6, bw, 4, 2);
            float fw = bw * (float) clamp (db / 12, 0.0, 1.0);
            if (fw > 0) { c.setColor (vc (Theme::accent().opacity (o))); c.roundedRectangle (bx + bw - fw, reductionY + 6, fw, 4, 2); }
            c.setColor (vc ((db > 0.05 ? white (1) : Theme::tertiary()).opacity (o)));
            drawText (c, fmt ("%.1f dB", db), face (11.5f), visage::Font::kRight, pad, reductionY, inner, 16);
        }
        if (kind == EffectKind::loudness) {
            double target = e->value ("target");
            auto lim = store.project.active (EffectKind::limiter);
            double ceiling = lim ? lim->value ("ceiling") : -1;
            c.setColor (vc (black (0.25 * o)));
            c.roundedRectangle (pad, readoutY, inner, 66, 8);
            auto tint = [&] (std::optional<double> v) {
                if (! v) return Theme::tertiary();
                if (*v > target + 1) return Theme::danger();
                return *v >= target - 2 ? good() : white (1);
            };
            c.setColor (vc (tint (m.integrated).opacity (o)));
            drawText (c, m.integrated ? fmt ("%.1f", *m.integrated) : std::string ("\xe2\x80\x93.\xe2\x80\x93"), face (30), visage::Font::kLeft, pad + 12, readoutY + 8, 110, 36);
            c.setColor (vc (Theme::tertiary()));
            drawText (c, "LUFS INTEGRATED", face (8, true), visage::Font::kLeft, pad + 12, readoutY + 44, 90, 12);
            std::array<std::tuple<const char*, std::optional<double>, bool>, 3> small { std::tuple<const char*, std::optional<double>, bool> { "MOMENTARY", m.momentary, false },
                                                                                       { "SHORT", m.shortTerm, false }, { "TRUE PEAK", m.truePeak, true } };
            float x = pad + inner - 12;
            for (int i = 2; i >= 0; --i) {
                auto& [name, v, peak] = small[(size_t) i];
                float cw = 42;
                Colour col = ! v ? Theme::tertiary() : (peak && *v > ceiling + 0.05 ? Theme::danger() : white (1));
                c.setColor (vc (col.opacity (o)));
                drawText (c, v ? fmt ("%.1f", *v) : std::string ("\xe2\x80\x93"), face (13), visage::Font::kRight, x - cw, readoutY + 26, cw, 18);
                c.setColor (vc (Theme::tertiary()));
                drawText (c, name, face (7.5f, true), visage::Font::kRight, x - cw - 10, readoutY + 44, cw + 10, 12);
                x -= cw + 10;
            }
            float y = noteY;
            if (measuring) {
                c.setColor (vc (Theme::tertiary()));
                drawText (c, "Rendering the whole session. This takes about as long as an export.", face (11), visage::Font::kLeft, pad, y, inner, 15);
                y += 15 + 9;
            }
            if (! problem.empty()) { c.setColor (vc (Theme::danger())); y += paragraph (c, problem, face (11.5f), pad, y, inner, 15) + 9; }
            if (! rows.empty()) {
                float h = 20 + (float) rows.size() * 20;
                c.setColor (vc (black (0.25)));
                c.roundedRectangle (pad, y, inner, h, 8);
                float ry = y + 10;
                auto rf = face (11.5f);
                for (auto& r : rows) {
                    c.setColor (vc (white (1)));
                    drawText (c, r.name, face (12), visage::Font::kLeft, pad + 10, ry, inner - 180, 16);
                    c.setColor (vc (! r.lufs ? Theme::tertiary() : (*r.lufs > target + 1 ? Theme::danger() : *r.lufs >= target - 2 ? good() : Theme::accent())));
                    drawText (c, r.lufs ? fmt ("%.1f LUFS", *r.lufs) : std::string ("silent"), rf, visage::Font::kRight, pad, ry, inner - 10 - 78, 16);
                    c.setColor (vc (r.truePeak > ceiling + 0.05 ? Theme::danger() : Theme::secondary()));
                    drawText (c, fmt ("%.1f dBTP", r.truePeak), rf, visage::Font::kRight, pad, ry, inner - 10, 16);
                    ry += 20;
                }
            }
            if (store.engine().isPlaying() && Hooks::loudness) redraw();
        }
    }

    Store& store;
    EffectKind kind;
    Switch on;
    CloseButton close;
    Pill reset, measure;
    std::vector<std::unique_ptr<Slide>> slides;
    std::vector<float> fieldY;
    float detailY = 0, reductionY = -1, readoutY = 0, noteY = 0;
    bool measuring = false;
    std::vector<Hooks::MixMeasure> rows;
    std::string problem;
};

class MasterPanel : public Panel {
public:
    explicit MasterPanel (Store& s) : store (s) {
        preferredWidth = 330;
        add.label = "Add";
        add.symbol = Icon::plus;
        add.enabled = [this] { return ! missing().empty(); };
        add.click = [this] (auto&) {
            auto kinds = missing();
            if (kinds.empty()) return;
            Menu m;
            Store* st = &store;
            for (auto k : kinds) m.item (title (k), [st, k] { st->mutate ([k] (Project& p) { withEffect (p, k, [] (Effect& e) { e.on = true; }); }, false); });
            m.show (&add, { 0, add.height() + 2 });
        };
        addChild (&add);
        addChild (&body);
        body.setIgnoresMouseEvents (false, true);
        token = store.listen ([this] { rebuild(); });
        rebuild();
    }
    ~MasterPanel() override { store.unlisten (token); }

    std::vector<EffectKind> missing() const {
        std::vector<EffectKind> out;
        auto have = store.project.effects();
        for (auto k : allEffectKinds())
            if (std::none_of (have.begin(), have.end(), [k] (const Effect& e) { return e.kind == k; })) out.push_back (k);
        return out;
    }

    void rebuild() {
        std::string sig;
        for (auto& e : store.project.effects()) sig += toString (e.kind) + ";";
        if (sig != built) {
            built = sig;
            for (auto& c : cards) body.removeChild (c.get());
            cards.clear();
            for (auto& e : store.project.effects()) {
                cards.push_back (std::make_unique<EffectCard> (store, e.kind));
                body.addChild (cards.back().get());
            }
            float h = cards.empty() ? 190.0f : 640.0f;
            if (h != preferredHeight) { preferredHeight = h; if (refit) refit(); }
        }
        resized();
        redrawAll();
    }

    void resized() override {
        float pad = 18, w = width() - 2 * pad;
        add.setBounds (width() - pad - add.preferred(), pad - 2, add.preferred(), 28);
        float top = pad + 24 + 12;
        float y = 0;
        for (auto& c : cards) {
            float h = c->layout (w);
            c->setBounds (0, y, w, h);
            y += h + 12;
        }
        contentH = std::max (0.0f, y - 12);
        float view = height() - top - pad;
        scroll = clamp (scroll, 0.0f, std::max (0.0f, contentH - view));
        body.setBounds (pad, top - scroll, w, std::max (contentH, view));
    }

    void draw (visage::Canvas& c) override {
        Panel::draw (c);
        float pad = 18;
        c.setColor (vc (Theme::primary()));
        drawText (c, "Master effects", face (17, true), visage::Font::kLeft, pad, pad - 2, 200, 28);
        if (cards.empty()) {
            float top = pad + 24 + 12, w = width() - 2 * pad;
            std::string s = "Nothing here, so the mix goes out untouched. Add an effect when you need one: a compressor, a limiter, surround reverb, fold-down trims or a loudness meter.";
            float h = paragraphHeight (s, face (12), w - 24, 16) + 24;
            c.setColor (vc (Theme::raised()));
            c.roundedRectangle (pad, top, w, h, 10);
            c.setColor (vc (Theme::secondary()));
            paragraph (c, s, face (12), pad + 12, top + 12, w - 24, 16);
        }
    }

    bool mouseWheel (const visage::MouseEvent& e) override {
        scroll -= e.precise_wheel_delta_y * 40;
        resized();
        return true;
    }

private:
    Store& store;
    Pill add;
    visage::Frame body;
    std::vector<std::unique_ptr<EffectCard>> cards;
    std::string built;
    int token = 0;
    float scroll = 0, contentH = 0;
};

} // namespace

std::unique_ptr<visage::Frame> makeMasterPanel (Store& s) { return std::make_unique<MasterPanel> (s); }

} // namespace mt::mixer
