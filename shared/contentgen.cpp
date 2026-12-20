#include "contentgen.hpp"
#include "document.hpp"
#include "platform.hpp"
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace contentgen {
namespace {

struct Letter { wchar_t ch; double x, y; };

struct Style {   // one text object's way of drawing letters
    FPDF_FONT font;
    float size;
    FS_MATRIX m;
    bool operator<(const Style& o) const {
        return std::tie(font, size, m.a, m.b, m.c, m.d) < std::tie(o.font, o.size, o.m.a, o.m.b, o.m.c, o.m.d);
    }
};

FPDF_PAGEOBJECT make(FPDF_DOCUMENT doc, const Style& s, const std::wstring& text, double e, double f) {
    const auto& api = pdfium::api();
    FPDF_PAGEOBJECT o = api.FPDFPageObj_CreateTextObj(doc, s.font, s.size);
    if (!o) return nullptr;
    std::vector<unsigned short> w(text.begin(), text.end());
    w.push_back(0);
    if (!api.FPDFText_SetText(o, w.data())) { api.FPDFPageObj_Destroy(o); return nullptr; }
    const FS_MATRIX m{s.m.a, s.m.b, s.m.c, s.m.d, static_cast<float>(e), static_cast<float>(f)};
    api.FPDFPageObj_SetMatrix(o, &m);
    return o;
}

// How far `text` reaches along the line from its origin (to the right edge of the last letter's box); -1 when unknown.
double reach(FPDF_DOCUMENT doc, const Style& s, const std::wstring& text) {
    FPDF_PAGEOBJECT o = make(doc, s, text, 0, 0);
    if (!o) return -1;
    float l, b, r, t;
    double w = -1;
    if (pdfium::api().FPDFPageObj_GetBounds(o, &l, &b, &r, &t)) {
        const double n = std::hypot(s.m.a, s.m.b), ux = n > 0 ? s.m.a / n : 1, uy = n > 0 ? s.m.b / n : 0;
        w = std::max({l * ux + b * uy, r * ux + b * uy, l * ux + t * uy, r * ux + t * uy});
    }
    pdfium::api().FPDFPageObj_Destroy(o);
    return w;
}

// A text object kept whole although PDFium would leave out its letter and word spacing (Tc, Tw) when it writes it. PDFium
// writes each letter's position as kerning (numbers in a TJ array), less the spacing it still holds for the object; set
// to the positions with that spacing added on top, the kerning it writes puts every letter where it is drawn now.
struct Positioned {
    FPDF_PAGEOBJECT obj;
    std::vector<float> shown, written;   // each letter after the first: its offset from the first along the line (text space)
    std::wstring text;                   // its letters, and where the first is drawn: to find it in a written copy
    double x0, y0;
};

// Splits one text object if it needs it, or (with `positioned`) keeps it whole, adding it there with the positions that
// write its spacing back: the text then stays one object, as it reads. Returns false when the page's objects are unchanged.
bool split(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_PAGEOBJECT obj, const std::vector<Letter>& letters,
           std::map<std::pair<Style, std::wstring>, double>& advances, bool plainText, std::vector<Positioned>* positioned) {
    const auto& api = pdfium::api();
    Style s{api.FPDFTextObj_GetFont(obj), 0, {1, 0, 0, 1, 0, 0}};
    if (!s.font || !api.FPDFTextObj_GetFontSize(obj, &s.size) || !api.FPDFPageObj_GetMatrix(obj, &s.m)) return false;
    const bool clipped = [&] { FPDF_CLIPPATH cp = api.FPDFPageObj_GetClipPath(obj); return cp && api.FPDFClipPath_CountPaths(cp) > 0; }();
    if (clipped && !positioned) return false;   // pieces would each need the clip
    const double un = std::hypot(s.m.a, s.m.b), vn = std::hypot(s.m.c, s.m.d);
    if (un < 1e-6 || vn < 1e-6) return false;
    const double ux = s.m.a / un, uy = s.m.b / un;
    wchar_t probe = 0;
    for (const auto& l : letters) if (l.ch > L' ') { probe = l.ch; break; }
    if (!probe) return false;
    auto advance = [&](wchar_t ch) {   // where the next letter starts, from this letter's origin
        auto key = std::make_pair(s, std::wstring(1, ch));
        auto it = advances.find(key);
        if (it != advances.end()) return it->second;
        const std::wstring p(1, probe);
        const double a = reach(doc, s, ch == L' ' ? p + L" " + p : std::wstring(2, ch));
        const double b = reach(doc, s, ch == L' ' ? p + p : std::wstring(1, ch));
        const double adv = a >= 0 && b >= 0 ? a - b : -1;
        advances[key] = adv;
        return adv;
    };
    const double tol = 0.05;   // points
    // How far each letter is from where its predecessor's advance puts it. Kerning (numbers in a TJ array) is written
    // again by PDFium and needs nothing; word spacing (after spaces) and letter spacing (after every letter) are lost.
    std::vector<double> dev(letters.size(), 0);
    std::vector<double> afterSpace, afterLetter;
    for (size_t k = 1; k < letters.size(); ++k) {
        const double adv = advance(letters[k - 1].ch);
        if (adv < 0) return false;
        const double dx = letters[k].x - letters[k - 1].x, dy = letters[k].y - letters[k - 1].y;
        const double along = dx * ux + dy * uy, across = dy * ux - dx * uy;   // (square to the line: slanted text too)
        if (std::fabs(along) < 1e-3 && letters[k - 1].ch > L' ') return false;   // two letters drawn by one glyph (a ligature)
        dev[k] = std::fabs(across) > tol ? 1e9 : along - adv;
        (letters[k - 1].ch == L' ' ? afterSpace : afterLetter).push_back(dev[k]);
    }
    auto median = [](std::vector<double> v) { if (v.empty()) return 0.0; std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; };
    const double letterSpacing = median(afterLetter), wordSpacing = median(afterSpace) - letterSpacing;
    // small spacing adds up along a line: what matters is how far the last letter would move
    const double drift = std::fabs(letterSpacing) * static_cast<double>(afterLetter.size() + afterSpace.size()) +
                         std::fabs(wordSpacing) * static_cast<double>(afterSpace.size());
    bool kerned = false;
    for (double d : dev) if (std::fabs(d) > 0.003) kerned = true;
    // nothing that would be lost (text kept whole: nothing to set where it is)
    if ((plainText || positioned) ? !kerned : drift <= tol) return false;
    // the object's place in the page, so the pieces are drawn at the same depth
    const int n = api.FPDFPage_CountObjects(page);
    int index = -1;
    for (int i = 0; i < n; ++i) if (api.FPDFPage_GetObject(page, i) == obj) { index = i; break; }
    if (index < 0) return false;   // inside a form object: not written again, nothing to do
    if (positioned && !plainText) {
        // kept whole where every letter is on the line: its letters are set where they are now (nothing moves), and the
        // positions that write them there are measured once the page is written (measure())
        bool level = letters.size() >= 2;
        for (double d : dev) if (std::fabs(d) > 1e8) level = false;   // a letter above or below the line
        if (level) {
            Positioned p{obj, {}, {}, {}, letters[0].x, letters[0].y};
            for (size_t k = 1; k < letters.size(); ++k) {
                const double along = (letters[k].x - letters[0].x) * ux + (letters[k].y - letters[0].y) * uy;
                p.shown.push_back(static_cast<float>(along / un));   // in text space: along the matrix's x axis
            }
            for (const auto& l : letters) p.text += l.ch;
            p.written = p.shown;
            // refused when the letters read are not one for each of the object's codes (a code read as two, or none)
            if (api.FPDFText_SetPositions(obj, p.shown.data(), p.shown.size())) {
                positioned->push_back(std::move(p));
                return false;
            }
        }
        if (clipped || drift <= tol) return false;
    }
    // a new piece wherever a letter is not where a plain string would put it (also at kerning, as pieces have none);
    // letter positions are exact to far better than this
    const double eps = 0.003;
    std::vector<size_t> starts{0};
    for (size_t k = 1; k < letters.size(); ++k) if (std::fabs(dev[k]) > eps) starts.push_back(k);
    // a piece of spaces only draws nothing (and reads as empty text): it stays with the piece before it
    for (size_t si = starts.size(); si-- > 1;) {
        const size_t a = starts[si], b = si + 1 < starts.size() ? starts[si + 1] : letters.size();
        bool blank = true;
        for (size_t k = a; k < b && blank; ++k) blank = letters[k].ch == L' ';
        if (blank) starts.erase(starts.begin() + static_cast<std::ptrdiff_t>(si));
    }
    unsigned fr = 0, fg = 0, fb = 0, fa = 255, sr = 0, sg = 0, sb = 0, sa = 255;
    api.FPDFPageObj_GetFillColor(obj, &fr, &fg, &fb, &fa);
    const bool hasStroke = api.FPDFPageObj_GetStrokeColor(obj, &sr, &sg, &sb, &sa) != 0;
    float sw = 0;
    const bool hasWidth = api.FPDFPageObj_GetStrokeWidth(obj, &sw) != 0;
    const int mode = static_cast<int>(api.FPDFTextObj_GetTextRenderMode(obj));
    std::vector<FPDF_PAGEOBJECT> pieces;
    for (size_t si = 0; si < starts.size(); ++si) {
        const size_t a = starts[si], b = si + 1 < starts.size() ? starts[si + 1] : letters.size();
        std::wstring text;
        for (size_t k = a; k < b; ++k) text += letters[k].ch;
        FPDF_PAGEOBJECT o = make(doc, s, text, letters[a].x, letters[a].y);
        if (!o) { for (auto p : pieces) api.FPDFPageObj_Destroy(p); return false; }
        api.FPDFPageObj_SetFillColor(o, fr, fg, fb, fa);
        if (hasStroke) api.FPDFPageObj_SetStrokeColor(o, sr, sg, sb, sa);
        if (hasWidth) api.FPDFPageObj_SetStrokeWidth(o, sw);
        if (mode >= 0) api.FPDFTextObj_SetTextRenderMode(o, static_cast<FPDF_TEXT_RENDERMODE>(mode));
        pieces.push_back(o);
    }
    for (size_t i = 0; i < pieces.size(); ++i) api.FPDFPage_InsertObjectAtIndex(page, pieces[i], static_cast<size_t>(index) + i);
    if (api.FPDFPage_RemoveObject(page, obj)) api.FPDFPageObj_Destroy(obj);
    return true;
}

} // namespace

namespace {

// The letters of each text object, in order, where they are drawn now. Objects with a letter that cannot be read safely
// (no Unicode value, or none PDFium is sure of; no position) are `unsafe`.
void readLetters(FPDF_TEXTPAGE tp, std::vector<FPDF_PAGEOBJECT>& order, std::map<FPDF_PAGEOBJECT, std::vector<Letter>>& letters,
                 std::map<FPDF_PAGEOBJECT, bool>& unsafe) {
    const auto& api = pdfium::api();
    const int n = api.FPDFText_CountChars(tp);
    for (int i = 0; i < n; ++i) {
        if (api.FPDFText_IsGenerated(tp, i) == 1) continue;   // a space or line break PDFium adds between objects
        FPDF_PAGEOBJECT o = api.FPDFText_GetTextObject(tp, i);
        if (!o) continue;
        const unsigned ch = api.FPDFText_GetUnicode(tp, i);
        double x = 0, y = 0;
        if (!letters.count(o)) order.push_back(o);
        auto& v = letters[o];
        if (ch == 0 || ch > 0xFFFF || (ch >= 0xD800 && ch <= 0xDFFF) || api.FPDFText_HasUnicodeMapError(tp, i) == 1 ||
            !api.FPDFText_GetCharOrigin(tp, i, &x, &y)) { unsafe[o] = true; continue; }
        if (ch == L'\r' || ch == L'\n') continue;
        v.push_back({static_cast<wchar_t>(ch), x, y});
    }
}

// The splitting of the page's text; with `positioned`, objects that can be are kept whole and added there instead (but
// not those in `refused`: kept whole, they did not write back as they are drawn).
bool spacingPass(FPDF_DOCUMENT doc, FPDF_PAGE page, bool plainText, std::vector<Positioned>* positioned,
                 const std::set<FPDF_PAGEOBJECT>& refused = {}) {
    const auto& api = pdfium::api();
    bool changed = false;
    if (FPDF_TEXTPAGE tp = doc && page ? api.FPDFText_LoadPage(page) : nullptr) {
        std::vector<FPDF_PAGEOBJECT> order;
        std::map<FPDF_PAGEOBJECT, std::vector<Letter>> letters;
        std::map<FPDF_PAGEOBJECT, bool> unsafe;
        readLetters(tp, order, letters, unsafe);
        std::map<std::pair<Style, std::wstring>, double> advances;
        for (FPDF_PAGEOBJECT o : order) {
            const auto& v = letters[o];
            if (unsafe[o] || v.empty()) continue;
            // every letter of the object must be there, in order: the pieces are made from these letters (spaces draw
            // nothing, and PDFium reads spaces into kerning gaps and object ends that are not in the object)
            const unsigned long bytes = api.FPDFTextObj_GetText(o, tp, nullptr, 0);
            if (bytes < 2) continue;
            std::vector<unsigned short> buf(bytes / 2 + 1);
            api.FPDFTextObj_GetText(o, tp, buf.data(), bytes);
            std::wstring own, got;
            for (size_t i = 0; i + 1 < bytes / 2; ++i) if (buf[i] > L' ') own += static_cast<wchar_t>(buf[i]);
            for (const auto& l : v) if (l.ch > L' ') got += l.ch;
            if (own != got) continue;
            changed |= split(doc, page, o, v, advances, plainText, refused.count(o) ? nullptr : positioned);
        }
        api.FPDFText_ClosePage(tp);
    }
    return changed;
}

// Kept-whole objects set to the positions that write their spacing while the page's content is written, and back to the
// positions they are drawn at after (until then they are drawn with their spacing twice). Objects no longer on the page
// (made pictures of themselves) are left alone.
class Writing {
public:
    Writing(FPDF_PAGE page, std::vector<Positioned>& p) : page_(page), p_(p) { set(true); }
    ~Writing() { set(false); }
    void set(bool writing) {
        if (writing == writing_) return;
        writing_ = writing;
        const auto& api = pdfium::api();
        std::set<FPDF_PAGEOBJECT> on;
        for (int i = 0; i < api.FPDFPage_CountObjects(page_); ++i) on.insert(api.FPDFPage_GetObject(page_, i));
        for (auto& x : p_) {
            auto& v = writing ? x.written : x.shown;
            if (on.count(x.obj)) api.FPDFText_SetPositions(x.obj, v.data(), v.size());
        }
    }
private:
    FPDF_PAGE page_;
    std::vector<Positioned>& p_;
    bool writing_ = false;
};

} // namespace

bool prepare(FPDF_DOCUMENT doc, FPDF_PAGE page, bool plainText) {
    return spacingPass(doc, page, plainText, nullptr);
}

bool prepare(Document& d, FPDF_PAGE page) {
    std::vector<Positioned> positioned;
    return spacingPass(d.handle(), page, false, &positioned);
}

bool generate(FPDF_DOCUMENT doc, FPDF_PAGE page) {
    if (!page) return false;
    prepare(doc, page, false);   // (not checked, so not kept whole: where it would be written cannot be measured)
    return pdfium::api().FPDFPage_GenerateContent(page) != 0;
}

namespace {

// ---- drawing a page to compare what is held in memory with what was written
struct Shot {
    int w = 0, h = 0;
    std::vector<uint8_t> px;   // BGRA
};

constexpr double kCheckPixels = 1100;   // the longer side of the drawings compared

double checkScale(FPDF_PAGE pg) {
    const auto& api = pdfium::api();
    const double w = api.FPDF_GetPageWidthF(pg), h = api.FPDF_GetPageHeightF(pg);
    const double m = std::max(w, h);
    return m > 0 ? kCheckPixels / m : 1;
}

Shot draw(FPDF_PAGE pg, double scale) {
    const auto& api = pdfium::api();
    Shot s;
    s.w = std::max(1, static_cast<int>(std::lround(api.FPDF_GetPageWidthF(pg) * scale)));
    s.h = std::max(1, static_cast<int>(std::lround(api.FPDF_GetPageHeightF(pg) * scale)));
    FPDF_BITMAP bmp = api.FPDFBitmap_CreateEx(s.w, s.h, FPDFBitmap_BGRA, nullptr, 0);
    if (!bmp) { s.w = s.h = 0; return s; }
    api.FPDFBitmap_FillRect(bmp, 0, 0, s.w, s.h, 0xFFFFFFFF);
    api.FPDF_RenderPageBitmap(bmp, pg, 0, 0, s.w, s.h, 0, 0);
    const auto* buf = static_cast<const uint8_t*>(api.FPDFBitmap_GetBuffer(bmp));
    const int stride = api.FPDFBitmap_GetStride(bmp);
    s.px.resize(static_cast<size_t>(s.w) * s.h * 4);
    for (int y = 0; y < s.h; ++y) std::memcpy(&s.px[static_cast<size_t>(y) * s.w * 4], buf + static_cast<size_t>(y) * stride, static_cast<size_t>(s.w) * 4);
    api.FPDFBitmap_Destroy(bmp);
    return s;
}

// The pixels that differ clearly: in the softened drawings, a pixel counts when no pixel next to it (or itself) in the
// other drawing is close to it.
std::vector<uint8_t> differences(const Shot& a0, const Shot& b0, int& count, int stopAbove = -1) {
    count = 0;
    std::vector<uint8_t> m;
    if (a0.w != b0.w || a0.h != b0.h || a0.px.empty()) { count = -1; return m; }
    const int W = a0.w, H = a0.h;
    const bool mask = stopAbove < 0;   // with a limit only the count matters (up to just past it): no mask is made
    if (mask) m.assign(static_cast<size_t>(W) * H, 0);
    if (a0.px == b0.px) return m;
    // Only where the drawings differ at all is worth softening and comparing: a pixel more than two away from any raw
    // difference has the same surroundings in both, so the same softened value and its match. (Softening the whole page
    // for every check made each edit of a large page take a second or more.)
    int x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (int y = 0; y < H; ++y) {
        const uint8_t* ra = &a0.px[static_cast<size_t>(y) * W * 4];
        const uint8_t* rb = &b0.px[static_cast<size_t>(y) * W * 4];
        if (std::memcmp(ra, rb, static_cast<size_t>(W) * 4) == 0) continue;
        for (int x = 0; x < W; ++x)
            if (std::memcmp(ra + x * 4, rb + x * 4, 3) != 0) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
    }
    if (x1 < 0) return m;
    x0 = std::max(0, x0 - 3); y0 = std::max(0, y0 - 3); x1 = std::min(W - 1, x1 + 3); y1 = std::min(H - 1, y1 + 3);
    // the softened drawings over that box (each pixel the average of the 3 x 3 around it, read from the whole drawing)
    const int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
    auto soften = [&](const Shot& sh) {
        std::vector<uint8_t> o(static_cast<size_t>(bw) * bh * 3);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                int sum[3] = {0, 0, 0}, n = 0;
                for (int yy = std::max(0, y - 1); yy <= std::min(H - 1, y + 1); ++yy)
                    for (int xx = std::max(0, x - 1); xx <= std::min(W - 1, x + 1); ++xx) {
                        const uint8_t* c = &sh.px[(static_cast<size_t>(yy) * W + xx) * 4];
                        sum[0] += c[0]; sum[1] += c[1]; sum[2] += c[2];
                        ++n;
                    }
                uint8_t* d = &o[(static_cast<size_t>(y - y0) * bw + (x - x0)) * 3];
                for (int k = 0; k < 3; ++k) d[k] = static_cast<uint8_t>(sum[k] / n);
            }
        return o;
    };
    const std::vector<uint8_t> a = soften(a0), b = soften(b0);
    // a pixel counts when no pixel next to it (or itself) in the other softened drawing is close to it
    auto unmatched = [&](const std::vector<uint8_t>& p, const std::vector<uint8_t>& q, int x, int y) {
        const uint8_t* c = &p[(static_cast<size_t>(y) * bw + x) * 3];
        for (int yy = std::max(0, y - 1); yy <= std::min(bh - 1, y + 1); ++yy)
            for (int xx = std::max(0, x - 1); xx <= std::min(bw - 1, x + 1); ++xx) {
                const uint8_t* e = &q[(static_cast<size_t>(yy) * bw + xx) * 3];
                if (std::abs(c[0] - e[0]) <= 28 && std::abs(c[1] - e[1]) <= 28 && std::abs(c[2] - e[2]) <= 28) return false;
            }
        return true;
    };
    for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x) {
            const size_t i = (static_cast<size_t>(y) * bw + x) * 3;
            if (a[i] == b[i] && a[i + 1] == b[i + 1] && a[i + 2] == b[i + 2]) continue;
            if (unmatched(a, b, x, y) || unmatched(b, a, x, y)) {
                if (mask) m[static_cast<size_t>(y + y0) * W + (x + x0)] = 1;
                if (++count > stopAbove && !mask) return m;
            }
        }
    return m;
}

// The page as it was written: a copy of it, read again from the document's objects, drawn.
Shot drawWritten(Document& d, int index, double scale) {
    const auto& api = pdfium::api();
    Shot s;
    FPDF_DOCUMENT tmp = api.FPDF_CreateNewDocument();
    if (!tmp) return s;
    if (api.FPDF_ImportPagesByIndex(tmp, d.handle(), &index, 1, 0)) {
        if (FPDF_PAGE tp = api.FPDF_LoadPage(tmp, 0)) { s = draw(tp, scale); api.FPDF_ClosePage(tp); }
    }
    api.FPDF_CloseDocument(tmp);
    return s;
}

// The page as it is saved: the whole document written to memory and read again. Slower than drawWritten, but exact:
// copying a page into another document loses resources that only fonts refer to (the pictures that Type3 glyphs draw:
// Google Docs' flag and emoji letters), which then read as missing although the saved file has them.
Shot drawSaved(Document& d, int index, double scale) {
    const auto& api = pdfium::api();
    Shot s;
    std::vector<unsigned char> bytes;
    // as saved; a password-protected document is read back without its protection
    FPDF_DOCUMENT tmp = d.serialize(bytes) ? api.FPDF_LoadMemDocument64(bytes.data(), bytes.size(), nullptr) : nullptr;
    if (!tmp && d.serialize(bytes, FPDF_REMOVE_SECURITY)) tmp = api.FPDF_LoadMemDocument64(bytes.data(), bytes.size(), nullptr);
    if (!tmp) return s;
    if (FPDF_PAGE tp = api.FPDF_LoadPage(tmp, index)) { s = draw(tp, scale); api.FPDF_ClosePage(tp); }
    api.FPDF_CloseDocument(tmp);
    return s;
}

// Where PDFium's writing puts the letters of text kept whole: the page is written with them where they are drawn, read
// back from a copy, and each object found there by its letters (and where the first is drawn). A position in comes out
// less the spacing PDFium leaves out, gap by gap (whatever letter and word spacing the object has, kerned or not); so a
// letter written that much further on comes out where it is drawn. Objects not found in the copy are added to `lost`.
void measure(Document& d, FPDF_PAGE page, int index, std::vector<Positioned>& kept, std::set<FPDF_PAGEOBJECT>& lost) {
    const auto& api = pdfium::api();
    bool read = false;
    if (!kept.empty() && api.FPDFPage_GenerateContent(page)) {
        if (FPDF_DOCUMENT tmp = api.FPDF_CreateNewDocument()) {
            if (api.FPDF_ImportPagesByIndex(tmp, d.handle(), &index, 1, 0))
                if (FPDF_PAGE cp = api.FPDF_LoadPage(tmp, 0)) {
                    if (FPDF_TEXTPAGE tp = api.FPDFText_LoadPage(cp)) {
                        read = true;
                        std::vector<FPDF_PAGEOBJECT> order;
                        std::map<FPDF_PAGEOBJECT, std::vector<Letter>> letters;
                        std::map<FPDF_PAGEOBJECT, bool> unsafe;
                        readLetters(tp, order, letters, unsafe);
                        std::set<FPDF_PAGEOBJECT> used;
                        for (auto& k : kept) {
                            FPDF_PAGEOBJECT match = nullptr;
                            for (FPDF_PAGEOBJECT o : order) {
                                const auto& v = letters[o];
                                if (used.count(o) || unsafe[o] || v.size() != k.text.size() ||
                                    std::fabs(v[0].x - k.x0) > 0.05 || std::fabs(v[0].y - k.y0) > 0.05) continue;
                                bool same = true;
                                for (size_t i = 0; i < v.size() && same; ++i) same = v[i].ch == k.text[i];
                                if (same) { match = o; break; }
                            }
                            FS_MATRIX m;
                            const double un = match && api.FPDFPageObj_GetMatrix(match, &m) ? std::hypot(m.a, m.b) : 0;
                            if (un < 1e-6) { lost.insert(k.obj); continue; }
                            used.insert(match);
                            const auto& v = letters[match];
                            for (size_t i = 1; i < v.size(); ++i) {
                                const double got = ((v[i].x - v[0].x) * m.a + (v[i].y - v[0].y) * m.b) / (un * un);
                                k.written[i - 1] = static_cast<float>(2.0 * k.shown[i - 1] - got);
                            }
                        }
                        api.FPDFText_ClosePage(tp);
                    }
                    api.FPDF_ClosePage(cp);
                }
            api.FPDF_CloseDocument(tmp);
        }
    }
    if (!read) for (const auto& k : kept) lost.insert(k.obj);
}

struct DevBox { int l, t, r, b; };

DevBox deviceBox(FPDF_PAGE pg, const Shot& s, double l, double b, double r, double t) {
    const auto& api = pdfium::api();
    int xs[4], ys[4];
    const double px[4] = {l, r, l, r}, py[4] = {b, b, t, t};
    for (int i = 0; i < 4; ++i) api.FPDF_PageToDevice(pg, 0, 0, s.w, s.h, 0, px[i], py[i], &xs[i], &ys[i]);
    return {*std::min_element(xs, xs + 4), *std::min_element(ys, ys + 4), *std::max_element(xs, xs + 4), *std::max_element(ys, ys + 4)};
}

bool touches(const std::vector<uint8_t>& mask, const Shot& s, DevBox bx) {
    bx.l = std::max(0, bx.l - 2); bx.t = std::max(0, bx.t - 2);
    bx.r = std::min(s.w - 1, bx.r + 2); bx.b = std::min(s.h - 1, bx.b + 2);
    for (int y = bx.t; y <= bx.b; ++y)
        for (int x = bx.l; x <= bx.r; ++x) if (mask[static_cast<size_t>(y) * s.w + x]) return true;
    return false;
}

// Drops the differences inside `boxes` (objects just made into pictures of themselves) when the area as a whole looks
// the same: a picture of an object differs from the object only by smoothing along sharp edges (a flag's stripes), a
// few pixels apart; a missing or wrong picture changes the area's average.
int forgiveBoxes(std::vector<uint8_t>& mask, const Shot& a, const Shot& b, const std::vector<DevBox>& boxes) {
    int count = 0;
    for (DevBox bx : boxes) {
        bx.l = std::max(0, bx.l - 1); bx.t = std::max(0, bx.t - 1); bx.r = std::min(a.w, bx.r + 1); bx.b = std::min(a.h, bx.b + 1);
        // the same on average, with about as much drawn: a missing picture leaves the area blank, a misplaced one moves
        // its colour elsewhere; smoothing along sharp edges (a flag's stripes) changes neither much
        double sum = 0;
        int n = 0, inkA = 0, inkB = 0;
        for (int y = bx.t; y < bx.b; ++y)
            for (int x = bx.l; x < bx.r; ++x) {
                const size_t i = (static_cast<size_t>(y) * a.w + x) * 4;
                for (int k = 0; k < 3; ++k) sum += std::abs(int(a.px[i + k]) - int(b.px[i + k]));
                inkA += a.px[i] + a.px[i + 1] + a.px[i + 2] < 720;
                inkB += b.px[i] + b.px[i + 1] + b.px[i + 2] < 720;
                ++n;
            }
        const double mean = n ? sum / (3.0 * n) : 255;
        const bool sameInk = std::abs(inkA - inkB) <= std::max(4, (std::max(inkA, inkB) + 3) / 4);
        if (std::getenv("FEATHER_TRACE_WRITE")) std::fprintf(stderr, "contentgen: pictured box %d,%d-%d,%d mean %.1f ink %d/%d\n", bx.l, bx.t, bx.r, bx.b, mean, inkA, inkB);
        if (mean > 24 || !sameInk) continue;
        for (int y = bx.t; y < bx.b; ++y)
            for (int x = bx.l; x < bx.r; ++x) mask[static_cast<size_t>(y) * a.w + x] = 0;
    }
    for (uint8_t v : mask) count += v;
    return count;
}

// Replaces the object at `index` by a picture of it alone, at about 300 dots per inch, in the same place and depth.
bool asPicture(FPDF_DOCUMENT doc, FPDF_PAGE pg, int index) {
    const auto& api = pdfium::api();
    FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, index);
    float l, b, r, t;
    if (!o || !api.FPDFPageObj_GetBounds(o, &l, &b, &r, &t)) return false;
    // what is drawn is only within the page's shown area
    const double pw = api.FPDF_GetPageWidthF(pg), ph = api.FPDF_GetPageHeightF(pg);
    double scale = 300.0 / 72.0;
    // the page drawn whole at `scale`; only the object's box of it is made
    Shot full;
    full.w = static_cast<int>(std::lround(pw * scale)); full.h = static_cast<int>(std::lround(ph * scale));
    DevBox bx = deviceBox(pg, full, l - 1, b - 1, r + 1, t + 1);
    bx.l = std::max(0, bx.l); bx.t = std::max(0, bx.t); bx.r = std::min(full.w, bx.r); bx.b = std::min(full.h, bx.b);
    double area = static_cast<double>(bx.r - bx.l) * (bx.b - bx.t);
    if (area <= 0) return false;
    if (area > 24e6) {   // a very large object: fewer dots
        const double k = std::sqrt(24e6 / area);
        scale *= k;
        full.w = static_cast<int>(std::lround(pw * scale)); full.h = static_cast<int>(std::lround(ph * scale));
        bx = deviceBox(pg, full, l - 1, b - 1, r + 1, t + 1);
        bx.l = std::max(0, bx.l); bx.t = std::max(0, bx.t); bx.r = std::min(full.w, bx.r); bx.b = std::min(full.h, bx.b);
    }
    const int w = bx.r - bx.l, h = bx.b - bx.t;
    if (w <= 0 || h <= 0) return false;
    // only this object is drawn
    const int n = api.FPDFPage_CountObjects(pg);
    std::vector<FPDF_PAGEOBJECT> others;
    for (int i = 0; i < n; ++i) if (i != index) if (FPDF_PAGEOBJECT x = api.FPDFPage_GetObject(pg, i)) { api.FPDFPageObj_SetIsActive(x, false); others.push_back(x); }
    FPDF_BITMAP bmp = api.FPDFBitmap_CreateEx(w, h, FPDFBitmap_BGRA, nullptr, 0);
    if (bmp) {
        api.FPDFBitmap_FillRect(bmp, 0, 0, w, h, 0x00000000);
        api.FPDF_RenderPageBitmap(bmp, pg, -bx.l, -bx.t, full.w, full.h, 0, 0);
    }
    for (auto x : others) api.FPDFPageObj_SetIsActive(x, true);
    if (!bmp) return false;
    // Pixels left fully transparent are black; when the picture is scaled to be shown, that black would darken its edges.
    // They take the colour of the drawn pixels next to them (a few pixels deep), staying transparent.
    {
        auto* px = static_cast<uint8_t*>(api.FPDFBitmap_GetBuffer(bmp));
        const int stride = api.FPDFBitmap_GetStride(bmp);
        std::vector<uint8_t> done(static_cast<size_t>(w) * h, 0);
        std::vector<int> frontier;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) if (px[y * stride + x * 4 + 3]) done[static_cast<size_t>(y) * w + x] = 1;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (done[static_cast<size_t>(y) * w + x]) continue;
                bool edge = false;
                for (int k = 0; k < 4 && !edge; ++k) {
                    const int xx = x + (k == 0) - (k == 1), yy = y + (k == 2) - (k == 3);
                    edge = xx >= 0 && yy >= 0 && xx < w && yy < h && done[static_cast<size_t>(yy) * w + xx] == 1;
                }
                if (edge) frontier.push_back(y * w + x);
            }
        for (int pass = 0; pass < 6 && !frontier.empty(); ++pass) {
            std::vector<int> next;
            for (int id : frontier) {
                const int x = id % w, y = id / w;
                if (done[static_cast<size_t>(id)]) continue;
                int sum[3] = {0, 0, 0}, n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h || !done[static_cast<size_t>(yy) * w + xx] || done[static_cast<size_t>(yy) * w + xx] == pass + 2) continue;
                        for (int c = 0; c < 3; ++c) sum[c] += px[yy * stride + xx * 4 + c];
                        ++n;
                    }
                if (!n) continue;
                for (int c = 0; c < 3; ++c) px[y * stride + x * 4 + c] = static_cast<uint8_t>(sum[c] / n);
                done[static_cast<size_t>(id)] = static_cast<uint8_t>(pass + 2);   // filled in this pass
                for (int k = 0; k < 4; ++k) {
                    const int xx = x + (k == 0) - (k == 1), yy = y + (k == 2) - (k == 3);
                    if (xx >= 0 && yy >= 0 && xx < w && yy < h && !done[static_cast<size_t>(yy) * w + xx]) next.push_back(yy * w + xx);
                }
            }
            frontier.swap(next);
        }
    }
    FPDF_PAGEOBJECT img = api.FPDFPageObj_NewImageObj(doc);
    bool ok = img && api.FPDFImageObj_SetBitmap(nullptr, 0, img, bmp);
    api.FPDFBitmap_Destroy(bmp);
    if (!ok) { if (img) api.FPDFPageObj_Destroy(img); return false; }
    // the picture's corners on the page
    double x0, y0, x1, y1;
    api.FPDF_DeviceToPage(pg, 0, 0, full.w, full.h, 0, bx.l, bx.b, &x0, &y0);   // bottom left
    api.FPDF_DeviceToPage(pg, 0, 0, full.w, full.h, 0, bx.r, bx.t, &x1, &y1);   // top right
    const FS_MATRIX m{static_cast<float>(x1 - x0), 0, 0, static_cast<float>(y1 - y0), static_cast<float>(x0), static_cast<float>(y0)};
    api.FPDFPageObj_AddMark(img, "FeatherDrawing");
    if (!api.FPDFPageObj_SetMatrix(img, &m) || !api.FPDFPage_InsertObjectAtIndex(pg, img, static_cast<size_t>(index))) {
        api.FPDFPageObj_Destroy(img);
        return false;
    }
    if (api.FPDFPage_RemoveObject(pg, o)) api.FPDFPageObj_Destroy(o);
    return true;
}

// Only the objects in `on` are drawn and written (nullptr: all of them).
void activate(const std::vector<FPDF_PAGEOBJECT>& all, const std::vector<FPDF_PAGEOBJECT>* on) {
    const auto& api = pdfium::api();
    for (auto o : all) api.FPDFPageObj_SetIsActive(o, on == nullptr);
    if (on) for (auto o : *on) api.FPDFPageObj_SetIsActive(o, true);
}

// Whether `o`, drawn alone, is in its fill or stroke colour only (softened with the white page at its edges): a spot or
// ICC colour, which can be set again as the plain colour it shows. A pattern, a shading or a soft mask is not.
bool flatColoured(FPDF_PAGE pg, double scale, const std::vector<FPDF_PAGEOBJECT>& all, FPDF_PAGEOBJECT o,
                  const unsigned* fill, const unsigned* stroke) {
    const std::vector<FPDF_PAGEOBJECT> one{o};
    activate(all, &one);
    const Shot s = draw(pg, scale);
    activate(all, nullptr);
    long ink = 0, off = 0;
    for (size_t i = 0; i + 3 < s.px.size(); i += 4) {
        const double px[3] = {static_cast<double>(s.px[i + 2]), static_cast<double>(s.px[i + 1]), static_cast<double>(s.px[i])};
        if (px[0] > 250 && px[1] > 250 && px[2] > 250) continue;
        ++ink;
        bool fits = false;
        for (const unsigned* c : {fill, stroke}) {
            if (!c || fits) continue;
            // the pixel as white blended toward the colour: t from the channel that moves most
            double t = 0, den = 0;
            for (int k = 0; k < 3; ++k) { const double d = 255.0 - c[k]; t += (255.0 - px[k]) * d; den += d * d; }
            t = den > 1 ? std::clamp(t / den, 0.0, 1.0) : 1;
            double err = 0;
            for (int k = 0; k < 3; ++k) err = std::max(err, std::fabs(255.0 - t * (255.0 - c[k]) - px[k]));
            fits = err <= 24;
        }
        if (!fits) ++off;
    }
    return ink > 0 && off * 20 <= ink;   // a few stray pixels where it overlaps itself
}

// Whether the objects of `group`, written alone, read back as they are drawn now (text kept whole written as `writing`
// sets it, when given).
bool writtenFaithfully(Document& d, FPDF_PAGE pg, int index, double scale, const std::vector<FPDF_PAGEOBJECT>& all,
                       const std::vector<FPDF_PAGEOBJECT>& group, Writing* writing = nullptr) {
    activate(all, &group);
    const Shot want = draw(pg, scale);
    bool same = false;
    if (writing) writing->set(true);
    const bool generated = pdfium::api().FPDFPage_GenerateContent(pg) != 0;
    if (writing) writing->set(false);
    if (generated) {
        int count = 0;
        differences(want, drawWritten(d, index, scale), count, 4);
        same = count >= 0 && count <= 4;
    }
    activate(all, nullptr);
    return same;
}

// The objects of `group` that PDFium cannot write: halves are tried until each is found alone.
void findUnwritable(Document& d, FPDF_PAGE pg, int index, double scale, const std::vector<FPDF_PAGEOBJECT>& all,
                    const std::vector<FPDF_PAGEOBJECT>& group, std::vector<FPDF_PAGEOBJECT>& out, int& budget,
                    Writing* writing = nullptr) {
    if (group.empty() || budget <= 0) return;
    --budget;
    if (writtenFaithfully(d, pg, index, scale, all, group, writing)) return;
    if (group.size() == 1) { out.push_back(group[0]); return; }
    const auto mid = group.begin() + static_cast<std::ptrdiff_t>(group.size() / 2);
    findUnwritable(d, pg, index, scale, all, std::vector<FPDF_PAGEOBJECT>(group.begin(), mid), out, budget, writing);
    findUnwritable(d, pg, index, scale, all, std::vector<FPDF_PAGEOBJECT>(mid, group.end()), out, budget, writing);
}

// PDFium leaves out pictures held in the content itself (inline images: BI ... ID ... EI) when it writes a page: a page of
// icons or a fax page lost them all, and every change to it was undone. The page's pictures that a written copy of it
// does not have are set again as ordinary pictures, in the same place and depth: the same pixels where they can be
// taken as they are (grey or colour), else a picture of how they are drawn (a stencil mask in its fill colour; its box
// is added to `pictured`). The number set again.
int keepInlineImages(Document& d, FPDF_PAGE page, int index, const Shot& want, std::vector<DevBox>& pictured) {
    const auto& api = pdfium::api();
    std::vector<FPDF_PAGEOBJECT> images;
    for (int i = 0; i < api.FPDFPage_CountObjects(page); ++i) {
        FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(page, i);
        if (o && api.FPDFPageObj_GetType(o) == FPDF_PAGEOBJ_IMAGE) images.push_back(o);
    }
    if (images.empty() || !api.FPDFPage_GenerateContent(page)) return 0;
    std::vector<FS_MATRIX> written;
    FPDF_DOCUMENT tmp = api.FPDF_CreateNewDocument();
    if (!tmp) return 0;
    bool read = false;
    if (api.FPDF_ImportPagesByIndex(tmp, d.handle(), &index, 1, 0))
        if (FPDF_PAGE tp = api.FPDF_LoadPage(tmp, 0)) {
            read = true;
            for (int i = 0; i < api.FPDFPage_CountObjects(tp); ++i) {
                FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(tp, i);
                FS_MATRIX m;
                if (o && api.FPDFPageObj_GetType(o) == FPDF_PAGEOBJ_IMAGE && api.FPDFPageObj_GetMatrix(o, &m)) written.push_back(m);
            }
            api.FPDF_ClosePage(tp);
        }
    api.FPDF_CloseDocument(tmp);
    if (!read || written.size() >= images.size()) return 0;
    auto nearly = [](float a, float b, double tol) { return std::fabs(a - b) <= tol * (1 + std::fabs(a)); };
    std::vector<char> used(written.size(), 0);
    std::vector<FPDF_PAGEOBJECT> lost;
    for (FPDF_PAGEOBJECT o : images) {
        FS_MATRIX m;
        if (!api.FPDFPageObj_GetMatrix(o, &m)) continue;
        bool found = false;
        for (size_t k = 0; k < written.size() && !found; ++k) {
            const FS_MATRIX& w = written[k];
            if (!used[k] && nearly(m.a, w.a, 1e-3) && nearly(m.b, w.b, 1e-3) && nearly(m.c, w.c, 1e-3) && nearly(m.d, w.d, 1e-3) &&
                nearly(m.e, w.e, 1e-4) && nearly(m.f, w.f, 1e-4))
                used[k] = 1, found = true;
        }
        if (!found) lost.push_back(o);
    }
    int count = 0;
    for (FPDF_PAGEOBJECT o : lost) {
        int at = -1;
        for (int i = 0; i < api.FPDFPage_CountObjects(page); ++i) if (api.FPDFPage_GetObject(page, i) == o) { at = i; break; }
        if (at < 0) continue;
        bool done = false;
        FPDF_IMAGEOBJ_METADATA md{};
        FS_MATRIX m;
        if (api.FPDFImageObj_GetImageMetadata(o, page, &md) && api.FPDFPageObj_GetMatrix(o, &m) &&
            (md.colorspace == FPDF_COLORSPACE_DEVICEGRAY || md.colorspace == FPDF_COLORSPACE_DEVICERGB))
            if (FPDF_BITMAP bmp = api.FPDFImageObj_GetBitmap(o)) {
                FPDF_PAGEOBJECT img = api.FPDFPageObj_NewImageObj(d.handle());
                if (img && api.FPDFImageObj_SetBitmap(nullptr, 0, img, bmp) && api.FPDFPageObj_SetMatrix(img, &m) &&
                    api.FPDFPage_InsertObjectAtIndex(page, img, static_cast<size_t>(at))) {
                    if (api.FPDFPage_RemoveObject(page, o)) api.FPDFPageObj_Destroy(o);
                    done = true;
                } else if (img) {
                    api.FPDFPageObj_Destroy(img);
                }
                api.FPDFBitmap_Destroy(bmp);
            }
        if (!done && (done = asPicture(d.handle(), page, at))) {
            float l, b, r, t;   // the picture's box: it reaches a little past the object's, softened at its edges
            if (api.FPDFPageObj_GetBounds(api.FPDFPage_GetObject(page, at), &l, &b, &r, &t)) pictured.push_back(deviceBox(page, want, l, b, r, t));
        }
        count += done;
        if (std::getenv("FEATHER_TRACE_WRITE") && md.width * md.height >= 64) {
            FS_MATRIX now{};
            api.FPDFPageObj_GetMatrix(api.FPDFPage_GetObject(page, at), &now);
            std::fprintf(stderr, "contentgen: inline picture %ux%u at %d set again (%d) at %g %g %g %g %g %g\n", md.width, md.height, at, done ? 1 : 0, now.a, now.b, now.c, now.d, now.e, now.f);
        }
    }
    if (std::getenv("FEATHER_TRACE_WRITE")) std::fprintf(stderr, "contentgen: %zu of %zu pictures would be left out (inline); %d set again\n", lost.size(), images.size(), count);
    return count;
}

// ---- moving objects so that what is seen of them moves ----

struct Aff { double a, b, c, d, e, f; };   // x' = a x + c y + e, y' = b x + d y + f

Aff then(const Aff& A, const Aff& B) {   // A, then B
    return {A.a * B.a + A.b * B.c, A.a * B.b + A.b * B.d, A.c * B.a + A.d * B.c, A.c * B.b + A.d * B.d,
            A.e * B.a + A.f * B.c + B.e, A.e * B.b + A.f * B.d + B.f};
}

Aff inverse(const Aff& A) {
    const double det = A.a * A.d - A.b * A.c;
    const double a = A.d / det, b = -A.b / det, c = -A.c / det, d = A.a / det;
    return {a, b, c, d, -(A.e * a + A.f * c), -(A.e * b + A.f * d)};
}

// The page drawn at `scale` with each point p of page space drawn where m(p) would be: content moved by m drawn through
// the inverse of m appears where it was before the move.
Shot drawMapped(FPDF_PAGE pg, double scale, const Aff& m) {
    const auto& api = pdfium::api();
    Shot s;
    const double W = api.FPDF_GetPageWidthF(pg), H = api.FPDF_GetPageHeightF(pg);
    s.w = std::max(1, static_cast<int>(std::lround(W * scale)));
    s.h = std::max(1, static_cast<int>(std::lround(H * scale)));
    // PDFium draws page space through the page's display matrix D (a pixel per point, the page's turn and crop box
    // included) and then the matrix it is given. D is measured from three points, finely.
    constexpr int k = 1000;
    int x0, y0, x1, y1, x2, y2;
    const int dw = static_cast<int>(std::lround(W * k)), dh = static_cast<int>(std::lround(H * k));
    api.FPDF_PageToDevice(pg, 0, 0, dw, dh, 0, 0, 0, &x0, &y0);
    api.FPDF_PageToDevice(pg, 0, 0, dw, dh, 0, 1000, 0, &x1, &y1);
    api.FPDF_PageToDevice(pg, 0, 0, dw, dh, 0, 0, 1000, &x2, &y2);
    const Aff D{(x1 - x0) / (1000.0 * k), (y1 - y0) / (1000.0 * k), (x2 - x0) / (1000.0 * k), (y2 - y0) / (1000.0 * k),
                x0 / static_cast<double>(k), y0 / static_cast<double>(k)};
    if (std::fabs(D.a * D.d - D.b * D.c) < 1e-9) { s.w = s.h = 0; return s; }
    const Aff U = then(then(then(inverse(D), m), D), Aff{scale, 0, 0, scale, 0, 0});
    FPDF_BITMAP bmp = api.FPDFBitmap_CreateEx(s.w, s.h, FPDFBitmap_BGRA, nullptr, 0);
    if (!bmp) { s.w = s.h = 0; return s; }
    api.FPDFBitmap_FillRect(bmp, 0, 0, s.w, s.h, 0xFFFFFFFF);
    const FS_MATRIX fm{static_cast<float>(U.a), static_cast<float>(U.b), static_cast<float>(U.c), static_cast<float>(U.d),
                       static_cast<float>(U.e), static_cast<float>(U.f)};
    const FS_RECTF clip{0, 0, static_cast<float>(s.w), static_cast<float>(s.h)};
    api.FPDF_RenderPageBitmapWithMatrix(bmp, pg, &fm, &clip, 0);
    const auto* buf = static_cast<const uint8_t*>(api.FPDFBitmap_GetBuffer(bmp));
    const int stride = api.FPDFBitmap_GetStride(bmp);
    s.px.resize(static_cast<size_t>(s.w) * s.h * 4);
    for (int y = 0; y < s.h; ++y) std::memcpy(&s.px[static_cast<size_t>(y) * s.w * 4], buf + static_cast<size_t>(y) * stride, static_cast<size_t>(s.w) * 4);
    api.FPDFBitmap_Destroy(bmp);
    return s;
}

void moveEach(const std::vector<FPDF_PAGEOBJECT>& set, const Aff& m) {
    for (auto o : set) move(o, m.a, m.b, m.c, m.d, m.e, m.f);
}

// Moves the objects of `set` by m and tells whether what is seen of them moved with them (drawn alone, before and
// after). Unless they did and `keep` is set, they are moved back.
bool follows(FPDF_PAGE pg, double scale, const std::vector<FPDF_PAGEOBJECT>& all, const std::vector<FPDF_PAGEOBJECT>& set, const Aff& m, bool keep) {
    activate(all, &set);
    const Shot before = drawMapped(pg, scale, Aff{1, 0, 0, 1, 0, 0});
    moveEach(set, m);
    const Shot after = drawMapped(pg, scale, inverse(m));
    activate(all, nullptr);
    int count = -1;
    if (before.w > 0 && after.w > 0) differences(before, after, count, 4);
    const bool ok = count >= 0 && count <= 4;
    if (!ok || !keep) moveEach(set, inverse(m));
    return ok;
}

// The objects of `set` whose look does not follow a move by m: halves are tried until each is found alone.
void findStuck(FPDF_PAGE pg, double scale, const std::vector<FPDF_PAGEOBJECT>& all, const std::vector<FPDF_PAGEOBJECT>& set,
               const Aff& m, std::vector<FPDF_PAGEOBJECT>& out, int& budget) {
    if (set.empty() || budget <= 0) return;
    --budget;
    if (follows(pg, scale, all, set, m, false)) return;
    if (set.size() == 1) { out.push_back(set[0]); return; }
    const auto mid = set.begin() + static_cast<std::ptrdiff_t>(set.size() / 2);
    findStuck(pg, scale, all, std::vector<FPDF_PAGEOBJECT>(set.begin(), mid), m, out, budget);
    findStuck(pg, scale, all, std::vector<FPDF_PAGEOBJECT>(mid, set.end()), m, out, budget);
}

} // namespace

void move(FPDF_PAGEOBJECT o, double a, double b, double c, double d, double e, double f) {
    const auto& api = pdfium::api();
    if (!o) return;
    api.FPDFPageObj_Transform(o, a, b, c, d, e, f);
    if (FPDF_CLIPPATH cp = api.FPDFPageObj_GetClipPath(o); cp && api.FPDFClipPath_CountPaths(cp) > 0)
        api.FPDFPageObj_TransformClipPath(o, a, b, c, d, e, f);
}

void moveAll(FPDF_DOCUMENT doc, FPDF_PAGE page, std::vector<FPDF_PAGEOBJECT>& objs, double a, double b, double c, double d, double e, double f) {
    const auto& api = pdfium::api();
    objs.erase(std::remove(objs.begin(), objs.end(), nullptr), objs.end());
    if (objs.empty()) return;
    const Aff m{a, b, c, d, e, f};
    if (!page || std::fabs(a * d - b * c) < 1e-9 || (a == 1 && b == 0 && c == 0 && d == 1 && e == 0 && f == 0)) {
        moveEach(objs, m);
        return;
    }
    std::vector<FPDF_PAGEOBJECT> all;
    for (int i = 0; i < api.FPDFPage_CountObjects(page); ++i) if (FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(page, i)) all.push_back(o);
    // a point a pixel: what does not follow (a shadow's soft mask) is a large area
    const double side = std::max(api.FPDF_GetPageWidthF(page), api.FPDF_GetPageHeightF(page));
    const double scale = side > 2000 ? 2000 / side : 1.0;
    const bool followed = follows(page, scale, all, objs, m, true);
    if (std::getenv("FEATHER_TRACE_WRITE")) std::fprintf(stderr, "contentgen: %zu objects moved by %g %g %g %g %g %g: %s\n", objs.size(), a, b, c, d, e, f, followed ? "their look with them" : "some look stays");
    if (followed) return;   // moved, and what is seen of them with them
    std::vector<FPDF_PAGEOBJECT> stuck;
    int budget = 64;
    findStuck(page, scale, all, objs, m, stuck, budget);
    const bool trace = std::getenv("FEATHER_TRACE_WRITE") != nullptr;
    for (FPDF_PAGEOBJECT o : stuck) {
        int index = -1;
        for (int i = 0; i < api.FPDFPage_CountObjects(page); ++i) if (api.FPDFPage_GetObject(page, i) == o) { index = i; break; }
        // the picture takes the object's place in the page; it moves as a picture does, exactly
        const bool pictured = index >= 0 && asPicture(doc, page, index);
        if (trace) std::fprintf(stderr, "contentgen: object %d does not move with its look: %s\n", index, pictured ? "pictured first" : "moved as it is");
        if (pictured) std::replace(objs.begin(), objs.end(), o, api.FPDFPage_GetObject(page, index));
    }
    moveEach(objs, m);
}

bool drawnAsPicture(FPDF_PAGEOBJECT o) {
    const auto& api = pdfium::api();
    if (!o || api.FPDFPageObj_GetType(o) != FPDF_PAGEOBJ_IMAGE) return false;
    const int marks = api.FPDFPageObj_CountMarks(o);
    for (int i = 0; i < marks; ++i) {
        FPDF_PAGEOBJECTMARK m = api.FPDFPageObj_GetMark(o, i);
        unsigned long n = 0;
        if (!m || !api.FPDFPageObjMark_GetName(m, nullptr, 0, &n) || n < 2) continue;
        std::vector<unsigned short> buf(n / 2 + 1);
        api.FPDFPageObjMark_GetName(m, buf.data(), n, &n);
        if (std::wstring(buf.begin(), buf.begin() + (n / 2 - 1)) == L"FeatherDrawing") return true;
    }
    return false;
}

bool generate(Document& d, FPDF_PAGE page) {
    if (!page) return false;
    const auto& api = pdfium::api();
    const int index = d.indexOfPage(page);
    if (index < 0) return generate(d.handle(), page);   // not one of the document's pages: unchecked
    std::vector<Positioned> positioned;
    std::set<FPDF_PAGEOBJECT> refused;   // kept whole, these did not write back as they are drawn: split instead
    spacingPass(d.handle(), page, false, &positioned);
    const double scale = checkScale(page);
    const Shot want = draw(page, scale);   // the page as it should be: its objects as held in memory
    std::vector<DevBox> pictured;          // where objects PDFium cannot write were made pictures of themselves
    keepInlineImages(d, page, index, want, pictured);   // (after the drawing above: one set again wrongly shows as a difference)
    // where text kept whole is to be written; any not found written is split instead
    auto place = [&] {
        for (int tries = 0; tries < 2 && !positioned.empty(); ++tries) {
            std::set<FPDF_PAGEOBJECT> lost;
            measure(d, page, index, positioned, lost);
            if (lost.empty()) return;
            if (std::getenv("FEATHER_TRACE_WRITE")) std::fprintf(stderr, "contentgen: page %d: %zu objects kept whole not found written: split instead\n", index, lost.size());
            refused.insert(lost.begin(), lost.end());
            positioned.clear();
            spacingPass(d.handle(), page, false, &positioned, refused);
        }
    };
    place();
    Writing writing(page, positioned);   // (after the drawing above too: drawn now, they would show their spacing twice)
    bool splitInstead = false;
    for (int round = 0; round < 2; ++round) {
        writing.set(true);
        if (!api.FPDFPage_GenerateContent(page)) return false;
        writing.set(false);   // (as drawn again: objects are drawn alone below, to find any PDFium cannot write)
        int count = 0;
        Shot got = drawWritten(d, index, scale);
        std::vector<uint8_t> mask = differences(want, got, count);
        if (count > 4 && !pictured.empty()) count = forgiveBoxes(mask, want, got, pictured);
        if (count > 4) {   // confirmed on the document as saved before anything is changed or refused
            Shot saved = drawSaved(d, index, scale);
            int c2 = 0;
            std::vector<uint8_t> m2 = differences(want, saved, c2);
            if (std::getenv("FEATHER_TRACE_WRITE")) std::fprintf(stderr, "contentgen: page %d round %d as saved differs %d\n", index, round, c2);
            if (c2 > 4 && !pictured.empty()) c2 = forgiveBoxes(m2, want, saved, pictured);
            if (c2 >= 0) { got = std::move(saved); mask = std::move(m2); count = c2; }
        }
        if (const char* f = std::getenv("FEATHER_TRACE_DIFF")) {
            for (int k = 0; k < 2; ++k) {
                const Shot& sh = k ? got : want;
                const std::string path = std::string(f) + std::to_string(round) + (k ? "got" : "want") + ".ppm";
                if (FILE* fp = std::fopen(path.c_str(), "wb")) {
                    std::fprintf(fp, "P6 %d %d 255\n", sh.w, sh.h);
                    for (size_t i = 0; i + 3 < sh.px.size(); i += 4) { std::fputc(sh.px[i + 2], fp); std::fputc(sh.px[i + 1], fp); std::fputc(sh.px[i], fp); }
                    std::fclose(fp);
                }
            }
        }
        if (count < 0) return true;   // could not be checked (the copy failed): written as before
        if (std::getenv("FEATHER_TRACE_WRITE")) {
            int x0 = want.w, y0 = want.h, x1 = -1, y1 = -1;
            for (int y = 0; y < want.h && count > 0; ++y)
                for (int x = 0; x < want.w; ++x) if (mask[static_cast<size_t>(y) * want.w + x]) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
            std::fprintf(stderr, "contentgen: page %d round %d differs %d (pixels %d,%d-%d,%d of %dx%d)\n", index, round, count, x0, y0, x1, y1, want.w, want.h);
            if (const char* f = std::getenv("FEATHER_TRACE_DIFF")) {
                const std::string path = std::string(f) + std::to_string(round) + ".pgm";
                if (FILE* fp = std::fopen(path.c_str(), "wb")) {
                    std::fprintf(fp, "P5 %d %d 255\n", want.w, want.h);
                    for (size_t i = 0; i < mask.size(); ++i) std::fputc(mask[i] ? 0 : 255, fp);
                    std::fclose(fp);
                }
            }
        }
        if (count <= 4) return true;
        if (round == 1) return false;
        // the objects drawn where the page differs; those of them PDFium cannot write become pictures of themselves
        std::vector<FPDF_PAGEOBJECT> all, there, keptThere;
        std::set<FPDF_PAGEOBJECT> kept;
        for (const auto& x : positioned) kept.insert(x.obj);
        for (int i = 0; i < api.FPDFPage_CountObjects(page); ++i) {
            FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(page, i);
            if (!o) continue;
            all.push_back(o);
            float l, b, r, t;
            if (api.FPDFPageObj_GetBounds(o, &l, &b, &r, &t) && touches(mask, want, deviceBox(page, want, l, b, r, t)))
                (kept.count(o) ? keptThere : there).push_back(o);
        }
        if (!keptThere.empty() && !splitInstead) {
            // text kept whole there that, written alone, does not come out as it is drawn (a spacing the letters only
            // seemed to have) is split into pieces instead, as before, and the page written again (once)
            std::vector<FPDF_PAGEOBJECT> wrong;
            int tries = 100;
            findUnwritable(d, page, index, scale, all, keptThere, wrong, tries, &writing);
            splitInstead = true;
            if (std::getenv("FEATHER_TRACE_WRITE")) {
                std::fprintf(stderr, "contentgen: page %d: %zu of %zu objects kept whole there differ: split instead\n", index, wrong.size(), keptThere.size());
                for (const auto& k : positioned)
                    if (std::find(wrong.begin(), wrong.end(), k.obj) != wrong.end())
                        std::fprintf(stderr, "contentgen:   \"%s\" at %.2f %.2f\n", platform::utf8(k.text.substr(0, 40)).c_str(), k.x0, k.y0);
            }
            if (!wrong.empty()) {
                refused.insert(wrong.begin(), wrong.end());
                positioned.clear();
                spacingPass(d.handle(), page, false, &positioned, refused);
                place();
                --round;
                continue;
            }
        }
        // (text kept whole is not among the objects tried alone: drawn, it shows as it does, not as it is written)
        std::vector<FPDF_PAGEOBJECT> bad;
        int budget = 400;   // tries; plenty for a few unwritable objects among many
        findUnwritable(d, page, index, scale, all, there, bad, budget);
        if (std::getenv("FEATHER_TRACE_WRITE")) std::fprintf(stderr, "contentgen: page %d: %zu of %zu objects there become pictures\n", index, bad.size(), there.size());
        if (bad.empty()) return false;
        // A colour PDFium cannot write (a spot colour such as a Pantone ink, an ICC or Lab colour) comes back black. Set
        // as the plain colour it is drawn in, the object writes back as it looks; only what still differs becomes a picture.
        {
            std::vector<FPDF_PAGEOBJECT> still;
            for (auto o : bad) {
                if (api.FPDFPageObj_GetType(o) == FPDF_PAGEOBJ_IMAGE || api.FPDFPageObj_GetType(o) == FPDF_PAGEOBJ_FORM) { still.push_back(o); continue; }
                unsigned int fr, fg, fb, fa, sr, sg, sb, sa;
                const bool hasFill = api.FPDFPageObj_GetFillColor(o, &fr, &fg, &fb, &fa) != 0;
                const bool hasStroke = api.FPDFPageObj_GetStrokeColor(o, &sr, &sg, &sb, &sa) != 0;
                const unsigned fc[3] = {fr, fg, fb}, sc[3] = {sr, sg, sb};
                if (!(hasFill || hasStroke) || !flatColoured(page, scale, all, o, hasFill ? fc : nullptr, hasStroke ? sc : nullptr)) { still.push_back(o); continue; }
                if (hasFill) api.FPDFPageObj_SetFillColor(o, fr, fg, fb, fa);
                if (hasStroke) api.FPDFPageObj_SetStrokeColor(o, sr, sg, sb, sa);
                if (!(hasFill || hasStroke) || !writtenFaithfully(d, page, index, scale, all, {o})) still.push_back(o);
            }
            if (std::getenv("FEATHER_TRACE_WRITE")) std::fprintf(stderr, "contentgen: page %d: %zu written in plain colour, %zu pictured\n", index, bad.size() - still.size(), still.size());
            bad.swap(still);
        }
        for (int i = api.FPDFPage_CountObjects(page) - 1; i >= 0; --i)   // topmost first: the indices below stay valid
            if (std::find(bad.begin(), bad.end(), api.FPDFPage_GetObject(page, i)) != bad.end()) {
                float l, b, r, t;
                if (api.FPDFPageObj_GetBounds(api.FPDFPage_GetObject(page, i), &l, &b, &r, &t)) pictured.push_back(deviceBox(page, want, l, b, r, t));
                asPicture(d.handle(), page, i);
            }
    }
    return false;
}

} // namespace contentgen
