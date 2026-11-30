#include "Icons.h"

namespace mt::Icons {

namespace {
struct Pen {
    visage::Canvas& c;
    float x0, y0, s, lw, margin;
    visage::Path strokes, fills;
    // A point on the 24 by 24 grid, inside the padded box the path is drawn in.
    visage::Point P (float x, float y) const { return { margin + x * s / 24, margin + y * s / 24 }; }
    float L (float v) const { return v * s / 24; }
    void line (std::initializer_list<visage::Point> pts) {
        bool first = true;
        for (auto p : pts) { if (first) strokes.moveTo (p); else strokes.lineTo (p); first = false; }
    }
    void poly (std::initializer_list<visage::Point> pts) {
        bool first = true;
        for (auto p : pts) { if (first) fills.moveTo (p); else fills.lineTo (p); first = false; }
        fills.close();
    }
    void roundRect (float x, float y, float w, float h, float r, bool filled) {
        auto a = P (x, y);
        (filled ? fills : strokes).addRoundedRectangle (a.x, a.y, L (w), L (h), L (r));
    }
    void circle (float x, float y, float r, bool filled) {
        auto a = P (x, y);
        (filled ? fills : strokes).addCircle (a.x, a.y, L (r));
    }
    void finish() {
        const float box = s + 2 * margin;
        if (fills.numPoints()) c.fill (fills, x0 - margin, y0 - margin, box, box);
        if (strokes.numPoints()) c.stroke (strokes, x0 - margin, y0 - margin, box, box, lw);
    }
};
}

void draw (visage::Canvas& c, Icon icon, float x, float y, float w, float h, visage::Color colour, float weight) {
    const float s = std::min (w, h);
    const float lw = std::max (1.0f, s * 0.085f) * weight;
    Pen p { c, x + (w - s) / 2, y + (h - s) / 2, s, lw, lw + 1 };
    c.setColor (colour);
    switch (icon) {
        case Icon::play: p.poly ({ p.P (7, 4.5f), p.P (20, 12), p.P (7, 19.5f) }); break;
        case Icon::pause: p.roundRect (6, 4.5f, 4, 15, 1.2f, true); p.roundRect (14, 4.5f, 4, 15, 1.2f, true); break;
        case Icon::backToStart:
            p.roundRect (4.5f, 5, 2.8f, 14, 1, true);
            p.poly ({ p.P (19.5f, 5), p.P (19.5f, 19), p.P (8.5f, 12) });
            break;
        case Icon::repeat:
            // Two halves of a loop, each with its arrow head.
            p.line ({ p.P (4, 13), p.P (4, 10), p.P (6.5f, 7.5f), p.P (19, 7.5f) });
            p.line ({ p.P (16, 4.5f), p.P (19, 7.5f), p.P (16, 10.5f) });
            p.line ({ p.P (20, 11), p.P (20, 14), p.P (17.5f, 16.5f), p.P (5, 16.5f) });
            p.line ({ p.P (8, 13.5f), p.P (5, 16.5f), p.P (8, 19.5f) });
            break;
        case Icon::film:
        case Icon::filmPlus:
            p.roundRect (4, 5, 16, 14, 2.5f, false);
            p.line ({ p.P (8, 5), p.P (8, 19) });
            p.line ({ p.P (16, 5), p.P (16, 19) });
            p.line ({ p.P (4, 12), p.P (8, 12) });
            p.line ({ p.P (16, 12), p.P (20, 12) });
            break;
        case Icon::speaker:
        case Icon::speakerSlash: {
            p.poly ({ p.P (3.5f, 9), p.P (7.5f, 9), p.P (12.5f, 4.5f), p.P (12.5f, 19.5f), p.P (7.5f, 15), p.P (3.5f, 15) });
            if (icon == Icon::speaker) {
                auto a = p.P (15, 9.2f), b = p.P (15, 14.8f);
                p.strokes.moveTo (a);
                p.strokes.arcTo (p.L (4.2f), p.L (4.2f), 0, false, true, b);
                auto c1 = p.P (17.4f, 6.4f), c2 = p.P (17.4f, 17.6f);
                p.strokes.moveTo (c1);
                p.strokes.arcTo (p.L (7.8f), p.L (7.8f), 0, false, true, c2);
            } else {
                p.line ({ p.P (15.5f, 9), p.P (21, 15) });
                p.line ({ p.P (21, 9), p.P (15.5f, 15) });
            }
            break;
        }
        case Icon::chevronUpDown:
            p.line ({ p.P (8, 9.5f), p.P (12, 5.5f), p.P (16, 9.5f) });
            p.line ({ p.P (8, 14.5f), p.P (12, 18.5f), p.P (16, 14.5f) });
            break;
        case Icon::chevronDown: p.line ({ p.P (6.5f, 9.5f), p.P (12, 15), p.P (17.5f, 9.5f) }); break;
        case Icon::popOut:
            p.roundRect (3.5f, 8, 13, 11, 2, false);
            p.line ({ p.P (8, 8), p.P (8, 5), p.P (20.5f, 5), p.P (20.5f, 15), p.P (16.5f, 15) });
            break;
        case Icon::xmark:
            p.line ({ p.P (6, 6), p.P (18, 18) });
            p.line ({ p.P (18, 6), p.P (6, 18) });
            break;
        case Icon::question: {
            p.circle (12, 12, 9.5f, true);
            p.finish();
            Pen q { c, p.x0, p.y0, s, s * 0.1f, p.margin };
            c.setColor (black (0.85f));
            q.strokes.moveTo (q.P (9, 9.5f));
            q.strokes.bezierTo (q.P (9, 6.5f), q.P (15, 6.5f), q.P (15, 9.5f));
            q.strokes.bezierTo (q.P (15, 11.5f), q.P (12, 11.5f), q.P (12, 14));
            q.circle (12, 17.3f, 1.1f, true);
            q.finish();
            return;
        }
        case Icon::pointer:
            p.poly ({ p.P (6, 3.5f), p.P (18.5f, 14.5f), p.P (12.5f, 14.8f), p.P (15.5f, 20.5f), p.P (13, 21.5f), p.P (10.2f, 15.6f), p.P (6, 19.5f) });
            break;
        case Icon::scissors:
            p.circle (6.5f, 17.5f, 3, false);
            p.circle (17.5f, 17.5f, 3, false);
            p.line ({ p.P (8.6f, 15.2f), p.P (17.5f, 3.5f) });
            p.line ({ p.P (15.4f, 15.2f), p.P (6.5f, 3.5f) });
            break;
        case Icon::marquee: {
            visage::Path r;
            auto a = p.P (4, 5.5f);
            r.addRoundedRectangle (a.x, a.y, p.L (16), p.L (13), p.L (2));
            const float box = s + 2 * p.margin;
            c.stroke (r, p.x0 - p.margin, p.y0 - p.margin, box, box, lw, visage::Path::Join::Round, visage::Path::EndCap::Butt,
                      { p.L (2.6f), p.L (2.2f) });
            return;
        }
        case Icon::fade: p.line ({ p.P (5, 19), p.P (19, 5) }); break;
        case Icon::pencil:
            p.line ({ p.P (5, 19), p.P (6, 15), p.P (16, 5), p.P (19, 8), p.P (9, 18), p.P (5, 19) });
            p.line ({ p.P (14, 7), p.P (17, 10) });
            break;
        case Icon::headphones: {
            p.strokes.moveTo (p.P (4.5f, 14));
            p.strokes.arcTo (p.L (7.5f), p.L (7.5f), 0, false, true, p.P (19.5f, 14));
            p.roundRect (3.5f, 13, 4, 7, 1.4f, true);
            p.roundRect (16.5f, 13, 4, 7, 1.4f, true);
            break;
        }
        case Icon::gain:
            p.line ({ p.P (12, 4), p.P (12, 20) });
            p.line ({ p.P (8.5f, 7.5f), p.P (12, 4), p.P (15.5f, 7.5f) });
            p.line ({ p.P (8.5f, 16.5f), p.P (12, 20), p.P (15.5f, 16.5f) });
            break;
        case Icon::plus:
            p.line ({ p.P (12, 5), p.P (12, 19) });
            p.line ({ p.P (5, 12), p.P (19, 12) });
            break;
        case Icon::sidebarLeft:
        case Icon::sidebarRight: {
            p.roundRect (3.5f, 5, 17, 14, 3, false);
            float lx = icon == Icon::sidebarLeft ? 9.0f : 15.0f;
            p.line ({ p.P (lx, 5), p.P (lx, 19) });
            break;
        }
        case Icon::sliders:
            for (auto [lx, k] : { std::pair { 6.0f, 14.0f }, { 12.0f, 8.0f }, { 18.0f, 12.5f } }) {
                p.line ({ p.P (lx, 4), p.P (lx, k - 2.2f) });
                p.line ({ p.P (lx, k + 2.2f), p.P (lx, 20) });
                p.circle (lx, k, 2.2f, false);
            }
            break;
        case Icon::sparkle: {
            auto ctr = p.P (12, 12);
            const float r = p.L (9), q = p.L (0.7f);
            p.fills.moveTo (ctr.x, ctr.y - r);
            p.fills.quadraticTo (ctr.x + q, ctr.y - q, ctr.x + r, ctr.y);
            p.fills.quadraticTo (ctr.x + q, ctr.y + q, ctr.x, ctr.y + r);
            p.fills.quadraticTo (ctr.x - q, ctr.y + q, ctr.x - r, ctr.y);
            p.fills.quadraticTo (ctr.x - q, ctr.y - q, ctr.x, ctr.y - r);
            p.fills.close();
            break;
        }
        case Icon::share:
            p.line ({ p.P (9, 9), p.P (6, 9), p.P (6, 20), p.P (18, 20), p.P (18, 9), p.P (15, 9) });
            p.line ({ p.P (12, 3.5f), p.P (12, 14) });
            p.line ({ p.P (8.5f, 7), p.P (12, 3.5f), p.P (15.5f, 7) });
            break;
        case Icon::gear: {
            auto ctr = p.P (12, 12);
            const int teeth = 8;
            const float ro = p.L (8.6f), ri = p.L (6.6f);
            for (int i = 0; i < teeth * 4; ++i) {
                float a = (float) i / (teeth * 4) * 2 * (float) pi;
                float r = (i % 4 == 0 || i % 4 == 1) ? ro : ri;
                visage::Point q { ctr.x + r * std::sin (a), ctr.y - r * std::cos (a) };
                if (i == 0) p.strokes.moveTo (q); else p.strokes.lineTo (q);
            }
            p.strokes.close();
            p.circle (12, 12, 3, false);
            break;
        }
        case Icon::cube:
            p.line ({ p.P (12, 3.5f), p.P (20, 7.5f), p.P (20, 16.5f), p.P (12, 20.5f), p.P (4, 16.5f), p.P (4, 7.5f), p.P (12, 3.5f) });
            p.line ({ p.P (4, 7.5f), p.P (12, 11.5f), p.P (20, 7.5f) });
            p.line ({ p.P (12, 11.5f), p.P (12, 20.5f) });
            break;
    }
    p.finish();
}

} // namespace mt::Icons
