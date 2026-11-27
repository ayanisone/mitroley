#include "Dictation.h"

#ifdef _WIN32
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.SpeechRecognition.h>
#include <winrt/Windows.Globalization.h>
#pragma comment(lib, "windowsapp.lib")
#endif

namespace mt {

Dictation::Dictation() = default;

Dictation::~Dictation() {
    stop();
    if (worker.joinable()) worker.join();
}

std::optional<std::string> Dictation::problem() const { std::lock_guard g (lock); return why; }
void Dictation::clearProblem() { std::lock_guard g (lock); why.reset(); }

std::string Dictation::lead (const std::string& typed) {
    if (typed.empty() || typed.back() == ' ' || typed.back() == '\n') return typed;
    return typed + " ";
}

std::string Dictation::explain (int32_t hr) {
    switch ((uint32_t) hr) {
        case 0x80045509u:   // SPERR_SPEECH_PRIVACY_POLICY_NOT_ACCEPTED
            return "Speech recognition is off for this PC. Turn on Online speech recognition in Settings > Privacy & security > Speech.";
        case 0x80070005u:   // E_ACCESSDENIED: the microphone is not allowed
            return "The microphone is off for momolay. Turn on Let desktop apps access your microphone in Settings > Privacy & security > Microphone.";
        case 0x8004503Au:   // SPERR_LANGUAGE_NOT_SUPPORTED
            return "Speech recognition is not available for this PC's language right now. Add a speech pack in Settings > Time & language > Speech.";
        case 0x800455BCu:   // SPERR_NOT_FOUND / no recogniser installed
        case 0x80004005u:
            return "Speech recognition is not available on this PC right now.";
        default: {
            char code[16];
            std::snprintf (code, sizeof (code), "%08X", (uint32_t) hr);
            return std::string ("Could not start listening (error 0x") + code + ").";
        }
    }
}

void Dictation::stop() {
    ++generation;
    on = false;
}

void Dictation::toggle (const std::string& typed, std::function<void (const std::string&)> update, std::function<void()> changed) {
    if (on) { stop(); if (changed) changed(); return; }
    clearProblem();
    const int mine = ++generation;
    on = true;
    if (worker.joinable()) worker.join();   // the last session has been told to stop; it ends within a moment
    worker = std::thread ([this, l = lead (typed), update = std::move (update), changed = std::move (changed), mine] { run (l, update, changed, mine); });
    if (changed) changed();
}

void Dictation::run (std::string lead, std::function<void (const std::string&)> update, std::function<void()> changed, int mine) {
    auto fail = [&] (const std::string& m) {
        { std::lock_guard g (lock); why = m; }
        if (generation == mine) on = false;
        if (changed) changed();
    };
#ifdef _WIN32
    using namespace winrt::Windows::Media::SpeechRecognition;
    try {
        winrt::init_apartment (winrt::apartment_type::multi_threaded);
        SpeechRecognizer recognizer;   // the language Windows speaks
        recognizer.Constraints().Append (SpeechRecognitionTopicConstraint (SpeechRecognitionScenario::Dictation, L"dictation"));
        auto compiled = recognizer.CompileConstraintsAsync().get();
        if (compiled.Status() != SpeechRecognitionResultStatus::Success) {
            fail (compiled.Status() == SpeechRecognitionResultStatus::NetworkFailure
                      ? std::string ("Speech recognition needs the network for dictation. Check the connection.")
                      : explain ((int32_t) 0x80045509u));
            winrt::uninit_apartment();
            return;
        }
        std::mutex textLock;
        std::string heard;   // the phrases finished so far
        auto session = recognizer.ContinuousRecognitionSession();
        auto hyp = recognizer.HypothesisGenerated ([&] (auto&&, SpeechRecognitionHypothesisGeneratedEventArgs const& a) {
            if (generation != mine) return;
            std::string now;
            { std::lock_guard g (textLock); now = heard + winrt::to_string (a.Hypothesis().Text()); }
            if (update) update (lead + now);
        });
        auto res = session.ResultGenerated ([&] (auto&&, SpeechContinuousRecognitionResultGeneratedEventArgs const& a) {
            if (generation != mine) return;
            auto r = a.Result();
            if (r.Status() != SpeechRecognitionResultStatus::Success || r.Text().empty()) return;
            std::string now;
            { std::lock_guard g (textLock); heard += winrt::to_string (r.Text()) + " "; now = heard; }
            if (update) update (lead + now);
        });
        std::atomic<bool> ended { false };
        auto done = session.Completed ([&] (auto&&, SpeechContinuousRecognitionCompletedEventArgs const& a) {
            ended = true;
            auto s = a.Status();
            if (s != SpeechRecognitionResultStatus::Success && s != SpeechRecognitionResultStatus::UserCanceled
                && s != SpeechRecognitionResultStatus::TimeoutExceeded && generation == mine)
                fail (s == SpeechRecognitionResultStatus::MicrophoneUnavailable ? std::string ("No microphone was found.")
                      : s == SpeechRecognitionResultStatus::AudioQualityFailure ? std::string ("The microphone could not be heard clearly.")
                      : std::string ("Listening stopped."));
        });
        // Starting the session is what turns the microphone on; Windows asks the person here the first time.
        session.StartAsync().get();
        while (generation == mine && ! ended) std::this_thread::sleep_for (std::chrono::milliseconds (40));
        if (! ended) { try { session.StopAsync().get(); } catch (...) {} }
        recognizer.HypothesisGenerated (hyp);
        session.ResultGenerated (res);
        session.Completed (done);
        recognizer.Close();
        if (generation == mine) on = false;
        if (changed) changed();
    } catch (const winrt::hresult_error& e) {
        fail (explain (e.code()));
    } catch (const std::exception& e) {
        fail (std::string ("Could not start listening: ") + e.what());
    }
    try { winrt::uninit_apartment(); } catch (...) {}
#else
    (void) lead; (void) update;
    fail ("Dictation is not available on this system.");
#endif
}

} // namespace mt
