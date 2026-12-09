#include "Store.h"
#include "SelfTest.h"
#include "DSP/ConformTool.h"
#include "Commands/CommandTest.h"
#include "Commands/StressTest.h"
#include "UI/MainWindow.h"
#include "UI/Extras.h"
#include "UI/Sessions.h"
#include "Media/Media.h"
#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#endif

namespace {

std::vector<std::string> arguments() {
    std::vector<std::string> out;
#ifdef _WIN32
    int n = 0;
    if (auto** w = CommandLineToArgvW (GetCommandLineW(), &n)) {
        for (int i = 1; i < n; ++i) out.push_back (mt::utf8 (std::filesystem::path (w[i])));
        LocalFree (w);
    }
#endif
    return out;
}

/// A windowed app on Windows has no console; when started from a terminal, print into that terminal.
void attachConsole() {
#ifdef _WIN32
    // Output already redirected to a file or pipe: keep it there.
    auto out = GetStdHandle (STD_OUTPUT_HANDLE);
    if (out != nullptr && out != INVALID_HANDLE_VALUE && GetFileType (out) != FILE_TYPE_UNKNOWN) return;
    if (AttachConsole (ATTACH_PARENT_PROCESS)) {
        FILE* f = nullptr;
        freopen_s (&f, "CONOUT$", "w", stdout);
        freopen_s (&f, "CONOUT$", "w", stderr);
    }
#endif
}

int run() {
    // This thread is the window's, and the file dialogs (New, Open, Import, Export) need it to be a single-threaded COM
    // apartment. Claimed first thing: otherwise miniaudio, starting the sound device on this thread, makes it
    // multi-threaded, and every file dialog after that hangs the app (the New Session freeze). Never uninitialised.
    CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    mt::Extras::installCrashHandler();
    auto args = arguments();
    // momolay --selftest <folder>: renders a small project offline and checks the engine. Prints ALL PASSED.
    for (size_t i = 0; i < args.size(); ++i)
        if (args[i] == "--selftest") {
            attachConsole();
            return mt::SelfTest::run (i + 1 < args.size() ? args[i + 1] : mt::utf8 (std::filesystem::current_path()));
        }
    // momolay --cuts <video> [--verbose] and momolay --conform <old> <new> [project.json] (FoleyApp.swift).
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--cuts" && i + 1 < args.size()) {
            attachConsole();
            return mt::Conform::cutsCommand (mt::pathFrom (args[i + 1]), std::find (args.begin(), args.end(), "--verbose") != args.end());
        }
        if (args[i] == "--conform" && i + 2 < args.size()) {
            attachConsole();
            std::optional<mt::Path> project;
            if (i + 3 < args.size()) project = mt::pathFrom (args[i + 3]);
            return mt::Conform::conformCommand (mt::pathFrom (args[i + 1]), mt::pathFrom (args[i + 2]), project);
        }
    }

    // momolay --commandtest <session> <testdata>: the offline checks of the command layer, the bridge and the requests.
    for (size_t i = 0; i < args.size(); ++i)
        if (args[i] == "--commandtest") {
            attachConsole();
            return mt::CommandTest::run (i + 1 < args.size() ? args[i + 1] : "", i + 2 < args.size() ? args[i + 2] : "");
        }

    // momolay --stresstest <testdata> [rounds]: sessions, tabs, undo, every tool, broken files and the engine, hammered.
    for (size_t i = 0; i < args.size(); ++i)
        if (args[i] == "--stresstest") {
            attachConsole();
            return mt::StressTest::run (i + 1 < args.size() ? args[i + 1] : "testdata", i + 2 < args.size() ? std::atoi (args[i + 2].c_str()) : 12);
        }

    // Time stretch renders on a worker thread and puts its take in on this one.
    mt::Store::postToUi = [] (std::function<void()> f) { visage::runOnEventThread (std::move (f)); };
    mt::Store store;
    if (! args.empty() && std::filesystem::exists (mt::pathFrom (args[0]) / "project.json")) store.open (mt::pathFrom (args[0]));
    else if (auto last = store.settings().string ("lastSession"); ! last.empty() && std::filesystem::exists (mt::pathFrom (last) / "project.json"))
        store.open (mt::pathFrom (last));

    mt::MainWindow window (store);
    window.show (visage::Dimension::logicalPixels (1440), visage::Dimension::logicalPixels (900));
    // momolay <session> <video>, or momolay <video>: the video comes into the open session (File > Import Video).
    for (auto& a : args) {
        auto p = mt::pathFrom (a);
        if (! std::filesystem::is_regular_file (p)) continue;
        if (auto v = mt::Media::probeVideo (p); v && v->width > 0) { mt::Sessions::importVideo (store, p); break; }
    }
    window.runEventLoop();
    return 0;
}

} // namespace

#ifdef _WIN32
int WINAPI WinMain (_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR, _In_ int) { return run(); }
#else
int main() { return run(); }
#endif
