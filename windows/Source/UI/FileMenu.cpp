#include "FileMenu.h"
#include "Sessions.h"
#include "StoreEdits.h"
#include "Platform.h"
#include "UI/Theme.h"
#include "UI/Timeline/TimelineDraw.h"
#include "UI/Timeline/TimelineEdits.h"
#include "UI/Sheets/Sheet.h"

namespace mt::FileMenu {

namespace {

/// The track sound comes in on: the selected one, the track of the selected clip, else the first FX track (made if
/// there is none).
Uuid targetTrack (Store& s) {
    if (s.selection.kind == Selection::Kind::track && s.project.trackIndex (s.selection.id) >= 0) return s.selection.id;
    if (s.selection.kind == Selection::Kind::clip)
        if (auto l = s.project.locateClip (s.selection.id)) return s.project.tracks[(size_t) l->first].id;
    for (auto& t : s.project.tracks) if (t.kind == TrackKind::fx) return t.id;
    return tl::addTrack (s, TrackKind::fx);
}

void originalSound (Store& s) {
    Sessions::addOriginalSound (s, [&s] (std::string e) { if (! e.empty()) s.say (e, true); });
}

} // namespace

void show (Store& s, visage::Frame* from, visage::Point at) {
    const char* more = "\xe2\x80\xa6";
    tl::Menu m;
    m.item (std::string ("New Session") + more, [&s] { Sessions::newSessionAsking (s); });
    m.item (std::string ("Open") + more, [&s] { Sessions::openAsking (s); });
    tl::Menu recent;
    auto list = Sessions::recent (s);
    for (auto& p : list) recent.item (utf8 (p.filename()), [&s, p] { Sessions::open (s, p); }, p != s.folder);
    if (! list.empty()) recent.separator();
    recent.item ("Clear Menu", [&s] { Sessions::clearRecent (s); }, ! list.empty());
    m.sub ("Open Recent", std::move (recent));
    m.separator();
    m.item ("Save", [&s] { Sessions::saveNow (s); });
    m.item (std::string ("Save As") + more, [&s] { Sessions::saveAsAsking (s); });
    m.item (std::string ("Rename Session") + more, [&s] { Sessions::renameAsking (s); }, ! s.folder.empty());
    m.item (std::string ("Share Session") + more, [&s] { Sessions::shareAsking (s); }, ! s.folder.empty());
    m.separator();
    m.item (std::string ("Import Video") + more, [&s] { Sessions::importVideoAsking (s); });
    m.item (std::string ("Import Sound") + more, [&s] { Sessions::importAudioAsking (s, targetTrack (s)); });
    tl::Menu film;
    film.item ("As One Track", [&s] { originalSound (s); });
    film.item (std::string ("Voices Only, on a Track") + more, [&s] { if (edits::Hooks::filmVoices) edits::Hooks::filmVoices (s); });
    m.sub ("Use the Film's Own Sound", std::move (film), s.project.video.has_value());
    m.item (std::string ("Export") + more, [&s] { s.showExport = true; s.changed(); });
    m.item (std::string ("Dub Into Other Languages") + more, [] { if (SheetLayer::shown) SheetLayer::shown->open ("dub"); });
    m.item ("Show Session in Explorer", [&s] { Sessions::showSession (s); });
    // The Mac's Session menu items this window has no menu bar for.
    m.separator();
    tl::Menu tint;
    for (auto& t : Theme::tints) {
        const double v = t.value;
        tint.item (t.name, [&s, v] { s.setArrangementTint (v); }, true, std::abs (s.arrangementTint() - v) < 0.01);
    }
    m.sub ("Arrangement Background", std::move (tint));
    m.item ("Playhead Returns to Start on Stop", [&s] { s.setReturnOnStop (! s.returnOnStop); }, true, s.returnOnStop);
    m.show (from, at);
}

bool key (Store& s, const visage::KeyEvent& k) {
    using K = visage::KeyCode;
    if (! k.isMainModifier() || k.isAltDown()) return false;
    const bool shift = k.isShiftDown();
    switch (k.keyCode()) {
        case K::N: if (shift) return false; Sessions::newSessionAsking (s); return true;
        case K::O: if (shift) return false; Sessions::openAsking (s); return true;
        case K::S: if (shift) Sessions::saveAsAsking (s); else Sessions::saveNow (s); return true;
        case K::I: if (shift) return false; Sessions::importVideoAsking (s); return true;
        default: return false;
    }
}

} // namespace mt::FileMenu
