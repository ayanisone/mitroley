// The open sessions as tabs at the top of the window (MainView.swift's SessionTabs): one is shown at a time; picking
// another saves this one and opens that. Every tab is a capsule 26 tall with the same 11 of room either side of its
// label, the row has the same 3 inset at both ends, and the close button lies over a tab's right end on hover and
// takes no room of its own, so labels never shift. A + at the end opens another session in a new tab.
#pragma once
#include "UI/Look/Glass.h"
#include "Store.h"

namespace mt {

class SessionTabs : public GlassPanel {
public:
    explicit SessionTabs (Store&);
    static constexpr float h = 34;
    float idealWidth() const;
    void draw (visage::Canvas&) override;
    void mouseMove (const visage::MouseEvent&) override;
    void mouseExit (const visage::MouseEvent&) override;
    void mouseDown (const visage::MouseEvent&) override;

private:
    struct Place { float x, w; };
    std::vector<Place> places() const;
    static std::string label (const Path&);
    int tabAt (float x) const;          // -1 for none, tabs.size() for the +
    bool onClose (int tab, float x) const;
    Store& store;
    int over = -1;
};

} // namespace mt
