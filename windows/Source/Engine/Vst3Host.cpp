// VST3 hosting through the Steinberg VST3 SDK (MIT): the SDK's own host helpers load the module, create the
// component and its controller and connect them; this file sets the plug-in up for 48 kHz stereo float, runs it
// inside a track or bus chain, and keeps its state in the slot's `winState`.
//
// winState is base64 of: "MVS3", then the component's state and the controller's state, each as a 32-bit
// little-endian length followed by the bytes the plug-in wrote.
#include "Vst3Host.h"

#ifndef MOMOLAY_VST3

namespace mt::Vst3 {
bool available() { return false; }
bool isInstalled (const std::string&) { return false; }
std::unique_ptr<Unit> make (const PluginSlot&, std::string* error, bool) {
    if (error) *error = "VST3 plug-ins are not supported in this build";
    return nullptr;
}
std::vector<Plugins::Found> scan() { return {}; }
}

#else

#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/hosting/processdata.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/gui/iplugview.h"
#include <cstring>
#include <mutex>
#include <atomic>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// The plug-in window's frame interface: its id is not defined in the SDK parts this build links.
namespace Steinberg { DEF_CLASS_IID (IPlugFrame) }

namespace mt::Vst3 {

namespace {

using namespace Steinberg;
using namespace Steinberg::Vst;
using VST3::Hosting::Module;
using VST3::Hosting::ClassInfo;

/// What the plug-ins see as their host.
class Host : public HostApplication {
public:
    tresult PLUGIN_API getName (String128 name) override { return StringConvert::convert ("momolay", name) ? kResultTrue : kInternalError; }
};

void ensureHost() {
    static Host* host = [] {
        auto* h = new Host();       // lives as long as the process: plug-ins may hold on to it
        PluginContextFactory::instance().setPluginContext (h);
        return h;
    }();
    (void) host;
}

/// Loaded modules stay loaded while anything might use them: unloading a plug-in's library under it crashes.
std::mutex modulesLock;
std::map<std::string, Module::Ptr>& modules() {
    static std::map<std::string, Module::Ptr> m;
    return m;
}

Module::Ptr load (const std::string& path, std::string& error) {
    std::lock_guard<std::mutex> g (modulesLock);
    auto& m = modules();
    if (auto it = m.find (path); it != m.end()) return it->second;
    auto module = Module::create (path, error);
    if (module) m[path] = module;
    return module;
}

bool isEffect (const ClassInfo& c) {
    if (c.category() != kVstAudioEffectClass) return false;
    for (auto& sub : c.subCategories()) if (sub == "Instrument") return false;
    return true;
}

std::pair<std::string, std::string> split (const std::string& ref) {
    auto at = ref.rfind ('#');
    if (at == std::string::npos) return { ref, {} };
    return { ref.substr (0, at), ref.substr (at + 1) };
}

// MARK: State

std::vector<uint8_t> streamBytes (MemoryStream& s) {
    int64 end = 0;
    s.tell (&end);
    return std::vector<uint8_t> ((const uint8_t*) s.getData(), (const uint8_t*) s.getData() + end);
}

void putU32 (std::vector<uint8_t>& o, uint32_t v) { for (int k = 0; k < 4; ++k) o.push_back ((uint8_t) (v >> (8 * k))); }

bool readPart (const std::vector<uint8_t>& d, size_t& at, std::vector<uint8_t>& out) {
    if (at + 4 > d.size()) return false;
    uint32_t n = 0;
    for (int k = 0; k < 4; ++k) n |= (uint32_t) d[at + (size_t) k] << (8 * k);
    at += 4;
    if (at + n > d.size()) return false;
    out.assign (d.begin() + (ptrdiff_t) at, d.begin() + (ptrdiff_t) (at + n));
    at += n;
    return true;
}

// MARK: Edits from the plug-in's own window

/// Takes the controller's edits (a knob turned in the plug-in's window) to the processor at its next block, and
/// resizes the window when the view asks to. Owned by the unit; the plug-in only borrows it.
class Bridge : public IComponentHandler, public IPlugFrame {
public:
    tresult PLUGIN_API queryInterface (const TUID iid, void** obj) override {
        QUERY_INTERFACE (iid, obj, FUnknown::iid, IComponentHandler)
        QUERY_INTERFACE (iid, obj, IComponentHandler::iid, IComponentHandler)
        QUERY_INTERFACE (iid, obj, IPlugFrame::iid, IPlugFrame)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }

    tresult PLUGIN_API beginEdit (ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit (ParamID id, ParamValue v) override {
        while (lock.test_and_set (std::memory_order_acquire)) {}
        pending.push_back ({ id, v });
        lock.clear (std::memory_order_release);
        return kResultOk;
    }
    tresult PLUGIN_API endEdit (ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent (int32) override { return kResultOk; }

    tresult PLUGIN_API resizeView (IPlugView* view, ViewRect* r) override {
        if (! view || ! r) return kInvalidArgument;
#ifdef _WIN32
        if (window) {
            RECT rc { 0, 0, r->getWidth(), r->getHeight() };
            HWND top = (HWND) window;
            AdjustWindowRectEx (&rc, (DWORD) GetWindowLongPtrW (top, GWL_STYLE), FALSE, (DWORD) GetWindowLongPtrW (top, GWL_EXSTYLE));
            SetWindowPos (top, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
#endif
        return view->onSize (r);
    }

    /// The audio thread: moves what was edited into the block's parameter changes. Never waits.
    void drain (ParameterChanges& into) {
        if (lock.test_and_set (std::memory_order_acquire)) return;
        for (auto& [id, v] : pending) {
            int32 index = 0;
            if (auto* q = into.addParameterData (id, index)) q->addPoint (0, v, index);
        }
        pending.clear();
        lock.clear (std::memory_order_release);
    }

    void* window = nullptr;
private:
    std::atomic_flag lock = ATOMIC_FLAG_INIT;
    std::vector<std::pair<ParamID, ParamValue>> pending;
};

// MARK: The unit

class Vst3Unit : public Unit {
public:
    ~Vst3Unit() override {
        closeEditor();
        if (controller) controller->setComponentHandler (nullptr);
        if (processor && active) processor->setProcessing (false);
        if (component && active) component->setActive (false);
        data.unprepare();
        processor = nullptr;
        controller = nullptr;
        component = nullptr;
        provider = nullptr;     // terminates and releases the plug-in
    }

    bool open (const Module::Ptr& m, const ClassInfo& info, bool offline, std::string& why) {
        module = m;
        ensureHost();
        provider = owned (new PlugProvider (module->getFactory(), info, true));
        if (! provider->initialize()) { why = "The plug-in would not start"; return false; }
        component = provider->getComponentPtr();
        controller = provider->getControllerPtr();
        if (! component) { why = "The plug-in would not start"; return false; }
        if (controller) controller->setComponentHandler (&bridge);
        processor = U::cast<IAudioProcessor> (component);
        if (! processor) { why = "The plug-in does not process audio"; return false; }
        if (processor->canProcessSampleSize (kSample32) != kResultTrue) { why = "The plug-in does not take 32-bit audio"; return false; }

        // Stereo in and out on the main buses; any side-chain or extra buses keep what they had and stay off.
        const int32 nIn = component->getBusCount (kAudio, kInput), nOut = component->getBusCount (kAudio, kOutput);
        if (nOut < 1) { why = "The plug-in has no audio output"; return false; }
        std::vector<SpeakerArrangement> ins ((size_t) nIn), outs ((size_t) nOut);
        for (int32 i = 0; i < nIn; ++i) { processor->getBusArrangement (kInput, i, ins[(size_t) i]); }
        for (int32 i = 0; i < nOut; ++i) { processor->getBusArrangement (kOutput, i, outs[(size_t) i]); }
        if (nIn > 0) ins[0] = SpeakerArr::kStereo;
        outs[0] = SpeakerArr::kStereo;
        processor->setBusArrangements (nIn > 0 ? ins.data() : nullptr, nIn, outs.data(), nOut);
        for (int32 i = 0; i < nIn; ++i) component->activateBus (kAudio, kInput, i, i == 0);
        for (int32 i = 0; i < nOut; ++i) component->activateBus (kAudio, kOutput, i, i == 0);
        for (int32 i = 0; i < component->getBusCount (kEvent, kInput); ++i) component->activateBus (kEvent, kInput, i, false);

        ProcessSetup setup { offline ? kOffline : kRealtime, kSample32, Plugins::maxBlock, kRate };
        if (processor->setupProcessing (setup) != kResultOk) { why = "The plug-in would not run at 48 kHz"; return false; }
        if (! data.prepare (*component, Plugins::maxBlock, kSample32)) { why = "Could not make room for the plug-in's audio"; return false; }
        data.inputParameterChanges = &inChanges;
        data.outputParameterChanges = &outChanges;
        data.inputEvents = &inEvents;
        data.outputEvents = &outEvents;
        context.sampleRate = kRate;
        context.tempo = 120;
        context.timeSigNumerator = 4;
        context.timeSigDenominator = 4;
        context.state = ProcessContext::kTempoValid | ProcessContext::kTimeSigValid;
        data.processContext = &context;
        inChannels = nIn > 0 ? data.inputs[0].numChannels : 0;
        outChannels = data.outputs[0].numChannels;
        return true;
    }

    /// Switches the plug-in on. After its state is set, before the first block.
    void start() {
        if (active) return;
        component->setActive (true);
        processor->setProcessing (true);
        active = true;
    }

    void configure (const PluginSlot& s) override { bypass = s.bypass; }

    void restore (const PluginSlot& s) override {
        bypass = s.bypass;
        if (! s.winState || s.winState->empty()) return;
        auto bytes = base64Decode (*s.winState);
        if (! bytes || bytes->size() < 4 || std::memcmp (bytes->data(), "MVS3", 4) != 0) return;
        size_t at = 4;
        std::vector<uint8_t> comp, ctrl;
        if (! readPart (*bytes, at, comp)) return;
        readPart (*bytes, at, ctrl);
        // The plug-in's own state, then the same handed to its controller, then the controller's own.
        if (! comp.empty()) {
            auto a = owned (new MemoryStream (comp.data(), (TSize) comp.size()));
            component->setState (a);
            if (controller) {
                auto b = owned (new MemoryStream (comp.data(), (TSize) comp.size()));
                controller->setComponentState (b);
            }
        }
        if (controller && ! ctrl.empty()) {
            auto c = owned (new MemoryStream (ctrl.data(), (TSize) ctrl.size()));
            controller->setState (c);
        }
    }

    std::string state() const override {
        std::vector<uint8_t> out { 'M', 'V', 'S', '3' };
        auto a = owned (new MemoryStream());
        std::vector<uint8_t> comp, ctrl;
        if (component && component->getState (a) == kResultOk) comp = streamBytes (*a);
        auto b = owned (new MemoryStream());
        if (controller && controller->getState (b) == kResultOk) ctrl = streamBytes (*b);
        putU32 (out, (uint32_t) comp.size());
        out.insert (out.end(), comp.begin(), comp.end());
        putU32 (out, (uint32_t) ctrl.size());
        out.insert (out.end(), ctrl.begin(), ctrl.end());
        return base64Encode (out.data(), out.size());
    }

    void reset() override {}

    void process (float* const* ch, int frames) override {
        if (! active || frames <= 0) return;
        data.numSamples = frames;
        if (inChannels > 0) {
            auto** in = data.inputs[0].channelBuffers32;
            for (int c = 0; c < inChannels; ++c) std::copy (ch[std::min (c, 1)], ch[std::min (c, 1)] + frames, in[c]);
            data.inputs[0].silenceFlags = 0;
        }
        for (int32 b = 1; b < data.numInputs; ++b)
            for (int32 c = 0; c < data.inputs[b].numChannels; ++c) std::fill (data.inputs[b].channelBuffers32[c], data.inputs[b].channelBuffers32[c] + frames, 0.0f);
        inChanges.clearQueue();
        outChanges.clearQueue();
        bridge.drain (inChanges);
        inEvents.clear();
        outEvents.clear();
        context.projectTimeSamples = position;
        if (processor->process (data) != kResultOk) return;
        position += frames;
        auto** out = data.outputs[0].channelBuffers32;
        if (outChannels >= 2) {
            std::copy (out[0], out[0] + frames, ch[0]);
            std::copy (out[1], out[1] + frames, ch[1]);
        } else if (outChannels == 1) {
            std::copy (out[0], out[0] + frames, ch[0]);
            std::copy (out[0], out[0] + frames, ch[1]);
        }
    }

    bool openEditor (void* parent, int& w, int& h) override {
#ifdef _WIN32
        if (! controller || ! parent) return false;
        closeEditor();
        IPlugView* v = controller->createView (ViewType::kEditor);
        if (! v) return false;
        view = owned (v);
        if (view->isPlatformTypeSupported (kPlatformTypeHWND) != kResultTrue) { view = nullptr; return false; }
        bridge.window = parent;
        view->setFrame (&bridge);
        if (view->attached (parent, kPlatformTypeHWND) != kResultOk) { view->setFrame (nullptr); view = nullptr; bridge.window = nullptr; return false; }
        ViewRect r;
        if (view->getSize (&r) == kResultOk) { w = r.getWidth(); h = r.getHeight(); }
        return true;
#else
        (void) parent; (void) w; (void) h;
        return false;
#endif
    }

    void closeEditor() override {
        if (! view) return;
        view->removed();
        view->setFrame (nullptr);
        view = nullptr;
        bridge.window = nullptr;
    }

private:
    Bridge bridge;      // declared first: the plug-in may hold it until it is let go below
    IPtr<IPlugView> view;
    Module::Ptr module;
    IPtr<PlugProvider> provider;
    IPtr<IComponent> component;
    IPtr<IEditController> controller;
    IPtr<IAudioProcessor> processor;
    HostProcessData data;
    ParameterChanges inChanges, outChanges;
    EventList inEvents, outEvents;
    ProcessContext context {};
    int inChannels = 0, outChannels = 0;
    int64 position = 0;
    bool active = false;
};

} // namespace

bool available() { return true; }

bool isInstalled (const std::string& ref) {
    auto path = split (ref).first;
    std::error_code ec;
    return ! path.empty() && std::filesystem::exists (pathFrom (path), ec);
}

std::unique_ptr<Unit> make (const PluginSlot& s, std::string* error, bool offline) {
    auto fail = [&] (const std::string& why) -> std::unique_ptr<Unit> { if (error) *error = why; return nullptr; };
    if (! s.vst3 || ! isInstalled (*s.vst3)) return fail ("Not installed on this computer");
    auto [path, uid] = split (*s.vst3);
    std::string why;
    auto module = load (path, why);
    if (! module) return fail (why.empty() ? "Could not load " + path : why);
    const ClassInfo* pick = nullptr;
    auto infos = module->getFactory().classInfos();
    for (auto& c : infos) if (isEffect (c) && (uid.empty() || c.ID().toString() == uid)) { pick = &c; break; }
    if (! pick) return fail ("No such effect in " + path);
    auto unit = std::make_unique<Vst3Unit>();
    if (! unit->open (module, *pick, offline, why)) return fail (why);
    unit->restore (s);
    unit->start();
    unit->type = s.type;
    return unit;
}

std::vector<Plugins::Found> scan() {
    std::vector<Plugins::Found> out;
    auto paths = Module::getModulePaths();
    std::sort (paths.begin(), paths.end());
    for (auto& path : paths) {
        // Loaded only to ask what is inside; let go again unless something already uses it.
        std::string why;
        Module::Ptr module;
        {
            std::lock_guard<std::mutex> g (modulesLock);
            if (auto it = modules().find (path); it != modules().end()) module = it->second;
        }
        if (! module) module = Module::create (path, why);
        if (! module) continue;
        for (auto& c : module->getFactory().classInfos()) {
            if (! isEffect (c)) continue;
            Plugins::Found f;
            f.name = c.name();
            f.maker = c.vendor().empty() ? module->getFactory().info().vendor() : c.vendor();
            f.path = path;
            f.uid = c.ID().toString();
            out.push_back (f);
        }
    }
    return out;
}

} // namespace mt::Vst3

#endif
