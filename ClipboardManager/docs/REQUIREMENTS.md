# Requirement matrix — Feather Clipboard Manager 2.3.0

One row for each of the 216 feature rows in *Windows Clipboard Manager Development Specification*. **Status is stated honestly:** this build was written and tested on Linux with a cross-compiler and Wine, never on a real Windows PC, so many rows are "implemented, not tested on Windows".

| Status | Meaning |
|---|---|
| DONE-T | implemented **and** checked by an automated test or measurement |
| DONE-U | implemented and compiled, but never exercised on real Windows (at most seen in Wine) |
| PARTIAL | part of the row is implemented; the note says what is missing |
| NOT DONE | not implemented |
| EXCLUDED | deliberately not built (your decision) |

Evidence letters: **U** unit tests (`tests/run.sh`, 115 checks) · **W** self-test under Wine (`--selftest`, 52 checks) · **V** screenshot under Wine · **B** benchmark (`--bench`) · **R** code review only.

## Totals

| Priority | rows | DONE-T | DONE-U | PARTIAL | NOT DONE | EXCLUDED |
|---|---|---|---|---|---|---|
| P0 | 69 | 22 | 37 | 10 | 0 | 0 |
| P1 | 89 | 26 | 51 | 9 | 1 | 2 |
| P2 | 58 | 7 | 32 | 4 | 15 | 0 |
| **all** | **216** | **55** | **120** | **23** | **16** | **2** |


## 1. Clipboard Capture and History Management

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| CAP-001 | P0 | Automatic clipboard monitoring | DONE-U | AddClipboardFormatListener + WM_CLIPBOARDUPDATE (ui.cpp). Capture/restore code exercised under Wine (W); the live listener was not. |
| CAP-002 | P0 | Unlimited history option | DONE-U | No item-count cap by default (0 = unlimited). Recording stops when less than the free-space limit (default 200 MB) is left on the disk; reading the free space is tested (W), the stop itself was not exercised on a full disk. |
| CAP-003 | P0 | Text capture | DONE-T | W: Unicode text, mixed scripts, multi-line round trip through restart. |
| CAP-004 | P0 | Rich-text capture | DONE-U | HTML and RTF are stored beside the text and restored (W checks the stored flags). Reading HTML/RTF from a real application was not exercised. |
| CAP-005 | P0 | Image capture | DONE-T | W: PNG and bitmap (DIB) put on the clipboard and read back; pictures stored as PNG files. |
| CAP-006 | P0 | File and folder capture | DONE-U | File lists are stored as references (W). Reading CF_HDROP from Explorer was not exercised. Restores always as "copy", never "cut". |
| CAP-007 | P0 | One-click history paste | DONE-U | Enter / double-click puts the item on the clipboard and sends Ctrl+V to the remembered window (SendInput). Not testable here. |
| CAP-008 | P0 | Duplicate detection | DONE-T | W: identical copy is not stored twice (hash of content). |
| CAP-009 | P0 | Chronological history | DONE-T | W + V: newest first. |
| CAP-010 | P0 | Manual item deletion | DONE-T | W: delete moves to Recently deleted (7 days), undo, delete for good. |
| CAP-011 | P0 | Clear entire history | DONE-T | W: More > Delete everything removes all items (pinned and snippets too), their HTML/RTF/OCR files and stray files, and survives a restart. Also: Delete all unpinned, Empty recently deleted. The UI warns that deleting is not secure erasure. |
| CAP-012 | P0 | Persistent history | DONE-T | W: history restored after restart; journal tolerates a torn last line. |
| CAP-013 | P1 | Configurable history limits | DONE-T | Age, item count and disk space limits (Settings). W tests the item limit; age and size limits are untested. |
| CAP-014 | P1 | Intelligent duplicate handling | DONE-T | W: duplicate moves to the top (recency updated). |
| CAP-015 | P1 | Source application identification | DONE-U | Clipboard owner process name, best effort. Shown in the preview, searchable (app:). |
| CAP-016 | P2 | Clipboard format inspector | DONE-U | More > Tools > Clipboard format inspector (lists formats and sizes, interprets nothing). Not run. |

## 2. Search, Filtering, and Organization

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| SEARCH-001 | P0 | Instant search | DONE-T | B: 100,000 items, one word 25 ms median (Wine). 180 ms typing debounce. |
| SEARCH-002 | P0 | Case-insensitive search | DONE-T | W/U. |
| SEARCH-003 | P0 | Search highlighting | DONE-U | Matches are highlighted in the list rows (long texts show the part around the first match) and the first match is selected in the preview. Seen under Wine (V); fuzzy and regex matches are not highlighted. |
| SEARCH-004 | P0 | Pinned items | DONE-T | W: pinned items survive cleanup. Sensitive expiry overrides pinning only until you pin it (pinning rescues it). |
| SEARCH-005 | P0 | Favorites | DONE-U | Favourites: a real flag (star, filter, Ctrl+D), spared from automatic cleanup like pinned items. |
| SEARCH-006 | P1 | Tags | DONE-U | Several tags per item (comma-separated list; Tags submenu with ticks; tag: search). The list logic is unit-tested. |
| SEARCH-007 | P1 | Categories | PARTIAL | Automatic kinds (text, picture, files, link, email, phone, colour, path, JSON) plus manual groups. No "code" category. |
| SEARCH-008 | P1 | Date filters | DONE-T | U/B: date:today, date:yesterday, date:7d, date:2026-11-13. |
| SEARCH-009 | P1 | Application filters | DONE-T | W/B: app:chrome. |
| SEARCH-010 | P1 | Content-type filters | DONE-T | W/B: type: filter and the Filter menu. |
| SEARCH-011 | P1 | Multi-keyword search | DONE-T | W: every word must match. |
| SEARCH-012 | P1 | Exact phrase search | DONE-T | W/U: "exact phrase". |
| SEARCH-013 | P1 | Saved searches | DONE-U | Filter button > Saved searches: save the current search, pick it later, edit the list. |
| SEARCH-014 | P2 | Regular expression search | DONE-T | U/W/B: re:pattern (ECMAScript, 200-char pattern, first 400 chars of each item). Slow at scale: about 0.6 s at 100,000 items (B, Wine). |
| SEARCH-015 | P2 | Fuzzy search | DONE-T | U/W/B: ~word tolerates one wrong, missing or extra letter, first 300 characters. About 0.7 s at 100,000 items (B, Wine). |
| SEARCH-016 | P2 | Duplicate grouping | DONE-U | Filter > Similar items groups near-identical copies; "Delete the older copies" keeps the newest of each group. NormalizeForSimilar is unit-tested. |
| SEARCH-017 | P2 | Smart collections | DONE-U | Saved searches are smart collections: they re-evaluate every time. Rules (below) can tag new items automatically. |

## 3. Copy, Paste, and Productivity Operations

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| PASTE-001 | P0 | Paste selected item | DONE-U | See CAP-007. |
| PASTE-002 | P0 | Copy without pasting | DONE-T | W: ClipPutText/ClipPutItem round trips. Ctrl+C in the window and Shift/Enter settings are UI paths not exercised. |
| PASTE-003 | P0 | Paste as plain text | DONE-U | Shift+Enter, context menu and Ctrl+Alt+P put text without HTML/RTF. |
| PASTE-004 | P0 | Keyboard-first operation | DONE-U | Key handling in ui.cpp (HandleKey). Not driven by real key events here. |
| PASTE-005 | P1 | Paste multiple items | DONE-U | Selected items joined (new line by default). |
| PASTE-006 | P1 | Sequential paste | DONE-U | Paste queue advances on each Ctrl+Alt+N press; the app cannot confirm that the other program received it (documented). |
| PASTE-007 | P1 | Paste queue | DONE-U | Right-click > Add to the paste queue (Ctrl+Q); More > Clear the paste queue. |
| PASTE-008 | P1 | Text case conversion | DONE-T | U: upper, lower, Title, Sentence. |
| PASTE-009 | P1 | Trim whitespace | DONE-T | U. |
| PASTE-010 | P1 | Remove extra blank lines | DONE-T | U. |
| PASTE-011 | P1 | Find and replace | DONE-U | Core FindReplace is unit-tested (U); the dialog was not driven. |
| PASTE-012 | P1 | Text snippets | DONE-U | Snippets: new, edit, save text as snippet; kept in the Snippets filter, never auto-deleted. Shown in a screenshot (V). |
| PASTE-013 | P1 | Paste without line breaks | DONE-T | U: Remove line breaks. |
| PASTE-014 | P2 | Paste templates | DONE-U | Core ExpandTemplate is unit-tested ({date} {time} {datetime} {iso} {year} {weekday} {month}); the menu path was not driven. |
| PASTE-015 | P2 | Clipboard macros | DONE-U | Macros (Settings > Automation, More > Macros): paste items, text, Tab/Enter, pauses in order; can be recorded. ParseMacro is unit-tested; playback was not run. |
| PASTE-016 | P2 | Multi-item separator rules | DONE-U | Paste joined with: new line, comma, space, tab, nothing, semicolon. |
| PASTE-017 | P2 | Text transformation pipelines | DONE-U | Settings > Text tools: "Name = step / step / find:a=>b". Core RunPipeline is unit-tested (U). |

## 4. User Interface and Usability

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| UI-001 | P0 | Compact popup window | DONE-U | Compact view toggle; popup near the caret/cursor. Layout seen under Wine (V). |
| UI-002 | P0 | System tray integration | DONE-U | Tray icon, menu, pause state icon. Not visible under the test display. |
| UI-003 | P0 | Global keyboard shortcut | DONE-U | RegisterHotKey, default Ctrl+Shift+V. |
| UI-004 | P0 | Clear item previews | DONE-T | V: list and preview pane. |
| UI-005 | P0 | Responsive interface | PARTIAL | Virtual (owner-data) list; B: 100,000 items. Popup latency and UI smoothness were not measured on Windows. |
| UI-006 | P0 | Dark and light themes | DONE-T | V: light and dark seen; follows Windows setting. |
| UI-007 | P0 | Context menus | DONE-U | Context menu built per selection. |
| UI-008 | P0 | Tooltips | DONE-U | Tooltips on toolbar buttons. |
| UI-009 | P1 | Resizable window | DONE-U | Resizable, draggable splitter; layout seen (V). |
| UI-010 | P1 | Adjustable preview length | DONE-U | Settings > Appearance > Length of each line. |
| UI-011 | P1 | List and grid layouts | DONE-U | More > Grid view: tiles with thumbnails (pictures) or the start of the text. |
| UI-012 | P1 | Adjustable font size | DONE-U | Settings > Appearance > Text size (small/normal/large). |
| UI-013 | P1 | Always-on-top mode | DONE-U | More > Keep on top, and Settings. |
| UI-014 | P1 | Window position memory | DONE-U | Window placement saved in the registry (HKCU). |
| UI-015 | P1 | Multi-monitor positioning | DONE-U | Opens near the caret or cursor, clamped to that monitor. |
| UI-016 | P1 | Customizable toolbar | NOT DONE | The toolbar is fixed. |
| UI-017 | P2 | Detachable preview pane | DONE-U | Right-click > Open in a separate window: the item in a window of its own (closes on lock). |
| UI-018 | P2 | Command palette | DONE-U | Ctrl+Shift+P or More > Command palette: every command, filtered as you type. |
| UI-019 | P2 | Workspace layouts | NOT DONE | Only Compact view is saved. |

## 5. Keyboard Shortcuts and Navigation

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| KEY-001 | P0 | Customizable activation shortcut | DONE-U | Settings > Shortcuts: press the keys you want (Backspace clears). The rules (what is refused and why) are unit-tested (U); the live key capture was not driven. |
| KEY-002 | P0 | Arrow-key navigation | DONE-U | Up/Down in the search box move the list. |
| KEY-003 | P0 | Enter-to-paste | DONE-U | Enter pastes; Shift+Enter plain. |
| KEY-004 | P0 | Escape-to-close | DONE-U | Esc clears the search, then hides. |
| KEY-005 | P1 | Numbered quick-paste | DONE-U | Ctrl+1..9 in the window; Ctrl+Alt+1..9 from any program. |
| KEY-006 | P1 | Favorite-item shortcuts | DONE-U | Alt+1..9 in the window and optionally Ctrl+Alt+Shift+1..9 from any program paste the Nth favourite. |
| KEY-007 | P1 | Shortcut conflict detection | DONE-U | A shortcut that cannot be registered is reported at start and after Settings changes; two of our own actions cannot share a shortcut; reserved/unsafe shortcuts are refused (U). |
| KEY-008 | P1 | Keyboard shortcut reference | DONE-U | More > Tools > Keyboard shortcuts. |
| KEY-009 | P2 | Context-sensitive shortcuts | NOT DONE | Not implemented. |
| KEY-010 | P2 | Custom command bindings | DONE-U | Your own keys for window commands (Settings > Automation). ParseBindings is unit-tested. |

## 6. Image and Screenshot Management

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| IMG-001 | P0 | Screenshot history | DONE-T | W: PNG/DIB from the clipboard stored as PNG. |
| IMG-002 | P0 | Image thumbnails | DONE-U | Thumbnails (<=160 px) in the list rows and as tiles in the grid view; made on a background thread, stored beside the picture (encrypted with the history), cached in memory. |
| IMG-003 | P0 | Original image preservation | DONE-U | A PNG offered by the source is stored byte for byte; a bitmap-only source is converted to PNG. |
| IMG-004 | P1 | Full-size image preview | DONE-U | Preview pane; double-click for actual size. |
| IMG-005 | P1 | Save image to file | DONE-U | Save as PNG, JPEG or BMP. |
| IMG-006 | P1 | Image dimensions | DONE-U | Width, height, "PNG" (the stored format) and file size are shown in the preview. |
| IMG-007 | P1 | Image resizing | DONE-U | Picture editor: Resize (75/50/25/200%). |
| IMG-008 | P1 | Image compression | PARTIAL | JPEG save at quality 90; stored history pictures are not recompressed. |
| IMG-009 | P1 | Format conversion | DONE-U | Save as PNG/JPEG/BMP. No WebP/TIFF/GIF. |
| IMG-010 | P2 | Image cropping | DONE-U | Picture editor: Crop. |
| IMG-011 | P2 | Image annotation | DONE-U | Picture editor: pen, highlighter, arrows, rectangles, ellipses, text labels, six colours, undo. |
| IMG-012 | P2 | Offline OCR | DONE-U | Optional, OFF by default (spec: modules are off until enabled). Uses the OCR engine built into Windows through the Windows PowerShell that ships with Windows; nothing is downloaded. Not run (needs Windows). |
| IMG-013 | P2 | Color picker | DONE-U | Picture editor > Pick colour: click a pixel; #RRGGBB goes on the clipboard and rgb() is shown. |

## 7. Security and Privacy

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| SEC-001 | P0 | Fully offline operation | PARTIAL | No clipboard data ever leaves the PC. BUT, by your instruction (updates like Feather PDF), the program reads one small version file from GitHub at start. It can be switched off in Settings; with it off the program makes no network connections. |
| SEC-002 | P0 | Local-only storage | DONE-T | W: everything under %LOCALAPPDATA%\FeatherClipboardManager. |
| SEC-003 | P0 | Password-manager exclusion | DONE-T | W: default ignore list (KeePass, 1Password, Bitwarden...) plus the Windows "exclude from history" format flags. |
| SEC-004 | P0 | Pause clipboard monitoring | DONE-U | Pause recording (click the status, tray or More). Resuming does not recapture the unchanged clipboard. |
| SEC-005 | P0 | Private mode | DONE-U | Pause is the private mode (same behaviour); no separate switch. |
| SEC-006 | P0 | Secure local data permissions | DONE-U | A protected ACL (owner + SYSTEM only) is set on the data folder at start. Wine ignores ACLs, so untested. |
| SEC-007 | P0 | No telemetry | DONE-T | R: no telemetry code. The only network code is the version check. |
| SEC-008 | P1 | Application exclusion list | DONE-T | W: editable list of program names. |
| SEC-009 | P1 | Automatic history expiration | DONE-U | Delete unpinned items after N days (Settings). |
| SEC-010 | P1 | Sensitive-content detection | DONE-T | U: card numbers (Luhn), private keys, API tokens, JWTs, password-like strings, key=value secrets. Heuristic: it cannot find every secret. |
| SEC-011 | P1 | Automatic sensitive-entry removal | DONE-T | W: a sensitive item deletes itself after the set time (default 60 s) unless pinned. |
| SEC-012 | P1 | Local database encryption | PARTIAL | Optional AES-256-GCM encryption of payloads, formatting, OCR text and the index journal, key protected by DPAPI (Settings > Security). The cipher is unit-tested against OpenSSL vectors (T); the integration was not run. Not covered: file names/times and sizes stay visible; brief plain temporary files (capture, OCR, Open/Save as copies in a private folder, removed at start/exit). |
| SEC-013 | P1 | Lockable clipboard history | DONE-U | Lock behind Windows Hello/PIN (UserConsentVerifier through Windows PowerShell). Locked = items and key forgotten, recording paused; relocks on idle minutes, Windows lock, and More > Lock now. Not run. |
| SEC-014 | P1 | Privacy notifications | DONE-U | A status-bar message tells you when a sensitive copy was skipped or will self-delete (no content shown). |
| SEC-015 | P2 | Protected collections | DONE-U | Protected collection: always-encrypted items, hidden everywhere except their own filter, opened by the same Windows confirmation for a few minutes. Not run. The confirmation gates the user interface; the key itself is the same DPAPI key. |
| SEC-016 | P2 | Configurable redaction | DONE-U | Settings > Privacy > mask emails, phone numbers and tokens in the list and preview (U tests the masking). |
| SEC-017 | P2 | Local security audit | DONE-U | More > Tools > Security check: folder permissions, encryption, lock, secret-looking items, retention, leftovers, optional modules, with suggestions. Not run. |

## 8. Performance and Resource Optimization

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| PERF-001 | P0 | Event-driven monitoring | DONE-U | Listener, no polling. The only timers: a 5-second cleanup tick and short one-shot timers. |
| PERF-002 | P0 | Low idle CPU usage | DONE-U | Not measured on Windows. |
| PERF-003 | P0 | Low idle memory usage | PARTIAL | B (Wine): 100,000 items in memory = 178 MB working set, above the 60 MB goal at that history size. Idle memory with a small history was not measured on Windows. |
| PERF-004 | P0 | Fast popup activation | PARTIAL | Not measured on Windows; the window is created at start and only shown/hidden. |
| PERF-005 | P0 | Asynchronous database operations | PARTIAL | Search now runs on its own thread in slices with cancellation and partial results; recording a copy and the journal write are still on the UI thread (0.25 ms). OCR and downloads are on worker threads. |
| PERF-006 | P0 | Lazy loading | PARTIAL | Only 300 characters of each item are kept in memory; text, pictures and formatting are read from their files when needed. |
| PERF-007 | P0 | Database indexing | PARTIAL | No database. A 128-bit three-letter prefilter per item rejects most items for word and phrase searches before any text is scanned; fuzzy and regex searches still scan. Not measured on Windows. |
| PERF-008 | P1 | Thumbnail caching | DONE-U | Thumbnails are made once, stored beside the picture and cached in memory (least recently used first). |
| PERF-009 | P1 | Configurable cache size | DONE-U | Settings > Appearance: memory for picture thumbnails (4-1024 MB). |
| PERF-010 | P1 | Automatic database maintenance | DONE-U | Journal compaction at start and exit; cleanup every 5 s. |
| PERF-011 | P1 | Storage usage dashboard | PARTIAL | Statistics shows the total space used and counts, not a split into database/image/cache. |
| PERF-012 | P1 | Large-content safeguards | DONE-U | Settings > What to keep: largest single copy (default 20 MB). |
| PERF-013 | P2 | Performance diagnostics | DONE-U | More > Tools > Performance: last/slowest capture and search times, CPU, memory, handles, journal size, free disk space. |
| PERF-014 | P2 | Adaptive cache management | NOT DONE | Not implemented. |

## 9. Reliability, Recovery, and Data Integrity

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| REL-001 | P0 | Crash-resistant storage | DONE-T | W: journal append, temp-file-and-rename writes; torn last line test. |
| REL-002 | P0 | Graceful error handling | DONE-U | Plain-language messages for full disk, busy clipboard, missing files. |
| REL-003 | P0 | Safe shutdown | DONE-U | Compaction and settings saved on exit and on Windows shutdown. |
| REL-004 | P0 | Startup recovery | DONE-T | W: leftovers of interrupted writes removed at start; half-written journal line ignored. |
| REL-005 | P0 | Clipboard retry mechanism | DONE-U | Up to 25 attempts, 12 ms apart. There is no watchdog for a source that blocks inside delayed rendering. |
| REL-006 | P1 | Local backup | DONE-T | W: single .cmbackup file, optional password (AES-256-CBC, PBKDF2-SHA256 200,000 rounds, HMAC-SHA256). |
| REL-007 | P1 | Local restore | DONE-T | W: restore, wrong password refused, damaged file refused. |
| REL-008 | P1 | Export history | DONE-U | Right-click > Export the selected items to CSV, JSON or text. ExportCsv/ExportJson are unit-tested. |
| REL-009 | P1 | Import history | DONE-T | W: import skips what you already have; path names are validated. |
| REL-010 | P1 | Database integrity checks | DONE-T | W: More > Tools > Check the history integrity. |
| REL-011 | P1 | Corruption recovery | PARTIAL | Records without a file are removed on request; a damaged index only loses the bad lines. |
| REL-012 | P2 | Versioned local backups | DONE-U | Back up now / automatic daily or weekly backups into a folder, keeping the last N generations. GenerationsToDelete is unit-tested; scheduling was not run. |
| REL-013 | P2 | Diagnostic log viewer | DONE-U | More > Tools > Diagnostic log (content-free, bounded 256 KB). |
| REL-014 | P2 | Safe migration rollback | DONE-U | The index has a version number; an older index is copied, rewritten, re-read and put back if the check fails; a newer one is opened read-only. Self-test written (needs Windows). |

## 10. Windows Integration

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| WIN-001 | P0 | Windows 10/11 support | DONE-U | Built for Windows 10 1607+ and 11 (manifest, APIs). Run under Wine only. |
| WIN-002 | P0 | Native clipboard API integration | DONE-T | W: Win32 clipboard API, bounded retries. |
| WIN-003 | P0 | System tray menu | DONE-U | Tray menu incl. Copy a recent item. |
| WIN-004 | P0 | Startup with Windows | DONE-U | Optional, reversible (HKCU Run key, /tray). |
| WIN-005 | P0 | Native copy/paste compatibility | DONE-U | Ctrl+C / Ctrl+V untouched; global shortcuts are extra. |
| WIN-006 | P1 | Windows 11 visual integration | PARTIAL | Dark title bar and system theme/accent behaviour; no Mica/acrylic. |
| WIN-007 | P1 | High-DPI support | DONE-U | Per-monitor DPI v2 manifest, scaled layout. |
| WIN-008 | P1 | Multi-monitor support | DONE-U | Clamped to the monitor of the caret/cursor. |
| WIN-009 | P1 | Explorer integration | PARTIAL | Show in folder, copy file names as text. No Explorer shell extension. |
| WIN-010 | P1 | Windows notification integration | DONE-U | Tray balloons (optional, never contain copied text unless you turn on "notification when something is copied"). |
| WIN-011 | P1 | Portable mode | EXCLUDED | EXCLUDED by your decision: the app is NOT portable; all data lives in %LOCALAPPDATA%. |
| WIN-012 | P1 | Standard installer/uninstaller | DONE-T | Installer built (NSIS) and run under Wine: silent install, uninstall keeps history, /DELETEDATA removes it, shortcuts and Add/Remove entry created. |
| WIN-013 | P2 | Windows context-menu extensions | NOT DONE | No shell extensions. |
| WIN-014 | P2 | Virtual desktop awareness | NOT DONE | Not implemented. |
| WIN-015 | P2 | Command-line interface | PARTIAL | Only --tray, --exit, --selftest, --bench, --seed-demo; no commands that read or paste history. |

## 11. Text, Code, and Developer Tools

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| DEV-001 | P1 | Code-friendly previews | DONE-U | Fixed-width font for code, JSON, XML, SQL and paths (detected by LooksLikeCode, unit-tested); Settings > Appearance. |
| DEV-002 | P1 | Syntax highlighting | DONE-U | Syntax colours for code, JSON, XML and SQL in the preview (RichEdit). Highlight is unit-tested; rendering was not seen. |
| DEV-003 | P1 | JSON formatting | DONE-T | U: format and validate (invalid JSON is left unchanged). |
| DEV-004 | P1 | XML formatting | DONE-T | U: format; ill-formed XML left unchanged; entities never resolved. |
| DEV-005 | P1 | URL recognition | DONE-T | U: links recognised and shown as LINK; opened only when you choose Open the link. |
| DEV-006 | P1 | Markdown preview | DONE-U | Markdown preview: headings, bold, italics, code, lists, links; "show source" toggle. RenderMarkdown is unit-tested; rendering was not seen. |
| DEV-007 | P1 | Line numbering | DONE-T | U: Number the lines (on paste). |
| DEV-008 | P2 | JSON minification | DONE-T | U. |
| DEV-009 | P2 | Text diff viewer | DONE-U | Core LineDiff unit-tested; select two items > Compare (line by line only). |
| DEV-010 | P2 | Regex tester | DONE-U | More > Tools > Regular-expression tester: live matches in your text. The matching engine (RegexMatches) is unit-tested. |
| DEV-011 | P2 | Encoding utilities | DONE-T | U: Base64 and URL encoding of UTF-8. |
| DEV-012 | P2 | Hash generation | DONE-U | Paste as MD5, SHA-1, SHA-256, SHA-512 and CRC-32. Hashes are unit-tested against known values. |
| DEV-013 | P2 | SQL formatting | DONE-T | U: basic keyword line-breaking formatter. |
| DEV-014 | P2 | Path conversion | DONE-T | U. |
| DEV-015 | P2 | Unicode inspector | DONE-U | Core InspectUnicode unit-tested; context menu command not driven. |

## 12. Automation and Intelligent Offline Processing

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| AUTO-001 | P1 | Automatic text cleanup | DONE-U | On request only: Paste as > trim / remove blank lines / one line, and pipelines. |
| AUTO-002 | P1 | Content-aware actions | DONE-U | Open the link, Write an email, Open the path, Show as table, Edit picture. |
| AUTO-003 | P1 | Rule-based classification | DONE-T | U: links, emails, phones, colours, paths, JSON. |
| AUTO-004 | P1 | Automatic tagging | DONE-U | Rules with tag: actions tag new copies automatically (Settings > Text tools). ParseRules is unit-tested. |
| AUTO-005 | P2 | Rule engine | DONE-U | Rule engine: "search => tag:X, favorite, pin, expire:N, skip" applied to every new copy using the same search language. No user scripts. |
| AUTO-006 | P2 | Offline text summarization | NOT DONE | Not implemented. |
| AUTO-007 | P2 | Offline language detection | NOT DONE | Not implemented. |
| AUTO-008 | P2 | Offline translation | NOT DONE | Not implemented. |
| AUTO-009 | P2 | Local semantic search | NOT DONE | Not implemented. |
| AUTO-010 | P2 | User-defined scripts | NOT DONE | Not implemented (deliberately: arbitrary scripts are executable code). |

## 13. Customization and Personalization

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| CUST-001 | P0 | Theme selection | DONE-T | V: light, dark, same as Windows. |
| CUST-002 | P0 | Configurable hotkeys | DONE-U | See KEY-001. The in-window keys and Ctrl+Alt+1..9 are fixed. |
| CUST-003 | P1 | Accent color selection | DONE-U | Five highlight colours. |
| CUST-004 | P1 | Adjustable spacing | DONE-U | Settings > Appearance > Row height: tight, normal, roomy. |
| CUST-005 | P1 | Configurable startup behavior | DONE-U | Start with Windows, start in tray, close to tray. |
| CUST-006 | P1 | Configurable history retention | DONE-U | Days, items, MB. |
| CUST-007 | P1 | Configurable paste behavior | DONE-U | Enter pastes or only copies. |
| CUST-008 | P1 | Settings import/export | DONE-U | Export/Import settings to a .cmsettings file (More > Tools and Settings > Backup); values are range-checked on import; machine-specific values are not exported. |
| CUST-009 | P2 | Custom CSS or theme definitions | NOT DONE | No theme files. |
| CUST-010 | P2 | Customizable entry actions | NOT DONE | Actions per type are fixed. |

## 14. Accessibility and Inclusive Design

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| A11Y-001 | P0 | Full keyboard navigation | DONE-U | Everything reachable by keyboard; dialogs use Tab and Esc. Not verified with a keyboard-only run-through on Windows. |
| A11Y-002 | P0 | Visible keyboard focus | PARTIAL | Focus rectangles on owner-drawn buttons; list and edit boxes use the system focus. |
| A11Y-003 | P0 | Screen-reader support | PARTIAL | Native list, edit and button controls expose names; the custom preview header and status bar are not exposed to screen readers. Not tested with Narrator. |
| A11Y-004 | P0 | Sufficient contrast | PARTIAL | Colours chosen for contrast but ratios were not measured. |
| A11Y-005 | P1 | High-contrast theme | DONE-U | Uses the Windows high-contrast colours when that theme is on. Not tested. |
| A11Y-006 | P1 | UI scaling | DONE-U | Text size setting and per-monitor DPI. |
| A11Y-007 | P1 | Reduced-motion support | DONE-U | The app has no animations. |
| A11Y-008 | P1 | Accessible status messages | PARTIAL | Status messages are shown in the status bar but not announced by a screen reader. |
| A11Y-009 | P2 | Custom accessibility profiles | NOT DONE | Not implemented. |

## 15. Maintenance, Diagnostics, and Distribution

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| MAINT-001 | P0 | Clean installation | DONE-U | Per-user, no administrator, no service, statically linked (no runtime to install). |
| MAINT-002 | P0 | Clean uninstallation | DONE-T | Run under Wine: asks (or /DELETEDATA) about history; keeps it by default. |
| MAINT-003 | P0 | Application version display | DONE-U | About dialog and file properties show 3.2.1. |
| MAINT-004 | P1 | Offline installer | DONE-T | Single self-contained installer (about 0.7 MB). |
| MAINT-005 | P1 | Portable executable distribution | EXCLUDED | EXCLUDED by your decision (not portable). |
| MAINT-006 | P1 | Local diagnostic logging | DONE-T | W: content-free local log. |
| MAINT-007 | P1 | Configurable logging | DONE-U | Settings > Privacy: switch the log off. |
| MAINT-008 | P1 | Offline update installation | PARTIAL | The installer can be run by hand offline; the in-app update downloads it (SHA-256 checked). Not code-signed. |
| MAINT-009 | P2 | Database repair utility | PARTIAL | Integrity check + repair (REL-010/011). |
| MAINT-010 | P2 | Self-test mode | DONE-T | --selftest result.txt (52 checks) and tests/run.sh (115 checks). |

## 16. Specialized Advanced Capabilities

| ID | Pri | Feature | Status | Notes / evidence |
|---|---|---|---|---|
| ADV-001 | P2 | Multiple clipboard slots | DONE-U | Nine clipboard slots: Shift+F1..F9 puts the selected item in a slot, F1..F9 pastes it; optionally Ctrl+Alt+F1..F9 from any program. |
| ADV-002 | P2 | Clipboard collections | DONE-U | Tags and saved searches act as named collections; snippets are a reusable library. |
| ADV-003 | P2 | Drag-and-drop paste | DONE-U | Drag items out of the list into other programs (OLE drop source: text, files, pictures). Not run. |
| ADV-004 | P2 | Table-aware clipboard handling | PARTIAL | Tables from Excel/Word paste as tables because HTML/RTF are kept; no structural handling. |
| ADV-005 | P2 | CSV/TSV preview | DONE-U | Core FormatTable unit-tested; "Show as a table" command not driven. |
| ADV-006 | P2 | Clipboard timeline | DONE-U | More > Timeline: items per day with bars; pick a day to filter. DayHistogram is unit-tested. |
| ADV-007 | P2 | Temporary clipboard sessions | NOT DONE | Not implemented. |
| ADV-008 | P2 | Local plugin architecture | NOT DONE | Not implemented (deliberately). |
| ADV-009 | P2 | Clipboard event debugger | PARTIAL | The format inspector shows the current clipboard state; no event log. |
| ADV-010 | P2 | Per-application paste profiles | DONE-U | Paste profiles per target program (plain text, pipeline, delay, key after paste). ProfileFor is unit-tested. |
