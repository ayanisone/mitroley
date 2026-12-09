#include "Base.h"
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <random>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace mt {

std::string newId() {
    static thread_local std::mt19937_64 rng { std::random_device {}() ^ (uint64_t) std::chrono::high_resolution_clock::now().time_since_epoch().count() };
    uint8_t b[16];
    for (int i = 0; i < 16; i += 8) {
        auto r = rng();
        for (int k = 0; k < 8; ++k) b[i + k] = (uint8_t) (r >> (8 * k));
    }
    b[6] = (uint8_t) ((b[6] & 0x0f) | 0x40);   // version 4
    b[8] = (uint8_t) ((b[8] & 0x3f) | 0x80);   // RFC 4122 variant
    static const char* hex = "0123456789ABCDEF";
    std::string s;
    s.reserve (36);
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) s += '-';
        s += hex[b[i] >> 4];
        s += hex[b[i] & 15];
    }
    return s;
}

std::string lower (std::string_view s) { std::string o (s); for (auto& c : o) if (c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a'); return o; }
std::string upper (std::string_view s) { std::string o (s); for (auto& c : o) if (c >= 'a' && c <= 'z') c = (char) (c - 'a' + 'A'); return o; }
std::string trim (std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char) s[a] <= ' ') ++a;
    while (b > a && (unsigned char) s[b - 1] <= ' ') --b;
    return std::string (s.substr (a, b - a));
}
bool equalsIgnoringCase (std::string_view a, std::string_view b) { return lower (a) == lower (b); }
bool startsWith (std::string_view s, std::string_view p) { return s.substr (0, p.size()) == p; }
bool endsWith (std::string_view s, std::string_view x) { return s.size() >= x.size() && s.substr (s.size() - x.size()) == x; }
std::string removeChars (std::string_view s, std::string_view chars) {
    std::string o;
    for (char c : s) if (chars.find (c) == std::string_view::npos) o += c;
    return o;
}
std::vector<std::string> split (std::string_view s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i)
        if (i == s.size() || s[i] == sep) { out.emplace_back (s.substr (start, i - start)); start = i + 1; }
    return out;
}

std::string fmt (const char* format, ...) {
    va_list a;
    va_start (a, format);
    va_list b;
    va_copy (b, a);
    int n = std::vsnprintf (nullptr, 0, format, a);
    va_end (a);
    std::string s (n > 0 ? (size_t) n : 0, '\0');
    if (n > 0) std::vsnprintf (s.data(), (size_t) n + 1, format, b);
    va_end (b);
    return s;
}

Path pathFrom (std::string_view u) { return Path (std::u8string (u.begin(), u.end())); }
std::string utf8 (const Path& p) { auto s = p.u8string(); return std::string (s.begin(), s.end()); }
bool isAbsolute (std::string_view u) { return pathFrom (u).is_absolute() || startsWith (u, "/"); }

std::optional<std::string> readText (const Path& p) {
    std::ifstream f (p, std::ios::binary);
    if (! f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool writeTextAtomic (const Path& p, std::string_view text) {
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories (p.parent_path(), ec);
    auto tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f (tmp, std::ios::binary | std::ios::trunc);
        if (! f) return false;
        f.write (text.data(), (std::streamsize) text.size());
        if (! f) return false;
    }
    std::filesystem::rename (tmp, p, ec);
    if (ec) { std::filesystem::remove (tmp, ec); return false; }
    return true;
}

bool readBytes (const Path& p, std::vector<uint8_t>& out) {
    std::ifstream f (p, std::ios::binary);
    if (! f) return false;
    out.assign (std::istreambuf_iterator<char> (f), {});
    return true;
}

static Path knownFolder ([[maybe_unused]] int which) {
#ifdef _WIN32
    PWSTR w = nullptr;
    const KNOWNFOLDERID& id = which == 0 ? FOLDERID_RoamingAppData : FOLDERID_Documents;
    Path p;
    if (SUCCEEDED (SHGetKnownFolderPath (id, 0, nullptr, &w))) p = Path (w);
    CoTaskMemFree (w);
    return p;
#else
    const char* home = std::getenv ("HOME");
    Path h = home ? Path (home) : Path ("/tmp");
    return which == 0 ? h / "Library" / "Application Support" : h / "Documents";
#endif
}

Path appDataFolder() {
    // MOMOLAY_DATA_DIR moves settings, keys and reports elsewhere (the stress test runs in a folder of its own).
    if (auto d = envVar ("MOMOLAY_DATA_DIR"); ! d.empty()) return pathFrom (d);
    return knownFolder (0) / "momolay";
}

std::string envVar (const char* name) {
#ifdef _WIN32
    std::wstring w (name, name + strlen (name));
    wchar_t* v = nullptr;
    size_t n = 0;
    if (_wdupenv_s (&v, &n, w.c_str()) != 0 || ! v) return {};
    std::string out = utf8 (std::filesystem::path (v));
    free (v);
    return out;
#else
    const char* v = getenv (name);
    return v ? v : "";
#endif
}
Path documentsFolder() { return knownFolder (1); }

static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode (const uint8_t* d, size_t n) {
    std::string o;
    o.reserve ((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t) d[i] << 16 | (i + 1 < n ? (uint32_t) d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
        o += b64[(v >> 18) & 63];
        o += b64[(v >> 12) & 63];
        o += i + 1 < n ? b64[(v >> 6) & 63] : '=';
        o += i + 2 < n ? b64[v & 63] : '=';
    }
    return o;
}

std::optional<std::vector<uint8_t>> base64Decode (std::string_view s) {
    int map[256];
    std::fill (std::begin (map), std::end (map), -1);
    for (int i = 0; i < 64; ++i) map[(unsigned char) b64[i]] = i;
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : s) {
        if (c == '=' || c == '\n' || c == '\r') continue;
        int v = map[(unsigned char) c];
        if (v < 0) return {};
        acc = acc << 6 | (uint32_t) v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back ((uint8_t) (acc >> bits)); }
    }
    return out;
}

double nowSeconds() {
    using namespace std::chrono;
    return duration<double> (steady_clock::now().time_since_epoch()).count();
}

} // namespace mt

namespace mt {
std::string safeFileName (std::string_view raw) {
    std::string s;
    for (unsigned char c : raw) {
        if (c < 32 || c == 127) s += ' ';
        else if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') s += '-';
        else s += (char) c;
    }
    s = trim (s);
    // At most 80 characters, cut on a character boundary, so the session's files stay well inside Windows' path limit.
    size_t chars = 0, cut = s.size();
    for (size_t i = 0; i < s.size(); ++i)
        if (((unsigned char) s[i] & 0xc0) != 0x80 && ++chars > 80) { cut = i; break; }
    s.resize (cut);
    while (! s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
    const std::string upper = [&] { std::string u; for (char c : s.substr (0, s.find ('.'))) u += (char) std::toupper ((unsigned char) c); return trim (u); }();
    static const char* reserved[] = { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                                      "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
    for (auto* r : reserved) if (upper == r) { s = "_" + s; break; }
    return s.empty() ? "Untitled" : s;
}
} // namespace mt
