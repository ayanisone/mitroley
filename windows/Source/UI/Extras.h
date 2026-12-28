// Extras.swift: the opening (the logo and a short chime), problem reports and the crash bar, and bringing a surround
// file in as one track per speaker.
//
// Crashes: a top-level unhandled-exception filter writes a plain-text report (what failed, where, the modules) to
// %APPDATA%\momolay\Reports. On the next launch a bar offers to show it. Nothing is ever sent anywhere.
#pragma once
#include "Store.h"
#include "UI/Look/Controls.h"

namespace mt::Extras {

// MARK: Problem reports

/// Installs the crash filter. Call once, first thing in main.
void installCrashHandler();
/// %APPDATA%\momolay\Reports
Path reportsFolder();
/// The newest report not looked at yet ("crashSeen" in the preferences), or empty.
Path latestReport (Store&);
/// Marks every report so far as seen.
void markSeen (Store&);

// MARK: The opening

/// The chord the app opens with, as a 16-bit stereo WAV at 48 kHz (Splash.chord).
std::vector<uint8_t> chord();
/// Plays %APPDATA%\momolay\opening.wav if there is one, else the chord. Asynchronous.
void chime();

/// The logo over the app as it is, for a moment: fades and grows in, then out (Splash). Ignores the mouse.
class Splash : public visage::Frame {
public:
    Splash();
    /// Starts it (once per run, not in self-tests); plays the chime when "startupSound" is on.
    void start (Store&);
    void draw (visage::Canvas&) override;
private:
    double began = -1;
};

/// The bar that appears when the last run ended in a crash (CrashBar): Show Report and Not Now.
class CrashBar : public visage::Frame, private visage::EventTimer {
public:
    explicit CrashBar (Store&);
    /// Looks for a report a moment after launch. True while the bar wants to be seen.
    bool check();
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void timerCallback() override { if (looked) stopTimer(); else check(); }
    static constexpr float kWidth = 560, kHeight = 50;
private:
    Store& store;
    PillButton show { "Show Report", true }, later { "Not Now" };
    Path report;
    double since = -1;
    bool looked = false;
};

// MARK: Speaker split

struct Speaker { std::string name; std::optional<Vec3> pos; };
/// Speaker names and room positions for the usual channel counts (SpeakerSplit.layout); none for others.
std::optional<std::vector<Speaker>> layout (int channels, bool adm);
/// The channel count of a WAV (or BWF/RF64-less WAVE) file, 0 if it is not one.
int wavChannels (const Path&);
/// Channels of any sound file: the WAV header when it is one, otherwise what FFmpeg reads.
int channelsOf (const Path&);
/// An "axml" or "chna" chunk near the start or the end: a Dolby Atmos (ADM) master.
bool isADM (const Path&);
/// Brings a many-channel file (a WAV read directly, anything else through Media::decodeChannels at 48 kHz) in as one track per speaker, in a bus named after the file, each track dry and placed
/// where its speaker is (Store.importSplit). Runs the splitting on a worker thread; `done` gets an error or "".
void importSplit (Store&, const Path& source, double at, std::function<void (std::string)> done = {});

} // namespace mt::Extras
