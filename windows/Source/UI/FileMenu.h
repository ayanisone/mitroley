// The File menu (FoleyApp.swift's CommandGroup(replacing: .newItem)), opened from the window's toolbar since this
// window has no menu bar, and its shortcuts with Command as Ctrl.
#pragma once
#include "Store.h"
#include <visage/ui.h>

namespace mt::FileMenu {

/// Opens the menu under a point of `from`.
void show (Store&, visage::Frame* from, visage::Point at);
/// Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S, Ctrl+I. True if the key was one of them.
bool key (Store&, const visage::KeyEvent&);

} // namespace mt::FileMenu
