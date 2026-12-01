#include "Services/Update.h"
#include "Services/Http.h"
#include <ctime>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

#ifndef MOMOLAY_VERSION
#define MOMOLAY_VERSION "0.1.0-dev"
#endif
#ifndef MOMOLAY_REPO
#define MOMOLAY_REPO "hadesfromhell/mitroley"
#endif

namespace mt::Update {

namespace {
constexpr const char* kZip = "momolay-win64.zip";
constexpr const char* kTag = "momolay-v";

std::vector<long> parts (const std::string& v) {
    std::vector<long> out;
    const std::string core = v.substr (0, v.find ('-'));
    size_t i = 0;
    while (i < core.size()) {
        size_t j = core.find ('.', i);
        if (j == std::string::npos) j = core.size();
        try { out.push_back (std::stol (core.substr (i, j - i))); } catch (...) { out.push_back (0); }
        i = j + 1;
    }
    return out;
}

#ifdef _WIN32
bool runHidden (std::wstring cmd, DWORD waitMs, DWORD* exitCode = nullptr) {
    STARTUPINFOW si { sizeof (si) };
    PROCESS_INFORMATION pi {};
    if (! CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    if (waitMs) WaitForSingleObject (pi.hProcess, waitMs);
    if (exitCode) { *exitCode = 1; GetExitCodeProcess (pi.hProcess, exitCode); }
    CloseHandle (pi.hThread);
    CloseHandle (pi.hProcess);
    return true;
}
#endif

net::Request get (const std::string& url, double timeout) {
    net::Request r;
    r.url = url;
    r.timeout = timeout;
    r.headers = { { "User-Agent", "momolay-updater" }, { "Accept", "application/vnd.github+json" } };
    return r;
}
} // namespace

std::string version() { return MOMOLAY_VERSION; }
std::string repository() { return MOMOLAY_REPO; }

bool newer (const std::string& a, const std::string& b) {
    auto x = parts (a), y = parts (b);
    const size_t n = std::max (x.size(), y.size());
    x.resize (n, 0);
    y.resize (n, 0);
    return x > y;
}

std::optional<Release> pick (const Json& releases) {
    if (! releases.is_array()) return std::nullopt;
    std::optional<Release> best;
    for (const auto& r : releases) {
        if (! r.is_object() || r.value ("draft", false) || r.value ("prerelease", false)) continue;
        const std::string tag = r.value ("tag_name", "");
        if (tag.rfind (kTag, 0) != 0) continue;
        Release rel;
        rel.version = tag.substr (std::string (kTag).size());
        rel.page = r.value ("html_url", "");
        if (r.contains ("assets") && r["assets"].is_array())
            for (const auto& a : r["assets"]) {
                const std::string name = a.value ("name", ""), url = a.value ("browser_download_url", "");
                if (name == kZip) rel.zipUrl = url;
                else if (name == std::string (kZip) + ".sha256") rel.shaUrl = url;
            }
        if (rel.version.empty() || rel.zipUrl.empty() || rel.shaUrl.empty()) continue;
        if (! best || newer (rel.version, best->version)) best = rel;
    }
    return best;
}

void note (const std::string& line) {
    // %APPDATA%\momolay\update.log: the last few checks, so a missing offer can be explained. Never holds anything private.
    if (net::intercept) return;
    const Path file = appDataFolder() / "update.log";
    std::error_code ec;
    if (std::filesystem::file_size (file, ec) > 64 * 1024) std::filesystem::remove (file, ec);
    std::ofstream f (file, std::ios::app);
    const std::time_t t = std::time (nullptr);
    char when[32] {};
    std::strftime (when, sizeof (when), "%Y-%m-%d %H:%M:%S", std::localtime (&t));
    f << when << "  " << line << "\n";
}

std::optional<Release> check() {
    if (version().find ("-dev") != std::string::npos) return std::nullopt;
    auto res = net::send (get ("https://api.github.com/repos/" + repository() + "/releases?per_page=30", 20));
    if (res.status != 200) {
        note ("check failed: " + (res.error.empty() ? "HTTP " + std::to_string (res.status) : res.error) + " (this is " + version() + ")");
        return std::nullopt;
    }
    auto rel = pick (res.json());
    note ("this is " + version() + ", newest on GitHub " + (rel ? rel->version : std::string ("none")) + " (" + std::to_string (res.body.size()) + " bytes)");
    if (rel && newer (rel->version, version())) return rel;
    return std::nullopt;
}

std::string sha256 (std::string_view bytes) {
    std::string out;
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider (&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return out;
    unsigned char digest[32] {};
    if (BCryptHash (alg, nullptr, 0, (PUCHAR) bytes.data(), (ULONG) bytes.size(), digest, sizeof (digest)) == 0) {
        static const char* hex = "0123456789abcdef";
        for (unsigned char b : digest) { out += hex[b >> 4]; out += hex[b & 15]; }
    }
    BCryptCloseAlgorithmProvider (alg, 0);
#endif
    return out;
}

Staged download (const Release& rel) {
    Staged s;
    auto sum = net::send (get (rel.shaUrl, 60));
    if (sum.status != 200) { s.error = "Could not fetch the checksum (" + (sum.error.empty() ? "HTTP " + std::to_string (sum.status) : sum.error) + ")."; return s; }
    std::string want = sum.body.substr (0, sum.body.find_first_of (" \t\r\n"));
    for (auto& c : want) c = (char) std::tolower ((unsigned char) c);
    if (want.size() != 64) { s.error = "The checksum file is not a SHA-256."; return s; }

    auto zip = net::send (get (rel.zipUrl, 900));
    if (zip.status != 200 || zip.body.empty()) { s.error = "Could not download the update (" + (zip.error.empty() ? "HTTP " + std::to_string (zip.status) : zip.error) + ")."; return s; }
    if (sha256 (zip.body) != want) { s.error = "The download does not match its checksum, so it was not used."; return s; }

    std::error_code ec;
    const Path folder = std::filesystem::temp_directory_path (ec) / pathFrom ("momolay-update-" + rel.version + "-" + newId().substr (0, 8));
    std::filesystem::create_directories (folder, ec);
    const Path archive = folder / kZip;
    { std::ofstream f (archive, std::ios::binary); f.write (zip.body.data(), (std::streamsize) zip.body.size()); if (! f) { s.error = "Could not write the download to disk."; std::filesystem::remove_all (folder, ec); return s; } }
    const Path unpacked = folder / "app";
    std::filesystem::create_directories (unpacked, ec);
#ifdef _WIN32
    DWORD code = 1;
    if (! runHidden (L"tar.exe -xf \"" + archive.wstring() + L"\" -C \"" + unpacked.wstring() + L"\"", 300000, &code) || code != 0) {
        s.error = "Could not unpack the update.";
        std::filesystem::remove_all (folder, ec);
        return s;
    }
#endif
    std::filesystem::remove (archive, ec);
    if (! std::filesystem::exists (unpacked / "momolay.exe")) { s.error = "The update has no momolay.exe in it."; std::filesystem::remove_all (folder, ec); return s; }
    s.folder = unpacked;
    return s;
}

std::string swapScript (unsigned long pid, const Path& from, const Path& to) {
    const std::string f = utf8 (from), t = utf8 (to), p = std::to_string (pid);
    return "@echo off\r\n"
           "chcp 65001 >nul\r\n"
           ":wait\r\n"
           "tasklist /FI \"PID eq " + p + "\" /NH | find \" " + p + " \" >nul && (timeout /t 1 /nobreak >nul & goto wait)\r\n"
           "robocopy \"" + f + "\" \"" + t + "\" /E /R:5 /W:1 /NFL /NDL /NJH /NJS /NP >nul\r\n"
           "start \"\" \"" + t + "\\momolay.exe\"\r\n"
           "rmdir /s /q \"" + utf8 (from.parent_path()) + "\"\r\n"
           "del \"%~f0\"\r\n";
}

Path appFolder() {
#ifdef _WIN32
    std::wstring buf (MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW (nullptr, buf.data(), (DWORD) buf.size());
        if (n < buf.size()) { buf.resize (n); break; }
        buf.resize (buf.size() * 2);
    }
    return Path (buf).parent_path();
#else
    return std::filesystem::current_path();
#endif
}

bool startSwap (const Path& staged, std::string& error) {
#ifdef _WIN32
    const Path app = appFolder();
    // The app's own folder must take new files (it can't under Program Files without asking for rights).
    std::error_code ec;
    const Path probe = app / pathFrom (".momolay-write-" + newId().substr (0, 8));
    { std::ofstream f (probe); if (! f) { error = "momolay's folder (" + utf8 (app) + ") can't be written to. Reinstall with the install script, which puts it in your user folder."; return false; } }
    std::filesystem::remove (probe, ec);
    const Path script = std::filesystem::temp_directory_path (ec) / pathFrom ("momolay-swap-" + newId().substr (0, 8) + ".cmd");
    { std::ofstream f (script, std::ios::binary); f << swapScript (GetCurrentProcessId(), staged, app); if (! f) { error = "Could not write the update script."; return false; } }
    if (! runHidden (L"cmd.exe /d /c \"\"" + script.wstring() + L"\"\"", 0)) { error = "Could not start the update."; return false; }
    return true;
#else
    error = "Updates are for Windows.";
    return false;
#endif
}

} // namespace mt::Update
