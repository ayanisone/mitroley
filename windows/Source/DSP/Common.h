// Shared bits of the audio code: the engine's one sample rate, the plain buffer types every DSP function takes, and
// the two real-time helpers the audio thread needs (a spin lock it only ever try-locks, and denormal flushing).
#pragma once

#include "Base/Base.h"
#include <atomic>
#include <vector>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <cstdio>

#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
#include <xmmintrin.h>
#define MT_HAS_SSE 1
#endif

namespace mt {

/// Everything inside the engine runs at 48 kHz stereo, as AudioCache.sampleRate on the Mac.
constexpr double kRate = 48000.0;

using Mono = std::vector<float>;
using Channels = std::vector<std::vector<float>>;

/// A lock the audio thread only ever try-locks, so it never waits; other threads hold it for a pointer swap.
class SpinLock {
public:
    void lock() noexcept { while (flag.test_and_set (std::memory_order_acquire)) {} }
    bool try_lock() noexcept { return ! flag.test_and_set (std::memory_order_acquire); }
    void unlock() noexcept { flag.clear (std::memory_order_release); }
private:
    std::atomic_flag flag = ATOMIC_FLAG_INIT;
};

/// Flushes denormals to zero while it lives, so filters ringing into silence do not get slow.
class NoDenormals {
public:
#ifdef MT_HAS_SSE
    NoDenormals() : saved (_mm_getcsr()) { _mm_setcsr (saved | 0x8040); }   // FTZ | DAZ
    ~NoDenormals() { _mm_setcsr (saved); }
private:
    unsigned saved;
#else
    NoDenormals() {}
#endif
};

} // namespace mt
