"""The files the phone apps' build checks write (iOS: FPApp.mm's self-test; Android: SelfTest.kt), read back with other
tools: the PowerPoint exported, the document after Blur out and redaction, and the PDF made by Scan to PDF.
Usage: files_check.py FOLDER EDIT-WORDS"""
import os, sys, warnings, zipfile
import pikepdf
from pdfminer.high_level import extract_text

d, edit = sys.argv[1], sys.argv[2]
warnings.simplefilter("ignore", DeprecationWarning)
bad = 0
def check(what, ok):
    global bad
    print(("  ok   " if ok else "  FAIL ") + what, flush=True)
    bad += 0 if ok else 1

try:
    z = zipfile.ZipFile(os.path.join(d, "export.pptx"))
    slides = sorted(n for n in z.namelist() if n.startswith("ppt/slides/slide") and n.endswith(".xml"))
    words = "".join(z.read(n).decode("utf-8") for n in slides)
    check(f"the exported PowerPoint opens: {len(slides)} slides, the edited words on them",
          len(slides) == 3 and edit in words and "Quarterly Report" in words)
except Exception as e:
    check(f"the exported PowerPoint opens ({e})", False)
try:
    text = extract_text(os.path.join(d, "after.pdf"))
    gone = [w for w in ("new shop", "example.com", "98450") if w in text]
    check(f"blurred out and redacted, read by other tools: the words, the heading, the e-mail address and the phone number gone "
          f"(still there: {gone or 'none'}; headings {text.count('Quarterly Report')}), the rest kept",
          not gone and text.count("Quarterly Report") == 1 and "opened in March" in text)
except Exception as e:
    check(f"the blurred and redacted file opens ({e})", False)
try:
    p = pikepdf.open(os.path.join(d, "scan.pdf"))
    box = [float(v) for v in p.pages[0].mediabox]
    pics = list(p.pages[0].images.keys())
    check(f"the scan: one page, A4 ({box[2] - box[0]:.0f} x {box[3] - box[1]:.0f} pt), the picture of the page in it ({len(pics)})",
          len(p.pages) == 1 and abs(box[3] - box[1] - 842) < 12 and abs(box[2] - box[0] - 595) < 40 and len(pics) == 1)
except Exception as e:
    check(f"the scan opens ({e})", False)
sys.exit(1 if bad else 0)
