#pragma once
// Type 3 fonts rebuilt as ordinary embedded fonts.
//
// A Type 3 font draws each letter with a little content stream. Chrome (Skia) writes text in such fonts when it cannot
// embed the font itself, and matplotlib writes its figures' text so. PDFium shows them, but writes no text in a Type 3 font
// when it writes a page again after an edit: every letter of such a page was lost, so every edit there was refused (B-150).
// When a letter's drawing is only filled outlines, the same outlines can be put in a CFF font program: the font becomes a
// Type 1 font (with the same encoding, widths and text) that PDFium writes like any other, and that looks the same.
#include <vector>

namespace type3font {

// Whether the file may hold Type 3 fonts: a quick look at its bytes, and into its compressed object streams.
bool mayHave(const std::vector<unsigned char>& pdf);

// Whether the file has one classic cross-reference table and nothing that hides objects from it (no object streams, no
// earlier updates, no encryption): then convert() can read it as it is. PDFium writes files so.
bool plainFile(const std::vector<unsigned char>& pdf);

// Rebuilds the Type 3 fonts of a plain file (see plainFile) whose letters are all filled outlines. `out` is `pdf` with an
// incremental update that replaces them; `converted` (when given) the number of fonts rebuilt. False when none was.
bool convert(const std::vector<unsigned char>& pdf, std::vector<unsigned char>& out, int* converted = nullptr);

} // namespace type3font
