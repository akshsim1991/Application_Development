// Portable text libraries of 3.2 (no Windows headers): more hashes, syntax colours, Markdown, macro / profile / binding parsers, exports.
#include "core.h"
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <set>

namespace core {

// ---------------------------------------------------------------- hashes
static std::string Hex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string o;
    for (size_t i = 0; i < n; i++) { o += d[p[i] >> 4]; o += d[p[i] & 15]; }
    return o;
}
static uint32_t Rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

std::string Md5Hex(const std::string& data) {
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const int S[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
                              4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
    std::string m = data;
    uint64_t bits = (uint64_t)data.size() * 8;
    m += (char)0x80;
    while (m.size() % 64 != 56) m += (char)0;
    for (int i = 0; i < 8; i++) m += (char)((bits >> (8 * i)) & 0xFF);
    for (size_t off = 0; off < m.size(); off += 64) {
        uint32_t M[16];
        for (int i = 0; i < 16; i++) M[i] = (uint32_t)(uint8_t)m[off + i * 4] | ((uint32_t)(uint8_t)m[off + i * 4 + 1] << 8) | ((uint32_t)(uint8_t)m[off + i * 4 + 2] << 16) | ((uint32_t)(uint8_t)m[off + i * 4 + 3] << 24);
        uint32_t A = a0, B = b0, C = c0, D = d0;
        for (int i = 0; i < 64; i++) {
            uint32_t F;
            int g;
            if (i < 16) { F = (B & C) | (~B & D); g = i; }
            else if (i < 32) { F = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
            else if (i < 48) { F = B ^ C ^ D; g = (3 * i + 5) % 16; }
            else { F = C ^ (B | ~D); g = (7 * i) % 16; }
            F = F + A + K[i] + M[g];
            A = D; D = C; C = B;
            B = B + Rol(F, S[i]);
        }
        a0 += A; b0 += B; c0 += C; d0 += D;
    }
    uint8_t out[16];
    uint32_t v[4] = {a0, b0, c0, d0};
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) out[i * 4 + k] = (uint8_t)(v[i] >> (8 * k));
    return Hex(out, 16);
}

std::string Sha1Hex(const std::string& data) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::string m = data;
    uint64_t bits = (uint64_t)data.size() * 8;
    m += (char)0x80;
    while (m.size() % 64 != 56) m += (char)0;
    for (int i = 7; i >= 0; i--) m += (char)((bits >> (8 * i)) & 0xFF);
    for (size_t off = 0; off < m.size(); off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = ((uint32_t)(uint8_t)m[off + i * 4] << 24) | ((uint32_t)(uint8_t)m[off + i * 4 + 1] << 16) | ((uint32_t)(uint8_t)m[off + i * 4 + 2] << 8) | (uint32_t)(uint8_t)m[off + i * 4 + 3];
        for (int i = 16; i < 80; i++) w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = Rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = Rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    uint8_t out[20];
    for (int i = 0; i < 5; i++) for (int k = 0; k < 4; k++) out[i * 4 + k] = (uint8_t)(h[i] >> (24 - 8 * k));
    return Hex(out, 20);
}

std::string Sha512Hex(const std::string& data) {
    static const uint64_t K[80] = {
        0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
        0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL, 0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
        0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL, 0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
        0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
        0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL, 0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
        0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
        0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
        0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL, 0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
        0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
        0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL};
    uint64_t H[8] = {0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL, 0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
    std::string m = data;
    uint64_t bits = (uint64_t)data.size() * 8;
    m += (char)0x80;
    while (m.size() % 128 != 112) m += (char)0;
    for (int i = 0; i < 8; i++) m += (char)0;
    for (int i = 7; i >= 0; i--) m += (char)((bits >> (8 * i)) & 0xFF);
    auto ror = [](uint64_t x, int n) { return (x >> n) | (x << (64 - n)); };
    for (size_t off = 0; off < m.size(); off += 128) {
        uint64_t w[80];
        for (int i = 0; i < 16; i++) { w[i] = 0; for (int k = 0; k < 8; k++) w[i] = (w[i] << 8) | (uint8_t)m[off + i * 8 + k]; }
        for (int i = 16; i < 80; i++) {
            uint64_t s0 = ror(w[i - 15], 1) ^ ror(w[i - 15], 8) ^ (w[i - 15] >> 7), s1 = ror(w[i - 2], 19) ^ ror(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint64_t a = H[0], b = H[1], c = H[2], d = H[3], e = H[4], f = H[5], g = H[6], hh = H[7];
        for (int i = 0; i < 80; i++) {
            uint64_t S1 = ror(e, 14) ^ ror(e, 18) ^ ror(e, 41), ch = (e & f) ^ (~e & g), t1 = hh + S1 + ch + K[i] + w[i];
            uint64_t S0 = ror(a, 28) ^ ror(a, 34) ^ ror(a, 39), mj = (a & b) ^ (a & c) ^ (b & c), t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        H[0] += a; H[1] += b; H[2] += c; H[3] += d; H[4] += e; H[5] += f; H[6] += g; H[7] += hh;
    }
    uint8_t out[64];
    for (int i = 0; i < 8; i++) for (int k = 0; k < 8; k++) out[i * 8 + k] = (uint8_t)(H[i] >> (56 - 8 * k));
    return Hex(out, 64);
}

std::string Crc32Hex(const std::string& data) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; table[i] = c; } ready = true; }
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char ch : data) c = table[(c ^ ch) & 0xFF] ^ (c >> 8);
    c ^= 0xFFFFFFFFu;
    uint8_t out[4] = {(uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
    return Hex(out, 4);
}

// ---------------------------------------------------------------- language detection and syntax colours
static bool IsWordStart(wchar_t c) { return std::iswalpha(c) || c == L'_'; }
static bool IsWordChar(wchar_t c) { return std::iswalnum(c) || c == L'_'; }

bool LooksLikeMarkdown(const std::wstring& text) {
    if (text.size() < 8 || text.size() > 400000) return false;
    int headings = 0, bullets = 0, fences = 0, bold = 0, links = 0, quotes = 0, numbered = 0;
    auto lines = SplitLines(text.substr(0, 20000));
    for (auto& l0 : lines) {
        std::wstring l = l0;
        size_t i = 0;
        while (i < l.size() && (l[i] == L' ' || l[i] == L'\t')) i++;
        std::wstring t = l.substr(i);
        if (t.empty()) continue;
        size_t h = 0;
        while (h < t.size() && t[h] == L'#') h++;
        if (h >= 1 && h <= 6 && h < t.size() && t[h] == L' ') headings++;
        if (t.size() > 2 && (t[0] == L'-' || t[0] == L'*' || t[0] == L'+') && t[1] == L' ') bullets++;
        if (t.compare(0, 3, L"```") == 0) fences++;
        if (t[0] == L'>' && t.size() > 1 && t[1] == L' ') quotes++;
        if (iswdigit(t[0]) && t.size() > 2 && t[1] == L'.' && t[2] == L' ') numbered++;
    }
    for (size_t p = text.find(L"**"); p != std::wstring::npos && bold < 3; p = text.find(L"**", p + 2)) bold++;
    for (size_t p = text.find(L"]("); p != std::wstring::npos && links < 3; p = text.find(L"](", p + 2)) if (text.rfind(L'[', p) != std::wstring::npos) links++;
    int score = (headings ? 1 : 0) + (bullets >= 2 ? 1 : 0) + (fences >= 2 ? 1 : 0) + (bold >= 2 ? 1 : 0) + (links ? 1 : 0) + (quotes ? 1 : 0) + (numbered >= 2 ? 1 : 0);
    if (headings && lines.size() >= 2) score++;
    return score >= 2;
}

Lang DetectLang(const std::wstring& text) {
    std::wstring t = Trim(text);
    if (t.size() < 2) return Lang::None;
    if (Detect(t) == ST_JSON) return Lang::Json;
    if (t[0] == L'<' && t.find(L'>') != std::wstring::npos && (t.find(L"</") != std::wstring::npos || t.find(L"/>") != std::wstring::npos || StartsWith(t, L"<?xml") || StartsWith(t, L"<!"))) return Lang::Xml;
    std::wstring low = Lower(t.substr(0, 400));
    static const wchar_t* sqlStart[] = {L"select ", L"insert into ", L"update ", L"delete from ", L"create table", L"with ", L"alter table", L"drop table"};
    for (auto s : sqlStart)
        if (StartsWith(low, s) && (low.find(L" from ") != std::wstring::npos || low.find(L" set ") != std::wstring::npos || low.find(L" into ") != std::wstring::npos || low.find(L"table") != std::wstring::npos || low.find(L" values") != std::wstring::npos || low.find(L" as ") != std::wstring::npos)) return Lang::Sql;
    if (LooksLikeMarkdown(t)) return Lang::Markdown;
    if (LooksLikeCode(t)) return Lang::Code;
    return Lang::None;
}

static bool InList(const std::wstring& w, const wchar_t* const* list, size_t n) {
    for (size_t i = 0; i < n; i++) if (w == list[i]) return true;
    return false;
}

std::vector<Span> Highlight(const std::wstring& text, Lang lang, size_t maxChars) {
    std::vector<Span> sp;
    size_t n = std::min(text.size(), maxChars);
    static const wchar_t* codeKw[] = {L"if", L"else", L"for", L"while", L"do", L"switch", L"case", L"break", L"continue", L"return", L"function", L"class", L"struct", L"enum", L"def", L"import", L"from", L"export", L"const", L"let", L"var", L"public", L"private", L"protected", L"static", L"void", L"int", L"long", L"bool", L"string", L"float", L"double", L"new", L"delete", L"try", L"catch", L"finally", L"throw", L"throws", L"using", L"namespace", L"include", L"true", L"false", L"null", L"nullptr", L"None", L"True", L"False", L"self", L"this", L"async", L"await", L"yield", L"lambda", L"in", L"is", L"not", L"and", L"or", L"typedef", L"extends", L"implements", L"interface", L"package", L"override", L"final", L"fn", L"mut", L"impl", L"pub", L"match"};
    static const wchar_t* sqlKw[] = {L"select", L"from", L"where", L"group", L"by", L"order", L"having", L"join", L"left", L"right", L"inner", L"outer", L"full", L"cross", L"on", L"as", L"and", L"or", L"not", L"in", L"is", L"null", L"like", L"between", L"exists", L"insert", L"into", L"values", L"update", L"set", L"delete", L"create", L"table", L"alter", L"drop", L"index", L"view", L"primary", L"key", L"foreign", L"references", L"distinct", L"union", L"all", L"limit", L"offset", L"case", L"when", L"then", L"else", L"end", L"with", L"asc", L"desc", L"count", L"sum", L"avg", L"min", L"max", L"top", L"default", L"unique", L"constraint", L"database", L"use", L"begin", L"commit", L"rollback", L"transaction"};
    if (lang == Lang::Json) {
        for (size_t i = 0; i < n;) {
            wchar_t c = text[i];
            if (c == L'"') {
                size_t j = i + 1;
                while (j < n && text[j] != L'"') { if (text[j] == L'\\' && j + 1 < n) j++; j++; }
                size_t end = std::min(j + 1, n);
                size_t k = end;
                while (k < n && (text[k] == L' ' || text[k] == L'\t' || text[k] == L'\r' || text[k] == L'\n')) k++;
                sp.push_back({i, end - i, (k < n && text[k] == L':') ? Tok::Attr : Tok::String, 0});
                i = end;
            } else if (c == L'-' || iswdigit(c)) {
                size_t j = i + 1;
                while (j < n && (iswdigit(text[j]) || text[j] == L'.' || text[j] == L'e' || text[j] == L'E' || text[j] == L'+' || text[j] == L'-')) j++;
                sp.push_back({i, j - i, Tok::Number, 0});
                i = j;
            } else if (IsWordStart(c)) {
                size_t j = i;
                while (j < n && IsWordChar(text[j])) j++;
                std::wstring w = text.substr(i, j - i);
                if (w == L"true" || w == L"false" || w == L"null") sp.push_back({i, j - i, Tok::Keyword, 0});
                i = j;
            } else {
                if (c == L'{' || c == L'}' || c == L'[' || c == L']' || c == L',' || c == L':') sp.push_back({i, 1, Tok::Punct, 0});
                i++;
            }
        }
    } else if (lang == Lang::Xml) {
        for (size_t i = 0; i < n;) {
            if (text.compare(i, 4, L"<!--") == 0) {
                size_t e = text.find(L"-->", i);
                e = e == std::wstring::npos ? n : std::min(e + 3, n);
                sp.push_back({i, e - i, Tok::Comment, 0});
                i = e;
            } else if (text[i] == L'<') {
                size_t j = i + 1;
                if (j < n && (text[j] == L'/' || text[j] == L'?' || text[j] == L'!')) j++;
                size_t nameStart = j;
                while (j < n && (IsWordChar(text[j]) || text[j] == L':' || text[j] == L'-' || text[j] == L'.')) j++;
                sp.push_back({i, j - i, Tok::Tag, 0});
                (void)nameStart;
                // attributes up to '>'
                while (j < n && text[j] != L'>') {
                    if (text[j] == L'"' || text[j] == L'\'') {
                        wchar_t q = text[j];
                        size_t k = j + 1;
                        while (k < n && text[k] != q) k++;
                        k = std::min(k + 1, n);
                        sp.push_back({j, k - j, Tok::String, 0});
                        j = k;
                    } else if (IsWordStart(text[j])) {
                        size_t k = j;
                        while (k < n && (IsWordChar(text[k]) || text[k] == L':' || text[k] == L'-')) k++;
                        sp.push_back({j, k - j, Tok::Attr, 0});
                        j = k;
                    } else j++;
                }
                if (j < n) { bool selfClose = j > 0 && text[j - 1] == L'/'; sp.push_back({selfClose ? j - 1 : j, (size_t)(selfClose ? 2 : 1), Tok::Tag, 0}); j++; }
                i = j;
            } else i++;
        }
    } else if (lang == Lang::Sql || lang == Lang::Code) {
        const wchar_t* const* kw = lang == Lang::Sql ? sqlKw : codeKw;
        size_t kn = lang == Lang::Sql ? sizeof sqlKw / sizeof *sqlKw : sizeof codeKw / sizeof *codeKw;
        for (size_t i = 0; i < n;) {
            wchar_t c = text[i];
            bool lineComment = (c == L'-' && i + 1 < n && text[i + 1] == L'-' && lang == Lang::Sql) || (c == L'/' && i + 1 < n && text[i + 1] == L'/' && lang == Lang::Code) || (c == L'#' && lang == Lang::Code);
            if (lineComment) {
                size_t e = i;
                while (e < n && text[e] != L'\n' && text[e] != L'\r') e++;
                sp.push_back({i, e - i, Tok::Comment, 0});
                i = e;
            } else if (c == L'/' && i + 1 < n && text[i + 1] == L'*') {
                size_t e = text.find(L"*/", i + 2);
                e = e == std::wstring::npos ? n : std::min(e + 2, n);
                sp.push_back({i, e - i, Tok::Comment, 0});
                i = e;
            } else if (c == L'"' || c == L'\'' || (c == L'`' && lang == Lang::Code)) {
                size_t j = i + 1;
                while (j < n && text[j] != c && text[j] != L'\n') { if (text[j] == L'\\' && j + 1 < n) j++; j++; }
                size_t e = std::min(j + 1, n);
                sp.push_back({i, e - i, Tok::String, 0});
                i = e;
            } else if (iswdigit(c)) {
                size_t j = i + 1;
                while (j < n && (iswalnum(text[j]) || text[j] == L'.')) j++;
                sp.push_back({i, j - i, Tok::Number, 0});
                i = j;
            } else if (IsWordStart(c)) {
                size_t j = i;
                while (j < n && IsWordChar(text[j])) j++;
                std::wstring w = text.substr(i, j - i);
                if (lang == Lang::Sql) w = Lower(w);
                if (InList(w, kw, kn)) sp.push_back({i, j - i, Tok::Keyword, 0});
                i = j;
            } else i++;
        }
    }
    return sp;
}

// ---------------------------------------------------------------- Markdown, rendered into plain text with formatting spans
Rendered RenderMarkdown(const std::wstring& md, size_t maxChars) {
    Rendered r;
    auto lines = SplitLines(md.substr(0, maxChars));
    bool fenced = false;
    auto emit = [&](const std::wstring& s, Tok k, int level = 0) {
        if (s.empty()) return;
        if (!r.spans.empty() && r.spans.back().kind == k && r.spans.back().level == level && r.spans.back().start + r.spans.back().len == r.text.size()) r.spans.back().len += s.size();   // one span per run
        else r.spans.push_back({r.text.size(), s.size(), k, level});
        r.text += s;
    };
    auto plain = [&](const std::wstring& s) { r.text += s; };
    // inline formatting: **bold** __bold__ *italic* _italic_ `code` [text](url)
    auto inl = [&](const std::wstring& s, Tok base, int level) {
        size_t i = 0;
        auto put = [&](const std::wstring& x, Tok k) { if (x.empty()) return; if (k == Tok::Plain && base == Tok::Plain) plain(x); else emit(x, k == Tok::Plain ? base : k, level); };
        while (i < s.size()) {
            wchar_t c = s[i];
            if (c == L'\\' && i + 1 < s.size()) { put(std::wstring(1, s[i + 1]), Tok::Plain); i += 2; continue; }
            if (c == L'`') { size_t e = s.find(L'`', i + 1); if (e != std::wstring::npos) { put(s.substr(i + 1, e - i - 1), Tok::Code); i = e + 1; continue; } }
            if ((c == L'*' || c == L'_') && i + 1 < s.size() && s[i + 1] == c) {
                size_t e = s.find(std::wstring(2, c), i + 2);
                if (e != std::wstring::npos && e > i + 2) { put(s.substr(i + 2, e - i - 2), Tok::Bold); i = e + 2; continue; }
            }
            if ((c == L'*' || c == L'_') && i + 1 < s.size() && s[i + 1] != L' ' && (i == 0 || !IsWordChar(s[i - 1]))) {
                size_t e = s.find(c, i + 1);
                if (e != std::wstring::npos && e > i + 1 && s[e - 1] != L' ' && (e + 1 >= s.size() || !IsWordChar(s[e + 1]))) { put(s.substr(i + 1, e - i - 1), Tok::Italic); i = e + 1; continue; }
            }
            if (c == L'[') {
                size_t close = s.find(L']', i + 1);
                if (close != std::wstring::npos && close + 1 < s.size() && s[close + 1] == L'(') {
                    size_t pe = s.find(L')', close + 2);
                    if (pe != std::wstring::npos) { put(s.substr(i + 1, close - i - 1), Tok::Link); i = pe + 1; continue; }
                }
            }
            put(std::wstring(1, c), Tok::Plain);
            i++;
        }
    };
    for (size_t li = 0; li < lines.size(); li++) {
        const std::wstring& l = lines[li];
        std::wstring t = Trim(l);
        if (t.compare(0, 3, L"```") == 0) { fenced = !fenced; continue; }
        if (fenced) { emit(l, Tok::Code); if (li + 1 < lines.size()) plain(L"\n"); continue; }
        size_t indent = 0;
        while (indent < l.size() && l[indent] == L' ') indent++;
        size_t h = 0;
        while (h < t.size() && t[h] == L'#') h++;
        if (h >= 1 && h <= 6 && h < t.size() && t[h] == L' ') { inl(Trim(t.substr(h + 1)), Tok::Heading, (int)h); }
        else if (t.size() >= 3 && (t.find_first_not_of(L'-') == std::wstring::npos || t.find_first_not_of(L'*') == std::wstring::npos || t.find_first_not_of(L'_') == std::wstring::npos)) { emit(std::wstring(40, L'\u2500'), Tok::Quote); }
        else if (t.size() > 1 && t[0] == L'>' ) { emit(L"\u258E ", Tok::Quote); inl(Trim(t.substr(1)), Tok::Quote, 0); }
        else if (t.size() > 2 && (t[0] == L'-' || t[0] == L'*' || t[0] == L'+') && t[1] == L' ') { plain(std::wstring(indent, L' ')); emit(L"\u2022 ", Tok::Bullet); inl(t.substr(2), Tok::Plain, 0); }
        else inl(l, Tok::Plain, 0);
        if (li + 1 < lines.size()) plain(L"\n");
    }
    return r;
}

// ---------------------------------------------------------------- macros, profiles, bindings
static std::vector<std::wstring> SplitUnescaped(const std::wstring& s, wchar_t sep) {      // a backslash protects the next character
    std::vector<std::wstring> out;
    std::wstring cur;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'\\' && i + 1 < s.size()) { cur += s[i]; cur += s[i + 1]; i++; }
        else if (s[i] == sep) { out.push_back(cur); cur.clear(); }
        else cur += s[i];
    }
    out.push_back(cur);
    return out;
}

static std::wstring Unescape(const std::wstring& s) {
    std::wstring o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'\\' && i + 1 < s.size()) {
            wchar_t n = s[++i];
            o += n == L't' ? L'\t' : (n == L'n' ? L'\n' : n);
        } else o += s[i];
    }
    return o;
}

int VkFromKeyName(const std::wstring& name) {
    std::wstring n = Lower(Trim(name));
    static const struct { const wchar_t* n; int vk; } keys[] = {{L"tab", 0x09}, {L"enter", 0x0D}, {L"return", 0x0D}, {L"esc", 0x1B}, {L"escape", 0x1B}, {L"space", 0x20}, {L"backspace", 0x08}, {L"delete", 0x2E}, {L"del", 0x2E},
                                                               {L"insert", 0x2D}, {L"home", 0x24}, {L"end", 0x23}, {L"pgup", 0x21}, {L"pageup", 0x21}, {L"pgdn", 0x22}, {L"pagedown", 0x22}, {L"left", 0x25}, {L"up", 0x26}, {L"right", 0x27}, {L"down", 0x28}};
    for (auto& k : keys) if (n == k.n) return k.vk;
    if (n.size() >= 2 && n[0] == L'f') { long v = wcstol(n.c_str() + 1, nullptr, 10); if (v >= 1 && v <= 24 && n.find_first_not_of(L"0123456789", 1) == std::wstring::npos) return 0x6F + (int)v; }
    if (n.size() == 1 && ((n[0] >= L'a' && n[0] <= L'z') || (n[0] >= L'0' && n[0] <= L'9'))) return (int)std::towupper(n[0]);
    return 0;
}

std::vector<MacroStep> ParseMacro(const std::wstring& spec, std::vector<std::wstring>* problems) {
    std::vector<MacroStep> out;
    for (auto& raw : SplitUnescaped(spec, L'|')) {
        std::wstring s = Trim(raw);
        if (s.empty()) continue;
        std::wstring low = Lower(s);
        MacroStep st;
        auto bad = [&]() { if (problems) problems->push_back(L"Not understood: " + s); };
        if (low == L"plain") st.kind = MacroStep::Plain;
        else if (low == L"rich") st.kind = MacroStep::Rich;
        else if (StartsWith(low, L"text:")) { st.kind = MacroStep::Text; st.arg = Unescape(s.substr(5)); }
        else if (StartsWith(low, L"key:")) { st.kind = MacroStep::Key; st.number = VkFromKeyName(s.substr(4)); st.arg = Trim(s.substr(4)); if (!st.number) { bad(); continue; } }
        else if (StartsWith(low, L"wait:")) { st.kind = MacroStep::Wait; st.number = wcstoll(s.c_str() + 5, nullptr, 10); if (st.number < 0 || st.number > 60000) { bad(); continue; } }
        else if (StartsWith(low, L"item:")) { st.kind = MacroStep::Item; st.number = wcstoll(s.c_str() + 5, nullptr, 10); if (st.number <= 0) { bad(); continue; } }
        else if (StartsWith(low, L"newest:")) { st.kind = MacroStep::Newest; st.number = wcstoll(s.c_str() + 7, nullptr, 10); if (st.number < 1 || st.number > 9999) { bad(); continue; } }
        else if (StartsWith(low, L"fav:")) { st.kind = MacroStep::Fav; st.number = wcstoll(s.c_str() + 4, nullptr, 10); if (st.number < 1 || st.number > 99) { bad(); continue; } }
        else if (StartsWith(low, L"slot:")) { st.kind = MacroStep::Slot; st.number = wcstoll(s.c_str() + 5, nullptr, 10); if (st.number < 1 || st.number > 9) { bad(); continue; } }
        else { bad(); continue; }
        out.push_back(st);
    }
    return out;
}

static bool Glob(const std::wstring& pat, const std::wstring& s) {
    size_t p = 0, i = 0, star = std::wstring::npos, mark = 0;
    while (i < s.size()) {
        if (p < pat.size() && (pat[p] == s[i])) { p++; i++; }
        else if (p < pat.size() && pat[p] == L'*') { star = p++; mark = i; }
        else if (star != std::wstring::npos) { p = star + 1; i = ++mark; }
        else return false;
    }
    while (p < pat.size() && pat[p] == L'*') p++;
    return p == pat.size();
}

PasteProfile ProfileFor(const std::wstring& text, const std::wstring& exeName) {
    PasteProfile pr;
    if (exeName.empty()) return pr;
    std::wstring exe = Lower(exeName);
    for (auto& kv : ParseNamedLines(text)) {
        std::wstring pat = Lower(kv.first);
        if (!Glob(pat, exe) && !Glob(pat, exe.size() > 4 && exe.substr(exe.size() - 4) == L".exe" ? exe.substr(0, exe.size() - 4) : exe)) continue;
        pr.matched = true;
        for (auto& part : SplitUnescaped(kv.second, L'|')) {
            std::wstring p = Trim(part), lp = Lower(p);
            if (lp == L"plain") pr.plain = true;
            else if (StartsWith(lp, L"pipeline:")) pr.pipeline = Trim(p.substr(9));
            else if (StartsWith(lp, L"delay:")) pr.delayMs = (int)std::clamp<long>(wcstol(p.c_str() + 6, nullptr, 10), 0, 5000);
            else if (StartsWith(lp, L"after:")) pr.afterVk = VkFromKeyName(p.substr(6));
        }
        return pr;
    }
    return pr;
}

int ParseHotkeyName(const std::wstring& s) {
    int mods = 0, vk = 0;
    size_t i = 0;
    std::vector<std::wstring> parts;
    while (i <= s.size()) {
        size_t j = s.find(L'+', i);
        if (j == std::wstring::npos) j = s.size();
        std::wstring p = Trim(s.substr(i, j - i));
        if (p.empty() && j + 1 <= s.size() && j < s.size() && i == j) { parts.push_back(L"+"); i = j + 2; continue; }   // "Ctrl++"
        parts.push_back(p);
        i = j + 1;
    }
    for (size_t k = 0; k < parts.size(); k++) {
        std::wstring p = Lower(parts[k]);
        if (k + 1 < parts.size()) {
            if (p == L"ctrl" || p == L"control") mods |= HKM_CTRL;
            else if (p == L"alt") mods |= HKM_ALT;
            else if (p == L"shift") mods |= HKM_SHIFT;
            else if (p == L"win" || p == L"windows") mods |= HKM_WIN;
            else return 0;
        } else {
            vk = VkFromKeyName(p);
            if (!vk && p.size() == 1) {
                switch (p[0]) { case L';': vk = 0xBA; break; case L'=': vk = 0xBB; break; case L',': vk = 0xBC; break; case L'-': vk = 0xBD; break; case L'.': vk = 0xBE; break;
                                case L'/': vk = 0xBF; break; case L'`': vk = 0xC0; break; case L'[': vk = 0xDB; break; case L'\\': vk = 0xDC; break; case L']': vk = 0xDD; break; case L'\'': vk = 0xDE; break; }
            }
            if (!vk && p.size() > 3 && StartsWith(p, L"num") && p.size() == 4 && iswdigit(p[3])) vk = 0x60 + (p[3] - L'0');
        }
    }
    return vk ? HotkeyPack(mods, vk) : 0;
}

std::vector<Binding> ParseBindings(const std::wstring& text, std::vector<std::wstring>* problems) {
    std::vector<Binding> out;
    for (auto& line : SplitLines(text)) {
        std::wstring t = Trim(line);
        if (t.empty() || t[0] == L'#') continue;
        size_t eq = t.find(L'=');
        if (eq == std::wstring::npos) { if (problems) problems->push_back(L"No = in: " + t); continue; }
        int k = ParseHotkeyName(Trim(t.substr(0, eq)));
        std::wstring cmd = Trim(t.substr(eq + 1));
        int mods = HotkeyMods(k), vk = HotkeyVk(k);
        bool fkey = vk >= 0x70 && vk <= 0x87;
        if (!k || cmd.empty() || (!mods && !fkey)) { if (problems) problems->push_back(L"Not understood: " + t); continue; }
        out.push_back({k, cmd});
    }
    return out;
}

// ---------------------------------------------------------------- exports
static std::wstring CsvField(const std::wstring& s) {
    if (s.find_first_of(L",\"\r\n") == std::wstring::npos) return s;
    std::wstring o = L"\"";
    for (wchar_t c : s) { if (c == L'"') o += L"\"\""; else o += c; }
    return o + L"\"";
}

std::wstring ExportCsv(const std::vector<ExportRow>& rows) {
    std::wstring o = L"time,kind,source,tags,text\r\n";
    for (auto& r : rows) o += CsvField(r.time) + L"," + CsvField(r.kind) + L"," + CsvField(r.source) + L"," + CsvField(r.tags) + L"," + CsvField(r.text) + L"\r\n";
    return o;
}

static std::wstring JsonStr(const std::wstring& s) {
    std::wstring o = L"\"";
    for (wchar_t c : s) {
        switch (c) {
        case L'"': o += L"\\\""; break;
        case L'\\': o += L"\\\\"; break;
        case L'\n': o += L"\\n"; break;
        case L'\r': o += L"\\r"; break;
        case L'\t': o += L"\\t"; break;
        default:
            if (c < 0x20) { wchar_t b[8]; swprintf(b, 8, L"\\u%04x", (unsigned)c); o += b; }
            else o += c;
        }
    }
    return o + L"\"";
}

std::wstring ExportJson(const std::vector<ExportRow>& rows) {
    std::wstring o = L"[\r\n";
    for (size_t i = 0; i < rows.size(); i++) {
        auto& r = rows[i];
        o += L"  {\"time\": " + JsonStr(r.time) + L", \"kind\": " + JsonStr(r.kind) + L", \"source\": " + JsonStr(r.source) + L", \"tags\": " + JsonStr(r.tags) + L", \"text\": " + JsonStr(r.text) + L"}";
        o += i + 1 < rows.size() ? L",\r\n" : L"\r\n";
    }
    return o + L"]\r\n";
}

// ---------------------------------------------------------------- backup generations
bool IsBackupName(const std::wstring& n) {
    static const std::wstring pre = L"FeatherClipboardManager-backup-", suf = L".cmbackup";
    if (n.size() != pre.size() + 15 + suf.size() || n.compare(0, pre.size(), pre) != 0 || n.compare(n.size() - suf.size(), suf.size(), suf) != 0) return false;
    for (size_t i = pre.size(); i < pre.size() + 15; i++) {
        wchar_t c = n[i];
        if (i == pre.size() + 8) { if (c != L'-') return false; }
        else if (c < L'0' || c > L'9') return false;
    }
    return true;
}

std::vector<std::wstring> GenerationsToDelete(std::vector<std::wstring> names, size_t keep) {
    std::vector<std::wstring> mine;
    for (auto& n : names) if (IsBackupName(n)) mine.push_back(n);
    std::sort(mine.rbegin(), mine.rend());                  // newest first: the names contain the date and time
    if (mine.size() <= keep) return {};
    return std::vector<std::wstring>(mine.begin() + (long)keep, mine.end());
}

}  // namespace core
