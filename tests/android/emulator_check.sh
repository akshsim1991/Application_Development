#!/usr/bin/env bash
# Installs the APK on a running emulator and runs the app's build check (SelfTest.kt): it opens a document from the
# app's folder, edits a paragraph, highlights, adds a note, draws with touches, finds, switches to night colours, undoes,
# redoes and saves, taking pictures of the screen; then exports as PowerPoint and pictures, blurs out words, a heading and
# a chart, finds sensitive information and redacts it, and scans a photograph of a page (in place of the camera's) to a
# PDF. Then the saved files are checked from outside.
# Usage: tests/android/emulator_check.sh app.apk out-folder
set -uo pipefail
apk="$1"; out="$2"
root="$(cd "$(dirname "$0")/../.." && pwd)"
pkg=com.featherpdf.android
dir=/storage/emulated/0/Android/data/$pkg/files
mkdir -p "$out"
adb wait-for-device
adb install -r "$apk" || { echo "FAIL the APK does not install"; exit 1; }
adb shell am start -W -n $pkg/.MainActivity >/dev/null
sleep 4
adb exec-out screencap -p > "$out/00-start.png"
python3 "$root/tests/android/make_test_pdf.py" "$out/in.pdf"
# a photograph of a printed page for Scan to PDF: the page (A4 in shape) turned a little on a dark desk; its corners in
# the photograph's pixels for the test
corners=$(python3 - "$out/camera.jpg" <<'PY'
import math, sys
from PIL import Image, ImageDraw, ImageFont
page = Image.new("RGB", (707, 1000), (246, 244, 238))
d = ImageDraw.Draw(page)
try: font = ImageFont.truetype("DejaVuSans.ttf", 34)
except OSError: font = ImageFont.load_default()
d.text((60, 70), "Delivery note 4471", fill=(20, 20, 20), font=font)
for i in range(14): d.rectangle((60, 160 + i * 52, 60 + (i * 37) % 420 + 160, 178 + i * 52), fill=(70, 70, 70))
angle = 7
turned = page.convert("RGBA").rotate(angle, expand=True, resample=Image.BICUBIC)
photo = Image.new("RGB", (1200, 1500), (52, 46, 40))
ox, oy = (photo.width - turned.width) // 2, (photo.height - turned.height) // 2
photo.paste(turned, (ox, oy), turned)
photo.save(sys.argv[1], quality=90)
a = math.radians(angle); cx, cy = page.width / 2, page.height / 2; tx, ty = turned.width / 2, turned.height / 2
pts = []
for x, y in [(0, 0), (page.width, 0), (page.width, page.height), (0, page.height)]:   # top left, top right, bottom right, bottom left
    dx, dy = x - cx, y - cy   # PIL turns counterclockwise as seen (y down)
    pts += [ox + tx + dx * math.cos(a) + dy * math.sin(a), oy + ty - dx * math.sin(a) + dy * math.cos(a)]
print(" ".join(f"{v:.1f}" for v in pts))
PY
)
echo "note the photograph's page corners: $corners"
adb shell mkdir -p "$dir"
adb push "$out/in.pdf" "$dir/in.pdf" >/dev/null
adb push "$out/camera.jpg" "$dir/camera.jpg" >/dev/null
python3 "$root/tests/make_invoice.py" "$out/invoice.pdf" >/dev/null && adb push "$out/invoice.pdf" "$dir/invoice.pdf" >/dev/null
python3 "$root/tests/make_ua_sample.py" "$out/ua.pdf" >/dev/null && adb push "$out/ua.pdf" "$dir/ua.pdf" >/dev/null
adb shell rm -rf "$dir/selftest"
adb logcat -c
adb shell am start -W -n $pkg/.ViewerActivity \
  --es com.featherpdf.path "$dir/in.pdf" --es com.featherpdf.selftest "$dir/selftest" \
  --es com.featherpdf.selftest.at "'0 100 700'" --es com.featherpdf.selftest.sweep "'0 72 765 250 765'" \
  --es com.featherpdf.selftest.append "'Edited on Android.'" \
  --es com.featherpdf.selftest.scan "$dir/camera.jpg" --es com.featherpdf.selftest.corners "'$corners'" >/dev/null
# (adb shell hands the words to the phone's shell as one line: a value with spaces is quoted again for it, or am start
# stops at its second word and every extra after it is lost)
done=0
for i in $(seq 1 150); do
  if adb shell cat "$dir/selftest/report.txt" 2>/dev/null | grep -q DONE; then done=1; break; fi
  [ "$i" = 8 ] && adb exec-out screencap -p > "$out/00-running.png"
  sleep 2
done
adb pull "$dir/selftest" "$out/" >/dev/null 2>&1
# Android's print window, opened on the booklet's sheets by the last step
sleep 6
adb exec-out screencap -p > "$out/09-print.png"
adb shell uiautomator dump /sdcard/print-ui.xml >/dev/null 2>&1; adb pull /sdcard/print-ui.xml "$out/print-ui.xml" >/dev/null 2>&1
adb shell input keyevent 4; sleep 1; adb shell input keyevent 4
adb logcat -d > "$out/logcat.txt" 2>/dev/null
if [ $done = 0 ]; then
  echo "FAIL the build check did not finish"
  grep -E "AndroidRuntime|FATAL|featherpdf" "$out/logcat.txt" | tail -40
  exit 1
fi
cat "$out/selftest/report.txt"
fail=0
grep -q "^ALL PASSED" "$out/selftest/report.txt" || fail=1
if grep -q "com.android.printspooler" "$out/print-ui.xml" 2>/dev/null; then echo "  ok   Android's print window is shown for the booklet"
else echo "  FAIL Android's print window is not shown"; head -c 600 "$out/print-ui.xml" 2>/dev/null; echo; fail=1; fi
python3 - "$out/selftest/saved.pdf" <<'PY' || fail=1
import sys, pikepdf
from pdfminer.high_level import extract_text
p = pikepdf.open(sys.argv[1])
kinds = sorted({str(a.Subtype) for page in p.pages for a in page.get("/Annots", [])})
text = extract_text(sys.argv[1])
ok = "Edited on Android." in text and {"/Highlight", "/Text", "/Ink"} <= set(kinds) and len(p.pages) == 3
print(("  ok   " if ok else "  FAIL ") + f"the saved file, read by other tools: {len(p.pages)} pages, annotations {kinds}, edit {'found' if 'Edited on Android.' in text else 'missing'}")
a = [x for page in p.pages for x in page.get("/Annots", [])]
replies = sorted(str(x.Contents) for x in a if "/IRT" in x and "/State" not in x)
marked = [str(x.State) for x in a if str(x.get("/StateModel", "")) == "Marked"]
cok = replies == ["Seen on Android", "Thanks"] and marked == ["Marked"]
import os, re
# the pen's stroke: one drawing whose look changes width with the pressure
def widths(annot):
    ap = annot.get("/AP")
    if ap is None or "/N" not in ap: return set()
    try: data = ap.N.read_bytes().decode("latin-1")
    except Exception: return set()
    return set(re.findall(r"([0-9.]+) w\b", data))
inks = [x for page in p.pages for x in page.get("/Annots", []) if str(x.get("/Subtype")) == "/Ink"]
pressed = [x for x in inks if len(widths(x)) >= 3]
pok = len(pressed) >= 1
print(("  ok   " if pok else "  FAIL ") + f"the pen's stroke is thin where it pressed lightly: {len(inks)} drawings, {[len(widths(x)) for x in inks]} widths each")
ok = ok and pok
d = os.path.dirname(sys.argv[1])
bk = pikepdf.open(os.path.join(d, "booklet.pdf")); po = pikepdf.open(os.path.join(d, "poster.pdf")); pc = pikepdf.open(os.path.join(d, "print.pdf"))
wide = all(float(x.MediaBox[2]) > float(x.MediaBox[3]) for x in bk.pages)
bok = len(bk.pages) == 2 and wide and len(po.pages) >= 4 and len(pc.pages) == 3 and all("/Annots" not in x for x in pc.pages)
print(("  ok   " if bok else "  FAIL ") + f"printing: booklet {len(bk.pages)} sheets (sideways {wide}), poster {len(po.pages)} sheets, print copy {len(pc.pages)} pages with the comments drawn in")
ok = ok and bok
print(("  ok   " if cok else "  FAIL ") + f"the comment's replies and its resolved mark are in the file: {replies}, {marked}")
ok = ok and cok
ev = os.path.join(d, "einvoice.pdf")
if os.path.exists(os.path.join(os.path.dirname(d), "invoice.pdf")) or os.path.exists(ev):
    try:
        fx = pikepdf.open(ev); fs = fx.attachments["factur-x.xml"].obj
        xml = fx.attachments["factur-x.xml"].get_file().read_bytes()
        eok = fs.AFRelationship == "/Alternative" and fx.open_metadata().get("pdfaid:part") == "3" and b"<ram:GrandTotalAmount>2820.30</ram:GrandTotalAmount>" in xml
    except Exception as e:
        eok = False; print("   ", e)
    print(("  ok   " if eok else "  FAIL ") + "the e-invoice made on the phone: PDF/A-3 with factur-x.xml as its Alternative, the total 2820.30")
    ok = ok and eok
ut = os.path.join(d, "ua-tagged.pdf")
if os.path.exists(os.path.join(os.path.dirname(d), "ua.pdf")) or os.path.exists(ut):
    try:
        tp = pikepdf.open(ut); kids = list(tp.Root.StructTreeRoot.K.K); fig = [k for k in kids if k.S == "/Figure"]
        uok = tp.Root.MarkInfo.Marked == True and tp.open_metadata().get("pdfuaid:part") == "1" and str(kids[0].S) == "/H1" and \
              len(fig) == 1 and str(fig[0].Alt) == "A bar chart: incidents fell in each quarter"
    except Exception as e:
        uok = False; print("   ", e)
    print(("  ok   " if uok else "  FAIL ") + "tagged on the phone for PDF/UA: the structure, the picture's description, PDF/UA in the metadata")
    ok = ok and uok
sys.exit(0 if ok else 1)
PY
python3 "$root/tests/android/files_check.py" "$out/selftest" "Edited on Android." || fail=1
echo "Settings (each group's page, settings changed and kept, reset)"
adb shell rm -rf "$dir/settings"
adb shell am start -W -n $pkg/.SettingsActivity --es com.featherpdf.settings.selftest "$dir/settings" >/dev/null
sdone=0
for i in $(seq 1 40); do
  if adb shell cat "$dir/settings/settings-report.txt" 2>/dev/null | grep -q DONE; then sdone=1; break; fi
  sleep 2
done
adb pull "$dir/settings" "$out/" >/dev/null 2>&1
adb logcat -d > "$out/logcat.txt" 2>/dev/null
if [ $sdone = 1 ]; then sed 's/^/  /' "$out/settings/settings-report.txt" | grep -v DONE; grep -q "^ALL PASSED" "$out/settings/settings-report.txt" || fail=1
else echo "  FAIL the Settings check did not finish"; fail=1; fi
if grep -q "FATAL EXCEPTION" "$out/logcat.txt"; then echo "  FAIL the app crashed"; grep -A20 "FATAL EXCEPTION" "$out/logcat.txt" | head -40; fail=1; fi
[ $fail = 0 ] && echo "EMULATOR CHECK PASSED" || { echo "EMULATOR CHECK FAILED"; exit 1; }
