#pragma once
#include <string>

namespace mt::StressTest {
/// `momolay --stresstest <testdata folder> [rounds]`: sessions, tabs, undo, every tool with made-up arguments,
/// broken session files and the engine, hammered without a window. Prints ALL PASSED, or HANG with the step stuck.
int run (const std::string& testdata, int rounds = 12);
}
