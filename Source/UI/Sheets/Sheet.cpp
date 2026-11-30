#include "Sheet.h"
#include "SettingsSheet.h"
#include "ExportSheet.h"
#include "CutCheckSheet.h"
#include "DubSheet.h"
#include "SubtitleSheet.h"
#include "UI/Look/Glass.h"

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <commdlg.h>
#endif

namespace mt {

// MARK: - Sheet

Sheet::~Sheet() = default;

Sheet::Row& Sheet::title (std::string t) { rows.push_back ({ Row::Kind::title, [t] { return t; } }); rows.back().height = 26; return rows.back(); }
Sheet::Row& Sheet::section (std::string t) { rows.push_back ({ Row::Kind::section, [t] { return t; } }); rows.back().height = 14; rows.back().gap = 4; return rows.back(); }
Sheet::Row& Sheet::text (std::function<std::string()> t, std::function<visage::Color()> colour) {
    rows.push_back ({ Row::Kind::text, std::move (t) });
    rows.back().colour = colour ? std::move (colour) : [] { return vc (Theme::secondary()); };
    return rows.back();
}
Sheet::Row& Sheet::control (visage::Frame& f, float height, float width) {
    if (! f.parent()) addChild (&f);
    rows.push_back ({ Row::Kind::control, {}, &f, height, width });
    return rows.back();
}
Sheet::Row& Sheet::labelled (std::string label, visage::Frame& f, float height, float width) {
    if (! f.parent()) addChild (&f);
    rows.push_back ({ Row::Kind::labelled, [label] { return label; }, &f, height, width });
    return rows.back();
}

float Sheet::layoutRows() {
    const float w = sheetWidth - 2 * pad;
    float y = pad;
    bool first = true;
    for (auto& r : rows) {
        const bool on = ! r.shown || r.shown();
        if (r.frame) r.frame->setVisible (on);
        if (! on) { r.h = 0; continue; }
        if (! first) y += spacing + r.gap;
        first = false;
        r.y = y;
        switch (r.kind) {
            case Row::Kind::title: case Row::Kind::section: r.h = r.height; break;
            case Row::Kind::text: {
                auto t = r.text ? r.text() : std::string();
                r.h = t.empty() ? 0 : (float) wrapText (t, 11.5f, w).size() * 15.5f;
                if (t.empty()) y -= spacing;
                break;
            }
            case Row::Kind::control: {
                const float cw = r.width > 0 ? r.width : w;
                r.frame->setBounds (r.alignRight ? pad + w - cw : pad, y, cw, r.height);
                r.h = r.height;
                break;
            }
            case Row::Kind::labelled:
                r.frame->setBounds (pad + w - r.width, y, r.width, r.height);
                r.h = r.height;
                break;
        }
        y += r.h;
    }
    return y + pad;
}

void Sheet::relayout() {
    layoutRows();
    redraw();
    if (onHeightChange) onHeightChange();
}

void Sheet::draw (visage::Canvas& c) {
    const float w = sheetWidth - 2 * pad;
    for (auto& r : rows) {
        if (r.shown && ! r.shown()) continue;
        switch (r.kind) {
            case Row::Kind::title: drawText (c, r.text(), 20, true, white (1), pad, r.y, w, r.h); break;
            case Row::Kind::section: drawTracked (c, upper (r.text()), 10, 0.8f, vc (Theme::tertiary()), pad, r.y, w, r.h); break;
            case Row::Kind::text: {
                auto lines = wrapText (r.text(), 11.5f, w);
                for (size_t i = 0; i < lines.size(); ++i) drawText (c, lines[i], 11.5f, false, r.colour(), pad, r.y + 15.5f * (float) i, w, 15.5f);
                break;
            }
            case Row::Kind::labelled: drawText (c, r.text(), 12, false, white (0.92f), pad, r.y, w - r.width - 8, r.h); break;
            case Row::Kind::control: break;
        }
    }
}

// MARK: - Layer

SheetLayer::SheetLayer (Store& s) : store (s) {
    setVisible (false);
    setAcceptsKeystrokes (true);
    addChild (&scroller);
    token = store.listen ([this] { storeChanged(); });
    shown = this;
}

SheetLayer::~SheetLayer() {
    if (shown == this) shown = nullptr;
    store.unlisten (token);
    scroller.setContent (nullptr);
}

void SheetLayer::storeChanged() {
    // The window's keys (Ctrl+E, Ctrl+,) and the toolbar set these; the layer shows what they ask for.
    if (store.showExport && which != "export") open ("export");
    else if (store.showSettings && which != "settings" && which != "export") open ("settings");
    if (sheet) sheet->redraw();
}

void SheetLayer::open (const std::string& w) {
    if (sheet && ! sheet->canDismiss()) return;
    scroller.setContent (nullptr);
    sheet.reset();
    which = w;
    if (w == "settings") sheet = std::make_unique<SettingsSheet> (store);
    else if (w == "export") sheet = std::make_unique<ExportSheet> (store);
    else if (w == "cutcheck") sheet = std::make_unique<CutCheckSheet> (store);
    else if (w == "dub") sheet = std::make_unique<DubSheet> (store);
    else if (w == "subtitles") sheet = std::make_unique<SubtitleSheet> (store);
    if (! sheet) { which.clear(); return; }
    store.showExport = w == "export";
    store.showSettings = w == "settings";
    sheet->dismiss = [this] { visage::runOnEventThread ([this] { close(); }); };
    sheet->onHeightChange = [this] { place(); };
    scroller.setContent (sheet.get());
    setVisible (true);
    place();
    requestKeyboardFocus();
    sheet->opened();
    redraw();
}

void SheetLayer::close() {
    if (! sheet) return;
    scroller.setContent (nullptr);
    sheet.reset();
    which.clear();
    store.showExport = store.showSettings = false;
    setVisible (false);
    // The keys go back to the window behind.
    if (parent()) parent()->requestKeyboardFocus();
    store.changed();
}

void SheetLayer::resized() { place(); }

void SheetLayer::place() {
    if (! sheet) return;
    const float w = sheet->sheetWidth;
    const float need = sheet->layoutRows();
    const float h = std::min (need, std::max (200.0f, height() - 90));
    box = { std::round (width() / 2 - w / 2), std::round (std::max (20.0f, (height() - h) / 2 - 10)), w, h };
    scroller.setBounds (box.x(), box.y(), box.width(), box.height());
    scroller.setContentSize (w, need);
    redraw();
}

void SheetLayer::draw (visage::Canvas& c) {
    c.setColor (black (0.42f));
    c.fill (0, 0, width(), height());
    if (! sheet) return;
    GlassPanel::drawShadow (c, box.x(), box.y(), box.width(), box.height(), 14);
    c.setColor (vc (Theme::current().panel.mix (Colour::hex (0xffffff), 0.03)));
    c.roundedRectangle (box.x(), box.y(), box.width(), box.height(), 14);
    c.setColor (white (0.12f));
    c.roundedRectangleBorder (box.x(), box.y(), box.width(), box.height(), 14, 1);
}

bool SheetLayer::keyPress (const visage::KeyEvent& k) {
    if (! sheet) return false;
    if (k.keyCode() == visage::KeyCode::Escape) { if (sheet->canDismiss()) close(); return true; }
    if (k.keyCode() == visage::KeyCode::Return) { sheet->confirm(); return true; }
    return true;   // the window behind takes no keys while a sheet is up
}

// MARK: - Picker

Picker::Picker (std::vector<Option> o, std::function<std::string()> g, std::function<void (const std::string&)> s)
    : options (std::move (o)), get (std::move (g)), set (std::move (s)) {
    setIcon (Icon::chevronUpDown);
    refresh();
    onClick = [this] {
        mixer::Menu m;
        const auto now = get();
        for (auto& op : options) {
            auto v = op.value;
            m.item (op.label, [this, v] { set (v); refresh(); }, true, v == now);
        }
        m.show (this, { 0, height() });
    };
}

void Picker::refresh() {
    const auto now = get();
    std::string label = now;
    for (auto& op : options) if (op.value == now) label = op.label;
    setText (label);
}

void Picker::draw (visage::Canvas& c) { PillButton::draw (c); }

// MARK: - Field

Field::Field (const std::string& placeholder, bool secret) {
    editor.setFont (uiFont (12.5f));
    editor.setTextFieldEntry();
    editor.setDefaultText (placeholder);
    editor.setBackgroundRounding (0);
    if (secret) editor.setPassword ('*');
    addChild (&editor);
}

void Field::draw (visage::Canvas& c) {
    c.setColor (white (0.06f));
    c.roundedRectangle (0, 0, width(), height(), 7);
    c.setColor (white (editor.hasKeyboardFocus() ? 0.28f : 0.12f));
    c.roundedRectangleBorder (0, 0, width(), height(), 7, 1);
}

// MARK: - Spinner

Spinner::Spinner() : clock ([this] (double dt) { angle += dt * 5.5; redraw(); return running && isVisible(); }) { setIgnoresMouseEvents (true, false); }

void Spinner::setRunning (bool r) {
    running = r;
    setVisible (r);
    if (r) clock.kick();
}

void Spinner::draw (visage::Canvas& c) {
    if (! running) return;
    const float s = std::min (width(), height()), cx = width() / 2, cy = height() / 2, r = s / 2 - 2;
    for (int i = 0; i < 8; ++i) {
        const double a = angle + i * pi / 4;
        c.setColor (white (0.15f + 0.1f * (float) i));
        c.circle (cx + (float) std::cos (a) * r - 1.5f, cy + (float) std::sin (a) * r - 1.5f, 3);
    }
}

// MARK: - System dialogs

namespace Sheets {

std::optional<Path> chooseFolder (const std::string& title, const Path& start) {
#ifdef _WIN32
    IFileOpenDialog* dlg = nullptr;
    if (FAILED (CoCreateInstance (CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (&dlg)))) return {};
    DWORD opts = 0;
    dlg->GetOptions (&opts);
    dlg->SetOptions (opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    auto wt = pathFrom (title).wstring();
    dlg->SetTitle (wt.c_str());
    IShellItem* folder = nullptr;
    if (! start.empty() && SUCCEEDED (SHCreateItemFromParsingName (start.wstring().c_str(), nullptr, IID_PPV_ARGS (&folder)))) { dlg->SetFolder (folder); folder->Release(); }
    std::optional<Path> out;
    if (SUCCEEDED (dlg->Show ((HWND) Look::nativeWindow()))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED (dlg->GetResult (&item))) {
            PWSTR p = nullptr;
            if (SUCCEEDED (item->GetDisplayName (SIGDN_FILESYSPATH, &p))) { out = Path (p); CoTaskMemFree (p); }
            item->Release();
        }
    }
    dlg->Release();
    return out;
#else
    return {};
#endif
}

std::optional<Path> chooseVideo (const std::string& title) {
#ifdef _WIN32
    wchar_t file[MAX_PATH * 4] = {};
    auto wt = pathFrom (title).wstring();
    OPENFILENAMEW o {};
    o.lStructSize = sizeof (o);
    o.hwndOwner = (HWND) Look::nativeWindow();
    o.lpstrFilter = L"Video (mp4, mov, m4v)\0*.mp4;*.mov;*.m4v\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = (DWORD) std::size (file);
    o.lpstrTitle = wt.c_str();
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW (&o)) return Path (file);
#endif
    return {};
}

void reveal (const Path& p) {
#ifdef _WIN32
    if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW (p.wstring().c_str())) {
        SHOpenFolderAndSelectItems (pidl, 0, nullptr, 0);
        ILFree (pidl);
    }
#endif
}

std::string shortPath (const Path& p) {
    auto s = utf8 (p);
#ifdef _WIN32
    if (const auto home = envVar ("USERPROFILE"); ! home.empty() && startsWith (s, home)) return "~" + s.substr (home.size());
#endif
    return s;
}

} // namespace Sheets

} // namespace mt
