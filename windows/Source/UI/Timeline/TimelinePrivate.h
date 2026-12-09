// Inside the timeline: the state its parts share and the parts themselves (TimelineView.swift, TimelineHost.swift,
// MoreUI.swift's group and master rows). Not for use outside Source/UI/Timeline.
#pragma once

#include "TimelineDraw.h"
#include "TimelineMedia.h"
#include "StoreEdits.h"

namespace mt::tl {

/// What every part of the timeline reads: the store, the scale, where it is scrolled to, the rows, and the few
/// things only the timeline keeps (the marquee, the track a dragged clip is over, a file being dragged in).
struct Shared {
    explicit Shared (Store& s) : store (s) {}
    Store& store;
    double pps = 10;                 // points per second
    float scrollX = 0, scrollY = 0;  // how far the lanes are scrolled
    Layout layout;
    std::optional<Marquee> marquee;
    std::optional<Uuid> dropTrack;   // a clip being dragged is over this track
    /// A sound file dragged in from outside: the track, the time and the length of what would land.
    struct Drop { Uuid track; double at = 0, length = 0; std::string name; };
    std::optional<Drop> fileDrop;
    /// Footfalls being tapped in with T, on one track (Store.taps on the Mac). The same marks the inspector's
    /// Footsteps section reads and places (edits::Hooks).
    std::vector<double>& taps = edits::Hooks::taps;
    std::optional<Uuid>& tapTrack = edits::Hooks::tapTrack;

    std::function<void()> redrawAll;
    /// Scrolls to an offset (clamped), at once.
    std::function<void (float x, float y)> scrollTo;
    /// Wants keyboard focus for the timeline (after a click in any of its parts).
    std::function<void()> focus;

    const Project& project() const { return store.project; }
    double reach() const { return store.project.reach(); }
    float contentWidth() const { return (float) (reach() * pps) + 24; }
    double playhead() const { return store.playhead(); }

    /// A row by track id (the track row, not its lane).
    const RowBox* row (const Uuid& track) const {
        for (auto& r : layout.rows) if (r.kind == RowBox::Kind::track && r.id == track) return &r;
        return nullptr;
    }
    const Track* track (const RowBox& r) const {
        return r.track >= 0 && r.track < (int) store.project.tracks.size() ? &store.project.tracks[(size_t) r.track] : nullptr;
    }
};

/// A gesture is free (no snapping) with Ctrl held, the Mac's Command.
inline bool freeKey (const visage::MouseEvent& e) { return e.isCtrlDown(); }

/// The Mac's .hint for a part of a view that draws its own controls: shows `now` in the hint box while the pointer
/// is over it, clearing what this view showed before.
inline void hoverHint (std::string& shown, const std::string& now) {
    if (now == shown) return;
    if (! shown.empty()) Hints::shared().clear (shown);
    shown = now;
    if (! now.empty()) Hints::shared().set (now);
}

/// The glass the pinned strips and the name column sit on (Themes.swift GlassCover): with a picture behind the window,
/// whatever scrolls underneath is blurred out of recognition and tinted with the panel colour; without one it is the
/// plain panel, which costs nothing.
class Glass : public visage::Frame {
public:
    /// `tint`: a steady tint with no blur (Themes.swift PanelTint), for the column of track names and the corner above
    /// it. Blurred glass there looked one way while scrolling and another while zooming; a tint looks the same always.
    explicit Glass (bool tint = false);
    /// Puts the blur on or takes it off, as the theme has a picture or not.
    void syncGlass();
protected:
    void drawGlass (visage::Canvas&, float x, float y, float w, float h);
private:
    std::unique_ptr<visage::BlurPostEffect> blur;
    bool frosted = false, tint = false;
};

/// The playhead: a line in the lanes, a line with a handle in the ruler strip. Its own small frame, so moving it
/// redraws nothing else.
class Playhead : public visage::Frame {
public:
    explicit Playhead (bool handle) : handle (handle) { setIgnoresMouseEvents (true, false); }
    void draw (visage::Canvas&) override;
    bool handle;
};

/// Everything that scrolls both ways: rows, clips, fades, crossfades, automation, the grid. It covers the whole
/// timeline; the pinned strip and the name column float over it as frosted glass.
class Lanes : public visage::Frame {
public:
    explicit Lanes (Shared&);
    void draw (visage::Canvas&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;

    bool receivesDragDropFiles() override { return true; }
    bool receivesMultipleDragDropFiles() override { return true; }
    std::string dragDropFileExtensionRegex() override { return ".*\\.(wav|mp3|m4a|aif|aiff|caf|flac|ogg|opus|wma|WAV|MP3|M4A|AIF|AIFF|CAF|FLAC|OGG|OPUS|WMA)"; }
    void dragFilesEnter (const std::vector<std::string>& paths) override;
    void dragFilesExit() override;
    void dropFiles (const std::vector<std::string>& paths) override;

    float xOf (double t) const { return side + (float) (t * sh.pps) - sh.scrollX; }
    double timeAt (float x) const { return (x - side + sh.scrollX) / sh.pps; }
    float yOf (float rowY) const { return pinnedH + rowY - sh.scrollY; }
    std::optional<Uuid> trackUnder (float y) const;

    Playhead playhead { false };

private:
    void drawGrid (visage::Canvas&, float top, float bottom, float right);
    void drawTrack (visage::Canvas&, const RowBox&, const Track&, float right);
    void drawClip (visage::Canvas&, const Track&, const Clip&, float x, float y, float w, float h);
    void drawWave (visage::Canvas&, const Clip&, visage::Color, float x, float y, float w, float h, float alpha);
    int waveColourMode() const;
    void drawFades (visage::Canvas&, const Clip&, float x, float y, float w, float h, float alpha);
    void drawCrossfade (visage::Canvas&, const Crossfade&, float x, float y, float w, float h);
    void drawLane (visage::Canvas&, const RowBox&, const Track&, AutoParam, float right);
    void drawGroup (visage::Canvas&, const RowBox&, float right);

    struct Hit {
        enum class Kind { none, track, clip, crossfade, key, bend, lane, group, master } kind = Kind::none;
        const RowBox* row = nullptr;
        Uuid clip, clipB, key;   // a bend handle: `key` is the stretch's first point
        float x = 0, y = 0, w = 0, h = 0;   // the clip, crossfade or key's box
    };
    Hit hitAt (visage::Point) const;
    void updateCursor (visage::Point);
    void clipMenu (const Uuid& clip, const Uuid& track, visage::Point);
    void crossfadeMenu (const Uuid& a, const Uuid& b, visage::Point);
    void keyMenu (const Uuid& track, AutoParam, const Uuid& key, visage::Point);
    void pollDrop();

    Shared& sh;
    std::optional<Uuid> hoverClip;
    /// The cut tool's guide: the clip under the pointer and the time a click would split it at (Store.cutHover).
    std::optional<std::pair<Uuid, double>> cutHover;
    /// The stretch being bent: its first point, and the values at both ends.
    std::optional<Uuid> bending;
    double bendA = 0, bendB = 0;
    std::string hint;

    // The gesture under way, decided on pointer down.
    enum class Mode { none, move, left, right, fadeIn, fadeOut, gain, tool, crossLeft, crossRight, crossSlide, key, bend, marquee, lane };
    Mode mode = Mode::none;
    Uuid gTrack, gClip;
    std::optional<Clip> origin;
    std::optional<Crossfade> xOrigin;
    std::optional<Keyframe> kOrigin;
    AutoParam gParam = AutoParam::volume;
    std::optional<double> cut;
    bool moved = false, menuDown = false;
    /// Alt was held when the right edge was grabbed: the drag stretches the sound (keeping its pitch), it does not trim it.
    bool stretching = false;
    visage::Point down;
    float laneTop = 0;
    Snapper snapper;

    std::vector<std::string> dragFiles;
    double dragLength = 0;
    Clock dropClock;
};

/// Ruler, filmstrip and scenes: scrolls sideways with the lanes, stays put vertically.
class Pinned : public Glass {
public:
    explicit Pinned (Shared&);
    ~Pinned() override;
    void draw (visage::Canvas&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;

    float xOf (double t) const { return (float) (t * sh.pps) - sh.scrollX; }
    double timeAt (float x) const { return std::min (sh.reach(), std::max (0.0, (x + sh.scrollX) / sh.pps)); }

    Playhead playhead { true };

private:
    void drawRuler (visage::Canvas&);
    void drawFilm (visage::Canvas&);
    void drawScenes (visage::Canvas&);
    std::optional<double> loopEdge (float x) const;
    void commandClick (float x);
    void setEdge (double t, bool start);
    void setLoopBetween (double a, double b);
    void rulerMenu (visage::Point);
    void sceneMenu (const Uuid&, visage::Point);
    /// The scene under a point in the scene row, and whether the point is on its right edge (the boundary handle).
    const SceneRegion* sceneAt (visage::Point, bool& edge) const;

    Shared& sh;
    int filmToken = 0;
    Filmstrip::Pictures film;
    std::string filmKey;

    enum class Drag { none, scrub, command, mark, edge, move, scene, sceneTap } drag = Drag::none;
    std::string hint;
    double a = 0, b = 0;
    Uuid scene, nextScene;
    double sceneEnd = 0, sceneStart = 0, nextEnd = 0;
    visage::Point down;
    float hoverX = 0;
};

/// The corner over the name column: Slip / Snap / Grid, the grid menu, and the SCENES row with its scissors.
class Corner : public Glass {
public:
    explicit Corner (Shared&);
    void draw (visage::Canvas&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
    /// Puts the Slip / Snap / Grid highlight where the store says, gliding if it moved.
    void sync();
private:
    static constexpr float segW = 50, pillH = 24;
    float pillX() const { return 12; }
    float pillY() const { return (Metrics::ruler + Metrics::film - pillH - 6) / 2; }
    visage::Bounds gridButton() const;
    visage::Bounds scissors() const;
    void gridMenu();
    Shared& sh;
    Spring highlight = Spring::quick(), press = Spring::quick();
    Clock clock;
    std::optional<float> dragX;
    float downX = 0;
    bool pressed = false, pillDown = false, overGrid = false, overCut = false;
    std::string hint;
    int shown = -1;
};

/// Track names: scrolls up and down with the lanes, stays put sideways. Frosted glass over the lanes.
class Headers : public Glass {
public:
    explicit Headers (Shared&);
    ~Headers() override;
    void draw (visage::Canvas&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
    void rename (const Uuid& track);
    /// Reads the track meters (while playing); false once they have all fallen to nothing.
    bool meters (double dt);
    void layoutEditor();

private:
    void endRename (bool keep);
    struct Parts {
        visage::Bounds row, icon, name, mute, solo, volume, pan, meter;
        float spatialX = 0;
    };
    Parts parts (const RowBox&, const Track&) const;
    float yOf (float rowY) const { return rowY - sh.scrollY; }
    void drawTrack (visage::Canvas&, const RowBox&, const Track&);
    void drawLane (visage::Canvas&, const RowBox&, const Track&);
    void drawGroup (visage::Canvas&, const RowBox&);
    void drawMaster (visage::Canvas&, const RowBox&);
    visage::Bounds addTrackBox() const;
    visage::Bounds masterSlider (const RowBox&) const;
    void trackMenu (const Uuid&, visage::Point);
    void groupMenu (const Uuid&, visage::Point);
    void addTrackMenu();
    void laneParamMenu (const Uuid&, visage::Point);

    Shared& sh;
    std::unique_ptr<visage::TextEditor> editor;
    Uuid renaming;
    std::map<Uuid, float> levels;

    enum class Drag { none, select, reorder, height, volume, pan, master, chip } drag = Drag::none;
    Uuid dTrack;
    visage::Point down;
    bool reordering = false;
    std::optional<TrackSlot> slot;
    double heightStart = 0;
    Slide slide;
    float slideX = 0, slideW = 0;
    std::optional<Uuid> hoverEdge;
    std::string hint;
};

/// The thin glass scroll bars that float over the lanes (GlassScroller.swift): no track, a clear capsule with a lit
/// edge that thickens under the pointer and fades away when nothing moves.
class GlassBar : public visage::Frame {
public:
    GlassBar (bool vertical, std::function<void (float)> onScroll);
    void set (float visible, float total, float offset);
    /// Shows the bar for a moment (it was scrolled).
    void show();
    void draw (visage::Canvas&) override;
    void mouseEnter (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
    bool active() const { return visible < total - 0.5f; }
private:
    visage::Bounds knob() const;
    void animate();
    bool vertical;
    std::function<void (float)> onScroll;
    float visible = 1, total = 1, offset = 0;
    bool over = false, pressed = false;
    float grabOffset = 0;
    double shownAt = -10;
    Spring fat = Spring::quick(), alpha = Spring::quick();
    Clock clock;
};

} // namespace mt::tl
