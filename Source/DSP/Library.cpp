#include "Library.h"
#include "FFT.h"
#include "Media/Media.h"
#include <charconv>
#include <chrono>
#include <map>

namespace mt {

// MARK: - SoundItem

std::string SoundItem::toString (Shape s) {
    switch (s) {
        case Shape::click: return "click"; case Shape::hit: return "hit"; case Shape::rise: return "rise"; case Shape::swell: return "swell";
        case Shape::steady: return "steady"; case Shape::pulsing: return "pulsing"; case Shape::mixed: return "mixed";
    }
    return "mixed";
}
std::optional<SoundItem::Shape> SoundItem::shapeFrom (const std::string& s) {
    for (auto x : allShapes()) if (toString (x) == s) return x;
    return std::nullopt;
}
const std::vector<SoundItem::Shape>& SoundItem::allShapes() {
    static const std::vector<Shape> v { Shape::click, Shape::hit, Shape::rise, Shape::swell, Shape::steady, Shape::pulsing, Shape::mixed };
    return v;
}
std::string SoundItem::title (Shape s) {
    switch (s) {
        case Shape::click: return "Click"; case Shape::hit: return "Hit"; case Shape::rise: return "Rise"; case Shape::swell: return "Swell";
        case Shape::steady: return "Steady"; case Shape::pulsing: return "Pulsing"; case Shape::mixed: return "Mixed";
    }
    return {};
}
std::string SoundItem::about (Shape s) {
    switch (s) {
        case Shape::click: return "Very short: taps, ticks, UI sounds";
        case Shape::hit: return "Starts loud and dies away: impacts, thuds, slams";
        case Shape::rise: return "Builds to its end: risers, whooshes in";
        case Shape::swell: return "Builds, then falls: pass-bys, whooshes";
        case Shape::steady: return "Holds its level: ambiences, tones, beds";
        case Shape::pulsing: return "Repeats: steps, rattles, rhythms";
        case Shape::mixed: return "No single shape";
    }
    return {};
}
std::string SoundItem::toString (Tone t) { return t == Tone::low ? "low" : t == Tone::mid ? "mid" : "bright"; }
std::optional<SoundItem::Tone> SoundItem::toneFrom (const std::string& s) {
    if (s == "low") return Tone::low;
    if (s == "mid") return Tone::mid;
    if (s == "bright") return Tone::bright;
    return std::nullopt;
}
std::string SoundItem::title (Tone t) { return t == Tone::low ? "Low" : t == Tone::mid ? "Mid" : "Bright"; }

namespace {
/// A string as Swift's JSONEncoder escapes it: quotes, backslashes, slashes and control characters.
void appendString (std::string& o, const std::string& s) {
    o += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '/': o += "\\/"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            case '\b': o += "\\b"; break;
            case '\f': o += "\\f"; break;
            default:
                if (c < 0x20) o += fmt ("\\u%04x", c);
                else o += (char) c;
        }
    }
    o += '"';
}
/// Numbers in their shortest exact form, whole ones without a point, as Swift writes Double and Float.
template <typename T> void appendNumber (std::string& o, T v) {
    if (! std::isfinite (v)) { o += "0"; return; }
    if (v == std::floor (v) && std::abs (v) < 1e15) { o += std::to_string ((long long) v); return; }
    char buf[64];
    auto r = std::to_chars (buf, buf + sizeof (buf), v);
    o.append (buf, r.ptr);
}
}

std::string SoundItem::toJSONText() const {
    std::string o = "{";
    o += "\"path\":"; appendString (o, path);
    o += ",\"folder\":"; appendString (o, folder);
    o += ",\"name\":"; appendString (o, name);
    o += ",\"duration\":"; appendNumber (o, duration);
    o += ",\"peakDB\":"; appendNumber (o, peakDB);
    o += ",\"envelope\":[";
    for (size_t i = 0; i < envelope.size(); ++i) { if (i) o += ','; appendNumber (o, envelope[i]); }
    o += "],\"shape\":"; appendString (o, toString (shape));
    o += ",\"tone\":"; appendString (o, toString (tone));
    o += ",\"centroid\":"; appendNumber (o, centroid);
    if (note) { o += ",\"note\":"; appendString (o, *note); }
    o += ",\"modified\":"; appendNumber (o, modified);
    o += ",\"size\":" + std::to_string ((long long) size);
    return o + "}";
}

std::optional<SoundItem> SoundItem::fromJSON (const Json& v) {
    if (! v.is_object() || ! v.contains ("path") || ! v["path"].is_string()) return std::nullopt;
    auto str = [&] (const char* k) { return v.contains (k) && v[k].is_string() ? v[k].get<std::string>() : std::string(); };
    auto num = [&] (const char* k, double fallback) { return v.contains (k) && v[k].is_number() ? v[k].get<double>() : fallback; };
    SoundItem s;
    s.path = str ("path");
    s.folder = str ("folder");
    s.name = str ("name");
    s.duration = num ("duration", 0);
    s.peakDB = num ("peakDB", -120);
    if (v.contains ("envelope") && v["envelope"].is_array())
        for (auto& x : v["envelope"]) s.envelope.push_back (x.is_number() ? x.get<float>() : 0.0f);
    auto shape = shapeFrom (str ("shape"));
    auto tone = toneFrom (str ("tone"));
    if (! shape || ! tone) return std::nullopt;
    s.shape = *shape; s.tone = *tone;
    s.centroid = num ("centroid", 1000);
    if (v.contains ("note") && v["note"].is_string()) s.note = v["note"].get<std::string>();
    s.modified = num ("modified", 0);
    s.size = (int64_t) num ("size", 0);
    return s;
}

// MARK: - Library

const std::vector<std::string>& Library::kinds() {
    static const std::vector<std::string> k { "wav", "wave", "aif", "aiff", "mp3", "m4a", "caf", "flac", "aac" };
    return k;
}

namespace {
double secondsSince1970 (std::filesystem::file_time_type t) {
    auto sys = std::chrono::clock_cast<std::chrono::system_clock> (t);
    return std::chrono::duration<double> (sys.time_since_epoch()).count();
}
bool hidden (const Path& p) {
    auto n = utf8 (p.filename());
    return ! n.empty() && n[0] == '.';
}
}

std::vector<Library::Found> Library::files (const std::vector<Path>& roots) {
    std::vector<Found> out;
    for (auto& root : roots) {
        std::error_code ec;
        if (! std::filesystem::is_directory (root, ec)) continue;
        auto it = std::filesystem::recursive_directory_iterator (root, std::filesystem::directory_options::skip_permission_denied, ec);
        if (ec) continue;
        for (auto end = std::filesystem::recursive_directory_iterator(); it != end; it.increment (ec)) {
            if (ec) break;
            const auto& entry = *it;
            if (hidden (entry.path())) {
                if (entry.is_directory (ec)) it.disable_recursion_pending();
                continue;
            }
            if (! entry.is_regular_file (ec)) continue;
            auto ext = lower (utf8 (entry.path().extension()));
            if (! ext.empty() && ext[0] == '.') ext.erase (0, 1);
            if (std::find (kinds().begin(), kinds().end(), ext) == kinds().end()) continue;
            std::error_code e2;
            auto t = entry.last_write_time (e2);
            auto size = entry.file_size (e2);
            out.push_back ({ entry.path(), e2 ? 0.0 : secondsSince1970 (t), (int64_t) (e2 ? 0 : size) });
            if (out.size() >= 20000) return out;
        }
    }
    return out;
}

Path Library::indexFile() { return appDataFolder() / "library.json"; }

Path Library::home() {
    Path music;
#ifdef _WIN32
    if (const auto profile = envVar ("USERPROFILE"); ! profile.empty()) music = pathFrom (profile) / "Music";
#else
    if (const char* h = std::getenv ("HOME")) music = pathFrom (h) / "Music";
#endif
    if (music.empty()) music = documentsFolder();
    auto u = music / "momolay Sounds";
    std::error_code ec;
    std::filesystem::create_directories (u, ec);
    return u;
}

void Library::load() {
    auto text = readText (indexFile());
    if (! text) return;
    try {
        auto v = Json::parse (*text);
        if (! v.is_array()) return;
        std::vector<SoundItem> got;
        for (auto& x : v) if (auto s = SoundItem::fromJSON (x)) got.push_back (*s);
        items = std::move (got);
    } catch (...) {}
}

std::string Library::indexText (const std::vector<SoundItem>& items) {
    std::string o = "[";
    for (size_t i = 0; i < items.size(); ++i) { if (i) o += ','; o += items[i].toJSONText(); }
    return o + "]";
}

bool Library::save() const {
    auto f = indexFile();
    std::error_code ec;
    std::filesystem::create_directories (f.parent_path(), ec);
    return writeTextAtomic (f, indexText (items));
}

bool Library::naturalLess (const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const bool da = std::isdigit ((unsigned char) a[i]) != 0, db = std::isdigit ((unsigned char) b[j]) != 0;
        if (da && db) {
            size_t i2 = i, j2 = j;
            while (i2 < a.size() && a[i2] == '0') ++i2;
            while (j2 < b.size() && b[j2] == '0') ++j2;
            size_t ie = i2, je = j2;
            while (ie < a.size() && std::isdigit ((unsigned char) a[ie])) ++ie;
            while (je < b.size() && std::isdigit ((unsigned char) b[je])) ++je;
            if (ie - i2 != je - j2) return ie - i2 < je - j2;
            for (size_t k = 0; k < ie - i2; ++k) if (a[i2 + k] != b[j2 + k]) return a[i2 + k] < b[j2 + k];
            i = ie; j = je;
            continue;
        }
        const int ca = std::tolower ((unsigned char) a[i]), cb = std::tolower ((unsigned char) b[j]);
        if (ca != cb) return ca < cb;
        ++i; ++j;
    }
    return a.size() - i < b.size() - j;
}

bool Library::scan (std::function<void (const std::string&)> progress, std::function<bool()> cancelled) {
    if (progress) progress ("Looking for sounds");
    std::map<std::string, SoundItem> known;
    for (auto& i : items) known.emplace (i.path, i);
    auto found = files (folders);
    std::vector<SoundItem> fresh;
    std::vector<Found> todo;
    for (auto& f : found) {
        auto it = known.find (utf8 (f.file));
        if (it != known.end() && it->second.modified == f.modified && it->second.size == f.size) fresh.push_back (it->second);
        else todo.push_back (f);
    }
    int done = 0;
    for (auto& f : todo) {
        if (cancelled && cancelled()) return false;
        if (auto m = measure (f.file, f.modified, f.size)) fresh.push_back (*m);
        ++done;
        if (progress && (done % 8 == 0 || done == (int) todo.size())) progress ("Measuring " + std::to_string (done) + " of " + std::to_string (todo.size()));
    }
    std::stable_sort (fresh.begin(), fresh.end(), [] (const SoundItem& a, const SoundItem& b) { return naturalLess (a.name, b.name); });
    items = std::move (fresh);
    save();
    return true;
}

// MARK: Measuring

std::optional<SoundItem> Library::measure (const Path& file, double modified, int64_t size) {
    // FFmpeg hands every file back at 48 kHz stereo; the measuring does not depend on the rate, so it works on that.
    // Only the first minute is measured, as on the Mac; the length comes from the container.
    auto a = Media::decodeAudio (file, nullptr, 60);
    if (! a) return std::nullopt;
    const double rate = Media::sampleRate;
    const double decoded = (double) a->left.size() / rate;
    const double total = decoded >= 59.9 ? std::max (decoded, Media::duration (file)) : decoded;
    const size_t frames = (size_t) std::min ((double) a->left.size(), rate * 60);
    if (frames <= 64) return std::nullopt;
    std::vector<float> mono (frames);
    for (size_t i = 0; i < frames; ++i) mono[i] = (a->left[i] + a->right[i]) * 0.5f;
    return measure (mono, rate, total, file, modified, size);
}

SoundItem Library::measure (const std::vector<float>& mono, double rate, double duration, const Path& file, double modified, int64_t size) {
    const int n = (int) mono.size();
    float peak = 0;
    for (auto v : mono) peak = std::max (peak, std::abs (v));
    // Loudness over the length, in 48 steps, then scaled so the loudest step is 1.
    const int points = 48;
    std::vector<float> env ((size_t) points, 0.0f);
    for (int i = 0; i < points; ++i) {
        int a = (int) ((int64_t) i * n / points), b = std::max (a + 1, (int) ((int64_t) (i + 1) * n / points));
        int e = std::min (n, b);
        double acc = 0;
        for (int j = a; j < e; ++j) acc += (double) mono[(size_t) j] * mono[(size_t) j];
        env[(size_t) i] = e > a ? (float) std::sqrt (acc / (e - a)) : 0.0f;
    }
    float top = *std::max_element (env.begin(), env.end());
    if (top > 0) for (auto& v : env) v /= top;
    SoundItem s;
    s.path = utf8 (file);
    s.folder = utf8 (file.parent_path().filename());
    s.name = utf8 (file.stem());
    s.duration = duration;
    s.peakDB = peak > 0 ? (double) (20 * std::log10 (peak)) : -120;
    s.envelope = env;
    s.shape = shape (env, duration);
    s.centroid = centroid (mono, rate, env);
    s.tone = s.centroid < 600 ? SoundItem::Tone::low : s.centroid < 3000 ? SoundItem::Tone::mid : SoundItem::Tone::bright;
    s.note = pitch (mono, rate, env);
    s.modified = modified;
    s.size = size;
    return s;
}

SoundItem::Shape Library::shape (const std::vector<float>& e, double duration) {
    using S = SoundItem::Shape;
    const int n = (int) e.size();
    if (n < 8) return S::mixed;
    if (duration < 0.18) return S::click;
    const auto top = std::max_element (e.begin(), e.end());
    const double peakAt = (double) (top - e.begin()) / (n - 1);
    auto mean = [&] (double a, double b) {
        int s = (int) (a * n), t = std::max (s + 1, (int) (b * n));
        int end = std::min (n, t);
        float sum = 0;
        for (int i = s; i < end; ++i) sum += e[(size_t) i];
        return sum / (float) (end - s);
    };
    const float first = mean (0, 0.25), middle = mean (0.35, 0.65), last = mean (0.75, 1);
    // Dips and returns: how many times it falls well below its surroundings and comes back.
    int bumps = 0;
    bool up = e[0] > 0.5f;
    for (auto v : e) {
        if (up && v < 0.25f) up = false;
        else if (! up && v > 0.6f) { up = true; ++bumps; }
    }
    if (bumps >= 3) return S::pulsing;
    float bodyMin = std::numeric_limits<float>::max();
    for (int i = n / 10; i < n * 9 / 10; ++i) bodyMin = std::min (bodyMin, e[(size_t) i]);
    if (bodyMin > 0.42f) return S::steady;
    if (peakAt < 0.2 && middle < 0.45f && last < 0.25f) return S::hit;
    if (peakAt > 0.72 && first < 0.4f) return S::rise;
    if (peakAt >= 0.2 && peakAt <= 0.8 && first < 0.5f && last < 0.5f) return S::swell;
    if (peakAt < 0.3 && last < 0.35f) return S::hit;
    return S::mixed;
}

double Library::centroid (const std::vector<float>& x, double rate, const std::vector<float>& env) {
    const int size = 4096;
    if (x.size() < 256) return 1000;
    FFT fft (size);
    std::vector<float> window ((size_t) size);
    for (int i = 0; i < size; ++i) window[(size_t) i] = (float) (0.5 * (1 - std::cos (2 * pi * i / size)));
    std::vector<double> sum ((size_t) size / 2, 0.0);
    // Frames taken where the sound is loud, so silence at the ends does not count.
    std::vector<int> loud;
    for (int i = 0; i < (int) env.size(); ++i) if (env[(size_t) i] > 0.35f) loud.push_back (i);
    std::vector<int> picks;
    if (loud.empty()) picks = { 0 };
    else for (int i = 0; i < (int) loud.size(); i += std::max (1, (int) loud.size() / 8)) picks.push_back (loud[(size_t) i]);
    std::vector<float> re ((size_t) size), im ((size_t) size);
    const int count = (int) x.size();
    for (int step : picks) {
        int start = (int) std::min ((int64_t) std::max (0, count - size), (int64_t) step * count / std::max (1, (int) env.size()));
        int take = std::min (size, count - start);
        std::fill (re.begin(), re.end(), 0.0f);
        std::fill (im.begin(), im.end(), 0.0f);
        for (int i = 0; i < take; ++i) re[(size_t) i] = x[(size_t) (start + i)] * window[(size_t) i];
        fft.forward (re.data(), im.data());
        for (int k = 1; k < size / 2; ++k) sum[(size_t) k] += (double) re[(size_t) k] * re[(size_t) k] + (double) im[(size_t) k] * im[(size_t) k];
    }
    double weighted = 0, total = 0;
    for (int k = 1; k < size / 2; ++k) {
        double m = sum[(size_t) k];     // by power: a low thump with a little hiss on top still reads as low
        weighted += m * k * rate / size;
        total += m;
    }
    return total > 0 ? weighted / total : 1000;
}

std::optional<std::string> Library::pitch (const std::vector<float>& x, double rate, const std::vector<float>& env) {
    const int size = 4096;
    if ((int) x.size() < size) return std::nullopt;
    // Just after the loudest moment, past the attack.
    const int peakIndex = (int) (std::max_element (env.begin(), env.end()) - env.begin());
    const int at = (int) ((int64_t) peakIndex * (int64_t) x.size() / std::max (1, (int) env.size()));
    const int start = std::min ((int) x.size() - size, at + (int) (rate * 0.02));
    const float* p = x.data() + start;
    double energy = 0;
    for (int i = 0; i < size; ++i) energy += (double) p[i] * p[i];
    if (! (energy > 1e-4)) return std::nullopt;
    const int minLag = (int) (rate / 2000), maxLag = std::min (size / 2, (int) (rate / 55));
    std::vector<float> r ((size_t) maxLag + 2, 0.0f);
    for (int lag = std::max (1, minLag - 1); lag <= maxLag; ++lag) {
        double dot = 0, e1 = 0, e2 = 0;
        for (int i = 0; i < size - lag; ++i) { dot += (double) p[i] * p[i + lag]; e1 += (double) p[i] * p[i]; e2 += (double) p[i + lag] * p[i + lag]; }
        r[(size_t) lag] = (float) (dot / std::max (1e-9, std::sqrt (e1 * e2)));
    }
    // Any smooth sound is like itself a moment later. A note is one that stops being so and then comes back:
    // only repeats after the likeness has first fallen away count.
    int from = -1;
    for (int lag = minLag; lag < maxLag; ++lag) if (r[(size_t) lag] < 0.4f) { from = lag; break; }
    if (from < 0) return std::nullopt;
    float bestR = -1;
    for (int lag = from; lag < maxLag; ++lag) bestR = std::max (bestR, r[(size_t) lag]);
    if (! (bestR > 0.88f)) return std::nullopt;
    // The shortest repeat that is as good as the best one: the note itself, not an octave below it.
    int best = 0;
    for (int lag = from; lag < maxLag; ++lag)
        if (r[(size_t) lag] >= bestR - 0.04f && r[(size_t) lag] > r[(size_t) lag - 1] && r[(size_t) lag] >= r[(size_t) lag + 1]) { best = lag; break; }
    if (best <= 0) return std::nullopt;
    // Between whole samples, by the curve through the peak and its neighbours.
    double a = r[(size_t) best - 1], b = r[(size_t) best], c = r[(size_t) best + 1];
    double bend = a - 2 * b + c;
    double exact = best + (std::abs (bend) > 1e-9 ? 0.5 * (a - c) / bend : 0);
    double hz = rate / exact;
    int midi = (int) std::round (69 + 12 * std::log2 (hz / 440));
    if (midi < 24 || midi > 108) return std::nullopt;
    static const char* names[] { "C", "C\xe2\x99\xaf", "D", "D\xe2\x99\xaf", "E", "F", "F\xe2\x99\xaf", "G", "G\xe2\x99\xaf", "A", "A\xe2\x99\xaf", "B" };
    return std::string (names[midi % 12]) + std::to_string (midi / 12 - 1);
}

float Library::likeness (const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size() || a.empty()) return 0;
    float dot = 0, aa = 0, bb = 0;
    for (size_t i = 0; i < a.size(); ++i) { dot += a[i] * b[i]; aa += a[i] * a[i]; bb += b[i] * b[i]; }
    return dot / std::max (1e-9f, std::sqrt (aa * bb));
}

std::vector<SoundItem> Library::find (const std::string& text, std::optional<SoundItem::Shape> shape, std::optional<SoundItem::Tone> tone,
                                      double minLength, double maxLength, std::optional<std::string> folder, const SoundItem* like) const {
    std::vector<std::string> words;
    for (auto& w : split (lower (text), ' ')) if (! w.empty()) words.push_back (w);
    std::vector<SoundItem> out;
    for (auto& i : items) {
        if (shape && i.shape != *shape) continue;
        if (tone && i.tone != *tone) continue;
        if (! (i.duration >= minLength && i.duration <= maxLength)) continue;
        if (folder && i.folder != *folder) continue;
        bool all = true;
        const auto name = lower (i.name), dir = lower (i.folder), note = lower (i.note.value_or (""));
        for (auto& w : words)
            if (! (name.find (w) != std::string::npos || dir.find (w) != std::string::npos || note == w)) { all = false; break; }
        if (all) out.push_back (i);
    }
    if (like) {
        out.erase (std::remove_if (out.begin(), out.end(), [&] (const SoundItem& s) { return s.id() == like->id(); }), out.end());
        std::stable_sort (out.begin(), out.end(), [&] (const SoundItem& a, const SoundItem& b) {
            return likeness (a.envelope, like->envelope) > likeness (b.envelope, like->envelope);
        });
    }
    return out;
}

} // namespace mt
