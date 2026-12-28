#pragma once
#include <string>

namespace mt::SelfTest {
/// `momolay --selftest <folder>`: renders a small synthetic project offline and checks the engine's behaviour, as
/// SelfTest.swift does. <folder> must contain click.wav and noise.wav. Prints PASS/FAIL lines and ALL PASSED.
int run (const std::string& folder);
}
