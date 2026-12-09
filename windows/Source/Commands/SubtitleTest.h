// The subtitle and voice isolator checks of `momolay --commandtest` (SubtitleTest.cpp).
#pragma once
#include "Store.h"
#include "Services/Http.h"

namespace mt::CommandTest {
using Check = std::function<void (const std::string& name, bool ok, const std::string& detail)>;
/// Runs with every request answered by `answer` (and recorded in `sent`); Secrets must be in override mode.
void subtitleChecks (Store&, const Check&, std::vector<net::Request>& sent, std::function<net::Response (const net::Request&)>& answer, const Path& testdata);
}
