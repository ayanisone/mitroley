import Foundation

// mitroley. Copyright © 2026 Ayan Mitra. All rights reserved.

/// DeepSeek as the assistant in place of Claude. Chosen in Settings; nothing else about the assistant changes: the same
/// instructions, the same commands, the same conversation. DeepSeek speaks the OpenAI chat format, so each request is
/// turned into that and each answer turned back into the shape the rest of the app already reads.
///
/// One thing it cannot do: see pictures. Frames of the film are replaced by a note saying so, and DeepSeek works from
/// what is written: the session, the scenes, the storyboard, transcripts and measurements.
enum DeepSeek {
    static let base = "https://api.deepseek.com"

    /// DeepSeek is the assistant chosen in Settings.
    static var chosen: Bool { UserDefaults.standard.string(forKey: "assistantBackend") == "deepseek" }
    /// The model named in Settings. Empty: the first one DeepSeek lists for the key.
    static var model: String {
        get { UserDefaults.standard.string(forKey: "deepseekModel") ?? "" }
        set { UserDefaults.standard.set(newValue, forKey: "deepseekModel") }
    }

    private static func call(_ path: String, key: String, body: [String: Any]?) async throws -> (Int, [String: Any]) {
        var req = URLRequest(url: URL(string: base + path)!)
        req.httpMethod = body == nil ? "GET" : "POST"
        req.timeoutInterval = 900
        req.setValue("Bearer " + key, forHTTPHeaderField: "Authorization")
        req.setValue("application/json", forHTTPHeaderField: "Content-Type")
        if let body { req.httpBody = try JSONSerialization.data(withJSONObject: body) }
        let (data, resp) = try await URLSession.shared.data(for: req)
        return ((resp as? HTTPURLResponse)?.statusCode ?? 0, (try? JSONSerialization.jsonObject(with: data) as? [String: Any]) ?? [:])
    }

    private static func failure(_ status: Int, _ obj: [String: Any]) -> ServiceError {
        let message = ((obj["error"] as? [String: Any])?["message"] as? String) ?? "HTTP \(status)"
        switch status {
        case 401: return ServiceError(message: "DeepSeek did not accept the API key. Check it in Settings.")
        case 402: return ServiceError(message: "The DeepSeek account has run out of balance.")
        default: return ServiceError(message: "DeepSeek request failed: \(message)")
        }
    }

    /// The models this key can use, as DeepSeek names them.
    static func models(key: String) async throws -> [String] {
        let (status, obj) = try await call("/models", key: key, body: nil)
        guard status == 200 else { throw failure(status, obj) }
        return ((obj["data"] as? [[String: Any]]) ?? []).compactMap { $0["id"] as? String }
    }

    /// The model to use: the one named in Settings, or the first DeepSeek lists (kept from then on).
    static func resolvedModel(key: String) async throws -> String {
        if !model.isEmpty { return model }
        guard let first = try await models(key: key).first else { throw ServiceError(message: "DeepSeek listed no models for this key. Name one in Settings.") }
        model = first
        return first
    }

    /// One question, one answer in words. For jobs like translating subtitle lines.
    static func ask(_ prompt: String, key: String) async throws -> String {
        let model = try await resolvedModel(key: key)
        let (status, obj) = try await call("/chat/completions", key: key, body: ["model": model, "messages": [["role": "user", "content": prompt]], "max_tokens": 8000])
        guard status == 200 else { throw failure(status, obj) }
        return ((((obj["choices"] as? [[String: Any]])?.first)?["message"] as? [String: Any])?["content"] as? String) ?? ""
    }

    // MARK: The assistant

    private static let blind = "[A picture was attached here. This model cannot see pictures, so it is not shown.]"

    /// The words in a block list, with a note in place of anything that is not words.
    private static func words(_ content: Any?) -> String {
        if let s = content as? String { return s }
        guard let blocks = content as? [[String: Any]] else { return "" }
        return blocks.compactMap { b -> String? in
            switch b["type"] as? String {
            case "text": return b["text"] as? String
            case "image": return blind
            case "document": return "[A PDF was attached here (\(b["title"] as? String ?? "document")). This model cannot read PDFs, so it is not shown.]"
            default: return nil
            }
        }.joined(separator: "\n")
    }

    /// The conversation, kept in Claude's shape, as DeepSeek wants it.
    static func converted(_ messages: [[String: Any]], system: String) -> [[String: Any]] {
        var out: [[String: Any]] = [["role": "system", "content": system +
            "\n\nYou cannot see pictures. Where frames of the film would be shown you get a note instead. Work from what is written: the session, the scenes and their notes, the storyboard, transcripts and measurements. Say so plainly when a choice needs someone to look at the picture."]]
        for m in messages {
            let role = m["role"] as? String ?? "user"
            let blocks = m["content"] as? [[String: Any]]
            if role == "assistant" {
                var msg: [String: Any] = ["role": "assistant"]
                let text = (blocks ?? []).filter { $0["type"] as? String == "text" }.compactMap { $0["text"] as? String }.joined(separator: "\n")
                msg["content"] = blocks == nil ? (m["content"] as? String ?? "") : text
                // DeepSeek asks for its own reasoning back on later requests of a conversation that uses commands.
                if let r = (blocks ?? []).first(where: { $0["type"] as? String == "reasoning" })?["text"] as? String { msg["reasoning_content"] = r }
                let calls = (blocks ?? []).filter { $0["type"] as? String == "tool_use" }.map { c -> [String: Any] in
                    let args = (try? JSONSerialization.data(withJSONObject: c["input"] ?? [:])).map { String(decoding: $0, as: UTF8.self) } ?? "{}"
                    return ["id": c["id"] as? String ?? "", "type": "function", "function": ["name": c["name"] as? String ?? "", "arguments": args]]
                }
                if !calls.isEmpty { msg["tool_calls"] = calls }
                out.append(msg)
            } else if let blocks {
                // Answers to commands come first, each as its own message; anything else said goes after them.
                for b in blocks where b["type"] as? String == "tool_result" {
                    out.append(["role": "tool", "tool_call_id": b["tool_use_id"] as? String ?? "", "content": words(b["content"])])
                }
                let rest = words(blocks.filter { $0["type"] as? String != "tool_result" })
                if !rest.isEmpty { out.append(["role": "user", "content": rest]) }
            } else {
                out.append(["role": "user", "content": m["content"] as? String ?? ""])
            }
        }
        return out
    }

    /// The commands, as DeepSeek wants them described.
    static func converted(tools: [[String: Any]]) -> [[String: Any]] {
        tools.map { t in
            ["type": "function", "function": ["name": t["name"] ?? "", "description": t["description"] ?? "", "parameters": t["input_schema"] ?? ["type": "object", "properties": [:] as [String: Any]]] as [String: Any]]
        }
    }

    /// DeepSeek's answer in the shape Claude's comes in: a list of blocks and a reason for stopping.
    static func shaped(_ obj: [String: Any]) -> [String: Any] {
        let choice = (obj["choices"] as? [[String: Any]])?.first ?? [:]
        let message = choice["message"] as? [String: Any] ?? [:]
        var blocks: [[String: Any]] = []
        if let r = message["reasoning_content"] as? String, !r.isEmpty { blocks.append(["type": "reasoning", "text": r]) }
        if let t = message["content"] as? String, !t.isEmpty { blocks.append(["type": "text", "text": t]) }
        let calls = message["tool_calls"] as? [[String: Any]] ?? []
        for c in calls {
            let f = c["function"] as? [String: Any] ?? [:]
            let input = (f["arguments"] as? String).flatMap { try? JSONSerialization.jsonObject(with: Data($0.utf8)) as? [String: Any] } ?? [:]
            blocks.append(["type": "tool_use", "id": c["id"] as? String ?? UUID().uuidString, "name": f["name"] as? String ?? "", "input": input])
        }
        let reason: String
        switch choice["finish_reason"] as? String {
        case "tool_calls": reason = "tool_use"
        case "length": reason = "max_tokens"
        case "content_filter": reason = "refusal"
        default: reason = calls.isEmpty ? "end_turn" : "tool_use"
        }
        return ["content": blocks, "stop_reason": reason]
    }

    /// One step of the assistant's work: the conversation so far goes out, the next thing it says or does comes back.
    static func step(key: String, system: String, tools: [[String: Any]], messages: [[String: Any]]) async throws -> [String: Any] {
        let model = try await resolvedModel(key: key)
        let body: [String: Any] = ["model": model, "messages": converted(messages, system: system), "tools": converted(tools: tools), "max_tokens": 8000]
        var last = "DeepSeek did not answer."
        for attempt in 0..<3 {
            let (status, obj) = try await call("/chat/completions", key: key, body: body)
            if status == 200 { return shaped(obj) }
            guard status == 429 || (500...599).contains(status) else { throw failure(status, obj) }
            last = status == 429 ? "DeepSeek is rate limited right now. Try again in a minute." : "DeepSeek had a server problem (\(status)). Try again."
            try await Task.sleep(nanoseconds: UInt64(2 + attempt * 4) * 1_000_000_000)
        }
        throw ServiceError(message: last)
    }
}
