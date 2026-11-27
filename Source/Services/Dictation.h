// Speech to text for the Claude panel (Dictation.swift), with Windows' own recogniser
// (Windows.Media.SpeechRecognition through C++/WinRT, part of the Windows SDK: no new dependency). Words appear as
// they are spoken. Nothing listens until the person presses the microphone button, and it stops when they press it
// again, send, or close the panel. Windows asks for the microphone itself (Settings > Privacy & security >
// Microphone); a refusal comes back as `problem`.
#pragma once

#include "Base/Base.h"
#include <atomic>
#include <mutex>
#include <thread>

namespace mt {

class Dictation {
public:
    Dictation();
    ~Dictation();

    bool listening() const { return on; }
    std::optional<std::string> problem() const;
    void clearProblem();

    /// Starts or stops listening. `update` gets the whole text so far: what was already typed, then what was heard.
    /// `changed` is told when listening starts or stops or a problem appears. Both are called on the listening thread.
    void toggle (const std::string& typed, std::function<void (const std::string&)> update, std::function<void()> changed);
    void stop();

    /// What goes before the words heard: the typed text, with a space when it does not end in one.
    static std::string lead (const std::string& typed);
    /// What to tell the person when the recogniser fails with this HRESULT.
    static std::string explain (int32_t hresult);

private:
    void run (std::string lead, std::function<void (const std::string&)> update, std::function<void()> changed, int mine);
    mutable std::mutex lock;
    std::optional<std::string> why;
    std::atomic<bool> on { false };
    std::atomic<int> generation { 0 };
    std::thread worker;
};

} // namespace mt
