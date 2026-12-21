# Windows check-list (to do on a real Windows PC)

This program was built and tested without Windows (cross-compiler; Wine for 2.1.x-2.2.0 only; **from 2.3.0 not even Wine was available**, so new code was compiled and its portable parts unit-tested but not run). Please go through this list and tell me what fails. Put a cross or a note next to each.

**Step 0 — automatic self-test (one minute).** Open Command Prompt in the install folder (`%LOCALAPPDATA%\Programs\Feather Clipboard Manager`) and run:
`FeatherClipboardManager.exe --selftest "%TEMP%\fcm-selftest.txt"` then open that file. Every line should start with PASS. Send me any FAIL lines.

| # | Check | Result |
|---|---|---|
| 1 | Installer: the one-screen window shows, **Install** works, the program starts | |
| 2 | Copy text in Notepad, then Ctrl+Shift+V: the history opens next to the cursor; the text is the first row | |
| 3 | Enter pastes into Notepad; Shift+Enter pastes plain text | |
| 4 | Copy formatted text from Word or a web page; paste into Word (formatting kept) and Notepad (plain) | |
| 5 | Take a screenshot (Win+Shift+S); it appears as a picture; preview and Edit the picture work | |
| 6 | Copy files in Explorer; the row says "n copied files"; pasting into another folder copies them | |
| 7 | Copy a password from a password manager: it is not recorded; copy `4111 1111 1111 1111`: recorded, then removed after 60 s | |
| 8 | Tray icon: right-click menu, pause (icon changes), resume | |
| 9 | Settings > Shortcuts: click a box and press new keys; the shortcut works; a taken shortcut is reported | |
| 10 | Search: words, "phrase", ~typo, re:, app:, type:, date: — and the words are highlighted | |
| 11 | More > Delete everything, then Undo is not offered (it is gone for good) | |
| 12 | Dark and light themes; 125 %/150 % scaling; a second monitor | |
| 13 | Narrator (Win+Ctrl+Enter) reads the list rows and the buttons | |
| 14 | More > Update to new version... against the published update file | |
| 15 | Uninstall: asks about your history; "No" keeps it | |
