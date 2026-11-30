// Ed25519 verification after TweetNaCl (public domain): SHA-512, arithmetic in GF(2^255 - 19) on sixteen 16-bit
// limbs, and the twisted Edwards curve. Only checking, never signing, so it needs no secret key and nothing here is
// secret; it does not need to run in constant time.
#include "License.h"
#include <cstring>

namespace mt::License {

const char* const publicKey = "ULFNN8NiRg+wBaVC3JDlBrNUNPjXtIJM+VATZCq2oMk=";

namespace {

// MARK: SHA-512 (FIPS 180-4)

const uint64_t K[80] = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
    0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
    0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
    0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
    0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
    0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
    0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
    0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
    0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
    0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
    0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
    0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
    0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
    0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
    0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
    0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
    0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull,
};
const uint64_t IV[8] = {
    0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
    0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull,
};

inline uint64_t rotr (uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

void sha512Block (uint64_t h[8], const uint8_t* p) {
    uint64_t w[80];
    for (int i = 0; i < 16; ++i) {
        uint64_t v = 0;
        for (int k = 0; k < 8; ++k) v = (v << 8) | p[i * 8 + k];
        w[i] = v;
    }
    for (int i = 16; i < 80; ++i) {
        const uint64_t s0 = rotr (w[i - 15], 1) ^ rotr (w[i - 15], 8) ^ (w[i - 15] >> 7);
        const uint64_t s1 = rotr (w[i - 2], 19) ^ rotr (w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint64_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 80; ++i) {
        const uint64_t t1 = hh + (rotr (e, 14) ^ rotr (e, 18) ^ rotr (e, 41)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        const uint64_t t2 = (rotr (a, 28) ^ rotr (a, 34) ^ rotr (a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

void sha512 (uint8_t out[64], const std::vector<uint8_t>& m) {
    uint64_t h[8];
    std::memcpy (h, IV, sizeof (h));
    size_t i = 0;
    for (; i + 128 <= m.size(); i += 128) sha512Block (h, m.data() + i);
    uint8_t last[256] {};
    const size_t rest = m.size() - i;
    std::memcpy (last, m.data() + i, rest);
    last[rest] = 0x80;
    const size_t blocks = rest + 17 <= 128 ? 1 : 2;
    const uint64_t bits = (uint64_t) m.size() * 8;
    for (int k = 0; k < 8; ++k) last[blocks * 128 - 1 - k] = (uint8_t) (bits >> (8 * k));
    for (size_t b = 0; b < blocks; ++b) sha512Block (h, last + b * 128);
    for (int k = 0; k < 8; ++k)
        for (int j = 0; j < 8; ++j) out[k * 8 + j] = (uint8_t) (h[k] >> (56 - 8 * j));
}

// MARK: GF(2^255 - 19)

using i64 = long long;
using gf = i64[16];

const gf gf0 {}, gf1 { 1 };
const gf D = { 0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203 },
    D2 = { 0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406 },
    X = { 0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169 },
    Y = { 0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666 },
    I = { 0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83 };

void set (gf r, const gf a) { for (int i = 0; i < 16; ++i) r[i] = a[i]; }

void carry (gf o) {
    for (int i = 0; i < 16; ++i) {
        o[i] += (i64) 1 << 16;
        const i64 c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * 65536;
    }
}

void select (gf p, gf q, int b) {
    const i64 c = ~((i64) b - 1);
    for (int i = 0; i < 16; ++i) {
        const i64 t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

void pack (uint8_t* o, const gf n) {
    gf m, t;
    set (t, n);
    carry (t); carry (t); carry (t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const int b = (int) ((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        select (t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i) { o[2 * i] = (uint8_t) (t[i] & 0xff); o[2 * i + 1] = (uint8_t) (t[i] >> 8); }
}

bool differ (const gf a, const gf b) {
    uint8_t c[32], d[32];
    pack (c, a);
    pack (d, b);
    return std::memcmp (c, d, 32) != 0;
}

uint8_t parity (const gf a) {
    uint8_t d[32];
    pack (d, a);
    return d[0] & 1;
}

void unpack (gf o, const uint8_t* n) {
    for (int i = 0; i < 16; ++i) o[i] = n[2 * i] + ((i64) n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

void add (gf o, const gf a, const gf b) { for (int i = 0; i < 16; ++i) o[i] = a[i] + b[i]; }
void sub (gf o, const gf a, const gf b) { for (int i = 0; i < 16; ++i) o[i] = a[i] - b[i]; }

void mul (gf o, const gf a, const gf b) {
    i64 t[31] {};
    for (int i = 0; i < 16; ++i)
        for (int j = 0; j < 16; ++j) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i) o[i] = t[i];
    carry (o);
    carry (o);
}

void square (gf o, const gf a) { mul (o, a, a); }

void invert (gf o, const gf i) {
    gf c;
    set (c, i);
    for (int a = 253; a >= 0; --a) {
        square (c, c);
        if (a != 2 && a != 4) mul (c, c, i);
    }
    set (o, c);
}

void pow2523 (gf o, const gf i) {
    gf c;
    set (c, i);
    for (int a = 250; a >= 0; --a) {
        square (c, c);
        if (a != 1) mul (c, c, i);
    }
    set (o, c);
}

// MARK: The curve (extended coordinates)

void addPoint (gf p[4], gf q[4]) {
    gf a, b, c, d, t, e, f, g, h;
    sub (a, p[1], p[0]); sub (t, q[1], q[0]); mul (a, a, t);
    add (b, p[0], p[1]); add (t, q[0], q[1]); mul (b, b, t);
    mul (c, p[3], q[3]); mul (c, c, D2);
    mul (d, p[2], q[2]); add (d, d, d);
    sub (e, b, a); sub (f, d, c); add (g, d, c); add (h, b, a);
    mul (p[0], e, f); mul (p[1], h, g); mul (p[2], g, f); mul (p[3], e, h);
}

void swapPoints (gf p[4], gf q[4], uint8_t b) { for (int i = 0; i < 4; ++i) select (p[i], q[i], b); }

void packPoint (uint8_t* r, gf p[4]) {
    gf tx, ty, zi;
    invert (zi, p[2]);
    mul (tx, p[0], zi);
    mul (ty, p[1], zi);
    pack (r, ty);
    r[31] ^= (uint8_t) (parity (tx) << 7);
}

void scalarmult (gf p[4], gf q[4], const uint8_t* s) {
    set (p[0], gf0); set (p[1], gf1); set (p[2], gf1); set (p[3], gf0);
    for (int i = 255; i >= 0; --i) {
        const uint8_t b = (s[i / 8] >> (i & 7)) & 1;
        swapPoints (p, q, b);
        addPoint (q, p);
        addPoint (p, p);
        swapPoints (p, q, b);
    }
}

void scalarbase (gf p[4], const uint8_t* s) {
    gf q[4];
    set (q[0], X); set (q[1], Y); set (q[2], gf1); mul (q[3], X, Y);
    scalarmult (p, q, s);
}

const i64 L[32] = { 0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10 };

void modL (uint8_t* r, i64 x[64]) {
    i64 c;
    for (int i = 63; i >= 32; --i) {
        c = 0;
        int j;
        for (j = i - 32; j < i - 12; ++j) {
            x[j] += c - 16 * x[i] * L[j - (i - 32)];
            c = (x[j] + 128) >> 8;
            x[j] -= c * 256;
        }
        x[j] += c;
        x[i] = 0;
    }
    c = 0;
    for (int j = 0; j < 32; ++j) {
        x[j] += c - (x[31] >> 4) * L[j];
        c = x[j] >> 8;
        x[j] &= 255;
    }
    for (int j = 0; j < 32; ++j) x[j] -= c * L[j];
    for (int i = 0; i < 32; ++i) {
        x[i + 1] += x[i] >> 8;
        r[i] = (uint8_t) (x[i] & 255);
    }
}

void reduce (uint8_t* r) {
    i64 x[64];
    for (int i = 0; i < 64; ++i) x[i] = (i64) r[i];
    for (int i = 0; i < 64; ++i) r[i] = 0;
    modL (r, x);
}

/// The negation of the point packed in `p`, or false if `p` is not on the curve.
bool unpackNegative (gf r[4], const uint8_t p[32]) {
    gf t, chk, num, den, den2, den4, den6;
    set (r[2], gf1);
    unpack (r[1], p);
    square (num, r[1]);
    mul (den, num, D);
    sub (num, num, r[2]);
    add (den, r[2], den);
    square (den2, den);
    square (den4, den2);
    mul (den6, den4, den2);
    mul (t, den6, num);
    mul (t, t, den);
    pow2523 (t, t);
    mul (t, t, num);
    mul (t, t, den);
    mul (t, t, den);
    mul (r[0], t, den);
    square (chk, r[0]);
    mul (chk, chk, den);
    if (differ (chk, num)) mul (r[0], r[0], I);
    square (chk, r[0]);
    mul (chk, chk, den);
    if (differ (chk, num)) return false;
    if (parity (r[0]) == (p[31] >> 7)) sub (r[0], gf0, r[0]);
    mul (r[3], r[0], r[1]);
    return true;
}

std::optional<std::vector<uint8_t>> urlBase64 (std::string s) {
    for (auto& c : s) { if (c == '-') c = '+'; else if (c == '_') c = '/'; }
    while (s.size() % 4 != 0) s += '=';
    return base64Decode (s);
}

} // namespace

bool verify (const uint8_t signature[64], const uint8_t* message, size_t length, const uint8_t pk[32]) {
    gf p[4], q[4];
    if (! unpackNegative (q, pk)) return false;
    // h = SHA-512 (R || A || M), reduced mod L.
    std::vector<uint8_t> m;
    m.reserve (64 + length);
    m.insert (m.end(), signature, signature + 32);
    m.insert (m.end(), pk, pk + 32);
    m.insert (m.end(), message, message + length);
    uint8_t h[64];
    sha512 (h, m);
    reduce (h);
    // S·B − h·A must come back to R.
    scalarmult (p, q, h);
    scalarbase (q, signature + 32);
    addPoint (p, q);
    uint8_t t[32];
    packPoint (t, p);
    return std::memcmp (t, signature, 32) == 0;
}

std::optional<std::string> owner (const std::string& serial) {
    std::string s;
    for (char c : serial) if (! std::isspace ((unsigned char) c)) s += c;
    // MIT-<name>-<signature>; the signature is always 86 characters.
    if (! startsWith (s, "MIT-") || s.size() <= 4 + 1 + 86) return std::nullopt;
    const std::string sig = s.substr (s.size() - 86), body = s.substr (4, s.size() - 4 - 87);
    if (s[s.size() - 87] != '-') return std::nullopt;
    auto payload = urlBase64 (body), signature = urlBase64 (sig), key = base64Decode (publicKey);
    if (! payload || ! signature || ! key || signature->size() != 64 || key->size() != 32) return std::nullopt;
    if (! verify (signature->data(), payload->data(), payload->size(), key->data())) return std::nullopt;
    std::string name (payload->begin(), payload->end());
    if (name.empty()) return std::nullopt;
    return name;
}

} // namespace mt::License
