#pragma once
#include <visage/app.h>
#include "Store.h"
#include "UI/Theme.h"

namespace mt {

/// Turns a theme colour into Visage's.
inline visage::Color vc (Colour c) { return visage::Color (c.argb()); }

/// The window's text face: Segoe UI Variable (Windows 11's system face, the nearest to SF Pro), else Segoe UI.
visage::Font uiFont (float size, bool semibold = false);

/// The whole window (MainView.swift): backdrop behind everything; the library browser down the left; the picture
/// top centre with its tool strip and floating transport; the timeline under it; the dock (mixer or library) under
/// that; the inspector or Claude panel down the right. Each region is a slot the parts are mounted in.
class MainWindow : public visage::ApplicationWindow {
public:
    MainWindow (Store&);
    ~MainWindow() override;
    void draw (visage::Canvas&) override;
    void resized() override;
    bool keyPress (const visage::KeyEvent&) override;

    void setTimeline (std::unique_ptr<visage::Frame>);
    void setDock (std::unique_ptr<visage::Frame>);
    void setBrowser (std::unique_ptr<visage::Frame>);
    void setSide (std::unique_ptr<visage::Frame>);
    void setPicture (std::unique_ptr<visage::Frame>);

    Store& store;

private:
    void mount (std::unique_ptr<visage::Frame>& slot, std::unique_ptr<visage::Frame> part);
    std::unique_ptr<visage::Frame> browser, picture, timeline, dock, side;
    int listenToken = 0;
};

} // namespace mt
