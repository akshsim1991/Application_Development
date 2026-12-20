#pragma once
// A new name for an open document's file: names suggested from the document itself, and the rename on disk.
#include <string>
#include <vector>

class Document;

namespace filename {

// Names the file could have, best first, from the document itself: its first heading (the largest text near the top of
// page 1), its title (as the file says), and one of them with the document's date (a date written on page 1, else the
// day it was made) as YYYY-MM-DD. Cleaned for every system, without ".pdf", none the same as the file's name now.
std::vector<std::wstring> suggestions(Document& d);

// `name` made a name every system accepts: no \ / : * ? " < > | or control characters (each becomes a space, or a
// dash between two words or numbers), spaces run together, no dots or spaces at either end, not a device name Windows
// reserves (CON, NUL, COM1...: a "_" is added), at most 120 letters (cut at a word where it can be). A ".pdf" the user
// typed is taken off. Empty when nothing is left.
std::wstring clean(const std::wstring& name);

enum class Result { Ok, Same, Exists, Invalid, NoFile, Failed };

// Renames the file at `path` to `name` (cleaned; ".pdf" added) in the same folder, and gives the new path. A file of
// that name already there is never replaced (Exists), except the same file with its letters in another case
// ("report.pdf" to "Report.pdf"). Same when the name does not change.
Result renameFile(const std::wstring& path, const std::wstring& name, std::wstring& newPath);

} // namespace filename
