#include "Http.h"
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#endif

namespace mt::net {

std::string Request::header (std::string_view name) const {
    for (auto& [k, v] : headers) if (equalsIgnoringCase (k, name)) return v;
    return {};
}

Json Response::json() const {
    try { return Json::parse (body); } catch (...) { return nullptr; }
}

std::string encode (std::string_view s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum (c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char) c;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}

std::string query (const std::vector<std::pair<std::string, std::optional<std::string>>>& items) {
    std::string out;
    for (auto& [k, v] : items) {
        if (! v || v->empty()) continue;
        if (! out.empty()) out += '&';
        out += encode (k) + "=" + encode (*v);
    }
    return out;
}

void Multipart::field (const std::string& name, const std::string& value) {
    body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value + "\r\n";
}

void Multipart::file (const std::string& name, const std::string& filename, const std::string& type, const std::string& bytes) {
    body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + "\"; filename=\"" + filename + "\"\r\nContent-Type: " + type + "\r\n\r\n";
    body += bytes;
    body += "\r\n";
}

std::string Multipart::finish() {
    body += "--" + boundary + "--\r\n";
    return body;
}

std::optional<std::string> fileBytes (const Path& p) {
    std::ifstream f (p, std::ios::binary);
    if (! f) return {};
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

#ifdef _WIN32
namespace {
std::wstring wide (const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar (CP_UTF8, 0, s.data(), (int) s.size(), nullptr, 0);
    std::wstring w ((size_t) n, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, s.data(), (int) s.size(), w.data(), n);
    return w;
}
struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle (h); }
};
}
#endif

void Cancel::cancel() {
    std::lock_guard g (lock);
    done = true;
#ifdef _WIN32
    if (handle) WinHttpCloseHandle ((HINTERNET) handle);
#endif
    handle = nullptr;
}

Response send (const Request& r) {
    if (r.cancel && r.cancel->cancelled()) return { 0, {}, "Stopped." };
    if (intercept) return intercept (r);
    Response out;
#ifdef _WIN32
    auto url = wide (r.url);
    URL_COMPONENTS parts {};
    parts.dwStructSize = sizeof (parts);
    wchar_t host[256] {}, path[4096] {};
    parts.lpszHostName = host; parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path; parts.dwUrlPathLength = 4096;
    wchar_t extra[4096] {};
    parts.lpszExtraInfo = extra; parts.dwExtraInfoLength = 4096;
    if (! WinHttpCrackUrl (url.c_str(), 0, 0, &parts)) { out.error = "Bad request address."; return out; }
    Handle session { WinHttpOpen (L"momolay/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0) };
    if (! session.h) { out.error = "Could not start a connection."; return out; }
    const int ms = (int) std::max (1000.0, r.timeout * 1000);
    WinHttpSetTimeouts (session.h, ms, ms, ms, ms);
    Handle connect { WinHttpConnect (session.h, host, parts.nPort, 0) };
    if (! connect.h) { out.error = "Could not reach " + utf8 (Path (host)) + "."; return out; }
    std::wstring target = std::wstring (path) + extra;
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    Handle req { WinHttpOpenRequest (connect.h, wide (r.method).c_str(), target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0) };
    if (! req.h) { out.error = "Could not make the request."; return out; }
    // From here a Stop on another thread closes the request handle; the handle is then the canceller's to close.
    struct Registered {
        Cancel* c; Handle& h;
        ~Registered() { if (! c) return; std::lock_guard g (c->lock); if (c->done) h.h = nullptr; else c->handle = nullptr; }
    } registered { r.cancel.get(), req };
    if (r.cancel) {
        std::lock_guard g (r.cancel->lock);
        if (r.cancel->done) { out.error = "Stopped."; return out; }
        r.cancel->handle = req.h;
    }
    auto stopped = [&] { return r.cancel && r.cancel->cancelled(); };
    std::wstring headers;
    for (auto& [k, v] : r.headers) headers += wide (k) + L": " + wide (v) + L"\r\n";
    BOOL ok = WinHttpSendRequest (req.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), (DWORD) -1,
                                  r.body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID) r.body.data(), (DWORD) r.body.size(), (DWORD) r.body.size(), 0);
    if (! ok || ! WinHttpReceiveResponse (req.h, nullptr)) {
        if (stopped()) { out.error = "Stopped."; return out; }
        out.error = GetLastError() == ERROR_WINHTTP_TIMEOUT ? "The request timed out." : "Could not connect. Check the connection.";
        return out;
    }
    DWORD status = 0, size = sizeof (status);
    WinHttpQueryHeaders (req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    out.status = (int) status;
    for (;;) {
        DWORD avail = 0;
        if (! WinHttpQueryDataAvailable (req.h, &avail) || avail == 0) break;
        std::string chunk (avail, '\0');
        DWORD got = 0;
        if (! WinHttpReadData (req.h, chunk.data(), avail, &got) || got == 0) break;
        out.body.append (chunk.data(), got);
    }
    if (stopped()) return { 0, {}, "Stopped." };
#else
    out.error = "No HTTP on this system yet.";
#endif
    return out;
}

} // namespace mt::net
