"""The Windows app's toolbar on a real Windows (.github/workflows/windows-ui.yml): opens a 3-page PDF, finds the two
rotate buttons on the screen by their colour (orange, colourful toolbar icons), clicks "rotate right" (the page shown),
then Shift+clicks "rotate left" (every page), saves with Ctrl+S and checks the saved file: page 1 at 0 degrees, pages
2 and 3 at 270. Pictures of the screen go into the output folder. Usage: uicheck.py FeatherPDF.exe in.pdf out-folder"""
import ctypes, os, subprocess, sys, time
from ctypes import wintypes
from PIL import ImageGrab
import pikepdf

exe, pdf, out = sys.argv[1:4]
os.makedirs(out, exist_ok=True)
u = ctypes.windll.user32
u.SetProcessDPIAware()
fails = 0
def check(what, ok):
    global fails
    print(("  ok   " if ok else "  FAIL ") + what, flush=True)
    fails += 0 if ok else 1

def shot(name, log=False):
    img = ImageGrab.grab()
    img.save(os.path.join(out, name + ".png"))
    if log:   # into the log too, small, for checking by eye without downloading the pictures
        import base64, io
        small = img.convert("RGB"); small.thumbnail((900, 700))
        b = io.BytesIO(); small.save(b, "JPEG", quality=55)
        print(f"SCREENSHOT-BEGIN {name}\n{base64.b64encode(b.getvalue()).decode()}\nSCREENSHOT-END", flush=True)
    return img

def window():
    found = []
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(h, _):
        n = u.GetWindowTextLengthW(h)
        b = ctypes.create_unicode_buffer(n + 1); u.GetWindowTextW(h, b, n + 1)
        if u.IsWindowVisible(h) and "Feather PDF" in b.value: found.append((h, b.value))
        return True
    u.EnumWindows(each, 0)
    return found

def close_app(proc):
    for h, _ in window(): u.PostMessageW(h, 0x0010, 0, 0)   # WM_CLOSE
    try: proc.wait(timeout=15)
    except Exception: proc.kill()
    time.sleep(1)

def click(x, y, shift=False):
    u.SetCursorPos(x, y); time.sleep(0.3)
    if shift: u.keybd_event(0x10, 0, 0, 0)
    u.mouse_event(2, 0, 0, 0, 0); time.sleep(0.05); u.mouse_event(4, 0, 0, 0, 0)
    if shift: time.sleep(0.05); u.keybd_event(0x10, 0, 2, 0)
    time.sleep(2)

def orange_buttons(img):
    """The centres of the orange icons in the toolbar (top of the screen), left to right."""
    w, h = img.size
    px = img.convert("RGB").load()
    pts = [(x, y) for y in range(0, min(160, h)) for x in range(w)
           if abs(px[x, y][0] - 0xD9) < 24 and abs(px[x, y][1] - 0x77) < 24 and abs(px[x, y][2] - 0x06) < 40]
    groups = []
    for x, y in sorted(pts):
        if groups and x - groups[-1][-1][0] <= 6: groups[-1].append((x, y))
        else: groups.append([(x, y)])
    groups = [g for g in groups if len(g) >= 15]
    return [(sum(p[0] for p in g) // len(g), sum(p[1] for p in g) // len(g)) for g in groups]

app = subprocess.Popen([exe, pdf])
for _ in range(60):
    time.sleep(1)
    if window(): break
time.sleep(4)
wins = window()
check(f"the window opened ({wins[0][1] if wins else 'none'})", bool(wins))
if wins:
    h = wins[0][0]
    u.ShowWindow(h, 3); u.SetForegroundWindow(h); time.sleep(3)
img = shot("01-open", log=True)
btns = orange_buttons(img)
print("  note orange icons at", btns, flush=True)
check("two rotate buttons in the toolbar", len(btns) == 2)
if len(btns) == 2:
    (lx, ly), (rx, ry) = btns
    u.SetCursorPos(rx, ry); time.sleep(2.5); shot("02-tooltip", log=True)
    click(rx, ry)
    shot("03-rotated-right")
    click(lx, ly, shift=True)
    shot("04-all-left", log=True)
    u.keybd_event(0x11, 0, 0, 0); u.keybd_event(0x53, 0, 0, 0); u.keybd_event(0x53, 0, 2, 0); u.keybd_event(0x11, 0, 2, 0)
    time.sleep(3)
    shot("05-saved")
    rot = [int(p.obj.get("/Rotate", 0)) % 360 for p in pikepdf.open(pdf).pages]
    check(f"the saved pages are turned as asked: {rot}", rot == [0, 270, 270])
close_app(app)

# ---- the Move tool: Ctrl+click adds to the selection; a box drawn picks everything it touches, each whole ----
def key(*codes):
    for c in codes: u.keybd_event(c, 0, 0, 0)
    for c in reversed(codes): u.keybd_event(c, 0, 2, 0)
    time.sleep(0.4)

def typed(text):
    for ch in text:
        vk = u.VkKeyScanW(ord(ch)) & 0xFF
        shift = (u.VkKeyScanW(ord(ch)) >> 8) & 1
        key(*( [0x10, vk] if shift else [vk] ))

def page_map(img):
    """Where the page is: from the test page's red band (595 points wide, its top edge the page's top, 842)."""
    w, h = img.size
    px = img.convert("RGB").load()
    red = lambda c: c[0] > 170 and c[1] < 80 and c[2] < 80
    rows = [y for y in range(0, min(h, 500)) if sum(1 for x in range(0, w, 4) if red(px[x, y])) > w // 16]
    if not rows: return None
    y0 = rows[0]
    xs = [x for x in range(w) if red(px[x, y0 + 3])]
    left, right = min(xs), max(xs)
    s = (right - left + 1) / 595.0
    return lambda x, y: (int(left + x * s), int(y0 + (842 - y) * s))

def text_of(path):
    from pdfminer.high_level import extract_text
    return extract_text(path)

import shutil
for scenario in ("ctrl", "box"):
    work = os.path.join(out, f"move-{scenario}.pdf")
    shutil.copy(sys.argv[4] if len(sys.argv) > 4 else pdf, work)
    app = subprocess.Popen([exe, work])
    for _ in range(60):
        time.sleep(1)
        if window(): break
    time.sleep(4)
    h = window()[0][0] if window() else None
    if h: u.ShowWindow(h, 3); u.SetForegroundWindow(h); time.sleep(3)
    shot(f"10-{scenario}-open")
    key(0x11, 0x4B)                       # Ctrl+K: the command palette
    typed("Move or resize"); time.sleep(0.5); key(0x0D)
    time.sleep(2)
    # (the Move tool shows the editing row, which moves and zooms the page: where it is, found now)
    to = page_map(shot(f"10-{scenario}-tool", log=True))
    check(f"{scenario}: the page is found on the screen", to is not None)
    if not to: close_app(app); continue
    if scenario == "ctrl":
        click(*to(110, 765))                  # the heading
        u.SetCursorPos(*to(160, 703)); time.sleep(0.3)
        u.keybd_event(0x11, 0, 0, 0); u.mouse_event(2, 0, 0, 0, 0); time.sleep(0.05); u.mouse_event(4, 0, 0, 0, 0); u.keybd_event(0x11, 0, 2, 0)
        time.sleep(2)
        shot("11-ctrl-picked", log=True)
    else:
        (x0, y0), (x1, y1) = to(85, 584), to(300, 448)
        u.SetCursorPos(x0, y0); time.sleep(0.3); u.mouse_event(2, 0, 0, 0, 0)
        for k in range(1, 21):
            u.SetCursorPos(x0 + (x1 - x0) * k // 20, y0 + (y1 - y0) * k // 20); time.sleep(0.03)
        u.mouse_event(4, 0, 0, 0, 0); time.sleep(2.5)
        shot("12-box-picked", log=True)
    key(0x2E); time.sleep(1.5)            # Delete
    key(0x11, 0x53); time.sleep(3)        # Ctrl+S
    shot(f"13-{scenario}-deleted", log=True)
    close_app(app)
    t = text_of(work)
    print("  note saved text: " + " | ".join(l for l in t.splitlines() if l.strip())[:600], flush=True)
    if scenario == "ctrl":
        check("Ctrl+click: the heading and the paragraph clicked are deleted together, the rest kept",
              "Quarterly Report" not in [l.strip() for l in t.splitlines()] and "Sales rose" not in t and "Online orders" in t and "Next steps" in t)
    else:
        check("a box drawn: the chart's labels it touched are deleted, the text beside it kept",
              "Jul" not in t and "Sep" not in t and "Next steps" in t and "Sales by month" in t and "Online orders" in t)

# ---- the toolbar's other buttons: thumbnails and bookmarks, print, fit, night colours, full screen ----
def away():   # the pointer moved off the toolbar, so no tooltip covers the page being measured
    u.SetCursorPos(500, u.GetSystemMetrics(1) - 60); time.sleep(1.2)

def pixel(img, xy):
    return img.convert("RGB").getpixel(xy)

def page_box(img):
    """The red band's left and right ends on the screen (the page's width)."""
    w, h = img.size
    px = img.convert("RGB").load()
    red = lambda c: c[0] > 150 and c[1] < 90 and c[2] < 90
    for y in range(80, min(h, 500)):
        xs = [x for x in range(0, w, 2) if red(px[x, y])]
        if len(xs) > w // 12: return min(xs), max(xs), y
    return None

work = os.path.join(out, "buttons.pdf")
shutil.copy(pdf, work)
app = subprocess.Popen([exe, work])
for _ in range(60):
    time.sleep(1)
    if window(): break
time.sleep(4)
h = window()[0][0] if window() else None
if h: u.ShowWindow(h, 3); u.SetForegroundWindow(h); time.sleep(3)
img = shot("20-buttons", log=True)
btns = orange_buttons(img)
box0 = page_box(img)
check(f"buttons: the rotate buttons and the page are found ({btns}, {box0})", len(btns) == 2 and box0 is not None)
if len(btns) == 2 and box0:
    (lx, by), (rx, _) = btns
    # (positions from the toolbar's layout: 36-pixel icons, 13-pixel separators)
    sidebar, printer = (26, by), (147, by)
    fit, night, full = (lx - 49, by), (rx + 49, by), (rx + 85, by)
    click(*sidebar); time.sleep(1.5)
    away()
    box1 = page_box(shot("21-sidebar", log=True))
    check(f"the thumbnails button shows the sidebar: the page moves right ({box0[0]} -> {box1[0] if box1 else None})", box1 is not None and box1[0] > box0[0] + 40)
    click(*sidebar); time.sleep(1.5)
    away()
    box2 = page_box(shot("22-sidebar-hidden", log=True))
    check(f"and hides it again ({box2})", box2 is not None and abs(box2[0] - box0[0]) < 12)
    click(*fit); time.sleep(1.5)
    away()
    box3 = page_box(shot("23-fit-page", log=True))
    check(f"the fit button shows the whole page: narrower ({box0[1]-box0[0]} -> {box3[1]-box3[0] if box3 else None})", box3 is not None and (box3[1] - box3[0]) < (box0[1] - box0[0]) * 0.9)
    click(*fit); time.sleep(1.5)
    away()
    box4 = page_box(shot("24-fit-width", log=True))
    check(f"and the width again ({box4})", box4 is not None and abs((box4[1] - box4[0]) - (box0[1] - box0[0])) < 12)
    probe = ((box0[0] + box0[1]) // 2, box0[2] + 420)   # white paper below the text
    away()
    before = pixel(shot("25-normal"), probe)
    click(*night); time.sleep(2)
    away()
    after = pixel(shot("26-night", log=True), probe)
    check(f"the night button darkens the page ({before} -> {after})", sum(before) > 600 and sum(after) < 300)
    click(*night); time.sleep(2)
    away()
    back = pixel(shot("27-normal-again"), probe)
    check(f"and back to normal ({back})", sum(back) > 600)
    click(*full); time.sleep(2.5)
    fs = shot("28-full-screen", log=True)
    check("the full screen button hides the toolbar", len(orange_buttons(fs)) == 0)
    key(0x1B); time.sleep(2)
    check("Esc brings it back", len(orange_buttons(shot("29-full-screen-off"))) == 2)
    before_titles = {t for _, t in window()}
    click(*printer); time.sleep(4)
    shot("30-print", log=True)
    found = []
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(hh, _):
        n = u.GetWindowTextLengthW(hh)
        b = ctypes.create_unicode_buffer(n + 1); u.GetWindowTextW(hh, b, n + 1)
        if u.IsWindowVisible(hh) and "print" in b.value.lower(): found.append((hh, b.value))
        return True
    u.EnumWindows(each, 0)
    check(f"the print button opens the print window ({[t for _, t in found]})", len(found) > 0)
    # booklet and poster: chosen under Pages per sheet; the status says what prints, the preview shows the sheets
    u.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]; u.FindWindowW.restype = wintypes.HWND
    u.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]; u.GetDlgItem.restype = wintypes.HWND
    u.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]; u.SendMessageW.restype = ctypes.c_ssize_t
    pw = u.FindWindowW("FeatherPrint", None)
    def status():
        hs = u.GetDlgItem(pw, 213)
        n = u.SendMessageW(hs, 0x000E, 0, 0); b = ctypes.create_unicode_buffer(n + 1); u.SendMessageW(hs, 0x000D, n + 1, ctypes.addressof(b))
        return b.value.replace("\r", " ").replace("\n", " | ")
    def choose(cid, i):
        c = u.GetDlgItem(pw, cid)
        u.SendMessageW(c, 0x014E, i, 0)                                    # CB_SETCURSEL
        u.SendMessageW(pw, 0x0111, (1 << 16) | cid, c); time.sleep(3)      # WM_COMMAND, CBN_SELCHANGE
    if pw:
        choose(208, 5)                                                     # Pages per sheet: Booklet
        st = status(); shot("31-print-booklet", log=True)
        check(f"print: a booklet of the pages, on sheets folded in the middle ({st[:140]!r})", "Booklet of" in st and "fold" in st and "sheet" in st)
        choose(208, 6)                                                     # Poster
        st = status(); shot("32-print-poster", log=True)
        check(f"print: a poster of the current page, two sheets wide ({st[:140]!r})", "Poster of page 1: 2 \u00d7" in st)
        choose(219, 1)                                                     # Poster size: 3 sheets wide
        st = status()
        check(f"print: three sheets wide ({st[:140]!r})", "Poster of page 1: 3 \u00d7" in st)
        choose(208, 0)
        st = status()
        check(f"print: back to one page per sheet ({st[:100]!r})", "Booklet" not in st and "Poster" not in st)
    for hh, _ in found: u.PostMessageW(hh, 0x0010, 0, 0)
    time.sleep(2)
close_app(app)

# ---- Scan to PDF: two pages from "the scanner" (FEATHER_SCAN_TEST: pictures in its place), then the real path ----
u.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]; u.FindWindowW.restype = wintypes.HWND
u.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]; u.GetDlgItem.restype = wintypes.HWND

boxlog = os.path.join(out, "boxes.txt")   # the app's message boxes draw their words themselves: it writes them here
os.environ["FEATHER_UI_BOXLOG"] = boxlog

def box(title="Scan to PDF"):
    """The app's message box with this title on the screen, and its words (the last such box it wrote): (None, "")."""
    hh = u.FindWindowW("FeatherMessageBox", title) or u.FindWindowW("#32770", title)
    if not hh: return None, ""
    words = ""
    if os.path.exists(boxlog):
        for line in open(boxlog, encoding="utf-8", errors="replace").read().splitlines():
            if line.startswith(title + "|"): words = line[len(title) + 1:]
    return hh, words

def visible_windows():
    """Every visible top-level window: (class, title, process id), for the log when a box is not found."""
    out = []
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(hh, _):
        if u.IsWindowVisible(hh):
            cls = ctypes.create_unicode_buffer(128); u.GetClassNameW(hh, cls, 128)
            n = u.GetWindowTextLengthW(hh); b = ctypes.create_unicode_buffer(n + 1); u.GetWindowTextW(hh, b, n + 1)
            pid = wintypes.DWORD(); u.GetWindowThreadProcessId(hh, ctypes.byref(pid))
            out.append((cls.value, b.value, pid.value))
        return True
    u.EnumWindows(each, 0)
    return out

def wait_dialog(words, seconds=20, title="Scan to PDF"):
    hh, t = None, ""
    for _ in range(seconds * 2):
        hh, t = box(title)
        if hh and words.lower() in t.lower(): return hh, t
        time.sleep(0.5)
    print(f"  note looked for {title!r} with {words!r}: found {hh} {t!r}; windows: {visible_windows()}", flush=True)
    return None, t

def start(env=None):
    p = subprocess.Popen([exe], env=env)
    for _ in range(60):
        time.sleep(1)
        if window(): break
    time.sleep(3)
    hh = window()[0][0] if window() else None
    if hh: u.ShowWindow(hh, 3); u.SetForegroundWindow(hh); time.sleep(2)
    return p

from PIL import Image as PImage, ImageDraw
pics = []
for i, col in enumerate([(200, 30, 30), (30, 30, 200)]):
    im = PImage.new("RGB", (1275, 1650), (250, 250, 245)); ImageDraw.Draw(im).rectangle([100, 100, 1175, 250], fill=col)
    pth = os.path.join(out, f"scan{i + 1}.jpg"); im.save(pth, quality=85); pics.append(pth)
saved = os.path.join(out, "scanned.pdf")
app = start(dict(os.environ, FEATHER_SCAN_TEST=";".join(pics), FEATHER_SCAN_TEST_DPI="150", FEATHER_SCAN_TEST_SAVE=saved))
key(0x11, 0x4B); typed("Scan to PDF"); time.sleep(0.5); key(0x0D)
hh, t = wait_dialog("Page 1 is scanned")
shot("40-scan-page1", log=True)
check(f"scan: page 1 is scanned and the next page is offered ({t[:120]})", hh is not None)
key(0x0D)                                   # Yes: the next page
hh, t = wait_dialog("Page 2 is scanned")
check(f"scan: page 2 with the same settings ({t[:120]})", hh is not None)
key(0x4E); time.sleep(4)                    # No: make the PDF
hh, t = wait_dialog("Recognise the text", 4)
if hh: key(0x4E); time.sleep(1)             # (when the build has text recognition: not now)
shot("41-scanned", log=True)
ok = False
try:
    with pikepdf.open(saved) as sp:
        boxes = [[float(x) for x in pg.MediaBox] for pg in sp.pages]
        jpeg = all(list(pg.images.values())[0].Filter == "/DCTDecode" for pg in sp.pages)
        print(f"  note scanned PDF: {boxes} jpeg={jpeg}", flush=True)
        ok = len(boxes) == 2 and all(abs(b[2] - 612) < 1 and abs(b[3] - 792) < 1 for b in boxes) and jpeg
except Exception as e:
    print(f"  note scanned PDF not readable: {e}", flush=True)
check("scan: a new 2-page PDF, each page Letter size (1275 x 1650 at 150 dpi), the JPEGs kept", ok)
close_app(app)

app = start()                                # the real path: Windows Image Acquisition, and no scanner on this PC
key(0x11, 0x4B); typed("Scan to PDF"); time.sleep(0.5); key(0x0D)
hh, t = wait_dialog("scan", 25)
shot("42-no-scanner", log=True)
print(f"  note the message: {t}", flush=True)
check("scan with no scanner: a message says why", hh is not None and ("No scanner was found" in t or "Windows Image Acquisition" in t or "could not scan" in t))
if hh: key(0x0D); time.sleep(1)
hh, _ = box()
if hh: u.PostMessageW(hh, 0x0010, 0, 0)
close_app(app)

# ---- Blur out: Find and blur out from the command palette, then saved: the words gone, the rest kept ----
work = os.path.join(out, "blur.pdf")
shutil.copy(pdf, work)
app = subprocess.Popen([exe, work])
for _ in range(60):
    time.sleep(1)
    if window(): break
time.sleep(3)
hh = window()[0][0] if window() else None
if hh: u.ShowWindow(hh, 3); u.SetForegroundWindow(hh); time.sleep(2)
key(0x11, 0x4B); typed("Find and blur out"); time.sleep(0.5); key(0x0D); time.sleep(2)
typed("Sales rose"); key(0x0D)
hh, t = wait_dialog("Blur them all out", 15, "Find and blur out")
check(f"blur: the words are found and the blur asked for ({t[:100]})", hh is not None)
key(0x0D); time.sleep(3)                      # Yes
shot("50-blurred", log=True)
key(0x11, 0x53); time.sleep(3)                # Ctrl+S
close_app(app)
t = text_of(work)
check("blur: saved, the words are gone from the file, the rest of the page kept", "Sales rose" not in t and "Online orders" in t and "Next steps" in t)

# ---- the wheel in Fit page: two pages turns a spread a notch, one page a page (spreads.pdf: a colour band a page) ----
COLOURS = [(217, 26, 26), (26, 179, 26), (26, 51, 217), (242, 140, 0), (140, 26, 166), (0, 179, 191)]
def pages_shown(img):
    """The pages whose colour band is on the screen (from 1)."""
    small = img.convert("RGB").resize((img.width // 4, img.height // 4))
    px = small.load()
    counts = [0] * len(COLOURS)
    for y in range(130 // 4, small.height - 60 // 4):   # (below the toolbar, above the status bar: icons are colourful too)
        for x in range(small.width):
            c = px[x, y]
            for i, k in enumerate(COLOURS):
                if abs(c[0] - k[0]) < 28 and abs(c[1] - k[1]) < 28 and abs(c[2] - k[2]) < 28: counts[i] += 1
    return [i + 1 for i, n in enumerate(counts) if n > 500]

def wheel(notches):
    wr = wintypes.RECT(); u.GetWindowRect(window()[0][0], ctypes.byref(wr))
    u.SetCursorPos((wr.left + wr.right) // 2, (wr.top + wr.bottom) // 2); time.sleep(0.3)
    u.mouse_event(0x0800, 0, 0, ctypes.c_uint32(notches * 120 & 0xFFFFFFFF).value, 0)   # MOUSEEVENTF_WHEEL
    time.sleep(1.5)

spreads = os.path.join(os.path.dirname(pdf), "spreads.pdf")
if os.path.exists(spreads):
    work = os.path.join(out, "spreads.pdf")
    shutil.copy(spreads, work)
    app = subprocess.Popen([exe, work])
    for _ in range(60):
        time.sleep(1)
        if window(): break
    time.sleep(3)
    hh = window()[0][0] if window() else None
    if hh: u.ShowWindow(hh, 3); u.SetForegroundWindow(hh); time.sleep(2)
    for layout, want in (("Page layout: two pages", [[1, 2], [3, 4], [5, 6], [3, 4]]), ("Page layout: single page", [[1], [2], [3], [2]])):
        key(0x11, 0x4B); typed(layout); time.sleep(0.5); key(0x0D); time.sleep(1.5)
        key(0x11, 0x4B); typed("Fit page"); time.sleep(0.5); key(0x0D); time.sleep(1.5)
        key(0x24); time.sleep(1.5)   # Home: the first page
        seen = [pages_shown(shot(f"60-{layout[13:16]}-0"))]
        for k, n in enumerate((-1, -1, 1)):
            wheel(n); seen.append(pages_shown(shot(f"60-{layout[13:16]}-{k + 1}", log=k == 0)))
        check(f"{layout}, Fit page: each wheel notch turns {'a spread' if 'two' in layout else 'a page'} ({seen})", seen == want)
    close_app(app)
else:
    print("  note spreads.pdf not there: the wheel check was not run", flush=True)

# ---- Comments and review: the list, filters, a reply, resolved; kept in the file when saved ----
def open_app(path):
    p = subprocess.Popen([exe, path])
    for _ in range(60):
        time.sleep(1)
        if window(): break
    time.sleep(3)
    hh = window()[0][0] if window() else None
    if hh: u.ShowWindow(hh, 3); u.SetForegroundWindow(hh); time.sleep(2)
    return p

u.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]; u.SendMessageW.restype = ctypes.c_ssize_t
u.SetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPCWSTR]
def set_text(hh, t):   # WM_SETTEXT (SetWindowTextW cannot change a control in another process)
    b = ctypes.create_unicode_buffer(t); u.SendMessageW(hh, 0x000C, 0, ctypes.addressof(b))
def text_in(hh):
    n = u.SendMessageW(hh, 0x000E, 0, 0)                       # WM_GETTEXTLENGTH
    b = ctypes.create_unicode_buffer(n + 1); u.SendMessageW(hh, 0x000D, n + 1, ctypes.addressof(b))   # WM_GETTEXT
    return b.value

work = os.path.join(out, "comments.pdf")
with pikepdf.open(pdf) as src:
    for i, (pg, who, words) in enumerate([(0, "Asha", "Check the total"), (0, "Ravi", "Typo in the heading"), (1, "Asha", "Move this picture")]):
        a = src.make_indirect(pikepdf.Dictionary(Type=pikepdf.Name.Annot, Subtype=pikepdf.Name.Text, Rect=[60 + 40 * i, 700, 80 + 40 * i, 720],
                                                 Contents=words, T=who, F=4, Name=pikepdf.Name.Comment))
        page = src.pages[pg]
        if "/Annots" not in page.obj: page.obj.Annots = pikepdf.Array()
        page.obj.Annots.append(a)
    src.save(work)
app = open_app(work)
key(0x11, 0x4B); typed("Comments and review"); time.sleep(0.5); key(0x0D); time.sleep(3)
dlg = u.FindWindowW("#32770", "Comments and review")
shot("70-comments", log=True)
check("comments: the Comments window opens", bool(dlg))
if dlg:
    lst = u.GetDlgItem(dlg, 606)
    count = lambda: u.SendMessageW(lst, 0x1004, 0, 0)          # LVM_GETITEMCOUNT
    check(f"comments: all three listed ({count()})", count() == 3)
    author = u.GetDlgItem(dlg, 601)
    def pick(combo, cid, i):
        u.SendMessageW(combo, 0x014E, i, 0)                      # CB_SETCURSEL
        u.SendMessageW(dlg, 0x0111, (1 << 16) | cid, combo); time.sleep(1)   # WM_COMMAND, CBN_SELCHANGE
    pick(author, 601, 2)                                         # Everyone, Asha, Ravi
    shot("71-comments-by-ravi")
    check(f"comments: filtered by author, one left ({count()})", count() == 1)
    pick(author, 601, 0)
    find = u.GetDlgItem(dlg, 604)
    set_text(find, "picture"); time.sleep(1)
    check(f"comments: filtered by words, one left ({count()})", count() == 1)
    set_text(find, ""); time.sleep(1)
    check(f"comments: the filter cleared, all three again ({count()})", count() == 3)
    set_text(u.GetDlgItem(dlg, 609), "Fixed in the next version"); time.sleep(0.5)
    u.SendMessageW(u.GetDlgItem(dlg, 610), 0x00F5, 0, 0); time.sleep(2)    # BM_CLICK: Reply
    thread = text_in(u.GetDlgItem(dlg, 607))
    check(f"comments: the reply shows in the thread ({thread[:160]!r})", "Fixed in the next version" in thread)
    u.SendMessageW(u.GetDlgItem(dlg, 612), 0x00F5, 0, 0); time.sleep(2)    # Mark resolved
    thread = text_in(u.GetDlgItem(dlg, 607))
    shot("72-comments-resolved", log=True)
    check(f"comments: marked resolved ({thread[-60:]!r})", "Resolved" in thread and text_in(u.GetDlgItem(dlg, 612)) == "Reopen")
    pick(u.GetDlgItem(dlg, 600), 600, 1)                         # Show: Open
    check(f"comments: the open ones, two left ({count()})", count() == 2)
    u.SendMessageW(u.GetDlgItem(dlg, 2), 0x00F5, 0, 0); time.sleep(1.5)    # Close
key(0x11, 0x53); time.sleep(3)                                   # Ctrl+S
close_app(app)
ok = False
try:
    with pikepdf.open(work) as sp:
        a = [x for pg in sp.pages for x in pg.get("/Annots", [])]
        rep = [x for x in a if "/IRT" in x and "/State" not in x]
        mk = [x for x in a if str(x.get("/StateModel", "")) == "Marked"]
        print(f"  note saved: {len(a)} annotations, replies {[str(x.Contents) for x in rep]}, marked {[str(x.State) for x in mk]}", flush=True)
        ok = len(rep) == 1 and str(rep[0].Contents) == "Fixed in the next version" and len(mk) == 1 and str(mk[0].State) == "Marked"
except Exception as e:
    print(f"  note comments.pdf not readable: {e}", flush=True)
check("comments: the reply and the resolved mark are kept in the saved file", ok)

# ---- E-invoice: an ordinary invoice made into a Factur-X PDF/A-3 from the command palette, then read back ----
invoice, made = os.path.join(out, "invoice.pdf"), os.path.join(out, "einvoice.pdf")
subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "make_invoice.py"), invoice], capture_output=True)
check("e-invoice: the sample invoice was made", os.path.exists(invoice))
if os.path.exists(invoice):
    p = subprocess.Popen([exe, invoice], env=dict(os.environ, FEATHER_UI_EINVOICE_TO=made))
    for _ in range(60):
        time.sleep(1)
        if window(): break
    time.sleep(3)
    hh = window()[0][0] if window() else None
    if hh: u.ShowWindow(hh, 3); u.SetForegroundWindow(hh); time.sleep(2)
    key(0x11, 0x4B); typed("E-invoice"); time.sleep(0.5); key(0x0D); time.sleep(4)
    dlg = u.FindWindowW("#32770", "Make an e-invoice (Factur-X / ZUGFeRD)")
    shot("80-einvoice-form", log=True)
    check("e-invoice: the form to make one opens", bool(dlg))
    if dlg:
        form = text_in(u.GetDlgItem(dlg, 501))
        check(f"e-invoice: the invoice read from the page ({form[:60]!r}, {form.count(chr(10) + 'Line: ')} lines)",
              "Invoice number: 2024-017" in form and form.count("\nLine: ") == 3)
        u.SendMessageW(u.GetDlgItem(dlg, 1), 0x00F5, 0, 0); time.sleep(8)    # BM_CLICK: Make
    ok = False
    try:
        with pikepdf.open(made) as fx:
            fs = fx.attachments["factur-x.xml"].obj
            xml = fx.attachments["factur-x.xml"].get_file().read_bytes()
            ok = fs.AFRelationship == "/Alternative" and fx.open_metadata().get("pdfaid:part") == "3" and b"<ram:GrandTotalAmount>2820.30</ram:GrandTotalAmount>" in xml
    except Exception as e:
        print(f"  note einvoice.pdf not readable: {e}", flush=True)
    check("e-invoice: made, a PDF/A-3 with factur-x.xml as its Alternative, the total 2820.30", ok)
    shot("81-einvoice-opened")
    key(0x11, 0x4B); typed("E-invoice"); time.sleep(0.5); key(0x0D); time.sleep(4)   # the made file, opened in a tab
    dlg = u.FindWindowW("#32770", "E-invoice")
    shot("82-einvoice", log=True)
    check("e-invoice: read back, the view opens", bool(dlg))
    if dlg: u.SendMessageW(u.GetDlgItem(dlg, 2), 0x00F5, 0, 0); time.sleep(1)   # Cancel
    close_app(p)

# ---- Accessible PDFs (PDF/UA): the tags dialog, a picture described, tagged, the PDF/UA report, saved ----
ua = os.path.join(out, "ua.pdf")
subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "make_ua_sample.py"), ua], capture_output=True)
check("pdf/ua: the sample report was made", os.path.exists(ua))
if os.path.exists(ua):
    p = open_app(ua)
    key(0x11, 0x4B); typed("PDF/UA"); time.sleep(0.5); key(0x0D); time.sleep(4)
    dlg = u.FindWindowW("#32770", "Tags for accessibility (PDF/UA)")
    shot("90-pdfua-plan", log=True)
    check("pdf/ua: the tags dialog opens", bool(dlg))
    if dlg:
        plan = text_in(u.GetDlgItem(dlg, 501))
        check(f"pdf/ua: the plan read from the pages ({plan[:80]!r})",
              "#1 Heading 1: Annual Safety Report" in plan and "#7 Figure:" in plan and "#10 Table:" in plan and "Harbour Works" not in plan)
        set_text(u.GetDlgItem(dlg, 501), plan.replace("#7 Figure:", "#7 Figure: A bar chart: incidents fell in each quarter")); time.sleep(0.5)
        u.SendMessageW(u.GetDlgItem(dlg, 1), 0x00F5, 0, 0); time.sleep(10)   # BM_CLICK: Tag
    hh, words = wait_dialog("Tagged", 30, "Tags for accessibility")
    shot("91-pdfua-tagged", log=True)
    check(f"pdf/ua: tagged ({words[:160]!r})", bool(hh) and "described" in words)
    if hh: u.PostMessageW(hh, 0x0010, 0, 0); time.sleep(1.5)
    shot("92-pdfua-report")
    key(0x11, 0x09); time.sleep(1.5)                       # Ctrl+Tab: back from the report to the tagged file
    key(0x11, 0x53); time.sleep(3)                         # Ctrl+S
    close_app(p)
    ok = False
    try:
        with pikepdf.open(ua) as tp:
            kids = list(tp.Root.StructTreeRoot.K.K)
            fig = [k for k in kids if k.S == "/Figure"]
            ok = tp.Root.MarkInfo.Marked == True and tp.open_metadata().get("pdfuaid:part") == "1" and len(fig) == 1 and \
                 str(fig[0].Alt) == "A bar chart: incidents fell in each quarter" and str(kids[0].S) == "/H1"
            print(f"  note saved tags: {[str(k.S) for k in kids]}", flush=True)
    except Exception as e:
        print(f"  note ua.pdf not readable: {e}", flush=True)
    check("pdf/ua: saved with its tags, the description and PDF/UA in the metadata", ok)

print("ALL PASSED" if fails == 0 else f"{fails} FAILED", flush=True)
sys.exit(1 if fails else 0)
