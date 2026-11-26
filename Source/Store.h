// The open session and everything the interface edits. A port of Store.swift's state.
// Every change goes through mutate() (one undo step) or live() (mid-gesture, no undo step; call commit() when the
// gesture ends). Views listen with addChangeListener and read `project` directly on the message thread.
#pragma once

#include <JuceHeader.h>
#include "Model/Model.h"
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
juce::String title (GridUnit);
enum class Tool { pointer, blade, marquee, fade, mute, draw };

struct Toast { juce::String text; bool isError = false; juce::uint32 at = 0; };

class Store : public juce::ChangeBroadcaster {
public:
    Store();
    ~Store() override;

    Project project = Project::starter();
    juce::File folder;
    Selection selection;

    double zoom = 1, vzoom = 1;
    Tool tool = Tool::pointer;
    EditMode editMode = EditMode::snap;
    GridUnit gridUnit = GridUnit::quarter;
    bool showSceneGrid = true, showTimeGrid = false;
    double gridStep() const;
    double rowHeight (const Track&) const;

    std::optional<Toast> toast;
    juce::String busy;
    bool showExport = false, showSettings = false, showClaude = false;
    bool sideHidden = false;
    bool sideOpen() const { return showClaude || ! sideHidden; }
    void toggleSide();
    juce::String dock;          // "mixer", "library" or empty
    bool browser = false;       // the library down the left side
    void toggleDock (const juce::String& which);
    juce::String theme = "ember";
    bool pictureOut = false;
    std::optional<double> loopPending;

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

    void say (const juce::String& text, bool error = false);

    // Sessions
    bool open (const juce::File& sessionFolder);
    bool save();
    void newSession (const juce::File& sessionFolder);
    juce::File urlFor (const Take&) const;

    // Playback (forwarded to the engine)
    Engine& engine() { return *engineImpl; }
    double playhead() const;
    void seek (double t);
    void togglePlay();

    /// Settings remembered between launches (the Mac keeps these in UserDefaults).
    juce::PropertiesFile& settings() { return *props; }

private:
    void changed (bool reloadAudio);
    std::vector<Project> undoStack, redoStack;
    std::optional<Project> gestureStart;
    std::unique_ptr<Engine> engineImpl;
    std::unique_ptr<juce::PropertiesFile> props;
    JUCE_DECLARE_NON_COPYABLE (Store)
};

} // namespace mt
