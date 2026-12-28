#include "SelfTest.h"
#include "Model/Model.h"
#include "Media/Media.h"
#include "DSP/AudioCache.h"
#include "DSP/Analysis.h"
#include "DSP/BusDynamics.h"
#include "DSP/Convolver.h"
#include "DSP/Downmix.h"
#include "DSP/Library.h"
#include "DSP/Conform.h"
#include "Engine/Exporter.h"
#include "Engine/License.h"
#include "Engine/Plugins.h"
#include "Engine/Vst3Host.h"
#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#endif
#include "Engine/EngineAPI.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

namespace mt::SelfTest {

namespace {

using Check = std::function<void (const std::string&, bool, const std::string&)>;

double rms (const std::vector<float>& a, double from, double to) {
    const int64_t s = (int64_t) (from * 48000), e = std::min ((int64_t) a.size(), (int64_t) (to * 48000));
    if (e <= s) return 0;
    double sum = 0;
    for (int64_t i = s; i < e; ++i) sum += (double) (a[(size_t) i] * a[(size_t) i]);
    return std::sqrt (sum / (double) (e - s));
}

Clip makeClip (const std::string& name, double start, double duration, const std::string& file, double fileDuration, bool loop = false) {
    Clip c;
    c.name = name;
    c.start = start;
    c.duration = duration;
    c.loop = loop;
    Take t;
    t.file = file;
    t.duration = fileDuration;
    c.takes.push_back (t);
    return c;
}

Track makeTrack (const std::string& name, TrackKind kind, bool spatial = false) {
    Track t;
    t.name = name;
    t.kind = kind;
    t.spatial = spatial;
    return t;
}

PluginSlot builtIn (const char* name, const char* code) {
    PluginSlot s;
    s.name = name;
    s.maker = "Apple";
    s.type = kTypeEffect;
    s.subtype = fourCC (code);
    s.manufacturer = kMakerApple;
    return s;
}

Keyframe key (double t, double v) { Keyframe k; k.time = t; k.value = v; return k; }

// MARK: The master bus and the loudness meter

void busChecks (const Check& check) {
    const double sr = 48000.0;
    const int n = 48000;
    auto sine = [&] (double hz, double amp, double phase = 0) {
        std::vector<float> x ((size_t) n);
        for (int i = 0; i < n; ++i) x[(size_t) i] = (float) (amp * std::sin (2 * pi * hz * i / sr + phase));
        return x;
    };
    // 1. Linked: a loud burst in one of twelve channels turns every channel down by the same amount.
    Channels ch (12, sine (440, 0.1));
    for (int i = 20000; i < 24000; ++i) ch[5][(size_t) i] = (float) (1.6 * std::sin (2 * pi * 300 * i / sr));
    const auto before = ch;
    BusDynamics lim;
    lim.limiter = true;
    auto red = BusProcessor::run (ch, lim);
    const int at = 22000;
    std::vector<double> ratios;
    for (int c = 0; c < 12; ++c) if (c != 5) ratios.push_back ((double) ch[(size_t) c][at] / (double) before[(size_t) c][at]);
    const double spread = *std::max_element (ratios.begin(), ratios.end()) - *std::min_element (ratios.begin(), ratios.end());
    check ("bus is linked across channels", spread < 1e-4 && ratios[0] < 0.7 && std::abs ((double) ch[0][1000] / (double) before[0][1000] - 1) < 1e-4,
           fmt ("gain on the other 11 channels during the hit %.3f (spread %.5f), limiter %.1f dB", ratios[0], spread, red.second));

    // 2. Ceiling in true peak, on a signal whose peaks fall between samples (fs/4 at 45°) and on a hard burst.
    Channels hot { sine (12000, 1.3, pi / 4), sine (3000, 1.2) };
    for (int i = 30000; i < 30200; ++i) hot[1][(size_t) i] = i % 2 == 0 ? 1.8f : -1.8f;
    BusProcessor::run (hot, lim);
    const double tp = Downmix::truePeak (hot);
    check ("limiter holds the true-peak ceiling", tp <= -1.0 + 0.05 && tp > -3, fmt ("%.2f dBTP against a -1.0 ceiling", tp));

    // 3. Compressor curve: steady sines settle at threshold + (level - threshold) / ratio.
    BusDynamics comp;
    comp.limiter = false; comp.compressor = true; comp.threshold = -20; comp.ratio = 4; comp.attack = 1; comp.release = 50;
    double worst = 0;
    std::string detail;
    for (double level : { -30.0, -10.0, 0.0 }) {
        Channels s { sine (1000, std::pow (10, level / 20)), sine (1000, std::pow (10, level / 20)) };
        BusProcessor::run (s, comp);
        float pk = 0;
        for (int i = 40000; i < 47000; ++i) pk = std::max (pk, std::abs (s[0][(size_t) i]));
        const double out = 20 * std::log10 ((double) pk);
        const double want = level <= -23 ? level : -20 + (level + 20) / 4;
        worst = std::max (worst, std::abs (out - want));
        detail += (detail.empty() ? "" : "  ") + fmt ("%.0f->%.1f", level, out);
    }
    check ("compressor follows its curve", worst < 0.6, detail + " dB (threshold -20, 4:1)");

    // 4. Sample-aligned: an impulse comes out on the sample it went in on.
    Channels imp (2, std::vector<float> (4000, 0.0f));
    imp[0][1234] = 0.5f; imp[1][1234] = 0.5f;
    BusProcessor::run (imp, lim);
    int where = -1;
    for (int i = 0; i < 4000; ++i) if (std::abs (imp[0][(size_t) i]) > 0.25f) { where = i; break; }
    check ("bus keeps exports aligned", where == 1234, "impulse at 1234 comes out at " + std::to_string (where));

    // 6. Surround reverb copies: same level, no longer lined up with the original.
    uint64_t seed = 88172645463325252ull;
    std::vector<float> noise ((size_t) n);
    for (auto& v : noise) {
        seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
        v = (float) ((double) (seed % 20001) / 10000 - 1) * 0.3f;
    }
    auto a = Exporter::decorrelate (noise, 11), b = Exporter::decorrelate (noise, 21);
    const double level = 20 * std::log10 (rms (a, 0.1, 0.9) / rms (noise, 0.1, 0.9));
    check ("surround reverb is decorrelated", std::abs (level) < 0.5 && std::abs (Downmix::correlation (noise, a)) < 0.35 && std::abs (Downmix::correlation (a, b)) < 0.35,
           fmt ("level %+.2f dB, correlation with the front %.2f, between pairs %.2f", level, Downmix::correlation (noise, a), Downmix::correlation (a, b)));

    // 7. IR reverb: the block convolver gives the same answer as convolving sample by sample, 512 samples later.
    uint64_t s2 = 0x2545F4914F6CDD1Dull;
    auto rnd = [&] { s2 ^= s2 << 13; s2 ^= s2 >> 7; s2 ^= s2 << 17; return (float) ((double) (s2 % 20001) / 10000 - 1); };
    std::vector<float> hl (1500), hr (1500);
    for (int i = 0; i < 1500; ++i) hl[(size_t) i] = (float) std::exp (-(double) i / 300) * rnd();
    for (int i = 0; i < 1500; ++i) hr[(size_t) i] = (float) std::exp (-(double) i / 250) * rnd();
    if (auto ir = IRData::make (hl, hr)) {
        const int m = 6000;
        std::vector<float> x ((size_t) m);
        for (auto& v : x) v = rnd() * 0.5f;
        double energy = 0;
        for (int i = 0; i < 1500; ++i) energy += (double) (hl[(size_t) i] * hl[(size_t) i]) + (double) (hr[(size_t) i] * hr[(size_t) i]);
        const float k = (float) (1 / std::sqrt (energy / 2));
        std::vector<float> want ((size_t) m);
        for (int i = 0; i < m; ++i) {
            float acc = 0;
            for (int j = 0; j <= std::min (i, 1499); ++j) acc += x[(size_t) (i - j)] * hl[(size_t) j];
            want[(size_t) i] = acc * k;
        }
        Convolver conv;
        conv.set (ir);
        std::vector<float> l = x;
        l.resize ((size_t) m + 512, 0.0f);
        std::vector<float> r = l;
        // Odd-sized buffers, the way a real audio device asks for them.
        for (int pos = 0; pos < (int) l.size();) {
            const int len = std::min (300, (int) l.size() - pos);
            float* ptrs[2] { l.data() + pos, r.data() + pos };
            conv.process (ptrs, len);
            pos += len;
        }
        float worstDiff = 0;
        for (int i = 0; i < m; ++i) worstDiff = std::max (worstDiff, std::abs (l[(size_t) i + 512] - want[(size_t) i]));
        check ("IR reverb matches a direct convolution", worstDiff < 1e-3f,
               fmt ("largest difference %.6f over %d samples, %d blocks of response", worstDiff, m, ir->parts));
    } else {
        check ("IR reverb matches a direct convolution", false, "could not prepare the response");
    }

    // 8. Ducking: two spoken stretches in a recording are found, and the music's volume lane dips under each.
    std::vector<float> talk ((size_t) (sr * 10), 0.0f);
    for (auto [from, to] : { std::pair { 2.0, 4.0 }, std::pair { 6.5, 8.0 } })
        for (int i = (int) (from * sr); i < (int) (to * sr); ++i)
            talk[(size_t) i] = (float) (0.2 * std::sin (2 * pi * 800 * i / sr) * (0.6 + 0.4 * std::sin (2 * pi * 4 * i / sr)));
    // Rumble all the way through must not count as voice.
    for (size_t i = 0; i < talk.size(); ++i) talk[i] += (float) (0.2 * std::sin (2 * pi * 50 * (double) i / sr));
    auto spoken = VoiceActivity::regions (talk, talk);
    auto dips = VoiceActivity::keys (spoken, 9, 10);
    const bool ok = spoken.size() == 2 && std::abs (spoken[0].lower - 2) < 0.1 && std::abs (spoken[0].upper - 4) < 0.1 && std::abs (spoken[1].lower - 6.5) < 0.1;
    const double at3 = interpolate (dips, 3, false).value_or (0), at5 = interpolate (dips, 5.2, false).value_or (0), at9 = interpolate (dips, 9.5, false).value_or (0);
    std::string voices;
    for (auto& s : spoken) voices += (voices.empty() ? "" : ", ") + fmt ("%.2f-%.2f s", s.lower, s.upper);
    check ("music ducks under voice", ok && std::abs (at3 + 9) < 0.01 && std::abs (at5) < 0.01 && std::abs (at9) < 0.01,
           "voice at " + voices + fmt ("; music %.1f dB under it, %.1f dB between, %.1f dB after", at3, at5, at9));

    // 9. Marquee delete: taking 2…3 s out of a 0…5 s clip leaves 0…2 and 3…5, the second starting 3 s into the sound.
    Track lane = makeTrack ("t", TrackKind::fx);
    lane.clips = { makeClip ("long", 0, 5, "x", 5), makeClip ("inside", 2.2, 0.5, "y", 1), makeClip ("later", 6, 1, "z", 1) };
    lane.remove (2, 3);
    auto parts = lane.clips;
    std::stable_sort (parts.begin(), parts.end(), [] (const Clip& x, const Clip& y) { return x.start < y.start; });
    const bool good = parts.size() == 3 && parts[0].name == "long" && std::abs (parts[0].duration - 2) < 1e-9
        && std::abs (parts[1].start - 3) < 1e-9 && std::abs (parts[1].duration - 2) < 1e-9 && std::abs (parts[1].offset - 3) < 1e-9
        && parts[2].name == "later" && parts[1].id != parts[0].id;
    std::string desc;
    for (auto& c : parts) desc += (desc.empty() ? "" : ", ") + fmt ("%s %.1f-%.1f (from %.1f s)", c.name.c_str(), c.start, c.end(), c.offset);
    check ("marquee delete cuts a stretch out", good, desc);

    // 5. Loudness: 997 Hz at -23 dBFS in both channels reads -23 LUFS, and silence afterwards does not pull it down.
    LoudnessAnalyzer meter;
    LoudnessAnalyzer::Reading last;
    meter.publish = [&] (const LoudnessAnalyzer::Reading& r) { last = r; };
    std::vector<float> tone ((size_t) (sr * 5)), quietBlock ((size_t) (sr * 5), 0.0f);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = (float) (std::pow (10.0, -23.0 / 20) * std::sin (2 * pi * 997 * (double) i / sr));
    for (auto* blockOf : { &tone, &quietBlock }) {
        for (size_t i = 0; i < blockOf->size();) {
            const int len = (int) std::min<size_t> (1024, blockOf->size() - i);
            meter.feed (blockOf->data() + i, blockOf->data() + i, len);
            i += (size_t) len;
        }
    }
    const double integrated = last.integrated.value_or (-99);
    check ("loudness meter reads -23 LUFS", std::abs (integrated + 23) < 0.2 && std::abs (last.truePeak.value_or (0) + 23) < 0.3,
           fmt ("integrated %.2f LUFS after 5 s of silence, true peak %.2f dBTP", integrated, last.truePeak.value_or (0)));
}

// MARK: The cut check

void cutChecks (const Check& check) {
    const double sr = 48000.0;
    uint64_t seed = 7;
    auto noise = [&] (double seconds, float level) {
        std::vector<float> x ((size_t) (seconds * sr));
        for (auto& v : x) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            v = ((float) (seed >> 40) / (float) (1 << 24) * 2 - 1) * level;
        }
        return x;
    };
    // 0–3 s quiet room, 3–6 s a room 20 dB louder (a jump at the cut at 3), 6–7 s nothing (dead air), 7–10 s the quiet
    // room again with one sample at full scale, and it is still sounding at the end.
    std::vector<float> x = noise (3, 0.003f);
    auto add = [&] (const std::vector<float>& y) { x.insert (x.end(), y.begin(), y.end()); };
    add (noise (3, 0.03f));
    add (std::vector<float> ((size_t) sr, 0.0f));
    add (noise (3, 0.02f));
    x[(size_t) (8.2 * sr)] = 1;
    auto found = CutCheck::run (x, x, sr, { 3, 8.6 }, 10, 25);
    int jumps = 0, peaks = 0;
    bool silence = false, chopped = false;
    double jumpAt = 0;
    std::string desc;
    for (auto& f : found) {
        if (f.kind == CutFinding::Kind::jump) { ++jumps; if (jumps == 1) jumpAt = f.time; }
        if (f.kind == CutFinding::Kind::peak) ++peaks;
        if (f.kind == CutFinding::Kind::silence) silence = true;
        if (f.kind == CutFinding::Kind::chopped) chopped = true;
        desc += (desc.empty() ? "" : ", ") + CutFinding::name (f.kind) + fmt (" at %.1f", f.time);
    }
    check ("cut check finds the four faults", jumps == 1 && std::abs (jumpAt - 3) < 0.01 && silence && peaks == 1 && chopped, desc);
    auto even = noise (10, 0.01f);
    for (size_t i = 0; i < even.size(); ++i) even[i] *= (float) std::min (1.0, (double) (10 * 48000 - (int64_t) i) / 48000);
    auto clean = CutCheck::run (even, even, sr, { 3, 6 }, 10, 25);
    std::string titles;
    for (auto& f : clean) titles += (titles.empty() ? "" : "; ") + f.title;
    check ("cut check passes an even mix", clean.empty(), clean.empty() ? "nothing found" : titles);
}

// MARK: Cut detection and the revised cut (VideoAnalysis.swift, Conform.swift)

/// cuts_a.mp4 is four 2 s shots A B C D; cuts_b.mp4 the revised cut B A C D with A running 3 s (tools/make-testdata.ps1).
void conformChecks (const Check& check, const Path& base) {
    const auto a = base / "cuts_a.mp4", b = base / "cuts_b.mp4";
    if (! std::filesystem::exists (a) || ! std::filesystem::exists (b)) {
        check ("finds the cuts in a film", false, "cuts_a.mp4 or cuts_b.mp4 missing: run tools/make-testdata.ps1");
        return;
    }
    auto found = VideoAnalysis::detectCuts (a);
    std::string list;
    for (double c : found) list += fmt ("%s%.2f", list.empty() ? "" : " ", c);
    const bool cutsOk = found.size() == 3 && std::abs (found[0] - 2) < 0.045 && std::abs (found[1] - 4) < 0.045 && std::abs (found[2] - 6) < 0.045;
    auto scenes = VideoAnalysis::scenesFrom (found, 8);
    check ("finds the cuts in a film", cutsOk && scenes.size() == 4 && scenes[3].name == "Shot 4" && scenes[3].end == 8, "cuts at " + list + " (2, 4, 6 expected)");

    auto oldFrames = Conform::frames (a), newFrames = Conform::frames (b);
    auto ia = VideoAnalysis::info (a), ib = VideoAnalysis::info (b);
    if (! ia || ! ib || oldFrames.empty() || newFrames.empty()) { check ("conform matches a revised cut", false, "the test films could not be read"); return; }
    auto oldShots = Conform::shots (oldFrames, ia->duration), newShots = Conform::shots (newFrames, ib->duration);
    auto m = Conform::match (oldFrames, newFrames, oldShots, newShots);
    std::string desc = fmt ("%d -> %d shots; ", (int) oldShots.size(), (int) newShots.size());
    for (auto& s : m.segments) desc += fmt ("[%.2f-%.2f %+.2f] ", s.start, s.end, s.delta);
    for (auto& r : m.ranges) desc += fmt ("%s %.2f-%.2f ", r.kind.c_str(), r.start, r.end);
    const auto& r = m.report;
    double longer = 0;
    for (auto& g : m.ranges) if (g.kind == "longer") longer += g.end - g.start;
    check ("conform matches a revised cut", oldShots.size() == 4 && newShots.size() == 4 && r.kept + r.moved == 3 && r.longer == 1 && r.added == 0 && r.removed == 0
                                               && std::abs (longer - 1) < 0.1,
           desc + r.summary());

    // A session on the old cut: one sound in each shot, a keyframe in C and the four scenes; conformed to the new cut.
    Project p = Project::starter();
    p.duration = 8; p.fps = 25;
    p.scenes = VideoAnalysis::scenesFrom ({ 2, 4, 6 }, 8);
    for (auto& t : p.tracks) t.clips.clear();
    auto& fx = p.tracks[0];
    fx.kind = TrackKind::fx;
    for (double t : { 0.5, 2.5, 4.5, 6.5 }) { Clip c; c.name = fmt ("hit %.1f", t); c.start = t; c.duration = 0.5; fx.clips.push_back (c); }
    fx.automation["volume"] = { key (4.2, -6), key (5.8, 0) };
    auto [q, rep] = Conform::apply (p, *ib, m.segments, m.ranges, m.report);
    auto at = [&] (const std::string& name) { for (auto& c : q.tracks[0].clips) if (c.name == name) return c.start; return -1.0; };
    const auto& keys = q.tracks[0].keys (AutoParam::volume);
    // The stretch A gained is given to a neighbouring scene, as Conform.swift does: the one that starts where it ends.
    const SceneRegion* grown = nullptr;
    int longerCount = 0;
    for (auto& s : q.scenes) if (s.status == std::optional<std::string> ("longer")) { grown = &s; ++longerCount; }
    const bool moved = std::abs (at ("hit 2.5") - 0.5) < 0.05 && at ("hit 0.5") >= 2 && at ("hit 0.5") < 5 && std::abs (at ("hit 4.5") - 5.5) < 0.05
                       && std::abs (at ("hit 6.5") - 7.5) < 0.05 && keys.size() == 2 && std::abs (keys[0].time - 5.2) < 0.05
                       && q.scenes.size() == 4 && longerCount == 1 && grown && std::abs (grown->end - grown->start - 3) < 0.1
                       && q.duration == ib->duration && q.revision && rep.clipsKept == 4;
    check ("conform moves sounds with their picture", moved,
           fmt ("hits at %.2f %.2f %.2f %.2f, key at %.2f, %d scenes, %s grown to %.2f-%.2f; ", at ("hit 0.5"), at ("hit 2.5"), at ("hit 4.5"), at ("hit 6.5"),
                keys.empty() ? -1.0 : keys[0].time, (int) q.scenes.size(), grown ? grown->name.c_str() : "none",
                grown ? grown->start : -1.0, grown ? grown->end : -1.0) + rep.summary());
}

// MARK: The fold-downs

void downmixChecks (const Check& check) {
    const double sr = 48000.0;
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    auto pink = [&] (double seconds, double target) {
        double b0 = 0, b1 = 0, b2 = 0;
        std::vector<float> x ((size_t) (seconds * sr));
        for (auto& v : x) {
            seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
            const double w = (double) (seed >> 11) / (double) (1ull << 53) * 2 - 1;
            b0 = 0.99765 * b0 + w * 0.0990460; b1 = 0.96300 * b1 + w * 0.2965164; b2 = 0.57000 * b2 + w * 1.0526913;
            v = (float) (b0 + b1 + b2 + w * 0.1848);
        }
        const float k = (float) (target / std::max (1e-9, rms (x, 0, seconds)));
        for (auto& v : x) v *= k;
        return x;
    };
    /// `src` placed from `from` to `to` seconds with 10 ms fades.
    auto place = [&] (const std::vector<float>& src, std::vector<float>& dst, double from, double to) {
        const int64_t s = (int64_t) (from * sr), e = std::min ({ (int64_t) dst.size(), (int64_t) (to * sr), s + (int64_t) src.size() });
        const double fade = 480;
        for (int64_t i = s; i < e; ++i) {
            const double a = std::min ({ 1.0, (double) (i - s) / fade, (double) (e - 1 - i) / fade });
            dst[(size_t) i] += src[(size_t) (i - s)] * (float) (0.5 - 0.5 * std::cos (pi * a));
        }
    };
    auto band = [&] (const std::vector<float>& x, std::optional<double> hp, std::optional<double> lp) {
        auto y = x;
        if (hp) { Downmix::highpass (y, *hp); Downmix::highpass (y, *hp); }
        if (lp) { Downmix::lowpass (y, *lp); Downmix::lowpass (y, *lp); }
        return y;
    };
    auto db = [] (double a, double b) { return 20 * std::log10 (std::max (a, 1e-12) / std::max (b, 1e-12)); };

    // Fold coefficients: one channel at a time, every output measured against the brief's matrix.
    // Inputs: L R C LFE Lrs Rrs Lss Rss Ltf Rtf Ltr Rtr.
    const double e51[6][12] = { { 1, 0, 0, 0, 0, 0, 0, 0, 0.707, 0, 0, 0 }, { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0.707, 0, 0 },
                                { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 },
                                { 0, 0, 0, 0, 0.707, 0, 1, 0, 0, 0, 0.707, 0 }, { 0, 0, 0, 0, 0, 0.707, 0, 1, 0, 0, 0, 0.707 } };
    const double eLoRo[2][12] = { { 1, 0, 0.707, 0, 0.5, 0, 0.707, 0, 0.707, 0, 0.5, 0 },
                                  { 0, 1, 0.707, 0, 0, 0.5, 0, 0.707, 0, 0.707, 0, 0.5 } };
    const auto src = pink (1, 0.1);
    double worst51 = 0, worstLoRo = 0;
    auto off = [&] (const std::vector<float>& out, double g) {
        const double level = rms (out, 0, 1) / rms (src, 0, 1);
        return g == 0 ? (level < 1e-6 ? 0.0 : 99.0) : std::abs (db (level, g));
    };
    for (int c = 0; c < 12; ++c) {
        Channels ch (12, std::vector<float> (src.size(), 0.0f));
        ch[(size_t) c] = src;
        auto f = Downmix::fold51 (ch);
        auto lr = Downmix::loRo (f);
        for (int o = 0; o < 6; ++o) worst51 = std::max (worst51, off (f[(size_t) o], e51[o][c]));
        for (int o = 0; o < 2; ++o) worstLoRo = std::max (worstLoRo, off (lr[(size_t) o], eLoRo[o][c]));
    }
    check ("5.1 fold coefficients", worst51 <= 0.2, fmt ("worst of 72 paths %.3f dB from the matrix", worst51));
    check ("Lo/Ro coefficients", worstLoRo <= 0.2, fmt ("worst of 24 paths %.3f dB from the matrix", worstLoRo));

    // Meters: a full-scale 997 Hz sine in one channel reads -3.01 LUFS; a quarter-rate sine sampled
    // off its peaks reads its true peak, not its sample peak.
    std::vector<float> sine ((size_t) (5 * sr));
    for (size_t i = 0; i < sine.size(); ++i) sine[i] = (float) std::sin (2 * pi * 997 * (double) i / sr);
    const double lufs = Downmix::loudness (Channels { sine, std::vector<float> (sine.size(), 0.0f) }).value_or (0);
    check ("loudness meter", std::abs (lufs + 3.01) < 0.05, fmt ("%.2f LUFS (expected -3.01)", lufs));
    std::vector<float> quarter (48000);
    float samplePeak = 0;
    for (int i = 0; i < 48000; ++i) {
        const double fade = std::min (1.0, (double) std::min (i, 47999 - i) / 480);   // faded in and out: a hard edge really does overshoot
        quarter[(size_t) i] = (float) (0.5 * std::sin (pi * i / 2 + pi / 4) * (0.5 - 0.5 * std::cos (pi * fade)));
        samplePeak = std::max (samplePeak, std::abs (quarter[(size_t) i]));
    }
    const double tp = Downmix::truePeak ({ quarter });
    check ("true-peak meter", std::abs (tp + 6.02) < 0.1, fmt ("%.2f dBTP, sample peak %.2f dBFS (expected -6.02 / -9.03)", tp, 20 * std::log10 ((double) samplePeak)));

    // The laptop and phone stereo on a 12 s scene: front 0-3 s and 9-12 s, a side-surround-only source 3-5 s,
    // a height-only source 5-7 s, a 50 Hz burst in the LFE only 7-9 s.
    const size_t n = (size_t) (12 * sr);
    Channels ch (12, std::vector<float> (n, 0.0f));
    for (auto [a, b] : { std::pair { 0.0, 3.0 }, std::pair { 9.0, 12.0 } }) {
        place (pink (3, 0.1), ch[2], a, b);
        place (pink (3, 0.05), ch[0], a, b);
        place (pink (3, 0.05), ch[1], a, b);
    }
    place (pink (2, 0.1), ch[6], 3, 5);
    place (pink (2, 0.1), ch[8], 5, 7);
    std::vector<float> burst ((size_t) (2 * sr));
    for (size_t i = 0; i < burst.size(); ++i) burst[i] = (float) (0.1 * std::sin (2 * pi * 50 * (double) i / sr));
    place (burst, ch[3], 7, 9);

    const auto t0 = std::chrono::steady_clock::now();
    auto sp = Downmix::speakers (ch);
    auto lr = Downmix::loRo (Downmix::fold51 (ch));
    const double took = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("      laptop and phone: %s Widening %d%%, limiting %.1f dB, %.1f s\n", sp.summary().c_str(), (int) (sp.widening * 100), sp.limiting, took);
    const double got = sp.lufs.value_or (-99);
    check ("speakers: loudness", std::abs (got + 14) <= 0.5, fmt ("%.2f LUFS (target -14)", got));
    check ("speakers: true peak", sp.truePeak <= -1.0, fmt ("%.2f dBTP (ceiling -1)", sp.truePeak));
    check ("speakers: mono", sp.monoLoss <= 3.0, fmt ("mono loses %.2f dB, correlation %.2f", sp.monoLoss, sp.correlation));

    // Width, while only the left side surround plays: side (L-R) against mid (L+R) in the band the widening
    // works in (300 Hz-6 kHz), and the level difference at the ears in a simple model of two close speakers
    // (each ear also hears the far speaker 2 dB down: 0.125 ms late for a laptop, 0.083 ms for a phone).
    auto sideOverMid = [&] (const std::vector<float>& l, const std::vector<float>& r, double a, double b) {
        std::vector<float> m (l.size()), s (l.size());
        for (size_t i = 0; i < l.size(); ++i) { m[i] = (l[i] + r[i]) / 2; s[i] = (l[i] - r[i]) / 2; }
        return db (rms (band (s, 300.0, 6000.0), a, b), rms (band (m, 300.0, 6000.0), a, b));
    };
    auto ears = [&] (const std::vector<float>& l, const std::vector<float>& r, int d, double a, double b) {
        auto el = l, er = r;
        for (size_t i = (size_t) d; i < l.size(); ++i) { el[i] += 0.8f * r[i - (size_t) d]; er[i] += 0.8f * l[i - (size_t) d]; }
        return db (rms (band (el, 300.0, 6000.0), a, b), rms (band (er, 300.0, 6000.0), a, b));
    };
    const double wideSp = sideOverMid (sp.left, sp.right, 3.3, 4.7), wideLr = sideOverMid (lr[0], lr[1], 3.3, 4.7);
    const double earSp = ears (sp.left, sp.right, 6, 3.3, 4.7), earLr = ears (lr[0], lr[1], 6, 3.3, 4.7);
    check ("speakers: surround is wider than Lo/Ro", wideSp >= wideLr + 1 && earSp >= earLr + 2,
           fmt ("side/mid %+.1f dB vs Lo/Ro %+.1f dB; ears %.1f dB apart vs %.1f (laptop), %.1f vs %.1f (phone)",
                wideSp, wideLr, earSp, earLr, ears (sp.left, sp.right, 4, 3.3, 4.7), ears (lr[0], lr[1], 4, 3.3, 4.7)));
    auto monoDrop = [&] (const std::vector<float>& l, const std::vector<float>& r, double a, double b) {
        std::vector<float> m (l.size());
        for (size_t i = 0; i < l.size(); ++i) m[i] = (l[i] + r[i]) / 2;
        return db (rms (m, a, b), std::sqrt ((rms (l, a, b) * rms (l, a, b) + rms (r, a, b) * rms (r, a, b)) / 2));
    };
    std::printf ("      surround source in mono: %.1f dB against its stereo (Lo/Ro %.1f dB)\n", monoDrop (sp.left, sp.right, 3.3, 4.7), monoDrop (lr[0], lr[1], 3.3, 4.7));

    // Height: top end (above 8 kHz) against 1-4 kHz, the height source against the front source of the same noise.
    auto tilt = [&] (const std::vector<float>& x, double a, double b) {
        return db (rms (band (x, 8000.0, std::nullopt), a, b), rms (band (x, 1000.0, 4000.0), a, b));
    };
    const double lift = tilt (sp.left, 5.3, 6.7) - tilt (sp.left, 0.3, 2.7), liftLr = tilt (lr[0], 5.3, 6.7) - tilt (lr[0], 0.3, 2.7);
    check ("speakers: height shelf", lift >= 2.5 && lift <= 5, fmt ("+%.1f dB above 8 kHz against the front (Lo/Ro %+.1f dB)", lift, liftLr));

    // Bass: the 50 Hz burst in the LFE alone must show up between 150 and 400 Hz.
    const double harm = rms (band (sp.left, 150.0, 400.0), 7.3, 8.7), fund = rms (band (sp.left, std::nullopt, 100.0), 7.3, 8.7);
    const double harmLr = rms (band (lr[0], 150.0, 400.0), 7.3, 8.7);
    check ("speakers: LFE heard as harmonics", fund > 0 && db (harm, fund) > -20 && db (harm, fund) < -10,
           fmt ("150-400 Hz at %.1f dB under the 50 Hz tone (Lo/Ro: %.1f dBFS there, no LFE)", -db (harm, fund), 20 * std::log10 (std::max (harmLr, 1e-9))));

    // Mono safety on a mix of nothing but uncorrelated side surrounds (3 dB mono loss before any widening):
    // the widening has to back off.
    Channels wide (12, std::vector<float> ((size_t) (6 * sr), 0.0f));
    place (pink (6, 0.1), wide[6], 0, 6);
    place (pink (6, 0.1), wide[7], 0, 6);
    auto sw = Downmix::speakers (wide);
    check ("speakers: widening backs off for mono", sw.widening < 1 && (sw.monoLoss < 3.05 || sw.widening == 0),
           fmt ("surround-only mix: widening %.0f%%, mono loses %.2f dB, correlation %.2f: \"%s\"", sw.widening * 100, sw.monoLoss, sw.correlation, sw.summary().c_str()));

    // A quiet mix with sharp peaks: no more than 12 dB of limiting, and the summary says it stopped short.
    Channels quietMix (12, std::vector<float> ((size_t) (6 * sr), 0.0f));
    place (pink (6, 0.003), quietMix[2], 0, 6);
    for (int k = 1; k < 12; ++k) quietMix[2][(size_t) (k * 24000)] = 0.5f;
    auto sq = Downmix::speakers (quietMix);
    check ("speakers: limiting is capped", sq.limiting <= 12.05 && sq.shortBy > 0.3 && sq.truePeak <= -1.0,
           fmt ("%.1f LUFS, %.1f dB limiting, %.2f dBTP: \"%s\"", sq.lufs.value_or (-99), sq.limiting, sq.truePeak, sq.summary().c_str()));
}

} // namespace

int run (const std::string& folder) {
    int failures = 0;
    auto check = [&] (const std::string& name, bool ok, const std::string& detail) {
        std::printf ("%s%s - %s\n", ok ? "PASS  " : "FAIL  ", name.c_str(), detail.c_str());
        std::fflush (stdout);
        if (! ok) ++failures;
    };

    // Session format: a project survives a write and a read unchanged, and keys only the Mac knows are kept.
    {
        auto p = Project::starter();
        Clip c;
        c.name = "rain";
        c.takes.push_back ({ newId(), "audio/rain.wav", 12.5, {} });
        c.fadeInShape = FadeShape::sCurve;
        p.tracks[0].clips.push_back (c);
        p.tracks[1].automation["x"] = { { newId(), 0, -1, std::string ("smooth"), {} }, { newId(), 8, 1, {}, {} } };
        auto v = toJSON (p);
        v["macOnly"] = 42;
        v["tracks"][0]["macTrackKey"] = "kept";
        auto text = writeJSON (v);
        auto q = projectFromJSON (Json::parse (text));
        auto again = writeJSON (toJSON (q));
        bool ok = again == text && q.tracks[0].clips[0].takes[0].duration == 12.5 && q.tracks[0].clips[0].inShape() == FadeShape::sCurve
                  && q.tracks[1].keys (AutoParam::x).size() == 2 && q.raw.contains ("macOnly");
        check ("session format round-trips", ok, std::to_string (again.size()) + " bytes, unknown keys kept");
    }

    // Automation curves (Model.swift interpolate): a bent stretch is a power curve through both points, never past them.
    {
        Keyframe a = key (0, 0), b = key (1, 1);
        a.bend = 0.6;
        std::vector<Keyframe> late { a, b };
        a.bend = -0.6;
        std::vector<Keyframe> early { a, b };
        const double want = std::pow (0.5, 1 / 0.4);
        const double l = *interpolate (late, 0.5), e = *interpolate (early, 0.5);
        bool through = *interpolate (late, 0) == 0 && *interpolate (late, 1) == 1 && *interpolate (early, 0) == 0 && *interpolate (early, 1) == 1;
        bool inside = true;
        for (int i = 0; i <= 20; ++i) { double v = *interpolate (late, i / 20.0); inside = inside && v >= 0 && v <= 1; }
        // Dragging the middle handle to a height gives the bend that puts the curve's middle there.
        const double share = 0.25, bend = 1 - std::log (0.5) / std::log (share);
        a.bend = bend;
        const double mid = *interpolate (std::vector<Keyframe> { a, b }, 0.5);
        // Saved as Swift saves it: "bend" only when set.
        auto q = Project::starter();
        q.tracks[0].automation["volume"] = late;
        auto text = writeJSON (toJSON (q));
        auto back = projectFromJSON (Json::parse (text));
        size_t first = text.find ("\"bend\" : 0.6");
        bool saved = first != std::string::npos && text.find ("\"bend\"", first + 1) == std::string::npos
                     && back.tracks[0].keys (AutoParam::volume)[0].bend == 0.6 && ! back.tracks[0].keys (AutoParam::volume)[1].bend
                     && writeJSON (toJSON (back)) == text;
        const std::string withBend = saved ? "saved as bend : 0.6" : "not saved as Swift saves it";
        check ("automation curves bend", std::abs (l - want) < 1e-9 && std::abs (e - (1 - want)) < 1e-9 && through && inside && std::abs (mid - share) < 1e-9 && saved,
               fmt ("middle %.3f late, %.3f early (%.3f expected); handle at 0.25 gives %.3f; ", l, e, want, mid) + withBend);
    }

    // Fade shapes in the order a drag up or down walks them (FadeShape.bent): 18 points a step, held at the ends.
    {
        bool ok = bentShape (FadeShape::equalPower, 20) == FadeShape::fast && bentShape (FadeShape::equalPower, -40) == FadeShape::sCurve
                  && bentShape (FadeShape::equalPower, -500) == FadeShape::slow && bentShape (FadeShape::slow, 500) == FadeShape::fast
                  && bentShape (FadeShape::linear, 8) == FadeShape::linear && bentShape (FadeShape::linear, 9) == FadeShape::equalPower;
        check ("fades bend through the five shapes", ok, toString (bentShape (FadeShape::equalPower, 20)) + ", " + toString (bentShape (FadeShape::equalPower, -40)));
    }

    // Swift's encoder: sorted keys, " : " separators, two-space indent, escaped slashes, whole numbers without a point.
    {
        Json v = Json::object();
        v["b"] = 30.0; v["a"] = "x/y"; v["c"] = 0.1;
        auto s = writeJSON (v);
        check ("writes JSON as Swift does", s == "{\n  \"a\" : \"x\\/y\",\n  \"b\" : 30,\n  \"c\" : 0.1\n}", s);
    }

    // FFmpeg is loaded, and it is an LGPL build: a GPL one would make momolay GPL.
    {
        std::string licence = avutil_license(), formatLicence = avformat_license(), codecLicence = avcodec_license();
        bool lgpl = startsWith (licence, "LGPL") && startsWith (formatLicence, "LGPL") && startsWith (codecLicence, "LGPL");
        check ("FFmpeg loads and is an LGPL build", lgpl && (avformat_version() >> 16) >= 62,
               licence + ", avformat " + std::to_string (avformat_version() >> 16) + "." + std::to_string ((avformat_version() >> 8) & 0xff));
    }

    // Decoding: a mono 44.1 kHz file comes back at 48 kHz on both sides, the same length and level.
    auto base = std::filesystem::absolute (pathFrom (folder));   // the clips hold paths the resolver joins to base, so a relative folder would be joined twice
    if (std::filesystem::exists (base / "tone44k.wav")) {
        std::string err;
        auto a = Media::decodeAudio (base / "tone44k.wav", &err);
        double rmsLevel = 0;
        bool same = a.has_value();
        if (a) {
            size_t from = (size_t) (0.5 * Media::sampleRate), to = (size_t) (1.5 * Media::sampleRate);
            for (size_t i = from; i < to; ++i) { rmsLevel += (double) a->left[i] * a->left[i]; same = same && a->left[i] == a->right[i]; }
            rmsLevel = std::sqrt (rmsLevel / (double) (to - from));
        }
        double want = std::pow (10.0, -12.0 / 20) / std::sqrt (2.0);
        check ("decodes any rate to 48 kHz stereo", a && std::abs (a->duration() - 2.0) < 0.002 && same && std::abs (20 * std::log10 (rmsLevel / want)) < 0.1,
               a ? fmt ("%.4f s, %s, level %.2f dB from the source", a->duration(), same ? "both sides alike" : "sides differ", 20 * std::log10 (rmsLevel / want)) : err);
    } else {
        check ("decodes any rate to 48 kHz stereo", false, "tone44k.wav missing: run tools/make-testdata.ps1");
    }

    // Every channel of a many-channel file, at 48 kHz and in the file's own order (the speaker split reads this).
    if (std::filesystem::exists (base / "surround51.flac")) {
        std::string err;
        auto ch = Media::decodeChannels (base / "surround51.flac", 0, &err);
        const int count = Media::channelCount (base / "surround51.flac");
        auto power = [] (const std::vector<float>& x, double hz) {
            double w = 2 * 3.14159265358979 * hz / Media::sampleRate, re = 0, im = 0;
            for (size_t i = 0; i < x.size(); ++i) { re += x[i] * std::cos (w * (double) i); im += x[i] * std::sin (w * (double) i); }
            return re * re + im * im;
        };
        bool ordered = ch && ch->size() == 6;
        std::string got;
        if (ordered) for (size_t c = 0; c < 6; ++c) {
            ordered = ordered && std::abs ((double) (*ch)[c].size() / Media::sampleRate - 1.0) < 0.002;
            size_t best = 0;
            double bestPower = -1;
            for (size_t k = 0; k < 6; ++k) if (double pw = power ((*ch)[c], 300.0 * (double) (k + 1)); pw > bestPower) { bestPower = pw; best = k; }
            ordered = ordered && best == c;
            got += std::to_string (300 * (best + 1)) + (c < 5 ? " " : " Hz");
        }
        check ("decodes every channel of a 5.1 file at 48 kHz, in order", ordered && count == 6,
               ch ? fmt ("%d channels (header says %d), %.4f s: %s", (int) ch->size(), count, (double) ch->front().size() / Media::sampleRate, got.c_str()) : err);
    } else {
        check ("decodes every channel of a 5.1 file at 48 kHz, in order", false, "surround51.flac missing: run tools/make-testdata.ps1");
    }

    // Video: frames land on the time asked for, and the film's own sound decodes.
    const bool haveFilm = std::filesystem::exists (base / "film.mp4");
    if (haveFilm) {
        Media::VideoReader v (base / "film.mp4");
        auto info = v.info();
        auto f1 = v.frameAt (1.0), f2 = v.frameAt (1.04), back = v.frameAt (0.52, 160, 160);
        auto sound = Media::decodeAudio (base / "film.mp4");
        bool ok = v.ok() && std::abs (info.fps - 25) < 0.01 && info.width == 320 && std::abs (f1.time - 1.0) < 0.001 && std::abs (f2.time - 1.04) < 0.001
                  && f1.rgba != f2.rgba && std::abs (back.time - 0.52) < 0.001 && back.width == 160 && back.height == 90 && sound && std::abs (sound->duration() - 3) < 0.05;
        check ("reads video frames exactly", ok, fmt ("%.2f fps %dx%d, frame at 1.00 s is %.3f, at 1.04 s is %.3f, back to %.3f at %dx%d, sound %.2f s",
                                                       info.fps, info.width, info.height, f1.time, f2.time, back.time, back.width, back.height, sound ? sound->duration() : 0.0));
    } else {
        check ("reads video frames exactly", false, "film.mp4 missing: run tools/make-testdata.ps1");
    }

    // From here on, SelfTest.swift: a small synthetic project rendered offline.
    const auto click = base / "click.wav", noise = base / "noise.wav";
    const auto clickPath = utf8 (click), noisePath = utf8 (noise);
    const Resolver resolve = resolverFor (base);
    const double clickDur = AudioCache::shared().duration (click), noiseDur = AudioCache::shared().duration (noise);
    check ("decode", clickDur > 0 && noiseDur > 0, fmt ("click %.2fs noise %.2fs", clickDur, noiseDur));

    // Every sound preset builds: each link is an effect this computer has, and it took its settings.
    {
        std::string broken;
        for (auto& p : SoundPreset::all()) {
            auto s = p.slots();
            bool bad = s.size() != p.chain.size();
            for (auto& slot : s) if (! slot.winState) bad = true;
            if (bad) broken += (broken.empty() ? "" : ", ") + p.name;
        }
        check ("sound presets build", broken.empty(), broken.empty() ? std::to_string (SoundPreset::all().size()) + " presets" : "broken: " + broken);
    }

    // Room for the voice: a 1 kHz "voice" over noise "music" takes out the middle and leaves the rest.
    {
        const double rate = 48000.0;
        const int n = (int) (rate * 4);
        uint64_t seed = 7;
        auto rnd = [&] {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            return (float) ((int64_t) (seed >> 11) % 2000) / 2000 * 0.6f - 0.3f;
        };
        std::vector<float> music ((size_t) n), voice ((size_t) n);
        for (auto& v : music) v = rnd();
        for (int i = 0; i < n; ++i)
            voice[(size_t) i] = i > (int) rate && i < (int) (rate * 3) ? 0.25f * std::sin (2 * (float) pi * 1000 * (float) i / (float) rate) : 0.0f;
        auto made = EQDuck::process ({ music }, voice, rate, 9).out[0];
        // Level in a narrow band, measured directly at a spread of frequencies inside it.
        auto band = [&] (const std::vector<float>& x, double lo, double hi, double from, double to) {
            const int a = (int) (from * rate), b = (int) (to * rate);
            double power = 0;
            for (int step = 0; step < 12; ++step) {
                const double hz = lo + (hi - lo) * (step + 0.5) / 12;
                double re = 0, im = 0;
                for (int i = a; i < b; ++i) {
                    const double ph = 2 * pi * hz * i / rate;
                    re += (double) x[(size_t) i] * std::cos (ph); im += (double) x[(size_t) i] * std::sin (ph);
                }
                power += re * re + im * im;
            }
            return 10 * std::log10 (std::max (1e-12, power));
        };
        const double mid = band (made, 960, 1040, 1.5, 2.5) - band (music, 960, 1040, 1.5, 2.5);
        const double high = band (made, 5000, 6000, 1.5, 2.5) - band (music, 5000, 6000, 1.5, 2.5);
        const double quiet = 20 * std::log10 (std::max (1e-9, rms (made, 0.1, 0.7))) - 20 * std::log10 (std::max (1e-9, rms (music, 0.1, 0.7)));
        check ("EQ ducking lowers only where the voice is", mid < -5 && std::abs (high) < 1 && std::abs (quiet) < 0.5,
               fmt ("at the voice %.1f dB, above it %.1f dB, before it speaks %.1f dB", mid, high, quiet));
    }

    // The library tells shapes and pitch apart.
    {
        const double rate = 48000.0;
        auto item = [&] (const std::vector<float>& x) { return Library::measure (x, rate, (double) x.size() / rate, pathFrom ("x.wav")); };
        uint64_t seed = 3;
        auto rnd = [&] {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            return (float) ((int64_t) (seed >> 11) % 2000) / 1000 - 1;
        };
        const int n = (int) (rate * 2);
        auto make = [&] (int count, const std::function<float (int)>& f) { std::vector<float> x ((size_t) count); for (int i = 0; i < count; ++i) x[(size_t) i] = f (i); return x; };
        const float fr = (float) rate, fn = (float) n, twoPi = 2 * (float) pi;
        auto hit = item (make (n, [&] (int i) { return rnd() * std::exp (-(float) i / fr * 9); }));
        auto rise = item (make (n, [&] (int i) { return rnd() * std::pow ((float) i / fn, 3.0f); }));
        auto steady = item (make (n, [&] (int) { return rnd() * 0.3f; }));
        auto pulse = item (make (n, [&] (int i) { return rnd() * (i % 12000 < 2400 ? 1.0f : 0.02f); }));
        auto tone = item (make (n, [&] (int i) { return 0.4f * std::sin (twoPi * 440 * (float) i / fr); }));
        auto clickItem = item (make ((int) (rate * 0.05), [&] (int i) { return rnd() * std::exp (-(float) i / 300); }));
        // A low thump with hiss on it must not be given a high note, and a pure low tone must not read as bright.
        auto thump = item (make (n, [&] (int i) { return (std::sin (twoPi * 55 * (float) i / fr) + 0.3f * rnd()) * std::exp (-(float) i / fr * 5); }));
        auto low = item (make (n, [&] (int i) { return 0.4f * std::sin (twoPi * 110 * (float) i / fr); }));
        using S = SoundItem::Shape;
        const bool shapes = hit.shape == S::hit && rise.shape == S::rise && steady.shape == S::steady && pulse.shape == S::pulsing && clickItem.shape == S::click;
        const bool ok = shapes && tone.note == std::optional<std::string> ("A4") && ! hit.note && (! thump.note || endsWith (*thump.note, "1"))
                        && low.tone == SoundItem::Tone::low && low.note == std::optional<std::string> ("A2") && steady.tone == SoundItem::Tone::bright;
        check ("library tells shapes apart", ok,
               "hit=" + SoundItem::toString (hit.shape) + " rise=" + SoundItem::toString (rise.shape) + " steady=" + SoundItem::toString (steady.shape)
                   + " pulse=" + SoundItem::toString (pulse.shape) + " click=" + SoundItem::toString (clickItem.shape) + " tone=" + tone.note.value_or ("none")
                   + " noise=" + hit.note.value_or ("none") + " thump=" + thump.note.value_or ("none") + " low=" + low.note.value_or ("none") + "/" + SoundItem::toString (low.tone));
    }

    Project p;
    p.duration = 8;
    const Space room = SpaceTemplate::named ("Living Room")->space;
    const Space cave = SpaceTemplate::named ("Cave")->space;
    p.spaces = { room, cave };
    {
        SceneRegion a; a.start = 0; a.end = 4; a.name = "Living room"; a.spaceID = room.id;
        SceneRegion b; b.start = 4; b.end = 8; b.name = "Cave"; b.spaceID = cave.id; b.transition = 0.2;
        p.scenes = { a, b };
    }
    Track steps = makeTrack ("Steps", TrackKind::foley, true);
    for (int i = 0; i < 14; ++i) steps.clips.push_back (makeClip ("step", 0.5 + i * 0.5, std::min (0.4, clickDur), clickPath, clickDur));
    p.tracks = { steps };

    try {
        // 1. Scene-following reverb: the gaps between steps should ring far more in the cave.
        auto mix = Exporter::render (p, MonitorMode::stereo, resolve);
        const double roomTail = rms (mix.l, 2.30, 2.48) + rms (mix.l, 2.80, 2.98);
        const double caveTail = rms (mix.l, 6.30, 6.48) + rms (mix.l, 6.80, 6.98);
        check ("scene follows space", caveTail > roomTail * 2.5 && roomTail > 0,
               fmt ("tail level room %.5f -> cave %.5f (x%.1f)", roomTail, caveTail, caveTail / std::max (roomTail, 1e-9)));
        const double lr = rms (mix.l, 0, 8) / std::max (1e-9, rms (mix.r, 0, 8));
        check ("centred object is centred in stereo", std::abs (lr - 1) < 0.05, fmt ("L/R %.3f", lr));

        // 2. Dry mode ignores spaces.
        auto dry = p;
        dry.tracks[0].spaceMode = SpaceMode::dry;
        auto dmix = Exporter::render (dry, MonitorMode::stereo, resolve);
        const double dryTail = rms (dmix.l, 6.30, 6.48);
        check ("dry track stays dry", dryTail < caveTail * 0.05, fmt ("tail %.6f", dryTail));

        // 3. Two tracks with the same clip must be sample-locked (sum = +6 dB of one).
        auto two = dry;
        two.tracks.push_back (two.tracks[0]);
        two.tracks[1].id = newId();
        auto tmix = Exporter::render (two, MonitorMode::stereo, resolve);
        float maxDiff = 0;
        for (size_t i = 0; i < std::min (tmix.l.size(), dmix.l.size()); ++i) maxDiff = std::max (maxDiff, std::abs (tmix.l[i] - 2 * dmix.l[i]));
        check ("tracks are sample-locked", maxDiff < 0.001f, fmt ("max deviation %g", (double) maxDiff));

        // 4. Spatial: an object on the right is louder in the right ear.
        auto right = dry;
        right.tracks[0].position = Vec3 { 1, 0, 0 };
        auto bmix = Exporter::render (right, MonitorMode::spatial, resolve);
        const double bl = rms (bmix.l, 0, 8), br = rms (bmix.r, 0, 8);
        check ("binaural object pans right", br > bl * 1.5, fmt ("L %.4f R %.4f", bl, br));

        // 5. Position automation moves an object left -> right.
        auto sweep = dry;
        sweep.tracks[0].automation[toString (AutoParam::x)] = { key (0, -1), key (8, 1) };
        auto smix = Exporter::render (sweep, MonitorMode::stereo, resolve);
        const double early = rms (smix.l, 0, 2) / std::max (1e-9, rms (smix.r, 0, 2)), late = rms (smix.l, 6, 8) / std::max (1e-9, rms (smix.r, 6, 8));
        check ("automation pans left -> right", early > 2 && late < 0.5, fmt ("L/R early %.2f late %.2f", early, late));

        // 6. Muffle (next room) removes highs: noise through a 1.1 kHz low-pass is much quieter.
        Project amb;
        amb.duration = 4;
        const Space next = SpaceTemplate::named ("Next Room")->space;
        amb.spaces = { next };
        { SceneRegion s; s.start = 2; s.end = 4; s.name = "Next room"; s.spaceID = next.id; amb.scenes = { s }; }
        Track bed = makeTrack ("Amb", TrackKind::ambience);
        bed.clips = { makeClip ("noise", 0, 4, noisePath, noiseDur, true) };
        amb.tracks = { bed };
        auto amix = Exporter::render (amb, MonitorMode::stereo, resolve);
        const double open = rms (amix.l, 0.5, 1.5), shut = rms (amix.l, 2.8, 3.8);
        check ("space muffles and trims the dry sound", shut < open * 0.5, fmt ("open %.4f -> next room %.4f", open, shut));

        // 7. Fades and looping: a 4 s looped clip from a shorter source keeps sounding to the end.
        check ("looping fills the clip", rms (amix.l, 1.5, 2.0) > 0.001, fmt ("source %.2fs, level at 1.5-2s %.4f", noiseDur, rms (amix.l, 1.5, 2.0)));

        // 7b. A clip moved into its neighbour: the overlap becomes a crossfade the length of the overlap, and the mix
        // plays it (equal power on two unrelated sounds: no bump in level across the join).
        {
            Project xf;
            xf.duration = 4;
            Track t = makeTrack ("Bed", TrackKind::ambience);
            auto a = makeClip ("a", 0, 2, noisePath, noiseDur, true), b = makeClip ("b", 1.5, 2.5, noisePath, noiseDur, true);
            b.offset = 0.37;
            t.clips = { a, b };
            xf.tracks = { t };
            auto raw = Exporter::render (xf, MonitorMode::stereo, resolve);
            crossfadeOverlaps (xf, b.id);
            const auto& ca = xf.tracks[0].clips[0]; const auto& cb = xf.tracks[0].clips[1];
            const bool lengths = std::abs (ca.fadeOut - 0.5) < 1e-9 && std::abs (cb.fadeIn - 0.5) < 1e-9 && ca.end() == 2 && cb.start == 1.5;
            auto mixed = Exporter::render (xf, MonitorMode::stereo, resolve);
            const double before = rms (mixed.l, 0.8, 1.3), across = rms (mixed.l, 1.65, 1.85), after = rms (mixed.l, 2.3, 2.8);
            const double bump = 20 * std::log10 (across / std::max (1e-9, (before + after) / 2));
            const double rawBump = 20 * std::log10 (rms (raw.l, 1.65, 1.85) / std::max (1e-9, (before + after) / 2));
            // A trimmed clip that no longer overlaps leaves nothing to do.
            Project apart = xf;
            apart.tracks[0].clips[1].setStart (2.2);
            apart.tracks[0].clips[1].fadeIn = 0;
            crossfadeOverlaps (apart, b.id);
            check ("overlaps crossfade themselves", lengths && std::abs (bump) < 1.5 && rawBump > 2 && apart.tracks[0].clips[1].fadeIn == 0,
                   fmt ("fades %.2f / %.2f s; level across the join %+.2f dB (%+.2f dB before)", ca.fadeOut, cb.fadeIn, bump, rawBump));

            // The cut tool's right click keeps the longer side.
            auto left = makeClip ("c", 1, 4, noisePath, noiseDur, true), right = left;
            bool cutL = cutAway (left, 1.8) && std::abs (left.start - 1.8) < 1e-9 && std::abs (left.end() - 5) < 1e-9 && std::abs (left.offset - 0.8) < 1e-9;
            bool cutR = cutAway (right, 4.2) && right.start == 1 && std::abs (right.end() - 4.2) < 1e-9 && ! cutAway (right, 0.5);
            check ("cut away keeps the longer side", cutL && cutR, fmt ("%.2f-%.2f and %.2f-%.2f", left.start, left.end(), right.start, right.end()));

            // Fade shapes as heard: a slow start is quieter early in the fade than a fast one.
            Project fp;
            fp.duration = 3;
            Track ft = makeTrack ("Fade", TrackKind::ambience);
            auto fc = makeClip ("f", 0, 3, noisePath, noiseDur, true);
            fc.fadeIn = 2;
            ft.clips = { fc };
            fp.tracks = { ft };
            auto level = [&] (FadeShape sh) {
                auto q = fp;
                if (sh == FadeShape::equalPower) q.tracks[0].clips[0].fadeInShape.reset(); else q.tracks[0].clips[0].fadeInShape = sh;
                auto m = Exporter::render (q, MonitorMode::stereo, resolve);
                return rms (m.l, 0.4, 0.6) / std::max (1e-9, rms (m.l, 2.4, 2.9));
            };
            double slow = level (FadeShape::slow), sCurve = level (FadeShape::sCurve), lin = level (FadeShape::linear), eq = level (FadeShape::equalPower), fast = level (FadeShape::fast);
            check ("fade shapes render in their order", slow < sCurve && sCurve < lin && lin < eq && eq < fast && std::abs (lin - 0.25) < 0.05,
                   fmt ("at a quarter of the fade: slow %.3f, s-curve %.3f, linear %.3f, equal power %.3f, fast %.3f", slow, sCurve, lin, eq, fast));
        }

        // 8. Panner keeps constant power.
        double worst = 0;
        for (int xi = 0; xi <= 8; ++xi)
            for (int yi = 0; yi <= 8; ++yi)
                for (double z : { 0.0, 0.5, 1.0 }) {
                    auto g = Exporter::pan714 (Vec3 { -1 + xi * 0.25, -1 + yi * 0.25, z });
                    double pw = 0;
                    for (auto v : g) pw += (double) (v * v);
                    worst = std::max (worst, std::abs (pw - 1));
                }
        check ("7.1.4 panner is constant-power", worst < 0.001, fmt ("worst deviation %g", worst));

        // IR reverb inside the engine: a space whose room is an impulse response returns a tail, a different one from the built-in reverb.
        auto irp = p;
        irp.spaces[0].wet = 0.6; irp.spaces[1].wet = 0.6;
        auto builtInVerb = Exporter::render (irp, MonitorMode::stereo, Stem::reverb(), 2.5, resolve);
        irp.spaces[0].ir = noisePath; irp.spaces[1].ir = noisePath;
        auto withIR = Exporter::render (irp, MonitorMode::stereo, Stem::reverb(), 2.5, resolve);
        double diff = 0;
        for (size_t i = 0; i < std::min (builtInVerb.l.size(), withIR.l.size()); ++i) diff += (double) std::abs (builtInVerb.l[i] - withIR.l[i]);
        check ("IR reverb runs in the engine", rms (withIR.l, 1, 6) > 0.0005 && diff > 1,
               fmt ("reverb return %.5f with the response, %.5f built-in", rms (withIR.l, 1, 6), rms (builtInVerb.l, 1, 6)));

        // An effect on a track: the built-in rebuild of Apple's low-pass takes the top off white noise in an offline render.
        Project plug;
        plug.duration = 3;
        Track hiss = makeTrack ("Hiss", TrackKind::fx);
        hiss.spaceMode = SpaceMode::dry;
        hiss.clips = { makeClip ("noise", 0, 2.5, noisePath, noiseDur) };
        plug.tracks = { hiss };
        auto plain = Exporter::render (plug, MonitorMode::stereo, Stem::full(), 0, resolve);
        plug.tracks[0].plugins = std::vector<PluginSlot> { builtIn ("AULowpass", "lpas") };
        auto filtered = Exporter::render (plug, MonitorMode::stereo, Stem::full(), 0, resolve);
        (*plug.tracks[0].plugins)[0].bypass = true;
        auto bypassed = Exporter::render (plug, MonitorMode::stereo, Stem::full(), 0, resolve);
        const double r0 = rms (plain.l, 0.5, 2), r1 = rms (filtered.l, 0.5, 2), r2 = rms (bypassed.l, 0.5, 2);
        check ("effect runs on a track (AULowpass, built in)", r0 > 0.01 && r1 < r0 * 0.9 && std::abs (r2 - r0) < r0 * 0.02,
               fmt ("noise level %.4f plain, %.4f through the low-pass, %.4f bypassed", r0, r1, r2));

        // Effects before the fader: with no effects, a track 12 dB down sounds the same either way round.
        auto order = plug;
        order.tracks[0].plugins.reset();
        order.tracks[0].volume = -12;
        auto post = Exporter::render (order, MonitorMode::stereo, Stem::full(), 0, resolve);
        order.tracks[0].fxBeforeFader = true;
        auto pre = Exporter::render (order, MonitorMode::stereo, Stem::full(), 0, resolve);
        const double o0 = rms (post.l, 0.5, 2), o1 = rms (pre.l, 0.5, 2);
        check ("fader after effects keeps the level", o0 > 0.001 && std::abs (o1 / o0 - 1) < 0.03 && std::abs (o0 / r0 - 0.251) < 0.02,
               fmt ("%.4f fader first, %.4f effects first, %.4f at 0 dB", o0, o1, r0));

        // A bus with an effect: the low-pass on the group reaches the track sent to it, and not one that is not.
        auto bus = plug;
        bus.tracks[0].plugins.reset();
        TrackGroup g;
        g.name = "Bus";
        g.plugins = std::vector<PluginSlot> { builtIn ("AULowpass", "lpas") };
        bus.groups = std::vector<TrackGroup> { g };
        auto outside = Exporter::render (bus, MonitorMode::stereo, Stem::full(), 0, resolve);
        bus.tracks[0].groupID = g.id;
        auto inside = Exporter::render (bus, MonitorMode::stereo, Stem::full(), 0, resolve);
        const double b0 = rms (outside.l, 0.5, 2), b1 = rms (inside.l, 0.5, 2);
        check ("bus effect reaches only its tracks", std::abs (b0 - r0) < r0 * 0.02 && b1 < r0 * 0.9 && b1 > 0.0005,
               fmt ("%.4f outside the bus, %.4f through it", b0, b1));

        // A VST3 effect, if this computer has one, loads and passes sound in the same chain (the Mac checks a
        // music-effect Audio Unit here).
        {
            auto found = Plugins::installed();
            if (! found.empty()) {
                // The first few in maker order: one that will not start here (unlicensed, say) is passed over.
                std::string tried;
                bool passed = false;
                for (size_t i = 0; i < found.size() && i < 6 && ! passed; ++i) {
                    const auto& f = found[i];
                    auto slot = Plugins::slotFor (f);
                    std::string why;
                    if (! Plugins::make (slot, &why, true)) { tried += (tried.empty() ? "" : "; ") + f.name + ": " + why; continue; }
                    plug.tracks[0].plugins = std::vector<PluginSlot> { slot };
                    auto through = Exporter::render (plug, MonitorMode::stereo, Stem::full(), 0, resolve);
                    const double level = rms (through.l, 0.5, 2);
                    if (level > 0.001) {
                        check ("VST3 plug-in loads", true, fmt ("%s %s: noise level %.4f through it at its default settings", f.maker.c_str(), f.name.c_str(), level));
                        passed = true;
                    } else {
                        tried += (tried.empty() ? "" : "; ") + f.name + fmt (": silent (%.5f)", level);
                    }
                }
                if (! passed) check ("VST3 plug-in loads", false, std::to_string (found.size()) + " found, none passed sound: " + tried);
            } else {
                std::printf ("SKIP  VST3 plug-in loads - %s\n", Vst3::available() ? "no VST3 effect installed" : "VST3 hosting is not in this build");
            }
        }

        // The live engine: the same graph on the audio device. The clock moves while it plays and the meters see the
        // sound. Skipped where there is no output device (a build machine, a remote session).
        {
            auto engine = makeEngine();
            auto live = plug;
            live.tracks[0].plugins.reset();
            engine->update (live, base, true);
            engine->play (0);
            std::this_thread::sleep_for (std::chrono::milliseconds (700));
            const double t = engine->time();
            const auto meter = engine->masterMeter();
            const auto trackMeter = engine->trackMeter (live.tracks[0].id);
            engine->stop();
            if (t > 0.05)
                check ("live engine plays", t > 0.4 && t < 1.2 && meter.peakL > 0.01 && trackMeter.peakL > 0.01,
                       fmt ("clock at %.2f s after 0.70 s, master peak %.3f, track peak %.3f", t, meter.peakL, trackMeter.peakL));
            else
                std::printf ("SKIP  live engine plays - no audio output device opened (clock at %.2f s)\n", t);
        }

        // Opening another session after the app sat idle (SelfTest.swift, 0d9310b): the engine has put its device to
        // rest by then, and the graph is rebuilt for a session of a different shape. That crashed on the Mac.
        {
            auto engine = makeEngine();
            Project one;
            one.duration = 3;
            one.tracks = { makeTrack ("A", TrackKind::fx), makeTrack ("B", TrackKind::foley) };
            one.tracks[0].clips = { makeClip ("noise", 0, 2.5, noisePath, noiseDur) };
            engine->update (one, base, true);
            engine->play (0);
            std::this_thread::sleep_for (std::chrono::milliseconds (150));
            engine->stop();
            engine->rest();
            Project two;
            two.duration = 3;
            TrackGroup bus;
            bus.name = "Bus";
            two.groups = std::vector<TrackGroup> { bus };
            two.tracks = { makeTrack ("C", TrackKind::ambience), makeTrack ("D", TrackKind::fx), makeTrack ("E", TrackKind::music, true) };
            two.tracks[1].groupID = bus.id;
            two.tracks[1].clips = { makeClip ("noise", 0, 2.5, noisePath, noiseDur) };
            engine->update (two, base, true);   // rebuilt while the device is at rest
            engine->rest();
            engine->update (one, base, true);   // and back, at rest again
            engine->play (0);
            std::this_thread::sleep_for (std::chrono::milliseconds (300));
            const double t = engine->time();
            engine->stop();
            engine->rest();
            check ("rebuild after idle", true, t > 0.05 ? fmt ("a rested engine was rebuilt twice for other sessions and plays on (clock %.2f s)", t)
                                                       : std::string ("a rested engine was rebuilt twice for other sessions (no output device to play on)"));
        }
#ifdef _WIN32
        // The sound device was started on this thread above. File dialogs need it to stay a single-threaded COM
        // apartment: miniaudio once turned it multi-threaded, and New Session froze the app in its Save dialog.
        {
            APTTYPE type {};
            APTTYPEQUALIFIER qualifier {};
            const bool got = SUCCEEDED (CoGetApartmentType (&type, &qualifier));
            check ("file dialogs can open after the sound device starts", got && (type == APTTYPE_MAINSTA || type == APTTYPE_STA),
                   got ? fmt ("this thread's COM apartment is type %d (STA is 0, MTA 1, main STA 3)", (int) type) : std::string ("COM is not set up on this thread"));
        }
#endif

        // 9. Fold-downs of the 7.1.4 mix, on synthetic channels.
        downmixChecks (check);
        busChecks (check);
        cutChecks (check);
        conformChecks (check, base);
        // A serial made for "Test Person" with the author's key checks out; one changed letter does not.
        {
            const std::string serial = "MIT-VGVzdCBQZXJzb24-1houk_jxDmKLp1IoRhOCCe32E7HqEbOru7kzSIa_J8GswJf4eiX0AW6mzAic5CemSjuYgdESMmGZEBE2Gy9EAw";
            if (! endsWith (serial, "__SIG__")) {
                auto bad = serial;
                bad[6] = bad[6] == 'A' ? 'B' : 'A';
                check ("serial codes", License::owner (serial) == std::optional<std::string> ("Test Person") && ! License::owner (bad) && ! License::owner ("MIT-abc"),
                       "a real serial names its owner, a changed one is refused");
            }
        }

        // 10. Exports.
        for (auto f : { ExportFormat::stereo, ExportFormat::binaural, ExportFormat::bed714, ExportFormat::surround51, ExportFormat::stereoFold,
                        ExportFormat::speakers, ExportFormat::mixdowns, ExportFormat::adm }) {
            const auto out = base / pathFrom (isFolder (f) ? "selftest " + suffix (f) : "selftest." + suffix (f) + ".wav");
            try {
                auto s = Exporter::run (sweep, f, out, {}, resolve);
                check ("export " + toString (f), true, utf8 (out.filename()) + ": " + s);
            } catch (const std::exception& e) {
                check ("export " + toString (f), false, e.what());
            }
        }
        // The movie: the film's picture copied as it is, with the mix as its sound (the Mac's test has no film).
        if (haveFilm) {
            const auto out = base / "selftest.mix.mov";
            try {
                auto film = sweep;
                film.duration = 3;
                auto s = Exporter::run (film, ExportFormat::movie, out, base / "film.mp4", resolve);
                auto info = Media::probeVideo (out);
                auto sound = Media::decodeAudio (out);
                Media::VideoReader a (base / "film.mp4"), b (out);
                auto fa = a.frameAt (1.0), fb = b.frameAt (1.0);
                bool ok = info && info->hasAudio && std::abs (info->duration - 3) < 0.1 && sound && std::abs (sound->duration() - 3) < 0.05
                          && fa.rgba == fb.rgba && ! fa.empty() && rms (sound->left, 0.5, 2.5) > 0.0001;
                check ("export movie", ok, fmt ("%s: %s; %.2f s, picture %s, mix level %.4f", utf8 (out.filename()).c_str(), s.c_str(), info ? info->duration : 0.0,
                                                fa.rgba == fb.rgba ? "copied unchanged" : "differs", sound ? rms (sound->left, 0.5, 2.5) : 0.0));
            } catch (const std::exception& e) {
                check ("export movie", false, e.what());
            }
        }
    } catch (const std::exception& e) {
        check ("render", false, e.what());
    }

    std::printf ("%s\n", failures == 0 ? "ALL PASSED" : (std::to_string (failures) + " FAILED").c_str());
    return failures == 0 ? 0 : 1;
}

} // namespace mt::SelfTest
