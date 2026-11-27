// One command surface shared by the in-app Claude agent, the local control server and the MCP bridge
// (Commands.swift). Anything Claude can do to a session is defined here once, with the Mac's names, arguments and
// JSON results. Every change goes through Store::mutate or Store::live, so Ctrl+Z undoes what Claude did.
//
// Threads: call() blocks and is meant for a worker thread (the agent's, the control server's). The parts that touch
// the store run on the interface thread through onUi(); slow work (network, renders, frame grabs) runs on the caller.
#pragma once

#include "Store.h"
#include "Services/ElevenLabs.h"
#include <stdexcept>
#include <thread>

namespace mt {

struct CommandError : std::runtime_error {
    explicit CommandError (const std::string& m) : std::runtime_error (m) {}
};

struct CommandResult {
    Json json = Json::object();
    std::vector<std::pair<std::string, std::string>> images;   // label, path of a JPEG
};

namespace cmd {
    /// How work is handed to the interface thread. Unset (the offline checks): it runs on the calling thread.
    inline std::function<void (std::function<void()>)> post;
    inline std::thread::id uiThread;
    /// Runs `f` on the interface thread and waits for it. Exceptions come back to the caller.
    void onUi (const std::function<void()>& f);

    // Arguments, read as the Mac reads them (a number may come as a string).
    std::optional<double> num (const Json& a, const char* k);
    std::optional<std::string> str (const Json& a, const char* k);
    std::optional<bool> flag (const Json& a, const char* k);
    /// Rounded to a thousandth, and written as an integer when it is one, as JSONSerialization writes a Double.
    Json r (double v);
}

class Commands {
public:
    explicit Commands (Store&);
    ~Commands();

    /// Every tool with its JSON Schema, in the Anthropic API's shape (name, description, input_schema).
    static const Json& tools();

    /// Runs one tool. Throws CommandError (or ServiceError) with a message meant for Claude.
    CommandResult call (const std::string& name, const Json& arguments);

    // Describing state (interface thread)
    Json describe();
    Json trackJSON (const Track&);
    Json clipJSON (const Clip&);
    Json spaceJSON (const Space&);
    Json groupsJSON();
    Json revisionJSON();
    Json masterJSON (const Project&);

    /// Level and timing of one audio file (Commands.measure): onset, peak_at, peak_db, average_db, loudest_db, steady_db, duration.
    static std::optional<std::map<std::string, double>> measure (const Path&);

    /// What monitoring is set to (the engine does not report it back).
    MonitorMode monitor = MonitorMode::spatial;
    /// Where new sessions go: Documents\momolay.
    static Path sessionsFolder();
    static inline Path sessionsOverride;    // the offline checks make sessions elsewhere

    Store& store;

private:
    CommandResult quick (const std::string& name, const Json& a);
    int trackIndex (const Json& a);
    Uuid spaceID (const std::string& name);
    CommandResult defineSpace (const Json& a);
    CommandResult setScenes (const Json& a);
    CommandResult updateTrack (const Json& a, bool waitForDucking = true);
    CommandResult updateClip (const Json& a);
    CommandResult analyze (const Json& a);
    CommandResult importVideo (const Json& a);
    CommandResult getFrames (const Json& a);
    void waitWhileBusy();
    std::vector<Voice> lastVoices;
};

} // namespace mt
