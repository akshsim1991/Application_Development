#include "blur.hpp"
#include "contentgen.hpp"
#include "image.hpp"
#include "pageobjects.hpp"
#include "pdfium_api.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_set>

namespace blur {
namespace {

struct Rect {
    double l, b, r, t;
    bool overlaps(const Rect& o) const { return std::min(r, o.r) > std::max(l, o.l) && std::min(t, o.t) > std::max(b, o.b); }
    bool contains(const Rect& o, double tol) const { return o.l >= l - tol && o.r <= r + tol && o.b >= b - tol && o.t <= t + tol; }
    bool has(double x, double y) const { return x >= l && x <= r && y >= b && y <= t; }
};

// Page space to the page as shown and back, at 1 pixel to the point (the page's turn and crop box included).
struct Map {
    double a, b, c, d, e, f;      // display = (a*x + c*y + e, b*x + d*y + f)
    double ia, ib, ic, id, ie, iff;   // its inverse
    static Map of(FPDF_PAGE pg, const PageSize& ps) {
        const auto& api = pdfium::api();
        const double S = 1000;   // device units to the point, for precision (PDFium gives whole numbers)
        const int W = static_cast<int>(std::lround(ps.w * S)), H = static_cast<int>(std::lround(ps.h * S));
        int x0, y0, x1, y1, x2, y2;
        api.FPDF_PageToDevice(pg, 0, 0, W, H, 0, 0, 0, &x0, &y0);
        api.FPDF_PageToDevice(pg, 0, 0, W, H, 0, 100, 0, &x1, &y1);
        api.FPDF_PageToDevice(pg, 0, 0, W, H, 0, 0, 100, &x2, &y2);
        Map m;
        m.a = (x1 - x0) / S / 100; m.b = (y1 - y0) / S / 100;
        m.c = (x2 - x0) / S / 100; m.d = (y2 - y0) / S / 100;
        m.e = x0 / S; m.f = y0 / S;
        const double det = m.a * m.d - m.b * m.c;
        m.ia = m.d / det; m.ib = -m.b / det; m.ic = -m.c / det; m.id = m.a / det;
        m.ie = -(m.ia * m.e + m.ic * m.f); m.iff = -(m.ib * m.e + m.id * m.f);
        return m;
    }
    void toDisplay(double x, double y, double& dx, double& dy) const { dx = a * x + c * y + e; dy = b * x + d * y + f; }
    void toPage(double dx, double dy, double& x, double& y) const { x = ia * dx + ic * dy + ie; y = ib * dx + id * dy + iff; }
    // The display rectangle (points) around a page rectangle.
    void displayBox(const Rect& r, double& x0, double& y0, double& x1, double& y1) const {
        double xs[4], ys[4];
        toDisplay(r.l, r.b, xs[0], ys[0]); toDisplay(r.r, r.b, xs[1], ys[1]); toDisplay(r.l, r.t, xs[2], ys[2]); toDisplay(r.r, r.t, xs[3], ys[3]);
        x0 = *std::min_element(xs, xs + 4); x1 = *std::max_element(xs, xs + 4);
        y0 = *std::min_element(ys, ys + 4); y1 = *std::max_element(ys, ys + 4);
    }
};

struct Canvas {
    int w = 0, h = 0;
    double k = 1, x0 = 0, y0 = 0;   // pixels to the point; the display point of its top left corner
    std::vector<unsigned char> px;  // BGRA, rows top first
};

// The page drawn (as shown, without comments) over the display rectangle starting at (x0, y0), w x h pixels.
bool draw(Document& d, int page, double k, double x0, double y0, int w, int h, bool white, Canvas& c) {
    const auto& api = pdfium::api();
    if (w <= 0 || h <= 0 || 1LL * w * h > 40000000LL) return false;
    FPDF_PAGE pg = d.page(page);
    if (!pg) return false;
    c.w = w; c.h = h; c.k = k; c.x0 = x0; c.y0 = y0;
    c.px.assign(static_cast<size_t>(w) * h * 4, 0);
    FPDF_BITMAP b = api.FPDFBitmap_CreateEx(w, h, FPDFBitmap_BGRA, c.px.data(), w * 4);
    if (!b) return false;
    api.FPDFBitmap_FillRect(b, 0, 0, w, h, white ? 0xFFFFFFFF : 0x00000000);
    const PageSize& ps = d.pageSize(page);
    api.FPDF_RenderPageBitmap(b, pg, -static_cast<int>(std::lround(x0 * k)), -static_cast<int>(std::lround(y0 * k)),
                              std::max(1, static_cast<int>(std::lround(ps.w * k))), std::max(1, static_cast<int>(std::lround(ps.h * k))), 0, 0);
    api.FPDFBitmap_Destroy(b);
    return true;
}

// Unreadable: averaged over blocks (the detail is gone, not hidden), then smoothed so it looks like a blur.
void blurCanvas(Canvas& c, int block) {
    block = std::max(2, block);
    const int w = c.w, h = c.h;
    for (int by = 0; by < h; by += block)
        for (int bx = 0; bx < w; bx += block) {
            long sum[4] = {0, 0, 0, 0}, n = 0;
            const int ey = std::min(h, by + block), ex = std::min(w, bx + block);
            for (int y = by; y < ey; ++y)
                for (int x = bx; x < ex; ++x) { const unsigned char* p = &c.px[(static_cast<size_t>(y) * w + x) * 4]; for (int q = 0; q < 4; ++q) sum[q] += p[q]; ++n; }
            for (int y = by; y < ey; ++y)
                for (int x = bx; x < ex; ++x) { unsigned char* p = &c.px[(static_cast<size_t>(y) * w + x) * 4]; for (int q = 0; q < 4; ++q) p[q] = static_cast<unsigned char>(sum[q] / n); }
        }
    // three box blurs, across and down (about a Gaussian), radius half a block
    const int r = std::max(1, block / 2);
    std::vector<unsigned char> tmp(c.px.size());
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < h; ++y)   // across
            for (int q = 0; q < 4; ++q) {
                long acc = 0;
                auto at = [&](int x) { return c.px[(static_cast<size_t>(y) * w + std::clamp(x, 0, w - 1)) * 4 + q]; };
                for (int x = -r; x <= r; ++x) acc += at(x);
                for (int x = 0; x < w; ++x) {
                    tmp[(static_cast<size_t>(y) * w + x) * 4 + q] = static_cast<unsigned char>(acc / (2 * r + 1));
                    acc += at(x + r + 1) - at(x - r);
                }
            }
        for (int x = 0; x < w; ++x)   // down
            for (int q = 0; q < 4; ++q) {
                long acc = 0;
                auto at = [&](int y) { return tmp[(static_cast<size_t>(std::clamp(y, 0, h - 1)) * w + x) * 4 + q]; };
                for (int y = -r; y <= r; ++y) acc += at(y);
                for (int y = 0; y < h; ++y) {
                    c.px[(static_cast<size_t>(y) * w + x) * 4 + q] = static_cast<unsigned char>(acc / (2 * r + 1));
                    acc += at(y + r + 1) - at(y - r);
                }
            }
    }
}

// A new picture object holding the canvas, placed where the canvas is on the page (any turn of the page).
FPDF_PAGEOBJECT pictureOf(Document& d, FPDF_PAGE& pg, const Canvas& c, const Map& m, std::vector<std::vector<unsigned char>>& keep) {
    const auto& api = pdfium::api();
    FPDF_PAGEOBJECT img = api.FPDFPageObj_NewImageObj(d.handle());
    if (!img) return nullptr;
    bool alpha = false, colours = false;
    std::unordered_set<uint32_t> seen;
    for (size_t i = 0; i < c.px.size(); i += 4) {
        if (c.px[i + 3] < 255) alpha = true;
        if (!colours && seen.size() < 3000) seen.insert(c.px[i] | (c.px[i + 1] << 8) | (c.px[i + 2] << 16));
    }
    colours = seen.size() >= 3000;   // smooth colours (a blur, a photograph): JPEG keeps it small
    bool loaded = false;
    if (!alpha && colours) {
        std::vector<unsigned char> jpeg;
        if (image::encode(c.px.data(), c.w, c.h, c.w * 4, image::Format::Jpeg, 88, false, jpeg) && !jpeg.empty()) {
            struct Access : FPDF_FILEACCESS { std::vector<unsigned char> data; } acc;
            acc.data = std::move(jpeg);
            acc.m_FileLen = static_cast<unsigned long>(acc.data.size());
            acc.m_Param = &acc;
            acc.m_GetBlock = [](void* param, unsigned long pos, unsigned char* buf, unsigned long size) -> int {
                auto* a = static_cast<Access*>(param);
                if (pos + size > a->data.size()) return 0;
                std::copy(a->data.begin() + pos, a->data.begin() + pos + size, buf);
                return 1;
            };
            loaded = api.FPDFImageObj_LoadJpegFileInline(&pg, 1, img, &acc) != 0;
        }
    }
    if (!loaded) {
        keep.push_back(c.px);   // (alive until the page content is written)
        FPDF_BITMAP b = api.FPDFBitmap_CreateEx(c.w, c.h, alpha ? FPDFBitmap_BGRA : FPDFBitmap_BGRx, keep.back().data(), c.w * 4);
        if (b) { loaded = api.FPDFImageObj_SetBitmap(&pg, 1, img, b) != 0; api.FPDFBitmap_Destroy(b); }
    }
    if (!loaded) { api.FPDFPageObj_Destroy(img); return nullptr; }
    // the picture's corners: its bottom left, bottom right and top left on the page (rows go down the display)
    double ox, oy, rx, ry, tx, ty;
    m.toPage(c.x0, c.y0 + c.h / c.k, ox, oy);
    m.toPage(c.x0 + c.w / c.k, c.y0 + c.h / c.k, rx, ry);
    m.toPage(c.x0, c.y0, tx, ty);
    api.FPDFImageObj_SetMatrix(img, rx - ox, ry - oy, tx - ox, ty - oy, ox, oy);
    return img;
}

// Which objects (by index) are switched off while one is drawn alone; put back afterwards.
struct Alone {
    FPDF_PAGE pg;
    std::vector<FPDF_PAGEOBJECT> off;
    Alone(FPDF_PAGE p, int keepIndex) : pg(p) {
        const auto& api = pdfium::api();
        for (int i = 0, n = api.FPDFPage_CountObjects(pg); i < n; ++i) {
            if (i == keepIndex) continue;
            FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
            FPDF_BOOL active = 1;
            if (o && api.FPDFPageObj_GetIsActive(o, &active) && active) { api.FPDFPageObj_SetIsActive(o, false); off.push_back(o); }
        }
    }
    ~Alone() { for (FPDF_PAGEOBJECT o : off) pdfium::api().FPDFPageObj_SetIsActive(o, true); }
};

// Redraws object `index` as a picture of itself, with the part in the area taken from the blurred area. True when the
// picture took its place.
bool redraw(Document& d, int page, FPDF_PAGE& pg, int index, const Rect& bounds, const Rect& area, const Canvas& blurred, const Map& m,
            std::vector<std::vector<unsigned char>>& keep) {
    const auto& api = pdfium::api();
    FPDF_PAGEOBJECT obj = api.FPDFPage_GetObject(pg, index);
    if (!obj) return false;
    double dpi = 200;
    unsigned iw = 0, ih = 0;
    if (api.FPDFPageObj_GetType(obj) == FPDF_PAGEOBJ_IMAGE && api.FPDFImageObj_GetImagePixelSize(obj, &iw, &ih) && iw && ih)
        dpi = std::max(iw / std::max(1.0, (bounds.r - bounds.l) / 72), ih / std::max(1.0, (bounds.t - bounds.b) / 72));
    dpi = std::clamp(dpi, 96.0, 300.0);
    double k = dpi / 72;
    double x0, y0, x1, y1;
    m.displayBox(bounds, x0, y0, x1, y1);
    const PageSize& ps = d.pageSize(page);
    x0 = std::max(0.0, x0); y0 = std::max(0.0, y0); x1 = std::min<double>(ps.w, x1); y1 = std::min<double>(ps.h, y1);   // (the part on the page)
    if (x1 - x0 < 0.5 || y1 - y0 < 0.5) return false;
    if ((x1 - x0) * k * (y1 - y0) * k > 20000000.0) k = std::sqrt(20000000.0 / ((x1 - x0) * (y1 - y0)));
    x0 = std::floor(x0 * k) / k; y0 = std::floor(y0 * k) / k;
    const int w = static_cast<int>(std::ceil((x1 - x0) * k)), h = static_cast<int>(std::ceil((y1 - y0) * k));
    Canvas c;
    {
        Alone alone(pg, index);
        if (!draw(d, page, k, x0, y0, w, h, false, c)) return false;
    }
    // the part in the area: the blurred picture's pixels instead (nothing of the object's own is left there)
    double ax0, ay0, ax1, ay1;
    m.displayBox(area, ax0, ay0, ax1, ay1);
    for (int y = 0; y < h; ++y) {
        const double dy = y0 + (y + 0.5) / k;
        if (dy < ay0 || dy > ay1) continue;
        for (int x = 0; x < w; ++x) {
            const double dx = x0 + (x + 0.5) / k;
            if (dx < ax0 || dx > ax1) continue;
            unsigned char* p = &c.px[(static_cast<size_t>(y) * w + x) * 4];
            const int bx = std::clamp(static_cast<int>((dx - blurred.x0) * blurred.k), 0, blurred.w - 1);
            const int by = std::clamp(static_cast<int>((dy - blurred.y0) * blurred.k), 0, blurred.h - 1);
            const unsigned char* s = &blurred.px[(static_cast<size_t>(by) * blurred.w + bx) * 4];
            if (p[3] == 0) continue;   // (outside the object's own shape: stays clear)
            p[0] = s[0]; p[1] = s[1]; p[2] = s[2]; p[3] = 255;
        }
    }
    FPDF_PAGEOBJECT img = pictureOf(d, pg, c, m, keep);
    if (!img) return false;
    if (!api.FPDFPage_InsertObjectAtIndex(pg, img, static_cast<size_t>(index))) { api.FPDFPageObj_Destroy(img); return false; }
    FPDF_PAGEOBJECT old = api.FPDFPage_GetObject(pg, index + 1);
    if (old && api.FPDFPage_RemoveObject(pg, old)) api.FPDFPageObj_Destroy(old);
    return true;
}

struct Run { std::wstring text; double x0 = 0, x1 = 0, ox = 0, oy = 0, size = 0; bool level = true, open = true; };

Rect boundsOf(FPDF_PAGEOBJECT o) {
    float l = 0, b = 0, r = 0, t = 0;
    pdfium::api().FPDFPageObj_GetBounds(o, &l, &b, &r, &t);
    return {l, b, r, t};
}

// Opens groups (form XObjects) that hold text and reach into the area, so their text can be taken out letter by letter.
void openGroups(Document& d, int page, const Rect& area) {
    const auto& api = pdfium::api();
    for (int round = 0; round < 12; ++round) {
        FPDF_PAGE pg = d.page(page);
        if (!pg) return;
        bool opened = false;
        for (int i = api.FPDFPage_CountObjects(pg) - 1; i >= 0 && !opened; --i) {
            FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
            if (!o || api.FPDFPageObj_GetType(o) != FPDF_PAGEOBJ_FORM) continue;
            const Rect r = boundsOf(o);
            if (!r.overlaps(area)) continue;
            const double x = (std::max(r.l, area.l) + std::min(r.r, area.r)) / 2, y = (std::max(r.b, area.b) + std::min(r.t, area.t)) / 2;
            opened = pageobj::unwrapFormAt(d, page, x, y);
        }
        if (!opened) return;
    }
}

// Words of a text object that was redrawn as a picture, put back as invisible text over their letters (as recognised
// text lies over a scan), so the line can still be searched, selected and copied. Level Latin text only.
void findable(Document& d, FPDF_PAGE pg, const PageSize& ps, const Map& m, const std::vector<Run>& runs) {
    const auto& api = pdfium::api();
    for (const Run& run : runs) {
        std::wstring text = run.text;
        while (!text.empty() && text.back() == L' ') text.pop_back();
        if (text.empty() || !run.level || run.size < 1 || !pageobj::isLatin(text)) continue;
        FPDF_PAGEOBJECT o = pageobj::newText(d, "Helvetica", run.size, text, 0, 100);
        if (!o) continue;
        float l, b, r, t;
        if (!api.FPDFPageObj_GetBounds(o, &l, &b, &r, &t) || r - l < 0.1f) { api.FPDFPageObj_Destroy(o); continue; }
        double dx0, dy0, dx1, dy1;
        m.toDisplay(run.ox, run.oy, dx0, dy0);
        m.toDisplay(run.x1, run.oy, dx1, dy1);
        const double sx = std::clamp(std::hypot(dx1 - dx0, dy1 - dy0) / (r - l), 0.15, 6.0);
        api.FPDFTextObj_SetTextRenderMode(o, FPDF_TEXTRENDERMODE_INVISIBLE);
        pageobj::placeScaled(pg, o, ps.w, ps.h, dx0, dy0, sx);
        api.FPDFPage_InsertObject(pg, o);
    }
}

int blurArea(Document& d, int page, const Rect& area, Result& res, std::vector<std::vector<unsigned char>>& keep) {
    const auto& api = pdfium::api();
    FPDF_PAGE pg = d.page(page);
    if (!pg) return 0;
    const PageSize& ps = d.pageSize(page);
    const Map m = Map::of(pg, ps);
    // 1. the area as it looks, blurred
    const double k = 150.0 / 72;
    double x0, y0, x1, y1;
    m.displayBox(area, x0, y0, x1, y1);
    x0 = std::floor(x0 * k) / k; y0 = std::floor(y0 * k) / k;
    const int w = std::max(1, static_cast<int>(std::ceil((x1 - x0) * k))), h = std::max(1, static_cast<int>(std::ceil((y1 - y0) * k)));
    Canvas blurred;
    if (!draw(d, page, k, x0, y0, w, h, true, blurred)) return 0;
    // blocks about as tall as the text in it (a line's worth): no letter keeps a shape of its own to be matched against a
    // font (as small blocks can be), however the blur is looked at
    const double blockPt = std::clamp(0.8 * std::min(x1 - x0, y1 - y0), 6.0, 16.0);
    blurCanvas(blurred, static_cast<int>(std::lround(blockPt * k)));
    // 2. what is under it, out of the file
    std::map<FPDF_PAGEOBJECT, std::pair<int, int>> letters;   // text objects: letters in the area, letters outside it
    std::map<FPDF_PAGEOBJECT, std::vector<Run>> runs;          // and their letters outside it, as words to keep findable
    if (FPDF_TEXTPAGE tp = d.text(page)) {
        FPDF_PAGEOBJECT last = nullptr;
        for (int i = 0, n = api.FPDFText_CountChars(tp); i < n; ++i) {
            FPDF_PAGEOBJECT o = api.FPDFText_GetTextObject(tp, i);
            const unsigned u = api.FPDFText_GetUnicode(tp, i);
            const bool generated = api.FPDFText_IsGenerated(tp, i) == 1;
            if (u == '\r' || u == '\n') { last = nullptr; continue; }
            if (u == ' ' || generated || !o) {   // (spaces have no ink): between letters of one object, part of its word run
                if (last && !runs[last].empty() && runs[last].back().open) runs[last].back().text += L' ';
                continue;
            }
            double l, r, b, t;
            if (!api.FPDFText_GetCharBox(tp, i, &l, &r, &b, &t) || (r - l < 0.01 && t - b < 0.01)) continue;
            const Rect c{l, b, r, t};
            auto& rs = runs[o];
            if (last != o) for (Run& x : rs) x.open = false;
            last = o;
            if (c.overlaps(area)) { ++letters[o].first; if (!rs.empty()) rs.back().open = false; continue; }
            ++letters[o].second;
            double ox = l, oy = b;
            api.FPDFText_GetCharOrigin(tp, i, &ox, &oy);
            if (rs.empty() || !rs.back().open) {
                Run nr;
                nr.x0 = l; nr.ox = ox; nr.oy = oy;
                FS_MATRIX mx{1, 0, 0, 1, 0, 0};
                api.FPDFText_GetMatrix(tp, i, &mx);
                nr.size = api.FPDFText_GetFontSize(tp, i) * std::hypot(mx.c, mx.d);
                nr.level = std::fabs(mx.b) < 0.01 * std::fabs(mx.a) && mx.a > 0;
                rs.push_back(nr);
            }
            rs.back().text += static_cast<wchar_t>(u);
            rs.back().x1 = r;
        }
    }
    const double tol = 0.75;
    const double areaSize = (area.r - area.l) * (area.t - area.b);
    for (int i = api.FPDFPage_CountObjects(pg) - 1; i >= 0; --i) {
        FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
        if (!o) continue;
        const Rect r = boundsOf(o);
        if (!r.overlaps(area)) continue;
        const int type = api.FPDFPageObj_GetType(o);
        if (type == FPDF_PAGEOBJ_TEXT) {
            const auto it = letters.find(o);
            const int in = it == letters.end() ? 0 : it->second.first, out = it == letters.end() ? 0 : it->second.second;
            if (in == 0 && !area.contains(r, tol)) continue;   // its letters stop short of the area
            if (out == 0 || area.contains(r, tol)) {
                if (api.FPDFPage_RemoveObject(pg, o)) { api.FPDFPageObj_Destroy(o); ++res.textRemoved; }
                continue;
            }
            if (redraw(d, page, pg, i, r, area, blurred, m, keep)) ++res.redrawn;
            else if (api.FPDFPage_RemoveObject(pg, o)) { api.FPDFPageObj_Destroy(o); ++res.textRemoved; }   // (rather gone than left readable)
            findable(d, pg, ps, m, runs[o]);   // its words outside the area: still found by Find and copied
            continue;
        }
        if (area.contains(r, tol)) {
            if (api.FPDFPage_RemoveObject(pg, o)) { api.FPDFPageObj_Destroy(o); ++res.removed; }
            continue;
        }
        const double size = (r.r - r.l) * (r.t - r.b);
        if (type == FPDF_PAGEOBJ_PATH && size > 6 * areaSize) continue;   // a page background or a frame: nothing of its own to hide
        if (redraw(d, page, pg, i, r, area, blurred, m, keep)) ++res.redrawn;
    }
    // 3. the blurred picture on top
    FPDF_PAGEOBJECT img = pictureOf(d, pg, blurred, m, keep);
    if (!img) return 0;
    api.FPDFPage_InsertObject(pg, img);
    return 1;
}

} // namespace

Result apply(Document& d, const std::vector<Area>& areasIn) {
    Result res;
    std::map<int, std::vector<Rect>> byPage;
    for (const Area& a : areasIn) {
        if (a.page < 0 || a.page >= d.pageCount()) continue;
        Rect r{std::min(a.left, a.right), std::min(a.bottom, a.top), std::max(a.left, a.right), std::max(a.bottom, a.top)};
        if (r.r - r.l < 2 || r.t - r.b < 2) continue;
        byPage[a.page].push_back(r);
    }
    if (byPage.empty()) { res.error = L"Mark what to blur first: select text, pick a picture, or draw a box."; return res; }
    const size_t depth = d.undoDepth();
    for (auto& [page, rects] : byPage)
        for (const Rect& r : rects) openGroups(d, page, r);   // (each opened group is a step of its own; all are one step below)
    d.beginChange(L"Blur out");
    std::vector<std::vector<unsigned char>> keep;   // picture pixels, alive until each page's content is written
    for (auto& [page, rects] : byPage) {
        int done = 0;
        for (const Rect& r : rects) { done += blurArea(d, page, r, res, keep); d.resetText(page); }
        if (!done) continue;
        FPDF_PAGE pg = d.page(page);
        if (!pg || !contentgen::generate(d, pg)) {
            d.rollbackChange();
            for (auto& kv : byPage) d.resetText(kv.first);
            res = Result();
            res.error = L"The page could not be written with the blurred parts. Nothing was changed.";
            return res;
        }
        d.resetText(page);
        res.areas += done;
        keep.clear();
    }
    if (res.areas == 0) {
        d.cancelChange();
        res.error = L"Nothing could be blurred there.";
        return res;
    }
    if (d.undoDepth() > depth + 1) d.mergeChangesSince(depth, L"Blur out");
    return res;
}

std::vector<Area> findText(Document& d, const std::wstring& query, bool matchCase) {
    std::vector<Area> out;
    if (query.empty()) return out;
    const auto& api = pdfium::api();
    std::vector<unsigned short> q;
    for (wchar_t c : query) {
        if (sizeof(wchar_t) == 4 && static_cast<unsigned>(c) > 0xFFFF) {
            const unsigned v = static_cast<unsigned>(c) - 0x10000;
            q.push_back(static_cast<unsigned short>(0xD800 + (v >> 10)));
            q.push_back(static_cast<unsigned short>(0xDC00 + (v & 0x3FF)));
        } else q.push_back(static_cast<unsigned short>(c));
    }
    q.push_back(0);
    for (int p = 0; p < d.pageCount(); ++p) {
        FPDF_TEXTPAGE tp = d.text(p);
        if (!tp) continue;
        FPDF_SCHHANDLE s = api.FPDFText_FindStart(tp, q.data(), matchCase ? FPDF_MATCHCASE : 0, 0);
        if (!s) continue;
        while (api.FPDFText_FindNext(s)) {
            const int start = api.FPDFText_GetSchResultIndex(s), count = api.FPDFText_GetSchCount(s);
            const int n = api.FPDFText_CountRects(tp, start, count);
            for (int i = 0; i < n; ++i) {
                double l, t, r, b;
                if (!api.FPDFText_GetRect(tp, i, &l, &t, &r, &b)) continue;
                const double pad = std::max(1.0, (t - b) * 0.15);
                out.push_back({p, l - pad, b - pad, r + pad, t + pad});
            }
        }
        api.FPDFText_FindClose(s);
    }
    return out;
}

} // namespace blur
