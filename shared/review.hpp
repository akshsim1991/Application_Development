#pragma once
// Comment threads and review: replies to a comment, its review status (Accepted, Rejected, Cancelled, Completed), and a
// review summary. Stored as the PDF standard has it, so other readers show them too: a reply is a note "in reply to"
// (/IRT) the comment, not drawn on the page; a status is a hidden note with /State and /StateModel /Review. A comment
// marked resolved has a hidden note with /State (Marked) and /StateModel (Marked) (Acrobat shows it as a tick); reopened,
// one with /State (Unmarked). The latest of each kind counts.
#include <string>
#include <vector>
#include "document.hpp"

namespace review {

enum class State { None, Accepted, Rejected, Cancelled, Completed };
const wchar_t* stateName(State s);

struct Reply {
    int object = -1;           // the reply's object number in the file
    std::wstring author, text, date;
};

struct Thread {
    int page = 0;
    int object = -1;           // the comment's object number in the file (stable until the next change)
    std::wstring kind;         // Note, Highlight, Text box, Stamp, Drawing ...
    std::wstring author, text, date;
    std::wstring quoted;       // the text under a highlight, underline or strike-out
    State state = State::None;
    std::wstring stateBy;      // who set the status
    bool resolved = false;
    std::wstring resolvedBy;   // who marked it resolved
    std::vector<Reply> replies;
};

// Which comments to show. Every part left empty (or All, or -1) lets every comment through.
struct Filter {
    enum class Status { All, Open, Resolved, Accepted, Rejected, Cancelled, Completed, NoStatus } status = Status::All;
    std::wstring author;       // the comment's or one of its replies' author (case ignored)
    std::wstring kind;         // Note, Highlight ... (as Thread::kind)
    int page = -1;             // 0-based
    std::wstring text;         // found in the comment, the text it marks, or a reply (case ignored)
    bool empty() const { return status == Status::All && author.empty() && kind.empty() && page < 0 && text.empty(); }
};
const wchar_t* statusName(Filter::Status s);   // "All", "Open", "Resolved" ... (for lists of choices)
constexpr int kStatusCount = 8;
bool matches(const Thread& t, const Filter& f);
std::vector<Thread> filtered(const std::vector<Thread>& all, const Filter& f);
// The names of everyone who wrote a comment or a reply, and the kinds of comment there are, each sorted, once.
std::vector<std::wstring> authors(const std::vector<Thread>& all);
std::vector<std::wstring> kinds(const std::vector<Thread>& all);
// "Open", "Resolved", "Accepted" ... as shown beside a comment: resolved wins over a review status.
std::wstring statusText(const Thread& t);

std::vector<Thread> threads(Document& d);
// One undo step each. `author`: the name shown with it.
bool reply(Document& d, int object, const std::wstring& author, const std::wstring& text);
bool setState(Document& d, int object, State s, const std::wstring& author);
bool setResolved(Document& d, int object, bool resolved, const std::wstring& author);
// Deletes a reply (by its object number), with the replies and statuses given to it.
bool removeReply(Document& d, int object);
// The review summary in Markdown (for textpdf::build or to save): counts, then every comment by page with its replies.
// With a filter, only the comments it lets through (the filter is named at the top).
std::wstring summary(Document& d, const Filter& f = {});

} // namespace review
