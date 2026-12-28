// A loopback-only HTTP endpoint that lets Claude (through the momolay-mcp bridge) drive the open session
// (ControlServer.swift). It listens on 127.0.0.1, port 47810 to 47815 (the first free one), and every request must
// carry the random token written to %APPDATA%\momolay\control.json, which keeps web pages and other users out.
//   GET  /health   {"app": "momolay"}, no token needed
//   GET  /tools    {"tools": [...]}
//   POST /call     {"name", "arguments"} -> {"ok": true, "result", "images": [{"label", "path"}]} or {"ok": false, "error"}
#pragma once

#include "Commands.h"
#include <atomic>

namespace mt {

class ControlServer {
public:
    explicit ControlServer (Commands&);
    ~ControlServer();
    int port() const { return listening; }
    static Path infoFile();

    /// The answer to one request, without the network (used by the server and by the offline checks).
    std::pair<int, Json> handle (const std::string& method, const std::string& path, const std::map<std::string, std::string>& headers, const std::string& body);
    const std::string& secret() const { return token; }

private:
    void serve (uintptr_t socket);
    void respond (uintptr_t client, int status, const Json&);
    void publish();
    Commands& commands;
    std::string token;
    std::atomic<int> listening { 0 };
    std::atomic<bool> stopping { false };
    uintptr_t listener = ~(uintptr_t) 0;
    std::thread thread;
};

} // namespace mt
