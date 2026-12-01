#include "Sessions.h"
#include "Platform.h"
#include "Extras.h"
#include "Media/Media.h"
#include "Engine/Exporter.h"
#include "UI/Timeline/TimelineEdits.h"
#include <visage/ui.h>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

std::string tidy (const std::string& name) { return safeFileName (name); }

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

bool create (Store& s, const Path& at, bool saveFirst) {
    if (! replaceable (at)) { s.say ("There is already a folder called " + utf8 (at.filename()) + " there with other files in it. Choose another name.", true); return false; }
    if (saveFirst) s.save();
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

void showTab (Store& s, const Path& tab) {
    if (s.isCurrent (tab)) return;
    if (! open (s, tab)) { s.removeTab (tab); s.changed(); }
}

void closeTab (Store& s, const Path& tab) {
    if (s.tabs.size() < 2) return;
    auto it = std::find_if (s.tabs.begin(), s.tabs.end(), [&] (const Path& t) { return equalsIgnoringCase (utf8 (t), utf8 (tab)); });
    if (it == s.tabs.end()) return;
    const size_t i = (size_t) (it - s.tabs.begin());
    if (s.isCurrent (tab)) {
        const Path next = s.tabs[i == s.tabs.size() - 1 ? i - 1 : i + 1];
        if (! open (s, next)) return;
    }
    s.removeTab (tab);
    s.changed();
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
        if (ec) {
            // Windows will not rename a folder while a file in it is open (the film being read for the picture, say):
            // copy it whole to the new name, carry on there, then take the old one away once nothing holds it.
            std::error_code copyError;
            fs::copy (s.folder, target, fs::copy_options::recursive, copyError);
            if (copyError) {
                fs::remove_all (target, copyError);
                s.say ("Could not rename: " + ec.message(), true);
                return false;
            }
            // The old folder goes only once the copy is known to be whole: every file there, the same size.
            const Path old = s.folder;
            bool whole = true;
            for (auto it = fs::recursive_directory_iterator (old, copyError); whole && ! copyError && it != fs::recursive_directory_iterator(); it.increment (copyError)) {
                if (! it->is_regular_file()) continue;
                std::error_code e;
                auto copied = target / fs::relative (it->path(), old, e);
                whole = ! e && fs::exists (copied, e) && fs::file_size (copied, e) == it->file_size();
            }
            if (copyError || ! whole) {
                std::error_code e;
                fs::remove_all (target, e);
                s.say ("Could not rename: the copy under the new name was not complete. Nothing was changed.", true);
                return false;
            }
            s.replaceTab (old, target);
            if (! open (s, target)) return false;
            // To the Recycle Bin, never deleted outright, so the old copy can always be put back. Retried while
            // something still holds a file in it; if it never lets go, the old folder simply stays where it was.
            std::thread ([old] {
                for (int i = 0; i < 20; ++i) {
                    if (Platform::recycle (old)) return;
                    std::this_thread::sleep_for (std::chrono::milliseconds (500));
                }
            }).detach();
        } else {
            // Its tab keeps its place under the new name.
            s.replaceTab (s.folder, target);
            if (! open (s, target)) return false;
        }
    }
    s.mutate ([name] (Project& p) { p.name = name; }, false);
    s.save();
    return true;
}

// MARK: - The File menu

void newSessionAsking (Store& s) {
    // With a session open, ask first, as Windows apps do: Save keeps it and then asks where the new one goes;
    // Don't Save leaves it as it was last saved and starts "Untitled" in the sessions folder at once; Cancel stays.
    if (! s.folder.empty()) {
        const auto choice = Platform::askSave ("New Session", "Save the changes to \xe2\x80\x9c" + s.project.name + "\xe2\x80\x9d before starting a new session?");
        if (choice == Platform::SaveChoice::cancel) return;
        if (choice == Platform::SaveChoice::dontSave) {
            auto base = folder (s);
            auto url = base / "Untitled";
            for (int n = 2; fs::exists (url); ++n) url = base / pathFrom ("Untitled " + std::to_string (n));
            create (s, url, false);
            return;
        }
        if (! s.save()) return;   // the store has said why
    }
    auto url = Platform::chooseSave ("New Session", "Untitled", folder (s));
    if (url) create (s, asSessionFolder (*url), false);
}

void openAsking (Store& s) {
    auto f = Platform::chooseFolder ("Choose a momolay session", folder (s));
    if (f) open (s, *f);
}

void saveNow (Store& s) { if (s.save()) s.say ("Saved"); }
void renameAsking (Store& s) {
    if (s.folder.empty()) return;
    auto name = Platform::askText ("Rename session", "This renames the session and its folder in Explorer.", s.project.name, "Rename");
    if (name) rename (s, *name);
}

namespace {
/// Zips with the tar.exe that ships with Windows 10 and later (-a picks the format from the .zip name).
bool zipFolder (const Path& parent, const std::string& name, const Path& dest) {
#ifdef _WIN32
    std::wstring cmd = L"tar.exe -a -c -f \"" + dest.wstring() + L"\" -C \"" + parent.wstring() + L"\" \"" + pathFrom (name).wstring() + L"\"";
    STARTUPINFOW si { sizeof (si) };
    PROCESS_INFORMATION pi {};
    if (! CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject (pi.hProcess, 600000);
    DWORD code = 1;
    GetExitCodeProcess (pi.hProcess, &code);
    CloseHandle (pi.hThread);
    CloseHandle (pi.hProcess);
    return code == 0;
#else
    (void) parent; (void) name; (void) dest;
    return false;
#endif
}
}

std::string share (Store& s, const Path& dest) {
    if (s.folder.empty()) return "Open a session first.";
    s.save();
    std::error_code ec;
    const Path temp = fs::temp_directory_path (ec) / pathFrom ("share-" + newId());
    const std::string name = tidy (s.project.name) + utf8 (s.folder.extension());
    const Path copy = temp / pathFrom (name);
    struct Tidy { Path p; ~Tidy() { std::error_code e; fs::remove_all (p, e); } } tidyUp { temp };
    fs::create_directories (copy, ec);
    if (ec) return "Could not pack the session: " + ec.message();
    // Exports and the stills made for Claude are left out; they are remade on the other side.
    for (auto& item : fs::directory_iterator (s.folder, ec)) {
        const auto leaf = utf8 (item.path().filename());
        if (leaf == "Exports" || leaf == "Frames") continue;
        fs::copy (item.path(), copy / item.path().filename(), fs::copy_options::recursive, ec);
        if (ec) return "Could not pack the session: " + ec.message();
    }
    fs::remove (dest, ec);
    if (! zipFolder (temp, name, dest)) return "The session could not be zipped.";
    return {};
}

void shareAsking (Store& s) {
    if (s.folder.empty()) return;
    s.save();
    Path desktop;
#ifdef _WIN32
    wchar_t* up = nullptr;
    size_t upLength = 0;
    if (_wdupenv_s (&up, &upLength, L"USERPROFILE") == 0 && up) { desktop = Path (up) / "Desktop"; free (up); }
#endif
    auto url = Platform::chooseSave ("Share Session (the other person unzips it and double-clicks the session)", tidy (s.project.name) + ".momolay.zip", desktop,
                                     { { "Zip archive", "*.zip" } });
    if (! url) return;
    Path dest = *url;
    if (dest.extension() != ".zip") dest += ".zip";
    s.busy = "Packing the session";
    s.changed();
    Store* st = &s;
    std::thread ([st, dest] {
        auto error = share (*st, dest);
        visage::runOnEventThread ([st, error, dest] {
            st->busy.clear();
            if (! error.empty()) st->say (error, true);
            else {
                std::error_code ec;
                const auto size = fs::file_size (dest, ec);
                st->say ("Packed " + utf8 (dest.filename()) + ", " + fmt ("%.1f MB", (double) size / 1e6));
                Platform::showInExplorer (dest);
            }
            st->changed();
        });
    }).detach();
}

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
        // A surround file can come in as one track per speaker, so each can be seen, heard and moved on its own.
        const int channels = Extras::channelsOf (f);
        if (channels > 2 && Extras::layout (channels, Extras::isADM (f))
            && Platform::askYesNo (utf8 (f.filename()) + " has " + std::to_string (channels) + " channels",
                                   "Split it into one track per speaker, each named (L, R, C, LFE, Lss\xe2\x80\xa6) and placed where that speaker is?\n\n"
                                   "Yes: one track per speaker.  No: one clip, folded down to stereo.")) {
            Extras::importSplit (s, f, t);
            continue;
        }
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
