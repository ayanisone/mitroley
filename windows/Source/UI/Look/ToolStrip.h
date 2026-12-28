// The editing tools as a column of glass floating at the left of the picture (Tools.swift ToolStrip). One selector,
// a drop of clear water, glides between them: click a tool, or press and slide along the column; the drop follows
// the pointer, stretches a little with its speed and settles on the nearest tool. It drives store.tool.
#pragma once
#include "Glass.h"
#include "Icons.h"
#include "Controls.h"

namespace mt {

class ToolStrip : public GlassPanel {
public:
    explicit ToolStrip (Store&);
    ~ToolStrip() override;

    /// Picks the largest size that fits this height (34, 28, 23 or 19 per tool) and sits level with the middle of
    /// the area, inset from its left edge. Returns the bounds it took.
    visage::Bounds place (float x, float top, float bottom);
    void refresh();

    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;

    struct Item { Tool tool; Icon icon; std::string title, help; char key; };
    static const std::vector<Item>& items();

private:
    float step() const { return cell + gap; }
    float centre (int i) const { return (float) i * step() + cell / 2; }
    int indexAt (float y) const;
    float local (float y) const { return y - pad; }
    void choose (int i);

    Store& store;
    int token = 0, selected = 0, hovered = -1;
    float cell = 34, gap = 4, pad = 7;
    std::optional<float> drag;
    float speed = 0, lastY = 0, downY = 0;
    double lastAt = 0;
    bool pressed = false;
    Spring y = Spring::thrown(), press = Spring::quick(), stretch = Spring::quick();
    std::vector<Spring> lit;
    FrameClock clock;
};

} // namespace mt
