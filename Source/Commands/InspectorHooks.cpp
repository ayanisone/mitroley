// The inspector's hooks (StoreEdits.h edits::Hooks) on the command layer's operations (Session.h), the room part's
// revised cut (Versions) and the library part's film-sound import (Sessions). The slow ones run on a worker thread,
// as the commands do, and report failures in the toast. Hooks with no Windows implementation stay unset, so the
// inspector says they are not ready yet: recompose, clipStems, fillAmbience.
#include "InspectorHooks.h"
#include "Session.h"
#include "Agent.h"
#include "StoreEdits.h"
#include "Services/Secrets.h"
#include "Services/ElevenLabs.h"
#include "UI/Sessions.h"
#include "UI/Platform.h"
#include "UI/Sheets/Versions.h"
#include <visage/windowing.h>
#include <thread>

namespace mt {

namespace {
std::mutex voicesLock;
std::vector<edits::Hooks::Voice> voiceCache;
bool voicesAsked = false;

/// Runs a slow operation off the interface thread; what it throws becomes a toast.
void work (Store& s, std::function<void()> f) {
    Store* st = &s;
    std::thread ([st, f = std::move (f)] {
        try { f(); }
        catch (const std::exception& e) {
            std::string why = e.what();
            visage::runOnEventThread ([st, why] { st->busy.clear(); st->say (why, true); st->changed(); });
        }
    }).detach();
}

bool needKey (Store& s) {
    if (Secrets::has (Secrets::Key::elevenLabs)) return true;
    s.say ("Add your ElevenLabs API key in Settings first.", true);
    s.showSettings = true;
    s.changed();
    return false;
}
}

void connectInspectorHooks (Agents& agents) {
    using H = edits::Hooks;
    H::hasElevenLabs = [] { return Secrets::has (Secrets::Key::elevenLabs); };

    H::generate = [] (Store& s, const std::string& prompt, const Uuid& track, double start, double duration, int takes, bool loop,
                      double influence) -> std::optional<Uuid> {
        if (! needKey (s)) return {};
        work (s, [&s, prompt, track, start, duration, takes, loop, influence] {
            ops::generate (s, prompt, track, start, duration, takes, loop, influence, std::nullopt, 0.01, 0.05, 1);
        });
        return {};   // the clip appears when the worker has added it
    };
    H::moreTakes = [] (Store& s, const Uuid& clip, int count, double influence, std::optional<double> duration) {
        if (! needKey (s)) return;
        work (s, [&s, clip, count, influence, duration] { ops::moreTakes (s, clip, count, influence, duration); });
    };
    H::composeMusic = [] (Store& s, const Uuid& track, const MusicOptions& o) -> std::optional<Uuid> {
        if (! needKey (s)) return {};
        work (s, [&s, track, o] { ops::composeMusic (s, o.genre, std::nullopt, track, o); });
        return {};
    };
    H::speakVoiceOver = [] (Store& s, const std::string& line, const std::string& voiceID, const Uuid& track, double start) -> std::optional<Uuid> {
        if (! needKey (s)) return {};
        Voice v;
        v.id = voiceID;
        {
            std::lock_guard g (voicesLock);
            for (auto& x : voiceCache) if (x.id == voiceID) v.name = x.name;
        }
        if (v.name.empty()) v.name = "Voice";
        work (s, [&s, line, v, track, start] { ops::speak (s, line, v, track, start, 1, std::nullopt, 1); });
        return {};
    };
    H::transcribeToTrack = [] (Store& s, const Uuid& track) {
        if (! needKey (s)) return;
        work (s, [&s, track] { ops::transcribeToTrack (s, track); });
    };
    // The voice menu reads what was fetched last; the first ask fetches the account's voices in the background.
    H::voices = [] (Store& s) {
        std::lock_guard g (voicesLock);
        if (! voicesAsked && Secrets::has (Secrets::Key::elevenLabs)) {
            voicesAsked = true;
            work (s, [&s] {
                auto list = ElevenLabs::voices();
                std::vector<edits::Hooks::Voice> out;
                for (auto& v : list) out.push_back ({ v.id, v.name, v.detail(), v.accent });
                { std::lock_guard g2 (voicesLock); voiceCache = std::move (out); }
                visage::runOnEventThread ([&s] { s.changed(); });
            });
        }
        return voiceCache;
    };
    H::placeSteps = [] (Store& s, const Uuid& track, const std::vector<double>& times, const std::string& prompt) -> int {
        if (! needKey (s) || times.empty()) return 0;
        work (s, [&s, track, times, prompt] { ops::placeSteps (s, track, times, prompt, std::nullopt, 1, 0.5, std::nullopt); });
        return (int) times.size();
    };
    H::originalSound = [] (Store& s, bool stems) {
        if (! stems) { Sessions::addOriginalSound (s, [&s] (std::string e) { if (! e.empty()) s.say (e, true); }); return; }
        if (! needKey (s)) return;
        work (s, [&s] { ops::splitOriginalSound (s); });
    };
    H::importRevision = [] (Store& s) { Versions::chooseRevision (s); };
    H::chooseIR = [] (Store& s, const Uuid& space) {
        auto files = Platform::chooseFiles ("Choose an impulse response", Platform::audioKinds());
        if (! files.empty()) ops::importIR (s, files.front(), space);
    };
    Agents* list = &agents;
    H::askClaude = [list] (Store& s, const std::string& message) {
        s.showClaude = true;
        s.changed();
        if (! list->active().running()) list->active().send (message);
    };
}

void disconnectInspectorHooks() {
    using H = edits::Hooks;
    H::generate = nullptr; H::moreTakes = nullptr; H::composeMusic = nullptr; H::speakVoiceOver = nullptr;
    H::transcribeToTrack = nullptr; H::voices = nullptr; H::placeSteps = nullptr; H::originalSound = nullptr;
    H::importRevision = nullptr; H::chooseIR = nullptr; H::askClaude = nullptr; H::hasElevenLabs = nullptr;
}

} // namespace mt
