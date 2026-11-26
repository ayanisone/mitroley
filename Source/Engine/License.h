// Serial codes: the checker from License.swift. Not asked for at present (the app opens for everyone, per the
// handover); kept so it can be switched back on. A serial is a person's name signed with Ed25519 by a key only the
// author holds; the app carries the public half, which can check a serial but cannot make one. Nothing goes online.
#pragma once

#include "Base/Base.h"

namespace mt::License {

/// The public half of the signing key (base64).
extern const char* const publicKey;

/// The name a serial was made for, or nothing if it is not a real one. "MIT-<name, base64url>-<signature, 86 chars>".
std::optional<std::string> owner (const std::string& serial);

/// Ed25519 signature check (RFC 8032), on its own for testing.
bool verify (const uint8_t signature[64], const uint8_t* message, size_t length, const uint8_t publicKey[32]);

} // namespace mt::License
