#include "slides.hpp"
#include "image.hpp"
#include "pdfium_api.hpp"
#include "platform.hpp"
#include "zipwrite.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <map>
#include <set>
#include <unordered_set>

namespace slides {
namespace {

constexpr double kEmu = 12700.0;      // EMU (English Metric Units) per point
constexpr double kDescent = 0.22;     // below the baseline, as a share of the font size (PowerPoint's lines end here)

long long emu(double pt) { return std::llround(pt * kEmu); }
std::string num(long long v) { return std::to_string(v); }

std::string esc(const std::wstring& w) {
    std::wstring o;
    for (wchar_t c : w) {
        if (c < 0x20 && c != L'\t') continue;   // not allowed in XML
        if (c == 0xFFFE || c == 0xFFFF) continue;
        switch (c) {
            case L'&': o += L"&amp;"; break;
            case L'<': o += L"&lt;"; break;
            case L'>': o += L"&gt;"; break;
            case L'"': o += L"&quot;"; break;
            default: o += c;
        }
    }
    return platform::utf8(o);
}

std::string escA(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;";
        else if (static_cast<unsigned char>(c) >= 0x20) o += c;
    }
    return o;
}

// ---------- the page's objects, in the order they are painted ----------

struct Leaf { FPDF_PAGEOBJECT obj; int type; };

void collect(FPDF_PAGEOBJECT o, std::vector<Leaf>& out, int depth) {
    const auto& api = pdfium::api();
    const int t = api.FPDFPageObj_GetType(o);
    if (t == FPDF_PAGEOBJ_FORM && depth < 16) {   // a group: what it holds, in order
        const int n = api.FPDFFormObj_CountObjects(o);
        for (int i = 0; i < n; ++i)
            if (FPDF_PAGEOBJECT c = api.FPDFFormObj_GetObject(o, static_cast<unsigned long>(i))) collect(c, out, depth + 1);
        return;
    }
    out.push_back({o, t});
}

// Which of the page's objects are drawn. Each is put back as it was when this goes away: nothing in the document changes.
class Shown {
public:
    explicit Shown(const std::vector<Leaf>& leaves) : leaves_(leaves), was_(leaves.size(), 1) {
        for (size_t i = 0; i < leaves.size(); ++i) {
            FPDF_BOOL a = 1;
            if (pdfium::api().FPDFPageObj_GetIsActive(leaves[i].obj, &a)) was_[i] = a ? 1 : 0;
        }
        now_ = was_;
    }
    ~Shown() { set(was_); }
    Shown(const Shown&) = delete;
    Shown& operator=(const Shown&) = delete;
    void set(const std::vector<char>& on) {
        for (size_t i = 0; i < leaves_.size(); ++i) {
            const char v = on[i] && was_[i];
            if (v != now_[i]) { pdfium::api().FPDFPageObj_SetIsActive(leaves_[i].obj, v != 0); now_[i] = v; }
        }
    }
    bool was(size_t i) const { return was_[i] != 0; }
private:
    const std::vector<Leaf>& leaves_;
    std::vector<char> was_, now_;
};

struct Canvas { int w = 0, h = 0; std::vector<unsigned char> px; };   // BGRA, rows top first

// The page drawn `k` pixels to the point with its top left corner at pixel (x, y) of a w x h canvas: on white, or on
// nothing (transparent); with or without its comments and form fields.
bool draw(Document& d, int page, double k, int x, int y, int w, int h, bool white, bool annots, Canvas& c) {
    const auto& api = pdfium::api();
    if (w <= 0 || h <= 0 || 1LL * w * h > 40000000LL) return false;
    c.w = w; c.h = h;
    c.px.assign(static_cast<size_t>(w) * h * 4, 0);
    FPDF_BITMAP b = api.FPDFBitmap_CreateEx(w, h, FPDFBitmap_BGRA, c.px.data(), w * 4);
    if (!b) return false;
    api.FPDFBitmap_FillRect(b, 0, 0, w, h, white ? 0xFFFFFFFF : 0x00000000);
    const PageSize& ps = d.pageSize(page);
    const int fw = std::max(1, static_cast<int>(std::lround(ps.w * k))), fh = std::max(1, static_cast<int>(std::lround(ps.h * k)));
    if (annots) d.renderOutput(page, b, x, y, fw, fh);
    else d.renderPage(page, b, x, y, fw, fh, false);
    api.FPDFBitmap_Destroy(b);
    return true;
}

// Flat colours (drawings, text, screenshots) are kept as PNG; photographs as JPEG.
bool flat(const Canvas& c) {
    std::unordered_set<uint32_t> seen;
    const size_t n = static_cast<size_t>(c.w) * c.h;
    const size_t step = std::max<size_t>(1, n / 40000);
    for (size_t i = 0; i < n; i += step) {
        const unsigned char* p = &c.px[i * 4];
        seen.insert(static_cast<uint32_t>(p[0]) | (p[1] << 8) | (p[2] << 16));
        if (seen.size() > 2500) return false;
    }
    return true;
}

struct Media { std::string data, ext; };

bool encode(const Canvas& c, bool alpha, Media& m) {
    std::vector<unsigned char> out;
    if (!alpha && !flat(c) && image::encode(c.px.data(), c.w, c.h, c.w * 4, image::Format::Jpeg, 88, false, out) && !out.empty()) {
        m.data.assign(out.begin(), out.end());
        m.ext = "jpeg";
        return true;
    }
    out.clear();
    if (!image::encode(c.px.data(), c.w, c.h, c.w * 4, image::Format::Png, 100, alpha, out) || out.empty()) return false;
    m.data.assign(out.begin(), out.end());
    m.ext = "png";
    return true;
}

// ---------- the page's text ----------

// Page space to the page as shown (points, top left origin, the page's turn applied).
struct Map {
    FPDF_PAGE pg;
    int w, h;
    static constexpr double kS = 50;   // device units to the point
    void to(double x, double y, double& dx, double& dy) const {
        int ix = 0, iy = 0;
        pdfium::api().FPDF_PageToDevice(pg, 0, 0, w, h, 0, x, y, &ix, &iy);
        dx = ix / kS;
        dy = iy / kS;
    }
};

struct Style {
    std::string font;
    bool bold = false, italic = false;
    unsigned rgb = 0;
    int alpha = 100000;   // 0 for text that is not seen (recognised text over a scan)
    bool operator==(const Style& o) const { return font == o.font && bold == o.bold && italic == o.italic && rgb == o.rgb && alpha == o.alpha; }
};

bool endsWith(const std::string& s, const char* t) {
    const size_t n = std::char_traits<char>::length(t);
    return s.size() > n && s.compare(s.size() - n, n, t) == 0;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Fonts that PDFs carry under other names, as the Office font that looks and measures most like them. A name is
// matched by its start, without spaces or hyphens, in lower case.
struct Alias { const char* start; const char* office; int bold, italic; };   // bold/italic: 1 when the name says so
const Alias kAliases[] = {
    {"nimbusromno9l", "Times New Roman", 0, 0}, {"nimbusroman", "Times New Roman", 0, 0}, {"nimbusromd", "Times New Roman", 0, 0},
    {"nimbussansnarrow", "Arial Narrow", 0, 0}, {"nimbussanl", "Arial", 0, 0}, {"nimbussans", "Arial", 0, 0},
    {"nimbusmonl", "Courier New", 0, 0}, {"nimbusmono", "Courier New", 0, 0},
    {"texgyretermes", "Times New Roman", 0, 0}, {"texgyreheros", "Arial", 0, 0}, {"texgyrecursor", "Courier New", 0, 0},
    {"texgyrepagella", "Palatino Linotype", 0, 0}, {"texgyrebonum", "Bookman Old Style", 0, 0}, {"texgyreschola", "Century Schoolbook", 0, 0},
    {"texgyreadventor", "Century Gothic", 0, 0}, {"texgyrechorus", "Monotype Corsiva", 0, 0},
    {"urwpalladio", "Palatino Linotype", 0, 0}, {"urwbookman", "Bookman Old Style", 0, 0}, {"urwgothic", "Century Gothic", 0, 0},
    {"urwchancery", "Monotype Corsiva", 0, 0}, {"centurysch", "Century Schoolbook", 0, 0}, {"newcenturyschlbk", "Century Schoolbook", 0, 0},
    {"palatino", "Palatino Linotype", 0, 0}, {"bookman", "Bookman Old Style", 0, 0}, {"avantgarde", "Century Gothic", 0, 0},
    {"itcavantgarde", "Century Gothic", 0, 0}, {"zapfchancery", "Monotype Corsiva", 0, 0},
    {"liberationserif", "Times New Roman", 0, 0}, {"liberationsans", "Arial", 0, 0}, {"liberationmono", "Courier New", 0, 0},
    {"freeserif", "Times New Roman", 0, 0}, {"freesans", "Arial", 0, 0}, {"freemono", "Courier New", 0, 0},
    {"tinos", "Times New Roman", 0, 0}, {"arimo", "Arial", 0, 0}, {"cousine", "Courier New", 0, 0},
    {"dejavusansmono", "Courier New", 0, 0}, {"dejavusans", "Verdana", 0, 0}, {"dejavuserif", "Georgia", 0, 0},
    {"bitstreamverasansmono", "Courier New", 0, 0}, {"bitstreamverasans", "Verdana", 0, 0}, {"bitstreamveraserif", "Georgia", 0, 0},
    {"helveticaneue", "Helvetica Neue", 0, 0}, {"helvetica", "Arial", 0, 0}, {"arialmt", "Arial", 0, 0},
    {"timesnewroman", "Times New Roman", 0, 0}, {"timesroman", "Times New Roman", 0, 0}, {"timesten", "Times New Roman", 0, 0},
    {"timeslt", "Times New Roman", 0, 0}, {"times", "Times New Roman", 0, 0}, {"couriernew", "Courier New", 0, 0}, {"courier", "Courier New", 0, 0},
    // TeX: Computer Modern and Latin Modern (and the EC fonts)
    {"cmbxti", "Times New Roman", 1, 1}, {"cmbx", "Times New Roman", 1, 0}, {"cmb", "Times New Roman", 1, 0}, {"cmti", "Times New Roman", 0, 1},
    {"cmsl", "Times New Roman", 0, 1}, {"cmcsc", "Times New Roman", 0, 0}, {"cmr", "Times New Roman", 0, 0}, {"cmu serif", "Times New Roman", 0, 0},
    {"cmss", "Arial", 0, 0}, {"cmtt", "Courier New", 0, 0}, {"cmitt", "Courier New", 0, 1}, {"cmsltt", "Courier New", 0, 1},
    {"cmmib", "Cambria Math", 1, 1}, {"cmmi", "Cambria Math", 0, 1}, {"cmsy", "Cambria Math", 0, 0}, {"cmbsy", "Cambria Math", 1, 0},
    {"cmex", "Cambria Math", 0, 0}, {"msam", "Cambria Math", 0, 0}, {"msbm", "Cambria Math", 0, 0}, {"eufm", "Cambria Math", 0, 0},
    {"lmroman", "Times New Roman", 0, 0}, {"lmsans", "Arial", 0, 0}, {"lmmono", "Courier New", 0, 0}, {"lmmath", "Cambria Math", 0, 0},
    {"latinmodernmath", "Cambria Math", 0, 0}, {"stixmath", "Cambria Math", 0, 0}, {"stix", "Times New Roman", 0, 0},
    {"sfbx", "Times New Roman", 1, 0}, {"sfti", "Times New Roman", 0, 1}, {"sfsl", "Times New Roman", 0, 1}, {"sfrm", "Times New Roman", 0, 0},
    {"sfss", "Arial", 0, 0}, {"sftt", "Courier New", 0, 0},
};

// A PDF font name ("ABCDEF+Arial-BoldMT", "TimesNewRomanPS-ItalicMT", "SegoeUI-Light", "NimbusRomNo9L-MediItal") as the
// family PowerPoint knows ("Arial", "Times New Roman", "Segoe UI Light"), with its bold and italic. Other names are kept:
// the font may be on the computer (or one Office fetches when it is used).
std::string family(std::string s, int flags, bool& bold, bool& italic, bool& named) {
    bold = italic = named = false;
    if (s.size() > 7 && s[6] == '+') {
        bool tag = true;
        for (int i = 0; i < 6; ++i) if (s[i] < 'A' || s[i] > 'Z') tag = false;
        if (tag) s = s.substr(7);
    }
    std::string style;
    const size_t cut = s.find_first_of("-,");
    if (cut != std::string::npos) { style = s.substr(cut + 1); s.resize(cut); }
    for (const char* suffix : {"BoldItalic", "BoldOblique", "Italic", "Oblique", "Bold"})
        if (endsWith(s, suffix) && s.size() > std::char_traits<char>::length(suffix) + 2) {
            style = std::string(suffix) + style;
            s.resize(s.size() - std::char_traits<char>::length(suffix));
            break;
        }
    for (const char* suffix : {"PSMT", "MT", "PS"})
        if (endsWith(s, suffix) && s.size() >= std::char_traits<char>::length(suffix) + 4) { s.resize(s.size() - std::char_traits<char>::length(suffix)); break; }
    std::string ls = lower(style);
    if (endsWith(ls, "mt")) ls.resize(ls.size() - 2);
    named = !ls.empty();   // the name says the weight ("Times-Roman", "Arial-BoldMT")
    const bool medi = ls.find("medi") != std::string::npos && ls.find("medium") == std::string::npos;   // URW's "Medi": bold
    if (medi || ls.find("bold") != std::string::npos || ls.find("heavy") != std::string::npos || ls.find("demi") != std::string::npos) bold = true;
    if (ls.find("ital") != std::string::npos || ls.find("obl") != std::string::npos || ls.find("slant") != std::string::npos || ls == "it" ||
        endsWith(ls, "it"))
        italic = true;
    // weights and widths that are families of their own in Office ("Segoe UI Light", "Arial Narrow", "Arial Black")
    std::string extra;
    for (const char* w : {"ExtraLight", "SemiLight", "Light", "Thin", "Medium", "Black", "Condensed", "Narrow"}) {
        const std::string lw = lower(w);
        if (ls.find(lw) != std::string::npos && !(lw == "light" && (ls.find("extralight") != std::string::npos || ls.find("semilight") != std::string::npos))) {
            extra += std::string(" ") + w;
            ls.replace(ls.find(lw), lw.size(), "");
        }
    }
    std::string key;
    for (char c : lower(s)) if (c != ' ' && c != '_' && c != '-') key += c;
    bool placeholder = key.size() < 2 || key.rfind("t3", 0) == 0 || key.rfind("type3", 0) == 0;
    if (!placeholder && key[0] == 'f' && key.size() <= 4) {
        placeholder = true;
        for (size_t i = 1; i < key.size(); ++i) if (!std::isdigit(static_cast<unsigned char>(key[i]))) placeholder = false;
    }
    if (placeholder) return (flags & 1) ? "Courier New" : (flags & 2) ? "Times New Roman" : "Arial";
    for (const Alias& a : kAliases) {
        std::string start;
        for (const char* c = a.start; *c; ++c) if (*c != ' ') start += *c;
        if (key.rfind(start, 0) == 0) {
            named = named || start.rfind("cm", 0) == 0 || start.rfind("lm", 0) == 0 || start.rfind("sf", 0) == 0;   // TeX: in the name
            bold = bold || a.bold;
            italic = italic || a.italic;
            std::string office = a.office;
            if (extra == " Narrow" && office == "Arial") return "Arial Narrow";
            return office == "Times New Roman" || office == "Courier New" || office == "Cambria Math" || office == "Consolas" ? office : office + extra;
        }
    }
    if (s.find(' ') == std::string::npos) {   // "SegoeUI" -> "Segoe UI", "OpenSans" -> "Open Sans"
        std::string o;
        for (size_t i = 0; i < s.size(); ++i) {
            if (i > 0 && std::isupper(static_cast<unsigned char>(s[i])) && std::islower(static_cast<unsigned char>(s[i - 1]))) o += ' ';
            o += s[i];
        }
        s = o;
    }
    return s + extra;
}

struct Glyph {
    std::wstring ch;
    double x0 = 0, x1 = 0, base = 0, size = 0;
    int style = -1;
    FPDF_PAGEOBJECT obj = nullptr;
    bool space = false, brk = false, skip = false;
};

std::wstring codepoint(unsigned u) {
    if (sizeof(wchar_t) == 2 && u > 0xFFFF) {
        u -= 0x10000;
        return {static_cast<wchar_t>(0xD800 + (u >> 10)), static_cast<wchar_t>(0xDC00 + (u & 0x3FF))};
    }
    return std::wstring(1, static_cast<wchar_t>(u));
}

// The page's characters in reading order. Text that cannot be written as level text (set at an angle, mirrored, used
// to cut out other things, or without a known character) stays part of the page's picture: its objects go in `keep`.
std::vector<Glyph> glyphs(Document& d, int page, const Map& m, std::vector<Style>& styles, std::set<FPDF_PAGEOBJECT>& keep) {
    const auto& api = pdfium::api();
    std::vector<Glyph> out;
    FPDF_TEXTPAGE tp = d.text(page);
    if (!tp) return out;
    const int n = api.FPDFText_CountChars(tp);
    for (int i = 0; i < n; ++i) {
        unsigned u = api.FPDFText_GetUnicode(tp, i);
        FPDF_PAGEOBJECT o = api.FPDFText_GetTextObject(tp, i);
        const bool generated = api.FPDFText_IsGenerated(tp, i) == 1;
        Glyph g;
        if (u == '\r' || u == '\n') { g.brk = true; out.push_back(g); continue; }
        if (generated || !o) {
            if (u == ' ') { g.space = true; out.push_back(g); }
            continue;
        }
        const int mode = api.FPDFTextObj_GetTextRenderMode(o);
        if (mode < 0 || mode > 3) { keep.insert(o); continue; }   // clipping text: it shapes what is drawn after it
        if (u == ' ' || u == 0xA0 || u == '\t') { g.space = true; g.obj = o; out.push_back(g); continue; }
        const int first = i;
        if (u == 2) u = 0xAD;   // PDFium's mark for a hyphen that ends a line in the middle of a word
        if (u >= 0xD800 && u < 0xDC00 && i + 1 < n) {
            const unsigned v = api.FPDFText_GetUnicode(tp, i + 1);
            if (v >= 0xDC00 && v < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (v - 0xDC00); ++i; }
        }
        if (u == 0 || u == 0xFFFE || u == 0xFFFF || (u >= 0xD800 && u < 0xE000) || api.FPDFText_HasUnicodeMapError(tp, first) == 1) {
            keep.insert(o);
            continue;
        }
        FS_MATRIX mx{};
        double ox = 0, oy = 0;
        if (!api.FPDFText_GetMatrix(tp, first, &mx) || !api.FPDFText_GetCharOrigin(tp, first, &ox, &oy)) { keep.insert(o); continue; }
        const double xl = std::hypot(mx.a, mx.b), yl = std::hypot(mx.c, mx.d);
        if (xl < 1e-6 || yl < 1e-6) { keep.insert(o); continue; }
        double px, py, ax, ay, bx, by;
        m.to(ox, oy, px, py);
        m.to(ox + mx.a / xl * 20, oy + mx.b / xl * 20, ax, ay);
        m.to(ox + mx.c / yl * 20, oy + mx.d / yl * 20, bx, by);
        const double vx = ax - px, vy = ay - py, ux = bx - px, uy = by - py;   // along the line; up the letters (y grows down)
        if (!(vx > 0 && std::fabs(vy) <= 0.04 * vx && uy < 0 && std::fabs(ux) <= 0.35 * -uy)) { keep.insert(o); continue; }
        g.size = api.FPDFText_GetFontSize(tp, first) * yl;
        FS_RECTF r{};
        if (g.size < 1 || g.size > 3000 || !api.FPDFText_GetLooseCharBox(tp, first, &r)) { keep.insert(o); continue; }
        double x0, y0, x1, y1;
        m.to(r.left, r.top, x0, y0);
        m.to(r.right, r.bottom, x1, y1);
        g.x0 = std::min(x0, x1);
        g.x1 = std::max(x0, x1);
        g.base = py;
        g.ch = codepoint(u);
        g.obj = o;

        char name[256] = "";
        int flags = 0;
        const unsigned long len = api.FPDFText_GetFontInfo(tp, first, name, sizeof name, &flags);
        Style s;
        bool bold = false, italic = false, named = false;
        s.font = family(len > 0 && len <= sizeof name ? std::string(name) : std::string(), flags, bold, italic, named);
        // The weight only when the name does not say it: PDFium works it out from the stem width when the file does
        // not give it, and some files give stems no font has ("Times-Roman" with the stem of a heavy black).
        const int weight = api.FPDFText_GetFontWeight(tp, first);
        s.bold = bold || (!named && ((weight >= 600 && weight <= 950) || (flags & (1 << 18))));
        s.italic = italic || (flags & 64) || ux > 0.12 * -uy;
        unsigned R = 0, G = 0, B = 0, Al = 255;
        if (mode == 1) api.FPDFText_GetStrokeColor(tp, first, &R, &G, &B, &Al);
        else api.FPDFText_GetFillColor(tp, first, &R, &G, &B, &Al);
        s.rgb = ((R & 255) << 16) | ((G & 255) << 8) | (B & 255);
        s.alpha = mode == 3 ? 0 : static_cast<int>(std::lround(std::min(Al, 255u) / 255.0 * 100000));
        auto at = std::find(styles.begin(), styles.end(), s);
        g.style = static_cast<int>(at - styles.begin());
        if (at == styles.end()) styles.push_back(s);
        out.push_back(g);
    }
    for (Glyph& g : out)   // the rest of an object that stays in the picture is not written twice
        if (g.obj && keep.count(g.obj)) { if (g.space) g.obj = nullptr; else g.skip = true; }
    return out;
}

// ---------- lines and text boxes ----------

struct Run { std::wstring text; int style; double size; int shift = 0; };   // shift: raised (+) or lowered (-), in 1/1000 %

struct Seg {   // a stretch of text on one line, with no wide gap in it
    std::vector<Run> runs;
    double x0 = 0, x1 = 0, base = 0, size = 0, first = 0;   // size: most of its letters'; first: the first letter's
    double firstWord = 0;                                   // how wide its first word is
    double natural = 0;                                     // how wide with ordinary spaces (TeX squeezes or stretches them)
    int words = 1;
    wchar_t lead = 0, last = 0;
};

// How wide a letter of an Office font that sets all letters the same width is (em); 0 for others.
double monoWidth(const std::string& font) {
    if (font == "Consolas") return 0.5498;
    if (font == "Courier New" || font == "Lucida Console") return 0.6001;
    return 0;
}

std::vector<Seg> segments(const std::vector<Glyph>& gs, const std::vector<Style>& styles) {
    std::vector<Seg> out;
    Seg cur;
    bool open = false, space = false, wordDone = false;
    double lastX1 = 0, letters = 0;   // letters: how wide the letters are in the fonts PowerPoint uses
    std::map<long, int> sizes;
    auto close = [&] {
        if (open) {
            int best = 0;
            for (auto& kv : sizes) if (kv.second > best) { best = kv.second; cur.size = kv.first / 4.0; }
            if (!wordDone) cur.firstWord = cur.x1 - cur.x0;
            cur.natural = letters + (cur.words - 1) * 0.25 * cur.size;
            out.push_back(cur);
        }
        cur = Seg();
        letters = 0;
        open = space = wordDone = false;
        sizes.clear();
    };
    for (const Glyph& g : gs) {
        if (g.brk) { if (open) space = true; continue; }   // PDFium's line ends: the next letter's place decides
        if (g.skip) continue;
        if (g.space) { if (open) space = true; continue; }
        if (open) {
            const double em = std::max(g.size, cur.first);
            const double gap = g.x0 - lastX1;
            if (std::fabs(g.base - cur.base) > 0.5 * em || gap < -0.6 * em || gap > 1.6 * em) close();
            else if (space || gap > 0.22 * g.size) {
                cur.runs.back().text += L' ';
                if (!wordDone) { cur.firstWord = lastX1 - cur.x0; wordDone = true; }
                ++cur.words;
            }
        }
        if (!open) {
            open = true;
            cur.x0 = g.x0;
            cur.base = g.base;
            cur.first = g.size;
            cur.lead = g.ch[0];
        }
        // Raised or lowered smaller letters (x², H₂O) are written as PowerPoint writes them: the line's size, made
        // smaller by PowerPoint itself, moved up or down by a share of the size.
        int shift = 0;
        double size = g.size;
        const double rise = cur.base - g.base;
        if (g.size < 0.9 * cur.first && (rise > 0.15 * cur.first || rise < -0.08 * cur.first)) {
            shift = static_cast<int>(std::lround(std::clamp(rise / cur.first, -0.6, 0.6) * 100)) * 1000;
            size = cur.first;
        }
        if (cur.runs.empty() || cur.runs.back().style != g.style || std::fabs(cur.runs.back().size - size) > 0.25 || cur.runs.back().shift != shift)
            cur.runs.push_back({L"", g.style, size, shift});
        cur.runs.back().text += g.ch;
        sizes[std::lround(g.size * 4)] += 1;
        const double mono = g.style >= 0 ? monoWidth(styles[g.style].font) : 0;
        letters += mono > 0 ? mono * size * (shift ? 0.66 : 1) : g.x1 - g.x0;
        cur.x1 = std::max(cur.x1, g.x1);
        cur.last = g.ch.back();
        lastX1 = g.x1;
        space = false;
    }
    close();
    return out;
}

struct Block { std::vector<Seg> lines; double x0, x1, size, pitch = 0; };

// Lines below one another, of one size and evenly spaced, that line up on the left, the right or the middle.
std::vector<Block> blocks(const std::vector<Seg>& segs) {
    std::vector<Block> out;
    for (const Seg& s : segs) {
        int best = -1;
        double bestPitch = 1e9;
        for (size_t b = out.size() > 40 ? out.size() - 40 : 0; b < out.size(); ++b) {
            const Block& B = out[b];
            const Seg& L = B.lines.back();
            const double em = B.size;
            if (std::fabs(s.size - em) > 0.12 * em + 0.2) continue;
            const double pitch = s.base - L.base;
            if (pitch < 0.8 * em || pitch > 2.1 * em) continue;
            if (B.pitch > 0 && std::fabs(pitch - B.pitch) > 0.1 * B.pitch + 0.6) continue;
            if (std::min(s.x1, B.x1) - std::max(s.x0, B.x0) <= 0) continue;
            const double tol = 0.7 * em;
            const bool lines = std::fabs(s.x0 - B.x0) <= tol || std::fabs(s.x0 - L.x0) <= tol || std::fabs(s.x1 - B.x1) <= tol ||
                               std::fabs((s.x0 + s.x1) - (B.x0 + B.x1)) / 2 <= tol ||
                               (B.lines.size() == 1 && std::fabs(s.x0 - L.x0) <= 4 * em);   // the first line indented, or hanging
            if (!lines) continue;
            if (pitch < bestPitch) { bestPitch = pitch; best = static_cast<int>(b); }
        }
        if (best < 0) { out.push_back(Block{{s}, s.x0, s.x1, s.size, 0}); continue; }
        Block& B = out[best];
        const double n = static_cast<double>(B.lines.size());
        B.pitch = B.pitch > 0 ? (B.pitch * (n - 1) + bestPitch) / n : bestPitch;
        B.x0 = std::min(B.x0, s.x0);
        B.x1 = std::max(B.x1, s.x1);
        B.lines.push_back(s);
    }
    return out;
}

struct Para { std::vector<Run> runs; double marL = 0, indent = 0; const char* algn = "l"; };
struct Box { double x = 0, y = 0, w = 0, h = 0, spacing = 0, size = 0; bool wrap = false; std::vector<Para> paras; };

bool startsItem(const Seg& s) {   // a bullet or a number starts a paragraph of its own
    static const std::wstring bullets = L"•▪●◦‣⁃■□–—-*➢✓✔";
    if (bullets.find(s.lead) != std::wstring::npos) return true;
    if (s.runs.empty()) return false;
    const std::wstring& t = s.runs[0].text;
    size_t i = 0;
    while (i < t.size() && i < 3 && std::iswdigit(t[i])) ++i;
    return i > 0 && i < t.size() && (t[i] == L'.' || t[i] == L')');
}

void append(Para& p, const Seg& s, bool joinSpace) {
    if (joinSpace && !p.runs.empty()) {
        // The paragraph's lines break where the page breaks them (a line break, so PowerPoint still justifies them):
        // its fonts may set the words a little wider or narrower than the page's, TeX squeezes spaces, and PowerPoint
        // does not hyphenate, so letting it break the lines itself moves words from line to line down the paragraph.
        std::wstring& t = p.runs.back().text;
        while (!t.empty() && t.back() == L' ') t.pop_back();
        if (!t.empty() && t.back() == 0xAD) t.back() = L'-';
        t += L'\n';
    }
    for (const Run& r : s.runs) {
        if (!p.runs.empty() && p.runs.back().style == r.style && std::fabs(p.runs.back().size - r.size) <= 0.25 && p.runs.back().shift == r.shift)
            p.runs.back().text += r.text;
        else p.runs.push_back(r);
    }
}

Box layout(const Block& B) {
    Box box;
    const size_t n = B.lines.size();
    const double em = B.size, tol = 0.7 * em;
    box.size = em;
    box.spacing = n >= 2 ? B.pitch : 1.2 * em;
    box.x = B.x0;
    box.w = B.x1 - B.x0;
    box.y = B.lines[0].base - (box.spacing - kDescent * em);
    box.h = box.spacing * static_cast<double>(n);
    auto ownLines = [&](const char* algn) {
        for (const Seg& s : B.lines) {
            Para p;
            p.algn = algn;
            if (algn[0] == 'l') p.marL = s.x0 - B.x0;
            append(p, s, false);
            box.paras.push_back(std::move(p));
        }
    };
    if (n == 1) { ownLines("l"); return box; }
    // How far the lines are from lining up on the left, the right and the middle: the closest wins (left on a tie).
    size_t leftN = 0;
    double devL = 0, devR = 0, devC = 0;
    const double mid = (B.x0 + B.x1) / 2, exact = 0.15 * em;
    for (const Seg& s : B.lines) {
        if (std::fabs(s.x0 - B.x0) <= tol) ++leftN;
        devL = std::max(devL, std::fabs(s.x0 - B.x0));
        devR = std::max(devR, std::fabs(s.x1 - B.x1));
        devC = std::max(devC, std::fabs((s.x0 + s.x1) / 2 - mid));
    }
    const bool indents = leftN >= 2 && leftN + std::max<size_t>(1, n / 3) >= n;   // left, some lines indented
    if (devL > exact) {
        if (devR <= exact && devR <= devC) { ownLines("r"); return box; }
        if (devC <= exact) { ownLines("ctr"); return box; }
        if (!indents && devL > tol) {
            if (std::min(devR, devC) <= tol) { ownLines(devR <= devC ? "r" : "ctr"); return box; }
            ownLines("l");
            return box;
        }
    }

    // Left aligned: a line joins the one above when that one was full (its next word would not have fitted on it).
    std::vector<std::vector<size_t>> groups;
    for (size_t i = 0; i < n; ++i) {
        const Seg& L = B.lines[i];
        bool join = false;
        if (i > 0 && !groups.empty()) {
            const Seg& P = B.lines[i - 1];
            const Seg& head = B.lines[groups.back()[0]];
            const bool full = P.words >= 4 && P.x1 - P.x0 >= 10 * em && P.x1 >= B.x1 - 1.6 * em && P.x1 + 0.3 * em + L.firstWord > B.x1;
            const bool under = L.x0 <= P.x0 + tol || (groups.back().size() == 1 && startsItem(head) && L.x0 <= head.x0 + 3 * em);
            join = full && under && !startsItem(L) && P.last != L':';
        }
        if (join) groups.back().push_back(i);
        else groups.push_back({i});
    }
    for (const auto& g : groups) {
        Para p;
        const Seg& a = B.lines[g[0]];
        const double cont = g.size() > 1 ? B.lines[g[1]].x0 : a.x0;
        p.marL = std::max(0.0, cont - B.x0);
        p.indent = a.x0 - B.x0 - p.marL;
        bool even = g.size() >= 2;
        for (size_t k = 0; k + 1 < g.size(); ++k) if (B.lines[g[k]].x1 < B.x1 - 0.5 * em) even = false;
        if (even) p.algn = "just";
        for (size_t k = 0; k < g.size(); ++k) append(p, B.lines[g[k]], k > 0);
        if (g.size() > 1) box.wrap = true;
        box.paras.push_back(std::move(p));
    }
    if (box.wrap) {   // as wide as the longest line set with ordinary spaces, and a little room: fonts differ a little
        for (const Seg& s : B.lines) box.w = std::max(box.w, s.natural);
        box.w += 2 + 0.015 * box.w;
    }
    return box;
}

// ---------- the slide ----------

struct Pic { double x, y, w, h; int media; };

struct Page {
    std::string xml;
    std::vector<int> media;   // indexes into the presentation's pictures, in the order of the slide's relationships
    int bg = -1;
};

class Writer {
public:
    Writer(Document& d) : d_(d) {}

    void slideSize(double w, double h) { W_ = w; H_ = h; }

    Page page(int p, Result& r) {
        Page out;
        const PageSize& ps = d_.pageSize(p);
        const double s = std::min(W_ / ps.w, H_ / ps.h);
        const double ox = (W_ - ps.w * s) / 2, oy = (H_ - ps.h * s) / 2;
        FPDF_PAGE pg = d_.page(p);
        std::vector<Pic> pics;
        std::vector<Box> boxes;
        if (pg) {
            const auto& api = pdfium::api();
            std::vector<Leaf> leaves;
            const int count = api.FPDFPage_CountObjects(pg);
            for (int i = 0; i < count; ++i) if (FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i)) collect(o, leaves, 0);
            Map m{pg, static_cast<int>(std::lround(ps.w * Map::kS)), static_cast<int>(std::lround(ps.h * Map::kS))};
            std::set<FPDF_PAGEOBJECT> keep;
            const std::vector<Glyph> gs = glyphs(d_, p, m, styles_, keep);
            for (const Block& b : blocks(segments(gs, styles_))) boxes.push_back(layout(b));
            std::set<FPDF_PAGEOBJECT> written;
            for (const Glyph& g : gs) if (g.obj && !g.skip && !g.space) written.insert(g.obj);

            Shown shown(leaves);
            std::vector<char> bg(leaves.size(), 1);
            for (size_t i = 0; i < leaves.size(); ++i)
                if (leaves[i].type == FPDF_PAGEOBJ_TEXT && written.count(leaves[i].obj)) bg[i] = 0;
            pictures(p, leaves, shown, bg, pics);
            shown.set(bg);
            // the background: everything else, as the slide shows it
            const double kb = 150.0 / 72;
            const int bw = static_cast<int>(std::ceil(W_ * kb)), bh = static_cast<int>(std::ceil(H_ * kb));
            const double fit = std::min(1.0, std::sqrt(12000000.0 / (static_cast<double>(bw) * bh)));
            Canvas c;
            if (draw(d_, p, s * kb * fit, static_cast<int>(std::lround(ox * kb * fit)), static_cast<int>(std::lround(oy * kb * fit)),
                     static_cast<int>(bw * fit), static_cast<int>(bh * fit), true, true, c)) {
                bool blank = true;
                for (size_t i = 0; i < c.px.size() && blank; ++i) if (c.px[i] != 255) blank = false;
                Media md;
                if (!blank && encode(c, false, md)) { out.bg = static_cast<int>(media_.size()); media_.push_back(std::move(md)); }
            }
        }

        std::string tree;
        int id = 2, rel = 2;
        if (out.bg >= 0) out.media.push_back(out.bg);
        const int bgRel = out.bg >= 0 ? rel++ : 0;
        for (const Pic& pic : pics) {
            out.media.push_back(pic.media);
            tree += "<p:pic><p:nvPicPr><p:cNvPr id=\"" + num(id) + "\" name=\"Picture " + num(id - 1) + "\"/><p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr><p:nvPr/></p:nvPicPr>"
                    "<p:blipFill><a:blip r:embed=\"rId" + num(rel) + "\"/><a:stretch><a:fillRect/></a:stretch></p:blipFill>"
                    "<p:spPr><a:xfrm><a:off x=\"" + num(emu(ox + pic.x * s)) + "\" y=\"" + num(emu(oy + pic.y * s)) + "\"/><a:ext cx=\"" +
                    num(std::max(1LL, emu(pic.w * s))) + "\" cy=\"" + num(std::max(1LL, emu(pic.h * s))) + "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr></p:pic>";
            ++id; ++rel;
            ++r.pictures;
        }
        for (const Box& b : boxes) {
            tree += textBox(b, id, s, ox, oy);
            ++id;
            ++r.textBoxes;
        }
        out.xml = std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><p:sld ") + kNs + "><p:cSld>";
        if (bgRel)
            out.xml += "<p:bg><p:bgPr><a:blipFill dpi=\"0\" rotWithShape=\"1\"><a:blip r:embed=\"rId" + num(bgRel) +
                       "\"/><a:srcRect/><a:stretch><a:fillRect/></a:stretch></a:blipFill><a:effectLst/></p:bgPr></p:bg>";
        out.xml += "<p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/>"
                   "<a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>" + tree +
                   "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sld>";
        return out;
    }

    const std::vector<Media>& media() const { return media_; }

    static constexpr const char* kNs = "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
                                       "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
                                       "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"";

private:
    // The page's pictures that nothing else is drawn over, from the top one down: each becomes a picture of its own,
    // drawn with its mask and cut-outs, at the resolution it has in the file (96 to 300 dpi).
    void pictures(int p, const std::vector<Leaf>& leaves, Shown& shown, std::vector<char>& bg, std::vector<Pic>& pics) {
        const auto& api = pdfium::api();
        const PageSize& ps = d_.pageSize(p);
        const double k0 = 0.5;
        const int lw = static_cast<int>(std::ceil(ps.w * k0)) + 1, lh = static_cast<int>(std::ceil(ps.h * k0)) + 1;
        for (int i = static_cast<int>(leaves.size()) - 1; i >= 0 && pics.size() < 60; --i) {
            if (leaves[i].type != FPDF_PAGEOBJ_IMAGE || !shown.was(i)) continue;
            std::vector<char> only(leaves.size(), 0);
            only[i] = 1;
            shown.set(only);
            Canvas a;
            if (!draw(d_, p, k0, 0, 0, lw, lh, false, false, a)) continue;
            int x0 = lw, y0 = lh, x1 = -1, y1 = -1;
            for (int y = 0; y < lh; ++y)
                for (int x = 0; x < lw; ++x)
                    if (a.px[(static_cast<size_t>(y) * lw + x) * 4 + 3] > 8) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); }
            if (x1 < 0 || (x1 - x0 + 1) / k0 < 8 || (y1 - y0 + 1) / k0 < 8) continue;   // not seen, or tiny: part of the background
            std::vector<char> above(leaves.size(), 0);
            for (size_t j = static_cast<size_t>(i) + 1; j < leaves.size(); ++j) above[j] = bg[j];
            shown.set(above);
            Canvas c;
            if (!draw(d_, p, k0, 0, 0, lw, lh, false, true, c)) continue;
            bool covered = false;
            for (int y = y0; y <= y1 && !covered; ++y)
                for (int x = x0; x <= x1 && !covered; ++x) {
                    const size_t at = (static_cast<size_t>(y) * lw + x) * 4 + 3;
                    if (a.px[at] > 8 && c.px[at] > 8) covered = true;
                }
            if (covered) continue;
            // the picture itself
            const double X0 = std::max(0.0, (x0 - 1) / k0), Y0 = std::max(0.0, (y0 - 1) / k0);
            const double X1 = std::min<double>(ps.w, (x1 + 2) / k0), Y1 = std::min<double>(ps.h, (y1 + 2) / k0);
            unsigned iw = 0, ih = 0;
            double dpi = 150;
            if (api.FPDFImageObj_GetImagePixelSize(leaves[i].obj, &iw, &ih) && iw && ih)
                dpi = std::max(iw / ((x1 - x0 + 1) / k0 / 72), ih / ((y1 - y0 + 1) / k0 / 72));
            dpi = std::clamp(dpi, 96.0, 300.0);
            double k = dpi / 72;
            if ((X1 - X0) * k * (Y1 - Y0) * k > 16000000.0) k = std::sqrt(16000000.0 / ((X1 - X0) * (Y1 - Y0)));
            shown.set(only);
            Canvas hi;
            const int hx = static_cast<int>(std::floor(X0 * k)), hy = static_cast<int>(std::floor(Y0 * k));
            if (!draw(d_, p, k, -hx, -hy, static_cast<int>(std::ceil(X1 * k)) - hx, static_cast<int>(std::ceil(Y1 * k)) - hy, false, false, hi)) continue;
            int tx0 = hi.w, ty0 = hi.h, tx1 = -1, ty1 = -1;
            bool alpha = false;
            for (int y = 0; y < hi.h; ++y)
                for (int x = 0; x < hi.w; ++x) {
                    const unsigned char al = hi.px[(static_cast<size_t>(y) * hi.w + x) * 4 + 3];
                    if (al) { tx0 = std::min(tx0, x); ty0 = std::min(ty0, y); tx1 = std::max(tx1, x); ty1 = std::max(ty1, y); }
                }
            if (tx1 < 0) continue;
            Canvas crop;
            crop.w = tx1 - tx0 + 1;
            crop.h = ty1 - ty0 + 1;
            crop.px.resize(static_cast<size_t>(crop.w) * crop.h * 4);
            for (int y = 0; y < crop.h; ++y) {
                const unsigned char* from = &hi.px[(static_cast<size_t>(y + ty0) * hi.w + tx0) * 4];
                std::copy(from, from + static_cast<size_t>(crop.w) * 4, &crop.px[static_cast<size_t>(y) * crop.w * 4]);
            }
            for (size_t q = 3; q < crop.px.size() && !alpha; q += 4) if (crop.px[q] < 250) alpha = true;
            Media md;
            if (!encode(crop, alpha, md)) continue;
            pics.insert(pics.begin(), Pic{(hx + tx0) / k, (hy + ty0) / k, crop.w / k, crop.h / k, static_cast<int>(media_.size())});
            media_.push_back(std::move(md));
            bg[i] = 0;
        }
    }

    std::string runXml(const Run& r, double s) {
        const Style& st = styles_[r.style];
        const long long sz = std::clamp<long long>(std::llround(r.size * s * 100), 100, 400000);
        char rgb[8];
        std::snprintf(rgb, sizeof rgb, "%06X", st.rgb);
        std::string x = "<a:r><a:rPr lang=\"en-US\" sz=\"" + num(sz) + "\"" + (st.bold ? " b=\"1\"" : " b=\"0\"") + (st.italic ? " i=\"1\"" : " i=\"0\"");
        if (r.shift) x += " baseline=\"" + num(r.shift) + "\"";
        x += " dirty=\"0\"><a:solidFill><a:srgbClr val=\"" + std::string(rgb) + "\"";
        x += st.alpha < 100000 ? "><a:alpha val=\"" + num(st.alpha) + "\"/></a:srgbClr>" : "/>";
        x += "</a:solidFill><a:latin typeface=\"" + escA(st.font) + "\"/><a:cs typeface=\"" + escA(st.font) + "\"/></a:rPr>";
        std::wstring text = r.text;
        std::replace(text.begin(), text.end(), static_cast<wchar_t>(0xAD), L'-');
        std::string out;
        size_t from = 0;
        for (;;) {   // a line break inside a paragraph: <a:br/> between two runs
            const size_t nl = text.find(L'\n', from);
            out += x + "<a:t>" + esc(text.substr(from, nl == std::wstring::npos ? std::wstring::npos : nl - from)) + "</a:t></a:r>";
            if (nl == std::wstring::npos) break;
            out += "<a:br><a:rPr lang=\"en-US\" sz=\"" + num(sz) + "\" dirty=\"0\"/></a:br>";
            from = nl + 1;
        }
        return out;
    }

    std::string textBox(const Box& b, int id, double s, double ox, double oy) {
        std::string x = "<p:sp><p:nvSpPr><p:cNvPr id=\"" + num(id) + "\" name=\"Text " + num(id - 1) + "\"/><p:cNvSpPr txBox=\"1\"/><p:nvPr/></p:nvSpPr>"
                        "<p:spPr><a:xfrm><a:off x=\"" + num(emu(ox + b.x * s)) + "\" y=\"" + num(emu(oy + b.y * s)) + "\"/><a:ext cx=\"" +
                        num(std::max(1LL, emu(b.w * s))) + "\" cy=\"" + num(std::max(1LL, emu(b.h * s))) + "\"/></a:xfrm>"
                        "<a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/></p:spPr><p:txBody><a:bodyPr wrap=\"" +
                        std::string(b.wrap ? "square" : "none") + "\" lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\" rtlCol=\"0\" anchor=\"t\"><a:noAutofit/></a:bodyPr><a:lstStyle/>";
        const long long spacing = std::clamp<long long>(std::llround(b.spacing * s * 100), 0, 158400);
        for (const Para& p : b.paras) {
            x += "<a:p><a:pPr";
            const long long marL = std::clamp<long long>(emu(p.marL * s), 0, 51206400), indent = std::clamp<long long>(emu(p.indent * s), -51206400, 51206400);
            // (always both: an app may otherwise carry the paragraph before's into this one, as LibreOffice does)
            x += " marL=\"" + num(marL) + "\" indent=\"" + num(indent) + "\"";
            x += std::string(" algn=\"") + p.algn + "\"><a:lnSpc><a:spcPts val=\"" + num(spacing) + "\"/></a:lnSpc><a:spcBef><a:spcPts val=\"0\"/></a:spcBef>"
                 "<a:spcAft><a:spcPts val=\"0\"/></a:spcAft><a:buNone/></a:pPr>";
            for (const Run& r : p.runs) x += runXml(r, s);
            if (!p.runs.empty()) {
                const Run& last = p.runs.back();
                x += "<a:endParaRPr lang=\"en-US\" sz=\"" + num(std::clamp<long long>(std::llround(last.size * s * 100), 100, 400000)) + "\" dirty=\"0\"><a:latin typeface=\"" +
                     escA(styles_[last.style].font) + "\"/></a:endParaRPr>";
            }
            x += "</a:p>";
        }
        return x + "</p:txBody></p:sp>";
    }

    Document& d_;
    double W_ = 720, H_ = 540;
    std::vector<Style> styles_;
    std::vector<Media> media_;
};

const char* kTheme =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"Office Theme\">"
    "<a:themeElements><a:clrScheme name=\"Office\"><a:dk1><a:sysClr val=\"windowText\" lastClr=\"000000\"/></a:dk1><a:lt1><a:sysClr val=\"window\" lastClr=\"FFFFFF\"/></a:lt1>"
    "<a:dk2><a:srgbClr val=\"44546A\"/></a:dk2><a:lt2><a:srgbClr val=\"E7E6E6\"/></a:lt2><a:accent1><a:srgbClr val=\"4472C4\"/></a:accent1><a:accent2><a:srgbClr val=\"ED7D31\"/></a:accent2>"
    "<a:accent3><a:srgbClr val=\"A5A5A5\"/></a:accent3><a:accent4><a:srgbClr val=\"FFC000\"/></a:accent4><a:accent5><a:srgbClr val=\"5B9BD5\"/></a:accent5><a:accent6><a:srgbClr val=\"70AD47\"/></a:accent6>"
    "<a:hlink><a:srgbClr val=\"0563C1\"/></a:hlink><a:folHlink><a:srgbClr val=\"954F72\"/></a:folHlink></a:clrScheme>"
    "<a:fontScheme name=\"Office\"><a:majorFont><a:latin typeface=\"Calibri Light\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:majorFont>"
    "<a:minorFont><a:latin typeface=\"Calibri\"/><a:ea typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont></a:fontScheme>"
    "<a:fmtScheme name=\"Office\"><a:fillStyleLst><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>"
    "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:fillStyleLst><a:lnStyleLst><a:ln w=\"6350\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln>"
    "<a:ln w=\"12700\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln><a:ln w=\"19050\"><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:ln></a:lnStyleLst>"
    "<a:effectStyleLst><a:effectStyle><a:effectLst/></a:effectStyle><a:effectStyle><a:effectLst/></a:effectStyle><a:effectStyle><a:effectLst/></a:effectStyle></a:effectStyleLst>"
    "<a:bgFillStyleLst><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill><a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill></a:bgFillStyleLst>"
    "</a:fmtScheme></a:themeElements><a:objectDefaults/><a:extraClrSchemeLst/></a:theme>";

std::string rels(const std::string& body) {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" + body + "</Relationships>";
}

std::string rel(int id, const char* type, const std::string& target) {
    return "<Relationship Id=\"rId" + num(id) + "\" Type=\"http://schemas.openxmlformats.org/" + type + "\" Target=\"" + target + "\"/>";
}

} // namespace

std::string write(Document& d, const std::vector<int>& pages, Result& r) {
    r = Result();
    if (pages.empty()) { r.error = L"There are no pages to make slides of."; return {}; }
    // The slides are the shape of the first page (PowerPoint allows 1 to 56 inches a side); other pages fit inside.
    const PageSize& first = d.pageSize(pages[0]);
    double W = std::max(1.0f, first.w), H = std::max(1.0f, first.h);
    double scale = std::min(1.0, 4032.0 / std::max(W, H));
    if (std::min(W, H) * scale < 72) scale = std::min(72.0 / std::min(W, H), 4032.0 / std::max(W, H));
    W *= scale;
    H *= scale;

    Writer w(d);
    w.slideSize(W, H);
    std::vector<Page> slides;
    for (int p : pages) {
        if (p < 0 || p >= d.pageCount()) continue;
        slides.push_back(w.page(p, r));
    }
    if (slides.empty()) { r.error = L"There are no pages to make slides of."; return {}; }
    r.slides = static_cast<int>(slides.size());

    const char* ns = Writer::kNs;
    const auto& media = w.media();
    zipwrite::Zip z;
    std::string types = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                        "<Default Extension=\"png\" ContentType=\"image/png\"/><Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>"
                        "<Override PartName=\"/ppt/presentation.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.presentation.main+xml\"/>"
                        "<Override PartName=\"/ppt/slideMasters/slideMaster1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slideMaster+xml\"/>"
                        "<Override PartName=\"/ppt/slideLayouts/slideLayout1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slideLayout+xml\"/>"
                        "<Override PartName=\"/ppt/theme/theme1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.theme+xml\"/>"
                        "<Override PartName=\"/ppt/presProps.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.presProps+xml\"/>"
                        "<Override PartName=\"/ppt/viewProps.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.viewProps+xml\"/>"
                        "<Override PartName=\"/ppt/tableStyles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.tableStyles+xml\"/>"
                        "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
                        "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>";
    for (size_t i = 0; i < slides.size(); ++i)
        types += "<Override PartName=\"/ppt/slides/slide" + num(static_cast<long long>(i + 1)) + ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.presentationml.slide+xml\"/>";
    z.add("[Content_Types].xml", types + "</Types>");
    z.add("_rels/.rels", rels(rel(1, "officeDocument/2006/relationships/officeDocument", "ppt/presentation.xml") +
                              rel(2, "package/2006/relationships/metadata/core-properties", "docProps/core.xml") +
                              rel(3, "officeDocument/2006/relationships/extended-properties", "docProps/app.xml")));
    std::wstring title = d.title();
    const size_t dot = title.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) title.resize(dot);
    z.add("docProps/core.xml", "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" "
                               "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:dcterms=\"http://purl.org/dc/terms/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">"
                               "<dc:title>" + esc(title) + "</dc:title><dc:creator>Feather PDF</dc:creator></cp:coreProperties>");
    z.add("docProps/app.xml", "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\">"
                              "<Application>Feather PDF</Application><Slides>" + num(r.slides) + "</Slides></Properties>");

    std::string presRels = rel(1, "officeDocument/2006/relationships/slideMaster", "slideMasters/slideMaster1.xml") +
                           rel(2, "officeDocument/2006/relationships/theme", "theme/theme1.xml") +
                           rel(3, "officeDocument/2006/relationships/presProps", "presProps.xml") +
                           rel(4, "officeDocument/2006/relationships/viewProps", "viewProps.xml") +
                           rel(5, "officeDocument/2006/relationships/tableStyles", "tableStyles.xml");
    std::string ids;
    for (size_t i = 0; i < slides.size(); ++i) {
        presRels += rel(static_cast<int>(i) + 6, "officeDocument/2006/relationships/slide", "slides/slide" + num(static_cast<long long>(i + 1)) + ".xml");
        ids += "<p:sldId id=\"" + num(static_cast<long long>(256 + i)) + "\" r:id=\"rId" + num(static_cast<long long>(i + 6)) + "\"/>";
    }
    z.add("ppt/_rels/presentation.xml.rels", rels(presRels));
    z.add("ppt/presentation.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><p:presentation ") + ns + " saveSubsetFonts=\"1\">"
                                  "<p:sldMasterIdLst><p:sldMasterId id=\"2147483648\" r:id=\"rId1\"/></p:sldMasterIdLst><p:sldIdLst>" + ids + "</p:sldIdLst>"
                                  "<p:sldSz cx=\"" + num(emu(W)) + "\" cy=\"" + num(emu(H)) + "\"/><p:notesSz cx=\"6858000\" cy=\"9144000\"/></p:presentation>");
    z.add("ppt/presProps.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><p:presentationPr ") + ns + "/>");
    z.add("ppt/viewProps.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><p:viewPr ") + ns + "><p:gridSpacing cx=\"76200\" cy=\"76200\"/></p:viewPr>");
    z.add("ppt/tableStyles.xml", "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><a:tblStyleLst xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" def=\"{5C22544A-7EE6-4342-B048-85BDC9FD1C3A}\"/>");
    z.add("ppt/theme/theme1.xml", kTheme);
    const std::string emptyTree = "<p:spTree><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/>"
                                  "<a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr></p:spTree>";
    const std::string level = "<a:lvl1pPr><a:defRPr sz=\"1800\"><a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill><a:latin typeface=\"+mn-lt\"/><a:ea typeface=\"+mn-ea\"/><a:cs typeface=\"+mn-cs\"/></a:defRPr></a:lvl1pPr>";
    z.add("ppt/slideMasters/slideMaster1.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><p:sldMaster ") + ns + "><p:cSld>"
                                               "<p:bg><p:bgRef idx=\"1001\"><a:schemeClr val=\"bg1\"/></p:bgRef></p:bg>" + emptyTree + "</p:cSld>"
                                               "<p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" "
                                               "accent5=\"accent5\" accent6=\"accent6\" hlink=\"hlink\" folHlink=\"folHlink\"/>"
                                               "<p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" r:id=\"rId1\"/></p:sldLayoutIdLst>"
                                               "<p:txStyles><p:titleStyle>" + level + "</p:titleStyle><p:bodyStyle>" + level + "</p:bodyStyle><p:otherStyle>" + level + "</p:otherStyle></p:txStyles></p:sldMaster>");
    z.add("ppt/slideMasters/_rels/slideMaster1.xml.rels", rels(rel(1, "officeDocument/2006/relationships/slideLayout", "../slideLayouts/slideLayout1.xml") +
                                                               rel(2, "officeDocument/2006/relationships/theme", "../theme/theme1.xml")));
    z.add("ppt/slideLayouts/slideLayout1.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><p:sldLayout ") + ns + " type=\"blank\" preserve=\"1\">"
                                               "<p:cSld name=\"Blank\">" + emptyTree + "</p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>");
    z.add("ppt/slideLayouts/_rels/slideLayout1.xml.rels", rels(rel(1, "officeDocument/2006/relationships/slideMaster", "../slideMasters/slideMaster1.xml")));
    for (size_t i = 0; i < slides.size(); ++i) {
        const std::string name = "slide" + num(static_cast<long long>(i + 1)) + ".xml";
        z.add("ppt/slides/" + name, slides[i].xml);
        std::string sr = rel(1, "officeDocument/2006/relationships/slideLayout", "../slideLayouts/slideLayout1.xml");
        for (size_t k = 0; k < slides[i].media.size(); ++k) {
            const int m = slides[i].media[k];
            sr += rel(static_cast<int>(k) + 2, "officeDocument/2006/relationships/image", "../media/image" + num(m + 1) + "." + media[m].ext);
        }
        z.add("ppt/slides/_rels/" + name + ".rels", rels(sr));
    }
    for (size_t m = 0; m < media.size(); ++m) z.add("ppt/media/image" + num(static_cast<long long>(m + 1)) + "." + media[m].ext, media[m].data);
    return z.finish();
}

} // namespace slides
