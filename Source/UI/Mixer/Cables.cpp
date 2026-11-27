#include "Cables.h"
#include "Controls.h"
#include "MixerActions.h"

namespace mt::mixer {

using visage::Point;

// MARK: - CableSim

Point CableSim::middle (const std::string& key, Point rest, Point start) {
    rests[key] = rest;
    if (auto it = bodies.find (key); it != bodies.end()) return it->second.p;
    bodies[key] = Body { start, { 0, 0 } };
    return start;
}

void CableSim::keepOnly (const std::set<std::string>& keys) {
    for (auto it = bodies.begin(); it != bodies.end();) it = keys.count (it->first) ? std::next (it) : bodies.erase (it);
    for (auto it = rests.begin(); it != rests.end();) it = keys.count (it->first) ? std::next (it) : rests.erase (it);
}

bool CableSim::step (double dtd) {
    float dt = (float) dtd;
    bool moving = false;
    for (auto it = bodies.begin(); it != bodies.end();) {
        auto r = rests.find (it->first);
        if (r == rests.end()) { it = bodies.erase (it); continue; }
        Point rest = r->second;
        Body& b = it->second;
        if (held && held->first == it->first) {
            // In the hand: the weight goes where the hand is, and keeps the hand's speed when it is let go.
            float k = std::max (dt, 0.004f);
            float vx = clamp ((held->second.x - b.p.x) / k, -1400.0f, 1400.0f), vy = clamp ((held->second.y - b.p.y) / k, -1400.0f, 1400.0f);
            b.v = { b.v.x * 0.6f + vx * 0.4f, b.v.y * 0.6f + vy * 0.4f };
            b.p = held->second;
            moving = true;
            ++it;
            continue;
        }
        // A soft spring back to where the cable hangs, lightly damped so it swings past and returns.
        float ax = (rest.x - b.p.x) * 150 - b.v.x * 11, ay = (rest.y - b.p.y) * 150 - b.v.y * 11;
        if (pointer) {
            float dx = b.p.x - pointer->x, dy = b.p.y - pointer->y, d = std::max (1.0f, std::hypot (dx, dy));
            if (d < 46) { float push = (1 - d / 46) * 2600; ax += dx / d * push; ay += dy / d * push; }
        }
        b.v.x += ax * dt; b.v.y += ay * dt;
        b.p.x += b.v.x * dt; b.p.y += b.v.y * dt;
        // Settled when slow and the forces on it balance: at rest, or held aside by a pointer that stays put.
        if (std::abs (b.v.x) + std::abs (b.v.y) > 1.5f || std::abs (ax) + std::abs (ay) > 60) moving = true;
        ++it;
    }
    return moving;
}

// MARK: - Cables

Cables::Cables (Store& s, bool c) : store (s), console (c) {
    Hints::attach (*this, "Pull the plug out of a track's jack and carry it to a bus or the master to send it there, or onto another track to sidechain. Any cable can also be taken by its middle and pulled: it swings back when you let go. Right-click a jack for the routing menu and how the cables look.");
}

std::vector<Cables::Port> Cables::ports() {
    const auto& p = store.project;
    PortGeometry g = geometry ? geometry() : PortGeometry {};
    float x = 0;
    std::vector<Port> out;
    for (auto& t : p.tracks) { out.push_back ({ x + g.w / 2, t.id, {}, false }); x += g.w + g.gap; }
    if (p.groups && ! p.groups->empty()) {
        x += g.divider;
        for (auto& b : *p.groups) { out.push_back ({ x + g.w / 2, {}, b.id, false }); x += g.w + g.gap; }
    }
    x += g.divider;
    out.push_back ({ x + g.master / 2, {}, {}, true });
    return out;
}

float Cables::contentWidth() {
    auto ps = ports();
    PortGeometry g = geometry ? geometry() : PortGeometry {};
    return ps.back().x + g.master / 2;
}

std::optional<Uuid> Cables::selectedTrack() const {
    if (store.selection.kind == Selection::Kind::track) return store.selection.id;
    return {};
}

Colour Cables::portColour (const Port& port) const {
    if (port.track) if (auto* t = findTrack (store.project, *port.track)) return colour (t->kind);
    return port.master ? Theme::primary() : busColour();
}

std::vector<Cables::Link> Cables::links (const std::vector<Port>& ps, const std::optional<Uuid>& selected) {
    const auto& p = store.project;
    auto xTrack = [&] (const std::optional<Uuid>& id) -> std::optional<float> {
        if (! id) return {};
        for (auto& q : ps) if (q.track == id) return q.x;
        return {};
    };
    auto xBus = [&] (const std::optional<Uuid>& id) -> std::optional<float> {
        if (! id) return {};
        for (auto& q : ps) if (q.bus == id) return q.x;
        return {};
    };
    auto at = [] (float x) { return Point (x, top); };
    float master = ps.back().x;
    Colour bus = busColour(), ink = Theme::primary();
    std::vector<Link> out;
    for (auto& t : p.tracks) {
        auto a = xTrack (t.id);
        if (! a) continue;
        bool strong = ! selected || *selected == t.id;
        out.push_back ({ "t-" + t.id, at (*a), at (xBus (t.groupID).value_or (master)), colour (t.kind), t.groupID ? bus : ink, strong, false, t.id });
        if (t.duck) {
            std::vector<Uuid> sources;
            if (t.duck->source) sources.push_back (*t.duck->source);
            else for (auto& o : p.tracks) if (o.kind == TrackKind::dialogue && o.id != t.id) sources.push_back (o.id);
            for (auto& sid : sources)
                if (auto b = xTrack (sid)) out.push_back ({ "s-" + sid + "-" + t.id, at (*b), at (*a), Theme::accent(), Theme::accent(), strong, true, {} });
        }
    }
    if (p.groups)
        for (auto& g : *p.groups)
            if (auto a = xBus (g.id)) out.push_back ({ "b-" + g.id, at (*a), at (master), bus, ink, ! selected, false, {} });
    return out;
}

float Cables::sag (const Link& l) const {
    return std::min (height() - top - 6, 15 + std::abs (l.b.x - l.a.x) * 0.055f) * (l.dashed ? 0.62f : 1.0f);
}

std::optional<int> Cables::nearest (const std::vector<Port>& ps, float x, float within) {
    std::optional<int> best;
    for (int i = 0; i < (int) ps.size(); ++i)
        if (! best || std::abs (ps[(size_t) i].x - x) < std::abs (ps[(size_t) *best].x - x)) best = i;
    if (best && std::abs (ps[(size_t) *best].x - x) < within) return best;
    return {};
}

std::optional<int> Cables::jack (const std::vector<Port>& ps, Point p) {
    // A generous reach, so a jack is easy to take hold of.
    if (p.y > top + 15) return {};
    return nearest (ps, p.x, 16);
}

const Cables::Link* Cables::cableAt (Point point, const std::vector<Link>& ls) {
    const Link* best = nullptr;
    float bestD = 12;
    for (auto& l : ls) {
        Point m = sim.body (l.key) ? sim.body (l.key)->p : Point ((l.a.x + l.b.x) / 2, std::max (l.a.y, l.b.y) + sag (l));
        Point c (2 * m.x - (l.a.x + l.b.x) / 2, 2 * m.y - (l.a.y + l.b.y) / 2);
        float d = 1e9f;
        for (int i = 1; i < 20; ++i) {
            float t = (float) i / 20, u = 1 - t;
            d = std::min (d, std::hypot (u * u * l.a.x + 2 * u * t * c.x + t * t * l.b.x - point.x, u * u * l.a.y + 2 * u * t * c.y + t * t * l.b.y - point.y));
        }
        if (d < bestD) { best = &l; bestD = d; }
    }
    return best;
}

std::optional<Cables::Carry> Cables::carried (const std::vector<Port>& ps) {
    if (pulling) return pulling;
    // A cable held by its middle and carried up to a jack plugs in there, the same as one pulled out of its own jack.
    if (holding && holding->track && holding->at.y < top + 15)
        for (int i = 0; i < (int) ps.size(); ++i)
            if (ps[(size_t) i].track == holding->track) return Carry { i, holding->at };
    return {};
}

void Cables::wake() {
    if (! running) last = 0;
    running = true;
    redraw();
}

void Cables::draw (visage::Canvas& c) {
    const auto& p = store.project;
    auto ps = ports();
    auto selected = selectedTrack();
    auto ls = links (ps, selected);
    int shape = cableShape (store), look = cableLook (store);
    // With nothing selected every cable is shown quietly; select a track and its cables stand out from the rest.
    bool quiet = ! selected && ! pulling && ! holding;
    auto carry = carried (ps);
    std::optional<int> target;
    if (carry) if (auto n = nearest (ps, carry->at.x); n && *n != carry->from) target = n;

    // Where every weight hangs now, then one step of the clock if it runs.
    std::set<std::string> seen;
    for (auto& l : ls) {
        seen.insert (l.key);
        Point rest ((l.a.x + l.b.x) / 2, std::max (l.a.y, l.b.y) + sag (l));
        if (! sim.body (l.key)) running = true;   // a new cable falls into place
        sim.middle (l.key, rest, l.a);
    }
    if (carry && (pulling || target)) {
        seen.insert ("pull");
        Point a (ps[(size_t) carry->from].x, top);
        Point b = target ? Point (ps[(size_t) *target].x, top) : carry->at;
        Link pull { "pull", a, b, {}, {}, true, false, {} };
        if (! sim.body ("pull")) running = true;
        sim.middle ("pull", Point ((a.x + b.x) / 2, std::max (a.y, b.y) + sag (pull)), a);
    }
    sim.keepOnly (seen);
    if (running) {
        double now = nowSeconds();
        double dt = last == 0 ? 1.0 / 60 : std::min (1.0 / 30, now - last);
        last = now;
        if (! sim.step (dt)) running = false;
    }

    auto drawLink = [&] (const Link& l, bool forced) {
        Point a = l.a, b = l.b;
        Point m = sim.body (l.key) ? sim.body (l.key)->p : Point ((a.x + b.x) / 2, a.y + sag (l));
        visage::Path path;
        path.moveTo (a);
        if (shape == 2) {
            // Stepped: down, across and up, with rounded corners, like a circuit trace.
            float dir = b.x >= a.x ? 1.0f : -1.0f;
            float r = std::min ({ 7.0f, std::abs (b.x - a.x) / 2, std::max (1.0f, m.y - a.y) });
            path.lineTo (a.x, m.y - r);
            path.quadraticTo (a.x, m.y, a.x + dir * r, m.y);
            path.lineTo (b.x - dir * r, m.y);
            path.quadraticTo (b.x, m.y, b.x, m.y - r);
            path.lineTo (b);
        } else {
            // Hanging: a curve that passes through the weight.
            path.quadraticTo (2 * m.x - (a.x + b.x) / 2, 2 * m.y - (a.y + b.y) / 2, b.x, b.y);
        }
        bool lit = forced || (l.strong && ! quiet);
        double o = lit ? 0.95 : (l.strong ? 0.46 : 0.16);
        // Fading from the track's colour into where it goes, a string of dots, or one flat colour.
        bool dots = look == 1 && ! l.dashed;
        float wide = dots ? (lit ? 2.7f : 2.1f) : (lit ? 1.7f : 1.1f);
        std::vector<float> dash = l.dashed ? std::vector<float> { 5, 4 } : dots ? std::vector<float> { 0.01f, lit ? 6.0f : 5.0f } : std::vector<float> {};
        // Fine lines, as on a patch diagram: only the cable in question is bright, and only it casts a shadow.
        if (lit) {
            c.setColor (vc (black (0.4)));
            strokePath (c, path, wide + 1.9f, dots ? dash : std::vector<float> {});
        }
        if (look == 0 && ! l.dashed && std::abs (b.x - a.x) > 2)
            c.setColor (visage::Brush::linear (stops ({ { 0, l.color.opacity (o) }, { 0.25f, l.color.opacity (o) }, { 1, l.end.opacity (o * 0.85) } }), a, b));
        else c.setColor (vc (l.color.opacity (o)));
        strokePath (c, path, wide, dash);
        // Where the hand has it.
        if (holding && holding->key == l.key && ! target) {
            c.setColor (vc (l.color));
            dot (c, m.x, m.y, 3.5f);
            c.setColor (vc (l.color.opacity (0.35)));
            c.ring (m.x - 6, m.y - 6, 12, 1);
        }
    };

    for (auto& l : ls) {
        // The cable being carried to another jack is drawn from the pointer instead.
        if (carry && l.track && l.track == ps[(size_t) carry->from].track && (target || pulling)) {
            if (target && ps[(size_t) *target].track) drawLink (l, false);
            continue;
        }
        drawLink (l, holding && holding->key == l.key);
    }
    if (carry && (pulling || target)) {
        auto& from = ps[(size_t) carry->from];
        Colour col = portColour (from);
        Point end = target ? Point (ps[(size_t) *target].x, top) : carry->at;
        bool sidechain = target && ps[(size_t) *target].track;
        drawLink ({ "pull", Point (from.x, top), end, sidechain ? Theme::accent() : col, sidechain ? Theme::accent() : Theme::primary(), true, sidechain, {} }, true);
    }
    // The plug in the hand: the end of the cable that came out of its jack. Flat, like the jacks.
    if (pulling && ! target) {
        Colour col = portColour (ps[(size_t) pulling->from]);
        c.setColor (vc (black (0.45)));
        dot (c, pulling->at.x, pulling->at.y, 5.5f);
        c.setColor (vc (col));
        dot (c, pulling->at.x, pulling->at.y, 4);
    }
    // Each jack is flat: a hairline collar, a dark recess, and a small point in the colour of what is plugged into it.
    for (int i = 0; i < (int) ps.size(); ++i) {
        auto& port = ps[(size_t) i];
        bool aimed = target == i, hover = overPort == i && ! pulling && ! holding;
        bool lit = (port.track && port.track == selected) || aimed || hover;
        bool out = pulling && pulling->from == i;
        float r = aimed ? 7.5f : hover ? 7.0f : 5.8f;
        float cx = port.x, cy = top;
        c.setColor (vc (black (0.3)));
        dot (c, cx, cy, r);
        c.setColor (vc (white (0.22)));
        c.ring (cx - r, cy - r, r * 2, 0.75f);
        c.setColor (vc (grey (0.04)));
        dot (c, cx, cy, r * 0.62f);
        if (! out) {
            double o = ! port.track || ! selected || port.track == selected ? 1.0 : 0.55;
            c.setColor (vc (portColour (port).opacity (o)));
            dot (c, cx, cy, r * 0.3f);
        }
        if (lit) {
            c.setColor (vc (Theme::accent().opacity (aimed || hover ? 1 : 0.8)));
            c.ring (cx - r - 1.6f, cy - r - 1.6f, (r + 1.6f) * 2, 1.3f);
        }
    }
    (void) p;
    if (running) redraw();
}

void Cables::mouseMove (const visage::MouseEvent& e) {
    sim.pointer = e.position;
    wake();
    auto ps = ports();
    auto port = jack (ps, e.position);
    if (port != overPort) { overPort = port; redraw(); }
    auto ls = links (ps, selectedTrack());
    bool on = port.has_value() || cableAt (e.position, ls) != nullptr;
    if (on != overCable) { overCable = on; setCursorStyle (on ? visage::MouseCursor::Drag : visage::MouseCursor::Arrow); }
}

void Cables::mouseExit (const visage::MouseEvent&) {
    sim.pointer.reset();
    if (overPort) { overPort.reset(); redraw(); }
    if (overCable) { overCable = false; setCursorStyle (visage::MouseCursor::Arrow); }
    wake();
}

void Cables::mouseDown (const visage::MouseEvent& e) {
    auto ps = ports();
    if (e.isRightButton()) {
        // Right-click a jack for the routing menu, as in FL: what the selected track does to the strip clicked.
        if (e.position.y <= top + 13)
            if (auto i = nearest (ps, e.position.x, 15)) showMenu (ps[(size_t) *i], e.position);
        return;
    }
    downAt = e.position;
    pulling.reset();
    holding.reset();
    auto ls = links (ps, selectedTrack());
    if (auto i = jack (ps, e.position)) {
        // From a jack: its plug comes out with the pointer.
        if (! ps[(size_t) *i].master) pulling = Carry { *i, e.position };
    } else if (auto* l = cableAt (e.position, ls)) {
        // From anywhere along a cable: it comes with the hand, and swings back when let go.
        holding = Holding { l->key, l->track, e.position };
        setCursorStyle (visage::MouseCursor::Dragging);
    } else if (auto n = nearest (ps, e.position.x); n && ! ps[(size_t) *n].master) {
        pulling = Carry { *n, e.position };
    }
}

void Cables::mouseDrag (const visage::MouseEvent& e) {
    if (! pulling && ! holding) return;
    Point at (clamp (e.position.x, 2.0f, width() - 2), clamp (e.position.y, top, height() - 3));
    if (pulling) pulling->at = e.position;
    if (holding) { holding->at = at; sim.held = std::make_pair (holding->key, at); }
    sim.pointer.reset();
    wake();
}

void Cables::mouseUp (const visage::MouseEvent& e) {
    auto ps = ports();
    bool wasHolding = holding.has_value();
    auto carry = carried (ps);
    std::optional<int> target;
    if (carry) if (auto n = nearest (ps, carry->at.x); n && *n != carry->from) target = n;
    bool wasPulling = pulling.has_value();
    bool any = wasPulling || wasHolding;
    pulling.reset();
    holding.reset();
    sim.held.reset();
    sim.forget ("pull");
    if (wasHolding) setCursorStyle (overCable ? visage::MouseCursor::Drag : visage::MouseCursor::Arrow);
    wake();
    bool moved = std::hypot (e.position.x - downAt.x, e.position.y - downAt.y) > 5;
    if (! moved) { tap (ps, downAt.x); return; }
    if (! any || ! carry || ! target || (! wasPulling && e.position.y >= top + 15)) return;
    auto& from = ps[(size_t) carry->from];
    auto& to = ps[(size_t) *target];
    if (! from.track) return;   // a bus always plays into the master
    Uuid source = *from.track;
    if (to.master) setGroup (store, std::nullopt, { source });
    else if (to.bus) { if (auto* g = findGroup (store.project, *to.bus)) setGroup (store, g->name, { source }); }
    else if (to.track) {
        // Onto another track: that track dips while this one is heard. The same drag again takes it off.
        auto* other = findTrack (store.project, *to.track);
        bool already = other && other->duck && other->duck->source == source;
        setDucking (store, *to.track, ! already, std::nullopt, std::optional<std::optional<Uuid>> (source));
    }
}

void Cables::route (const Uuid& id, const Port& port) {
    if (port.master) setGroup (store, std::nullopt, { id });
    else if (port.bus) if (auto* g = findGroup (store.project, *port.bus)) setGroup (store, g->name, { id });
}

void Cables::tap (const std::vector<Port>& ps, float x) {
    auto i = nearest (ps, x);
    if (! i) return;
    auto& port = ps[(size_t) *i];
    if (port.track) { store.selection = Selection::of (Selection::Kind::track, *port.track); store.changed(); return; }
    auto from = selectedTrack();
    if (! from) { store.say ("Drag from a track's socket to this one to plug it in."); return; }
    route (*from, port);
}

void Cables::showMenu (const Port& port, Point at) {
    const auto& p = store.project;
    auto sel = selectedTrack();
    const Track* from = sel ? findTrack (p, *sel) : nullptr;
    std::string here = port.master ? "Master" : port.bus ? (findGroup (p, *port.bus) ? findGroup (p, *port.bus)->name : std::string())
                                                         : (port.track && findTrack (p, *port.track) ? findTrack (p, *port.track)->name : std::string());
    Store* s = &store;
    Menu m;
    if (from && (! port.track || from->id != *port.track)) {
        Uuid fid = from->id;
        if (port.master || port.bus) {
            m.item ("Route " + from->name + " to " + here, [this, fid, port] { route (fid, port); });
            m.item ("Route Only " + from->name + " to " + here, [this, s, fid, port] {
                // Everything else that played into it goes back to the master.
                if (port.bus) {
                    std::vector<Uuid> others;
                    for (auto& t : s->project.tracks) if (t.groupID == port.bus && t.id != fid) others.push_back (t.id);
                    if (! others.empty()) setGroup (*s, std::nullopt, others);
                }
                route (fid, port);
            }, ! port.master);
        } else if (port.track) {
            Uuid target = *port.track;
            m.item ("Sidechain " + from->name + " to " + here, [s, target, fid] { setDucking (*s, target, true, std::nullopt, std::optional<std::optional<Uuid>> (fid)); });
            m.item ("Sidechain Only " + from->name + " to " + here, [s, target, fid] {
                // Its other sidechains come off first.
                std::vector<Uuid> off;
                for (auto& t : s->project.tracks) if (t.duck && t.duck->source == fid && t.id != target) off.push_back (t.id);
                for (auto& id : off) setDucking (*s, id, false);
                setDucking (*s, target, true, std::nullopt, std::optional<std::optional<Uuid>> (fid));
            });
        }
        m.separator();
    } else if (! from) {
        m.heading ("Select a track first, then right-click where it should go");
        m.separator();
    }
    if (port.track) {
        if (auto* t = findTrack (p, *port.track)) {
            Uuid id = t->id;
            std::string name = t->name;
            m.item ("Send " + name + " Straight to the Master", [s, id] { setGroup (*s, std::nullopt, { id }); }, t->groupID.has_value());
            m.item ("Remove Sidechain from " + name, [s, id] { setDucking (*s, id, false); }, t->duck.has_value());
            m.item ("New Bus for " + name + "\xe2\x80\xa6", [this, s, id, at] {
                if (auto* h = host (this))
                    h->ask (this, { at.x - 1, at.y - 1, 2, 2 }, "Name the bus", "", nextBusName (s->project), [s, id] (std::string name) { setGroup (*s, name, { id }); });
            });
            m.separator();
        }
    } else if (port.bus) {
        Uuid bus = *port.bus;
        m.item ("Send Everything on " + here + " to the Master", [s, bus] { ungroup (*s, bus); });
        m.separator();
    }
    int shape = cableShape (store), look = cableLook (store);
    auto restyle = [this] { wake(); redraw(); };
    m.sub ("Cable Shape", Menu()
        .item ("Hanging", [s, restyle] { setCableShape (*s, 0); restyle(); }, true, shape == 0)
        .item ("Stepped", [s, restyle] { setCableShape (*s, 2); restyle(); }, true, shape == 2));
    m.sub ("Cable Look", Menu()
        .item ("Fading", [s, restyle] { setCableLook (*s, 0); restyle(); }, true, look == 0)
        .item ("Dotted", [s, restyle] { setCableLook (*s, 1); restyle(); }, true, look == 1)
        .item ("Flat Colour", [s, restyle] { setCableLook (*s, 2); restyle(); }, true, look == 2));
    m.show (this, at);
}

} // namespace mt::mixer
