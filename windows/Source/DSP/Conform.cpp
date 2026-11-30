#include "Conform.h"

namespace mt::Conform {

std::string Report::summary() const {
    std::vector<std::string> parts;
    auto add = [&] (int n, const char* one, const char* many) { if (n > 0) parts.push_back (std::to_string (n) + " " + (n == 1 ? one : many)); };
    add (kept + moved, "shot unchanged", "shots unchanged");
    add (shorter, "shot shortened", "shots shortened");
    add (longer, "shot extended", "shots extended");
    add (added, "new shot", "new shots");
    add (removed, "shot removed", "shots removed");
    std::string s;
    for (size_t i = 0; i < parts.size(); ++i) s += (i ? ", " : "") + parts[i];
    s += ".";
    s += " " + std::to_string (clipsKept) + " sound" + (clipsKept == 1 ? "" : "s") + " carried over";
    if (clipsRemoved > 0) s += ", " + std::to_string (clipsRemoved) + " dropped with removed picture";
    return s + ".";
}

// MARK: Reading the picture

std::vector<Frame> frames (const Path& p, const std::function<bool()>& cancel) {
    using namespace VideoAnalysis;
    std::vector<Frame> out;
    std::vector<uint8_t> prev;
    const size_t n = (size_t) thumbW * thumbH * 3;
    thumbnails (p, [&] (double t, const uint8_t* cur) {
        Frame f;
        f.t = t;
        if (! prev.empty()) {
            int64_t sum = 0;
            for (size_t i = 0; i < n; ++i) sum += std::abs ((int) cur[i] - (int) prev[i]);
            f.diff = (double) sum / (double) n / 255;
        }
        // 16 by 9 blocks of 4 by 4 pixels, brightness only, average removed so a small grade change still matches.
        float mean = 0;
        for (int by = 0; by < 9; ++by)
            for (int bx = 0; bx < 16; ++bx) {
                int s = 0;
                for (int y = by * 4; y < by * 4 + 4; ++y)
                    for (int x = bx * 4; x < bx * 4 + 4; ++x) {
                        const size_t q = ((size_t) y * thumbW + x) * 3;
                        s += (int) cur[q] + 2 * (int) cur[q + 1] + (int) cur[q + 2];
                    }
                const float v = (float) s / (16 * 4 * 255);
                f.print[by * 16 + bx] = v;
                mean += v;
            }
        mean /= 144;
        for (auto& v : f.print) v -= mean;
        out.push_back (f);
        prev.assign (cur, cur + n);
    }, cancel);
    std::sort (out.begin(), out.end(), [] (const Frame& a, const Frame& b) { return a.t < b.t; });
    return out;
}

namespace {
float distance (const std::array<float, 144>& a, const std::array<float, 144>& b) {
    float s = 0;
    for (int i = 0; i < 144; ++i) s += std::abs (a[i] - b[i]);
    return s / 144;
}

/// Index of the frame showing at time t.
std::optional<int> indexAt (const std::vector<Frame>& f, double t) {
    if (f.empty() || t < f.front().t - 0.02 || t > f.back().t + 0.06) return {};
    int lo = 0, hi = (int) f.size() - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (f[mid].t <= t + 0.004) lo = mid; else hi = mid - 1;
    }
    return lo;
}
}

std::vector<Shot> shots (const std::vector<Frame>& f, double duration) {
    std::vector<VideoAnalysis::Sample> s;
    for (size_t i = 1; i < f.size(); ++i) s.push_back ({ f[i].t, f[i].diff });
    auto cuts = VideoAnalysis::cuts (s);
    std::vector<double> edges { 0 };
    for (double c : cuts) if (c > 0.05 && c < duration - 0.05) edges.push_back (c);
    edges.push_back (duration);
    std::vector<Shot> out;
    for (size_t i = 0; i + 1 < edges.size(); ++i) out.push_back ({ edges[i], edges[i + 1] });
    return out;
}

// MARK: Matching

Match match (const std::vector<Frame>& old, const std::vector<Frame>& nw, const std::vector<Shot>& oldShots, const std::vector<Shot>& newShots, float threshold) {
    Match m;
    std::set<int> usedOld;
    const double frameTime = nw.size() > 1 ? (nw.back().t - nw.front().t) / (double) (nw.size() - 1) : 1.0 / 24;
    auto oldShot = [&] (double t) -> std::optional<int> {
        for (size_t i = 0; i < oldShots.size(); ++i) if (t >= oldShots[i].start - 0.001 && t < oldShots[i].end) return (int) i;
        return {};
    };
    auto addRange = [&] (double a, double b, const char* kind) { RevisionRange r; r.start = a; r.end = b; r.kind = kind; m.ranges.push_back (r); };

    for (const auto& shot : newShots) {
        std::vector<int> idx;
        for (int i = 0; i < (int) nw.size(); ++i) if (nw[i].t >= shot.start - 0.004 && nw[i].t < shot.end - 0.004) idx.push_back (i);
        const int count = (int) idx.size();
        if (count < 2) { addRange (shot.start, shot.end, "new"); m.report.added++; continue; }

        // Candidate shifts: where a few frames of this shot look most like a frame of the old cut, plus lining the
        // shot up with the start and the end of each old shot those frames fall in.
        std::vector<double> aligned, probed;
        std::set<int> probes;
        for (int k = 0; k < count; k += std::max (1, count / 7)) probes.insert (idx[std::min (count - 1, k + std::min (1, count - 1))]);
        for (int i : probes) {
            float best = std::numeric_limits<float>::max();
            int bestJ = -1;
            for (int j = 0; j < (int) old.size(); ++j) {
                float d = distance (nw[i].print, old[j].print);
                if (d < best) { best = d; bestJ = j; }
            }
            if (bestJ < 0 || best >= threshold * 1.5f) continue;
            probed.push_back (old[bestJ].t - nw[i].t);
            if (auto s = oldShot (old[bestJ].t)) {
                aligned.push_back (oldShots[*s].start - shot.start);
                aligned.push_back (oldShots[*s].end - shot.end);
            }
        }
        std::vector<double> candidates;
        for (auto* list : { &aligned, &probed })
            for (double d : *list)
                if (std::none_of (candidates.begin(), candidates.end(), [&] (double c) { return std::abs (c - d) < frameTime * 0.4; })) candidates.push_back (d);

        struct Run { int a, b; double delta; float cost; };
        std::optional<Run> bestRun;
        for (double delta : candidates) {
            // Longest run of frames that match at this shift, staying inside one old shot.
            std::optional<int> runStart, runShot;
            int misses = 0, lastGood = 0;
            float sum = 0;
            auto close = [&] (int end) {
                if (! runStart) return;
                const int a = *runStart, len = end - a + 1;
                const float cost = sum / (float) std::max (1, len);
                if (! bestRun || len > (bestRun->b - bestRun->a + 1) + 1) bestRun = Run { a, end, delta, cost };
                runStart.reset(); sum = 0; misses = 0; runShot.reset();
            };
            for (int k = 0; k < count; ++k) {
                const int i = idx[k];
                const double told = nw[i].t + delta;
                bool ok = false;
                if (auto j = indexAt (old, told)) {
                    auto s = oldShot (old[*j].t);
                    float d = distance (nw[i].print, old[*j].print);
                    if (d < threshold && (! runShot || s == runShot)) {
                        ok = true;
                        if (! runStart) { runStart = k; runShot = s; }
                        sum += d; lastGood = k; misses = 0;
                    }
                }
                if (! ok && runStart) {
                    misses += 1;
                    if (misses > 2) close (lastGood);
                }
            }
            if (runStart) close (lastGood);
        }

        const int need = std::min (count, std::max (6, (int) (0.25 / frameTime)));
        if (! bestRun || bestRun->b - bestRun->a + 1 < need) { addRange (shot.start, shot.end, "new"); m.report.added++; continue; }
        const auto& run = *bestRun;
        // Snap a run that reaches the shot's first or last frame to the shot's edge.
        const double a = run.a <= 1 ? shot.start : nw[idx[run.a]].t;
        const double b = run.b >= count - 2 ? shot.end : nw[idx[run.b]].t + frameTime;
        RevisionSegment seg;
        seg.start = a; seg.end = b; seg.delta = run.delta;
        m.segments.push_back (seg);
        bool grew = false;
        if (a - shot.start > frameTime * 1.5) { addRange (shot.start, a, "longer"); grew = true; }
        if (shot.end - b > frameTime * 1.5) { addRange (b, shot.end, "longer"); grew = true; }
        if (auto s = oldShot ((a + b) / 2 + run.delta)) {
            usedOld.insert (*s);
            const double oldLen = oldShots[*s].end - oldShots[*s].start;
            if (grew) m.report.longer++;
            else if ((b - a) < oldLen - frameTime * 1.5) m.report.shorter++;
            else if (std::abs (run.delta) > frameTime * 0.5) m.report.moved++;
            else m.report.kept++;
        } else m.report.kept++;
    }
    for (int i = 0; i < (int) oldShots.size(); ++i) if (! usedOld.count (i)) m.report.removed++;
    return m;
}

// MARK: Moving the session

std::pair<Project, Report> apply (const Project& old, const VideoRef& video, const std::vector<RevisionSegment>& segments,
                                  const std::vector<RevisionRange>& ranges, Report report) {
    Project p = old;
    auto segs = segments;
    std::sort (segs.begin(), segs.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    // New-cut time of an old-cut time, if that picture survived.
    auto map = [&] (double t) -> std::optional<double> {
        for (auto& s : segs) if (t >= s.start + s.delta - 0.0005 && t < s.end + s.delta) return std::max (s.start, t - s.delta);
        return {};
    };
    auto segment = [&] (double t) -> std::optional<int> {
        for (size_t i = 0; i < segs.size(); ++i) if (t >= segs[i].start + segs[i].delta - 0.0005 && t < segs[i].end + segs[i].delta) return (int) i;
        return {};
    };
    auto nextMapped = [&] (double t, double limit) -> std::optional<double> {
        for (double x = t; x < limit; x += 0.04) if (auto v = map (x)) return v;
        return {};
    };
    auto lastMapped = [&] (double t, double limit) -> std::optional<double> {
        for (double x = t; x > limit; x -= 0.04) if (auto v = map (x)) return *v + 0.04;
        return {};
    };

    p.video = video;
    p.duration = video.duration;
    p.fps = video.fps;
    p.loopStart.reset(); p.loopEnd.reset();

    for (auto& track : p.tracks) {
        std::vector<Clip> kept;
        const bool bedTrack = track.kind == TrackKind::ambience || track.kind == TrackKind::music;
        for (auto c : track.clips) {
            const auto s0 = segment (c.start);
            const bool within = s0 && s0 == segment (std::max (c.start, c.end() - 0.02));
            if (auto s = map (c.start); within && s) {
                c.start = *s;
            } else if (c.loop || bedTrack || c.duration > 6) {
                // A bed that runs across cuts: keep it from the first surviving moment to the last.
                auto st = map (c.start);
                if (! st) st = nextMapped (c.start, c.end());
                if (! st) { report.clipsRemoved++; continue; }
                auto lm = lastMapped (c.end(), c.start);
                const double e = std::min (video.duration, lm ? *lm : *st + c.duration);
                if (c.loop) c.duration = std::max (0.2, e - *st);
                c.start = *st;
                if (! c.loop) c.duration = std::min (c.duration, std::max (0.2, video.duration - *st));
            } else if (auto s2 = map (c.start)) {
                c.start = *s2;     // a hit whose tail runs past the cut
            } else {
                report.clipsRemoved++;
                continue;
            }
            if (c.start >= video.duration - 0.02) { report.clipsRemoved++; continue; }
            report.clipsKept++;
            kept.push_back (c);
        }
        track.clips = kept;
        for (auto it = track.automation.begin(); it != track.automation.end();) {
            std::vector<Keyframe> moved;
            for (auto k : it->second) if (auto t = map (k.time)) { k.time = *t; moved.push_back (k); }
            std::sort (moved.begin(), moved.end(), [] (auto& x, auto& y) { return x.time < y.time; });
            if (moved.empty()) it = track.automation.erase (it);
            else { it->second = moved; ++it; }
        }
    }

    // Scenes: carry every old scene with its picture, then add scenes for what is new.
    std::vector<SceneRegion> scenes;
    std::set<Uuid> seen;
    auto oldScenes = old.scenes;
    std::stable_sort (oldScenes.begin(), oldScenes.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    for (auto& s : segs) {
        const double a = s.start + s.delta, b = s.end + s.delta;
        for (auto& sc : oldScenes) {
            if (! (sc.end > a + 0.02 && sc.start < b - 0.02)) continue;
            SceneRegion piece = sc;
            if (! seen.insert (sc.id).second) piece.id = newId();
            piece.start = std::max (a, sc.start) - s.delta;
            piece.end = std::min (b, sc.end) - s.delta;
            piece.status.reset();
            scenes.push_back (piece);
        }
    }
    auto byStart = [] (auto& x, auto& y) { return x.start < y.start; };
    std::stable_sort (scenes.begin(), scenes.end(), byStart);
    auto gaps = ranges;
    std::stable_sort (gaps.begin(), gaps.end(), byStart);
    int count = 0;
    for (auto& g : gaps) {
        if (g.kind == "longer") {
            // The same shot, running longer: the neighbouring scene grows to cover it.
            auto i = std::find_if (scenes.begin(), scenes.end(), [&] (auto& s) { return std::abs (s.start - g.end) < 0.05; });
            if (i != scenes.end()) { i->start = g.start; i->status = "longer"; continue; }
            auto j = std::find_if (scenes.rbegin(), scenes.rend(), [&] (auto& s) { return std::abs (s.end - g.start) < 0.05; });
            if (j != scenes.rend()) { j->end = g.end; j->status = "longer"; continue; }
        }
        count += 1;
        SceneRegion sc;
        sc.start = g.start; sc.end = g.end;
        sc.name = "New shot " + std::to_string (count);
        sc.status = "new";
        sc.note = "New in this cut. Needs a space and sound.";
        scenes.push_back (sc);
    }
    std::stable_sort (scenes.begin(), scenes.end(), byStart);
    for (size_t i = 0; i < scenes.size(); ++i) {
        if (i == 0) scenes[i].start = 0;
        scenes[i].end = i + 1 < scenes.size() ? scenes[i + 1].start : video.duration;
    }
    p.scenes.clear();
    for (auto& s : scenes) if (s.end - s.start > 0.02) p.scenes.push_back (s);
    Revision rev;
    rev.from = old.name;
    rev.ranges = gaps;
    rev.segments = segs;
    rev.summary = report.summary();
    p.revision = rev;
    return { p, report };
}

} // namespace mt::Conform
