// The timeline's edits, with no interface code: a port of the timeline parts of Store.swift, Store+More.swift,
// Tools.swift and TrackOrder.swift. Everything goes through Store::mutate (one undo step) or live()/commit().
#pragma once

#include "Store.h"
#include "UI/Theme.h"

namespace mt::tl {

// MARK: - Sizes (DesignSystem.swift Metrics, MoreUI.swift Metrics.group / Metrics.master)

constexpr float headerW = Metrics::header;              // the track-name column
constexpr float side = Metrics::header + 1;             // the column and its hairline
constexpr float pinnedH = Metrics::ruler + Metrics::film + Metrics::scene;
constexpr float groupH = 34, masterH = 46, laneH = Metrics::lane, tailH = 44, addTrackH = 40;

// MARK: - Tools (Tools.swift)

/// Picks a tool (Store::tool, the Mac's list) by its key (v c m s r g f). False if the key names no tool.
bool setToolByKey (Store&, char key);
bool setTool (Store&, Tool);

/// A stretch of one track picked out with the marquee tool.
struct Marquee { Uuid track; double start = 0, end = 0; };

// MARK: - Rows

struct RowBox {
    enum class Kind { group, track, lane, master } kind = Kind::track;
    int track = -1;              // index into project.tracks (track and lane rows); valid until the next change
    Uuid id;                     // track id, or group id
    Uuid first;                  // a group row: its first track
    float y = 0, h = 0;          // from the top of the rows, below the pinned strip
    float bottom() const { return y + h; }
};

struct Layout {
    std::vector<RowBox> rows;     // every row incl. lanes, then the master row
    float rowsHeight = 0;         // the rows without the master
    float lanesHeight = 0;        // rows + master + the empty space below
    float headersHeight = 0;      // rows + master + the Add Track button
};
Layout layoutRows (const Store&);

/// A place between two rows where a dragged track can land (TrackOrder.swift TrackSlot).
struct TrackSlot { float y = 0; int index = 0; std::optional<Uuid> group; };
std::vector<TrackSlot> trackSlots (const Store&, bool unitHeights = false);

// MARK: - Selection

void select (Store&, Selection);
inline bool selected (const Store& s, Selection::Kind k, const Uuid& id) { return s.selection.kind == k && s.selection.id == id; }
std::optional<Uuid> selectedClip (const Store&);
std::optional<Uuid> selectedTrack (const Store&);

// MARK: - Scenes and the loop

void splitScene (Store&, double t);
void deleteScene (Store&, const Uuid&);
void setLoop (Store&, double start, double end);   // live: call commit() when the gesture ends
void clearLoop (Store&);
void loopSelection (Store&);

// MARK: - Tracks and clips

Uuid addTrack (Store&, TrackKind);
void deleteSelection (Store&);
void duplicateTrack (Store&, const Uuid&);
void duplicateClip (Store&);
void splitClip (Store&, std::optional<Uuid> target = {}, std::optional<double> at = {});
/// Cuts a clip at `t` and throws away its shorter side (the cut tool's right click).
void cutAway (Store&, const Uuid& clip, double t);
/// Clips on one track that now overlap the clip `id` get a crossfade the length of the overlap, keeping their curves.
void crossfadeOverlaps (const Uuid& clip, Project&);
void nudge (Store&, double direction);
bool crossfade (Store&, std::optional<Uuid> clip = {});
void setCrossfadeShape (Store&, const Uuid& a, const Uuid& b, FadeShape);
void removeCrossfade (Store&, const Uuid& a, const Uuid& b);
void put (const std::pair<Clip, Clip>& pair, Project&);
void toggleClipMute (Store&, const Uuid&);
void toggleTrack (Store&, const Uuid&, bool solo);
void deleteMarquee (Store&, const Marquee&);
void moveClipToTrack (Project&, const Uuid& clip, const Uuid& track);
void setActiveTake (Store&, const Uuid& clip, int index);
void editClip (Store&, const Uuid& clip, const std::function<void (Clip&)>&);
void editTrack (Store&, const Uuid& track, const std::function<void (Track&)>&);

// MARK: - Automation

void addKey (Store&, const Uuid& track, AutoParam, Keyframe);
void setKeyCurve (Store&, const Uuid& track, AutoParam, const Uuid& key, std::optional<std::string> curve);
/// Bends the stretch from `key` to the next point (nil = straight). `live` for a drag (commit() at its end).
void setKeyBend (Store&, const Uuid& track, AutoParam, const Uuid& key, std::optional<double> bend, bool live = false);
/// The bend that puts a stretch's middle `share` of the way from its first value to its second (0.03 to 0.97).
double bendFor (double share);
void deleteKey (Store&, const Uuid& track, AutoParam, const Uuid& key);
/// The value a track rests at when a parameter has no points (AutomationLane.resting).
double resting (const Track&, AutoParam);

// MARK: - Groups

std::optional<Uuid> setGroup (Store&, std::optional<std::string> name, const std::vector<Uuid>& ids);
void groupByKind (Store&);
void editGroup (Store&, const Uuid&, const std::function<void (TrackGroup&)>&, bool undoable = true);
void ungroup (Store&, const Uuid&);

// MARK: - Track order (TrackOrder.swift)

void moveTrack (Project&, const Uuid&, int beforeIndex, std::optional<Uuid> group);
void moveTrack (Store&, const Uuid&, const TrackSlot&);
std::optional<TrackSlot> trackStep (const Store&, const Uuid&, int direction);
bool canMoveTrack (const Store&, const Uuid&, int direction);
void moveTrack (Store&, const Uuid&, int direction);

// MARK: - Files

bool isAudioFile (const Path&);
Path videoFile (const Store&);
/// Copies an audio file into the session's Audio folder and places it on a track. Returns the new clip.
std::optional<Uuid> importAudio (Store&, const Path&, const Uuid& track, double start);

// MARK: - Snapping (ClipView.snap in TimelineView.swift)

/// Free in Slip or with Ctrl held (the Mac's Command), the time grid in Grid, and in Snap the nearest scene edge,
/// clip edge, zero or playhead within 7 points, held until the clip is clearly away from it.
struct Snapper {
    std::optional<double> snapped;
    std::vector<double> targets;
    void collect (const Store&, const std::optional<Uuid>& except);
    double snap (const Store&, double pps, double t, double length, bool free);
};

} // namespace mt::tl
