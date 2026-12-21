#include "crypto.h"
#include <cstring>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <cstdio>
#endif

namespace crypto {
namespace {

// ---------------------------------------------------------------- AES-256 (encryption direction only: GCM needs no decryption)
uint8_t SBOX[256];
bool sboxReady = false;

uint8_t XTime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x >> 7) * 0x1B)); }

void InitSbox() {
    if (sboxReady) return;
    // multiplicative inverse in GF(2^8), then the affine transform (FIPS 197, 5.1.1)
    uint8_t p = 1, q = 1;
    do {
        p = (uint8_t)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0));       // p *= 3
        q ^= (uint8_t)(q << 1);                                       // q /= 3
        q ^= (uint8_t)(q << 2);
        q ^= (uint8_t)(q << 4);
        if (q & 0x80) q ^= 0x09;
        uint8_t x = (uint8_t)(q ^ ((q << 1) | (q >> 7)) ^ ((q << 2) | (q >> 6)) ^ ((q << 3) | (q >> 5)) ^ ((q << 4) | (q >> 4)));
        SBOX[p] = (uint8_t)(x ^ 0x63);
    } while (p != 1);
    SBOX[0] = 0x63;
    sboxReady = true;
}

struct Aes {
    uint8_t rk[15][16];
    explicit Aes(const uint8_t key[32]) {
        InitSbox();
        uint8_t w[240];
        memcpy(w, key, 32);
        uint8_t rcon = 1;
        for (int i = 32; i < 240; i += 4) {
            uint8_t t[4] = {w[i - 4], w[i - 3], w[i - 2], w[i - 1]};
            if (i % 32 == 0) {
                uint8_t a = t[0];
                t[0] = (uint8_t)(SBOX[t[1]] ^ rcon);
                t[1] = SBOX[t[2]];
                t[2] = SBOX[t[3]];
                t[3] = SBOX[a];
                rcon = XTime(rcon);
            } else if (i % 32 == 16) {
                for (int k = 0; k < 4; k++) t[k] = SBOX[t[k]];
            }
            for (int k = 0; k < 4; k++) w[i + k] = (uint8_t)(w[i - 32 + k] ^ t[k]);
        }
        memcpy(rk, w, 240);
    }
    void Encrypt(const uint8_t in[16], uint8_t out[16]) const {
        uint8_t s[16];
        for (int i = 0; i < 16; i++) s[i] = (uint8_t)(in[i] ^ rk[0][i]);
        for (int r = 1; r <= 14; r++) {
            uint8_t t[16];
            // SubBytes + ShiftRows
            static const int shift[16] = {0, 5, 10, 15, 4, 9, 14, 3, 8, 13, 2, 7, 12, 1, 6, 11};
            for (int i = 0; i < 16; i++) t[i] = SBOX[s[shift[i]]];
            if (r < 14) {                                              // MixColumns
                for (int c = 0; c < 4; c++) {
                    uint8_t a0 = t[4 * c], a1 = t[4 * c + 1], a2 = t[4 * c + 2], a3 = t[4 * c + 3];
                    uint8_t x = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
                    s[4 * c] = (uint8_t)(a0 ^ x ^ XTime((uint8_t)(a0 ^ a1)));
                    s[4 * c + 1] = (uint8_t)(a1 ^ x ^ XTime((uint8_t)(a1 ^ a2)));
                    s[4 * c + 2] = (uint8_t)(a2 ^ x ^ XTime((uint8_t)(a2 ^ a3)));
                    s[4 * c + 3] = (uint8_t)(a3 ^ x ^ XTime((uint8_t)(a3 ^ a0)));
                }
            } else memcpy(s, t, 16);
            for (int i = 0; i < 16; i++) s[i] ^= rk[r][i];
        }
        memcpy(out, s, 16);
    }
};

// ---------------------------------------------------------------- GHASH
struct U128 { uint64_t hi, lo; };

U128 Load(const uint8_t b[16]) {
    U128 r = {0, 0};
    for (int i = 0; i < 8; i++) { r.hi = (r.hi << 8) | b[i]; r.lo = (r.lo << 8) | b[8 + i]; }
    return r;
}

U128 Mul(U128 x, U128 h) {                       // multiplication in GF(2^128), NIST SP 800-38D algorithm 1
    U128 z = {0, 0}, v = h;
    for (int i = 0; i < 128; i++) {
        uint64_t bit = i < 64 ? (x.hi >> (63 - i)) & 1 : (x.lo >> (127 - i)) & 1;
        if (bit) { z.hi ^= v.hi; z.lo ^= v.lo; }
        bool lsb = v.lo & 1;
        v.lo = (v.lo >> 1) | (v.hi << 63);
        v.hi >>= 1;
        if (lsb) v.hi ^= 0xE100000000000000ULL;
    }
    return z;
}

void GhashBlock(U128& y, const U128& h, const uint8_t b[16]) {
    U128 x = Load(b);
    y.hi ^= x.hi;
    y.lo ^= x.lo;
    y = Mul(y, h);
}

void GhashData(U128& y, const U128& h, const uint8_t* d, size_t n) {
    uint8_t blk[16];
    while (n >= 16) { GhashBlock(y, h, d); d += 16; n -= 16; }
    if (n) { memset(blk, 0, 16); memcpy(blk, d, n); GhashBlock(y, h, blk); }
}

void Inc32(uint8_t c[16]) { for (int i = 15; i >= 12; i--) if (++c[i]) break; }

void Tag(const Aes& aes, const U128& h, const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* ct, size_t n, uint8_t tag[16]) {
    U128 y = {0, 0};
    GhashData(y, h, aad, aadLen);
    GhashData(y, h, ct, n);
    uint8_t lens[16];
    uint64_t a = (uint64_t)aadLen * 8, c = (uint64_t)n * 8;
    for (int i = 0; i < 8; i++) { lens[i] = (uint8_t)(a >> (56 - 8 * i)); lens[8 + i] = (uint8_t)(c >> (56 - 8 * i)); }
    GhashBlock(y, h, lens);
    uint8_t j0[16], ek[16];
    memcpy(j0, nonce, 12);
    j0[12] = j0[13] = j0[14] = 0;
    j0[15] = 1;
    aes.Encrypt(j0, ek);
    for (int i = 0; i < 8; i++) { tag[i] = (uint8_t)((y.hi >> (56 - 8 * i)) ^ ek[i]); tag[8 + i] = (uint8_t)((y.lo >> (56 - 8 * i)) ^ ek[8 + i]); }
}

void Ctr(const Aes& aes, const uint8_t nonce[12], const uint8_t* in, size_t n, uint8_t* out) {
    uint8_t ctr[16], ks[16];
    memcpy(ctr, nonce, 12);
    ctr[12] = ctr[13] = ctr[14] = 0;
    ctr[15] = 1;
    for (size_t off = 0; off < n; off += 16) {
        Inc32(ctr);
        aes.Encrypt(ctr, ks);
        size_t m = n - off < 16 ? n - off : 16;
        for (size_t i = 0; i < m; i++) out[off + i] = (uint8_t)(in[off + i] ^ ks[i]);
    }
}

}  // namespace

void GcmSeal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out) {
    Aes aes(key);
    uint8_t zero[16] = {0}, hb[16];
    aes.Encrypt(zero, hb);
    U128 h = Load(hb);
    Ctr(aes, nonce, in, n, out);
    Tag(aes, h, nonce, aad, aadLen, out, n, out + n);
}

bool GcmOpen(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out) {
    Aes aes(key);
    uint8_t zero[16] = {0}, hb[16], tag[16];
    aes.Encrypt(zero, hb);
    U128 h = Load(hb);
    Tag(aes, h, nonce, aad, aadLen, in, n, tag);
    uint8_t diff = 0;
    for (int i = 0; i < 16; i++) diff |= (uint8_t)(tag[i] ^ in[n + i]);      // constant time
    if (diff) return false;
    Ctr(aes, nonce, in, n, out);
    return true;
}

bool RandomBytes(uint8_t* p, size_t n) {
#ifdef _WIN32
    return BCryptGenRandom(nullptr, p, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
#else
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    size_t got = fread(p, 1, n, f);
    fclose(f);
    return got == n;
#endif
}

static const char MAGIC[4] = {'F', 'C', 'M', 'E'};

bool IsFramed(const std::string& d) { return d.size() >= 4 + 1 + 12 + 16 && memcmp(d.data(), MAGIC, 4) == 0; }

std::string Frame(const uint8_t key[32], const std::string& plain, const char* aad) {
    uint8_t nonce[12];
    RandomBytes(nonce, 12);
    std::string out(MAGIC, 4);
    out += (char)1;
    out.append((const char*)nonce, 12);
    size_t at = out.size();
    out.resize(at + plain.size() + 16);
    GcmSeal(key, nonce, (const uint8_t*)aad, strlen(aad), (const uint8_t*)plain.data(), plain.size(), (uint8_t*)&out[at]);
    return out;
}

bool Unframe(const uint8_t key[32], const std::string& d, std::string& plain, const char* aad) {
    if (!IsFramed(d) || d[4] != 1) return false;
    size_t n = d.size() - (4 + 1 + 12 + 16);
    std::string tmp(n, '\0');
    if (!GcmOpen(key, (const uint8_t*)d.data() + 5, (const uint8_t*)aad, strlen(aad), (const uint8_t*)d.data() + 17, n, (uint8_t*)&tmp[0])) return false;
    plain.swap(tmp);
    return true;
}

static const char* B64T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64(const std::string& d) {
    std::string o;
    size_t i = 0;
    for (; i + 2 < d.size(); i += 3) {
        uint32_t v = ((uint8_t)d[i] << 16) | ((uint8_t)d[i + 1] << 8) | (uint8_t)d[i + 2];
        o += B64T[v >> 18]; o += B64T[(v >> 12) & 63]; o += B64T[(v >> 6) & 63]; o += B64T[v & 63];
    }
    if (i + 1 == d.size()) { uint32_t v = (uint8_t)d[i] << 16; o += B64T[v >> 18]; o += B64T[(v >> 12) & 63]; o += "=="; }
    else if (i + 2 == d.size()) { uint32_t v = ((uint8_t)d[i] << 16) | ((uint8_t)d[i + 1] << 8); o += B64T[v >> 18]; o += B64T[(v >> 12) & 63]; o += B64T[(v >> 6) & 63]; o += '='; }
    return o;
}

bool UnBase64(const std::string& t, std::string& out) {
    out.clear();
    if (t.size() % 4 != 0) return false;
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    for (size_t i = 0; i < t.size(); i += 4) {
        int a = val(t[i]), b = val(t[i + 1]), c = t[i + 2] == '=' ? -2 : val(t[i + 2]), d = t[i + 3] == '=' ? -2 : val(t[i + 3]);
        if (a < 0 || b < 0 || c == -1 || d == -1 || (c == -2 && d != -2)) return false;
        out += (char)((a << 2) | (b >> 4));
        if (c >= 0) out += (char)(((b & 15) << 4) | (c >> 2));
        if (c >= 0 && d >= 0) out += (char)(((c & 3) << 6) | d);
    }
    return true;
}

}  // namespace crypto
