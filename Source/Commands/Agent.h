// Claude working inside the session (ClaudeAgent.swift). It looks at frames of the video, reads the storyboard,
// and edits the session through the same commands the MCP bridge exposes, so every change it makes is an undo step.
// Up to four agents can work on one session side by side; each is told what the others are doing.
#pragma once

#include "Commands.h"
#include <atomic>
#include <mutex>

namespace mt {

struct AgentEntry {
    enum class Kind { user, claude, action, error };
    Uuid id = newId();
    Kind kind = Kind::user;
    std::string text;
    /// For a message of yours: where the conversation stood before it, so it can be changed and asked again.
    std::optional<int> mark;
    std::vector<Path> files;
};

class Agents;

class AgentState {
public:
    AgentState (Agents&, std::string name);
    ~AgentState();

    const Uuid id = newId();
    std::string name;
    /// The model this agent uses. Empty = the one chosen in Settings.
    std::string model;

    std::vector<AgentEntry> entries() const;
    bool running() const { return busy; }

    void send (const std::string& text, std::vector<Path> files = {});
    void stop();
    /// Changes an earlier message of yours and asks again from there. Edits already made to the session stay.
    void edit (const Uuid& entry, const std::string& text);
    void reset();

    static const std::string& system();
    /// The request body for the conversation as it stands (what is sent to api.anthropic.com/v1/messages).
    Json requestBody() const;
    net::Request request (const std::string& key) const;
    /// A short line for each thing Claude does.
    static std::string describe (const std::string& name, const Json& a);
    /// Makes the conversation valid again after a stop or a failure: every unanswered tool request gets an answer.
    static Json mend (const Json& messages);
    /// What goes to Claude for one message: the words, any files, and a note on what the other agents are doing.
    Json content (const std::string& text, const std::vector<Path>& files) const;

    /// Settings read on the interface thread when a turn starts.
    std::string effort = "high", defaultModel = "claude-opus-5-5";

    // For the offline checks.
    Json& conversation() { return messages; }

private:
    void loop (Json content, std::string key, int turn);
    void add (AgentEntry);
    Json post (const std::string& key);   // one request, with retries

    Agents& owner;
    mutable std::mutex lock;
    std::vector<AgentEntry> list;
    Json messages = Json::array();
    std::atomic<bool> busy { false };
    std::atomic<int> turn { 0 };
    std::shared_ptr<net::Cancel> inflight;   // the request being sent, for Stop (under lock)
    std::thread worker;
};

/// The agents of the open session (Store.agents on the Mac), and the commands they share.
class Agents {
public:
    explicit Agents (Store&);
    ~Agents();
    static constexpr int most = 4;

    Store& store;
    Commands commands;
    std::vector<std::unique_ptr<AgentState>> list;
    int current = 0;

    AgentState& active() { return *list[(size_t) clamp (current, 0, (int) list.size() - 1)]; }
    AgentState* add();
    void remove (int index);
    bool anyRunning() const;

    /// Called (on any thread) whenever an agent's entries change. The panel redraws on the interface thread.
    std::function<void()> onChange;
    void changed() { if (onChange) onChange(); }
};

} // namespace mt
