#include "Store.h"

namespace mt {

std::string title (GridUnit g) {
    switch (g) {
        case GridUnit::frame: return "1 frame"; case GridUnit::frames5: return "5 frames"; case GridUnit::tenth: return "0.1 second";
        case GridUnit::quarter: return "\xc2\xbc second"; case GridUnit::half: return "\xc2\xbd second";
        case GridUnit::second: return "1 second"; case GridUnit::beat: return "1 beat";
    }
    return {};
}

Store::Store() {
    prefs = std::make_unique<Settings> (appDataFolder() / "settings.json");
    auto& s = *prefs;
    editMode = (EditMode) (int) s.number ("editMode", (int) EditMode::snap);
    gridUnit = (GridUnit) (int) s.number ("gridUnit", (int) GridUnit::quarter);
    showSceneGrid = s.flag ("sceneGrid", true);
    showTimeGrid = s.flag ("timeGrid", false);
    sideHidden = s.flag ("sideHidden", false);
    dock = s.string ("dock", "mixer");
    browser = s.flag ("browser", false);
    theme = s.string ("theme", "ember");
    if (auto f = mixFormatFrom (s.string ("defaultMixFormat"))) project.mixFormat = *f;
    returnOnStop = s.flag ("returnOnStop", false);
    for (auto& line : split (s.string ("openTabs"), '\n')) {
        std::error_code ec;
        if (! trim (line).empty() && std::filesystem::exists (pathFrom (line) / "project.json", ec)) tabs.push_back (pathFrom (line));
    }

    folder = documentsFolder() / "momolay" / "Untitled";
    engineImpl = makeEngine();
    engineImpl->update (project, folder, true);
    engineImpl->setReturnOnStop (returnOnStop);
}

Store::~Store() {
    auto& s = *prefs;
    s.set ("editMode", (int) editMode);
    s.set ("gridUnit", (int) gridUnit);
    s.set ("sceneGrid", showSceneGrid);
    s.set ("timeGrid", showTimeGrid);
    s.set ("sideHidden", sideHidden);
    s.set ("dock", dock);
    s.set ("browser", browser);
    s.set ("theme", theme);
    s.save();
    engineImpl->stop();
}

double Store::gridStep() const {
    switch (gridUnit) {
        case GridUnit::frame: return 1 / std::max (1.0, project.fps);
        case GridUnit::frames5: return 5 / std::max (1.0, project.fps);
        case GridUnit::tenth: return 0.1;
        case GridUnit::quarter: return 0.25;
        case GridUnit::half: return 0.5;
        case GridUnit::second: return 1;
        case GridUnit::beat: return 60.0 / (project.music && project.music->tempo ? *project.music->tempo : 120);
    }
    return 0.25;
}

double Store::rowHeight (const Track& t) const {
    constexpr double standard = 62;   // Metrics.track
    return std::min (320.0, std::max (46.0, t.height.value_or (standard) * vzoom));
}

void Store::toggleSide() {
    if (sideOpen()) { showClaude = false; sideHidden = true; } else sideHidden = false;
    changed();
}

void Store::toggleDock (const std::string& which) {
    dock = dock == which ? std::string() : which;
    if (dock == "library" && browser) browser = false;
    changed();
}

void Store::undo() {
    if (undoStack.empty()) return;
    redoStack.push_back (project);
    project = undoStack.back();
    undoStack.pop_back();
    projectChanged (true);
}

void Store::redo() {
    if (redoStack.empty()) return;
    undoStack.push_back (project);
    project = redoStack.back();
    redoStack.pop_back();
    projectChanged (true);
}

void Store::mutate (const std::function<void (Project&)>& change, bool reloadAudio) {
    undoStack.push_back (gestureStart ? *gestureStart : project);
    gestureStart.reset();
    if (undoStack.size() > 200) undoStack.erase (undoStack.begin());
    redoStack.clear();
    change (project);
    projectChanged (reloadAudio);
}

void Store::live (const std::function<void (Project&)>& change) {
    if (! gestureStart) gestureStart = project;
    change (project);
    engineImpl->update (project, folder, false);
    changed();
}

void Store::commit() {
    if (! gestureStart) return;
    undoStack.push_back (*gestureStart);
    gestureStart.reset();
    redoStack.clear();
    projectChanged (true);
}

void Store::projectChanged (bool reloadAudio) {
    engineImpl->update (project, folder, reloadAudio);
    save();
    changed();
}

void Store::say (const std::string& text, bool error) {
    toast = Toast { text, error, nowSeconds() };
    changed();
}

bool Store::open (const Path& f) {
    std::string err;
    auto p = loadProject (f, &err);
    if (! p) { say (err, true); return false; }
    engineImpl->stop();
    if (onSwitchSession) onSwitchSession (folder, f);
    project = *p;
    folder = f;
    undoStack.clear(); redoStack.clear(); gestureStart.reset();
    selection = {};
    prefs->set ("lastSession", utf8 (f));
    addCurrentTab();
    engineImpl->update (project, folder, true);
    changed();
    return true;
}

void Store::setLoop (bool on) {
    if (loop == on) return;
    loop = on;
    engineImpl->setLoop (on);
    changed();
}

void Store::setMonitor (MonitorMode m) {
    if (monitor == m) return;
    monitor = m;
    engineImpl->setMonitor (m);
    changed();
}

void Store::setFilmOnly (bool on) {
    if (filmOnly == on) return;
    filmOnly = on;
    engineImpl->setFilmOnly (on);
    changed();
}

void Store::setReturnOnStop (bool on) {
    returnOnStop = on;
    prefs->set ("returnOnStop", on);
    prefs->save();
    engineImpl->setReturnOnStop (on);
    changed();
}

double Store::arrangementTint() const { return std::clamp (prefs->number ("laneTint", 0), 0.0, 1.0); }

void Store::setArrangementTint (double v) {
    prefs->set ("laneTint", std::clamp (v, 0.0, 1.0));
    prefs->save();
    changed();
}

namespace {
bool samePlace (const Path& a, const Path& b) {
    std::error_code ec;
    return equalsIgnoringCase (utf8 (std::filesystem::absolute (a, ec).lexically_normal()), utf8 (std::filesystem::absolute (b, ec).lexically_normal()));
}
}

bool Store::isCurrent (const Path& tab) const { return ! folder.empty() && samePlace (tab, folder); }

static void keepTabs (Settings& s, const std::vector<Path>& tabs) {
    std::string joined;
    for (auto& t : tabs) { if (! joined.empty()) joined += '\n'; joined += utf8 (t); }
    s.set ("openTabs", joined);
    s.save();
}

void Store::addCurrentTab() {
    if (folder.empty()) return;
    for (auto& t : tabs) if (samePlace (t, folder)) return;
    std::error_code ec;
    tabs.push_back (std::filesystem::absolute (folder, ec));
    keepTabs (*prefs, tabs);
}

void Store::replaceTab (const Path& from, const Path& to) {
    for (auto& t : tabs) if (samePlace (t, from)) t = to;
    keepTabs (*prefs, tabs);
    if (onCarrySession) onCarrySession (to);
}

void Store::removeTab (const Path& tab) {
    std::erase_if (tabs, [&] (const Path& t) { return samePlace (t, tab); });
    keepTabs (*prefs, tabs);
    if (onCloseTab) onCloseTab (tab);
}

void Store::capturePluginStates() {
    const auto states = engineImpl->pluginStates();
    if (states.empty()) return;
    auto take = [&] (std::optional<std::vector<PluginSlot>>& slots) {
        if (! slots) return;
        for (auto& slot : *slots)
            if (auto it = states.find (slot.id); it != states.end() && slot.winState != it->second) slot.winState = it->second;
    };
    for (auto& t : project.tracks) take (t.plugins);
    if (project.groups) for (auto& g : *project.groups) take (g.plugins);
}

bool Store::save() {
    if (folder.empty()) return false;
    capturePluginStates();
    std::string err;
    if (! saveProject (project, folder, &err)) { toast = Toast { err, true, nowSeconds() }; return false; }
    return true;
}

void Store::newSession (const Path& f) {
    engineImpl->stop();
    project = Project::starter();
    if (auto fm = mixFormatFrom (prefs->string ("defaultMixFormat"))) project.mixFormat = *fm;
    project.name = utf8 (f.stem());
    if (onSwitchSession) onSwitchSession (folder, f);
    folder = f;
    undoStack.clear(); redoStack.clear(); gestureStart.reset();
    selection = {};
    save();
    addCurrentTab();
    engineImpl->update (project, folder, true);
    changed();
}

Path Store::urlFor (const Take& t) const {
    if (isAbsolute (t.file)) return pathFrom (t.file);
    return folder / pathFrom (t.file);
}

double Store::playhead() const { return engineImpl->time(); }
void Store::seek (double t) { engineImpl->seek (std::max (0.0, t)); changed(); }
void Store::togglePlay() {
    if (engineImpl->isPlaying()) engineImpl->stop(); else engineImpl->play (engineImpl->time());
    changed();
}

int Store::listen (std::function<void()> f) { listeners[nextToken] = std::move (f); return nextToken++; }
void Store::unlisten (int token) { listeners.erase (token); }
void Store::changed() {
    auto copy = listeners;   // a listener may unlisten while being told
    for (auto& [token, f] : copy) if (f) f();
}

} // namespace mt
