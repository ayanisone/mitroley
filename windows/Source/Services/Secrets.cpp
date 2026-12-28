#include "Secrets.h"
#include <mutex>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#include <dpapi.h>
#include <aclapi.h>
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "advapi32.lib")
#endif

namespace mt::Secrets {

namespace {
std::mutex lock;
std::optional<std::map<std::string, std::string>> cache;

std::optional<std::string> unprotect (const std::string& blob, const char* entropy = nullptr) {
#ifdef _WIN32
    DATA_BLOB in { (DWORD) blob.size(), (BYTE*) blob.data() }, out {};
    DATA_BLOB extra { entropy ? (DWORD) strlen (entropy) : 0, (BYTE*) entropy };
    if (! CryptUnprotectData (&in, nullptr, entropy ? &extra : nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::string s ((const char*) out.pbData, out.cbData);
    SecureZeroMemory (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return s;
#else
    (void) entropy;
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

/// Only this account may open the file: what it would inherit from %APPDATA% is cut off.
void restrict (const Path& p) {
#ifdef _WIN32
    HANDLE token = nullptr;
    if (! OpenProcessToken (GetCurrentProcess(), TOKEN_QUERY, &token)) return;
    DWORD size = 0;
    GetTokenInformation (token, TokenUser, nullptr, 0, &size);
    std::vector<uint8_t> buf (size);
    if (size && GetTokenInformation (token, TokenUser, buf.data(), size, &size)) {
        auto* user = (TOKEN_USER*) buf.data();
        EXPLICIT_ACCESSW ea {};
        ea.grfAccessPermissions = GENERIC_READ | GENERIC_WRITE | DELETE;
        ea.grfAccessMode = SET_ACCESS;
        ea.grfInheritance = NO_INHERITANCE;
        ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea.Trustee.TrusteeType = TRUSTEE_IS_USER;
        ea.Trustee.ptstrName = (LPWSTR) user->User.Sid;
        PACL acl = nullptr;
        if (SetEntriesInAclW (1, &ea, nullptr, &acl) == ERROR_SUCCESS) {
            SetNamedSecurityInfoW ((LPWSTR) p.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                   nullptr, nullptr, acl, nullptr);
            LocalFree (acl);
        }
    }
    CloseHandle (token);
#else
    (void) p;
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
        return *cache;
    }
    // An older file: plain JSON with each value sealed on its own (base64, entropy "momolay keys"). The next set()
    // writes it again in the whole-file form.
    try {
        auto j = Json::parse (blob);
        if (j.is_object())
            for (auto& [k, v] : j.items())
                if (v.is_string())
                    if (auto bytes = base64Decode (v.get<std::string>()); bytes && ! bytes->empty())
                        if (auto plain = unprotect (std::string (bytes->begin(), bytes->end()), "momolay keys")) (*cache)[k] = *plain;
    } catch (...) {}
    return *cache;
}
}

std::string name (Key k) { return k == Key::elevenLabs ? "elevenlabs" : k == Key::anthropic ? "anthropic" : k == Key::deepseek ? "deepseek" : "sarvam"; }
std::string env (Key k) { return k == Key::elevenLabs ? "ELEVENLABS_API_KEY" : k == Key::anthropic ? "ANTHROPIC_API_KEY" : k == Key::deepseek ? "DEEPSEEK_API_KEY" : "SARVAM_API_KEY"; }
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
    // The file is made and locked down before the keys go in, then written in place (keeping its ACL).
    if (! std::filesystem::exists (file())) { std::ofstream (file(), std::ios::binary); }
    restrict (file());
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
