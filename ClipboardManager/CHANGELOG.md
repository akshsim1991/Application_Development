# Changelog

## 3.2.1
* **Automatic updates (optional):** Settings > General > "Install new versions by itself when the window is hidden in the tray". The installer is downloaded in the background, its SHA-256 is checked, and it is installed quietly and the program restarts. If the window is open or the history is locked, nothing is interrupted: the normal "Update now / Later" prompt is used instead. Off by default. Compiled only, not run.

## 3.2.0 — automation
* **Macros** (More > Macros, Settings > Automation): a named list of steps (paste an item, type text, press Tab/Enter, wait). Record one by pasting items in order.
* **Nine clipboard slots:** Shift+F1..F9 puts the selected item in a slot, F1..F9 pastes it (optionally Ctrl+Alt+F1..F9 from any program).
* **Paste profiles:** per target program, paste as plain text, through a pipeline, with a delay or with a key afterwards.
* **Your own key bindings** for window commands.
* **Drag and drop** items from the list into other programs.
* **Export selected items** to CSV, JSON or text.
* **Backup generations:** Back up now, or automatic daily/weekly backups into a folder, keeping the last N.
* **Preview:** syntax colours (code, JSON, XML, SQL) and rendered Markdown (with a show-source toggle).
* **More hashes:** MD5, SHA-1, SHA-512, CRC-32 in Paste as.
* Not run on Windows: this version was compiled and its portable logic unit-tested only.

## 3.1.0 — a more visual, organised history
* **Thumbnails** of pictures in the list and a **grid view** of tiles (More > Grid view); thumbnails are made in the background, kept next to the picture (encrypted when the history is) and cached in memory within a limit you set. Row height: tight / normal / roomy.
* **Favourites** (right-click, Ctrl+D): a star, a filter, never cleaned up automatically, and shortcuts: Alt+1..9 in the window, optionally Ctrl+Alt+Shift+1..9 from any program.
* **Several tags per item** (right-click > Tags): add or remove with a tick; filter by tag; `tag:name` in the search.
* **Saved searches / smart collections** (filter button > Saved searches): they update by themselves as you copy. **Rules** (Settings > Text tools) act on every new copy: `type:link app:chrome => tag:Links, expire:86400` (tag, favorite, pin, expire, skip).
* **Similar items**: a view that groups near-identical copies (same words apart from case and punctuation), with "Delete the older copies".
* **Command palette** (Ctrl+Shift+P): every command, found by typing a few words, including your pipelines, saved searches and tags. **Timeline** (More): items per day; pick a day to see it.
* **Open in a separate window**: the item stays visible beside the history (closes when the history locks).
* **Picture editor:** arrows, rectangles, ellipses, text labels and a colour picker (copies #RRGGBB).

## 3.0.0 — security and scale
* **Encrypt the history** (Settings > Security): every item, its formatting, the text read from pictures and the index journal are stored encrypted with AES-256-GCM. The key is 32 random bytes protected by Windows (DPAPI), usable only by your Windows account on this PC. Converting checks every file by reading it back and putting the original back on any doubt; turning it off writes plain files again. Keep a password-protected backup: without the Windows account the key is gone.
* **Lock** (Settings > Security): Windows Hello / PIN / face / fingerprint must confirm it is you before the history is shown. Locking forgets the key and the items in memory and pauses recording. The window locks after idle minutes, when Windows locks, and from More > Lock now. The program never sees a password: Windows shows its own window.
* **Protected collection:** right-click > Move to the protected collection. Those items are always encrypted, hidden from lists, search, the tray menu and global shortcuts, and shown only after Windows confirms it is you (open for a few minutes). They go into a backup only when the backup has a password.
* **Search on its own thread** with a three-letter prefilter: typing never waits, a newer search cancels the older one, results appear as they are found. Only 300 characters of each item are kept in memory (the rest is read from its file when needed), which cuts memory use.
* **Safe upgrades of the history format:** the index carries a version; an older index is copied first, rewritten, re-read and put back if the check fails; a newer one is opened read-only.
* **Security check** (More > Tools): folder permissions, encryption, lock, items that look like secrets, retention, leftovers, optional modules.
* Backups store the index as plain lines (so they open on any PC) and read files through the decryption layer; pictures and "open the file" use temporary readable copies in a private folder that is emptied at start and exit.

## 2.3.0
* Preview: the picture format is named (PNG); code, JSON, XML, SQL and file paths use a fixed-width font (Settings > Appearance: for code and data / always / never).
* Regular-expression tester (More > Tools): type a pattern and see every match in your text, live.
* Performance panel (More > Tools): times for recording a copy, searching and opening the window, CPU, memory, handles, journal size, free space. It contains no clipboard content.
* Settings can be saved to a file and loaded on another PC (Settings > Backup, or More > Tools). Machine-specific values are left out.
* Optional "show pinned items at the top of the list".
* Backups and settings files can no longer be written to network drives or cloud-synchronised folders (OneDrive, Dropbox, Google Drive ...).
* Settings are now kept in one table in the code, so every setting is exported, imported and saved the same way.

## 2.2.0
* **Shortcut picker:** the three global shortcuts (open the history, paste newest as plain text, paste next of the queue) are set by pressing the keys you want in Settings > Shortcuts. Shortcuts that would break typing or Windows (a bare key, Ctrl+C, Alt+F4, Win+L ...) are refused with the reason; two actions cannot share one shortcut; a shortcut another program already owns is reported. Earlier choices are carried over.
* **Free-disk-space guard:** recording stops, with a message and a log entry, when less than the chosen amount (default 200 MB) is free on the history's disk (Settings > What to keep).
* **Delete everything:** More > Delete everything... removes every item for good (pinned items and snippets too) with all their files, text read from pictures and stray files, after a clear warning that it is not secure erasure.
* **Search highlighting in the list:** the words you typed are highlighted in each row; long texts show the part around the first match.
* **Code signing:** the build can sign the program and installer (`scripts/sign.sh`); see docs/SIGNING.md. The published installer is not signed until a certificate is available.

## 2.1.1
A new one-screen installer like Feather PDF's: the install location with a Change... button and a single Install button (Update or Repair when it is already installed), then progress, then the program starts. This fixes the last page of the old installer, where the "start automatically when I sign in" sentence was cut off; the program asks about starting with Windows the first time it runs instead.

## 2.1.0
Rebuilt from scratch as **Feather Clipboard Manager** (the earlier "Clipboard Manager 1.0" had no source in this repository). History now lives in `%LOCALAPPDATA%\FeatherClipboardManager`, not next to the program.

New: PNG/HTML/RTF/file capture, journal-based history (crash safe), search syntax (phrase, fuzzy, regex, app, type, tag, date), snippets, groups, pin, Recently deleted + undo, paste queue, paste as / pipelines / find-replace / templates / joined, JSON/XML/SQL/Base64/URL/SHA-256 tools, diff, Unicode inspector, table preview, smart types (link, email, phone, colour, path, JSON), sensitive-content detection with automatic expiry, ignore list, masking, picture editor, optional OCR, encrypted backup, integrity check, diagnostic log, format inspector, themes (light/dark/high contrast), accent colours, text size, languages (English, Hindi, Spanish), installer, update prompt like Feather PDF, self-test and benchmark modes.
