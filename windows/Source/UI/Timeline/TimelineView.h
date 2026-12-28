// The timeline (TimelineView.swift, TimelineHost.swift, TimelineScroll.swift): ruler, filmstrip and scenes pinned on
// top; track names pinned on the left as frosted glass; lanes with clips, waveforms, fades, crossfades and automation
// under them, scrolling both ways and past the end of the film. Mount it in MainWindow's timeline slot.
#pragma once

#include <visage/ui.h>
#include "Store.h"

namespace mt {

namespace tl { struct Shared; class Lanes; class Pinned; class Headers; class Corner; class GlassBar; class Clock; }

class TimelineView : public visage::Frame {
public:
    explicit TimelineView (Store&);
    ~TimelineView() override;

    void init() override;
    void draw (visage::Canvas&) override;
    void resized() override;
    bool mouseWheel (const visage::MouseEvent&) override;
    bool keyPress (const visage::KeyEvent&) override;

    /// The timeline's keyboard commands (tools, delete, split, crossfade, nudge, takes, edit modes, loop, zoom...).
    /// The window can pass keys here when the timeline does not have the keyboard. True if the key was used.
    bool handleKey (const visage::KeyEvent&);

    /// A sound dragged out of the library browser: dragSound when the drag starts (the lanes then show where it would
    /// land under the pointer), dropSound when it is let go (placed if over a track), endSoundDrag if it is called off.
    void dragSound (const std::string& file);
    void dropSound (const std::string& file);
    void endSoundDrag();
    /// Scrolls so the given time is at the left of the lanes.
    void scrollToTime (double t);
    /// Starts or stops tapping footfalls in with T on a track (the Mac's Store.tapTrack); the taps are read with taps().
    void tapOn (std::optional<std::string> trackId);
    const std::vector<double>& taps() const;

    Store& store;

private:
    void changed();
    void layoutParts();
    void updateScale();
    void clampScroll();
    void setScroll (float x, float y);
    void scrolled();
    void zoomAt (double zoom, float x);
    /// Where a point `y` down the rows at one track-height factor ends up at another.
    float rowOffset (float y, double from, double to) const;
    void followPlayhead();

    std::unique_ptr<tl::Shared> sh;
    std::unique_ptr<tl::Lanes> lanes;
    std::unique_ptr<tl::Pinned> pinned;
    std::unique_ptr<tl::Headers> headers;
    std::unique_ptr<tl::Corner> corner;
    std::unique_ptr<tl::GlassBar> hbar, vbar;
    std::unique_ptr<tl::Clock> scrollClock, zoomClock, playClock, fitClock;
    int listenToken = 0, peakToken = 0;

    float fitWidth = 0, pendingFit = 0;
    double fitAt = 0;
    // Wheel scrolling glides to where the wheel has sent it; a touchpad moves it directly.
    float targetX = 0, targetY = 0;
    // Ctrl + wheel (and a touchpad pinch, which Windows sends as one) zooms about the pointer.
    double zoomTarget = 1, vzoomTarget = 1;
    /// How far in the timeline can be zoomed, as a multiple of fitting it in the window (Store.zoomCap).
    double zoomCap = 40;
    float zoomX = 0;
    double zoomTime = 0;
    bool playing = false;
    double lastHead = -1;
    size_t lastRows = 0;
};

} // namespace mt
