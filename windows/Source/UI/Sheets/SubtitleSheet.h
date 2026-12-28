// The subtitle settings (Subtitles.swift SubtitlePanel, a popover from the button on the picture on the Mac; a sheet
// here, opened by the same button): show or hide them, which words (original, romanised, English, both), the size,
// the plate behind them and the strength of the words, where they stand, and Make Subtitles / Add English.
#pragma once
#include "Sheet.h"

namespace mt {

class SubtitleSheet : public Sheet {
public:
    explicit SubtitleSheet (Store&);
    ~SubtitleSheet() override;
    void confirm() override { if (dismiss) dismiss(); }

    /// True while subtitles are being made or translated (the work outlives the sheet).
    static bool working();

private:
    void refresh();
    void run (bool make);
    mixer::Switch show;
    SegmentedPill mode { { "Original", "Romanised", "English", "Both" }, 72, 24, 11.5f };
    SegmentedPill place { { "Bottom", "Top", "Left", "Right" }, 64, 24, 11.5f };
    Slide size { 12, 44 }, back { 0, 0.9 }, ink { 0.35, 1 };
    PillButton make { "Make Subtitles", true }, english { "Add English" }, close { "Close" };
    Spinner spinner;
    visage::Frame buttons;
    int token = 0;
};

} // namespace mt
