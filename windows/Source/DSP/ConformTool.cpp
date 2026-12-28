// The command-line modes of FoleyApp.swift that read cuts: `momolay --cuts <video> [--verbose]` prints the detected
// cuts (and every frame difference above a small floor); `momolay --conform <old> <new> [project.json]` compares two
// cuts of a film, prints what matched, and with a project also conforms it and prints the scenes it would have.
#include "ConformTool.h"
#include <cstdio>
#include <future>

namespace mt::Conform {

int cutsCommand (const Path& video, bool verbose) {
    auto samples = VideoAnalysis::frameDifferences (video);
    auto found = VideoAnalysis::cuts (samples);
    std::string line = "cuts:";
    for (double c : found) line += fmt (" %.3f", c);
    std::printf ("%s\n", line.c_str());
    if (verbose) {
        std::string all;
        for (auto& s : samples) if (s.d > 0.02) all += fmt ("%s%.3f(%.3f)", all.empty() ? "" : " ", s.t, s.d);
        std::printf ("%s\n", all.c_str());
    }
    return 0;
}

int conformCommand (const Path& a, const Path& b, const std::optional<Path>& projectFile) {
    const double t0 = nowSeconds();
    auto fa = std::async (std::launch::async, [&] { return frames (a); });
    auto fb = std::async (std::launch::async, [&] { return frames (b); });
    auto old = fa.get(), nw = fb.get();
    auto ia = VideoAnalysis::info (a), ib = VideoAnalysis::info (b);
    if (! ia || ! ib || old.empty() || nw.empty()) { std::printf ("unreadable\n"); return 1; }
    auto so = shots (old, ia->duration), sn = shots (nw, ib->duration);
    auto m = match (old, nw, so, sn);
    std::printf ("old shots %d, new shots %d, %.1f s\n", (int) so.size(), (int) sn.size(), nowSeconds() - t0);
    for (auto& s : m.segments) std::printf ("same  new %7.3f-%7.3f  = old %7.3f-%7.3f\n", s.start, s.end, s.start + s.delta, s.end + s.delta);
    for (auto& r : m.ranges) std::printf ("%-6s new %7.3f-%7.3f\n", r.kind.c_str(), r.start, r.end);
    auto report = m.report;
    if (projectFile) {
        if (auto text = readText (*projectFile)) {
            try {
                auto p = projectFromJSON (Json::parse (*text));
                auto [q, rep] = apply (p, *ib, m.segments, m.ranges, m.report);
                report = rep;
                size_t before = 0, after = 0;
                for (auto& t : p.tracks) before += t.clips.size();
                for (auto& t : q.tracks) after += t.clips.size();
                std::printf ("scenes %d -> %d; clips %d -> %d\n", (int) p.scenes.size(), (int) q.scenes.size(), (int) before, (int) after);
                for (auto& s : q.scenes) std::printf ("  %7.3f-%7.3f  %s %s\n", s.start, s.end, s.name.c_str(), s.status.value_or ("").c_str());
            } catch (const std::exception& e) { std::printf ("could not read the project: %s\n", e.what()); }
        }
    }
    std::printf ("%s\n", report.summary().c_str());
    return 0;
}

} // namespace mt::Conform
