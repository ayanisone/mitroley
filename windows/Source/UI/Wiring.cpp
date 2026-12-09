// Connects the mixer's hooks (MixerActions.h) to the engine and the offline analysis: loudness, the full-mix measure
// (Exporter::measure), Make Room with EQ (EQDuck.swift carveForVoice) and the preset chains (SoundPreset::slots).
#include "Wiring.h"
#include "UI/Mixer/MixerActions.h"
#include "Engine/Exporter.h"
#include "Engine/Plugins.h"
#include "DSP/Analysis.h"
#include "DSP/AudioCache.h"
#include <visage/ui.h>
#include <thread>

namespace mt {

namespace {

Path fileIn (const Path& folder, const std::string& f) { return isAbsolute (f) ? pathFrom (f) : folder / pathFrom (f); }

/// The voice the music should make room for, mono at 48 kHz across the project (Store.voiceSignal).
std::vector<float> voiceSignal (const Project& p, const Path& folder, std::optional<Uuid> source) {
    Project q = p;
    const bool anySolo = p.anySolo();
    q.tracks.clear();
    for (auto& t : p.tracks)
        if (source ? t.id == *source : (t.kind == TrackKind::dialogue && ! t.mute && (! anySolo || t.solo))) q.tracks.push_back (t);
    q.groups.reset();
    for (auto& t : q.tracks) { t.solo = false; t.mute = false; t.groupID.reset(); t.spaceMode = SpaceMode::dry; t.plugins.reset(); }
    q.rack.reset();
    std::vector<float> mono ((size_t) (p.extent() * kRate) + 1, 0.0f);
    if (! q.tracks.empty()) {
        try {
            auto mix = Exporter::render (q, MonitorMode::stereo, Stem::full(), 0, resolverFor (folder));
            for (size_t i = 0; i < std::min (mono.size(), mix.l.size()); ++i) mono[i] = (mix.l[i] + mix.r[i]) * 0.5f;
        } catch (...) {}
    }
    if (! source && p.videoVolume > 0.001 && p.video)
        if (auto buf = AudioCache::shared().buffer (fileIn (folder, p.video->path))) {
            const float g = (float) p.videoVolume;
            for (size_t i = 0; i < std::min (mono.size(), (size_t) buf->frames()); ++i) mono[i] += (buf->l[i] + buf->r[i]) * 0.5f * g;
        }
    return mono;
}

void carveForVoice (Store& s, const Uuid& id, double maxCut, std::optional<Uuid> source) {
    const Track* found = nullptr;
    for (auto& t : s.project.tracks) if (t.id == id) found = &t;
    if (! found) return;
    const Track track = *found;
    const Project p = s.project;
    const Path folder = s.folder;
    Store* store = &s;
    s.busy = "Making room for the voice";
    s.changed();
    std::thread ([=] {
        struct Done { Uuid clip; Take take; double deepest; };
        std::vector<Done> done;
        bool silent = false;
        auto voice = voiceSignal (p, folder, source);
        float top = 0;
        for (float v : voice) top = std::max (top, std::abs (v));
        if (top <= 0.003f) silent = true;
        else {
            std::error_code ec;
            std::filesystem::create_directories (folder / "Audio", ec);
            for (auto& c : track.clips) {
                // A clip that is sped up or looped does not line up one-to-one with the voice.
                auto* take = c.take();
                if (! take || std::abs (c.speed() - 1) >= 0.001 || c.loop) continue;
                auto buf = AudioCache::shared().buffer (fileIn (folder, take->file));
                if (! buf) continue;
                const size_t n = (size_t) buf->frames();
                // The voice as this file hears it: sample i of the file plays at clip.start + (i/rate - offset).
                std::vector<float> along (n, 0.0f);
                const int64_t shift = (int64_t) std::llround ((c.start - c.offset) * kRate);
                for (size_t i = 0; i < n; ++i) {
                    const int64_t j = (int64_t) i + shift;
                    if (j >= 0 && j < (int64_t) voice.size()) along[i] = voice[(size_t) j];
                }
                auto made = EQDuck::process ({ buf->l, buf->r }, along, kRate, maxCut);
                if (made.deepest <= 0.5) continue;
                const std::string name = "carved-" + newId().substr (0, 8) + ".wav";
                try { WAV::write (folder / "Audio" / name, made.out); } catch (...) { continue; }
                Take t;
                t.file = "Audio/" + name;
                t.duration = (double) n / kRate;
                done.push_back ({ c.id, t, made.deepest });
            }
        }
        visage::runOnEventThread ([store, done, silent] {
            auto& st = *store;
            st.busy.clear();
            if (silent) { st.say ("No voice found to make room for. It looks on Voice-over tracks, and in the film's own sound when that is turned up.", true); return; }
            if (done.empty()) { st.say ("Nothing was changed: the voice and the music do not overlap, or the clips are looped or sped up.", true); return; }
            st.mutate ([&] (Project& q) {
                for (auto& d : done)
                    if (auto l = q.locateClip (d.clip)) {
                        auto& c = q.tracks[(size_t) l->first].clips[(size_t) l->second];
                        c.takes.push_back (d.take);
                        c.activeTake = (int) c.takes.size() - 1;
                    }
            });
            double deepest = 0;
            for (auto& d : done) deepest = std::max (deepest, d.deepest);
            st.say ("Made room for the voice in " + std::to_string (done.size()) + (done.size() == 1 ? " clip" : " clips") + ", up to "
                    + std::to_string ((int) std::lround (deepest)) + " dB where it speaks. It is a new take: switch takes to compare.");
        });
    }).detach();
}

} // namespace

void wireParts (Store& store) {
    using mixer::Hooks;
    Store* s = &store;
    Hooks::loudness = [s] { return s->engine().loudness(); };
    Hooks::resetLoudness = [s] { s->engine().resetLoudness(); };
    Hooks::measureMix = [] (Store& st, std::function<void (std::vector<Hooks::MixMeasure>, std::string)> done) {
        const Project p = st.project;
        const Path folder = st.folder;
        std::thread ([p, folder, done] {
            std::vector<Hooks::MixMeasure> rows;
            std::string problem;
            try {
                for (auto& m : Exporter::measure (p, resolverFor (folder))) rows.push_back ({ m.name, m.lufs, m.truePeak });
            } catch (const std::exception& e) { problem = e.what(); }
            visage::runOnEventThread ([done, rows, problem] { done (rows, problem); });
        }).detach();
    };
    Hooks::presetSlots = [] (const mixer::SoundPreset& preset) {
        if (auto* p = SoundPreset::named (preset.name)) return p->slots();
        return std::vector<PluginSlot> {};
    };
    Hooks::carveForVoice = [] (Store& st, const Uuid& id, double maxCut, std::optional<Uuid> source) { carveForVoice (st, id, maxCut, source); };
}

} // namespace mt
