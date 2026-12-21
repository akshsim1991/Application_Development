// Dragging items out of the history into other programs (OLE drag and drop): text as text, copied files as files, pictures as a file
// (a readable copy in the private temporary folder, because the stored picture may be encrypted). Always "copy": a drop never moves anything.
#include "app.h"
#include <shlobj.h>

namespace {

class DataObject : public IDataObject {
public:
    virtual ~DataObject() {}
private:
    LONG refs = 1;
    std::vector<FORMATETC> fmts;
    std::vector<std::string> blobs;
public:
    void Add(CLIPFORMAT cf, const void* data, size_t n) {
        FORMATETC f = {cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        fmts.push_back(f);
        blobs.push_back(std::string((const char*)data, n));
    }
    bool Empty() const { return fmts.empty(); }
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == IID_IDataObject) { *ppv = static_cast<IDataObject*>(this); AddRef(); return S_OK; }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&refs); if (!r) delete this; return (ULONG)r; }
    STDMETHODIMP GetData(FORMATETC* f, STGMEDIUM* m) override {
        for (size_t i = 0; i < fmts.size(); i++) {
            if (fmts[i].cfFormat == f->cfFormat && (f->tymed & TYMED_HGLOBAL)) {
                HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, blobs[i].size());
                if (!g) return E_OUTOFMEMORY;
                memcpy(GlobalLock(g), blobs[i].data(), blobs[i].size());
                GlobalUnlock(g);
                m->tymed = TYMED_HGLOBAL;
                m->hGlobal = g;
                m->pUnkForRelease = nullptr;
                return S_OK;
            }
        }
        return DV_E_FORMATETC;
    }
    STDMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    STDMETHODIMP QueryGetData(FORMATETC* f) override {
        for (auto& x : fmts) if (x.cfFormat == f->cfFormat && (f->tymed & TYMED_HGLOBAL)) return S_OK;
        return DV_E_FORMATETC;
    }
    STDMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override { out->ptd = nullptr; return DATA_S_SAMEFORMATETC; }
    STDMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP EnumFormatEtc(DWORD dir, IEnumFORMATETC** e) override {
        if (dir != DATADIR_GET) return E_NOTIMPL;
        return SHCreateStdEnumFmtEtc((UINT)fmts.size(), fmts.data(), e);
    }
    STDMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }
};

class DropSource : public IDropSource {
public:
    virtual ~DropSource() {}
private:
    LONG refs = 1;
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == IID_IDropSource) { *ppv = static_cast<IDropSource*>(this); AddRef(); return S_OK; }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&refs); if (!r) delete this; return (ULONG)r; }
    STDMETHODIMP QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape) return DRAGDROP_S_CANCEL;
        if (!(keys & MK_LBUTTON)) return DRAGDROP_S_DROP;
        return S_OK;
    }
    STDMETHODIMP GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
};

}  // namespace

bool DragSelection(const std::vector<uint64_t>& ids) {
    std::vector<std::wstring> texts, paths;
    for (auto id : ids) {
        Item* it = g_store.Find(id);
        if (!it || (it->flags & F_PROTECTED)) continue;
        if (it->kind == K_PICTURE) paths.push_back(g_store.PlainCopy(*it));
        else if (it->kind == K_FILES) { for (auto& f : g_store.ReadFiles(*it)) if (FileExistsW(f)) paths.push_back(f); }
        else texts.push_back(g_store.ReadText(*it));
    }
    DataObject* obj = new DataObject();
    if (!texts.empty()) {
        std::wstring joined = core::Join(texts, L"\r\n");
        obj->Add(CF_UNICODETEXT, joined.c_str(), (joined.size() + 1) * sizeof(wchar_t));
    }
    if (!paths.empty()) {
        size_t chars = 1;
        for (auto& p : paths) chars += p.size() + 1;
        std::string blob(sizeof(DROPFILES) + chars * sizeof(wchar_t), '\0');
        DROPFILES* df = (DROPFILES*)&blob[0];
        df->pFiles = sizeof(DROPFILES);
        df->fWide = TRUE;
        wchar_t* p = (wchar_t*)(&blob[0] + sizeof(DROPFILES));
        for (auto& f : paths) { memcpy(p, f.c_str(), f.size() * sizeof(wchar_t)); p += f.size() + 1; }
        obj->Add(CF_HDROP, blob.data(), blob.size());
    }
    if (obj->Empty()) { obj->Release(); return false; }
    DropSource* src = new DropSource();
    DWORD effect = DROPEFFECT_NONE;
    HRESULT hr = DoDragDrop(obj, src, DROPEFFECT_COPY, &effect);
    src->Release();
    obj->Release();
    return hr == DRAGDROP_S_DROP && effect != DROPEFFECT_NONE;
}
