// VST3 hosting through the Steinberg VST3 SDK (MIT). Kept apart from Plugins.cpp so the built-in units build and
// run without the SDK; Plugins::make and Plugins::installed call through here for slots with `vst3` set.
#pragma once

#include "Plugins.h"

namespace mt::Vst3 {

/// True when this build can host VST3 plug-ins at all.
bool available();
/// `vst3` is "<path to .vst3>#<class id>" (the class id may be left out: the first audio effect in the module).
bool isInstalled (const std::string& vst3);
std::unique_ptr<Unit> make (const PluginSlot&, std::string* error, bool offline);
std::vector<Plugins::Found> scan();

} // namespace mt::Vst3
