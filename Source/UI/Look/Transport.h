// The transport (MainView.swift TransportBar): a floating glass capsule under the picture. Back to start, play,
// the timecode, loop, the film's own sound with its volume, Mine and Film, the output meter, the mix format and the
// monitor switch, all on one centre line 16 apart. As the pane narrows it sheds the film volume slider, then the
// meter, then Mine and Film.
#pragma once
#include "Controls.h"
#include "Glass.h"

namespace mt {

class TransportBar : public GlassPanel {
public:
    explicit TransportBar (Store&);
    ~TransportBar() override;
    static constexpr float barHeight = 52;

    /// Centres the bar at the bottom of the pane, `gap` above its foot, dropping what does not fit.
    visage::Bounds place (float paneX, float paneWidth, float bottom, float gap);
    void refresh();
    /// How much has been left out: 1 drops the film volume slider, 2 the meter as well, 3 Mine and Film too.
    int tightness() const { return tight; }

    /// Loop and Mine/Film are kept here until the engine has them (see the report): the timeline and engine read them.
    bool looping() const { return loop; }
    bool filmOnly() const { return film; }
    void setFilmOnly (bool);
    std::function<void (bool)> onLoop, onFilmOnly;
    /// Right-click on the loop button.
    std::function<void()> onLoopSelection;
    /// The meter was clicked: show the master effects.
    std::function<void()> onShowMaster;

    void draw (visage::Canvas&) override;
    void resized() override;

private:
    class Timecode;
    class Meter;
    class FilmButton;
    class FormatButton;
    float widthFor (int level) const;
    bool step (double dt);

    Store& store;
    int token = 0, tight = 0;
    bool loop = false, film = false, playing = false;
    IconButton back { Icon::backToStart, 13 }, play { Icon::play, 14 }, loopButton { Icon::repeat, 13 };
    std::unique_ptr<Timecode> time;
    std::unique_ptr<FilmButton> filmButton;
    Slide filmVolume { 0, 1 };
    SegmentedPill mineFilm { { "Mine", "Film" }, 44, 26, 11.5f };
    std::unique_ptr<Meter> meter;
    std::unique_ptr<FormatButton> format;
    SegmentedPill monitor { { "Stereo", "Spatial" }, 62, 26, 12 };
    std::vector<float> dividers;
    FrameClock clock;
};

} // namespace mt
