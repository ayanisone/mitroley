#include "Convolver.h"
#include "AudioCache.h"
#include <mutex>

namespace mt {

std::shared_ptr<IRData> IRData::make (const std::vector<float>& left, const std::vector<float>& right) {
    const int block = Convolver::block, size = Convolver::size;
    int n = (int) std::min ({ left.size(), right.size(), (size_t) (Convolver::maxParts * block) });
    float peak = 0;
    for (int i = 0; i < n; ++i) peak = std::max ({ peak, std::abs (left[(size_t) i]), std::abs (right[(size_t) i]) });
    if (! (peak > 0)) return nullptr;
    while (n > 1 && std::abs (left[(size_t) n - 1]) < peak * 0.0001f && std::abs (right[(size_t) n - 1]) < peak * 0.0001f) --n;
    double energy = 0;
    for (int i = 0; i < n; ++i) energy += (double) (left[(size_t) i] * left[(size_t) i]) + (double) (right[(size_t) i] * right[(size_t) i]);
    const float k = (float) (1 / std::sqrt (energy / 2));
    auto d = std::make_shared<IRData>();
    d->parts = (n + block - 1) / block;
    d->seconds = n / kRate;
    FFT fft (size);
    std::vector<float> tr ((size_t) size), ti ((size_t) size);
    const std::vector<float>* src[2] { &left, &right };
    for (int c = 0; c < 2; ++c) {
        d->re[c].assign ((size_t) (d->parts * size), 0.0f);
        d->im[c].assign ((size_t) (d->parts * size), 0.0f);
        for (int p = 0; p < d->parts; ++p) {
            std::fill (tr.begin(), tr.end(), 0.0f);
            std::fill (ti.begin(), ti.end(), 0.0f);
            for (int i = 0; i < block && p * block + i < n; ++i) tr[(size_t) i] = (*src[c])[(size_t) (p * block + i)] * k;
            fft.forward (tr.data(), ti.data());
            std::copy (tr.begin(), tr.end(), d->re[c].begin() + p * size);
            std::copy (ti.begin(), ti.end(), d->im[c].begin() + p * size);
        }
    }
    return d;
}

std::shared_ptr<IRData> IRData::fromFile (const Path& f) {
    auto buf = AudioCache::shared().buffer (f);
    if (! buf || buf->frames() == 0) return nullptr;
    return make (buf->l, buf->r);
}

Convolver::Convolver() {
    for (int c = 0; c < 2; ++c) {
        input[c].assign ((size_t) size, 0.0f);
        output[c].assign ((size_t) block, 0.0f);
        lineRe[c].assign ((size_t) (maxParts * size), 0.0f);
        lineIm[c].assign ((size_t) (maxParts * size), 0.0f);
    }
    accRe.assign ((size_t) size, 0.0f); accIm = accRe; tmpRe = accRe; tmpIm = accRe;
}

void Convolver::set (std::shared_ptr<IRData> next) {
    std::shared_ptr<IRData> old;
    {
        std::lock_guard<SpinLock> g (lock);
        old = std::move (ir);
        ir = std::move (next);
    }
    old.reset();   // freed here, never on the audio thread
}

void Convolver::process (float* const* ch, int frames) {
    std::unique_lock<SpinLock> g (lock, std::try_to_lock);
    if (! g.owns_lock()) {
        for (int c = 0; c < 2; ++c) std::fill (ch[c], ch[c] + frames, 0.0f);
        return;
    }
    for (int n = 0; n < frames; ++n) {
        for (int c = 0; c < 2; ++c) {
            input[c][(size_t) (block + fill)] = ch[c][n];
            ch[c][n] = output[c][(size_t) fill];
        }
        if (++fill == block) {
            fill = 0;
            for (int c = 0; c < 2; ++c) {
                float* lr = lineRe[c].data() + slot * size;
                float* li = lineIm[c].data() + slot * size;
                std::copy (input[c].begin(), input[c].end(), lr);
                std::fill (li, li + size, 0.0f);
                fft.forward (lr, li);
                std::fill (accRe.begin(), accRe.end(), 0.0f);
                std::fill (accIm.begin(), accIm.end(), 0.0f);
                if (ir) {
                    for (int k = 0; k < ir->parts; ++k) {
                        const int s = (slot - k + maxParts) % maxParts;
                        const float* xr = lineRe[c].data() + s * size;
                        const float* xi = lineIm[c].data() + s * size;
                        const float* hr = ir->re[c].data() + k * size;
                        const float* hi = ir->im[c].data() + k * size;
                        // Real signals: only the lower half of the spectrum needs the work, the rest mirrors it.
                        for (int i = 0; i <= size / 2; ++i) {
                            accRe[(size_t) i] += xr[i] * hr[i] - xi[i] * hi[i];
                            accIm[(size_t) i] += xr[i] * hi[i] + xi[i] * hr[i];
                        }
                    }
                    for (int i = size / 2 + 1; i < size; ++i) {
                        accRe[(size_t) i] = accRe[(size_t) (size - i)];
                        accIm[(size_t) i] = -accIm[(size_t) (size - i)];
                    }
                }
                std::copy (accRe.begin(), accRe.end(), tmpRe.begin());
                std::copy (accIm.begin(), accIm.end(), tmpIm.begin());
                fft.inverse (tmpRe.data(), tmpIm.data());
                const float scale = 1.0f / (float) size;
                for (int i = 0; i < block; ++i) output[c][(size_t) i] = tmpRe[(size_t) (block + i)] * scale;
                std::copy (input[c].begin() + block, input[c].end(), input[c].begin());
            }
            slot = (slot + 1) % maxParts;
        }
    }
}

} // namespace mt
