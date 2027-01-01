// PDF/UA (ISO 14289-1): tags made from the pages (exporter::readingPage's reading order), written into the file, and
// the PDF/UA check. See access.hpp.
#include "access.hpp"
#include "attach.hpp"   // layers::decodeString
#include "contentgen.hpp"
#include "exporter.hpp"
#include "flate.hpp"
#include "pdfedit.hpp"
#include "pdfium_api.hpp"
#include "platform.hpp"
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <functional>
#include <map>
#include <set>

namespace a11y {
using namespace pdfedit;

namespace {

// ---------- small helpers ----------

std::wstring squeeze(const std::wstring& t) {
    std::wstring s;
    for (wchar_t c : t) {
        if (c == L'\n' || c == L'\r' || c == L'\t' || c == 0xA0) c = L' ';
        if (c < 32) continue;
        if (!(c == L' ' && (s.empty() || s.back() == L' '))) s += c;
    }
    while (!s.empty() && s.back() == L' ') s.pop_back();
    return s;
}

std::wstring preview(const std::wstring& t, size_t n = 90) {
    std::wstring s = squeeze(t);
    if (s.size() > n) {
        s.resize(n);
        for (size_t k = 0; k < 20 && !s.empty() && s.back() != L' '; ++k) s.pop_back();
        while (!s.empty() && s.back() == L' ') s.pop_back();
        s += L"\u2026";
    }
    return s;
}

std::wstring lower(std::wstring s) { for (auto& c : s) c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c))); return s; }

std::wstring trimW(std::wstring s) {
    while (!s.empty() && std::iswspace(static_cast<wint_t>(s.front()))) s.erase(0, 1);
    while (!s.empty() && std::iswspace(static_cast<wint_t>(s.back()))) s.pop_back();
    return s;
}

std::string trimS(std::string t) {
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.erase(0, 1);
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    return t;
}

// UTF-16 from PDFium (the byte count includes the ending zero).
std::wstring fromUtf16(const std::vector<unsigned short>& b, unsigned long bytes) {
    std::wstring s;
    const size_t n = bytes / 2;
    for (size_t i = 0; i < n && i < b.size() && b[i]; ++i) {
        unsigned c = b[i];
        if (sizeof(wchar_t) == 4 && c >= 0xD800 && c < 0xDC00 && i + 1 < n && b[i + 1] >= 0xDC00 && b[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (b[i + 1] - 0xDC00u);
            ++i;
        }
        s += static_cast<wchar_t>(c);
    }
    return s;
}

std::wstring markName(FPDF_PAGEOBJECTMARK m) {
    const auto& api = pdfium::api();
    unsigned long n = 0;
    if (!m || !api.FPDFPageObjMark_GetName(m, nullptr, 0, &n) || n < 2) return {};
    std::vector<unsigned short> b(n / 2 + 1, 0);
    api.FPDFPageObjMark_GetName(m, b.data(), n, &n);
    return fromUtf16(b, n);
}

bool artifactMarked(FPDF_PAGEOBJECT o) {
    const auto& api = pdfium::api();
    for (int i = 0; i < api.FPDFPageObj_CountMarks(o); ++i)
        if (markName(api.FPDFPageObj_GetMark(o, static_cast<unsigned long>(i))) == L"Artifact") return true;
    return false;
}

// Takes away the marks that belong to the old tags (kept: layers, and the app's mark on pictures of drawings).
void clearStructureMarks(FPDF_PAGEOBJECT o) {
    const auto& api = pdfium::api();
    for (int i = api.FPDFPageObj_CountMarks(o) - 1; i >= 0; --i) {
        FPDF_PAGEOBJECTMARK m = api.FPDFPageObj_GetMark(o, static_cast<unsigned long>(i));
        const std::wstring n = markName(m);
        if (n == L"OC" || n == L"FeatherDrawing") continue;
        api.FPDFPageObj_RemoveMark(o, m);
    }
}

bool holdsPicture(FPDF_PAGEOBJECT o, int depth = 0) {
    const auto& api = pdfium::api();
    const int type = api.FPDFPageObj_GetType(o);
    if (type == FPDF_PAGEOBJ_IMAGE) return true;
    if (type != FPDF_PAGEOBJ_FORM || depth > 6) return false;
    for (int i = 0; i < api.FPDFFormObj_CountObjects(o); ++i)
        if (FPDF_PAGEOBJECT k = api.FPDFFormObj_GetObject(o, static_cast<unsigned long>(i)); k && holdsPicture(k, depth + 1)) return true;
    return false;
}

void innerObjects(FPDF_PAGEOBJECT o, int top, std::map<FPDF_PAGEOBJECT, int>& out, int depth = 0) {
    const auto& api = pdfium::api();
    out[o] = top;
    if (api.FPDFPageObj_GetType(o) != FPDF_PAGEOBJ_FORM || depth > 8) return;
    for (int i = 0; i < api.FPDFFormObj_CountObjects(o); ++i)
        if (FPDF_PAGEOBJECT k = api.FPDFFormObj_GetObject(o, static_cast<unsigned long>(i))) innerObjects(k, top, out, depth + 1);
}

bool placeholderTitle(const std::wstring& t) {
    const std::wstring l = lower(trimW(t));
    if (l.empty() || l == L"untitled" || l == L"untitled document" || l == L"document" || l == L"no title" || l == L"(anonymous)" || l == L"anonymous" ||
        l == L"(untitled)" || l.rfind(L"microsoft word - ", 0) == 0) return true;
    for (const wchar_t* ext : {L".doc", L".docx", L".pdf", L".rtf", L".odt", L".xls", L".xlsx", L".ppt", L".pptx"}) {
        const std::wstring e = ext;
        if (l.size() > e.size() && l.compare(l.size() - e.size(), e.size(), e) == 0) return true;
    }
    return false;
}

std::string xmlEscape(const std::wstring& t) {
    std::string s;
    for (char c : platform::utf8(t)) {
        switch (c) {
            case '&': s += "&amp;"; break;
            case '<': s += "&lt;"; break;
            case '>': s += "&gt;"; break;
            case '"': s += "&quot;"; break;
            default: s += c;
        }
    }
    return s;
}

std::string removeKey(std::string d, const char* key) {
    size_t b, e;
    if (!valueSpan(d, key, b, e)) return d;
    const size_t k = d.rfind(key, b);
    if (k == std::string::npos) return d;
    return d.erase(k, e - k);
}

// Whether a dictionary's text has `key` at its own level (not in a dictionary or array inside it).
bool hasOwnKey(const std::string& d, const char* key) {
    const std::string k = key;
    int depth = 0, arrays = 0;
    for (size_t i = 0; i < d.size(); ++i) {
        const char c = d[i];
        if (c == '(') { int p = 1; for (++i; i < d.size() && p; ++i) { if (d[i] == '\\') ++i; else if (d[i] == '(') ++p; else if (d[i] == ')') --p; } --i; continue; }
        if (d.compare(i, 2, "<<") == 0) { ++depth; ++i; continue; }
        if (d.compare(i, 2, ">>") == 0) { --depth; ++i; continue; }
        if (c == '[') { ++arrays; continue; }
        if (c == ']') { --arrays; continue; }
        if (depth == 1 && arrays == 0 && d.compare(i, k.size(), k) == 0 && (i + k.size() >= d.size() || !std::isalnum(static_cast<unsigned char>(d[i + k.size()])))) return true;
    }
    return false;
}

// The references in an array's text ("[3 0 R 7 0 R]"), or the one reference.
std::vector<int> refsIn(const std::string& v) {
    std::vector<int> out;
    const char* p = v.c_str();
    const char* end = p + v.size();
    while (p < end) {
        if (!File::isDigit(*p)) { ++p; continue; }
        char* e = nullptr;
        const long n = strtol(p, &e, 10);
        const char* q = e;
        while (q < end && *q == ' ') ++q;
        if (q < end && File::isDigit(*q)) {
            char* e2 = nullptr;
            strtol(q, &e2, 10);
            const char* r = e2;
            while (r < end && *r == ' ') ++r;
            if (r < end && *r == 'R') { out.push_back(static_cast<int>(n)); p = r + 1; continue; }
        }
        p = e;
    }
    return out;
}

// What a structure element's /K holds, in order: marked content (numbers), elements (references), and the dictionaries
// of marked-content and object references (MCR, OBJR).
struct KidItem { int kind = 0; int value = 0; std::string dict; };   // kind 0 MCID, 1 element, 2 dictionary
std::vector<KidItem> kidItems(const std::string& v) {
    std::vector<KidItem> out;
    const size_t n = v.size();
    size_t p = 0;
    while (p < n) {
        if (v.compare(p, 2, "<<") == 0) {
            int depth = 0;
            size_t q = p;
            for (; q + 1 < n; ++q) {
                if (v.compare(q, 2, "<<") == 0) { ++depth; ++q; }
                else if (v.compare(q, 2, ">>") == 0) { if (--depth == 0) { q += 2; break; } ++q; }
            }
            out.push_back({2, 0, v.substr(p, q - p)});
            p = q;
            continue;
        }
        if (!File::isDigit(v[p])) { ++p; continue; }
        char* e = nullptr;
        const long num = strtol(v.c_str() + p, &e, 10);
        size_t q = static_cast<size_t>(e - v.c_str());
        size_t r = q;
        while (r < n && v[r] == ' ') ++r;
        if (r < n && File::isDigit(v[r])) {
            char* e2 = nullptr;
            strtol(v.c_str() + r, &e2, 10);
            size_t t = static_cast<size_t>(e2 - v.c_str());
            while (t < n && v[t] == ' ') ++t;
            if (t < n && v[t] == 'R') { out.push_back({1, static_cast<int>(num), {}}); p = t + 1; continue; }
        }
        out.push_back({0, static_cast<int>(num), {}});
        p = q;
    }
    return out;
}

// The objects of a file (from a full save), the dictionaries only.
struct Parsed {
    std::string s;
    File f{s};
    std::map<int, std::string> dict;
    std::map<int, bool> stream;
    int root = -1;
    std::string cat;
    bool ok = false;
    explicit Parsed(Document& d) {
        std::vector<unsigned char> b;
        if (!d.serialize(b, FPDF_NO_INCREMENTAL)) return;
        s.assign(b.begin(), b.end());
        if (!f.parseXref()) return;
        for (const auto& kv : f.offsets) {
            std::string body;
            if (!f.object(kv.first, body)) continue;
            const size_t st = body.find("stream");
            const size_t gt = body.rfind(">>", st == std::string::npos ? std::string::npos : st);
            stream[kv.first] = st != std::string::npos && gt != std::string::npos && st > gt;
            dict[kv.first] = stream[kv.first] ? body.substr(0, gt + 2) : body;
        }
        root = refOf(f.trailer, "/Root");
        ok = root >= 0 && dict.count(root);
        if (ok) cat = dict[root];
    }
    // A key's value, with a reference followed to its object.
    std::string value(const std::string& d0, const char* key) const {
        size_t b, e;
        if (!valueSpan(d0, key, b, e)) return {};
        std::string v = trimS(d0.substr(b, e - b));
        if (!v.empty() && v.back() == 'R') {
            auto it = dict.find(atoi(v.c_str()));
            return it == dict.end() ? std::string() : it->second;
        }
        return v;
    }
    std::string name(const std::string& d0, const char* key) const {
        const std::string v = value(d0, key);
        return !v.empty() && v[0] == '/' ? v.substr(1) : std::string();
    }
    // A stream's data, decoded when it is deflated.
    bool streamData(int n, std::string& data) const {
        std::string body;
        if (!f.object(n, body)) return false;
        const size_t st = body.find("stream");
        if (st == std::string::npos) return false;
        size_t a = st + 6;
        if (a < body.size() && body[a] == '\r') ++a;
        if (a < body.size() && body[a] == '\n') ++a;
        const std::string dd = body.substr(0, st);
        size_t len = 0;
        const std::string lv = value(dd, "/Length");
        if (!lv.empty() && File::isDigit(lv[0])) len = static_cast<size_t>(atol(lv.c_str()));
        size_t e = body.rfind("endstream");
        if (e == std::string::npos || e < a) return false;
        if (len == 0 || a + len > e) len = e - a;
        data = body.substr(a, len);
        if (dd.find("/FlateDecode") != std::string::npos) {
            std::vector<unsigned char> out;
            if (!flate::inflate(reinterpret_cast<const unsigned char*>(data.data()), data.size(), out) && out.empty()) return false;
            data.assign(out.begin(), out.end());
        }
        return true;
    }
    void pages(int node, std::vector<int>& out, std::set<int>& seen) const {
        if (!seen.insert(node).second) return;
        auto it = dict.find(node);
        if (it == dict.end()) return;
        if (it->second.find("/Kids") == std::string::npos) { out.push_back(node); return; }
        for (int k : kidsOf(it->second)) pages(k, out, seen);
    }
    std::vector<int> pageObjects() const {
        std::vector<int> out;
        std::set<int> seen;
        const int p = refOf(cat, "/Pages");
        if (p >= 0) pages(p, out, seen);
        return out;
    }
    // A number tree's keys and values (the values' text).
    void numbers(const std::string& node, std::map<int, std::string>& out, int depth = 0) const {
        if (depth > 16) return;
        size_t b, e;
        if (valueSpan(node, "/Nums", b, e)) {
            std::string arr = node.substr(b, e - b);
            if (!arr.empty() && arr.back() == 'R') { auto it = dict.find(atoi(arr.c_str())); arr = it == dict.end() ? "" : it->second; }
            // pairs: a number, then a value (a reference, an array or a dictionary)
            size_t p = arr.find('[');
            p = p == std::string::npos ? 0 : p + 1;
            while (p < arr.size()) {
                while (p < arr.size() && std::isspace(static_cast<unsigned char>(arr[p]))) ++p;
                if (p >= arr.size() || arr[p] == ']') break;
                char* x = nullptr;
                const long key = strtol(arr.c_str() + p, &x, 10);
                if (x == arr.c_str() + p) break;
                p = static_cast<size_t>(x - arr.c_str());
                while (p < arr.size() && std::isspace(static_cast<unsigned char>(arr[p]))) ++p;
                size_t q = p;
                if (arr[p] == '[') { int dep = 0; for (; q < arr.size(); ++q) { if (arr[q] == '[') ++dep; else if (arr[q] == ']' && --dep == 0) { ++q; break; } } }
                else if (arr.compare(p, 2, "<<") == 0) { int dep = 0; for (; q + 1 < arr.size(); ++q) { if (arr.compare(q, 2, "<<") == 0) { ++dep; ++q; } else if (arr.compare(q, 2, ">>") == 0) { ++q; if (--dep == 0) { ++q; break; } } } }
                else { std::vector<int> r = refsIn(arr.substr(p, 24)); size_t rr = arr.find('R', p); q = rr == std::string::npos ? arr.size() : rr + 1; (void)r; }
                out[static_cast<int>(key)] = arr.substr(p, q - p);
                p = q;
            }
        }
        if (valueSpan(node, "/Kids", b, e))
            for (int k : refsIn(node.substr(b, e - b)))
                if (auto it = dict.find(k); it != dict.end()) numbers(it->second, out, depth + 1);
    }
};

// ---------- the plan ----------

// What the document's tags say about a part of a page: the element that holds its content, in the tags' order.
struct Existing { int page; int order; std::wstring type; std::wstring alt; double l, b, r, t; bool inList = false; };

// The elements of the document's tags that hold content (in the order of the tags), where that content is on its page;
// `complete`: every piece of every page is tagged or decoration (what is in no element was made decoration on purpose).
std::vector<Existing> existingTags(Document& d, bool& tagged, bool& complete) {
    const auto& api = pdfium::api();
    std::vector<Existing> out;
    tagged = api.FPDFCatalog_IsTagged(d.handle()) != 0;
    complete = tagged;
    if (!tagged) return out;
    int order = 0;
    for (int p = 0; p < d.pageCount(); ++p) {
        FPDF_PAGE pg = d.page(p);
        if (!pg) continue;
        std::map<int, Existing> byMcid;
        for (int i = 0; i < api.FPDFPage_CountObjects(pg); ++i) {
            FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
            const int m = o ? api.FPDFPageObj_GetMarkedContentID(o) : -1;
            if (o && m < 0 && !artifactMarked(o)) complete = false;
            float l, b, r, t;
            if (m < 0 || !api.FPDFPageObj_GetBounds(o, &l, &b, &r, &t)) continue;
            auto it = byMcid.find(m);
            if (it == byMcid.end()) byMcid[m] = {p, 0, {}, {}, l, b, r, t};
            else { it->second.l = std::min<double>(it->second.l, l); it->second.b = std::min<double>(it->second.b, b);
                   it->second.r = std::max<double>(it->second.r, r); it->second.t = std::max<double>(it->second.t, t); }
        }
        FPDF_STRUCTTREE tree = api.FPDF_StructTree_GetForPage(pg);
        if (!tree) continue;
        auto text = [](auto get) {
            unsigned long n = get(nullptr, 0);
            if (n < 2) return std::wstring();
            std::vector<unsigned short> b(n / 2 + 1, 0);
            get(b.data(), n);
            return squeeze(fromUtf16(b, n));
        };
        std::function<void(FPDF_STRUCTELEMENT, int, bool)> walk = [&](FPDF_STRUCTELEMENT e, int depth, bool inList) {
            if (!e || depth > 64) return;
            Existing x{p, order++, text([&](void* b, unsigned long n) { return api.FPDF_StructElement_GetType(e, b, n); }), {}, 1e9, 1e9, -1e9, -1e9, inList};
            const bool listPart = inList || x.type == L"LI" || x.type == L"LBody";
            for (int i = 0; i < api.FPDF_StructElement_GetMarkedContentIdCount(e); ++i) {
                auto it = byMcid.find(api.FPDF_StructElement_GetMarkedContentIdAtIndex(e, i));
                if (it == byMcid.end()) continue;
                x.l = std::min(x.l, it->second.l); x.b = std::min(x.b, it->second.b);
                x.r = std::max(x.r, it->second.r); x.t = std::max(x.t, it->second.t);
            }
            if (x.r > x.l) {
                if (x.type == L"Figure") x.alt = text([&](void* b, unsigned long n) { return api.FPDF_StructElement_GetAltText(e, b, n); });
                out.push_back(x);
            }
            for (int i = 0; i < api.FPDF_StructElement_CountChildren(e); ++i) walk(api.FPDF_StructElement_GetChildAtIndex(e, i), depth + 1, listPart);
        };
        for (int i = 0; i < api.FPDF_StructTree_CountChildren(tree); ++i) walk(api.FPDF_StructTree_GetChildAtIndex(tree, i), 0, false);
        api.FPDF_StructTree_Close(tree);
    }
    return out;
}

double overlapShare(double l1, double b1, double r1, double t1, double l2, double b2, double r2, double t2) {
    const double w = std::min(r1, r2) - std::max(l1, l2), h = std::min(t1, t2) - std::max(b1, b2);
    if (w <= 0 || h <= 0) return 0;
    const double a1 = std::max(1.0, (r1 - l1) * (t1 - b1)), a2 = std::max(1.0, (r2 - l2) * (t2 - b2));
    return w * h / std::max(a1, a2);   // 1 when they cover the same place
}

std::wstring kindWord(const Tag& t) {
    switch (t.kind) {
        case Tag::Heading: return L"Heading " + std::to_wstring(std::clamp(t.level, 1, 6));
        case Tag::Paragraph: return L"Paragraph";
        case Tag::ListItem: return L"List item";
        case Tag::Table: return t.headerRow ? L"Table" : L"Table without headings";
        case Tag::Figure: return L"Figure";
        default: return L"Decoration";
    }
}

// ---------- tagging ----------

struct Key {
    int tag = -1, row = -1, col = -1;
    bool operator<(const Key& o) const { return tag != o.tag ? tag < o.tag : row != o.row ? row < o.row : col < o.col; }
    bool operator==(const Key& o) const { return tag == o.tag && row == o.row && col == o.col; }
};

bool within(double l, double b, double r, double t, double x, double y, double pad) { return x >= l - pad && x <= r + pad && y >= b - pad && y <= t + pad; }
double distance(double l, double b, double r, double t, double x, double y) {
    const double dx = std::max({0.0, l - x, x - r}), dy = std::max({0.0, b - y, y - t});
    return std::sqrt(dx * dx + dy * dy);
}

// The cell of a table under a point (the nearest when it is between cells).
Key cellAt(const Tag& t, int index, double x, double y) {
    Key k{index, -1, -1};
    double best = 1e18;
    for (size_t r = 0; r < t.cells.size(); ++r)
        for (size_t c = 0; c < t.cells[r].size(); ++c) {
            const Tag::Box& b = t.cells[r][c];
            const double dv = distance(-1e9, b.bottom, 1e9, b.top, x, y), dh = distance(b.left, -1e9, b.right, 1e9, x, y);
            const double score = dv * 1000 + dh;   // the row first, then the column in it
            if (score < best) { best = score; k.row = static_cast<int>(r); k.col = static_cast<int>(c); }
        }
    return k;
}

// The part a letter at (x, y) belongs to: a part whose place holds it, else a figure it is drawn over (its words are in
// the picture), else the nearest part close by; else decoration (page numbers and running heads the reading leaves out).
Key partForText(const TagPlan& plan, const std::vector<int>& mine, double x, double y) {
    for (int i : mine) {
        const Tag& t = plan.tags[static_cast<size_t>(i)];
        if (t.kind == Tag::Figure || !within(t.left, t.bottom, t.right, t.top, x, y, 1.5)) continue;
        if (t.kind == Tag::Table && !t.cells.empty()) return cellAt(t, i, x, y);
        return {i, -1, -1};
    }
    for (int i : mine) {
        const Tag& t = plan.tags[static_cast<size_t>(i)];
        if (t.kind == Tag::Figure && within(t.left, t.bottom, t.right, t.top, x, y, 1)) return {i, -1, -1};
    }
    int best = -1;
    double bestD = 12;
    for (int i : mine) {
        const Tag& t = plan.tags[static_cast<size_t>(i)];
        if (t.kind == Tag::Figure) continue;
        const double dd = distance(t.left, t.bottom, t.right, t.top, x, y);
        if (dd < bestD) { bestD = dd; best = i; }
    }
    if (best >= 0 && plan.tags[static_cast<size_t>(best)].kind == Tag::Table && !plan.tags[static_cast<size_t>(best)].cells.empty())
        return cellAt(plan.tags[static_cast<size_t>(best)], best, x, y);
    return {best, -1, -1};
}

// The part a picture or drawing belongs to: the figure it is in; else decoration.
Key partForShape(const TagPlan& plan, const std::vector<int>& mine, double x, double y) {
    for (int i : mine) {
        const Tag& t = plan.tags[static_cast<size_t>(i)];
        if (t.kind == Tag::Figure && within(t.left, t.bottom, t.right, t.top, x, y, 2)) return {i, -1, -1};
    }
    return {};
}

struct Element {
    std::string type;
    int parent = -1;              // an element's index; -1: the tree's root
    int page = -1;                // its /Pg
    struct Item { int kind; int value; int page; };   // 0 MCID, 1 element, 2 object (an annotation)
    std::vector<Item> items;
    std::wstring alt;
    std::string attrs;
    int obj = 0;
    int tagIndex = -1;            // the plan's part it stands for (the top element of it)
    double l = 0, b = 0, r = 0, t = 0;   // a leaf's place, for putting annotations into it
};

std::string pdfAlt(const std::wstring& t) { return pdfString(t); }

// The metadata with the PDF/UA identification and the title (and, in a PDF/A file, the schema PDF/A asks for).
std::string withUaMetadata(std::string x, const std::wstring& title) {
    const std::string t = xmlEscape(title);
    if (x.find("<rdf:RDF") == std::string::npos || x.find("</rdf:RDF>") == std::string::npos) x.clear();
    if (x.empty())
        x = "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
            "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n</rdf:RDF>\n</x:xmpmeta>\n<?xpacket end=\"w\"?>";
    auto insertBeforeEnd = [&](const std::string& what) {
        const size_t e = x.rfind("</rdf:RDF>");
        x.insert(e, what);
    };
    // the identification
    const size_t part = x.find("pdfuaid:part");
    if (part != std::string::npos) {
        // as an element (<pdfuaid:part>1</pdfuaid:part>) or an attribute (pdfuaid:part="1")
        size_t v = x.find_first_of(">=\"", part + 12);
        if (v != std::string::npos && x[v] == '>') { const size_t e = x.find('<', v); if (e != std::string::npos) x.replace(v + 1, e - v - 1, "1"); }
        else if (v != std::string::npos) { const size_t q1 = x.find('"', v), q2 = q1 == std::string::npos ? q1 : x.find('"', q1 + 1); if (q2 != std::string::npos) x.replace(q1 + 1, q2 - q1 - 1, "1"); }
    } else {
        insertBeforeEnd("<rdf:Description rdf:about=\"\" xmlns:pdfuaid=\"http://www.aiim.org/pdfua/ns/id/\"><pdfuaid:part>1</pdfuaid:part></rdf:Description>\n");
    }
    // the title
    const size_t dc = x.find("<dc:title");
    if (dc != std::string::npos) {
        const size_t li = x.find("<rdf:li", dc), end = x.find("</dc:title>", dc);
        if (li != std::string::npos && end != std::string::npos && li < end) {
            const size_t gt = x.find('>', li), close = x.find("</rdf:li>", li);
            if (gt != std::string::npos && close != std::string::npos && close < end) x.replace(gt + 1, close - gt - 1, t);
        }
    } else {
        insertBeforeEnd("<rdf:Description rdf:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title><rdf:Alt><rdf:li xml:lang=\"x-default\">" + t +
                        "</rdf:li></rdf:Alt></dc:title></rdf:Description>\n");
    }
    // PDF/A: a property outside its schemas is to be described by an extension schema
    if (x.find("pdfaid:part") != std::string::npos && x.find("http://www.aiim.org/pdfua/ns/id/</pdfaSchema:namespaceURI>") == std::string::npos) {
        const std::string schema =
            "<rdf:li rdf:parseType=\"Resource\"><pdfaSchema:schema>PDF/UA Universal Accessibility Schema</pdfaSchema:schema>"
            "<pdfaSchema:namespaceURI>http://www.aiim.org/pdfua/ns/id/</pdfaSchema:namespaceURI><pdfaSchema:prefix>pdfuaid</pdfaSchema:prefix>"
            "<pdfaSchema:property><rdf:Seq><rdf:li rdf:parseType=\"Resource\"><pdfaProperty:name>part</pdfaProperty:name>"
            "<pdfaProperty:valueType>Integer</pdfaProperty:valueType><pdfaProperty:category>internal</pdfaProperty:category>"
            "<pdfaProperty:description>Indicates, which part of ISO 14289 standard is followed</pdfaProperty:description></rdf:li></rdf:Seq>"
            "</pdfaSchema:property></rdf:li>";
        const size_t sc = x.find("<pdfaExtension:schemas>");
        const size_t bag = sc == std::string::npos ? sc : x.find("<rdf:Bag>", sc);
        if (bag != std::string::npos) x.insert(bag + 9, schema);
        else insertBeforeEnd("<rdf:Description rdf:about=\"\" xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\" "
                             "xmlns:pdfaSchema=\"http://www.aiim.org/pdfa/ns/schema#\" xmlns:pdfaProperty=\"http://www.aiim.org/pdfa/ns/property#\">"
                             "<pdfaExtension:schemas><rdf:Bag>" + schema + "</rdf:Bag></pdfaExtension:schemas></rdf:Description>\n");
    }
    return x;
}

bool validLanguage(const std::wstring& l) {
    if (l.size() < 2 || l.size() > 35) return false;
    size_t i = 0;
    while (i < l.size() && std::iswalpha(static_cast<wint_t>(l[i]))) ++i;
    if (i < 2 || i > 8) return false;
    for (; i < l.size(); ++i) if (!(std::iswalnum(static_cast<wint_t>(l[i])) || l[i] == L'-')) return false;
    return l.back() != L'-';
}

} // namespace

// ---------- the plan ----------

TagPlan planTags(Document& d) {
    TagPlan p;
    bool complete = false;
    const std::vector<Existing> known = existingTags(d, p.tagged, complete);
    Parsed r(d);
    // tags this app made: a plain paragraph in them is one a person chose (others' tags often call headings and list
    // items paragraphs, under names of their own)
    const int treeRoot = r.ok ? refOf(r.cat, "/StructTreeRoot") : -1;
    const bool ours = treeRoot >= 0 && r.dict.count(treeRoot) && r.dict[treeRoot].find("/FeatherTags") != std::string::npos;
    const double body = exporter::readingBodySize(d);
    int id = 0;
    for (int pg = 0; pg < d.pageCount(); ++pg) {
        for (const exporter::ReadingBlock& b : exporter::readingPage(d, pg, body)) {
            Tag t;
            t.page = pg;
            t.id = ++id;
            t.left = b.left; t.bottom = b.bottom; t.right = b.right; t.top = b.top;
            switch (b.kind) {
                case exporter::ReadingBlock::Heading: t.kind = Tag::Heading; t.level = std::clamp(b.level, 1, 6); t.text = preview(b.text); break;
                case exporter::ReadingBlock::Bullet: t.kind = Tag::ListItem; t.text = preview(b.text); break;
                case exporter::ReadingBlock::Table: {
                    t.kind = Tag::Table;
                    std::wstring first;
                    if (!b.rows.empty()) for (const auto& c : b.rows[0]) first += (first.empty() ? L"" : L" | ") + squeeze(c);
                    t.text = preview(first, 70) + L" (" + std::to_wstring(b.rows.size()) + L" rows)";
                    for (const auto& row : b.cells) {
                        t.cells.emplace_back();
                        for (const auto& c : row) t.cells.back().push_back({c.left, c.bottom, c.right, c.top});
                    }
                    break;
                }
                case exporter::ReadingBlock::Figure: t.kind = Tag::Figure; break;
                default: t.kind = Tag::Paragraph; t.text = preview(b.text); break;
            }
            p.tags.push_back(std::move(t));
        }
    }
    // what the document's tags say already: a part they hold as one element keeps its kind, its place in the order and
    // (a figure) its description; with complete tags, a part none of them holds is decoration
    if (!known.empty()) {
        std::vector<int> orderOf(p.tags.size(), -1);
        for (size_t i = 0; i < p.tags.size(); ++i) {
            Tag& t = p.tags[i];
            const Existing* best = nullptr;
            double bestShare = 0;
            bool any = false;
            for (const Existing& k : known) {
                if (k.page != t.page) continue;
                const double cx = (k.l + k.r) / 2, cy = (k.b + k.t) / 2;
                if (within(t.left, t.bottom, t.right, t.top, cx, cy, 1.5)) { any = true; if (orderOf[i] < 0 || k.order < orderOf[i]) orderOf[i] = k.order; }
                const double share = overlapShare(t.left, t.bottom, t.right, t.top, k.l, k.b, k.r, k.t);
                if (share > bestShare) { bestShare = share; best = &k; }
            }
            if (best && bestShare > 0.5) {
                const std::wstring& ty = best->type;
                if (t.kind == Tag::Figure || ty == L"Figure") { if (ty == L"Figure") { t.kind = Tag::Figure; t.alt = best->alt; } }
                else if (t.kind != Tag::Table && ty.size() == 2 && ty[0] == L'H' && ty[1] >= L'1' && ty[1] <= L'6') { t.kind = Tag::Heading; t.level = ty[1] - L'0'; }
                else if (t.kind != Tag::Table && (ty == L"LBody" || ty == L"LI" || best->inList)) t.kind = Tag::ListItem;
                else if (t.kind != Tag::Table && ty == L"P" && ours) t.kind = Tag::Paragraph;
            } else if (!any && complete) t.kind = Tag::Artifact;
        }
        // the tags' order, where they give one (the rest keep their places after the part before them)
        std::vector<std::pair<std::pair<int, int>, size_t>> keys;
        int last = -1;
        for (size_t i = 0; i < p.tags.size(); ++i) {
            if (orderOf[i] >= 0) last = orderOf[i];
            keys.push_back({{orderOf[i] >= 0 ? orderOf[i] : last, static_cast<int>(i)}, i});
        }
        std::stable_sort(keys.begin(), keys.end());
        std::vector<Tag> sorted;
        for (const auto& k : keys) sorted.push_back(p.tags[k.second]);
        p.tags = std::move(sorted);
    }
    // a line repeated at the top or the bottom of several pages is a running head or foot: decoration (when the document's
    // tags do not say what it is)
    if (d.pageCount() > 1 && known.empty()) {
        const auto& api = pdfium::api();
        std::vector<std::pair<double, double>> band(static_cast<size_t>(d.pageCount()), {0, 0});   // bottom and top of each page
        for (int pg = 0; pg < d.pageCount(); ++pg) {
            float l = 0, b = 0, rr = 0, t = 0;
            FPDF_PAGE page = d.page(pg);
            if (page && !api.FPDFPage_GetCropBox(page, &l, &b, &rr, &t)) { b = 0; t = api.FPDF_GetPageHeightF(page); }
            band[static_cast<size_t>(pg)] = {std::min(b, t), std::max(b, t)};
        }
        auto key = [](const std::wstring& t) {   // the words without numbers (page numbers and dates change)
            std::wstring k;
            for (wchar_t c : lower(t)) if (!std::iswdigit(static_cast<wint_t>(c)) && c != L' ' && c != 0x2026) k += c;
            return k;
        };
        std::map<std::pair<std::wstring, int>, std::set<int>> seen;   // (words, top or bottom) -> pages
        auto where = [&](const Tag& t) {
            const auto [b, tp] = band[static_cast<size_t>(t.page)];
            const double h = std::max(1.0, tp - b), cy = (t.top + t.bottom) / 2;
            return cy > tp - h * 0.12 ? 1 : cy < b + h * 0.12 ? -1 : 0;
        };
        for (const Tag& t : p.tags)
            if ((t.kind == Tag::Paragraph || t.kind == Tag::Heading) && where(t) != 0 && t.text.size() < 160 && key(t.text).size() >= 2)
                seen[{key(t.text), where(t)}].insert(t.page);
        for (Tag& t : p.tags)
            if ((t.kind == Tag::Paragraph || t.kind == Tag::Heading) && where(t) != 0 && key(t.text).size() >= 2) {
                auto it = seen.find({key(t.text), where(t)});
                if (it != seen.end() && it->second.size() >= 2) t.kind = Tag::Artifact;
            }
    }
    if (r.ok) {
        const int info = refOf(r.f.trailer, "/Info");
        std::wstring title;
        if (info >= 0 && r.dict.count(info)) title = squeeze(layers::decodeString(r.value(r.dict[info], "/Title")));
        p.title = placeholderTitle(title) ? suggestedTitle(d) : title;
        p.language = squeeze(layers::decodeString(r.value(r.cat, "/Lang")));
    }
    if (p.title.empty()) p.title = suggestedTitle(d);
    if (!validLanguage(p.language)) p.language = L"en-US";
    return p;
}

const wchar_t* planKinds() {
    return L"Heading 1 to Heading 6, Paragraph, List item, Table, Table without headings, Figure, Decoration";
}

std::wstring planText(const TagPlan& p) {
    std::wstring s = L"Title: " + p.title + L"\nLanguage: " + p.language + L"\n";
    int page = -1;
    for (const Tag& t : p.tags) {
        if (t.page != page) { page = t.page; s += L"\nPage " + std::to_wstring(page + 1) + L"\n"; }
        const std::wstring what = t.kind == Tag::Figure ? t.alt : t.text;
        s += L"#" + std::to_wstring(t.id) + L" " + kindWord(t) + L":" + (what.empty() ? L"" : L" " + what) + L"\n";
    }
    return s;
}

bool readPlan(const std::wstring& text, TagPlan& p, std::wstring& problem) {
    std::map<int, size_t> byId;
    for (size_t i = 0; i < p.tags.size(); ++i) byId[p.tags[i].id] = i;
    std::vector<Tag> order;
    std::map<int, int> seenAt;
    std::wstring title = p.title, language = p.language;
    size_t start = 0;
    int lineNo = 0;
    while (start <= text.size()) {
        size_t end = text.find(L'\n', start);
        if (end == std::wstring::npos) end = text.size();
        std::wstring line = trimW(text.substr(start, end - start));
        start = end + 1;
        ++lineNo;
        if (line.empty()) { if (end == text.size()) break; continue; }
        const std::wstring low = lower(line);
        if (low.rfind(L"title:", 0) == 0) { title = trimW(line.substr(6)); continue; }
        if (low.rfind(L"language:", 0) == 0) { language = trimW(line.substr(9)); continue; }
        if (low.rfind(L"page ", 0) == 0 && std::all_of(low.begin() + 5, low.end(), [](wchar_t c) { return std::iswdigit(static_cast<wint_t>(c)) || c == L' '; })) continue;
        const std::wstring where = L"Line " + std::to_wstring(lineNo) + L" (\u201C" + preview(line, 50) + L"\u201D)";
        if (line[0] != L'#') { problem = where + L" does not start with a part\u2019s number, as in \u201C#3 Paragraph: \u2026\u201D."; return false; }
        size_t q = 1;
        while (q < line.size() && std::iswdigit(static_cast<wint_t>(line[q]))) ++q;
        const size_t colon = line.find(L':', q);
        if (q == 1 || colon == std::wstring::npos) { problem = where + L" needs a number and a kind, as in \u201C#3 Paragraph: \u2026\u201D."; return false; }
        const int id = std::stoi(line.substr(1, q - 1));
        auto it = byId.find(id);
        if (it == byId.end()) { problem = where + L": there is no part #" + std::to_wstring(id) + L"."; return false; }
        if (seenAt.count(id)) { problem = L"Part #" + std::to_wstring(id) + L" is listed twice (lines " + std::to_wstring(seenAt[id]) + L" and " + std::to_wstring(lineNo) + L")."; return false; }
        seenAt[id] = lineNo;
        Tag t = p.tags[it->second];
        const std::wstring kind = lower(trimW(line.substr(q, colon - q)));
        const std::wstring rest = trimW(line.substr(colon + 1));
        int level = 0;
        if (kind.size() == 2 && kind[0] == L'h' && kind[1] >= L'1' && kind[1] <= L'6') level = kind[1] - L'0';
        if (kind.rfind(L"heading", 0) == 0) {
            const std::wstring n = trimW(kind.substr(7));
            level = n.size() == 1 && n[0] >= L'1' && n[0] <= L'6' ? n[0] - L'0' : n.empty() ? 1 : -1;
            if (level < 0) { problem = where + L": a heading\u2019s level is 1 to 6, as in \u201CHeading 2\u201D."; return false; }
        }
        if (level > 0) { t.kind = Tag::Heading; t.level = level; }
        else if (kind == L"paragraph" || kind == L"p" || kind == L"text") t.kind = Tag::Paragraph;
        else if (kind == L"list item" || kind == L"li" || kind == L"list" || kind == L"bullet") t.kind = Tag::ListItem;
        else if (kind == L"table" || kind == L"table without headings" || kind == L"table without headers") {
            if (t.cells.empty()) { problem = where + L": only a part found as a table can be a table."; return false; }
            t.kind = Tag::Table;
            t.headerRow = kind == L"table";
        } else if (kind == L"figure" || kind == L"picture" || kind == L"image") { t.kind = Tag::Figure; t.alt = rest; }
        else if (kind == L"decoration" || kind == L"artifact" || kind == L"skip" || kind == L"not read") t.kind = Tag::Artifact;
        else { problem = where + L": \u201C" + trimW(line.substr(q, colon - q)) + L"\u201D is not a kind of part. The kinds are " + planKinds() + L"."; return false; }
        order.push_back(std::move(t));
    }
    title = squeeze(title);
    if (title.empty()) { problem = L"The document needs a title: write it after \u201CTitle:\u201D."; return false; }
    if (!validLanguage(language)) { problem = L"\u201C" + language + L"\u201D is not a language tag such as en-US, en-GB, de or fr-CA."; return false; }
    for (const Tag& t : p.tags)
        if (!seenAt.count(t.id)) { Tag a = t; a.kind = Tag::Artifact; order.push_back(std::move(a)); }
    p.tags = std::move(order);
    p.title = title;
    p.language = language;
    return true;
}

// ---------- tagging ----------

bool applyTags(Document& d, const TagPlan& plan, TagResult& res, std::wstring& error) {
    const auto& api = pdfium::api();
    res = TagResult();
    if (d.pageCount() <= 0) { error = L"The document has no pages."; return false; }
    if (d.isProtected()) { error = L"Take the password protection off first: tags cannot be written into an encrypted file."; return false; }
    if (plan.title.empty()) { error = L"The document needs a title."; return false; }

    // headings in order: the first is H1, and none skips a level
    std::vector<int> level(plan.tags.size(), 0);
    for (size_t i = 0, prev = 0; i < plan.tags.size(); ++i) {
        if (plan.tags[i].kind != Tag::Heading) continue;
        int l = std::clamp(plan.tags[i].level, 1, 6);
        if (prev == 0) l = 1;
        else if (l > static_cast<int>(prev) + 1) l = static_cast<int>(prev) + 1;
        level[i] = l;
        prev = static_cast<size_t>(l);
    }
    auto leafType = [&](const Key& k) -> std::string {
        const Tag& t = plan.tags[static_cast<size_t>(k.tag)];
        switch (t.kind) {
            case Tag::Heading: return "H" + std::to_string(level[static_cast<size_t>(k.tag)]);
            case Tag::ListItem: return "LBody";
            case Tag::Table: return k.row == 0 && t.headerRow ? "TH" : "TD";
            case Tag::Figure: return "Figure";
            default: return "P";
        }
    };
    std::map<int, std::vector<int>> onPage;
    for (size_t i = 0; i < plan.tags.size(); ++i) onPage[plan.tags[i].page].push_back(static_cast<int>(i));

    std::vector<std::vector<Key>> parentOf(static_cast<size_t>(d.pageCount()));   // page -> MCID -> its part
    std::map<Key, std::vector<int>> mcids;                                       // part -> its MCIDs, in drawing order
    const size_t depth = d.undoDepth();
    d.beginChange(L"Tags for accessibility (PDF/UA)");
    auto fail = [&](const std::wstring& why) {
        d.rollbackChange();
        for (int p = 0; p < d.pageCount(); ++p) d.resetText(p);
        error = why;
        return false;
    };
    for (int p = 0; p < d.pageCount(); ++p) {
        FPDF_PAGE pg = d.page(p);
        if (!pg) return fail(L"Page " + std::to_wstring(p + 1) + L" could not be read.");
        contentgen::prepare(d, pg);   // text split now, if it must be, so that the marks stay on what is written
        d.resetText(p);
        const std::vector<int>& mine = onPage[p];
        const int n = api.FPDFPage_CountObjects(pg);
        std::map<FPDF_PAGEOBJECT, int> topOf;
        for (int i = 0; i < n; ++i) if (FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i)) innerObjects(o, i, topOf);
        // each object's part: from where its letters are, or where it is
        std::vector<std::map<Key, int>> votes(static_cast<size_t>(n));
        FPDF_TEXTPAGE tp = d.text(p);
        const int chars = tp ? api.FPDFText_CountChars(tp) : 0;
        for (int c = 0; c < chars; ++c) {
            const unsigned u = api.FPDFText_GetUnicode(tp, c);
            if (u <= 32 || api.FPDFText_IsGenerated(tp, c) == 1) continue;
            auto it = topOf.find(api.FPDFText_GetTextObject(tp, c));
            double l, r, b, t;
            if (it == topOf.end() || !api.FPDFText_GetCharBox(tp, c, &l, &r, &b, &t)) continue;
            votes[static_cast<size_t>(it->second)][partForText(plan, mine, (l + r) / 2, (b + t) / 2)]++;
        }
        std::vector<Key> part(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            const auto& v = votes[static_cast<size_t>(i)];
            if (!v.empty()) {
                part[static_cast<size_t>(i)] = std::max_element(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
                continue;
            }
            FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
            float l, b, r, t;
            if (o && api.FPDFPageObj_GetBounds(o, &l, &b, &r, &t)) part[static_cast<size_t>(i)] = partForShape(plan, mine, (l + r) / 2, (b + t) / 2);
        }
        auto mark = [&](FPDF_PAGEOBJECT o, const Key& k) {
            if (k.tag < 0 || plan.tags[static_cast<size_t>(k.tag)].kind == Tag::Artifact) return api.FPDFPageObj_AddMark(o, "Artifact") != nullptr;
            const int m = static_cast<int>(parentOf[static_cast<size_t>(p)].size());
            FPDF_PAGEOBJECTMARK mk = api.FPDFPageObj_AddMark(o, leafType(k).c_str());
            if (!mk || !api.FPDFPageObjMark_SetIntParam(d.handle(), o, mk, "MCID", m)) return false;
            parentOf[static_cast<size_t>(p)].push_back(k);
            mcids[k].push_back(m);
            return true;
        };
        for (int i = 0; i < n; ++i) {
            FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
            if (!o) continue;
            clearStructureMarks(o);
            if (!mark(o, part[static_cast<size_t>(i)])) return fail(L"Page " + std::to_wstring(p + 1) + L" could not be marked.");
        }
        if (!contentgen::generate(d, pg)) return fail(L"Page " + std::to_wstring(p + 1) + L" could not be written with its tags. Nothing was changed.");
        // what writing made anew (pictures of what could not be written as it was) is marked now
        bool again = false;
        for (int i = 0; i < api.FPDFPage_CountObjects(pg); ++i) {
            FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
            if (!o || api.FPDFPageObj_GetMarkedContentID(o) >= 0 || artifactMarked(o)) continue;
            float l, b, r, t;
            Key k;
            if (api.FPDFPageObj_GetBounds(o, &l, &b, &r, &t)) {
                k = partForShape(plan, mine, (l + r) / 2, (b + t) / 2);
                if (k.tag < 0) k = partForText(plan, mine, (l + r) / 2, (b + t) / 2);
                if (k.tag >= 0 && plan.tags[static_cast<size_t>(k.tag)].kind != Tag::Figure &&
                    !within(plan.tags[static_cast<size_t>(k.tag)].left, plan.tags[static_cast<size_t>(k.tag)].bottom, plan.tags[static_cast<size_t>(k.tag)].right,
                            plan.tags[static_cast<size_t>(k.tag)].top, (l + r) / 2, (b + t) / 2, 1.5)) k = Key();
            }
            clearStructureMarks(o);
            if (!mark(o, k)) return fail(L"Page " + std::to_wstring(p + 1) + L" could not be marked.");
            again = true;
        }
        if (again && !contentgen::generate(d, pg)) return fail(L"Page " + std::to_wstring(p + 1) + L" could not be written with its tags. Nothing was changed.");
        d.resetText(p);
        ++res.pages;
    }

    // ---- the structure tree ----
    Parsed r(d);
    if (!r.ok) return fail(L"The tagged pages could not be read back.");
    const std::vector<int> pageObj = r.pageObjects();
    if (static_cast<int>(pageObj.size()) != d.pageCount()) return fail(L"The pages could not be found in the file.");
    std::vector<Element> els;
    auto add = [&](const std::string& type, int parent, int page) {
        Element e;
        e.type = type; e.parent = parent; e.page = page;
        els.push_back(std::move(e));
        const int i = static_cast<int>(els.size()) - 1;
        if (parent >= 0) els[static_cast<size_t>(parent)].items.push_back({1, i, -1});
        return i;
    };
    const int docEl = add("Document", -1, -1);
    std::map<Key, int> leafOf;
    auto leaf = [&](const std::string& type, int parent, const Key& k, const Tag& t, double l, double b, double rr, double tt) {
        const int e = add(type, parent, t.page);
        for (int m : mcids[k]) els[static_cast<size_t>(e)].items.push_back({0, m, t.page});
        els[static_cast<size_t>(e)].l = l; els[static_cast<size_t>(e)].b = b; els[static_cast<size_t>(e)].r = rr; els[static_cast<size_t>(e)].t = tt;
        leafOf[k] = e;
        return e;
    };
    int list = -1;
    for (size_t i = 0; i < plan.tags.size(); ++i) {
        const Tag& t = plan.tags[i];
        const Key k{static_cast<int>(i), -1, -1};
        if (t.kind != Tag::ListItem) list = -1;
        if (t.kind == Tag::Artifact) continue;
        if (t.kind == Tag::Table) {
            bool any = false;
            for (auto it = mcids.lower_bound({k.tag, -1, -1}); it != mcids.end() && it->first.tag == k.tag; ++it) any = any || !it->second.empty();
            if (!any) continue;
            const int table = add("Table", docEl, t.page);
            els[static_cast<size_t>(table)].tagIndex = static_cast<int>(i);
            for (size_t rr = 0; rr < t.cells.size(); ++rr) {
                const int tr = add("TR", table, t.page);
                for (size_t c = 0; c < t.cells[rr].size(); ++c) {
                    const Key ck{k.tag, static_cast<int>(rr), static_cast<int>(c)};
                    const Tag::Box& bx = t.cells[rr][c];
                    const int cell = leaf(rr == 0 && t.headerRow ? "TH" : "TD", tr, ck, t, bx.left, bx.bottom, bx.right, bx.top);
                    if (rr == 0 && t.headerRow) els[static_cast<size_t>(cell)].attrs = "<< /O /Table /Scope /Column >>";
                }
            }
            ++res.elements;
            continue;
        }
        // a table made into another kind of part: its cells' content is the part's
        std::vector<int> own = mcids[k];
        for (auto it = mcids.lower_bound({k.tag, 0, -1}); it != mcids.end() && it->first.tag == k.tag; ++it) own.insert(own.end(), it->second.begin(), it->second.end());
        std::sort(own.begin(), own.end());
        mcids[k] = own;
        if (own.empty()) continue;
        if (t.kind == Tag::ListItem) {
            if (list < 0) list = add("L", docEl, -1);
            const int li = add("LI", list, t.page);
            els[static_cast<size_t>(li)].tagIndex = static_cast<int>(i);
            leaf("LBody", li, k, t, t.left, t.bottom, t.right, t.top);
        } else {
            const int e = leaf(leafType(k), docEl, k, t, t.left, t.bottom, t.right, t.top);
            els[static_cast<size_t>(e)].tagIndex = static_cast<int>(i);
            if (t.kind == Tag::Figure) {
                ++res.figures;
                if (!squeeze(t.alt).empty()) { els[static_cast<size_t>(e)].alt = squeeze(t.alt); ++res.described; }
                char bb[160];
                snprintf(bb, sizeof bb, "<< /O /Layout /BBox [%.2f %.2f %.2f %.2f] /Placement /Block >>", t.left, t.bottom, t.right, t.top);
                els[static_cast<size_t>(e)].attrs = bb;
            }
        }
        ++res.elements;
    }

    // annotations and form fields: in the part they lie in, else after the page's parts
    std::map<int, std::string> write;
    int next = r.f.size;
    struct AnnotTag { int obj; int page; int element; };
    std::vector<AnnotTag> annots;
    std::map<int, std::vector<int>> loose;   // page -> elements of annotations in no part
    for (int p = 0; p < d.pageCount(); ++p) {
        const int po = pageObj[static_cast<size_t>(p)];
        std::string page = r.dict[po];
        std::vector<int> list2;
        {
            size_t b, e;
            if (valueSpan(page, "/Annots", b, e)) {
                std::string v = trimS(page.substr(b, e - b));
                if (!v.empty() && v.back() == 'R' && v.find('[') == std::string::npos) { auto it = r.dict.find(atoi(v.c_str())); v = it == r.dict.end() ? "" : it->second; }
                list2 = refsIn(v);
            }
        }
        for (int a : list2) {
            auto it = r.dict.find(a);
            if (it == r.dict.end() || it->first == po) continue;
            std::string ad = it->second;
            const std::string sub = r.name(ad, "/Subtype");
            const std::string fl = r.value(ad, "/F");
            const int flags = fl.empty() ? 0 : atoi(fl.c_str());
            if (sub == "Popup" || sub == "PrinterMark" || (flags & 2)) {
                if (ad.find("/StructParent") != std::string::npos) write[a] = removeKey(ad, "/StructParent");
                continue;
            }
            const std::string type = sub == "Link" ? "Link" : sub == "Widget" ? "Form" : "Annot";
            // where it is
            double l = 0, b = 0, rr = 0, t = 0;
            {
                const std::string rect = r.value(ad, "/Rect");
                if (sscanf(rect.c_str(), "[%lf %lf %lf %lf", &l, &b, &rr, &t) != 4) { l = b = rr = t = 0; }
                if (rr < l) std::swap(l, rr);
                if (t < b) std::swap(b, t);
            }
            const double cx = (l + rr) / 2, cy = (b + t) / 2;
            int host = -1;
            for (const auto& kv : leafOf) {
                const Element& e = els[static_cast<size_t>(kv.second)];
                if (e.page == p && e.type != "Figure" && within(e.l, e.b, e.r, e.t, cx, cy, 2)) { host = kv.second; break; }
            }
            const int el = add(type, host >= 0 ? host : docEl, p);
            if (host < 0) { els[static_cast<size_t>(docEl)].items.pop_back(); loose[p].push_back(el); }
            els[static_cast<size_t>(el)].items.push_back({2, a, p});
            if (type == "Annot" && squeeze(layers::decodeString(r.value(ad, "/Contents"))).empty()) {
                std::wstring what = sub.empty() ? L"Annotation" : platform::wide(sub);
                if (sub == "Highlight") what = L"Highlighted text";
                else if (sub == "Underline") what = L"Underlined text";
                else if (sub == "StrikeOut") what = L"Struck-out text";
                else if (sub == "Ink") what = L"A drawing";
                else if (sub == "FreeText") what = L"A text box";
                else if (sub == "Stamp") what = L"A stamp";
                else if (sub == "Text") what = L"A note";
                els[static_cast<size_t>(el)].alt = what;
            }
            annots.push_back({a, p, el});
            ++res.annotations;
        }
    }
    // loose annotations after the last part of their page
    for (auto& [p, list3] : loose) {
        auto& items = els[static_cast<size_t>(docEl)].items;
        size_t at = items.size();
        for (size_t k = 0; k < items.size(); ++k) {
            const Element& e = els[static_cast<size_t>(items[k].value)];
            int pg = e.page;
            if (pg < 0) for (const auto& it : e.items) if (it.kind == 1) { pg = std::max(pg, els[static_cast<size_t>(it.value)].page); }
            if (pg == p) at = k + 1;
            else if (pg > p && at == items.size()) at = k;
        }
        for (size_t k = 0; k < list3.size(); ++k) items.insert(items.begin() + static_cast<long>(at + k), Element::Item{1, list3[k], -1});
    }

    // object numbers
    const int rootObj = next++;
    const int treeObj = next++;
    for (auto& e : els) e.obj = next++;
    // elements
    for (const Element& e : els) {
        std::string s = "<< /Type /StructElem /S /" + e.type + " /P " + std::to_string(e.parent >= 0 ? els[static_cast<size_t>(e.parent)].obj : rootObj) + " 0 R";
        if (e.page >= 0) s += " /Pg " + std::to_string(pageObj[static_cast<size_t>(e.page)]) + " 0 R";
        if (!e.alt.empty()) s += " /Alt " + pdfAlt(e.alt);
        if (!e.attrs.empty()) s += " /A " + e.attrs;
        std::vector<std::string> k;
        for (const auto& it : e.items) {
            if (it.kind == 0) k.push_back(it.page == e.page ? std::to_string(it.value)
                                                            : "<< /Type /MCR /Pg " + std::to_string(pageObj[static_cast<size_t>(it.page)]) + " 0 R /MCID " + std::to_string(it.value) + " >>");
            else if (it.kind == 1) k.push_back(std::to_string(els[static_cast<size_t>(it.value)].obj) + " 0 R");
            else k.push_back("<< /Type /OBJR /Obj " + std::to_string(it.value) + " 0 R /Pg " + std::to_string(pageObj[static_cast<size_t>(it.page)]) + " 0 R >>");
        }
        if (k.size() == 1 && e.items[0].kind != 2) s += " /K " + k[0];
        else if (!k.empty()) { s += " /K ["; for (const auto& x : k) s += " " + x; s += " ]"; }
        write[e.obj] = s + " >>";
    }
    // the parent tree: each page's MCIDs, then each annotation
    std::string nums;
    for (int p = 0; p < d.pageCount(); ++p) {
        const auto& list4 = parentOf[static_cast<size_t>(p)];
        const int po = pageObj[static_cast<size_t>(p)];
        std::string page = write.count(po) ? write[po] : r.dict[po];
        if (list4.empty()) page = removeKey(page, "/StructParents");
        else {
            nums += " " + std::to_string(p) + " [";
            for (size_t m = 0; m < list4.size(); ++m) {
                auto it = leafOf.find(list4[m]);
                if (it == leafOf.end()) {   // a table cell of a table made another kind of part
                    it = leafOf.find(Key{list4[m].tag, -1, -1});
                }
                nums += it == leafOf.end() ? " null" : " " + std::to_string(els[static_cast<size_t>(it->second)].obj) + " 0 R";
            }
            nums += " ]";
            page = setKey(page, "/StructParents", std::to_string(p));
        }
        if (page.find("/Annots") != std::string::npos) page = setKey(page, "/Tabs", "/S");
        write[po] = page;
    }
    int key = d.pageCount();
    for (const AnnotTag& a : annots) {
        std::string ad = write.count(a.obj) ? write[a.obj] : r.dict[a.obj];
        write[a.obj] = setKey(ad, "/StructParent", std::to_string(key));
        nums += " " + std::to_string(key) + " " + std::to_string(els[static_cast<size_t>(a.element)].obj) + " 0 R";
        ++key;
    }
    write[treeObj] = "<< /Nums [" + nums + " ] >>";
    write[rootObj] = "<< /Type /StructTreeRoot /K " + std::to_string(els[static_cast<size_t>(docEl)].obj) + " 0 R /ParentTree " + std::to_string(treeObj) +
                     " 0 R /ParentTreeNextKey " + std::to_string(key) + " /FeatherTags 1 >>";

    // the catalog: tags, language, title shown, metadata
    std::string cat = r.cat;
    cat = setKey(cat, "/StructTreeRoot", std::to_string(rootObj) + " 0 R");
    cat = setKey(cat, "/MarkInfo", "<< /Marked true >>");
    cat = setKey(cat, "/Lang", pdfString(plan.language));
    {
        size_t b, e;
        if (valueSpan(cat, "/ViewerPreferences", b, e)) {
            const std::string v = trimS(cat.substr(b, e - b));
            if (!v.empty() && v.back() == 'R') { const int vo = atoi(v.c_str()); if (r.dict.count(vo)) write[vo] = setKey(r.dict[vo], "/DisplayDocTitle", "true"); }
            else cat = setKey(cat, "/ViewerPreferences", setKey(v, "/DisplayDocTitle", "true"));
        } else cat = setKey(cat, "/ViewerPreferences", "<< /DisplayDocTitle true >>");
    }
    // layers: each of their settings named (a screen reader reads the name out)
    {
        size_t b, e;
        if (valueSpan(cat, "/OCProperties", b, e)) {
            std::string v = trimS(cat.substr(b, e - b));
            const bool indirect = !v.empty() && v.back() == 'R';
            const int vo = indirect ? atoi(v.c_str()) : -1;
            std::string ocp = indirect ? (r.dict.count(vo) ? r.dict[vo] : std::string()) : v;
            auto named = [&](std::string dd, const std::string& name) { return hasOwnKey(dd, "/Name") ? dd : setKey(dd, "/Name", pdfString(platform::wide(name))); };
            size_t db, de;
            if (!ocp.empty() && valueSpan(ocp, "/D", db, de)) {
                const std::string dv = trimS(ocp.substr(db, de - db));
                if (!dv.empty() && dv.back() == 'R') { const int dn = atoi(dv.c_str()); if (r.dict.count(dn) && !hasOwnKey(r.dict[dn], "/Name")) write[dn] = named(r.dict[dn], "Layers"); }
                else if (!hasOwnKey(dv, "/Name")) ocp = ocp.substr(0, db) + named(dv, "Layers") + ocp.substr(de);
            }
            if (!ocp.empty() && valueSpan(ocp, "/Configs", db, de)) {
                int k = 1;
                for (int c : refsIn(ocp.substr(db, de - db)))
                    if (r.dict.count(c) && !hasOwnKey(r.dict[c], "/Name")) write[c] = named(r.dict[c], "Layers " + std::to_string(++k));
            }
            if (indirect && vo >= 0 && !ocp.empty()) write[vo] = ocp;
            else if (!indirect) cat = cat.substr(0, b) + ocp + cat.substr(e);
        }
    }
    std::string xmp;
    const int meta = refOf(r.cat, "/Metadata");
    if (meta >= 0) r.streamData(meta, xmp);
    xmp = withUaMetadata(xmp, plan.title);
    const int metaObj = meta >= 0 ? meta : next++;
    write[metaObj] = "<< /Type /Metadata /Subtype /XML /Length " + std::to_string(xmp.size()) + " >>\nstream\n" + xmp + "\nendstream";
    cat = setKey(cat, "/Metadata", std::to_string(metaObj) + " 0 R");
    write[r.root] = cat;
    // the title
    {
        const int info = refOf(r.f.trailer, "/Info");
        if (info >= 0 && r.dict.count(info)) write[info] = setKey(r.dict[info], "/Title", pdfString(plan.title));
        else {
            const int n = next++;
            write[n] = "<< /Title " + pdfString(plan.title) + " >>";
            r.f.trailer = setKey(r.f.trailer, "/Info", std::to_string(n) + " 0 R");
        }
    }
    std::vector<unsigned char> out = appendIncremental(r.s, r.f, write, next);
    if (d.reload(std::move(out)) != OpenResult::Ok) return fail(L"The tagged file could not be opened again.");
    // links described and form fields given a tooltip (what a screen reader says for them)
    FixOptions o;
    o.title = o.lang = o.showTitle = o.tabOrder = false;
    for (const auto& line : fix(d, o)) res.notes.push_back(line);
    if (d.undoDepth() > depth + 1) d.mergeChangesSince(depth, L"Tags for accessibility (PDF/UA)");
    if (res.figures > res.described)
        res.notes.push_back(std::to_wstring(res.figures - res.described) + L" figure(s) still need a description.");
    return true;
}

// ---------- the PDF/UA check ----------

std::vector<Item> checkUA(Document& d) {
    std::vector<Item> out;
    const auto& api = pdfium::api();
    auto add = [&](const char* id, const wchar_t* rule, Result res, const std::wstring& detail, bool fixable) {
        out.push_back({id, rule, res, detail, fixable && res == Result::Failed});
    };
    Parsed r(d);
    if (!r.ok) {
        add("structure", L"The file can be examined", Result::Failed, L"The structure of this file could not be read.", false);
        return out;
    }
    auto plural = [](int n, const wchar_t* one, const wchar_t* many) { return std::to_wstring(n) + L" " + (n == 1 ? one : many); };
    // the identification
    std::string xmp;
    const int meta = refOf(r.cat, "/Metadata");
    if (meta >= 0) r.streamData(meta, xmp);
    const bool ua = xmp.find("pdfuaid:part>1<") != std::string::npos || xmp.find("pdfuaid:part=\"1\"") != std::string::npos ||
                    xmp.find("pdfuaid:part='1'") != std::string::npos;
    add("ua-id", L"The file says it follows PDF/UA (ISO 14289-1)", ua ? Result::Passed : Result::Failed,
        ua ? L"Its metadata names PDF/UA-1." : L"Its metadata does not name PDF/UA. Tagging the document adds it.", true);
    const bool dcTitle = xmp.find("<dc:title") != std::string::npos;
    // what the accessibility check finds too
    // PDF/UA asks for every letter to have its Unicode value (the accessibility check lets a few go)
    {
        int chars = 0, unknown = 0;
        std::wstring pagesWith;
        for (int p = 0; p < d.pageCount(); ++p) {
            FPDF_TEXTPAGE tp = d.text(p);
            const int n = tp ? api.FPDFText_CountChars(tp) : 0;
            int here = 0;
            for (int i = 0; i < n; ++i) {
                if (api.FPDFText_IsGenerated(tp, i) == 1) continue;
                const unsigned u = api.FPDFText_GetUnicode(tp, i);
                if (u == L' ' || u == L'\r' || u == L'\n') continue;
                ++chars;
                if (u == 0 || u == 0xFFFD || u == 0xFFFE || api.FPDFText_HasUnicodeMapError(tp, i) == 1) ++here;
            }
            if (here && pagesWith.size() < 40) pagesWith += (pagesWith.empty() ? L"" : L", ") + std::to_wstring(p + 1);
            unknown += here;
        }
        add("unicode", L"Every letter has its Unicode value (so it can be read out)", unknown ? Result::Failed : Result::Passed,
            unknown ? std::to_wstring(unknown) + L" of " + std::to_wstring(chars) + L" letters have none (page " + pagesWith +
                          L"): their font does not say which letters they are. Making the PDF again from the original usually helps."
                    : L"All of them.", false);
    }
    for (const Item& i : check(d))
        if (i.id == "title" || i.id == "showtitle" || i.id == "lang" || i.id == "text" || i.id == "links" || i.id == "fields" || i.id == "tabs") {
            Item c = i;
            if (c.id == "title" && c.result == Result::Passed && !dcTitle) { c.result = Result::Failed; c.detail = L"The title is not in the metadata (dc:title)."; c.fixable = true; }
            out.push_back(c);
        }
    // tags
    const std::string mark = r.value(r.cat, "/MarkInfo");
    const int treeRoot = refOf(r.cat, "/StructTreeRoot");
    const bool suspects = mark.find("/Suspects true") != std::string::npos;
    const bool tagged = treeRoot >= 0 && r.dict.count(treeRoot) && mark.find("/Marked true") != std::string::npos && !suspects;
    add("tagged", L"The document is tagged", tagged ? Result::Passed : Result::Failed,
        tagged ? L"It has a structure tree and says it is tagged." : suspects ? L"Its tags are marked as suspect (made by guessing)." : L"It has no tags.", true);
    // everything on the pages tagged, or marked as decoration
    int untagged = 0, pagesWith = 0;
    std::wstring which;
    for (int p = 0; p < d.pageCount(); ++p) {
        FPDF_PAGE pg = d.page(p);
        if (!pg) continue;
        int here = 0;
        for (int i = 0; i < api.FPDFPage_CountObjects(pg); ++i) {
            FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
            if (o && api.FPDFPageObj_GetMarkedContentID(o) < 0 && !artifactMarked(o)) ++here;
        }
        if (here) { untagged += here; ++pagesWith; if (which.size() < 60) which += (which.empty() ? L"" : L", ") + std::to_wstring(p + 1); }
    }
    add("content", L"Everything on the pages is tagged or marked as decoration", untagged ? Result::Failed : Result::Passed,
        untagged ? plural(untagged, L"piece", L"pieces") + L" of content on " + plural(pagesWith, L"page", L"pages") + L" (page " + which + L") are neither." : L"All of it.", true);
    // the structure tree
    std::map<std::string, std::string> roles;
    std::vector<int> headings;
    int figures = 0, figuresBare = 0, thBare = 0, headers = 0, badList = 0, nonStandard = 0, elements = 0;
    std::set<std::string> unknownTypes;
    if (tagged) {
        const std::string root = r.dict[treeRoot];
        const std::string rm = r.value(root, "/RoleMap");
        for (size_t p = rm.find('/'); p != std::string::npos; ) {
            size_t e = p + 1;
            while (e < rm.size() && !std::isspace(static_cast<unsigned char>(rm[e])) && !strchr("/[]<>()", rm[e])) ++e;
            const std::string from = rm.substr(p + 1, e - p - 1);
            size_t q = rm.find('/', e);
            if (q == std::string::npos) break;
            size_t qe = q + 1;
            while (qe < rm.size() && !std::isspace(static_cast<unsigned char>(rm[qe])) && !strchr("/[]<>()", rm[qe])) ++qe;
            roles[from] = rm.substr(q + 1, qe - q - 1);
            p = rm.find('/', qe);
        }
        static const std::set<std::string> standard = {"Document", "Part", "Art", "Sect", "Div", "BlockQuote", "Caption", "TOC", "TOCI", "Index", "NonStruct",
            "Private", "P", "H", "H1", "H2", "H3", "H4", "H5", "H6", "L", "LI", "Lbl", "LBody", "Table", "TR", "TH", "TD", "THead", "TBody", "TFoot", "Span",
            "Quote", "Note", "Reference", "BibEntry", "Code", "Link", "Annot", "Ruby", "RB", "RT", "RP", "Warichu", "WT", "WP", "Figure", "Formula", "Form"};
        auto role = [&](std::string t) {
            for (int k = 0; k < 8 && !standard.count(t) && roles.count(t); ++k) t = roles[t];
            return t;
        };
        std::set<int> seen;
        std::function<void(int, const std::string&, int)> walk = [&](int n, const std::string& parentType, int depth) {
            if (depth > 200 || !seen.insert(n).second) return;
            auto it = r.dict.find(n);
            if (it == r.dict.end()) return;
            const std::string& e = it->second;
            const std::string raw = r.name(e, "/S");
            if (raw.empty()) return;
            ++elements;
            const std::string t = role(raw);
            if (!standard.count(t)) { ++nonStandard; if (unknownTypes.size() < 5) unknownTypes.insert(raw); }
            if (t.size() == 2 && t[0] == 'H' && t[1] >= '1' && t[1] <= '6') headings.push_back(t[1] - '0');
            if (t == "Figure") { ++figures; if (!r.value(e, "/Alt").size() && !r.value(e, "/ActualText").size()) ++figuresBare; }
            if (t == "TH") { const std::string a = r.value(e, "/A"); if (a.find("/Scope") == std::string::npos) ++thBare; }
            if ((t == "TD" || t == "TH") && e.find("/Headers") != std::string::npos) ++headers;
            if (parentType == "L" && t != "LI" && t != "Caption" && t != "L") ++badList;
            if (parentType == "LI" && t != "Lbl" && t != "LBody") ++badList;
            size_t b, en;
            if (valueSpan(e, "/K", b, en))
                for (const KidItem& k : kidItems(e.substr(b, en - b)))
                    if (k.kind == 1) walk(k.value, t, depth + 1);
        };
        size_t b, e;
        if (valueSpan(root, "/K", b, e))
            for (const KidItem& k : kidItems(root.substr(b, e - b)))
                if (k.kind == 1) walk(k.value, "", 0);
    }
    if (tagged) {
        add("alt", L"Figures have a description (alternate text)", figuresBare ? Result::Failed : Result::Passed,
            figuresBare ? plural(figuresBare, L"figure has", L"figures have") + L" no description. Describe them in Tags for accessibility."
                        : figures ? plural(figures, L"figure is", L"figures are") + L" described." : std::wstring(L"No figures."), true);
        bool inOrder = true;
        int prev = 0;
        for (int h : headings) {
            if (prev == 0 ? h != 1 : h > prev + 1) { inOrder = false; break; }
            prev = h;
        }
        add("headings", L"Headings are in order (the first is a level 1 heading, none skips a level)", inOrder ? Result::Passed : Result::Failed,
            inOrder ? (headings.empty() ? std::wstring(L"No numbered headings.") : plural(static_cast<int>(headings.size()), L"heading", L"headings") + L", in order.")
                    : L"A heading skips a level, or the first heading is not level 1.", true);
        add("tables", L"Table headings say what they head", thBare && !headers ? Result::Failed : Result::Passed,
            thBare && !headers ? plural(thBare, L"heading cell has", L"heading cells have") + L" no Scope (row or column)." : L"Correct (or no tables).", true);
        add("lists", L"Lists are built as lists (L, LI, Lbl, LBody)", badList ? Result::Failed : Result::Passed,
            badList ? plural(badList, L"list part is", L"list parts are") + L" not where a list's parts go." : L"Correct (or no lists).", true);
        std::wstring names;
        for (const auto& u : unknownTypes) names += (names.empty() ? L"" : L", ") + platform::wide(u);
        add("roles", L"Every tag is a standard one, or mapped to one", nonStandard ? Result::Failed : Result::Passed,
            nonStandard ? plural(nonStandard, L"tag is", L"tags are") + L" of an unknown kind (" + names + L")." : plural(elements, L"tag", L"tags") + L", all known.", true);
    }
    // annotations in the tags
    int annBare = 0, annTotal = 0;
    for (const auto& kv : r.dict) {
        if (r.stream[kv.first]) continue;
        const std::string& o = kv.second;
        if (!(o.find("/Annot") != std::string::npos && o.find("/Subtype") != std::string::npos && o.find("/Rect") != std::string::npos)) continue;
        const std::string sub = r.name(o, "/Subtype");
        if (sub.empty() || sub == "Popup" || sub == "PrinterMark") continue;
        const std::string fl = r.value(o, "/F");
        if (!fl.empty() && (atoi(fl.c_str()) & 2)) continue;
        if (r.name(o, "/Type") != "Annot" && sub != "Widget" && sub != "Link") continue;
        ++annTotal;
        if (o.find("/StructParent") == std::string::npos) ++annBare;
    }
    add("annots", L"Comments, links and form fields are in the tags", annBare ? Result::Failed : Result::Passed,
        annBare ? plural(annBare, L"of them is", L"of them are") + L" not in the tags." : (annTotal ? plural(annTotal, L"annotation", L"annotations") + L", all in the tags." : L"No annotations."), true);
    // fonts embedded
    int fonts = 0, bare = 0;
    std::wstring names;
    std::set<std::string> fontNames;
    for (const auto& kv : r.dict) {
        const std::string& o = kv.second;
        if (r.name(o, "/Type") != "Font") continue;
        const std::string sub = r.name(o, "/Subtype");
        if (sub == "Type0" || sub == "Type3") continue;
        ++fonts;
        const std::string fd = r.value(o, "/FontDescriptor");
        if (fd.find("/FontFile") == std::string::npos) {
            ++bare;
            std::string base = r.name(o, "/BaseFont");
            if (base.size() > 7 && base[6] == '+') base = base.substr(7);
            if (fontNames.insert(base).second && names.size() < 80) names += (names.empty() ? L"" : L", ") + platform::wide(base);
        }
    }
    add("fonts", L"Every font is embedded", bare ? Result::Failed : Result::Passed,
        bare ? plural(bare, L"font is", L"fonts are") + L" not embedded (" + names + L"). Make the PDF again with fonts embedded, or save a PDF/A copy."
             : plural(fonts, L"font", L"fonts") + L", all embedded.", false);
    // layers have names
    const std::string oc = r.value(r.cat, "/OCProperties");
    if (!oc.empty()) {
        const std::string dflt = r.value(oc, "/D");
        bool named = hasOwnKey(dflt, "/Name");
        size_t cb, ce;
        if (valueSpan(oc, "/Configs", cb, ce))
            for (int c : refsIn(oc.substr(cb, ce - cb))) if (r.dict.count(c) && !hasOwnKey(r.dict[c], "/Name")) named = false;
        add("oc", L"Layers (optional content) have a name", named ? Result::Passed : Result::Failed,
            named ? L"Named." : L"The layers' settings have no name.", true);
    }
    // encryption: a screen reader may read it
    const int enc = refOf(r.f.trailer, "/Encrypt");
    if (enc >= 0 && r.dict.count(enc)) {
        const std::string pv = r.value(r.dict[enc], "/P");
        const long pbits = pv.empty() ? -1 : atol(pv.c_str());
        const bool allowed = (pbits & 512) != 0;
        add("encrypt", L"Screen readers are allowed to read the text", allowed ? Result::Passed : Result::Failed,
            allowed ? L"Allowed." : L"The file's protection does not let assistive technology read it.", false);
    }
    // for a person
    if (figures) add("alt-meaning", L"The descriptions say what the pictures show", Result::NeedsPerson, L"Read them: a description is there for someone who cannot see the picture.", false);
    add("order", L"The reading order makes sense", Result::NeedsPerson,
        tagged ? L"Look at the order in Tags for accessibility, or read the document with a screen reader." : L"Without tags the order is the order the text was drawn in.", false);
    add("contrast", L"Colours have enough contrast", Result::NeedsPerson, L"Check that text stands out from its background.", false);
    return out;
}

bool meetsUA(const std::vector<Item>& items) {
    return std::none_of(items.begin(), items.end(), [](const Item& i) { return i.result == Result::Failed; });
}

std::wstring reportUA(const std::vector<Item>& items, const std::wstring& name) {
    int failed = 0, person = 0, passed = 0;
    for (const auto& i : items) (i.result == Result::Failed ? failed : i.result == Result::NeedsPerson ? person : passed)++;
    std::wstring s = L"# PDF/UA check (ISO 14289-1)\n\n**Document:** " + name + L"\n\n";
    s += failed ? L"**This document does not meet PDF/UA yet:** " + std::to_wstring(failed) + L" of the checks failed.\n\n"
                : L"**This document meets the requirements of PDF/UA that a program can check.** What is left is for a person to judge.\n\n";
    s += L"**Passed:** " + std::to_wstring(passed) + L"  \u00b7  **Failed:** " + std::to_wstring(failed) + L"  \u00b7  **For a person to check:** " + std::to_wstring(person) + L"\n\n";
    for (Result want : {Result::Failed, Result::NeedsPerson, Result::Passed}) {
        bool any = false;
        for (const auto& i : items) {
            if (i.result != want) continue;
            if (!any) {
                s += want == Result::Failed ? L"## Failed\n\n" : want == Result::NeedsPerson ? L"## For a person to check\n\n" : L"## Passed\n\n";
                any = true;
            }
            s += L"- **" + i.rule + L".** " + i.detail + (i.fixable ? L" *(Tags for accessibility puts this right.)*" : L"") + L"\n";
        }
        if (any) s += L"\n";
    }
    s += L"The check follows the machine-checkable conditions of PDF/UA-1 (the Matterhorn Protocol). It does not look inside the fonts (glyph widths, "
         L"missing glyphs): a full validator such as veraPDF does. A file that passes can still be hard to use: read it once with a screen reader.\n";
    return s;
}

} // namespace a11y
