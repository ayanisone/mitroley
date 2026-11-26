#include <JuceHeader.h>
#include "Model/Model.h"
#include "SelfTest.h"
#include "UI/MainWindow.h"
#include <cstdio>

#if JUCE_WINDOWS
extern "C" __declspec(dllimport) int __stdcall AttachConsole (unsigned long);
using DWORD = unsigned long;
#endif

class MitroleyApp : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "mitroley"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise (const juce::String& commandLine) override {
        auto args = juce::StringArray::fromTokens (commandLine, true);
        for (auto& a : args) a = a.unquoted();
        // mitroley --selftest <folder>: renders a small project offline and checks the engine. Prints ALL PASSED.
        if (auto i = args.indexOf ("--selftest"); i >= 0) {
            attachConsole();
            int code = mt::SelfTest::run (i + 1 < args.size() ? args[i + 1] : juce::File::getCurrentWorkingDirectory().getFullPathName());
            setApplicationReturnValue (code);
            quit();
            return;
        }
        window = std::make_unique<mt::MainWindow> (getApplicationName(), args.isEmpty() ? juce::String() : args[0]);
    }

    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override { quit(); }

private:
    /// A GUI app on Windows has no console; when started from a terminal, print into it.
    static void attachConsole() {
       #if JUCE_WINDOWS
        if (AttachConsole ((DWORD) -1)) {
            FILE* f;
            freopen_s (&f, "CONOUT$", "w", stdout);
            freopen_s (&f, "CONOUT$", "w", stderr);
        }
       #endif
    }
    std::unique_ptr<mt::MainWindow> window;
};

START_JUCE_APPLICATION (MitroleyApp)
