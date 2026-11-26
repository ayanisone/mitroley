// VST3 hosting. Until the Steinberg SDK is built in (MOMOLAY_VST3), slots with `vst3` set are reported as not
// installed and the chain runs without them, as the Mac does for an Audio Unit it cannot find.
#include "Vst3Host.h"

#ifndef MOMOLAY_VST3

namespace mt::Vst3 {
bool available() { return false; }
bool isInstalled (const std::string&) { return false; }
std::unique_ptr<Unit> make (const PluginSlot&, std::string* error) {
    if (error) *error = "VST3 plug-ins are not supported in this build";
    return nullptr;
}
std::vector<Plugins::Found> scan() { return {}; }
}

#endif
