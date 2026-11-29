#pragma once
// Late-bound COM automation (IDispatch), for programs and Windows parts that are driven by name: Office for its PDFs
// (officepdf.cpp), Windows Image Acquisition for scanning (scan.cpp). obj.Name(args...), obj.Name and obj.Name = v.
#include <windows.h>
#include <ole2.h>
#include <oleauto.h>
#include <string>
#include <vector>

namespace automation {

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
    // An object handed to the program (it keeps its own reference).
    static Var object(IDispatch* d) { Var x; if (d) { d->AddRef(); x.v.vt = VT_DISPATCH; x.v.pdispVal = d; } return x; }
    double real() const { VARIANT t; VariantInit(&t); double r = 0; if (SUCCEEDED(VariantChangeType(&t, const_cast<VARIANT*>(&v), 0, VT_R8))) r = t.dblVal; VariantClear(&t); return r; }
    std::wstring text() const { VARIANT t; VariantInit(&t); std::wstring r; if (SUCCEEDED(VariantChangeType(&t, const_cast<VARIANT*>(&v), 0, VT_BSTR)) && t.bstrVal) r = t.bstrVal; VariantClear(&t); return r; }
    long number() const { VARIANT t; VariantInit(&t); long n = 0; if (SUCCEEDED(VariantChangeType(&t, const_cast<VARIANT*>(&v), 0, VT_I4))) n = t.lVal; VariantClear(&t); return n; }
};

// Calls `name` on `obj` (`kind`: DISPATCH_METHOD, DISPATCH_PROPERTYGET or DISPATCH_PROPERTYPUT) with the arguments in
// their written order. The program's own message comes back in `error` when it refuses.
inline bool invoke(IDispatch* obj, WORD kind, const wchar_t* name, std::vector<Var> args, Var* result, std::wstring& error, HRESULT* code = nullptr) {
    if (!obj) { error = L"the program did not answer"; return false; }
    DISPID id;
    LPOLESTR n = const_cast<LPOLESTR>(name);
    if (FAILED(obj->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id))) { error = std::wstring(L"the program has no ") + name; return false; }
    std::vector<VARIANT> rev;   // automation takes the arguments last first
    for (auto it = args.rbegin(); it != args.rend(); ++it) rev.push_back(it->v);
    DISPPARAMS dp{rev.empty() ? nullptr : rev.data(), nullptr, static_cast<UINT>(rev.size()), 0};
    DISPID put = DISPID_PROPERTYPUT;
    if (kind == DISPATCH_PROPERTYPUT) { dp.rgdispidNamedArgs = &put; dp.cNamedArgs = 1; }
    EXCEPINFO ex{};
    VARIANT res; VariantInit(&res);
    const HRESULT hr = obj->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, kind, &dp, &res, &ex, nullptr);
    if (code) *code = FAILED(hr) && hr == DISP_E_EXCEPTION && ex.scode ? ex.scode : hr;
    if (FAILED(hr)) {
        error = ex.bstrDescription ? std::wstring(ex.bstrDescription) : std::wstring(name) + L" failed (" + std::to_wstring(static_cast<long>(hr)) + L")";
        if (ex.bstrDescription) SysFreeString(ex.bstrDescription);
        if (ex.bstrSource) SysFreeString(ex.bstrSource);
        if (ex.bstrHelpFile) SysFreeString(ex.bstrHelpFile);
        VariantClear(&res);
        return false;
    }
    if (result) { VariantClear(&result->v); result->v = res; } else VariantClear(&res);
    return true;
}
inline bool call(IDispatch* o, const wchar_t* n, std::vector<Var> a, Var* r, std::wstring& e, HRESULT* code = nullptr) { return invoke(o, DISPATCH_METHOD, n, std::move(a), r, e, code); }
inline bool get(IDispatch* o, const wchar_t* n, Var* r, std::wstring& e) { return invoke(o, DISPATCH_PROPERTYGET, n, {}, r, e); }
inline bool put(IDispatch* o, const wchar_t* n, Var v, std::wstring& e) { return invoke(o, DISPATCH_PROPERTYPUT, n, {std::move(v)}, nullptr, e); }

} // namespace automation
