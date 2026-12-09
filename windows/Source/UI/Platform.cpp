#include "Platform.h"
#include "UI/Look/Look.h"

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#endif

namespace mt::Platform {

#ifdef _WIN32
namespace {

std::wstring wide (const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar (CP_UTF8, 0, s.data(), (int) s.size(), nullptr, 0);
    std::wstring w ((size_t) n, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, s.data(), (int) s.size(), w.data(), n);
    return w;
}

struct Com {
    bool ok;
    Com() : ok (SUCCEEDED (CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {}
    ~Com() { if (ok) CoUninitialize(); }
};

template <typename T> struct Ptr {
    T* p = nullptr;
    ~Ptr() { if (p) p->Release(); }
    T* operator->() const { return p; }
    T** put() { return &p; }
};

HWND owner() { return (HWND) Look::nativeWindow(); }

void setStart (IFileDialog* d, const Path& start) {
    if (start.empty()) return;
    std::error_code ec;
    if (! std::filesystem::is_directory (start, ec)) return;
    Ptr<IShellItem> item;
    if (SUCCEEDED (SHCreateItemFromParsingName (start.wstring().c_str(), nullptr, IID_PPV_ARGS (item.put())))) d->SetFolder (item.p);
}

void setKinds (IFileDialog* d, const std::vector<FileKind>& kinds, std::vector<std::wstring>& keep) {
    if (kinds.empty()) return;
    std::vector<COMDLG_FILTERSPEC> spec;
    for (auto& k : kinds) { keep.push_back (wide (k.name)); keep.push_back (wide (k.patterns)); }
    for (size_t i = 0; i < kinds.size(); ++i) spec.push_back ({ keep[i * 2].c_str(), keep[i * 2 + 1].c_str() });
    d->SetFileTypes ((UINT) spec.size(), spec.data());
}

std::optional<Path> pathOf (IShellItem* item) {
    PWSTR s = nullptr;
    if (FAILED (item->GetDisplayName (SIGDN_FILESYSPATH, &s)) || ! s) return std::nullopt;
    Path p (s);
    CoTaskMemFree (s);
    return p;
}

} // namespace

std::optional<Path> chooseFolder (const std::string& title, const Path& start) {
    Com com;
    Ptr<IFileOpenDialog> d;
    if (FAILED (CoCreateInstance (CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (d.put())))) return std::nullopt;
    DWORD o = 0;
    d->GetOptions (&o);
    d->SetOptions (o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    d->SetTitle (wide (title).c_str());
    d->SetOkButtonLabel (L"Choose");
    setStart (d.p, start);
    if (d->Show (owner()) != S_OK) return std::nullopt;
    Ptr<IShellItem> item;
    if (FAILED (d->GetResult (item.put()))) return std::nullopt;
    return pathOf (item.p);
}

std::vector<Path> chooseFiles (const std::string& title, const std::vector<FileKind>& kinds, bool many, const Path& start) {
    Com com;
    std::vector<Path> out;
    Ptr<IFileOpenDialog> d;
    if (FAILED (CoCreateInstance (CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (d.put())))) return out;
    DWORD o = 0;
    d->GetOptions (&o);
    d->SetOptions (o | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | (many ? FOS_ALLOWMULTISELECT : 0));
    d->SetTitle (wide (title).c_str());
    std::vector<std::wstring> keep;
    setKinds (d.p, kinds, keep);
    setStart (d.p, start);
    if (d->Show (owner()) != S_OK) return out;
    Ptr<IShellItemArray> items;
    if (FAILED (d->GetResults (items.put()))) return out;
    DWORD n = 0;
    items->GetCount (&n);
    for (DWORD i = 0; i < n; ++i) {
        Ptr<IShellItem> item;
        if (SUCCEEDED (items->GetItemAt (i, item.put())))
            if (auto p = pathOf (item.p)) out.push_back (*p);
    }
    return out;
}

std::optional<Path> chooseSave (const std::string& title, const std::string& name, const Path& start, const std::vector<FileKind>& kinds) {
    Com com;
    Ptr<IFileSaveDialog> d;
    if (FAILED (CoCreateInstance (CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (d.put())))) return std::nullopt;
    DWORD o = 0;
    d->GetOptions (&o);
    d->SetOptions (o | FOS_FORCEFILESYSTEM);
    d->SetTitle (wide (title).c_str());
    d->SetFileName (wide (name).c_str());
    std::vector<std::wstring> keep;
    setKinds (d.p, kinds, keep);
    setStart (d.p, start);
    if (d->Show (owner()) != S_OK) return std::nullopt;
    Ptr<IShellItem> item;
    if (FAILED (d->GetResult (item.put()))) return std::nullopt;
    return pathOf (item.p);
}

void showInExplorer (const Path& p) {
    std::wstring args = L"/select,\"" + p.wstring() + L"\"";
    ShellExecuteW (nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void openPath (const Path& p) { ShellExecuteW (nullptr, L"open", p.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

namespace {
// The text box, laid out in a dialog template built in memory (no resource file).
struct Ask { std::wstring title, info, value, set; std::optional<std::string> result; };

void putWords (std::vector<WORD>& t, const std::wstring& s) { for (wchar_t c : s) t.push_back ((WORD) c); t.push_back (0); }
void align (std::vector<WORD>& t) { if (t.size() % 2) t.push_back (0); }
void item (std::vector<WORD>& t, DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls, const std::wstring& text) {
    align (t);
    DLGITEMTEMPLATE it { style | WS_CHILD | WS_VISIBLE, 0, x, y, cx, cy, id };
    auto* p = (WORD*) &it;
    t.insert (t.end(), p, p + sizeof (it) / sizeof (WORD));
    t.push_back (0xFFFF); t.push_back (cls);
    putWords (t, text);
    t.push_back (0);
}

INT_PTR CALLBACK askProc (HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW (h, DWLP_USER, lp);
        auto* a = (Ask*) lp;
        SetWindowTextW (h, a->title.c_str());
        HWND e = GetDlgItem (h, 100);
        SendMessageW (e, EM_SETSEL, 0, -1);
        SetFocus (e);
        return FALSE;
    }
    if (msg == WM_COMMAND && (LOWORD (wp) == IDOK || LOWORD (wp) == IDCANCEL)) {
        auto* a = (Ask*) GetWindowLongPtrW (h, DWLP_USER);
        if (LOWORD (wp) == IDOK) {
            HWND e = GetDlgItem (h, 100);
            std::wstring w ((size_t) GetWindowTextLengthW (e) + 1, L'\0');
            GetWindowTextW (e, w.data(), (int) w.size());
            w.resize (wcslen (w.c_str()));
            int n = WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), nullptr, 0, nullptr, nullptr);
            std::string s ((size_t) n, '\0');
            WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), s.data(), n, nullptr, nullptr);
            a->result = s;
        }
        EndDialog (h, LOWORD (wp));
        return TRUE;
    }
    return FALSE;
}
} // namespace

std::optional<std::string> askText (const std::string& title, const std::string& info, const std::string& value, const std::string& setLabel) {
    Ask a { wide (title), wide (info), wide (value), wide (setLabel), std::nullopt };
    std::vector<WORD> t;
    DLGTEMPLATE d { DS_MODALFRAME | DS_CENTER | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 4, 0, 0, 220, 76 };
    auto* p = (WORD*) &d;
    t.insert (t.end(), p, p + sizeof (d) / sizeof (WORD));
    t.push_back (0); t.push_back (0);   // no menu, the default class
    putWords (t, a.title);
    t.push_back (9); putWords (t, L"Segoe UI");
    item (t, SS_LEFT, 8, 8, 204, 18, 101, 0x0082, a.info);
    item (t, WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 8, 30, 204, 13, 100, 0x0081, a.value);
    item (t, BS_DEFPUSHBUTTON | WS_TABSTOP, 108, 54, 50, 14, IDOK, 0x0080, a.set);
    item (t, BS_PUSHBUTTON | WS_TABSTOP, 162, 54, 50, 14, IDCANCEL, 0x0080, L"Cancel");
    DialogBoxIndirectParamW (GetModuleHandleW (nullptr), (LPCDLGTEMPLATEW) t.data(), owner(), askProc, (LPARAM) &a);
    return a.result;
}

namespace {
INT_PTR CALLBACK choiceProc (HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowTextW (h, (const wchar_t*) lp);
        SetFocus (GetDlgItem (h, 200));
        return FALSE;
    }
    if (msg == WM_COMMAND && (LOWORD (wp) == 200 || LOWORD (wp) == 201 || LOWORD (wp) == IDCANCEL)) {
        EndDialog (h, LOWORD (wp));
        return TRUE;
    }
    return FALSE;
}
} // namespace

SaveChoice askSave (const std::string& title, const std::string& text) {
    const std::wstring t = wide (title), body = wide (text);
    std::vector<WORD> tpl;
    DLGTEMPLATE d { DS_MODALFRAME | DS_CENTER | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 4, 0, 0, 236, 72 };
    auto* p = (WORD*) &d;
    tpl.insert (tpl.end(), p, p + sizeof (d) / sizeof (WORD));
    tpl.push_back (0); tpl.push_back (0);
    putWords (tpl, t);
    tpl.push_back (9); putWords (tpl, L"Segoe UI");
    item (tpl, SS_LEFT, 8, 8, 220, 32, 101, 0x0082, body);
    item (tpl, BS_DEFPUSHBUTTON | WS_TABSTOP, 62, 50, 54, 14, 200, 0x0080, L"Save");
    item (tpl, BS_PUSHBUTTON | WS_TABSTOP, 120, 50, 54, 14, 201, 0x0080, L"Don't Save");
    item (tpl, BS_PUSHBUTTON | WS_TABSTOP, 178, 50, 50, 14, IDCANCEL, 0x0080, L"Cancel");
    const INT_PTR r = DialogBoxIndirectParamW (GetModuleHandleW (nullptr), (LPCDLGTEMPLATEW) tpl.data(), owner(), choiceProc, (LPARAM) t.c_str());
    return r == 200 ? SaveChoice::save : r == 201 ? SaveChoice::dontSave : SaveChoice::cancel;
}
bool askYesNo (const std::string& title, const std::string& text) {
    return MessageBoxW (owner(), wide (text).c_str(), wide (title).c_str(), MB_YESNO | MB_ICONQUESTION) == IDYES;
}

#else
std::optional<std::string> askText (const std::string&, const std::string&, const std::string&, const std::string&) { return std::nullopt; }
bool askYesNo (const std::string&, const std::string&) { return false; }
SaveChoice askSave (const std::string&, const std::string&) { return SaveChoice::cancel; }
std::optional<Path> chooseFolder (const std::string&, const Path&) { return std::nullopt; }
std::vector<Path> chooseFiles (const std::string&, const std::vector<FileKind>&, bool, const Path&) { return {}; }
std::optional<Path> chooseSave (const std::string&, const std::string&, const Path&, const std::vector<FileKind>&) { return std::nullopt; }
void showInExplorer (const Path&) {}
void openPath (const Path&) {}
#endif

const std::vector<FileKind>& videoKinds() {
    static const std::vector<FileKind> k { { "Video", "*.mp4;*.mov;*.m4v;*.mkv;*.avi;*.webm;*.mxf;*.mts" }, { "All files", "*.*" } };
    return k;
}

const std::vector<FileKind>& audioKinds() {
    static const std::vector<FileKind> k { { "Audio", "*.wav;*.wave;*.mp3;*.aif;*.aiff;*.m4a;*.aac;*.flac;*.caf;*.ogg;*.opus" }, { "All files", "*.*" } };
    return k;
}


bool recycle (const Path& p) {
    std::error_code e;
    if (! std::filesystem::exists (p, e)) return true;
    // SHFileOperation needs a double-null-terminated list.
    std::wstring from = std::filesystem::absolute (p, e).wstring();
    from.push_back (L'\0');
    SHFILEOPSTRUCTW op {};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW (&op) == 0 && ! op.fAnyOperationsAborted && ! std::filesystem::exists (p, e);
}

} // namespace mt::Platform
