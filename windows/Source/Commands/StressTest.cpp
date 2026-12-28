// momolay --stresstest <testdata> [rounds]: hammers the session, engine and command layers without a window, the way a
// user in a hurry would, and reports anything that throws, hangs or leaves the project broken. Runs in a scratch
// folder with its own app data (MOMOLAY_DATA_DIR), so your settings, tabs and recent sessions are never touched, and
// every web request is answered offline with an error (nothing is sent, no credits are used).
//
// Each step is printed before it runs; a watchdog stops the run with HANG and the step's name when one takes over
// 45 s, so a deadlock names itself. A crash leaves the last printed step as the culprit.
#include "StressTest.h"
#include "Commands.h"
#include "Services/Http.h"
#include "Store.h"
#include "UI/Sessions.h"
#include "Base/Settings.h"
#include <atomic>
#include <cmath>
#include <set>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <random>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

namespace mt::StressTest {

namespace fs = std::filesystem;

namespace {
int failures = 0, passes = 0;
std::mutex stepLock;
std::string stepName;
std::atomic<double> stepStarted { 0 };
std::atomic<bool> finished { false };

void step (const std::string& s) {
    { std::lock_guard g (stepLock); stepName = s; }
    stepStarted = nowSeconds();
    std::printf ("  .. %s\n", s.c_str());
    std::fflush (stdout);
}

void check (const std::string& name, bool ok, const std::string& detail = {}) {
    std::printf ("%s  %s%s%s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.empty() ? "" : " - ", detail.c_str());
    std::fflush (stdout);
    (ok ? passes : failures)++;
}

/// Runs `f`, turning an exception into a failure with the step's name.
template <typename F> bool guarded (const std::string& what, F&& f) {
    step (what);
    try { f(); return true; }
    catch (const std::exception& e) { check (what, false, std::string ("threw: ") + e.what()); }
    catch (...) { check (what, false, "threw something that is not an exception"); }
    return false;
}

/// The project's own rules that every edit must keep: clips inside their track, finite times, ids unique.
std::string broken (const Project& p) {
    std::set<std::string> ids;
    for (auto& t : p.tracks) {
        if (! ids.insert (t.id).second) return "track id used twice: " + t.id;
        for (auto& c : t.clips) {
            if (! ids.insert (c.id).second) return "clip id used twice: " + c.id;
            if (! std::isfinite (c.start) || ! std::isfinite (c.duration)) return "clip " + c.id + " has a time that is not a number";
            if (c.duration < 0) return "clip " + c.id + " has a negative length";
        }
    }
    if (! std::isfinite (p.duration) || p.duration < 0) return "the session length is not a number";
    return {};
}

Json fuzzValue (const Json& schema, std::mt19937& rng, const std::vector<std::string>& ids) {
    auto pick = [&] (int n) { return (int) (rng() % (unsigned) n); };
    if (schema.contains ("enum") && schema["enum"].is_array() && ! schema["enum"].empty() && pick (4)) return schema["enum"][(size_t) pick ((int) schema["enum"].size())];
    const std::string type = schema.value ("type", "");
    if (type == "string") {
        switch (pick (8)) {
            case 0: return "";
            case 1: return ids.empty() ? "x" : ids[(size_t) pick ((int) ids.size())];
            case 2: return ids.empty() ? "x" : ids[(size_t) pick ((int) ids.size())];
            case 3: return std::string (3000, 'a');
            case 4: return "..\\..\\..\\Windows";
            case 5: return "\xe0\xa4\xa8\xe0\xa4\xae\xe0\xa4\xb8\xe0\xa5\x8d\xe0\xa4\xa4\xe0\xa5\x87 \xf0\x9f\x8e\xac";
            case 6: return "NaN";
            default: return "Footsteps";
        }
    }
    if (type == "number" || type == "integer") {
        static const double values[] = { 0, -1, 1, 0.5, 3, 12, 1e9, -1e9, 59.99, 1e-9, 100000 };
        double v = values[pick ((int) std::size (values))];
        return type == "integer" ? Json ((long long) v) : Json (v);
    }
    if (type == "boolean") return (bool) pick (2);
    if (type == "array") {
        Json a = Json::array();
        const int n = pick (4);
        for (int i = 0; i < n; ++i) a.push_back (schema.contains ("items") ? fuzzValue (schema["items"], rng, ids) : Json (i));
        return a;
    }
    if (type == "object") {
        Json o = Json::object();
        if (schema.contains ("properties"))
            for (auto& [k, v] : schema["properties"].items()) if (pick (3)) o[k] = fuzzValue (v, rng, ids);
        return o;
    }
    switch (pick (4)) { case 0: return nullptr; case 1: return 1; case 2: return "x"; default: return Json::object(); }
}

std::vector<std::string> idsIn (const Project& p) {
    std::vector<std::string> out;
    for (auto& t : p.tracks) { out.push_back (t.id); for (auto& c : t.clips) out.push_back (c.id); }
    for (auto& s : p.spaces) out.push_back (s.id);
    return out;
}
} // namespace

int run (const std::string& testdata, int rounds) {
    const Path data = std::filesystem::absolute (pathFrom (testdata));
    const Path click = data / "click.wav", noise = data / "noise.wav", tone = data / "tone44k.wav", film = data / "film.mp4";
    if (! fs::exists (click) || ! fs::exists (noise)) { std::printf ("FAIL  no click.wav and noise.wav in %s\n", testdata.c_str()); return 1; }

    std::error_code ec;
    const Path work = fs::temp_directory_path() / pathFrom ("momolay-stress-" + newId().substr (0, 8));
    fs::create_directories (work / "appdata", ec);
#ifdef _WIN32
    _wputenv_s (L"MOMOLAY_DATA_DIR", (work / L"appdata").c_str());
    _wputenv_s (L"MOMOLAY_CONTROL_FILE", (work / L"control.json").c_str());
#endif
    Commands::sessionsOverride = work / "Sessions";
    // Every web request is refused here: nothing is sent, and the error paths get exercised.
    net::intercept = [] (const net::Request&) { net::Response r; r.status = 503; r.body = R"({"error":"offline stress test"})"; return r; };

    std::thread watchdog ([] {
        while (! finished) {
            std::this_thread::sleep_for (std::chrono::milliseconds (500));
            if (! finished && nowSeconds() - stepStarted > 45) {
                std::lock_guard g (stepLock);
                std::printf ("HANG  over 45 s in: %s\n", stepName.c_str());
                std::fflush (stdout);
                std::_Exit (3);
            }
        }
    });
    stepStarted = nowSeconds();

    std::mt19937 rng (20261201);
    std::printf ("Stress test in %s, %d rounds\n", utf8 (work).c_str(), rounds);

    {
        Store store;
        Commands c (store);
        std::vector<Path> made;

        // 1. Sessions: new, again and again, each with sound, played, switched between as tabs, some closed.
        for (int i = 0; i < rounds; ++i) {
            const Path at = work / pathFrom ("Session " + std::to_string (i + 1));
            bool ok = false;
            guarded ("new session " + std::to_string (i + 1), [&] { ok = Sessions::create (store, at); });
            if (! ok) { check ("new session " + std::to_string (i + 1), false, "create said no"); continue; }
            made.push_back (at);
            guarded ("place sounds in session " + std::to_string (i + 1), [&] {
                for (int k = 0; k < 4; ++k) Sessions::place (store, k % 2 ? noise : click, "s" + std::to_string (k), std::nullopt, k * 0.7);
                if (fs::exists (tone)) Sessions::place (store, tone, "tone", std::nullopt, 1.0);
            });
            guarded ("play, seek and stop in session " + std::to_string (i + 1), [&] {
                store.engine().play (0);
                for (int k = 0; k < 40; ++k) { store.seek ((rng() % 3000) / 1000.0); if (k % 7 == 0) store.togglePlay(); }
                store.engine().stop();
            });
            if (const auto b = broken (store.project); ! b.empty()) check ("session " + std::to_string (i + 1) + " stays sound", false, b);
            if (made.size() > 1 && i % 3 == 2)
                guarded ("switch back to tab " + utf8 (made[made.size() - 2].filename()), [&] { Sessions::showTab (store, made[made.size() - 2]); });
            if (made.size() > 3 && i % 4 == 3)
                guarded ("close tab " + utf8 (made.front().filename()), [&] { Sessions::closeTab (store, made.front()); });
        }
        check ("sessions made one after another", (int) made.size() == rounds, std::to_string (made.size()) + " of " + std::to_string (rounds) + ", " + std::to_string (store.tabs.size()) + " tabs open");

        // 2. Reopen every session and check it comes back as it was saved.
        int reopened = 0;
        for (auto& m : made) {
            if (! fs::exists (m / "project.json")) continue;
            guarded ("reopen " + utf8 (m.filename()), [&] {
                if (Sessions::open (store, m) && broken (store.project).empty() && ! store.project.tracks.empty()) ++reopened;
            });
        }
        check ("every session reopens whole", reopened == (int) std::count_if (made.begin(), made.end(), [] (const Path& m) { return fs::exists (m / "project.json"); }),
               std::to_string (reopened) + " reopened");

        // 3. Undo and redo all the way, and edits in between.
        guarded ("undo and redo storm", [&] {
            for (int k = 0; k < 200; ++k) {
                switch (rng() % 4) {
                    case 0: store.undo(); break;
                    case 1: store.redo(); break;
                    case 2: store.mutate ([&] (Project& p) { if (! p.tracks.empty()) p.tracks[rng() % p.tracks.size()].volume = (double) (rng() % 100) / 100.0; }); break;
                    default: store.mutate ([&] (Project& p) { if (! p.tracks.empty() && ! p.tracks[0].clips.empty()) p.tracks[0].clips.pop_back(); }); break;
                }
            }
        });
        check ("undo and redo keep the project sound", broken (store.project).empty(), broken (store.project));

        // 4. Every tool Claude can call, with made-up and hostile arguments.
        int calls = 0, threw = 0;
        const Json& tools = Commands::tools();
        for (int pass = 0; pass < 6; ++pass)
            for (auto& t : tools) {
                const std::string name = t.value ("name", "");
                if (name.empty() || name == "export" || name.rfind ("debug_", 0) == 0) continue;
                const Json args = fuzzValue (t.contains ("input_schema") ? t["input_schema"] : Json::object(), rng, idsIn (store.project));
                step ("tool " + name + " " + args.dump().substr (0, 160));
                try { c.call (name, args); } catch (const std::exception&) { ++threw; } catch (...) { ++threw; check ("tool " + name, false, "threw something that is not an exception"); }
                ++calls;
                if (const auto b = broken (store.project); ! b.empty()) { check ("tool " + name + " keeps the project sound", false, b + " after " + args.dump().substr (0, 200)); store.undo(); }
            }
        check ("every tool survives made-up arguments", true, std::to_string (calls) + " calls, " + std::to_string (threw) + " refused with an error");
        guarded ("export once after the storm", [&] { c.call ("export", { { "format", "stereo" } }); });

        // 5. Broken session files must be refused, never crash.
        const std::vector<std::pair<std::string, std::string>> bad = {
            { "empty", "" }, { "not json", "this is not json" }, { "cut short", R"({"name":"x","tracks":[{"id":"A","clips":[{"start":)" },
            { "wrong types", R"({"name":5,"tracks":"no","duration":"long","spaces":7})" },
            { "huge numbers", R"({"name":"x","duration":1e308,"tracks":[{"id":"A","name":"T","kind":"fx","clips":[{"id":"C","start":-1e308,"duration":1e308,"takes":[]}]}]})" },
            { "missing audio", R"({"name":"x","duration":10,"tracks":[{"id":"A","name":"T","kind":"fx","clips":[{"id":"C","name":"gone","start":1,"duration":2,"takes":[{"id":"K","file":"Audio/none.wav","prompt":""}],"activeTake":0}]}]})" },
            { "null everywhere", R"({"name":null,"duration":null,"tracks":[null,{"id":null,"clips":[null]}]})" },
            { "deep nesting", std::string (5000, '[') + std::string (5000, ']') },
        };
        for (auto& [label, text] : bad) {
            const Path f = work / pathFrom ("Broken " + label);
            fs::create_directories (f, ec);
            { std::ofstream o (f / "project.json", std::ios::binary); o << text; }
            guarded ("open a broken session (" + label + ")", [&] { Sessions::open (store, f); });
            check ("a broken session (" + label + ") leaves momolay working", broken (store.project).empty() && ! store.folder.empty(), broken (store.project));
        }

        // 6. The engine: rest, rebuild for other shapes, many quick plays.
        guarded ("engine: rest and rebuild 30 times", [&] {
            for (int k = 0; k < 30; ++k) {
                store.engine().rest();
                store.mutate ([&] (Project& p) { if (k % 2) { Track t; t.name = "Extra " + std::to_string (k); t.kind = TrackKind::fx; p.tracks.push_back (t); } else if (p.tracks.size() > 1) p.tracks.pop_back(); });
                store.engine().play ((rng() % 1000) / 1000.0);
                store.engine().stop();
            }
        });
        if (fs::exists (film)) guarded ("import a film and switch sessions while its sound loads", [&] {
            Sessions::importVideo (store, film);
            if (! made.empty() && fs::exists (made.back() / "project.json")) Sessions::open (store, made.back());
            std::this_thread::sleep_for (std::chrono::milliseconds (300));
        });
        guarded ("close every tab", [&] { auto tabs = store.tabs; for (auto& t : tabs) Sessions::closeTab (store, t); });
        step ("closing the store");
    }

    finished = true;
    watchdog.join();
    net::intercept = nullptr;
    fs::remove_all (work, ec);
    std::printf ("\n%d passed, %d failed\n%s\n", passes, failures, failures ? "SOME FAILED" : "ALL PASSED");
    return failures ? 1 : 0;
}

} // namespace mt::StressTest
