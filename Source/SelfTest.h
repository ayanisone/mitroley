#pragma once
#include <JuceHeader.h>

namespace mt::SelfTest {
/// `mitroley --selftest <folder>`: renders a small synthetic project offline and checks the engine's behaviour, as
/// SelfTest.swift does. <folder> must contain click.wav and noise.wav. Prints PASS/FAIL lines and ALL PASSED.
int run (const juce::String& folder);
}
