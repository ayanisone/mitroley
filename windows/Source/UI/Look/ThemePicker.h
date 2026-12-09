// Choosing the look (Themes.swift ThemePicker): swatches of the seven themes with the picture that moves behind the
// film in each, buttons to change, take down or put back this theme's picture, and how much the backdrop moves.
// For the Settings sheet; it sizes itself to the width it is given (idealHeight).
#pragma once
#include "Controls.h"
#include "Pictures.h"

namespace mt {

class ThemePicker : public visage::Frame {
public:
    explicit ThemePicker (Store&);
    ~ThemePicker() override;
    /// The height it needs at this width.
    float idealHeight (float width) const;

    void draw (visage::Canvas&) override;
    void resized() override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;

private:
    struct Card { std::string id; visage::Bounds box; };
    void refresh();
    void choosePicture();
    int cardAt (visage::Point) const;
    Pictures::Bytes thumb (const std::string& theme, int w, int h);

    Store& store;
    int token = 0, hovered = -1, stamp = -1;
    PillButton change, remove { "Remove Picture" }, restore { "Put Back the Original" };
    SegmentedPill motion { { "Automatic", "Smooth", "Light", "Still" }, 78, 24, 11.5f };
    std::vector<Card> cards;
    std::map<std::string, Pictures::Bytes> thumbs;
    float gridTop = 0, motionTop = 0, buttonsBottom = 0;
    int thumbW = 0, thumbH = 0;
};

} // namespace mt
