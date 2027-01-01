#pragma once
// Booklet and poster printing: the sheets to print, made as a new PDF from a document's pages (each app's Print window
// prints that PDF, or saves it).
//
// Booklet: two pages side by side on each side of a landscape sheet, in the order that gives a booklet when the
// printed stack is folded in the middle (and stapled). Blank pages fill it up to a multiple of four. Thick booklets
// can be made of several folded bundles (signatures) put one after the other.
//
// Poster: one page made larger over several sheets, each with a margin for the printer, a strip that overlaps the
// next sheet (to glue), cut marks and the sheet's row and column.
//
// Pages are placed as shown (cropped and turned), with their comments, drawings and filled form fields.
#include <array>
#include <string>
#include <vector>
#include "document.hpp"

namespace impose {

constexpr double kMm = 72.0 / 25.4;   // points in a millimetre

enum class Binding { Left, Right };   // Right: for right-to-left languages (the booklet opens the other way)

struct BookletOptions {
    std::vector<int> pages;            // 0-based, in reading order; empty: every page
    double paperW = 0, paperH = 0;     // the sheet (points, either way round); 0: the size of the first page
    Binding binding = Binding::Left;
    int sheetsPerBundle = 0;           // sheets folded together (a signature); 0: all in one
    double margin = 0;                 // points, around each page's half of the sheet
    bool turnBacks = false;            // for printers that flip on the long edge: the back sides turned upside down
};

// Which page goes where: per sheet {front left, front right, back left, back right}, indices into the pages (-1 blank).
std::vector<std::array<int, 4>> bookletOrder(int pages, int sheetsPerBundle, Binding binding);

// The booklet's sheets (front, back, front, back...), as PDF bytes. False with `error` when it cannot be made.
bool booklet(Document& src, const BookletOptions& o, std::vector<unsigned char>& out, std::wstring& error);

struct PosterOptions {
    int page = 0;                      // the page (0-based)
    double paperW = 0, paperH = 0;     // the paper (points, either way round); 0: A4
    double scale = 2;                  // the poster's size: times the page's size
    int across = 0;                    // when set: this many sheets wide instead (the scale follows)
    double margin = 10 * kMm;          // the part of each sheet left blank for the printer
    double overlap = 10 * kMm;         // the strip printed on both neighbouring sheets
    bool marks = true;                 // cut marks, overlap marks and the sheet's row and column
    int orientation = 0;               // 0 whichever needs fewer sheets, 1 portrait, 2 landscape
};

struct PosterPlan {
    int across = 0, down = 0;          // sheets
    double scale = 1;                  // of the page
    bool landscape = false;            // the paper turned
    double posterW = 0, posterH = 0;   // points
};

// How the poster comes out, for the Print window to show before it is made.
PosterPlan posterPlan(double pageW, double pageH, const PosterOptions& o);
bool poster(Document& src, const PosterOptions& o, std::vector<unsigned char>& out, std::wstring& error);

// The pages as they print, for a system print window (phones): comments, drawings and form fields made part of the
// pages, which other programs then draw the same way.
bool printCopy(Document& src, std::vector<unsigned char>& out, std::wstring& error);

// The paper most used where the device is set up: Letter in the US, Canada and Mexico, A4 elsewhere (points).
void localPaper(const std::string& country, double& w, double& h);

// The size and name of common papers (points, portrait).
struct Paper { const wchar_t* name; double w, h; };
const std::vector<Paper>& papers();

} // namespace impose
