// Connects the inspector's hooks (edits::Hooks) to the commands layer while the window's agents live.
#pragma once

namespace mt {
class Agents;
void connectInspectorHooks (Agents&);
void disconnectInspectorHooks();
}
