#include "commentsdlg.hpp"
#include <commctrl.h>
#include <algorithm>
#include <vector>
#include "themeui.hpp"
// message boxes in the window's theme
#define MessageBoxW themeui::messageBox

namespace commentsdlg {
namespace {

enum {
    ID_STATUS = 600, ID_AUTHOR, ID_KIND, ID_PAGE, ID_FIND, ID_COUNT, ID_LIST, ID_THREAD, ID_REPLYTO, ID_REPLY, ID_SEND, ID_NAME,
    ID_RESOLVE, ID_REVIEW, ID_DELREPLY, ID_GOTO, ID_SUMMARY,
    M_ACCEPTED = 700, M_REJECTED, M_COMPLETED, M_CANCELLED, M_CLEAR, M_OPEN_SUMMARY, M_SAVE_SUMMARY, M_DELETE_FIRST = 800
};

struct State {
    Document* d = nullptr;
    const Host* host = nullptr;
    review::Filter* filter = nullptr;
    std::wstring* reviewer = nullptr;
    HINSTANCE inst = nullptr;
    std::vector<review::Thread> all;
    std::vector<std::wstring> authors, kinds;
    std::vector<int> pages;            // the pages that have comments (0-based), for the page list
    std::vector<int> shown;            // indices into `all` of the comments in the list
    int selected = -1;                 // index into `all`
    Outcome outcome = Outcome::Closed;
    bool filling = false;
    HWND ctl[ID_SUMMARY - ID_STATUS + 1]{};
    HWND get(int id) const { return ctl[id - ID_STATUS]; }
};

std::wstring oneLine(std::wstring s, size_t max) {
    for (auto& c : s) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    if (s.size() > max) s = s.substr(0, max) + L"\u2026";
    return s;
}

std::wstring textOf(HWND c) {
    const int n = GetWindowTextLengthW(c);
    std::wstring s(static_cast<size_t>(n) + 1, L'\0');
    GetWindowTextW(c, s.data(), n + 1);
    s.resize(static_cast<size_t>(n));
    return s;
}

std::wstring crlf(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) { if (c == L'\n') o += L'\r'; o += c; }
    return o;
}

const review::Thread* current(const State& s) {
    return s.selected >= 0 && s.selected < static_cast<int>(s.all.size()) ? &s.all[static_cast<size_t>(s.selected)] : nullptr;
}

// the thread, as read in the box under the list
std::wstring threadText(const review::Thread& t) {
    std::wstring s = t.kind + (t.author.empty() ? L"" : L" by " + t.author) + (t.date.empty() ? L"" : L", " + t.date) + L" \u2014 page " +
                     std::to_wstring(t.page + 1) + L"\n";
    if (!t.quoted.empty()) s += L"\u201C" + t.quoted + L"\u201D\n";
    if (!t.text.empty()) s += t.text + L"\n";
    for (const auto& r : t.replies) s += L"\n    " + (r.author.empty() ? std::wstring(L"Reply") : r.author) + (r.date.empty() ? L"" : L" (" + r.date + L")") + L": " + r.text;
    if (!t.replies.empty()) s += L"\n";
    s += L"\n";
    if (t.state != review::State::None) s += std::wstring(L"Review status: ") + review::stateName(t.state) + (t.stateBy.empty() ? L"" : L", set by " + t.stateBy) + L"\n";
    s += t.resolved ? L"Resolved" + (t.resolvedBy.empty() ? std::wstring() : L" by " + t.resolvedBy) : std::wstring(L"Open (not resolved)");
    return s;
}

void fillCombo(HWND c, const std::vector<std::wstring>& items, int sel) {
    SendMessageW(c, CB_RESETCONTENT, 0, 0);
    for (const auto& i : items) SendMessageW(c, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(i.c_str()));
    SendMessageW(c, CB_SETCURSEL, std::clamp(sel, 0, std::max(0, static_cast<int>(items.size()) - 1)), 0);
}

// The buttons and the "reply to" list follow the comment chosen.
void updateDetail(State& s) {
    const review::Thread* t = current(s);
    SetWindowTextW(s.get(ID_THREAD), t ? crlf(threadText(*t)).c_str() : L"");
    std::vector<std::wstring> to{L"the comment"};
    if (t) for (const auto& r : t->replies) to.push_back((r.author.empty() ? std::wstring(L"a reply") : r.author + L"\u2019s reply") + L": " + oneLine(r.text, 40));
    fillCombo(s.get(ID_REPLYTO), to, 0);
    for (int id : {ID_REPLYTO, ID_REPLY, ID_SEND, ID_RESOLVE, ID_REVIEW, ID_GOTO}) EnableWindow(s.get(id), t != nullptr);
    EnableWindow(s.get(ID_DELREPLY), t && !t->replies.empty());
    SetWindowTextW(s.get(ID_RESOLVE), t && t->resolved ? L"Reopen" : L"Mark resolved");
}

// The list of comments the filter lets through.
void fillList(State& s) {
    s.filling = true;
    HWND list = s.get(ID_LIST);
    ListView_DeleteAllItems(list);
    s.shown.clear();
    for (size_t i = 0; i < s.all.size(); ++i)
        if (review::matches(s.all[i], *s.filter)) s.shown.push_back(static_cast<int>(i));
    int row = 0, selRow = -1;
    for (int i : s.shown) {
        const auto& t = s.all[static_cast<size_t>(i)];
        std::wstring cols[6] = {std::to_wstring(t.page + 1), t.kind, t.author, review::statusText(t), oneLine(!t.text.empty() ? t.text : t.quoted, 120),
                                std::to_wstring(t.replies.size())};
        LVITEMW it{};
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = row;
        it.lParam = i;
        it.pszText = cols[0].data();
        ListView_InsertItem(list, &it);
        for (int c = 1; c < 6; ++c) ListView_SetItemText(list, row, c, cols[c].data());
        if (i == s.selected) selRow = row;
        ++row;
    }
    if (selRow < 0 && !s.shown.empty()) { selRow = 0; s.selected = s.shown[0]; }
    if (s.shown.empty()) s.selected = -1;
    if (selRow >= 0) {
        ListView_SetItemState(list, selRow, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, selRow, FALSE);
    }
    std::wstring count = std::to_wstring(s.shown.size()) + L" of " + std::to_wstring(s.all.size()) + (s.all.size() == 1 ? L" comment" : L" comments");
    SetWindowTextW(s.get(ID_COUNT), count.c_str());
    s.filling = false;
    updateDetail(s);
}

// The comments read again from the document (after a change), the filter's lists kept as chosen.
void reload(State& s) {
    s.all = review::threads(*s.d);
    s.authors = review::authors(s.all);
    s.kinds = review::kinds(s.all);
    s.pages.clear();
    for (const auto& t : s.all) if (s.pages.empty() || s.pages.back() != t.page) s.pages.push_back(t.page);
    s.filling = true;
    std::vector<std::wstring> st;
    for (int i = 0; i < review::kStatusCount; ++i) st.push_back(review::statusName(static_cast<review::Filter::Status>(i)));
    fillCombo(s.get(ID_STATUS), st, static_cast<int>(s.filter->status));
    std::vector<std::wstring> au{L"Everyone"};
    int auSel = 0;
    for (const auto& a : s.authors) { if (_wcsicmp(a.c_str(), s.filter->author.c_str()) == 0) auSel = static_cast<int>(au.size()); au.push_back(a); }
    if (auSel == 0) s.filter->author.clear();
    fillCombo(s.get(ID_AUTHOR), au, auSel);
    std::vector<std::wstring> ki{L"Every kind"};
    int kiSel = 0;
    for (const auto& k : s.kinds) { if (k == s.filter->kind) kiSel = static_cast<int>(ki.size()); ki.push_back(k); }
    if (kiSel == 0) s.filter->kind.clear();
    fillCombo(s.get(ID_KIND), ki, kiSel);
    std::vector<std::wstring> pg{L"Every page"};
    int pgSel = 0;
    for (int p : s.pages) { if (p == s.filter->page) pgSel = static_cast<int>(pg.size()); pg.push_back(L"Page " + std::to_wstring(p + 1)); }
    if (pgSel == 0) s.filter->page = -1;
    fillCombo(s.get(ID_PAGE), pg, pgSel);
    s.filling = false;
    fillList(s);
}

void readFilter(State& s) {
    s.filter->status = static_cast<review::Filter::Status>(std::max(0, static_cast<int>(SendMessageW(s.get(ID_STATUS), CB_GETCURSEL, 0, 0))));
    const int a = static_cast<int>(SendMessageW(s.get(ID_AUTHOR), CB_GETCURSEL, 0, 0));
    s.filter->author = a > 0 && a <= static_cast<int>(s.authors.size()) ? s.authors[static_cast<size_t>(a - 1)] : L"";
    const int k = static_cast<int>(SendMessageW(s.get(ID_KIND), CB_GETCURSEL, 0, 0));
    s.filter->kind = k > 0 && k <= static_cast<int>(s.kinds.size()) ? s.kinds[static_cast<size_t>(k - 1)] : L"";
    const int p = static_cast<int>(SendMessageW(s.get(ID_PAGE), CB_GETCURSEL, 0, 0));
    s.filter->page = p > 0 && p <= static_cast<int>(s.pages.size()) ? s.pages[static_cast<size_t>(p - 1)] : -1;
    s.filter->text = textOf(s.get(ID_FIND));
}

std::wstring who(State& s) {
    std::wstring n = textOf(s.get(ID_NAME));
    while (!n.empty() && n.back() == L' ') n.pop_back();
    if (n.empty()) n = s.host->reviewer.empty() ? L"Reviewer" : s.host->reviewer;
    *s.reviewer = n;
    return n;
}

void changed(State& s, bool ok, HWND h) {
    if (!ok) { MessageBoxW(h, L"That could not be saved in this document.", L"Comments", MB_OK | MB_ICONWARNING); return; }
    if (s.host->changed) s.host->changed();
    reload(s);
}

void sendReply(State& s, HWND h) {
    const review::Thread* t = current(s);
    if (!t) return;
    std::wstring text = textOf(s.get(ID_REPLY));
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\n' || text.back() == L'\r')) text.pop_back();
    if (text.empty()) { SetFocus(s.get(ID_REPLY)); return; }
    const int to = static_cast<int>(SendMessageW(s.get(ID_REPLYTO), CB_GETCURSEL, 0, 0));
    const int object = to > 0 && to <= static_cast<int>(t->replies.size()) ? t->replies[static_cast<size_t>(to - 1)].object : t->object;
    const bool ok = review::reply(*s.d, object, who(s), text);
    if (ok) SetWindowTextW(s.get(ID_REPLY), L"");
    changed(s, ok, h);
}

HWND make(State& s, HWND h, const wchar_t* cls, const wchar_t* text, DWORD style, DWORD ex, int x, int y, int w, int hh, int id, HFONT font) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, hh, h, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), s.inst, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    if (id >= ID_STATUS && id <= ID_SUMMARY) s.ctl[id - ID_STATUS] = c;
    return c;
}

void layout(HWND h, State& s) {
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(h, WM_GETFONT, 0, 0));
    HDC dc = GetDC(h);
    HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(h, dc);
    const int u = std::max<int>(tm.tmHeight, 15), pad = u, rowH = u + 8, comboH = u * 14;
    const int w = u * 52, inner = w - 2 * pad;
    int y = pad;
    // the filter: status, author, kind, page; then words
    const int labW = u * 3, boxW = (inner - 4 * labW - 3 * (u / 2)) / 4;
    int x = pad;
    const wchar_t* labels[4] = {L"Show:", L"By:", L"Kind:", L"Page:"};
    for (int i = 0; i < 4; ++i) {
        make(s, h, L"STATIC", labels[i], SS_LEFT, 0, x, y + 4, labW, u + 4, -1, font);
        make(s, h, L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, x + labW, y, boxW, comboH, ID_STATUS + i, font);
        x += labW + boxW + u / 2;
    }
    y += rowH + u / 2;
    make(s, h, L"STATIC", L"Find:", SS_LEFT, 0, pad, y + 4, labW, u + 4, -1, font);
    make(s, h, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, pad + labW, y, inner - labW - u * 11, rowH, ID_FIND, font);
    make(s, h, L"STATIC", L"", SS_RIGHT, 0, w - pad - u * 10, y + 4, u * 10, u + 4, ID_COUNT, font);
    y += rowH + u / 2;
    // the comments
    HWND list = make(s, h, WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, WS_EX_CLIENTEDGE, pad, y, inner, u * 13, ID_LIST, font);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const wchar_t* heads[6] = {L"Page", L"Kind", L"Author", L"Status", L"Comment", L"Replies"};
    const int widths[6] = {u * 3, u * 6, u * 7, u * 6, inner - u * 30, u * 4};
    for (int c = 0; c < 6; ++c) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = const_cast<wchar_t*>(heads[c]);
        col.cx = widths[c];
        ListView_InsertColumn(list, c, &col);
    }
    y += u * 13 + u / 2;
    // the comment chosen, with its replies
    make(s, h, L"EDIT", L"", WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, WS_EX_CLIENTEDGE, pad, y, inner, u * 8, ID_THREAD, font);
    y += u * 8 + u / 2;
    // a reply
    make(s, h, L"STATIC", L"Reply to:", SS_LEFT, 0, pad, y + 4, u * 5, u + 4, -1, font);
    make(s, h, L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, pad + u * 5, y, u * 20, comboH, ID_REPLYTO, font);
    make(s, h, L"STATIC", L"Your name:", SS_RIGHT, 0, pad + u * 26, y + 4, u * 6, u + 4, -1, font);
    make(s, h, L"EDIT", s.reviewer->c_str(), WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, pad + u * 33, y, inner - u * 33, rowH, ID_NAME, font);
    y += rowH + u / 2;
    make(s, h, L"EDIT", L"", WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL, WS_EX_CLIENTEDGE, pad, y, inner - u * 7, u * 3, ID_REPLY, font);
    make(s, h, L"BUTTON", L"Reply", WS_TABSTOP | BS_PUSHBUTTON, 0, w - pad - u * 6, y, u * 6, u * 2, ID_SEND, font);
    y += u * 3 + u;
    // what can be done with it
    struct B { int id; const wchar_t* text; int width; };
    const B buttons[] = {{ID_RESOLVE, L"Mark resolved", 7}, {ID_REVIEW, L"Review status\u2026", 7}, {ID_DELREPLY, L"Delete a reply\u2026", 7},
                         {ID_GOTO, L"Go to page", 6}, {ID_SUMMARY, L"Summary\u2026", 6}};
    x = pad;
    for (const auto& b : buttons) {
        make(s, h, L"BUTTON", b.text, WS_TABSTOP | BS_PUSHBUTTON, 0, x, y, u * b.width, u * 2, b.id, font);
        x += u * b.width + u / 2;
    }
    make(s, h, L"BUTTON", L"Close", WS_TABSTOP | BS_PUSHBUTTON, 0, w - pad - u * 6, y, u * 6, u * 2, IDCANCEL, font);
    y += u * 2 + pad;
    RECT rc{0, 0, w, y};
    AdjustWindowRectEx(&rc, static_cast<DWORD>(GetWindowLongW(h, GWL_STYLE)), FALSE, static_cast<DWORD>(GetWindowLongW(h, GWL_EXSTYLE)));
    RECT pr{};
    GetWindowRect(GetParent(h) ? GetParent(h) : GetDesktopWindow(), &pr);
    const int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    SetWindowPos(h, nullptr, pr.left + (pr.right - pr.left - ww) / 2, pr.top + std::max<LONG>(20, (pr.bottom - pr.top - wh) / 4), ww, wh, SWP_NOZORDER);
}

int popup(HWND h, HWND under, HMENU m) {
    RECT r{};
    GetWindowRect(under, &r);
    themeui::prepareMenu(m);
    const int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0, h, nullptr);
    themeui::releaseMenus();
    DestroyMenu(m);
    return cmd;
}

INT_PTR CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* s = reinterpret_cast<State*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (m) {
        case WM_INITDIALOG:
            s = reinterpret_cast<State*>(l);
            SetWindowLongPtrW(h, GWLP_USERDATA, l);
            layout(h, *s);
            SetWindowTextW(s->get(ID_FIND), s->filter->text.c_str());
            reload(*s);
            themeui::themeDialog(h);
            SetFocus(s->get(ID_LIST));
            return FALSE;
        case WM_MEASUREITEM:
            if (themeui::measureMenu(reinterpret_cast<MEASUREITEMSTRUCT*>(l))) return TRUE;
            break;
        case WM_DRAWITEM:
            if (themeui::drawMenu(reinterpret_cast<DRAWITEMSTRUCT*>(l))) return TRUE;
            break;
        case WM_NOTIFY: {
            auto* nm = reinterpret_cast<NMHDR*>(l);
            if (!s || nm->idFrom != ID_LIST) break;
            if (nm->code == LVN_ITEMCHANGED && !s->filling) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(l);
                if ((lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED)) { s->selected = static_cast<int>(lv->lParam); updateDetail(*s); }
            } else if (nm->code == NM_DBLCLK || nm->code == NM_RETURN) {
                if (const review::Thread* t = current(*s)) if (s->host->goToPage) s->host->goToPage(t->page);
            }
            break;
        }
        case WM_COMMAND: {
            if (!s) break;
            const int id = LOWORD(w), code = HIWORD(w);
            if ((id >= ID_STATUS && id <= ID_PAGE && code == CBN_SELCHANGE) || (id == ID_FIND && code == EN_CHANGE)) {
                if (!s->filling) { readFilter(*s); fillList(*s); }
                return TRUE;
            }
            const review::Thread* t = current(*s);
            switch (id) {
                case ID_SEND: sendReply(*s, h); return TRUE;
                case ID_RESOLVE:
                    if (t) changed(*s, review::setResolved(*s->d, t->object, !t->resolved, who(*s)), h);
                    return TRUE;
                case ID_GOTO:
                    if (t && s->host->goToPage) s->host->goToPage(t->page);
                    return TRUE;
                case ID_REVIEW: {
                    if (!t) return TRUE;
                    HMENU pm = CreatePopupMenu();
                    AppendMenuW(pm, MF_STRING | (t->state == review::State::Accepted ? MF_CHECKED : 0), M_ACCEPTED, L"Accepted");
                    AppendMenuW(pm, MF_STRING | (t->state == review::State::Rejected ? MF_CHECKED : 0), M_REJECTED, L"Rejected");
                    AppendMenuW(pm, MF_STRING | (t->state == review::State::Completed ? MF_CHECKED : 0), M_COMPLETED, L"Completed");
                    AppendMenuW(pm, MF_STRING | (t->state == review::State::Cancelled ? MF_CHECKED : 0), M_CANCELLED, L"Cancelled");
                    AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(pm, MF_STRING | (t->state == review::State::None ? MF_GRAYED : 0), M_CLEAR, L"Clear the review status");
                    const int cmd = popup(h, s->get(ID_REVIEW), pm);
                    static const review::State st[] = {review::State::Accepted, review::State::Rejected, review::State::Completed, review::State::Cancelled, review::State::None};
                    if (cmd >= M_ACCEPTED && cmd <= M_CLEAR) changed(*s, review::setState(*s->d, t->object, st[cmd - M_ACCEPTED], who(*s)), h);
                    return TRUE;
                }
                case ID_DELREPLY: {
                    if (!t || t->replies.empty()) return TRUE;
                    HMENU pm = CreatePopupMenu();
                    for (size_t i = 0; i < t->replies.size(); ++i) {
                        const auto& r = t->replies[i];
                        const std::wstring line = (r.author.empty() ? std::wstring(L"Reply") : r.author) + L": " + oneLine(r.text, 60);
                        AppendMenuW(pm, MF_STRING, M_DELETE_FIRST + static_cast<UINT>(i), line.c_str());
                    }
                    const int cmd = popup(h, s->get(ID_DELREPLY), pm);
                    if (cmd < M_DELETE_FIRST || cmd >= M_DELETE_FIRST + static_cast<int>(t->replies.size())) return TRUE;
                    const auto& r = t->replies[static_cast<size_t>(cmd - M_DELETE_FIRST)];
                    const std::wstring q = L"Delete this reply" + std::wstring(r.author.empty() ? L"" : L" by " + r.author) + L"? Replies to it are deleted too.\n\n" + oneLine(r.text, 200);
                    if (MessageBoxW(h, q.c_str(), L"Delete a reply", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) changed(*s, review::removeReply(*s->d, r.object), h);
                    return TRUE;
                }
                case ID_SUMMARY: {
                    HMENU pm = CreatePopupMenu();
                    const bool f = !s->filter->empty();
                    AppendMenuW(pm, MF_STRING, M_OPEN_SUMMARY, f ? L"Open the summary of the comments shown" : L"Open the review summary");
                    AppendMenuW(pm, MF_STRING, M_SAVE_SUMMARY, f ? L"Save the summary of the comments shown\u2026" : L"Save the review summary as a file\u2026");
                    const int cmd = popup(h, s->get(ID_SUMMARY), pm);
                    if (cmd == M_OPEN_SUMMARY || cmd == M_SAVE_SUMMARY) {
                        who(*s);
                        s->outcome = cmd == M_OPEN_SUMMARY ? Outcome::OpenSummary : Outcome::SaveSummary;
                        EndDialog(h, IDOK);
                    }
                    return TRUE;
                }
                case IDOK:   // Enter: in the reply box a new line, elsewhere the comment's page
                    if (GetFocus() == s->get(ID_REPLY)) return TRUE;
                    if (t && s->host->goToPage) s->host->goToPage(t->page);
                    return TRUE;
                case IDCANCEL:
                    who(*s);
                    EndDialog(h, IDCANCEL);
                    return TRUE;
            }
            break;
        }
    }
    return FALSE;
}

template <typename T> void put(std::vector<BYTE>& b, T v) {
    const BYTE* p = reinterpret_cast<const BYTE*>(&v);
    b.insert(b.end(), p, p + sizeof(T));
}

} // namespace

Outcome show(HWND parent, HINSTANCE inst, Document& d, const Host& host, review::Filter& filter, std::wstring& reviewer) {
    std::vector<BYTE> b;
    put<DWORD>(b, DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    put<DWORD>(b, 0); put<WORD>(b, 0);
    put<short>(b, 0); put<short>(b, 0); put<short>(b, 100); put<short>(b, 50);
    put<WORD>(b, 0); put<WORD>(b, 0);
    for (const wchar_t* p = L"Comments and review"; *p; ++p) put<WORD>(b, *p);
    put<WORD>(b, 0);
    put<WORD>(b, 9);
    for (const wchar_t* p = L"Segoe UI"; *p; ++p) put<WORD>(b, *p);
    put<WORD>(b, 0);
    State s;
    s.d = &d;
    s.host = &host;
    s.filter = &filter;
    s.reviewer = &reviewer;
    s.inst = inst;
    if (reviewer.empty()) reviewer = host.reviewer;
    DialogBoxIndirectParamW(inst, reinterpret_cast<LPCDLGTEMPLATEW>(b.data()), parent, proc, reinterpret_cast<LPARAM>(&s));
    return s.outcome;
}

} // namespace commentsdlg
