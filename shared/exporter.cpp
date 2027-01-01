#include "exporter.hpp"
#include "image.hpp"
#include "platform.hpp"
#include "slides.hpp"
#include "zipwrite.hpp"
#include <algorithm>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <cmath>
#include <cstdint>
#include <map>

namespace exporter {
namespace {

// ---------- helpers ----------

std::string utf8(const std::wstring& w) { return platform::utf8(w); }

std::string xmlEscape(const std::wstring& w) {
    std::wstring o;
    for (wchar_t c : w) {
        if (c < 0x20 && c != L'\t' && c != L'\n' && c != L'\r') continue;   // not allowed in XML
        if (c == 0xFFFE || c == 0xFFFF) continue;
        switch (c) {
            case L'&': o += L"&amp;"; break;
            case L'<': o += L"&lt;"; break;
            case L'>': o += L"&gt;"; break;
            case L'"': o += L"&quot;"; break;
            default: o += c;
        }
    }
    return utf8(o);
}

bool writeFileBytes(const std::wstring& path, const std::string& data, std::wstring& err) {
    // The same safe write used for saving: a temp file, then put in place.
    switch (Document::writeFile(path, std::vector<unsigned char>(data.begin(), data.end()))) {
        case SaveResult::Ok: return true;
        case SaveResult::DiskFull: err = L"The disk is full. Free some space and try again."; return false;
        default: err = L"The file could not be saved. The folder may be read-only, or the file may be open in Word or Excel."; return false;
    }
}

// ---------- page text layout ----------

struct Word { std::wstring text; double x0, x1; };

struct Line {
    std::wstring text;
    std::vector<Word> words;
    double x0 = 0, x1 = 0, top = 0, bottom = 0, size = 0;
    bool bold = false;
};

// Rebuilds the lines of a page (reading order as PDFium reports it) with positions and fonts.
std::vector<Line> pageLines(Document& d, int page) {
    std::vector<Line> lines;
    FPDF_TEXTPAGE tp = d.text(page);
    if (!tp) return lines;
    const auto& api = pdfium::api();
    const int n = api.FPDFText_CountChars(tp);
    Line cur;
    Word word;
    bool inWord = false;
    double sizeSum = 0; int sizeN = 0, boldN = 0;
    auto endWord = [&] {
        if (inWord) { cur.words.push_back(word); inWord = false; word = {}; }
    };
    auto endLine = [&] {
        endWord();
        if (!cur.words.empty()) {
            cur.size = sizeN ? sizeSum / sizeN : 0;
            cur.bold = sizeN && boldN * 2 > sizeN;
            while (!cur.text.empty() && cur.text.back() == L' ') cur.text.pop_back();
            lines.push_back(cur);
        }
        cur = {}; sizeSum = 0; sizeN = 0; boldN = 0;
    };
    for (int i = 0; i < n; ++i) {
        unsigned u = api.FPDFText_GetUnicode(tp, i);
        if (u == '\r' || u == '\n') { endLine(); continue; }
        if (u == 0xFFFE || u == 0) continue;
        if (u == 2) continue;   // PDFium's mark for a hyphen that breaks a word at a line end: the word is joined
        wchar_t ch = static_cast<wchar_t>(u);
        if (u > 0xFFFF) continue;
        double l, r, b, t;
        if (!api.FPDFText_GetCharBox(tp, i, &l, &r, &b, &t)) continue;
        const bool space = ch == L' ' || ch == 0xA0 || ch == L'\t';
        if (cur.words.empty() && !inWord) { cur.x0 = l; cur.top = t; cur.bottom = b; }
        if (!space) {
            if (!inWord) { word.x0 = l; inWord = true; }
            word.text += ch;
            word.x1 = r;
            cur.x1 = std::max(cur.x1, r);
            cur.top = std::max(cur.top, t); cur.bottom = std::min(cur.bottom, b);
            double fs = api.FPDFText_GetFontSize(tp, i);
            if (fs > 0) { sizeSum += fs; ++sizeN; if (api.FPDFText_GetFontWeight(tp, i) >= 600) ++boldN; }
            cur.text += ch;
        } else {
            endWord();
            if (!cur.text.empty() && cur.text.back() != L' ') cur.text += L' ';
        }
    }
    endLine();
    return lines;
}

double bodySize(const std::vector<Line>& lines) {
    std::map<int, int> hist;   // size in half points -> character count
    for (const Line& l : lines) hist[static_cast<int>(std::lround(l.size * 2))] += static_cast<int>(l.text.size());
    int best = 0, bestN = -1;
    for (auto& kv : hist) if (kv.second > bestN) { best = kv.first; bestN = kv.second; }
    return best / 2.0;
}

int headingLevel(const Line& l, double body) {
    if (body <= 0 || l.text.size() > 120) return 0;
    const double ratio = l.size / body;
    if (ratio >= 1.7) return 1;
    if (ratio >= 1.35) return 2;
    if (ratio >= 1.12) return 3;
    if (l.bold && l.text.size() < 70 && ratio >= 0.95 && l.text.back() != L'.') return 4;
    return 0;
}

bool isBullet(const std::wstring& t, std::wstring& rest) {
    // (Word and LibreOffice write their bullets in the Symbol and Wingdings fonts, as private-use characters)
    static const wchar_t marks[] = {L'•', L'-', L'*', L'●', L'▪', 0x25E6, 0x2023, 0x2013, 0x25A0, 0x25AA, 0x2043, 0x27A2,
                                    0xF0B7, 0xF0A7, 0xF076, 0xF0D8, 0xF0FC, 0xF0A8, 0xF06E, 0xF0E0, 0xF0A2, 0};
    const bool mark = t.size() > 2 && std::wcschr(marks, t[0]) != nullptr;
    if (mark && (t[1] == L' ' || t[1] == L'\t' || t[1] == 0xA0)) {
        size_t i = 1;
        while (i < t.size() && (t[i] == L' ' || t[i] == L'\t' || t[i] == 0xA0)) ++i;
        if (i < t.size()) { rest = t.substr(i); return true; }
    }
    size_t i = 0;
    while (i < t.size() && iswdigit(t[i])) ++i;
    if (i > 0 && i < 4 && i + 1 < t.size() && (t[i] == L'.' || t[i] == L')') && t[i + 1] == L' ') return false;   // numbered: keep the number
    return false;
}

// ---------- table detection ----------

// A line is "table-like" when its words fall into at least two clearly separated groups.
std::vector<Word> cellsOf(const Line& l, double gapMin) {
    std::vector<Word> cells;
    for (const Word& w : l.words) {
        if (!cells.empty() && w.x0 - cells.back().x1 < gapMin) {
            cells.back().text += L' ' + w.text;
            cells.back().x1 = w.x1;
        } else cells.push_back(w);
    }
    return cells;
}

struct Block {
    bool table = false;
    std::vector<Line> lines;                         // paragraph lines
    std::vector<std::vector<std::wstring>> rows;     // table rows
    double x0 = 0, x1 = 0, top = 0, bottom = 0;      // a table's place on the page
    struct CellBox { double x0, x1, top, bottom; };
    std::vector<std::vector<CellBox>> cells;         // where each cell of `rows` is
};

std::vector<Block> blocksOf(const std::vector<Line>& lines, bool wantTables, double body);

std::vector<Block> pageBlocks(Document& d, int page, bool wantTables) {
    std::vector<Line> lines = pageLines(d, page);
    if (lines.empty()) return {};
    return blocksOf(lines, wantTables, bodySize(lines));
}

std::vector<Block> blocksOf(const std::vector<Line>& lines, bool wantTables, double body) {
    std::vector<Block> blocks;
    if (lines.empty()) return blocks;
    const double gapMin = std::max(body, 6.0) * 1.6;   // a gap wider than this splits cells

    size_t i = 0;
    while (i < lines.size()) {
        if (wantTables) {
            std::vector<Word> first = cellsOf(lines[i], gapMin);
            if (first.size() >= 2) {
                // Collect following lines whose cells line up with the first line's columns.
                std::vector<std::vector<Word>> rows{first};
                size_t j = i + 1;
                while (j < lines.size()) {
                    std::vector<Word> c = cellsOf(lines[j], gapMin);
                    if (c.size() < 2) break;
                    // each cell must start near a column start of the first row (or the row has the same count)
                    bool aligned = c.size() == first.size();
                    if (aligned)
                        for (size_t k = 0; k < c.size(); ++k)
                            if (std::fabs(c[k].x0 - first[k].x0) > body * 2.5 && std::fabs(c[k].x1 - first[k].x1) > body * 2.5) aligned = false;
                    if (!aligned) break;
                    rows.push_back(std::move(c));
                    ++j;
                }
                if (rows.size() >= 2) {
                    Block b; b.table = true;
                    b.x0 = lines[i].x0; b.x1 = lines[i].x1; b.top = lines[i].top; b.bottom = lines[j - 1].bottom;
                    for (size_t k = i; k < j; ++k) { b.x0 = std::min(b.x0, lines[k].x0); b.x1 = std::max(b.x1, lines[k].x1); }
                    for (size_t r = 0; r < rows.size(); ++r) {
                        std::vector<std::wstring> row;
                        std::vector<Block::CellBox> boxes;
                        for (auto& c : rows[r]) { row.push_back(c.text); boxes.push_back({c.x0, c.x1, lines[i + r].top, lines[i + r].bottom}); }
                        b.rows.push_back(std::move(row));
                        b.cells.push_back(std::move(boxes));
                    }
                    blocks.push_back(std::move(b));
                    i = j;
                    continue;
                }
            }
        }
        if (blocks.empty() || blocks.back().table) blocks.push_back(Block{});
        blocks.back().lines.push_back(lines[i]);
        ++i;
    }
    return blocks;
}

// Paragraph assembly: lines belong together unless there is a heading, bullet, or a vertical gap.
struct Para {
    int heading = 0; bool bullet = false; std::wstring text; bool bold = false;
    double x0 = 0, x1 = 0, top = 0, bottom = 0;   // its place on the page
};

std::vector<Para> paragraphs(const std::vector<Line>& lines, double body) {
    std::vector<Para> out;
    const Line* prev = nullptr;
    for (const Line& l : lines) {
        std::wstring rest;
        int h = headingLevel(l, body);
        bool bullet = h == 0 && isBullet(l.text, rest);
        bool newPara = true;
        if (prev && h == 0 && !bullet && !out.empty() && out.back().heading == 0 && !out.back().bullet) {
            const double lineH = std::max(prev->top - prev->bottom, 1.0);
            const double gap = prev->bottom - l.top;          // positive when there is white space between lines
            const double size = std::max(prev->size, l.size);
            if (size > 0) {
                // by the distance from one line's top to the next (a line without descenders has no bottom to go by)
                const double step = prev->top - l.top;
                newPara = step > size * 1.65 || step < -size * 0.5   // a wider gap; or back up the page: the next column
                          || std::fabs(l.size - prev->size) > 0.6;
            } else newPara = gap > lineH * 0.7 || std::fabs(l.size - prev->size) > 0.6;
        } else if (prev && h == 0 && !bullet && !out.empty() && out.back().bullet) {
            // wrapped continuation of a bullet item (indented relative to the bullet text)
            const double gap = prev->bottom - l.top;
            newPara = gap > std::max(prev->top - prev->bottom, 1.0) * 0.7;
        }
        if (newPara) {
            Para p;
            p.heading = h; p.bullet = bullet; p.text = bullet ? rest : l.text; p.bold = l.bold;
            p.x0 = l.x0; p.x1 = l.x1; p.top = l.top; p.bottom = l.bottom;
            out.push_back(std::move(p));
        } else {
            Para& b = out.back();
            b.x0 = std::min(b.x0, l.x0); b.x1 = std::max(b.x1, l.x1); b.bottom = std::min(b.bottom, l.bottom);
            if (!out.back().text.empty() && out.back().text.back() == L'-' ) out.back().text.pop_back();   // hyphenated line break
            else out.back().text += L' ';
            out.back().text += l.text;
        }
        prev = &l;
    }
    return out;
}

// ---------- writers ----------

std::wstring escapeMd(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'*' || c == L'_' || c == L'`' || c == L'|' || c == L'#') o += L'\\';
        o += c;
    }
    return o;
}

std::string writeText(Document& d, const std::vector<int>& pages) {
    std::wstring all;
    for (size_t k = 0; k < pages.size(); ++k) {
        std::vector<Line> lines = pageLines(d, pages[k]);
        for (const Line& l : lines) all += l.text + L"\r\n";
        if (k + 1 < pages.size()) all += L"\r\n";
    }
    return std::string("\xEF\xBB\xBF") + utf8(all);
}

std::string writeMarkdown(Document& d, const std::vector<int>& pages) {
    std::wstring all;
    for (size_t k = 0; k < pages.size(); ++k) {
        std::vector<Block> blocks = pageBlocks(d, pages[k], true);
        for (const Block& b : blocks) {
            if (b.table) {
                for (size_t r = 0; r < b.rows.size(); ++r) {
                    all += L"|";
                    for (auto& c : b.rows[r]) all += L" " + escapeMd(c) + L" |";
                    all += L"\r\n";
                    if (r == 0) { all += L"|"; for (size_t c = 0; c < b.rows[0].size(); ++c) all += L" --- |"; all += L"\r\n"; }
                }
                all += L"\r\n";
            } else {
                auto lines = b.lines;
                for (const Para& p : paragraphs(lines, bodySize(lines))) {
                    if (p.heading > 0) all += std::wstring(static_cast<size_t>(std::min(p.heading, 4)), L'#') + L" " + escapeMd(p.text) + L"\r\n\r\n";
                    else if (p.bullet) all += L"- " + escapeMd(p.text) + L"\r\n";
                    else all += escapeMd(p.text) + L"\r\n\r\n";
                }
                if (!all.empty() && all.substr(all.size() - 2) != L"\r\n\r\n") all += L"\r\n";
            }
        }
        if (k + 1 < pages.size()) all += L"---\r\n\r\n";
    }
    return std::string("\xEF\xBB\xBF") + utf8(all);
}

std::string run(const std::wstring& t, bool bold, bool italic = false) {
    std::string r = "<w:r>";
    if (bold || italic) r += std::string("<w:rPr>") + (bold ? "<w:b/>" : "") + (italic ? "<w:i/>" : "") + "</w:rPr>";
    r += "<w:t xml:space=\"preserve\">" + xmlEscape(t) + "</w:t></w:r>";
    return r;
}

std::string writeDocx(Document& d, const std::vector<int>& pages) {
    std::string body;
    for (size_t k = 0; k < pages.size(); ++k) {
        for (const Block& b : pageBlocks(d, pages[k], true)) {
            if (b.table) {
                body += "<w:tbl><w:tblPr><w:tblStyle w:val=\"TableGrid\"/><w:tblW w:w=\"0\" w:type=\"auto\"/></w:tblPr><w:tblGrid>";
                for (size_t c = 0; c < b.rows[0].size(); ++c) body += "<w:gridCol/>";
                body += "</w:tblGrid>";
                for (auto& row : b.rows) {
                    body += "<w:tr>";
                    for (auto& cell : row) body += "<w:tc><w:p>" + run(cell, false) + "</w:p></w:tc>";
                    body += "</w:tr>";
                }
                body += "</w:tbl><w:p/>";
            } else {
                for (const Para& p : paragraphs(b.lines, bodySize(b.lines))) {
                    body += "<w:p>";
                    if (p.heading > 0) body += "<w:pPr><w:pStyle w:val=\"Heading" + std::to_string(std::min(p.heading, 3)) + "\"/></w:pPr>" + run(p.text, false);
                    else if (p.bullet) body += "<w:pPr><w:pStyle w:val=\"ListParagraph\"/><w:numPr><w:ilvl w:val=\"0\"/><w:numId w:val=\"1\"/></w:numPr></w:pPr>" + run(p.text, false);
                    else body += run(p.text, p.bold);
                    body += "</w:p>";
                }
            }
        }
        if (k + 1 < pages.size()) body += "<w:p><w:r><w:br w:type=\"page\"/></w:r></w:p>";
    }
    const std::string ns = "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"";
    zipwrite::Zip z;
    z.add("[Content_Types].xml",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
          "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
          "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
          "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
          "<Override PartName=\"/word/numbering.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml\"/></Types>");
    z.add("_rels/.rels",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
          "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>");
    z.add("word/_rels/document.xml.rels",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
          "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
          "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering\" Target=\"numbering.xml\"/></Relationships>");
    z.add("word/document.xml", "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><w:document " + ns + "><w:body>" + body +
          "<w:sectPr><w:pgSz w:w=\"11906\" w:h=\"16838\"/><w:pgMar w:top=\"1134\" w:right=\"1134\" w:bottom=\"1134\" w:left=\"1134\"/></w:sectPr></w:body></w:document>");
    z.add("word/styles.xml",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><w:styles " + ns + ">"
          "<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Calibri\" w:hAnsi=\"Calibri\"/><w:sz w:val=\"22\"/></w:rPr></w:rPrDefault>"
          "<w:pPrDefault><w:pPr><w:spacing w:after=\"120\" w:line=\"264\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>"
          "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/></w:style>"
          "<w:style w:type=\"paragraph\" w:styleId=\"Heading1\"><w:name w:val=\"heading 1\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:pPr><w:keepNext/><w:spacing w:before=\"360\" w:after=\"120\"/><w:outlineLvl w:val=\"0\"/></w:pPr><w:rPr><w:b/><w:sz w:val=\"40\"/></w:rPr></w:style>"
          "<w:style w:type=\"paragraph\" w:styleId=\"Heading2\"><w:name w:val=\"heading 2\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:pPr><w:keepNext/><w:spacing w:before=\"280\" w:after=\"100\"/><w:outlineLvl w:val=\"1\"/></w:pPr><w:rPr><w:b/><w:sz w:val=\"32\"/></w:rPr></w:style>"
          "<w:style w:type=\"paragraph\" w:styleId=\"Heading3\"><w:name w:val=\"heading 3\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/><w:pPr><w:keepNext/><w:spacing w:before=\"200\" w:after=\"80\"/><w:outlineLvl w:val=\"2\"/></w:pPr><w:rPr><w:b/><w:sz w:val=\"26\"/></w:rPr></w:style>"
          "<w:style w:type=\"paragraph\" w:styleId=\"ListParagraph\"><w:name w:val=\"List Paragraph\"/><w:basedOn w:val=\"Normal\"/><w:pPr><w:ind w:left=\"720\"/></w:pPr></w:style>"
          "<w:style w:type=\"table\" w:styleId=\"TableGrid\"><w:name w:val=\"Table Grid\"/><w:tblPr><w:tblBorders>"
          "<w:top w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"808080\"/><w:left w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"808080\"/>"
          "<w:bottom w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"808080\"/><w:right w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"808080\"/>"
          "<w:insideH w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"808080\"/><w:insideV w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"808080\"/>"
          "</w:tblBorders><w:tblCellMar><w:left w:w=\"80\" w:type=\"dxa\"/><w:right w:w=\"80\" w:type=\"dxa\"/></w:tblCellMar></w:tblPr></w:style></w:styles>");
    z.add("word/numbering.xml",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><w:numbering " + ns + ">"
          "<w:abstractNum w:abstractNumId=\"0\"><w:lvl w:ilvl=\"0\"><w:start w:val=\"1\"/><w:numFmt w:val=\"bullet\"/><w:lvlText w:val=\"\xE2\x80\xA2\"/><w:lvlJc w:val=\"left\"/>"
          "<w:pPr><w:ind w:left=\"720\" w:hanging=\"360\"/></w:pPr></w:lvl></w:abstractNum><w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num></w:numbering>");
    return z.finish();
}

bool isNumber(const std::wstring& s, double& v) {
    std::wstring t;
    for (wchar_t c : s) if (c != L',' && c != L' ' && c != 0xA0) t += c;
    if (t.empty()) return false;
    wchar_t* end = nullptr;
    v = wcstod(t.c_str(), &end);
    return end && *end == 0;
}

std::string colName(int c) {
    std::string s;
    for (c++; c > 0; c = (c - 1) / 26) s.insert(s.begin(), static_cast<char>('A' + (c - 1) % 26));
    return s;
}

std::string writeXlsx(const std::vector<Table>& tables) {
    zipwrite::Zip z;
    std::string wbSheets, wbRels, ct;
    for (size_t t = 0; t < tables.size(); ++t) {
        std::string rows;
        for (size_t r = 0; r < tables[t].rows.size(); ++r) {
            rows += "<row r=\"" + std::to_string(r + 1) + "\">";
            for (size_t c = 0; c < tables[t].rows[r].size(); ++c) {
                const std::wstring& txt = tables[t].rows[r][c];
                const std::string ref = colName(static_cast<int>(c)) + std::to_string(r + 1);
                double v;
                if (isNumber(txt, v) && std::isfinite(v)) {
                    char b[64]; snprintf(b, sizeof b, "%.15g", v);
                    rows += "<c r=\"" + ref + "\"><v>" + b + "</v></c>";
                } else rows += "<c r=\"" + ref + "\" t=\"inlineStr\"><is><t xml:space=\"preserve\">" + xmlEscape(txt) + "</t></is></c>";
            }
            rows += "</row>";
        }
        const std::string n = std::to_string(t + 1);
        z.add("xl/worksheets/sheet" + n + ".xml",
              "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>" + rows + "</sheetData></worksheet>");
        wbSheets += "<sheet name=\"Table " + n + " (page " + std::to_string(tables[t].page + 1) + ")\" sheetId=\"" + n + "\" r:id=\"rId" + n + "\"/>";
        wbRels += "<Relationship Id=\"rId" + n + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet" + n + ".xml\"/>";
        ct += "<Override PartName=\"/xl/worksheets/sheet" + n + ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>";
    }
    z.add("[Content_Types].xml",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
          "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
          "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>" + ct + "</Types>");
    z.add("_rels/.rels",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
          "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>");
    z.add("xl/workbook.xml",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
          "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets>" + wbSheets + "</sheets></workbook>");
    z.add("xl/_rels/workbook.xml.rels",
          "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">" + wbRels + "</Relationships>");
    return z.finish();
}

std::wstring csvCell(const std::wstring& s) {
    bool q = false;
    for (wchar_t c : s) if (c == L',' || c == L'"' || c == L'\n' || c == L'\r' || c == L';') q = true;
    if (!q) return s;
    std::wstring o = L"\"";
    for (wchar_t c : s) { if (c == L'"') o += L"\"\""; else o += c; }
    return o + L"\"";
}

std::string writeCsv(const std::vector<Table>& tables) {
    std::wstring all;
    for (size_t t = 0; t < tables.size(); ++t) {
        for (auto& row : tables[t].rows) {
            for (size_t c = 0; c < row.size(); ++c) { if (c) all += L","; all += csvCell(row[c]); }
            all += L"\r\n";
        }
        if (t + 1 < tables.size()) all += L"\r\n";
    }
    return std::string("\xEF\xBB\xBF") + utf8(all);
}

} // namespace

// ---------- reading mode: a page's text as blocks that reflow to any width ----------

double readingBodySize(Document& d) {
    std::vector<Line> all;
    for (int p = 0; p < d.pageCount() && p < 12; ++p) {   // the first pages are enough to know the body text's size
        std::vector<Line> l = pageLines(d, p);
        all.insert(all.end(), l.begin(), l.end());
    }
    return bodySize(all);
}

namespace {

// A page number or "Page 3 of 10" alone on a line at the top or bottom of the page (not part of the reading).
bool pageNumberLine(const std::wstring& t) {
    std::wstring s;
    for (wchar_t c : t) if (c != L' ' && c != L'-' && c != 0x2013 && c != 0x2014) s += static_cast<wchar_t>(towlower(c));
    if (s.empty() || s.size() > 16) return false;
    if (s.rfind(L"page", 0) == 0) s = s.substr(4);
    size_t i = 0;
    while (i < s.size() && iswdigit(s[i])) ++i;
    if (i == 0) {   // roman numerals (the front matter)
        while (i < s.size() && wcschr(L"ivxlc", s[i])) ++i;
        return i == s.size() && i <= 6;
    }
    if (i == s.size()) return true;
    std::wstring rest = s.substr(i);
    if (rest.rfind(L"of", 0) == 0) rest = rest.substr(2);
    else if (rest[0] == L'/') rest = rest.substr(1);
    else return false;
    return !rest.empty() && std::all_of(rest.begin(), rest.end(), [](wchar_t c) { return iswdigit(c) != 0; });
}

struct Area { double l, b, r, t; };

bool inside(const Area& a, double x, double y) { return x >= a.l && x <= a.r && y >= a.b && y <= a.t; }

// Whether a form (or anything in it) holds a picture.
bool holdsPicture(FPDF_PAGEOBJECT o, int depth = 0) {
    const auto& api = pdfium::api();
    const int type = api.FPDFPageObj_GetType(o);
    if (type == FPDF_PAGEOBJ_IMAGE) return true;
    if (type != FPDF_PAGEOBJ_FORM || depth > 4) return false;
    for (int i = 0; i < api.FPDFFormObj_CountObjects(o); ++i)
        if (FPDF_PAGEOBJECT k = api.FPDFFormObj_GetObject(o, static_cast<unsigned long>(i)); k && holdsPicture(k, depth + 1)) return true;
    return false;
}

} // namespace

std::vector<ReadingBlock> readingPage(Document& d, int page, double body) {
    std::vector<ReadingBlock> out;
    if (page < 0 || page >= d.pageCount()) return out;
    FPDF_PAGE pg = d.page(page);
    if (!pg) return out;
    const auto& api = pdfium::api();
    float cl = 0, cb = 0, cr = 0, ct = 0;
    if (!api.FPDFPage_GetCropBox(pg, &cl, &cb, &cr, &ct)) { cl = 0; cb = 0; cr = d.pageSize(page).w; ct = api.FPDF_GetPageHeightF(pg); }
    if (cr < cl) std::swap(cl, cr);
    if (ct < cb) std::swap(cb, ct);
    const double pw = std::max(1.0, static_cast<double>(cr - cl)), ph = std::max(1.0, static_cast<double>(ct - cb));
    std::vector<Line> lines = pageLines(d, page);
    if (body <= 0) body = bodySize(lines);

    // pictures: big enough to read, the ones that touch or overlap made one
    std::vector<Area> figs;
    for (int i = 0; i < api.FPDFPage_CountObjects(pg); ++i) {
        FPDF_PAGEOBJECT o = api.FPDFPage_GetObject(pg, i);
        if (!o || !holdsPicture(o)) continue;
        float l, b, r, t;
        if (!api.FPDFPageObj_GetBounds(o, &l, &b, &r, &t)) continue;
        Area a{std::max<double>(l, cl), std::max<double>(b, cb), std::min<double>(r, cr), std::min<double>(t, ct)};
        const double w = a.r - a.l, h = a.t - a.b;
        if (w < 24 || h < 24 || w * h < pw * ph * 0.01) continue;              // bullets, icons, rules
        if (!lines.empty() && w * h > pw * ph * 0.7) continue;                // a page's background, or a scan under its text
        figs.push_back(a);
    }
    for (bool merged = true; merged;) {
        merged = false;
        for (size_t i = 0; i < figs.size() && !merged; ++i)
            for (size_t j = i + 1; j < figs.size() && !merged; ++j) {
                const Area &a = figs[i], &b = figs[j];
                if (a.l - 4 <= b.r && b.l - 4 <= a.r && a.b - 4 <= b.t && b.b - 4 <= a.t) {
                    figs[i] = {std::min(a.l, b.l), std::min(a.b, b.b), std::max(a.r, b.r), std::max(a.t, b.t)};
                    figs.erase(figs.begin() + static_cast<long>(j));
                    merged = true;
                }
            }
    }

    // the text: without page numbers in the margins, nor the words drawn over a picture (they are in it)
    std::vector<Line> kept;
    for (const Line& l : lines) {
        const double cy = (l.top + l.bottom) / 2, cx = (l.x0 + l.x1) / 2;
        const bool margin = cy > ct - ph * 0.08 || cy < cb + ph * 0.08;
        if (margin && pageNumberLine(l.text)) continue;
        if (cy > ct - ph * 0.06 && body > 0 && l.size < body * 0.95 && l.text.size() < 80) continue;   // a running head in small type
        if (std::any_of(figs.begin(), figs.end(), [&](const Area& a) { return inside(a, cx, cy); })) continue;
        kept.push_back(l);
    }
    for (const Block& b : blocksOf(kept, true, body)) {
        if (b.table) {
            ReadingBlock r;
            r.kind = ReadingBlock::Table;
            r.rows = b.rows;
            for (const auto& row : b.cells) {
                r.cells.emplace_back();
                for (const auto& c : row) r.cells.back().push_back({c.x0, c.bottom, c.x1, c.top});
            }
            r.left = b.x0; r.right = b.x1; r.top = b.top; r.bottom = b.bottom;
            out.push_back(std::move(r));
            continue;
        }
        for (const Para& p : paragraphs(b.lines, body)) {
            ReadingBlock r;
            r.kind = p.heading ? ReadingBlock::Heading : p.bullet ? ReadingBlock::Bullet : ReadingBlock::Paragraph;
            r.level = p.heading;
            r.bold = p.bold;
            r.text = p.text;
            r.left = p.x0; r.right = p.x1; r.top = p.top; r.bottom = p.bottom;
            out.push_back(std::move(r));
        }
    }
    // each picture before the first text that starts below its top
    std::sort(figs.begin(), figs.end(), [](const Area& a, const Area& b) { return a.t > b.t; });
    for (const Area& a : figs) {
        ReadingBlock r;
        r.kind = ReadingBlock::Figure;
        r.left = a.l; r.bottom = a.b; r.right = a.r; r.top = a.t;
        auto at = std::find_if(out.begin(), out.end(), [&](const ReadingBlock& x) { return x.kind != ReadingBlock::Figure && x.top < a.t - 2; });
        // (after any picture already put there, so that pictures keep their order)
        while (at != out.end() && at != out.begin() && (at - 1)->kind == ReadingBlock::Figure && (at - 1)->top >= a.t) ++at;
        out.insert(at, std::move(r));
    }
    return out;
}

const wchar_t* extension(Format f) {
    switch (f) {
        case Format::Png: return L"png"; case Format::Jpeg: return L"jpg"; case Format::Text: return L"txt";
        case Format::Markdown: return L"md"; case Format::Word: return L"docx"; case Format::ExcelXlsx: return L"xlsx";
        case Format::PowerPoint: return L"pptx"; default: return L"csv";
    }
}

std::vector<Table> findTables(Document& d, const std::vector<int>& pages) {
    std::vector<Table> out;
    for (int p : pages)
        for (const Block& b : pageBlocks(d, p, true))
            if (b.table) { Table t; t.page = p; t.rows = b.rows; out.push_back(std::move(t)); }
    return out;
}

Result run(Document& d, const std::vector<int>& pages, Format f, const std::wstring& path, int dpi) {
    Result res;
    if (pages.empty()) { res.error = L"There are no pages to export."; return res; }

    if (f == Format::Png || f == Format::Jpeg) {
        std::wstring base = path;
        const size_t dot = base.find_last_of(L'.'), slash = base.find_last_of(L"\\/");
        if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash)) base.resize(dot);   // (a name with no folder too)
        const auto& api = pdfium::api();
        for (int p : pages) {
            const PageSize& ps = d.pageSize(p);
            int w = std::max(1, static_cast<int>(std::lround(ps.w * dpi / 72.0)));
            int h = std::max(1, static_cast<int>(std::lround(ps.h * dpi / 72.0)));
            if (1LL * w * h > 120000000LL) { res.error = L"Page " + std::to_wstring(p + 1) + L" could not be made into a picture. Try a lower resolution."; break; }
            std::vector<unsigned char> px(static_cast<size_t>(w) * h * 4);
            FPDF_PAGE pg = d.page(p);
            FPDF_BITMAP fb = api.FPDFBitmap_CreateEx(w, h, FPDFBitmap_BGRx, px.data(), w * 4);
            if (!pg || !fb) { res.error = L"Page " + std::to_wstring(p + 1) + L" could not be rendered."; break; }
            api.FPDFBitmap_FillRect(fb, 0, 0, w, h, 0xFFFFFFFF);
            d.renderOutput(p, fb, 0, 0, w, h);
            api.FPDFBitmap_Destroy(fb);
            std::wstring file = base + L"-" + std::to_wstring(p + 1) + L"." + extension(f);
            if (!image::save(px.data(), w, h, w * 4, f == Format::Png ? image::Format::Png : image::Format::Jpeg, 90, false, file)) {
                res.error = L"The picture \"" + file.substr(file.find_last_of(L"\\/") + 1) + L"\" could not be saved. The folder may be read-only, or the disk may be full.";
                break;
            }
            if (res.items == 0) res.firstFile = file;
            ++res.items;
        }
        res.ok = res.error.empty() && res.items > 0;
        return res;
    }

    std::string data;
    if (f == Format::PowerPoint) {   // slides: text boxes, pictures and the rest of each page (scans too)
        slides::Result sr;
        data = slides::write(d, pages, sr);
        if (data.empty()) { res.error = sr.error.empty() ? L"The slides could not be made." : sr.error; return res; }
        res.items = sr.slides;
    } else if (f == Format::Text || f == Format::Markdown || f == Format::Word) {
        bool any = false;
        for (int p : pages) if (d.charCount(p) > 0) { any = true; break; }
        if (!any) {
            res.error = L"No text was found on these pages. If they are scanned, they are pictures without text, so there is nothing to export as text.";
            return res;
        }
        data = f == Format::Text ? writeText(d, pages) : f == Format::Markdown ? writeMarkdown(d, pages) : writeDocx(d, pages);
        res.items = static_cast<int>(pages.size());
    } else {
        std::vector<Table> tables = findTables(d, pages);
        if (tables.empty()) {
            res.error = L"No tables were found on these pages. Tables are found where text lines up in rows and columns.";
            return res;
        }
        data = f == Format::ExcelXlsx ? writeXlsx(tables) : writeCsv(tables);
        res.items = static_cast<int>(tables.size());
    }
    if (!writeFileBytes(path, data, res.error)) return res;
    res.firstFile = path;
    res.ok = true;
    return res;
}

bool writeRows(const std::vector<std::vector<std::wstring>>& rows, bool xlsx, const std::wstring& path, std::wstring& error) {
    Table t;
    t.rows = rows;
    std::string data = xlsx ? writeXlsx({t}) : writeCsv({t});
    return writeFileBytes(path, data, error);
}

std::vector<TextLine> textLines(Document& d, int page) {
    std::vector<TextLine> out;
    for (const Line& l : pageLines(d, page)) {
        TextLine t;
        t.text = l.text; t.x0 = l.x0; t.x1 = l.x1; t.top = l.top; t.bottom = l.bottom; t.size = l.size; t.bold = l.bold;
        for (const Word& w : l.words) t.words.push_back({w.text, w.x0, w.x1});
        out.push_back(std::move(t));
    }
    return out;
}

} // namespace exporter
