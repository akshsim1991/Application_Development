#pragma once
// Export of a document's pages as pictures, plain text, Markdown, Word, PowerPoint slides, or Excel tables.
#include <string>
#include <vector>
#include "document.hpp"

namespace exporter {

enum class Format { Png, Jpeg, Text, Markdown, Word, ExcelXlsx, Csv, PowerPoint };

struct Result {
    bool ok = false;
    std::wstring error;        // user-facing reason when !ok
    int items = 0;             // pages, files or tables written
    std::wstring firstFile;    // first file written
};

// Text-based formats write one file at `path`. Picture formats write "<name>-<page>.<ext>" next to `path`.
Result run(Document& d, const std::vector<int>& pages, Format f, const std::wstring& path, int dpi);

// Pieces exposed for testing.
struct Cell { std::wstring text; };
struct Table { int page = 0; std::vector<std::vector<std::wstring>> rows; };
std::vector<Table> findTables(Document& d, const std::vector<int>& pages);

// ---- reading mode (phones and tablets): a page's text as blocks that reflow to any width ----
struct ReadingBlock {
    enum Kind { Heading = 0, Paragraph = 1, Bullet = 2, Table = 3, Figure = 4 } kind = Paragraph;
    int level = 0;                                    // a heading's level: 1 (largest) to 4
    bool bold = false;
    std::wstring text;                                // a heading, a paragraph or a bullet item (lines joined)
    std::vector<std::vector<std::wstring>> rows;      // a table's rows of cells
    double left = 0, bottom = 0, right = 0, top = 0;  // its place on the page (points); a figure is that part of the page
    struct Box { double left, bottom, right, top; };
    std::vector<std::vector<Box>> cells;              // a table's cells, as `rows`
};
// The size of the body text (points), from the first pages: what makes a line a heading.
double readingBodySize(Document& d);
// The page's headings, paragraphs, bullet items, tables and pictures, in reading order. Page numbers in the margins
// are left out, as are words drawn over a picture (they show in it). `body` from readingBodySize (0: from the page).
std::vector<ReadingBlock> readingPage(Document& d, int page, double body);

// A page's lines of text as PDFium reads them, with their words' places (page points) and the text's size: for the
// readers that look for labels and values (e-invoices).
struct TextLine {
    std::wstring text;
    struct Word { std::wstring text; double x0, x1; };
    std::vector<Word> words;
    double x0 = 0, x1 = 0, top = 0, bottom = 0, size = 0;
    bool bold = false;
};
std::vector<TextLine> textLines(Document& d, int page);

const wchar_t* extension(Format f);

// Writes a table (rows of cells) as an Excel file (.xlsx) or a CSV file that Excel opens.
bool writeRows(const std::vector<std::vector<std::wstring>>& rows, bool xlsx, const std::wstring& path, std::wstring& error);

} // namespace exporter
