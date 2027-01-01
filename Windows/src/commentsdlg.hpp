#pragma once
// The Comments window (Tools > Comments and review): every comment with its replies, filtered by status, author, kind,
// page or words; reply, reply to a reply, mark resolved or reopen, give a review status, delete a reply. Each change is
// made in the document at once (one undo step), so it is kept in the file when the document is saved.
#include <windows.h>
#include <functional>
#include <string>
#include "document.hpp"
#include "review.hpp"

namespace commentsdlg {

struct Host {
    std::function<void(int page)> goToPage;      // show a comment's page
    std::function<void()> changed;               // the document was changed (redraw, mark it edited)
    std::wstring reviewer;                       // the name offered for replies
};

enum class Outcome { Closed, OpenSummary, SaveSummary };

// Modal; `filter` comes back as last used (for the summary, and for the next time the window opens).
Outcome show(HWND parent, HINSTANCE inst, Document& d, const Host& host, review::Filter& filter, std::wstring& reviewer);

} // namespace commentsdlg
