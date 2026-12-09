// The Room (RoomView.swift): a window with the room in 3D. Drag to orbit, Ctrl+wheel or wheel to zoom, double-click
// to reset. Spatial objects move with the playhead and trail where they have been and where they go; speakers light
// with the signal they get, worked out with the same panner and fold-downs the exports use; the strip underneath
// meters every channel of the session's format, shows the loudness and lists the objects. The Mac draws the room
// with SceneKit; here it is drawn on the canvas with its own small perspective camera, the same room and views.
#pragma once
#include "UI/Look/Controls.h"
#include "UI/Mixer/Controls.h"

namespace mt {

namespace Speakers {
    /// Same order the 7.1.4 export uses.
    extern const std::array<const char*, 12> names;
    extern const std::array<Vec3, 12> places;
    /// How much signal each speaker is getting right now, 0 to 1 on a 54 dB scale.
    std::array<double, 12> levels (Store&);
}

class RoomView;

/// The Room in a window of its own. Closing it hides it; the main window owns it.
class RoomWindow : public visage::ApplicationWindow {
public:
    explicit RoomWindow (Store&);
    ~RoomWindow() override;
    void open();
    void draw (visage::Canvas&) override;
    void resized() override;
    std::function<void()> onClosed;

private:
    Store& store;
    std::unique_ptr<RoomView> view;
    bool styled = false;
};

} // namespace mt
