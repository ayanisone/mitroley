#include "PluginWindows.h"
#include "Engine/EngineAPI.h"
#include "Engine/Plugins.h"
#include "UI/Look/Look.h"
#include <map>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")
#endif

namespace mt::PluginWindows {

#ifdef _WIN32
namespace {

std::wstring wide (const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar (CP_UTF8, 0, s.data(), (int) s.size(), nullptr, 0);
    std::wstring w ((size_t) n, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, s.data(), (int) s.size(), w.data(), n);
    return w;
}

/// The slot by id, on a track or a bus.
PluginSlot* findSlot (Project& p, const Uuid& id) {
    for (auto& t : p.tracks) if (t.plugins) for (auto& s : *t.plugins) if (s.id == id) return &s;
    if (p.groups) for (auto& g : *p.groups) if (g.plugins) for (auto& s : *g.plugins) if (s.id == id) return &s;
    return nullptr;
}

constexpr int steps = 1000, rowH = 30, labelW = 170, barW = 240, valueW = 80, pad = 12;
constexpr UINT_PTR kTimer = 1;

struct Win {
    Store* store = nullptr;
    Uuid slot;
    HWND hwnd = nullptr;
    bool editor = false;            // the plug-in's own editor, else the parameter list
    uint32_t subtype = 0;
    std::vector<Plugins::Param> params;
    std::vector<HWND> bars, values;
    bool dragging = false;
};

std::map<Uuid, Win*>& windows() { static std::map<Uuid, Win*> w; return w; }

std::string reading (const Plugins::Param& p, float v) {
    const float span = std::abs (p.max - p.min);
    return span >= 100 ? fmt ("%.0f", v) : span >= 10 ? fmt ("%.1f", v) : fmt ("%.2f", v);
}

float valueAt (const Plugins::Param& p, int pos) { return p.min + (p.max - p.min) * (float) pos / (float) steps; }
int posOf (const Plugins::Param& p, float v) { return p.max == p.min ? 0 : (int) std::lround ((v - p.min) / (p.max - p.min) * steps); }

/// Puts the slot's settings on the sliders (after an undo, say).
void refresh (Win& w) {
    auto* s = findSlot (w.store->project, w.slot);
    if (! s) return;
    auto vals = Plugins::values (*s);
    for (size_t i = 0; i < w.params.size(); ++i) {
        const auto& p = w.params[i];
        const float v = vals.count (p.address) ? vals[p.address] : p.fallback;
        if (! w.dragging) SendMessageW (w.bars[i], TBM_SETPOS, TRUE, posOf (p, v));
        SetWindowTextW (w.values[i], wide (reading (p, v)).c_str());
    }
}

/// A slider moved: the new value goes in the slot's settings, live while dragging, one undo step at the end.
void moved (Win& w, size_t i, bool end) {
    auto& p = w.params[i];
    const float v = valueAt (p, (int) SendMessageW (w.bars[i], TBM_GETPOS, 0, 0));
    const Uuid id = w.slot;
    const uint32_t sub = w.subtype;
    const int address = p.address;
    w.store->live ([id, sub, address, v] (Project& pr) {
        auto* s = findSlot (pr, id);
        if (! s) return;
        auto vals = Plugins::values (*s);
        vals[address] = v;
        s->winState = Plugins::state (sub, vals);
    });
    SetWindowTextW (w.values[i], wide (reading (p, v)).c_str());
    if (end) w.store->commit();
}

LRESULT CALLBACK proc (HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* w = (Win*) GetWindowLongPtrW (h, GWLP_USERDATA);
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = (CREATESTRUCTW*) lp;
            SetWindowLongPtrW (h, GWLP_USERDATA, (LONG_PTR) cs->lpCreateParams);
            break;
        }
        case WM_HSCROLL:
            if (w && ! w->editor) {
                for (size_t i = 0; i < w->bars.size(); ++i) {
                    if ((HWND) lp != w->bars[i]) continue;
                    const int code = LOWORD (wp);
                    if (code == TB_ENDTRACK) { w->dragging = false; moved (*w, i, true); }
                    else if (code != SB_ENDSCROLL) { w->dragging = true; moved (*w, i, false); }
                }
                return 0;
            }
            break;
        case WM_TIMER:
            // The slot went away (removed, undone, another session): the window goes too.
            if (w && ! findSlot (w->store->project, w->slot)) { PostMessageW (h, WM_CLOSE, 0, 0); return 0; }
            if (w && ! w->editor) refresh (*w);
            return 0;
        case WM_CLOSE:
            if (w) {
                KillTimer (h, kTimer);
                if (w->editor) w->store->engine().closePluginEditor (w->slot);
                w->store->capturePluginStates();
                w->store->save();
            }
            DestroyWindow (h);
            return 0;
        case WM_NCDESTROY:
            if (w) {
                windows().erase (w->slot);
                SetWindowLongPtrW (h, GWLP_USERDATA, 0);
                delete w;
            }
            break;
        default: break;
    }
    return DefWindowProcW (h, msg, wp, lp);
}

const wchar_t* registerClass() {
    static const wchar_t* name = [] {
        INITCOMMONCONTROLSEX icc { sizeof (icc), ICC_BAR_CLASSES };
        InitCommonControlsEx (&icc);
        WNDCLASSEXW wc { sizeof (wc) };
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW (nullptr);
        wc.hCursor = LoadCursorW (nullptr, MAKEINTRESOURCEW (32512));
        wc.hbrBackground = (HBRUSH) (COLOR_BTNFACE + 1);
        wc.lpszClassName = L"momolayPluginWindow";
        RegisterClassExW (&wc);
        return L"momolayPluginWindow";
    }();
    return name;
}

void sizeClient (HWND h, int cw, int ch) {
    RECT rc { 0, 0, cw, ch };
    AdjustWindowRectEx (&rc, (DWORD) GetWindowLongPtrW (h, GWL_STYLE), FALSE, (DWORD) GetWindowLongPtrW (h, GWL_EXSTYLE));
    SetWindowPos (h, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void centreOnOwner (HWND h) {
    HWND owner = GetWindow (h, GW_OWNER);
    RECT o {}, r {};
    if (! owner || ! GetWindowRect (owner, &o) || ! GetWindowRect (h, &r)) return;
    const int x = o.left + ((o.right - o.left) - (r.right - r.left)) / 2, y = o.top + ((o.bottom - o.top) - (r.bottom - r.top)) / 3;
    SetWindowPos (h, nullptr, x, std::max ((int) o.top, y), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void installLostHook (Store& s) {
    static bool done = false;
    if (done) return;
    done = true;
    s.engine().editorLost = [] (const Uuid& slot) {
        auto it = windows().find (slot);
        if (it != windows().end()) { it->second->editor = false; PostMessageW (it->second->hwnd, WM_CLOSE, 0, 0); }
    };
}

} // namespace

void open (Store& store, const Uuid& id) {
    if (auto it = windows().find (id); it != windows().end()) {
        ShowWindow (it->second->hwnd, SW_SHOWNORMAL);
        SetForegroundWindow (it->second->hwnd);
        return;
    }
    auto* slot = findSlot (store.project, id);
    if (! slot) return;
    if (! Plugins::isInstalled (*slot)) { store.say ("That plug-in is not installed on this PC.", true); return; }
    installLostHook (store);

    auto* w = new Win();
    w->store = &store;
    w->slot = id;
    w->subtype = slot->subtype;
    HWND owner = (HWND) Look::nativeWindow();
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    HWND h = CreateWindowExW (WS_EX_TOOLWINDOW, registerClass(), wide (slot->name.empty() ? std::string ("Plug-in") : slot->name).c_str(), style,
                              CW_USEDEFAULT, CW_USEDEFAULT, 400, 300, owner, nullptr, GetModuleHandleW (nullptr), w);
    if (! h) { delete w; return; }
    w->hwnd = h;
    windows()[id] = w;

    int ew = 0, eh = 0;
    if (slot->vst3 && store.engine().openPluginEditor (id, h, ew, eh)) {
        w->editor = true;
        sizeClient (h, std::max (ew, 120), std::max (eh, 60));
    } else if (auto* ps = Plugins::params (slot->subtype); ps && ! ps->empty()) {
        // The plain list of its controls.
        w->params = *ps;
        HFONT font = (HFONT) GetStockObject (DEFAULT_GUI_FONT);
        int y = pad;
        for (auto& p : w->params) {
            HWND l = CreateWindowExW (0, L"STATIC", wide (p.name).c_str(), WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_CENTERIMAGE, pad, y, labelW, rowH - 6, h, nullptr, nullptr, nullptr);
            HWND b = CreateWindowExW (0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, pad + labelW + 8, y, barW, rowH - 6, h, nullptr, nullptr, nullptr);
            HWND v = CreateWindowExW (0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, pad + labelW + 8 + barW + 6, y, valueW, rowH - 6, h, nullptr, nullptr, nullptr);
            SendMessageW (l, WM_SETFONT, (WPARAM) font, TRUE);
            SendMessageW (v, WM_SETFONT, (WPARAM) font, TRUE);
            SendMessageW (b, TBM_SETRANGE, TRUE, MAKELPARAM (0, steps));
            SendMessageW (b, TBM_SETPAGESIZE, 0, steps / 20);
            w->bars.push_back (b);
            w->values.push_back (v);
            y += rowH;
        }
        refresh (*w);
        sizeClient (h, pad * 2 + labelW + 8 + barW + 6 + valueW, y + pad);
    } else {
        DestroyWindow (h);
        store.say ("That plug-in has no window of its own.", true);
        return;
    }
    SetTimer (h, kTimer, 400, nullptr);
    centreOnOwner (h);
    ShowWindow (h, SW_SHOWNORMAL);
}

void close (const Uuid& id) {
    if (auto it = windows().find (id); it != windows().end()) SendMessageW (it->second->hwnd, WM_CLOSE, 0, 0);
}

void closeAll() {
    std::vector<HWND> all;
    for (auto& [id, w] : windows()) all.push_back (w->hwnd);
    for (auto h : all) SendMessageW (h, WM_CLOSE, 0, 0);
}

int count() { return (int) windows().size(); }

#else
void open (Store& s, const Uuid&) { s.say ("Plug-in windows need Windows.", true); }
void close (const Uuid&) {}
void closeAll() {}
int count() { return 0; }
#endif

} // namespace mt::PluginWindows
