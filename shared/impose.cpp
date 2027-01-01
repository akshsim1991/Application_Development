#include "impose.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include "pdfium_api.hpp"

namespace impose {
namespace {

const pdfium::Api& api() { return pdfium::api(); }

struct Sink : FPDF_FILEWRITE { std::vector<unsigned char>* out; };
int writeBlock(FPDF_FILEWRITE* self, const void* data, unsigned long size) {
    auto* s = static_cast<Sink*>(self);
    const auto* p = static_cast<const unsigned char*>(data);
    s->out->insert(s->out->end(), p, p + size);
    return 1;
}
bool save(FPDF_DOCUMENT d, std::vector<unsigned char>& out) {
    out.clear();
    Sink sink{};
    sink.version = 1; sink.WriteBlock = writeBlock; sink.out = &out;
    return api().FPDF_SaveAsCopy(d, &sink, FPDF_NO_INCREMENTAL) && out.size() > 8;
}

std::vector<unsigned short> utf16(const std::wstring& s) {
    std::vector<unsigned short> w;
    for (wchar_t c : s) {
        const unsigned long u = static_cast<unsigned long>(c);
        if (u > 0xFFFF) { w.push_back(static_cast<unsigned short>(0xD800 + ((u - 0x10000) >> 10))); w.push_back(static_cast<unsigned short>(0xDC00 + ((u - 0x10000) & 0x3FF))); }
        else w.push_back(static_cast<unsigned short>(u));
    }
    w.push_back(0);
    return w;
}

// The pages as they print: a copy of the document with comments, drawings and form fields made part of the pages.
struct Source {
    Document d;
    bool ok = false;
    explicit Source(Document& src) {
        if (src.copyInto(d) != OpenResult::Ok) return;
        // (the pages are taken from the document's page dictionaries, which the flattening changed)
        d.makeAppearances();
        for (int i = 0; i < d.pageCount(); ++i)
            if (FPDF_PAGE p = d.page(i)) api().FPDFPage_Flatten(p, FLAT_PRINT);
        ok = d.pageCount() > 0;
    }
    // The page as shown: its crop box (page points) and how far it is turned (quarter turns, clockwise).
    bool box(int page, double& l, double& b, double& r, double& t, int& turns) {
        if (!d.cropBoxOf(page, l, b, r, t)) return false;
        if (r < l) std::swap(l, r);
        if (t < b) std::swap(b, t);
        turns = 0;
        if (FPDF_PAGE p = d.page(page)) turns = ((api().FPDFPage_GetRotation(p) % 4) + 4) % 4;
        return r - l > 0.5 && t - b > 0.5;
    }
    void shownSize(int page, double& w, double& h) {
        double l, b, r, t;
        int turns;
        if (!box(page, l, b, r, t, turns)) { w = 612; h = 792; return; }
        w = r - l; h = t - b;
        if (turns % 2) std::swap(w, h);
    }
};

// A form object made from a page (FPDF_NewXObjectFromPage) draws the page as shown: its matrix crops and turns it,
// with the shown page's bottom left corner at (0, 0). This puts it at (x, y), `s` times its size.
void placeForm(FPDF_PAGEOBJECT form, double s, double x, double y) {
    api().FPDFPageObj_Transform(form, s, 0, 0, s, x, y);
}

void line(FPDF_PAGE page, double x1, double y1, double x2, double y2, double width, unsigned grey) {
    const auto& p = api();
    FPDF_PAGEOBJECT o = p.FPDFPageObj_CreateNewPath(static_cast<float>(x1), static_cast<float>(y1));
    if (!o) return;
    p.FPDFPath_LineTo(o, static_cast<float>(x2), static_cast<float>(y2));
    p.FPDFPath_SetDrawMode(o, FPDF_FILLMODE_NONE, 1);
    p.FPDFPageObj_SetStrokeColor(o, grey, grey, grey, 255);
    p.FPDFPageObj_SetStrokeWidth(o, static_cast<float>(width));
    p.FPDFPage_InsertObject(page, o);
}

double textWidth(FPDF_DOCUMENT d, const std::wstring& s, double size) {
    const auto& p = api();
    FPDF_PAGEOBJECT o = p.FPDFPageObj_NewTextObj(d, "Helvetica", static_cast<float>(size));
    if (!o) return s.size() * size * 0.5;
    auto w = utf16(s);
    p.FPDFText_SetText(o, w.data());
    float l = 0, b = 0, r = 0, t = 0;
    const double v = p.FPDFPageObj_GetBounds(o, &l, &b, &r, &t) ? r - l : s.size() * size * 0.5;
    p.FPDFPageObj_Destroy(o);
    return v;
}

void text(FPDF_DOCUMENT d, FPDF_PAGE page, const std::wstring& s, double x, double y, double size, unsigned grey, bool turn = false) {
    const auto& p = api();
    FPDF_PAGEOBJECT o = p.FPDFPageObj_NewTextObj(d, "Helvetica", static_cast<float>(size));
    if (!o) return;
    auto w = utf16(s);
    p.FPDFText_SetText(o, w.data());
    p.FPDFPageObj_SetFillColor(o, grey, grey, grey, 255);
    if (turn) p.FPDFPageObj_Transform(o, 0, 1, -1, 0, x, y);   // reads upwards
    else p.FPDFPageObj_Transform(o, 1, 0, 0, 1, x, y);
    p.FPDFPage_InsertObject(page, o);
}

struct XObject {
    FPDF_XOBJECT x = nullptr;
    XObject(FPDF_DOCUMENT dest, FPDF_DOCUMENT src, int page) : x(api().FPDF_NewXObjectFromPage(dest, src, page)) {}
    ~XObject() { if (x) api().FPDF_CloseXObject(x); }
    XObject(const XObject&) = delete;
    XObject& operator=(const XObject&) = delete;
};

struct NewDoc {
    FPDF_DOCUMENT d = api().FPDF_CreateNewDocument();
    ~NewDoc() { if (d) api().FPDF_CloseDocument(d); }
};

void paperOr(double& w, double& h, double fw, double fh) {
    if (w <= 1 || h <= 1) { w = fw; h = fh; }
}

std::wstring num(int n) { return std::to_wstring(n); }

} // namespace

bool printCopy(Document& src, std::vector<unsigned char>& out, std::wstring& error) {
    Source s(src);
    if (!s.ok || !s.d.serialize(out, FPDF_REMOVE_SECURITY))   // (a print service cannot ask for the password)
        { error = L"The document could not be made ready to print."; out.clear(); return false; }
    return true;
}

void localPaper(const std::string& country, double& w, double& h) {
    std::string c;
    for (char ch : country) c += static_cast<char>(toupper(static_cast<unsigned char>(ch)));
    const bool letter = c == "US" || c == "CA" || c == "MX" || c == "PH" || c == "CL" || c == "CO" || c == "VE";
    w = letter ? 612 : papers()[0].w;
    h = letter ? 792 : papers()[0].h;
}

const std::vector<Paper>& papers() {
    static const std::vector<Paper> p = {
        {L"A4", 595.28, 841.89}, {L"Letter", 612, 792}, {L"A3", 841.89, 1190.55}, {L"Legal", 612, 1008},
        {L"Tabloid", 792, 1224}, {L"A5", 419.53, 595.28},
    };
    return p;
}

std::vector<std::array<int, 4>> bookletOrder(int pages, int sheetsPerBundle, Binding binding) {
    std::vector<std::array<int, 4>> out;
    if (pages <= 0) return out;
    const int total = (pages + 3) / 4 * 4;
    const int bundle = sheetsPerBundle > 0 ? sheetsPerBundle * 4 : total;
    for (int base = 0; base < total; base += bundle) {
        const int q = std::min(bundle, total - base);   // pages in this bundle (a multiple of 4)
        for (int i = 0; i < q / 4; ++i) {
            std::array<int, 4> s = {base + q - 1 - 2 * i, base + 2 * i, base + 2 * i + 1, base + q - 2 - 2 * i};
            for (int& k : s) if (k >= pages) k = -1;
            if (binding == Binding::Right) { std::swap(s[0], s[1]); std::swap(s[2], s[3]); }
            out.push_back(s);
        }
    }
    return out;
}

bool booklet(Document& src, const BookletOptions& o, std::vector<unsigned char>& out, std::wstring& error) {
    out.clear();
    std::vector<int> pages = o.pages;
    if (pages.empty()) for (int i = 0; i < src.pageCount(); ++i) pages.push_back(i);
    pages.erase(std::remove_if(pages.begin(), pages.end(), [&](int p) { return p < 0 || p >= src.pageCount(); }), pages.end());
    if (pages.empty()) { error = L"There are no pages to print."; return false; }
    Source s(src);
    if (!s.ok) { error = L"The document could not be read for the booklet."; return false; }
    double fw, fh;
    s.shownSize(pages[0], fw, fh);
    double pw = o.paperW, ph = o.paperH;
    paperOr(pw, ph, fw, fh);
    // the sheet lies landscape, a page on each half
    const double sw = std::max(pw, ph), sh = std::min(pw, ph);
    const double hw = sw / 2, m = std::clamp(o.margin, 0.0, std::min(hw, sh) / 4);
    NewDoc out0;
    if (!out0.d) { error = L"The booklet could not be made."; return false; }
    std::map<int, std::unique_ptr<XObject>> forms;
    const auto order = bookletOrder(static_cast<int>(pages.size()), o.sheetsPerBundle, o.binding);
    int index = 0;
    for (const auto& sheet : order) {
        for (int side = 0; side < 2; ++side) {
            FPDF_PAGE page = api().FPDFPage_New(out0.d, index, sw, sh);
            if (!page) { error = L"The booklet could not be made."; return false; }
            for (int half = 0; half < 2; ++half) {
                const int k = sheet[static_cast<size_t>(side * 2 + half)];
                if (k < 0) continue;
                const int pg = pages[static_cast<size_t>(k)];
                double l, b, r, t;
                int turns;
                if (!s.box(pg, l, b, r, t, turns)) continue;
                double w = r - l, h = t - b;
                if (turns % 2) std::swap(w, h);
                const double sc = std::min((hw - 2 * m) / w, (sh - 2 * m) / h);
                const double x = half * hw + (hw - w * sc) / 2, y = (sh - h * sc) / 2;
                auto& xo = forms[pg];
                if (!xo) xo = std::make_unique<XObject>(out0.d, s.d.handle(), pg);
                if (!xo->x) continue;
                FPDF_PAGEOBJECT form = api().FPDF_NewFormObjectFromXObject(xo->x);
                if (!form) continue;
                placeForm(form, sc, x, y);
                api().FPDFPage_InsertObject(page, form);
            }
            if (side == 1 && o.turnBacks) api().FPDFPage_SetRotation(page, 2);
            api().FPDFPage_GenerateContent(page);
            api().FPDF_ClosePage(page);
            ++index;
        }
    }
    forms.clear();
    if (!save(out0.d, out)) { error = L"The booklet could not be written."; return false; }
    return true;
}

PosterPlan posterPlan(double pageW, double pageH, const PosterOptions& o) {
    double pw = o.paperW, ph = o.paperH;
    paperOr(pw, ph, papers()[0].w, papers()[0].h);
    if (pw > ph) std::swap(pw, ph);   // portrait first
    auto plan = [&](bool landscape) {
        PosterPlan p;
        p.landscape = landscape;
        const double w = landscape ? ph : pw, h = landscape ? pw : ph;
        const double m = std::clamp(o.margin, 0.0, std::min(w, h) / 4);
        const double cw = w - 2 * m, ch = h - 2 * m;
        const double ov = std::clamp(o.overlap, 0.0, std::min(cw, ch) / 3);
        p.scale = o.scale > 0 ? o.scale : 1;
        if (o.across > 0) p.scale = (o.across * (cw - ov) + ov) / pageW;
        p.posterW = pageW * p.scale; p.posterH = pageH * p.scale;
        auto count = [](double size, double content, double overlap) {
            const double n = (size - overlap) / (content - overlap);
            return std::max(1, static_cast<int>(std::ceil(n - 1e-6)));
        };
        p.across = count(p.posterW, cw, ov);
        p.down = count(p.posterH, ch, ov);
        return p;
    };
    if (o.orientation == 1) return plan(false);
    if (o.orientation == 2) return plan(true);
    const PosterPlan a = plan(false), b = plan(true);
    const int na = a.across * a.down, nb = b.across * b.down;
    if (na != nb) return na < nb ? a : b;
    return (pageW > pageH) ? b : a;
}

bool poster(Document& src, const PosterOptions& o, std::vector<unsigned char>& out, std::wstring& error) {
    out.clear();
    if (o.page < 0 || o.page >= src.pageCount()) { error = L"There is no such page."; return false; }
    Source s(src);
    if (!s.ok) { error = L"The document could not be read for the poster."; return false; }
    double l, b, r, t;
    int turns;
    if (!s.box(o.page, l, b, r, t, turns)) { error = L"The page is empty."; return false; }
    double W = r - l, H = t - b;
    if (turns % 2) std::swap(W, H);
    const PosterPlan plan = posterPlan(W, H, o);
    if (plan.across * plan.down > 400) { error = L"The poster would need more than 400 sheets. Make it smaller."; return false; }
    double pw = o.paperW, ph = o.paperH;
    paperOr(pw, ph, papers()[0].w, papers()[0].h);
    if (pw > ph) std::swap(pw, ph);
    if (plan.landscape) std::swap(pw, ph);
    const double m = std::clamp(o.margin, 0.0, std::min(pw, ph) / 4);
    const double cw = pw - 2 * m, ch = ph - 2 * m;
    const double ov = std::clamp(o.overlap, 0.0, std::min(cw, ch) / 3);
    const double sx = cw - ov, sy = ch - ov;
    const double gw = plan.across * sx + ov, gh = plan.down * sy + ov;   // the sheets' content, side by side
    const double gx = (gw - plan.posterW) / 2, gy = (gh - plan.posterH) / 2;   // the poster centred on them
    NewDoc out0;
    if (!out0.d) { error = L"The poster could not be made."; return false; }
    XObject xo(out0.d, s.d.handle(), o.page);
    if (!xo.x) { error = L"The page could not be read for the poster."; return false; }
    const int sheets = plan.across * plan.down;
    for (int row = 0; row < plan.down; ++row) {
        for (int col = 0; col < plan.across; ++col) {
            const int index = row * plan.across + col;
            FPDF_PAGE page = api().FPDFPage_New(out0.d, index, pw, ph);
            if (!page) { error = L"The poster could not be made."; return false; }
            // this sheet shows the part of the poster from (ox, oy), the sheets counted from the top left
            const double ox = col * sx, oy = gh - row * sy - ch;
            FPDF_PAGEOBJECT form = api().FPDF_NewFormObjectFromXObject(xo.x);
            if (form) {
                placeForm(form, plan.scale, m + gx - ox, m + gy - oy);
                api().FPDFPage_InsertObject(page, form);
            }
            api().FPDFPage_GenerateContent(page);
            // only the sheet's content area is printed: the rest is the next sheet's
            const FS_RECTF clip{static_cast<float>(m), static_cast<float>(ph - m), static_cast<float>(pw - m), static_cast<float>(m)};
            api().FPDFPage_TransFormWithClip(page, nullptr, &clip);
            api().FPDF_ClosePage(page);
        }
    }
    // the marks, outside the clip (the pages read again, so the new marks go after the clipped content)
    std::vector<unsigned char> bytes;
    if (!save(out0.d, bytes)) { error = L"The poster could not be written."; return false; }
    if (!o.marks) { out = std::move(bytes); return true; }
    FPDF_DOCUMENT d = api().FPDF_LoadMemDocument64(bytes.data(), bytes.size(), nullptr);
    if (!d) { error = L"The poster could not be written."; return false; }
    const double mark = std::min(m * 0.7, 8 * kMm), gap = std::min(m * 0.15, 1.5 * kMm);
    const double fs = std::clamp(m * 0.28, 4.0, 7.0);
    for (int row = 0; row < plan.down; ++row) {
        for (int col = 0; col < plan.across; ++col) {
            const int index = row * plan.across + col;
            FPDF_PAGE page = api().FPDF_LoadPage(d, index);
            if (!page) continue;
            const double L = m, R = pw - m, B = m, T = ph - m;
            if (m > 2) {
                // cut marks at the corners of the content area, in the margin
                for (double x : {L, R}) { line(page, x, T + gap, x, T + gap + mark, 0.5, 0); line(page, x, B - gap, x, B - gap - mark, 0.5, 0); }
                for (double y : {B, T}) { line(page, L - gap, y, L - gap - mark, y, 0.5, 0); line(page, R + gap, y, R + gap + mark, y, 0.5, 0); }
                // where the next sheet starts: glue it up to this line (the strip to its right and below is printed twice)
                if (col + 1 < plan.across && ov > 0) {
                    line(page, R - ov, T + gap, R - ov, T + gap + mark * 0.6, 0.4, 110);
                    line(page, R - ov, B - gap, R - ov, B - gap - mark * 0.6, 0.4, 110);
                }
                if (row + 1 < plan.down && ov > 0) {
                    line(page, L - gap, B + ov, L - gap - mark * 0.6, B + ov, 0.4, 110);
                    line(page, R + gap, B + ov, R + gap + mark * 0.6, B + ov, 0.4, 110);
                }
                const std::wstring label = L"Poster sheet " + num(index + 1) + L" of " + num(sheets) + L": row " + num(row + 1) + L", column " +
                                           num(col + 1) + L" (" + num(plan.down) + L" \x00D7 " + num(plan.across) + L")";
                const double tw = textWidth(d, label, fs);
                text(d, page, label, std::max(L + mark, (pw - tw) / 2), std::max(1.0, B - gap - fs - 1), fs, 90);
                if (ov > 0 && (col + 1 < plan.across || row + 1 < plan.down)) {
                    const std::wstring glue = L"Trim the margins. The sheets to the right and below overlap this one up to the grey marks.";
                    const double gw2 = textWidth(d, glue, fs);
                    text(d, page, glue, std::max(L + mark, (pw - gw2) / 2), std::min(ph - 1 - fs, T + gap + 1), fs, 120);
                }
            }
            api().FPDFPage_GenerateContent(page);
            api().FPDF_ClosePage(page);
        }
    }
    const bool ok = save(d, out);
    api().FPDF_CloseDocument(d);
    if (!ok) { error = L"The poster could not be written."; return false; }
    return true;
}

} // namespace impose
