#include "Versions.h"
#include "Sheet.h"
#include "DSP/Conform.h"
#include <regex>
#include <thread>

namespace mt::Versions {

namespace {
std::optional<Project> load (const Path& folder) { return loadProject (folder); }

Path videoOf (const Store& s) {
    if (! s.project.video || s.project.video->path.empty()) return {};
    auto p = pathFrom (s.project.video->path);
    return p.is_absolute() ? p : s.folder / p;
}
}

std::vector<Path> list (const Store& s) {
    std::vector<Path> out { s.folder };
    if (s.folder.empty()) return out;
    int steps = 0;
    Project cur = s.project;
    while (cur.previousVersion && steps < 20) {
        auto p = load (pathFrom (*cur.previousVersion));
        if (! p) break;
        out.insert (out.begin(), pathFrom (*cur.previousVersion));
        cur = *p; ++steps;
    }
    cur = s.project;
    while (cur.nextVersion && steps < 40) {
        auto p = load (pathFrom (*cur.nextVersion));
        if (! p) break;
        out.push_back (pathFrom (*cur.nextVersion));
        cur = *p; ++steps;
    }
    return out;
}

void switchTo (Store& s, const Path& url) {
    if (url == s.folder) return;
    const double t = s.playhead();
    const Path from = s.folder;
    const Project old = s.project;
    // Comparing cuts is done by ear: if it was playing, it keeps playing on the other cut.
    const bool wasPlaying = s.engine().isPlaying();
    s.save();
    if (! s.open (url)) return;
    double target = t;
    if (s.project.previousVersion && pathFrom (*s.project.previousVersion) == from && s.project.revision) {
        // Going forward: old time to new time.
        for (auto& g : s.project.revision->segments) if (t >= g.start + g.delta && t < g.end + g.delta) { target = t - g.delta; break; }
    } else if (old.previousVersion && pathFrom (*old.previousVersion) == url && old.revision) {
        for (auto& g : old.revision->segments) if (t >= g.start && t < g.end) { target = t + g.delta; break; }
    }
    target = std::clamp (target, 0.0, s.project.duration);
    if (wasPlaying) s.engine().play (target); else s.seek (target);
    s.changed();
}

void findShots (Store& s) {
    const Path video = videoOf (s);
    if (video.empty() || ! s.project.scenes.empty()) return;
    const double duration = s.project.duration;
    Store* st = &s;
    s.busy = "Finding shots";
    s.changed();
    std::thread ([st, video, duration] {
        auto cuts = VideoAnalysis::detectCuts (video);
        visage::runOnEventThread ([st, video, duration, cuts] {
            st->busy.clear();
            // Only if the film is still the same one and nobody has made scenes meanwhile.
            if (videoOf (*st) == video && st->project.scenes.empty())
                st->mutate ([&] (Project& p) { p.scenes = VideoAnalysis::scenesFrom (cuts, duration); }, false);
            else st->changed();
        });
    }).detach();
}

std::string conform (const Project& project, const Path& folder, const Path& oldVideo, const Path& source, Path& dest, Conform::Report& report) {
    try {
        auto info = VideoAnalysis::info (source);
        if (! info) throw std::runtime_error ("That file has no video track.");
        std::vector<Conform::Frame> oldFrames, newFrames;
        std::thread other ([&] { oldFrames = Conform::frames (oldVideo); });
        newFrames = Conform::frames (source);
        other.join();
        if (oldFrames.empty() || newFrames.empty()) throw std::runtime_error ("One of the two videos could not be read.");
        auto oldShots = Conform::shots (oldFrames, project.duration), newShots = Conform::shots (newFrames, info->duration);
        auto m = Conform::match (oldFrames, newFrames, oldShots, newShots);

        // The new cut gets its own session next to this one; audio files are shared, not copied.
        const auto parent = folder.parent_path();
        const auto ext = utf8 (folder.extension());
        std::string base = utf8 (folder.stem()), stem = base;
        int n = 2;
        std::smatch sm;
        static const std::regex ver (R"( v(\d+)$)");
        if (std::regex_search (base, sm, ver)) { stem = base.substr (0, (size_t) sm.position (0)); n = std::stoi (sm[1].str()) + 1; }
        auto named = [&] (int k) { return parent / pathFrom (stem + " v" + std::to_string (k) + ext); };
        dest = named (n);
        while (std::filesystem::exists (dest)) dest = named (++n);
        std::filesystem::create_directories (dest / "Video");
        std::filesystem::create_directories (dest / "Audio");
        std::error_code ec;
        if (std::filesystem::exists (folder / "Audio"))
            for (auto& f : std::filesystem::directory_iterator (folder / "Audio", ec)) {
                const auto to = dest / "Audio" / f.path().filename();
                std::error_code e2;
                std::filesystem::create_hard_link (f.path(), to, e2);
                if (e2) std::filesystem::copy_file (f.path(), to, std::filesystem::copy_options::skip_existing, e2);
            }
        const auto video = dest / "Video" / source.filename();
        std::filesystem::copy_file (source, video, std::filesystem::copy_options::overwrite_existing);
        info->path = "Video/" + utf8 (source.filename());

        auto [p, rep] = Conform::apply (project, *info, m.segments, m.ranges, m.report);
        report = rep;
        p.name = stem + " v" + std::to_string (n);
        p.previousVersion = utf8 (folder);
        p.nextVersion.reset();
        std::string why;
        if (! saveProject (p, dest, &why)) throw std::runtime_error (why.empty() ? "The new session could not be written." : why);
    } catch (const std::exception& e) { return e.what(); }
    return {};
}

void opened (Store& s, const std::string& error, const Path& dest) {
    s.busy.clear();
    if (! error.empty()) { s.say (error, true); s.changed(); return; }
    s.mutate ([&] (Project& q) { q.nextVersion = utf8 (dest); }, false);
    s.save();
    s.open (dest);
    s.say (s.project.revision ? s.project.revision->summary : std::string ("Revised cut loaded."));
    s.changed();
}

void importRevision (Store& s, const Path& source) {
    const Path oldVideo = videoOf (s);
    if (oldVideo.empty() || s.folder.empty()) {
        s.say ("Open a session with its film first; then a revised cut can be compared with it.", true);
        return;
    }
    s.say ("Comparing the two cuts");
    s.busy = "Comparing the two cuts";
    s.save();
    s.changed();
    const Project project = s.project;
    const Path folder = s.folder;
    Store* st = &s;
    std::thread ([st, project, folder, oldVideo, source] {
        Path dest;
        Conform::Report report;
        const auto error = conform (project, folder, oldVideo, source, dest, report);
        visage::runOnEventThread ([st, error, dest] { opened (*st, error, dest); });
    }).detach();
}

std::string importRevisionNow (Store& s, const Path& source, const std::function<void (const std::function<void()>&)>& onUi) {
    Path oldVideo, folder;
    Project project;
    onUi ([&] {
        oldVideo = videoOf (s);
        folder = s.folder;
        project = s.project;
        if (! oldVideo.empty() && ! folder.empty()) { s.busy = "Comparing the two cuts"; s.save(); s.changed(); }
    });
    if (oldVideo.empty() || folder.empty()) return "Open a session with its film first; then a revised cut can be compared with it.";
    Path dest;
    Conform::Report report;
    const auto error = conform (project, folder, oldVideo, source, dest, report);
    onUi ([&] { opened (s, error, dest); });
    return error;
}

void chooseRevision (Store& s) {
    if (auto p = Sheets::chooseVideo ("Choose the revised cut of this film. Sounds stay with their picture; only new shots are left to do."))
        importRevision (s, *p);
}

} // namespace mt::Versions

namespace mt {

VersionSwitch::VersionSwitch (Store& s) : GlassPanel (Kind::floating, Shape::capsule), store (s) {
    token = store.listen ([this] { refresh(); });
    refresh();
}

VersionSwitch::~VersionSwitch() { store.unlisten (token); }

void VersionSwitch::refresh() {
    // The chain is read again only when another session is opened (or this one gains a next cut).
    const auto key = utf8 (store.folder) + "|" + store.project.previousVersion.value_or ("") + "|" + store.project.nextVersion.value_or ("");
    if (key == chain) return;
    chain = key;
    folder = store.folder;
    paths = Versions::list (store);
    if (pill) removeChild (pill.get());
    pill.reset();
    if (paths.size() > 1) {
        std::vector<std::string> letters;
        int here = 0;
        for (size_t i = 0; i < paths.size(); ++i) {
            letters.push_back (std::string (1, (char) ('A' + std::min<size_t> (25, i))));
            if (paths[i] == folder) here = (int) i;
        }
        pill = std::make_unique<SegmentedPill> (letters, 30, 26, 12);
        pill->setSelected (here, false);
        pill->onSelect = [this] (int i) {
            if (i >= 0 && i < (int) paths.size()) { auto to = paths[(size_t) i]; visage::runOnEventThread ([this, to] { Versions::switchTo (store, to); }); }
        };
        addChild (pill.get());
        Hints::attach (*pill, "Each letter is one cut of this film, oldest first. Switch to hear the same moment in another cut.");
    }
    resized();
    if (onChange) onChange();
}

void VersionSwitch::resized() {
    GlassPanel::resized();
    if (pill) pill->setBounds (4, (height() - pill->idealHeight()) / 2, pill->idealWidth(), pill->idealHeight());
}

} // namespace mt
