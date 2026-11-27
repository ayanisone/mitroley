#include "Sessions.h"
#include "Platform.h"
#include "Media/Media.h"
#include "Engine/Exporter.h"
#include "UI/Timeline/TimelineEdits.h"
#include <visage/ui.h>
#include <thread>

namespace mt::Sessions {

namespace fs = std::filesystem;

Path folder (Store& s) {
    auto chosen = s.settings().string ("sessionsFolder");
    std::error_code ec;
    if (! chosen.empty() && fs::is_directory (pathFrom (chosen), ec)) return pathFrom (chosen);
    auto u = documentsFolder() / "momolay";
    fs::create_directories (u, ec);
    return u;
}

std::string tidy (const std::string& name) {
    std::string s;
    for (char c : name) s += (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') ? '-' : c;
    s = trim (s);
    return s.empty() ? "Untitled" : s;
}

namespace {

constexpr size_t recentCount = 10;

std::vector<std::string> recentList (Store& s) {
    std::vector<std::string> out;
    for (auto& line : split (s.settings().string ("recentSessions"), '\n')) if (! trim (line).empty()) out.push_back (line);
    return out;
}

void setRecent (Store& s, const std::vector<std::string>& list) {
    std::string joined;
    for (size_t i = 0; i < list.size() && i < recentCount; ++i) { if (i) joined += '\n'; joined += list[i]; }
    s.settings().set ("recentSessions", joined);
    s.settings().save();
}

void remember (Store& s, const Path& f) {
    auto key = utf8 (fs::absolute (f));
    auto list = recentList (s);
    std::erase_if (list, [&] (const std::string& x) { return equalsIgnoringCase (x, key); });
    list.insert (list.begin(), key);
    setRecent (s, list);
}

bool isSession (const Path& f) { std::error_code ec; return fs::exists (f / "project.json", ec); }

/// A folder may be replaced when it holds a session, or nothing at all: never a folder of someone's other files.
bool replaceable (const Path& f) {
    std::error_code ec;
    if (! fs::exists (f, ec)) return true;
    if (isSession (f)) return true;
    return fs::is_directory (f, ec) && fs::is_empty (f, ec);
}

/// The path a dialog gave, as a session folder: the name typed, without an extension the dialog added.
Path asSessionFolder (Path p) {
    auto ext = lower (utf8 (p.extension()));
    if (! ext.empty() && ext != ".mitroley" && ext != ".momolay") p.replace_extension();
    return p;
}

void busy (Store& s, const std::string& what) { s.busy = what; s.changed(); }

} // namespace

bool create (Store& s, const Path& at) {
    if (! replaceable (at)) { s.say ("There is already a folder called " + utf8 (at.filename()) + " there with other files in it. Choose another name.", true); return false; }
    s.save();
    std::error_code ec;
    fs::remove_all (at, ec);
    fs::create_directories (at, ec);
    s.engine().audition ({});
    s.newSession (at);
    s.settings().set ("lastSession", utf8 (at));
    remember (s, at);
    return true;
}

void createNamed (Store& s, const std::string& name) {
    auto base = folder (s);
    auto url = base / pathFrom (name);
    for (int n = 2; fs::exists (url); ++n) url = base / pathFrom (name + " " + std::to_string (n));
    create (s, url);
}

bool open (Store& s, const Path& f) {
    if (! isSession (f)) {
        s.say (lower (utf8 (f.extension())) == ".zip" ? "Unzip the session first, then open the folder it makes."
               : utf8 (f.filename()) + " is not a momolay session, or it arrived incomplete.", true);
        return false;
    }
    s.save();
    s.engine().audition ({});
    if (! s.open (f)) return false;
    remember (s, f);
    return true;
}

std::vector<Path> recent (Store& s) {
    std::vector<Path> out;
    for (auto& r : recentList (s)) if (isSession (pathFrom (r))) out.push_back (pathFrom (r));
    return out;
}

void clearRecent (Store& s) { setRecent (s, {}); s.changed(); }

bool saveAs (Store& s, const Path& to) {
    if (fs::absolute (to) == fs::absolute (s.folder)) { saveNow (s); return true; }
    if (! replaceable (to)) { s.say ("Could not save there: " + utf8 (to.filename()) + " is a folder with other files in it.", true); return false; }
    s.save();
    std::error_code ec;
    fs::remove_all (to, ec);
    fs::copy (s.folder, to, fs::copy_options::recursive, ec);
    if (ec) { s.say ("Could not save there: " + ec.message(), true); return false; }
    if (! open (s, to)) return false;
    auto name = utf8 (to.stem());
    s.mutate ([name] (Project& p) { p.name = name; }, false);
    s.save();
    s.say ("Saved as " + name);
    return true;
}

bool rename (Store& s, const std::string& raw) {
    const auto name = tidy (raw);
    if (name == utf8 (s.folder.stem()) && name == s.project.name) return true;
    s.save();
    auto target = s.folder.parent_path() / pathFrom (name + utf8 (s.folder.extension()));
    if (target != s.folder) {
        std::error_code ec;
        if (fs::exists (target, ec)) { s.say ("There is already a session called " + name + " in that folder.", true); return false; }
        s.engine().stop();
        s.engine().audition ({});
        fs::rename (s.folder, target, ec);
        if (ec) { s.say ("Could not rename: " + ec.message(), true); return false; }
        if (! open (s, target)) return false;
    }
    s.mutate ([name] (Project& p) { p.name = name; }, false);
    s.save();
    return true;
}

// MARK: - The File menu

void newSessionAsking (Store& s) {
    auto url = Platform::chooseSave ("New Session", "Untitled", folder (s));
    if (url) create (s, asSessionFolder (*url));
}

void openAsking (Store& s) {
    auto f = Platform::chooseFolder ("Choose a momolay session", folder (s));
    if (f) open (s, *f);
}

void saveNow (Store& s) { if (s.save()) s.say ("Saved"); }

void saveAsAsking (Store& s) {
    auto url = Platform::chooseSave ("Save Session As", s.project.name, folder (s));
    if (url) saveAs (s, asSessionFolder (*url));
}

void importVideoAsking (Store& s) {
    auto files = Platform::chooseFiles ("Choose the video to put sound to", Platform::videoKinds());
    if (! files.empty()) importVideo (s, files.front(), [&s] (std::string e) { if (! e.empty()) s.say (e, true); });
}

void importAudioAsking (Store& s, const Uuid& track) {
    auto files = Platform::chooseFiles ("Choose sounds to bring in", Platform::audioKinds(), true);
    double t = s.playhead();
    for (auto& f : files) {
        auto id = tl::importAudio (s, f, track, t);
        if (! id) continue;
        if (auto l = s.project.locateClip (*id)) t += s.project.tracks[(size_t) l->first].clips[(size_t) l->second].duration;
        tl::select (s, Selection::of (Selection::Kind::clip, *id));
    }
}

void showSession (Store& s) { Platform::showInExplorer (s.folder); }

// MARK: - Video

std::vector<std::pair<double, double>> frameDifferences (const Path& video) {
    std::vector<std::pair<double, double>> samples;
    Media::VideoReader r (video);
    if (! r.ok()) return samples;
    std::vector<uint8_t> prev;
    for (auto f = r.frameAt (0, 64, 36); ! f.empty(); f = r.next (64, 36)) {
        const size_t px = (size_t) f.width * (size_t) f.height;
        std::vector<uint8_t> cur (px * 3);
        for (size_t i = 0; i < px; ++i) { cur[i * 3] = f.rgba[i * 4]; cur[i * 3 + 1] = f.rgba[i * 4 + 1]; cur[i * 3 + 2] = f.rgba[i * 4 + 2]; }
        if (prev.size() == cur.size() && ! cur.empty()) {
            int64_t sum = 0;
            for (size_t i = 0; i < cur.size(); ++i) sum += std::abs ((int) cur[i] - (int) prev[i]);
            samples.push_back ({ f.time, (double) sum / (double) cur.size() / 255 });
        }
        prev.swap (cur);
    }
    std::sort (samples.begin(), samples.end());
    return samples;
}

std::vector<double> cuts (const std::vector<std::pair<double, double>>& samples) {
    std::vector<double> out;
    for (size_t i = 0; i < samples.size(); ++i) {
        std::vector<double> recent;
        for (size_t j = i >= 8 ? i - 8 : 0; j < i; ++j) recent.push_back (samples[j].second);
        std::sort (recent.begin(), recent.end());
        const double median = recent.empty() ? 0 : recent[recent.size() / 2];
        const double d = samples[i].second;
        const double before = i > 0 ? samples[i - 1].second : 0;
        const double after = i + 1 < samples.size() ? samples[i + 1].second : 0;
        const bool big = d > 0.09 && d > (median + 0.012) * 3;
        const bool isolated = d > 0.035 && d > 3.5 * std::max (before, after) + 0.01;
        if ((big || isolated) && samples[i].first - (out.empty() ? 0 : out.back()) > 0.3 && samples[i].first > 0.2) out.push_back (samples[i].first);
    }
    return out;
}

std::vector<SceneRegion> scenesFromCuts (const std::vector<double>& c, double duration) {
    std::vector<double> edges { 0.0 };
    for (double t : c) if (t > 0.05 && t < duration - 0.05) edges.push_back (t);
    edges.push_back (duration);
    std::vector<SceneRegion> out;
    for (size_t i = 0; i + 1 < edges.size(); ++i) {
        SceneRegion r;
        r.start = edges[i]; r.end = edges[i + 1];
        r.name = "Shot " + std::to_string (i + 1);
        out.push_back (r);
    }
    return out;
}

void importVideo (Store& s, const Path& source, std::function<void (std::string)> done) {
    busy (s, "Reading video");
    Store* store = &s;
    const Path session = s.folder;
    std::thread ([store, source, session, done] {
        std::string error;
        VideoRef info;
        std::vector<double> found;
        std::error_code ec;
        const auto dest = session / "Video" / source.filename();
        fs::create_directories (dest.parent_path(), ec);
        if (fs::absolute (source) != fs::absolute (dest)) {
            fs::remove (dest, ec);
            fs::copy_file (source, dest, ec);
            if (ec) error = "Could not copy " + utf8 (source.filename()) + ": " + ec.message();
        }
        if (error.empty()) {
            auto v = Media::probeVideo (dest);
            if (! v || v->width <= 0) error = "That file has no video track.";
            else {
                info.path = "Video/" + utf8 (dest.filename());
                info.duration = v->duration;
                info.fps = v->fps > 1 ? std::round (v->fps * 1000) / 1000 : 30;
                info.width = v->width; info.height = v->height;
                visage::runOnEventThread ([store] { busy (*store, "Finding shots"); });
                found = cuts (frameDifferences (dest));
            }
        }
        visage::runOnEventThread ([store, source, session, info, found, error, done] {
            auto& st = *store;
            st.busy.clear();
            if (error.empty() && st.folder == session) {
                const auto stem = utf8 (source.stem());
                st.mutate ([&] (Project& p) {
                    p.video = info;
                    p.duration = info.duration;
                    p.fps = info.fps;
                    if (startsWith (p.name, "Untitled")) p.name = stem;
                    if (p.scenes.empty()) p.scenes = scenesFromCuts (found, info.duration);
                });
                st.seek (0);
            } else st.changed();
            if (done) done (error);
        });
    }).detach();
}

// MARK: - The film's own sound

void addOriginalSound (Store& s, std::function<void (std::string)> done) {
    if (! s.project.video) { if (done) done ("There is no video in the session yet."); return; }
    const auto& vp = s.project.video->path;
    const Path video = isAbsolute (vp) ? pathFrom (vp) : s.folder / pathFrom (vp);
    const Path out = s.folder / "Audio" / pathFrom ("original-" + utf8 (video.stem()) + ".wav");
    busy (s, "Reading the film's sound");
    Store* store = &s;
    const Path session = s.folder;
    std::thread ([store, video, out, session, done] {
        std::string error;
        double dur = 0;
        std::error_code ec;
        if (fs::exists (out, ec) && (dur = Media::duration (out)) > 0) {}
        else if (auto a = Media::decodeAudio (video)) {
            if (a->left.empty()) error = "This video has no sound of its own.";
            else {
                fs::create_directories (out.parent_path(), ec);
                try { WAV::write (out, { a->left, a->right }); dur = a->duration(); }
                catch (...) { error = "The video's sound could not be written."; }
            }
        } else error = "This video has no sound of its own.";
        visage::runOnEventThread ([store, out, session, dur, error, done] {
            auto& st = *store;
            st.busy.clear();
            if (! error.empty() || st.folder != session) { st.changed(); if (done) done (error); return; }
            auto id = tl::addTrack (st, TrackKind::fx);
            st.mutate ([&] (Project& p) {
                int i = p.trackIndex (id);
                if (i < 0) return;
                auto& t = p.tracks[(size_t) i];
                t.name = "Original sound";
                t.spaceMode = SpaceMode::dry; t.spatial = false; t.mute = true;
                Clip c;
                c.name = "Original sound"; c.start = 0; c.duration = dur; c.fadeIn = 0; c.fadeOut = 0;
                Take k; k.file = "Audio/" + utf8 (out.filename()); k.duration = dur;
                c.takes = { k };
                t.clips = { c };
            });
            tl::select (st, Selection::of (Selection::Kind::track, id));
            if (done) done ("");
        });
    }).detach();
}

std::optional<Uuid> place (Store& s, const Path& file, const std::string&, std::optional<Uuid> track, std::optional<double> at) {
    auto target = track;
    if (! target && s.selection.kind == Selection::Kind::track) target = s.selection.id;
    if (! target && s.selection.kind == Selection::Kind::clip)
        if (auto l = s.project.locateClip (s.selection.id)) target = s.project.tracks[(size_t) l->first].id;
    if (! target) for (auto& t : s.project.tracks) if (t.kind == TrackKind::fx) { target = t.id; break; }
    if (! target) target = tl::addTrack (s, TrackKind::fx);
    auto id = tl::importAudio (s, file, *target, at.value_or (s.playhead()));
    if (id) tl::select (s, Selection::of (Selection::Kind::clip, *id));
    return id;
}

} // namespace mt::Sessions
