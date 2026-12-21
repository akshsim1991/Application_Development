// Unit tests for src/crypto.cpp: AES-256-GCM against OpenSSL-made vectors, tamper detection, framing, Base64.
#include "../src/crypto.h"
#include <cstdio>
#include <cstring>
#include <vector>
#include "crypto_vectors.inc"

static int fails = 0, total = 0;
#define CHECK(c) do { total++; if (!(c)) { fails++; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    int idx = 0;
    for (auto& v : GCM_VECTORS) {
        std::vector<uint8_t> out(v.ptLen + 16), back(v.ptLen + 1);
        crypto::GcmSeal((const uint8_t*)v.key, (const uint8_t*)v.nonce, (const uint8_t*)v.aad, v.aadLen, (const uint8_t*)v.pt, v.ptLen, out.data());
        bool same = out.size() == v.ctLen && memcmp(out.data(), v.ct, v.ctLen) == 0;
        if (!same) std::printf("vector %d differs\n", idx);
        CHECK(same);
        CHECK(crypto::GcmOpen((const uint8_t*)v.key, (const uint8_t*)v.nonce, (const uint8_t*)v.aad, v.aadLen, (const uint8_t*)v.ct, v.ptLen, back.data()) && memcmp(back.data(), v.pt, v.ptLen) == 0);
        if (v.ptLen) {   // flipping any bit must be detected
            std::vector<uint8_t> bad(v.ct, v.ct + v.ctLen);
            bad[v.ptLen / 2] ^= 1;
            CHECK(!crypto::GcmOpen((const uint8_t*)v.key, (const uint8_t*)v.nonce, (const uint8_t*)v.aad, v.aadLen, bad.data(), v.ptLen, back.data()));
        }
        std::vector<uint8_t> badTag(v.ct, v.ct + v.ctLen);
        badTag[v.ctLen - 1] ^= 0x80;
        CHECK(!crypto::GcmOpen((const uint8_t*)v.key, (const uint8_t*)v.nonce, (const uint8_t*)v.aad, v.aadLen, badTag.data(), v.ptLen, back.data()));
        idx++;
    }
    // wrong key / wrong associated data
    {
        const auto& v = GCM_VECTORS[2];
        uint8_t key2[32];
        memcpy(key2, v.key, 32);
        key2[0] ^= 1;
        std::vector<uint8_t> back(v.ptLen + 1);
        CHECK(!crypto::GcmOpen(key2, (const uint8_t*)v.nonce, (const uint8_t*)v.aad, v.aadLen, (const uint8_t*)v.ct, v.ptLen, back.data()));
        CHECK(!crypto::GcmOpen((const uint8_t*)v.key, (const uint8_t*)v.nonce, (const uint8_t*)"x", 1, (const uint8_t*)v.ct, v.ptLen, back.data()));
    }
    // framing
    uint8_t key[32];
    for (int i = 0; i < 32; i++) key[i] = (uint8_t)(i * 7 + 1);
    std::string plain = "Hello, clipboard \xE2\x82\xAC\n";
    std::string f1 = crypto::Frame(key, plain), f2 = crypto::Frame(key, plain), back;
    CHECK(crypto::IsFramed(f1) && f1 != f2 && f1.size() == plain.size() + 33);       // a fresh random nonce each time
    CHECK(crypto::Unframe(key, f1, back) && back == plain);
    CHECK(!crypto::Unframe(key, f1, back, "FCMJ"));                                    // different purpose label
    std::string tampered = f1;
    tampered[20] ^= 1;
    CHECK(!crypto::Unframe(key, tampered, back));
    uint8_t other[32];
    memcpy(other, key, 32);
    other[31] ^= 1;
    CHECK(!crypto::Unframe(other, f1, back));
    CHECK(!crypto::IsFramed("plain text file") && !crypto::IsFramed(std::string()));
    CHECK(crypto::Unframe(key, crypto::Frame(key, std::string()), back) && back.empty());
    std::string big(300000, 'x');
    for (size_t i = 0; i < big.size(); i++) big[i] = (char)(i * 31 + i / 7);
    CHECK(crypto::Unframe(key, crypto::Frame(key, big), back) && back == big);
    // base64
    std::string b64;
    CHECK(crypto::Base64("Hello, World!") == "SGVsbG8sIFdvcmxkIQ==" && crypto::Base64("ab") == "YWI=" && crypto::Base64("") == "");
    CHECK(crypto::UnBase64("SGVsbG8sIFdvcmxkIQ==", b64) && b64 == "Hello, World!" && !crypto::UnBase64("abc", b64) && !crypto::UnBase64("a=bc", b64));
    CHECK(crypto::UnBase64(crypto::Base64(f1), b64) && b64 == f1);
    uint8_t r1[16] = {0}, r2[16] = {0};
    CHECK(crypto::RandomBytes(r1, 16) && crypto::RandomBytes(r2, 16) && memcmp(r1, r2, 16) != 0);
    std::printf("%d crypto checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
