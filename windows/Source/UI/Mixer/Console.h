// The mixer as a console (Console.swift): narrow strips side by side, divided by hairlines, each with a name plate, a pan
// knob, small lit keys, a long-throw fader with a scale beside it, a segmented meter, a duck key and an output menu.
// The strips share out the width so the console fills it; drag the line between two strips to choose a width (every
// strip follows), double-click it to fill again. Below 62 pt a strip it scrolls. The cables hang underneath.
#pragma once

#include "Cables.h"
#include "Controls.h"

namespace mt::mixer {

class ConsoleStrip;
class HScroll;

class ConsoleMixer : public visage::Frame {
public:
    explicit ConsoleMixer (Store&);
    ~ConsoleMixer() override;
    /// The session changed: rebuild the strips if tracks or buses came or went, then lay out and redraw.
    void sync();
    void resized() override;
    bool mouseWheel (const visage::MouseEvent&) override;

    /// The one width every strip and the cables read.
    float strip() const;
    float master() const { return strip() + 20; }
    static constexpr float divider = 10, fitStrip = 62, minStrip = 56, maxStrip = 150;
    /// A width chosen by dragging, or none: the strips share out the width.
    void choose (std::optional<float>);
    std::optional<float> chosen() const { return chosenWidth; }

private:
    void layout();
    bool cablesShown = true;
    void setScroll (float);
    std::string signature() const;
    Store& store;
    visage::Frame content;
    std::vector<std::unique_ptr<ConsoleStrip>> strips;
    std::vector<std::unique_ptr<visage::Frame>> handles;
    std::unique_ptr<Cables> cables;
    std::unique_ptr<HScroll> bar;
    std::string built;
    std::optional<float> chosenWidth;
    float fitted = 64, scroll = 0, total = 0;
};

/// The thin floating scroll bar along the bottom (no fat system bars).
class HScroll : public visage::Frame {
public:
    std::function<void (float)> moved;
    void set (float content, float view, float position) { total = content; shown = view; at = position; setVisible (content > view + 0.5f); redraw(); }
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseEnter (const visage::MouseEvent&) override { hover = true; redraw(); }
    void mouseExit (const visage::MouseEvent&) override { hover = false; redraw(); }
private:
    float total = 0, shown = 0, at = 0, grabAt = 0, grabFrom = 0;
    bool hover = false;
};

} // namespace mt::mixer
