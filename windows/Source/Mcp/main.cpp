// momolay-mcp: a Model Context Protocol server (stdio, JSON-RPC 2.0) that forwards tool calls to the running momolay
// app (foley-mcp/main.swift). It holds no logic of its own; the app defines the tools. Register it with a client:
//   claude mcp add momolay -- "C:\Program Files\momolay\momolay-mcp.exe"
#include "Base/Base.h"
#include "Services/Http.h"
#include <cstdio>
#include <iostream>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#endif

using namespace mt;

namespace {

struct BridgeError { std::string message; };

std::optional<std::pair<int, std::string>> control() {
    auto e = envVar ("MOMOLAY_CONTROL_FILE");   // set by the offline checks
    auto text = readText (e.empty() ? appDataFolder() / "control.json" : pathFrom (e));
    if (! text) return {};
    try {
        auto j = Json::parse (*text);
        if (j.contains ("port") && j["port"].is_number_integer() && j.contains ("token") && j["token"].is_string())
            return std::make_pair (j["port"].get<int>(), j["token"].get<std::string>());
    } catch (...) {}
    return {};
}

Json http (const std::string& method, const std::string& path, const Json* body = nullptr, double timeout = 900) {
    auto c = control();
    if (! c) throw BridgeError { "momolay has not been opened on this computer yet." };
    net::Request r;
    r.method = method;
    r.url = "http://127.0.0.1:" + std::to_string (c->first) + path;
    r.timeout = timeout;
    r.headers.push_back ({ "X-Foley-Token", c->second });
    if (body) {
        r.body = body->dump();
        r.headers.push_back ({ "Content-Type", "application/json" });
    }
    auto res = net::send (r);
    auto j = res.json();
    if (! j.is_object()) throw BridgeError { res.error.empty() ? "momolay returned something unreadable." : res.error };
    return j;
}

bool healthy() {
    try { http ("GET", "/health", nullptr, 2); return true; } catch (...) { return false; }
}

/// Makes sure the app is up, starting the momolay.exe beside this program if needed.
void ensureApp() {
    if (healthy()) return;
#ifdef _WIN32
    wchar_t self[MAX_PATH] {};
    GetModuleFileNameW (nullptr, self, MAX_PATH);
    auto exe = std::filesystem::path (self).parent_path() / L"momolay.exe";
    if (std::filesystem::exists (exe)) {
        std::wstring cmd = L"\"" + exe.wstring() + L"\"";
        STARTUPINFOW si { sizeof (si) };
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_SHOWNOACTIVATE;
        PROCESS_INFORMATION pi {};
        if (CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, exe.parent_path().c_str(), &si, &pi)) {
            CloseHandle (pi.hThread);
            CloseHandle (pi.hProcess);
        }
    }
#endif
    for (int i = 0; i < 40; ++i) {
        std::this_thread::sleep_for (std::chrono::milliseconds (500));
        if (healthy()) return;
    }
    throw BridgeError { "momolay is not running and could not be started. Open the momolay app, then try again." };
}

void send (const Json& obj) {
    auto s = obj.dump (-1, ' ', false, Json::error_handler_t::replace);
    std::fwrite (s.data(), 1, s.size(), stdout);
    std::fputc ('\n', stdout);
    std::fflush (stdout);
}
void reply (const Json& id, const Json& result) { send ({ { "jsonrpc", "2.0" }, { "id", id }, { "result", result } }); }
void fail (const Json& id, int code, const std::string& message) { send ({ { "jsonrpc", "2.0" }, { "id", id }, { "error", { { "code", code }, { "message", message } } } }); }
void toolError (const Json& id, const std::string& message) {
    reply (id, { { "content", Json::array ({ { { "type", "text" }, { "text", message } } }) }, { "isError", true } });
}

} // namespace

/// One message in, at most one message out. Split out so the offline checks can drive it.
void handleLine (const std::string& line) {
    Json msg;
    try { msg = Json::parse (line); } catch (...) { return; }
    if (! msg.is_object() || ! msg.contains ("method") || ! msg["method"].is_string()) return;
    if (! msg.contains ("id")) return;   // notifications need no reply
    const Json id = msg["id"];
    const auto method = msg["method"].get<std::string>();
    const Json params = msg.contains ("params") && msg["params"].is_object() ? msg["params"] : Json::object();
    if (method == "initialize") {
        reply (id, { { "protocolVersion", params.contains ("protocolVersion") && params["protocolVersion"].is_string() ? params["protocolVersion"].get<std::string>() : "2025-06-18" },
                     { "capabilities", { { "tools", Json::object() } } },
                     { "serverInfo", { { "name", "momolay" }, { "version", "0.1.0" } } },
                     { "instructions", "momolay is a Windows app for fitting sound effects and ambience to a video. These tools edit the session that is open in the app. Start with get_project, then analyze_video to see the picture. Scenes map time ranges to acoustic spaces; tracks that follow the scene take on that space automatically." } });
    } else if (method == "ping") {
        reply (id, Json::object());
    } else if (method == "tools/list") {
        try {
            ensureApp();
            auto got = http ("GET", "/tools");
            Json tools = Json::array();
            if (got.contains ("tools") && got["tools"].is_array())
                for (auto& t : got["tools"])
                    tools.push_back ({ { "name", t.value ("name", "") }, { "description", t.value ("description", "") },
                                       { "inputSchema", t.contains ("input_schema") ? t["input_schema"] : Json::object() } });
            reply (id, { { "tools", tools } });
        } catch (const BridgeError& e) { fail (id, -32000, e.message); }
        catch (const std::exception& e) { fail (id, -32000, e.what()); }
    } else if (method == "tools/call") {
        try {
            ensureApp();
            Json body = { { "name", params.contains ("name") ? params["name"] : Json ("") },
                          { "arguments", params.contains ("arguments") ? params["arguments"] : Json::object() } };
            auto out = http ("POST", "/call", &body);
            if (! (out.contains ("ok") && out["ok"].is_boolean() && out["ok"].get<bool>())) {
                toolError (id, out.contains ("error") && out["error"].is_string() ? out["error"].get<std::string>() : "momolay could not do that.");
                return;
            }
            std::string text = "{}";
            if (out.contains ("result")) text = out["result"].dump (2);
            Json content = Json::array ({ { { "type", "text" }, { "text", text } } });
            if (out.contains ("images") && out["images"].is_array())
                for (auto& img : out["images"]) {
                    auto path = img.value ("path", "");
                    auto bytes = net::fileBytes (pathFrom (path));
                    if (path.empty() || ! bytes) continue;
                    content.push_back ({ { "type", "text" }, { "text", img.value ("label", path) } });
                    content.push_back ({ { "type", "image" }, { "data", base64Encode ((const uint8_t*) bytes->data(), bytes->size()) }, { "mimeType", "image/jpeg" } });
                }
            reply (id, { { "content", content } });
        } catch (const BridgeError& e) { toolError (id, e.message); }
        catch (const std::exception& e) { toolError (id, e.what()); }
    } else {
        fail (id, -32601, "Method not found: " + method);
    }
}

int main() {
#ifdef _WIN32
    _setmode (_fileno (stdin), _O_BINARY);
    _setmode (_fileno (stdout), _O_BINARY);
#endif
    std::string line;
    while (std::getline (std::cin, line)) {
        if (! line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        handleLine (line);
    }
    return 0;
}
