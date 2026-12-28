#include "PicturePane.h"
#include "UI/Sheets/Versions.h"
#include "Commands/SubtitleOps.h"

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")
#endif

namespace mt {

// MARK: - Video feed

VideoFeed::VideoFeed() : worker ([this] { run(); }) {}

VideoFeed::~VideoFeed() {
    *alive = false;
    { std::lock_guard<std::mutex> l (lock); quit = true; }
    wakeUp.notify_all();
    worker.join();
}

void VideoFeed::open (const Path& p) {
    std::lock_guard<std::mutex> l (lock);
    path = p;
    pending = false;
}

void VideoFeed::request (double t, int w, int h, bool playing) {
    { std::lock_guard<std::mutex> l (lock); wantT = t; wantW = w; wantH = h; wantPlaying = playing; pending = true; }
    wakeUp.notify_all();
}

void VideoFeed::run() {
    std::unique_ptr<Media::VideoReader> reader;
    double lastT = -1;
    Media::Frame ahead;   // read past the playhead, held for the next request
    while (true) {
        double t; int w, h; bool playing; Path p;
        {
            std::unique_lock<std::mutex> l (lock);
            wakeUp.wait (l, [this] { return quit || pending; });
            if (quit) return;
            t = wantT; w = wantW; h = wantH; playing = wantPlaying; p = path;
            pending = false;
        }
        if (p != openPath) {
            reader.reset();
            ahead = {};
            lastT = -1;
            openPath = p;
            if (! p.empty()) reader = std::make_unique<Media::VideoReader> (p);
        }
        if (! reader || ! reader->ok() || w <= 0 || h <= 0) continue;
        const double fps = std::max (1.0, reader->info().fps);
        Media::Frame f;
        if (playing && lastT >= 0 && t >= lastT && t - lastT < 1.0) {
            // Playing on: read forward to the last frame that starts at or before t.
            if (! ahead.empty() && ahead.time > t + 0.5 / fps) continue;   // still showing the right one
            Media::Frame best = std::move (ahead);
            ahead = {};
            while (true) {
                auto n = reader->next (w, h);
                if (n.empty()) break;
                if (n.time > t + 0.5 / fps) { ahead = std::move (n); break; }
                best = std::move (n);
            }
            f = std::move (best);
        } else {
            ahead = {};
            f = reader->frameAt (t, w, h);
        }
        if (f.empty()) continue;
        lastT = f.time;
        // A film smaller than its place is scaled up here, once, so Visage draws it one pixel to one pixel.
        Pictures::Bytes bytes;
        const double k = std::min ((double) w / f.width, (double) h / f.height);
        if (k > 1.01) {
            Pictures::Rgba src { f.width, f.height, std::move (f.rgba) };
            f.width = std::max (1, (int) std::lround (f.width * k));
            f.height = std::max (1, (int) std::lround (f.height * k));
            bytes = Pictures::tga (src, 0, 0, 1, 1, f.width, f.height);
        } else bytes = Pictures::tga (f.rgba.data(), f.width, f.height);
        auto token = alive;
        const int fw = f.width, fh = f.height;
        const double ft = f.time;
        visage::runOnEventThread ([this, token, bytes, fw, fh, ft] {
            if (*token && delivered) delivered (bytes, fw, fh, ft);
        });
    }
}

// MARK: - Film view

FilmView::FilmView (Store& s) : store (s), clock ([this] (double dt) { return tick (dt); }) {
    setIgnoresMouseEvents (true, false);
    feed.delivered = [this] (Pictures::Bytes b, int w, int h, double) {
        if (frame) keep.push_back (frame);
        while (keep.size() > 3) keep.pop_front();
        frame = std::move (b);
        frameW = w; frameH = h;
        redraw();
    };
    token = store.listen ([this] { refresh(); });
    refresh();
}

FilmView::~FilmView() { store.unlisten (token); }

double FilmView::aspect() const {
    if (store.project.video && store.project.video->width > 0 && store.project.video->height > 0)
        return (double) store.project.video->width / store.project.video->height;
    if (frameW > 0 && frameH > 0) return (double) frameW / frameH;
    return 16.0 / 9;
}

void FilmView::showSubtitles() {
    subs = std::make_unique<SubtitlePlate> (store);
    subsButton = std::make_unique<SubtitleButton> (store);
    addChild (subs.get());
    addChild (subsButton.get());
    resized();
}

void FilmView::resized() {
    requestFrame();
    if (! subs) return;
    // The picture keeps its shape, centred in the window.
    const double a = aspect();
    float pw = width(), ph = (float) (width() / a);
    if (ph > height()) { ph = height(); pw = (float) (height() * a); }
    subs->place ({ 0, 0, width(), height() }, { std::round ((width() - pw) / 2), std::round ((height() - ph) / 2), pw, ph });
    subsButton->setBounds (width() - 8 - 28, 8, 28, 24);
}

void FilmView::refresh() {
    Path p;
    if (store.project.video && ! store.project.video->path.empty()) {
        p = pathFrom (store.project.video->path);
        if (! p.is_absolute()) p = store.folder / p;
    }
    if (p != videoPath) {
        videoPath = p;
        frame = {};
        keep.clear();
        frameW = frameH = 0;
        feed.open (p);
        lastRequest = -1;
        redraw();
    }
    requestFrame();
    if (store.engine().isPlaying()) clock.kick();
}

bool FilmView::tick (double) {
    requestFrame();
    return store.engine().isPlaying();
}

void FilmView::requestFrame() {
    if (videoPath.empty() || ! isVisible() || width() < 2 || height() < 2) return;
    const double t = store.playhead();
    const bool playing = store.engine().isPlaying();
    const float dpi = dpiScale();
    const int w = (int) std::round (width() * dpi), h = (int) std::round (height() * dpi);
    if (! playing && t == lastRequest && frame && (w == frameW || h == frameH)) return;
    lastRequest = t;
    feed.request (t, w, h, playing);
}

void FilmView::draw (visage::Canvas& c) {
    if (matte) {
        c.setColor (0xff000000);
        c.fill (0, 0, width(), height());
    }
    if (frame) {
        // Drawn at the size it was decoded for, one pixel to one pixel, centred.
        const float dpi = dpiScale(), fw = frameW / dpi, fh = frameH / dpi;
        c.setColor (0xffffffff);
        c.image (frame->data(), (int) frame->size(), std::round ((width() - fw) / 2), std::round ((height() - fh) / 2), fw, fh);
    } else if (! videoPath.empty() && ! matte) {
        c.setColor (black (0.35f));
        c.fill (0, 0, width(), height());
    }
}

// MARK: - Pane

PicturePane::PicturePane (Store& s) : store (s), film (s), strip (s), bar (s) {
    addChild (&film);
    addChild (&subs);
    addChild (&strip);
    addChild (&bar);
    addChild (&chooseButton);
    addChild (&bringBack);
    addChild (&popOut);
    addChild (&subsButton);
    chooseButton.onClick = [this] { chooseVideo(); };
    bringBack.onClick = [this] { if (onPopOut) onPopOut (false); };
    popOut.setColour (white (1));
    popOut.setPressScale (0.9f);
    popOut.onClick = [this] { if (onPopOut) onPopOut (true); };
    Hints::attach (popOut, "Move the picture into a window of its own, for a second screen");
    // The resource monitor over the picture's space (MainView.swift VideoPane, 3989371).
    addChild (&vitals);
    vitals.setOnTop (true);
    token = store.listen ([this] { refresh(); });
    refresh();
}

PicturePane::~PicturePane() { store.unlisten (token); }

void PicturePane::setPicture (std::unique_ptr<visage::Frame> f) {
    if (custom) removeChild (custom.get());
    custom = std::move (f);
    if (custom) {
        addChild (custom.get());
        // Under the tools and the transport.
        for (visage::Frame* o : std::initializer_list<visage::Frame*> { &subs, &strip, &bar, &subsButton, &popOut, &vitals }) { removeChild (o); addChild (o); }
    }
    resized();
}

void PicturePane::refresh() { resized(); }

visage::Bounds PicturePane::pictureRect() const {
    // The picture keeps its shape inside what is left, centred; where it is shorter than that space, the extra is
    // shared equally above it and between it and the transport.
    const float x = gap, y = gap, w = std::max (0.0f, width() - 2 * gap), h = std::max (0.0f, height() - gap - TransportBar::barHeight - 2 * gap);
    const double aspect = film.aspect();
    float pw = w, ph = (float) (w / aspect);
    if (ph > h) { ph = h; pw = (float) (h * aspect); }
    return { std::round (x + (w - pw) / 2), std::round (y + (h - ph) / 2), std::round (pw), std::round (ph) };
}

void PicturePane::resized() {
    const bool hasVideo = store.project.video.has_value();
    const bool out = hasVideo && store.pictureOut;
    bar.place (0, width(), height(), gap);
    // The tools: a column at the left of the picture, level with its middle, clear of the transport.
    strip.place (14, gap, height() - TransportBar::barHeight - gap * 2);
    chooseButton.setVisible (! hasVideo && ! custom);
    bringBack.setVisible (out && ! custom);
    const float cy = (height() - gap - TransportBar::barHeight - gap) / 2;
    if (! hasVideo) {
        const float w = chooseButton.idealWidth();
        chooseButton.setBounds (std::round (width() / 2 - w / 2), std::round (cy + 46), w, PillButton::kHeight);
    }
    if (out) {
        const float w = bringBack.idealWidth();
        bringBack.setBounds (std::round (width() / 2 - w / 2), std::round (cy + 20), w, PillButton::kHeight);
    }
    auto r = pictureRect();
    film.setVisible (hasVideo && ! out && ! custom);
    film.setBounds (r);
    popOut.setBounds (r.right() - 6 - 28, r.y() + 6, 28, 24);
    popOut.setVisible (hasVideo && ! out && ! custom && hovering);
    // The subtitle, over the space the picture is fitted in, and its button beside the pop-out one (shown while the
    // pointer is over the picture, or while subtitles are on).
    const float sx = gap, sy = gap, sw = std::max (0.0f, width() - 2 * gap), sh = std::max (0.0f, height() - gap - TransportBar::barHeight - 2 * gap);
    subs.place (hasVideo && ! out && ! custom ? visage::Bounds { sx, sy, sw, sh } : visage::Bounds {}, r);
    subsButton.setBounds (r.right() - 6 - 28 - 4 - 28, r.y() + 6, 28, 24);
    subsButton.setVisible (hasVideo && ! out && ! custom && (hovering || ops::subtitlesOn (store)));
    if (custom) custom->setBounds (r);
    vitals.sync();
    vitals.place ({ 0, 0, width(), height() }, TransportBar::barHeight + gap * 2);
    redraw();
}

void PicturePane::draw (visage::Canvas& c) {
    const bool hasVideo = store.project.video.has_value();
    // The floating pieces cast their shadows here, on what is behind them.
    for (visage::Frame* f : std::initializer_list<visage::Frame*> { &bar, &strip })
        if (f->isVisible()) GlassPanel::drawShadow (c, f->x(), f->y(), f->width(), f->height(), std::min (f->width(), f->height()) / 2);

    const float cy = (height() - gap - TransportBar::barHeight - gap) / 2;
    if (hasVideo && store.pictureOut) {
        Icons::draw (c, Icon::popOut, width() / 2 - 16, cy - 48, 32, 32, vc (Theme::tertiary()), 0.8f);
        drawText (c, "The picture is in its own window", 13, true, vc (Theme::secondary()), 0, cy - 10, width(), 20, visage::Font::kCenter);
    } else if (hasVideo && ! custom) {
        if (hovering) {
            c.setColor (black (0.55f));
            c.roundedRectangle (popOut.x(), popOut.y(), popOut.width(), popOut.height(), 6);
        }
    } else if (! custom) {
        Icons::draw (c, Icon::film, width() / 2 - 22, cy - 86, 44, 44, vc (Theme::tertiary()), 0.75f);
        drawText (c, "Drop a video here", 22, true, vc (Theme::primary()), 0, cy - 36, width(), 30, visage::Font::kCenter);
        drawText (c, "momolay finds the shots, then you or Claude fit the sound to them.", 13, false, vc (Theme::secondary()), 0, cy - 2, width(), 20,
                  visage::Font::kCenter);
    }
    if (targeted) {
        c.setColor (vc (Theme::accent()));
        c.roundedRectangleBorder (8, 8, width() - 16, height() - 16, 14, 2);
    }
    if (! store.busy.empty()) {
        const float w = textWidth (store.busy, 12.5f, true) + 28, h = 34;
        const float x = std::round (width() / 2 - w / 2), y = std::round (cy - h / 2);
        GlassPanel::drawShadow (c, x, y, w, h, h / 2);
        c.setColor (vc (Theme::current().panel.opacity (0.85)));
        c.roundedRectangle (x, y, w, h, h / 2);
        c.setColor (white (0.14f));
        c.roundedRectangleBorder (x, y, w, h, h / 2, 1);
        drawText (c, store.busy, 12.5f, true, white (1), x, y, w, h, visage::Font::kCenter);
    }
}

void PicturePane::mouseMove (const visage::MouseEvent& e) {
    const bool over = store.project.video.has_value() && pictureRect().contains (e.position);
    if (over != hovering) { hovering = over; resized(); }
}

void PicturePane::mouseExit (const visage::MouseEvent& e) {
    // Moving onto the pop-out button is still over the picture.
    if (hovering && ! pictureRect().contains (e.position)) { hovering = false; resized(); }
}

void PicturePane::dropFiles (const std::vector<std::string>& paths) {
    targeted = false;
    for (auto& p : paths) {
        auto ext = lower (utf8 (pathFrom (p).extension()));
        if (ext == ".mp4" || ext == ".mov" || ext == ".m4v") { loadVideo (pathFrom (p)); break; }
    }
    redraw();
}

void PicturePane::loadVideo (const Path& file) {
    auto info = Media::probeVideo (file);
    if (! info) { store.say ("Could not read " + utf8 (file.filename()), true); return; }
    store.mutate ([&] (Project& p) {
        VideoRef v;
        if (p.video) v = *p.video;
        v.path = utf8 (file);
        v.duration = info->duration; v.fps = info->fps; v.width = info->width; v.height = info->height;
        p.video = v;
        p.fps = info->fps;
        p.duration = info->duration;
    });
    // Its shots become the first scenes (Store.importVideo).
    Versions::findShots (store);
}

void PicturePane::chooseVideo() {
#ifdef _WIN32
    wchar_t file[MAX_PATH * 4] = {};
    OPENFILENAMEW o {};
    o.lStructSize = sizeof (o);
    o.hwndOwner = (HWND) Look::nativeWindow();
    o.lpstrFilter = L"Video (mp4, mov, m4v)\0*.mp4;*.mov;*.m4v\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = (DWORD) std::size (file);
    o.lpstrTitle = L"Choose a video";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW (&o)) loadVideo (Path (file));
#endif
}

} // namespace mt
