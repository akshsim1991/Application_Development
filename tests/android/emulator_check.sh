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
adb shell rm -rf "$dir/selftest"
adb logcat -c
adb shell am start -W -n $pkg/.ViewerActivity \
  --es com.featherpdf.path "$dir/in.pdf" --es com.featherpdf.selftest "$dir/selftest" \
  --es com.featherpdf.selftest.at "0 100 700" --es com.featherpdf.selftest.sweep "0 72 765 250 765" \
  --es com.featherpdf.selftest.append "Edited on Android." \
  --es com.featherpdf.selftest.scan "$dir/camera.jpg" --es com.featherpdf.selftest.corners "'$corners'" >/dev/null
done=0
for i in $(seq 1 150); do
  if adb shell cat "$dir/selftest/report.txt" 2>/dev/null | grep -q DONE; then done=1; break; fi
  [ "$i" = 8 ] && adb exec-out screencap -p > "$out/00-running.png"
  sleep 2
done
adb pull "$dir/selftest" "$out/" >/dev/null 2>&1
adb logcat -d > "$out/logcat.txt" 2>/dev/null
if [ $done = 0 ]; then
  echo "FAIL the build check did not finish"
  grep -E "AndroidRuntime|FATAL|featherpdf" "$out/logcat.txt" | tail -40
  exit 1
fi
cat "$out/selftest/report.txt"
fail=0
grep -q "^ALL PASSED" "$out/selftest/report.txt" || fail=1
python3 - "$out/selftest/saved.pdf" <<'PY' || fail=1
import sys, pikepdf
from pdfminer.high_level import extract_text
p = pikepdf.open(sys.argv[1])
kinds = sorted({str(a.Subtype) for page in p.pages for a in page.get("/Annots", [])})
text = extract_text(sys.argv[1])
ok = "Edited on Android." in text and {"/Highlight", "/Text", "/Ink"} <= set(kinds) and len(p.pages) == 3
print(("  ok   " if ok else "  FAIL ") + f"the saved file, read by other tools: {len(p.pages)} pages, annotations {kinds}, edit {'found' if 'Edited on Android.' in text else 'missing'}")
sys.exit(0 if ok else 1)
PY
python3 - "$out/selftest" <<'PY' || fail=1
import os, sys, zipfile, pikepdf
from pdfminer.high_level import extract_text
d = sys.argv[1]; bad = 0
def check(what, ok):
    global bad
    print(("  ok   " if ok else "  FAIL ") + what); bad += 0 if ok else 1
try:
    z = zipfile.ZipFile(os.path.join(d, "export.pptx"))
    slides = sorted(n for n in z.namelist() if n.startswith("ppt/slides/slide") and n.endswith(".xml"))
    words = "".join(z.read(n).decode("utf-8") for n in slides)
    check(f"the exported PowerPoint opens: {len(slides)} slides, the edited words on them", len(slides) == 3 and "Edited on Android." in words and "Quarterly Report" in words)
except Exception as e:
    check(f"the exported PowerPoint opens ({e})", False)
try:
    text = extract_text(os.path.join(d, "after.pdf"))
    check("blurred out and redacted, read by other tools: the words, the heading, the e-mail address and the phone number gone; the rest kept",
          "new shop" not in text and "example.com" not in text and "98450" not in text and text.count("Quarterly Report") == 1 and "opened in March" in text)
except Exception as e:
    check(f"the blurred and redacted file opens ({e})", False)
try:
    p = pikepdf.open(os.path.join(d, "scan.pdf"))
    box = [float(v) for v in p.pages[0].mediabox]
    pics = [k for k, v in p.pages[0].images.items()]
    check(f"the scan: one page, A4 ({box[2] - box[0]:.0f} x {box[3] - box[1]:.0f} pt), the photograph straightened in it ({len(pics)} picture)",
          len(p.pages) == 1 and abs(box[3] - box[1] - 842) < 12 and abs(box[2] - box[0] - 595) < 40 and len(pics) == 1)
except Exception as e:
    check(f"the scan opens ({e})", False)
sys.exit(1 if bad else 0)
PY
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
