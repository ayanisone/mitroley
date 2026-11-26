// The backdrop (Flag.swift): the theme's picture hung behind the whole window like a flag in a slow wind.
// It draws only while it moves: at the still level, minimised, hidden or covered by another window it renders nothing
// at all, and a theme without a picture is one flat colour. Changing theme crossfades the two flags while both move.
#pragma once
#include "Look.h"
#include "Pictures.h"

namespace mt {

class Backdrop : public visage::Frame, private visage::EventTimer {
public:
    explicit Backdrop (Store&);
    ~Backdrop() override;

    void draw (visage::Canvas&) override;
    void resized() override;
    void dpiChanged() override { resized(); }
    void visibilityChanged() override { wake(); }

    /// Reads the theme and its picture again (after a theme change or a new picture), crossfading to it.
    void refresh();
    /// Starts the wind again if it is allowed (the window came back into view, a setting changed).
    void wake();
    /// True while the theme has a picture: panels are then smoked glass over it.
    bool hasPicture() const;

private:
    class Flag;
    void timerCallback() override;
    bool allowed();
    void render (double now);
    void feel (double now);

    Store& store;
    std::unique_ptr<Flag> current, fading;
    std::string key;
    double mixStart = -10, t0 = 0, nextDue = 0, lastFeel = 0, lastLevelCheck = 0, lastAllowedCheck = 0, statsAt = 0;
    int frames = 0;
    bool canBeSeen = true;
    Look::Motion level = Look::Motion::smooth;
    bool wind = true, polling = false;
    // The pointer as the cloth feels it: where it is, a point that trails behind it, and how hard it is moving.
    float mouseX = -9, mouseY = -9, wakeX = -9, wakeY = -9, push = 0;
};

} // namespace mt
