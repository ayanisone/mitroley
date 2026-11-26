// A plain radix-2 complex FFT on split real and imaginary arrays, the shape vDSP's DFT takes on the Mac.
// Unnormalised both ways: forward then inverse gives the input times the size. Nothing is allocated after construction.
#pragma once

#include "Common.h"

namespace mt {

class FFT {
public:
    explicit FFT (int size) : n (size) {
        while ((1 << bits) < n) ++bits;
        rev.resize ((size_t) n);
        for (int i = 0; i < n; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev[(size_t) i] = r;
        }
        cosT.resize ((size_t) n / 2); sinT.resize ((size_t) n / 2);
        for (int i = 0; i < n / 2; ++i) {
            double a = 2 * mt::pi * i / n;
            cosT[(size_t) i] = std::cos (a); sinT[(size_t) i] = std::sin (a);
        }
    }

    int size() const { return n; }
    /// X[k] = Σ x[n] e^(−2πikn/N), in place.
    void forward (float* re, float* im) const { run (re, im, -1); }
    /// x[n] = Σ X[k] e^(+2πikn/N), in place (not divided by N).
    void inverse (float* re, float* im) const { run (re, im, 1); }

private:
    void run (float* re, float* im, int sign) const {
        for (int i = 0; i < n; ++i) {
            int j = rev[(size_t) i];
            if (j > i) { std::swap (re[i], re[j]); std::swap (im[i], im[j]); }
        }
        for (int len = 2; len <= n; len <<= 1) {
            const int halfLen = len / 2, step = n / len;
            for (int i = 0; i < n; i += len) {
                for (int k = 0; k < halfLen; ++k) {
                    const double c = cosT[(size_t) (k * step)], s = sign * sinT[(size_t) (k * step)];
                    const int a = i + k, b = a + halfLen;
                    const double tr = re[b] * c - im[b] * s, ti = re[b] * s + im[b] * c;
                    re[b] = (float) (re[a] - tr); im[b] = (float) (im[a] - ti);
                    re[a] = (float) (re[a] + tr); im[a] = (float) (im[a] + ti);
                }
            }
        }
    }
    int n, bits = 0;
    std::vector<int> rev;
    std::vector<double> cosT, sinT;
};

} // namespace mt
