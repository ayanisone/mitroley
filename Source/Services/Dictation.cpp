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

std::string Dictation::joined (const std::string& a, const std::string& b) {
    if (a.empty() || b.empty() || a.back() == ' ' || a.back() == '\n') return a + b;
    return a + " " + b;
}

std::string Dictation::Transcript::hear (const std::string& text) {
    if (text.empty()) return this->text();
    const auto old = heard;
    auto low = [] (std::string x) { for (auto& c : x) c = (char) std::tolower ((unsigned char) c); return x; };
    if (old.size() > 12 && text.size() < old.size() / 2 && low (old).rfind (low (text.substr (0, 8)), 0) != 0) settle();
    heard = text;
    return this->text();
}

std::string Dictation::Transcript::settle (const std::optional<std::string>& final) {
    if (final && ! final->empty()) heard = *final;
    if (! heard.empty()) { lead = joined (lead, heard); heard.clear(); }
    return lead;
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
        Transcript said { lead, {} };   // kept across pauses and across the recogniser's sessions
        auto session = recognizer.ContinuousRecognitionSession();
        // Silence alone does not end listening; only the person does.
        session.AutoStopSilenceTimeout (std::chrono::hours (24));
        auto hyp = recognizer.HypothesisGenerated ([&] (auto&&, SpeechRecognitionHypothesisGeneratedEventArgs const& a) {
            if (generation != mine) return;
            std::string now;
            { std::lock_guard g (textLock); now = said.hear (winrt::to_string (a.Hypothesis().Text())); }
            if (update) update (now);
        });
        auto res = session.ResultGenerated ([&] (auto&&, SpeechContinuousRecognitionResultGeneratedEventArgs const& a) {
            if (generation != mine) return;
            auto r = a.Result();
            if (r.Status() != SpeechRecognitionResultStatus::Success || r.Text().empty()) return;
            std::string now;
            { std::lock_guard g (textLock); now = said.settle (winrt::to_string (r.Text())); }
            if (update) update (now);
        });
        std::atomic<bool> ended { false }, failed { false };
        auto done = session.Completed ([&] (auto&&, SpeechContinuousRecognitionCompletedEventArgs const& a) {
            auto s = a.Status();
            if (s != SpeechRecognitionResultStatus::Success && s != SpeechRecognitionResultStatus::UserCanceled
                && s != SpeechRecognitionResultStatus::TimeoutExceeded && generation == mine) {
                failed = true;
                fail (s == SpeechRecognitionResultStatus::MicrophoneUnavailable ? std::string ("No microphone was found.")
                      : s == SpeechRecognitionResultStatus::AudioQualityFailure ? std::string ("The microphone could not be heard clearly.")
                      : std::string ("Listening stopped."));
            }
            ended = true;
        });
        // Starting the session is what turns the microphone on; Windows asks the person here the first time.
        session.StartAsync().get();
        while (generation == mine && ! failed) {
            if (ended) {
                // The recogniser ended a stretch on its own (a long pause, its own time limit). What was heard stays,
                // and listening carries on with a new stretch after it.
                { std::lock_guard g (textLock); said.settle(); }
                ended = false;
                try { session.StartAsync().get(); } catch (...) { break; }
                continue;
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (40));
        }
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
