// The open session and everything the interface edits. A port of Store.swift's state.
// Every change goes through mutate() (one undo step) or live() (mid-gesture, no undo step; call commit() when the
// gesture ends). Views subscribe with listen() and read `project` directly, on the UI thread.
#pragma once

#include "Model/Model.h"
#include "Base/Settings.h"
#include "Engine/EngineAPI.h"

namespace mt {

struct Selection {
    enum class Kind { none, clip, track, scene, space, group } kind = Kind::none;
    Uuid id;
    bool operator== (const Selection&) const = default;
    static Selection none() { return {}; }
    static Selection of (Kind k, const Uuid& i) { return { k, i }; }
};

/// How clips behave when dragged, as in Pro Tools: free, pulled to nearby edges, or locked to the time grid.
enum class EditMode { slip, snap, grid };
enum class GridUnit { frame, frames5, tenth, quarter, half, second, beat };
std::string title (GridUnit);
/// The editing tools (Tools.swift), in the Mac's order.
enum class Tool { pointer, scissors, mute, solo, marquee, gain, fade };

struct Toast { std::string text; bool isError = false; double at = 0; };

class Store {
public:
    Store();
    ~Store();

    Project project = Project::starter();
    Path folder;
    Selection selection;

    double zoom = 1, vzoom = 1;
    Tool tool = Tool::pointer;
    EditMode editMode = EditMode::snap;
    GridUnit gridUnit = GridUnit::quarter;
    bool showSceneGrid = true, showTimeGrid = false;
    double gridStep() const;
    double rowHeight (const Track&) const;

    std::optional<Toast> toast;
    std::string busy;
    bool showExport = false, showSettings = false, showClaude = false;
    bool sideHidden = false;
    bool sideOpen() const { return showClaude || ! sideHidden; }
    void toggleSide();
    std::string dock;           // "mixer", "library" or empty
    bool browser = false;       // the library down the left side
    void toggleDock (const std::string& which);
    std::string theme = "ember";
    bool pictureOut = false;
    std::optional<double> loopPending;
    /// Playback loops at the loop range (or the whole film); only the film's own sound is heard (Player.loop, .filmOnly).
    /// Change them with setLoop / setFilmOnly, which tell the engine.
    bool loop = false, filmOnly = false;
    void setLoop (bool);
    void setFilmOnly (bool);
    /// What the engine renders to: stereo, or spatial (the transport's Stereo/Spatial pill, set_monitor). Change it
    /// with setMonitor, which tells the engine.
    MonitorMode monitor = MonitorMode::stereo;
    void setMonitor (MonitorMode);
    /// Session > Playhead Returns to Start on Stop (Player.returnOnStop): stopping puts the playhead back where play
    /// began. Kept in Settings as "returnOnStop"; change it with setReturnOnStop, which tells the engine.
    bool returnOnStop = false;
    void setReturnOnStop (bool);
    /// Session > Arrangement Background and Settings (Theme.Look.laneTint): how much the timeline's lanes are tinted
    /// with the theme's own dark, 0 (the picture shows through) to 1 (solid). Kept in Settings as "laneTint";
    /// the timeline reads it from there. The choices offered are Theme::tints().
    double arrangementTint() const;
    void setArrangementTint (double);

    // Tabs (Store.swift's tabs): the sessions kept open along the top of the window. One is shown at a time; the
    // others are saved on disk and opened again when their tab is picked. Remembered in Settings as "openTabs".
    std::vector<Path> tabs;
    bool isCurrent (const Path& tab) const;
    /// Puts the open session in the row if it is not there yet (Store.reset).
    void addCurrentTab();
    /// A tab's session moved (rename): it keeps its place in the row under the new folder.
    void replaceTab (const Path& from, const Path& to);
    void removeTab (const Path& tab);
    /// Each tab's own Claude conversations (Store.swift agentsByTab), kept by the agents (Commands/Agent.h), which set
    /// these: told just before the open session changes from one folder to another (open, new session), when a
    /// session moves under a new name (it keeps its conversations), and when a tab is closed (they go).
    std::function<void (const Path& from, const Path& to)> onSwitchSession;
    std::function<void (const Path& to)> onCarrySession;
    std::function<void (const Path& tab)> onCloseTab;
    /// debug_agents: which conversations the open session has (set by the agents).
    std::function<Json()> agentsReport;

    // Undo
    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }
    void undo();
    void redo();

    /// One undoable change.
    void mutate (const std::function<void (Project&)>& change, bool reloadAudio = true);
    /// A change in the middle of a gesture: no undo step yet. The first live() of a gesture remembers the state before it.
    void live (const std::function<void (Project&)>& change);
    /// Ends a gesture begun with live(): one undo step for the whole of it.
    void commit();

    void say (const std::string& text, bool error = false);

    // Sessions
    bool open (const Path& sessionFolder);
    /// Writes project.json, after taking the plug-ins' current settings into the project (capturePluginStates).
    bool save();
    void capturePluginStates();
    void newSession (const Path& sessionFolder);
    Path urlFor (const Take&) const;

    // Time stretch (Stretch.swift; Source/DSP/Stretch.cpp)
    /// The clip as it is now.
    std::optional<Clip> layoutClip (const Uuid&) const;
    /// Stretches a clip so that what it plays now lasts `length` seconds, at the same pitch, as a new take made on a
    /// worker thread. `before` is the clip as it was before a drag changed it (empty: as it is now). One undo puts
    /// everything back.
    void stretchClip (const Uuid&, double length, std::optional<Clip> before = std::nullopt, bool undoable = true);
    /// Puts a stretched clip back to the sound and length it had before. The stretched take stays in the list.
    void removeStretch (const Uuid&);
    /// Runs a function on the interface thread (set by the app). Unset: stretchClip renders on the calling thread.
    static inline std::function<void (std::function<void()>)> postToUi;

    // Playback (forwarded to the engine)
    Engine& engine() { return *engineImpl; }
    double playhead() const;
    void seek (double t);
    void togglePlay();

    Settings& settings() { return *prefs; }

    /// Called after every change, on the UI thread. Returns a token for unlisten().
    int listen (std::function<void()>);
    void unlisten (int token);
    /// Tells every listener that something changed (views call this after changing view-only state).
    void changed();

private:
    void projectChanged (bool reloadAudio);
    std::vector<Project> undoStack, redoStack;
    std::optional<Project> gestureStart;
    std::unique_ptr<Engine> engineImpl;
    std::unique_ptr<Settings> prefs;
    std::map<int, std::function<void()>> listeners;
    int nextToken = 1;
};

} // namespace mt
