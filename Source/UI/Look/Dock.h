// The dock under the timeline (MainView.swift DockPanel): the mixer or the library, with a header to switch between
// them, the mixer's look (Console or Cards), a button to move it into a window of its own, and one to close it.
#pragma once
#include "Controls.h"
#include "Glass.h"

namespace mt {

class DockPanel : public GlassPanel {
public:
    explicit DockPanel (Store&);
    ~DockPanel() override;
    static constexpr float headerHeight = 34;

    /// The mixer (MainWindow.setDock) and the library (MainWindow.setDockLibrary).
    void setMixer (std::unique_ptr<visage::Frame>);
    void setLibrary (std::unique_ptr<visage::Frame>);
    /// Takes the content showing out of the dock (to put it in a window of its own); give it back with putBack().
    std::unique_ptr<visage::Frame> takeContent (std::string& which);
    void putBack (const std::string& which, std::unique_ptr<visage::Frame>);
    /// Asked to move into a window of its own.
    std::function<void (const std::string& which)> onPopOut;

    void refresh();
    void resized() override;
    void draw (visage::Canvas&) override;

private:
    Store& store;
    int token = 0;
    SegmentedPill which { { "Mixer", "Library" }, 70, 24, 11.5f };
    PillButton style;
    IconButton popOut { Icon::popOut, 11 }, close { Icon::xmark, 10 };
    visage::Frame body;   // a cached layer: the backdrop moving behind never redraws the mixer
    std::unique_ptr<visage::Frame> mixer, library;
};

} // namespace mt
