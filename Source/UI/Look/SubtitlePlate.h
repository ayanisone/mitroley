// The subtitle on the picture (Subtitles.swift SubtitleOverlay and SubtitleButton). The plate is a frame of its own,
// sized to the words, so the picture under it keeps every click. It reads the playhead by itself (only while playing,
// or when the store changes), so nothing else is redrawn with it. It stands in one of four places measured from the
// picture itself, or wherever it has been dragged to; double-click puts it back at the bottom. The look is kept in
// Settings under the Mac's names: subtitleMode, subtitleSize, subtitleBack, subtitleInk, subtitlePlace, subtitleX/Y.
#pragma once
#include "Controls.h"

namespace mt {

class SubtitlePlate : public visage::Frame {
public:
    explicit SubtitlePlate (Store&);
    ~SubtitlePlate() override;
    /// The space the picture is fitted in, and the picture inside it, in the parent's coordinates.
    void place (visage::Bounds space, visage::Bounds picture);
    /// Looks at the playhead and the settings again, and moves or hides itself to suit.
    void refresh();

    /// Where the plate goes for words of this size, in a space with the picture in it (all in the same coordinates).
    /// Public so the offline checks can look at the placing.
    static visage::Bounds placeIn (const std::string& where, float w, float h, visage::Bounds space, visage::Bounds picture, float x, float y);
    static constexpr float gap = 12;

    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseDrag (const visage::MouseEvent&) override;
    void mouseUp (const visage::MouseEvent&) override;

private:
    struct Layout { std::vector<std::string> top, main; float w = 0, h = 0, size = 20; };
    Layout layoutFor (const std::string& top, const std::string& main, float maxWidth) const;
    bool tick (double);
    Store& store;
    int token = 0;
    visage::Bounds space, picture;
    Layout shown;
    std::string shownKey;
    std::optional<visage::Point> held;   // where its middle is while dragged, in the parent's coordinates
    visage::Point grabOffset;
    FrameClock clock;
};

/// The small captions button on the picture that opens the subtitle settings.
class SubtitleButton : public Pressable {
public:
    explicit SubtitleButton (Store&);
    void draw (visage::Canvas&) override;
private:
    Store& store;
};

} // namespace mt
