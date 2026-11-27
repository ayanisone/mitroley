// Check the mix (CutCheck.swift CutCheckSheet): plays the whole mix through once, silently, and lists what a viewer
// would hear as a mistake at the cuts and at both ends. Click a finding to go there. The analysis is DSP/Analysis.
#pragma once
#include "Sheet.h"
#include "DSP/Analysis.h"
#include <atomic>

namespace mt {

class CutCheckSheet : public Sheet {
public:
    explicit CutCheckSheet (Store&);
    ~CutCheckSheet() override;
    void opened() override { run(); }
    void confirm() override { if (dismiss) dismiss(); }

    /// Renders the mix once with the film's own sound and looks it over (Store.checkCuts). Off the UI thread.
    static std::vector<CutFinding> check (const Project&, const Path& folder);

private:
    class List;
    void run();
    std::unique_ptr<List> list;
    PillButton again { "Check Again" }, done { "Done", true };
    Spinner spinner;
    visage::Frame buttons;
    std::optional<std::vector<CutFinding>> findings;
    std::optional<std::string> failure;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
};

} // namespace mt
