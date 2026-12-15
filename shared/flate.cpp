// Inflate (RFC 1951) with the zlib wrapper (RFC 1950), written after the layout of zlib's reference decoder "puff":
// canonical Huffman codes decoded a bit at a time. Small and slow, which is fine for the short streams it is used on.
#include "flate.hpp"
#include <cstdint>

namespace flate {
namespace {

struct Bits {
    const unsigned char* p;
    size_t n, pos = 0;
    uint32_t buf = 0;
    int cnt = 0;
    bool err = false;
    // the next `k` bits (k <= 16), least significant first
    int need(int k) {
        uint32_t v = buf;
        while (cnt < k) {
            if (pos >= n) { err = true; return 0; }
            v |= static_cast<uint32_t>(p[pos++]) << cnt;
            cnt += 8;
        }
        buf = v >> k;
        cnt -= k;
        return static_cast<int>(v & ((1u << k) - 1));
    }
};

constexpr int kMaxBits = 15;

struct Huffman {
    short count[kMaxBits + 1];
    short symbol[288];
};

// Builds the decoding tables from code lengths; < 0 for an over-subscribed set, > 0 for an incomplete one.
int construct(Huffman& h, const short* length, int n) {
    for (int len = 0; len <= kMaxBits; ++len) h.count[len] = 0;
    for (int s = 0; s < n; ++s) h.count[length[s]]++;
    if (h.count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len <= kMaxBits; ++len) {
        left <<= 1;
        left -= h.count[len];
        if (left < 0) return left;
    }
    short offs[kMaxBits + 1];
    offs[1] = 0;
    for (int len = 1; len < kMaxBits; ++len) offs[len + 1] = static_cast<short>(offs[len] + h.count[len]);
    for (int s = 0; s < n; ++s)
        if (length[s] != 0) h.symbol[offs[length[s]]++] = static_cast<short>(s);
    return left;
}

int decode(Bits& s, const Huffman& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= kMaxBits; ++len) {
        code |= s.need(1);
        if (s.err) return -1;
        const int count = h.count[len];
        if (code - count < first) return h.symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

const short kLenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const short kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const short kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
                             4097, 6145, 8193, 12289, 16385, 24577};
const short kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool codes(Bits& s, std::vector<unsigned char>& out, size_t limit, const Huffman& lencode, const Huffman& distcode) {
    for (;;) {
        int sym = decode(s, lencode);
        if (sym < 0) return false;
        if (sym < 256) {
            if (out.size() >= limit) return false;
            out.push_back(static_cast<unsigned char>(sym));
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            const size_t len = static_cast<size_t>(kLenBase[sym] + s.need(kLenExtra[sym]));
            const int dsym = decode(s, distcode);
            if (dsym < 0 || dsym >= 30) return false;
            const size_t dist = static_cast<size_t>(kDistBase[dsym] + s.need(kDistExtra[dsym]));
            if (s.err || dist > out.size() || out.size() + len > limit) return false;
            const size_t from = out.size() - dist;
            for (size_t i = 0; i < len; ++i) out.push_back(out[from + i]);
        }
    }
}

bool stored(Bits& s, std::vector<unsigned char>& out, size_t limit) {
    s.buf = 0;   // the rest of the current byte is unused
    s.cnt = 0;
    if (s.pos + 4 > s.n) return false;
    const unsigned len = s.p[s.pos] | (s.p[s.pos + 1] << 8);
    const unsigned nlen = s.p[s.pos + 2] | (s.p[s.pos + 3] << 8);
    s.pos += 4;
    if (len != (~nlen & 0xFFFFu) || s.pos + len > s.n || out.size() + len > limit) return false;
    out.insert(out.end(), s.p + s.pos, s.p + s.pos + len);
    s.pos += len;
    return true;
}

bool fixedBlock(Bits& s, std::vector<unsigned char>& out, size_t limit) {
    struct Fixed {
        Huffman lencode, distcode;
        Fixed() {
            short lengths[288];
            int sym = 0;
            for (; sym < 144; ++sym) lengths[sym] = 8;
            for (; sym < 256; ++sym) lengths[sym] = 9;
            for (; sym < 280; ++sym) lengths[sym] = 7;
            for (; sym < 288; ++sym) lengths[sym] = 8;
            construct(lencode, lengths, 288);
            for (sym = 0; sym < 30; ++sym) lengths[sym] = 5;
            construct(distcode, lengths, 30);
        }
    };
    static const Fixed fixed;   // (built once, safely across threads)
    return codes(s, out, limit, fixed.lencode, fixed.distcode);
}

bool dynamicBlock(Bits& s, std::vector<unsigned char>& out, size_t limit) {
    static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const int nlen = s.need(5) + 257, ndist = s.need(5) + 1, ncode = s.need(4) + 4;
    if (s.err || nlen > 286 || ndist > 30) return false;
    short lengths[320];
    int index = 0;
    for (; index < ncode; ++index) lengths[order[index]] = static_cast<short>(s.need(3));
    for (; index < 19; ++index) lengths[order[index]] = 0;
    if (s.err) return false;
    Huffman lencode, distcode;
    if (construct(lencode, lengths, 19) != 0) return false;
    index = 0;
    while (index < nlen + ndist) {
        int sym = decode(s, lencode);
        if (sym < 0) return false;
        if (sym < 16) {
            lengths[index++] = static_cast<short>(sym);
        } else {
            short len = 0;
            int repeat;
            if (sym == 16) {
                if (index == 0) return false;
                len = lengths[index - 1];
                repeat = 3 + s.need(2);
            } else if (sym == 17) {
                repeat = 3 + s.need(3);
            } else {
                repeat = 11 + s.need(7);
            }
            if (s.err || index + repeat > nlen + ndist) return false;
            while (repeat--) lengths[index++] = len;
        }
    }
    if (lengths[256] == 0) return false;   // no end-of-block code
    const int err = construct(lencode, lengths, nlen);
    if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) return false;
    const int derr = construct(distcode, lengths + nlen, ndist);
    if (derr < 0 || (derr > 0 && ndist - distcode.count[0] != 1)) return false;
    return codes(s, out, limit, lencode, distcode);
}

} // namespace

bool inflate(const unsigned char* data, size_t size, std::vector<unsigned char>& out, size_t limit) {
    out.clear();
    if (!data || size < 2) return false;
    size_t start = 0;
    // a zlib header: compression method 8, the check bits right, no preset dictionary
    if ((data[0] & 0x0F) == 8 && (data[0] >> 4) <= 7 && ((data[0] << 8) | data[1]) % 31 == 0 && !(data[1] & 0x20)) start = 2;
    Bits s{data + start, size - start};
    for (;;) {
        const int last = s.need(1);
        const int type = s.need(2);
        if (s.err) return false;
        bool ok = false;
        if (type == 0) ok = stored(s, out, limit);
        else if (type == 1) ok = fixedBlock(s, out, limit);
        else if (type == 2) ok = dynamicBlock(s, out, limit);
        if (!ok || s.err) return false;
        if (last) return true;
    }
}

} // namespace flate
