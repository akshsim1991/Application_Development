#include "sensitive.hpp"
#include "pdfium_api.hpp"
#include <algorithm>
#include <cwctype>
#include <cwchar>
#include <initializer_list>

namespace sensitive {

namespace {

bool digit(wchar_t c) { return c >= L'0' && c <= L'9'; }
bool upper(wchar_t c) { return c >= L'A' && c <= L'Z'; }
bool asciiAlnum(wchar_t c) { return digit(c) || upper(c) || (c >= L'a' && c <= L'z'); }
bool wordChar(wchar_t c) { return c == L'_' || std::iswalnum(static_cast<wint_t>(c)); }
bool at(const std::wstring& s, size_t i, bool (*f)(wchar_t)) { return i < s.size() && f(s[i]); }

std::wstring lower(std::wstring s) { for (auto& c : s) c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c))); return s; }

struct Finder {
    const std::wstring& t;
    unsigned kinds;
    std::vector<bool> taken;
    std::vector<Hit> hits;
    Finder(const std::wstring& text, unsigned k) : t(text), kinds(k), taken(text.size(), false) {}

    bool free(size_t a, size_t b) const { for (size_t i = a; i < b; ++i) if (taken[i]) return false; return true; }
    void add(Kind k, size_t a, size_t b) {
        if (!(kinds & k) || a >= b || !free(a, b)) return;
        for (size_t i = a; i < b; ++i) taken[i] = true;
        Hit h;
        h.kind = k;
        h.start = static_cast<int>(a);
        h.count = static_cast<int>(b - a);
        h.text = t.substr(a, b - a);
        hits.push_back(h);
    }
    bool boundaryBefore(size_t a) const { return a == 0 || !wordChar(t[a - 1]); }
    bool boundaryAfter(size_t b) const { return b >= t.size() || !wordChar(t[b]); }
    // A card network's numbers: Visa 4, Mastercard 51-55 / 2221-2720, Amex 34 / 37, RuPay and Discover 6, JCB 35, Diners 36 / 38.
    static bool cardPrefix(const std::wstring& d) {
        const int two = (d[0] - L'0') * 10 + (d[1] - L'0');
        const int four = two * 100 + (d[2] - L'0') * 10 + (d[3] - L'0');
        return d[0] == L'4' || (two >= 51 && two <= 55) || (four >= 2221 && four <= 2720) || two == 34 || two == 37 || d[0] == L'6' ||
               two == 35 || two == 36 || two == 38;
    }

    // name.surname+tag@mail.example.co.in
    void emails() {
        auto local = [](wchar_t c) { return asciiAlnum(c) || c == L'.' || c == L'_' || c == L'%' || c == L'+' || c == L'-'; };
        auto domain = [](wchar_t c) { return asciiAlnum(c) || c == L'.' || c == L'-'; };
        for (size_t at_ = t.find(L'@'); at_ != std::wstring::npos; at_ = t.find(L'@', at_ + 1)) {
            size_t a = at_, b = at_ + 1;
            while (a > 0 && local(t[a - 1])) --a;
            while (b < t.size() && domain(t[b])) ++b;
            while (a < at_ && (t[a] == L'.' || t[a] == L'-')) ++a;
            while (b > at_ + 1 && (t[b - 1] == L'.' || t[b - 1] == L'-')) --b;
            if (a == at_) continue;
            const std::wstring dom = t.substr(at_ + 1, b - at_ - 1);
            const size_t dot = dom.rfind(L'.');
            if (dot == std::wstring::npos || dot == 0 || dom.size() - dot - 1 < 2) continue;
            bool tld = true;
            for (size_t i = dot + 1; i < dom.size(); ++i) tld = tld && std::iswalpha(static_cast<wint_t>(dom[i]));
            if (tld) add(Email, a, b);
        }
    }

    // ABCPE1234F; IFSC: SBIN0001234 (with bank accounts)
    void codes() {
        for (size_t i = 0; i + 10 <= t.size(); ++i) {
            if (!boundaryBefore(i) || !upper(t[i])) continue;
            if (i + 10 <= t.size() && boundaryAfter(i + 10) && panValid(t.substr(i, 10))) { add(Pan, i, i + 10); continue; }
            if (i + 11 <= t.size() && boundaryAfter(i + 11)) {
                bool ifsc = upper(t[i]) && upper(t[i + 1]) && upper(t[i + 2]) && upper(t[i + 3]) && t[i + 4] == L'0';
                for (size_t j = i + 5; ifsc && j < i + 11; ++j) ifsc = upper(t[j]) || digit(t[j]);
                if (ifsc) add(Bank, i, i + 11);
            }
        }
    }

    bool bankWordsBefore(size_t a) const {
        const size_t from = a > 60 ? a - 60 : 0;
        const std::wstring before = lower(t.substr(from, a - from));
        for (const wchar_t* w : {L"account", L"a/c", L"acct", L"ac no", L"a/c no", L"bank"})
            if (before.find(w) != std::wstring::npos) return true;
        return false;
    }

    // Runs of digits, joined when one or two separators (space, hyphen, dot, brackets) stand between them:
    // 98450 12345, +91-98450-12345, (080) 2345 6789, 2345 6789 0123.
    void numbers() {
        struct Group { size_t a, b; };
        std::vector<Group> g;
        for (size_t i = 0; i < t.size();) {
            if (!digit(t[i])) { ++i; continue; }
            size_t j = i;
            while (j < t.size() && digit(t[j])) ++j;
            g.push_back({i, j});
            i = j;
        }
        auto joinable = [&](size_t endPrev, size_t startNext) {
            const size_t n = startNext - endPrev;
            if (n < 1 || n > 2) return false;
            for (size_t i = endPrev; i < startNext; ++i)
                if (t[i] != L' ' && t[i] != L'-' && t[i] != L'.' && t[i] != L'(' && t[i] != L')') return false;
            return !(n == 2 && t[endPrev] == t[endPrev + 1] && t[endPrev] != L')');   // "1 - 2" or "1..2" is not one number
        };
        for (size_t s = 0; s < g.size();) {
            size_t found = 0;
            for (size_t k = std::min<size_t>(5, g.size() - s); k >= 1 && !found; --k) {
                bool ok = true;
                for (size_t i = s + 1; i < s + k && ok; ++i) ok = joinable(g[i - 1].b, g[i].a);
                if (!ok) continue;
                size_t a = g[s].a, b = g[s + k - 1].b;
                bool plus = false;
                if (a > 0 && t[a - 1] == L'+') { --a; plus = true; }
                else if (a > 0 && t[a - 1] == L'(') --a;
                if (plus && a > 0 && t[a - 1] == L'(') --a;
                // not part of a word, a decimal number or a longer list of digits
                if (!boundaryBefore(a) || !boundaryAfter(b)) continue;
                if (a >= 2 && (t[a - 1] == L'.' || t[a - 1] == L',' || t[a - 1] == L'/') && digit(t[a - 2])) continue;
                if (b + 1 < t.size() && (t[b] == L'.' || t[b] == L',' || t[b] == L'/') && digit(t[b + 1])) continue;
                std::wstring d;
                std::vector<size_t> sizes;
                bool dashesOnly = true;
                for (size_t i = s; i < s + k; ++i) {
                    d += t.substr(g[i].a, g[i].b - g[i].a);
                    sizes.push_back(g[i].b - g[i].a);
                    if (i > s) for (size_t c = g[i - 1].b; c < g[i].a; ++c) dashesOnly = dashesOnly && t[c] == L'-';
                }
                Kind kind = Kind(0);
                const bool aadhaarShape = sizes == std::vector<size_t>{12} || sizes == std::vector<size_t>{4, 4, 4};
                bool spacedOnly = true;   // (a card number's groups are kept apart by spaces or hyphens only)
                for (size_t i = s + 1; i < s + k; ++i) for (size_t c = g[i - 1].b; c < g[i].a; ++c) spacedOnly = spacedOnly && (t[c] == L' ' || t[c] == L'-');
                if (!plus && d.size() >= 13 && d.size() <= 19 && spacedOnly && cardPrefix(d) && luhnValid(d)) kind = Card;
                else if (!plus && sizes == std::vector<size_t>{3, 2, 4} && dashesOnly && d.substr(0, 3) != L"000" && d.substr(0, 3) != L"666" &&
                         d[0] != L'9' && d.substr(3, 2) != L"00" && d.substr(5) != L"0000")
                    kind = IdNumber;   // a US social security number: 123-45-6789
                else if (!plus && d.size() == 12 && d[0] >= L'2' && aadhaarShape && verhoeffValid(d)) kind = Aadhaar;
                else if (!plus && d.size() >= 9 && d.size() <= 18 && (k == 1 || dashesOnly) && bankWordsBefore(a)) kind = Bank;
                else if ((plus && d.size() >= 10 && d.size() <= 13) ||
                         (d.size() == 10 && d[0] >= L'6') ||
                         (d.size() == 12 && d[0] == L'9' && d[1] == L'1' && d[2] >= L'6') ||
                         (d.size() == 11 && d[0] == L'0' && d[1] != L'0'))
                    kind = Phone;
                if (kind && (kinds & kind)) {
                    add(kind, a, b);
                    found = k;
                }
            }
            s += found ? found : 1;
        }
    }

    // ---- letters and digits together: IBAN, GSTIN, voter ID, driving licence, vehicle number, passport ----

    // A run of capital letters and digits (with single spaces between groups of 4, as IBANs are written), from a word start.
    size_t codeEnd(size_t a, bool spaced) const {
        size_t b = a;
        while (b < t.size()) {
            if (upper(t[b]) || digit(t[b])) { ++b; continue; }
            if (spaced && t[b] == L' ' && b + 1 < t.size() && (upper(t[b + 1]) || digit(t[b + 1])) && b > a) { ++b; continue; }
            break;
        }
        return b;
    }

    void idCodes() {
        static const std::wstring states = L"AN AP AR AS BR CG CH DD DL DN GA GJ HP HR JH JK KA KL LA LD MH ML MN MP MZ NL OD OR PB PY RJ SK TN TR TS UK UP WB";
        auto state = [&](size_t i) { return i + 1 < t.size() && upper(t[i]) && upper(t[i + 1]) && states.find(t.substr(i, 2)) != std::wstring::npos; };
        for (size_t i = 0; i < t.size(); ++i) {
            if (!boundaryBefore(i) || !(upper(t[i]) || digit(t[i]))) continue;
            // IBAN: country, two check digits, then up to 30 letters and digits (often in groups of four); mod 97 == 1
            if (upper(t[i]) && at(t, i + 1, upper) && at(t, i + 2, digit) && at(t, i + 3, digit)) {
                size_t b = codeEnd(i, true);
                while (b > i && t[b - 1] == L' ') --b;
                std::wstring compact;
                for (size_t c = i; c < b; ++c) if (t[c] != L' ') compact += t[c];
                for (; compact.size() >= 15; ) {   // (the longest valid prefix that ends a word)
                    if (compact.size() <= 34 && boundaryAfter(b) && ibanValid(compact)) { add(IdNumber, i, b); break; }
                    // drop the last group (a word after the IBAN)
                    size_t sp = t.rfind(L' ', b - 1);
                    if (sp == std::wstring::npos || sp <= i) break;
                    b = sp;
                    compact.clear();
                    for (size_t c = i; c < b; ++c) if (t[c] != L' ') compact += t[c];
                }
                if (!free(i, i + 1)) continue;
            }
            // GSTIN: 2 digits (state 01-38), PAN, entity number, Z, check character: 29ABCPE1234F1Z5
            if (digit(t[i]) && i + 15 <= t.size() && boundaryAfter(i + 15) && gstinValid(t.substr(i, 15))) { add(IdNumber, i, i + 15); continue; }
            if (!upper(t[i])) continue;
            // voter ID (EPIC): three letters, seven digits: ABC1234567
            if (i + 10 <= t.size() && boundaryAfter(i + 10) && upper(t[i + 1]) && upper(t[i + 2])) {
                bool ok = true;
                for (size_t c = i + 3; c < i + 10 && ok; ++c) ok = digit(t[c]);
                if (ok) { add(IdNumber, i, i + 10); continue; }
            }
            if (state(i)) {
                // driving licence: state, RTO (2 digits), year, 7 digits: MH12 20110012345, KA0120190001234
                size_t c = i + 2;
                auto sep = [&]() { if (c < t.size() && (t[c] == L' ' || t[c] == L'-')) ++c; };
                sep();
                if (at(t, c, digit) && at(t, c + 1, digit)) {
                    size_t r = c + 2;
                    size_t c2 = r;
                    if (c2 < t.size() && (t[c2] == L' ' || t[c2] == L'-')) ++c2;
                    bool dl = c2 + 11 <= t.size() && (t.compare(c2, 2, L"19") == 0 || t.compare(c2, 2, L"20") == 0);
                    for (size_t k = c2; dl && k < c2 + 11; ++k) dl = digit(t[k]);
                    if (dl && boundaryAfter(c2 + 11)) { add(IdNumber, i, c2 + 11); continue; }
                }
                // vehicle number: state, district (1-2 digits), series (1-3 letters), number (4 digits): KA 01 AB 1234
                c = i + 2; sep();
                size_t d0 = c;
                while (c < t.size() && digit(t[c]) && c - d0 < 2) ++c;
                if (c > d0) {
                    sep();
                    size_t l0 = c;
                    while (c < t.size() && upper(t[c]) && c - l0 < 3) ++c;
                    if (c > l0) {
                        sep();
                        bool num = c + 4 <= t.size();
                        for (size_t k = c; num && k < c + 4; ++k) num = digit(t[k]);
                        if (num && boundaryAfter(c + 4)) { add(IdNumber, i, c + 4); continue; }
                    }
                }
            }
            // passport: a letter and seven digits, with the word "passport" shortly before (K1234567)
            if (i + 8 <= t.size() && boundaryAfter(i + 8)) {
                bool ok = true;
                for (size_t c = i + 1; c < i + 8 && ok; ++c) ok = digit(t[c]);
                if (ok && wordsBefore(i, 50, {L"passport"})) { add(IdNumber, i, i + 8); continue; }
            }
        }
    }

    bool wordsBefore(size_t a, size_t span, std::initializer_list<const wchar_t*> words) const {
        const size_t from = a > span ? a - span : 0;
        const std::wstring before = lower(t.substr(from, a - from));
        for (const wchar_t* w : words) if (before.find(w) != std::wstring::npos) return true;
        return false;
    }

    // ---- IP addresses: 192.168.1.20 (four numbers 0-255) ----
    void ipAddresses() {
        for (size_t i = 0; i < t.size(); ++i) {
            if (!digit(t[i]) || !boundaryBefore(i) || (i > 0 && t[i - 1] == L'.')) continue;
            size_t c = i;
            int parts = 0;
            bool ok = true;
            while (parts < 4 && ok) {
                size_t d0 = c;
                int v = 0;
                while (c < t.size() && digit(t[c]) && c - d0 < 3) v = v * 10 + (t[c++] - L'0');
                ok = c > d0 && v <= 255 && !(c - d0 > 1 && t[d0] == L'0');
                ++parts;
                if (parts < 4) { if (ok && c < t.size() && t[c] == L'.' && at(t, c + 1, digit)) ++c; else ok = false; }
            }
            if (ok && parts == 4 && boundaryAfter(c) && !(c < t.size() && t[c] == L'.' && at(t, c + 1, digit)) &&
                !wordsBefore(i, 12, {L"version", L"ver.", L" v"}))
                add(IpAddress, i, c);
        }
    }

    // ---- dates of birth: a date shortly after "Date of birth", "DOB", "Born"... ----
    static int monthOf(const std::wstring& w) {
        static const wchar_t* m[] = {L"jan", L"feb", L"mar", L"apr", L"may", L"jun", L"jul", L"aug", L"sep", L"oct", L"nov", L"dec"};
        const std::wstring l = lower(w);
        if (l.size() < 3) return 0;
        for (int i = 0; i < 12; ++i) if (l.compare(0, 3, m[i]) == 0) return i + 1;
        return 0;
    }
    // The end of a date starting at a (12/03/1990, 1990-03-12, 12 March 1990, 12th Mar 1990, March 12, 1990), else 0.
    size_t dateAt(size_t a) const {
        size_t c = a;
        auto num = [&](size_t mn, size_t mx) { size_t d0 = c; while (c < t.size() && digit(t[c]) && c - d0 < mx) ++c; return c - d0 >= mn && !at(t, c, digit); };
        auto word = [&]() { size_t d0 = c; while (c < t.size() && std::iswalpha(static_cast<wint_t>(t[c]))) ++c; return t.substr(d0, c - d0); };
        auto spaces = [&]() { while (c < t.size() && (t[c] == L' ' || t[c] == L',' || t[c] == L'.')) ++c; };
        if (at(t, c, digit)) {
            const size_t first = c;
            if (num(1, 4)) {
                const size_t n1 = c - first;
                if (c < t.size() && (t[c] == L'/' || t[c] == L'-' || t[c] == L'.')) {
                    const wchar_t sep = t[c++];
                    if (num(1, 2) && c < t.size() && t[c] == sep) { ++c; if (num(n1 == 4 ? 1 : 2, n1 == 4 ? 2 : 4)) return c; }
                    return 0;
                }
                if (n1 <= 2) {   // 12 March 1990, 12th Mar 1990
                    if (c + 2 <= t.size() && std::iswalpha(static_cast<wint_t>(t[c]))) { const std::wstring suf = lower(t.substr(c, 2)); if (suf == L"st" || suf == L"nd" || suf == L"rd" || suf == L"th") c += 2; }
                    spaces();
                    if (!monthOf(word())) return 0;
                    spaces();
                    if (num(4, 4)) return c;
                }
            }
            return 0;
        }
        if (monthOf(word())) {   // March 12, 1990
            spaces();
            if (!num(1, 2)) return 0;
            if (c + 2 <= t.size() && std::iswalpha(static_cast<wint_t>(t[c]))) c += 2;
            spaces();
            if (num(4, 4)) return c;
        }
        return 0;
    }
    void birthDates() {
        const std::wstring l = lower(t);
        for (const wchar_t* label : {L"date of birth", L"d.o.b", L"dob", L"birth date", L"birthdate", L"born on", L"born", L"birthday"}) {
            const size_t n = std::wcslen(label);
            for (size_t p = l.find(label); p != std::wstring::npos; p = l.find(label, p + 1)) {
                if (!boundaryBefore(p) || !boundaryAfter(p + n - (label[n - 1] == L'.' ? 1 : 0))) continue;
                size_t c = p + n;
                for (int k = 0; k < 25 && c < t.size() && !digit(t[c]) && !(std::iswupper(static_cast<wint_t>(t[c])) && monthOf(t.substr(c, 3))) && t[c] != L'\n'; ++k) ++c;
                if (c >= t.size() || t[c] == L'\n') continue;
                if (size_t e = dateAt(c)) add(BirthDate, c, e);
            }
        }
    }

    // ---- text by lines (names and addresses are found line by line) ----
    struct Line { size_t a, b; };
    std::vector<Line> lines() const {
        std::vector<Line> out;
        size_t a = 0;
        for (size_t i = 0; i <= t.size(); ++i)
            if (i == t.size() || t[i] == L'\n' || t[i] == L'\r') {
                if (i > a) out.push_back({a, i});
                a = i + 1;
            }
        return out;
    }
    static bool hasWord(const std::wstring& lowerText, const wchar_t* w) {
        const size_t n = std::wcslen(w);
        for (size_t p = lowerText.find(w); p != std::wstring::npos; p = lowerText.find(w, p + 1)) {
            const bool before = p == 0 || !std::iswalpha(static_cast<wint_t>(lowerText[p - 1]));
            const bool after = p + n >= lowerText.size() || !std::iswalpha(static_cast<wint_t>(lowerText[p + n]));
            if (before && after) return true;
        }
        return false;
    }

    // ---- postal addresses ----
    static const std::vector<const wchar_t*>& streetWords() {
        static const std::vector<const wchar_t*> w{L"road", L"rd", L"street", L"st", L"lane", L"ln", L"avenue", L"ave", L"nagar", L"colony", L"layout",
            L"cross", L"main", L"sector", L"block", L"phase", L"stage", L"flat", L"house", L"h.no", L"apartment", L"apartments", L"apt", L"floor",
            L"building", L"bldg", L"tower", L"society", L"near", L"opp", L"opposite", L"behind", L"village", L"post", L"taluk", L"tehsil",
            L"district", L"dist", L"mandal", L"ward", L"marg", L"chowk", L"gali", L"plot", L"extension", L"extn", L"enclave", L"vihar",
            L"puram", L"drive", L"court", L"boulevard", L"blvd", L"terrace", L"crescent", L"square", L"highway", L"po", L"p.o", L"pin",
            L"pincode", L"suite", L"unit", L"box"};
        return w;
    }
    static const std::vector<const wchar_t*>& placeWords() {
        static const std::vector<const wchar_t*> w{L"andhra pradesh", L"arunachal", L"assam", L"bihar", L"chhattisgarh", L"goa", L"gujarat", L"haryana",
            L"himachal", L"jharkhand", L"karnataka", L"kerala", L"madhya pradesh", L"maharashtra", L"manipur", L"meghalaya", L"mizoram",
            L"nagaland", L"odisha", L"punjab", L"rajasthan", L"sikkim", L"tamil nadu", L"telangana", L"tripura", L"uttar pradesh",
            L"uttarakhand", L"west bengal", L"delhi", L"new delhi", L"mumbai", L"bengaluru", L"bangalore", L"chennai", L"kolkata",
            L"hyderabad", L"pune", L"ahmedabad", L"jaipur", L"lucknow", L"kochi", L"mysuru", L"mysore", L"india", L"london", L"usa",
            L"united states", L"united kingdom", L"canada", L"australia"};
        return w;
    }
    bool streetLine(size_t a, size_t b) const {
        const std::wstring l = lower(t.substr(a, b - a));
        for (const wchar_t* w : streetWords()) if (hasWord(l, w)) return true;
        for (size_t i = a; i < b; ++i)   // a house number: "No. 12", "#12", "12/3", "4B"
            if (t[i] == L'#' && at(t, i + 1, digit)) return true;
        return false;
    }
    bool placeLine(size_t a, size_t b) const {
        const std::wstring l = lower(t.substr(a, b - a));
        for (const wchar_t* w : placeWords()) if (hasWord(l, w)) return true;
        return false;
    }
    // A postal code on the line: Indian PIN (560001, 560 001), US ZIP after a state (IL 62704, 62704-1234), UK postcode.
    bool postcodeLine(size_t a, size_t b) const {
        for (size_t i = a; i < b; ++i) {
            if (!digit(t[i]) || (i > a && (digit(t[i - 1]) || std::iswalpha(static_cast<wint_t>(t[i - 1]))))) continue;
            size_t c = i;
            while (c < b && digit(t[c])) ++c;
            size_t n = c - i;
            if (n == 3 && c + 4 <= b && t[c] == L' ' && digit(t[c + 1]) && digit(t[c + 2]) && digit(t[c + 3]) && (c + 4 == b || !digit(t[c + 4]))) n = 6;
            if (n == 6 && t[i] != L'0' && (c >= b || !(digit(t[c]) || t[c] == L'.' || t[c] == L','))) return true;   // (not 1,234,567)
            if (n == 5 && i >= a + 3 && t[i - 1] == L' ' && upper(t[i - 2]) && upper(t[i - 3]) && (i - 4 < a || !std::iswalpha(static_cast<wint_t>(t[i - 4])))) return true;
        }
        for (size_t i = a; i + 5 < b; ++i) {   // SW1A 1AA, M1 1AE, B33 8TH
            if (!upper(t[i]) || (i > a && std::iswalnum(static_cast<wint_t>(t[i - 1])))) continue;
            size_t c = i;
            while (c < b && upper(t[c]) && c - i < 2) ++c;
            if (!at(t, c, digit)) continue;
            while (c < b && (digit(t[c]) || upper(t[c])) && c - i < 4) ++c;
            if (c < b && t[c] == L' ' && c + 4 <= b && digit(t[c + 1]) && upper(t[c + 2]) && upper(t[c + 3]) && (c + 4 == b || !std::iswalnum(static_cast<wint_t>(t[c + 4]))))
                return true;
        }
        return false;
    }
    // Where the address on a line stops: before "Phone", "Mobile", "Tel", "E-mail" or an e-mail address on the same line.
    size_t addressEnd(size_t a, size_t b) const {
        const std::wstring l = lower(t.substr(a, b - a));
        size_t cut = l.size();
        for (const wchar_t* w : {L"phone", L"mobile", L"tel", L"email", L"e-mail", L"fax", L"gst", L"pan"})
            for (size_t p = l.find(w); p != std::wstring::npos && p < cut; p = l.find(w, p + 1))
                if (p == 0 || !std::iswalpha(static_cast<wint_t>(l[p - 1]))) { cut = p; break; }
        while (cut > 0 && (l[cut - 1] == L' ' || l[cut - 1] == L',' || l[cut - 1] == L'|' || l[cut - 1] == L';')) --cut;
        return a + cut;
    }
    void addresses() {
        const std::vector<Line> ls = lines();
        std::vector<bool> used(ls.size(), false);
        auto labelled = [&](size_t a, size_t b, size_t& valueStart) {
            const std::wstring l = lower(t.substr(a, b - a));
            for (const wchar_t* w : {L"residential address", L"permanent address", L"present address", L"correspondence address",
                                     L"address for communication", L"registered office", L"office address", L"home address",
                                     L"mailing address", L"billing address", L"shipping address", L"address"}) {
                const size_t p = l.find(w);
                if (p == std::wstring::npos || (p > 0 && std::iswalpha(static_cast<wint_t>(l[p - 1])))) continue;
                size_t c = p + std::wcslen(w);
                while (c < l.size() && (l[c] == L' ' || l[c] == L':' || l[c] == L'-')) ++c;
                if (c == p + std::wcslen(w) && !(c < l.size() && l[c - 1] == L':')) {   // "Address" must be followed by ":" or "-"
                    bool colon = false;
                    for (size_t k = p + std::wcslen(w); k < c; ++k) colon = colon || l[k] == L':' || l[k] == L'-';
                    if (!colon) continue;
                }
                bool colon = false;
                for (size_t k = p + std::wcslen(w); k < c; ++k) colon = colon || l[k] == L':' || l[k] == L'-';
                if (!colon) continue;
                valueStart = a + c;
                return true;
            }
            return false;
        };
        for (size_t i = 0; i < ls.size(); ++i) {
            if (used[i]) continue;
            size_t start = 0;
            size_t first = i, last = i;
            bool found = false;
            if (labelled(ls[i].a, ls[i].b, start)) {   // "Address: 12, 4th Cross, Indiranagar" and the lines that go on with it
                found = start < ls[i].b || i + 1 < ls.size();
                if (start >= ls[i].b) { if (i + 1 >= ls.size()) continue; first = i + 1; start = ls[i + 1].a; }
                last = first;
                while (last + 1 < ls.size() && last - first < 3) {
                    const Line& n = ls[last + 1];
                    const std::wstring nl = lower(t.substr(n.a, n.b - n.a));
                    if (nl.find(L':') != std::wstring::npos && nl.find(L':') < 25 && !postcodeLine(n.a, n.b)) break;   // another field
                    if (!(streetLine(n.a, n.b) || placeLine(n.a, n.b) || postcodeLine(n.a, n.b) || t[ls[last].b - 1] == L',')) break;
                    ++last;
                    if (postcodeLine(n.a, n.b)) break;
                }
            } else if (postcodeLine(ls[i].a, ls[i].b) && (streetLine(ls[i].a, ls[i].b) || placeLine(ls[i].a, ls[i].b))) {
                // a line with a postal code and a place or street: it and the street lines just above it
                first = i;
                while (first > 0 && i - first < 3 && !used[first - 1] && streetLine(ls[first - 1].a, ls[first - 1].b) &&
                       lower(t.substr(ls[first - 1].a, ls[first - 1].b - ls[first - 1].a)).find(L':') == std::wstring::npos)
                    --first;
                // a single line needs a street word too ("Bengaluru 560001" alone is a city, not an address)
                if (first == i && !streetLine(ls[i].a, ls[i].b)) continue;
                start = ls[first].a;
                last = i;
                found = true;
            }
            if (!found) continue;
            const size_t end = addressEnd(ls[last].a, ls[last].b);
            if (end <= start + 4) continue;
            for (size_t k = first; k <= last; ++k) used[k] = true;
            addFree(Address, start, end);
        }
    }

    // Adds the parts of a..b not found already (an address with a phone number on its line keeps both).
    void addFree(Kind k, size_t a, size_t b) {
        size_t s0 = a;
        for (size_t i = a; i <= b; ++i)
            if (i == b || taken[i]) {
                size_t x = s0, y = i;
                while (x < y && (t[x] == L' ' || t[x] == L',' || t[x] == L'\n' || t[x] == L'\r')) ++x;
                while (y > x && (t[y - 1] == L' ' || t[y - 1] == L',' || t[y - 1] == L'\n' || t[y - 1] == L'\r')) --y;
                if (y > x + 2) add(k, x, y);
                s0 = i + 1;
            }
    }

    // ---- people's names ----
    static bool capWord(const std::wstring& w) {   // Priya, O'Brien, D'Souza, ALL CAPS (RAJESH)
        if (w.size() < 2 || !std::iswupper(static_cast<wint_t>(w[0]))) return false;
        bool lowerSeen = false, allUpper = true;
        for (size_t i = 1; i < w.size(); ++i) {
            const wchar_t c = w[i];
            if (std::iswlower(static_cast<wint_t>(c))) { lowerSeen = true; allUpper = false; }
            else if (std::iswupper(static_cast<wint_t>(c))) { if (lowerSeen && !(w[i - 1] == L'\'' || w[i - 1] == L'-')) return false; }
            else if (c != L'\'' && c != L'-') return false;
        }
        return lowerSeen || allUpper;
    }
    static bool notNameWord(const std::wstring& w) {
        static const std::vector<const wchar_t*> stop{L"the", L"and", L"of", L"for", L"date", L"no", L"number", L"address", L"phone", L"mobile",
            L"email", L"signature", L"sign", L"name", L"age", L"sex", L"male", L"female", L"gender", L"dob", L"place", L"road", L"street",
            L"nagar", L"colony", L"limited", L"ltd", L"pvt", L"private", L"inc", L"llp", L"bank", L"company", L"department", L"university",
            L"college", L"school", L"hospital", L"office", L"india", L"page", L"total", L"amount", L"account", L"customer", L"report",
            L"january", L"february", L"march", L"april", L"may", L"june", L"july", L"august", L"september", L"october", L"november",
            L"december", L"monday", L"tuesday", L"wednesday", L"thursday", L"friday", L"saturday", L"sunday", L"yes", L"na", L"n/a", L"nil",
            L"mr", L"mrs", L"ms", L"miss", L"mx", L"dr", L"prof", L"shri", L"sri", L"smt", L"kumari", L"km", L"sir", L"madam", L"dear"};   // (titles: the name follows)
        const std::wstring l = lower(w);
        for (const wchar_t* s : stop) if (l == s) return true;
        return false;
    }
    // The name starting at a: 1-4 capitalised words or initials (A. K. Sharma), on one line. Returns the end (0: none).
    size_t nameAt(size_t a, bool needTwo) const {
        size_t c = a, end = 0;
        int words = 0, full = 0;
        while (c < t.size() && words < 5) {
            size_t w0 = c;
            while (c < t.size() && (std::iswalpha(static_cast<wint_t>(t[c])) || t[c] == L'\'' || t[c] == L'-')) ++c;
            const std::wstring w = t.substr(w0, c - w0);
            const bool initial = w.size() == 1 && std::iswupper(static_cast<wint_t>(w[0]));
            if (initial) { if (c < t.size() && t[c] == L'.') ++c; }
            else if (!capWord(w) || notNameWord(w)) { c = w0; break; }
            else ++full;
            ++words;
            end = c;
            if (c < t.size() && t[c] == L' ' && c + 1 < t.size() && std::iswupper(static_cast<wint_t>(t[c + 1]))) { ++c; continue; }
            break;
        }
        if (full == 0 || (needTwo && words < 2)) return 0;
        while (end > a && t[end - 1] == L'.') --end;   // (a full stop after the name)
        return end;
    }
    void names() {
        const std::wstring l = lower(t);
        // 1. after a title: Mr. Rajesh Kumar, Smt. Lakshmi, Dr A. K. Sharma
        for (const wchar_t* title : {L"mr", L"mrs", L"ms", L"miss", L"mx", L"dr", L"prof", L"shri", L"sri", L"smt", L"kumari", L"km", L"master", L"sir", L"madam", L"late"}) {
            const size_t n = std::wcslen(title);
            for (size_t p = l.find(title); p != std::wstring::npos; p = l.find(title, p + 1)) {
                if (!boundaryBefore(p) || p + n >= t.size() || std::iswalpha(static_cast<wint_t>(t[p + n]))) continue;
                if (!std::iswupper(static_cast<wint_t>(t[p]))) continue;   // ("dr" inside text: only Dr, Mr...)
                size_t c = p + n;
                if (c < t.size() && t[c] == L'.') ++c;
                if (c >= t.size() || t[c] != L' ') continue;
                ++c;
                if (size_t e = nameAt(c, false)) add(Name, c, e);
            }
        }
        // 2. after a label: "Name:", "Father's name -", "Applicant:", "Dear"
        for (const wchar_t* label : {L"full name", L"father's name", L"father name", L"mother's name", L"mother name", L"husband's name",
                                     L"spouse name", L"spouse", L"guardian", L"nominee", L"applicant's name", L"applicant", L"patient name",
                                     L"patient", L"employee name", L"employee", L"customer name", L"account holder", L"holder name",
                                     L"beneficiary", L"signed by", L"prepared by", L"contact person", L"student name", L"candidate name",
                                     L"candidate", L"name"}) {
            const size_t n = std::wcslen(label);
            for (size_t p = l.find(label); p != std::wstring::npos; p = l.find(label, p + 1)) {
                if (!boundaryBefore(p)) continue;
                if (std::wstring(label) == L"name" && p >= 2) {   // "Company name", "Bank name", "File name": not a person
                    size_t q = p - 1;
                    while (q > 0 && t[q] == L' ') --q;
                    size_t q0 = q;
                    while (q0 > 0 && std::iswalpha(static_cast<wint_t>(t[q0 - 1]))) --q0;
                    const std::wstring prev = lower(t.substr(q0, q + 1 - q0));
                    static const std::vector<std::wstring> things{L"company", L"bank", L"branch", L"file", L"user", L"host", L"domain", L"project",
                        L"product", L"scheme", L"plan", L"business", L"firm", L"shop", L"school", L"college", L"hospital", L"organisation",
                        L"organization", L"brand", L"trade", L"village", L"street", L"place", L"course", L"item", L"field", L"display"};
                    if (std::find(things.begin(), things.end(), prev) != things.end()) continue;
                }
                size_t c = p + n;
                bool colon = false;
                while (c < t.size() && (t[c] == L' ' || t[c] == L':' || t[c] == L'-' || t[c] == L'\t')) { colon = colon || t[c] == L':' || t[c] == L'-'; ++c; }
                if (!colon) continue;
                if (size_t e = nameAt(c, false)) add(Name, c, e);
            }
        }
        for (size_t p = t.find(L"Dear "); p != std::wstring::npos; p = t.find(L"Dear ", p + 1))
            if (boundaryBefore(p)) if (size_t e = nameAt(p + 5, false)) add(Name, p + 5, e);
        // 3. a well-known first name and a surname: Priya Sharma, John Smith
        static const std::wstring firstNames = L" aarav aarti abdul abhishek aditi aditya ajay akash akhil alok amit amitabh amrita anand ananya anil anita anjali ankit anu"
            L" anupama anusha apoorva arjun arun aruna arvind asha ashok ashwin ayesha bhavana bhavya chandra chetan deepa deepak deepika devi dhruv"
            L" dinesh divya farhan farah gaurav geeta girish gopal govind harish harsha hema hemant indira ishaan isha jaya jayant jyoti kabir kamal"
            L" karan karthik kavita kavya kiran krishna kumar lakshmi lalita latha madhu mahesh manish manju manoj meena meera mohan mohammed mohammad"
            L" mukesh murali nadia naveen neha nikhil nisha nitin padma pallavi pankaj pooja prakash pranav prasad prashant pratibha praveen preeti"
            L" priya priyanka rahul raj rajesh rajiv raju rakesh ramesh rani ravi rekha renu rohan rohit sachin sadhana sagar sameer sandeep sangeeta"
            L" sanjay santosh sapna sarita satish savita seema shalini shankar sharmila shilpa shiva shreya shruti shweta siddharth sneha sonia"
            L" srinivas subhash suchitra sudha sujata sumit sunil sunita suresh sushma swati tanvi tarun uma usha varun vidya vijay vikas vikram"
            L" vinay vinod vishal vivek yash yogesh zainab zoya"
            L" aaron adam alan alex alexander alice amanda amy andrew angela anna anne anthony barbara benjamin brian carol caroline catherine"
            L" charles charlotte chris christopher daniel david deborah donald dorothy edward elizabeth emily emma eric frank gary george grace"
            L" hannah harry helen henry jack james jane jason jennifer jessica john jonathan joseph joshua julia karen kate kenneth kevin laura"
            L" linda lisa margaret maria mark mary matthew michael michelle nancy nicholas olivia patricia paul peter rachel rebecca richard robert"
            L" ryan samuel sandra sarah scott sophie stephen steven susan thomas timothy victoria william ";
        for (size_t i = 0; i < t.size(); ++i) {
            if (!boundaryBefore(i) || !std::iswupper(static_cast<wint_t>(t[i]))) continue;
            size_t c = i;
            while (c < t.size() && std::iswalpha(static_cast<wint_t>(t[c]))) ++c;
            const std::wstring w = lower(t.substr(i, c - i));
            if (w.size() < 3 || firstNames.find(L" " + w + L" ") == std::wstring::npos) continue;
            if (size_t e = nameAt(i, true)) {
                // the surname must not be a street or place word ("Indira Nagar" is a place)
                const std::wstring rest = lower(t.substr(i, e - i));
                bool place = false;
                for (const wchar_t* sw : streetWords()) place = place || hasWord(rest, sw);
                if (!place) add(Name, i, e);
                i = e;
            }
        }
    }
};

} // namespace

const wchar_t* name(Kind k) {
    switch (k) {
        case Email: return L"E-mail address";
        case Phone: return L"Phone number";
        case Aadhaar: return L"Aadhaar number";
        case Pan: return L"PAN";
        case Bank: return L"Bank account or IFSC";
        case Card: return L"Card number (credit or debit)";
        case IdNumber: return L"ID number (passport, voter ID, driving licence, GSTIN, vehicle, IBAN, SSN)";
        case Name: return L"Person's name";
        case Address: return L"Postal address";
        case BirthDate: return L"Date of birth";
        case IpAddress: return L"IP address";
        default: return L"Sensitive information";
    }
}

const std::vector<Kind>& kinds() {
    static const std::vector<Kind> k{Email, Phone, Aadhaar, Pan, Bank, Card, IdNumber, Name, Address, BirthDate, IpAddress};
    return k;
}

bool verhoeffValid(const std::wstring& digits) {
    static const int dTab[10][10] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, {1, 2, 3, 4, 0, 6, 7, 8, 9, 5}, {2, 3, 4, 0, 1, 7, 8, 9, 5, 6},
                                     {3, 4, 0, 1, 2, 8, 9, 5, 6, 7}, {4, 0, 1, 2, 3, 9, 5, 6, 7, 8}, {5, 9, 8, 7, 6, 0, 4, 3, 2, 1},
                                     {6, 5, 9, 8, 7, 1, 0, 4, 3, 2}, {7, 6, 5, 9, 8, 2, 1, 0, 4, 3}, {8, 7, 6, 5, 9, 3, 2, 1, 0, 4},
                                     {9, 8, 7, 6, 5, 4, 3, 2, 1, 0}};
    static const int pTab[8][10] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, {1, 5, 7, 6, 2, 8, 3, 0, 9, 4}, {5, 8, 0, 3, 7, 9, 6, 1, 4, 2},
                                    {8, 9, 1, 6, 0, 4, 3, 5, 2, 7}, {9, 4, 5, 3, 1, 2, 6, 8, 7, 0}, {4, 2, 8, 6, 5, 7, 3, 9, 0, 1},
                                    {2, 7, 9, 3, 8, 0, 6, 4, 1, 5}, {7, 0, 4, 6, 9, 1, 3, 2, 5, 8}};
    if (digits.empty()) return false;
    int c = 0;
    const size_t n = digits.size();
    for (size_t i = 0; i < n; ++i) {
        const wchar_t ch = digits[n - 1 - i];
        if (!digit(ch)) return false;
        c = dTab[c][pTab[i % 8][ch - L'0']];
    }
    return c == 0;
}

bool panValid(const std::wstring& s) {
    if (s.size() != 10) return false;
    for (int i = 0; i < 5; ++i) if (!upper(s[static_cast<size_t>(i)])) return false;
    for (int i = 5; i < 9; ++i) if (!digit(s[static_cast<size_t>(i)])) return false;
    if (!upper(s[9])) return false;
    // the fourth letter is the holder's type: Person, Company, HUF, Firm, AOP, Trust, BOI, Local authority, Juridical, Government
    return std::wstring(L"PCHFATBLJG").find(s[3]) != std::wstring::npos;
}

bool luhnValid(const std::wstring& digits) {
    if (digits.size() < 12) return false;
    int sum = 0;
    bool twice = false;
    for (size_t i = digits.size(); i-- > 0;) {
        if (!digit(digits[i])) return false;
        int v = digits[i] - L'0';
        if (twice) { v *= 2; if (v > 9) v -= 9; }
        sum += v;
        twice = !twice;
    }
    return sum % 10 == 0;
}

bool ibanValid(const std::wstring& s) {
    if (s.size() < 15 || s.size() > 34 || !upper(s[0]) || !upper(s[1]) || !digit(s[2]) || !digit(s[3])) return false;
    const std::wstring r = s.substr(4) + s.substr(0, 4);
    int mod = 0;
    for (wchar_t c : r) {
        if (digit(c)) mod = (mod * 10 + (c - L'0')) % 97;
        else if (upper(c)) mod = (mod * 100 + (c - L'A' + 10)) % 97;
        else return false;
    }
    return mod == 1;
}

bool gstinValid(const std::wstring& s) {
    if (s.size() != 15 || !digit(s[0]) || !digit(s[1])) return false;
    const int st = (s[0] - L'0') * 10 + (s[1] - L'0');
    if (st < 1 || st > 38 || !panValid(s.substr(2, 10)) || !(digit(s[12]) || upper(s[12])) || s[13] != L'Z') return false;
    // the check character (base 36, weights 1 and 2 by turns)
    static const std::wstring cs = L"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    int sum = 0;
    for (int i = 0; i < 14; ++i) {
        const size_t v = cs.find(s[static_cast<size_t>(i)]);
        if (v == std::wstring::npos) return false;
        const int p = static_cast<int>(v) * (i % 2 ? 2 : 1);
        sum += p / 36 + p % 36;
    }
    return s[14] == cs[static_cast<size_t>((36 - sum % 36) % 36)];
}

std::vector<Hit> scanText(const std::wstring& text, unsigned kinds) {
    Finder f(text, kinds);
    f.emails();      // first: an address can hold digits
    f.idCodes();     // before PAN: a GSTIN holds one
    f.codes();
    f.ipAddresses(); // before numbers: its dots would join its parts into one number
    f.birthDates();  // before numbers and names
    f.numbers();
    f.addresses();   // after numbers: a phone number on an address line stays a phone number
    f.names();
    std::sort(f.hits.begin(), f.hits.end(), [](const Hit& a, const Hit& b) { return a.start < b.start; });
    return f.hits;
}

std::vector<Hit> scan(Document& d, unsigned kinds) {
    std::vector<Hit> out;
    for (int p = 0; p < d.pageCount(); ++p) {
        const int n = d.charCount(p);
        if (n <= 0) continue;
        for (Hit h : scanText(d.textRange(p, 0, n), kinds)) {
            h.page = p;
            out.push_back(h);
        }
    }
    return out;
}

int mark(Document& d, const std::vector<Hit>& hits) {
    int added = 0;
    const auto& api = pdfium::api();
    for (const Hit& h : hits) {
        FPDF_TEXTPAGE tp = d.text(h.page);
        if (!tp) continue;
        const int n = api.FPDFText_CountRects(tp, h.start, h.count);
        for (int i = 0; i < n; ++i) {
            double l, t, r, b;
            if (api.FPDFText_GetRect(tp, i, &l, &t, &r, &b)) { d.redactions.push_back({h.page, l, b, r, t}); ++added; }
        }
    }
    return added;
}

std::wstring masked(const std::wstring& s) {
    std::wstring out = s;
    std::vector<size_t> idx;
    for (size_t i = 0; i < s.size(); ++i) if (asciiAlnum(s[i])) idx.push_back(i);
    if (idx.size() <= 4) return out;
    for (size_t k = 2; k + 2 < idx.size(); ++k) out[idx[k]] = L'•';
    return out;
}

} // namespace sensitive
