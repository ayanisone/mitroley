#include "LibraryView.h"
#include "UI/Platform.h"
#include "UI/Sessions.h"
#include "UI/Timeline/TimelineView.h"
#include "UI/Timeline/TimelineDraw.h"
#include "Media/Media.h"
#include <visage/widgets.h>
#include <set>
#include <thread>

namespace {
/// What the browser shows beside each sound (Library.swift, 3989371): its note, shape, tone and length, each switchable
/// from the browser's list menu. Kept in Settings as browserNote, browserShape, browserTone and browserLength.
bool showDetail (const char* key, bool fallback) {
    auto* p = mt::Look::settings();
    return p ? p->flag (key, fallback) : fallback;
}
}

namespace mt {

namespace {

constexpr size_t most = 600;
const char* const dot = " \xc2\xb7 ";
const char* const half = "\xc2\xbd";

void say (visage::Canvas& c, const std::string& s, float size, bool semibold, visage::Color col, float x, float y, float w, float h,
          visage::Font::Justification j = visage::Font::kLeft) {
    tl::label (c, s, size, semibold, col, x, y, w, h, j);
}

visage::Color ink (float a) { return vc (Theme::current().ink.opacity (a)); }
visage::Color accent (float a) { return vc (Theme::accent().opacity (a)); }

std::string lengthTitle (int l) {
    const std::string h = half;
    return l == 1 ? "Under " + h + " s" : l == 2 ? h + " to 3 s" : l == 3 ? "Over 3 s" : std::string();
}

std::vector<std::string> folderNames (const Library& lib) {
    std::set<std::string> s;
    for (auto& i : lib.items) s.insert (i.folder);
    return { s.begin(), s.end() };
}

} // namespace

// MARK: - Drawing

void LibraryDraw::envelope (visage::Canvas& c, const std::vector<float>& pts, visage::Color col, float x, float y, float w, float h) {
    const size_t n = pts.size();
    if (n < 2 || w <= 0 || h <= 0) return;
    visage::Path p;
    p.moveTo (0, h);
    for (size_t i = 0; i < n; ++i) p.lineTo ((float) i / (float) (n - 1) * w, h - pts[i] * (h - 1));
    p.lineTo (w, h);
    p.close();
    c.setColor (col);
    c.fill (p, x, y, w, h);
}

void LibraryDraw::glyph (visage::Canvas& c, std::optional<SoundItem::Shape> shape, visage::Color col, float x, float y, float w, float h) {
    using S = SoundItem::Shape;
    std::vector<float> p;
    if (! shape) p = { 1, 1, 1 };
    else switch (*shape) {
        case S::click: p = { 0, 0, 1, 0.1f, 0, 0, 0, 0 }; break;
        case S::hit: p = { 1, 0.6f, 0.36f, 0.2f, 0.1f, 0.05f, 0 }; break;
        case S::rise: p = { 0, 0.05f, 0.12f, 0.24f, 0.42f, 0.68f, 1 }; break;
        case S::swell: p = { 0, 0.3f, 0.75f, 1, 0.75f, 0.3f, 0 }; break;
        case S::steady: p = { 0.6f, 0.6f, 0.6f, 0.6f, 0.6f }; break;
        case S::pulsing: p = { 0, 1, 0, 1, 0, 1, 0 }; break;
        case S::mixed: p = { 0.2f, 0.9f, 0.3f, 0.6f, 1, 0.2f, 0.5f }; break;
    }
    visage::Path path;
    for (size_t i = 0; i < p.size(); ++i) {
        const float px = 1 + (float) i / (float) (p.size() - 1) * (w - 2), py = h - 1 - p[i] * (h - 2);
        if (i == 0) path.moveTo (px, py); else path.lineTo (px, py);
    }
    c.setColor (col);
    c.stroke (path, x, y, w, h, 1.4f, visage::Path::Join::Round, visage::Path::EndCap::Round);
}

// MARK: - The shared library

LibraryModel& LibraryModel::shared (Store& s) {
    static LibraryModel* m = new LibraryModel (s);   // lives as long as the app; worker threads may still post to it
    return *m;
}

void LibraryModel::start() {
    if (started) return;
    started = true;
    // MOMOLAY_LIBRARY: a folder to use instead of the saved ones, for trying the browser on a folder of test sounds.
    if (const auto test = envVar ("MOMOLAY_LIBRARY"); ! test.empty()) library.folders = { pathFrom (test) };
    else {
        for (auto& f : split (store.settings().string ("libraryFolders"), '\n')) if (! trim (f).empty()) library.folders.push_back (pathFrom (f));
        if (library.folders.empty()) library.folders = { Library::home() };
    }
    library.load();
    scan();
}

void LibraryModel::saveFolders() {
    if (! envVar ("MOMOLAY_LIBRARY").empty()) return;
    std::string s;
    for (auto& f : library.folders) { if (! s.empty()) s += '\n'; s += utf8 (f); }
    store.settings().set ("libraryFolders", s);
    store.settings().save();
}

void LibraryModel::scan() {
    if (scanning) return;
    scanning = true;
    progress = "Looking for sounds";
    changed();
    auto work = std::make_shared<Library>();
    work->folders = library.folders;
    work->items = library.items;
    LibraryModel* self = this;
    std::thread ([self, work] {
        work->scan ([self] (const std::string& p) { visage::runOnEventThread ([self, p] { self->progress = p; self->changed(); }); });
        visage::runOnEventThread ([self, work] {
            // The folders may have changed while it looked: look again for what they are now.
            const bool stale = work->folders != self->library.folders;
            self->library.items = work->items;
            self->scanning = false;
            self->progress.clear();
            self->changed();
            if (stale) self->scan();
        });
    }).detach();
}

void LibraryModel::addFolder (const Path& f) {
    if (std::find (library.folders.begin(), library.folders.end(), f) != library.folders.end()) return;
    library.folders.push_back (f);
    saveFolders();
    scan();
}

void LibraryModel::removeFolder (const Path& f) {
    std::erase (library.folders, f);
    if (library.folders.empty()) library.folders = { Library::home() };
    saveFolders();
    scan();
}

void LibraryModel::audition (const std::string& path, bool replay) {
    const bool same = auditionPath == path && ! replay;
    stopAudition();
    if (same || path.empty()) return;
    const double length = Media::duration (pathFrom (path));
    if (length <= 0) return;
    store.engine().audition (pathFrom (path));
    auditionPath = path;
    auditionEnd = nowSeconds() + length + 0.05;
    startTimer (100);
    changed();
}

void LibraryModel::stopAudition() {
    stopTimer();
    if (auditionPath.empty()) return;
    store.engine().audition ({});
    auditionPath.clear();
    changed();
}

void LibraryModel::timerCallback() {
    if (nowSeconds() >= auditionEnd) stopAudition();
}

std::optional<SoundItem> LibraryModel::pickedItem() const {
    for (auto& i : shown) if (i.path == picked) return i;
    return std::nullopt;
}

std::optional<SoundItem> LibraryModel::step (int by) {
    if (shown.empty()) return std::nullopt;
    int at = -1;
    for (size_t i = 0; i < shown.size(); ++i) if (shown[i].path == picked) at = (int) i;
    if (at < 0) at = by > 0 ? -1 : (int) shown.size();
    const int n = std::clamp (at + by, 0, (int) shown.size() - 1);
    picked = shown[(size_t) n].path;
    changed();
    return shown[(size_t) n];
}

bool LibraryModel::autoplay() { return store.settings().flag ("libraryAutoplay", true); }
void LibraryModel::setAutoplay (bool on) { store.settings().set ("libraryAutoplay", on); changed(); }

void LibraryModel::changed() {
    auto copy = listeners;
    for (auto& [t, f] : copy) if (f) f();
}

// MARK: - The left column (places) and the docked filters

/// Side: what kind of sound, then where it is kept. Docked: the search, the folders, and chips for shape, tone,
/// length and folder.
class LibraryView::Column : public visage::Frame {
public:
    explicit Column (LibraryView& v) : view (v) {}
    LibraryView& view;
    struct Hit { float x, y, w, h; std::function<void (visage::Point)> act; std::string hint, key; };
    std::vector<Hit> hits;
    std::string over;
    float contentHeight = 0;

    void draw (visage::Canvas& c) override { hits.clear(); if (view.docked) drawFilters (c); else drawPlaces (c); }

    void heading (visage::Canvas& c, const std::string& s, float& y) {
        drawTracked (c, upper (s), 9.5f, 0.6f, ink (0.34f), 12, y, width() - 12, 20);
        y += 20;
    }

    void row (visage::Canvas& c, float& y, const std::string& key, const std::string& title, bool on, const std::string& about,
              std::function<void (visage::Canvas&, visage::Color, float, float)> icon, std::function<void()> act) {
        const float x = 6, w = width() - 12, h = 24;
        if (on || over == key) {
            c.setColor (on ? accent (0.26f) : vc (Theme::raised()));
            c.roundedRectangle (x, y, w, h, 5);
        }
        auto col = on ? white (1) : vc (Theme::secondary());
        icon (c, col, x + 6, y + 6);
        say (c, title, 11.5f, on, col, x + 6 + 16 + 6, y, w - 34, h);
        hits.push_back ({ x, y, w, h, [act] (visage::Point) { act(); }, about, key });
        y += h + 1;
    }

    void drawPlaces (visage::Canvas& c) {
        auto& v = view;
        float y = 8;
        heading (c, "Shape", y);
        auto glyphOf = [] (std::optional<SoundItem::Shape> s) {
            return [s] (visage::Canvas& c, visage::Color col, float x, float y) { LibraryDraw::glyph (c, s, col, x, y, 16, 12); };
        };
        row (c, y, "shape", "All", ! v.shape, "Every shape", glyphOf ({}), [&v] { v.shape.reset(); v.refresh(); });
        for (auto s : SoundItem::allShapes())
            row (c, y, "shape-" + SoundItem::toString (s), SoundItem::title (s), v.shape == s, SoundItem::about (s), glyphOf (s),
                 [&v, s] { if (v.shape == s) v.shape.reset(); else v.shape = s; v.refresh(); });
        y += 10;
        heading (c, "Places", y);
        auto tray = [] (visage::Canvas& c, visage::Color col, float x, float y) {
            c.setColor (col);
            c.roundedRectangleBorder (x + 2, y + 1, 12, 10, 2, 1.1f);
            c.rectangle (x + 2, y + 6, 12, 1.1f);
        };
        auto folderIcon = [] (visage::Canvas& c, visage::Color col, float x, float y) {
            c.setColor (col);
            c.roundedRectangleBorder (x + 2, y + 2, 12, 9, 2, 1.1f);
            c.rectangle (x + 2, y + 1, 5, 2);
        };
        row (c, y, "folder", "All", ! v.folder, "Every folder in the library", tray, [&v] { v.folder.reset(); v.refresh(); });
        for (auto& f : folderNames (v.model.library))
            row (c, y, "folder-" + f, f, v.folder == f, "Only the sounds in " + f, folderIcon,
                 [&v, f] { if (v.folder == f) v.folder.reset(); else v.folder = f; v.refresh(); });
        // Folders...: add a folder, look again, or take one out.
        const float fy = y;
        tl::Icon::draw (c, tl::Icon::plus, 12 + 3, fy + 7, 10, vc (Theme::secondary()));
        say (c, "Folders\xe2\x80\xa6", 11.5f, false, vc (Theme::secondary()), 12 + 22, fy, width() - 40, 24);
        hits.push_back ({ 6, fy, width() - 12, 24, [this] (visage::Point p) { view.folderMenu (this, p); },
                          "Add a folder of sounds, look again for new ones, or take a folder out of the library", "folders" });
        y += 24 + 8;
        contentHeight = y;
    }

    /// One row of chips with its title on the left, as on the Mac (chips()). Wraps when it runs out of width.
    void chips (visage::Canvas& c, float& y, const std::string& title, const std::vector<std::tuple<std::string, bool, std::function<void()>>>& options) {
        drawText (c, title, 11, false, ink (0.34f), 14, y, 44, 24);
        float x = 14 + 44 + 5;
        for (auto& [name, on, act] : options) {
            const float w = std::ceil (textWidth (name, 11.5f, on)) + 20;
            if (x + w > width() - 14 && x > 14 + 49) { x = 14 + 49; y += 24 + 5; }
            c.setColor (on ? accent (0.32f) : white (0.06f));
            c.roundedRectangle (x, y, w, 24, 12);
            drawText (c, name, 11.5f, on, on ? white (1) : vc (Theme::secondary()), x, y, w, 24, visage::Font::kCenter);
            auto a = act;
            hits.push_back ({ x, y, w, 24, [a, this] (visage::Point) { a(); view.refresh(); }, {}, {} });
            x += w + 5;
        }
        y += 24 + 10;
    }

    void drawFilters (visage::Canvas& c) {
        auto& v = view;
        // The search field (the editor sits on it) and the Folders pill beside it.
        c.setColor (vc (Theme::raised()));
        c.roundedRectangle (14, 14, width() - 28 - 92, 30, 8);
        float y = 14 + 30 + 10;
        using O = std::vector<std::tuple<std::string, bool, std::function<void()>>>;
        O shapes { { "Any", ! v.shape, [&v] { v.shape.reset(); } } };
        for (auto s : SoundItem::allShapes()) shapes.push_back ({ SoundItem::title (s), v.shape == s, [&v, s] { v.shape = s; } });
        chips (c, y, "Shape", shapes);
        O tones { { "Any", ! v.tone, [&v] { v.tone.reset(); } } };
        for (auto t : { SoundItem::Tone::low, SoundItem::Tone::mid, SoundItem::Tone::bright })
            tones.push_back ({ SoundItem::title (t), v.tone == t, [&v, t] { v.tone = t; } });
        chips (c, y, "Tone", tones);
        O lengths { { "Any", v.length == 0, [&v] { v.length = 0; } } };
        for (int l = 1; l <= 3; ++l) lengths.push_back ({ lengthTitle (l), v.length == l, [&v, l] { v.length = l; } });
        chips (c, y, "Length", lengths);
        auto folders = folderNames (v.model.library);
        if (folders.size() > 1) {
            O fo { { "All", ! v.folder, [&v] { v.folder.reset(); } } };
            for (auto& f : folders) fo.push_back ({ f, v.folder == f, [&v, f] { v.folder = f; } });
            chips (c, y, "Folder", fo);
        }
        if (v.like) {
            const std::string s = "Sounds shaped like " + v.like->name + ", closest first";
            const float w = textWidth (s, 11.5f);
            drawText (c, s, 11.5f, false, accent (1), 14, y, w, 20);
            drawText (c, "Clear", 11.5f, true, accent (1), 14 + w + 6, y, 40, 20);
            hits.push_back ({ 14 + w + 6, y, 40, 20, [&v] (visage::Point) { v.like.reset(); v.refresh(); }, {}, {} });
            y += 28;
        }
        contentHeight = y + 4;
    }

    const Hit* hitAt (visage::Point p) const {
        for (auto& h : hits) if (p.x >= h.x && p.x < h.x + h.w && p.y >= h.y && p.y < h.y + h.h) return &h;
        return nullptr;
    }
    void mouseDown (const visage::MouseEvent& e) override {
        view.requestKeyboardFocus();
        if (auto* h = hitAt (e.position)) { auto act = h->act; act (e.position); }
    }
    void mouseMove (const visage::MouseEvent& e) override {
        auto* h = hitAt (e.position);
        std::string key = h ? h->key : std::string();
        if (h && ! h->hint.empty()) Hints::shared().set (h->hint);
        if (key != over) { over = key; redraw(); }
    }
    void mouseExit (const visage::MouseEvent&) override { if (! over.empty()) { over.clear(); redraw(); } }
};

// MARK: - The list of sounds

class LibraryView::List : public visage::Frame {
public:
    List (LibraryView& v, ScrollView& s) : view (v), scroll (s) {}
    LibraryView& view;
    ScrollView& scroll;
    int over = -1, pressed = -1;
    bool dragging = false;
    visage::Point downAt;

    bool compact() const { return ! view.docked; }
    float step() const { return compact() ? 26.0f : 44.0f; }
    float rowH() const { return compact() ? 25.0f : 40.0f; }
    float padX() const { return compact() ? 6.0f : 12.0f; }
    float padY() const { return compact() ? 4.0f : 10.0f; }
    float fullHeight() const { return padY() * 2 + step() * (float) view.found.size(); }

    int indexAt (float y) const {
        const float r = (y - padY()) / step();
        const int i = (int) std::floor (r);
        if (i < 0 || i >= (int) view.found.size() || r - (float) i > rowH() / step()) return -1;
        return i;
    }

    void draw (visage::Canvas& c) override {
        const float top = scroll.scrollY(), bottom = top + scroll.height();
        const int first = std::max (0, (int) ((top - padY()) / step()) - 1);
        for (int i = first; i < (int) view.found.size(); ++i) {
            const float y = padY() + step() * (float) i;
            if (y > bottom) break;
            auto& item = view.found[(size_t) i];
            if (compact()) slim (c, item, y, i); else wide (c, item, y, i);
        }
    }

    /// One line in the browser: the sound's outline, its name, its length.
    void slim (visage::Canvas& c, const SoundItem& item, float y, int i) {
        const bool picked = view.model.picked == item.path, playing = view.model.auditionPath == item.path;
        const float x = padX(), w = width() - padX() * 2, h = rowH();
        if (picked || over == i) {
            c.setColor (picked ? accent (0.22f) : vc (Theme::raised()));
            c.roundedRectangle (x, y, w, h, 5);
        }
        if (playing) tl::Icon::draw (c, tl::Icon::waveform, x + 7 + 5, y + 6, 13, accent (1));
        else LibraryDraw::envelope (c, item.envelope, accent (picked ? 0.9f : 0.5f), x + 7, y + 6, 22, 13);
        // From the right: the length, then small chips for tone, shape and note, each one switchable.
        float right = x + w - 7;
        if (showDetail ("browserLength", true)) {
            const auto len = shortTime (item.duration);
            const float lw = std::max (34.0f, std::ceil (textWidth (len, 10.5f)) + 2);
            drawText (c, len, 10.5f, false, ink (0.34f), right - lw, y, lw, h, visage::Font::kRight);
            right -= lw + 5;
        }
        auto chip = [&] (const std::string& t) {
            const float cw = std::ceil (textWidth (t, 9.5f, true)) + 10;
            right -= cw;
            c.setColor (white (0.07f));
            c.roundedRectangle (right, y + (h - 16) / 2, cw, 16, 8);
            drawText (c, t, 9.5f, true, vc (Theme::secondary()), right, y + (h - 16) / 2, cw, 16, visage::Font::kCenter);
            right -= 5;
        };
        if (showDetail ("browserTone", true)) chip (SoundItem::title (item.tone));
        if (showDetail ("browserShape", false)) chip (SoundItem::title (item.shape));
        if (showDetail ("browserNote", true) && item.note) chip (*item.note);
        const float nx = x + 7 + 22 + 5;
        say (c, item.name, 12, picked, picked ? white (1) : ink (0.86f), nx, y, std::max (10.0f, right - 4 - nx), h);
    }

    void tag (visage::Canvas& c, const std::string& s, float& right, float y) {
        const float w = std::ceil (textWidth (s, 10.5f, true)) + 14;
        right -= w;
        c.setColor (white (0.07f));
        c.roundedRectangle (right, y, w, 19, 9.5f);
        drawText (c, s, 10.5f, true, vc (Theme::secondary()), right, y, w, 19, visage::Font::kCenter);
        right -= 10;
    }

    void wide (visage::Canvas& c, const SoundItem& item, float y, int) {
        const bool picked = view.model.picked == item.path, playing = view.model.auditionPath == item.path;
        const float x = padX(), w = width() - padX() * 2, h = rowH();
        c.setColor (picked ? accent (0.14f) : vc (Theme::raised()));
        c.roundedRectangle (x, y, w, h, 8);
        float cx = x + 10;
        c.setColor (playing ? accent (0.4f) : white (0.09f));
        c.circle (cx, y + 8, 24);
        Icons::draw (c, playing ? Icon::pause : Icon::play, cx + 7, y + 15, 10, 10, white (0.9f));
        cx += 24 + 10;
        LibraryDraw::envelope (c, item.envelope, accent (picked ? 0.9f : 0.55f), cx, y + 9, 84, 22);
        cx += 84 + 10;
        // From the right: the plus, the length, the tags.
        float right = x + w - 10;
        right -= 22;
        c.setColor (white (0.08f));
        c.circle (right, y + 9, 22);
        tl::Icon::draw (c, tl::Icon::plus, right + 6, y + 15, 10, vc (Theme::secondary()));
        right -= 10 + 52;
        drawText (c, shortTime (item.duration), 11, false, vc (Theme::secondary()), right, y, 52, h, visage::Font::kRight);
        right -= 10;
        tag (c, SoundItem::title (item.tone), right, y + 10.5f);
        tag (c, SoundItem::title (item.shape), right, y + 10.5f);
        if (item.note) tag (c, *item.note, right, y + 10.5f);
        const float nw = std::max (20.0f, right - 6 - cx);
        say (c, item.name, 12.5f, true, ink (1), cx, y + 4, nw, 17);
        say (c, item.folder, 10.5f, false, ink (0.34f), cx, y + 20, nw, 15);
    }

    std::string hintFor (const SoundItem& item) const {
        return item.name + dot + item.folder + dot + SoundItem::title (item.shape) + ", " + SoundItem::title (item.tone)
               + ". Click to hear it, drag it onto a track, or double-click to place it at the playhead.";
    }

    void mouseMove (const visage::MouseEvent& e) override {
        const int i = indexAt (e.position.y);
        if (i >= 0) Hints::shared().set (! compact() && e.position.x > width() - padX() - 10 - 22 ? "Place at the playhead, on the selected track" : hintFor (view.found[(size_t) i]));
        if (i != over) { over = i; redraw(); }
    }
    void mouseExit (const visage::MouseEvent&) override { if (over != -1) { over = -1; redraw(); } }

    void mouseDown (const visage::MouseEvent& e) override {
        view.requestKeyboardFocus();
        pressed = indexAt (e.position.y);
        dragging = false;
        downAt = e.position;
        if (pressed < 0) return;
        auto item = view.found[(size_t) pressed];
        if (e.isRightButton()) { view.soundMenu (item, this, e.position); pressed = -1; return; }
        if (e.repeatClickCount() == 2) { view.place (item); pressed = -1; return; }
        if (! compact() && e.position.x > width() - padX() - 10 - 22) { view.place (item); pressed = -1; return; }
        view.click (item);
    }

    void mouseDrag (const visage::MouseEvent& e) override {
        if (pressed < 0) return;
        if (! dragging && std::hypot (e.position.x - downAt.x, e.position.y - downAt.y) > 4) {
            dragging = true;
            if (auto* t = view.timeline ? view.timeline() : nullptr) t->dragSound (view.found[(size_t) pressed].path);
            setCursorStyle (visage::MouseCursor::Dragging);
        }
    }

    void mouseUp (const visage::MouseEvent&) override {
        if (dragging && pressed >= 0 && pressed < (int) view.found.size()) {
            if (auto* t = view.timeline ? view.timeline() : nullptr) t->dropSound (view.found[(size_t) pressed].path);
            setCursorStyle (visage::MouseCursor::Arrow);
        }
        dragging = false;
        pressed = -1;
    }
};

// MARK: - The view

LibraryView::LibraryView (Store& s, bool dock, std::function<TimelineView*()> tl)
    : store (s), model (LibraryModel::shared (s)), docked (dock), timeline (std::move (tl)) {
    setAcceptsKeystrokes (true);
    search = std::make_unique<visage::TextEditor>();
    search->setTextFieldEntry();
    search->setFont (uiFont (docked ? 13.0f : 12.5f));
    search->setDefaultText (docked ? "Search by name, folder or note" : "Search sounds");
    search->setBackgroundRounding (0);
    search->setMargin (0, 0);
    search->setPalette (&tl::timelinePalette());
    search->onTextChange() += [this] { text = search->text().toUtf8(); refresh(); };
    search->onEscapeKey() += [this] { if (! text.empty()) { search->setText (""); text.clear(); refresh(); } };

    column = std::make_unique<Column> (*this);
    list = std::make_unique<List> (*this, listScroll);
    columnScroll.setContent (column.get());
    listScroll.setContent (list.get());
    listScroll.onScroll = [this] { list->redraw(); };
    addChild (&columnScroll);
    addChild (&listScroll);
    if (docked) column->addChild (search.get()); else addChild (search.get());

    hide.onClick = [this] { store.browser = false; store.changed(); };
    hide.setPressScale (0.9f);
    hide.setColour (vc (Theme::secondary()));
    Hints::attach (hide, "Hide the library (Ctrl+Alt+L)");
    play.onClick = [this] { if (auto i = model.pickedItem()) model.audition (i->path); };
    play.setPressScale (0.9f);
    Hints::attach (play, "Play or stop the chosen sound (Space)");
    ears.onClick = [this] { model.setAutoplay (! model.autoplay()); };
    ears.setPressScale (0.9f);
    Hints::attach (ears, [this] {
        return std::string (model.autoplay() ? "Sounds play as you move through them. Click to keep them quiet until you press Space."
                                             : "Sounds stay quiet until you press Space. Click to hear each one as you move.");
    });
    openFolder.onClick = [] { Platform::openPath (Library::home()); };
    addFolder.onClick = [this] { addFolderAsking(); };
    stop.onClick = [this] { model.stopAudition(); };
    stop.setIcon (Icon::pause);
    for (visage::Frame* f : std::initializer_list<visage::Frame*> { &hide, &play, &ears, &openFolder, &addFolder, &stop }) addChild (f);
    if (docked) { hide.setVisible (false); play.setVisible (false); ears.setVisible (false); }
    else stop.setVisible (false);

    token = model.listen ([this] { refresh(); });
    storeToken = store.listen ([this] { redraw(); });
    model.start();
    refresh();
}

LibraryView::~LibraryView() {
    model.unlisten (token);
    store.unlisten (storeToken);
}

void LibraryView::visibilityChanged() {
    // Gone from the window: what it was playing stops (onDisappear).
    if (! isVisible()) model.stopAudition();
}

std::vector<SoundItem> LibraryView::results() const {
    double lo = 0, hi = std::numeric_limits<double>::infinity();
    if (length == 1) hi = 0.5; else if (length == 2) { lo = 0.5; hi = 3; } else if (length == 3) lo = 3;
    auto r = model.library.find (text, shape, tone, lo, hi, folder, like ? &*like : nullptr);
    if (r.size() > most) r.resize (most);
    return r;
}

void LibraryView::refresh() {
    found = results();
    model.shown = found;
    const bool empty = model.library.items.empty() && ! model.scanning;
    openFolder.setVisible (empty);
    addFolder.setVisible (empty);
    if (docked) stop.setVisible (! model.auditionPath.empty());
    auto picked = model.pickedItem();
    const bool playing = picked && model.auditionPath == picked->path;
    play.setIcon (playing ? Icon::pause : Icon::play);
    play.setDisc (playing ? accent (0.4f) : white (0.09f));
    play.setEnabled (picked.has_value());
    ears.setColour (model.autoplay() ? vc (Theme::accent()) : vc (Theme::tertiary()));
    hide.setColour (vc (Theme::secondary()));
    layoutParts();
    // Keep the picked sound in view (scrollTo on the Mac).
    for (size_t i = 0; i < found.size(); ++i)
        if (found[i].path == model.picked) {
            const float y = list->padY() + list->step() * (float) i, h = listScroll.height();
            if (y < listScroll.scrollY()) listScroll.scrollTo (0, y - list->padY());
            else if (y + list->rowH() > listScroll.scrollY() + h) listScroll.scrollTo (0, y + list->rowH() + list->padY() - h);
            break;
        }
    column->redraw();
    list->redraw();
    redraw();
}

void LibraryView::layoutParts() {
    const float W = width(), H = height();
    if (W < 1 || H < 1) return;
    const bool empty = model.library.items.empty() && ! model.scanning;
    if (docked) {
        const float cw = std::min (400.0f, W * 0.45f), footer = 34;
        columnScroll.setBounds (0, 0, cw, H - footer - 1);
        column->setBounds (0, 0, cw, std::max (H - footer - 1, column->contentHeight));
        columnScroll.setContentSize (cw, std::max (column->contentHeight, 1.0f));
        search->setBounds (14 + 10 + 18, 14, cw - 28 - 92 - 28, 30);
        listScroll.setBounds (cw + 1, 0, W - cw - 1, H - footer - 1);
        list->setBounds (0, 0, W - cw - 1, std::max (list->fullHeight(), H - footer - 1));
        listScroll.setContentSize (W - cw - 1, list->fullHeight());
        stop.setBounds (std::min (W - 200.0f, 16 + textWidth (statusText(), 11.5f) + 10), H - footer + 4, stop.idealWidth(), 26);
        const float ly = (H - footer) / 2 - 20;
        openFolder.setBounds (cw + (W - cw) / 2 - 170, ly + 90, 190, PillButton::kHeight);
        addFolder.setBounds (cw + (W - cw) / 2 + 30, ly + 90, 130, PillButton::kHeight);
    } else {
        const float top = 41, preview = 58, colW = 136;
        search->setBounds (10 + 8 + 19, 7, W - 20 - 32 - 8 - 19 - 8, 26);
        hide.setBounds (W - 10 - 26, 7, 26, 26);
        const float bodyH = std::max (0.0f, H - top - preview - 1);
        columnScroll.setBounds (0, top, colW, bodyH);
        column->setBounds (0, 0, colW, std::max (bodyH, column->contentHeight));
        columnScroll.setContentSize (colW, std::max (column->contentHeight, 1.0f));
        const float barH = 30.0f + (like ? 20.0f : 0.0f);
        listScroll.setBounds (colW + 1, top + barH, W - colW - 1, std::max (0.0f, bodyH - barH));
        list->setBounds (0, 0, W - colW - 1, std::max (list->fullHeight(), bodyH - barH));
        listScroll.setContentSize (W - colW - 1, list->fullHeight());
        const float py = H - preview;
        play.setBounds (10, py + 15, 28, 28);
        ears.setBounds (W - 10 - 26, py + 16, 26, 26);
        // The empty library: its two buttons stacked in the list's place.
        const float lx = colW + 1 + 12, lw = W - colW - 1 - 24, my = top + barH + bodyH / 2 + 30;
        openFolder.setBounds (lx + lw / 2 - 90, my, 180, PillButton::kHeight);
        addFolder.setBounds (lx + lw / 2 - 65, my + PillButton::kHeight + 6, 130, PillButton::kHeight);
    }
    listScroll.setVisible (! empty && ! found.empty());
}

void LibraryView::resized() { layoutParts(); }

std::string LibraryView::statusText() const {
    if (model.scanning) return model.progress;
    return std::to_string (found.size()) + " of " + std::to_string (model.library.items.size()) + " sounds" + (found.size() >= most ? ", first 600 shown" : "");
}

void LibraryView::draw (visage::Canvas& c) {
    hits.clear();
    const float W = width(), H = height();
    const auto line = vc (Theme::line());
    const bool empty = model.library.items.empty() && ! model.scanning;
    if (docked) {
        const float cw = std::min (400.0f, W * 0.45f), footer = 34;
        c.setColor (line);
        c.rectangle (cw, 0, 1, H - footer - 1);
        c.rectangle (0, H - footer - 1, W, 1);
        drawText (c, statusText(), 11.5f, false, vc (Theme::secondary()), 16, H - footer, W / 2, footer);
        const std::string keys = std::string ("\xe2\x86\x91 \xe2\x86\x93 move") + dot + "Space plays or stops" + dot + "Return places" + dot + "drag onto a track";
        drawText (c, keys, 11.5f, false, vc (Theme::tertiary()), W / 2, H - footer, W / 2 - 16, footer, visage::Font::kRight);
        // The search glass, and the Folders pill beside it (drawn here, over the column's top).
        c.setColor (vc (Theme::raised()));
        c.roundedRectangle (14, 14, cw - 28 - 92, 30, 15);
        c.setColor (vc (Theme::tertiary()));
        c.ring (24, 19.5f, 10, 1.5f);
        c.segment (24 + 8.4f, 19.5f + 8.4f, 24 + 11.5f, 19.5f + 11.5f, 1.5f, true);
        const float fx = cw - 14 - 84;
        c.setColor (vc (Theme::raised()));
        c.roundedRectangle (fx, 14, 84, 30, 15);
        drawText (c, "Folders", 12, true, white (0.88f), fx, 14, 84, 30, visage::Font::kCenter);
        hits.push_back ({ fx, 14, 84, 30, [this, fx] { folderMenu (this, { fx, 44 }); }, "Add a folder of sounds, look again, or take one out" });
        const float lx = cw + 1;
        if (empty) {
            const float my = (H - footer) / 2 - 20;
            drawText (c, "No sounds yet", 15, true, ink (1), lx, my, W - lx, 22, visage::Font::kCenter);
            auto lines = wrapText ("Put sound files in the folder below, or add a folder you already have. Each sound is measured once, so you can find it by its shape, tone, length and pitch.", 12.5f, 380);
            float ty = my + 28;
            for (auto& l : lines) { drawText (c, l, 12.5f, false, vc (Theme::secondary()), lx, ty, W - lx, 17, visage::Font::kCenter); ty += 17; }
        } else if (found.empty() && ! model.scanning) {
            const float my = (H - footer) / 2 - 20;
            drawText (c, "Nothing matches", 14, true, ink (1), lx, my, W - lx, 20, visage::Font::kCenter);
            drawText (c, "Loosen the shape, tone or length, or clear the search.", 12, false, vc (Theme::secondary()), lx, my + 24, W - lx, 18, visage::Font::kCenter);
        }
        return;
    }

    // Down the left side: the search across the top.
    const float colW = 136, top = 41, preview = 58;
    c.setColor (vc (Theme::raised()));
    c.roundedRectangle (10, 7, W - 20 - 32, 26, 7);
    // A magnifying glass, drawn: a ring and a handle.
    c.setColor (vc (Theme::tertiary()));
    c.ring (18, 14, 9, 1.4f);
    c.segment (18 + 7.6f, 14 + 7.6f, 18 + 10.5f, 14 + 10.5f, 1.4f, true);
    c.setColor (line);
    c.rectangle (0, top - 1, W, 1);
    c.rectangle (colW, top, 1, H - top - preview - 1);
    c.rectangle (0, H - preview - 1, W, 1);
    drawBar (c, top);
    const float lx = colW + 1, ly = top + 30, lh = H - preview - 1 - ly;
    if (empty) {
        float y = ly + lh / 2 - 70;
        tl::Icon::draw (c, tl::Icon::waveform, lx + (W - lx) / 2 - 15, y, 30, ink (0.34f));
        y += 40;
        drawText (c, "No sounds yet", 15, true, ink (1), lx, y, W - lx, 20, visage::Font::kCenter);
        y += 24;
        for (auto& l : wrapText ("Put sound files in the folder below, or add a folder you already have. Each sound is measured once, so you can find it by its shape, tone, length and pitch.", 11.5f, W - lx - 24)) {
            drawText (c, l, 11.5f, false, vc (Theme::secondary()), lx, y, W - lx, 15, visage::Font::kCenter);
            y += 15;
        }
    } else if (found.empty() && ! model.scanning) {
        drawText (c, "Nothing matches", 14, true, ink (1), lx, ly + lh / 2 - 22, W - lx, 20, visage::Font::kCenter);
        float y = ly + lh / 2 + 2;
        for (auto& l : wrapText ("Loosen the shape, tone or length, or clear the search.", 12, W - lx - 24)) {
            drawText (c, l, 12, false, vc (Theme::secondary()), lx, y, W - lx, 16, visage::Font::kCenter);
            y += 16;
        }
    }
    drawPreview (c, H - preview);
}

void LibraryView::drawBar (visage::Canvas& c, float top) {
    const float x0 = 136 + 1 + 8, W = width();
    float x = x0;
    auto capsule = [&] (const std::string& title, std::optional<std::string> value, std::function<void (visage::Point)> open) {
        const std::string s = value.value_or (title);
        const float w = std::ceil (textWidth (s, 11, value.has_value())) + 16 + 10;
        const float y = top + 5;
        c.setColor (value ? accent (0.32f) : white (0.06f));
        c.roundedRectangle (x, y, w, 20, 10);
        auto col = value ? white (1) : vc (Theme::secondary());
        drawText (c, s, 11, value.has_value(), col, x + 8, y, w - 16 - 7, 20);
        tl::Icon::draw (c, tl::Icon::chevron, x + w - 8 - 7, y + 6.5f, 7, col);
        const float hx = x;
        hits.push_back ({ hx, y, w, 20, [open, hx, y] { open ({ hx, y + 22 }); }, {} });
        x += w + 6;
    };
    capsule ("Tone", tone ? std::optional<std::string> (SoundItem::title (*tone)) : std::nullopt, [this] (visage::Point p) {
        std::vector<std::pair<std::string, std::function<void()>>> o { { "Any tone", [this] { tone.reset(); } } };
        for (auto t : { SoundItem::Tone::low, SoundItem::Tone::mid, SoundItem::Tone::bright }) o.push_back ({ SoundItem::title (t), [this, t] { tone = t; } });
        pick ("Tone", {}, o, p);
    });
    capsule ("Length", length ? std::optional<std::string> (lengthTitle (length)) : std::nullopt, [this] (visage::Point p) {
        std::vector<std::pair<std::string, std::function<void()>>> o { { "Any length", [this] { length = 0; } } };
        for (int l = 1; l <= 3; ++l) o.push_back ({ lengthTitle (l), [this, l] { length = l; } });
        pick ("Length", {}, o, p);
    });
    // The list menu: what is shown beside each sound. Three even lines, the same on both sides, so it sits centred.
    {
        const float y = top + 5, w = 28;
        c.setColor (white (0.06f));
        c.roundedRectangle (x, y, w, 20, 10);
        c.setColor (vc (Theme::secondary()));
        for (int i = -1; i <= 1; ++i) c.roundedRectangle (x + w / 2 - 5, y + 10 + (float) i * 3.5f - 0.6f, 10, 1.2f, 0.6f);
        const float hx = x;
        hits.push_back ({ hx, y, w, 20, [this, hx, y] {
            tl::Menu m;
            auto toggle = [this, &m] (const char* name, const char* key, bool fallback) {
                const bool on = showDetail (key, fallback);
                m.item (name, [this, key, on] {
                    if (auto* p = Look::settings()) { p->set (key, ! on); p->save(); }
                    refresh();
                }, true, on);
            };
            toggle ("Note", "browserNote", true);
            toggle ("Shape", "browserShape", false);
            toggle ("Tone", "browserTone", true);
            toggle ("Length", "browserLength", true);
            m.show (this, { hx, y + 22 });
        }, "Choose what is shown beside each sound: its note, shape, tone and length" });
        x += w + 6;
    }
    const std::string count = model.scanning ? model.progress : std::to_string (found.size()) + (found.size() >= most ? "+" : "");
    drawText (c, count, 10.5f, false, vc (Theme::tertiary()), x, top, W - 8 - x, 30, visage::Font::kRight);
    if (like) {
        const float y = top + 30;
        say (c, "Shaped like " + like->name, 11, false, accent (1), x0 + 2, y, W - x0 - 60, 16);
        drawText (c, "Clear", 11, true, accent (1), W - 10 - 36, y, 36, 16, visage::Font::kRight);
        hits.push_back ({ W - 10 - 40, y, 40, 16, [this] { like.reset(); refresh(); }, {} });
    }
}

void LibraryView::drawPreview (visage::Canvas& c, float y) {
    const float W = width();
    const float x = 10 + 28 + 8, w = W - x - 8 - 26 - 10;
    auto item = model.pickedItem();
    if (item) {
        const bool playing = model.auditionPath == item->path;
        LibraryDraw::envelope (c, item->envelope, accent (playing ? 0.95f : 0.6f), x, y + 9, w, 20);
        std::string s = item->name + dot + SoundItem::title (item->shape) + dot + SoundItem::title (item->tone);
        if (item->note) s += dot + *item->note;
        s += dot + shortTime (item->duration);
        say (c, s, 10.5f, false, vc (Theme::secondary()), x, y + 32, w, 15);
    } else {
        drawText (c, "Click a sound to hear it", 11.5f, true, vc (Theme::secondary()), x, y + 12, w, 16);
        say (c, std::string ("\xe2\x86\x91 \xe2\x86\x93 move") + dot + "Return places" + dot + "or drag onto a track", 10.5f, false, vc (Theme::tertiary()), x, y + 30, w, 15);
    }
}

void LibraryView::pick (const std::string&, std::optional<std::string>, std::vector<std::pair<std::string, std::function<void()>>> options, visage::Point at) {
    tl::Menu m;
    for (auto& [name, act] : options) {
        auto a = act;
        m.item (name, [this, a] { a(); refresh(); });
    }
    m.show (this, at);
}

void LibraryView::mouseDown (const visage::MouseEvent& e) {
    requestKeyboardFocus();
    for (auto& h : hits)
        if (e.position.x >= h.x && e.position.x < h.x + h.w && e.position.y >= h.y && e.position.y < h.y + h.h) { auto a = h.act; a(); return; }
}

void LibraryView::mouseMove (const visage::MouseEvent& e) {
    for (auto& h : hits)
        if (! h.hint.empty() && e.position.x >= h.x && e.position.x < h.x + h.w && e.position.y >= h.y && e.position.y < h.y + h.h) { Hints::shared().set (h.hint); return; }
}

void LibraryView::mouseExit (const visage::MouseEvent&) {}

bool LibraryView::keyPress (const visage::KeyEvent& k) {
    using K = visage::KeyCode;
    if (k.isMainModifier() || k.isAltDown()) return false;
    const auto key = k.keyCode();
    if ((key == K::Up || key == K::Down) && ! model.shown.empty()) {
        if (auto item = model.step (key == K::Down ? 1 : -1)) {
            if (model.autoplay()) model.audition (item->path, true); else model.stopAudition();
        }
        return true;
    }
    if (key == K::Space) {
        if (! model.auditionPath.empty()) { model.stopAudition(); return true; }
        if (auto item = model.pickedItem()) { model.audition (item->path, true); return true; }
        return false;
    }
    if (key == K::Return) {
        if (auto item = model.pickedItem()) { place (*item); return true; }
        return false;
    }
    if (key == K::Escape && ! model.auditionPath.empty()) { model.stopAudition(); return true; }
    return false;
}

void LibraryView::click (const SoundItem& item) {
    model.picked = item.path;
    model.audition (item.path);
    model.changed();
}

void LibraryView::place (const SoundItem& item) { Sessions::place (store, item.file(), item.name); }

void LibraryView::addFolderAsking() {
    if (auto f = Platform::chooseFolder ("Choose a folder of sounds to add to the library.", Library::home())) model.addFolder (*f);
}

void LibraryView::folderMenu (visage::Frame* from, visage::Point at) {
    tl::Menu m;
    m.item ("Add a Folder of Sounds\xe2\x80\xa6", [this] { addFolderAsking(); });
    m.item ("Look Again for New Sounds", [this] { model.scan(); }, ! model.scanning);
    if (docked) m.item ("Play Sounds as I Move Through Them", [this] { model.setAutoplay (! model.autoplay()); }, true, model.autoplay());
    m.separator();
    for (auto& f : model.library.folders) {
        tl::Menu sub;
        sub.item ("Show in Explorer", [f] { Platform::showInExplorer (f); });
        sub.item ("Remove from the Library", [this, f] { model.removeFolder (f); });
        m.sub (utf8 (f.filename()), std::move (sub));
    }
    m.show (from, at);
}

void LibraryView::soundMenu (const SoundItem& item, visage::Frame* from, visage::Point at) {
    tl::Menu m;
    m.item ("Place at the Playhead", [this, item] { place (item); });
    m.item ("Find Sounds Shaped Like This", [this, item] { like = item; refresh(); });
    m.item ("Show in Explorer", [item] { Platform::showInExplorer (item.file()); });
    m.show (from, at);
}

} // namespace mt
