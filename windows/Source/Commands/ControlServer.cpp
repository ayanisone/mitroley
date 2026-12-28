#include "ControlServer.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")
#endif

namespace mt {

Path ControlServer::infoFile() {
    // MOMOLAY_CONTROL_FILE puts it elsewhere: the offline checks use a temporary one, so they never touch the app's.
    if (auto e = envVar ("MOMOLAY_CONTROL_FILE"); ! e.empty()) return pathFrom (e);
    return appDataFolder() / "control.json";
}

ControlServer::ControlServer (Commands& c) : commands (c) {
    uint8_t bytes[24] {};
#ifdef _WIN32
    BCryptGenRandom (nullptr, bytes, sizeof (bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
#endif
    for (auto b : bytes) token += fmt ("%02x", b);
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup (MAKEWORD (2, 2), &wsa) != 0) return;
    // Tries a port; if it is taken (another copy of the app), moves to the next one.
    for (int candidate = 47810; candidate <= 47815; ++candidate) {
        SOCKET s = socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) break;
        BOOL exclusive = TRUE;
        setsockopt (s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*) &exclusive, sizeof (exclusive));
        sockaddr_in addr {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons ((u_short) candidate);
        inet_pton (AF_INET, "127.0.0.1", &addr.sin_addr);
        if (bind (s, (sockaddr*) &addr, sizeof (addr)) == 0 && listen (s, 8) == 0) {
            listener = (uintptr_t) s;
            listening = candidate;
            break;
        }
        closesocket (s);
    }
    if (! listening) return;
    publish();
    thread = std::thread ([this] {
        while (! stopping) {
            SOCKET client = accept ((SOCKET) listener, nullptr, nullptr);
            if (client == INVALID_SOCKET) { if (stopping) break; continue; }
            std::thread ([this, client] { serve ((uintptr_t) client); }).detach();
        }
    });
#endif
}

ControlServer::~ControlServer() {
    stopping = true;
#ifdef _WIN32
    if (listener != ~(uintptr_t) 0) closesocket ((SOCKET) listener);
    if (thread.joinable()) thread.join();
    // Only our own file: another copy may have written its own since.
    if (auto text = readText (infoFile())) {
        try { if (Json::parse (*text).value ("token", "") == token) { std::error_code ec; std::filesystem::remove (infoFile(), ec); } } catch (...) {}
    }
    WSACleanup();
#endif
}

void ControlServer::publish() {
    Json info = { { "port", (int) listening }, { "token", token },
#ifdef _WIN32
                  { "pid", (int) GetCurrentProcessId() }
#else
                  { "pid", 0 }
#endif
    };
    writeTextAtomic (infoFile(), info.dump());
}

void ControlServer::serve (uintptr_t socketHandle) {
#ifdef _WIN32
    SOCKET c = (SOCKET) socketHandle;
    std::string buf;
    char chunk[65536];
    for (;;) {
        auto end = buf.find ("\r\n\r\n");
        if (end != std::string::npos) {
            auto head = buf.substr (0, end);
            auto lines = split (head, '\n');
            std::map<std::string, std::string> headers;
            for (size_t i = 1; i < lines.size(); ++i) {
                auto l = trim (lines[i]);
                auto colon = l.find (':');
                if (colon != std::string::npos) headers[lower (l.substr (0, colon))] = trim (l.substr (colon + 1));
            }
            size_t length = 0;
            try { length = (size_t) std::stoul (headers.count ("content-length") ? headers["content-length"] : "0"); } catch (...) {}
            if (buf.size() - end - 4 >= length) {
                auto parts = split (trim (lines.empty() ? "" : lines[0]), ' ');
                auto method = parts.size() > 0 ? parts[0] : "", path = parts.size() > 1 ? parts[1] : "";
                auto [status, payload] = handle (method, path, headers, buf.substr (end + 4, length));
                respond (socketHandle, status, payload);
                return;
            }
        }
        int got = recv (c, chunk, sizeof (chunk), 0);
        if (got <= 0 || buf.size() > (8u << 20)) { closesocket (c); return; }
        buf.append (chunk, (size_t) got);
    }
#endif
}

void ControlServer::respond (uintptr_t socketHandle, int status, const Json& json) {
#ifdef _WIN32
    SOCKET c = (SOCKET) socketHandle;
    auto body = json.dump (-1, ' ', false, Json::error_handler_t::replace);
    std::string reason = status == 200 ? "OK" : status == 401 ? "Unauthorized" : status == 404 ? "Not Found" : "Error";
    auto out = "HTTP/1.1 " + std::to_string (status) + " " + reason + "\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string (body.size())
             + "\r\nConnection: close\r\n\r\n" + body;
    size_t sent = 0;
    while (sent < out.size()) {
        int n = send (c, out.data() + sent, (int) (out.size() - sent), 0);
        if (n <= 0) break;
        sent += (size_t) n;
    }
    shutdown (c, SD_SEND);
    closesocket (c);
#endif
}

std::pair<int, Json> ControlServer::handle (const std::string& method, const std::string& path, const std::map<std::string, std::string>& headers, const std::string& body) {
    if (method == "GET" && path == "/health") return { 200, { { "app", "momolay" } } };
    auto it = headers.find ("x-foley-token");
    if (it == headers.end() || it->second != token) return { 401, { { "ok", false }, { "error", "Missing or wrong token." } } };
    if (method == "GET" && path == "/tools") return { 200, { { "tools", Commands::tools() } } };
    if (method == "POST" && path == "/call") {
        Json obj;
        try { obj = Json::parse (body); } catch (...) {}
        if (! obj.is_object() || ! obj.contains ("name") || ! obj["name"].is_string()) return { 400, { { "ok", false }, { "error", "Expected {name, arguments}." } } };
        try {
            auto args = obj.contains ("arguments") && obj["arguments"].is_object() ? obj["arguments"] : Json::object();
            auto result = commands.call (obj["name"].get<std::string>(), args);
            Json images = Json::array();
            for (auto& [label, p] : result.images) images.push_back ({ { "label", label }, { "path", p } });
            return { 200, { { "ok", true }, { "result", result.json }, { "images", images } } };
        } catch (const std::exception& e) {
            return { 200, { { "ok", false }, { "error", e.what() } } };
        }
    }
    return { 404, { { "ok", false }, { "error", "Unknown route." } } };
}

} // namespace mt
