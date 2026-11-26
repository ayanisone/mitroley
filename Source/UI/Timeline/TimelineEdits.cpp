// The timeline's edits: a port of the timeline parts of Store.swift, Store+More.swift, Tools.swift and TrackOrder.swift.
#include "TimelineEdits.h"
#include "Media/Media.h"
#include <limits>

namespace mt::tl {

// MARK: - Tools

namespace {
// The shared Store's Tool list is not the Mac's yet (it has blade and draw, and no solo or gain). These read and set
// whichever list it has, so the timeline keeps working when it changes to the Mac's.
template <typename T> ToolKind mapTool (T t) {
    if constexpr (requires { T::scissors; }) if (t == T::scissors) return ToolKind::scissors;
    if constexpr (requires { T::blade; }) if (t == T::blade) return ToolKind::scissors;
    if constexpr (requires { T::mute; }) if (t == T::mute) return ToolKind::mute;
    if constexpr (requires { T::solo; }) if (t == T::solo) return ToolKind::solo;
    if constexpr (requires { T::marquee; }) if (t == T::marquee) return ToolKind::marquee;
    if constexpr (requires { T::gain; }) if (t == T::gain) return ToolKind::gain;
    if constexpr (requires { T::fade; }) if (t == T::fade) return ToolKind::fade;
    return ToolKind::pointer;
}
template <typename T> bool pickTool (T& tool, ToolKind k) {
    switch (k) {
        case ToolKind::pointer: tool = T::pointer; return true;
        case ToolKind::scissors:
            if constexpr (requires { T::scissors; }) { tool = T::scissors; return true; }
            else if constexpr (requires { T::blade; }) { tool = T::blade; return true; }
            else return false;
        case ToolKind::mute: if constexpr (requires { T::mute; }) { tool = T::mute; return true; } else return false;
        case ToolKind::solo: if constexpr (requires { T::solo; }) { tool = T::solo; return true; } else return false;
        case ToolKind::marquee: if constexpr (requires { T::marquee; }) { tool = T::marquee; return true; } else return false;
        case ToolKind::gain: if constexpr (requires { T::gain; }) { tool = T::gain; return true; } else return false;
        case ToolKind::fade: if constexpr (requires { T::fade; }) { tool = T::fade; return true; } else return false;
    }
    return false;
}
}

ToolKind currentTool (const Store& s) { return mapTool (s.tool); }

bool setTool (Store& s, ToolKind k) {
    auto before = s.tool;
    if (! pickTool (s.tool, k)) return false;
    if (s.tool != before) s.changed();
    return true;
}

bool setToolByKey (Store& s, char key) {
    switch (key) {
        case 'v': return setTool (s, ToolKind::pointer);
        case 'c': return setTool (s, ToolKind::scissors);
        case 'm': return setTool (s, ToolKind::mute);
        case 's': return setTool (s, ToolKind::solo);
        case 'r': return setTool (s, ToolKind::marquee);
        case 'g': return setTool (s, ToolKind::gain);
        case 'f': return setTool (s, ToolKind::fade);
        default: return false;
    }
}

// MARK: - Rows

Layout layoutRows (const Store& s) {
    Layout out;
    float y = 0;
    const auto& p = s.project;
    for (auto& row : p.rows()) {
        RowBox b;
        if (row.isGroup) {
            b.kind = RowBox::Kind::group; b.id = row.group->id; b.first = row.first; b.y = y; b.h = groupH;
            out.rows.push_back (b);
            y += groupH;
            continue;
        }
        b.kind = RowBox::Kind::track;
        b.track = p.trackIndex (row.track->id);
        b.id = row.track->id;
        b.y = y; b.h = (float) s.rowHeight (*row.track);
        out.rows.push_back (b);
        y += b.h;
        if (row.track->lane) {
            RowBox l = b;
            l.kind = RowBox::Kind::lane; l.y = y; l.h = laneH;
            out.rows.push_back (l);
            y += laneH;
        }
    }
    out.rowsHeight = y;
    RowBox m; m.kind = RowBox::Kind::master; m.y = y; m.h = masterH;
    out.rows.push_back (m);
    out.lanesHeight = y + masterH + tailH;
    out.headersHeight = y + masterH + addTrackH;
    return out;
}

std::vector<TrackSlot> trackSlots (const Store& s, bool unit) {
    const auto& p = s.project;
    auto list = p.rows();
    auto groupOf = [] (const TimelineRow& r) -> std::optional<Uuid> {
        if (r.isGroup) return r.group->collapsed ? std::optional<Uuid>() : std::optional<Uuid> (r.group->id);
        return r.track->groupID;
    };
    auto height = [&] (const TimelineRow& r) -> float {
        if (unit) return 1;
        if (r.isGroup) return groupH;
        return (float) s.rowHeight (*r.track) + (r.track->lane ? laneH : 0);
    };
    std::vector<TrackSlot> out;
    float y = 0;
    for (size_t k = 0; k <= list.size(); ++k) {
        const TimelineRow* below = k < list.size() ? &list[k] : nullptr;
        const TimelineRow* above = k > 0 ? &list[k - 1] : nullptr;
        int index = (int) p.tracks.size();
        std::optional<Uuid> group;
        if (below) {
            if (below->isGroup) { int i = p.trackIndex (below->first); index = i >= 0 ? i : (int) p.tracks.size(); }
            else {
                int i = p.trackIndex (below->track->id);
                index = i >= 0 ? i : (int) p.tracks.size();
                if (auto g = below->track->groupID; g && above && groupOf (*above) == g) group = g;
            }
        }
        out.push_back ({ y, index, group });
        if (below) y += height (*below);
    }
    return out;
}

// MARK: - Selection

void select (Store& s, Selection sel) {
    if (s.selection == sel) return;
    s.selection = sel;
    s.changed();
}
std::optional<Uuid> selectedClip (const Store& s) {
    if (s.selection.kind == Selection::Kind::clip && s.project.locateClip (s.selection.id)) return s.selection.id;
    return {};
}
std::optional<Uuid> selectedTrack (const Store& s) {
    if (s.selection.kind == Selection::Kind::track && s.project.trackIndex (s.selection.id) >= 0) return s.selection.id;
    return {};
}

// MARK: - Scenes

void splitScene (Store& s, double t) {
    auto& scenes = s.project.scenes;
    int i = -1;
    for (size_t k = 0; k < scenes.size(); ++k)
        if (t > scenes[k].start + 0.05 && t < scenes[k].end - 0.05) { i = (int) k; break; }
    if (i < 0) {
        if (scenes.empty())
            s.mutate ([t] (Project& p) {
                SceneRegion a; a.start = 0; a.end = t; a.name = "Scene 1";
                SceneRegion b; b.start = t; b.end = p.duration; b.name = "Scene 2";
                p.scenes = { a, b };
            });
        return;
    }
    s.mutate ([i, t] (Project& p) {
        auto second = p.scenes[(size_t) i];
        second.id = newId();
        second.raw = Json();
        second.start = t;
        second.name = p.scenes[(size_t) i].name + " b";
        p.scenes[(size_t) i].end = t;
        p.scenes.insert (p.scenes.begin() + i + 1, second);
    });
}

void deleteScene (Store& s, const Uuid& id) {
    s.mutate ([id] (Project& p) {
        auto sorted = p.scenes;
        std::stable_sort (sorted.begin(), sorted.end(), [] (auto& a, auto& b) { return a.start < b.start; });
        int i = -1;
        for (size_t k = 0; k < sorted.size(); ++k) if (sorted[k].id == id) i = (int) k;
        if (i < 0) return;
        if (i > 0) sorted[(size_t) i - 1].end = sorted[(size_t) i].end;
        else if (sorted.size() > 1) sorted[1].start = sorted[0].start;
        sorted.erase (sorted.begin() + i);
        p.scenes = sorted;
    });
    select (s, Selection::none());
}

// MARK: - Loop

bool& looping() { static bool on = false; return on; }

void setLoop (Store& s, double start, double end) {
    s.live ([=] (Project& p) { p.loopStart = std::max (0.0, start); p.loopEnd = std::min (p.duration, end); });
    if (end - start > 0.05) looping() = true;
}
void clearLoop (Store& s) {
    s.live ([] (Project& p) { p.loopStart.reset(); p.loopEnd.reset(); });
    s.commit();
    looping() = false;
}
void loopSelection (Store& s) {
    const auto& p = s.project;
    auto loopScene = [&] (const SceneRegion* sc) { if (sc) { setLoop (s, sc->start, sc->end); s.commit(); } };
    switch (s.selection.kind) {
        case Selection::Kind::clip:
            if (auto l = p.locateClip (s.selection.id)) {
                auto& c = p.tracks[(size_t) l->first].clips[(size_t) l->second];
                setLoop (s, c.start, c.end()); s.commit();
            }
            break;
        case Selection::Kind::scene:
            for (auto& sc : p.scenes) if (sc.id == s.selection.id) { loopScene (&sc); break; }
            break;
        default:
            loopScene (p.sceneAt (s.playhead()));
    }
}

// MARK: - Tracks and clips

Uuid addTrack (Store& s, TrackKind kind) {
    Track t;
    t.name = title (kind);
    t.kind = kind;
    t.spatial = kind == TrackKind::foley || kind == TrackKind::fx;
    if (kind == TrackKind::music || kind == TrackKind::dialogue) t.spaceMode = SpaceMode::dry;
    s.mutate ([t] (Project& p) { p.tracks.push_back (t); });
    return t.id;
}

void deleteSelection (Store& s) {
    auto id = s.selection.id;
    switch (s.selection.kind) {
        case Selection::Kind::clip:
            s.mutate ([id] (Project& p) { if (auto l = p.locateClip (id)) { auto& v = p.tracks[(size_t) l->first].clips; v.erase (v.begin() + l->second); } });
            break;
        case Selection::Kind::track:
            s.mutate ([id] (Project& p) {
                p.tracks.erase (std::remove_if (p.tracks.begin(), p.tracks.end(), [&] (auto& t) { return t.id == id; }), p.tracks.end());
                p.tidyGroups();
            });
            break;
        case Selection::Kind::scene: deleteScene (s, id); return;
        case Selection::Kind::space:
            s.mutate ([id] (Project& p) {
                p.spaces.erase (std::remove_if (p.spaces.begin(), p.spaces.end(), [&] (auto& x) { return x.id == id; }), p.spaces.end());
                for (auto& sc : p.scenes) if (sc.spaceID == id) sc.spaceID.reset();
                for (auto& t : p.tracks) if (t.fixedSpace == id) t.fixedSpace.reset();
            });
            break;
        case Selection::Kind::group: ungroup (s, id); return;
        case Selection::Kind::none: return;
    }
    select (s, Selection::none());
}

void duplicateTrack (Store& s, const Uuid& id) {
    int i = s.project.trackIndex (id);
    if (i < 0) return;
    auto copy = s.project.tracks[(size_t) i];
    copy.id = newId();
    copy.name = s.project.tracks[(size_t) i].name + " copy";
    copy.solo = false;
    for (auto& c : copy.clips) { c.id = newId(); c.pending = 0; }
    if (copy.plugins) for (auto& pl : *copy.plugins) pl.id = newId();
    s.mutate ([copy, i] (Project& p) { p.tracks.insert (p.tracks.begin() + i + 1, copy); });
    select (s, Selection::of (Selection::Kind::track, copy.id));
}

void duplicateClip (Store& s) {
    auto id = selectedClip (s);
    if (! id) return;
    auto l = *s.project.locateClip (*id);
    auto copy = s.project.tracks[(size_t) l.first].clips[(size_t) l.second];
    copy.id = newId();
    copy.start = std::min (std::max (0.0, s.project.duration - 0.05), copy.end());
    copy.pending = 0;
    s.mutate ([copy, l] (Project& p) { p.tracks[(size_t) l.first].clips.push_back (copy); });
    select (s, Selection::of (Selection::Kind::clip, copy.id));
}

void splitClip (Store& s, std::optional<Uuid> target, std::optional<double> at) {
    double t = at.value_or (s.playhead());
    auto id = target;
    if (! id && s.selection.kind == Selection::Kind::clip) id = s.selection.id;
    if (! id) return;
    auto l = s.project.locateClip (*id);
    if (! l) return;
    auto c = s.project.tracks[(size_t) l->first].clips[(size_t) l->second];
    if (! (t > c.start + 0.02 && t < c.end() - 0.02)) { s.say ("Put the playhead inside the clip to split it."); return; }
    auto first = c, second = c;
    first.duration = t - c.start;
    first.fadeOut = std::min (c.fadeOut, 0.01);
    second.id = newId();
    second.start = t;
    second.duration = c.end() - t;
    second.offset = c.offset + (t - c.start) * c.speed();
    if (c.loop) if (auto* tk = c.take(); tk && tk->duration > 0) second.offset = std::fmod (second.offset, tk->duration);
    second.fadeIn = std::min (c.fadeIn, 0.01);
    auto where = *l;
    s.mutate ([=] (Project& p) {
        p.tracks[(size_t) where.first].clips[(size_t) where.second] = first;
        p.tracks[(size_t) where.first].clips.push_back (second);
    });
    select (s, Selection::of (Selection::Kind::clip, second.id));
}

void nudge (Store& s, double direction) {
    auto id = selectedClip (s);
    if (! id) return;
    double step = s.editMode == EditMode::slip ? 1 / std::max (1.0, s.project.fps) : s.gridStep();
    auto clipId = *id;
    s.mutate ([=] (Project& p) {
        if (auto l = p.locateClip (clipId)) {
            auto& c = p.tracks[(size_t) l->first].clips[(size_t) l->second];
            c.start = std::max (0.0, c.start + direction * step);
        }
    });
}

void put (const std::pair<Clip, Clip>& pair, Project& p) {
    if (auto l = p.locateClip (pair.first.id)) p.tracks[(size_t) l->first].clips[(size_t) l->second] = pair.first;
    if (auto l = p.locateClip (pair.second.id)) p.tracks[(size_t) l->first].clips[(size_t) l->second] = pair.second;
}

bool crossfade (Store& s, std::optional<Uuid> clip) {
    auto id = clip;
    if (! id && s.selection.kind == Selection::Kind::clip) id = s.selection.id;
    std::optional<Crossfade> x;
    if (id) if (auto l = s.project.locateClip (*id)) x = s.project.tracks[(size_t) l->first].crossfadePartner (*id);
    if (! x) { s.say ("Select a clip that touches or overlaps another clip on its track, then crossfade."); return false; }
    double target = x->length() > 0.01 ? x->length() : 0.1;
    auto fit = x->fitted (target, x->centre());
    if (! fit) { s.say ("Neither clip has spare audio to overlap. Trim one back, then crossfade."); return false; }
    auto pair = x->applied (fit->first, fit->second, FadeShape::equalPower);
    s.mutate ([pair] (Project& p) { put (pair, p); });
    return true;
}

static std::optional<Crossfade> crossfadePair (const Project& p, const Uuid& a, const Uuid& b) {
    auto la = p.locateClip (a), lb = p.locateClip (b);
    if (! la || ! lb || la->first != lb->first) return {};
    Crossfade x { p.tracks[(size_t) la->first].clips[(size_t) la->second], p.tracks[(size_t) lb->first].clips[(size_t) lb->second] };
    if (x.b.start > x.a.start && x.b.start < x.a.end() && x.a.end() < x.b.end()) return x;
    return {};
}

void setCrossfadeShape (Store& s, const Uuid& a, const Uuid& b, FadeShape shape) {
    s.mutate ([=] (Project& p) {
        if (auto l = p.locateClip (a)) p.tracks[(size_t) l->first].clips[(size_t) l->second].fadeOutShape = shape;
        if (auto l = p.locateClip (b)) p.tracks[(size_t) l->first].clips[(size_t) l->second].fadeInShape = shape;
    });
}

void removeCrossfade (Store& s, const Uuid& a, const Uuid& b) {
    auto x = crossfadePair (s.project, a, b);
    if (! x) return;
    auto first = x->a, second = x->b;
    double m = x->centre();
    first.duration = m - first.start;
    second.setStart (m);
    first.fadeOut = 0.01;
    second.fadeIn = 0.01;
    s.mutate ([first, second] (Project& p) { put ({ first, second }, p); });
}

void toggleClipMute (Store& s, const Uuid& id) {
    s.mutate ([id] (Project& p) {
        if (auto l = p.locateClip (id)) {
            auto& c = p.tracks[(size_t) l->first].clips[(size_t) l->second];
            if (c.muted.value_or (false)) c.muted.reset(); else c.muted = true;
        }
    });
}

void toggleTrack (Store& s, const Uuid& id, bool solo) {
    s.mutate ([=] (Project& p) {
        int i = p.trackIndex (id);
        if (i < 0) return;
        auto& t = p.tracks[(size_t) i];
        if (solo) t.solo = ! t.solo; else t.mute = ! t.mute;
    });
}

void deleteMarquee (Store& s, const Marquee& m) {
    int i = s.project.trackIndex (m.track);
    if (i < 0) return;
    double a = std::min (m.start, m.end), b = std::max (m.start, m.end);
    s.mutate ([=] (Project& p) { p.tracks[(size_t) i].remove (a, b); });
    select (s, Selection::of (Selection::Kind::track, m.track));
}

void moveClipToTrack (Project& p, const Uuid& clip, const Uuid& track) {
    auto l = p.locateClip (clip);
    int d = p.trackIndex (track);
    if (! l || d < 0 || d == l->first) return;
    auto& from = p.tracks[(size_t) l->first].clips;
    auto c = from[(size_t) l->second];
    from.erase (from.begin() + l->second);
    p.tracks[(size_t) d].clips.push_back (c);
}

void setActiveTake (Store& s, const Uuid& clip, int index) {
    s.mutate ([=] (Project& p) { if (auto l = p.locateClip (clip)) p.tracks[(size_t) l->first].clips[(size_t) l->second].activeTake = index; });
}

void editClip (Store& s, const Uuid& id, const std::function<void (Clip&)>& change) {
    s.mutate ([&] (Project& p) { if (auto l = p.locateClip (id)) change (p.tracks[(size_t) l->first].clips[(size_t) l->second]); });
}

void editTrack (Store& s, const Uuid& id, const std::function<void (Track&)>& change) {
    s.mutate ([&] (Project& p) { if (int i = p.trackIndex (id); i >= 0) change (p.tracks[(size_t) i]); });
}

// MARK: - Automation

static void sortKeys (std::vector<Keyframe>& list) {
    std::stable_sort (list.begin(), list.end(), [] (auto& a, auto& b) { return a.time < b.time; });
}

void addKey (Store& s, const Uuid& track, AutoParam param, Keyframe k) {
    s.mutate ([&] (Project& p) {
        int i = p.trackIndex (track);
        if (i < 0) return;
        auto list = p.tracks[(size_t) i].keys (param);
        list.push_back (k);
        sortKeys (list);
        p.tracks[(size_t) i].automation[toString (param)] = list;
    });
}

void setKeyCurve (Store& s, const Uuid& track, AutoParam param, const Uuid& key, std::optional<std::string> curve) {
    s.mutate ([&] (Project& p) {
        int i = p.trackIndex (track);
        if (i < 0) return;
        auto list = p.tracks[(size_t) i].keys (param);
        for (auto& k : list) if (k.id == key) k.curve = curve;
        p.tracks[(size_t) i].automation[toString (param)] = list;
    });
}

void deleteKey (Store& s, const Uuid& track, AutoParam param, const Uuid& key) {
    s.mutate ([&] (Project& p) {
        int i = p.trackIndex (track);
        if (i < 0) return;
        auto list = p.tracks[(size_t) i].keys (param);
        list.erase (std::remove_if (list.begin(), list.end(), [&] (auto& k) { return k.id == key; }), list.end());
        if (list.empty()) p.tracks[(size_t) i].automation.erase (toString (param));
        else p.tracks[(size_t) i].automation[toString (param)] = list;
    });
}

double resting (const Track& t, AutoParam p) {
    switch (p) {
        case AutoParam::volume: return 0;
        case AutoParam::highCut: return t.highCut;
        case AutoParam::lowCut: return t.lowCut;
        case AutoParam::send: return t.send;
        case AutoParam::x: return t.spatial ? t.position.x : t.pan;
        case AutoParam::y: return t.position.y;
        case AutoParam::z: return t.position.z;
    }
    return 0;
}

// MARK: - Groups

std::optional<Uuid> setGroup (Store& s, std::optional<std::string> name, const std::vector<Uuid>& ids) {
    std::optional<Uuid> gid;
    s.mutate ([&] (Project& p) {
        if (name && ! trim (*name).empty()) {
            auto groups = p.groups.value_or (std::vector<TrackGroup>());
            for (auto& g : groups) if (equalsIgnoringCase (g.name, *name)) { gid = g.id; break; }
            if (! gid) { TrackGroup g; g.name = *name; groups.push_back (g); gid = g.id; }
            p.groups = groups;
        }
        for (auto& t : p.tracks) if (std::find (ids.begin(), ids.end(), t.id) != ids.end()) t.groupID = gid;
        p.tidyGroups();
    });
    return gid;
}

void groupByKind (Store& s) {
    s.mutate ([] (Project& p) {
        auto groups = p.groups.value_or (std::vector<TrackGroup>());
        auto id = [&] (const std::string& name) {
            for (auto& g : groups) if (g.name == name) return g.id;
            TrackGroup g; g.name = name; groups.push_back (g); return g.id;
        };
        for (auto& t : p.tracks) {
            if (t.groupID) continue;
            switch (t.kind) {
                case TrackKind::foley: case TrackKind::fx: t.groupID = id ("SFX"); break;
                case TrackKind::ambience: t.groupID = id ("Ambience"); break;
                case TrackKind::music: t.groupID = id ("Music"); break;
                case TrackKind::dialogue: t.groupID = id ("Voice"); break;
            }
        }
        p.groups = groups;
        p.tidyGroups();
    });
}

void editGroup (Store& s, const Uuid& id, const std::function<void (TrackGroup&)>& change, bool undoable) {
    auto work = [id, change] (Project& p) {
        if (! p.groups) return;
        for (auto& g : *p.groups) if (g.id == id) { change (g); return; }
    };
    if (undoable) s.mutate (work); else s.live (work);
}

void ungroup (Store& s, const Uuid& id) {
    s.mutate ([id] (Project& p) {
        for (auto& t : p.tracks) if (t.groupID == id) t.groupID.reset();
        p.tidyGroups();
    });
    select (s, Selection::none());
}

// MARK: - Track order

static std::vector<std::string> trackOrder (const Project& p) {
    std::vector<std::string> v;
    for (auto& t : p.tracks) v.push_back (t.id + t.groupID.value_or (std::string()));
    return v;
}

void moveTrack (Project& p, const Uuid& id, int index, std::optional<Uuid> group) {
    int from = p.trackIndex (id);
    if (from < 0) return;
    auto t = p.tracks[(size_t) from];
    p.tracks.erase (p.tracks.begin() + from);
    t.groupID = group;
    int at = clamp (index > from ? index - 1 : index, 0, (int) p.tracks.size());
    p.tracks.insert (p.tracks.begin() + at, t);
    p.tidyGroups();
}

void moveTrack (Store& s, const Uuid& id, const TrackSlot& slot) {
    auto next = s.project;
    moveTrack (next, id, slot.index, slot.group);
    if (trackOrder (next) == trackOrder (s.project)) return;
    s.mutate ([=] (Project& p) { moveTrack (p, id, slot.index, slot.group); });
}

std::optional<TrackSlot> trackStep (const Store& s, const Uuid& id, int direction) {
    const auto& p = s.project;
    auto list = p.rows();
    int row = -1;
    for (size_t k = 0; k < list.size(); ++k) if (! list[k].isGroup && list[k].track->id == id) { row = (int) k; break; }
    if (row < 0) return {};
    // One unit per row, so a slot's y is the number of rows above it.
    auto slots = trackSlots (s, true);
    std::vector<TrackSlot> candidates;
    if (direction < 0) { for (auto it = slots.rbegin(); it != slots.rend(); ++it) if (it->y <= (float) row) candidates.push_back (*it); }
    else for (auto& sl : slots) if (sl.y >= (float) (row + 1)) candidates.push_back (sl);
    auto now = trackOrder (p);
    for (auto& c : candidates) {
        auto q = p;
        moveTrack (q, id, c.index, c.group);
        if (trackOrder (q) != now) return c;
    }
    return {};
}

bool canMoveTrack (const Store& s, const Uuid& id, int direction) { return trackStep (s, id, direction).has_value(); }

void moveTrack (Store& s, const Uuid& id, int direction) {
    if (auto sl = trackStep (s, id, direction)) {
        auto slot = *sl;
        s.mutate ([=] (Project& p) { moveTrack (p, id, slot.index, slot.group); });
    }
}

// MARK: - Files

bool isAudioFile (const Path& f) {
    static const std::set<std::string> kinds { ".wav", ".mp3", ".m4a", ".aif", ".aiff", ".caf", ".flac", ".ogg", ".opus", ".wma" };
    return kinds.count (lower (utf8 (f.extension()))) > 0;
}

Path videoFile (const Store& s) {
    if (! s.project.video || s.project.video->path.empty()) return {};
    auto& path = s.project.video->path;
    return isAbsolute (path) ? pathFrom (path) : s.folder / pathFrom (path);
}

std::optional<Uuid> importAudio (Store& s, const Path& source, const Uuid& track, double start) {
    std::error_code ec;
    auto audio = s.folder / "Audio";
    std::filesystem::create_directories (audio, ec);
    auto name = utf8 (source.filename());
    auto dest = audio / pathFrom (newId().substr (0, 8) + "-" + name);
    std::filesystem::copy_file (source, dest, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) { s.say ("Could not copy " + name + ".", true); return {}; }
    double dur = Media::duration (dest);
    if (dur <= 0) { s.say (name + " is not a readable audio file.", true); return {}; }
    Clip c;
    c.name = utf8 (source.stem());
    c.start = start;
    c.duration = dur;
    Take t; t.file = "Audio/" + utf8 (dest.filename()); t.duration = dur;
    c.takes = { t };
    s.mutate ([c, track] (Project& p) { int i = p.trackIndex (track); if (i >= 0) p.tracks[(size_t) i].clips.push_back (c); });
    return c.id;
}

// MARK: - Snapping

void Snapper::collect (const Store& s, const std::optional<Uuid>& except) {
    targets = { 0.0, s.playhead() };
    for (auto& sc : s.project.scenes) { targets.push_back (sc.start); targets.push_back (sc.end); }
    for (auto& t : s.project.tracks)
        for (auto& c : t.clips) if (! except || c.id != *except) { targets.push_back (c.start); targets.push_back (c.end()); }
}

double Snapper::snap (const Store& s, double pps, double t, double length, bool free) {
    if (s.editMode == EditMode::slip || free) { snapped.reset(); return t; }
    if (s.editMode == EditMode::grid) {
        double step = s.gridStep();
        return std::round (t / step) * step;
    }
    const double reach = 7 / pps;
    std::optional<std::pair<double, double>> best;   // delta, target
    for (double target : targets)
        for (double edge : { 0.0, length }) {
            if (edge != 0 && ! (length > 0)) continue;
            double d = target - (t + edge);
            if (std::abs (d) < reach && (! best || std::abs (d) < std::abs (best->first))) best = std::make_pair (d, target);
        }
    if (! best) {
        // Only let go of a snap once the clip is clearly away from it, so it cannot buzz on the edge.
        if (snapped && std::abs (*snapped - t) > reach * 1.6 && std::abs (*snapped - (t + length)) > reach * 1.6) snapped.reset();
        return t;
    }
    snapped = best->second;
    return t + best->first;
}

} // namespace mt::tl
