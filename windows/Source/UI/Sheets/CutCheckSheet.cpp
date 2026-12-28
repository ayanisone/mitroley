#include "CutCheckSheet.h"
#include "Engine/Exporter.h"
#include "DSP/AudioCache.h"
#include <thread>

namespace mt {

std::vector<CutFinding> CutCheckSheet::check (const Project& p, const Path& folder) {
    auto mix = Exporter::render (p, MonitorMode::stereo, Stem::full(), 0, resolverFor (folder));
    // The film's own sound is part of what is heard.
    if (p.videoVolume > 0.001 && p.video) {
        auto v = pathFrom (p.video->path);
        if (! v.is_absolute()) v = folder / v;
        if (auto buf = AudioCache::shared().buffer (v)) {
            const float g = (float) p.videoVolume;
            for (size_t i = 0; i < std::min (mix.l.size(), (size_t) buf->frames()); ++i) { mix.l[i] += buf->l[i] * g; mix.r[i] += buf->r[i] * g; }
        }
    }
    std::vector<double> cuts;
    for (auto& s : p.scenes) if (s.start > 0) cuts.push_back (s.start);
    bool limited = false;
    if (p.rack) for (auto& e : *p.rack) if (e.kind == EffectKind::limiter && e.on) limited = true;
    return CutCheck::run (mix.l, mix.r, kRate, cuts, p.duration, p.fps, limited);
}

/// The findings, or what is happening instead. 300 high, as on the Mac; scrolls with the wheel when long.
class CutCheckSheet::List : public visage::Frame {
public:
    explicit List (CutCheckSheet& o) : owner (o) {}
    static constexpr float rowGap = 4;
    float rowHeight (const CutFinding& f) const { return 10 + 18 + (float) wrapText (f.detail, 11.5f, width() - 130).size() * 15.5f + 10; }
    void draw (visage::Canvas& c) override {
        const float w = width(), h = height();
        if (owner.failure) {
            auto lines = wrapText (*owner.failure, 12, w - 40);
            for (size_t i = 0; i < lines.size(); ++i) drawText (c, lines[i], 12, false, vc (Theme::danger()), 0, h / 2 - 10 + 16 * (float) i, w, 16, visage::Font::kCenter);
            return;
        }
        if (! owner.findings) { drawText (c, "Listening to the mix", 12, false, vc (Theme::secondary()), 0, h / 2 + 14, w, 16, visage::Font::kCenter); return; }
        auto& list = *owner.findings;
        if (list.empty()) {
            c.setColor (vc (Colour::hex (0x4dd980)));
            c.circle (w / 2 - 15, h / 2 - 60, 30);
            c.setColor (vc (Theme::current().panel));
            c.segment (w / 2 - 7, h / 2 - 45, w / 2 - 2, h / 2 - 40, 3.5f, true);
            c.segment (w / 2 - 2, h / 2 - 40, w / 2 + 8, h / 2 - 52, 3.5f, true);
            drawText (c, "Nothing found", 15, true, white (1), 0, h / 2 - 20, w, 20, visage::Font::kCenter);
            const int n = (int) owner.store.project.scenes.size();
            auto lines = wrapText (std::to_string (n) + " cut" + (n == 1 ? "" : "s")
                                   + " checked: no jumps in the background, no dead air, no peaks over -1 dBFS, and the end is clean.", 12, 340);
            for (size_t i = 0; i < lines.size(); ++i) drawText (c, lines[i], 12, false, vc (Theme::secondary()), 0, h / 2 + 6 + 16 * (float) i, w, 16, visage::Font::kCenter);
            return;
        }
        float y = -offset;
        for (size_t i = 0; i < list.size(); ++i) {
            auto& f = list[i];
            const float rh = rowHeight (f);
            if (y + rh > 0 && y < h) {
                c.setColor (white ((int) i == hover ? 0.09f : 0.05f));
                c.roundedRectangle (0, y, w, rh, 8);
                const auto tint = f.kind == CutFinding::Kind::peak ? Theme::danger() : Theme::accent();
                c.setColor (vc (tint));
                // A small mark for the kind: a bar pair (jump), a hollow (silence), a triangle (peak), a slash (chopped).
                const float mx = 19, my = y + 19;
                switch (f.kind) {
                    case CutFinding::Kind::jump: c.segment (mx - 3, my - 6, mx - 3, my + 6, 2, true); c.segment (mx + 3, my - 6, mx + 3, my + 6, 2, true); break;
                    case CutFinding::Kind::silence: c.ring (mx - 6, my - 6, 12, 2); break;
                    case CutFinding::Kind::peak: c.triangle (mx, my - 7, mx + 7, my + 6, mx - 7, my + 6); break;
                    case CutFinding::Kind::chopped: c.segment (mx - 6, my + 6, mx + 6, my - 6, 2, true); break;
                }
                drawText (c, f.title, 12.5f, true, white (1), 38, y + 10, w - 130, 18);
                auto lines = wrapText (f.detail, 11.5f, w - 130);
                for (size_t k = 0; k < lines.size(); ++k) drawText (c, lines[k], 11.5f, false, vc (Theme::secondary()), 38, y + 28 + 15.5f * (float) k, w - 130, 15.5f);
                drawText (c, timecode (f.time, owner.store.project.fps), 11, false, vc (Theme::tertiary()), w - 92, y + 10, 82, 18, visage::Font::kRight);
            }
            y += rh + rowGap;
        }
    }
    int rowAt (float py) const {
        if (! owner.findings) return -1;
        float y = -offset;
        for (size_t i = 0; i < owner.findings->size(); ++i) {
            const float rh = rowHeight ((*owner.findings)[i]);
            if (py >= y && py < y + rh) return (int) i;
            y += rh + rowGap;
        }
        return -1;
    }
    void mouseMove (const visage::MouseEvent& e) override { int r = rowAt (e.position.y); if (r != hover) { hover = r; redraw(); } }
    void mouseExit (const visage::MouseEvent&) override { hover = -1; redraw(); }
    void mouseDown (const visage::MouseEvent& e) override {
        int r = rowAt (e.position.y);
        if (r >= 0) owner.store.seek ((*owner.findings)[(size_t) r].time);
    }
    bool mouseWheel (const visage::MouseEvent& e) override {
        if (! owner.findings) return false;
        float total = 0;
        for (auto& f : *owner.findings) total += rowHeight (f) + rowGap;
        offset = std::clamp (offset - e.precise_wheel_delta_y * 100, 0.0f, std::max (0.0f, total - height()));
        redraw();
        return true;
    }
    CutCheckSheet& owner;
    float offset = 0;
    int hover = -1;
};

CutCheckSheet::CutCheckSheet (Store& s) : Sheet (s, 520), list (std::make_unique<List> (*this)) {
    again.onClick = [this] { if (findings || failure) run(); };
    done.onClick = [this] { if (dismiss) dismiss(); };
    buttons.addChild (&again);
    buttons.addChild (&done);
    buttons.onResize() += [this] {
        const float w = buttons.width();
        done.setBounds (w - 74, 0, 74, PillButton::kHeight);
        again.setBounds (w - 74 - 8 - 110, 0, 110, PillButton::kHeight);
    };
    list->addChild (&spinner);
    title ("Check the mix");
    text ("Plays the whole mix through once, silently, and looks at every cut and both ends for the faults a viewer hears as mistakes. Nothing is changed.");
    control (*list, 300);
    text ([this] {
        if (! findings || findings->empty()) return std::string();
        const auto n = findings->size();
        return std::to_string (n) + " thing" + (n == 1 ? "" : "s") + " to look at. Click one to go there.";
    });
    control (buttons, PillButton::kHeight);
    list->onResize() += [this] { spinner.setBounds (list->width() / 2 - 11, list->height() / 2 - 22, 22, 22); };
}

CutCheckSheet::~CutCheckSheet() { *alive = false; }

void CutCheckSheet::run() {
    findings.reset();
    failure.reset();
    spinner.setRunning (true);
    again.setEnabled (false);
    const Project p = store.project;
    const Path folder = store.folder;
    store.busy = "Checking the mix at the cuts";
    store.changed();
    auto flag = alive;
    Store* st = &store;
    relayout();
    std::thread ([this, flag, st, p, folder] {
        std::vector<CutFinding> found;
        std::string problem;
        try { found = check (p, folder); } catch (const std::exception& e) { problem = std::string ("The mix could not be played through: ") + e.what(); }
        visage::runOnEventThread ([this, flag, st, found, problem] {
            st->busy.clear();
            if (! *flag) return;
            spinner.setRunning (false);
            again.setEnabled (true);
            if (problem.empty()) findings = found; else failure = problem;
            list->redraw();
            relayout();
        });
    }).detach();
}

} // namespace mt
