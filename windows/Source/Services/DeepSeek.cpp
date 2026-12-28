#include "DeepSeek.h"
#include <mutex>
#include <thread>

namespace mt::DeepSeek {

namespace {
const char* blind = "[A picture was attached here. This model cannot see pictures, so it is not shown.]";

bool isType (const Json& b, const char* t) { return b.is_object() && b.contains ("type") && b["type"].is_string() && b["type"].get<std::string>() == t; }
std::string text (const Json& o, const char* k) { return o.is_object() && o.contains (k) && o[k].is_string() ? o[k].get<std::string>() : std::string(); }

/// The words in a block list, with a note in place of anything that is not words.
std::string words (const Json& content) {
    if (content.is_string()) return content.get<std::string>();
    if (! content.is_array()) return {};
    std::string out;
    bool first = true;
    for (auto& b : content) {
        std::optional<std::string> w;
        if (isType (b, "text")) { if (b.contains ("text") && b["text"].is_string()) w = b["text"].get<std::string>(); }
        else if (isType (b, "image")) w = blind;
        else if (isType (b, "document")) {
            auto t = text (b, "title");
            w = "[A PDF was attached here (" + (t.empty() ? std::string ("document") : t) + "). This model cannot read PDFs, so it is not shown.]";
        }
        if (! w) continue;
        out += (first ? "" : "\n") + *w;
        first = false;
    }
    return out;
}

std::mutex firstLock;
std::string firstListed;
}

bool chosen (const std::string& backend) { return backend == "deepseek"; }

net::Request request (const std::string& path, const std::string& key, const std::optional<Json>& body) {
    net::Request r;
    r.method = body ? "POST" : "GET";
    r.url = base + path;
    r.timeout = 900;
    r.headers = { { "Authorization", "Bearer " + key }, { "Content-Type", "application/json" } };
    if (body) r.body = body->dump (-1, ' ', false, Json::error_handler_t::replace);
    return r;
}

ServiceError failure (int status, const Json& obj) {
    std::string message = "HTTP " + std::to_string (status);
    if (obj.is_object() && obj.contains ("error") && obj["error"].is_object()) if (auto m = text (obj["error"], "message"); ! m.empty()) message = m;
    if (status == 401) return ServiceError ("DeepSeek did not accept the API key. Check it in Settings.");
    if (status == 402) return ServiceError ("The DeepSeek account has run out of balance.");
    return ServiceError ("DeepSeek request failed: " + message);
}

std::vector<std::string> readModels (const net::Response& res) {
    if (res.status == 0) throw ServiceError (res.error.empty() ? "No response from DeepSeek." : res.error);
    auto obj = res.json();
    if (res.status != 200) throw failure (res.status, obj);
    std::vector<std::string> out;
    if (obj.is_object() && obj.contains ("data") && obj["data"].is_array())
        for (auto& m : obj["data"]) if (auto id = text (m, "id"); ! id.empty()) out.push_back (id);
    return out;
}

std::vector<std::string> models (const std::string& key) { return readModels (net::send (request ("/models", key, std::nullopt))); }

std::string resolvedModel (const std::string& key, const std::string& named) {
    if (! named.empty()) return named;
    { std::lock_guard g (firstLock); if (! firstListed.empty()) return firstListed; }
    auto list = models (key);
    if (list.empty()) throw ServiceError ("DeepSeek listed no models for this key. Name one in Settings.");
    std::lock_guard g (firstLock);
    firstListed = list.front();
    return firstListed;
}

std::string ask (const std::string& prompt, const std::string& key, const std::string& named) {
    const auto model = resolvedModel (key, named);
    Json body = { { "model", model }, { "messages", Json::array ({ { { "role", "user" }, { "content", prompt } } }) }, { "max_tokens", 8000 } };
    auto res = net::send (request ("/chat/completions", key, body));
    if (res.status == 0) throw ServiceError (res.error.empty() ? "No response from DeepSeek." : res.error);
    auto obj = res.json();
    if (res.status != 200) throw failure (res.status, obj);
    if (obj.is_object() && obj.contains ("choices") && obj["choices"].is_array() && ! obj["choices"].empty()) {
        auto& c = obj["choices"][0];
        if (c.is_object() && c.contains ("message")) return text (c["message"], "content");
    }
    return {};
}

Json converted (const Json& messages, const std::string& system) {
    Json out = Json::array();
    out.push_back ({ { "role", "system" }, { "content", system +
        "\n\nYou cannot see pictures. Where frames of the film would be shown you get a note instead. Work from what is written: the session, "
        "the scenes and their notes, the storyboard, transcripts and measurements. Say so plainly when a choice needs someone to look at the picture." } });
    if (! messages.is_array()) return out;
    for (auto& m : messages) {
        const auto role = m.is_object() ? m.value ("role", "user") : std::string ("user");
        const Json content = m.is_object() && m.contains ("content") ? m["content"] : Json();
        const bool blocks = content.is_array();
        if (role == "assistant") {
            Json msg = { { "role", "assistant" } };
            std::string said;
            bool first = true;
            if (blocks) for (auto& b : content) if (isType (b, "text") && b.contains ("text") && b["text"].is_string()) { said += (first ? "" : "\n") + b["text"].get<std::string>(); first = false; }
            msg["content"] = blocks ? said : (content.is_string() ? content.get<std::string>() : std::string());
            // DeepSeek asks for its own reasoning back on later requests of a conversation that uses commands.
            if (blocks) for (auto& b : content) if (isType (b, "reasoning") && b.contains ("text") && b["text"].is_string()) { msg["reasoning_content"] = b["text"]; break; }
            Json calls = Json::array();
            if (blocks) for (auto& b : content) if (isType (b, "tool_use")) {
                const Json input = b.contains ("input") && ! b["input"].is_null() ? b["input"] : Json::object();
                calls.push_back ({ { "id", text (b, "id") }, { "type", "function" },
                                   { "function", { { "name", text (b, "name") }, { "arguments", input.dump (-1, ' ', false, Json::error_handler_t::replace) } } } });
            }
            if (! calls.empty()) msg["tool_calls"] = calls;
            out.push_back (msg);
        } else if (blocks) {
            // Answers to commands come first, each as its own message; anything else said goes after them.
            Json rest = Json::array();
            for (auto& b : content) {
                if (isType (b, "tool_result")) out.push_back ({ { "role", "tool" }, { "tool_call_id", text (b, "tool_use_id") }, { "content", words (b.contains ("content") ? b["content"] : Json()) } });
                else rest.push_back (b);
            }
            if (auto r = words (rest); ! r.empty()) out.push_back ({ { "role", "user" }, { "content", r } });
        } else {
            out.push_back ({ { "role", "user" }, { "content", content.is_string() ? content.get<std::string>() : std::string() } });
        }
    }
    return out;
}

Json convertedTools (const Json& tools) {
    Json out = Json::array();
    if (! tools.is_array()) return out;
    for (auto& t : tools) {
        Json params = t.contains ("input_schema") ? t["input_schema"] : Json ({ { "type", "object" }, { "properties", Json::object() } });
        out.push_back ({ { "type", "function" }, { "function", { { "name", text (t, "name") }, { "description", text (t, "description") }, { "parameters", params } } } });
    }
    return out;
}

Json shaped (const Json& obj) {
    Json choice = obj.is_object() && obj.contains ("choices") && obj["choices"].is_array() && ! obj["choices"].empty() && obj["choices"][0].is_object()
                      ? obj["choices"][0] : Json::object();
    Json message = choice.contains ("message") && choice["message"].is_object() ? choice["message"] : Json::object();
    Json blocks = Json::array();
    if (auto r = text (message, "reasoning_content"); ! r.empty()) blocks.push_back ({ { "type", "reasoning" }, { "text", r } });
    if (auto t = text (message, "content"); ! t.empty()) blocks.push_back ({ { "type", "text" }, { "text", t } });
    size_t calls = 0;
    if (message.contains ("tool_calls") && message["tool_calls"].is_array()) {
        for (auto& c : message["tool_calls"]) {
            if (! c.is_object()) continue;
            Json f = c.contains ("function") && c["function"].is_object() ? c["function"] : Json::object();
            Json input = Json::parse (text (f, "arguments"), nullptr, false);
            if (! input.is_object()) input = Json::object();
            auto id = text (c, "id");
            blocks.push_back ({ { "type", "tool_use" }, { "id", id.empty() ? newId() : id }, { "name", text (f, "name") }, { "input", input } });
            ++calls;
        }
    }
    const auto finish = text (choice, "finish_reason");
    std::string reason = finish == "tool_calls" ? "tool_use" : finish == "length" ? "max_tokens" : finish == "content_filter" ? "refusal"
                       : calls == 0 ? "end_turn" : "tool_use";
    return { { "content", blocks }, { "stop_reason", reason } };
}

Json stepBody (const std::string& model, const std::string& system, const Json& tools, const Json& messages) {
    return { { "model", model }, { "messages", converted (messages, system) }, { "tools", convertedTools (tools) }, { "max_tokens", 8000 } };
}

Json step (const std::string& key, const std::string& named, const std::string& system, const Json& tools, const Json& messages, std::shared_ptr<net::Cancel> cancel) {
    const auto model = resolvedModel (key, named);
    auto req = request ("/chat/completions", key, stepBody (model, system, tools, messages));
    req.cancel = cancel;
    std::string last = "DeepSeek did not answer.";
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (cancel && cancel->cancelled()) throw ServiceError ("Stopped.");
        auto res = net::send (req);
        if (res.status == 0) throw ServiceError (res.error.empty() ? last : res.error);
        auto obj = res.json();
        if (res.status == 200) return shaped (obj);
        if (! (res.status == 429 || (res.status >= 500 && res.status <= 599))) throw failure (res.status, obj);
        last = res.status == 429 ? "DeepSeek is rate limited right now. Try again in a minute." : "DeepSeek had a server problem (" + std::to_string (res.status) + "). Try again.";
        for (int w = 0; w < (int) ((2 + attempt * 4) * 10 * retryWait) && ! (cancel && cancel->cancelled()); ++w) std::this_thread::sleep_for (std::chrono::milliseconds (100));
    }
    throw ServiceError (last);
}

} // namespace mt::DeepSeek
