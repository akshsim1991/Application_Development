#include "filename.hpp"
#include "document.hpp"
#include "platform.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#ifndef _WIN32
#include <cerrno>
#include <sys/stat.h>
#endif

namespace filename {
namespace {

std::wstring lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

bool endsWith(const std::wstring& s, const std::wstring& tail) {
    return s.size() >= tail.size() && lower(s.substr(s.size() - tail.size())) == tail;
}

std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a])) ++a;
    while (b > a && std::iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

int letters(const std::wstring& s) {
    int n = 0;
    for (wchar_t c : s) n += std::iswalpha(c) ? 1 : 0;
    return n;
}

std::wstring metaText(Document& d, const char* key) {
    const auto& api = pdfium::api();
    if (!d.handle()) return {};
    const unsigned long n = api.FPDF_GetMetaText(d.handle(), key, nullptr, 0);
    if (n <= 2) return {};
    std::vector<unsigned short> buf(n / 2 + 1, 0);
    api.FPDF_GetMetaText(d.handle(), key, buf.data(), n);
    std::wstring s;
    for (size_t i = 0; i + 1 < n / 2 + 1 && buf[i]; ++i) s += static_cast<wchar_t>(buf[i]);
    return trim(s);
}

// The title as the file gives it, unless it is only a program's or a file's name for it ("Microsoft Word - Report.docx"
// is "Report"; "Untitled", "Document1" are none).
std::wstring usableTitle(std::wstring t) {
    for (const wchar_t* p : {L"Microsoft Word - ", L"Microsoft PowerPoint - ", L"Microsoft Excel - ", L"Microsoft Visio - "})
        if (t.rfind(p, 0) == 0) t = t.substr(std::wcslen(p));
    if (const size_t s = t.find_last_of(L"\\/"); s != std::wstring::npos && s + 1 < t.size() && t.find(L'.', s) != std::wstring::npos)
        t = t.substr(s + 1);   // a path: its last part
    for (const wchar_t* e : {L".docx", L".doc", L".pptx", L".ppt", L".xlsx", L".xls", L".odt", L".odp", L".ods", L".rtf", L".txt",
                             L".md", L".tex", L".dvi", L".ps", L".indd", L".html", L".htm", L".pages", L".key", L".pdf"})
        if (endsWith(t, e)) { t = t.substr(0, t.size() - std::wcslen(e)); break; }
    t = trim(t);
    const std::wstring l = lower(t);
    for (const wchar_t* junk : {L"untitled", L"untitled document", L"document", L"title", L"slide 1", L"no title", L"(anonymous)"})
        if (l == junk) return {};
    for (const wchar_t* junk : {L"document", L"presentation", L"book", L"untitled"})   // Document1, Presentation2, Book1
        if (l.rfind(junk, 0) == 0 && l.size() > std::wcslen(junk) &&
            std::all_of(l.begin() + static_cast<std::ptrdiff_t>(std::wcslen(junk)), l.end(), [](wchar_t c) { return std::iswdigit(c) || c == L' '; }))
            return {};
    return letters(t) >= 2 ? t : std::wstring();
}

struct Line { std::wstring text; double size = 0, top = 0, bottom = 0; };

// Page 1's lines of text, in reading order, each with the size of its letters (their height) and where it is.
std::vector<Line> firstPageLines(Document& d, double& bodySize) {
    const auto& api = pdfium::api();
    std::vector<Line> lines;
    bodySize = 0;
    if (d.pageCount() < 1) return lines;
    FPDF_TEXTPAGE tp = d.text(0);
    if (!tp) return lines;
    const int n = std::min(api.FPDFText_CountChars(tp), 20000);
    Line cur;
    std::vector<double> sizes, all;
    double lastRight = 0;
    const double farApart = d.pageSize(0).w * 0.15;   // a gap this wide on a line parts two pieces of text
    auto finish = [&] {
        cur.text = trim(cur.text);
        if (!sizes.empty() && !cur.text.empty()) {
            std::nth_element(sizes.begin(), sizes.begin() + static_cast<std::ptrdiff_t>(sizes.size() / 2), sizes.end());
            cur.size = sizes[sizes.size() / 2];
            lines.push_back(cur);
        }
        cur = Line{};
        sizes.clear();
    };
    for (int i = 0; i < n; ++i) {
        const unsigned u = api.FPDFText_GetUnicode(tp, i);
        if (u == L'\r' || u == L'\n') { finish(); continue; }
        if (u == 0 || u == 2 || u > 0x10FFFF) continue;   // (2: PDFium's mark for a hyphen that breaks a word at a line end)
        const wchar_t c = u <= 0xFFFF ? static_cast<wchar_t>(u) : L' ';
        cur.text += std::iswspace(c) ? L' ' : c;
        if (std::iswspace(c) || !std::iswalnum(c)) continue;
        FS_RECTF r;
        if (!api.FPDFText_GetLooseCharBox(tp, i, &r)) continue;
        const double h = std::fabs(r.top - r.bottom);
        if (h <= 0 || h > 2000) continue;
        // text of another size on the line, or text far along it (a header's left and right parts: "Annual Report"
        // ... "30 October 2026"): each a line of its own
        const double left = std::min(r.left, r.right);
        if (!sizes.empty() && (h > sizes.back() * 1.3 || h * 1.3 < sizes.back() || left - lastRight > std::max(6 * std::max(h, sizes.back()), farApart))) {
            cur.text.pop_back();
            finish();
            cur.text += c;
        }
        lastRight = std::max(r.left, r.right);
        sizes.push_back(h);
        all.push_back(h);
        cur.top = sizes.size() == 1 ? std::max(r.top, r.bottom) : std::max<double>(cur.top, std::max(r.top, r.bottom));
        cur.bottom = sizes.size() == 1 ? std::min(r.top, r.bottom) : std::min<double>(cur.bottom, std::min(r.top, r.bottom));
    }
    finish();
    if (!all.empty()) {
        std::nth_element(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(all.size() / 2), all.end());
        bodySize = all[all.size() / 2];
    }
    return lines;
}

// The document's heading: the largest text in the top part of page 1 (two lines when it goes on), else its first line of
// words when nothing stands out.
std::wstring heading(Document& d) {
    double body = 0;
    const std::vector<Line> lines = firstPageLines(d, body);
    if (lines.empty()) return {};
    const double pageTop = d.pageSize(0).h;
    if (std::getenv("FEATHER_TRACE_NAMES")) {
        std::fprintf(stderr, "names: body %.2f, page %.1f\n", body, pageTop);
        for (const Line& l : lines) std::fprintf(stderr, "names:   %.2f %.1f-%.1f \"%s\"\n", l.size, l.bottom, l.top, platform::utf8(l.text.substr(0, 60)).c_str());
    }
    int best = -1;
    for (size_t i = 0; i < lines.size(); ++i) {
        const Line& l = lines[i];
        if (letters(l.text) < 2 || l.text.size() > 200 || l.top < pageTop * 0.35) continue;
        if (best < 0 || l.size > lines[best].size * 1.02 ||
            (l.size > lines[best].size * 0.98 && l.top > lines[best].top))   // as large: the higher one
            best = static_cast<int>(i);
    }
    std::wstring h;
    if (best >= 0 && lines[best].size >= body * 1.15) {
        h = lines[best].text;
        const size_t next = static_cast<size_t>(best) + 1;   // a heading on two lines (not one numbered after it: "1. Summary")
        auto numbered = [](const std::wstring& x) {
            size_t k = 0;
            while (k < x.size() && (std::iswdigit(x[k]) || (k < 4 && std::iswupper(x[k]) && k + 1 < x.size() && x[k + 1] == L'.'))) ++k;
            return (k > 0 && k < x.size() && (x[k] == L'.' || x[k] == L')')) || (!x.empty() && std::wcschr(L"\u2022\u25AA\u25CF-", x[0]));
        };
        if (next < lines.size() && !numbered(lines[next].text) && std::fabs(lines[next].size - lines[best].size) <= lines[best].size * 0.03 &&
            lines[best].bottom - lines[next].top < lines[best].size * 1.2 && h.size() + lines[next].text.size() < 100)
            h += L" " + lines[next].text;
    } else {
        for (const Line& l : lines)
            if (letters(l.text) >= 4 && l.text.find(L' ') != std::wstring::npos && l.text.size() <= 100) { h = l.text; break; }
    }
    return h;
}

int monthNumber(const std::wstring& word) {
    static const wchar_t* names[] = {L"january", L"february", L"march", L"april", L"may", L"june", L"july", L"august",
                                     L"september", L"october", L"november", L"december"};
    const std::wstring w = lower(word);
    if (w.size() < 3) return 0;
    for (int m = 0; m < 12; ++m) {
        const std::wstring full = names[m];
        if (w == full || w == full.substr(0, 3) || (m == 8 && w == L"sept")) return m + 1;
    }
    return 0;
}

bool validDate(int y, int m, int d) {
    static const int days[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (y < 1900 || y > 2200 || m < 1 || m > 12 || d < 1 || d > days[m - 1]) return false;
    return !(m == 2 && d == 29 && !((y % 4 == 0 && y % 100 != 0) || y % 400 == 0));
}

std::wstring isoDate(int y, int m, int d) {
    wchar_t buf[16];
    std::swprintf(buf, 16, L"%04d-%02d-%02d", y, m, d);
    return buf;
}

// The first date written on page 1 that can be read for certain: 2026-12-15, 15 December 2026, December 15, 2026,
// 15/12/2026 (or 12/15/2026: only when the day is past 12, so that day and month cannot be taken for each other).
std::wstring dateOnPage(Document& d) {
    const auto& api = pdfium::api();
    if (d.pageCount() < 1) return {};
    FPDF_TEXTPAGE tp = d.text(0);
    if (!tp) return {};
    const int n = std::min(api.FPDFText_CountChars(tp), 20000);
    if (n <= 0) return {};
    std::vector<unsigned short> buf(static_cast<size_t>(n) + 1, 0);
    api.FPDFText_GetText(tp, 0, n, buf.data());
    struct Tok { std::wstring s; bool num, word; };
    std::vector<Tok> t;
    for (size_t i = 0; i < static_cast<size_t>(n) && buf[i];) {
        const wchar_t c = static_cast<wchar_t>(buf[i]);
        if (std::iswdigit(c) || std::iswalpha(c)) {
            const bool num = std::iswdigit(c) != 0;
            std::wstring s;
            while (i < static_cast<size_t>(n) && buf[i] && (num ? std::iswdigit(buf[i]) : std::iswalpha(buf[i]))) s += static_cast<wchar_t>(buf[i++]);
            t.push_back({s, num, !num});
        } else {
            if (!std::iswspace(c)) t.push_back({std::wstring(1, c), false, false});
            ++i;
        }
    }
    auto num = [&](size_t k, int& v, size_t maxLen) {
        if (k >= t.size() || !t[k].num || t[k].s.size() > maxLen) return false;
        v = std::stoi(t[k].s);
        return true;
    };
    auto sym = [&](size_t k, const wchar_t* any) { return k < t.size() && t[k].s.size() == 1 && std::wcschr(any, t[k].s[0]); };
    auto ordinal = [&](size_t k) { return k < t.size() && t[k].word && (t[k].s == L"st" || t[k].s == L"nd" || t[k].s == L"rd" || t[k].s == L"th"); };
    for (size_t k = 0; k < t.size(); ++k) {
        int a = 0, b = 0, c = 0;
        // 2026-12-15, 2026/12/15
        if (num(k, a, 4) && t[k].s.size() == 4 && sym(k + 1, L"-/.") && num(k + 2, b, 2) && sym(k + 3, L"-/.") &&
            t[k + 3].s == t[k + 1].s && num(k + 4, c, 2) && validDate(a, b, c))
            return isoDate(a, b, c);
        // 15/12/2026, 12/15/2026, 15.12.2026
        if (num(k, a, 2) && sym(k + 1, L"-/.") && num(k + 2, b, 2) && sym(k + 3, L"-/.") && t[k + 3].s == t[k + 1].s &&
            num(k + 4, c, 4) && t[k + 4].s.size() == 4) {
            if (a > 12 && validDate(c, b, a)) return isoDate(c, b, a);
            if (b > 12 && validDate(c, a, b)) return isoDate(c, a, b);
            if (a == b && validDate(c, a, b)) return isoDate(c, a, b);
            continue;   // could be either
        }
        // 15 December 2026, 15th Dec. 2026
        if (num(k, a, 2)) {
            size_t j = k + 1;
            if (ordinal(j)) ++j;
            if (j < t.size() && t[j].word && (b = monthNumber(t[j].s)) != 0) {
                ++j;
                if (sym(j, L".")) ++j;
                if (sym(j, L",")) ++j;
                if (num(j, c, 4) && t[j].s.size() == 4 && validDate(c, b, a)) return isoDate(c, b, a);
            }
        }
        // December 15, 2026; Dec 15th 2026
        if (t[k].word && (b = monthNumber(t[k].s)) != 0) {
            size_t j = k + 1;
            if (sym(j, L".")) ++j;
            if (num(j, a, 2)) {
                ++j;
                if (ordinal(j)) ++j;
                if (sym(j, L",")) ++j;
                if (num(j, c, 4) && t[j].s.size() == 4 && validDate(c, b, a)) return isoDate(c, b, a);
            }
        }
    }
    return {};
}

// The day the document was made, as the file says (D:20261215...).
std::wstring creationDate(Document& d) {
    std::wstring s = metaText(d, "CreationDate");
    if (s.rfind(L"D:", 0) == 0) s = s.substr(2);
    if (s.size() < 8 || !std::all_of(s.begin(), s.begin() + 8, [](wchar_t c) { return std::iswdigit(c) != 0; })) return {};
    const int y = std::stoi(s.substr(0, 4)), m = std::stoi(s.substr(4, 2)), dd = std::stoi(s.substr(6, 2));
    return validDate(y, m, dd) ? isoDate(y, m, dd) : std::wstring();
}

bool reserved(const std::wstring& name) {
    std::wstring base = lower(name.substr(0, name.find(L'.')));
    while (!base.empty() && base.back() == L' ') base.pop_back();
    for (const wchar_t* r : {L"con", L"prn", L"aux", L"nul"}) if (base == r) return true;
    return base.size() == 4 && (base.rfind(L"com", 0) == 0 || base.rfind(L"lpt", 0) == 0) && base[3] >= L'1' && base[3] <= L'9';
}

} // namespace

std::wstring clean(const std::wstring& name) {
    std::wstring s = trim(name);
    if (endsWith(s, L".pdf")) s = s.substr(0, s.size() - 4);
    std::wstring out;
    for (size_t i = 0; i < s.size(); ++i) {
        const wchar_t c = s[i];
        const bool bad = c < 0x20 || c == 0x7F || std::wcschr(L"\\/:*?\"<>|", c) != nullptr;
        if (!bad) { out += (c == L'\t' ? L' ' : c); continue; }
        // between two words or numbers (12/15/2026, 10:30, AC/DC) a dash keeps them apart
        const bool joins = (c == L'/' || c == L'\\' || c == L':') && i > 0 && i + 1 < s.size() && std::iswalnum(s[i - 1]) && std::iswalnum(s[i + 1]);
        out += joins ? L'-' : L' ';
    }
    std::wstring t;
    for (wchar_t c : out) if (!(c == L' ' && (t.empty() || t.back() == L' '))) t += c;
    auto strip = [](std::wstring& x) {
        while (!x.empty() && (x.back() == L' ' || x.back() == L'.')) x.pop_back();
        size_t a = 0;
        while (a < x.size() && (x[a] == L' ' || x[a] == L'.')) ++a;
        x.erase(0, a);
    };
    strip(t);
    const size_t maxLen = 120;
    if (t.size() > maxLen) {
        size_t cut = t.rfind(L' ', maxLen);
        if (cut == std::wstring::npos || cut < 60) cut = maxLen;
        if (cut > 0 && t[cut - 1] >= 0xD800 && t[cut - 1] <= 0xDBFF) --cut;   // not half of a letter (UTF-16)
        t = t.substr(0, cut);
        strip(t);
    }
    if (!t.empty() && reserved(t)) t += L"_";
    return t;
}

std::vector<std::wstring> suggestions(Document& d) {
    std::wstring now = d.title();
    if (endsWith(now, L".pdf")) now = now.substr(0, now.size() - 4);
    const std::wstring h = clean(heading(d)), title = clean(usableTitle(metaText(d, "Title")));
    std::wstring date = dateOnPage(d);
    if (date.empty()) date = creationDate(d);
    std::vector<std::wstring> out;
    auto add = [&](const std::wstring& s) {
        const std::wstring c = clean(s);
        if (c.empty() || lower(c) == lower(now)) return;
        for (const auto& o : out) if (lower(o) == lower(c)) return;
        out.push_back(c);
    };
    add(h);
    add(title);
    if (!date.empty()) {
        const std::wstring base = !h.empty() ? h : !title.empty() ? title : clean(now);
        if (!base.empty() && base.find(date) == std::wstring::npos) add(base + L" " + date);
    }
    return out;
}

Result renameFile(const std::wstring& path, const std::wstring& name, std::wstring& newPath) {
    newPath.clear();
    if (path.empty()) return Result::NoFile;
    const std::wstring c = clean(name);
    if (c.empty()) return Result::Invalid;
#ifdef _WIN32
    const size_t sep = path.find_last_of(L"\\/");
#else
    const size_t sep = path.find_last_of(L'/');
#endif
    const std::wstring folder = sep == std::wstring::npos ? std::wstring() : path.substr(0, sep + 1);
    const std::wstring file = sep == std::wstring::npos ? path : path.substr(sep + 1);
    // the file's own ending kept (".PDF", or another a PDF was saved with); ".pdf" when it has none
    const size_t dot = file.find_last_of(L'.');
    const std::wstring ext = dot != std::wstring::npos && dot > 0 && file.size() - dot <= 6 ? file.substr(dot) : L".pdf";
    newPath = folder + c + ext;
    if (newPath == path) return Result::Same;
#ifdef _WIN32
    // (MoveFileEx without REPLACE_EXISTING never replaces another file; a change of case alone is the same file)
    if (MoveFileExW(path.c_str(), newPath.c_str(), 0)) return Result::Ok;
    const DWORD e = GetLastError();
    if (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS) return Result::Exists;
    if (e == ERROR_INVALID_NAME || e == ERROR_FILENAME_EXCED_RANGE || e == ERROR_BAD_PATHNAME) return Result::Invalid;
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return Result::NoFile;
    return Result::Failed;
#else
    const std::string from = platform::utf8(path), to = platform::utf8(newPath);
    struct stat a {}, b {};
    if (::stat(from.c_str(), &a) != 0) return Result::NoFile;
    const bool sameFile = ::lstat(to.c_str(), &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;   // a change of case
    if (!sameFile && ::lstat(to.c_str(), &b) == 0) return Result::Exists;
#ifdef __APPLE__
    if (!sameFile) {   // (never over a file made there meanwhile)
        if (::renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) == 0) return Result::Ok;
        if (errno == EEXIST) return Result::Exists;
        if (errno != ENOTSUP && errno != EINVAL) return errno == ENAMETOOLONG || errno == EILSEQ ? Result::Invalid : Result::Failed;
    }
#endif
    if (::rename(from.c_str(), to.c_str()) == 0) return Result::Ok;
    if (errno == EEXIST || errno == ENOTEMPTY) return Result::Exists;
    if (errno == ENAMETOOLONG || errno == EINVAL || errno == EILSEQ) return Result::Invalid;
    return Result::Failed;
#endif
}

} // namespace filename
