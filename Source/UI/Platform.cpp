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

#else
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

} // namespace mt::Platform
