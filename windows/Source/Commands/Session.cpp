#include "Session.h"
#include "Services/Secrets.h"
#include "Engine/Exporter.h"
#include "DSP/AudioCache.h"
#include "Media/Media.h"
#include "UI/Timeline/Steps.h"
#include "UI/Timeline/TimelineEdits.h"
#include <future>
#include <random>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace mt::ops {

using cmd::onUi;

namespace {
std::string shortId() { return newId().substr (0, 8); }
std::string prefixChars (const std::string& s, size_t n) {
    // The first n characters, not bytes.
    size_t i = 0, count = 0;
    while (i < s.size() && count < n) { ++i; while (i < s.size() && ((unsigned char) s[i] & 0xC0) == 0x80) ++i; ++count; }
    return s.substr (0, i);
}
size_t charCount (const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}
bool writeBytes (const Path& file, const std::string& data) {
    std::error_code ec;
    std::filesystem::create_directories (file.parent_path(), ec);
    std::ofstream f (file, std::ios::binary | std::ios::trunc);
    f.write (data.data(), (std::streamsize) data.size());
    return (bool) f;
}
Clip* findClip (Project& p, const Uuid& id) {
    auto l = p.locateClip (id);
    return l ? &p.tracks[(size_t) l->first].clips[(size_t) l->second] : nullptr;
}
std::mt19937& rng() { static thread_local std::mt19937 g { std::random_device {}() }; return g; }
double uniform (double a, double b) { return std::uniform_real_distribution<double> (a, b) (rng()); }
}

// MARK: - Interface thread

Path subfolder (Store& s, const std::string& name) {
    auto u = s.folder / pathFrom (name);
    std::error_code ec;
    std::filesystem::create_directories (u, ec);
    return u;
}

Path videoURL (const Store& s) { return tl::videoFile (s); }

Uuid addTrack (Store& s, TrackKind kind, std::optional<std::string> name) {
    Track t;
    t.name = name ? *name : title (kind);
    t.kind = kind;
    t.spatial = kind == TrackKind::foley || kind == TrackKind::fx;
    if (kind == TrackKind::music || kind == TrackKind::dialogue) t.spaceMode = SpaceMode::dry;
    s.mutate ([t] (Project& p) { p.tracks.push_back (t); });
    return t.id;
}

Uuid addSpace (Store& s, const SpaceTemplate& t) {
    if (auto* e = s.project.spaceNamed (t.name)) return e->id;
    Space sp = t.space;
    sp.id = newId();
    s.mutate ([sp] (Project& p) { p.spaces.push_back (sp); });
    return sp.id;
}

Uuid addCue (Store& s, const std::string& prompt, const Uuid& track, double start, double duration, bool loop, std::optional<std::string> name,
             double fadeIn, double fadeOut, double gain) {
    Clip c;
    c.name = name ? *name : prefixChars (prompt, 40);
    c.start = start;
    c.duration = duration;
    c.prompt = prompt;
    c.loop = loop;
    c.fadeIn = fadeIn;
    c.fadeOut = fadeOut;
    c.gain = gain;
    s.mutate ([c, track] (Project& p) { int i = p.trackIndex (track); if (i >= 0) p.tracks[(size_t) i].clips.push_back (c); });
    return c.id;
}

std::vector<Uuid> missingCues (const Project& p) {
    // Spoken lines wait until a voice is chosen; they are never made as sound effects.
    std::vector<const Clip*> out;
    for (auto& t : p.tracks)
        for (auto& c : t.clips) {
            if (! c.takes.empty() || c.pending != 0 || c.prompt.empty()) continue;
            if (t.kind == TrackKind::dialogue && ! c.voiceID) continue;
            out.push_back (&c);
        }
    std::stable_sort (out.begin(), out.end(), [] (auto* a, auto* b) { return a->start < b->start; });
    std::vector<Uuid> ids;
    for (auto* c : out) ids.push_back (c->id);
    return ids;
}

bool crossfade (Store& s, const Uuid& id, std::optional<double> length, std::optional<FadeShape> shape) {
    auto l = s.project.locateClip (id);
    if (! l) return false;
    auto x = s.project.tracks[(size_t) l->first].crossfadePartner (id);
    if (! x) { s.say ("Select a clip that touches or overlaps another clip on its track, then crossfade."); return false; }
    double target = length ? *length : (x->length() > 0.01 ? x->length() : 0.1);
    auto fit = x->fitted (target, x->centre());
    if (! fit) { s.say ("Neither clip has spare audio to overlap. Trim one back, then crossfade."); return false; }
    auto pair = x->applied (fit->first, fit->second, shape.value_or (FadeShape::equalPower));
    s.mutate ([pair] (Project& p) { tl::put (pair, p); });
    return true;
}

void moveTrackTo (Project& p, const Uuid& id, int position) {
    int from = p.trackIndex (id);
    if (from < 0) return;
    auto own = p.tracks[(size_t) from].groupID;
    auto rest = p.tracks;
    rest.erase (rest.begin() + from);
    int at = clamp (position, 0, (int) rest.size());
    std::optional<Uuid> above = at > 0 ? rest[(size_t) at - 1].groupID : std::nullopt;
    std::optional<Uuid> below = at < (int) rest.size() ? rest[(size_t) at].groupID : std::nullopt;
    std::optional<Uuid> group;
    if (above && above == below) group = above;
    else if (own && (own == above || own == below)) group = own;
    tl::moveTrack (p, id, at >= from ? at + 1 : at, group);
}

void setFormat (Store& s, MixFormat f) {
    if (f != s.project.format()) s.mutate ([f] (Project& p) { p.mixFormat = f; });
    s.setMonitor (f == MixFormat::stereo ? MonitorMode::stereo : MonitorMode::spatial);
}

void setLoop (Store& s, double start, double end) {
    quiet (s, [=] (Project& p) { p.loopStart = std::max (0.0, start); p.loopEnd = std::min (p.duration, end); });
    if (end - start > 0.05) s.setLoop (true);
}

void clearLoop (Store& s) {
    quiet (s, [] (Project& p) { p.loopStart.reset(); p.loopEnd.reset(); });
    s.setLoop (false);
}

void importIR (Store& s, const Path& source, const Uuid& id) {
    auto dest = subfolder (s, "IR") / pathFrom (shortId() + "-" + utf8 (source.filename()));
    std::error_code ec;
    std::filesystem::copy_file (source, dest, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) { s.say ("Could not copy " + utf8 (source.filename()) + ".", true); return; }
    if (Media::duration (dest) <= 0) {
        std::filesystem::remove (dest, ec);
        s.say (utf8 (source.filename()) + " is not a readable audio file.", true);
        return;
    }
    auto rel = "IR/" + utf8 (dest.filename());
    s.mutate ([id, rel] (Project& p) { for (auto& sp : p.spaces) if (sp.id == id) sp.ir = rel; });
}

void quiet (Store& s, const std::function<void (Project&)>& change) {
    change (s.project);
    s.engine().update (s.project, s.folder, true);
    s.save();
    s.changed();
}

void setBusy (Store& s, const std::string& text) {
    onUi ([&] { s.busy = text; s.changed(); });
}

// MARK: - Takes

void fetchTakes (Store& s, const Uuid& clipID, int count, double influence, bool marked) {
    std::optional<Clip> clip;
    std::optional<VoiceSettings> voiceSettings;
    Path audio;
    onUi ([&] {
        if (auto l = s.project.locateClip (clipID)) clip = s.project.tracks[(size_t) l->first].clips[(size_t) l->second];
        if (! clip) return;
        voiceSettings = s.project.voice;
        audio = subfolder (s, "Audio");
        if (! marked) quiet (s, [&] (Project& p) { if (auto* c = findClip (p, clipID)) { c->pending += count; c->error.reset(); } });
    });
    if (! clip) return;
    // ElevenLabs makes 0.5 to 30 s. Longer beds are generated as loops and tiled.
    const double genDuration = std::min (30.0, std::max (0.5, clip->duration));
    std::vector<std::future<void>> jobs;
    for (int i = 0; i < count; ++i)
        jobs.push_back (std::async (std::launch::async, [&, c = *clip] {
            std::optional<Take> take;
            std::string error;
            try {
                auto r = c.voiceID ? ElevenLabs::speech (c.prompt, *c.voiceID, voiceSettings ? &*voiceSettings : nullptr)
                                   : ElevenLabs::soundEffect (c.prompt, genDuration, influence, c.loop);
                auto file = audio / pathFrom ((c.voiceID ? "voice-" : "gen-") + shortId() + "." + r.ext);
                if (! writeBytes (file, r.data)) throw ServiceError ("The sound could not be saved.");
                double d = Media::duration (file);
                if (d <= 0) throw ServiceError ("ElevenLabs returned audio that could not be read.");
                Take t;
                t.file = "Audio/" + utf8 (file.filename());
                t.duration = d;
                take = t;
            } catch (const std::exception& e) { error = e.what(); }
            onUi ([&] {
                quiet (s, [&] (Project& p) {
                    auto* x = findClip (p, clipID);
                    if (! x) return;
                    x->pending = std::max (0, x->pending - 1);
                    if (take) x->takes.push_back (*take); else x->error = error;
                });
            });
        }));
    for (auto& j : jobs) j.wait();
    if (clip->voiceID) onUi ([&] { fitVoice (s, clipID); });
    onUi ([&] {
        if (auto* x = findClip (s.project, clipID); x && x->error && x->takes.empty()) s.say (*x->error, true);
    });
}

void moreTakes (Store& s, const Uuid& id, int count, double influence, std::optional<double> duration) {
    if (duration) onUi ([&] { s.mutate ([&] (Project& p) { if (auto* c = findClip (p, id)) c->duration = std::min (30.0, std::max (0.5, *duration)); }); });
    fetchTakes (s, id, count, influence, false);
}

Uuid generate (Store& s, const std::string& prompt, const Uuid& track, double start, double duration, int takes, bool loop, double influence,
               std::optional<std::string> name, double fadeIn, double fadeOut, double gain) {
    Clip c;
    c.name = name ? *name : prefixChars (prompt, 40);
    c.start = start;
    c.duration = duration;
    c.prompt = prompt;
    c.loop = loop;
    c.fadeIn = fadeIn;
    c.fadeOut = fadeOut;
    c.gain = gain;
    c.pending = takes;
    onUi ([&] { s.mutate ([&] (Project& p) { int i = p.trackIndex (track); if (i >= 0) p.tracks[(size_t) i].clips.push_back (c); }); });
    fetchTakes (s, c.id, takes, influence, true);
    return c.id;
}

std::pair<int, int> generateMissing (Store& s, int takes) {
    static std::atomic<bool> generatingAll { false };
    if (! Secrets::has (Secrets::Key::elevenLabs)) {
        onUi ([&] { s.say ("Add your ElevenLabs API key in Settings to generate sounds.", true); s.showSettings = true; s.changed(); });
        return { 0, 0 };
    }
    if (generatingAll.exchange (true)) return { 0, 0 };
    int done = 0, failed = 0;
    std::map<std::string, std::vector<Take>> made;
    std::vector<Uuid> ids;
    onUi ([&] { ids = missingCues (s.project); });
    for (auto& id : ids) {
        std::optional<Clip> clip;
        onUi ([&] { if (auto* c = findClip (s.project, id)) clip = *c; });
        if (! clip) continue;
        auto key = clip->prompt + (clip->loop ? "|loop" : "");
        // A shared take must be long enough for this cue, unless it loops.
        if (auto it = made.find (key); it != made.end() && (clip->loop || (it->second.empty() ? 0 : it->second[0].duration) >= clip->duration - 0.05)) {
            // Same sound asked for twice (a second footstep, the closing clap): reuse the takes, start on a different one.
            auto shared = it->second;
            onUi ([&] { quiet (s, [&] (Project& p) { if (auto* c = findClip (p, id)) { c->takes = shared; c->activeTake = std::min ((int) shared.size() - 1, 1); } }); });
            ++done;
            continue;
        }
        moreTakes (s, id, takes);
        std::vector<Take> got;
        onUi ([&] { if (auto* c = findClip (s.project, id)) got = c->takes; });
        if (! got.empty()) { made[key] = got; ++done; } else ++failed;
    }
    if (done > 0 || failed > 0)
        onUi ([&] {
            s.say (failed == 0 ? "Generated " + std::to_string (done) + (done == 1 ? " sound." : " sounds.")
                               : "Generated " + std::to_string (done) + ", " + std::to_string (failed) + " failed. Select a red clip to see why.", failed > 0);
        });
    generatingAll = false;
    return { done, failed };
}

// MARK: - Music

namespace {
std::vector<std::string> terms (const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] { auto t = trim (cur); if (! t.empty()) out.push_back (t); cur.clear(); };
    for (char c : text) { if (c == ',' || c == ';' || c == '\n') flush(); else cur += c; }
    flush();
    return out;
}
bool has (const std::vector<std::string>& v, const std::string& x) { return std::find (v.begin(), v.end(), x) != v.end(); }
std::string replaceAll (std::string s, const std::string& a, const std::string& b) {
    for (size_t i = 0; (i = s.find (a, i)) != std::string::npos; i += b.size()) s.replace (i, a.size(), b);
    return s;
}
}

MusicPlan musicPlan (const Project& project, const std::string& style, std::optional<std::vector<MusicSection>> given, const MusicOptions& o, double playhead) {
    std::vector<std::string> overall;
    for (auto* t : { &o.genre, &o.mood, &o.instruments, &style }) for (auto& x : terms (*t)) overall.push_back (x);
    if (o.tempo) overall.push_back (std::to_string (*o.tempo) + " BPM");
    { std::vector<std::string> d; for (auto& x : overall) if (! has (d, x)) d.push_back (x); overall = d; }
    Range range { 0, project.duration };
    if (o.loopOnly) if (auto l = project.loopRange()) range = *l;
    // A length set by hand: that much music from the playhead (from the loop's start when only the loop is scored).
    if (! given && o.length) {
        double from = o.loopOnly && project.loopRange() ? range.lo : std::max (0.0, playhead);
        range = { from, from + std::min (600.0, std::max (3.0, *o.length)) };
    }
    std::vector<MusicSection> sections;
    if (given) sections = *given;
    else if (o.followScenes) {
        auto sc = project.scenes;
        std::stable_sort (sc.begin(), sc.end(), [] (auto& a, auto& b) { return a.start < b.start; });
        for (auto& x : sc) sections.push_back ({ x.start, x.end, x.name, {} });
    }
    if (! given) {
        std::vector<MusicSection> kept;
        for (auto& x : sections) if (x.end > range.lo && x.start < range.hi) kept.push_back (x);
        sections = kept;
    }
    // Scenes stop where the picture does. Music asked to run longer carries on in the last scene's mood.
    if (! given && o.length && ! sections.empty()) {
        double t = 0;
        for (auto& x : sections) t = std::max (t, x.end);
        if (t < range.hi - 0.01) {
            auto cue = sections.back().cue;
            while (t < range.hi - 0.01) { double e = std::min (range.hi, t + 120); sections.push_back ({ t, e, cue, {} }); t = e; }
        }
    }
    if (sections.empty()) {
        // One continuous piece, cut only where the two-minute limit forces it.
        for (double t = range.lo; t < range.hi - 0.01;) { double e = std::min (range.hi, t + 120); sections.push_back ({ t, e, project.name, {} }); t = e; }
    }
    std::stable_sort (sections.begin(), sections.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    // The music model needs sections of 3 s to 2 min and at most 30 of them: fold short ones into their neighbour.
    std::vector<MusicSection> merged;
    for (auto s : sections) {
        s.start = std::max (range.lo, s.start);
        s.end = std::min (range.hi, s.end);
        if (! (s.end > s.start)) continue;
        if (! merged.empty()) {
            auto& last = merged.back();
            if ((last.end - last.start < 3) || (s.end - s.start < 3 && last.end - last.start + s.end - s.start <= 120)) {
                last.end = s.end;
                for (auto& x : s.styles) if (! has (last.styles, x)) last.styles.push_back (x);
                continue;
            }
        }
        merged.push_back (s);
    }
    while (merged.size() > 30) {
        size_t best = 0;
        for (size_t i = 1; i + 1 < merged.size(); ++i)
            if (merged[i].end - merged[i].start < merged[best].end - merged[best].start) best = i;
        merged[best].end = merged[best + 1].end;
        merged.erase (merged.begin() + (long) best + 1);
    }
    if (merged.empty()) throw ServiceError ("There is nothing to score yet.");
    MusicPlan plan;
    plan.start = merged.front().start;
    plan.length = merged.back().end - plan.start;
    if (plan.length < 3) throw ServiceError ("That stretch is too short to score (under 3 seconds).");
    // Lyrics are sung in order, shared out across the sections by length.
    std::vector<std::string> lines;
    if (o.vocals)
        for (auto& l : split (o.lyrics, '\n')) { auto x = prefixChars (l, 200); if (! trim (x).empty()) lines.push_back (x); }
    size_t nextLine = 0;
    auto avoid = terms (o.avoid);
    if (! o.vocals) for (const char* x : { "vocals", "singing", "lyrics", "spoken word", "choir" }) if (! has (avoid, x)) avoid.push_back (x);
    for (size_t i = 0; i < merged.size(); ++i) {
        auto& s = merged[i];
        auto styles = s.styles;
        if (i == 0 || styles.empty()) {
            auto st = overall;
            for (auto& x : styles) if (! has (overall, x)) st.push_back (x);
            styles = st;
        }
        if (! o.vocals) {
            bool inst = false;
            for (auto& x : styles) if (lower (x).find ("instrumental") != std::string::npos) inst = true;
            if (! inst) styles.push_back ("instrumental");
        }
        if (styles.empty()) styles = { "cinematic" };
        // The text is a section label, then lyric lines. Anything else written here would be sung.
        auto label = replaceAll (replaceAll (replaceAll (s.cue, "[", ""), "]", ""), "\n", " ");
        std::string text = "[" + (o.vocals ? prefixChars (label, 40) : std::string ("Instrumental")) + "]";
        if (! lines.empty()) {
            long share = i == merged.size() - 1 ? (long) lines.size() - (long) nextLine
                                                : (long) std::llround ((double) lines.size() * (s.end - s.start) / plan.length);
            size_t end = std::min (lines.size(), nextLine + (size_t) std::max (0L, share));
            std::vector<std::string> take (lines.begin() + (long) nextLine, lines.begin() + (long) end);
            nextLine += take.size();
            for (size_t k = 0; k < take.size() && k < 28; ++k) text += "\n" + take[k];
        }
        Json pos = Json::array(), neg = Json::array();
        for (size_t k = 0; k < styles.size() && k < 50; ++k) pos.push_back (styles[k]);
        for (size_t k = 0; k < avoid.size() && k < 50; ++k) neg.push_back (avoid[k]);
        plan.chunks.push_back ({ { "text", text },
                                 { "duration_ms", std::min<int64_t> (120000, std::max<int64_t> (3000, std::llround ((s.end - s.start) * 1000))) },
                                 { "positive_styles", pos }, { "negative_styles", neg },
                                 { "context_adherence", o.strict ? "high" : "medium" } });
    }
    for (size_t i = 0; i < overall.size(); ++i) plan.prompt += (i ? ", " : "") + overall[i];
    return plan;
}

Uuid composeMusic (Store& s, const std::string& style, std::optional<std::vector<MusicSection>> sections, std::optional<Uuid> track, const MusicOptions& o,
                   std::optional<Uuid> into, std::optional<double> from) {
    MusicPlan plan;
    Uuid trackID;
    Clip clip;
    Path audio;
    bool another = false;
    onUi ([&] {
        // `from` stands in for the playhead: musicPlan starts a hand-set length there (loopOnly is off when it is given).
        plan = musicPlan (s.project, style, sections, o, from ? *from : s.playhead());
        if (into && s.project.locateClip (*into)) {
            // Another take of a piece that is already there.
            another = true;
            clip = *findClip (s.project, *into);
            quiet (s, [&] (Project& p) { if (auto* c = findClip (p, *into)) { c->pending += 1; c->error.reset(); } });
            audio = subfolder (s, "Audio");
            return;
        }
        if (track && s.project.trackIndex (*track) >= 0) trackID = *track;
        else {
            for (auto& t : s.project.tracks) if (t.kind == TrackKind::music) { trackID = t.id; break; }
            if (trackID.empty()) trackID = addTrack (s, TrackKind::music, "Music");
        }
        clip.name = "Score";
        clip.start = plan.start;
        clip.duration = plan.length;
        clip.prompt = plan.prompt;
        clip.fadeIn = 0.05;
        clip.fadeOut = 0.8;
        clip.gain = -6;
        clip.pending = 1;
        s.mutate ([&] (Project& p) { int i = p.trackIndex (trackID); if (i >= 0) p.tracks[(size_t) i].clips.push_back (clip); });
        audio = subfolder (s, "Audio");
    });
    try {
        auto r = ElevenLabs::music (plan.chunks);
        auto file = audio / pathFrom ("music-" + shortId() + "." + r.ext);
        if (! writeBytes (file, r.data)) throw ServiceError ("The music could not be saved.");
        double d = Media::duration (file);
        if (d <= 0) throw ServiceError ("ElevenLabs returned music that could not be read.");
        onUi ([&] {
            quiet (s, [&] (Project& p) {
                auto* c = findClip (p, clip.id);
                if (! c) return;
                c->pending = std::max (0, c->pending - 1);
                Take t; t.file = "Audio/" + utf8 (file.filename()); t.duration = d;
                c->takes.push_back (t);
                c->duration = std::min (plan.length, d);
                if (another) {
                    // The new piece becomes the one that plays, placed where it was asked for.
                    c->activeTake = (int) c->takes.size() - 1;
                    c->start = plan.start;
                    c->loop = false;
                }
            });
        });
    } catch (const std::exception& e) {
        std::string m = e.what();
        onUi ([&] { quiet (s, [&] (Project& p) { if (auto* c = findClip (p, clip.id)) { c->pending = std::max (0, c->pending - 1); c->error = m; } }); });
        throw;
    }
    return clip.id;
}

void recompose (Store& s, const Uuid& clipID, std::optional<double> length) {
    std::optional<Clip> clip;
    Uuid track;
    MusicOptions o;
    onUi ([&] {
        auto l = s.project.locateClip (clipID);
        if (! l) return;
        clip = s.project.tracks[(size_t) l->first].clips[(size_t) l->second];
        track = s.project.tracks[(size_t) l->first].id;
        o = s.project.music.value_or (MusicOptions {});
    });
    if (! clip) return;
    // The clip's own description is the style; how it is sung and what to leave out come from the session's music settings.
    o.genre = clip->prompt; o.mood.clear(); o.instruments.clear(); o.tempo.reset();
    o.loopOnly = false;
    o.length = length;
    composeMusic (s, "", std::nullopt, track, o, clipID, length ? std::optional<double> (clip->start) : std::nullopt);
}

std::vector<AmbienceRange> ambienceRanges (const Project& p, const Uuid& id) {
    auto scenes = p.scenes;
    std::stable_sort (scenes.begin(), scenes.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    std::vector<AmbienceRange> ranges;
    for (size_t i = 0; i < scenes.size(); ++i) {
        auto& sc = scenes[i];
        if (sc.spaceID != id) continue;
        const bool hasNext = i + 1 < scenes.size();
        double lead = i > 0 ? sc.transition : 0.3;
        double tail = hasNext ? scenes[i + 1].transition : 0.5;
        double start = std::max (0.0, sc.start - (i > 0 ? lead / 2 : 0));
        double end = std::min (p.duration, sc.end + (hasNext ? tail / 2 : 0));
        if (! ranges.empty() && ranges.back().end >= start - 0.02) { ranges.back().end = end; ranges.back().fadeOut = tail; }
        else ranges.push_back ({ start, end, lead, tail });
    }
    return ranges;
}

int fillAmbience (Store& s, const Uuid& id) {
    std::string prompt, name;
    std::vector<AmbienceRange> ranges;
    Uuid track;
    bool keyless = false;
    onUi ([&] {
        auto* sp = s.project.space (std::optional<Uuid> (id));
        if (! sp || sp->ambiencePrompt.empty()) return;
        if (! Secrets::has (Secrets::Key::elevenLabs)) { keyless = true; s.say ("Add your ElevenLabs API key in Settings to generate sounds.", true); return; }
        prompt = sp->ambiencePrompt;
        name = sp->name;
        ranges = ambienceRanges (s.project, id);
        if (ranges.empty()) return;
        for (auto& t : s.project.tracks) if (t.kind == TrackKind::ambience) { track = t.id; break; }
        if (track.empty()) track = addTrack (s, TrackKind::ambience);
    });
    if (keyless || ranges.empty()) return 0;
    std::vector<std::future<void>> jobs;
    for (auto r : ranges)
        jobs.push_back (std::async (std::launch::async, [&, r] {
            generate (s, prompt, track, r.start, r.end - r.start, 2, true, 0.3, name, r.fadeIn, r.fadeOut, -6);
        }));
    for (auto& j : jobs) j.wait();
    return (int) ranges.size();
}

// MARK: - Footsteps

std::string stepsPrompt (const std::string& prompt) {
    auto l = lower (prompt);
    return l.find ("step") != std::string::npos || l.find ("walk") != std::string::npos
        ? prompt : "footsteps walking at a slow steady pace, " + prompt + ", single person, close, dry, clear separate steps, no other sound";
}

int placeSteps (Store& s, const Uuid& track, std::vector<double> times, const std::string& prompt, std::optional<Uuid> source, double gain,
                double variation, std::optional<std::pair<double, double>> replace) {
    double duration = 0;
    bool trackOk = false;
    std::optional<Take> sourceTake;
    Path folder;
    onUi ([&] {
        duration = s.project.duration;
        trackOk = s.project.trackIndex (track) >= 0;
        folder = s.folder;
        if (source) if (auto* c = findClip (s.project, *source)) if (auto* t = c->take()) sourceTake = *t;
    });
    std::vector<double> kept;
    for (double t : times) if (t >= 0 && t < duration) kept.push_back (t);
    std::sort (kept.begin(), kept.end());
    times = kept;
    if (times.empty()) throw ServiceError ("There are no step times to place.");
    if (! trackOk) throw ServiceError ("That track no longer exists.");
    struct Entry { Take take; tl::Steps::Slice slice; };
    std::vector<Entry> bank;
    std::mutex bankLock;
    auto add = [&] (const Take& take) {
        auto file = isAbsolute (take.file) ? pathFrom (take.file) : folder / pathFrom (take.file);
        auto found = tl::Steps::slices (file);
        std::lock_guard g (bankLock);
        if (found.empty())
            if (auto m = Commands::measure (file))
                bank.push_back ({ take, { std::max (0.0, (*m)["onset"] - 0.004), std::min (0.6, take.duration), 0.1 } });
        for (auto& x : found) bank.push_back ({ take, x });
    };
    if (sourceTake) add (*sourceTake);
    else {
        if (! Secrets::has (Secrets::Key::elevenLabs)) throw ServiceError ("Add your ElevenLabs API key in Settings to generate footsteps.");
        setBusy (s, "Recording footsteps");
        Path audio;
        onUi ([&] { audio = subfolder (s, "Audio"); });
        auto text = stepsPrompt (prompt);
        // Two walks give a dozen or more different steps to draw from.
        std::vector<std::future<void>> jobs;
        std::string failure;
        for (int i = 0; i < 2; ++i)
            jobs.push_back (std::async (std::launch::async, [&] {
                try {
                    auto r = ElevenLabs::soundEffect (text, 7, 0.5, false);
                    auto file = audio / pathFrom ("steps-" + shortId() + "." + r.ext);
                    writeBytes (file, r.data);
                    Take t; t.file = "Audio/" + utf8 (file.filename()); t.duration = Media::duration (file);
                    if (t.duration > 0) add (t);
                } catch (const std::exception& e) { std::lock_guard g (bankLock); failure = e.what(); }
            }));
        for (auto& j : jobs) j.wait();
        setBusy (s, "");
        if (! failure.empty()) throw ServiceError (failure);
    }
    if (bank.empty()) throw ServiceError ("No separate steps could be found in that sound.");
    std::vector<double> peaks;
    for (auto& b : bank) peaks.push_back (b.slice.peak);
    std::sort (peaks.begin(), peaks.end());
    const double median = peaks[peaks.size() / 2];
    std::vector<Clip> clips;
    auto shuffled = [&] { std::vector<int> v (bank.size()); for (size_t i = 0; i < v.size(); ++i) v[i] = (int) i; std::shuffle (v.begin(), v.end(), rng()); return v; };
    int last = -1;
    auto order = shuffled();
    for (size_t i = 0; i < times.size(); ++i) {
        const double t = times[i];
        if (order.empty()) order = shuffled();
        int pick = order.back(); order.pop_back();
        if (pick == last && ! order.empty()) { order.insert (order.begin(), pick); pick = order.back(); order.pop_back(); }
        last = pick;
        auto& b = bank[(size_t) pick];
        // Never let a step run into the next one.
        const double room = i + 1 < times.size() ? std::max (0.08, times[i + 1] - t - 0.01) : 1;
        Clip c;
        c.name = "Step " + std::to_string (i + 1);
        c.start = std::max (0.0, t - 0.004);
        c.duration = std::min (b.slice.length + 0.04, room);
        c.offset = b.slice.start;
        c.takes = { b.take };
        c.fadeIn = 0.002;
        c.fadeOut = std::min (0.05, c.duration / 3);
        const double level = std::max (-6.0, std::min (6.0, linearToDb (median / std::max (0.0001, b.slice.peak))));
        c.gain = gain + level + uniform (-1.5, 1.5) * variation * 2;
        const double rate = 1 + uniform (-0.05, 0.05) * variation * 2;
        if (std::abs (rate - 1) >= 0.005) c.rate = rate;
        clips.push_back (c);
    }
    onUi ([&] {
        s.mutate ([&] (Project& p) {
            int ti = p.trackIndex (track);
            if (ti < 0) return;
            auto& list = p.tracks[(size_t) ti].clips;
            if (replace) list.erase (std::remove_if (list.begin(), list.end(), [&] (const Clip& c) { return c.start >= replace->first - 0.01 && c.start < replace->second; }), list.end());
            for (auto& c : clips) list.push_back (c);
        });
    });
    return (int) clips.size();
}

// MARK: - The film's own sound

Path extractOriginalAudio (Store& s) {
    Path video, out;
    onUi ([&] {
        video = videoURL (s);
        if (! video.empty()) out = subfolder (s, "Audio") / pathFrom ("original-" + utf8 (video.stem()) + ".wav");
    });
    if (video.empty()) throw ServiceError ("There is no video in the session yet.");
    if (std::filesystem::exists (out) && Media::duration (out) > 0) return out;
    auto info = Media::probeVideo (video);
    if (info && ! info->hasAudio) throw ServiceError ("This video has no sound of its own.");
    auto a = Media::decodeAudio (video);
    if (! a || a->left.empty()) throw ServiceError ("The video's sound could not be read.");
    try { WAV::write (out, { a->left, a->right }); } catch (...) { throw ServiceError ("The video's sound could not be written."); }
    return out;
}

Uuid addOriginalSound (Store& s) {
    setBusy (s, "Reading the film's sound");
    Path file;
    try { file = extractOriginalAudio (s); } catch (...) { setBusy (s, ""); throw; }
    double dur = Media::duration (file);
    Uuid id;
    onUi ([&] {
        s.busy.clear();
        id = addTrack (s, TrackKind::fx, "Original sound");
        s.mutate ([&] (Project& p) {
            int i = p.trackIndex (id);
            if (i < 0) return;
            auto& t = p.tracks[(size_t) i];
            t.spaceMode = SpaceMode::dry; t.spatial = false; t.mute = true;
            Clip c;
            c.name = "Original sound"; c.start = 0; c.duration = dur; c.fadeIn = 0; c.fadeOut = 0;
            Take tk; tk.file = "Audio/" + utf8 (file.filename()); tk.duration = dur;
            c.takes = { tk };
            t.clips = { c };
        });
    });
    return id;
}

namespace {
/// Unpacks a zip with the tar.exe that ships with Windows 10 and later.
bool unzip (const Path& archive, const Path& into) {
#ifdef _WIN32
    std::wstring cmd = L"tar.exe -xf \"" + archive.wstring() + L"\" -C \"" + into.wstring() + L"\"";
    STARTUPINFOW si { sizeof (si) };
    PROCESS_INFORMATION pi {};
    if (! CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject (pi.hProcess, 120000);
    DWORD code = 1;
    GetExitCodeProcess (pi.hProcess, &code);
    CloseHandle (pi.hThread);
    CloseHandle (pi.hProcess);
    return code == 0;
#else
    return false;
#endif
}
}

namespace {
/// Sends a file to ElevenLabs, unpacks the stems it returns and puts each on a new track in one group (Store.layStems).
/// `make` builds each stem's clip from its title, length and path in the session.
std::vector<std::string> layStems (Store& s, const Path& file, const std::string& prefix, const std::string& group, bool muted,
                                   const std::function<Clip (const std::string&, double, const std::string&)>& make) {
    auto zip = ElevenLabs::stems (file);
    Path audio;
    onUi ([&] { audio = subfolder (s, "Audio"); });
    auto workName = "stems-" + shortId();
    auto work = audio / pathFrom (workName);
    std::error_code ec;
    std::filesystem::create_directories (work, ec);
    auto archive = work / "stems.zip";
    writeBytes (archive, zip);
    unzip (archive, work);
    std::filesystem::remove (archive, ec);
    std::vector<Path> found;
    for (auto& e : std::filesystem::recursive_directory_iterator (work, ec)) {
        auto ext = lower (utf8 (e.path().extension()));
        if ((ext == ".mp3" || ext == ".wav" || ext == ".m4a" || ext == ".flac" || ext == ".opus") && Media::duration (e.path()) > 0) found.push_back (e.path());
    }
    std::sort (found.begin(), found.end(), [] (auto& a, auto& b) { return utf8 (a.filename()) < utf8 (b.filename()); });
    if (found.empty()) throw ServiceError ("ElevenLabs returned no stems.");
    std::vector<std::string> names;
    onUi ([&] {
        s.mutate ([&] (Project& p) {
            std::vector<Uuid> ids;
            for (auto& f : found) {
                auto stem = lower (utf8 (f.stem()));
                bool vocal = stem.find ("vocal") != std::string::npos, other = stem.find ("other") != std::string::npos;
                auto title = vocal ? std::string ("Voice") : other ? std::string ("Other (effects, pads)") : stem;
                if (! vocal && ! other && ! title.empty()) title[0] = (char) std::toupper ((unsigned char) title[0]);
                Track t;
                t.name = prefix + " \xc2\xb7 " + title;
                t.kind = vocal ? TrackKind::dialogue : other ? TrackKind::fx : TrackKind::music;
                t.spaceMode = SpaceMode::dry;
                double d = Media::duration (f);
                auto rel = std::filesystem::relative (f, work, ec);
                std::string path = "Audio/" + workName + "/" + utf8 (rel.empty() ? f.filename() : rel);
                for (auto& ch : path) if (ch == '\\') ch = '/';
                t.clips = { make (title, d, path) };
                p.tracks.push_back (t);
                names.push_back (title);
                ids.push_back (t.id);
            }
            TrackGroup g;
            g.name = group;
            g.mute = muted;
            if (! p.groups) p.groups.emplace();
            p.groups->push_back (g);
            for (auto& t : p.tracks) if (std::find (ids.begin(), ids.end(), t.id) != ids.end()) t.groupID = g.id;
            p.tidyGroups();
        });
    });
    return names;
}
}

std::vector<std::string> splitOriginalSound (Store& s) {
    if (! Secrets::has (Secrets::Key::elevenLabs)) throw ServiceError ("Add your ElevenLabs API key in Settings to split the film's sound.");
    setBusy (s, "Splitting the film's sound");
    struct Clear { Store& s; ~Clear() { setBusy (s, ""); } } clear { s };
    auto file = extractOriginalAudio (s);
    auto names = layStems (s, file, "Original", "Original sound", true, [] (const std::string& title, double d, const std::string& path) {
        Clip c;
        c.name = title; c.start = 0; c.duration = d; c.fadeIn = 0; c.fadeOut = 0;
        Take tk; tk.file = path; tk.duration = d;
        c.takes = { tk };
        return c;
    });
    onUi ([&] { s.say ("The film's sound is split into " + std::to_string (names.size()) + " stems, muted. Solo one to hear it."); });
    return names;
}

std::vector<std::string> splitClipIntoStems (Store& s, const Uuid& id) {
    if (! Secrets::has (Secrets::Key::elevenLabs)) throw ServiceError ("Add your ElevenLabs API key in Settings to split a sound into stems.");
    std::optional<Clip> clip;
    Path file;
    onUi ([&] {
        if (auto* c = findClip (s.project, id); c && c->take()) { clip = *c; file = s.urlFor (*c->take()); }
    });
    if (! clip) throw ServiceError ("That clip has no sound yet.");
    setBusy (s, "Splitting " + clip->name + " into stems");
    struct Clear { Store& s; ~Clear() { setBusy (s, ""); } } clear { s };
    const Clip src = *clip;
    auto names = layStems (s, file, src.name, src.name + " stems", false, [src] (const std::string& title, double d, const std::string& path) {
        Clip c;
        c.name = title; c.start = src.start; c.duration = std::min (src.duration, std::max (0.05, d - src.offset));
        c.fadeIn = src.fadeIn; c.fadeOut = src.fadeOut;
        Take tk; tk.file = path; tk.duration = d;
        c.takes = { tk };
        c.offset = src.offset;
        c.gain = src.gain;
        return c;
    });
    onUi ([&] {
        s.mutate ([&] (Project& p) { if (auto* c = findClip (p, id)) c->muted = true; });
        s.say (src.name + " is split into " + std::to_string (names.size()) + " stems on their own tracks. The clip itself is muted, so nothing plays twice.");
    });
    return names;
}

// MARK: - Voices

std::vector<SpokenLine> transcribe (Store& s) {
    if (! Secrets::has (Secrets::Key::elevenLabs)) throw ServiceError ("Add your ElevenLabs API key in Settings to transcribe the film.");
    setBusy (s, "Listening for voices");
    struct Clear { Store& s; ~Clear() { setBusy (s, ""); } } clear { s };
    return ElevenLabs::transcribe (extractOriginalAudio (s));
}

std::vector<SpokenLine> transcribeToTrack (Store& s, std::optional<Uuid> track) {
    auto lines = transcribe (s);
    if (lines.empty()) throw ServiceError ("No speech was found in the film's sound.");
    onUi ([&] {
        Uuid id;
        if (track) id = *track;
        else {
            for (auto& t : s.project.tracks) if (t.kind == TrackKind::dialogue) { id = t.id; break; }
            if (id.empty()) id = addTrack (s, TrackKind::dialogue, "Voice-over");
        }
        s.mutate ([&] (Project& p) {
            int i = p.trackIndex (id);
            if (i < 0) return;
            auto& clips = p.tracks[(size_t) i].clips;
            for (auto& l : lines) {
                bool there = false;
                for (auto& c : clips) if (std::abs (c.start - l.start) < 0.05 && c.prompt == l.text) there = true;
                if (there) continue;
                Clip c;
                c.name = l.speaker + ": " + prefixChars (l.text, 30);
                c.start = l.start;
                c.duration = std::max (0.3, l.end - l.start);
                c.prompt = l.text;
                c.fadeIn = 0.005; c.fadeOut = 0.03;
                clips.push_back (c);
            }
        });
        s.say ("Found " + std::to_string (lines.size()) + (lines.size() == 1 ? " spoken line" : " spoken lines") + ". Choose a voice for each, then generate.");
    });
    return lines;
}

Uuid speak (Store& s, const std::string& text, Voice v, const Uuid& track, double start, int takes, std::optional<std::string> name, double gain) {
    if (v.owner) {
        // A shared-library voice has to be in the account before it can speak.
        v.id = ElevenLabs::addShared (*v.owner, v.id, v.name);
        v.owner.reset();
    }
    Clip clip;
    clip.name = name ? *name : v.name + ": " + prefixChars (text, 30);
    clip.start = std::max (0.0, start);
    clip.duration = std::max (0.5, (double) charCount (text) / 14);
    clip.prompt = text;
    clip.voiceID = v.id;
    clip.voiceName = v.name;
    clip.gain = gain;
    clip.fadeIn = 0.005; clip.fadeOut = 0.03;
    onUi ([&] { s.mutate ([&] (Project& p) { int i = p.trackIndex (track); if (i >= 0) p.tracks[(size_t) i].clips.push_back (clip); }); });
    moreTakes (s, clip.id, takes);
    std::optional<Clip> now;
    onUi ([&] { if (auto* c = findClip (s.project, clip.id)) now = *c; });
    if (! now) throw ServiceError ("The clip disappeared.");
    if (now->takes.empty()) throw ServiceError (now->error ? *now->error : "ElevenLabs returned no voice.");
    return clip.id;
}

void fitVoice (Store& s, const Uuid& id) {
    auto* c = findClip (s.project, id);
    if (! c || ! c->take()) return;
    auto take = *c->take();
    auto m = Commands::measure (s.urlFor (take));
    if (! m) return;
    // A spoken take starts after a breath of silence: start the clip on the first sound and make it as long as the line.
    const double onset = std::max (0.0, (*m)["onset"] - 0.02);
    quiet (s, [&] (Project& p) { if (auto* x = findClip (p, id)) { x->offset = onset; x->duration = std::max (0.2, take.duration - onset); } });
}

// MARK: - Cut check

std::vector<CutFinding> checkCuts (Store& s) {
    Project p;
    Path folder, video;
    onUi ([&] { p = s.project; folder = s.folder; video = videoURL (s); s.busy = "Checking the mix at the cuts"; s.changed(); });
    struct Clear { Store& s; ~Clear() { setBusy (s, ""); } } clear { s };
    auto mix = Exporter::render (p, MonitorMode::stereo, Stem::full(), 0, resolverFor (folder));
    // The film's own sound is part of what is heard.
    if (p.videoVolume > 0.001 && ! video.empty())
        if (auto buf = AudioCache::shared().buffer (video)) {
            const float g = (float) p.videoVolume;
            for (size_t i = 0; i < std::min (mix.l.size(), (size_t) buf->frames()); ++i) { mix.l[i] += buf->l[i] * g; mix.r[i] += buf->r[i] * g; }
        }
    std::vector<double> cuts;
    for (auto& sc : p.scenes) if (sc.start > 0) cuts.push_back (sc.start);
    bool limited = false;
    if (p.rack) for (auto& e : *p.rack) if (e.kind == EffectKind::limiter && e.on) limited = true;
    return CutCheck::run (mix.l, mix.r, kRate, cuts, p.duration, p.fps, limited);
}

// MARK: - Dubbing

std::vector<std::pair<std::optional<Uuid>, std::string>> dubSources (const Project& p) {
    std::vector<std::pair<std::optional<Uuid>, std::string>> out;
    if (p.video) out.push_back ({ std::nullopt, "The film's own sound" });
    for (auto& t : p.tracks) {
        bool any = false;
        for (auto& c : t.clips) if (c.take()) any = true;
        if (t.kind == TrackKind::dialogue && any && ! startsWith (t.name, "Dub \xc2\xb7 ")) out.push_back ({ t.id, t.name });
    }
    return out;
}

void dub (Store& s, std::optional<Uuid> source, const std::vector<std::string>& languages, std::function<void (const std::vector<DubJob>&)> progress) {
    std::vector<DubJob> jobs;
    std::mutex lock;
    for (auto& l : languages) jobs.push_back ({ l, "Getting the sound ready" });
    auto tell = [&] { std::vector<DubJob> copy; { std::lock_guard g (lock); copy = jobs; } if (progress) progress (copy); };
    auto set = [&] (const std::string& lang, const std::string& state, bool failed = false, bool done = false) {
        { std::lock_guard g (lock); for (auto& j : jobs) if (j.language == lang) { j.state = state; j.failed = failed; j.done = done; } }
        tell();
    };
    if (! Secrets::has (Secrets::Key::elevenLabs)) { onUi ([&] { s.say ("Add your ElevenLabs API key in Settings to dub.", true); }); return; }
    tell();
    std::string sourceName = "Film", projectName;
    Path file, audio;
    try {
        std::optional<Project> q;
        Path folder;
        onUi ([&] {
            projectName = s.project.name;
            audio = subfolder (s, "Audio");
            folder = s.folder;
            if (! source) return;
            int i = s.project.trackIndex (*source);
            if (i < 0) throw ServiceError ("That track is gone.");
            auto t = s.project.tracks[(size_t) i];
            sourceName = t.name;
            // The sound to send: one track as it stands, dry.
            Project x = s.project;
            t.mute = false; t.solo = false; t.spaceMode = SpaceMode::dry; t.plugins.reset();
            t.automation.clear(); t.volume = 0; t.pan = 0; t.spatial = false; t.groupID.reset();
            x.tracks = { t };
            x.rack = std::vector<Effect> {}; x.masterVolume.reset(); x.videoVolume = 0;
            q = x;
        });
        if (q) {
            file = audio / pathFrom ("dub-source-" + shortId() + ".wav");
            auto mix = Exporter::render (*q, MonitorMode::stereo, Stem::full(), 0.5, resolverFor (folder));
            WAV::write (file, { mix.l, mix.r });
        } else file = extractOriginalAudio (s);
    } catch (const std::exception& e) {
        { std::lock_guard g (lock); for (auto& j : jobs) { j.state = e.what(); j.failed = true; } }
        tell();
        return;
    }
    std::vector<std::future<void>> work;
    for (auto& lang : languages)
        work.push_back (std::async (std::launch::async, [&, lang] {
            try {
                set (lang, "Uploading");
                auto id = Dubbing::start (file, lang, projectName + " " + lang);
                set (lang, "Dubbing");
                // Up to forty minutes: a long film in a busy hour takes a while.
                bool ready = false;
                for (int i = 0; i < 480 && ! ready; ++i) {
                    std::this_thread::sleep_for (std::chrono::seconds (5));
                    auto [state, error] = Dubbing::status (id);
                    if (state == "dubbed") ready = true;
                    else if (state == "failed" || error) throw ServiceError (error ? *error : "ElevenLabs could not dub this.");
                }
                if (! ready) throw ServiceError ("Still not finished after forty minutes. It may yet appear in your ElevenLabs account.");
                set (lang, "Bringing it in");
                auto data = Dubbing::audio (id, lang);
                // ElevenLabs answers with MP3 for sound and MP4 when a video was sent; the first bytes say which.
                bool isMP4 = data.size() > 12 && data.substr (4, 4) == "ftyp";
                auto out = audio / pathFrom ("dub-" + lang + "-" + shortId() + (isMP4 ? ".m4a" : ".mp3"));
                writeBytes (out, data);
                double d = Media::duration (out);
                if (d <= 0) throw ServiceError ("The dubbed sound could not be read.");
                onUi ([&] {
                    Track t;
                    t.name = "Dub \xc2\xb7 " + Dubbing::name (lang);
                    t.kind = TrackKind::dialogue;
                    t.spaceMode = SpaceMode::dry;
                    // Muted to begin with, so several languages do not all speak at once.
                    for (auto& x : s.project.tracks) if (startsWith (x.name, "Dub \xc2\xb7 ") && ! x.mute) t.mute = true;
                    Clip c;
                    c.name = sourceName + " in " + Dubbing::name (lang);
                    c.start = 0;
                    c.duration = d;
                    Take tk; tk.file = "Audio/" + utf8 (out.filename()); tk.duration = d;
                    c.takes = { tk };
                    t.clips = { c };
                    s.mutate ([t] (Project& p) { p.tracks.push_back (t); });
                });
                set (lang, "Done", false, true);
            } catch (const std::exception& e) { set (lang, e.what(), true); }
        }));
    for (auto& w : work) w.wait();
}

} // namespace mt::ops
