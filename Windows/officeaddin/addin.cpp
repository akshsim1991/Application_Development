// Feather PDF's add-in for Microsoft Word, Excel and PowerPoint (Windows): a "Create PDF" button in the Home tab. It
// has Office save the document (the whole document, workbook or presentation) as a PDF next to it, with Office's own
// PDF export, and opens the PDF in Feather PDF. Nothing leaves the PC.
//
// A COM add-in in plain C++: IDTExtensibility2 (Office starts and stops it) and IRibbonExtensibility (the button), the
// button's click arriving through IDispatch by name. Built twice, 64-bit and 32-bit (Office of either kind), and
// registered for the user by Feather PDF (Windows/src/officeaddin.hpp). It sits next to FeatherPDF.exe.
//
// For the check without Office (tests/windows/officecheck.py): the same calls a fake Office makes;
// FEATHER_OFFICE_TEST_LOG=file writes what would be opened instead of opening it, and FEATHER_OFFICE_TEST_ANSWER=6/7/2
// answers the "replace it?" question (Yes, No, Cancel) without showing it.
#include <windows.h>
#include <ole2.h>
#include <oleauto.h>
#include <shlobj.h>
#include <shellapi.h>
#include <new>
#include <string>
#include <vector>

namespace {

HMODULE g_module = nullptr;
LONG g_objects = 0, g_locks = 0;

// {7A1E6F3C-5B2D-4C8A-9E41-3F6D2B8C9A17}
const CLSID kClsid = {0x7a1e6f3c, 0x5b2d, 0x4c8a, {0x9e, 0x41, 0x3f, 0x6d, 0x2b, 0x8c, 0x9a, 0x17}};
const IID kIidExtensibility = {0xb65ad801, 0xabaf, 0x11d0, {0xbb, 0x8b, 0x00, 0xa0, 0xc9, 0x0f, 0x27, 0x44}};   // IDTExtensibility2
const IID kIidRibbon = {0x000c0396, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};         // IRibbonExtensibility

struct IDTExtensibility2 : public IDispatch {
    virtual HRESULT STDMETHODCALLTYPE OnConnection(IDispatch* application, int connectMode, IDispatch* addInInst, SAFEARRAY** custom) = 0;
    virtual HRESULT STDMETHODCALLTYPE OnDisconnection(int removeMode, SAFEARRAY** custom) = 0;
    virtual HRESULT STDMETHODCALLTYPE OnAddInsUpdate(SAFEARRAY** custom) = 0;
    virtual HRESULT STDMETHODCALLTYPE OnStartupComplete(SAFEARRAY** custom) = 0;
    virtual HRESULT STDMETHODCALLTYPE OnBeginShutdown(SAFEARRAY** custom) = 0;
};

struct IRibbonExtensibility : public IDispatch {
    virtual HRESULT STDMETHODCALLTYPE GetCustomUI(BSTR ribbonId, BSTR* ribbonXml) = 0;
};

// The button: in the Home tab of each of the three, with Office's own PDF picture.
const wchar_t* const kRibbon =
    L"<customUI xmlns=\"http://schemas.microsoft.com/office/2009/07/customui\"><ribbon><tabs><tab idMso=\"TabHome\">"
    L"<group id=\"FeatherPdfGroup\" label=\"Feather PDF\">"
    L"<button id=\"FeatherPdfCreate\" label=\"Create PDF\" size=\"large\" imageMso=\"FileSaveAsPdfOrXps\" onAction=\"OnCreatePdf\""
    L" screentip=\"Create a PDF with Feather PDF\""
    L" supertip=\"Saves this document as a PDF next to it (with Office's own PDF export) and opens it in Feather PDF, to sign, protect, compress, combine or edit it. Everything stays on this PC.\"/>"
    L"</group></tab></tabs></ribbon></customUI>";

enum : DISPID { kOnConnection = 1, kOnDisconnection, kOnAddInsUpdate, kOnStartupComplete, kOnBeginShutdown, kOnCreatePdf = 1001 };

// ---- calling Office by name ----

struct Var {
    VARIANT v;
    Var() { VariantInit(&v); }
    explicit Var(const std::wstring& s) { VariantInit(&v); v.vt = VT_BSTR; v.bstrVal = SysAllocString(s.c_str()); }
    explicit Var(long n) { VariantInit(&v); v.vt = VT_I4; v.lVal = n; }
    static Var boolean(bool b) { Var x; x.v.vt = VT_BOOL; x.v.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE; return x; }
    Var(const Var& o) { VariantInit(&v); VariantCopy(&v, const_cast<VARIANT*>(&o.v)); }
    Var& operator=(const Var& o) { if (this != &o) { VariantClear(&v); VariantCopy(&v, const_cast<VARIANT*>(&o.v)); } return *this; }
    ~Var() { VariantClear(&v); }
    IDispatch* dispatch() const { return v.vt == VT_DISPATCH ? v.pdispVal : nullptr; }
    std::wstring text() const {
        VARIANT t; VariantInit(&t);
        std::wstring r;
        if (SUCCEEDED(VariantChangeType(&t, const_cast<VARIANT*>(&v), 0, VT_BSTR)) && t.bstrVal) r = t.bstrVal;
        VariantClear(&t);
        return r;
    }
};

bool invoke(IDispatch* obj, WORD kind, const wchar_t* name, std::vector<Var> args, Var* result, std::wstring& error) {
    if (!obj) { error = L"Office did not answer."; return false; }
    DISPID id;
    LPOLESTR n = const_cast<LPOLESTR>(name);
    if (FAILED(obj->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id))) { error = std::wstring(L"Office has no ") + name + L"."; return false; }
    std::vector<VARIANT> rev;   // automation takes the arguments last first
    for (auto it = args.rbegin(); it != args.rend(); ++it) rev.push_back(it->v);
    DISPPARAMS dp{rev.empty() ? nullptr : rev.data(), nullptr, static_cast<UINT>(rev.size()), 0};
    EXCEPINFO ex{};
    VARIANT res; VariantInit(&res);
    const HRESULT hr = obj->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, kind, &dp, &res, &ex, nullptr);
    if (FAILED(hr)) {
        error = ex.bstrDescription ? std::wstring(ex.bstrDescription) : std::wstring(name) + L" did not work (error " + std::to_wstring(static_cast<long>(hr)) + L").";
        if (ex.bstrDescription) SysFreeString(ex.bstrDescription);
        if (ex.bstrSource) SysFreeString(ex.bstrSource);
        if (ex.bstrHelpFile) SysFreeString(ex.bstrHelpFile);
        VariantClear(&res);
        return false;
    }
    if (result) { VariantClear(&result->v); result->v = res; } else VariantClear(&res);
    return true;
}
bool call(IDispatch* o, const wchar_t* n, std::vector<Var> a, Var* r, std::wstring& e) { return invoke(o, DISPATCH_METHOD, n, std::move(a), r, e); }
bool get(IDispatch* o, const wchar_t* n, Var* r, std::wstring& e) { return invoke(o, DISPATCH_PROPERTYGET, n, {}, r, e); }

// ---- files ----

std::wstring env(const wchar_t* name) {
    wchar_t buf[4096];
    const DWORD n = GetEnvironmentVariableW(name, buf, 4096);
    return n > 0 && n < 4096 ? std::wstring(buf) : std::wstring();
}

bool exists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring withoutExtension(const std::wstring& name) {
    const size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos || dot == 0 ? name : name.substr(0, dot);
}

std::wstring documentsFolder() {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p)) && p) r = p;
    if (p) CoTaskMemFree(p);
    return r;
}

int ask(const std::wstring& text, UINT buttons) {
    const std::wstring answer = env(L"FEATHER_OFFICE_TEST_ANSWER");
    if (!answer.empty()) return _wtoi(answer.c_str());
    return MessageBoxW(GetActiveWindow(), text.c_str(), L"Feather PDF", buttons | MB_ICONQUESTION | MB_SETFOREGROUND);
}

void tell(const std::wstring& text) {
    if (!env(L"FEATHER_OFFICE_TEST_LOG").empty()) {   // (the check: written to the log, no one to press OK)
        HANDLE h = CreateFileW(env(L"FEATHER_OFFICE_TEST_LOG").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            const std::wstring line = L"message " + text + L"\r\n";
            DWORD w;
            WriteFile(h, line.data(), static_cast<DWORD>(line.size() * sizeof(wchar_t)), &w, nullptr);
            CloseHandle(h);
        }
        return;
    }
    MessageBoxW(GetActiveWindow(), text.c_str(), L"Feather PDF", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
}

// Opens the PDF in Feather PDF (FeatherPDF.exe, next to this add-in).
void openInFeather(const std::wstring& pdf) {
    wchar_t self[MAX_PATH * 2] = L"";
    GetModuleFileNameW(g_module, self, MAX_PATH * 2);
    std::wstring exe = self;
    exe = exe.substr(0, exe.find_last_of(L'\\') + 1) + L"FeatherPDF.exe";
    const std::wstring log = env(L"FEATHER_OFFICE_TEST_LOG");
    if (!log.empty()) {
        HANDLE h = CreateFileW(log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            const std::wstring line = L"open " + pdf + L"\r\n";
            DWORD w;
            WriteFile(h, line.data(), static_cast<DWORD>(line.size() * sizeof(wchar_t)), &w, nullptr);
            CloseHandle(h);
        }
        return;
    }
    if (!exists(exe)) { tell(L"The PDF is saved:\n" + pdf + L"\n\nFeather PDF itself was not found next to its Office add-in (" + exe + L"). Install Feather PDF again."); return; }
    const std::wstring args = L"\"" + pdf + L"\"";
    ShellExecuteW(nullptr, L"open", exe.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
}

// ---- the add-in ----

class AddIn final : public IDTExtensibility2, public IRibbonExtensibility {
public:
    AddIn() { InterlockedIncrement(&g_objects); }
    ~AddIn() { if (app_) app_->Release(); InterlockedDecrement(&g_objects); }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDispatch) || IsEqualIID(riid, kIidExtensibility)) *out = static_cast<IDTExtensibility2*>(this);
        else if (IsEqualIID(riid, kIidRibbon)) *out = static_cast<IRibbonExtensibility*>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG n = InterlockedDecrement(&refs_);
        if (n == 0) delete this;
        return static_cast<ULONG>(n);
    }

    // IDispatch: Office calls the button's action by its name ("OnCreatePdf"); the two interfaces' own methods may
    // come this way too.
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* n) override { if (n) *n = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count, LCID, DISPID* ids) override {
        static const struct { const wchar_t* name; DISPID id; } known[] = {
            {L"OnConnection", kOnConnection}, {L"OnDisconnection", kOnDisconnection}, {L"OnAddInsUpdate", kOnAddInsUpdate},
            {L"OnStartupComplete", kOnStartupComplete}, {L"OnBeginShutdown", kOnBeginShutdown}, {L"GetCustomUI", kOnConnection},
            {L"OnCreatePdf", kOnCreatePdf}};
        HRESULT hr = S_OK;
        for (UINT i = 0; i < count; ++i) {
            ids[i] = DISPID_UNKNOWN;
            for (const auto& k : known) if (lstrcmpiW(names[i], k.name) == 0) ids[i] = k.id;
            if (ids[i] == DISPID_UNKNOWN) hr = DISP_E_UNKNOWNNAME;
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS* p, VARIANT* result, EXCEPINFO*, UINT*) override {
        const UINT n = p ? p->cArgs : 0;
        auto arg = [&](UINT i) -> VARIANT* { return i < n ? &p->rgvarg[n - 1 - i] : nullptr; };   // (the first is last)
        switch (id) {
            case kOnConnection:   // OnConnection(Application, ...) has 4 arguments; GetCustomUI(RibbonID) has 1 (the same number)
                if (n == 1) {
                    BSTR xml = nullptr;
                    GetCustomUI(nullptr, &xml);
                    if (result) { VariantInit(result); result->vt = VT_BSTR; result->bstrVal = xml; } else SysFreeString(xml);
                    return S_OK;
                }
                if (VARIANT* a = arg(0)) return OnConnection(a->vt == VT_DISPATCH ? a->pdispVal : nullptr, 0, nullptr, nullptr);
                return S_OK;
            case kOnDisconnection: return OnDisconnection(0, nullptr);
            case kOnAddInsUpdate: case kOnStartupComplete: case kOnBeginShutdown: return S_OK;
            case kOnCreatePdf: createPdf(); return S_OK;
            default: return DISP_E_MEMBERNOTFOUND;
        }
    }

    // IDTExtensibility2
    HRESULT STDMETHODCALLTYPE OnConnection(IDispatch* application, int, IDispatch*, SAFEARRAY**) override {
        if (app_) app_->Release();
        app_ = application;
        if (app_) app_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDisconnection(int, SAFEARRAY**) override {
        if (app_) { app_->Release(); app_ = nullptr; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnAddInsUpdate(SAFEARRAY**) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnStartupComplete(SAFEARRAY**) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnBeginShutdown(SAFEARRAY**) override { return S_OK; }

    // IRibbonExtensibility
    HRESULT STDMETHODCALLTYPE GetCustomUI(BSTR, BSTR* xml) override {
        if (!xml) return E_POINTER;
        *xml = SysAllocString(kRibbon);
        return S_OK;
    }

private:
    // Create PDF: the document Office shows, as a PDF next to it (in Documents when it was never saved), then opened.
    void createPdf() {
        std::wstring e;
        Var name;
        if (!get(app_, L"Name", &name, e)) { tell(L"Office did not say which program it is: " + e); return; }
        const std::wstring program = name.text();
        enum { Word, Excel, PowerPoint } kind;
        const wchar_t* collection;
        if (program.find(L"Word") != std::wstring::npos) { kind = Word; collection = L"ActiveDocument"; }
        else if (program.find(L"Excel") != std::wstring::npos) { kind = Excel; collection = L"ActiveWorkbook"; }
        else if (program.find(L"PowerPoint") != std::wstring::npos) { kind = PowerPoint; collection = L"ActivePresentation"; }
        else { tell(L"Create PDF works in Word, Excel and PowerPoint (this is " + program + L")."); return; }
        Var doc, dir, docName;
        if (!get(app_, collection, &doc, e) || !doc.dispatch()) {
            tell(std::wstring(L"Open a ") + (kind == Word ? L"document" : kind == Excel ? L"workbook" : L"presentation") + L" first, then click Create PDF.");
            return;
        }
        get(doc.dispatch(), L"Path", &dir, e);
        get(doc.dispatch(), L"Name", &docName, e);
        std::wstring folder = dir.text();
        if (folder.empty() || folder.rfind(L"http", 0) == 0) folder = documentsFolder();   // never saved, or kept online: in Documents
        if (!folder.empty() && folder.back() != L'\\') folder += L'\\';
        const std::wstring base = folder + withoutExtension(docName.text().empty() ? L"Document" : docName.text());
        std::wstring pdf = base + L".pdf";
        if (exists(pdf)) {
            const int a = ask(L"\"" + pdf.substr(pdf.find_last_of(L'\\') + 1) + L"\" is already there, next to the document.\n\n"
                              L"Yes: replace it with the PDF of the document as it is now.\nNo: keep it and make another next to it.", MB_YESNOCANCEL);
            if (a == IDCANCEL) return;
            if (a == IDNO) for (int i = 2; exists(pdf) && i < 1000; ++i) pdf = base + L" (" + std::to_wstring(i) + L").pdf";
        }
        bool ok;
        if (kind == Word)
            // ExportAsFixedFormat(OutputFileName, wdExportFormatPDF, OpenAfterExport, wdExportOptimizeForPrint, wdExportAllDocument,
            //   From, To, wdExportDocumentContent, IncludeDocProps, KeepIRM, wdExportCreateHeadingBookmarks, DocStructureTags,
            //   BitmapMissingFonts, UseISO19005_1)
            ok = call(doc.dispatch(), L"ExportAsFixedFormat", {Var(pdf), Var(17L), Var::boolean(false), Var(0L), Var(0L), Var(1L), Var(1L), Var(0L),
                                                                 Var::boolean(true), Var::boolean(true), Var(1L), Var::boolean(true), Var::boolean(true),
                                                                 Var::boolean(false)}, nullptr, e);
        else if (kind == Excel)
            // ExportAsFixedFormat(xlTypePDF, Filename, xlQualityStandard, IncludeDocProperties, IgnorePrintAreas): every sheet
            ok = call(doc.dispatch(), L"ExportAsFixedFormat", {Var(0L), Var(pdf), Var(0L), Var::boolean(true), Var::boolean(false)}, nullptr, e);
        else {   // ppSaveAsPDF; a copy, so the presentation itself stays as it is (older PowerPoint: Save As, which exports a PDF)
            ok = call(doc.dispatch(), L"SaveCopyAs", {Var(pdf), Var(32L)}, nullptr, e);
            if (!ok || !exists(pdf)) { e.clear(); ok = call(doc.dispatch(), L"SaveAs", {Var(pdf), Var(32L)}, nullptr, e); }
        }
        if (!ok || !exists(pdf)) {
            tell(L"Office could not save the PDF" + (e.empty() ? std::wstring(L".") : L": " + e) +
                 (kind == Excel ? L"\n\n(Excel cannot do this while a cell is being typed in: press Enter or Esc first.)" : L""));
            return;
        }
        openInFeather(pdf);
    }

    LONG refs_ = 1;
    IDispatch* app_ = nullptr;
};

class Factory final : public IClassFactory {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) { *out = this; AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }   // a single static factory
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** out) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        AddIn* a = new (std::nothrow) AddIn();
        if (!a) return E_OUTOFMEMORY;
        const HRESULT hr = a->QueryInterface(riid, out);
        a->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        if (lock) InterlockedIncrement(&g_locks); else InterlockedDecrement(&g_locks);
        return S_OK;
    }
};

Factory g_factory;

} // namespace

extern "C" {

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { g_module = instance; DisableThreadLibraryCalls(instance); }
    return TRUE;
}

HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** out) {
    if (!IsEqualCLSID(clsid, kClsid)) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(riid, out);
}

HRESULT WINAPI DllCanUnloadNow() { return g_objects == 0 && g_locks == 0 ? S_OK : S_FALSE; }

} // extern "C"
