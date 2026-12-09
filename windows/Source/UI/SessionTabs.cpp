#include "SessionTabs.h"
#include "Sessions.h"
#include "Platform.h"
#include "UI/Look/Icons.h"
#include "UI/Timeline/TimelineDraw.h"

namespace mt {

namespace {
constexpr float inset = 3, gap = 2, pad = 11, capsule = 26, plusW = 26, maxLabel = 150, textSize = 12;
}

SessionTabs::SessionTabs (Store& s) : GlassPanel (Kind::floating, Shape::capsule), store (s) {
    Hints::attach (*this, [this]() -> std::string {
        if (over >= 0 && over == (int) store.tabs.size()) return "Open another session in a new tab";
        if (over >= 0 && over < (int) store.tabs.size())
            return store.isCurrent (store.tabs[(size_t) over]) ? "The session open now. Right-click to close its tab."
                                                               : "Show this session. The one open now is saved first.";
        return {};
    });
}

std::string SessionTabs::label (const Path& tab) { return utf8 (tab.stem()); }

std::vector<SessionTabs::Place> SessionTabs::places() const {
    std::vector<Place> out;
    float x = inset;
    for (auto& t : store.tabs) {
        const float w = std::ceil (std::min (maxLabel, textWidth (label (t), textSize, true))) + 2 * pad;
        out.push_back ({ x, w });
        x += w + gap;
    }
    out.push_back ({ x, plusW });
    return out;
}

float SessionTabs::idealWidth() const {
    auto p = places();
    return p.back().x + p.back().w + inset;
}

int SessionTabs::tabAt (float x) const {
    auto p = places();
    for (size_t i = 0; i < p.size(); ++i) if (x >= p[i].x && x < p[i].x + p[i].w) return (int) i;
    return -1;
}

bool SessionTabs::onClose (int tab, float x) const {
    if (tab < 0 || tab >= (int) store.tabs.size() || store.tabs.size() < 2) return false;
    auto p = places()[(size_t) tab];
    return x >= p.x + p.w - 4 - 18 && x < p.x + p.w - 4;
}

void SessionTabs::draw (visage::Canvas& c) {
    GlassPanel::draw (c);
    auto p = places();
    const float y = (h - capsule) / 2;
    for (size_t i = 0; i < store.tabs.size(); ++i) {
        const bool current = store.isCurrent (store.tabs[i]);
        if (current || over == (int) i) {
            c.setColor (white (current ? 0.14f : 0.06f));
            c.roundedRectangle (p[i].x, y, p[i].w, capsule, capsule / 2);
        }
        auto name = label (store.tabs[i]);
        // Shortened at the tail when it is longer than the label's room.
        if (textWidth (name, textSize, true) > maxLabel) {
            const std::string dots = "\xe2\x80\xa6";
            while (name.size() > 1 && textWidth (name + dots, textSize, true) > maxLabel) {
                name.pop_back();
                while (! name.empty() && ((unsigned char) name.back() & 0xc0) == 0x80) name.pop_back();
            }
            name += dots;
        }
        drawText (c, name, textSize, current, current ? white (1) : vc (Theme::secondary()), p[i].x + pad, y, p[i].w - 2 * pad, capsule);
        if (over == (int) i && store.tabs.size() > 1) {
            const float cx = p[i].x + p[i].w - 4 - 18, cy = y + (capsule - 18) / 2;
            c.setColor (visage::Color (1.0f, 0.28f, 0.28f, 0.28f));
            c.circle (cx, cy, 18);
            Icons::draw (c, Icon::xmark, cx + 4, cy + 4, 10, 10, white (1), 1.4f);
        }
    }
    auto& plus = p.back();
    if (over == (int) store.tabs.size()) { c.setColor (white (0.06f)); c.circle (plus.x, y, capsule); }
    Icons::draw (c, Icon::plus, plus.x + 7, y + 7, 12, 12, vc (Theme::secondary()), 1.3f);
}

void SessionTabs::mouseMove (const visage::MouseEvent& e) {
    const int t = tabAt (e.position.x);
    if (t != over) { over = t; redraw(); }
}

void SessionTabs::mouseExit (const visage::MouseEvent&) { if (over != -1) { over = -1; redraw(); } }

void SessionTabs::mouseDown (const visage::MouseEvent& e) {
    const int t = tabAt (e.position.x);
    if (t < 0) return;
    const char* more = "\xe2\x80\xa6";
    if (t == (int) store.tabs.size()) {
        tl::Menu m;
        m.item (std::string ("New Session") + more, [this] { Sessions::newSessionAsking (store); });
        m.item (std::string ("Open Session") + more, [this] { Sessions::openAsking (store); });
        m.show (this, { places().back().x, h });
        return;
    }
    const Path tab = store.tabs[(size_t) t];
    if (e.isRightButton()) {
        tl::Menu m;
        m.item ("Close Tab", [this, tab] { Sessions::closeTab (store, tab); }, store.tabs.size() > 1);
        m.item ("Show in Explorer", [tab] { Platform::showInExplorer (tab); });
        m.show (this, e.position);
        return;
    }
    // Handled after the click: opening a session tells every view, this one included.
    if (onClose (t, e.position.x)) visage::runOnEventThread ([this, tab] { Sessions::closeTab (store, tab); over = -1; });
    else visage::runOnEventThread ([this, tab] { Sessions::showTab (store, tab); });
}

} // namespace mt
