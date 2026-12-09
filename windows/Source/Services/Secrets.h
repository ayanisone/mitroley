// API keys (Services.swift Secrets). On Windows they live in %APPDATA%\momolay\keys.json: the JSON
// {"elevenlabs": "...", "anthropic": "...", "sarvam": "...", "deepseek": "..."} encrypted whole with DPAPI (CryptProtectData, this user only), so the file
// is unreadable to other accounts and on other machines. The Settings window writes it with set(); environment
// variables (ELEVENLABS_API_KEY, ANTHROPIC_API_KEY, SARVAM_API_KEY, DEEPSEEK_API_KEY) work as a fallback for scripted runs. Keys are never printed.
#pragma once

#include "Base/Base.h"

namespace mt {

namespace Secrets {
    enum class Key { elevenLabs, anthropic, sarvam, deepseek };
    std::string name (Key);           // "elevenlabs", "anthropic", "sarvam": the key in the JSON
    std::string env (Key);

    std::optional<std::string> get (Key);
    bool has (Key);
    /// Saves a key (empty removes it). False if the file could not be written.
    bool set (Key, const std::string& value);
    /// What is wrong with a key's shape, if anything.
    std::optional<std::string> problem (const std::string& value);
    /// Length and last four characters only.
    std::optional<std::string> hint (Key);

    /// Where the file is.
    Path file();
    /// For the offline checks: a file elsewhere.
    inline Path fileOverride;
    /// For the offline checks: keys that stand in for the saved ones (never sent anywhere: requests are captured).
    /// Set `useOverride` to ignore the file and the environment.
    inline std::map<std::string, std::string> overrideKeys;
    inline bool useOverride = false;
    /// Forgets what was read, so the next get() reads the file again.
    void reload();
}

} // namespace mt
