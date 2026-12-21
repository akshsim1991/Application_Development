#include "app.h"
#include <cstdarg>
#include <cstdio>

std::wstring Fmt(const wchar_t* f, ...) {
    va_list ap;
    va_start(ap, f);
    wchar_t buf[1024];
    _vsnwprintf(buf, 1023, f, ap);
    buf[1023] = 0;
    va_end(ap);
    return buf;
}

std::wstring Num(long long v) {
    std::wstring s = std::to_wstring(v < 0 ? -v : v), o;
    int c = 0;
    for (size_t i = s.size(); i-- > 0;) {
        o.insert(o.begin(), s[i]);
        if (++c % 3 == 0 && i > 0) o.insert(o.begin(), L',');
    }
    return v < 0 ? L"-" + o : o;
}

bool ReadFileBytes(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > (1LL << 31)) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart);
    size_t done = 0;
    while (done < out.size()) {
        DWORD got = 0;
        if (!ReadFile(h, &out[done], (DWORD)std::min<size_t>(out.size() - done, 1 << 24), &got, nullptr) || got == 0) break;
        done += got;
    }
    CloseHandle(h);
    out.resize(done);
    return true;
}

bool WriteFileAtomic(const std::wstring& path, const void* data, size_t n) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const char* p = (const char*)data;
    size_t done = 0;
    bool ok = true;
    while (done < n) {
        DWORD w = 0;
        if (!WriteFile(h, p + done, (DWORD)std::min<size_t>(n - done, 1 << 24), &w, nullptr) || w == 0) { ok = false; break; }
        done += w;
    }
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool FileExistsW(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES;
}

uint64_t FileSizeW(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
}

bool EnsureDir(const std::wstring& p) {
    if (FileExistsW(p)) return true;
    return SHCreateDirectoryExW(nullptr, p.c_str(), nullptr) == ERROR_SUCCESS || FileExistsW(p);
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (a.back() == L'\\' || a.back() == L'/') return a + b;
    return a + L"\\" + b;
}

std::wstring ExePath() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return std::wstring(buf, n);
}

std::wstring ExeDir() {
    std::wstring p = ExePath();
    size_t s = p.find_last_of(L'\\');
    return s == std::wstring::npos ? L"." : p.substr(0, s);
}

std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR w = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &w)) && w) r = w;
    if (w) CoTaskMemFree(w);
    return r;
}

std::wstring ProcessNameOf(HWND h) {
    if (!h) return L"";
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return L"";
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return L"";
    wchar_t buf[MAX_PATH * 2];
    DWORD n = MAX_PATH * 2;
    std::wstring r;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) {
        r.assign(buf, n);
        size_t s = r.find_last_of(L'\\');
        if (s != std::wstring::npos) r = r.substr(s + 1);
    }
    CloseHandle(p);
    return r;
}

std::wstring FriendlyName(const std::wstring& exe) {
    std::wstring r = exe;
    if (r.size() > 4 && core::Lower(r.substr(r.size() - 4)) == L".exe") r.resize(r.size() - 4);
    return r;
}

static std::wstring TwoDigit(int v) { wchar_t b[8]; _snwprintf(b, 8, L"%02d", v); return b; }

std::wstring FormatTime(time_t t) {
    struct tm lt;
    localtime_s(&lt, &t);
    time_t now = time(nullptr);
    struct tm ln;
    localtime_s(&ln, &now);
    std::wstring hm = TwoDigit(lt.tm_hour) + L":" + TwoDigit(lt.tm_min);
    if (lt.tm_year == ln.tm_year && lt.tm_yday == ln.tm_yday) return std::wstring(T(L"Today")) + L" " + hm;
    time_t yest = now - 86400;
    struct tm ly;
    localtime_s(&ly, &yest);
    if (lt.tm_year == ly.tm_year && lt.tm_yday == ly.tm_yday) return std::wstring(T(L"Yesterday")) + L" " + hm;
    static const wchar_t* days[] = {L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"};
    static const wchar_t* mons[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    if (lt.tm_year == ln.tm_year && now - t < 6 * 86400)
        return std::wstring(days[lt.tm_wday]) + L" " + TwoDigit(lt.tm_mday) + L" " + mons[lt.tm_mon] + L", " + hm;
    return TwoDigit(lt.tm_mday) + L" " + mons[lt.tm_mon] + L" " + std::to_wstring(lt.tm_year + 1900) + L", " + hm;
}

std::wstring FormatDateTime(time_t t) {
    struct tm lt;
    localtime_s(&lt, &t);
    static const wchar_t* mons[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    return TwoDigit(lt.tm_mday) + L" " + mons[lt.tm_mon] + L" " + std::to_wstring(lt.tm_year + 1900) + L", " + TwoDigit(lt.tm_hour) + L":" + TwoDigit(lt.tm_min) + L":" + TwoDigit(lt.tm_sec);
}

std::wstring FormatBytes(uint64_t b) {
    wchar_t buf[64];
    if (b < 1024) _snwprintf(buf, 64, L"%llu bytes", (unsigned long long)b);
    else if (b < 1024 * 1024) _snwprintf(buf, 64, L"%.1f KB", b / 1024.0);
    else if (b < 1024ULL * 1024 * 1024) _snwprintf(buf, 64, L"%.1f MB", b / 1048576.0);
    else _snwprintf(buf, 64, L"%.2f GB", b / 1073741824.0);
    return buf;
}

void OpenShell(HWND owner, const std::wstring& what, const wchar_t* verb) {
    ShellExecuteW(owner, verb, what.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void ShowInExplorer(const std::wstring& file) {
    std::wstring arg = L"/select,\"" + file + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
}

std::wstring TextAt(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}

static BOOL CALLBACK SetFontEnum(HWND h, LPARAM f) { SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE); return TRUE; }
void SetFontAll(HWND parent, HFONT f) { EnumChildWindows(parent, SetFontEnum, (LPARAM)f); }

// ---- registry (HKCU\Software\ClipboardManager\v2)
static const wchar_t* REGKEY = L"Software\\FeatherClipboardManager";

bool GetIntReg(const wchar_t* name, int& v) {
    DWORD d = 0, n = sizeof d;
    if (RegGetValueW(HKEY_CURRENT_USER, REGKEY, name, RRF_RT_REG_DWORD, nullptr, &d, &n) != ERROR_SUCCESS) return false;
    v = (int)d;
    return true;
}
void SetIntReg(const wchar_t* name, int v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    DWORD d = (DWORD)v;
    RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&d, sizeof d);
    RegCloseKey(k);
}
bool GetStrReg(const wchar_t* name, std::wstring& v) {
    DWORD n = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, REGKEY, name, RRF_RT_REG_SZ, nullptr, nullptr, &n) != ERROR_SUCCESS || n < 2) return false;
    std::wstring s(n / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, REGKEY, name, RRF_RT_REG_SZ, nullptr, &s[0], &n) != ERROR_SUCCESS) return false;
    s.resize(wcslen(s.c_str()));
    v = s;
    return true;
}
void SetStrReg(const wchar_t* name, const std::wstring& v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}
bool GetBlobReg(const wchar_t* name, void* data, DWORD size) {
    DWORD n = size;
    return RegGetValueW(HKEY_CURRENT_USER, REGKEY, name, RRF_RT_REG_BINARY, nullptr, data, &n) == ERROR_SUCCESS && n == size;
}
void SetBlobReg(const wchar_t* name, const void* data, DWORD size) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REGKEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    RegSetValueExW(k, name, 0, REG_BINARY, (const BYTE*)data, size);
    RegCloseKey(k);
}

// ---- settings
Settings g_set;

namespace {
// One table describes every setting: its registry name, type, limits and whether Export settings includes it.
struct Field { const wchar_t* name; int type; void* p; int lo, hi; bool exp; };   // type 0 int, 1 bool, 2 text
std::vector<Field> Fields(Settings& s) {
    return {
        {L"Theme", 0, &s.theme, 0, 2, true}, {L"MinFreeMB", 0, &s.minFreeMB, 0, 1000000, true},
        {L"KeyOpen", 0, &s.keyOpen, 0, 0x7FFFFFFF, true}, {L"KeyPlain", 0, &s.keyPlain, 0, 0x7FFFFFFF, true}, {L"KeyQueue", 0, &s.keyQueue, 0, 0x7FFFFFFF, true},
        {L"QuickNumbers", 1, &s.quickNumbers, 0, 1, true}, {L"PasteOnEnter", 1, &s.pasteOnEnter, 0, 1, true},
        {L"RecordImages", 1, &s.recordImages, 0, 1, true}, {L"RecordFiles", 1, &s.recordFiles, 0, 1, true}, {L"RecordRich", 1, &s.recordRich, 0, 1, true}, {L"Ocr", 1, &s.ocr, 0, 1, true},
        {L"StartInTray", 1, &s.startInTray, 0, 1, true}, {L"CloseToTray", 1, &s.closeToTray, 0, 1, true},
        {L"DeleteAfterDays", 0, &s.deleteAfterDays, 0, 36500, true}, {L"MaxItems", 0, &s.maxItems, 0, 10000000, true}, {L"MaxMB", 0, &s.maxMB, 0, 10000000, true},
        {L"Sensitive", 0, &s.sensitive, 0, 2, true}, {L"ExpireSeconds", 0, &s.expireSeconds, 5, 86400, true}, {L"IgnoreList", 2, &s.ignoreList, 0, 0, true},
        {L"Sound", 1, &s.sound, 0, 1, true}, {L"Toast", 1, &s.toast, 0, 1, true}, {L"PopupAtCursor", 1, &s.popupAtCursor, 0, 1, true}, {L"Compact", 1, &s.compact, 0, 1, true},
        {L"Language", 0, &s.language, 0, LANG_COUNT - 1, true}, {L"Filter", 0, &s.filter, 0, 100, false}, {L"ListWidth", 0, &s.listWidth, 0, 100000, false},
        {L"MaxEntryMB", 0, &s.maxEntryMB, 0, 100000, true}, {L"MaskPreviews", 1, &s.maskPreviews, 0, 1, true}, {L"FontSize", 0, &s.fontSize, 0, 2, true},
        {L"Accent", 0, &s.accent, 0, 4, true}, {L"PreviewLen", 0, &s.previewLen, 0, 2, true}, {L"AlwaysOnTop", 1, &s.alwaysOnTop, 0, 1, true}, {L"Logging", 1, &s.logging, 0, 1, true},
        {L"Pipelines", 2, &s.pipelines, 0, 0, true}, {L"AskedAutostart", 1, &s.askedAutostart, 0, 1, false}, {L"ToldAboutTray", 1, &s.toldAboutTray, 0, 1, false},
        {L"CheckUpdates", 1, &s.checkUpdates, 0, 1, true}, {L"AutoInstallUpdates", 1, &s.autoInstallUpdates, 0, 1, true}, {L"SkipVersion", 2, &s.skipVersion, 0, 0, false},
        {L"PinnedFirst", 1, &s.pinnedFirst, 0, 1, true}, {L"MonoPreview", 0, &s.monoPreview, 0, 2, true},
        {L"Encrypt", 1, &s.encrypt, 0, 1, false}, {L"LockEnabled", 1, &s.lockEnabled, 0, 1, true}, {L"LockMinutes", 0, &s.lockMinutes, 0, 1440, true}, {L"LockOnSession", 1, &s.lockOnSession, 0, 1, true},
        {L"GridView", 1, &s.gridView, 0, 1, true}, {L"RowSpacing", 0, &s.rowSpacing, 0, 2, true}, {L"ThumbCacheMB", 0, &s.thumbCacheMB, 4, 1024, true},
        {L"SavedSearches", 2, &s.savedSearches, 0, 0, true}, {L"Rules", 2, &s.rules, 0, 0, true}, {L"FavKeysGlobal", 1, &s.favKeysGlobal, 0, 1, true},
        {L"Bindings", 2, &s.bindings, 0, 0, true}, {L"Macros", 2, &s.macros, 0, 0, true}, {L"Slots", 2, &s.slots, 0, 0, false}, {L"SlotKeysGlobal", 1, &s.slotKeysGlobal, 0, 1, true},
        {L"Profiles", 2, &s.profiles, 0, 0, true}, {L"BackupDir", 2, &s.backupDir, 0, 0, false}, {L"BackupKeep", 0, &s.backupKeep, 1, 100, true}, {L"BackupAuto", 0, &s.backupAuto, 0, 2, true},
        {L"LastBackup", 2, &s.lastBackup, 0, 0, false}, {L"MarkdownPreview", 1, &s.markdownPreview, 0, 1, true}, {L"SyntaxHighlight", 1, &s.syntaxHighlight, 0, 1, true},
    };
}
}  // namespace

void Settings::Load() {
    int v;
    // earlier versions stored a choice number instead of the keys
    if (!GetIntReg(L"KeyOpen", v) && GetIntReg(L"Hotkey", v)) { static const int old[] = {core::HotkeyPack(core::HKM_CTRL | core::HKM_SHIFT, 'V'), core::HotkeyPack(core::HKM_CTRL | core::HKM_ALT, 'V'), core::HotkeyPack(core::HKM_WIN | core::HKM_SHIFT, 'V'), 0}; keyOpen = old[std::clamp(v, 0, 3)]; }
    if (!GetIntReg(L"KeyPlain", v) && GetIntReg(L"HotkeyPlain", v)) { static const int old2[] = {core::HotkeyPack(core::HKM_CTRL | core::HKM_ALT, 'P'), core::HotkeyPack(core::HKM_CTRL | core::HKM_ALT | core::HKM_SHIFT, 'V'), core::HotkeyPack(core::HKM_WIN | core::HKM_ALT, 'V'), 0}; keyPlain = old2[std::clamp(v, 0, 3)]; }
    for (auto& f : Fields(*this)) {
        if (f.type == 2) { std::wstring s; if (GetStrReg(f.name, s)) *(std::wstring*)f.p = s; }
        else if (GetIntReg(f.name, v)) {
            if (f.type == 1) *(bool*)f.p = v != 0;
            else *(int*)f.p = std::clamp(v, f.lo, f.hi);
        }
    }
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        autostart = RegQueryValueExW(k, L"FeatherClipboardManager", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
        RegCloseKey(k);
    }
}

void Settings::Save() const {
    for (auto& f : Fields(*const_cast<Settings*>(this))) {
        if (f.type == 2) SetStrReg(f.name, *(std::wstring*)f.p);
        else if (f.type == 1) SetIntReg(f.name, *(bool*)f.p ? 1 : 0);
        else SetIntReg(f.name, *(int*)f.p);
    }
}

std::wstring Settings::ToText() const {
    std::wstring o = L"# Feather Clipboard Manager settings\r\n";
    for (auto& f : Fields(*const_cast<Settings*>(this))) {
        if (!f.exp) continue;
        std::wstring val = f.type == 2 ? core::EscapeField(*(std::wstring*)f.p) : std::to_wstring(f.type == 1 ? (*(bool*)f.p ? 1 : 0) : *(int*)f.p);
        o += std::wstring(f.name) + L"=" + val + L"\r\n";
    }
    return o;
}

int Settings::FromText(const std::wstring& text) {
    int n = 0;
    auto fields = Fields(*this);
    for (auto& line : core::SplitLines(text)) {
        if (line.empty() || line[0] == L'#') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring name = line.substr(0, eq), val = line.substr(eq + 1);
        for (auto& f : fields) {
            if (!f.exp || name != f.name) continue;
            if (f.type == 2) *(std::wstring*)f.p = core::UnescapeField(val);
            else if (f.type == 1) *(bool*)f.p = wcstol(val.c_str(), nullptr, 10) != 0;
            else *(int*)f.p = std::clamp((int)wcstol(val.c_str(), nullptr, 10), f.lo, f.hi);
            n++;
            break;
        }
    }
    return n;
}

bool IsIgnoredProgram(const std::wstring& exe) {
    if (exe.empty()) return false;
    std::wstring e = core::Lower(exe);
    for (auto& line : core::SplitLines(g_set.ignoreList)) {
        std::wstring t = core::Lower(core::Trim(line));
        if (t.empty()) continue;
        if (t == e || t + L".exe" == e) return true;
    }
    return false;
}

// ---- local diagnostic log: no clipboard content, bounded to 256 KB (the older half is dropped)
void LogEvent(const std::wstring& message) {
    if (!g_set.logging || g_store.dataRoot.empty()) return;
    std::wstring path = JoinPath(g_store.dataRoot, L"diagnostics.log");
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t ts[40];
    _snwprintf(ts, 40, L"%04d-%02d-%02d %02d:%02d:%02d  ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::string line = core::ToUtf8(std::wstring(ts) + message + L"\r\n");
    std::string cur;
    ReadFileBytes(path, cur);
    if (cur.size() > 256 * 1024) cur = cur.substr(cur.size() / 2);
    cur += line;
    WriteFileAtomic(path, cur.data(), cur.size());
}

std::wstring ReadLog() {
    std::string raw;
    if (!ReadFileBytes(JoinPath(g_store.dataRoot, L"diagnostics.log"), raw) || raw.empty()) return L"(the log is empty)";
    if (raw.size() > 60000) raw = raw.substr(raw.size() - 60000);
    return core::FromUtf8(raw);
}

uint64_t FreeDiskBytes(const std::wstring& dir) {
    ULARGE_INTEGER avail = {}, total = {}, freeAll = {};
    if (!GetDiskFreeSpaceExW(dir.c_str(), &avail, &total, &freeAll)) return ~0ULL;      // unknown: do not block recording
    return avail.QuadPart;
}

// A backup must stay on this PC: refuse network drives, UNC paths and the usual cloud-sync folders (including the folders named in
// the OneDrive environment variables). Where it cannot tell, the path is accepted: other software that syncs a folder is outside our control.
bool IsNetworkOrCloudPath(const std::wstring& path, std::wstring* why) {
    auto no = [&](const wchar_t* w) { if (why) *why = w; return true; };
    if (path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\') return no(L"This is a network location.");
    if (path.size() >= 3 && path[1] == L':') {
        wchar_t root[4] = {path[0], L':', L'\\', 0};
        if (GetDriveTypeW(root) == DRIVE_REMOTE) return no(L"This is a network drive.");
    }
    if (core::PathLooksCloudSynced(path)) return no(L"This looks like a cloud-synchronised folder (OneDrive, Dropbox, Google Drive ...).");
    for (const wchar_t* env : {L"OneDrive", L"OneDriveConsumer", L"OneDriveCommercial"}) {
        wchar_t v[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(env, v, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            std::wstring root = core::Lower(v), p = core::Lower(path);
            if (p.size() >= root.size() && p.compare(0, root.size(), root) == 0) return no(L"This folder is inside your OneDrive.");
        }
    }
    return false;
}
