// DeepSeek as the assistant in place of Claude (DeepSeek.swift). Chosen in Settings ("assistantBackend" = "deepseek");
// nothing else about the assistant changes: the same instructions, the same commands, the same conversation. DeepSeek
// speaks the OpenAI chat format (https://api.deepseek.com/chat/completions, /models, tool calls), so each request is
// turned into that and each answer turned back into the shape the agent already reads (Claude's content blocks).
//
// One thing it cannot do: see pictures. Frames of the film are replaced by a note saying so.
// As with the other services, requests are built by functions of their own and answers read by functions of their own,
// so both can be checked offline (net::intercept) without sending anything.
#pragma once

#include "ElevenLabs.h"   // ServiceError, net

namespace mt::DeepSeek {
    inline const std::string base = "https://api.deepseek.com";

    /// "assistantBackend" in Settings is "deepseek".
    bool chosen (const std::string& assistantBackend);

    /// A request to DeepSeek: GET when there is no body, POST with JSON otherwise.
    net::Request request (const std::string& path, const std::string& key, const std::optional<Json>& body);
    /// What went wrong, in the Mac's words.
    ServiceError failure (int status, const Json& obj);

    /// The models this key can use, as DeepSeek names them. Blocks.
    std::vector<std::string> models (const std::string& key);
    std::vector<std::string> readModels (const net::Response&);
    /// The model to use: `named` when set, otherwise the first one DeepSeek lists (remembered for the rest of the run).
    std::string resolvedModel (const std::string& key, const std::string& named);

    /// One question, one answer in words (translating subtitle lines). Blocks.
    std::string ask (const std::string& prompt, const std::string& key, const std::string& model);

    /// The conversation, kept in Claude's shape, as DeepSeek wants it (with the system prompt first).
    Json converted (const Json& messages, const std::string& system);
    /// The commands, as DeepSeek wants them described.
    Json convertedTools (const Json& tools);
    /// DeepSeek's answer in the shape Claude's comes in: {"content": [blocks], "stop_reason": ...}.
    Json shaped (const Json& obj);
    /// The body of one step of the assistant's work.
    Json stepBody (const std::string& model, const std::string& system, const Json& tools, const Json& messages);
    /// One step: the conversation goes out, the next thing it says or does comes back (shaped). Retries when busy.
    Json step (const std::string& key, const std::string& model, const std::string& system, const Json& tools, const Json& messages,
               std::shared_ptr<net::Cancel> cancel = {});
    /// Seconds between tries when DeepSeek is busy (the offline checks set 0).
    inline double retryWait = 1;
}
