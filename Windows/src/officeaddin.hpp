#pragma once
// Feather PDF's Office add-in (Windows/officeaddin/addin.cpp: a Create PDF button in Word, Excel and PowerPoint),
// registered for the signed-in user (HKCU: no administrator needed): the COM class, pointing at the add-in built for
// the kind of Office on this PC (64-bit or 32-bit, from Office's own program files), and an entry in each of the three
// programs' add-in lists (LoadBehavior 3: loaded when the program starts). Written by the installer and by the app when
// it starts (so an Office installed later, or changed from 32 to 64-bit, gets the right one), unless the person turned
// it off in Settings. Header only: the setup program and the app both include it.
#include <windows.h>
#include <string>

namespace officeaddin {

inline const wchar_t* const kClsid = L"{7A1E6F3C-5B2D-4C8A-9E41-3F6D2B8C9A17}";   // (as in addin.cpp)
inline const wchar_t* const kProgId = L"FeatherPDF.OfficeAddin";
inline const wchar_t* const kApps[] = {L"Word", L"Excel", L"PowerPoint"};
inline const wchar_t* const kPrefs = L"Software\\FeatherPDF\\OfficeAddin";   // "Off" = 1: turned off in Settings

namespace detail {

inline bool set(HKEY root, const std::wstring& key, REGSAM view, const wchar_t* name, const std::wstring& value) {
    HKEY k;
    if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE | view, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    const LONG r = RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
inline bool setDword(HKEY root, const std::wstring& key, const wchar_t* name, DWORD v) {
    HKEY k;
    if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    const LONG r = RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
inline std::wstring get(HKEY root, const std::wstring& key, REGSAM view, const wchar_t* name) {
    wchar_t buf[2048] = L"";
    DWORD size = sizeof(buf) - sizeof(wchar_t), type = 0;
    HKEY k;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | view, &k) != ERROR_SUCCESS) return L"";
    const LONG r = RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<BYTE*>(buf), &size);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return L"";
    buf[size / sizeof(wchar_t)] = 0;
    std::wstring v = buf;
    if (type == REG_EXPAND_SZ) {
        wchar_t out[2048];
        if (ExpandEnvironmentStringsW(v.c_str(), out, 2048)) v = out;
    }
    return v;
}
inline DWORD getDword(HKEY root, const std::wstring& key, const wchar_t* name, DWORD otherwise) {
    DWORD v = otherwise, size = sizeof(v), type = 0;
    HKEY k;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return otherwise;
    if (RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<BYTE*>(&v), &size) != ERROR_SUCCESS || type != REG_DWORD) v = otherwise;
    RegCloseKey(k);
    return v;
}
inline void removeTree(HKEY root, const std::wstring& key, REGSAM view) {
    HKEY k;
    const size_t slash = key.find_last_of(L'\\');
    if (RegOpenKeyExW(root, key.substr(0, slash).c_str(), 0, KEY_ALL_ACCESS | view, &k) != ERROR_SUCCESS) return;
    RegDeleteTreeW(k, key.substr(slash + 1).c_str());
    RegCloseKey(k);
}
inline bool is64BitWindows() {
#ifdef _WIN64
    return true;
#else
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    return wow != FALSE;
#endif
}
// 64 or 32 from a program file's header; 0 when it cannot be read.
inline int bitsOf(const std::wstring& exe) {
    HANDLE h = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int bits = 0;
    IMAGE_DOS_HEADER dos{};
    DWORD got = 0;
    if (ReadFile(h, &dos, sizeof(dos), &got, nullptr) && got == sizeof(dos) && dos.e_magic == IMAGE_DOS_SIGNATURE &&
        SetFilePointer(h, dos.e_lfanew, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER) {
        DWORD sig = 0;
        IMAGE_FILE_HEADER fh{};
        if (ReadFile(h, &sig, sizeof(sig), &got, nullptr) && sig == IMAGE_NT_SIGNATURE && ReadFile(h, &fh, sizeof(fh), &got, nullptr) && got == sizeof(fh))
            bits = fh.Machine == IMAGE_FILE_MACHINE_AMD64 || fh.Machine == 0xAA64 /* ARM64 */ ? 64 : fh.Machine == IMAGE_FILE_MACHINE_I386 ? 32 : 0;
    }
    CloseHandle(h);
    return bits;
}

} // namespace detail

// The kind of Office on this PC: 64 or 32 (from WINWORD.EXE, EXCEL.EXE or POWERPNT.EXE as Windows finds them), 0 when
// none of them is installed.
inline int officeBits() {
    for (const wchar_t* exe : {L"WINWORD.EXE", L"EXCEL.EXE", L"POWERPNT.EXE"})
        for (REGSAM view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY}) {
            const std::wstring path = detail::get(HKEY_LOCAL_MACHINE, std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe, view, nullptr);
            if (path.empty()) continue;
            std::wstring p = path;
            if (p.size() > 1 && p.front() == L'"') p = p.substr(1, p.find(L'"', 1) - 1);
            if (const int b = detail::bitsOf(p)) return b;
        }
    return 0;
}

// The add-in file for this PC's Office, in Feather PDF's folder.
inline std::wstring dllPath(const std::wstring& dir) {
    int bits = officeBits();
    if (!bits) bits = detail::is64BitWindows() ? 64 : 32;   // no Office yet: what it most likely will be
    return dir + (bits == 32 ? L"\\FeatherPDFOffice32.dll" : L"\\FeatherPDFOffice64.dll");
}

inline bool turnedOff() { return detail::getDword(HKEY_CURRENT_USER, kPrefs, L"Off", 0) == 1; }

// True when the add-in is registered for the user, pointing at `dir`'s add-in for this PC's Office, and loaded at start.
inline bool upToDate(const std::wstring& dir) {
    const std::wstring dll = dllPath(dir);
    for (REGSAM view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY})
        if (lstrcmpiW(detail::get(HKEY_CURRENT_USER, std::wstring(L"Software\\Classes\\CLSID\\") + kClsid + L"\\InprocServer32", view, nullptr).c_str(), dll.c_str()) != 0) return false;
    for (const wchar_t* app : kApps)
        if (detail::getDword(HKEY_CURRENT_USER, std::wstring(L"Software\\Microsoft\\Office\\") + app + L"\\Addins\\" + kProgId, L"LoadBehavior", 0) != 3) return false;
    return true;
}

// Registers the add-in in `dir` (Feather PDF's folder) for the signed-in user; `byPerson`: turned on in Settings (the
// earlier "off" is forgotten).
inline bool enable(const std::wstring& dir, bool byPerson = false) {
    const std::wstring dll = dllPath(dir);
    const std::wstring cls = std::wstring(L"Software\\Classes\\CLSID\\") + kClsid;
    bool ok = true;
    for (REGSAM view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY}) {   // (both views: 32-bit Office reads the 32-bit one)
        ok &= detail::set(HKEY_CURRENT_USER, cls, view, nullptr, L"Feather PDF (Office add-in)");
        ok &= detail::set(HKEY_CURRENT_USER, cls + L"\\InprocServer32", view, nullptr, dll);
        ok &= detail::set(HKEY_CURRENT_USER, cls + L"\\InprocServer32", view, L"ThreadingModel", L"Apartment");
        ok &= detail::set(HKEY_CURRENT_USER, cls + L"\\ProgID", view, nullptr, kProgId);
        ok &= detail::set(HKEY_CURRENT_USER, std::wstring(L"Software\\Classes\\") + kProgId, view, nullptr, L"Feather PDF (Office add-in)");
        ok &= detail::set(HKEY_CURRENT_USER, std::wstring(L"Software\\Classes\\") + kProgId + L"\\CLSID", view, nullptr, kClsid);
    }
    for (const wchar_t* app : kApps) {
        const std::wstring key = std::wstring(L"Software\\Microsoft\\Office\\") + app + L"\\Addins\\" + kProgId;
        ok &= detail::set(HKEY_CURRENT_USER, key, 0, L"FriendlyName", L"Feather PDF");
        ok &= detail::set(HKEY_CURRENT_USER, key, 0, L"Description", L"Create PDF: saves the document as a PDF and opens it in Feather PDF (on this PC)");
        ok &= detail::setDword(HKEY_CURRENT_USER, key, L"LoadBehavior", 3);
    }
    if (byPerson) detail::setDword(HKEY_CURRENT_USER, kPrefs, L"Off", 0);
    return ok;
}

// Takes the add-in out of Word, Excel and PowerPoint for the user; `byPerson`: turned off in Settings (remembered, so
// the app and updates leave it off).
inline void disable(bool byPerson = false) {
    for (const wchar_t* app : kApps) detail::removeTree(HKEY_CURRENT_USER, std::wstring(L"Software\\Microsoft\\Office\\") + app + L"\\Addins\\" + kProgId, 0);
    for (REGSAM view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY}) {
        detail::removeTree(HKEY_CURRENT_USER, std::wstring(L"Software\\Classes\\CLSID\\") + kClsid, view);
        detail::removeTree(HKEY_CURRENT_USER, std::wstring(L"Software\\Classes\\") + kProgId, view);
    }
    if (byPerson) detail::setDword(HKEY_CURRENT_USER, kPrefs, L"Off", 1);
}

inline bool isOn() {
    return detail::getDword(HKEY_CURRENT_USER, std::wstring(L"Software\\Microsoft\\Office\\Word\\Addins\\") + kProgId, L"LoadBehavior", 0) == 3;
}

// At the app's start and after an install: registered (or corrected) unless the person turned it off.
inline void keep(const std::wstring& dir) {
    if (!turnedOff() && !upToDate(dir)) enable(dir);
}

} // namespace officeaddin
