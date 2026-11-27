// The session, scene, space and group panels (Inspector.swift SessionPanel, ScenePanel, SpacePanel; MoreUI.swift
// GroupPanel and RevisionSection).
#include "Inspector.h"
#include "StoreEdits.h"
#include "UI/Timeline/TimelineEdits.h"

namespace mt::insp {

using K = Selection::Kind;

static void select (Store& s, K k, const Uuid& id) { tl::select (s, Selection::of (k, id)); }
static auto ender (Store& s) { return [&s] { s.commit(); }; }

/// The small "+" at the end of a section title that opens a menu.
class PlusMenu : public IconButton {
public:
    explicit PlusMenu (std::function<mixer::Menu()> b) : IconButton (Icon::plus, 11), build (std::move (b)) {
        setColour (vc (Theme::secondary()));
        setWeight (1.6f);
        onClick = [this] { auto m = build(); m.show (this, { 0, height() + 2 }); };
    }
private:
    std::function<mixer::Menu()> build;
};

static mixer::Menu spaceTemplates (Store& s, std::function<void (const Uuid&)> then, const std::string& prefix = {}) {
    mixer::Menu m;
    for (auto& t : SpaceTemplate::all()) {
        auto* tp = &t;
        m.item (prefix + t.name, [&s, tp, then] { then (edits::addSpace (s, *tp)); });
    }
    return m;
}

// MARK: - Revision

static void revisionSection (InspectorView& v, Form& f) {
    Store& s = v.store;
    f.add<SectionRow> ("Revised cut");
    f.add<TextRow> ([&s] { auto& r = s.project.revision; return r ? "Made from " + r->from + ". " + r->summary : std::string(); });
    auto& rev = *s.project.revision;
    if (rev.ranges.empty()) { f.add<TextRow> ([] { return std::string ("Nothing new needs sound."); }); return; }
    f.add<TextRow> ([] { return std::string ("These stretches are new picture and have no sound yet:"); });
    for (auto& r : rev.ranges) {
        double a = r.start, b = r.end;
        std::string title = r.kind == "new" ? "New shot" : "Shot runs longer";
        f.add<ListItemRow> ([title] { return title; }, [a, b] { return shortTime (a) + " - " + shortTime (b); },
                            [] (visage::Canvas& c, float cx, float cy) { c.setColor (vc (Theme::accent())); c.circle (cx - 3, cy - 3, 6); },
                            [&s, a, b] { tl::setLoop (s, a, b); s.commit(); s.setLoop (true); s.seek (a); });
    }
    auto* bs = f.add<ButtonsRow>();
    bs->add ([] { return std::string ("Ask Claude to Sound These"); }, [&v] {
        if (! edits::Hooks::askClaude) { v.notReady ("The Claude panel"); return; }
        v.store.showClaude = true;
        edits::Hooks::askClaude (v.store, "This session was made from a revised cut. Add sound only to the new and longer stretches, and leave everything else as it is.");
    }, true);
}

// MARK: - Session

std::string sessionShape (const Store& s) {
    auto& p = s.project;
    std::string k = p.video ? "v" : "-";
    if (p.revision) k += "r" + std::to_string (p.revision->ranges.size());
    for (auto& sp : p.spaces) k += "," + sp.id;
    return k;
}

void sessionPanel (InspectorView& v, Form& f) {
    Store& s = v.store;
    auto& p = s.project;
    f.add<TitleRow> ([] { return std::string ("Session"); }, [&s] { return s.project.name; });
    auto* name = f.add<EditRow> ("Session name", [&s] { return s.project.name; }, [&s] (const std::string& t) { s.live ([t] (Project& p) { p.name = t; }); });
    name->done = ender (s);

    f.add<SectionRow> ("Picture");
    if (p.video) {
        f.add<TextRow> ([&s] {
            auto& vr = *s.project.video;
            return fmt ("%d\xC3\x97%d \xC2\xB7 %.2f fps \xC2\xB7 ", vr.width, vr.height, vr.fps) + shortTime (vr.duration);
        }, 12.0f);
        auto* vol = f.add<FieldRow> ("Video's own sound", [&s] { return fmt ("%.0f%%", s.project.videoVolume * 100); });
        vol->slider (0, 1, false, [&s] { return s.project.videoVolume; },
                     [&s] (double x) { s.live ([x] (Project& p) { p.videoVolume = x; }); }, ender (s), 0, {});
        auto* bs = f.add<ButtonsRow>();
        auto* rev = bs->add ([] { return std::string ("Revised Cut\xE2\x80\xA6"); }, [&v] {
            if (edits::Hooks::importRevision) edits::Hooks::importRevision (v.store); else v.notReady ("Loading a revised cut");
        });
        Hints::attach (*rev, "Load a new cut of this film. Sounds move with their picture; only new shots are left to do.");
        bs->add ([] { return std::string ("Replace Video\xE2\x80\xA6"); }, [&v] { if (v.chooseVideo) v.chooseVideo(); });
        f.add<MenuRow> ([] { return std::string ("Use the film's own sound"); }, [&v] {
            mixer::Menu m;
            auto go = [&v] (bool stems) {
                if (edits::Hooks::originalSound) edits::Hooks::originalSound (v.store, stems); else v.notReady ("The film's own sound as a track");
            };
            m.item ("As One Track", [go] { go (false); });
            m.item ("Split into Stems\xE2\x80\xA6", [go] { go (true); });
            return m;
        });
    } else {
        f.add<ButtonsRow>()->add ([] { return std::string ("Choose Video\xE2\x80\xA6"); }, [&v] { if (v.chooseVideo) v.chooseVideo(); }, true);
    }

    if (p.revision) revisionSection (v, f);

    f.add<SectionRow> ("Storyboard");
    auto* sb = f.add<EditRow> ("Paste the storyboard or shot list. Claude reads it alongside the frames.", [&s] { return s.project.storyboard; },
                               [&s] (const std::string& t) { s.live ([t] (Project& p) { p.storyboard = t; }); }, 110.0f);
    sb->done = ender (s);

    auto* sec = f.add<SectionRow> ("Spaces");
    sec->setAccessory (std::make_unique<PlusMenu> ([&s] { return spaceTemplates (s, [&s] (const Uuid& id) { select (s, K::space, id); }); }), 20, 20);
    if (p.spaces.empty())
        f.add<TextRow> ([] { return std::string ("A space is what a place sounds like. Give each scene one and every track that follows the scene takes on its acoustics."); }, 12.0f);
    for (auto& sp : p.spaces) {
        Uuid id = sp.id;
        auto get = [&s, id] { return edits::space (s.project, id); };
        f.add<ListItemRow> ([get] { auto* x = get(); return x ? x->name : std::string(); },
                            [get] { auto* x = get(); return x ? title (x->reverb) : std::string(); },
                            [get] (visage::Canvas& c, float cx, float cy) { if (auto* x = get()) { c.setColor (vc (colour (*x))); c.circle (cx - 4, cy - 4, 8); } },
                            [&s, id] { select (s, K::space, id); });
    }
}

// MARK: - Scene

std::string sceneShape (const Store& s, const Uuid& id) {
    auto* sc = edits::scene (s.project, id);
    return id + (sc && s.project.space (sc->spaceID) ? "s" : "-");
}

void scenePanel (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto get = [&s, id] { return edits::scene (s.project, id); };
    auto live = [&s, id] (std::function<void (SceneRegion&)> c) { edits::scene (s, id, c, false); };
    auto commit = [&s, id] (std::function<void (SceneRegion&)> c) { edits::scene (s, id, c, true); };
    auto spaceOf = [&s, get] { auto* sc = get(); return sc ? s.project.space (sc->spaceID) : nullptr; };

    f.add<TitleRow> ([get] { auto* sc = get(); return sc ? "Scene \xC2\xB7 " + shortTime (sc->start) + " - " + shortTime (sc->end) : std::string(); },
                     [get] { auto* sc = get(); return sc ? sc->name : std::string(); });
    auto* name = f.add<EditRow> ("Name", [get] { auto* sc = get(); return sc ? sc->name : std::string(); },
                                 [live] (const std::string& t) { live ([t] (SceneRegion& x) { x.name = t; }); });
    name->done = ender (s);

    f.add<SectionRow> ("Space");
    auto* menu = f.add<MenuRow> ([spaceOf] { auto* sp = spaceOf(); return sp ? sp->name : std::string ("No space"); }, [&s, commit] {
        mixer::Menu m;
        m.item ("None", [commit] { commit ([] (SceneRegion& x) { x.spaceID.reset(); }); });
        if (! s.project.spaces.empty()) {
            m.separator();
            for (auto& sp : s.project.spaces) { Uuid sid = sp.id; m.item (sp.name, [commit, sid] { commit ([sid] (SceneRegion& x) { x.spaceID = sid; }); }); }
        }
        m.separator();
        for (auto& t : SpaceTemplate::all()) {
            auto* tp = &t;
            m.item ("New: " + t.name, [&s, tp, commit] { auto sid = edits::addSpace (s, *tp); commit ([sid] (SceneRegion& x) { x.spaceID = sid; }); });
        }
        return m;
    });
    menu->dot = [spaceOf] () -> std::optional<Colour> { auto* sp = spaceOf(); return sp ? colour (*sp) : Colour::rgb (1, 1, 1, 0.3); };
    if (auto* sp = spaceOf()) {
        Uuid sid = sp->id;
        f.add<ListItemRow> ([spaceOf] { auto* x = spaceOf(); return x ? "Edit " + x->name + "\xE2\x80\xA6" : std::string(); }, nullptr, nullptr,
                            [&s, sid] { select (s, K::space, sid); });
    }
    auto* tr = f.add<FieldRow> ("Crossfade in", [get] { auto* sc = get(); return sc ? shortTime (sc->transition) : std::string(); });
    tr->slider (0.05, 5, true, [get] { auto* sc = get(); return sc ? sc->transition : 0.12; },
                [live] (double x) { live ([x] (SceneRegion& r) { r.transition = x; }); }, ender (s), 0.12,
                [spaceOf] { auto* sp = spaceOf(); return sp ? colour (*sp) : Theme::accent(); });
    f.add<TextRow> ([] { return std::string ("Short for a hard cut. A second or more when the camera or a character moves from one place into the next."); });

    f.add<SectionRow> ("Note");
    auto* note = f.add<EditRow> ("What happens here", [get] { auto* sc = get(); return sc ? sc->note : std::string(); },
                                 [live] (const std::string& t) { live ([t] (SceneRegion& x) { x.note = t; }); }, 58.0f);
    note->done = ender (s);
    auto* bs = f.add<ButtonsRow>();
    bs->above = 4;
    bs->add ([] { return std::string ("Split at Playhead"); }, [&s] { tl::splitScene (s, s.playhead()); });
    bs->add ([] { return std::string ("Delete"); }, [&s, id] { tl::deleteScene (s, id); });
}

// MARK: - Space

std::string spaceShape (const Store& s, const Uuid& id) {
    auto* sp = edits::space (s.project, id);
    return id + (sp && sp->ir ? "ir" : "-");
}

void spacePanel (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto get = [&s, id] { return edits::space (s.project, id); };
    auto live = [&s, id] (std::function<void (Space&)> c) { edits::space (s, id, c, false); };
    auto tint = [get] { auto* sp = get(); return sp ? colour (*sp) : Theme::accent(); };
    auto field = [&f, get, live, tint, &s] (const std::string& title, Text value, double Space::* m, double lo, double hi, bool log, std::optional<double> reset) {
        auto* r = f.add<FieldRow> (title, value);
        r->slider (lo, hi, log, [get, m] { auto* sp = get(); return sp ? sp->*m : 0.0; },
                   [live, m] (double x) { live ([m, x] (Space& sp) { sp.*m = x; }); }, ender (s), reset, tint);
    };
    auto val = [get] (std::function<std::string (const Space&)> fn) -> Text { return [get, fn] { auto* sp = get(); return sp ? fn (*sp) : std::string(); }; };

    auto* back = f.add<ListItemRow> ([] { return std::string ("Session"); }, nullptr, nullptr, [&s] { tl::select (s, Selection::none()); });
    (void) back;
    f.add<TitleRow> ([] { return std::string ("Space"); }, val ([] (const Space& x) { return x.name; }));
    auto* name = f.add<EditRow> ("Name", val ([] (const Space& x) { return x.name; }), [live] (const std::string& t) { live ([t] (Space& x) { x.name = t; }); });
    name->done = ender (s);

    f.add<SectionRow> ("Room");
    f.add<SegmentRow> (std::vector<std::string> { "Built-in reverb", "IR reverb" }, 124.0f, [get] { auto* sp = get(); return sp && sp->ir ? 1 : 0; },
                       [&v, &s, id, get] (int useIR) {
        if (useIR) {
            if (auto* sp = get(); sp && ! sp->ir) {
                if (edits::Hooks::chooseIR) edits::Hooks::chooseIR (s, id); else { v.notReady ("Loading an impulse response"); s.changed(); }
            }
        } else edits::space (s, id, [] (Space& x) { x.ir.reset(); });
    });
    if (auto* sp = get(); sp && sp->ir) {
        f.add<ListItemRow> (val ([] (const Space& x) { auto n = utf8 (pathFrom (*x.ir).filename()); return n.size() > 9 ? n.substr (9) : n; }),
                            [] { return std::string ("Change"); }, nullptr,
                            [&v, &s, id] { if (edits::Hooks::chooseIR) edits::Hooks::chooseIR (s, id); else v.notReady ("Loading an impulse response"); });
        f.add<TextRow> ([] { return std::string ("The room is the recording you loaded: an impulse response of a real space. Amount, brightness and echo still apply; type and size do not."); });
    }
    f.add<MenuRow> (val ([] (const Space& x) { return title (x.reverb); }), [&s, id] {
        mixer::Menu m;
        for (auto k : allReverbKinds()) m.item (title (k), [&s, id, k] { edits::space (s, id, [k] (Space& x) { x.reverb = k; }); });
        return m;
    }, [get] { auto* sp = get(); return sp && ! sp->ir; });
    field ("Amount", val ([] (const Space& x) { return percent (x.wet); }), &Space::wet, 0, 1, false, {});
    auto* size = f.add<FieldRow> ("Size", val ([] (const Space& x) { return x.size ? percent (*x.size) : std::string ("From type"); }));
    size->slider (0, 1, false, [get] { auto* sp = get(); return sp && sp->size ? *sp->size : 0.5; },
                  [live] (double x) { live ([x] (Space& sp) { sp.size = x; }); }, ender (s), {}, tint);
    field ("Brightness", val ([] (const Space& x) { return format (AutoParam::highCut, x.tone); }), &Space::tone, 300, 20000, true, 9000);

    f.add<SectionRow> ("Echo");
    field ("Amount", val ([] (const Space& x) { return percent (x.echo); }), &Space::echo, 0, 1, false, 0);
    field ("Time", val ([] (const Space& x) { return fmt ("%.0f ms", x.echoTime * 1000); }), &Space::echoTime, 0.05, 1, true, 0.18);
    field ("Repeats", val ([] (const Space& x) { return percent (x.echoFeedback); }), &Space::echoFeedback, 0, 0.9, false, 0.3);

    f.add<SectionRow> ("Direct sound");
    field ("Muffle", val ([] (const Space& x) { return format (AutoParam::highCut, x.muffle); }), &Space::muffle, 200, 20000, true, 20000);
    field ("Trim", val ([] (const Space& x) { return signedDb (x.dryTrim); }), &Space::dryTrim, -24, 6, false, 0);
    f.add<TextRow> ([] { return std::string ("Use these when sound is heard through something: a wall, a car door, water."); });

    f.add<SectionRow> ("Ambience");
    auto* amb = f.add<EditRow> ("What this place sounds like when nothing happens", val ([] (const Space& x) { return x.ambiencePrompt; }),
                                [live] (const std::string& t) { live ([t] (Space& x) { x.ambiencePrompt = t; }); }, 58.0f);
    amb->done = ender (s);
    auto* bs = f.add<ButtonsRow>();
    auto* fill = bs->add ([] { return std::string ("Fill Its Scenes with Ambience"); }, [&v, id] {
        if (edits::Hooks::fillAmbience) edits::Hooks::fillAmbience (v.store, id); else v.notReady ("Generating ambience");
    }, true, [&s, id, get] {
        auto* sp = get();
        if (! sp || sp->ambiencePrompt.empty()) return false;
        for (auto& sc : s.project.scenes) if (sc.spaceID == id) return true;
        return false;
    });
    Hints::attach (*fill, "Generates a looping bed for every scene in this space, crossfaded at the scene edges");
    auto* del = f.add<ButtonsRow>();
    del->above = 4;
    del->add ([] { return std::string ("Delete Space"); }, [&s] { tl::deleteSelection (s); });
}

// MARK: - Group

std::string groupShape (const Store& s, const Uuid& id) {
    std::string k = id;
    for (auto& t : s.project.tracks) if (t.groupID == id) k += "," + t.id;
    return k;
}

void groupPanel (InspectorView& v, Form& f, const Uuid& id) {
    Store& s = v.store;
    auto get = [&s, id] { return edits::group (s.project, id); };
    f.add<TitleRow> ([] { return std::string ("Group"); }, [get] { auto* g = get(); return g ? g->name : std::string(); });
    auto* name = f.add<EditRow> ("Name", [get] { auto* g = get(); return g ? g->name : std::string(); },
                                 [&s, id] (const std::string& t) { tl::editGroup (s, id, [t] (TrackGroup& g) { g.name = t; }, false); });
    name->done = ender (s);

    f.add<SectionRow> ("Mix");
    auto* vol = f.add<FieldRow> ("Volume", [get] { auto* g = get(); return g ? signedDb (g->volume) : std::string(); });
    vol->slider (-48, 12, false, [get] { auto* g = get(); return g ? g->volume : 0.0; },
                 [&s, id] (double x) { tl::editGroup (s, id, [x] (TrackGroup& g) { g.volume = x; }, false); }, ender (s), 0, {});
    f.add<TextRow> ([] { return std::string ("Moves every track in the group together, on top of each track's own fader."); });
    auto* bs = f.add<ButtonsRow>();
    bs->add ([get] { auto* g = get(); return std::string (g && g->mute ? "Unmute" : "Mute"); }, [&s, id] { tl::editGroup (s, id, [] (TrackGroup& g) { g.mute = ! g.mute; }); });
    bs->add ([get] { auto* g = get(); return std::string (g && g->solo ? "Unsolo" : "Solo"); }, [&s, id] { tl::editGroup (s, id, [] (TrackGroup& g) { g.solo = ! g.solo; }); });

    f.add<SectionRow> ("Tracks");
    for (auto& t : s.project.tracks) {
        if (t.groupID != id) continue;
        Uuid tid = t.id;
        auto tr = [&s, tid] { return edits::track (s.project, tid); };
        f.add<ListItemRow> ([tr] { auto* t = tr(); return t ? t->name : std::string(); },
                            [tr] { auto* t = tr(); return t ? std::to_string (t->clips.size()) : std::string(); },
                            [tr] (visage::Canvas& c, float cx, float cy) { if (auto* t = tr()) { c.setColor (vc (colour (t->kind))); c.roundedRectangle (cx - 5, cy - 5, 10, 10, 2.5f); } },
                            [&s, tid] { select (s, K::track, tid); });
    }
    auto* un = f.add<ButtonsRow>();
    un->above = 6;
    un->add ([] { return std::string ("Ungroup"); }, [&s, id] { tl::ungroup (s, id); });
}

} // namespace mt::insp
