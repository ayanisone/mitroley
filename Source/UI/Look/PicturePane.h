// The picture pane (MainView.swift VideoPane): the film top centre, keeping its shape inside the pane with one gap
// around it; the tool strip floating at its left and the transport floating under it. With no film yet it invites one
// (drop a video, or choose one). Frames come from FFmpeg on a worker thread, exact to the playhead.
#pragma once
#include "Controls.h"
#include "ToolStrip.h"
#include "Transport.h"
#include "Vitals.h"
#include "Pictures.h"
#include "SubtitlePlate.h"
#include "Media/Media.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace mt {

/// Reads frames of one video on a thread of its own and hands them to the UI thread. Only the latest request counts.
class VideoFeed {
public:
    VideoFeed();
    ~VideoFeed();
    /// Opens a film (an empty path closes it).
    void open (const Path&);
    /// Asks for the frame showing at t, fitted inside w by h pixels. `playing` lets it read on instead of seeking.
    void request (double t, int w, int h, bool playing);
    /// Called on the UI thread with each new frame.
    std::function<void (Pictures::Bytes, int w, int h, double t)> delivered;

private:
    void run();
    std::thread worker;
    std::mutex lock;
    std::condition_variable wakeUp;
    Path path, openPath;
    double wantT = -1;
    int wantW = 0, wantH = 0;
    bool wantPlaying = false, pending = false, quit = false;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
};

/// The film, drawn at the playhead: fitted inside the frame, keeping its shape, one pixel to one pixel.
/// Used by the picture pane and by the picture's own window.
class FilmView : public visage::Frame {
public:
    explicit FilmView (Store&);
    ~FilmView() override;
    /// Opens the session's film again if it changed, and shows the frame at the playhead.
    void refresh();
    /// The film's width over its height (16:9 until it is known).
    double aspect() const;
    /// Paint the space around the picture black (its own window) or leave it clear (the pane).
    void setMatte (bool m) { matte = m; redraw(); }
    /// Its own window: the subtitle over the film and the subtitle button in the corner (Subtitles.swift, MainView).
    void showSubtitles();
    void draw (visage::Canvas&) override;
    void resized() override;
    void visibilityChanged() override { requestFrame(); }

private:
    bool tick (double dt);
    void requestFrame();
    Store& store;
    int token = 0;
    VideoFeed feed;
    Path videoPath;
    Pictures::Bytes frame;
    std::deque<Pictures::Bytes> keep;   // frames stay alive a little after they are replaced
    int frameW = 0, frameH = 0;
    double lastRequest = -1;
    bool matte = false;
    FrameClock clock;
    std::unique_ptr<SubtitlePlate> subs;
    std::unique_ptr<SubtitleButton> subsButton;
};

class PicturePane : public visage::Frame {
public:
    explicit PicturePane (Store&);
    ~PicturePane() override;

    /// Puts another view where the film is drawn (the slot MainWindow.setPicture fills). The tools and transport stay.
    void setPicture (std::unique_ptr<visage::Frame>);
    TransportBar& transport() { return bar; }
    ToolStrip& tools() { return strip; }
    /// The one gap around the picture: above it, between it and the transport, and under the transport.
    static constexpr float gap = 12;
    /// Asked to move the picture into a window of its own (true) or bring it back (false).
    std::function<void (bool)> onPopOut;

    void draw (visage::Canvas&) override;
    void resized() override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;

    bool receivesDragDropFiles() override { return true; }
    void dragFilesEnter (const std::vector<std::string>&) override { targeted = true; redraw(); }
    void dragFilesExit() override { targeted = false; redraw(); }
    void dropFiles (const std::vector<std::string>& paths) override;

    /// Opens a film into the session (Panels.loadVideo).
    void loadVideo (const Path&);
    /// Asks for a film with the system's open dialog.
    void chooseVideo();

private:
    void refresh();
    /// Where the film is drawn, keeping its shape.
    visage::Bounds pictureRect() const;

    Store& store;
    int token = 0;
    FilmView film;
    ToolStrip strip;
    TransportBar bar;
    PillButton chooseButton { "Choose Video…", true }, bringBack { "Bring It Back" };
    IconButton popOut { Icon::popOut, 11 };
    VitalsBox vitals { store };
    SubtitlePlate subs { store };
    SubtitleButton subsButton { store };
    std::unique_ptr<visage::Frame> custom;
    bool targeted = false, hovering = false;
};

} // namespace mt
