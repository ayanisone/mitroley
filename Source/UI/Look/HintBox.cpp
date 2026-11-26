#include "HintBox.h"
#include "Icons.h"

namespace mt {

namespace {
std::vector<std::string> wrap (const std::string& text, float size, float maxWidth) {
    std::vector<std::string> out;
    std::string line;
    for (auto& word : split (text, ' ')) {
        auto trial = line.empty() ? word : line + " " + word;
        if (! line.empty() && textWidth (trial, size) > maxWidth) { out.push_back (line); line = word; }
        else line = trial;
    }
    if (! line.empty()) out.push_back (line);
    return out;
}
}

HintBox::HintBox() : clock ([this] (double dt) {
    bool m = alpha.step (dt);
    redraw();
    if (! m && alpha.target == 0) setVisible (false);
    return m;
}) {
    alpha.response = 0.12;
    setIgnoresMouseEvents (true, false);
    setOnTop (true);
    setVisible (false);
    token = Hints::shared().listen ([this] { update(); });
}

HintBox::~HintBox() { Hints::shared().unlisten (token); }

void HintBox::update() {
    const bool on = Look::settings() ? Look::settings()->flag ("hintBox", true) : true;
    const auto& text = Hints::shared().text();
    if (! on || text.empty()) {
        alpha.target = 0;
        if (Look::reduceMotion()) alpha.snap (0);
        clock.kick();
        return;
    }
    if (text != shownText) {
        shownText = text;
        // 420 at most, with the symbol and the padding inside.
        lines = wrap (text, 12, 420 - 22 - 18);
        float tw = 0;
        for (auto& l : lines) tw = std::max (tw, textWidth (l, 12));
        boxW = std::ceil (tw) + 11 + 11 + 18;
        boxH = std::ceil (lines.size() * 16.0f) + 16;
        // A new hint shows at once (SwiftUI's .id(text) swaps the box), then fades in.
        alpha.snap (Look::reduceMotion() ? 1 : 0.3);
    }
    alpha.target = 1;
    place (winW, winH);
    setVisible (true);
    clock.kick();
}

void HintBox::place (float w, float h) {
    winW = w; winH = h;
    if (boxW <= 0) return;
    setBounds (12 - pad, h - 12 - boxH - pad, boxW + 2 * pad, boxH + 2 * pad);
}

void HintBox::draw (visage::Canvas& c) {
    const float a = std::clamp ((float) alpha.value, 0.0f, 1.0f);
    if (a < 0.01f || lines.empty()) return;
    const float x = pad, y = pad, w = boxW, h = boxH;
    c.setColor (black (0.5f * a));
    c.roundedRectangleShadow (x, y + 3, w, h, 9, 16);
    c.setColor (grey (0.11f, a));
    c.roundedRectangle (x, y, w, h, 9);
    c.setColor (white (0.14f * a));
    c.roundedRectangleBorder (x, y, w, h, 9, 1);
    Icons::draw (c, Icon::question, x + 11, y + 8 + 2.5f, 11, 11, vc (Theme::accent().opacity (a)));
    for (size_t i = 0; i < lines.size(); ++i)
        drawText (c, lines[i], 12, false, white (a), x + 11 + 18, y + 8 + i * 16.0f, w - 40, 16);
}

} // namespace mt
