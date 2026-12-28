#include "ExportSheet.h"
#include "Engine/MixGraph.h"
#include <thread>

namespace mt {

ExportFormat exportFor (MixFormat f) {
    switch (f) {
        case MixFormat::atmos714: return ExportFormat::bed714;
        case MixFormat::surround51: return ExportFormat::surround51;
        case MixFormat::binaural: return ExportFormat::binaural;
        case MixFormat::stereo: return ExportFormat::stereo;
    }
    return ExportFormat::stereo;
}

Path ExportSheet::exportsFolder (Store& s) {
    auto chosen = s.settings().string ("exportsFolder");
    if (! chosen.empty()) return pathFrom (chosen);
    return s.folder / "Exports";
}

namespace {
constexpr float kWidth = 480;

std::string tidy (std::string s) {
    for (auto& ch : s) if (std::string_view ("\\/:*?\"<>|").find (ch) != std::string_view::npos) ch = '-';
    return trim (s);
}

Path videoPath (Store& s) {
    if (! s.project.video || s.project.video->path.empty()) return {};
    auto p = pathFrom (s.project.video->path);
    return p.is_absolute() ? p : s.folder / p;
}
}

/// Every format on one line; only the chosen one spells itself out.
class ExportSheet::Formats : public visage::Frame {
public:
    explicit Formats (ExportSheet& o) : owner (o) {}
    static constexpr float line = 34, detailLine = 15.5f;
    float idealHeight (float w) {
        float h = 0;
        for (auto f : allExportFormats()) h += rowHeight (f, w) + 5;
        return std::max (0.0f, h - 5);
    }
    bool unavailable (ExportFormat f) const { return f == ExportFormat::movie && ! owner.store.project.video; }
    float rowHeight (ExportFormat f, float w) const {
        if (f != owner.format && ! unavailable (f)) return line;
        auto d = unavailable (f) ? std::string ("Needs a video in the session") : detail (f);
        return line - 6 + (float) wrapText (d, 11.5f, w - 44).size() * detailLine + 6;
    }
    void draw (visage::Canvas& c) override {
        float y = 0;
        const auto session = exportFor (owner.store.project.format());
        for (auto f : allExportFormats()) {
            const float h = rowHeight (f, width());
            const bool on = f == owner.format, off = unavailable (f);
            const float a = off ? 0.45f : 1.0f;
            c.setColor (on ? vc (Theme::accent().opacity (0.12)) : white (0.045f));
            c.roundedRectangle (0, y, width(), h, 9);
            // The radio mark.
            const float cx = 19, cy = y + 17;
            c.setColor (on ? vc (Theme::accent()) : vc (Theme::tertiary().opacity (a)));
            c.ring (cx - 7, cy - 7, 14, 1.3f);
            if (on) c.circle (cx - 3.5f, cy - 3.5f, 7);
            const auto t = mt::title (f);
            drawText (c, t, 12.5f, true, white (a), 36, y + 8, width() - 40, 18);
            if (f == session) {
                const float tx = 36 + textWidth (t, 12.5f, true) + 8, bw = textWidth ("Session format", 9.5f, true) + 12;
                c.setColor (vc (Theme::accent().opacity (0.15)));
                c.roundedRectangle (tx, y + 9, bw, 16, 8);
                drawText (c, "Session format", 9.5f, true, vc (Theme::accent()), tx, y + 9, bw, 16, visage::Font::kCenter);
            }
            if (on || off) {
                auto lines = wrapText (off ? std::string ("Needs a video in the session") : detail (f), 11.5f, width() - 44);
                for (size_t i = 0; i < lines.size(); ++i)
                    drawText (c, lines[i], 11.5f, false, vc (Theme::secondary()), 36, y + 28 + detailLine * (float) i, width() - 44, detailLine);
            }
            y += h + 5;
        }
    }
    void mouseDown (const visage::MouseEvent& e) override {
        float y = 0;
        for (auto f : allExportFormats()) {
            const float h = rowHeight (f, width());
            if (e.position.y >= y && e.position.y < y + h) { if (! unavailable (f) && ! owner.working) owner.choose (f); return; }
            y += h + 5;
        }
    }
    ExportSheet& owner;
};

ExportSheet::ExportSheet (Store& s) : Sheet (s, kWidth), list (std::make_unique<Formats> (*this)) {
    format = exportFor (store.project.format());
    lastUsual = usualName();
    name.setText (lastUsual);
    name.editor.onTextChange() = [this] { result.reset(); failure.reset(); relayout(); };
    name.editor.onEnterKey() = [this] { confirm(); };
    name.editor.onEscapeKey() = [this] { if (! working && dismiss) dismiss(); };
    change.onClick = [this] {
        if (auto p = Sheets::chooseFolder ("Choose the folder exports are written to.", exportsFolder (store))) {
            store.settings().set ("exportsFolder", utf8 (*p));
            store.settings().save();
            relayout();
        }
    };
    cancel.onClick = [this] { if (! working && dismiss) dismiss(); };
    go.onClick = [this] { run(); };
    reveal.onClick = [this] { if (result) Sheets::reveal (result->first); };
    for (auto* b : { &cancel, &go, &reveal }) buttons.addChild (b);
    buttons.addChild (&spinner);
    spinner.setRunning (false);
    buttons.onResize() += [this] {
        const float w = buttons.width();
        go.setBounds (w - 84, 0, 84, PillButton::kHeight);
        reveal.setBounds (w - 140, 0, 140, PillButton::kHeight);
        cancel.setBounds ((result ? w - 140 : w - 84) - 8 - 80, 0, 80, PillButton::kHeight);
        spinner.setBounds (0, 4, 20, 20);
    };

    title ("Export");
    control (*list, 100);
    auto& n = labelled ("Save as", name, 28, kWidth - 2 * pad - 120);
    n.text = [this] { return "Save as   " + std::string (isFolder (format) ? "(folder)" : "." + extension (format)); };
    text ([this] { return ! result && std::filesystem::exists (target()) ? std::string ("A file with this name is already there and will be replaced.") : std::string(); });
    auto& f = labelled ("", change, PillButton::kHeight, 92);
    f.text = [this] { return Sheets::shortPath (exportsFolder (store)); };
    text ([this] { return result ? utf8 (result->first.filename()) + " \xc2\xb7 " + result->second : std::string(); }, [] { return vc (Colour::hex (0x4dd980)); });
    text ([this] { return failure.value_or (""); }, [] { return vc (Theme::danger()); });
    control (buttons, PillButton::kHeight);
}

ExportSheet::~ExportSheet() { *alive = false; }

void ExportSheet::opened() {
    for (auto& r : rows) if (r.frame == list.get()) r.height = list->idealHeight (sheetWidth - 2 * pad);
    reveal.setVisible (false);
    relayout();
}

std::string ExportSheet::usualName() const {
    return isFolder (format) ? store.project.name + " " + suffix (format) : store.project.name + "." + suffix (format);
}

Path ExportSheet::target() const {
    const auto typed = trim (name.text());
    const auto base = typed.empty() ? usualName() : tidy (typed);
    return exportsFolder (store) / pathFrom (isFolder (format) ? base : base + "." + extension (format));
}

void ExportSheet::choose (ExportFormat f) {
    format = f;
    result.reset(); failure.reset();
    // The name follows the format until it is changed by hand.
    const auto now = trim (name.text());
    if (now == lastUsual || now.empty()) name.setText (usualName());
    lastUsual = usualName();
    for (auto& r : rows) if (r.frame == list.get()) r.height = list->idealHeight (sheetWidth - 2 * pad);
    list->redraw();
    relayout();
}

void ExportSheet::confirm() { if (! working && ! result) run(); }

void ExportSheet::run() {
    if (working) return;
    working = true;
    failure.reset();
    result.reset();
    store.capturePluginStates();
    const Project p = store.project;
    const Path to = target(), video = videoPath (store), folder = store.folder;
    const ExportFormat fmtNow = format;
    store.busy = "Exporting " + lower (mt::title (format));
    store.changed();
    spinner.setRunning (true);
    go.setEnabled (false);
    cancel.setEnabled (false);
    relayout();
    auto flag = alive;
    Store* st = &store;
    std::thread ([this, flag, st, p, to, video, folder, fmtNow] {
        std::string summary, problem;
        try {
            std::error_code ec;
            std::filesystem::create_directories (to.parent_path(), ec);
            summary = Exporter::run (p, fmtNow, to, video, resolverFor (folder));
        } catch (const std::exception& e) { problem = e.what(); }
        visage::runOnEventThread ([this, flag, st, to, summary, problem] {
            st->busy.clear();
            if (problem.empty()) st->say ("Exported " + utf8 (to.filename()));
            else st->say (problem, true);
            if (! *flag) return;   // the sheet was put away meanwhile
            working = false;
            spinner.setRunning (false);
            go.setEnabled (true);
            cancel.setEnabled (true);
            if (problem.empty()) result = std::make_pair (to, summary); else failure = problem;
            go.setVisible (! result);
            reveal.setVisible (result.has_value());
            cancel.setText (result ? "Done" : "Cancel");
            buttons.setBounds (buttons.bounds());
            relayout();
        });
    }).detach();
}

} // namespace mt
