// The resource monitor (Vitals.swift, 3989371): a small card pinned to a corner of the picture, like a frame counter in
// a game, saying what momolay itself is using. Read once a second while it shows and not at all otherwise. Drag it and
// it settles in the nearest corner; the cross (or a right click) hides it, Settings > Resource monitor brings it back.
// Settings: "vitalsOn" and "vitalsCorner" (0 top left, 1 top right, 2 bottom left, 3 bottom right).
//
// On Windows: momolay's processor time from GetProcessTimes (per cent of one core, as the Mac counts it), the whole
// machine's from GetSystemTimes, memory from GetProcessMemoryInfo (private bytes, the Mac's footprint), the audio
// callback's load from the engine, the backdrop's frame rate, and the session's size on disk. The Mac's graphics memory
// and thermal state have no plain Windows counterpart and are left out.
#pragma once
#include "Look.h"
#include <atomic>

namespace mt {

class VitalsBox : public visage::Frame, private visage::EventTimer {
public:
    explicit VitalsBox (Store&);
    ~VitalsBox() override;
    /// Bumped by the backdrop every time it draws.
    static std::atomic<int> frames;
    static constexpr float boxW = 150;
    float idealHeight() const;
    /// Places the card in its corner of `area` (the picture pane's space), clear of the tools, buttons and transport.
    void place (visage::Bounds area, float transportClear);
    /// Shows or hides it with the setting, and starts or stops the reading.
    void sync();

    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
    void mouseEnter (const visage::MouseEvent&) override { over = true; redraw(); }
    void mouseExit (const visage::MouseEvent&) override { over = false; redraw(); }

private:
    void timerCallback() override;
    void read();
    int rows() const;
    visage::Bounds closeBox() const { return { width() - 18, 2, 16, 16 }; }
    Store& store;
    visage::Bounds area;
    float clear = 0;
    bool over = false, dragging = false, running = false;
    visage::Point grab, startTopLeft;
    // Readings.
    double cpu = 0, system = -1, load = -1, fps = 0;
    uint64_t memory = 0;
    std::shared_ptr<std::atomic<int64_t>> disk = std::make_shared<std::atomic<int64_t>> (-1);
    std::shared_ptr<std::atomic<bool>> walking = std::make_shared<std::atomic<bool>> (false);
    uint64_t lastProc = 0, lastWall = 0, lastIdle = 0, lastKernel = 0, lastUser = 0;
    int lastFrames = 0, ticks = 0;
};

} // namespace mt
