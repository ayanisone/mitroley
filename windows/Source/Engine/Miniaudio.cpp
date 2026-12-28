// miniaudio's implementation, compiled once here (public domain or MIT-0, see docs/THIRD_PARTY.md).
// Only playback through the system's own audio (WASAPI on Windows, Core Audio on the Mac) is built.
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#define MA_ENABLE_COREAUDIO
#include "miniaudio.h"
