// The symbols the interface uses, drawn as paths on a 24 by 24 grid like the symbol sets they stand in for
// (SF Symbols on the Mac).
#pragma once
#include "Look.h"

namespace mt {

enum class Icon {
    play, pause, backToStart, repeat, film, speaker, speakerSlash, chevronUpDown, chevronDown, popOut, xmark, question,
    pointer, scissors, marquee, fade, pencil, headphones, gain, plus, sidebarLeft, sidebarRight, sliders, sparkle, share,
    gear, cube, filmPlus
};

namespace Icons {
    /// Draws the symbol centred in the box, in one colour. weight thickens the strokes (1 = regular, 1.3 = semibold).
    void draw (visage::Canvas&, Icon, float x, float y, float w, float h, visage::Color, float weight = 1.0f);
}

} // namespace mt
