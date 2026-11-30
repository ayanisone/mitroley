#include "Extras.h"
#include "Media/Media.h"
#include "Platform.h"
#include "UI/Look/Look.h"
#include "UI/Look/Glass.h"
#include "UI/Look/Controls.h"
#include "UI/Timeline/TimelineEdits.h"
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#endif

namespace mt::Extras {

namespace fs = std::filesystem;

// MARK: - Problem reports

Path reportsFolder() { return appDataFolder() / "Reports"; }

#ifdef _WIN32
namespace {

wchar_t crashDir[MAX_PATH] = {};
char line[1024];

void put (HANDLE f, const char* s) { DWORD n = 0; WriteFile (f, s, (DWORD) std::strlen (s), &n, nullptr); }

/// "momolay.exe+0x1a2b3": the module's file name only, so no folder (and no user name) is in the report.
void where (HANDLE f, const void* address) {
    HMODULE m = nullptr;
    wchar_t path[MAX_PATH] = L"?";
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) address, &m) && m) {
        GetModuleFileNameW (m, path, MAX_PATH);
        const wchar_t* leaf = wcsrchr (path, L'\\');
        WideCharToMultiByte (CP_UTF8, 0, leaf ? leaf + 1 : path, -1, name, MAX_PATH, nullptr, nullptr);
    }
    _snprintf_s (line, sizeof (line), _TRUNCATE, "  %s+0x%llx\r\n", name, (unsigned long long) ((const char*) address - (const char*) m));
    put (f, line);
}

/// Writes the report: when, what failed and where, then the calls that led there. Runs while the app is failing,
/// so it uses fixed buffers and the plain Win32 calls only.
void writeReport (const char* what, const EXCEPTION_RECORD* rec) {
    SYSTEMTIME t;
    GetLocalTime (&t);
    wchar_t file[MAX_PATH];
    CreateDirectoryW (crashDir, nullptr);
    _snwprintf_s (file, MAX_PATH, _TRUNCATE, L"%s\\crash-%04d%02d%02d-%02d%02d%02d-%03d.txt", crashDir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    HANDLE f = CreateFileW (file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    _snprintf_s (line, sizeof (line), _TRUNCATE, "momolay quit unexpectedly\r\nWhen: %04d-%02d-%02d %02d:%02d:%02d\r\nFailure: %s\r\n",
                 t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, what);
    put (f, line);
    if (rec) {
        _snprintf_s (line, sizeof (line), _TRUNCATE, "Code: 0x%08lx\r\nAt:\r\n", (unsigned long) rec->ExceptionCode);
        put (f, line);
        where (f, rec->ExceptionAddress);
        if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
            _snprintf_s (line, sizeof (line), _TRUNCATE, "  (%s address 0x%llx)\r\n", rec->ExceptionInformation[0] == 1 ? "writing" : rec->ExceptionInformation[0] == 8 ? "running" : "reading",
                         (unsigned long long) rec->ExceptionInformation[1]);
            put (f, line);
        }
    }
    _snprintf_s (line, sizeof (line), _TRUNCATE, "Thread: %lu\r\nWhere it was:\r\n", GetCurrentThreadId());
    put (f, line);
    void* frames[48];
    const USHORT n = RtlCaptureStackBackTrace (1, 48, frames, nullptr);
    for (USHORT i = 0; i < n; ++i) where (f, frames[i]);
    put (f, "\r\nThis report stays on this PC. Nothing is sent anywhere.\r\n");
    CloseHandle (f);
}

const char* nameOf (DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "access violation";
        case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
        case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
        case 0xE06D7363: return "C++ exception not caught";
        default: return "unhandled exception";
    }
}

LONG WINAPI onCrash (EXCEPTION_POINTERS* e) {
    static volatile LONG once = 0;
    if (InterlockedExchange (&once, 1) == 0) writeReport (nameOf (e && e->ExceptionRecord ? e->ExceptionRecord->ExceptionCode : 0), e ? e->ExceptionRecord : nullptr);
    return EXCEPTION_CONTINUE_SEARCH;   // Windows then ends the app as it would have
}

[[noreturn]] void onTerminate() {
    writeReport ("std::terminate (an exception nobody caught, or a broken promise)", nullptr);
    std::abort();
}

} // namespace

void installCrashHandler() {
    auto dir = reportsFolder().wstring();
    wcsncpy_s (crashDir, dir.c_str(), _TRUNCATE);
    SetUnhandledExceptionFilter (onCrash);
    std::set_terminate (onTerminate);
}
#else
void installCrashHandler() {}
#endif

namespace {
std::string stamp() {
    auto t = std::time (nullptr);
    std::tm tm {};
#ifdef _WIN32
    localtime_s (&tm, &t);
#else
    localtime_r (&t, &tm);
#endif
    char b[40];
    std::strftime (b, sizeof (b), "crash-%Y%m%d-%H%M%S", &tm);
    return b;
}
}

Path latestReport (Store& s) {
    // The first time, only crashes from now on count (ProblemReports.latest).
    if (! s.settings().has ("crashSeen")) { s.settings().set ("crashSeen", stamp()); s.settings().save(); return {}; }
    const std::string seen = s.settings().string ("crashSeen");
    std::error_code ec;
    Path best;
    std::string bestName;
    for (auto& e : fs::directory_iterator (reportsFolder(), ec)) {
        const auto name = utf8 (e.path().filename());
        if (name.rfind ("crash-", 0) != 0 || e.path().extension() != ".txt") continue;
        if (name > seen && name > bestName) { best = e.path(); bestName = name; }
    }
    return best;
}

void markSeen (Store& s) {
    std::string newest = stamp();
    std::error_code ec;
    for (auto& e : fs::directory_iterator (reportsFolder(), ec)) newest = std::max (newest, utf8 (e.path().filename()));
    s.settings().set ("crashSeen", newest);
    s.settings().save();
}

// MARK: - The opening

std::vector<uint8_t> chord() {
    const double rate = 48000, length = 2.4;
    const int n = (int) (rate * length);
    const double notes[5][2] { { 146.83, 0.9 }, { 220.0, 0.7 }, { 293.66, 0.8 }, { 369.99, 0.55 }, { 440.0, 0.4 } };
    std::vector<uint8_t> pcm;
    pcm.reserve ((size_t) n * 4);
    auto s16 = [&pcm] (int16_t v) { pcm.push_back ((uint8_t) (v & 0xff)); pcm.push_back ((uint8_t) ((v >> 8) & 0xff)); };
    for (int i = 0; i < n; ++i) {
        const double t = i / rate;
        // In over 60 ms, then a slow fall; the last 0.3 s fades to nothing so it never clicks off.
        const double swell = std::min (1.0, t / 0.06), fall = std::exp (-t * 1.9), tail = std::min (1.0, (length - t) / 0.3);
        const double env = swell * swell * (3 - 2 * swell) * fall * tail;
        double l = 0, r = 0;
        for (int k = 0; k < 5; ++k) {
            const double drift = 0.35 + 0.1 * k, own = std::exp (-t * k * 0.35), hz = notes[k][0], lv = notes[k][1];
            l += lv * own * (std::sin (2 * pi * (hz - drift) * t) + 0.12 * std::sin (2 * pi * 2 * (hz - drift) * t));
            r += lv * own * (std::sin (2 * pi * (hz + drift) * t) + 0.12 * std::sin (2 * pi * 2 * (hz + drift) * t));
        }
        s16 ((int16_t) (std::clamp (l * env * 0.2, -1.0, 1.0) * 32000));
        s16 ((int16_t) (std::clamp (r * env * 0.2, -1.0, 1.0) * 32000));
    }
    std::vector<uint8_t> wav;
    auto str = [&wav] (const char* s) { wav.insert (wav.end(), s, s + 4); };
    auto u32 = [&wav] (uint32_t v) { for (int k = 0; k < 4; ++k) wav.push_back ((uint8_t) (v >> (8 * k))); };
    auto u16 = [&wav] (uint16_t v) { wav.push_back ((uint8_t) v); wav.push_back ((uint8_t) (v >> 8)); };
    str ("RIFF"); u32 ((uint32_t) (36 + pcm.size())); str ("WAVE"); str ("fmt ");
    u32 (16); u16 (1); u16 (2); u32 ((uint32_t) rate); u32 ((uint32_t) rate * 4); u16 (4); u16 (16);
    str ("data"); u32 ((uint32_t) pcm.size());
    wav.insert (wav.end(), pcm.begin(), pcm.end());
    return wav;
}

void chime() {
#ifdef _WIN32
    // Your own opening sound, if you put one here (PlaySound takes WAV only).
    const Path custom = appDataFolder() / "opening.wav";
    std::error_code ec;
    if (fs::exists (custom, ec)) { PlaySoundW (custom.wstring().c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT); return; }
    static std::vector<uint8_t> wav = [] {
        auto w = chord();
        // At 0.55 of full level, as the Mac's player plays it.
        for (size_t i = 44; i + 1 < w.size(); i += 2) {
            auto v = (int16_t) (w[i] | (w[i + 1] << 8));
            v = (int16_t) (v * 0.55);
            w[i] = (uint8_t) (v & 0xff); w[i + 1] = (uint8_t) ((v >> 8) & 0xff);
        }
        return w;
    }();
    PlaySoundW ((LPCWSTR) wav.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
#endif
}

Splash::Splash() { setIgnoresMouseEvents (true, false); setOnTop (true); setVisible (false); }

void Splash::start (Store& s) {
    static bool shown = false;
    if (shown) return;
    shown = true;
    if (s.settings().flag ("startupSound", true)) chime();
    began = 0;     // the clock starts with the first frame on screen
    setVisible (true);
    redraw();
}

void Splash::draw (visage::Canvas& c) {
    if (began < 0) return;
    if (began == 0) began = nowSeconds();
    const double t = nowSeconds() - began;
    // In over 0.25 s, held to 0.9 s, out over 0.45 s; a hair of growth unless motion is reduced.
    double a, scale;
    if (t < 0.25) { const double u = t / 0.25; a = 1 - (1 - u) * (1 - u); scale = 0.94 + 0.06 * a; }
    else if (t < 0.9) { a = 1; scale = 1; }
    else if (t < 1.35) { const double u = (t - 0.9) / 0.45; a = 1 - u * u * (3 - 2 * u); scale = 1 + 0.04 * (1 - a); }
    else { setVisible (false); began = -1; return; }
    if (Look::reduceMotion()) scale = 1;
    const float size = (float) (46 * scale), w = width(), h = height();
    const std::string name = "momolay";
    const float tw = textWidth (name, size, true);
    // A soft shadow under the name, then the name.
    drawText (c, name, size, true, black ((float) (0.45 * a)), (w - tw) / 2 - 20, h / 2 - size + 8, tw + 40, size * 2, visage::Font::kCenter);
    drawText (c, name, size, true, white ((float) a), (w - tw) / 2 - 20, h / 2 - size, tw + 40, size * 2, visage::Font::kCenter);
    redraw();
}

// MARK: - Crash bar

CrashBar::CrashBar (Store& s) : store (s) {
    setOnTop (true);
    setVisible (false);
    addChild (&show);
    addChild (&later);
    show.onClick = [this] {
        if (! report.empty()) Platform::openPath (report);
        markSeen (store);
        report.clear();
        setVisible (false);
    };
    later.onClick = [this] { markSeen (store); report.clear(); setVisible (false); };
    startTimer (500);
}

bool CrashBar::check() {
    // A moment after launch, as on the Mac, so it does not arrive with the window.
    if (since < 0) since = nowSeconds();
    if (! looked && nowSeconds() - since > 2.5) {
        looked = true;
        report = latestReport (store);
        if (! report.empty()) {
            const float bw = later.idealWidth(), sw = show.idealWidth();
            later.setBounds (kWidth - 14 - bw, (kHeight - PillButton::kHeight) / 2, bw, PillButton::kHeight);
            show.setBounds (kWidth - 14 - bw - 8 - sw, (kHeight - PillButton::kHeight) / 2, sw, PillButton::kHeight);
            setVisible (true);
            redraw();
        }
    }
    return ! report.empty();
}

void CrashBar::draw (visage::Canvas& c) {
    const float w = width(), h = height();
    GlassPanel::drawShadow (c, 0, 0, w, h, 14);
    c.setColor (vc (Theme::current().panel.mix (Colour::hex (0xffffff), 0.06)));
    c.roundedRectangle (0, 0, w, h, 14);
    c.setColor (visage::Brush::vertical (white (0.22f), white (0.08f)));
    c.roundedRectangleBorder (0, 0, w, h, 14, 1);
    c.setColor (vc (Theme::accent()));
    c.triangle (18, h / 2 + 7, 26, h / 2 - 7, 34, h / 2 + 7);
    drawText (c, "momolay quit unexpectedly last time", 12, true, white (1), 44, 8, w - 260, 17);
    drawText (c, "A report was saved on this PC. Nothing is sent anywhere.", 11.5f, false, vc (Theme::secondary()), 44, 25, w - 260, 16);
}

void CrashBar::mouseDown (const visage::MouseEvent&) {}

// MARK: - Speaker split

std::optional<std::vector<Speaker>> layout (int channels, bool adm) {
    const Speaker l { "L", Vec3 { -1, 1, 0 } }, r { "R", Vec3 { 1, 1, 0 } }, c { "C", Vec3 { 0, 1, 0 } }, lfe { "LFE", std::nullopt };
    const Speaker lss { "Lss", Vec3 { -1, 0, 0 } }, rss { "Rss", Vec3 { 1, 0, 0 } }, lrs { "Lrs", Vec3 { -1, -1, 0 } }, rrs { "Rrs", Vec3 { 1, -1, 0 } };
    const Speaker ltf { "Ltf", Vec3 { -1, 0.5, 1 } }, rtf { "Rtf", Vec3 { 1, 0.5, 1 } }, ltr { "Ltr", Vec3 { -1, -0.5, 1 } }, rtr { "Rtr", Vec3 { 1, -0.5, 1 } };
    const Speaker lts { "Lts", Vec3 { -1, 0, 1 } }, rts { "Rts", Vec3 { 1, 0, 1 } };
    // A Dolby Atmos master: a 7.1.2 bed in its own order, then the objects.
    if (adm && channels >= 10) {
        std::vector<Speaker> out { l, r, c, lfe, lss, rss, lrs, rrs, lts, rts };
        for (int i = 0; i < channels - 10; ++i) out.push_back ({ "Object " + std::to_string (i + 1), Vec3 { 0, 1, 0 } });
        return out;
    }
    switch (channels) {
        case 3: return std::vector<Speaker> { l, r, c };
        case 4: return std::vector<Speaker> { l, r, { "Ls", lrs.pos }, { "Rs", rrs.pos } };
        case 6: return std::vector<Speaker> { l, r, c, lfe, { "Ls", lss.pos }, { "Rs", rss.pos } };
        case 8: return std::vector<Speaker> { l, r, c, lfe, lrs, rrs, lss, rss };
        case 10: return std::vector<Speaker> { l, r, c, lfe, lrs, rrs, lss, rss, lts, rts };
        case 12: return std::vector<Speaker> { l, r, c, lfe, lrs, rrs, lss, rss, ltf, rtf, ltr, rtr };
        default: return std::nullopt;
    }
}

namespace {
/// A PCM or float WAV, read whole: its rate, channels and samples, interleaved, as float.
struct Wav { int rate = 0, channels = 0, bits = 0; bool isFloat = false; std::vector<float> samples; };

uint32_t le32 (const uint8_t* p) { return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24); }
uint16_t le16 (const uint8_t* p) { return (uint16_t) (p[0] | (p[1] << 8)); }

/// Reads the header (and with `data`, the samples). False when it is not a WAV this can read.
bool readWav (const Path& path, Wav& w, bool data) {
    std::ifstream in (path, std::ios::binary);
    uint8_t head[12];
    if (! in.read ((char*) head, 12) || std::memcmp (head, "RIFF", 4) != 0 || std::memcmp (head + 8, "WAVE", 4) != 0) return false;
    bool fmt = false;
    uint8_t ch[8];
    while (in.read ((char*) ch, 8)) {
        const uint32_t size = le32 (ch + 4);
        if (std::memcmp (ch, "fmt ", 4) == 0) {
            std::vector<uint8_t> f (size);
            if (size < 16 || ! in.read ((char*) f.data(), size)) return false;
            uint16_t tag = le16 (f.data());
            w.channels = le16 (f.data() + 2);
            w.rate = (int) le32 (f.data() + 4);
            w.bits = le16 (f.data() + 14);
            if (tag == 0xFFFE && size >= 26) tag = le16 (f.data() + 24);   // WAVE_FORMAT_EXTENSIBLE: the sub-format
            if (tag != 1 && tag != 3) return false;
            w.isFloat = tag == 3;
            fmt = true;
            if (size & 1) in.ignore (1);
        } else if (std::memcmp (ch, "data", 4) == 0) {
            if (! fmt) return false;
            if (! data) return true;
            const int bytes = w.bits / 8;
            if (bytes < 2 || bytes > 4 || w.channels < 1) return false;
            std::vector<uint8_t> raw (size);
            in.read ((char*) raw.data(), size);
            raw.resize ((size_t) in.gcount());
            const size_t n = raw.size() / (size_t) bytes;
            w.samples.resize (n);
            for (size_t i = 0; i < n; ++i) {
                const uint8_t* p = raw.data() + i * (size_t) bytes;
                float v = 0;
                if (w.isFloat && bytes == 4) { uint32_t u = le32 (p); std::memcpy (&v, &u, 4); }
                else if (bytes == 2) v = (float) (int16_t) le16 (p) / 32768.0f;
                else if (bytes == 3) v = (float) ((int32_t) (((uint32_t) p[0] << 8) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 24)) >> 8) / 8388608.0f;
                else v = (float) (int32_t) le32 (p) / 2147483648.0f;
                w.samples[i] = v;
            }
            return true;
        } else {
            in.seekg ((std::streamoff) (size + (size & 1)), std::ios::cur);
        }
    }
    return fmt && ! data;
}

/// One channel as a 24-bit mono WAV at the file's own rate.
bool writeMono24 (const Path& path, const Wav& w, int channel) {
    const size_t frames = w.samples.size() / (size_t) w.channels;
    std::vector<uint8_t> o;
    o.reserve (44 + frames * 3);
    auto str = [&o] (const char* s) { o.insert (o.end(), s, s + 4); };
    auto u32 = [&o] (uint32_t v) { for (int k = 0; k < 4; ++k) o.push_back ((uint8_t) (v >> (8 * k))); };
    auto u16 = [&o] (uint16_t v) { o.push_back ((uint8_t) v); o.push_back ((uint8_t) (v >> 8)); };
    str ("RIFF"); u32 ((uint32_t) (36 + frames * 3)); str ("WAVE"); str ("fmt ");
    u32 (16); u16 (1); u16 (1); u32 ((uint32_t) w.rate); u32 ((uint32_t) w.rate * 3); u16 (3); u16 (24);
    str ("data"); u32 ((uint32_t) (frames * 3));
    for (size_t i = 0; i < frames; ++i) {
        const float v = std::clamp (w.samples[i * (size_t) w.channels + (size_t) channel], -1.0f, 1.0f);
        const auto s = (int32_t) std::lround (v * 8388607.0f);
        o.push_back ((uint8_t) (s & 0xff)); o.push_back ((uint8_t) ((s >> 8) & 0xff)); o.push_back ((uint8_t) ((s >> 16) & 0xff));
    }
    std::ofstream out (path, std::ios::binary);
    out.write ((const char*) o.data(), (std::streamsize) o.size());
    return (bool) out;
}
} // namespace

int wavChannels (const Path& p) {
    Wav w;
    return readWav (p, w, false) ? w.channels : 0;
}

int channelsOf (const Path& p) {
    if (int n = wavChannels (p)) return n;
    return Media::channelCount (p);
}

bool isADM (const Path& p) {
    std::ifstream in (p, std::ios::binary);
    if (! in) return false;
    in.seekg (0, std::ios::end);
    const auto size = (int64_t) in.tellg();
    auto has = [&] (int64_t offset, int64_t length) {
        std::string d ((size_t) std::max<int64_t> (0, length), '\0');
        in.clear();
        in.seekg ((std::streamoff) offset);
        in.read (d.data(), (std::streamsize) d.size());
        d.resize ((size_t) in.gcount());
        return d.find ("axml") != std::string::npos || d.find ("chna") != std::string::npos;
    };
    return has (0, std::min<int64_t> (4096, size)) || (size > 4000000 ? has (size - 4000000, 4000000) : has (0, size));
}

void importSplit (Store& s, const Path& source, double at, std::function<void (std::string)> done) {
    const int n = channelsOf (source);
    const bool adm = isADM (source);
    const auto speakers = layout (n, adm);
    const std::string leaf = utf8 (source.filename());
    if (! speakers) {
        std::string e = leaf + " has " + std::to_string (n) + " channels, which is not a speaker layout momolay knows.";
        s.say (e, true);
        if (done) done (e);
        return;
    }
    s.busy = "Splitting " + leaf;
    s.changed();
    const std::string sub = "split-" + newId().substr (0, 8);
    const Path dir = s.folder / "Audio" / pathFrom (sub);
    const std::string base = utf8 (source.stem());
    Store* st = &s;
    const auto layoutCopy = *speakers;
    std::thread ([st, source, dir, sub, base, at, adm, leaf, layoutCopy, done] {
        std::vector<std::pair<std::string, double>> made;
        Wav w;
        bool ok = readWav (source, w, true) && w.rate > 0;
        if (! ok) {
            // Not a WAV this reads (FLAC, AIFF, M4A, MKV…): FFmpeg gives every channel at 48 kHz, in the file's order.
            if (auto ch = Media::decodeChannels (source); ch && ! ch->empty()) {
                w = {};
                w.rate = (int) Media::sampleRate;
                w.channels = (int) ch->size();
                const size_t frames = ch->front().size();
                w.samples.resize (frames * ch->size());
                for (size_t c = 0; c < ch->size(); ++c)
                    for (size_t i = 0; i < frames && i < (*ch)[c].size(); ++i) w.samples[i * ch->size() + c] = (*ch)[c][i];
                ok = true;
            }
        }
        if (ok) {
            std::error_code ec;
            fs::create_directories (dir, ec);
            const double length = (double) (w.samples.size() / (size_t) w.channels) / w.rate;
            for (int c = 0; c < std::min (w.channels, (int) layoutCopy.size()) && ok; ++c) {
                const std::string name = fmt ("%02d %s.wav", c + 1, layoutCopy[(size_t) c].name.c_str());
                ok = writeMono24 (dir / pathFrom (name), w, c);
                made.push_back ({ name, length });
            }
        }
        visage::runOnEventThread ([st, ok, made, sub, base, at, adm, leaf, layoutCopy, done] {
            st->busy.clear();
            if (! ok) {
                std::string e = leaf + " could not be read.";
                st->say (e, true);
                st->changed();
                if (done) done (e);
                return;
            }
            st->mutate ([&] (Project& p) {
                TrackGroup g;
                g.name = base;
                if (! p.groups) p.groups.emplace();
                p.groups->push_back (g);
                for (size_t i = 0; i < made.size(); ++i) {
                    Track t;
                    t.name = layoutCopy[i].name;
                    t.kind = TrackKind::fx;
                    t.spaceMode = SpaceMode::dry;
                    t.groupID = g.id;
                    if (layoutCopy[i].pos) { t.spatial = true; t.position = *layoutCopy[i].pos; } else t.lfe = 1;
                    Clip c;
                    c.name = base + " " + layoutCopy[i].name;
                    c.start = at;
                    c.duration = made[i].second;
                    Take k;
                    k.file = "Audio/" + sub + "/" + made[i].first;
                    k.duration = made[i].second;
                    c.takes = { k };
                    t.clips = { c };
                    p.tracks.push_back (t);
                }
            });
            st->say (leaf + ": " + std::to_string (made.size()) + " speakers, one track each" + (adm ? " (Atmos master: a 7.1.2 bed, then its objects)" : ""));
            st->changed();
            if (done) done ("");
        });
    }).detach();
}

} // namespace mt::Extras
