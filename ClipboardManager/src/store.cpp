// The history: every item is an ordinary file in %LOCALAPPDATA%\FeatherClipboardManager\Clipboard contents,
// plus one index file (index.txt) that works as a journal: every change appends one line (an item's complete current
// state, or a deletion mark), so a change costs one small write however long the history is. The last line for an item
// wins; a half written last line (crash, power cut) is ignored. At start-up and exit the journal is rewritten compactly
// (temporary file, then rename), so a crash never leaves a half written history.
#include "app.h"
#include "crypto.h"
#include <cwctype>
#include <aclapi.h>
#include <sddl.h>
#include <wincrypt.h>

Store g_store;
static const size_t HEAD_CHARS = 300;          // characters of each item kept in memory (the rest is read from its file when needed)
static const int INDEX_VERSION = 2;             // 1: up to 2.3 (plain lines)  2: 3.0 (lines may be encrypted, version marker)
static const int64_t TRASH_DAYS = 7;

static const wchar_t* INDEX_HEADER = L"#fcm-index 2\n# Feather Clipboard Manager index (journal). Tab separated: id, kind, pinned, created, deleted, expires, base, source, group, title, hash, width, height, bytes, flags, dropeffect, count, lines, smarttype, head, ~   |   a line \"-<TAB>id\" removes an item";

bool Store::Init(bool load) {
    std::wstring local = KnownFolder(FOLDERID_LocalAppData);
    if (local.empty()) { note = L"The Local AppData folder could not be found."; return false; }
    dataRoot = JoinPath(local, L"FeatherClipboardManager");
    wchar_t over[MAX_PATH];
    if (GetEnvironmentVariableW(L"FCM_DATA_ROOT", over, MAX_PATH) > 0) dataRoot = over;   // for tests only: keeps them away from real history
    dir = JoinPath(dataRoot, L"Clipboard contents");
    if (!EnsureDir(dir)) { note = L"The history folder could not be created: " + dir; return false; }
    // only this Windows user (and the system) may open the history: a protected ACL on the data folder
    {
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:PAI(A;OICI;FA;;;OW)(A;OICI;FA;;;SY)", SDDL_REVISION_1, &sd, nullptr)) {
            BOOL present = FALSE, deflt = FALSE;
            PACL acl = nullptr;
            if (GetSecurityDescriptorDacl(sd, &present, &acl, &deflt) && present)
                SetNamedSecurityInfoW((LPWSTR)dataRoot.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr, acl, nullptr);
            LocalFree(sd);
        }
    }
    std::wstring probe = JoinPath(dir, L".write-test");
    if (!WriteFileAtomic(probe, "x", 1)) { note = L"The history folder is not writable: " + dir; return false; }
    DeleteFileW(probe.c_str());

    // startup recovery: leftovers of an interrupted write (never part of the history) are removed
    {
        WIN32_FIND_DATAW fd;
        HANDLE ff = FindFirstFileW(JoinPath(dir, L"*.tmp").c_str(), &fd);
        if (ff != INVALID_HANDLE_VALUE) {
            do { DeleteFileW(JoinPath(dir, fd.cFileName).c_str()); } while (FindNextFileW(ff, &fd));
            FindClose(ff);
        }
    }
    CleanOpenDir();
    LoadKey(false);                              // the key (if the history was ever encrypted) is needed to read it
    if (!load) return true;
    return LoadItems();
}

void Store::UnloadItems() {
    std::unique_lock<std::shared_mutex> lk(mu);
    loaded = false;
    structVersion++;
    items.clear();
    items.shrink_to_fit();
}

bool Store::LoadItems() {
    std::unique_lock<std::shared_mutex> lk(mu);
    items.clear();
    structVersion++;
    skippedEncrypted = 0;
    readOnly = false;
    loaded = true;
    int version = 1;
    std::string raw;
    std::wstring indexPath = JoinPath(dir, L"index.txt");
    if (ReadFileBytes(indexPath, raw)) {
        std::map<uint64_t, Item> byId;
        size_t lines = 0;
        for (auto& line0 : core::SplitLines(core::FromUtf8(raw))) {
            std::wstring line = line0;
            if (line.empty()) continue;
            if (core::StartsWith(line, L"#fcm-index ")) { version = _wtoi(line.c_str() + 11); continue; }
            if (line[0] == L'#') continue;
            lines++;
            if (line.size() > 2 && line[0] == L'E' && line[1] == L':') {      // an encrypted line
                std::string cipher, plain;
                if (!keyLoaded) { skippedEncrypted++; continue; }
                if (!crypto::UnBase64(core::ToUtf8(line.substr(2)), cipher) || !crypto::Unframe(key, cipher, plain, "FCMJ")) { skippedEncrypted++; continue; }
                line = core::FromUtf8(plain);
            }
            if (line.size() > 2 && line[0] == L'-' && line[1] == L'\t') { byId.erase(core::ParseHex(line.substr(2))); continue; }
            Item it;
            if (!ParseIndexLine(line, it)) continue;
            if (it.id > lastId) lastId = it.id;
            ComputeBloom(it);
            byId[it.id] = std::move(it);
        }
        for (auto& kv : byId) items.push_back(std::move(kv.second));
        std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.created < b.created; });
        loaded = true;
        if (version > INDEX_VERSION) {                      // written by a newer version: read it, but never rewrite it
            readOnly = true;
            note = L"This history was written by a newer version of the program, so it is opened read-only. Install the newer version.";
        } else if (version < INDEX_VERSION && !raw.empty()) {
            // migration: keep a copy of the old index, rewrite in the new format, check it, and put the old one back if the check fails
            std::wstring bak = JoinPath(dataRoot, L"index-v" + std::to_wstring(version) + L"-before-migration.bak");
            if (!FileExistsW(bak)) CopyFileW(indexPath.c_str(), bak.c_str(), TRUE);
            size_t before = items.size();
            Save();
            std::string back;
            size_t after = 0;
            if (ReadFileBytes(indexPath, back)) for (auto& l : core::SplitLines(core::FromUtf8(back))) { Item t; if (ParseIndexLine(l, t)) after++; else if (core::StartsWith(l, L"E:")) after++; }
            if (after != before) {
                CopyFileW(bak.c_str(), indexPath.c_str(), FALSE);
                note = L"The history could not be upgraded to the new format; the old one was put back (" + bak + L").";
                LogEvent(L"Index migration failed; the old index was restored.");
            } else LogEvent(L"The index was upgraded from version " + std::to_wstring(version) + L" to " + std::to_wstring(INDEX_VERSION) + L".");
        } else if (lines > items.size() * 2 + 200) Save();  // compact a journal that has grown
    }
    return true;
}

bool Store::ParseIndexLine(const std::wstring& line, Item& it) {
    if (line.empty() || line[0] == L'#') return false;
    auto f = core::SplitTabs(line);
    if (f.size() < 21 || f[20] != L"~") return false;       // a half written last line has no end marker
    it = Item();
    it.id = core::ParseHex(f[0]);
    it.kind = _wtoi(f[1].c_str());
    it.pinned = f[2] == L"1";
    it.created = _wtoi64(f[3].c_str());
    it.deleted = _wtoi64(f[4].c_str());
    it.expires = _wtoi64(f[5].c_str());
    it.base = core::UnescapeField(f[6]);
    it.source = core::UnescapeField(f[7]);
    it.group = core::UnescapeField(f[8]);
    it.title = core::UnescapeField(f[9]);
    it.hash = core::ParseHex(f[10]);
    it.w = _wtoi(f[11].c_str());
    it.h = _wtoi(f[12].c_str());
    it.bytes = (uint64_t)_wtoi64(f[13].c_str());
    it.flags = (unsigned)_wtoi(f[14].c_str());
    it.dropEffect = _wtoi(f[15].c_str());
    it.count = _wtoi(f[16].c_str());
    it.lines = _wtoi(f[17].c_str());
    it.st = (core::SmartType)_wtoi(f[18].c_str());
    it.head = core::UnescapeField(f[19]);
    if (it.head.size() > HEAD_CHARS) it.head.resize(HEAD_CHARS);
    if (it.id == 0 || it.base.empty() || it.kind < 0 || it.kind > 3) return false;
    // file names come from the index: never allow a path
    if (it.base.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) return false;
    it.truncated = it.count > (int)HEAD_CHARS && (it.kind == K_TEXT || it.kind == K_SNIPPET);
    return true;
}

static std::wstring IndexLine(const Item& it) {
    std::wstring l;
    auto T_ = [&](const std::wstring& s) { l += s; l += L'\t'; };
    T_(core::HexId(it.id)); T_(std::to_wstring(it.kind)); T_(it.pinned ? L"1" : L"0");
    T_(std::to_wstring(it.created)); T_(std::to_wstring(it.deleted)); T_(std::to_wstring(it.expires));
    T_(core::EscapeField(it.base)); T_(core::EscapeField(it.source)); T_(core::EscapeField(it.group)); T_(core::EscapeField(it.title));
    T_(core::HexId(it.hash)); T_(std::to_wstring(it.w)); T_(std::to_wstring(it.h)); T_(std::to_wstring(it.bytes));
    T_(std::to_wstring(it.flags)); T_(std::to_wstring(it.dropEffect)); T_(std::to_wstring(it.count)); T_(std::to_wstring(it.lines));
    T_(std::to_wstring((int)it.st));
    l += core::EscapeField(it.head);
    l += L"\t~";
    return l;
}

// The whole index as plain lines, for a backup (protected items only when asked for).
std::wstring Store::ExportIndexText(bool withProtected) const {
    std::wstring out = INDEX_HEADER;
    out += L"\n";
    for (auto& it : items) {
        if ((it.flags & F_PROTECTED) && !withProtected) continue;
        out += IndexLine(it) + L"\n";
    }
    return out;
}

// One journal line as it is written to disk: encrypted (E: + Base64) when the history is encrypted or the item is protected.
std::wstring Store::DiskLine(const std::wstring& line, bool force) const {
    if (!keyLoaded || !(g_set.encrypt || force)) return line;
    return L"E:" + core::FromUtf8(crypto::Base64(crypto::Frame(key, core::ToUtf8(line), "FCMJ")));
}

void Store::Save() {          // compact rewrite of the whole journal
    if (dir.empty() || readOnly || !loaded) return;     // never rewrite the journal while the items are not in memory (locked)
    std::wstring out = INDEX_HEADER;
    out += L"\n";
    for (auto& it : items) { out += DiskLine(IndexLine(it), it.flags & F_PROTECTED); out += L"\n"; }
    std::string u = core::ToUtf8(out);
    if (WriteFileAtomic(JoinPath(dir, L"index.txt"), u.data(), u.size())) dirty = false;
}

static bool AppendToJournal(const std::wstring& path, const std::wstring& text) {
    std::string u = core::ToUtf8(text);
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr) && w == u.size();
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}

void Store::Touch(const Item& it) {          // one small write: the item's complete current state
    if (dir.empty() || readOnly) return;
    ComputeBloom(it);
    if (!AppendToJournal(JoinPath(dir, L"index.txt"), DiskLine(IndexLine(it), it.flags & F_PROTECTED) + L"\n")) Save();
}

void Store::Tombstone(const std::vector<uint64_t>& ids) {
    if (readOnly) return;
    std::wstring t;
    for (auto id : ids) t += DiskLine(L"-\t" + core::HexId(id), false) + L"\n";
    if (!t.empty() && !AppendToJournal(JoinPath(dir, L"index.txt"), t)) Save();
}

void Store::AddRaw(const Item& it) {
    structVersion++;
    std::unique_lock<std::shared_mutex> lk(mu);
    items.push_back(it);
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.created < b.created; });
    Touch(it);
}

// Changes one item under the lock and writes its new state. fn must not call the store.
bool Store::Modify(uint64_t id, const std::function<void(Item&)>& fn) {
    std::unique_lock<std::shared_mutex> lk(mu);
    Item* it = Find(id);
    if (!it) return false;
    fn(*it);
    Touch(*it);
    return true;
}

Item* Store::Find(uint64_t id) {
    for (auto& it : items) if (it.id == id) return &it;
    return nullptr;
}

uint64_t Store::NextId() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t t = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    if (t <= lastId) t = lastId + 1;
    lastId = t;
    return t;
}

std::wstring Store::NewBase() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t b[64];
    for (int attempt = 0; attempt < 1000; attempt++) {
        _snwprintf(b, 64, L"%04d-%02d-%02d %02d.%02d.%02d.%03d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, (st.wMilliseconds + attempt) % 1000);
        std::wstring base = b;
        if (attempt >= 1) base += L" " + std::to_wstring(attempt);
        bool clash = false;
        for (auto& it : items) if (it.base == base) { clash = true; break; }
        if (!clash && !FileExistsW(JoinPath(dir, base + L".txt")) && !FileExistsW(JoinPath(dir, base + L".png")) && !FileExistsW(JoinPath(dir, base + L" files.txt"))) return base;
    }
    return std::to_wstring(NextId());
}

std::wstring Store::PathFor(const Item& it, const wchar_t* ext) const { return JoinPath(dir, it.base + ext); }

std::wstring Store::MainPath(const Item& it) const {
    switch (it.kind) {
    case K_PICTURE: return PathFor(it, L".png");
    case K_FILES: return PathFor(it, L" files.txt");
    case K_SNIPPET: return PathFor(it, L" snippet.txt");
    default: return PathFor(it, L".txt");
    }
}

// ---- reading and writing the files of the history: encrypted when the history is encrypted (or the item is protected)
bool Store::ReadStored(const std::wstring& path, std::string& out, bool* wasEncrypted) const {
    std::string raw;
    if (!ReadFileBytes(path, raw)) return false;
    if (crypto::IsFramed(raw)) {
        if (wasEncrypted) *wasEncrypted = true;
        return keyLoaded && crypto::Unframe(key, raw, out);
    }
    if (wasEncrypted) *wasEncrypted = false;
    out.swap(raw);
    return true;
}

bool Store::WriteStored(const std::wstring& path, const std::string& data, bool forceEncrypt) const {
    if (keyLoaded && (g_set.encrypt || forceEncrypt)) {
        std::string framed = crypto::Frame(key, data);
        return WriteFileAtomic(path, framed.data(), framed.size());
    }
    return WriteFileAtomic(path, data.data(), data.size());
}

std::wstring Store::ReadText(const Item& it) const {
    std::string raw;
    if (!ReadStored(MainPath(it), raw)) return L"";
    return core::FromUtf8(raw);
}

std::vector<std::wstring> Store::ReadFiles(const Item& it) const {
    std::vector<std::wstring> v;
    for (auto& l : core::SplitLines(ReadText(it))) if (!l.empty()) v.push_back(l);
    return v;
}

std::string Store::ReadSide(const Item& it, const wchar_t* ext) const {
    std::string raw;
    ReadStored(PathFor(it, ext), raw);
    return raw;
}

std::wstring Store::ReadOcr(const Item& it) const {
    std::string raw;
    if (!ReadStored(PathFor(it, L".ocr.txt"), raw)) return L"";
    return core::FromUtf8(raw);
}

// A readable copy for programs that open files (Open the picture, Save as ...): the file itself when it is plain, else a decrypted
// temporary copy in a private folder that is emptied at start-up and when the program ends.
std::wstring Store::PlainCopy(const Item& it) {
    std::wstring main = MainPath(it);
    std::string data;
    bool enc = false;
    if (!ReadStored(main, data, &enc) || !enc) return main;
    std::wstring odir = JoinPath(dataRoot, L"open");
    EnsureDir(odir);
    std::wstring name = main.substr(main.find_last_of(L'\\') + 1);
    std::wstring path = JoinPath(odir, name);
    return WriteFileAtomic(path, data.data(), data.size()) ? path : main;
}

void Store::CleanOpenDir() {
    WIN32_FIND_DATAW fd;
    std::wstring odir = JoinPath(dataRoot, L"open");
    HANDLE ff = FindFirstFileW(JoinPath(odir, L"*").c_str(), &fd);
    if (ff == INVALID_HANDLE_VALUE) return;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW(JoinPath(odir, fd.cFileName).c_str()); } while (FindNextFileW(ff, &fd));
    FindClose(ff);
}

// ---- the key: 32 random bytes, kept on disk only as Windows protects them (DPAPI: usable only by this Windows account)
static const wchar_t* KEY_ENTROPY = L"FeatherClipboardManager history key v1";

bool Store::LoadKey(bool create) {
    keyProblem.clear();
    if (keyLoaded) return true;
    std::wstring kp = JoinPath(dataRoot, L"key.bin");
    std::string blob;
    DATA_BLOB entropy = {(DWORD)((wcslen(KEY_ENTROPY)) * sizeof(wchar_t)), (BYTE*)KEY_ENTROPY};
    if (ReadFileBytes(kp, blob) && !blob.empty()) {
        DATA_BLOB in = {(DWORD)blob.size(), (BYTE*)blob.data()}, out = {0, nullptr};
        if (CryptUnprotectData(&in, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out) && out.cbData == 32) {
            memcpy(key, out.pbData, 32);
            SecureZeroMemory(out.pbData, out.cbData);
            LocalFree(out.pbData);
            keyLoaded = true;
            return true;
        }
        if (out.pbData) LocalFree(out.pbData);
        keyProblem = L"The key of the encrypted history could not be opened. It can only be used by the Windows account that created it.";
        return false;
    }
    if (!create) return false;
    if (!crypto::RandomBytes(key, 32)) { keyProblem = L"Windows could not make a random key."; return false; }
    DATA_BLOB in = {32, key}, out = {0, nullptr};
    if (!CryptProtectData(&in, L"Feather Clipboard Manager history key", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) { SecureZeroMemory(key, 32); keyProblem = L"Windows could not protect the key."; return false; }
    bool ok = WriteFileAtomic(kp, out.pbData, out.cbData);
    LocalFree(out.pbData);
    if (!ok) { SecureZeroMemory(key, 32); keyProblem = L"The key could not be saved."; return false; }
    keyLoaded = true;
    return true;
}

void Store::ForgetKey() {
    SecureZeroMemory(key, sizeof key);
    keyLoaded = false;
}

// Converts one file to the encrypted (or plain) form and checks the result by reading it back; the original is restored if anything is wrong.
bool Store::ConvertFile(const std::wstring& path, bool toEncrypted, std::wstring& err) {
    std::string raw;
    if (!ReadFileBytes(path, raw)) return true;                 // no such file: nothing to do
    bool isEnc = crypto::IsFramed(raw);
    if (isEnc == toEncrypted) return true;
    std::string plain;
    if (isEnc && !crypto::Unframe(key, raw, plain)) { err = L"A file could not be decrypted: " + path; return false; }
    if (!isEnc) plain = raw;
    std::string outData = toEncrypted ? crypto::Frame(key, plain) : plain;
    if (!WriteFileAtomic(path, outData.data(), outData.size())) { err = L"A file could not be written (is the disk full?): " + path; return false; }
    std::string back, check;
    bool ok = ReadFileBytes(path, back) && (toEncrypted ? (crypto::Unframe(key, back, check) && check == plain) : back == plain);
    if (!ok) { WriteFileAtomic(path, raw.data(), raw.size()); err = L"A file did not pass the check after conversion and was put back: " + path; return false; }
    return true;
}

bool Store::ConvertItem(const Item& it, bool toEncrypted, std::wstring& err) {
    static const wchar_t* sides[] = {L".html", L".rtf", L".ocr.txt", L".thumb.png"};
    if (!ConvertFile(MainPath(it), toEncrypted, err)) return false;
    for (auto s : sides) if (!ConvertFile(PathFor(it, s), toEncrypted, err)) return false;
    return true;
}

// Encrypts (or decrypts) every file of the history, then rewrites the journal. Protected items always stay encrypted.
bool Store::ConvertAll(bool toEncrypted, const std::function<bool(int, int)>& progress, std::wstring& err) {
    if (toEncrypted && !keyLoaded && !LoadKey(true)) { err = keyProblem; return false; }
    if (!keyLoaded) { err = L"The key is not available."; return false; }
    int done = 0, total = (int)items.size();
    for (auto& it : items) {
        if (!toEncrypted && (it.flags & F_PROTECTED)) { done++; continue; }
        if (!ConvertItem(it, toEncrypted, err)) return false;
        if (progress && !progress(++done, total)) { err = L"Stopped."; return false; }
    }
    bool prev = g_set.encrypt;
    g_set.encrypt = toEncrypted;          // the journal is rewritten in the new form
    Save();
    g_set.encrypt = prev;
    return true;
}

void Store::RemoveFiles(const Item& it) {
    DeleteFileW(MainPath(it).c_str());
    DeleteFileW(PathFor(it, L".html").c_str());
    DeleteFileW(PathFor(it, L".rtf").c_str());
    DeleteFileW(PathFor(it, L".ocr.txt").c_str());
    DeleteFileW(PathFor(it, L".thumb.png").c_str());
}

static int CountLines(const std::wstring& s) {
    int n = 1;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'\n') n++;
        else if (s[i] == L'\r' && (i + 1 >= s.size() || s[i + 1] != L'\n')) n++;
    }
    return s.empty() ? 0 : n;
}

static void FillTextFacts(Item& it, const std::wstring& text) {
    it.hash = core::HashText(text);
    it.count = (int)text.size();
    it.lines = CountLines(text);
    it.bytes = core::ToUtf8(text).size();
    it.head = core::OneLinePreview(text, HEAD_CHARS);
    it.truncated = text.size() > HEAD_CHARS;
    it.st = core::Detect(text);
}

// Move an identical existing item to the top instead of storing a copy.
static Item* BumpExisting(Store& s, int kind, uint64_t hash, bool* isNew, const std::wstring& source) {
    for (size_t i = 0; i < s.items.size(); i++) {
        Item& it = s.items[i];
        if (it.kind != kind || it.hash != hash || it.deleted) continue;
        bool newest = true;
        for (size_t j = i + 1; j < s.items.size(); j++) if (!s.items[j].deleted) { newest = false; break; }
        it.created = (int64_t)time(nullptr);
        if (!source.empty()) it.source = source;
        Item copy = it;
        s.items.erase(s.items.begin() + i);
        s.items.push_back(copy);
        if (isNew) *isNew = false;
        (void)newest;
        s.dirty = true;
        return &s.items.back();
    }
    return nullptr;
}

uint64_t Store::AddText(const std::wstring& text, const std::string& html, const std::string& rtf, const std::wstring& source, int64_t expires, bool* isNew) {
    structVersion++;
    std::unique_lock<std::shared_mutex> lk(mu);
    if (isNew) *isNew = true;
    uint64_t h = core::HashText(text);
    if (Item* ex = BumpExisting(*this, K_TEXT, h, isNew, source)) {
        if (expires && !ex->pinned) ex->expires = expires;
        Touch(*ex);
        return ex->id;
    }
    Item it;
    it.id = NextId();
    it.kind = K_TEXT;
    it.created = (int64_t)time(nullptr);
    it.base = NewBase();
    it.source = source;
    it.expires = expires;
    FillTextFacts(it, text);
    std::string u = core::ToUtf8(text);
    if (!WriteStored(MainPath(it), u)) { lastId--; return 0; }
    if (!html.empty() && WriteStored(PathFor(it, L".html"), html)) it.flags |= F_HTML;
    if (!rtf.empty() && WriteStored(PathFor(it, L".rtf"), rtf)) it.flags |= F_RTF;
    items.push_back(it);
    Touch(it);
    return it.id;
}

uint64_t Store::AddPictureFile(const std::wstring& tmpPng, int w, int h, uint64_t hash, const std::wstring& source, bool* isNew) {
    structVersion++;
    std::unique_lock<std::shared_mutex> lk(mu);
    if (isNew) *isNew = true;
    if (Item* ex = BumpExisting(*this, K_PICTURE, hash, isNew, source)) {
        DeleteFileW(tmpPng.c_str());
        Touch(*ex);
        return ex->id;
    }
    Item it;
    it.id = NextId();
    it.kind = K_PICTURE;
    it.created = (int64_t)time(nullptr);
    it.base = NewBase();
    it.source = source;
    it.hash = hash;
    it.w = w;
    it.h = h;
    if (keyLoaded && g_set.encrypt) {                 // read the temporary picture, store it encrypted, delete the plain copy
        std::string png;
        if (!ReadFileBytes(tmpPng, png) || !WriteStored(MainPath(it), png)) { lastId--; return 0; }
        it.bytes = png.size();
        DeleteFileW(tmpPng.c_str());
    } else {
        if (!MoveFileExW(tmpPng.c_str(), MainPath(it).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) { lastId--; return 0; }
        it.bytes = FileSizeW(MainPath(it));
    }
    items.push_back(it);
    Touch(it);
    return it.id;
}

uint64_t Store::AddFiles(const std::vector<std::wstring>& paths, int dropEffect, const std::wstring& source, bool* isNew) {
    structVersion++;
    std::unique_lock<std::shared_mutex> lk(mu);
    if (isNew) *isNew = true;
    std::wstring joined = core::Join(paths, L"\r\n");
    uint64_t h = core::HashText(joined);
    if (Item* ex = BumpExisting(*this, K_FILES, h, isNew, source)) { Touch(*ex); return ex->id; }
    Item it;
    it.id = NextId();
    it.kind = K_FILES;
    it.created = (int64_t)time(nullptr);
    it.base = NewBase();
    it.source = source;
    it.hash = h;
    it.dropEffect = dropEffect;
    it.count = (int)paths.size();
    it.lines = (int)paths.size();
    std::wstring names;
    for (auto& p : paths) {
        size_t s = p.find_last_of(L"\\/");
        if (!names.empty()) names += L", ";
        names += s == std::wstring::npos ? p : p.substr(s + 1);
        if (names.size() > HEAD_CHARS) break;
    }
    it.head = names.substr(0, HEAD_CHARS);
    std::string u = core::ToUtf8(joined);
    it.bytes = u.size();
    if (!WriteStored(MainPath(it), u)) { lastId--; return 0; }
    items.push_back(it);
    Touch(it);
    return it.id;
}

uint64_t Store::AddSnippet(const std::wstring& name, const std::wstring& text) {
    structVersion++;
    std::unique_lock<std::shared_mutex> lk(mu);
    Item it;
    it.id = NextId();
    it.kind = K_SNIPPET;
    it.pinned = true;
    it.created = (int64_t)time(nullptr);
    it.base = NewBase();
    it.title = name;
    FillTextFacts(it, text);
    std::string u = core::ToUtf8(text);
    if (!WriteStored(MainPath(it), u)) { lastId--; return 0; }
    items.push_back(it);
    Touch(it);
    return it.id;
}

bool Store::UpdateText(uint64_t id, const std::wstring& text) {
    std::unique_lock<std::shared_mutex> lk(mu);
    Item* it = Find(id);
    if (!it || (it->kind != K_TEXT && it->kind != K_SNIPPET)) return false;
    std::string u = core::ToUtf8(text);
    if (!WriteStored(MainPath(*it), u, it->flags & F_PROTECTED)) return false;
    DeleteFileW(PathFor(*it, L".html").c_str());
    DeleteFileW(PathFor(*it, L".rtf").c_str());
    it->flags &= ~(F_HTML | F_RTF);
    FillTextFacts(*it, text);
    Touch(*it);
    return true;
}

bool Store::SetOcr(uint64_t id, const std::wstring& text) {
    std::unique_lock<std::shared_mutex> lk(mu);
    Item* it = Find(id);
    if (!it) return false;
    it->flags |= F_OCRTRIED;
    std::wstring t = core::Trim(text);
    if (!t.empty()) {
        std::string u = core::ToUtf8(t);
        if (WriteStored(PathFor(*it, L".ocr.txt"), u, it->flags & F_PROTECTED)) {
            it->flags |= F_OCR;
            it->head = core::OneLinePreview(t, HEAD_CHARS);
        }
    }
    Touch(*it);
    return true;
}

void Store::SetPinned(uint64_t id, bool p) {
    std::unique_lock<std::shared_mutex> lk(mu);
    if (Item* it = Find(id)) {
        it->pinned = p;
        if (p) it->expires = 0;   // pinning rescues a "delete after a minute" item
        Touch(*it);
    }
}

void Store::SetGroup(uint64_t id, const std::wstring& g) {
    std::unique_lock<std::shared_mutex> lk(mu);
    if (Item* it = Find(id)) { it->group = g; Touch(*it); }
}

void Store::SoftDelete(const std::vector<uint64_t>& ids) {
    std::unique_lock<std::shared_mutex> lk(mu);
    int64_t now = (int64_t)time(nullptr);
    for (auto id : ids) if (Item* it = Find(id)) { it->deleted = now; it->expires = 0; Touch(*it); }
}

void Store::Restore(const std::vector<uint64_t>& ids) {
    std::unique_lock<std::shared_mutex> lk(mu);
    for (auto id : ids) if (Item* it = Find(id)) { it->deleted = 0; Touch(*it); }
}

void Store::Purge(const std::vector<uint64_t>& ids) {
    std::unique_lock<std::shared_mutex> lk(mu);
    PurgeNoLock(ids);
}

void Store::PurgeNoLock(const std::vector<uint64_t>& ids) {
    structVersion++;
    std::set<uint64_t> kill(ids.begin(), ids.end());
    std::vector<Item> keep;
    keep.reserve(items.size());
    for (auto& it : items) {
        if (kill.count(it.id)) RemoveFiles(it);
        else keep.push_back(std::move(it));
    }
    items.swap(keep);
    Tombstone(ids);
}

void Store::PurgeAllDeleted() {
    std::vector<uint64_t> ids;
    for (auto& it : items) if (it.deleted) ids.push_back(it.id);
    if (!ids.empty()) Purge(ids);
}

void Store::DeleteAllUnpinned() {
    std::vector<uint64_t> ids;
    for (auto& it : items) if (!it.pinned && !it.deleted && it.kind != K_SNIPPET) ids.push_back(it.id);
    SoftDelete(ids);
}

int Store::CountUnpinned() const {
    int n = 0;
    for (auto& it : items) if (!it.pinned && !it.deleted && it.kind != K_SNIPPET) n++;
    return n;
}

std::vector<std::wstring> Store::Groups() const {
    std::set<std::wstring> g;
    for (auto& it : items) if (!it.group.empty() && !it.deleted && !(it.flags & F_PROTECTED)) for (auto& t : core::TagList(it.group)) g.insert(t);
    return std::vector<std::wstring>(g.begin(), g.end());
}

uint64_t Store::TotalBytes() const {
    uint64_t t = 0;
    for (auto& it : items) t += it.bytes;
    return t;
}

bool Store::Cleanup() {
    int64_t now = (int64_t)time(nullptr);
    std::vector<uint64_t> kill;
    std::set<uint64_t> marked;
    auto mark = [&](const Item& it) { if (marked.insert(it.id).second) kill.push_back(it.id); };

    for (auto& it : items) {
        bool keep = it.pinned || (it.flags & F_FAV);                                          // pinned and favourite items are never cleaned up
        if (it.expires && it.expires <= now && !it.pinned) mark(it);                          // sensitive items
        else if (it.deleted && now - it.deleted > TRASH_DAYS * 86400) mark(it);              // old "recently deleted"
        else if (g_set.deleteAfterDays > 0 && !keep && !it.deleted && it.kind != K_SNIPPET &&
                 now - it.created > (int64_t)g_set.deleteAfterDays * 86400) mark(it);
    }
    if (g_set.maxItems > 0) {
        int active = 0;
        for (auto& it : items) if (!it.pinned && !(it.flags & F_FAV) && !it.deleted && it.kind != K_SNIPPET && !marked.count(it.id)) active++;
        for (auto& it : items) {                                         // oldest first
            if (active <= g_set.maxItems) break;
            if (!it.pinned && !(it.flags & F_FAV) && !it.deleted && it.kind != K_SNIPPET && !marked.count(it.id)) { mark(it); active--; }
        }
    }
    if (g_set.maxMB > 0) {
        uint64_t limit = (uint64_t)g_set.maxMB * 1048576ULL, total = 0;
        for (auto& it : items) if (!marked.count(it.id)) total += it.bytes;
        for (int pass = 0; pass < 2 && total > limit; pass++) {          // deleted ones go first, then the oldest unpinned
            for (auto& it : items) {
                if (total <= limit) break;
                if (marked.count(it.id) || it.pinned || (it.flags & F_FAV) || it.kind == K_SNIPPET) continue;
                if (pass == 0 && !it.deleted) continue;
                mark(it);
                total -= std::min<uint64_t>(total, it.bytes);
            }
        }
    }
    if (kill.empty()) return false;
    Purge(kill);
    return true;
}

void Store::ClearAll() {
    std::unique_lock<std::shared_mutex> lk(mu);
    std::vector<uint64_t> ids;
    for (auto& it : items) ids.push_back(it.id);
    if (!ids.empty()) PurgeNoLock(ids);
    // everything else in the history folder is derived data (pictures' text, half-written files, stray files): removed too
    WIN32_FIND_DATAW fd;
    HANDLE ff = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (ff != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L".." || (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (core::Lower(n) == L"index.txt") continue;
            DeleteFileW(JoinPath(dir, n).c_str());
        } while (FindNextFileW(ff, &fd));
        FindClose(ff);
    }
    items.clear();
    Save();                                   // an empty journal replaces the old one
}

bool Store::CheckIntegrity(std::wstring& report, bool repair) {
    std::set<std::wstring> known;
    std::vector<uint64_t> missing;
    int sizeMismatch = 0;
    for (auto& it : items) {
        std::wstring mp = MainPath(it);
        known.insert(core::Lower(it.base));
        if (!FileExistsW(mp)) { missing.push_back(it.id); continue; }
        uint64_t sz = FileSizeW(mp);
        if (it.kind == K_PICTURE && sz != it.bytes && sz != it.bytes + 33) sizeMismatch++;
    }
    int stray = 0;
    std::vector<std::wstring> strayFiles;
    WIN32_FIND_DATAW fd;
    HANDLE ff = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (ff != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L".." || n == L"index.txt" || (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            bool owned = false;
            for (auto& b : known) if (core::Lower(n).compare(0, b.size(), b) == 0) { owned = true; break; }
            if (!owned) { stray++; strayFiles.push_back(n); }
        } while (FindNextFileW(ff, &fd));
        FindClose(ff);
    }
    report = std::to_wstring(items.size()) + L" " + T(L"items checked.") + L"\r\n";
    report += std::to_wstring(missing.size()) + L" " + T(L"records have no file on disk.") + L"\r\n";
    report += std::to_wstring(stray) + L" " + T(L"files in the folder are not part of the history.") + L"\r\n";
    if (sizeMismatch) report += std::to_wstring(sizeMismatch) + L" " + T(L"pictures changed size on disk.") + L"\r\n";
    bool problems = !missing.empty() || stray;
    if (repair && !missing.empty()) {
        std::unique_lock<std::shared_mutex> lk(mu);
        std::set<uint64_t> gone(missing.begin(), missing.end());
        std::vector<Item> keep;
        for (auto& it : items) if (!gone.count(it.id)) keep.push_back(it);
        items.swap(keep);
        Save();
        report += T(L"Repaired: the records without a file were removed. Files that were not part of the history were left alone.");
    }
    return problems;
}

// Case-insensitive "contains" (the needle is already lower case). ASCII is compared without a function call.
static inline wchar_t Low(wchar_t c) { return c < 128 ? (c >= L'A' && c <= L'Z' ? (wchar_t)(c + 32) : c) : (wchar_t)std::towlower(c); }
static bool ContainsCI(const std::wstring& hay, const std::wstring& needleLower) {
    size_t n = needleLower.size();
    if (!n) return true;
    if (hay.size() < n) return false;
    const wchar_t first = needleLower[0];
    const size_t last = hay.size() - n;
    for (size_t i = 0; i <= last; i++) {
        if (Low(hay[i]) != first) continue;
        size_t k = 1;
        while (k < n && Low(hay[i + k]) == needleLower[k]) k++;
        if (k == n) return true;
    }
    return false;
}

// A 128-bit filter of the three-letter groups in an item's searchable text. A word whose groups are not all present can not be in the
// item, so most items are rejected with a few bit tests instead of a text scan. (Items whose text is longer than the part kept in
// memory are never rejected this way.)
static uint32_t TriHash(wchar_t a, wchar_t b, wchar_t c) { return ((uint32_t)a * 0x9E3779B1u) ^ ((uint32_t)b * 0x85EBCA6Bu) ^ ((uint32_t)c * 0xC2B2AE35u); }
static inline void BloomSet(uint64_t* bl, uint32_t h) { unsigned x = h & 127, y = (h >> 11) & 127; bl[x >> 6] |= 1ULL << (x & 63); bl[y >> 6] |= 1ULL << (y & 63); }
static inline bool BloomHas(const uint64_t* bl, uint32_t h) { unsigned x = h & 127, y = (h >> 11) & 127; return (bl[x >> 6] >> (x & 63) & 1) && (bl[y >> 6] >> (y & 63) & 1); }

void Store::ComputeBloom(const Item& it) {
    it.bloom[0] = it.bloom[1] = 0;
    std::wstring t = it.head + L" " + it.source + L" " + it.group + L" " + it.title;
    if (it.kind == K_PICTURE) t += L" picture image screenshot photo";
    if (it.kind == K_FILES) t += L" files copied";
    for (auto& c : t) c = Low(c);
    for (size_t i = 0; i + 2 < t.size(); i++) BloomSet(it.bloom, TriHash(t[i], t[i + 1], t[i + 2]));
}

static bool BloomMayContain(const Item& it, const std::wstring& needleLower) {
    if (needleLower.size() < 3 || it.truncated) return true;
    for (size_t i = 0; i + 2 < needleLower.size(); i++)
        if (!BloomHas(it.bloom, TriHash(needleLower[i], needleLower[i + 1], needleLower[i + 2]))) return false;
    return true;
}

bool Store::Matches(const Item& it, const core::Query& q) const {
    if (q.empty()) return true;
    if (q.fromTime && it.created < q.fromTime) return false;
    if (q.toTime && it.created >= q.toTime) return false;
    if (!q.app.empty() && !ContainsCI(it.source, q.app)) return false;
    if (!q.tag.empty() && !ContainsCI(it.group, q.tag)) return false;
    if (!q.type.empty()) {
        const std::wstring& t = q.type;
        bool ok = false;
        if (t == L"text") ok = it.kind == K_TEXT;
        else if (t == L"picture" || t == L"image" || t == L"pictures" || t == L"images") ok = it.kind == K_PICTURE;
        else if (t == L"file" || t == L"files") ok = it.kind == K_FILES;
        else if (t == L"snippet" || t == L"snippets") ok = it.kind == K_SNIPPET;
        else if (t == L"link" || t == L"url" || t == L"links") ok = it.kind == K_TEXT && it.st == core::ST_LINK;
        else if (t == L"email") ok = it.kind == K_TEXT && it.st == core::ST_EMAIL;
        else if (t == L"phone") ok = it.kind == K_TEXT && it.st == core::ST_PHONE;
        else if (t == L"colour" || t == L"color") ok = it.kind == K_TEXT && it.st == core::ST_COLOUR;
        else if (t == L"path") ok = it.kind == K_TEXT && it.st == core::ST_PATH;
        else if (t == L"json") ok = it.kind == K_TEXT && it.st == core::ST_JSON;
        if (!ok) return false;
    }
    std::wstring extra = it.source + L" " + it.group + L" " + it.title;
    if (it.kind == K_PICTURE) extra += L" picture image screenshot photo";
    if (it.kind == K_FILES) extra += L" files copied";
    std::wstring full;
    bool fullLoaded = false;
    auto loadFull = [&]() -> const std::wstring& { if (!fullLoaded) { full = it.truncated ? ReadText(it) : it.head; fullLoaded = true; } return full; };
    for (auto& w : q.words) {
        if (!BloomMayContain(it, w)) return false;
        if (ContainsCI(it.head, w) || ContainsCI(extra, w)) continue;
        if (it.truncated && ContainsCI(loadFull(), w)) continue;
        return false;
    }
    for (auto& p : q.phrases) {
        if (!BloomMayContain(it, p)) return false;
        if (ContainsCI(it.head, p) || ContainsCI(extra, p)) continue;
        if (it.truncated && ContainsCI(loadFull(), p)) continue;
        return false;
    }
    for (auto& f : q.fuzzy) {                                  // typo-tolerant search looks at the first 300 characters
        if (core::FuzzyContains(core::Lower(it.head.substr(0, 300) + L" " + extra), f)) continue;
        if (it.truncated && core::FuzzyContains(core::Lower(loadFull()), f)) continue;
        return false;
    }
    if (!q.regex.empty()) {
        if (core::RegexSearch(q.regex, it.head.substr(0, 400)) || core::RegexSearch(q.regex, extra)) return true;
        if (it.truncated && core::RegexSearch(q.regex, loadFull())) return true;
        return false;
    }
    return true;
}

std::wstring ItemTitle(const Item& it) {
    static const size_t PL[] = {70, 140, 230};
    size_t pl = PL[std::clamp(g_set.previewLen, 0, 2)];
    std::wstring s;
    switch (it.kind) {
    case K_PICTURE:
        s = std::wstring(T(L"Picture")) + L", " + std::to_wstring(it.w) + L"\u00d7" + std::to_wstring(it.h);
        if (!it.head.empty()) s += L"  \u2014  " + it.head.substr(0, pl - 20);
        break;
    case K_FILES:
        s = it.count == 1 ? std::wstring(T(L"1 copied file")) : std::to_wstring(it.count) + L" " + T(L"copied files");
        if (!it.head.empty()) s += L": " + it.head.substr(0, pl);
        break;
    case K_SNIPPET:
        s = L"\u2605 " + it.title;
        if (!it.head.empty()) s += L"  \u2014  " + it.head.substr(0, pl - 20);
        break;
    default:
        if (it.head.empty()) return it.count ? T(L"(spaces or empty lines only)") : L"";
        s = it.head.substr(0, pl);
    }
    if (g_set.maskPreviews && it.kind != K_PICTURE) s = core::MaskSensitive(s);
    return s;
}

// Protected items are always stored encrypted (even when the whole history is not) and shown only after Windows has confirmed it is you.
bool Store::SetProtected(uint64_t id, bool on, std::wstring& err) {
    if (on && !keyLoaded && !LoadKey(true)) { err = keyProblem; return false; }
    Item* it = Find(id);
    if (!it) return false;
    std::unique_lock<std::shared_mutex> lk(mu);
    if (on) { it->flags |= F_PROTECTED; if (!ConvertItem(*it, true, err)) { it->flags &= ~F_PROTECTED; return false; } }
    else {
        it->flags &= ~F_PROTECTED;
        if (!g_set.encrypt && !ConvertItem(*it, false, err)) { it->flags |= F_PROTECTED; return false; }
    }
    Touch(*it);
    return true;
}
