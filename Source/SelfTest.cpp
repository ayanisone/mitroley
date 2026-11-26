#include "SelfTest.h"
#include "Model/Model.h"
#include <iostream>

namespace mt::SelfTest {

int run (const juce::String& folder) {
    int failures = 0;
    auto check = [&] (const juce::String& name, bool ok, const juce::String& detail) {
        std::cout << (ok ? "PASS  " : "FAIL  ") << name << " - " << detail << std::endl;
        if (! ok) ++failures;
    };

    // Session format: a project survives a write and a read unchanged, and unknown keys are kept.
    {
        auto p = Project::starter();
        p.tracks[0].clips.push_back ({});
        p.tracks[0].clips[0].name = "rain";
        p.tracks[0].clips[0].takes.push_back ({ newId(), "audio/rain.wav", 12.5, {} });
        auto v = toJSON (p);
        v.getDynamicObject()->setProperty ("macOnly", 42);
        juce::var back;
        juce::JSON::parse (writeJSON (v), back);
        auto q = projectFromJSON (back);
        auto again = writeJSON (toJSON (q));
        check ("session format round-trips", again == writeJSON (v) && q.tracks[0].clips[0].takes[0].duration == 12.5,
               juce::String (again.length()) + " bytes, unknown keys kept");
    }

    juce::ignoreUnused (folder);
    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}

} // namespace mt::SelfTest
