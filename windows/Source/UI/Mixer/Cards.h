// The mixer as rounded cards, as it was before the console (Mixer.swift MixerView.cards, ChannelStrip, BusStrip,
// MasterStrip): every track a card with its fader and meter on the left and a column of controls beside them, then the
// buses, then the master, with the cables under them. Still shipped: Settings › Mixer, or the switch in the dock.
#pragma once

#include "Cables.h"
#include "Console.h"
#include "Controls.h"

namespace mt::mixer {

class CardStrip;

class CardsMixer : public visage::Frame {
public:
    explicit CardsMixer (Store&);
    ~CardsMixer() override;
    void sync();
    void resized() override;
    void draw (visage::Canvas&) override;
    bool mouseWheel (const visage::MouseEvent&) override;
    /// Tall cards (Mixer.swift with docked false, in the mixer's own window): name over two lines, pan and the keys
    /// above the fader, the rows under it, and a footer with the count. Otherwise the compact docked cards.
    void setTall (bool);
    bool isTall() const { return tall; }
    float cardWidth() const { return tall ? stripWidth : card; }
    float masterWidth() const { return tall ? stripWidth + 12 : masterCard; }

    /// The card widths as laid out docked: fader and meter on the left, a column of controls as wide as a tall
    /// card's rows on the right (Mixer.swift stripOuter).
    static constexpr float stripWidth = 84, rowHeight = 22, card = 134, masterCard = 158, gap = 8;

private:
    void layout();
    bool cablesShown = true;
    void setScroll (float);
    std::string signature() const;
    Store& store;
    visage::Frame content;
    std::vector<std::unique_ptr<CardStrip>> strips;
    std::unique_ptr<Cables> cables;
    std::unique_ptr<HScroll> bar;
    std::string built;
    std::vector<float> dividers;
    float scroll = 0, total = 0;
    bool tall = false;
    static constexpr float footer = 34;
};

} // namespace mt::mixer
