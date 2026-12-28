// The voice helper (VoiceAgent.swift, VoiceControl.swift): an ElevenLabs conversational agent that hears the person,
// answers aloud and works the app through the same commands Claude uses, plus a few that work the interface itself
// (look, show, close, set_tool, zoom, undo...).
//
// Ported and checked offline: setting the agent and its two tools up on the account (every request built here and
// answered by net::intercept in the checks), the prompt, the conversation's events (pings, transcripts, answers,
// interruptions, tool calls) and running the tool calls on the session.
//
// TODO(voice transport): the live conversation itself is not wired yet: the WebSocket to the signed URL (WinHTTP's
// WinHttpWebSocketCompleteUpgrade would do it, no new dependency) and the 16 kHz PCM microphone and speaker
// (miniaudio's capture and playback devices). Both spend the person's ElevenLabs agent minutes and need a real key
// and microphone, so they could not be built and checked here without breaking the rule against paid calls. The
// pieces they would drive are below: Session::handle for every message received, Session::microphone for every
// buffer heard, and the strings each returns are what to send.
#pragma once

#include "Commands.h"

namespace mt {

class Settings;

namespace VoiceHelper {
    constexpr int version = 5;

    /// Everything the agent on the account depends on; when it changes the agent is updated at the next start.
    std::string signature (const Settings&);
    /// What the agent is told, with every command and the interface commands listed.
    std::string prompt (const Settings&);
    const std::string& interfaceCommands();
    /// The two client tools: run_command and show_in_app.
    Json toolSpecs();
    struct Attempt { std::string model; std::vector<std::string> languages; };
    /// Newest voice model first (it speaks Bengali and the other Indian languages); older ones for other accounts.
    const std::vector<Attempt>& attempts();
    Json conversationConfig (const Settings&, const Attempt&, const std::vector<std::string>& toolIDs);

    net::Request request (const std::string& key, const std::string& method, const std::string& path, const Json* body = nullptr);
    /// Sends one request to ElevenLabs' agents API and returns the answer, or throws ServiceError.
    Json send (const std::string& key, const std::string& method, const std::string& path, const Json* body = nullptr);
    /// Makes the agent and its tools on the account once, brings them up to date after a change, and returns its id.
    /// Remembers the ids in Settings (voiceAgentID, voiceToolIDs, voiceAgentSignature, voiceAgentSetup).
    std::string agentID (const std::string& key, Settings&);
    /// The link the conversation's WebSocket opens (get-signed-url).
    std::string signedURL (const std::string& key, const std::string& agent);

    /// One interface command (VoiceControl.swift). Nothing when `name` is not one. Interface thread.
    std::optional<Json> interface (const std::string& name, const Json& args, Store&);

    /// One conversation's state, fed the service's messages and the microphone's level.
    class Session {
    public:
        enum class State { off, connecting, listening, speaking, working };
        State state = State::off;
        std::string working, heard, said, problem;
        /// Runs a tool call (client_tool_call) and returns its result as {result, is_error}. Set by the owner.
        std::function<std::pair<std::string, bool> (const std::string& tool, const Json& params)> runTool;
        /// Called with the PCM of each spoken chunk that should be played.
        std::function<void (const std::string& pcm)> play;

        /// The messages to send back for one received message.
        std::vector<std::string> handle (const Json& event, double now);
        /// One buffer of microphone (base64 PCM) and its level: what to send now. While the helper speaks the buffers
        /// are held back and watched for the person talking over it.
        std::vector<std::string> microphone (const std::string& chunk, float level, double now);
        /// The helper stopped speaking: listening resumes after a short pause for the room's echo.
        void finishedSpeaking (double now);
        /// The person cut in (`mine` = with a click: the rest of that answer is dropped for good).
        std::vector<std::string> interrupt (bool mine, double now);

        /// The level the helper is playing at now (for telling its echo from the person).
        float playLevel = 0;
        static std::string title (const Session&);

    private:
        double quietUntil = 0, deafUntil = 0;
        int cutBelow = -1, learned = 0, over = 0;
        float echoGain = 0, noise = 0;
        std::vector<std::string> preroll;
    };

    /// Runs a tool call on the session: an interface command, else one of Commands::tools(), else an error.
    std::pair<std::string, bool> run (Store&, Commands&, const std::string& tool, const Json& params);
}

} // namespace mt
