#pragma once
// Accessibility: checks a document against the usual rules for people who use screen readers, keyboards or magnifiers
// (as Acrobat's accessibility check and PDF/UA do), and puts right what can be put right without a person: title, language,
// title shown in the window, tab order, descriptions of links, tooltips of form fields.
#include <string>
#include <vector>
#include "document.hpp"

namespace a11y {

enum class Result { Passed, Failed, NeedsPerson };   // NeedsPerson: only a person can judge or do it (colour contrast, reading order)

struct Item {
    std::string id;            // "title", "lang", "tagged", ... (stable, for tests)
    std::wstring rule;         // what is checked, in words
    Result result = Result::Passed;
    std::wstring detail;       // what was found
    bool fixable = false;      // fix() can put it right
};

std::vector<Item> check(Document& d);

struct FixOptions {
    std::wstring titleText;              // empty: from the first large text on page 1, else the file name
    std::wstring language = L"en-US";    // a language tag
    bool title = true, lang = true, showTitle = true, tabOrder = true, linkText = true, fieldTips = true;
    // (the bools say which fixes to make)
};

// One undo step. Returns what was done, in words (empty: nothing needed doing).
std::vector<std::wstring> fix(Document& d, const FixOptions& o);

// A title suggested for the document: the largest text on its first page, else its file name.
std::wstring suggestedTitle(Document& d);

// A report in Markdown, for textpdf::build (Passed / Failed / Needs a person, with the details).
std::wstring report(const std::vector<Item>& items, const std::wstring& name);

// ---- PDF/UA (ISO 14289-1): the tags a screen reader follows, made from the pages and checked ----

// A part of a page as it is to be read out: what it is, and where it is on its page.
struct Tag {
    enum Kind { Heading = 0, Paragraph = 1, ListItem = 2, Table = 3, Figure = 4, Artifact = 5 };   // Artifact: decoration, not read
    Kind kind = Paragraph;
    int level = 1;                 // a heading's level, 1 to 6
    int page = 0;
    int id = 0;                    // its number in the plan's text (#id), from 1
    std::wstring text;             // what it says (a table: its first row), shown in the plan
    std::wstring alt;              // a figure's description (empty: none yet)
    bool headerRow = true;         // a table's first row holds its column headings
    double left = 0, bottom = 0, right = 0, top = 0;   // page points
    struct Box { double left, bottom, right, top; };
    std::vector<std::vector<Box>> cells;               // a table's cells, row by row
};

struct TagPlan {
    std::vector<Tag> tags;         // in reading order
    std::wstring title, language;
    bool tagged = false;           // the document has tags already (tagging replaces them)
};

// The parts of every page in reading order, as read from the pages: headings, paragraphs, list items, tables and
// figures. Figures keep the descriptions the document's tags already give them.
TagPlan planTags(Document& d);

// The plan as text to check and correct: "Title:", "Language:", then a line for each part, "#3 Heading 1: words".
// Moving a line moves the part in the reading order; the word before the colon says what the part is (Heading 1 to
// Heading 6, Paragraph, List item, Table, Table without headings, Figure, Decoration); a figure's description follows
// its colon.
std::wstring planText(const TagPlan& p);
// Reads an edited plan text back into `p`. A part whose line was taken out becomes decoration. False, with `problem`
// saying which line, when a line cannot be read.
bool readPlan(const std::wstring& text, TagPlan& p, std::wstring& problem);
// The kinds a plan line can name, for the people writing one.
const wchar_t* planKinds();

struct TagResult {
    int pages = 0, elements = 0, figures = 0, described = 0, annotations = 0;
    std::vector<std::wstring> notes;
};
// Tags the document after `p` (one undo step): every piece of every page marked as a part or as decoration, the
// structure tree in the plan's order, annotations and form fields in it, the title, the language and the PDF/UA
// identification in the metadata.
bool applyTags(Document& d, const TagPlan& p, TagResult& r, std::wstring& error);

// The PDF/UA check: the machine-checkable rules of ISO 14289-1 (the Matterhorn Protocol's), and what only a person can judge.
std::vector<Item> checkUA(Document& d);
// Whether nothing failed (what a person is to check aside).
bool meetsUA(const std::vector<Item>& items);
// The check as a report in Markdown, for textpdf::build.
std::wstring reportUA(const std::vector<Item>& items, const std::wstring& name);

} // namespace a11y
