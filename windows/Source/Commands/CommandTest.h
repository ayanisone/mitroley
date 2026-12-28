#pragma once
#include <string>

namespace mt::CommandTest {
/// `momolay --commandtest <session folder> <testdata folder>`: the offline checks of the command layer. Prints ALL PASSED.
int run (const std::string& session, const std::string& testdata);
}
