// Phase 5 engine (3.12): maintenance plan, crash analysis, Windows Update repair, repair wizard, battery and power plans,
// persistence audit, ports/firewall/hosts review, browser extension audit, tweaks catalog, focus profiles,
// settings export/import and the support bundle. Every command is reached through FeatureCall() (see webui.cpp).
// Read-only unless the command name says otherwise; every change is journaled and (where possible) reversible.
#include <winsock2.h>
#include <ws2ipdef.h>
#include <ws2tcpip.h>
#include "app.h"
#include "json.h"
#include "../core/text.h"
#include <iphlpapi.h>
#include <wbemidl.h>
#include <winevt.h>
#include <shellapi.h>
#include <shlobj.h>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <algorithm>
#include <set>
#include <map>

namespace fsu {
using std::string; using std::wstring;
bool Wmi(const wchar_t* ns, const wchar_t* wql, const std::function<void(IWbemClassObject*)>& row, wstring& err);
wstring Get(IWbemClassObject* o, const wchar_t* name);
int GetI(IWbemClassObject* o, const wchar_t* name);
std::vector<TestResult> RunSelfTest(bool network, const std::function<void(const wstring&)>& progress);
wstring SelfTestReport(const std::vector<TestResult>& r);

// ---------------- helpers ----------------
static string U(const wstring& w) { return ToUtf8(w); }
static wstring W(const string& s) { return FromUtf8(s); }
static string Err(const wstring& e) { return js::Obj().boolean("ok", false).str("error", U(e)).done(); }
static wstring Trim(const wstring& s) { size_t a = s.find_first_not_of(L" \t\r\n"); if (a == wstring::npos) return L""; return s.substr(a, s.find_last_not_of(L" \t\r\n") - a + 1); }
static string ReadAll(const wstring& p, size_t maxBytes = 16u << 20) { std::ifstream f(std::filesystem::path(p), std::ios::binary); std::ostringstream o; o << f.rdbuf(); string s = o.str(); if (s.size() > maxBytes) s.resize(maxBytes); return s; }
static wstring OemW(const string& s) { string t; for (char c : s) if (c) t += c; if (t.empty()) return L""; int n = MultiByteToWideChar(CP_OEMCP, 0, t.data(), (int)t.size(), nullptr, 0); wstring w(n, 0); MultiByteToWideChar(CP_OEMCP, 0, t.data(), (int)t.size(), &w[0], n); return w; }
static wstring ExePath() { wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); return p; }
static wstring Stamp() { SYSTEMTIME t; GetLocalTime(&t); wchar_t b[40]; swprintf(b, 40, L"%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond); return b; }
static wstring Tail(const wstring& s, size_t n) { return s.size() <= n ? s : L"…" + s.substr(s.size() - n); }
static bool RegDw(HKEY r, const wstring& sub, const wstring& name, DWORD& v) { HKEY k; if (RegOpenKeyExW(r, sub.c_str(), 0, KEY_READ, &k) != 0) return false; DWORD t = 0, n = 4; bool ok = RegQueryValueExW(k, name.c_str(), nullptr, &t, (BYTE*)&v, &n) == 0 && t == REG_DWORD; RegCloseKey(k); return ok; }
static bool RegStr(HKEY r, const wstring& sub, const wstring& name, wstring& v) { HKEY k; if (RegOpenKeyExW(r, sub.c_str(), 0, KEY_READ, &k) != 0) return false; DWORD t = 0, n = 0; bool ok = false; if (RegQueryValueExW(k, name.c_str(), nullptr, &t, nullptr, &n) == 0 && (t == REG_SZ || t == REG_EXPAND_SZ) && n) { std::vector<wchar_t> b(n / 2 + 2, 0); if (RegQueryValueExW(k, name.c_str(), nullptr, &t, (BYTE*)b.data(), &n) == 0) { v = b.data(); ok = true; } } RegCloseKey(k); return ok; }
static bool RegSetDw(HKEY r, const wstring& sub, const wstring& name, DWORD v) { HKEY k; if (RegCreateKeyExW(r, sub.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != 0) return false; bool ok = RegSetValueExW(k, name.c_str(), 0, REG_DWORD, (const BYTE*)&v, 4) == 0; RegCloseKey(k); return ok; }
static bool RegSetStr(HKEY r, const wstring& sub, const wstring& name, const wstring& v) { HKEY k; if (RegCreateKeyExW(r, sub.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != 0) return false; bool ok = RegSetValueExW(k, name.c_str(), 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * 2)) == 0; RegCloseKey(k); return ok; }
static void RegDelVal(HKEY r, const wstring& sub, const wstring& name) { HKEY k; if (RegOpenKeyExW(r, sub.c_str(), 0, KEY_SET_VALUE, &k) == 0) { RegDeleteValueW(k, name.c_str()); RegCloseKey(k); } }
static bool RegKeyExists(HKEY r, const wstring& sub) { HKEY k; if (RegOpenKeyExW(r, sub.c_str(), 0, KEY_READ, &k) != 0) return false; RegCloseKey(k); return true; }
static std::vector<wstring> RegSubKeys(HKEY r, const wstring& sub) { std::vector<wstring> o; HKEY k; if (RegOpenKeyExW(r, sub.c_str(), 0, KEY_READ, &k) != 0) return o; wchar_t n[256]; for (DWORD i = 0;; ++i) { DWORD len = 256; if (RegEnumKeyExW(k, i, n, &len, nullptr, nullptr, nullptr, nullptr) != 0) break; o.push_back(n); } RegCloseKey(k); return o; }
static string XAttr(const string& xml, const char* attr) { string key = string(attr) + "='"; size_t p = xml.find(key); if (p == string::npos) return ""; p += key.size(); size_t e = xml.find('\'', p); return e == string::npos ? "" : xml.substr(p, e - p); }
static string XNamed(const string& xml, const char* name) { string key = string("Name='") + name + "'>"; size_t p = xml.find(key); if (p == string::npos) return ""; p += key.size(); size_t e = xml.find('<', p); return e == string::npos ? "" : xml.substr(p, e - p); }
static string XData(const string& xml, int idx) { size_t p = 0; for (int i = 0; i <= idx; ++i) { p = xml.find("<Data", p); if (p == string::npos) return ""; if (i < idx) p += 5; } p = xml.find('>', p); if (p == string::npos) return ""; ++p; size_t e = xml.find("</Data>", p); return e == string::npos ? "" : xml.substr(p, e - p); }
static void QueryEvents(const wchar_t* channel, const wchar_t* query, int maxN, const std::function<void(const string&)>& each) {
    EVT_HANDLE q = EvtQuery(nullptr, channel, query, EvtQueryChannelPath | EvtQueryReverseDirection); if (!q) return; EVT_HANDLE evs[16]; DWORD got = 0; int total = 0;
    while (total < maxN && EvtNext(q, 16, evs, 1000, 0, &got)) { for (DWORD i = 0; i < got; ++i) { ++total; DWORD need = 0, props = 0; EvtRender(nullptr, evs[i], EvtRenderEventXml, 0, nullptr, &need, &props); if (need && need < 200000) { std::vector<wchar_t> x(need / 2 + 2); if (EvtRender(nullptr, evs[i], EvtRenderEventXml, need, x.data(), &need, &props)) each(ToUtf8(x.data())); } EvtClose(evs[i]); } }
    EvtClose(q);
}

// ---------------- small persistent store (features.txt: key=value per line) ----------------
static wstring FeatPath() { return DataDir() + L"\\features.txt"; }
static std::map<string, string> FeatLoad() { std::map<string, string> m; std::istringstream in(ReadAll(FeatPath(), 1 << 20)); string l; while (std::getline(in, l)) { if (!l.empty() && l.back() == '\r') l.pop_back(); size_t e = l.find('='); if (e != string::npos && e > 0) m[l.substr(0, e)] = l.substr(e + 1); } return m; }
static string FeatGet(const string& k, const string& d = "") { auto m = FeatLoad(); auto it = m.find(k); return it == m.end() ? d : it->second; }
static void FeatSet(const string& k, const string& v) { auto m = FeatLoad(); if (v.empty()) m.erase(k); else m[k] = v; string o; for (auto& p : m) o += p.first + "=" + p.second + "\n"; AtomicWrite(FeatPath(), o); }

// ---------------- 1. maintenance plan ----------------
static const wchar_t* kPlanTask = L"FeatherSystemUtilities\\Maintenance";
static bool PlanScheduled() { string o; DWORD c = 1; return RunCapture(L"schtasks /Query /TN \"" + wstring(kPlanTask) + L"\"", o, 15000, &c) && c == 0; }
void RemoveMaintenanceTask() { string o; RunCapture(L"schtasks /Delete /TN \"" + wstring(kPlanTask) + L"\" /F", o, 15000); }
static bool ValidTime(const string& t) { return t.size() == 5 && t[2] == ':' && isdigit((unsigned char)t[0]) && isdigit((unsigned char)t[1]) && isdigit((unsigned char)t[3]) && isdigit((unsigned char)t[4]) && atoi(t.c_str()) < 24 && atoi(t.c_str() + 3) < 60; }
static string PlanJson() {
    js::Obj p; for (const char* k : {"clean", "disk", "security", "updates"}) p.boolean(k, FeatGet(string("plan.") + k, "1") == "1");
    p.str("when", FeatGet("plan.when", "weekly")).str("time", FeatGet("plan.time", "09:30")).boolean("scheduled", PlanScheduled());
    string last = ReadAll(DataDir() + L"\\maintenance-last.json", 1 << 20);
    return js::Obj().boolean("ok", true).raw("plan", p.done()).raw("last", last.empty() ? "null" : last).done();
}
static string PlanSet(const js::V& a) {
    for (const char* k : {"clean", "disk", "security", "updates"}) FeatSet(string("plan.") + k, a.boolean(k, true) ? "1" : "0");
    string when = a.str("when", "weekly"), tm = a.str("time", "09:30"); if (when != "daily" && when != "weekly" && when != "monthly" && when != "off") when = "weekly"; if (!ValidTime(tm)) tm = "09:30";
    FeatSet("plan.when", when); FeatSet("plan.time", tm);
    if (when == "off") { RemoveMaintenanceTask(); return js::Obj().boolean("ok", true).str("note", "Scheduled run turned off.").done(); }
    string sc = when == "daily" ? "DAILY" : when == "weekly" ? "WEEKLY" : "MONTHLY"; string out; DWORD code = 1;
    wstring cmd = L"schtasks /Create /TN \"" + wstring(kPlanTask) + L"\" /TR \"\\\"" + ExePath() + L"\\\" --maintenance\" /SC " + W(sc) + L" /ST " + W(tm) + L" /F";
    if (!RunCapture(cmd, out, 30000, &code) || code != 0) return Err(L"Windows Task Scheduler refused the task: " + Trim(OemW(out)));
    WriteJournal(L"Maintenance plan", L"Maintenance", L"", W(when + " at " + tm), L"scheduled", true);
    return js::Obj().boolean("ok", true).str("note", "Scheduled " + when + " at " + tm + ". It runs only while you are signed in.").done();
}
string MaintenanceRun(bool doClean, bool doDisk, bool doSec, bool doUpd) {
    js::Arr steps; ULONGLONG freed = 0; auto add = [&](const char* id, const wstring& title, const wstring& res, bool attn) { steps.add(js::Obj().str("id", id).str("title", U(title)).str("result", U(res)).boolean("attn", attn).done()); };
    if (doClean) {
        CleanScan s = ScanCleaner(Cfg().keepRecent); std::vector<CleanItem> sel; for (auto& it : s.items) if (it.kind == 0 && it.risk == 0 && !it.needsAdmin && it.bytes > 0) sel.push_back(it);
        if (sel.empty()) add("clean", L"Clean junk files", L"Nothing safe to remove right now.", false);
        else { CleanResult r; RunClean(sel, Cfg().keepRecent, r, false); freed = r.bytes; add("clean", L"Clean junk files", L"Removed " + FormatBytes(r.bytes) + L" from " + std::to_wstring(sel.size()) + L" low-risk locations" + (r.failed ? L" (" + std::to_wstring(r.failed) + L" could not be removed)." : L"."), r.failed > 0); }
    }
    if (doDisk) {
        DiskReport d = ReadDiskHealth(); std::vector<wstring> pr; for (auto& x : d.disks) { if (x.healthCode == 1 || x.healthCode == 2) pr.push_back(x.name + L" reports " + x.health); if (x.wear >= 80) pr.push_back(x.name + L" has used " + std::to_wstring(x.wear) + L"% of its life"); if (x.temp >= 60) pr.push_back(x.name + L" is hot (" + std::to_wstring(x.temp) + L" °C)"); }
        for (auto& v : d.vols) if (v.total && v.free * 10 < v.total) pr.push_back(v.path + L" has under 10% free"); if (d.predictFail == 1) pr.push_back(L"A drive predicts failure (SMART)");
        wstring t; for (auto& s : pr) t += (t.empty() ? L"" : L"; ") + s; add("disk", L"Check drive health", pr.empty() ? L"Drives look healthy." : t, !pr.empty());
    }
    if (doSec) { auto items = SecurityChecklist(); int bad = 0; wstring t; for (auto& i : items) if (!i.good) { ++bad; if (bad <= 4) t += (t.empty() ? L"" : L"; ") + i.title; } add("security", L"Check Windows protection", bad ? std::to_wstring(bad) + L" worth reviewing: " + t : L"Nothing needs attention.", bad > 0); }
    if (doUpd) { wstring v; if (!WingetPresent(v)) add("updates", L"Check app updates", L"winget is not installed, so app updates were not checked.", false); else { std::vector<WingetPkg> up; wstring e; if (!WingetUpgradable(up, e)) add("updates", L"Check app updates", L"Could not check: " + e, true); else { wstring t; for (size_t i = 0; i < up.size() && i < 5; ++i) t += (t.empty() ? L"" : L", ") + up[i].name; add("updates", L"Check app updates", up.empty() ? L"All apps are up to date." : std::to_wstring(up.size()) + L" can be updated: " + t + (up.size() > 5 ? L"…" : L""), !up.empty()); } } }
    js::Obj o; o.boolean("ok", true).str("time", U(NowIsoUtc())).num("freed", (double)freed).raw("steps", steps.done()); string json = o.done();
    AtomicWrite(DataDir() + L"\\maintenance-last.json", json); WriteJournal(L"Maintenance plan", L"Maintenance", L"", L"freed " + FormatBytes(freed), L"ok", false); return json;
}
static string PlanRunNow(const js::V& a) { return MaintenanceRun(a.boolean("clean", true), a.boolean("disk", true), a.boolean("security", true), a.boolean("updates", true)); }
int MaintenanceHeadless() { MaintenanceRun(FeatGet("plan.clean", "1") == "1", FeatGet("plan.disk", "1") == "1", FeatGet("plan.security", "1") == "1", FeatGet("plan.updates", "1") == "1"); return 0; }

// ---------------- 2. crash analysis ----------------
struct Bc { DWORD code; const char* name; const char* why; };
static const Bc kBc[] = {
    {0x0A, "IRQL_NOT_LESS_OR_EQUAL", "A driver or hardware touched memory it should not have. Usually a faulty driver or failing RAM."},
    {0x1A, "MEMORY_MANAGEMENT", "Windows found a memory problem. Test the RAM and update drivers."},
    {0x1E, "KMODE_EXCEPTION_NOT_HANDLED", "A kernel component crashed. Often a driver; check what you installed or updated just before."},
    {0x24, "NTFS_FILE_SYSTEM", "The file system is damaged or the drive is failing. Back up first, then run a disk check."},
    {0x3B, "SYSTEM_SERVICE_EXCEPTION", "A system service or driver crashed. Update graphics, chipset and antivirus drivers."},
    {0x4E, "PFN_LIST_CORRUPT", "Memory bookkeeping was corrupted, usually by a driver or bad RAM."},
    {0x50, "PAGE_FAULT_IN_NONPAGED_AREA", "Windows read memory that does not exist. Faulty RAM, a driver or antivirus software."},
    {0x51, "REGISTRY_ERROR", "Windows had trouble reading the registry. The drive may be failing."},
    {0x7A, "KERNEL_DATA_INPAGE_ERROR", "Windows could not read data back from the drive. Check cables and the Disk health page."},
    {0x7E, "SYSTEM_THREAD_EXCEPTION_NOT_HANDLED", "A system thread crashed, usually inside a driver."},
    {0x7F, "UNEXPECTED_KERNEL_MODE_TRAP", "The processor raised an error Windows could not handle: bad RAM, overheating or an unstable overclock."},
    {0x8E, "KERNEL_MODE_EXCEPTION_NOT_HANDLED", "A kernel component crashed, often a driver."},
    {0x9F, "DRIVER_POWER_STATE_FAILURE", "A driver failed during sleep, wake or shutdown. Update drivers; check USB and network adapters."},
    {0xBE, "ATTEMPTED_WRITE_TO_READONLY_MEMORY", "A driver wrote to protected memory. Update or remove recently added drivers."},
    {0xC2, "BAD_POOL_CALLER", "A driver misused memory. Update or roll back recent drivers."},
    {0xC4, "DRIVER_VERIFIER_DETECTED_VIOLATION", "Driver Verifier caught a driver misbehaving. Turn Verifier off unless you are debugging."},
    {0xC5, "DRIVER_CORRUPTED_EXPOOL", "A driver damaged memory. Update drivers."},
    {0xD1, "DRIVER_IRQL_NOT_LESS_OR_EQUAL", "A driver accessed memory wrongly. Update drivers, starting with network and graphics."},
    {0xE2, "MANUALLY_INITIATED_CRASH", "Someone or a tool triggered this crash on purpose."},
    {0xEA, "THREAD_STUCK_IN_DEVICE_DRIVER", "A graphics driver stopped responding. Update or reinstall the graphics driver."},
    {0xF4, "CRITICAL_OBJECT_TERMINATION", "A vital process ended. Often a failing drive or damaged system files; run the repair wizard."},
    {0xFC, "ATTEMPTED_EXECUTE_OF_NOEXECUTE_MEMORY", "A driver or malware tried to run code from data memory."},
    {0x109, "CRITICAL_STRUCTURE_CORRUPTION", "Kernel data was changed illegally: a faulty driver, bad RAM or malware."},
    {0x116, "VIDEO_TDR_FAILURE", "The graphics driver stopped responding and could not recover. Update the graphics driver and check temperatures."},
    {0x117, "VIDEO_TDR_TIMEOUT_DETECTED", "The graphics driver took too long to respond. Update the graphics driver."},
    {0x119, "VIDEO_SCHEDULER_INTERNAL_ERROR", "The graphics scheduler failed: a graphics driver or hardware fault."},
    {0x124, "WHEA_UNCORRECTABLE_ERROR", "A hardware error: CPU, RAM, drive, overheating or an unstable overclock."},
    {0x133, "DPC_WATCHDOG_VIOLATION", "A driver or drive took too long. Update storage and chipset drivers and the SSD firmware."},
    {0x139, "KERNEL_SECURITY_CHECK_FAILURE", "Kernel data was corrupted: a driver, bad RAM or a failing drive."},
};
static const Bc* FindBc(DWORD c) { for (auto& b : kBc) if (b.code == c) return &b; return nullptr; }
static string CrashList(const js::V&) {
    js::Arr bs, apps; int seen = 0;
    QueryEvents(L"System", L"*[System[(EventID=1001 and Provider[@Name='Microsoft-Windows-WER-SystemErrorReporting']) or (EventID=41 and Provider[@Name='Microsoft-Windows-Kernel-Power'])]]", 80, [&](const string& xml) {
        string id = XAttr(xml, "EventID"); size_t ep = xml.find("<EventID"); if (ep != string::npos) { size_t g = xml.find('>', ep); size_t e2 = xml.find('<', g); id = xml.substr(g + 1, e2 - g - 1); }
        string tm = XAttr(xml, "SystemTime"); if (tm.size() > 19) tm = tm.substr(0, 19); for (auto& c : tm) if (c == 'T') c = ' ';
        DWORD code = 0; bool bsod = false;
        if (id == "1001") { string p = XNamed(xml, "param1"); size_t x = p.find("0x"); if (x != string::npos) { code = (DWORD)strtoul(p.c_str() + x, nullptr, 16); bsod = true; } }
        else if (id == "41") { code = (DWORD)atol(XNamed(xml, "BugcheckCode").c_str()); if (code) return; }   // already listed through event 1001
        if (++seen > 40) return;
        const Bc* b = bsod ? FindBc(code) : nullptr; char hex[24]; snprintf(hex, sizeof hex, "0x%X", (unsigned)code);
        bs.add(js::Obj().str("time", tm).str("kind", bsod ? "Blue screen" : "Unexpected shutdown").str("code", bsod ? hex : "").str("name", b ? b->name : "")
            .str("why", bsod ? (b ? b->why : "This stop code is not in Feather's table. Search the code online with your Windows version.") : "Windows restarted without shutting down cleanly: power loss, the reset button, overheating or a hard freeze.").done());
    });
    std::map<string, std::pair<int, string>> grp;
    QueryEvents(L"Application", L"*[System[(EventID=1000) and Provider[@Name='Application Error']]]", 250, [&](const string& xml) { string app = XData(xml, 0), mod = XData(xml, 3); if (app.empty()) return; string tm = XAttr(xml, "SystemTime"); if (tm.size() > 19) tm = tm.substr(0, 19); for (auto& c : tm) if (c == 'T') c = ' '; auto& g = grp[app + "|" + mod]; if (!g.first++) g.second = tm; });
    std::vector<std::pair<string, std::pair<int, string>>> v(grp.begin(), grp.end()); std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second.first > b.second.first; });
    for (size_t i = 0; i < v.size() && i < 25; ++i) { size_t bar = v[i].first.find('|'); apps.add(js::Obj().str("app", v[i].first.substr(0, bar)).str("module", v[i].first.substr(bar + 1)).num("count", v[i].second.first).str("last", v[i].second.second).done()); }
    string dumps; std::error_code ec; wstring dir = ExpandEnv(L"%SystemRoot%\\Minidump"); int n = 0; if (std::filesystem::exists(dir, ec)) for (auto& f : std::filesystem::directory_iterator(dir, ec)) { (void)f; ++n; }
    return js::Obj().boolean("ok", true).raw("blue", bs.done()).raw("apps", apps.done()).num("dumps", n).done();
}

// ---------------- 3. Windows Update repair ----------------
static string WuStatus(const js::V&) {
    WuLast t = WuLastTimes(); int baks = 0; std::error_code ec; for (const wchar_t* d : {L"%SystemRoot%\\SoftwareDistribution.bak*", L"%SystemRoot%\\System32\\catroot2.bak*"}) { (void)d; }
    for (auto& f : std::filesystem::directory_iterator(ExpandEnv(L"%SystemRoot%"), ec)) if (f.path().filename().wstring().rfind(L"SoftwareDistribution.bak", 0) == 0) ++baks;
    DWORD pend = 0; bool reboot = RegKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired") || RegKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending"); (void)pend;
    return js::Obj().boolean("ok", true).str("lastCheck", U(t.detect)).str("lastInstall", U(t.install)).num("oldCopies", baks).boolean("rebootPending", reboot).done();
}
static string WuRepair(const js::V&) {
    if (!IsElevated()) return Err(L"Administrator rights are required to repair Windows Update.");
    wstring log; auto step = [&](const wstring& cmd, bool must) { string o; DWORD c = 1; bool ok = RunCapture(cmd, o, 120000, &c) && (c == 0 || !must); wstring t = Trim(OemW(o)); size_t nl = t.find(L'\n'); log += (ok ? L"OK   " : L"FAIL ") + cmd + (t.empty() ? L"" : L"  → " + t.substr(0, nl)) + L"\n"; return ok; };
    const wchar_t* svcs[] = {L"wuauserv", L"bits", L"cryptsvc", L"msiserver"}; for (auto s : svcs) step(L"net stop " + wstring(s) + L" /y", false);
    wstring stamp = Stamp(), win = ExpandEnv(L"%SystemRoot%"); int moved = 0;
    for (auto& pr : std::vector<std::pair<wstring, wstring>>{{win + L"\\SoftwareDistribution", win + L"\\SoftwareDistribution.bak-" + stamp}, {win + L"\\System32\\catroot2", win + L"\\System32\\catroot2.bak-" + stamp}}) {
        if (GetFileAttributesW(pr.first.c_str()) == INVALID_FILE_ATTRIBUTES) { log += L"SKIP " + pr.first + L" (not found)\n"; continue; }
        if (MoveFileW(pr.first.c_str(), pr.second.c_str())) { ++moved; log += L"OK   renamed " + pr.first + L" → " + pr.second + L"\n"; } else log += L"FAIL rename " + pr.first + L": " + Win32Err(GetLastError()) + L"\n"; }
    for (int i = 3; i >= 0; --i) step(L"net start " + wstring(svcs[i]), false);
    WriteJournal(L"Windows Update components", L"Update repair", L"", L"renamed " + std::to_wstring(moved) + L" folders (kept as .bak)", moved ? L"ok" : L"nothing renamed", true);
    return js::Obj().boolean("ok", moved > 0).str("error", moved ? "" : "Nothing could be renamed; see the log.").str("log", U(log)).str("note", "Windows rebuilds the folders on the next update check. The old copies were kept as .bak folders; delete them later to free space.").done();
}

// ---------------- 4. repair wizard ----------------
static string RepairRun(const js::V& a) {
    if (!IsElevated()) return Err(L"Administrator rights are required.");
    string tool = a.str("tool"); wstring cmd, drv = W(a.str("drive", "C")); if (drv.size() != 1 || !iswalpha(drv[0])) drv = L"C"; DWORD timeout = 90 * 60 * 1000;
    if (tool == "sfc") cmd = L"sfc /scannow"; else if (tool == "dism-scan") cmd = L"DISM /Online /Cleanup-Image /ScanHealth"; else if (tool == "dism-restore") cmd = L"DISM /Online /Cleanup-Image /RestoreHealth";
    else if (tool == "chkdsk") cmd = L"chkdsk " + drv + L": /scan"; else if (tool == "optimize") cmd = L"defrag " + drv + L": /O"; else if (tool == "trim") cmd = L"defrag " + drv + L": /L"; else return Err(L"Unknown repair tool.");
    string out; DWORD code = 1; ULONGLONG t0 = GetTickCount64(); bool done = RunCapture(cmd, out, timeout, &code); wstring txt = Trim(OemW(out)); size_t first = 0; (void)first;
    WriteJournal(L"Windows repair", L"Repair wizard", L"", L"ran " + cmd + L" (exit " + std::to_wstring(code) + L")", done ? L"ok" : L"timed out", false);
    return js::Obj().boolean("ok", done).str("error", done ? "" : "The tool did not finish within 90 minutes.").num("exit", code).num("seconds", (double)((GetTickCount64() - t0) / 1000)).str("output", U(Tail(txt, 3000))).done();
}

// ---------------- 5. battery and power ----------------
static wstring ActivePlan(wstring* name) { string o; wstring g; if (RunCapture(L"powercfg /getactivescheme", o, 15000)) { wstring t = OemW(o); size_t p = t.find(L": "); if (p != wstring::npos) { g = Trim(t.substr(p + 2, 36)); size_t a = t.find(L'('), b = t.rfind(L')'); if (name && a != wstring::npos && b != wstring::npos && b > a) *name = t.substr(a + 1, b - a - 1); } } return g; }
static bool GuidOk(const wstring& g) { if (g.size() != 36) return false; for (size_t i = 0; i < 36; ++i) { wchar_t c = g[i]; if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != L'-') return false; } else if (!iswxdigit(c)) return false; } return true; }
static string BatteryInfo(const js::V&) {
    long design = 0, full = 0, remain = 0, rate = 0; bool present = false, charging = false, online = false; int pct = -1; wstring chem, e;
    Wmi(L"root\\wmi", L"SELECT * FROM BatteryStaticData", [&](IWbemClassObject* o) { design = _wtol(Get(o, L"DesignedCapacity").c_str()); present = true; }, e);
    Wmi(L"root\\wmi", L"SELECT * FROM BatteryFullChargedCapacity", [&](IWbemClassObject* o) { full = _wtol(Get(o, L"FullChargedCapacity").c_str()); }, e);
    Wmi(L"root\\wmi", L"SELECT * FROM BatteryStatus", [&](IWbemClassObject* o) { remain = _wtol(Get(o, L"RemainingCapacity").c_str()); rate = _wtol(Get(o, L"ChargeRate").c_str()); charging = GetI(o, L"Charging") != 0; online = GetI(o, L"PowerOnline") != 0; }, e);
    Wmi(L"root\\cimv2", L"SELECT * FROM Win32_Battery", [&](IWbemClassObject* o) { present = true; pct = _wtoi(Get(o, L"EstimatedChargeRemaining").c_str()); int c = _wtoi(Get(o, L"Chemistry").c_str()); chem = c == 3 ? L"Lead-acid" : c == 4 ? L"Nickel-cadmium" : c == 5 ? L"Nickel metal hydride" : c == 6 ? L"Lithium-ion" : c == 8 ? L"Lithium polymer" : L""; }, e);
    int wear = (design > 0 && full > 0) ? (int)std::max(0L, 100 - full * 100 / design) : -1;
    js::Arr plans; string o; wstring act = ActivePlan(nullptr); if (RunCapture(L"powercfg /list", o, 15000)) { std::wistringstream in(OemW(o)); wstring l; while (std::getline(in, l)) { size_t p = l.find(L"GUID: "); if (p == wstring::npos) continue; wstring g = Trim(l.substr(p + 6, 36)); size_t a = l.find(L'('), b = l.rfind(L')'); if (!GuidOk(g)) continue; plans.add(js::Obj().str("guid", U(g)).str("name", U(a != wstring::npos && b > a ? l.substr(a + 1, b - a - 1) : L"")).boolean("active", _wcsicmp(g.c_str(), act.c_str()) == 0).done()); } }
    return js::Obj().boolean("ok", true).boolean("present", present).num("design", (double)design).num("full", (double)full).num("remaining", (double)remain).num("rate", (double)rate).num("percent", pct).num("wear", wear).boolean("charging", charging).boolean("online", online).str("chemistry", U(chem)).raw("plans", plans.done()).done();
}
static string PowerSet(const js::V& a) { wstring g = W(a.str("guid")); if (!GuidOk(g)) return Err(L"Not a valid power plan."); string o; DWORD c = 1; if (!RunCapture(L"powercfg /setactive " + g, o, 15000, &c) || c) return Err(L"Windows could not switch to that plan: " + Trim(OemW(o))); WriteJournal(L"Power plan", L"Power", L"", g, L"ok", true); return js::Obj().boolean("ok", true).done(); }
static string BatteryReport(const js::V&) { wstring p = SubDir(L"reports") + L"\\battery-report.html"; string o; DWORD c = 1; if (!RunCapture(L"powercfg /batteryreport /output \"" + p + L"\"", o, 60000, &c) || c) return Err(L"Windows could not create the report: " + Trim(OemW(o))); ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return js::Obj().boolean("ok", true).str("path", U(p)).done(); }

// ---------------- 6. focus profiles ----------------
struct Focus { const char* id; const wchar_t* title; const wchar_t* guid; const wchar_t* desc; bool game; };
static const Focus kFocus[] = {
    {"gaming", L"Gaming", L"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c", L"High performance power plan and Windows Game Mode on. Uses more power.", true},
    {"work", L"Work", L"381b4222-f694-41f0-9685-ff5bb260df2e", L"Balanced power plan: normal speed, saves power when idle.", false},
    {"saver", L"Battery saver", L"a1841308-3541-4fab-bc81-f71556f20b4a", L"Power saver plan: slower, but your battery lasts longer.", false}};
static string FocusState(const js::V&) { js::Arr a; for (auto& f : kFocus) a.add(js::Obj().str("id", f.id).str("title", U(f.title)).str("desc", U(f.desc)).done()); wstring nm; wstring act = ActivePlan(&nm); return js::Obj().boolean("ok", true).str("active", U(act)).str("activeName", U(nm)).str("previous", FeatGet("focus.prev")).raw("profiles", a.done()).done(); }
static string FocusApply(const js::V& a) {
    string id = a.str("id"); for (auto& f : kFocus) if (id == f.id) {
        wstring cur = ActivePlan(nullptr); if (FeatGet("focus.prev").empty() && GuidOk(cur)) FeatSet("focus.prev", U(cur));
        string o; DWORD c = 1; if (!RunCapture(L"powercfg /setactive " + wstring(f.guid), o, 15000, &c) || c) return Err(L"This power plan is not available on this PC (some laptops hide it): " + Trim(OemW(o)));
        if (f.game) RegSetDw(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled", 1);
        WriteJournal(L"Focus profile", L"Focus", cur, f.title, L"ok", true); return js::Obj().boolean("ok", true).done(); }
    return Err(L"Unknown profile.");
}
static string FocusRevert(const js::V&) { wstring p = W(FeatGet("focus.prev")); if (!GuidOk(p)) return Err(L"There is nothing to go back to."); string o; DWORD c = 1; if (!RunCapture(L"powercfg /setactive " + p, o, 15000, &c) || c) return Err(L"Windows could not restore the earlier plan."); FeatSet("focus.prev", ""); return js::Obj().boolean("ok", true).done(); }

// ---------------- 7. persistence audit ----------------
static bool Suspicious(const wstring& cmd, bool exists) { wstring l = Lower(cmd); return !exists || l.find(L"\\temp\\") != wstring::npos || l.find(L"\\users\\public\\") != wstring::npos || l.find(L"\\appdata\\local\\temp") != wstring::npos || (l.find(L"powershell") != wstring::npos && (l.find(L"-enc") != wstring::npos || l.find(L"hidden") != wstring::npos)) || l.find(L"mshta") != wstring::npos || l.find(L"wscript") != wstring::npos; }
static string PersistAudit(const js::V&) {
    js::Arr rows; int review = 0;
    auto add = [&](const wstring& where, const wstring& name, const wstring& value, bool bad, const wstring& why) { if (bad) ++review; rows.add(js::Obj().str("where", U(where)).str("name", U(name)).str("value", U(value)).boolean("review", bad).str("why", U(why)).done()); };
    StartupScan su = ScanStartup(); for (auto& e : su.entries) { if (e.microsoft) continue; bool ex = !e.program.empty() && FileExistsExpanded(e.program); bool bad = Suspicious(e.command, ex || e.program.empty()); add(e.type.empty() ? e.location : e.type, e.name, e.command, bad, bad ? (ex ? L"Runs from or through a location malware commonly uses." : L"The program file is missing.") : L""); }
    std::wstring e2; for (auto& t : ListAllTasks(e2)) { if (t.microsoft || !t.enabled) continue; bool bad = Suspicious(t.command, true); add(L"Scheduled task", t.name, t.command, bad, bad ? L"Unusual command line." : L""); }
    wstring v; const wchar_t* wl = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
    if (RegStr(HKEY_LOCAL_MACHINE, wl, L"Shell", v)) add(L"Winlogon", L"Shell", v, _wcsicmp(Trim(v).c_str(), L"explorer.exe") != 0, L"Normally just explorer.exe.");
    if (RegStr(HKEY_LOCAL_MACHINE, wl, L"Userinit", v)) { wstring l = Lower(Trim(v)); bool ok = l == L"c:\\windows\\system32\\userinit.exe," || l == L"c:\\windows\\system32\\userinit.exe"; add(L"Winlogon", L"Userinit", v, !ok, L"Normally C:\\Windows\\system32\\userinit.exe,"); }
    for (auto& k : RegSubKeys(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options")) if (RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\" + k, L"Debugger", v)) add(L"Image hijack (IFEO)", k, v, true, L"A debugger replaces this program every time it starts. Used by malware and by some legitimate tools.");
    if (RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Windows", L"AppInit_DLLs", v) && !Trim(v).empty()) add(L"AppInit DLLs", L"AppInit_DLLs", v, true, L"These DLLs load into almost every program. Rarely needed today.");
    for (auto& k : RegSubKeys(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Active Setup\\Installed Components")) if (RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Active Setup\\Installed Components\\" + k, L"StubPath", v) && !Trim(v).empty()) { bool bad = Suspicious(v, true); if (bad) add(L"Active Setup", k, v, true, L"Runs once per user at sign-in; unusual command line."); }
    if (RegStr(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"SCRNSAVE.EXE", v) && !Trim(v).empty()) add(L"Screen saver", L"SCRNSAVE.EXE", v, !FileExistsExpanded(v), L"A missing screen saver file is a leftover.");
    if (RegStr(HKEY_CLASSES_ROOT, L"exefile\\shell\\open\\command", L"", v)) add(L"File association", L".exe open command", v, Trim(v) != L"\"%1\" %*", L"Normally \"%1\" %*. Anything else runs before every program.");
    wstring err; Wmi(L"root\\subscription", L"SELECT * FROM __EventConsumer", [&](IWbemClassObject* o) { wstring n = Get(o, L"Name"), cmd = Get(o, L"CommandLineTemplate"); if (cmd.empty()) cmd = Get(o, L"ScriptFileName"); if (cmd.empty()) cmd = Get(o, L"ScriptText"); bool ms = n == L"SCM Event Log Consumer"; if (!ms) add(L"WMI event subscription", n, cmd.substr(0, 300), true, L"A hidden way to run code when something happens. Legitimate management tools use it; so does malware."); }, err);
    return js::Obj().boolean("ok", true).num("review", review).raw("rows", rows.done()).done();
}

// ---------------- 8. ports, firewall, hosts ----------------
static wstring ProcOf(DWORD pid, wstring* path) { if (!pid) return L"System idle"; if (pid == 4) return L"System"; HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return L"(protected process)"; wchar_t b[MAX_PATH * 2]; DWORD n = MAX_PATH * 2; wstring r = L"(unknown)"; if (QueryFullProcessImageNameW(h, 0, b, &n)) { if (path) *path = b; wstring p = b; size_t s = p.find_last_of(L'\\'); r = s == wstring::npos ? p : p.substr(s + 1); } CloseHandle(h); return r; }
static const char* PortNote(int p) { switch (p) { case 21: return "FTP: files and passwords travel unencrypted."; case 23: return "Telnet: unencrypted remote login."; case 135: return "Windows RPC."; case 139: return "NetBIOS file sharing."; case 445: return "Windows file sharing (SMB)."; case 3389: return "Remote Desktop."; case 5900: return "VNC remote control."; case 5985: case 5986: return "Windows remote management."; case 1900: return "UPnP device discovery."; default: return ""; } }
static string NetReview(const js::V&) {
    js::Arr ports; std::set<string> seen;
    auto addp = [&](const char* proto, const wstring& addr, int port, bool local, DWORD pid) { wstring path; wstring pn = ProcOf(pid, &path); string key = string(proto) + U(addr) + std::to_string(port) + std::to_string(pid); if (!seen.insert(key).second) return; const char* note = PortNote(port); bool watch = !local && (port == 21 || port == 23 || port == 3389 || port == 5900 || port == 5985 || port == 5986);
        ports.add(js::Obj().str("proto", proto).str("addr", U(addr)).num("port", port).str("scope", local ? "This PC only" : "Reachable from the network").num("pid", pid).str("process", U(pn)).str("path", U(path)).str("note", note).boolean("watch", watch).done()); };
    auto a4 = [](DWORD a, wstring& s, bool& loc) { in_addr x; x.s_addr = a; wchar_t b[64]; InetNtopW(AF_INET, &x, b, 64); s = b; loc = (a & 0xFF) == 127; };
    auto a6 = [](const UCHAR* a, wstring& s, bool& loc) { in6_addr x; memcpy(&x, a, 16); wchar_t b[96]; InetNtopW(AF_INET6, &x, b, 96); s = b; loc = IN6_IS_ADDR_LOOPBACK(&x); };
    { DWORD sz = 0; GetExtendedTcpTable(nullptr, &sz, TRUE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0); std::vector<BYTE> b(sz + 64); sz = (DWORD)b.size(); if (GetExtendedTcpTable(b.data(), &sz, TRUE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) == NO_ERROR) { auto* t = (MIB_TCPTABLE_OWNER_PID*)b.data(); for (DWORD i = 0; i < t->dwNumEntries; ++i) { wstring s; bool l; a4(t->table[i].dwLocalAddr, s, l); addp("TCP", s, ntohs((u_short)t->table[i].dwLocalPort), l, t->table[i].dwOwningPid); } } }
    { DWORD sz = 0; GetExtendedTcpTable(nullptr, &sz, TRUE, AF_INET6, TCP_TABLE_OWNER_PID_LISTENER, 0); std::vector<BYTE> b(sz + 64); sz = (DWORD)b.size(); if (GetExtendedTcpTable(b.data(), &sz, TRUE, AF_INET6, TCP_TABLE_OWNER_PID_LISTENER, 0) == NO_ERROR) { auto* t = (MIB_TCP6TABLE_OWNER_PID*)b.data(); for (DWORD i = 0; i < t->dwNumEntries; ++i) { wstring s; bool l; a6(t->table[i].ucLocalAddr, s, l); addp("TCP", s, ntohs((u_short)t->table[i].dwLocalPort), l, t->table[i].dwOwningPid); } } }
    { DWORD sz = 0; GetExtendedUdpTable(nullptr, &sz, TRUE, AF_INET, UDP_TABLE_OWNER_PID, 0); std::vector<BYTE> b(sz + 64); sz = (DWORD)b.size(); if (GetExtendedUdpTable(b.data(), &sz, TRUE, AF_INET, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) { auto* t = (MIB_UDPTABLE_OWNER_PID*)b.data(); for (DWORD i = 0; i < t->dwNumEntries; ++i) { wstring s; bool l; a4(t->table[i].dwLocalAddr, s, l); addp("UDP", s, ntohs((u_short)t->table[i].dwLocalPort), l, t->table[i].dwOwningPid); } } }
    js::Arr fw; for (auto& p : std::vector<std::pair<const wchar_t*, const char*>>{{L"DomainProfile", "Domain network"}, {L"StandardProfile", "Private network"}, {L"PublicProfile", "Public network"}}) { DWORD v = 2; bool ok = RegDw(HKEY_LOCAL_MACHINE, wstring(L"SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy\\") + p.first, L"EnableFirewall", v); fw.add(js::Obj().str("name", p.second).str("state", !ok ? "Unknown" : v ? "On" : "Off").boolean("good", ok && v != 0).done()); }
    js::Arr hosts; int n = 0, nonLoop = 0; { std::istringstream in(ReadAll(ExpandEnv(L"%SystemRoot%\\System32\\drivers\\etc\\hosts"), 2 << 20)); string l; int ln = 0; while (std::getline(in, l)) { ++ln; if (!l.empty() && l.back() == '\r') l.pop_back(); string t = l; size_t c = t.find('#'); if (c != string::npos) t = t.substr(0, c); std::istringstream ws(t); string ip, host; ws >> ip >> host; if (ip.empty() || host.empty()) continue; bool loop = ip == "127.0.0.1" || ip == "0.0.0.0" || ip == "::1"; if (loop && (host == "localhost" || host == "localhost.localdomain")) continue; ++n; if (!loop) ++nonLoop; hosts.add(js::Obj().num("n", ln).str("text", l).str("ip", ip).str("host", host).str("kind", loop ? "blocks" : "redirect").done()); } }
    return js::Obj().boolean("ok", true).raw("ports", ports.done()).raw("firewall", fw.done()).raw("hosts", hosts.done()).num("hostLines", n).num("redirects", nonLoop).done();
}
static string HostsRemove(const js::V& a) {
    if (!IsElevated()) return Err(L"Administrator rights are required to edit the hosts file.");
    wstring path = ExpandEnv(L"%SystemRoot%\\System32\\drivers\\etc\\hosts"); string raw = ReadAll(path, 4 << 20); std::vector<string> lines; { std::istringstream in(raw); string l; while (std::getline(in, l)) lines.push_back(l); }
    std::set<int> kill; for (auto& s : a.strs("lines")) { size_t bar = s.find('|'); if (bar == string::npos) continue; int n = atoi(s.c_str()); string text = s.substr(bar + 1); if (n < 1 || n > (int)lines.size()) continue; string cur = lines[n - 1]; if (!cur.empty() && cur.back() == '\r') cur.pop_back(); if (cur == text) kill.insert(n); }
    if (kill.empty()) return Err(L"The hosts file changed since it was read. Reload and try again.");
    wstring bak = SubDir(L"hosts-backups") + L"\\hosts-" + Stamp() + L".bak"; if (!CopyFileW(path.c_str(), bak.c_str(), FALSE)) return Err(L"Could not back up the hosts file: " + Win32Err(GetLastError()));
    string out; for (size_t i = 0; i < lines.size(); ++i) if (!kill.count((int)i + 1)) out += lines[i] + "\n"; if (!AtomicWrite(path, out)) return Err(L"Windows would not let Feather write the hosts file (security software may protect it).");
    WriteJournal(path, L"Hosts file", L"", L"removed " + std::to_wstring(kill.size()) + L" lines; backup " + bak, L"ok", true); return js::Obj().boolean("ok", true).num("removed", (double)kill.size()).str("backup", U(bak)).done();
}

// ---------------- 9. browser extension audit ----------------
static bool Broad(const string& s) { return s == "<all_urls>" || s == "*://*/*" || s == "http://*/*" || s == "https://*/*" || s == "*://*/"; }
static bool Sensitive(const string& s) { for (const char* p : {"cookies", "webRequest", "webRequestBlocking", "history", "nativeMessaging", "debugger", "proxy", "management", "clipboardRead", "privacy", "downloads", "tabs", "webNavigation", "browsingData", "bookmarks", "topSites"}) if (s == p) return true; return false; }
static void Strs(const js::V* v, std::vector<string>& out) { if (v && v->t == js::V::Arr) for (auto& e : v->a) if (e.t == js::V::Str) out.push_back(e.s); }
static string ExtName(const std::filesystem::path& ver, const js::V& m, const string& id) {
    string n = m.str("name"); if (n.rfind("__MSG_", 0) != 0) return n.empty() ? id : n; string key = n.substr(6, n.size() - 8); for (auto& c : key) c = (char)tolower((unsigned char)c);
    string dl = m.str("default_locale"); for (string loc : {dl, string("en"), string("en_US"), string("en_GB")}) { if (loc.empty()) continue; js::V mj; if (js::Parse(ReadAll(ver / "_locales" / loc / "messages.json", 1 << 20), mj)) for (auto& p : mj.o) { string k = p.first; for (auto& c : k) c = (char)tolower((unsigned char)c); if (k == key) { auto* msg = p.second.get("message"); if (msg && msg->t == js::V::Str) return msg->s; } } }
    return id;
}
static string ExtList(const js::V&) {
    js::Arr rows; int hi = 0; std::error_code ec;
    auto rate = [&](const std::vector<string>& perms, const std::vector<string>& hosts, string& why) { bool broad = false; int sens = 0; for (auto& h : hosts) if (Broad(h)) broad = true; std::vector<string> sn; for (auto& p : perms) { if (Broad(p)) broad = true; if (Sensitive(p)) { ++sens; if (sn.size() < 4) sn.push_back(p); } } string s; for (auto& x : sn) s += (s.empty() ? "" : ", ") + x; if (broad) why = "Can read and change every website you visit" + (sens ? string("; also uses ") + s : string("")) + "."; else if (sens) why = "Uses " + s + "."; return broad && sens ? "high" : (broad || sens >= 2) ? "medium" : "low"; };
    struct B { const char* name; wstring root; const char* open; }; std::vector<B> bs = {{"Chrome", ExpandEnv(L"%LOCALAPPDATA%\\Google\\Chrome\\User Data"), "chrome"}, {"Edge", ExpandEnv(L"%LOCALAPPDATA%\\Microsoft\\Edge\\User Data"), "edge"}, {"Brave", ExpandEnv(L"%LOCALAPPDATA%\\BraveSoftware\\Brave-Browser\\User Data"), "brave"}};
    for (auto& b : bs) { if (!std::filesystem::exists(b.root, ec)) continue; for (auto& prof : std::filesystem::directory_iterator(b.root, ec)) { wstring pn = prof.path().filename().wstring(); if (pn != L"Default" && pn.rfind(L"Profile ", 0) != 0) continue; auto exdir = prof.path() / L"Extensions"; if (!std::filesystem::exists(exdir, ec)) continue;
        js::V pref; bool havePref = js::Parse(ReadAll((prof.path() / L"Preferences").wstring(), 24u << 20), pref); const js::V* st = nullptr; if (havePref) if (auto* e = pref.get("extensions")) st = e->get("settings");
        for (auto& ex : std::filesystem::directory_iterator(exdir, ec)) { string id = ex.path().filename().string(); if (id == "Temp") continue; std::filesystem::path best; for (auto& ver : std::filesystem::directory_iterator(ex.path(), ec)) if (best.empty() || ver.path().filename() > best.filename()) best = ver.path(); if (best.empty()) continue;
            js::V m; if (!js::Parse(ReadAll((best / "manifest.json").wstring(), 4 << 20), m)) continue; std::vector<string> perms, hosts; Strs(m.get("permissions"), perms); Strs(m.get("optional_permissions"), perms); Strs(m.get("host_permissions"), hosts); if (auto* cs = m.get("content_scripts")) if (cs->t == js::V::Arr) for (auto& c : cs->a) Strs(c.get("matches"), hosts);
            string why; string risk = rate(perms, hosts, why); bool enabled = true, store = true; if (st) if (auto* x = st->get(id.c_str())) { enabled = (int)x->num("state", 1) == 1; store = x->boolean("from_webstore", true); if (!x->get("from_webstore")) store = true; }
            auto ft = std::filesystem::last_write_time(best, ec); bool stale = !ec && std::chrono::duration_cast<std::chrono::hours>(std::filesystem::file_time_type::clock::now() - ft).count() > 730 * 24; if (stale) why += (why.empty() ? "" : " ") + string("Not updated in over two years."); if (!store) { why += (why.empty() ? "" : " ") + string("Not installed from the browser's store (side-loaded)."); if (risk == "low") risk = "medium"; }
            if (risk == "high") ++hi; rows.add(js::Obj().str("browser", b.name).str("open", b.open).str("profile", U(pn)).str("id", id).str("name", ExtName(best, m, id)).str("version", m.str("version")).boolean("enabled", enabled).str("risk", risk).str("why", why).boolean("stale", stale).boolean("sideloaded", !store).done()); } } }
    wstring ffroot = ExpandEnv(L"%APPDATA%\\Mozilla\\Firefox\\Profiles"); if (std::filesystem::exists(ffroot, ec)) for (auto& prof : std::filesystem::directory_iterator(ffroot, ec)) { js::V j; if (!js::Parse(ReadAll((prof.path() / L"extensions.json").wstring(), 16u << 20), j)) continue; auto* addons = j.get("addons"); if (!addons || addons->t != js::V::Arr) continue;
        for (auto& ad : addons->a) { if (ad.str("type") != "extension") continue; string loc = ad.str("location"); if (loc.rfind("app-", 0) == 0) continue; std::vector<string> perms, hosts; if (auto* up = ad.get("userPermissions")) { Strs(up->get("permissions"), perms); Strs(up->get("origins"), hosts); } string why; string risk = rate(perms, hosts, why); string nm; if (auto* dl = ad.get("defaultLocale")) nm = dl->str("name"); if (nm.empty()) nm = ad.str("id"); if (risk == "high") ++hi;
            rows.add(js::Obj().str("browser", "Firefox").str("open", "firefox").str("profile", U(prof.path().filename().wstring())).str("id", ad.str("id")).str("name", nm).str("version", ad.str("version")).boolean("enabled", ad.boolean("active", true)).str("risk", risk).str("why", why).boolean("stale", false).boolean("sideloaded", loc != "app-profile" && loc != "app-system-addons" && loc != "app-global" && loc != "app-system-share" && false).done()); } }
    return js::Obj().boolean("ok", true).num("high", hi).raw("rows", rows.done()).done();
}
static string ExtOpen(const js::V& a) { string b = a.str("browser"); wstring exe, url; if (b == "chrome") { exe = L"chrome.exe"; url = L"chrome://extensions"; } else if (b == "edge") { exe = L"msedge.exe"; url = L"edge://extensions"; } else if (b == "brave") { exe = L"brave.exe"; url = L"brave://extensions"; } else if (b == "firefox") { exe = L"firefox.exe"; url = L"about:addons"; } else return Err(L"Unknown browser."); wstring full = ResolveExe(exe); if (full.empty()) return Err(L"That browser could not be found."); ShellExecuteW(nullptr, L"open", full.c_str(), url.c_str(), nullptr, SW_SHOWNORMAL); return js::Obj().boolean("ok", true).done(); }

// ---------------- 10. tweaks catalog ----------------
struct TwVal { const wchar_t* sub; const wchar_t* name; bool str; const wchar_t* on; const wchar_t* off; };   // off == nullptr: remove the value
struct Tweak { const char* id; const wchar_t* title; const wchar_t* desc; const char* group; bool win11; bool explorer; std::vector<TwVal> v; const wchar_t* keyTree; };   // keyTree: tweak is "key exists"
static const wchar_t* kAdv = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
static const wchar_t* kCdm = L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager";
static const std::vector<Tweak>& Tweaks() {
    static const std::vector<Tweak> t = {
        {"ext", L"Show file extensions", L"Shows .exe, .pdf and so on, which helps you spot disguised files.", "Explorer", false, true, {{kAdv, L"HideFileExt", false, L"0", L"1"}}, nullptr},
        {"hidden", L"Show hidden files and folders", L"Makes hidden files visible in Explorer.", "Explorer", false, true, {{kAdv, L"Hidden", false, L"1", L"2"}}, nullptr},
        {"thispc", L"Open Explorer to This PC", L"New Explorer windows start at This PC instead of Quick access or Home.", "Explorer", false, true, {{kAdv, L"LaunchTo", false, L"1", L"2"}}, nullptr},
        {"classicmenu", L"Classic right-click menu (Windows 11)", L"Brings back the full right-click menu without “Show more options”.", "Explorer", true, true, {}, L"Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}"},
        {"menudelay", L"Faster menus", L"Menus open after 100 ms instead of 400 ms.", "Responsiveness", false, false, {{L"Control Panel\\Desktop", L"MenuShowDelay", true, L"100", L"400"}}, nullptr},
        {"sticky", L"Stop the Sticky Keys pop-up", L"Pressing Shift five times no longer opens the Sticky Keys prompt.", "Responsiveness", false, false, {{L"Control Panel\\Accessibility\\StickyKeys", L"Flags", true, L"506", L"510"}}, nullptr},
        {"seconds", L"Show seconds in the taskbar clock", L"Adds seconds to the clock.", "Taskbar", false, true, {{kAdv, L"ShowSecondsInSystemClock", false, L"1", L"0"}}, nullptr},
        {"taskview", L"Hide the Task View button", L"Removes the Task View button from the taskbar.", "Taskbar", false, true, {{kAdv, L"ShowTaskViewButton", false, L"0", L"1"}}, nullptr},
        {"widgets", L"Hide the Widgets button (Windows 11)", L"Removes the Widgets/News button from the taskbar.", "Taskbar", true, true, {{kAdv, L"TaskbarDa", false, L"0", L"1"}}, nullptr},
        {"leftalign", L"Left-align the taskbar (Windows 11)", L"Moves the Start button and icons to the left, like Windows 10.", "Taskbar", true, true, {{kAdv, L"TaskbarAl", false, L"0", L"1"}}, nullptr},
        {"tips", L"Turn off tips, tricks and suggestions", L"Stops Windows from showing suggestions and promotional notifications.", "Privacy", false, false, {{kCdm, L"SubscribedContent-338389Enabled", false, L"0", L"1"}, {kCdm, L"SubscribedContent-338388Enabled", false, L"0", L"1"}, {kCdm, L"SystemPaneSuggestionsEnabled", false, L"0", L"1"}, {kCdm, L"SilentInstalledAppsEnabled", false, L"0", L"1"}}, nullptr},
        {"adid", L"Turn off the advertising ID", L"Apps can no longer use a per-user ID to show targeted ads.", "Privacy", false, false, {{L"Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo", L"Enabled", false, L"0", L"1"}}, nullptr},
        {"starttrack", L"Do not track app launches for Start", L"Start stops recording which apps you open most.", "Privacy", false, true, {{kAdv, L"Start_TrackProgs", false, L"0", L"1"}}, nullptr},
        {"bingsearch", L"Turn off web results in Start search", L"Start search shows only your PC.", "Privacy", false, true, {{L"Software\\Policies\\Microsoft\\Windows\\Explorer", L"DisableSearchBoxSuggestions", false, L"1", nullptr}}, nullptr},
    };
    return t;
}
static bool TwIsOn(const Tweak& t) {
    if (t.keyTree) return RegKeyExists(HKEY_CURRENT_USER, t.keyTree);
    for (auto& v : t.v) { if (v.str) { wstring s; if (!RegStr(HKEY_CURRENT_USER, v.sub, v.name, s) || s != v.on) return false; } else { DWORD d; if (!RegDw(HKEY_CURRENT_USER, v.sub, v.name, d) || d != (DWORD)_wtoi(v.on)) return false; } } return true;
}
static string TweakList(const js::V&) { js::Arr a; bool w11 = WindowsBuild() >= 22000; for (auto& t : Tweaks()) a.add(js::Obj().str("id", t.id).str("title", U(t.title)).str("desc", U(t.desc)).str("group", t.group).boolean("win11", t.win11).boolean("available", !t.win11 || w11).boolean("on", TwIsOn(t)).boolean("explorer", t.explorer).done()); return js::Obj().boolean("ok", true).raw("items", a.done()).done(); }
static bool TwApply(const Tweak& t, bool on) {
    bool ok = true; if (t.keyTree) { if (on) { wstring k = wstring(t.keyTree) + L"\\InprocServer32"; ok = RegSetStr(HKEY_CURRENT_USER, k, L"", L""); } else ok = RegDeleteTreeW(HKEY_CURRENT_USER, t.keyTree) == 0 || !RegKeyExists(HKEY_CURRENT_USER, t.keyTree); return ok; }
    for (auto& v : t.v) { const wchar_t* val = on ? v.on : v.off; if (!val) { RegDelVal(HKEY_CURRENT_USER, v.sub, v.name); continue; } ok &= v.str ? RegSetStr(HKEY_CURRENT_USER, v.sub, v.name, val) : RegSetDw(HKEY_CURRENT_USER, v.sub, v.name, (DWORD)_wtoi(val)); } return ok;
}
static string TweakSet(const js::V& a) {
    bool on = a.boolean("enable"); int done = 0, bad = 0; bool explorer = false; for (auto& id : a.strs("ids")) for (auto& t : Tweaks()) if (id == t.id) { bool was = TwIsOn(t); if (TwApply(t, on)) { ++done; if (t.explorer) explorer = true; WriteJournal(t.title, L"Tweaks", was ? L"on" : L"off", on ? L"on" : L"off", L"ok", true); } else ++bad; }
    if (explorer) SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ShellState", SMTO_ABORTIFHUNG, 1000, nullptr);
    return js::Obj().boolean("ok", bad == 0).num("done", done).num("failed", bad).str("error", bad ? "Some settings could not be written." : "").boolean("signOut", explorer).done();
}

// ---------------- 11. settings export/import, support bundle ----------------
static wstring DocsDir() { PWSTR p = nullptr; wstring r; if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p)) && p) { r = p; CoTaskMemFree(p); } return r; }
static string SettingsExport(const js::V& a) {
    wstring path = W(a.str("path")); if (path.empty()) path = DocsDir() + L"\\FeatherSystemUtilities-settings.fsu"; SaveSettings();
    string o = "FSUSETTINGS1\n[settings.ini]\n" + ReadAll(DataDir() + L"\\settings.ini", 1 << 20) + "\n[features.txt]\n" + ReadAll(FeatPath(), 1 << 20) + "\n[end]\n";
    if (!AtomicWrite(path, o)) return Err(L"Could not write " + path); return js::Obj().boolean("ok", true).str("path", U(path)).done();
}
static string Section(const string& all, const char* name) { string key = string("\n[") + name + "]\n"; size_t p = all.find(key); if (p == string::npos) return ""; p += key.size(); size_t e = all.find("\n[", p); return all.substr(p, e == string::npos ? string::npos : e - p); }
static string SettingsImport(const js::V& a) {
    wstring path = W(a.str("path")); string all = ReadAll(path, 2 << 20); if (all.compare(0, 13, "FSUSETTINGS1\n") != 0) return Err(L"That is not a Feather settings file."); all = "\n" + all.substr(13);
    string ini = Section(all, "settings.ini"), feat = Section(all, "features.txt"); if (ini.empty()) return Err(L"The file contains no settings.");
    AtomicWrite(DataDir() + L"\\settings.ini", ini); if (!feat.empty()) { std::istringstream in(feat); string l, keep; while (std::getline(in, l)) if (l.rfind("plan.", 0) == 0) keep += l + "\n"; auto m = FeatLoad(); std::istringstream in2(keep); while (std::getline(in2, l)) { size_t e = l.find('='); if (e != string::npos) m[l.substr(0, e)] = l.substr(e + 1); } string o; for (auto& p : m) o += p.first + "=" + p.second + "\n"; AtomicWrite(FeatPath(), o); }
    LoadSettings(); WriteJournal(path, L"Settings import", L"", L"imported", L"ok", false); return js::Obj().boolean("ok", true).str("note", "Settings imported. Restart Feather to apply everything.").done();
}
static string SupportBundle(const js::V&) {
    wstring dir = SubDir(L"support") + L"\\FeatherSupport-" + Stamp(); std::error_code ec; std::filesystem::create_directories(dir, ec); if (ec) return Err(L"Could not create the folder.");
    SYSTEM_INFO si; GetNativeSystemInfo(&si); MEMORYSTATUSEX ms{sizeof ms}; GlobalMemoryStatusEx(&ms); std::ostringstream sys; sys << "Feather System Utilities " << U(FSU_VERSION) << "\nWindows build: " << WindowsBuild() << "\nElevated: " << (IsElevated() ? "yes" : "no") << "\nArchitecture code: " << si.wProcessorArchitecture << "\nCPU threads: " << si.dwNumberOfProcessors << "\nRAM: " << U(FormatBytes(ms.ullTotalPhys)) << "\n";
    AtomicWrite(dir + L"\\system.txt", sys.str()); auto r = RunSelfTest(false, nullptr); AtomicWrite(dir + L"\\selftest.txt", U(SelfTestReport(r)));
    string ml = ReadAll(DataDir() + L"\\maintenance-last.json", 1 << 20); if (!ml.empty()) AtomicWrite(dir + L"\\maintenance-last.json", ml);
    AtomicWrite(dir + L"\\README.txt", "This folder was made by Feather System Utilities. It contains the version, Windows build, hardware summary and a self-test report. It contains no file names, user names or settings. Send it to support if you want help.\n");
    wstring zip = dir + L".zip"; string o; DWORD c = 1; bool zipped = RunCapture(L"tar.exe -a -c -f \"" + zip + L"\" -C \"" + SubDir(L"support") + L"\" \"" + std::filesystem::path(dir).filename().wstring() + L"\"", o, 60000, &c) && c == 0;
    wstring show = zipped ? zip : dir; ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + show + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    return js::Obj().boolean("ok", true).str("path", U(show)).boolean("zipped", zipped).done();
}

// ---------------- dispatcher ----------------
const std::vector<std::string>& FeatureCommands() {
    static const std::vector<string> c = {"plan.get", "plan.set", "plan.run", "crash.list", "wu.status", "wu.repair", "repair.run", "battery.info", "power.set", "battery.report", "focus.state", "focus.apply", "focus.revert", "audit.persistence", "net.review", "hosts.remove", "ext.list", "ext.open", "tweaks.list", "tweaks.set", "settings.export", "settings.import", "support.bundle"};
    return c;
}
std::string FeatureCall(const std::string& n, const js::V& a) {
    if (n == "plan.get") return PlanJson(); if (n == "plan.set") return PlanSet(a); if (n == "plan.run") return PlanRunNow(a);
    if (n == "crash.list") return CrashList(a); if (n == "wu.status") return WuStatus(a); if (n == "wu.repair") return WuRepair(a); if (n == "repair.run") return RepairRun(a);
    if (n == "battery.info") return BatteryInfo(a); if (n == "power.set") return PowerSet(a); if (n == "battery.report") return BatteryReport(a);
    if (n == "focus.state") return FocusState(a); if (n == "focus.apply") return FocusApply(a); if (n == "focus.revert") return FocusRevert(a);
    if (n == "audit.persistence") return PersistAudit(a); if (n == "net.review") return NetReview(a); if (n == "hosts.remove") return HostsRemove(a);
    if (n == "ext.list") return ExtList(a); if (n == "ext.open") return ExtOpen(a); if (n == "tweaks.list") return TweakList(a); if (n == "tweaks.set") return TweakSet(a);
    if (n == "settings.export") return SettingsExport(a); if (n == "settings.import") return SettingsImport(a); if (n == "support.bundle") return SupportBundle(a);
    return Err(L"Unknown command.");
}
}
