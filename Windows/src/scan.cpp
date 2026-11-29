#include "scan.hpp"
#include "automation.hpp"
#include "image.hpp"
#include <cwchar>
#include <cwctype>

namespace scan {

using namespace automation;

namespace {

// WIA's names for the picture formats it hands over.
const wchar_t* const kJpeg = L"{B96B3CAE-0728-11D3-9D7B-0000F81EF32E}";
const wchar_t* const kBmp = L"{B96B3CAB-0728-11D3-9D7B-0000F81EF32E}";

// WIA's answers (wia.h), as a person reads them.
Got explain(HRESULT code, const std::wstring& wia, std::wstring& error) {
    switch (static_cast<unsigned long>(code)) {
        case 0x80210015UL: error = L"No scanner was found. Connect the scanner and turn it on; it should be listed in Windows Settings > Bluetooth & devices > Printers & scanners."; return Got::NoScanner;
        case 0x80210003UL: error = L"The scanner's document feeder is empty."; return Got::Empty;
        case 0x80210002UL: error = L"The paper is jammed in the scanner. Clear it and try again."; return Got::Failed;
        case 0x80210004UL: error = L"The scanner has a problem with the paper. Check the paper and try again."; return Got::Failed;
        case 0x80210005UL: error = L"The scanner is offline. Check that it is connected and turned on."; return Got::Failed;
        case 0x80210006UL: error = L"The scanner is busy. Wait a moment and try again."; return Got::Failed;
        case 0x80210007UL: error = L"The scanner is warming up. Wait a moment and try again."; return Got::Failed;
        case 0x80210016UL: error = L"The scanner's cover is open. Close it and try again."; return Got::Failed;
        case 0x80210017UL: error = L"The scanner's lamp is off. Check the scanner and try again."; return Got::Failed;
        case 0x8021000AUL: error = L"Windows could not talk to the scanner. Check its cable or network, and try again."; return Got::Failed;
        default: break;
    }
    error = L"The scanner could not scan the page" + (wia.empty() ? std::wstring(L".") : L": " + wia) +
            L"\n\nIf this goes on, check that the scanner works in Windows Fax and Scan, and that the \"Windows Image Acquisition\" service is running.";
    return Got::Failed;
}

std::wstring lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

} // namespace

Session::Session() {
    wchar_t buf[8192];
    const DWORD n = GetEnvironmentVariableW(L"FEATHER_SCAN_TEST", buf, 8192);
    if (n > 0 && n < 8192) {
        testing_ = true;
        std::wstring all(buf), part;
        for (wchar_t c : all + L";") {
            if (c == L';') { if (!part.empty()) test_.push_back(part); part.clear(); }
            else part += c;
        }
        return;
    }
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    com_ = SUCCEEDED(hr);   // (S_FALSE too: it was on already; each successful call is undone once)
}

Session::~Session() {
    if (item_) item_->Release();
    if (device_) device_->Release();
    if (dialog_) dialog_->Release();
    if (com_) CoUninitialize();
}

Got Session::next(HWND owner, const std::wstring& folder, std::wstring& file, double& dpi, std::wstring& error) {
    (void)owner;   // WIA's windows belong to the window that is active, which is the app's
    file.clear();
    dpi = 0;
    if (testing_) {
        if (pages_ >= static_cast<int>(test_.size())) return pages_ == 0 ? explain(static_cast<HRESULT>(0x80210015UL), L"", error) : explain(static_cast<HRESULT>(0x80210003UL), L"", error);
        file = test_[pages_++];
        wchar_t buf[32];
        dpi = GetEnvironmentVariableW(L"FEATHER_SCAN_TEST_DPI", buf, 32) ? std::wcstod(buf, nullptr) : 150;
        return Got::Page;
    }
    std::wstring wia;
    HRESULT code = S_OK;
    if (!dialog_) {
        CLSID clsid;
        if (FAILED(CLSIDFromProgID(L"WIA.CommonDialog", &clsid)) ||
            FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch, reinterpret_cast<void**>(&dialog_)))) {
            dialog_ = nullptr;
            error = L"Scanning is not available on this PC: Windows Image Acquisition (WIA) is missing. It is part of Windows; on Windows Server it comes with the Desktop Experience.";
            return Got::Failed;
        }
    }
    if (!device_) {
        Var dev;
        // ShowSelectDevice(DeviceType = ScannerDeviceType, AlwaysSelectDevice = False, CancelError = False): asks only
        // when there is more than one scanner
        if (!call(dialog_, L"ShowSelectDevice", {Var(1L), Var::boolean(false), Var::boolean(false)}, &dev, wia, &code)) return explain(code, wia, error);
        if (!dev.dispatch()) return Got::Cancelled;
        device_ = dev.dispatch();
        device_->AddRef();
    }
    if (!item_) {
        Var items, count, it;
        // ShowSelectItems(Device, Intent = unspecified, Bias = MaximizeQuality, SingleSelect = True, UseCommonUI = True,
        // CancelError = False): Windows' scanning window, with the settings and a preview
        if (!call(dialog_, L"ShowSelectItems", {Var::object(device_), Var(0L), Var(131072L), Var::boolean(true), Var::boolean(true), Var::boolean(false)}, &items, wia, &code))
            return explain(code, wia, error);
        if (!items.dispatch() || !get(items.dispatch(), L"Count", &count, wia) || count.number() < 1) return Got::Cancelled;
        if (!invoke(items.dispatch(), DISPATCH_PROPERTYGET | DISPATCH_METHOD, L"Item", {Var(1L)}, &it, wia, &code) || !it.dispatch())
            return explain(code, wia, error);
        item_ = it.dispatch();
        item_->AddRef();
    }
    // ShowTransfer(Item, FormatID, CancelError = False): the page, with Windows' progress window. JPEG keeps the PDF
    // small; a scanner that cannot give JPEG gives a bitmap, made a JPEG here.
    Var img;
    if (!call(dialog_, L"ShowTransfer", {Var::object(item_), Var(std::wstring(kJpeg)), Var::boolean(false)}, &img, wia, &code)) {
        const unsigned long c = static_cast<unsigned long>(code);
        if (c == 0x80210003UL || c == 0x80210002UL || c == 0x80210005UL || c == 0x80210016UL || c == 0x80210015UL) return explain(code, wia, error);
        wia.clear();
        if (!call(dialog_, L"ShowTransfer", {Var::object(item_), Var(std::wstring(kBmp)), Var::boolean(false)}, &img, wia, &code)) return explain(code, wia, error);
    }
    if (!img.dispatch()) return Got::Cancelled;
    Var ext, res;
    get(img.dispatch(), L"FileExtension", &ext, wia);
    std::wstring e = lower(ext.text());
    if (e.empty()) e = L"bmp";
    const std::wstring base = folder + L"\\page-" + std::to_wstring(pages_ + 1);
    std::wstring path = base + L"." + e;
    DeleteFileW(path.c_str());   // SaveFile does not overwrite
    if (!call(img.dispatch(), L"SaveFile", {Var(path)}, nullptr, wia, &code)) return explain(code, wia, error);
    if (get(img.dispatch(), L"HorizontalResolution", &res, wia)) dpi = res.real();
    if (e != L"jpg" && e != L"jpeg") {   // a bitmap (or PNG, TIFF): as a JPEG
        image::Picture pic;
        const std::wstring jpg = base + L".jpg";
        if (image::load(path, pic) && image::save(pic.px.data(), pic.w, pic.h, pic.w * 4, image::Format::Jpeg, 88, false, jpg)) {
            DeleteFileW(path.c_str());
            path = jpg;
        }
    }
    file = path;
    ++pages_;
    return Got::Page;
}

} // namespace scan
