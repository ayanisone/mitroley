// The mixer (Mixer.swift MixerView): the console of narrow strips by default, or the rounded cards it had before,
// chosen by the "mixerStyle" setting ("console" or "classic") and switched with the small control in its header,
// as in the Mac's dock. Mount it in the window's dock slot: window.setDock (std::make_unique<mt::MixerView> (store)).
#pragma once

#include "Store.h"
#include "UI/Mixer/MixerCommon.h"

namespace mt {

class CablesSwitch;

namespace mixer {
class ConsoleMixer;
class CardsMixer;
class BubbleLayer;
class PopoverLayer;
class StyleSwitch;
}

/// The master bus panel on its own, for whoever shows it in a popover of their own.
std::unique_ptr<visage::Frame> makeMasterPanel (Store&);

class MixerView : public visage::Frame, public mixer::Host {
public:
    /// `header`: its own header line with the track count and the Console / Cards switch. Leave it off when the dock
    /// draws its own and calls setStyle().
    explicit MixerView (Store&, bool header = true);
    ~MixerView() override;

    void setStyle (const std::string& style);   // "console" or "classic"
    /// False in the mixer's own window: the Cards style then lays its cards out tall, with a footer (Mixer.swift docked).
    void setDocked (bool);
    /// Opens the master bus panel (MasterPanel.swift) next to `anchor`, a rectangle in `from`'s coordinates. On the Mac
    /// it opens from the output meter in the transport bar.
    void openMasterPanel (const visage::Frame* from, visage::Bounds anchor);
    std::string style() const;

    void draw (visage::Canvas&) override;
    void resized() override;

    // mixer::Host
    void showBubble (const visage::Frame* from, const std::string& text, visage::Point at) override;
    void popover (const visage::Frame* from, visage::Bounds anchor, std::unique_ptr<visage::Frame> panel) override;
    void closePopover() override;
    void ask (const visage::Frame* from, visage::Bounds anchor, const std::string& title, const std::string& info,
              const std::string& value, std::function<void (std::string)> answer) override;

private:
    void sync();
    void applyStyle();
    Store& store;
    bool header;
    bool docked = true;
    int token = 0;
    std::string shown;
    std::unique_ptr<mixer::ConsoleMixer> console;
    std::unique_ptr<mixer::CardsMixer> cards;
    std::unique_ptr<mixer::StyleSwitch> switcher;
    std::unique_ptr<CablesSwitch> cablesSwitch;
    std::unique_ptr<mixer::BubbleLayer> bubble;
    std::unique_ptr<mixer::PopoverLayer> layer;
    visage::Palette palette;
};

} // namespace mt
