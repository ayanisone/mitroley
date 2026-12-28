// Effects on tracks and buses: the non-interface half of Plugins.swift and SoundPresets.swift.
// On the Mac a slot names an Audio Unit by its three codes. On Windows the same codes name a built-in rebuild of
// Apple's unit (the ones the sound presets use: hpas lpas pmeq lshf dist dely rvb2 nutp dcmp lmtr), with the same
// parameter numbers, ranges and meanings; a slot with `vst3` set is a VST3 plug-in (Vst3Host.cpp).
#pragma once

#include "Model/Model.h"
#include "DSP/Common.h"
#include <atomic>
#include <map>

namespace mt {

constexpr uint32_t kTypeEffect = 0x61756678;        // 'aufx'
constexpr uint32_t kTypeMusicEffect = 0x61756d66;   // 'aumf'
constexpr uint32_t kMakerApple = 0x6170706c;        // 'appl'

/// One effect in a chain. Two channels in place; `frames` is never more than Plugins::maxBlock.
class Unit {
public:
    virtual ~Unit() = default;
    virtual void process (float* const* ch, int frames) = 0;
    virtual void reset() {}
    /// Takes new settings from the slot (any thread but the audio thread). The audio thread picks them up at its next block.
    virtual void configure (const PluginSlot&) {}
    /// Takes the slot's whole saved state (Plugins.restore). For built-ins the same as configure; a VST3 reloads its state.
    virtual void restore (const PluginSlot& s) { configure (s); }
    /// The unit's own settings now, as they go in the slot's `winState` (base64). Empty if it has none.
    virtual std::string state() const { return {}; }
    /// The plug-in's own editor (a VST3's IPlugView), put into the native window `parent` (an HWND). Sets its size
    /// in pixels. False when it has none. The interface's thread only.
    virtual bool openEditor (void* /*parent*/, int& /*w*/, int& /*h*/) { return false; }
    virtual void closeEditor() {}
    std::atomic<bool> bypass { false };
    Uuid slot;
    uint32_t type = kTypeEffect, subtype = 0, manufacturer = 0;
    std::string vst3;
};

namespace Plugins {
    constexpr int maxBlock = 512;

    struct Param { int address; const char* name; float min, max, fallback; };
    /// The parameters of a built-in unit by Apple's numbers, or nullptr if the code is not one of them.
    const std::vector<Param>* params (uint32_t subtype);
    bool isBuiltIn (const PluginSlot&);
    /// A built-in, or a VST3 whose file is on this machine.
    bool isInstalled (const PluginSlot&);
    /// Loads the effect with its settings and bypass. nullptr if it is not on this machine.
    /// `offline`: the unit runs in an export, faster or slower than real time (VST3 plug-ins are told so).
    std::unique_ptr<Unit> make (const PluginSlot&, std::string* error = nullptr, bool offline = false);
    /// Gives a loaded unit the slot's settings again (Plugins.restore).
    void restore (const PluginSlot&, Unit&);
    /// The unit's current settings, base64, for the slot's `winState` (Plugins.state(of:)).
    std::string state (const Unit&);

    /// The settings of a built-in: its Windows state, else the sound preset it came from, else Apple's defaults.
    std::map<int, float> values (const PluginSlot&);
    /// A built-in's settings as saved in `winState`, base64 of {"params":{"0":520,"1":6},"unit":"lpas"}.
    std::string state (uint32_t subtype, const std::map<int, float>&);

    /// One VST3 effect found on this machine.
    struct Found { std::string name, maker, path, uid; bool musicEffect = false; };
    /// VST3 effects in the standard folders. Slow (it loads each module to ask): call it off the audio thread.
    std::vector<Found> installed();
    /// A slot for a VST3 found here.
    PluginSlot slotFor (const Found&);
}

/// A ready-made sound for a track: a short chain of the built-in effects, already set.
struct SoundPreset {
    struct Link { std::string code, name; std::map<int, float> set; };
    std::string name, about, group;
    std::vector<Link> chain;

    static const std::vector<SoundPreset>& all();
    static std::vector<std::string> groups();
    static const SoundPreset* named (const std::string&);
    /// The chain as plug-in slots, each already holding its settings.
    std::vector<PluginSlot> slots() const;
};

/// Puts a preset's chain on a track, in place of any preset already there; plug-ins added by hand are kept
/// (Store.applyPreset). nullptr takes the preset off.
void applyPreset (const SoundPreset*, Track&);
void applyPreset (const SoundPreset*, TrackGroup&);

} // namespace mt
