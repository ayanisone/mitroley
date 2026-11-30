#pragma once
#include "UI/Look/Look.h"
#include "UI/Look/Backdrop.h"
#include "UI/Look/Glass.h"
#include "UI/Look/Controls.h"
#include "UI/Look/HintBox.h"
#include "UI/Look/PicturePane.h"
#include "UI/Look/Dock.h"

namespace mt {

class PopOutWindow;
class TimelineView;
class MixerView;
class SheetLayer;
class RoomWindow;
class VersionSwitch;
class ClaudeHost;
class UpdateBar;
class SessionTabs;
namespace Extras { class Splash; class CrashBar; }

/// The whole window (MainView.swift): the backdrop behind everything; the library browser down the left; the picture
/// top centre with its tool strip and floating transport; the timeline under it; the dock (mixer or library) under
/// that; the inspector or Claude panel down the right. Each region is a glass slot the parts are mounted in: a part
/// draws on a clear background and the slot gives it the frosted panel, the hairline and its place.
class MainWindow : public visage::ApplicationWindow {
public:
    MainWindow (Store&);
    ~MainWindow() override;
    void draw (visage::Canvas&) override;
    void resized() override;
    bool keyPress (const visage::KeyEvent&) override;

    void setTimeline (std::unique_ptr<visage::Frame>);
    void setDock (std::unique_ptr<visage::Frame>);          // the mixer, docked under the timeline
    void setDockLibrary (std::unique_ptr<visage::Frame>);   // the library when it is docked there instead
    void setBrowser (std::unique_ptr<visage::Frame>);       // the library down the left side
    void setSide (std::unique_ptr<visage::Frame>);          // the inspector down the right (the Claude panel takes its place on Ctrl+K)
    void setPicture (std::unique_ptr<visage::Frame>);       // replaces the film view; tools and transport stay

    PicturePane& picturePane() { return picture; }
    TransportBar& transport() { return picture.transport(); }
    Backdrop& backdrop() { return flag; }
    TimelineView* timelineView() const { return timelinePart; }
    MixerView* mixerView() const { return mixerPart; }
    /// Opens the Room window (Ctrl+R), or brings it to the front.
    void openRoom();
    SheetLayer* sheetLayer() const { return sheets.get(); }

    Store& store;

    /// Room kept at the top of the side panel for the toolbar.
    static constexpr float toolbarHeight = 44;

private:
    class Handle;
    class Toolbar;
    class Toast;
    void storeChanged();
    void layout();
    void popOutDock (const std::string& which);
    void popOutPicture (bool out);
    void styleTitleBar();

    Backdrop flag;
    GlassSlot browser, timeline, side;
    PicturePane picture;
    DockPanel dock;
    std::unique_ptr<Handle> pictureHandle, dockHandle, browserHandle;
    std::unique_ptr<Toolbar> toolbar;
    std::unique_ptr<SessionTabs> tabs;   // the open sessions, top centre (MainView.swift's SessionTabs)
    std::unique_ptr<Toast> toast;
    HintBox hints;
    ValueBubble bubble;
    std::unique_ptr<PopOutWindow> dockWindow, pictureWindow;
    std::unique_ptr<SheetLayer> sheets;
    std::unique_ptr<VersionSwitch> versions;
    std::unique_ptr<RoomWindow> room;
    std::unique_ptr<Extras::Splash> splash;
    std::unique_ptr<Extras::CrashBar> crashBar;
    std::unique_ptr<UpdateBar> updateBar;     // a newer release on GitHub (Services/Update)
    std::unique_ptr<ClaudeHost> claude;     // the agents, the control server and the side panel's Claude half
    TimelineView* timelinePart = nullptr;   // owned by the timeline slot
    MixerView* mixerPart = nullptr;         // owned by the dock, or by its window while popped out
    std::string theme, title;
    int listenToken = 0;
    float timelineHeight = 380;
    bool titleStyled = false, focusTaken = false;
};

} // namespace mt
