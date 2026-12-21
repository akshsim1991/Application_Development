// Thumbnails of pictures for the list and the grid. A background thread makes them (decode the picture, scale it to at most 160 pixels,
// keep a small PNG next to the picture so it is only ever decoded once), and hands the bitmap to the window, which keeps a cache of limited size.
#include "app.h"
#include <condition_variable>
#include <deque>
#include <thread>

namespace {
std::mutex g_mu;
std::condition_variable g_cv;
std::deque<uint64_t> g_queue;
std::set<uint64_t> g_queued;
bool g_started = false, g_quit = false;
HWND g_notify = nullptr;
std::thread g_thread;

bool EncodePng(Gdiplus::Bitmap& bmp, std::string& out) {
    IStream* st = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &st))) return false;
    CLSID png = EncoderFor(L"image/png");
    bool ok = bmp.Save(st, &png, nullptr) == Gdiplus::Ok;
    if (ok) {
        HGLOBAL g = nullptr;
        if (SUCCEEDED(GetHGlobalFromStream(st, &g))) {
            SIZE_T n = GlobalSize(g);
            const char* p = (const char*)GlobalLock(g);
            if (p) { out.assign(p, n); GlobalUnlock(g); } else ok = false;
        } else ok = false;
    }
    st->Release();
    return ok;
}

// Fits the picture into 160x160 (never enlarged).
Gdiplus::Bitmap* Scaled(Gdiplus::Bitmap& src) {
    int w = (int)src.GetWidth(), h = (int)src.GetHeight();
    if (w <= 0 || h <= 0) return nullptr;
    double sc = std::min(1.0, std::min(160.0 / w, 160.0 / h));
    int tw = std::max(1, (int)(w * sc)), th = std::max(1, (int)(h * sc));
    Gdiplus::Bitmap* out = new Gdiplus::Bitmap(tw, th, PixelFormat32bppARGB);
    Gdiplus::Graphics g(out);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.DrawImage(&src, Gdiplus::Rect(0, 0, tw, th), 0, 0, w, h, Gdiplus::UnitPixel);
    return out;
}

void Make(uint64_t id) {
    std::wstring mainPath, thumbPath;
    bool prot = false;
    {
        std::shared_lock<std::shared_mutex> lk(g_store.mu);
        Item* it = g_store.Find(id);
        if (!it || it->kind != K_PICTURE) { PostMessageW(g_notify, WM_THUMB_READY, 0, (LPARAM) new ThumbResult{id, nullptr}); return; }
        mainPath = g_store.MainPath(*it);
        thumbPath = g_store.PathFor(*it, L".thumb.png");
        prot = (it->flags & F_PROTECTED) != 0;
    }
    Gdiplus::Bitmap* result = nullptr;
    std::string bytes;
    if (g_store.ReadStored(thumbPath, bytes)) result = BitmapFromBytes(bytes);          // made before
    if (!result) {
        if (g_store.ReadStored(mainPath, bytes)) {
            std::unique_ptr<Gdiplus::Bitmap> full(BitmapFromBytes(bytes));
            if (full) {
                result = Scaled(*full);
                std::string png;
                if (result && EncodePng(*result, png)) g_store.WriteStored(thumbPath, png, prot);
            }
        }
    }
    PostMessageW(g_notify, WM_THUMB_READY, 0, (LPARAM) new ThumbResult{id, result});
}

void Run() {
    for (;;) {
        uint64_t id;
        {
            std::unique_lock<std::mutex> lk(g_mu);
            g_cv.wait(lk, [] { return g_quit || !g_queue.empty(); });
            if (g_quit) return;
            id = g_queue.front();
            g_queue.pop_front();
        }
        Make(id);
        std::lock_guard<std::mutex> lk(g_mu);
        g_queued.erase(id);
    }
}
}  // namespace

void ThumbRequest(HWND notify, uint64_t id) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_queued.count(id)) return;
    g_notify = notify;
    if (!g_started) { g_started = true; g_thread = std::thread(Run); }
    g_queued.insert(id);
    g_queue.push_back(id);
    g_cv.notify_one();
}

void ThumbClearQueue() {
    std::lock_guard<std::mutex> lk(g_mu);
    g_queue.clear();
    g_queued.clear();
}

void ThumbShutdown() {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_quit = true;
        g_queue.clear();
    }
    g_cv.notify_all();
    if (g_thread.joinable()) g_thread.join();
}
