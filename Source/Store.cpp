#include "Store.h"

namespace mt {

juce::String title (GridUnit g) {
    switch (g) {
        case GridUnit::frame: return "1 frame"; case GridUnit::frames5: return "5 frames"; case GridUnit::tenth: return "0.1 second";
        case GridUnit::quarter: return juce::CharPointer_UTF8 ("\xc2\xbc second"); case GridUnit::half: return juce::CharPointer_UTF8 ("\xc2\xbd second");
        case GridUnit::second: return "1 second"; case GridUnit::beat: return "1 beat";
    }
    return {};
}

Store::Store() {
    juce::PropertiesFile::Options o;
    o.applicationName = "mitroley";
    o.filenameSuffix = ".settings";
    o.folderName = "mitroley";
    o.osxLibrarySubFolder = "Application Support";
    props = std::make_unique<juce::PropertiesFile> (o);

    auto& s = *props;
    editMode = (EditMode) s.getIntValue ("editMode", (int) EditMode::snap);
    gridUnit = (GridUnit) s.getIntValue ("gridUnit", (int) GridUnit::quarter);
    showSceneGrid = s.getBoolValue ("sceneGrid", true);
    showTimeGrid = s.getBoolValue ("timeGrid", false);
    sideHidden = s.getBoolValue ("sideHidden", false);
    dock = s.getValue ("dock", "mixer");
    browser = s.getBoolValue ("browser", false);
    theme = s.getValue ("theme", "ember");
    if (auto f = mixFormatFrom (s.getValue ("defaultMixFormat"))) project.mixFormat = *f;

    folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("mitroley").getChildFile ("Untitled");
    engineImpl = makeEngine();
    engineImpl->update (project, folder, true);
}

Store::~Store() {
    auto& s = *props;
    s.setValue ("editMode", (int) editMode);
    s.setValue ("gridUnit", (int) gridUnit);
    s.setValue ("sceneGrid", showSceneGrid);
    s.setValue ("timeGrid", showTimeGrid);
    s.setValue ("sideHidden", sideHidden);
    s.setValue ("dock", dock);
    s.setValue ("browser", browser);
    s.setValue ("theme", theme);
    s.saveIfNeeded();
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
    constexpr double standard = 64;   // Metrics.track
    return std::min (320.0, std::max (46.0, t.height.value_or (standard) * vzoom));
}

void Store::toggleSide() {
    if (sideOpen()) { showClaude = false; sideHidden = true; } else sideHidden = false;
    sendChangeMessage();
}

void Store::toggleDock (const juce::String& which) {
    dock = dock == which ? juce::String() : which;
    if (dock == "library" && browser) browser = false;
    sendChangeMessage();
}

void Store::undo() {
    if (undoStack.empty()) return;
    redoStack.push_back (project);
    project = undoStack.back();
    undoStack.pop_back();
    changed (true);
}

void Store::redo() {
    if (redoStack.empty()) return;
    undoStack.push_back (project);
    project = redoStack.back();
    redoStack.pop_back();
    changed (true);
}

void Store::mutate (const std::function<void (Project&)>& change, bool reloadAudio) {
    undoStack.push_back (gestureStart ? *gestureStart : project);
    gestureStart.reset();
    if (undoStack.size() > 200) undoStack.erase (undoStack.begin());
    redoStack.clear();
    change (project);
    changed (reloadAudio);
}

void Store::live (const std::function<void (Project&)>& change) {
    if (! gestureStart) gestureStart = project;
    change (project);
    engineImpl->update (project, folder, false);
    sendChangeMessage();
}

void Store::commit() {
    if (! gestureStart) return;
    undoStack.push_back (*gestureStart);
    gestureStart.reset();
    redoStack.clear();
    changed (true);
}

void Store::changed (bool reloadAudio) {
    engineImpl->update (project, folder, reloadAudio);
    save();
    sendChangeMessage();
}

void Store::say (const juce::String& text, bool error) {
    toast = Toast { text, error, juce::Time::getMillisecondCounter() };
    sendChangeMessage();
}

bool Store::open (const juce::File& f) {
    juce::String err;
    auto p = loadProject (f, &err);
    if (! p) { say (err, true); return false; }
    engineImpl->stop();
    project = *p;
    folder = f;
    undoStack.clear(); redoStack.clear(); gestureStart.reset();
    selection = {};
    props->setValue ("lastSession", f.getFullPathName());
    engineImpl->update (project, folder, true);
    sendChangeMessage();
    return true;
}

bool Store::save() {
    if (folder == juce::File()) return false;
    juce::String err;
    if (! saveProject (project, folder, &err)) { toast = Toast { err, true, juce::Time::getMillisecondCounter() }; return false; }
    return true;
}

void Store::newSession (const juce::File& f) {
    engineImpl->stop();
    project = Project::starter();
    if (auto fm = mixFormatFrom (props->getValue ("defaultMixFormat"))) project.mixFormat = *fm;
    project.name = f.getFileNameWithoutExtension();
    folder = f;
    undoStack.clear(); redoStack.clear(); gestureStart.reset();
    selection = {};
    save();
    engineImpl->update (project, folder, true);
    sendChangeMessage();
}

juce::File Store::urlFor (const Take& t) const {
    if (juce::File::isAbsolutePath (t.file)) return juce::File (t.file);
    return folder.getChildFile (t.file);
}

double Store::playhead() const { return engineImpl->time(); }
void Store::seek (double t) { engineImpl->seek (std::max (0.0, t)); sendChangeMessage(); }
void Store::togglePlay() {
    if (engineImpl->isPlaying()) engineImpl->stop(); else engineImpl->play (engineImpl->time());
    sendChangeMessage();
}

} // namespace mt
