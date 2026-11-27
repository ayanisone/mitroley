#include "Keys.h"
#include <mutex>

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

const char* entropy = "momolay keys";

std::optional<std::string> seal (const std::string& plain) {
#ifdef _WIN32
    DATA_BLOB in { (DWORD) plain.size(), (BYTE*) plain.data() }, extra { (DWORD) strlen (entropy), (BYTE*) entropy }, out {};
    if (! CryptProtectData (&in, L"momolay", &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    auto s = base64Encode (out.pbData, out.cbData);
    SecureZeroMemory (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return s;
#else
    return {};
#endif
}

std::optional<std::string> open (const std::string& sealed) {
#ifdef _WIN32
    auto bytes = base64Decode (sealed);
    if (! bytes || bytes->empty()) return {};
    DATA_BLOB in { (DWORD) bytes->size(), bytes->data() }, extra { (DWORD) strlen (entropy), (BYTE*) entropy }, out {};
    if (! CryptUnprotectData (&in, nullptr, &extra, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::string s ((const char*) out.pbData, out.cbData);
    SecureZeroMemory (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return s;
#else
    return {};
#endif
}

/// Only this account (and the system) may open the file: inheritance from %APPDATA% is cut off.
void restrict (const Path& p) {
#ifdef _WIN32
    HANDLE token = nullptr;
    if (! OpenProcessToken (GetCurrentProcess(), TOKEN_QUERY, &token)) return;
    DWORD size = 0;
    GetTokenInformation (token, TokenUser, nullptr, 0, &size);
    std::vector<uint8_t> buf (size);
    if (GetTokenInformation (token, TokenUser, buf.data(), size, &size)) {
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
#endif
}

std::map<std::string, std::string>& load() {
    if (cache) return *cache;
    cache.emplace();
    if (auto text = readText (file())) {
        try {
            auto j = Json::parse (*text);
            for (auto& [k, v] : j.items())
                if (v.is_string()) if (auto plain = open (v.get<std::string>())) (*cache)[k] = *plain;
        } catch (...) {}
    }
    return *cache;
}

const char* envName (Key k) { return k == Key::elevenLabs ? "ELEVENLABS_API_KEY" : "ANTHROPIC_API_KEY"; }
}

Path file() { return appDataFolder() / "keys.json"; }
std::string name (Key k) { return k == Key::elevenLabs ? "elevenlabs" : "anthropic"; }

std::optional<std::string> get (Key k) {
    std::lock_guard<std::mutex> g (lock);
    auto& m = load();
    if (auto i = m.find (name (k)); i != m.end() && ! i->second.empty()) return i->second;
    if (const char* e = getenv (envName (k)); e && *e) return std::string (e);
    return {};
}

bool has (Key k) { return get (k).has_value(); }

bool set (Key k, const std::string& value) {
    std::lock_guard<std::mutex> g (lock);
    auto& m = load();
    auto t = trim (value);
    if (t.empty()) m.erase (name (k)); else m[name (k)] = t;
    Json j = Json::object();
    for (auto& [key, v] : m) {
        auto s = seal (v);
        if (! s) return false;
        j[key] = *s;
    }
    std::error_code ec;
    std::filesystem::create_directories (file().parent_path(), ec);
    const bool existed = std::filesystem::exists (file());
    if (! existed) { writeTextAtomic (file(), "{}"); restrict (file()); }
    if (! writeTextAtomic (file(), j.dump())) return false;
    restrict (file());
    return true;
}

std::optional<std::string> problem (const std::string& value) {
    if (value.empty()) return "The key is empty.";
    int bad = 0, count = 0;
    for (unsigned char c : value) { if ((c & 0xC0) != 0x80) ++count; if (c <= 32 || c >= 127) ++bad; }
    if (bad >= (int) value.size()) return "That is not a key: it has no usable characters. It may have been copied from a hidden field showing dots. Copy the key itself and paste it again.";
    if (bad > 0) return "The key contains characters that cannot be part of an API key (spaces, line breaks or symbols). Paste it again.";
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
