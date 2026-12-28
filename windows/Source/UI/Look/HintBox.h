// The hint box (Themes.swift HintBox): what the pointer is resting on, in words, in one small box at the bottom left
// of the window, only while there is something to say. Switched off with the "hintBox" setting.
#pragma once
#include "Look.h"

namespace mt {

class HintBox : public visage::Frame {
public:
    HintBox();
    ~HintBox() override;
    /// Sits at the bottom left of a window this size.
    void place (float windowWidth, float windowHeight);
    void draw (visage::Canvas&) override;

private:
    void update();
    std::vector<std::string> lines;
    std::string shownText;
    float boxW = 0, boxH = 0, winW = 0, winH = 0;
    int token = 0;
    Spring alpha = Spring::quick();
    FrameClock clock;
    static constexpr float pad = 14;   // room around the box for its shadow
};

} // namespace mt
