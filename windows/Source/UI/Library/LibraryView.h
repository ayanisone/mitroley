// The sound library's window part (LibraryView in Library.swift). Down the left side of the window: shapes and
// places in a narrow column, a dense list of sounds beside it, the chosen sound large at the foot. Docked under the
// timeline: what to look for on the left, wide rows beside it, a status line at the foot. Click plays, double-click
// places at the playhead, drag drops onto a track, the arrow keys step through, Space plays or stops, Return places.
// The index and the measuring are DSP/Library; this is the part you see, and the one library both views share.
#pragma once
#include "UI/Look/Controls.h"
#include "UI/Look/Scroller.h"
#include "DSP/Library.h"

namespace visage { class TextEditor; }

namespace mt {

class TimelineView;

/// The library the views share: its folders and sounds, what is picked, what is playing. Looks through the folders
/// on a worker thread; the window never waits for it.
class LibraryModel : private visage::EventTimer {
public:
    static LibraryModel& shared (Store&);

    Library library;
    bool scanning = false;
    std::string progress;
    /// The sound the browser has picked, by path; what it shows, in order, for the arrow keys.
    std::string picked;
    std::vector<SoundItem> shown;
    /// The file playing on its own, or empty.
    std::string auditionPath;

    /// Reads the saved index and looks through the folders (once; later calls do nothing).
    void start();
    void scan();
    void addFolder (const Path&);
    void removeFolder (const Path&);
    /// Plays a file on its own; the same file again stops it, unless `again`.
    void audition (const std::string& path, bool again = false);
    void stopAudition();
    std::optional<SoundItem> pickedItem() const;
    /// Steps the pick up or down the list. Returns the sound it landed on.
    std::optional<SoundItem> step (int by);
    /// Sounds play as you move through them (libraryAutoplay).
    bool autoplay();
    void setAutoplay (bool);

    int listen (std::function<void()> f) { listeners[next] = std::move (f); return next++; }
    void unlisten (int t) { listeners.erase (t); }
    void changed();

    Store& store;

private:
    explicit LibraryModel (Store& s) : store (s) {}
    void timerCallback() override;
    void saveFolders();
    bool started = false, again = false;
    double auditionEnd = 0;
    std::map<int, std::function<void()>> listeners;
    int next = 1;
};

class LibraryView : public visage::Frame {
public:
    /// docked: under the timeline; otherwise down the left side. `timeline` finds the timeline for drags.
    LibraryView (Store&, bool docked, std::function<TimelineView*()> timeline);
    ~LibraryView() override;

    void draw (visage::Canvas&) override;
    void resized() override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;
    bool keyPress (const visage::KeyEvent&) override;
    void visibilityChanged() override;

    /// What the search finds, at most 600 (LibraryView.body's results).
    std::vector<SoundItem> results() const;

    // What the view is looking for (the Mac's @State).
    std::string text;
    std::optional<SoundItem::Shape> shape;
    std::optional<SoundItem::Tone> tone;
    int length = 0;     // 0 any, 1 under half a second, 2 half to three seconds, 3 longer
    std::optional<std::string> folder;
    std::optional<SoundItem> like;

    class List;
    class Column;

    Store& store;
    LibraryModel& model;
    const bool docked;
    std::function<TimelineView*()> timeline;

    void refresh();
    void place (const SoundItem&);
    void click (const SoundItem&);
    void folderMenu (visage::Frame* from, visage::Point at);
    void addFolderAsking();
    void soundMenu (const SoundItem&, visage::Frame* from, visage::Point at);

private:
    struct Hit { float x, y, w, h; std::function<void()> act; std::string hint; };
    void layoutParts();
    std::string statusText() const;
    void drawPreview (visage::Canvas&, float y);
    void drawBar (visage::Canvas&, float y);
    void pick (const std::string& title, std::optional<std::string> value, std::vector<std::pair<std::string, std::function<void()>>> options, visage::Point at);

    std::unique_ptr<visage::TextEditor> search;
    IconButton hide { Icon::sidebarLeft, 12 }, play { Icon::play, 10 }, ears { Icon::headphones, 12 };
    PillButton openFolder { "Open the Sounds Folder", true }, addFolder { "Add a Folder\xe2\x80\xa6" }, stop { "Stop" };
    ScrollView columnScroll, listScroll;
    std::unique_ptr<Column> column;
    std::unique_ptr<List> list;
    std::vector<Hit> hits;
    std::vector<SoundItem> found;
    int token = 0, storeToken = 0;
};

namespace LibraryDraw {
    /// A sound's loudness over its length, filled (Envelope).
    void envelope (visage::Canvas&, const std::vector<float>&, visage::Color, float x, float y, float w, float h);
    /// A shape drawn as the outline it names; none is every shape (ShapeGlyph).
    void glyph (visage::Canvas&, std::optional<SoundItem::Shape>, visage::Color, float x, float y, float w, float h);
}

} // namespace mt
