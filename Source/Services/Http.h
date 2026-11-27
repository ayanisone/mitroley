// HTTP for the web services (ElevenLabs, Anthropic) and for the loopback bridge, on WinHTTP, the Windows system
// library: no new dependency. Requests are plain values, so the code that builds them can be checked without
// sending anything (set `intercept`).
#pragma once

#include "Base/Base.h"

namespace mt::net {

struct Request {
    std::string method = "GET";
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;               // bytes
    double timeout = 300;           // seconds, for every stage of the request
    std::string header (std::string_view name) const;
};

struct Response {
    int status = 0;                 // 0: no answer (see error)
    std::string body;
    std::string error;
    Json json() const;              // the body parsed, or null
};

/// Sends a request and waits for the whole answer. Any thread.
Response send (const Request&);

/// When set, every request goes here instead of to the network (the offline checks capture requests with it).
inline std::function<Response (const Request&)> intercept;

/// Percent-encodes everything but unreserved characters, as URLComponents does for query values.
std::string encode (std::string_view);
/// "a=1&b=2", leaving out items that are missing or empty (ElevenLabs.query).
std::string query (const std::vector<std::pair<std::string, std::optional<std::string>>>&);

/// A multipart/form-data body, written as the Mac writes it.
struct Multipart {
    std::string boundary;
    std::string body;
    explicit Multipart (std::string boundary) : boundary (std::move (boundary)) {}
    void field (const std::string& name, const std::string& value);
    void file (const std::string& name, const std::string& filename, const std::string& type, const std::string& bytes);
    /// Closes the body and returns it.
    std::string finish();
    std::string contentType() const { return "multipart/form-data; boundary=" + boundary; }
};

/// The bytes of a file, or nothing.
std::optional<std::string> fileBytes (const Path&);

} // namespace mt::net
