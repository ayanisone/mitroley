#include "Exporter.h"
#include "DSP/Downmix.h"
#include "DSP/BusDynamics.h"
#include <set>
#include <sstream>

namespace mt {

// MARK: - Formats

const std::vector<ExportFormat>& allExportFormats() {
    using F = ExportFormat;
    static const std::vector<F> v { F::movie, F::stereo, F::stems, F::groupStems, F::binaural, F::bed714, F::surround51, F::stereoFold, F::speakers, F::mixdowns, F::adm };
    return v;
}

std::string toString (ExportFormat f) {
    switch (f) {
        case ExportFormat::movie: return "movie";
        case ExportFormat::stereo: return "stereo";
        case ExportFormat::stems: return "stems";
        case ExportFormat::groupStems: return "groupStems";
        case ExportFormat::binaural: return "binaural";
        case ExportFormat::bed714: return "bed714";
        case ExportFormat::surround51: return "surround51";
        case ExportFormat::stereoFold: return "stereoFold";
        case ExportFormat::speakers: return "speakers";
        case ExportFormat::mixdowns: return "mixdowns";
        case ExportFormat::adm: return "adm";
    }
    return {};
}

std::optional<ExportFormat> exportFormatFrom (const std::string& s) {
    for (auto f : allExportFormats()) if (toString (f) == s) return f;
    return std::nullopt;
}

std::string title (ExportFormat f) {
    switch (f) {
        case ExportFormat::movie: return "Movie with mix";
        case ExportFormat::stereo: return "Stereo mix";
        case ExportFormat::stems: return "Stems, one per track";
        case ExportFormat::groupStems: return "Stems, one per group";
        case ExportFormat::binaural: return "Binaural (headphones)";
        case ExportFormat::bed714: return "7.1.4 immersive";
        case ExportFormat::surround51: return "5.1 surround";
        case ExportFormat::stereoFold: return "Stereo fold-down (Lo/Ro)";
        case ExportFormat::speakers: return "Stereo for laptop and phone speakers";
        case ExportFormat::mixdowns: return "Mixdown set";
        case ExportFormat::adm: return "ADM BWF for Atmos";
    }
    return {};
}

std::string detail (ExportFormat f) {
    switch (f) {
        case ExportFormat::movie: return "The video with the stereo mix attached. QuickTime .mov";
        case ExportFormat::stereo: return "48 kHz, 24-bit WAV";
        case ExportFormat::stems: return "A folder with one stereo WAV for every track, each with its space and automation. All start at 0:00 and are the same length, so they line up in any DAW. Muted tracks are left out";
        case ExportFormat::groupStems: return "The same, with one WAV per group (SFX, Ambience, Music \xe2\x80\xa6) and one for each track outside a group";
        case ExportFormat::binaural: return "Spatial mix folded to headphones. 48 kHz, 24-bit WAV";
        case ExportFormat::bed714: return "12-channel WAV, objects panned into a 7.1.4 room";
        case ExportFormat::surround51: return "6-channel WAV (L R C LFE Ls Rs) folded from the 7.1.4 mix: heights into the front speakers, rear surrounds into the side surrounds";
        case ExportFormat::stereoFold: return "The standard Lo/Ro fold-down of that 5.1: what a TV or streaming service does to a surround mix on a stereo set. The LFE is left out, as they do";
        case ExportFormat::speakers: return "Folded from the 7.1.4 mix to keep as much of the surround impression as two small speakers can: surrounds widened past the speakers, heights brightened, deep bass carried by its harmonics. Checked to hold up in mono. Aimed at -14 LUFS, peaks held at -1 dBTP";
        case ExportFormat::mixdowns: return "A folder with the 7.1.4, the 5.1, the stereo fold-down, the laptop and phone stereo and its mono sum (what one phone speaker plays), all from one render, and a sheet with the loudness of each";
        case ExportFormat::adm: return "7.1.2 bed plus one object per spatial track with position data, for Logic Pro, Pro Tools, Resolve or the Dolby Atmos Renderer. Experimental";
    }
    return {};
}

std::string extension (ExportFormat f) { return f == ExportFormat::movie ? "mov" : "wav"; }
bool isFolder (ExportFormat f) { return f == ExportFormat::stems || f == ExportFormat::groupStems || f == ExportFormat::mixdowns; }

std::string suffix (ExportFormat f) {
    switch (f) {
        case ExportFormat::movie: return "mix";
        case ExportFormat::stereo: return "stereo";
        case ExportFormat::stems: return "stems";
        case ExportFormat::groupStems: return "group stems";
        case ExportFormat::binaural: return "binaural";
        case ExportFormat::bed714: return "7.1.4";
        case ExportFormat::surround51: return "5.1";
        case ExportFormat::stereoFold: return "stereo fold-down";
        case ExportFormat::speakers: return "laptop and phone";
        case ExportFormat::mixdowns: return "mixdowns";
        case ExportFormat::adm: return "atmos.adm";
    }
    return {};
}

namespace Exporter {

static constexpr double sr = kRate;

static std::string join (const std::vector<std::string>& v, const char* sep) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) { if (i) out += sep; out += v[i]; }
    return out;
}

// MARK: - Render

Mix render (const Project& p, MonitorMode mode, const Stem& stem, double tail, const Resolver& resolve) {
    MixGraph g (true);
    g.build (p);
    g.configureSpaces (p);
    g.configurePlugins (p);
    g.loadClips (p, resolve);
    g.apply (p, 0, mode, stem, true);
    g.seek (0, true);
    const int total = std::max (0, (int) ((p.duration + tail) * sr));
    Mix m;
    m.l.assign ((size_t) total, 0.0f);
    m.r.assign ((size_t) total, 0.0f);
    int done = 0;
    while (done < total) {
        const int n = std::min (512, total - done);
        g.apply (p, (double) done / sr, mode, stem);
        g.process (m.l.data() + done, m.r.data() + done, n);
        done += n;
    }
    return m;
}

// MARK: - Helpers

double protect (Channels& ch) {
    float peak = 0;
    for (auto& c : ch) for (auto v : c) if (std::abs (v) > peak) peak = std::abs (v);
    if (! (peak > 0.985f)) return 0;
    const float k = 0.985f / peak;
    for (auto& c : ch) for (auto& v : c) v *= k;
    return (double) (20 * std::log10 (k));
}

std::string busNote (std::pair<double, double> r) {
    std::vector<std::string> parts;
    if (r.first < -0.1) parts.push_back (fmt ("compressor up to %.1f dB", -r.first));
    if (r.second < -0.1) parts.push_back (fmt ("limiter up to %.1f dB", -r.second));
    if (parts.empty()) return {};
    return ". Master bus: " + join (parts, ", ");
}

std::string summary (const Channels& ch, double trim) {
    float peak = 0;
    for (auto& c : ch) for (auto v : c) if (std::abs (v) > peak) peak = std::abs (v);
    auto pk = fmt ("Peak %.1f dBFS", linearToDb ((double) peak));
    return trim < 0 ? pk + fmt (", lowered %.1f dB to avoid clipping", -trim) : pk;
}

/// A name that can be a file name: the Mac's "/" and ":" become "-", and so do the other characters Windows refuses.
static std::string safeName (std::string s) {
    for (auto& c : s) if (c == '/' || c == ':' || c == '\\' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || (unsigned char) c < 0x20) c = '-';
    return s;
}

static void freshFolder (const Path& url) {
    std::error_code ec;
    std::filesystem::remove_all (url, ec);
    std::filesystem::create_directories (url, ec);
    if (! std::filesystem::is_directory (url)) throw ExportError ("Could not make the folder " + utf8 (url) + ".");
}

// MARK: - Export

std::string run (const Project& p, ExportFormat format, const Path& url, const Path& videoURL, const Resolver& resolve) {
    switch (format) {
        case ExportFormat::stereo:
        case ExportFormat::binaural: {
            auto mix = render (p, format == ExportFormat::binaural ? MonitorMode::spatial : MonitorMode::stereo, Stem::full(), 2.5, resolve);
            Channels ch { std::move (mix.l), std::move (mix.r) };
            auto bus = BusProcessor::run (ch, p.bus());
            auto trim = protect (ch);
            WAV::write (url, ch);
            return summary (ch, trim) + busNote (bus);
        }
        case ExportFormat::stems:
        case ExportFormat::groupStems: {
            // Each stem is the full mix with everything else silenced, so the stems add up to the mix.
            struct Unit { std::string name; std::set<Uuid> ids; };
            std::vector<Unit> units;
            const bool anySolo = p.anySolo();
            for (auto& t : p.tracks) {
                auto* g = p.group (t.groupID);
                const bool audible = ! t.mute && ! (g && g->mute) && (! anySolo || t.solo || (g && g->solo));
                bool hasTake = false;
                for (auto& c : t.clips) if (c.take()) { hasTake = true; break; }
                if (! audible || ! hasTake) continue;
                if (format == ExportFormat::groupStems && g) {
                    auto it = std::find_if (units.begin(), units.end(), [&] (auto& u) { return u.name == g->name; });
                    if (it != units.end()) it->ids.insert (t.id); else units.push_back ({ g->name, { t.id } });
                } else {
                    units.push_back ({ t.name, { t.id } });
                }
            }
            if (units.empty()) throw ExportError ("There is nothing audible to export.");
            freshFolder (url);
            std::vector<std::pair<std::string, Channels>> rendered;
            float peak = 0;
            for (auto& u : units) {
                auto q = p;
                for (auto& t : q.tracks) { t.solo = false; t.mute = ! u.ids.count (t.id); }
                if (q.groups) for (auto& g : *q.groups) { g.solo = false; g.mute = false; }
                auto mix = render (q, MonitorMode::stereo, Stem::full(), 2.5, resolve);
                for (auto* c : { &mix.l, &mix.r }) for (auto v : *c) peak = std::max (peak, std::abs (v));
                rendered.push_back ({ u.name, { std::move (mix.l), std::move (mix.r) } });
            }
            // One shared trim if anything would clip, so the balance between stems is kept.
            const float trim = peak > 0.98f ? 0.98f / peak : 1;
            std::set<std::string> used;
            for (size_t i = 0; i < rendered.size(); ++i) {
                auto name = safeName (rendered[i].first);
                while (! used.insert (name).second) name += " 2";
                auto ch = rendered[i].second;
                if (trim < 1) for (auto& c : ch) for (auto& v : c) v *= trim;
                WAV::write (url / pathFrom (fmt ("%02d ", (int) i + 1) + name + ".wav"), ch);
            }
            return std::to_string (rendered.size()) + " stems, 48 kHz 24-bit"
                + (trim < 1 ? fmt (", all lowered %.1f dB to avoid clipping", -20 * std::log10 ((double) trim)) : std::string()) + ".";
        }
        case ExportFormat::movie: {
            std::error_code ec;
            if (videoURL.empty() || ! std::filesystem::exists (videoURL, ec)) throw ExportError ("There is no video in this project to attach the mix to.");
            auto mix = render (p, MonitorMode::stereo, Stem::full(), 0, resolve);
            Channels ch { std::move (mix.l), std::move (mix.r) };
            BusProcessor::run (ch, p.bus());
            auto trim = protect (ch);
            mux (videoURL, ch, url);
            return summary (ch, trim);
        }
        case ExportFormat::bed714: {
            auto ch = immersive (p, Layout::bed714, resolve).channels;
            auto bus = BusProcessor::run (ch, p.bus());
            auto trim = protect (ch);
            WAV::write (url, ch, 0x2D63Fu);
            return "12 channels (L R C LFE Lrs Rrs Lss Rss Ltf Rtf Ltr Rtr). " + summary (ch, trim) + busNote (bus);
        }
        case ExportFormat::surround51:
        case ExportFormat::stereoFold:
        case ExportFormat::speakers:
        case ExportFormat::mixdowns:
            return exportFolds (p, format, url, resolve);
        case ExportFormat::adm: {
            auto out = immersive (p, Layout::adm, resolve);
            auto& ch = out.channels;
            BusProcessor::run (ch, p.bus());
            auto trim = protect (ch);
            const int64_t frames = ch.empty() ? 0 : (int64_t) ch[0].size();
            auto adm = ADM::build (p, out.objects, frames);
            WAV::write (url, ch, std::nullopt, { { "chna", adm.chna }, { "axml", adm.axml } });
            const auto count = out.objects.size();
            return "7.1.2 bed + " + std::to_string (count) + " object" + (count == 1 ? "" : "s") + ". " + summary (ch, trim);
        }
    }
    throw ExportError ("Unknown format.");
}

// MARK: - Immersive

Immersive immersive (const Project& p, Layout layout, const Resolver& resolve) {
    auto bed = render (p, MonitorMode::stereo, Stem::bedDry(), 2.5, resolve);
    auto verb = render (p, MonitorMode::stereo, Stem::reverb(), 2.5, resolve);
    const size_t n = bed.l.size();
    std::vector<Track> objects;
    for (auto& t : p.tracks) if (t.spatial && ! t.clips.empty()) objects.push_back (t);
    const int bedCount = layout == Layout::bed714 ? 12 : 10;
    Channels ch ((size_t) bedCount, std::vector<float> (n, 0.0f));

    // Channel indexes for the two layouts.
    // 7.1.4 (WAV mask order): L R C LFE Lrs Rrs Lss Rss Ltf Rtf Ltr Rtr
    // ADM 7.1.2 bed:          L R C LFE Lss Rss Lrs Rrs Lts Rts
    const std::pair<int, int> side = layout == Layout::bed714 ? std::make_pair (6, 7) : std::make_pair (4, 5);
    const std::pair<int, int> rear = layout == Layout::bed714 ? std::make_pair (4, 5) : std::make_pair (6, 7);
    auto add = [&] (const std::vector<float>& src, int c, float gain) {
        auto& d = ch[(size_t) c];
        for (size_t i = 0; i < n; ++i) d[i] += src[i] * gain;
    };
    add (bed.l, 0, 1); add (bed.r, 1, 1);
    // Reverb wraps around the listener so rooms feel like rooms.
    add (verb.l, 0, 0.8f); add (verb.r, 1, 0.8f);
    // With the Surround reverb effect, each speaker pair away from the front gets its own decorrelated copy, so the
    // room surrounds the listener instead of being one reverb played from five places. Without it they share the front's.
    const float spread = (float) std::clamp (p.surroundSpread(), 0.0, 1.0);
    auto wide = [&] (const std::vector<float>& x, uint64_t seed) {
        if (! (spread > 0)) return x;
        auto d = decorrelate (x, seed);
        if (spread < 1) for (size_t i = 0; i < d.size(); ++i) d[i] = d[i] * spread + x[i] * (1 - spread);
        return d;
    };
    add (wide (verb.l, 11), side.first, 0.45f); add (wide (verb.r, 12), side.second, 0.45f);
    add (wide (verb.l, 21), rear.first, 0.3f); add (wide (verb.r, 22), rear.second, 0.3f);
    add (wide (verb.l, 31), 8, 0.3f); add (wide (verb.r, 32), 9, 0.3f);
    if (layout == Layout::bed714) { add (wide (verb.l, 41), 10, 0.2f); add (wide (verb.r, 42), 11, 0.2f); }

    // The sub: the low end of every track that sends to it, below 120 Hz.
    bool anyLfe = false;
    for (auto& t : p.tracks) if (t.lfeSend() > 0 && ! t.clips.empty()) anyLfe = true;
    if (anyLfe) {
        auto q = p;
        for (auto& t : q.tracks) {
            const double send = t.lfeSend();
            t.spatial = false;
            t.pan = 0;
            t.automation.erase (toString (AutoParam::x));
            t.spaceMode = SpaceMode::dry;
            if (send > 0) t.volume += linearToDb (send); else { t.mute = true; t.solo = false; }
        }
        auto low = render (q, MonitorMode::stereo, Stem::full(), 2.5, resolve);
        std::vector<float> sub (n, 0.0f);
        // −10 dB: playback systems reproduce the LFE channel 10 dB hotter than the others.
        for (size_t i = 0; i < std::min (n, low.l.size()); ++i) sub[i] = (low.l[i] + low.r[i]) * 0.5f * 0.316f;
        lowpass (sub, 120); lowpass (sub, 120);
        add (sub, 3, 1);
    }

    for (auto& tr : objects) {
        auto s = render (p, MonitorMode::stereo, Stem::objectOf (tr.id), 2.5, resolve);
        std::vector<float> monoSum (n, 0.0f);
        for (size_t i = 0; i < n; ++i) monoSum[i] = (s.l[i] + s.r[i]) * 0.5f;
        if (layout == Layout::adm) {
            ch.push_back (std::move (monoSum));
        } else {
            // Pan into the room, updating the position every 256 samples.
            auto gains = pan714 (position (tr, p, 0));
            size_t i = 0;
            while (i < n) {
                auto target = pan714 (position (tr, p, (double) i / sr));
                const size_t end = std::min (n, i + 256);
                for (int c = 0; c < 12; ++c) {
                    const float g0 = gains[(size_t) c], g1 = target[(size_t) c];
                    if (g0 == 0 && g1 == 0) continue;
                    const float step = (g1 - g0) / (float) (end - i);
                    float g = g0;
                    auto& d = ch[(size_t) c];
                    for (size_t j = i; j < end; ++j) { d[j] += monoSum[j] * g; g += step; }
                }
                gains = target;
                i = end;
            }
        }
    }
    return { std::move (ch), std::move (objects) };
}

std::vector<float> decorrelate (const std::vector<float>& x, uint64_t seed) {
    const int length = (int) (0.03 * sr), count = 24;
    uint64_t s = (seed * 0x9E3779B97F4A7C15ull) | 1;
    auto next = [&] {
        s ^= s << 13; s ^= s >> 7; s ^= s << 17;
        return (double) (s % 1000000) / 1000000;
    };
    std::vector<std::pair<int, float>> taps;
    double energy = 0;
    for (int k = 0; k < count; ++k) {
        // One impulse somewhere in each of `count` equal slots, random sign, fading over the burst.
        const int at = (int) (((double) k + next()) * (double) length / (double) count);
        const double g = (next() < 0.5 ? -1.0 : 1.0) * std::exp (-3.0 * (double) at / (double) length);
        taps.push_back ({ at, (float) g });
        energy += g * g;
    }
    const float norm = (float) (1 / std::sqrt (energy));
    std::vector<float> out (x.size(), 0.0f);
    for (auto& [at, gain] : taps) {
        const float g = gain * norm;
        if (at >= (int) x.size()) continue;
        for (size_t i = (size_t) at; i < x.size(); ++i) out[i] += x[i - (size_t) at] * g;
    }
    return out;
}

void lowpass (std::vector<float>& x, double hz) {
    const double w = 2 * mt::pi * hz / sr, cosw = std::cos (w), alpha = std::sin (w) / (2 * 0.7071);
    const double a0 = 1 + alpha;
    const float b0 = (float) ((1 - cosw) / 2 / a0), b1 = (float) ((1 - cosw) / a0), b2 = b0;
    const float a1 = (float) (-2 * cosw / a0), a2 = (float) ((1 - alpha) / a0);
    float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (auto& v : x) {
        const float in = v;
        const float y = b0 * in + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = in; y2 = y1; y1 = y;
        v = y;
    }
}

Vec3 position (const Track& tr, const Project& p, double t) { return p.mix (tr, t, false).position; }

std::vector<float> pan714 (const Vec3& p) {
    const double x = std::clamp (p.x, -1.0, 1.0), y = std::clamp (p.y, -1.0, 1.0), z = std::clamp (p.z, 0.0, 1.0);
    const double h = mt::pi / 2;
    const double bottom = std::cos (z * h), top = std::sin (z * h);
    const double xr = (x + 1) / 2;
    const double left = std::cos (xr * h), right = std::sin (xr * h);
    double g[12] {};
    double front = 0, sideW = 0, rearW = 0;
    if (y >= 0) { front = std::sin (y * h); sideW = std::cos (y * h); } else { sideW = std::cos (-y * h); rearW = std::sin (-y * h); }
    // Front row uses the centre speaker.
    if (x < 0) { g[0] = std::sin (-x * h) * front; g[2] = std::cos (-x * h) * front; } else { g[1] = std::sin (x * h) * front; g[2] = std::cos (x * h) * front; }
    g[6] = left * sideW; g[7] = right * sideW;
    g[4] = left * rearW; g[5] = right * rearW;
    for (int i = 0; i < 8; ++i) g[i] *= bottom;
    const double fy = (y + 1) / 2;
    g[8] = left * std::sin (fy * h) * top; g[9] = right * std::sin (fy * h) * top;
    g[10] = left * std::cos (fy * h) * top; g[11] = right * std::cos (fy * h) * top;
    std::vector<float> out (12);
    for (int i = 0; i < 12; ++i) out[(size_t) i] = (float) g[i];
    return out;
}

// MARK: - Fold-downs (Downmix.swift)

static std::string lowered (double trim) { return trim < 0 ? fmt (", lowered %.1f dB to avoid clipping.", -trim) : std::string ("."); }

std::string exportFolds (const Project& p, ExportFormat format, const Path& url, const Resolver& resolve) {
    auto bed = immersive (p, Layout::bed714, resolve).channels;
    // The master bus works on all twelve channels at once, before anything is folded.
    BusProcessor::run (bed, p.bus());
    auto folding = Downmix::trimmed (bed, p);
    switch (format) {
        case ExportFormat::surround51: {
            auto ch = Downmix::fold51 (folding);
            BusProcessor::run (ch, BusProcessor::limiterOnly (p.bus()));
            auto trim = protect (ch);
            WAV::write (url, ch, 0x60Fu);
            return "6 channels (L R C LFE Ls Rs) folded from the 7.1.4 mix. " + Downmix::levels (ch, &Downmix::weights51) + lowered (trim);
        }
        case ExportFormat::stereoFold: {
            auto ch = Downmix::loRo (Downmix::fold51 (folding));
            BusProcessor::run (ch, BusProcessor::limiterOnly (p.bus()));
            auto trim = protect (ch);
            WAV::write (url, ch);
            return "Lo/Ro of the 5.1 fold, LFE left out. " + Downmix::levels (ch)
                + fmt (", mono loses %.1f dB", Downmix::monoLoss (ch[0], ch[1])) + lowered (trim);
        }
        case ExportFormat::speakers: {
            auto s = Downmix::speakers (folding);
            WAV::write (url, { s.left, s.right });
            return s.summary();
        }
        case ExportFormat::mixdowns: {
            const auto name = p.name.empty() ? std::string ("Mix") : safeName (p.name);
            freshFolder (url);
            // Everything is folded from the render before anything is trimmed, so all five are the same mix.
            auto s51 = Downmix::fold51 (folding);
            auto lr = Downmix::loRo (s51);
            auto sp = Downmix::speakers (folding);
            auto mono = sp.left;
            Downmix::add (sp.right, mono, 1);
            Downmix::scale (mono, 0.5f);
            // Folding adds channels together: the folds get the limiter again, linked across their own channels.
            BusProcessor::run (s51, BusProcessor::limiterOnly (p.bus()));
            BusProcessor::run (lr, BusProcessor::limiterOnly (p.bus()));
            const double trims[3] { protect (bed), protect (s51), protect (lr) };

            std::vector<std::string> rows;
            auto row = [] (const std::string& file, const Channels& ch, const std::vector<double>* weights, const std::string& what) {
                auto l = Downmix::loudness (ch, weights);
                auto lufs = l ? fmt ("%6.1f LUFS", *l) : std::string ("   silent  ");
                auto s = file + "\n    " + std::to_string (ch.size()) + " ch  " + lufs + "  " + fmt ("%5.1f dBTP", Downmix::truePeak (ch));
                if (ch.size() == 2)
                    s += fmt ("  correlation %.2f  mono loss %.1f dB", Downmix::correlation (ch[0], ch[1]), Downmix::monoLoss (ch[0], ch[1]));
                return s + "\n    " + what;
            };
            struct Entry { std::string file; const Channels* ch; std::optional<uint32_t> mask; const std::vector<double>* weights; std::string what; };
            Channels spCh { sp.left, sp.right }, monoCh { mono };
            const std::vector<Entry> files {
                { name + " 7.1.4.wav", &bed, 0x2D63Fu, &Downmix::weights714,
                  "The master for a 7.1.4 room (L R C LFE Lrs Rrs Lss Rss Ltf Rtf Ltr Rtr)." },
                { name + " 5.1.wav", &s51, 0x60Fu, &Downmix::weights51,
                  "Heights folded into the front at -3 dB, rear surrounds and top rears into the side surrounds at -3 dB." },
                { name + " stereo fold-down.wav", &lr, std::nullopt, nullptr,
                  "Lo/Ro of the 5.1, LFE left out: what a TV or streaming service plays on a stereo set." },
                { name + " laptop and phone.wav", &spCh, std::nullopt, nullptr,
                  "Surrounds widened past the speakers, heights brightened, bass carried by its harmonics. Aimed at -14 LUFS, peaks held at -1 dBTP."
                      + (sp.widening < 1 ? fmt (" Widening cut to %.0f%% to keep mono safe.", sp.widening * 100) : std::string())
                      + (sp.shortBy > 0.3 ? fmt (" %.1f LU short of -14: louder would need more than 12 dB of limiting.", sp.shortBy) : std::string()) },
                { name + " mono.wav", &monoCh, std::nullopt, nullptr,
                  "(L+R)/2 of the laptop and phone file: what one phone speaker plays. Measured as one channel, it reads 3 LU plus the mono loss under the stereo." },
            };
            for (auto& f : files) {
                WAV::write (url / pathFrom (f.file), *f.ch, f.mask);
                rows.push_back (row (f.file, *f.ch, f.weights, f.what));
            }
            std::vector<std::string> notes;
            const char* labels[3] { "7.1.4", "5.1", "stereo fold-down" };
            for (int i = 0; i < 3; ++i) if (trims[i] < 0) notes.push_back (fmt ("%s lowered %.1f dB to avoid clipping", labels[i], -trims[i]));
            std::string text = "How these translate: " + name + "\n\n"
                "All five files are folded from one 7.1.4 render, so they are the same mix.\n"
                "Loudness is ITU-R BS.1770-4 integrated (LUFS), true peak is 4x oversampled (dBTP).\n"
                "Mono loss: how much quieter (L+R)/2 is than the stereo. 0 dB for centred sound, 3 dB for hard-panned or uncorrelated sound.\n"
                "The laptop and phone file keeps as much of the surround impression as two small speakers can. It is not a decode of the immersive mix.\n"
                "\n" + join (rows, "\n\n") + "\n" + (notes.empty() ? std::string() : "\n" + join (notes, "; ") + ".\n");
            auto sheet = url / "How these translate.txt";
            if (! writeTextAtomic (sheet, text)) throw ExportError ("Could not write " + utf8 (sheet) + ".");
            return "7.1.4, 5.1, stereo fold-down, laptop and phone, mono, from one render. Laptop and phone: " + sp.summary();
        }
        default:
            throw ExportError (title (format) + " is not a fold-down of the 7.1.4 mix.");
    }
}

std::vector<MixMeasure> measure (const Project& p, const Resolver& resolve) {
    auto bed = immersive (p, Layout::bed714, resolve).channels;
    BusProcessor::run (bed, p.bus());
    auto folding = Downmix::trimmed (bed, p);
    auto s51 = Downmix::fold51 (folding);
    auto lr = Downmix::loRo (s51);
    // Folding adds channels together, so the folds get the limiter again, linked across their own channels.
    BusProcessor::run (s51, BusProcessor::limiterOnly (p.bus()));
    BusProcessor::run (lr, BusProcessor::limiterOnly (p.bus()));
    auto sp = Downmix::speakers (folding);
    Channels spCh { sp.left, sp.right };
    return {
        { "7.1.4", Downmix::loudness (bed, &Downmix::weights714), Downmix::truePeak (bed) },
        { "5.1", Downmix::loudness (s51, &Downmix::weights51), Downmix::truePeak (s51) },
        { "Stereo fold-down", Downmix::loudness (lr), Downmix::truePeak (lr) },
        { "Laptop and phone", Downmix::loudness (spCh), Downmix::truePeak (spCh) },
    };
}

} // namespace Exporter

// MARK: - WAV

namespace WAV {

void write (const Path& url, const Channels& channels, std::optional<uint32_t> channelMask,
            const std::vector<std::pair<std::string, std::vector<uint8_t>>>& extra) {
    const int nch = (int) channels.size();
    const size_t frames = channels.empty() ? 0 : channels[0].size();
    const int bytesPerFrame = nch * 3;
    std::vector<uint8_t> fmtChunk;
    auto u16 = [] (std::vector<uint8_t>& o, uint32_t v) { o.push_back ((uint8_t) v); o.push_back ((uint8_t) (v >> 8)); };
    auto u32 = [] (std::vector<uint8_t>& o, uint64_t v) { for (int k = 0; k < 4; ++k) o.push_back ((uint8_t) (v >> (8 * k))); };
    u16 (fmtChunk, channelMask ? 0xFFFE : 1);
    u16 (fmtChunk, (uint32_t) nch);
    u32 (fmtChunk, (uint32_t) kRate);
    u32 (fmtChunk, (uint32_t) kRate * (uint32_t) bytesPerFrame);
    u16 (fmtChunk, (uint32_t) bytesPerFrame);
    u16 (fmtChunk, 24);
    if (channelMask) {
        u16 (fmtChunk, 22); u16 (fmtChunk, 24); u32 (fmtChunk, *channelMask);
        const uint8_t guid[16] { 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };
        fmtChunk.insert (fmtChunk.end(), guid, guid + 16);
    }
    const uint64_t pcmBytes = (uint64_t) frames * (uint64_t) bytesPerFrame;
    // The body: everything after "RIFF" and its size.
    uint64_t body = 4 + 8 + fmtChunk.size() + (fmtChunk.size() % 2);
    for (auto& [id, data] : extra) body += 8 + data.size() + (data.size() % 2);
    body += 8 + pcmBytes + (pcmBytes % 2);
    if (! (body < 0xFFFFFFF0ull)) throw ExportError ("The export is larger than a WAV file allows (4 GB).");

    auto tmp = url;
    tmp += ".part";
    std::FILE* out = nullptr;
#ifdef _WIN32
    _wfopen_s (&out, tmp.c_str(), L"wb");
#else
    out = std::fopen (tmp.c_str(), "wb");
#endif
    if (! out) throw ExportError ("Could not write " + utf8 (url) + ".");
    bool ok = true;
    auto put = [&] (const void* d, size_t n) { if (n && std::fwrite (d, 1, n, out) != n) ok = false; };
    auto head = [&] (const char* id, uint64_t size) {
        std::vector<uint8_t> h (id, id + 4);
        u32 (h, size);
        put (h.data(), h.size());
    };
    const uint8_t zero = 0;
    head ("RIFF", body);
    put ("WAVE", 4);
    head ("fmt ", fmtChunk.size());
    put (fmtChunk.data(), fmtChunk.size());
    if (fmtChunk.size() % 2) put (&zero, 1);
    for (auto& [id, data] : extra) {
        head (id.c_str(), data.size());
        put (data.data(), data.size());
        if (data.size() % 2) put (&zero, 1);
    }
    head ("data", pcmBytes);
    // In pieces, so a long 12-channel mix does not need one huge buffer.
    const size_t chunkFrames = 16384;
    std::vector<uint8_t> pcm ((size_t) std::min<uint64_t> (pcmBytes, chunkFrames * (uint64_t) bytesPerFrame));
    for (size_t start = 0; start < frames && ok; start += chunkFrames) {
        const size_t count = std::min (chunkFrames, frames - start);
        for (int c = 0; c < nch; ++c) {
            const float* src = channels[(size_t) c].data() + start;
            size_t o = (size_t) c * 3;
            for (size_t i = 0; i < count; ++i) {
                const float clamped = std::max (-1.0f, std::min (1.0f, src[i]));
                const int32_t v = (int32_t) std::round (clamped * 8388607.0f);
                pcm[o] = (uint8_t) v;
                pcm[o + 1] = (uint8_t) (v >> 8);
                pcm[o + 2] = (uint8_t) (v >> 16);
                o += (size_t) bytesPerFrame;
            }
        }
        put (pcm.data(), count * (size_t) bytesPerFrame);
    }
    if (pcmBytes % 2) put (&zero, 1);
    if (std::fclose (out) != 0) ok = false;
    std::error_code ec;
    if (! ok) { std::filesystem::remove (tmp, ec); throw ExportError ("Could not write " + utf8 (url) + ": the disk may be full."); }
    std::filesystem::rename (tmp, url, ec);
    if (ec) { std::filesystem::remove (tmp, ec); throw ExportError ("Could not write " + utf8 (url) + "."); }
}

} // namespace WAV

// MARK: - ADM (ITU-R BS.2076) metadata in the Dolby Atmos master layout

namespace ADM {

struct BedChannel { const char* name; const char* label; const char* x; const char* y; const char* z; };
// Positions as Swift prints a Double: "-1.0", "1.0", "0.0".
static const BedChannel bed[] {
    { "RoomCentricLeft", "RC_L", "-1.0", "1.0", "0.0" }, { "RoomCentricRight", "RC_R", "1.0", "1.0", "0.0" },
    { "RoomCentricCenter", "RC_C", "0.0", "1.0", "0.0" }, { "RoomCentricLFE", "RC_LFE", "-1.0", "1.0", "-1.0" },
    { "RoomCentricLeftSideSurround", "RC_Lss", "-1.0", "0.0", "0.0" }, { "RoomCentricRightSideSurround", "RC_Rss", "1.0", "0.0", "0.0" },
    { "RoomCentricLeftRearSurround", "RC_Lrs", "-1.0", "-1.0", "0.0" }, { "RoomCentricRightRearSurround", "RC_Rrs", "1.0", "-1.0", "0.0" },
    { "RoomCentricLeftTopSurround", "RC_Lts", "-1.0", "0.0", "1.0" }, { "RoomCentricRightTopSurround", "RC_Rts", "1.0", "0.0", "1.0" },
};
static constexpr int bedCount = 10;

std::string time (int64_t frames) {
    const int64_t rate = (int64_t) kRate;
    const int64_t s = frames / rate, f = frames % rate;
    return fmt ("%02lld:%02lld:%02lld.%05lldS%lld", (long long) (s / 3600), (long long) ((s / 60) % 60), (long long) (s % 60), (long long) f, (long long) rate);
}

std::string esc (const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;"; else o += c;
    }
    return o;
}

static std::string hex4 (int v) { return fmt ("%04X", v); }
static std::string hex8 (int v) { return fmt ("%08X", v); }

Built build (const Project& p, const std::vector<Track>& objects, int64_t frames) {
    const auto dur = time (frames);
    std::ostringstream x;
    x << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<ebuCoreMain xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" xmlns=\"urn:ebu:metadata-schema:ebuCore_2016\" xml:lang=\"en\">\n"
      << "<coreMetadata><format>\n"
      << "<audioFormatExtended version=\"ITU-R_BS.2076-2\">\n"
      << "<audioProgramme audioProgrammeID=\"APR_1001\" audioProgrammeName=\"" << esc (p.name) << "\" start=\"" << time (0) << "\" end=\"" << dur << "\">\n"
      << "<audioContentIDRef>ACO_1001</audioContentIDRef>\n";
    for (size_t i = 0; i < objects.size(); ++i) x << "<audioContentIDRef>ACO_" << hex4 (0x1002 + (int) i) << "</audioContentIDRef>\n";
    x << "</audioProgramme>\n";

    // Contents and objects
    x << "<audioContent audioContentID=\"ACO_1001\" audioContentName=\"Bed\"><audioObjectIDRef>AO_1001</audioObjectIDRef><dialogue mixedContentKind=\"0\">2</dialogue></audioContent>\n";
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto id = hex4 (0x1002 + (int) i);
        x << "<audioContent audioContentID=\"ACO_" << id << "\" audioContentName=\"" << esc (objects[i].name) << "\"><audioObjectIDRef>AO_" << id
          << "</audioObjectIDRef><dialogue mixedContentKind=\"0\">2</dialogue></audioContent>\n";
    }
    x << "<audioObject audioObjectID=\"AO_1001\" audioObjectName=\"Bed\" start=\"" << time (0) << "\" duration=\"" << dur << "\">\n<audioPackFormatIDRef>AP_00011001</audioPackFormatIDRef>\n";
    for (int c = 1; c <= bedCount; ++c) x << "<audioTrackUIDRef>ATU_" << hex8 (c) << "</audioTrackUIDRef>\n";
    x << "</audioObject>\n";
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto id = hex4 (0x1002 + (int) i);
        x << "<audioObject audioObjectID=\"AO_" << id << "\" audioObjectName=\"" << esc (objects[i].name) << "\" start=\"" << time (0) << "\" duration=\"" << dur << "\">\n";
        x << "<audioPackFormatIDRef>AP_0003" << id << "</audioPackFormatIDRef>\n<audioTrackUIDRef>ATU_" << hex8 (bedCount + 1 + (int) i) << "</audioTrackUIDRef>\n</audioObject>\n";
    }

    // Pack formats
    x << "<audioPackFormat audioPackFormatID=\"AP_00011001\" audioPackFormatName=\"AtmosCustomPackFormat1\" typeLabel=\"0001\" typeDefinition=\"DirectSpeakers\">\n";
    for (int c = 1; c <= bedCount; ++c) x << "<audioChannelFormatIDRef>AC_0001" << hex4 (0x1000 + c) << "</audioChannelFormatIDRef>\n";
    x << "</audioPackFormat>\n";
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto id = hex4 (0x1002 + (int) i);
        x << "<audioPackFormat audioPackFormatID=\"AP_0003" << id << "\" audioPackFormatName=\"" << esc (objects[i].name)
          << "\" typeLabel=\"0003\" typeDefinition=\"Objects\"><audioChannelFormatIDRef>AC_0003" << id << "</audioChannelFormatIDRef></audioPackFormat>\n";
    }

    // Channel formats
    for (int c = 0; c < bedCount; ++c) {
        const auto& b = bed[c];
        const auto id = hex4 (0x1001 + c);
        x << "<audioChannelFormat audioChannelFormatID=\"AC_0001" << id << "\" audioChannelFormatName=\"" << b.name << "\" typeLabel=\"0001\" typeDefinition=\"DirectSpeakers\">\n";
        x << "<audioBlockFormat audioBlockFormatID=\"AB_0001" << id << "_00000001\"><speakerLabel>" << b.label << "</speakerLabel><cartesian>1</cartesian>";
        x << "<position coordinate=\"X\">" << b.x << "</position><position coordinate=\"Y\">" << b.y << "</position><position coordinate=\"Z\">" << b.z
          << "</position></audioBlockFormat>\n</audioChannelFormat>\n";
    }
    const int64_t step = (int64_t) (kRate / 20);   // position resolution: 50 ms
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& t = objects[i];
        const auto id = hex4 (0x1002 + (int) i);
        x << "<audioChannelFormat audioChannelFormatID=\"AC_0003" << id << "\" audioChannelFormatName=\"" << esc (t.name) << "\" typeLabel=\"0003\" typeDefinition=\"Objects\">\n";
        const bool moving = t.keys (AutoParam::x).size() > 1 || t.keys (AutoParam::y).size() > 1 || t.keys (AutoParam::z).size() > 1;
        struct Block { int64_t start, length; Vec3 pos; };
        std::vector<Block> blocks;
        if (moving) {
            int64_t f = 0;
            while (f < frames) {
                const auto pos = Exporter::position (t, p, (double) f / kRate);
                const int64_t len = std::min (step, frames - f);
                if (! blocks.empty() && blocks.back().pos == pos) blocks.back().length += len;
                else blocks.push_back ({ f, len, pos });
                f += len;
            }
        } else {
            blocks.push_back ({ 0, frames, Exporter::position (t, p, 0) });
        }
        for (size_t n = 0; n < blocks.size(); ++n) {
            const auto& b = blocks[n];
            x << "<audioBlockFormat audioBlockFormatID=\"AB_0003" << id << "_" << hex8 ((int) n + 1) << "\" rtime=\"" << time (b.start) << "\" duration=\"" << time (b.length) << "\">";
            x << "<cartesian>1</cartesian><position coordinate=\"X\">" << fmt ("%.4f", b.pos.x) << "</position>";
            x << "<position coordinate=\"Y\">" << fmt ("%.4f", b.pos.y) << "</position><position coordinate=\"Z\">" << fmt ("%.4f", b.pos.z) << "</position>";
            x << "<jumpPosition interpolationLength=\"" << (n == 0 ? "0" : "0.05") << "\">1</jumpPosition></audioBlockFormat>\n";
        }
        x << "</audioChannelFormat>\n";
    }

    // Stream formats, track formats, track UIDs
    struct Row { std::string type, id, name, pack; };
    std::vector<Row> rows;
    for (int c = 0; c < bedCount; ++c) rows.push_back ({ "0001", hex4 (0x1001 + c), bed[c].name, "AP_00011001" });
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto id = hex4 (0x1002 + (int) i);
        rows.push_back ({ "0003", id, esc (objects[i].name), "AP_0003" + id });
    }
    for (auto& r : rows) {
        x << "<audioStreamFormat audioStreamFormatID=\"AS_" << r.type << r.id << "\" audioStreamFormatName=\"PCM_" << r.name << "\" formatLabel=\"0001\" formatDefinition=\"PCM\">";
        x << "<audioChannelFormatIDRef>AC_" << r.type << r.id << "</audioChannelFormatIDRef><audioTrackFormatIDRef>AT_" << r.type << r.id << "_01</audioTrackFormatIDRef></audioStreamFormat>\n";
    }
    for (auto& r : rows) {
        x << "<audioTrackFormat audioTrackFormatID=\"AT_" << r.type << r.id << "_01\" audioTrackFormatName=\"PCM_" << r.name << "\" formatLabel=\"0001\" formatDefinition=\"PCM\">";
        x << "<audioStreamFormatIDRef>AS_" << r.type << r.id << "</audioStreamFormatIDRef></audioTrackFormat>\n";
    }
    std::vector<uint8_t> chna;
    auto u16 = [&] (int v) { chna.push_back ((uint8_t) (v & 0xff)); chna.push_back ((uint8_t) ((v >> 8) & 0xff)); };
    auto bytes = [&] (const std::string& t) { chna.insert (chna.end(), t.begin(), t.end()); };
    u16 ((int) rows.size());
    u16 ((int) rows.size());
    for (size_t n = 0; n < rows.size(); ++n) {
        const auto& r = rows[n];
        const auto uid = "ATU_" + hex8 ((int) n + 1);
        const auto trackRef = "AT_" + r.type + r.id + "_01";
        x << "<audioTrackUID UID=\"" << uid << "\" sampleRate=\"48000\" bitDepth=\"24\"><audioTrackFormatIDRef>" << trackRef
          << "</audioTrackFormatIDRef><audioPackFormatIDRef>" << r.pack << "</audioPackFormatIDRef></audioTrackUID>\n";
        u16 ((int) n + 1);
        bytes (uid);
        bytes (trackRef);
        bytes (r.pack);
        chna.push_back (0);
    }
    x << "</audioFormatExtended>\n</format></coreMetadata>\n</ebuCoreMain>\n";
    Built out;
    const auto text = x.str();
    out.axml.assign (text.begin(), text.end());
    out.chna = std::move (chna);
    return out;
}

} // namespace ADM

} // namespace mt
