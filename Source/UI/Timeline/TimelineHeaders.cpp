// The left column (TimelineView.swift TimelineCorner, TrackHeaders, TrackHeader, TrackMeter, LaneHeader; MoreUI.swift
// GroupHeader and MasterHeader; TrackOrder.swift for dragging tracks to a new place).
#include "TimelinePrivate.h"

namespace mt::tl {

namespace {
bool inside (const visage::Bounds& b, visage::Point p) { return p.x >= b.x() && p.x < b.right() && p.y >= b.y() && p.y < b.bottom(); }
}

// MARK: - Corner

Corner::Corner (Shared& s) : sh (s) {
    highlight.response = 0.3; highlight.damping = 0.8;
    press.response = 0.22; press.damping = 0.85;
    sync();
}

visage::Bounds Corner::gridButton() const { return { headerW - 12 - 22, (Metrics::ruler + Metrics::film - 22) / 2, 22, 22 }; }
visage::Bounds Corner::scissors() const { return { headerW - 12 - 18, Metrics::ruler + Metrics::film + 6, 18, 18 }; }

void Corner::sync() {
    int now = (int) sh.store.editMode;
    if (shown < 0) { highlight.snap (now * segW + segW / 2); shown = now; return; }
    if (now == shown || dragX) return;
    shown = now;
    highlight.target = now * segW + segW / 2;
    clock.run ([this] (double dt) {
        bool a = highlight.step (dt);
        bool b = press.step (dt);
        redraw();
        return a || b;
    });
}

void Corner::draw (visage::Canvas& c) {
    drawGlass (c, 0, 0, width(), height());
    c.setColor (vc (Theme::line()));
    c.fill (headerW, 0, 1, height());

    // Slip / Snap / Grid: one highlight that slides between them.
    const float px = pillX(), py = pillY();
    c.setColor (white (0.07f));
    c.roundedRectangle (px, py, segW * 3 + 6, pillH + 6, (pillH + 6) / 2);
    const float x0 = px + 3, y0 = py + 3;
    float centre = (float) highlight.value;
    if (dragX) centre = clamp (*dragX, segW / 2, segW * 2.5f);
    int under = dragX ? clamp ((int) std::floor (centre / segW), 0, 2) : (int) sh.store.editMode;
    float scale = 1 - 0.04f * (float) clamp (press.value, 0.0, 1.0);
    float hw = segW * scale, hh = pillH * scale;
    c.setColor (white (pressed ? 0.24f : 0.18f));
    c.roundedRectangle (x0 + centre - hw / 2, y0 + (pillH - hh) / 2, hw, hh, hh / 2);
    const char* names[] = { "Slip", "Snap", "Grid" };
    for (int i = 0; i < 3; ++i) {
        c.setColor (i == under ? white (1) : vc (Theme::secondary()));
        c.text (visage::String (names[i]), font (11.5f, true), visage::Font::kCenter, x0 + i * segW, y0, segW, pillH);
    }

    auto g = gridButton();
    Icon::draw (c, Icon::grid, g.x() + 5, g.y() + 5, 12, sh.store.showTimeGrid ? gridColour (1) : (overGrid ? vc (Theme::primary()) : vc (Theme::secondary())));

    // SCENES, and the scissors that split the scene at the playhead.
    const float top = Metrics::ruler + Metrics::film;
    c.setColor (vc (Theme::tertiary()));
    float x = 12;
    for (char ch : std::string ("SCENES")) {
        std::string one (1, ch);
        c.text (visage::String (one), font (10, true), visage::Font::kLeft, x, top, 20, Metrics::scene);
        x += textWidth (one, 10, true) + 0.8f;
    }
    auto sc = scissors();
    Icon::draw (c, Icon::scissors, sc.x() + 3.5f, sc.y() + 3.5f, 11, overCut ? vc (Theme::primary()) : vc (Theme::secondary()));
    c.setColor (vc (Theme::line()));
    c.fill (0, top + Metrics::scene - 1, headerW, 1);
}

void Corner::mouseMove (const visage::MouseEvent& e) {
    bool g = inside (gridButton(), e.position), s = inside (scissors(), e.position);
    if (g != overGrid || s != overCut) { overGrid = g; overCut = s; redraw(); }
    const bool pill = inside ({ pillX(), pillY(), segW * 3, pillH }, e.position);
    hoverHint (hint, g ? "Grid lines, grid size, zoom and track height" : s ? "Split the scene at the playhead (Ctrl+B)"
                     : pill ? "Slip: clips move freely. Snap: clips pull to scenes, other clips and the playhead. Grid: clips lock to the time grid. Hold Ctrl while dragging to move freely in any mode." : "");
}

void Corner::mouseExit (const visage::MouseEvent&) {
    hoverHint (hint, "");
    if (overGrid || overCut) { overGrid = overCut = false; redraw(); }
}

void Corner::mouseDown (const visage::MouseEvent& e) {
    if (sh.focus) sh.focus();
    const float px = pillX(), py = pillY();
    pillDown = e.position.x >= px && e.position.x <= px + segW * 3 + 6 && e.position.y >= py && e.position.y <= py + pillH + 6;
    if (pillDown) {
        downX = e.position.x;
        pressed = true;
        press.target = 1;
        clock.run ([this] (double dt) { bool a = highlight.step (dt); bool b = press.step (dt); redraw(); return a || b; });
        return;
    }
    if (inside (gridButton(), e.position)) { gridMenu(); return; }
    if (inside (scissors(), e.position)) { splitScene (sh.store, sh.store.playhead()); return; }
}

void Corner::mouseDrag (const visage::MouseEvent& e) {
    if (! pillDown) return;
    // A plain click does not move it under the pointer; a drag does.
    if (! dragX && std::abs (e.position.x - downX) <= 3) return;
    dragX = e.position.x - pillX() - 3;
    redraw();
}

void Corner::mouseUp (const visage::MouseEvent& e) {
    if (! pillDown) return;
    pillDown = false;
    pressed = false;
    press.target = 0;
    float x = dragX ? *dragX : e.position.x - pillX() - 3;
    int i = clamp ((int) std::floor (clamp (x, segW / 2, segW * 2.5f) / segW), 0, 2);
    // Settle from where the hand left it.
    highlight.value = dragX ? clamp (*dragX, segW / 2, segW * 2.5f) : highlight.value;
    dragX.reset();
    highlight.target = i * segW + segW / 2;
    shown = i;
    if ((int) sh.store.editMode != i) { sh.store.editMode = (EditMode) i; sh.store.changed(); }
    clock.run ([this] (double dt) { bool a = highlight.step (dt); bool b = press.step (dt); redraw(); return a || b; });
}

void Corner::gridMenu() {
    auto& s = sh.store;
    Menu m;
    m.item ("Scene Lines", [&s] { s.showSceneGrid = ! s.showSceneGrid; s.changed(); }, true, s.showSceneGrid);
    m.item ("Time Grid", [&s] { s.showTimeGrid = ! s.showTimeGrid; s.changed(); }, true, s.showTimeGrid);
    m.separator();
    Menu sizes;
    for (auto u : { GridUnit::frame, GridUnit::frames5, GridUnit::tenth, GridUnit::quarter, GridUnit::half, GridUnit::second, GridUnit::beat })
        sizes.item (title (u), [&s, u] { s.gridUnit = u; s.showTimeGrid = true; s.changed(); }, true, s.gridUnit == u);
    m.sub ("Grid Size", sizes);
    m.item ("Zoom to Fit", [&s] { s.zoom = 1; s.changed(); });
    Menu heights;
    for (auto [name, v] : std::initializer_list<std::pair<const char*, double>> { { "Small", 0.75 }, { "Medium", 1.0 }, { "Large", 1.6 }, { "Extra Large", 2.4 } })
        heights.item (name, [&s, v = v] { s.vzoom = v; s.changed(); }, true, std::abs (s.vzoom - v) < 0.001);
    m.sub ("Track Height", heights);
    auto g = gridButton();
    m.show (this, { g.x(), g.bottom() + 2 });
}

// MARK: - Headers

Headers::Headers (Shared& s) : sh (s) {}

Headers::~Headers() {
    if (editor) removeChild (editor.get());
}

Headers::Parts Headers::parts (const RowBox& r, const Track& t) const {
    Parts p;
    const float y = yOf (r.y), h = r.h;
    const float indent = t.groupID ? 9.0f : 0.0f;
    p.row = { 0, y, headerW, h };
    p.bar = { 8 + indent, y + (h - 40) / 2, 3, 40 };
    const float top = y + (h - 43) / 2;
    const float x0 = 8 + indent + 3 + 9, right = headerW - 10;
    p.icon = { x0, top + 3, 14, 14 };
    p.solo = { right - 22, top, 22, 20 };
    p.mute = { right - 22 - 6 - 22, top, 22, 20 };
    float nameRight = p.mute.x() - 6 - (t.spatial ? 15.0f : 0.0f);
    p.name = { x0 + 20, top, std::max (0.0f, nameRight - x0 - 20), 20 };
    p.spatialX = std::min (nameRight + 2, p.name.x() + textWidth (t.name, 12.5f, true) + 6);
    const float top2 = top + 25;
    p.meter = { right - 36, top2 + 7.5f, 36, 3 };
    p.pan = { right - 36 - 8 - 46, top2, 46, 18 };
    p.volume = { x0, top2, std::max (10.0f, p.pan.x() - 8 - x0), 18 };
    return p;
}

void Headers::draw (visage::Canvas& c) {
    drawGlass (c, 0, 0, width(), height());
    c.setColor (vc (Theme::line()));
    c.fill (headerW, 0, 1, height());
    for (auto& r : sh.layout.rows) {
        float y = yOf (r.y);
        if (y + r.h < 0 || y > height()) continue;
        switch (r.kind) {
            case RowBox::Kind::group: drawGroup (c, r); break;
            case RowBox::Kind::track: if (auto* t = sh.track (r)) drawTrack (c, r, *t); break;
            case RowBox::Kind::lane: if (auto* t = sh.track (r); t && t->lane) drawLane (c, r, *t); break;
            case RowBox::Kind::master: drawMaster (c, r); break;
        }
    }
    auto add = addTrackBox();
    if (add.y() < height()) {
        Icon::draw (c, Icon::plus, add.x(), add.y() + 4, 10, vc (Theme::secondary()));
        label (c, "Add Track", 12, false, vc (Theme::secondary()), add.x() + 16, add.y(), 120, 18);
    }
    // Where a dragged track will land.
    if (slot) {
        c.setColor (vc (Theme::accent()));
        c.fill (0, yOf (slot->y) - 1, headerW, 2);
    }
}

void Headers::drawTrack (visage::Canvas& c, const RowBox& r, const Track& t) {
    auto p = parts (r, t);
    const auto& s = sh.store;
    const auto kc = colour (t.kind);
    const bool moving = reordering && dTrack == t.id;
    const float a = moving ? 0.4f : 1.0f;
    if (selected (s, Selection::Kind::track, t.id)) { c.setColor (vc (Theme::raised())); c.fill (0, p.row.y(), headerW, p.row.height()); }

    // The track's colour as a light that falls off down the bar, with a soft glow, instead of one flat stripe.
    c.setColor (vc (kc.opacity (0.2 * a)));
    c.roundedRectangle (p.bar.x() - 2, p.bar.y() - 3, p.bar.width() + 4, p.bar.height() * 0.6f, 3.5f);
    c.setColor (visage::Brush::vertical (vc (kc.opacity (a)), vc (kc.opacity (0.22 * a))));
    c.roundedRectangle (p.bar.x(), p.bar.y(), p.bar.width(), p.bar.height(), 1.5f);

    Icon::draw (c, Icon::of (t.kind), p.icon.x() + 1.5f, p.icon.y() + 1.5f, 11, vc (kc.opacity (a)));
    if (renaming != t.id)
        label (c, t.name, 12.5f, true, vc (Theme::primary().opacity (a)), p.name.x(), p.name.y(), p.name.width(), p.name.height());
    if (t.spatial) Icon::draw (c, Icon::move3d, p.spatialX, p.name.y() + 5.5f, 9, vc (Theme::tertiary()));
    chip (c, p.mute.x(), p.mute.y(), "M", t.mute, vc (Theme::danger()));
    chip (c, p.solo.x(), p.solo.y(), "S", t.solo, vc (Theme::accent()));

    Slide vol;
    vol.tint = vc (kc);
    vol.text = Slide::decibels;
    vol.dragging = drag == Drag::volume && dTrack == t.id;
    vol.grab = slide.grab;
    vol.draw (c, p.volume.x(), p.volume.y(), p.volume.width(), t.volume);
    Slide pan;
    pan.lo = -1; pan.hi = 1;
    pan.tint = vc (Theme::secondary());
    pan.text = Slide::side;
    pan.dragging = drag == Drag::pan && dTrack == t.id;
    pan.draw (c, p.pan.x(), p.pan.y(), p.pan.width(), t.spatial ? t.position.x : t.pan);

    // The meter reads its level on its own, while playing.
    float level = 0;
    if (auto it = levels.find (t.id); it != levels.end()) level = it->second;
    float u = (float) clamp ((linearToDb (level) + 54) / 54, 0.0, 1.0);
    c.setColor (white (0.08f));
    c.roundedRectangle (p.meter.x(), p.meter.y(), p.meter.width(), 3, 1.5f);
    if (u > 0) {
        c.setColor (vc (kc.opacity (0.9)));
        c.roundedRectangle (p.meter.x(), p.meter.y(), 36 * u, 3, 1.5f);
    }
    c.setColor (vc (Theme::line()));
    c.fill (0, p.row.bottom() - 1, headerW, 1);
}

void Headers::drawLane (visage::Canvas& c, const RowBox& r, const Track& t) {
    const float y = yOf (r.y);
    c.setColor (black (0.18f));
    c.fill (0, y, headerW, r.h);
    auto param = *t.lane;
    auto name = title (param);
    float nw = textWidth (name, 11, false);
    label (c, name, 11, false, vc (Theme::secondary()), 20, y, 140, r.h);
    // The small down-pointing chevron that says the name is a menu.
    c.setColor (vc (Theme::secondary()));
    float cx = 20 + nw + 4, cy = y + r.h / 2 - 1;
    c.segment (cx, cy, cx + 3, cy + 3, 1.2f, true);
    c.segment (cx + 3, cy + 3, cx + 6, cy, 1.2f, true);
    const float right = headerW - 10;
    Icon::draw (c, Icon::xmark, right - 9, y + r.h / 2 - 4.5f, 9, vc (Theme::tertiary()));
    if (! t.keys (param).empty())
        label (c, "Clear", 10.5f, false, vc (Theme::tertiary()), right - 9 - 8 - 30, y, 30, r.h, visage::Font::kRight);
    c.setColor (vc (Theme::line()));
    c.fill (0, y + r.h - 1, headerW, 1);
}

void Headers::drawGroup (visage::Canvas& c, const RowBox& r) {
    const auto& p = sh.project();
    const TrackGroup* g = p.group (r.id);
    if (! g) return;
    const float y = yOf (r.y);
    c.setColor (selected (sh.store, Selection::Kind::group, g->id) ? white (0.1f) : white (0.045f));
    c.fill (0, y, headerW, r.h);
    // The chevron turns down when the group is open.
    const float cx = 8 + 8.5f, cy = y + r.h / 2;
    c.setColor (vc (Theme::secondary()));
    if (g->collapsed) {
        c.segment (cx - 1.5f, cy - 3.5f, cx + 2, cy, 1.5f, true);
        c.segment (cx + 2, cy, cx - 1.5f, cy + 3.5f, 1.5f, true);
    } else {
        c.segment (cx - 3.5f, cy - 1.5f, cx, cy + 2, 1.5f, true);
        c.segment (cx, cy + 2, cx + 3.5f, cy - 1.5f, 1.5f, true);
    }
    int count = 0;
    for (auto& t : p.tracks) if (t.groupID == g->id) ++count;
    const float right = headerW - 10;
    const float chips = right - 22 - 6 - 22;
    float nx = 8 + 17 + 6;
    float nameW = std::min (textWidth (g->name, 12.5f, true), chips - 30 - nx);
    label (c, g->name, 12.5f, true, vc (Theme::primary()), nx, y, nameW + 1, r.h);
    label (c, std::to_string (count), 11, false, vc (Theme::tertiary()), nx + nameW + 6, y, 30, r.h);
    chip (c, chips, y + (r.h - 20) / 2, "M", g->mute, vc (Theme::danger()));
    chip (c, right - 22, y + (r.h - 20) / 2, "S", g->solo, vc (Theme::accent()));
    c.setColor (vc (Theme::line()));
    c.fill (0, y + r.h - 1, headerW, 1);
}

visage::Bounds Headers::masterSlider (const RowBox& r) const {
    const float y = yOf (r.y);
    const float top = y + (r.h - 38) / 2;   // the name row (16) and the slider (18), 4 apart
    return { 8 + 3 + 9, top + 20, headerW - 10 - 20, 18 };
}

void Headers::drawMaster (visage::Canvas& c, const RowBox& r) {
    const float y = yOf (r.y);
    const double v = sh.project().masterVolume.value_or (0);
    c.setColor (white (0.045f));
    c.fill (0, y, headerW, r.h);
    c.setColor (white (0.7f));
    c.roundedRectangle (8, y + (r.h - 28) / 2, 3, 28, 1.5f);
    const float top = y + (r.h - 38) / 2;
    Icon::draw (c, Icon::sliders, 20 + 1.5f, top + 2.5f, 11, vc (Theme::secondary()));
    label (c, "Master", 12.5f, true, vc (Theme::primary()), 20 + 20, top, 100, 16);
    label (c, fmt ("%+.1f dB", v), 11, false, vc (Theme::secondary()), headerW - 10 - 80, top, 80, 16, visage::Font::kRight);
    auto b = masterSlider (r);
    Slide m;
    m.tint = white (0.8f);
    m.dragging = drag == Drag::master;
    m.draw (c, b.x(), b.y(), b.width(), v);
    c.setColor (vc (Theme::line()));
    c.fill (0, y + r.h - 1, headerW, 1);
}

visage::Bounds Headers::addTrackBox() const {
    return { 12, yOf (sh.layout.rowsHeight + masterH) + 11, 110, 18 };
}

// MARK: - Meters

bool Headers::meters (double dt) {
    bool any = false, changed = false;
    auto& engine = sh.store.engine();
    const float fall = (float) std::exp (-dt * 6);
    for (auto& t : sh.project().tracks) {
        auto m = engine.trackMeter (t.id);
        float peak = std::max (m.peakL, m.peakR);
        float& l = levels[t.id];
        float next = std::max (peak, l * fall);
        if (next < 0.0005f) next = 0;
        if (std::abs (next - l) > 1e-5f) changed = true;
        l = next;
        if (l > 0) any = true;
    }
    if (changed) redraw();
    return any;
}

// MARK: - Renaming

void Headers::rename (const Uuid& id) {
    const auto* r = sh.row (id);
    auto* t = r ? sh.track (*r) : nullptr;
    if (! t) return;
    if (editor) endRename (true);
    renaming = id;
    editor = std::make_unique<visage::TextEditor>();
    editor->setTextFieldEntry();
    editor->setFont (font (12.5f, true));
    editor->setBackgroundRounding (4);
    editor->setMargin (4, 0);
    editor->setText (visage::String (t->name));
    editor->setSelectOnFocus (true);
    editor->onTextChange() += [this] {
        if (! editor) return;
        auto text = editor->text().toUtf8();
        auto track = renaming;
        sh.store.live ([=] (Project& p) { if (int i = p.trackIndex (track); i >= 0) p.tracks[(size_t) i].name = text; });
    };
    editor->onEnterKey() += [this] { visage::runOnEventThread ([this] { endRename (true); }); };
    editor->onEscapeKey() += [this] { visage::runOnEventThread ([this] { endRename (true); }); };
    editor->onFocusChange() += [this] (bool focused, bool) {
        if (! focused) visage::runOnEventThread ([this] { if (editor && ! editor->hasKeyboardFocus()) endRename (true); });
    };
    addChild (editor.get());
    layoutEditor();
    editor->requestKeyboardFocus();
    editor->selectAll();
    redraw();
}

void Headers::layoutEditor() {
    if (! editor) return;
    const auto* r = sh.row (renaming);
    auto* t = r ? sh.track (*r) : nullptr;
    if (! t) { endRename (true); return; }
    auto p = parts (*r, *t);
    editor->setBounds (p.name.x() - 4, p.name.y(), p.name.width() + 4, p.name.height());
}

void Headers::endRename (bool) {
    if (! editor) return;
    auto e = std::move (editor);
    removeChild (e.get());
    renaming.clear();
    sh.store.commit();
    redraw();
    if (sh.focus) sh.focus();
}

// MARK: - Menus

void Headers::trackMenu (const Uuid& id, visage::Point at) {
    auto& s = sh.store;
    int i = s.project.trackIndex (id);
    if (i < 0) return;
    const auto t = s.project.tracks[(size_t) i];
    Menu m;
    m.item ("Rename", [this, id] { rename (id); });
    if (t.height) m.item ("Reset Height", [&s, id] { editTrack (s, id, [] (Track& x) { x.height.reset(); }); });
    for (auto p : allAutoParams())
        m.item ("Show " + title (p) + " Automation", [&s, id, p] { editTrack (s, id, [p] (Track& x) { x.lane = p; }); }, true, t.lane == p);
    m.separator();
    m.item ("Duplicate Track", [&s, id] { duplicateTrack (s, id); });
    m.item ("Move up", [&s, id] { moveTrack (s, id, -1); }, canMoveTrack (s, id, -1));
    m.item ("Move down", [&s, id] { moveTrack (s, id, 1); }, canMoveTrack (s, id, 1));
    // Group: into an existing group, a new one, or out of its group (MoreUI.swift GroupMenuItems).
    Menu groups;
    if (s.project.groups)
        for (auto& g : *s.project.groups)
            groups.item (g.name, [&s, id, name = g.name] { setGroup (s, name, { id }); }, true, t.groupID == g.id);
    for (auto name : { "SFX", "Ambience", "Music" }) {
        bool have = false;
        if (s.project.groups) for (auto& g : *s.project.groups) if (g.name == name) have = true;
        if (! have) groups.item (std::string ("New: ") + name, [&s, id, n = std::string (name)] { setGroup (s, n, { id }); });
    }
    groups.item ("New Group", [&s, id] {
        size_t n = s.project.groups ? s.project.groups->size() + 1 : 1;
        if (auto g = setGroup (s, "Group " + std::to_string (n), { id })) select (s, Selection::of (Selection::Kind::group, *g));
    });
    if (t.groupID) {
        groups.separator();
        groups.item ("Remove from Group", [&s, id] { setGroup (s, std::nullopt, { id }); });
    }
    m.sub ("Group", groups);
    m.separator();
    m.item ("Delete Track", [&s, id] { select (s, Selection::of (Selection::Kind::track, id)); deleteSelection (s); });
    m.show (this, at);
}

void Headers::groupMenu (const Uuid& id, visage::Point at) {
    auto& s = sh.store;
    const TrackGroup* g = s.project.group (id);
    if (! g) return;
    Menu m;
    m.item (g->collapsed ? "Show Tracks" : "Fold Tracks", [&s, id] { editGroup (s, id, [] (TrackGroup& x) { x.collapsed = ! x.collapsed; }); });
    m.item ("Ungroup", [&s, id] { ungroup (s, id); });
    m.show (this, at);
}

void Headers::addTrackMenu() {
    auto& s = sh.store;
    Menu m;
    for (auto k : allTrackKinds())
        m.item (title (k), [&s, k] { auto id = addTrack (s, k); select (s, Selection::of (Selection::Kind::track, id)); });
    m.separator();
    m.item ("Group Tracks by Kind", [&s] { groupByKind (s); });
    auto b = addTrackBox();
    m.show (this, { b.x(), b.bottom() + 2 });
}

void Headers::laneParamMenu (const Uuid& id, visage::Point at) {
    auto& s = sh.store;
    Menu m;
    for (auto p : allAutoParams()) m.item (title (p), [&s, id, p] { editTrack (s, id, [p] (Track& x) { x.lane = p; }); });
    m.show (this, at);
}

// MARK: - Gestures

void Headers::mouseMove (const visage::MouseEvent& e) {
    if (drag != Drag::none) return;
    float cy = e.position.y + sh.scrollY;
    std::optional<Uuid> edge;
    for (auto& r : sh.layout.rows)
        if (r.kind == RowBox::Kind::track && cy >= r.bottom() - 6 && cy < r.bottom()) edge = r.id;
    if (edge != hoverEdge) hoverEdge = edge;
    auto add = addTrackBox();
    bool overAdd = inside ({ add.x() - 4, add.y() - 4, add.width() + 8, add.height() + 8 }, e.position);
    setCursorStyle (edge ? visage::MouseCursor::VerticalResize : overAdd ? visage::MouseCursor::Pointing : visage::MouseCursor::Arrow);
    // The Mac's hints on the name, the spatial mark and the pan.
    std::string h;
    for (auto& r : sh.layout.rows) {
        if (r.kind != RowBox::Kind::track) continue;
        const int ti = sh.project().trackIndex (r.id);
        if (ti < 0) continue;
        const Track* t = &sh.project().tracks[(size_t) ti];
        auto p = parts (r, *t);
        if (! inside (p.row, e.position)) continue;
        if (inside (p.pan, e.position)) h = "Pan: " + Slide::side (t->spatial ? t->position.x : t->pan) + ". Double-click to centre.";
        else if (t->spatial && e.position.x >= p.spatialX - 2 && e.position.x < p.spatialX + 12 && e.position.y >= p.name.y() && e.position.y < p.name.bottom()) h = "Spatial object";
        else if (inside (p.name, e.position)) h = "Double-click to rename";
        break;
    }
    hoverHint (hint, h);
}

void Headers::mouseExit (const visage::MouseEvent&) {
    hoverHint (hint, "");
    if (drag == Drag::none) setCursorStyle (visage::MouseCursor::Arrow);
}

void Headers::mouseDown (const visage::MouseEvent& e) {
    auto& s = sh.store;
    down = e.position;
    drag = Drag::none;
    reordering = false;
    slot.reset();
    const bool menu = e.shouldTriggerPopup();
    if (editor) endRename (true);
    if (sh.focus) sh.focus();

    auto add = addTrackBox();
    if (inside ({ add.x() - 4, add.y() - 4, add.width() + 8, add.height() + 8 }, e.position)) { addTrackMenu(); return; }

    const float cy = e.position.y + sh.scrollY;
    const RowBox* row = nullptr;
    for (auto& r : sh.layout.rows) if (cy >= r.y && cy < r.bottom()) row = &r;
    if (! row) return;

    switch (row->kind) {
        case RowBox::Kind::track: {
            auto* t = sh.track (*row);
            if (! t) return;
            dTrack = t->id;
            if (menu) { trackMenu (t->id, e.position); return; }
            // Drag the bottom edge to make this track taller or shorter.
            if (cy >= row->bottom() - 6) {
                drag = Drag::height;
                heightStart = s.rowHeight (*t) / s.vzoom;
                return;
            }
            auto p = parts (*row, *t);
            auto id = t->id;
            if (inside (p.mute, e.position)) { drag = Drag::chip; toggleTrack (s, id, false); return; }
            if (inside (p.solo, e.position)) { drag = Drag::chip; toggleTrack (s, id, true); return; }
            if (inside ({ p.volume.x() - 6, p.volume.y(), p.volume.width() + 12, p.volume.height() }, e.position)) {
                if (e.repeatClickCount() == 2) { drag = Drag::chip; editTrack (s, id, [] (Track& x) { x.volume = 0; }); return; }
                drag = Drag::volume;
                slide = {}; slide.lo = -48; slide.hi = 12;
                slideX = p.volume.x(); slideW = p.volume.width();
                double v = slide.press (slideX, slideW, t->volume, e.position.x);
                s.live ([=] (Project& pr) { if (int i = pr.trackIndex (id); i >= 0) pr.tracks[(size_t) i].volume = v; });
                return;
            }
            if (inside ({ p.pan.x() - 4, p.pan.y(), p.pan.width() + 8, p.pan.height() }, e.position)) {
                if (e.repeatClickCount() == 2) {
                    drag = Drag::chip;
                    editTrack (s, id, [] (Track& x) { if (x.spatial) x.position.x = 0; else x.pan = 0; });
                    return;
                }
                drag = Drag::pan;
                slide = {}; slide.lo = -1; slide.hi = 1;
                slideX = p.pan.x(); slideW = p.pan.width();
                double v = slide.press (slideX, slideW, t->spatial ? t->position.x : t->pan, e.position.x);
                double x = std::abs (v) < 0.04 ? 0 : v;
                s.live ([=] (Project& pr) {
                    if (int i = pr.trackIndex (id); i >= 0) { auto& tr = pr.tracks[(size_t) i]; if (tr.spatial) tr.position.x = x; else tr.pan = x; }
                });
                return;
            }
            if (inside (p.name, e.position) && e.repeatClickCount() == 2) { rename (id); return; }
            drag = Drag::select;
            return;
        }
        case RowBox::Kind::lane: {
            auto* t = sh.track (*row);
            if (! t || ! t->lane) return;
            auto id = t->id;
            auto param = *t->lane;
            const float y = yOf (row->y), right = headerW - 10;
            if (e.position.x >= right - 14 && e.position.x <= right + 4) {
                editTrack (s, id, [] (Track& x) { x.lane.reset(); });
                return;
            }
            if (! t->keys (param).empty() && e.position.x >= right - 9 - 8 - 34 && e.position.x < right - 14) {
                s.mutate ([id, param] (Project& p) { if (int i = p.trackIndex (id); i >= 0) p.tracks[(size_t) i].automation.erase (toString (param)); });
                return;
            }
            if (e.position.x >= 16 && e.position.x <= 20 + textWidth (title (param), 11, false) + 14) laneParamMenu (id, { 20, y + row->h / 2 + 10 });
            return;
        }
        case RowBox::Kind::group: {
            auto id = row->id;
            if (menu) { groupMenu (id, e.position); return; }
            const float y = yOf (row->y), right = headerW - 10;
            const float chipY = y + (row->h - 20) / 2;
            if (inside ({ right - 22 - 6 - 22, chipY, 22, 20 }, e.position)) { editGroup (s, id, [] (TrackGroup& g) { g.mute = ! g.mute; }); return; }
            if (inside ({ right - 22, chipY, 22, 20 }, e.position)) { editGroup (s, id, [] (TrackGroup& g) { g.solo = ! g.solo; }); return; }
            if (e.position.x >= 4 && e.position.x <= 8 + 17 + 2) { editGroup (s, id, [] (TrackGroup& g) { g.collapsed = ! g.collapsed; }); return; }
            select (s, Selection::of (Selection::Kind::group, id));
            return;
        }
        case RowBox::Kind::master: {
            auto b = masterSlider (*row);
            if (! inside ({ b.x() - 6, b.y() - 4, b.width() + 12, b.height() + 8 }, e.position)) return;
            if (e.repeatClickCount() == 2) { s.mutate ([] (Project& p) { p.masterVolume.reset(); }); return; }
            drag = Drag::master;
            slide = {}; slide.lo = -48; slide.hi = 12;
            slideX = b.x(); slideW = b.width();
            double v = slide.press (slideX, slideW, s.project.masterVolume.value_or (0), e.position.x);
            s.live ([v] (Project& p) { if (std::abs (v) < 0.05) p.masterVolume.reset(); else p.masterVolume = v; });
            return;
        }
    }
}

void Headers::mouseDrag (const visage::MouseEvent& e) {
    auto& s = sh.store;
    const float dx = e.position.x - down.x, dy = e.position.y - down.y;
    const auto id = dTrack;
    switch (drag) {
        case Drag::height: {
            double h = clamp (heightStart + dy / s.vzoom, 46.0, 320.0);
            s.live ([=] (Project& p) { if (int i = p.trackIndex (id); i >= 0) p.tracks[(size_t) i].height = h; });
            return;
        }
        case Drag::volume: {
            double v = slide.drag (slideX, slideW, e.position.x);
            s.live ([=] (Project& p) { if (int i = p.trackIndex (id); i >= 0) p.tracks[(size_t) i].volume = v; });
            return;
        }
        case Drag::pan: {
            double v = slide.drag (slideX, slideW, e.position.x);
            double x = std::abs (v) < 0.04 ? 0 : v;
            s.live ([=] (Project& p) {
                if (int i = p.trackIndex (id); i >= 0) { auto& tr = p.tracks[(size_t) i]; if (tr.spatial) tr.position.x = x; else tr.pan = x; }
            });
            return;
        }
        case Drag::master: {
            double v = slide.drag (slideX, slideW, e.position.x);
            s.live ([v] (Project& p) { if (std::abs (v) < 0.05) p.masterVolume.reset(); else p.masterVolume = v; });
            return;
        }
        case Drag::select: {
            // Dragging the header up or down moves the track. It starts only after 4 points of vertical travel, so
            // clicks, renaming and the sliders keep working.
            if (! reordering) {
                if (std::abs (dy) < 4 || std::abs (dy) < std::abs (dx)) return;
                reordering = true;
            }
            float y = e.position.y + sh.scrollY;
            auto slots = trackSlots (s);
            std::optional<TrackSlot> best;
            for (auto& sl : slots) if (! best || std::abs (sl.y - y) < std::abs (best->y - y)) best = sl;
            slot = best;
            redraw();
            return;
        }
        default: return;
    }
}

void Headers::mouseUp (const visage::MouseEvent& e) {
    auto& s = sh.store;
    const auto d = drag;
    drag = Drag::none;
    switch (d) {
        case Drag::height: case Drag::volume: case Drag::pan: case Drag::master:
            s.commit();
            redraw();
            break;
        case Drag::select:
            if (reordering) {
                if (slot) moveTrack (s, dTrack, *slot);
            } else {
                select (s, Selection::of (Selection::Kind::track, dTrack));
            }
            break;
        default: break;
    }
    reordering = false;
    slot.reset();
    redraw();
    mouseMove (e);
}

} // namespace mt::tl
