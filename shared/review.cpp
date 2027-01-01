#include "review.hpp"
#include "attach.hpp"   // layers::decodeString
#include "pdfedit.hpp"
#include "pdfium_api.hpp"
#include <algorithm>
#include <ctime>
#include <functional>
#include <map>
#include <set>
#include <cwctype>
#include <cstring>

namespace review {
using namespace pdfedit;

const wchar_t* stateName(State s) {
    switch (s) {
        case State::Accepted: return L"Accepted";
        case State::Rejected: return L"Rejected";
        case State::Cancelled: return L"Cancelled";
        case State::Completed: return L"Completed";
        default: return L"None";
    }
}

namespace {

// ---- reading PDF values with strings and nesting respected (a comment's text may hold brackets)
bool isWs(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }
bool isDelim(char c) { return isWs(c) || strchr("()<>[]{}/%", c) != nullptr; }
size_t skipWs(const std::string& s, size_t i) {
    while (i < s.size()) {
        if (isWs(s[i])) { ++i; continue; }
        if (s[i] == '%') { while (i < s.size() && s[i] != '\n' && s[i] != '\r') ++i; continue; }
        break;
    }
    return i;
}
// The position just after the value that starts at i.
size_t skipValue(const std::string& s, size_t i, int depth = 0) {
    i = skipWs(s, i);
    if (i >= s.size() || depth > 64) return s.size();
    const char c = s[i];
    if (c == '(') {
        int level = 0;
        for (; i < s.size(); ++i) {
            if (s[i] == '\\') { ++i; continue; }
            if (s[i] == '(') ++level;
            else if (s[i] == ')' && --level == 0) return i + 1;
        }
        return s.size();
    }
    if (c == '<' && i + 1 < s.size() && s[i + 1] == '<') {
        i += 2;
        for (;;) {
            i = skipWs(s, i);
            if (i >= s.size()) return s.size();
            if (s.compare(i, 2, ">>") == 0) return i + 2;
            i = skipValue(s, i, depth + 1);
        }
    }
    if (c == '<') { const size_t e = s.find('>', i); return e == std::string::npos ? s.size() : e + 1; }
    if (c == '[') {
        ++i;
        for (;;) {
            i = skipWs(s, i);
            if (i >= s.size()) return s.size();
            if (s[i] == ']') return i + 1;
            i = skipValue(s, i, depth + 1);
        }
    }
    if (c == '/') { ++i; while (i < s.size() && !isDelim(s[i])) ++i; return i; }
    if (c == ']' || c == '>' || c == ')') return i + 1;   // (damaged: step over it)
    // a number (and "N G R"), or true / false / null
    size_t e = i;
    while (e < s.size() && !isDelim(s[e])) ++e;
    if (e == i) return i + 1;
    if (File::isDigit(c)) {
        size_t g = skipWs(s, e), ge = g;
        while (ge < s.size() && File::isDigit(s[ge])) ++ge;
        if (ge > g) {
            const size_t r = skipWs(s, ge);
            if (r < s.size() && s[r] == 'R' && (r + 1 >= s.size() || isDelim(s[r + 1]))) return r + 1;
        }
    }
    return e;
}
// The value of `key` at the top level of a dictionary (b..e), or false.
bool topValue(const std::string& d, const char* key, size_t& b, size_t& e) {
    size_t i = skipWs(d, 0);
    if (d.compare(i, 2, "<<") != 0) return false;
    i += 2;
    for (;;) {
        i = skipWs(d, i);
        if (i >= d.size() || d.compare(i, 2, ">>") == 0) return false;
        const size_t k = i;
        i = skipValue(d, i);
        const std::string name = d.substr(k, i - k);
        const size_t v = skipWs(d, i);
        i = skipValue(d, v);
        if (name == key) { b = v; e = i; return true; }
    }
}
// The items of an array's text: each "N G R" or a dictionary (an annotation written inside the array).
std::vector<std::string> arrayItems(const std::string& arr) {
    std::vector<std::string> out;
    size_t i = skipWs(arr, 0);
    if (i >= arr.size() || arr[i] != '[') return out;
    ++i;
    for (;;) {
        i = skipWs(arr, i);
        if (i >= arr.size() || arr[i] == ']') break;
        const size_t e = skipValue(arr, i);
        out.push_back(arr.substr(i, e - i));
        i = e;
    }
    return out;
}

struct Raw {
    std::string s;
    File f{s};
    std::map<int, std::string> dict;
    std::vector<int> pages;
    std::vector<std::vector<int>> annots;   // per page, the annotation objects in /Annots order
    std::vector<int> holder;                // per page, the object that holds its /Annots array (the page, or the array itself)
    // Annotations written inside a page's /Annots array (PDFium makes them so) have no object number of their own, and
    // nothing can point to them "in reply to". They are given numbers from the file's /Size on, in page order (the
    // same ones each time the document is read as it is), and become objects of their own when a change is written.
    std::set<int> direct;
    std::set<size_t> changed;               // pages whose /Annots array is to be written
    int next = 0;                           // the next free object number
    bool ok = false;

    explicit Raw(Document& d) {
        std::vector<unsigned char> b;
        if (!d.serialize(b, FPDF_NO_INCREMENTAL)) return;
        s.assign(b.begin(), b.end());
        if (!f.parseXref()) return;
        for (const auto& kv : f.offsets) {
            std::string body;
            if (!f.object(kv.first, body)) continue;
            const size_t st = body.find("stream");
            const size_t gt = body.rfind(">>", st == std::string::npos ? std::string::npos : st);
            dict[kv.first] = (st != std::string::npos && gt != std::string::npos && st > gt) ? body.substr(0, gt + 2) : body;
        }
        const int root = refOf(f.trailer, "/Root");
        if (!dict.count(root)) return;
        std::function<void(int, int)> walk = [&](int n, int depth) {
            if (depth > 64 || !dict.count(n)) return;
            const std::string& o = dict[n];
            if (o.find("/Kids") != std::string::npos) { for (int k : kidsOf(o)) walk(k, depth + 1); return; }
            pages.push_back(n);
        };
        walk(refOf(dict[root], "/Pages"), 0);
        next = f.size;
        for (int p : pages) {
            std::vector<int> list;
            int hold = p;
            size_t vb, ve;
            std::string arr;
            if (topValue(dict[p], "/Annots", vb, ve)) {
                arr = dict[p].substr(vb, ve - vb);
                if (!arr.empty() && arr.back() == 'R') { hold = atoi(arr.c_str()); arr = dict.count(hold) ? dict[hold] : std::string(); }
            }
            for (const std::string& item : arrayItems(arr)) {
                if (item.compare(0, 2, "<<") == 0) {
                    const int n = next++;
                    dict[n] = item;
                    direct.insert(n);
                    list.push_back(n);
                } else if (!item.empty() && item.back() == 'R') list.push_back(atoi(item.c_str()));
            }
            annots.push_back(list);
            holder.push_back(hold);
        }
        ok = !pages.empty();
    }
    std::string value(const std::string& d0, const char* key) const {
        size_t b, e;
        if (!valueSpan(d0, key, b, e)) return {};
        std::string v = d0.substr(b, e - b);
        if (!v.empty() && v.back() == 'R') {
            auto it = dict.find(atoi(v.c_str()));
            return it == dict.end() ? std::string() : it->second;
        }
        return v;
    }
    int pageOf(int annot) const {
        for (size_t i = 0; i < annots.size(); ++i)
            if (std::find(annots[i].begin(), annots[i].end(), annot) != annots[i].end()) return static_cast<int>(i);
        return -1;
    }
    // The objects to write for the /Annots arrays changed, and for the annotations that had no object of their own.
    void finish(std::map<int, std::string>& write) {
        for (size_t i = 0; i < annots.size(); ++i) {
            const bool hasDirect = std::any_of(annots[i].begin(), annots[i].end(), [&](int a) { return direct.count(a) > 0; });
            if (!hasDirect && !changed.count(i)) continue;
            std::string arr = "[";
            for (int a : annots[i]) {
                arr += " " + std::to_string(a) + " 0 R";
                if (direct.count(a)) {
                    std::string body = dict[a];
                    if (!topHas(body, "/P")) body = withEntry(body, "/P " + std::to_string(pages[i]) + " 0 R");
                    write[a] = body;
                }
            }
            arr += " ]";
            const int page = pages[i], hold = holder[i];
            if (hold != page) { write[hold] = arr; continue; }
            std::string pd = write.count(page) ? write[page] : dict[page];
            size_t vb, ve;
            write[page] = topValue(pd, "/Annots", vb, ve) ? pd.substr(0, vb) + arr + pd.substr(ve) : withEntry(pd, "/Annots " + arr);
        }
    }
    static bool topHas(const std::string& d0, const char* key) { size_t b, e; return topValue(d0, key, b, e); }
};

std::wstring str(const std::string& t) {
    std::string v = t;
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(0, 1);
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
    return layers::decodeString(v);
}

std::string name(const std::string& d0, const char* key) {
    size_t b, e;
    return valueSpan(d0, key, b, e) ? d0.substr(b, e - b) : std::string();
}

// "D:20261106032400+05'30'" -> "2026-11-06 03:24"
std::wstring prettyDate(const std::wstring& d) {
    std::wstring t = d.rfind(L"D:", 0) == 0 ? d.substr(2) : d;
    if (t.size() < 12) return t;
    return t.substr(0, 4) + L"-" + t.substr(4, 2) + L"-" + t.substr(6, 2) + L" " + t.substr(8, 2) + L":" + t.substr(10, 2);
}

std::string pdfNow() {
    const time_t now = time(nullptr);
    tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    char b[32];
    strftime(b, sizeof(b), "(D:%Y%m%d%H%M%S)", &lt);
    return b;
}

std::wstring kindOf(const std::string& sub) {
    if (sub == "/Text") return L"Note";
    if (sub == "/Highlight") return L"Highlight";
    if (sub == "/Underline") return L"Underline";
    if (sub == "/StrikeOut") return L"Strike-out";
    if (sub == "/Squiggly") return L"Squiggly underline";
    if (sub == "/FreeText") return L"Text box";
    if (sub == "/Stamp") return L"Stamp";
    if (sub == "/Ink") return L"Drawing";
    if (sub == "/Square") return L"Rectangle";
    if (sub == "/Circle") return L"Ellipse";
    if (sub == "/Line") return L"Line";
    if (sub == "/Polygon" || sub == "/PolyLine") return L"Shape";
    if (sub == "/Caret") return L"Insertion mark";
    if (sub == "/FileAttachment") return L"Attached file";
    if (sub == "/Sound") return L"Sound";
    return L"Comment";
}

State stateFrom(const std::wstring& s) {
    if (s == L"Accepted") return State::Accepted;
    if (s == L"Rejected") return State::Rejected;
    if (s == L"Cancelled") return State::Cancelled;
    if (s == L"Completed") return State::Completed;
    return State::None;
}

// Adds a new annotation `body` to the page of `parent` and reloads the document (one undo step).
bool addToPage(Document& d, Raw& r, int parent, const std::string& bodyWithoutIrt, const std::wstring& what) {
    const int pageIdx = r.pageOf(parent);
    if (pageIdx < 0) return false;
    const int page = r.pages[static_cast<size_t>(pageIdx)];
    std::string rect = name(r.dict[parent], "/Rect");
    if (rect.empty()) rect = "[0 0 0 0]";
    std::map<int, std::string> write;
    const int n = r.next++;
    write[n] = bodyWithoutIrt.substr(0, bodyWithoutIrt.size() - 2) + " /IRT " + std::to_string(parent) + " 0 R /P " + std::to_string(page) +
               " 0 R /Rect " + rect + " >>";
    r.annots[static_cast<size_t>(pageIdx)].push_back(n);
    r.changed.insert(static_cast<size_t>(pageIdx));
    r.finish(write);
    std::vector<unsigned char> out = appendIncremental(r.s, r.f, write, r.next);
    d.beginChange(what);
    if (d.reload(std::move(out)) != OpenResult::Ok) { d.rollbackChange(); return false; }
    return true;
}

} // namespace

std::vector<Thread> threads(Document& d) {
    std::vector<Thread> out;
    Raw r(d);
    if (!r.ok) return out;
    std::map<int, size_t> byObject;   // comment object -> index in out
    struct Pending { int parent; std::string body; int object; };
    std::vector<Pending> children;
    const auto& api = pdfium::api();
    for (size_t p = 0; p < r.annots.size(); ++p) {
        for (int a : r.annots[p]) {
            auto it = r.dict.find(a);
            if (it == r.dict.end()) continue;
            const std::string& o = it->second;
            const std::string sub = name(o, "/Subtype");
            if (sub == "/Popup" || sub == "/Link" || sub == "/Widget" || sub.empty()) continue;
            const int irt = refOf(o, "/IRT");
            if (irt >= 0) { children.push_back({irt, o, a}); continue; }
            Thread t;
            t.page = static_cast<int>(p);
            t.object = a;
            t.kind = kindOf(sub);
            t.author = str(name(o, "/T"));
            t.text = str(name(o, "/Contents"));
            t.date = prettyDate(str(name(o, "/M")));
            if (sub == "/Highlight" || sub == "/Underline" || sub == "/StrikeOut" || sub == "/Squiggly") {
                std::string rect = name(o, "/Rect");
                double l = 0, b = 0, rr = 0, tp = 0;
                if (sscanf(rect.c_str(), " [ %lf %lf %lf %lf", &l, &b, &rr, &tp) == 4 || sscanf(rect.c_str(), "[%lf %lf %lf %lf", &l, &b, &rr, &tp) == 4) {
                    FPDF_TEXTPAGE tpg = d.text(static_cast<int>(p));
                    const int n = tpg ? api.FPDFText_GetBoundedText(tpg, l, tp, rr, b, nullptr, 0) : 0;
                    if (n > 0) {
                        std::vector<unsigned short> buf(static_cast<size_t>(n) + 1);
                        api.FPDFText_GetBoundedText(tpg, l, tp, rr, b, buf.data(), n);
                        std::wstring q(buf.begin(), buf.begin() + n);
                        for (auto& c : q) if (c == L'\r' || c == L'\n') c = L' ';
                        while (!q.empty() && (q.back() == L' ' || q.back() == 0)) q.pop_back();
                        t.quoted = q;
                    }
                }
            }
            byObject[a] = out.size();
            out.push_back(t);
        }
    }
    // replies and statuses, in the order they were added. A reply to a reply joins the same thread.
    std::map<int, size_t> replyOf;   // reply object -> index of its thread in out
    for (const auto& c : children) {
        auto it = byObject.find(c.parent);
        const bool toReply = it == byObject.end();
        if (toReply) { it = replyOf.find(c.parent); if (it == replyOf.end()) continue; }
        Thread& t = out[it->second];
        const std::wstring st = str(name(c.body, "/State"));
        const std::wstring model = str(name(c.body, "/StateModel"));
        if (!st.empty()) {
            if (toReply) continue;   // a status given to a reply
            if (model == L"Marked") { t.resolved = st == L"Marked"; t.resolvedBy = t.resolved ? str(name(c.body, "/T")) : std::wstring(); }
            else if (model.empty() || model == L"Review") { t.state = stateFrom(st); t.stateBy = str(name(c.body, "/T")); }
            continue;
        }
        t.replies.push_back({c.object, str(name(c.body, "/T")), str(name(c.body, "/Contents")), prettyDate(str(name(c.body, "/M")))});
        replyOf[c.object] = it->second;
    }
    return out;
}

bool reply(Document& d, int object, const std::wstring& author, const std::wstring& text) {
    Raw r(d);
    if (!r.ok || !r.dict.count(object) || text.empty()) return false;
    const std::string body = "<< /Type /Annot /Subtype /Text /Contents " + pdfString(text) + " /T " + pdfString(author.empty() ? L"Reviewer" : author) +
                             " /M " + pdfNow() + " /RT /R /Name /Comment /F 32 /C [1 0.82 0.2] >>";
    return addToPage(d, r, object, body, L"Reply to a comment");
}

bool setState(Document& d, int object, State s, const std::wstring& author) {
    Raw r(d);
    if (!r.ok || !r.dict.count(object)) return false;
    const std::wstring who = author.empty() ? L"Reviewer" : author;
    const std::string body = "<< /Type /Annot /Subtype /Text /Contents " + pdfString(std::wstring(stateName(s)) + L" set by " + who) + " /T " +
                             pdfString(who) + " /M " + pdfNow() + " /State " + pdfString(stateName(s)) + " /StateModel (Review) /F 34 >>";
    return addToPage(d, r, object, body, std::wstring(L"Mark a comment ") + stateName(s));
}

bool setResolved(Document& d, int object, bool resolved, const std::wstring& author) {
    Raw r(d);
    if (!r.ok || !r.dict.count(object)) return false;
    const std::wstring who = author.empty() ? L"Reviewer" : author;
    const std::string body = "<< /Type /Annot /Subtype /Text /Contents " + pdfString((resolved ? L"Resolved by " : L"Reopened by ") + who) + " /T " +
                             pdfString(who) + " /M " + pdfNow() + " /State (" + (resolved ? "Marked" : "Unmarked") + ") /StateModel (Marked) /F 34 >>";
    return addToPage(d, r, object, body, resolved ? L"Mark a comment resolved" : L"Reopen a comment");
}

bool removeReply(Document& d, int object) {
    Raw r(d);
    if (!r.ok || !r.dict.count(object) || refOf(r.dict[object], "/IRT") < 0) return false;   // only replies (and statuses)
    // the reply, what was said in reply to it (and so on), and their pop-ups
    std::set<int> gone{object};
    for (bool more = true; more;) {
        more = false;
        for (const auto& page : r.annots)
            for (int a : page) {
                if (gone.count(a) || !r.dict.count(a)) continue;
                const int irt = refOf(r.dict[a], "/IRT"), parent = refOf(r.dict[a], "/Parent");
                if ((irt >= 0 && gone.count(irt)) || (name(r.dict[a], "/Subtype") == "/Popup" && parent >= 0 && gone.count(parent))) { gone.insert(a); more = true; }
            }
    }
    for (size_t i = 0; i < r.annots.size(); ++i) {
        auto& list = r.annots[i];
        const size_t before = list.size();
        list.erase(std::remove_if(list.begin(), list.end(), [&](int a) { return gone.count(a) > 0; }), list.end());
        if (list.size() != before) r.changed.insert(i);
    }
    if (r.changed.empty()) return false;
    std::map<int, std::string> write;
    r.finish(write);
    std::vector<unsigned char> out = appendIncremental(r.s, r.f, write, r.next);
    d.beginChange(L"Delete a reply");
    if (d.reload(std::move(out)) != OpenResult::Ok) { d.rollbackChange(); return false; }
    return true;
}

const wchar_t* statusName(Filter::Status s) {
    switch (s) {
        case Filter::Status::Open: return L"Open";
        case Filter::Status::Resolved: return L"Resolved";
        case Filter::Status::Accepted: return L"Accepted";
        case Filter::Status::Rejected: return L"Rejected";
        case Filter::Status::Cancelled: return L"Cancelled";
        case Filter::Status::Completed: return L"Completed";
        case Filter::Status::NoStatus: return L"No review status";
        default: return L"All";
    }
}

std::wstring statusText(const Thread& t) {
    if (t.resolved) return L"Resolved";
    return t.state == State::None ? L"Open" : stateName(t.state);
}

namespace {
std::wstring lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(static_cast<wint_t>(c)));
    return s;
}
bool contains(const std::wstring& hay, const std::wstring& lowNeedle) { return lower(hay).find(lowNeedle) != std::wstring::npos; }
template <class F> std::vector<std::wstring> sortedOnce(const std::vector<Thread>& all, F each) {
    std::vector<std::wstring> v;
    for (const auto& t : all) each(t, v);
    std::sort(v.begin(), v.end(), [](const std::wstring& a, const std::wstring& b) { return lower(a) < lower(b); });
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}
} // namespace

bool matches(const Thread& t, const Filter& f) {
    using S = Filter::Status;
    switch (f.status) {
        case S::Open: if (t.resolved) return false; break;
        case S::Resolved: if (!t.resolved) return false; break;
        case S::Accepted: if (t.state != State::Accepted) return false; break;
        case S::Rejected: if (t.state != State::Rejected) return false; break;
        case S::Cancelled: if (t.state != State::Cancelled) return false; break;
        case S::Completed: if (t.state != State::Completed) return false; break;
        case S::NoStatus: if (t.state != State::None) return false; break;
        default: break;
    }
    if (f.page >= 0 && t.page != f.page) return false;
    if (!f.kind.empty() && lower(t.kind) != lower(f.kind)) return false;
    if (!f.author.empty()) {
        const std::wstring a = lower(f.author);
        bool any = lower(t.author) == a;
        for (const auto& r : t.replies) any = any || lower(r.author) == a;
        if (!any) return false;
    }
    if (!f.text.empty()) {
        const std::wstring q = lower(f.text);
        bool any = contains(t.text, q) || contains(t.quoted, q);
        for (const auto& r : t.replies) any = any || contains(r.text, q);
        if (!any) return false;
    }
    return true;
}

std::vector<Thread> filtered(const std::vector<Thread>& all, const Filter& f) {
    std::vector<Thread> out;
    for (const auto& t : all) if (matches(t, f)) out.push_back(t);
    return out;
}

std::vector<std::wstring> authors(const std::vector<Thread>& all) {
    return sortedOnce(all, [](const Thread& t, std::vector<std::wstring>& v) {
        if (!t.author.empty()) v.push_back(t.author);
        for (const auto& r : t.replies) if (!r.author.empty()) v.push_back(r.author);
    });
}

std::vector<std::wstring> kinds(const std::vector<Thread>& all) {
    return sortedOnce(all, [](const Thread& t, std::vector<std::wstring>& v) { v.push_back(t.kind); });
}

std::wstring summary(Document& d, const Filter& f) {
    const auto every = threads(d);
    const auto all = filtered(every, f);
    std::map<State, int> counts;
    int replies = 0, resolved = 0;
    for (const auto& t : all) { ++counts[t.state]; replies += static_cast<int>(t.replies.size()); resolved += t.resolved; }
    std::wstring s = L"# Review summary\n\n**Document:** " + d.title() + L"\n\n";
    if (!f.empty()) {
        std::wstring shown;
        auto add = [&](const std::wstring& part) { shown += (shown.empty() ? L"" : L", ") + part; };
        if (f.status != Filter::Status::All) add(statusName(f.status));
        if (!f.kind.empty()) add(f.kind);
        if (!f.author.empty()) add(L"by " + f.author);
        if (f.page >= 0) add(L"page " + std::to_wstring(f.page + 1));
        if (!f.text.empty()) add(L"with \u201C" + f.text + L"\u201D");
        s += L"**Showing:** " + shown + L" (" + std::to_wstring(all.size()) + L" of " + std::to_wstring(every.size()) + L" comments)\n\n";
    }
    s += L"**Comments:** " + std::to_wstring(all.size()) + L" (" + std::to_wstring(replies) + L" replies)  ·  **Resolved:** " + std::to_wstring(resolved) +
         L"  ·  **Open:** " + std::to_wstring(static_cast<int>(all.size()) - resolved) + L"\n\n";
    s += L"**Accepted:** " + std::to_wstring(counts[State::Accepted]) + L"  ·  **Rejected:** " + std::to_wstring(counts[State::Rejected]) +
         L"  ·  **Completed:** " + std::to_wstring(counts[State::Completed]) + L"  ·  **Cancelled:** " + std::to_wstring(counts[State::Cancelled]) +
         L"  ·  **No status:** " + std::to_wstring(counts[State::None]) + L"\n\n";
    int page = -1;
    for (const auto& t : all) {
        if (t.page != page) { page = t.page; s += L"## Page " + std::to_wstring(page + 1) + L"\n\n"; }
        s += L"**" + t.kind + L"**";
        if (!t.author.empty()) s += L" by " + t.author;
        if (!t.date.empty()) s += L", " + t.date;
        std::wstring status = t.state == State::None ? std::wstring() : stateName(t.state) + (t.stateBy.empty() ? std::wstring() : L" (" + t.stateBy + L")");
        if (t.resolved) status += (status.empty() ? L"Resolved" : L", resolved") + (t.resolvedBy.empty() ? std::wstring() : L" by " + t.resolvedBy);
        s += L" — *" + (status.empty() ? std::wstring(L"Open") : status) + L"*\n\n";
        if (!t.quoted.empty()) s += L"> " + t.quoted + L"\n\n";
        if (!t.text.empty()) s += t.text + L"\n\n";
        for (const auto& r : t.replies) s += L"- **" + (r.author.empty() ? std::wstring(L"Reply") : r.author) + L"**" + (r.date.empty() ? L"" : L" (" + r.date + L")") + L": " + r.text + L"\n";
        if (!t.replies.empty()) s += L"\n";
    }
    if (all.empty()) s += every.empty() ? L"There are no comments in this document.\n" : L"No comment matches.\n";
    return s;
}

} // namespace review
