// Revised cuts (Store+More.swift, Versions): Import Revised Cut makes a new session for the new cut next to this one,
// with every sound, keyframe and scene moved with its picture (DSP/Conform); the sessions of one film form a chain
// (previousVersion, nextVersion), and the A/B/C switch by the transport opens another cut at the matching moment.
// Also the shot finding when a video is opened (Store.importVideo): its cuts become the first scenes.
#pragma once
#include "UI/Look/Controls.h"
#include "UI/Look/Glass.h"

namespace mt::Versions {

/// The chain of cuts this session belongs to, oldest first (refreshVersions). Just this one when there is no chain.
std::vector<Path> list (const Store&);
/// Opens another cut of the same film at the matching moment; keeps playing if it was.
void switchTo (Store&, const Path&);
/// Compares a revised cut with this session's film and opens the new session made for it. Runs in the background.
void importRevision (Store&, const Path& video);
/// The same, on the calling thread (a command's worker): `onUi` runs the store's parts on the interface thread.
/// Returns what went wrong, or nothing; on success the new session is open.
std::string importRevisionNow (Store&, const Path& video, const std::function<void (const std::function<void()>&)>& onUi);
/// Asks for the revised cut with the system's dialog, then imports it.
void chooseRevision (Store&);
/// Finds the shots of the session's film and makes them its scenes, if it has none yet. Runs in the background.
void findShots (Store&);

} // namespace mt::Versions

namespace mt {

/// The A/B/C switch (MoreUI.swift VersionSwitch), on a small glass capsule. Shown only when there is a chain.
class VersionSwitch : public GlassPanel {
public:
    explicit VersionSwitch (Store&);
    ~VersionSwitch() override;
    bool wanted() const { return paths.size() > 1; }
    float idealWidth() const { return pill ? pill->idealWidth() + 8 : 0; }
    static constexpr float h = 34;
    void resized() override;
    std::function<void()> onChange;

private:
    void refresh();
    Store& store;
    int token = 0;
    Path folder;
    std::string chain;
    std::vector<Path> paths;
    std::unique_ptr<SegmentedPill> pill;
};

} // namespace mt
