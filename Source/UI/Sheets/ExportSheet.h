// Export (Panels.swift ExportSheet): every format on one line, only the chosen one spelled out; the name it is saved
// under; where it goes; and the export itself, run on a thread of its own with a spinner while it works. The formats
// and the files are Exporter's (Engine/Exporter.h); the sheet only drives it.
#pragma once
#include "Sheet.h"
#include "Engine/Exporter.h"
#include <atomic>

namespace mt {

class ExportSheet : public Sheet {
public:
    explicit ExportSheet (Store&);
    ~ExportSheet() override;
    bool canDismiss() const override { return ! working; }
    void opened() override;
    void confirm() override;

    /// Where exports go: the folder chosen in Settings, or the session's own Exports folder.
    static Path exportsFolder (Store&);

private:
    class Formats;
    std::string usualName() const;
    Path target() const;
    void choose (ExportFormat);
    void run();
    std::unique_ptr<Formats> list;
    ExportFormat format = ExportFormat::stereo;
    Field name { "" };
    std::string lastUsual;
    PillButton change { "Change\xe2\x80\xa6" }, cancel { "Cancel" }, go { "Export", true }, reveal { "Show in Explorer" };
    Spinner spinner;
    visage::Frame buttons;
    bool working = false;
    std::optional<std::pair<Path, std::string>> result;
    std::optional<std::string> failure;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
};

/// The export format that matches the session's mix format (MixFormat.export).
ExportFormat exportFor (MixFormat);

} // namespace mt
