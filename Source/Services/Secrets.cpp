#include "Secrets.h"
#include <mutex>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#include <dpapi.h>
#pragma comment(lib, "crypt32.lib")
#endif

namespace mt::Secrets {

namespace {
std::mutex lock;
std::optional<std::map<std::string, std::string>> cache;

std::optional<std::string> unprotect (const std::string& blob) {
#ifdef _WIN32
    DATA_BLOB in { (DWORD) blob.size(), (BYTE*) blob.data() }, out {};
    if (! CryptUnprotectData (&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::string s ((const char*) out.pbData, out.cbData);
    SecureZeroMemory (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return s;
#else
    return blob;
#endif
}

std::optional<std::string> protect (const std::string& text) {
#ifdef _WIN32
    DATA_BLOB in { (DWORD) text.size(), (BYTE*) text.data() }, out {};
    if (! CryptProtectData (&in, L"momolay keys", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::string s ((const char*) out.pbData, out.cbData);
    LocalFree (out.pbData);
    return s;
#else
    return text;
#endif
}

std::map<std::string, std::string>& load() {
    if (cache) return *cache;
    cache.emplace();
    std::ifstream f (file(), std::ios::binary);
    if (! f) return *cache;
    std::string blob ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    if (auto text = unprotect (blob)) {
        try {
            auto j = Json::parse (*text);
            if (j.is_object()) for (auto& [k, v] : j.items()) if (v.is_string()) (*cache)[k] = v.get<std::string>();
        } catch (...) {}
    }
    return *cache;
}
}

std::string name (Key k) { return k == Key::elevenLabs ? "elevenlabs" : "anthropic"; }
std::string env (Key k) { return k == Key::elevenLabs ? "ELEVENLABS_API_KEY" : "ANTHROPIC_API_KEY"; }
Path file() { return fileOverride.empty() ? appDataFolder() / "keys.json" : fileOverride; }
void reload() { std::lock_guard g (lock); cache.reset(); }

std::optional<std::string> get (Key k) {
    std::lock_guard g (lock);
    if (useOverride) {
        auto it = overrideKeys.find (name (k));
        if (it != overrideKeys.end() && ! it->second.empty()) return it->second;
        return {};
    }
    auto& m = load();
    if (auto it = m.find (name (k)); it != m.end() && ! it->second.empty()) return it->second;
#ifdef _WIN32
    char* v = nullptr;
    size_t n = 0;
    if (_dupenv_s (&v, &n, env (k).c_str()) == 0 && v) {
        std::string s (v);
        free (v);
        if (! s.empty()) return s;
    }
#endif
    return {};
}

bool has (Key k) { return get (k).has_value(); }

bool set (Key k, const std::string& value) {
    std::lock_guard g (lock);
    auto& m = load();
    auto t = trim (value);
    if (t.empty()) m.erase (name (k)); else m[name (k)] = t;
    Json j = Json::object();
    for (auto& [a, b] : m) j[a] = b;
    auto blob = protect (j.dump());
    if (! blob) return false;
    std::error_code ec;
    std::filesystem::create_directories (file().parent_path(), ec);
    std::ofstream f (file(), std::ios::binary | std::ios::trunc);
    if (! f) return false;
    f.write (blob->data(), (std::streamsize) blob->size());
    return (bool) f;
}

std::optional<std::string> problem (const std::string& value) {
    if (value.empty()) return "The key is empty.";
    // Count characters (UTF-8 lead bytes), and those that cannot be in a header.
    int count = 0, bad = 0;
    for (size_t i = 0; i < value.size(); ++i) {
        unsigned char c = (unsigned char) value[i];
        if ((c & 0xC0) == 0x80) continue;
        ++count;
        if (c >= 0x80 || c <= 32 || c >= 127) ++bad;
    }
    if (bad == count) return "That is not a key: it has no usable characters. It may have been copied from a hidden field showing dots. Copy the key itself and paste it again.";
    if (bad > 0) return "The key contains " + std::to_string (bad) + (bad == 1 ? " character" : " characters") + " that cannot be part of an API key (spaces, line breaks or symbols). Paste it again.";
    if (count < 20) return "That looks too short to be an API key (" + std::to_string (count) + " characters).";
    return {};
}

std::optional<std::string> hint (Key k) {
    auto v = get (k);
    if (! v) return {};
    if (auto p = problem (*v)) return p;
    return "Saved key ends in " + v->substr (v->size() - 4) + " (" + std::to_string (v->size()) + " characters).";
}

} // namespace mt::Secrets
