// The windows plug-ins show their controls in (Plugins.swift PluginWindows). A VST3 puts its own editor (IPlugView)
// into a plain Win32 window owned by the main window; a built-in effect, or a plug-in without an editor of its own,
// gets a plain list of its parameters with a slider each (the Mac's AUGenericViewController). Closing a window
// keeps what was set: the plug-in states are captured and the session saved.
#pragma once
#include "Store.h"

namespace mt::PluginWindows {

/// Opens the window of the plug-in in `slot` (on a track or a bus), or brings it to the front if it is open.
void open (Store&, const Uuid& slot);
void close (const Uuid& slot);
void closeAll();
/// How many are open (for the self-checks and the command layer).
int count();

} // namespace mt::PluginWindows
