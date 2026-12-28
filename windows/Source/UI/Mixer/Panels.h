// The small panels the mixer opens beside a control (popovers on the Mac): the sidechain (Mixer.swift DuckPanel),
// the room panner (RoomPanel and PannerView.swift's PanPad), the bus's sound (SoundPresets.swift PresetList), a one-line
// question (Ask.text), and the master effects rack (MasterPanel.swift).
#pragma once

#include "MixerCommon.h"

namespace mt::mixer {

void openDuckPanel (Store&, visage::Frame* from, const Uuid& track);
void openRoomPanel (Store&, visage::Frame* from, const Uuid& track);
void openPresetList (Store&, visage::Frame* from, const Uuid& group);
/// "Type a Value…" on a fader: asks for a level in dB, between -48 and 12.
void typeLevel (Store&, visage::Frame* from, visage::Point at, double now, std::function<void (double)> set);
/// The menus a strip opens, the same in both styles: where a track is sent, its automation lanes, a bus's own menu,
/// and a fader's right-click (Type a Value, Reset).
void outputMenu (Store&, visage::Frame* from, visage::Point at, const Uuid& track);
void automationMenu (Store&, visage::Frame* from, visage::Point at, const Uuid& track);
void busMenu (Store&, visage::Frame* from, visage::Point at, const Uuid& group);
void faderMenu (Store&, visage::Frame* from, visage::Point at, std::function<double()> get, std::function<void (double)> set, const std::string& resetLabel);
/// The master bus: compressor, limiter, surround reverb, trims and loudness, each switched on or off and set here.
std::unique_ptr<visage::Frame> makeMasterPanel (Store&);

/// A panel that floats over the mixer: rounded, smoked glass, a hairline edge and a soft shadow.
class Panel : public visage::Frame {
public:
    float preferredWidth = 260, preferredHeight = 200;
    /// Set by whoever shows the panel: call it when the preferred size changes.
    std::function<void()> refit;
    void draw (visage::Canvas&) override;
};

/// The question panel behind Host::ask, and putting the typing caret in it once it is on screen.
std::unique_ptr<visage::Frame> makeAskPanel (const std::string& title, const std::string& info, const std::string& value, std::function<void (std::string)> answer);
void focusAskPanel (visage::Frame*);

} // namespace mt::mixer
