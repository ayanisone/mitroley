// API keys (Services.swift Secrets). On the Mac they live in a file only the user can read; here in
// %APPDATA%\momolay\keys.json, each value sealed with DPAPI (CryptProtectData) so only this Windows account on this
// machine can open it. Keys are never printed or logged; the interface only ever shows their length and last four.
// Environment variables (ELEVENLABS_API_KEY, ANTHROPIC_API_KEY) work as a fallback for scripted runs.
#pragma once
#include "Base/Base.h"

namespace mt::Secrets {

enum class Key { elevenLabs, anthropic };
std::string name (Key);            // "elevenlabs", "anthropic": the names in the file

std::optional<std::string> get (Key);
/// Stores (or with an empty value, forgets) a key. False if the file could not be written.
bool set (Key, const std::string& value);
bool has (Key);
/// What is wrong with a key's shape, if anything.
std::optional<std::string> problem (const std::string& value);
/// A safe description of the saved key: length and last four characters only.
std::optional<std::string> hint (Key);
/// Where the keys are kept.
Path file();

} // namespace mt::Secrets
