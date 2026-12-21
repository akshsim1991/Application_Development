// Feather Clipboard Manager - portable AES-256-GCM (no Windows headers), unit-tested against vectors made by OpenSSL's
// implementation (tests/crypto_vectors.inc, made by scripts/make_crypto_vectors.py).
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>

namespace crypto {

// Encrypts n bytes: writes n bytes of cipher text followed by the 16-byte authentication tag (out must hold n + 16).
void GcmSeal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out);
// in holds n bytes of cipher text followed by the 16-byte tag. False (and nothing written) when the tag does not match.
bool GcmOpen(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t n, uint8_t* out);

bool RandomBytes(uint8_t* p, size_t n);                    // the operating system's cryptographic random numbers

// A stored file or journal line: "FCME" version(1) nonce(12) cipher text tag(16).
bool IsFramed(const std::string& data);
std::string Frame(const uint8_t key[32], const std::string& plain, const char* aad = "FCM1");
bool Unframe(const uint8_t key[32], const std::string& framed, std::string& plain, const char* aad = "FCM1");   // false: not framed, damaged or wrong key

std::string Base64(const std::string& data);
bool UnBase64(const std::string& text, std::string& out);

}  // namespace crypto
