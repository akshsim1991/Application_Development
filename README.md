# Feather PDF

A free, lightweight PDF viewer and editor for Windows. Free forever: no subscriptions, no trials, no license keys,
no nag screens, and you may share it with anyone.

Version **2.14.2** is a quality release of the 2.13 rebuild: every reported problem and every defect found while testing
is recorded with its cause, fix and test in [docs/BUGLOG.md](docs/BUGLOG.md). (2.13 was a rebuild from scratch:
the 2.12 source was lost; the old installer is kept in the repo root for reference.) The version and the build date show
in About and in the file's Properties. It is a native C++ Win32 application on top of [PDFium](https://pdfium.googlesource.com/pdfium/): one
`FeatherPDF.exe` (about 9 MB including the OCR engine) plus `pdfium.dll`, with no runtime other than Windows itself.

## Features

**Reading** · tabs in the title bar, a grouped toolbar that highlights the tool in use, page number and zoom typed into boxes, a start page with Open PDF, a drop area and recent files, a status bar (page, page size, tool, saved state), sizes that follow the display's scaling, seven themes (Light, Modern Light, Dark, AMOLED Dark, Midnight Blue, Graphite, Like Windows) that reach menus, dialogs and scroll bars, colourful toolbar icons, optional tab colours and tab numbers, tabs dragged into another order, a warning when a PDF is already open (also through another path), one Settings window with six groups, one-page / continuous / two-page layouts, back and forward, reload from disk, clickable links, side by side view (left and right or top and bottom, scrolling linked or separate, every tool and the right-click menu
on both sides; closing either file returns to one document), command palette (Ctrl+K), tabs, continuous scrolling, zoom (buttons, Ctrl+wheel, Ctrl +/−), fit width / fit page, page numbers and
Go to page, bookmarks panel, page thumbnails, search with all matches highlighted, text selection and copy, dark and
dimmed page colours, password-protected files, drag and drop, recent files, one window for every launch.

**Annotating** · highlight, underline, strikethrough, squiggly underline, comments on text or placed as notes, rectangle,
ellipse, line, arrow, freehand pen, polygon, cloud, callout with leader line, stamps with the date and time, colours and
line widths, select / edit / delete annotations, flatten (comments become part of the page; links keep working), right-click menu.

**Forms** · fill in text fields, check boxes, radio buttons, list boxes and drop-down lists; values are saved into the file.
Create text, check box, radio button, list box, drop-down and date fields; reset a form; flatten a filled-in form.

**Editing** · edit text where it is on the page: click a line (Ctrl+E) or a paragraph (F2) and type in the box that
opens over it, in the same font, size and colour; paragraphs have a style bar (font, size, bold, italic, colour,
alignment); Enter or Ctrl+Enter applies, Esc cancels, clicking elsewhere applies. Add text boxes (sans / serif / mono, size, colour), insert pictures; turn, flip, crop,
replace, brighten / add contrast, make black and white, save as PNG and paste pictures, bring to front / send to back; undo / redo
for everything (30 steps), safe saving (temp file, then replace), unsaved-changes prompts.

**Pages** · thumbnails with multi-select, drag and a right-click menu (delete, rotate, cut / copy / paste, insert, crop, extract); delete, insert blank, rotate, move, crop (also by drawing a box), insert pages from a file, merge, split, extract, reverse the order, remove blank pages, find duplicate pages, headers and
footers (left / centre / right text with page number, page count, date, file name and title), background colour, new PDF
from pictures, new PDF from a text or Markdown file, scan to PDF (from the scanner, pages at their real size, then text
recognition).

**Office** · a Create PDF button in Microsoft Word, Excel and PowerPoint (Windows; 32-bit and 64-bit Office): the
document as a PDF next to it, opened in Feather PDF. On the Mac: Open in Feather PDF in every Print window's PDF menu.

**Safety net** · the open tabs and their unsaved changes are saved in the background and offered again after a crash; the page you were on is remembered for each file.

**Tools** · batch mode (OCR, watermark, compress, password, signing for a whole folder, saved presets), search all PDFs in a folder, redaction check, forms (create fields, find blanks, fill from a CSV sheet, export answers), paragraph editing, move / resize pictures and text with guides, visual compare, visible signature and time stamp, find and replace, tables (found on any page and edited in a grid), delete header and footer (repeated titles, dates, page numbers, rules and logos found and removed for good, also on scans; odd / even pages; page lists; a drawn area; preview and undo), bookmarks, links, handwritten signatures (type, draw or picture), ruler and protractor with units and drawing scale, compare two documents,  stamps (Approved, Draft, Confidential, custom), notes summary (all comments and highlights as Markdown), full screen
and presentation mode, watermark, page numbers, compress (recompresses large pictures), password protection with AES-256 and
permission limits (written by Feather PDF itself), digital signatures (sign with a Windows certificate or a .pfx file, make your
own certificate, check the signatures of a document, warning when a signed file was changed), redaction (mark areas / selected text / search results, then apply), blur out (selected text, a picture, an area or a word everywhere; taken out of the file, the rest of the page kept),
OCR for scanned pages (Tesseract, adds an invisible text layer; can first list the fonts used and which pages are scans), fonts used in a PDF
(type, embedded or not, subset, visible or invisible text, pages), read aloud (Windows voices), print (one window with a live
preview of every sheet, 1-9 pages per sheet, greyscale, two-sided, the printer's own settings, progress with Cancel), remove hidden data (metadata, attachments, scripts,
hidden comments) with a report of what was removed, save a PDF/A-2b copy for archiving, document properties,
export as PNG / JPEG pictures, plain text, Markdown, Word (.docx), PowerPoint slides (.pptx) and Excel (.xlsx / .csv, tables only).

**Command line** (no window; exit code 0 means success)

```
FeatherPDF.exe file.pdf [more.pdf]                          open in the running window
FeatherPDF.exe --export png|jpg|txt|md|docx|pptx|xlsx|csv in.pdf out [dpi]
FeatherPDF.exe --compress in.pdf out.pdf [dpi]
FeatherPDF.exe --protect in.pdf out.pdf open-password [owner-password]
FeatherPDF.exe --ocr in.pdf out.pdf [language]
FeatherPDF.exe --sign in.pdf out.pdf certificate.pfx password
FeatherPDF.exe --checksig file.pdf report.txt
FeatherPDF.exe --sign in.pdf out.pdf cert.pfx password [timestamp-server|-] [visible]
FeatherPDF.exe --batch preset.ini                           run a saved batch preset (writes preset.ini.log)
FeatherPDF.exe --search folder text report.txt              full-text search of a folder
FeatherPDF.exe --redact in.pdf out.pdf text                 redact every occurrence and check that it is gone
FeatherPDF.exe --formdetect in.pdf out.pdf                  make fillable fields where a flat form has blanks
FeatherPDF.exe --formfill form.pdf data.csv outdir          one filled-in copy per CSV row
FeatherPDF.exe --formexport form.pdf answers.csv|xlsx
FeatherPDF.exe --visualdiff a.pdf b.pdf overlay.png [page]
FeatherPDF.exe --topdf in.txt|in.md out.pdf                 plain text or Markdown to PDF
FeatherPDF.exe --scans out.pdf dpi picture [picture ...]   scanned pictures as pages at their real size
FeatherPDF.exe --blur in.pdf out.pdf text "words" | area page left bottom right top   blur out for good
FeatherPDF.exe --office-addin on|off [report.txt]          the Create PDF button in Word, Excel and PowerPoint
FeatherPDF.exe --sanitize in.pdf out.pdf [comments] [bookmarks]   remove hidden data (report in out.pdf.txt)
FeatherPDF.exe --pages in.pdf out.pdf reverse|noblanks|nodupes|header|background
FeatherPDF.exe --pdfa in.pdf|in.txt|in.md out.pdf [pictures]      PDF/A-2b copy (report in out.pdf.txt)
FeatherPDF.exe --fonts in.pdf report.txt                  fonts used, pages without text (scans)
```

Test modes used by `tests/smoke.sh`: `--formtest`, `--annottest`, `--pictest`, `--printsheet`.

## User guide

`docs/Feather PDF User Guide.pdf` explains the window, the toolbar icons and every feature, with screenshots and the full
shortcut and command-line lists. It is installed next to the program (F1 or … > User guide opens it). Rebuild it with
`python3 scripts/make_user_guide.py` (pictures in `docs/guide/`).

## Shortcuts

Ctrl+O open · Ctrl+W close tab · Ctrl+Tab next tab · Ctrl+S save · Ctrl+Shift+S save as · Ctrl+Z / Ctrl+Y undo / redo ·
Ctrl+F find · F3 / Shift+F3 next / previous match · Ctrl+G go to page · Ctrl+C copy · Ctrl+A select all ·
Ctrl+B bookmarks · Ctrl+Shift+B thumbnails · Ctrl+H highlight · Ctrl+U underline · Ctrl+Shift+K strikethrough ·
Ctrl+M comment · Ctrl+E edit text · Del delete selected annotation · Ctrl+P print · Ctrl+D properties ·
F1 user guide · Ctrl+Shift+U read aloud · F11 full screen · F5 presentation (click, Space or arrows for the next page) · ← → previous / next page · Ctrl+0 fit page · Ctrl+1 actual size · Ctrl+2 fit width · Ctrl+Q quit · Esc cancel.

## Repository layout

| Folder | What is in it |
|---|---|
| `shared/` | The PDF engine both apps use: documents, page objects, tables, header and footer, forms, annotations, redaction, export, and more. A fix here is a fix for Windows and macOS. |
| `Windows/` | The Windows app (`Windows/src`, Win32 screens), its resources and its installer (`Windows/installer`). |
| `macOS/` | The Mac app (AppKit, Objective-C++). An early version that reads PDFs; see [macOS/README.md](macOS/README.md) and the porting plan in [macOS/PORTING.md](macOS/PORTING.md). |
| `tests/` | `smoke.sh` (Windows app under Wine) and `tests/engine` (the shared engine on other systems, compared with the Windows app). |
| `releases/` | What to install: `FeatherPDF-Setup-<version>.exe` for Windows, `FeatherPDF-<version>-mac.dmg` for macOS (put there by the Mac build on GitHub). |
| `docs/`, `scripts/`, `cmake/` | User guide, bug log, helper scripts, build helpers. |

## Building

Builds on Windows (MSVC or MinGW) or cross-compiles from Linux with mingw-w64.

```
scripts/fetch-pdfium.sh          # PDFium chromium/8066 into third_party/pdfium (same release as 2.12)
scripts/build-tesseract.sh       # optional: OCR engine + English data into third_party/tesseract
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake      # omit the toolchain file when building with MSVC
cmake --build build              # build/FeatherPDF.exe + pdfium.dll + licenses/ (+ tessdata/ when OCR is built)
```

Without `third_party/tesseract` the app still builds; "Recognise text (OCR)" then says it is unavailable.

### Installer

```
cmake --build build --target installer     # → dist/FeatherPDF-Setup-2.14.2.exe (needs Python 3)
```

`Windows/installer/setup.cpp` is a small native setup program; `Windows/installer/pack.py` appends the program's files to it, compressed
in 1 MB blocks (raw deflate, unpacked by `Windows/installer/inflate.cpp`, each file checked by CRC-32). Two screens: the install
location (default `C:\Program Files\Feather PDF`, read-only with Change...), "Developed by Akshaya Simha", the build date
read from FeatherPDF.exe, and Install; then the real progress and, at the end, "Set Feather PDF as the default PDF
application" (opens Windows' own Default apps page) and "Launch Feather PDF" (started as the signed-in user, not as
administrator), and Finish. It asks for administrator rights, checks free space, writes each file beside the old one
and swaps them only when all are in (an error or Cancel leaves the old installation as it was), adds Start menu
shortcuts, an Installed apps entry and the "Open with" / Default apps registration, removes files an older version had
and this one has not, and removes a copy installed by the earlier (Inno Setup) installer so there is only one.
Running it again over the same version repairs; over an older one updates, always in the installed folder.
`uninstall.exe` (in the program folder, also run from Installed apps) removes everything it installed and keeps the
user's settings. Switches: `/S` (silent), `/D=folder` (silent location of a first installation), `/uninstall`.
Log: `%TEMP%\FeatherPDF-Setup.log`.

## Testing

`tests/smoke.sh` runs the command line features (export, compress, protect, OCR, sign / check, paragraph editing, PDF/A,
menus) under Wine against freshly
generated sample files and checks the results with independent tools (Poppler, pikepdf, python-docx, openpyxl). Set
`VERAPDF` to the veraPDF command line to also validate the PDF/A output (`VERAPDF=/path/to/verapdf tests/smoke.sh`).
`tests/make_samples.py` creates the samples; `tests/paracheck.py` compares word positions for the editing tests.

`tests/engine/check.sh PROGRAM` runs the engine's test commands (tables found and edited, headers and footers removed)
with another build of the shared engine and compares the results with the Windows app's, kept in
`tests/engine/golden/expected` (rewritten with `tests/engine/run.sh windows tests/engine/golden/expected` when the engine
changes on purpose). The Mac build runs it on every push (`.github/workflows/macos.yml`); on Linux, build the engine
check with `scripts/fetch-pdfium.sh linux && cmake -S . -B build-linux && cmake --build build-linux` and run
`tests/engine/check.sh build-linux/engine_check`.

## Code map

Windows screens (`Windows/src`): `main.cpp` window, tabs, toolbar, status bar, menus, commands · `startpage.*` the start
page · `viewer.*` page view, selection, tools, form input · `sidebar.*` bookmarks and thumbnails · `inlineedit.*` the edit
box over the page · `formdialog.*` reusable dialogs · `printing.*` the Print window, sheet layout and printing ·
`speech.*` read aloud · `sigpad.*` drawn signatures · `tableeditor.*` / `hfdialog.*` the table and header-and-footer
windows · `themeui.*` / `theme.hpp` themes and themed controls · `settingsdlg.*` Settings · `icons.*`.

Engine (`shared`): `document.*` PDFium document, undo, saving, page operations, forms · `annot.*` annotations ·
`pageobjects.*` watermark, page numbers, text boxes, text and paragraph editing · `contentgen.*` writing page content
without losing text spacing · `tables.*` finding and editing tables · `headfoot.*` finding and deleting headers and
footers · `picture.*` pictures · `redact.*` · `compress.*` · `protect.*` AES-256 writer · `sign.*` signatures · `ocr.*` ·
`exporter.*` · `formcreate.*` / `formdata.*` creating and filling form fields · `textpdf.*` text and Markdown to PDF ·
`sanitize.*` hidden data removal · `pdfa.*` PDF/A-2b · `fontlist.*` fonts report · `pdfedit.hpp` small raw PDF edits ·
`pdfium_api.*` run-time binding to pdfium.dll / libpdfium.dylib · `platform.*` the few system differences ·
`pagecolours.hpp` night and dimmed page colours · `selftest.*` the engine's test commands · `pending.cpp` what the Mac
version does not have yet.

Mac screens (`macOS/src`): see [macOS/README.md](macOS/README.md).

## Not in 2.14 yet

Booklet and poster printing, spell checking, PDF/UA, and new text in non-Western scripts that the document's own font
does not already contain (the built-in Latin fonts are used). Pages made by Redact become pictures. The full status of every
item of the 500-feature list is in `docs/CHECKLIST-500.md`; 2.12 parity is in `docs/PARITY.md`.

## Third-party software

PDFium and its libraries, Tesseract and Leptonica, and the tessdata_fast English model: see `THIRD_PARTY_NOTICES.md`
(all permissive licenses; the license texts ship in the `licenses/` folder).
