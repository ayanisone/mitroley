// The patch bay under the strips (Mixer.swift Cables and CableSim): a jack under every strip and a cable from each
// track to where it plays into. Pull a plug out of a track's jack and carry it to a bus or the master to send it there,
// or onto another track to sidechain (that track then dips while this one is heard; the same drag again takes it off).
// Take any cable by its middle and it follows the hand, then swings back. Solid cables carry sound; dashed ones are
// sidechains. Right-click a jack for the routing menu and how the cables look. Each cable's middle is a weight on a
// spring; the clock runs only while something moves.
#pragma once

#include "MixerCommon.h"

namespace mt::mixer {

/// Where the jacks sit: the strip width, the gap between strips, the extra step at a divider, the master's width.
struct PortGeometry { float w = 64, gap = 0, divider = 10, master = 84; };

/// The cables' motion: every cable hangs from its two jacks and its middle is a weight on a spring, so it sways when it
/// is replugged, dragged or brushed by the pointer, then settles.
class CableSim {
public:
    struct Body { visage::Point p, v; };
    /// Where a cable's middle is now. A cable seen for the first time starts at its jack and falls into place.
    visage::Point middle (const std::string& key, visage::Point rest, visage::Point start);
    /// Advances by dt seconds. Returns true while anything still moves.
    bool step (double dt);
    void forget (const std::string& key) { bodies.erase (key); rests.erase (key); }
    /// Drops every cable not seen since the last call.
    void keepOnly (const std::set<std::string>& keys);
    const Body* body (const std::string& key) const { auto it = bodies.find (key); return it == bodies.end() ? nullptr : &it->second; }
    std::optional<visage::Point> pointer;
    std::optional<std::pair<std::string, visage::Point>> held;
private:
    std::map<std::string, Body> bodies;
    std::map<std::string, visage::Point> rests;
};

class Cables : public visage::Frame {
public:
    Cables (Store&, bool console);
    std::function<PortGeometry()> geometry;
    float preferredHeight() const { return console ? 54.0f : 74.0f; }
    float contentWidth();
    /// Something changed (routing, selection, look): let the cables settle into their new places.
    void wake();

    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;

private:
    struct Port { float x; std::optional<Uuid> track, bus; bool master = false; };
    /// One cable: where it runs, its colours at each end, and the track whose output it is (those can be replugged).
    struct Link { std::string key; visage::Point a, b; Colour color, end; bool strong, dashed; std::optional<Uuid> track; };
    struct Carry { int from; visage::Point at; };

    std::vector<Port> ports();
    std::vector<Link> links (const std::vector<Port>&, const std::optional<Uuid>& selected);
    std::optional<int> nearest (const std::vector<Port>&, float x, float within = 26);
    std::optional<int> jack (const std::vector<Port>&, visage::Point);
    const Link* cableAt (visage::Point, const std::vector<Link>&);
    float sag (const Link&) const;
    std::optional<Uuid> selectedTrack() const;
    std::optional<Carry> carried (const std::vector<Port>&);
    Colour portColour (const Port&) const;
    void showMenu (const Port&, visage::Point at);
    void route (const Uuid& id, const Port& to);
    void tap (const std::vector<Port>&, float x);

    Store& store;
    bool console;
    CableSim sim;
    bool running = false;
    double last = 0;
    std::optional<Carry> pulling;
    struct Holding { std::string key; std::optional<Uuid> track; visage::Point at; };
    std::optional<Holding> holding;
    std::optional<int> overPort;
    bool overCable = false;
    visage::Point downAt;
    static constexpr float top = 12;
};

} // namespace mt::mixer
