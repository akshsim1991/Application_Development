#pragma once
// Scanning on Windows: Windows Image Acquisition (WIA 2.0, part of Windows), driven through its automation objects
// (wiaaut.dll) by name, so nothing is installed for it. Windows' own scanning window picks the scanner and the settings
// (colour or black and white, resolution, the area, with a preview); later pages are scanned with the same settings,
// from the feeder or the glass. Everything stays on the PC: the pages go to a folder of the app's own in %TEMP%.
//
// For the checks on a PC without a scanner (the Windows UI check): FEATHER_SCAN_TEST="a.png;b.png" makes those
// pictures the scanned pages (FEATHER_SCAN_TEST_DPI their resolution, else 150).
#include <windows.h>
#include <ole2.h>
#include <string>
#include <vector>

namespace scan {

enum class Got {
    Page,        // a page was scanned
    Cancelled,   // the person closed Windows' scanning window
    NoScanner,   // no scanner is connected (or turned on)
    Empty,       // the feeder has no more paper
    Failed       // anything else: `error` says what
};

class Session {
public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    // Scans the next page into `folder` (`file`: the picture, JPEG when the scanner gives one; `dpi`: its resolution).
    // The first page shows Windows' scanning window; later ones scan straight away with the same scanner and settings.
    Got next(HWND owner, const std::wstring& folder, std::wstring& file, double& dpi, std::wstring& error);
    int pages() const { return pages_; }
private:
    IDispatch* dialog_ = nullptr;
    IDispatch* device_ = nullptr;
    IDispatch* item_ = nullptr;
    bool com_ = false;
    int pages_ = 0;
    std::vector<std::wstring> test_;   // FEATHER_SCAN_TEST's pictures
    bool testing_ = false;
};

} // namespace scan
