#!/usr/bin/env bash
# The command line features checked with any build (the Mac app, the Linux engine check), as tests/smoke.sh checks them
# on Windows: export, compress, passwords, redaction, forms, compare, text to PDF, hidden data, page tools, pictures,
# PDF/A, fonts and comment shapes. Results are checked with independent tools (pdfminer for text, pikepdf for structure,
# python-docx, python-pptx and openpyxl). Needs python3 with: reportlab pillow pikepdf python-docx python-pptx openpyxl pdfminer.six
# Usage: cli_check.sh PROGRAM [jpeg]   ("jpeg": the build can write JPEG pictures; the Linux check cannot)
set -u
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
prog="$1"
jpeg="${2:-}"
work="${FEATHER_CLI_WORK:-$(mktemp -d)}"; mkdir -p "$work"
fail=0
ok()   { echo "  ok   $1"; }
bad()  { echo "  FAIL $1"; fail=1; }
check(){ if eval "$2"; then ok "$1"; else bad "$1"; fi; }
run()  { "$prog" "$@" </dev/null >/dev/null 2>&1; }
mkdir -p "${TMPDIR:-/tmp}" >/dev/null 2>&1
text() { python3 -c "import sys;from pdfminer.high_level import extract_text;print(extract_text(sys.argv[1]))" "$1" 2>/dev/null; }
pages(){ python3 -c "import sys,pikepdf;print(len(pikepdf.open(sys.argv[1]).pages))" "$1"; }

python3 "$root/tests/make_samples.py" "$work" >/dev/null 2>&1
W="$work"

echo "export"
for f in txt md docx xlsx csv png; do run --export $f "$W/rich.pdf" "$W/out.$f" 100; check "export $f" "[ -s '$W/out.$f' ] || [ -s '$W/out-1.$f' ]"; done
check "text has the heading"        "grep -q 'Quarterly Report' '$W/out.txt'"
check "markdown has a table"        "grep -q '| Item | Qty | Price |' '$W/out.md'"
check "csv keeps the number"        "grep -q '\"2,250.75\"' '$W/out.csv'"
check "docx opens (python-docx)"    "python3 -c \"import docx;d=docx.Document('$W/out.docx');assert len(d.tables)==1\""
check "xlsx opens (openpyxl)"       "python3 -c \"import openpyxl;w=openpyxl.load_workbook('$W/out.xlsx');assert w.active['C3'].value==2250.75\""
check "png is the page"             "python3 -c \"from PIL import Image;im=Image.open('$W/out-1.png');assert im.size[0]>700\""
# PowerPoint: text boxes that can be edited (fonts, sizes, paragraphs), pictures of their own, the rest as the background
run --export pptx "$W/slides.pdf" "$W/slides.pptx"
for w in opens title paragraph picture background raised scan; do
  check "pptx $w (python-pptx)" "python3 '$here/pptx_check.py' '$W/slides.pptx' $w"
done
# Blur out: the card number blurred and gone from the file, the words beside it still text; the photo blurred
run --blur "$W/blur.pdf" "$W/blur_text.pdf" text "4111 1111 1111 1111"
run --blur "$W/blur.pdf" "$W/blur_pic.pdf" area 1 72 450 272 600
check "blur: the card number is gone from the text, the rest of the line still found" "python3 -c \"
from pdfminer.high_level import extract_text
t = extract_text('$W/blur_text.pdf'); print(t.replace(chr(10), ' | ')[:300])
assert '4111' not in t and 'Card number' in t and 'expires 09/29' in t and 'Asha Rao' in t and 'Balance carried forward' in t\""
cat > "$W/blur_look.py" <<'PY'
import sys, subprocess
from PIL import Image, ImageFilter, ImageStat
prog, before, after, x0, y0, x1, y1 = sys.argv[1], sys.argv[2], sys.argv[3], *map(int, sys.argv[4:8])
subprocess.run([prog, "--export", "png", before, before + ".png", "72"]); subprocess.run([prog, "--export", "png", after, after + ".png", "72"])
a = Image.open(before + "-1.png").convert("L").crop((x0, y0, x1, y1))
b = Image.open(after + "-1.png").convert("L").crop((x0, y0, x1, y1))
ea, eb = (ImageStat.Stat(i.filter(ImageFilter.FIND_EDGES)).mean[0] for i in (a, b))
mb = ImageStat.Stat(b).mean[0]
print(f"edges {ea:.1f} -> {eb:.1f}, mean {ImageStat.Stat(a).mean[0]:.0f} -> {mb:.0f}")
assert eb < ea * 0.4 and mb > 60   # the sharp detail gone (letters, grain), not a black box
PY
check "blur: the number's place is blurred, not blacked out" "python3 '$W/blur_look.py' '$prog' '$W/blur.pdf' '$W/blur_text.pdf' 150 122 255 134"
check "blur: the photo is blurred, the label beside it kept" "python3 '$W/blur_look.py' '$prog' '$W/blur.pdf' '$W/blur_pic.pdf' 80 250 260 380 && python3 -c \"
from pdfminer.high_level import extract_text; assert 'Photo ID on file' in extract_text('$W/blur_pic.pdf')\""
check "blur: text that is not there blurs nothing (exit 6)" "'$prog' --blur '$W/blur.pdf' '$W/blur_none.pdf' text 'no such words' </dev/null >/dev/null 2>&1; [ \$? -eq 6 ] && [ ! -f '$W/blur_none.pdf' ]"

# Scanned pages at their real size: A4 scanned at 300 dpi, Letter at 150 dpi (a JPEG scan is kept as it is)
python3 -c "
from PIL import Image, ImageDraw
im = Image.new('L', (2480, 3508), 255); ImageDraw.Draw(im).rectangle([200, 200, 2280, 400], fill=0); im.save('$W/scan_a4.png')
im = Image.new('RGB', (1275, 1650), (250, 250, 240)); ImageDraw.Draw(im).rectangle([100, 100, 1175, 200], fill=(200, 0, 0)); im.save('$W/scan_letter.png'); im.save('$W/scan_letter.jpg', quality=85)"
run --scans "$W/scans.pdf" 300 "$W/scan_a4.png"; run --scans "$W/scans2.pdf" 150 "$W/scan_letter.png" "$W/scan_letter.png"
check "scans: A4 at 300 dpi is an A4 page" "python3 -c \"import pikepdf;p=pikepdf.open('$W/scans.pdf');b=[float(x) for x in p.pages[0].MediaBox];assert abs(b[2]-595.2)<1 and abs(b[3]-841.9)<1\""
check "scans: Letter at 150 dpi, two pages" "python3 -c \"import pikepdf;p=pikepdf.open('$W/scans2.pdf');b=[float(x) for x in p.pages[1].MediaBox];assert len(p.pages)==2 and abs(b[2]-612)<1 and abs(b[3]-792)<1\""
if [ -n "$jpeg" ]; then
  run --scans "$W/scans3.pdf" 150 "$W/scan_letter.jpg"
  check "scans: a JPEG scan kept as it is" "python3 -c \"import pikepdf;p=pikepdf.open('$W/scans3.pdf');im=list(p.pages[0].images.values())[0];assert im.Filter=='/DCTDecode' and abs(float(p.pages[0].MediaBox[2])-612)<1\""
fi
if [ -n "$jpeg" ]; then
  run --export jpg "$W/rich.pdf" "$W/out.jpg" 100
  check "export jpg"                "python3 -c \"from PIL import Image;assert Image.open('$W/out-1.jpg').format=='JPEG'\""
  echo "compress"
  run --compress "$W/img.pdf" "$W/img_c.pdf" 150
  check "smaller file"              "[ \$(wc -c < '$W/img_c.pdf') -lt \$(wc -c < '$W/img.pdf') ]"
  check "text kept"                 "text '$W/img_c.pdf' | grep -q 'Picture test'"
fi

echo "password protection"
run --protect "$W/rich.pdf" "$W/prot.pdf" open123 owner456
check "needs the password"          "! python3 -c \"import pikepdf;pikepdf.open('$W/prot.pdf')\" 2>/dev/null"
check "AES-256 with either password" "python3 -c \"
import pikepdf
for pw in ('open123','owner456'):
    p=pikepdf.open('$W/prot.pdf',password=pw);assert p.encryption.R==6 and len(p.pages)==1\""
bad=0; for i in $(seq 1 10); do run --protect "$W/rich.pdf" "$W/p$i.pdf" "u$i" "o$i"
  python3 -c "import pikepdf;pikepdf.open('$W/p$i.pdf',password='u$i');pikepdf.open('$W/p$i.pdf',password='o$i')" 2>/dev/null || bad=$((bad+1)); done
check "10 protected files all open with both passwords" "[ $bad -eq 0 ]"

echo "redaction"
run --redact "$W/rich.pdf" "$W/red.pdf" "Quarterly"; rc=$?
check "redaction verified (exit code)" "[ $rc -eq 0 ]"

echo "search options"
f() { run --find "$W/search.pdf" "$W/find.txt" "$@"; tr '\n' ' ' < "$W/find.txt"; }
check "plain: inside words too"      "[ \"\$(f cat)\" = 'count=6 1|cat|page 1|cat|page 1|cat|page 1|Cat|page 2|cat|page 2|cat|page ' ]"
check "whole word"                   "[ \"\$(f cat word)\" = 'count=2 1|cat|page 2|cat|page ' ]"
check "match case"                   "f cat case | grep -q '^count=5 '"
check "whole word, in comments too"  "[ \"\$(f cat word comments)\" = 'count=3 1|cat|page 1|cat|comment 2|cat|page ' ]"
check "? is one letter"              "[ \"\$(f 'colo?r' wild)\" = 'count=3 1|Colour|page 1|colour|page 1|colour|page ' ]"
check "* any letters, whole words"   "[ \"\$(f 'colo*r' wild word)\" = 'count=4 1|Colour|page 1|color|page 1|colour|page 1|color|page ' ]"
check "* at the end: the whole word" "f 'cat*' wild word comments | grep -q 'count=7 .*1|category|page 1|Cats|page .*2|catalogue|comment'"
check "\\* is a real star"           "[ \"\$(f '5\\*3' wild)\" = 'count=1 1|5*3|page ' ]"
check "a star alone finds nothing"   "f '*' wild | grep -q '^count=0 '"

echo "split, merge, two-sided scans"
ol() { python3 "$root/tests/outline_dump.py" "$1" 2>/dev/null; }
run --split "$W/book.pdf" "$W/sp" every 4
check "every 4 pages: 3 files"       "[ \"\$(cat '$W/sp.txt' | tr '\n' ' ')\" = '1|1-4| 2|5-8| 3|9-9| ' ] && [ \$(pages '$W/sp-3.pdf') -eq 1 ]"
run --split "$W/book.pdf" "$W/sb" bookmarks 1
check "at the chapters, named"       "[ \"\$(cat '$W/sb.txt' | tr '\n' ' ')\" = '1|1-3|Chapter One 2|4-6|Chapter Two 3|7-9|Chapter Three ' ]"
check "each part keeps its bookmarks" "[ \"\$(ol '$W/sb-2.pdf')\" = '3 Chapter Two->1;   Section 5.1->2' ]"
check "the part's own pages"         "text '$W/sb-2.pdf' | grep -q 'Book page 4' && ! text '$W/sb-2.pdf' | grep -q 'Book page 3'"
run --split "$W/heavy.pdf" "$W/ss" size 2
check "no part over 2 MB, none empty" "[ -f '$W/ss-2.pdf' ] && for f in '$W'/ss-*.pdf; do [ \$(wc -c < \"\$f\") -le 2097152 ] || exit 1; done"
check "all pages in the parts"       "[ \$(( \$(for f in '$W'/ss-*.pdf; do pages \"\$f\"; done | paste -sd+ -) )) -eq 6 ]"
run --merge "$W/mk.pdf" keep "$W/book.pdf" "$W/appendix.pdf"
check "merge keeps the bookmarks"    "[ \"\$(ol '$W/mk.pdf')\" = '11 Chapter One->1;   Section 2.1->2; Chapter Two->4;   Section 5.1->5; Chapter Three->7; Appendix A->10' ]"
run --merge "$W/mf.pdf" files "$W/book.pdf" "$W/appendix.pdf"
check "merge: a bookmark per file"   "ol '$W/mf.pdf' | grep -q '^11 book->1;   Chapter One->1; .*appendix->10;   Appendix A->10\$'"
run --merge "$W/mn.pdf" none "$W/book.pdf" "$W/appendix.pdf"
check "merge without bookmarks"      "[ \"\$(ol '$W/mn.pdf')\" = '11 ' ]"
run --interleave "$W/duplex.pdf" "$W/il1.pdf" reversed
check "one file: fronts, then backs reversed" "[ \"\$(text '$W/il1.pdf' | tr -d '\\f' | grep -E 'Front|Back' | paste -sd, -)\" = 'Front 1,Back 1,Front 2,Back 2,Front 3,Back 3' ]"
run --interleave "$W/fronts.pdf" "$W/il2.pdf" reversed "$W/backs.pdf"
check "two files: fronts and backs"  "[ \"\$(text '$W/il2.pdf' | tr -d '\\f' | grep -E 'Front|Back' | paste -sd, -)\" = 'Front 1,Back 1,Front 2,Back 2,Front 3,Back 3' ]"

echo "text comparison, word by word"
run --textdiff "$W/version1.pdf" "$W/version2.pdf" "$W/td.txt" "$W/td-marked.pdf" "$W/td-report.pdf"
check "three changes, the moved line not one" "head -1 '$W/td.txt' | grep -q '^changes=3 replaced=1 inserted=1 removed=1 same=34 rough=0$'"
check "replaced: brown -> red"       "grep -A3 'Replaced\*\*' '$W/td.txt' | grep -q 'Was: .*brown' && grep -A3 'Replaced\*\*' '$W/td.txt' | grep -q 'Now: .*red'"
check "inserted after page 2's last words" "grep -q 'Inserted\*\* .* page 2 of the first, page 2 of the second' '$W/td.txt'"
check "removed on page 3"            "grep -A2 'Removed\*\*' '$W/td.txt' | grep -q 'Was: .*Signed by the manager'"
check "marked copy: highlight, note, strike-out" "python3 -c \"
import pikepdf;p=pikepdf.open('$W/td-marked.pdf')
got=[(i+1,str(a.Subtype),str(a.get('/Contents',''))) for i,pg in enumerate(p.pages) for a in pg.get('/Annots',[])]
assert got==[(1,'/Highlight','Now: red'),(2,'/Text','Inserted: Late payments incur a fee of two percent.'),(3,'/StrikeOut','Removed')],got\""
check "the report as a PDF"          "text '$W/td-report.pdf' | grep -q 'Changes: 3 (1 replaced, 1 inserted, 1 removed)'"
run --textdiff "$W/version1.pdf" "$W/version1.pdf" "$W/td0.txt"
check "the same document: no changes" "head -1 '$W/td0.txt' | grep -q '^changes=0 .* same=39 '"

echo "attachments and layers"
run --attach "$W/layers.pdf" list "$W/at.txt"
check "lists the attachment"         "[ \"\$(cat '$W/at.txt')\" = 'notes.txt|18' ]"
run --attach "$W/layers.pdf" get 0 "$W/at-got.txt"
check "saves it, byte for byte"      "[ \"\$(cat '$W/at-got.txt')\" = 'Attached notes: 42' ]"
run --attach "$W/layers.pdf" add "$W/extra.csv" "$W/at-add.pdf"
check "adds a file (pikepdf reads it)" "python3 -c \"import pikepdf;p=pikepdf.open('$W/at-add.pdf');a=p.attachments;d=a['extra.csv'].get_file().read_bytes();assert sorted(a)==['extra.csv','notes.txt'] and d.startswith(b'a,b') and len(d)==8\""
run --attach "$W/at-add.pdf" remove 0 "$W/at-rem.pdf"
check "removes one"                  "python3 -c \"import pikepdf;p=pikepdf.open('$W/at-rem.pdf');assert list(p.attachments)==['notes.txt']\""
run --layers "$W/layers.pdf" "$W/ly.txt"
check "lists the layers, shown or hidden" "[ \"\$(paste -sd, - < '$W/ly.txt')\" = 'Plan A|on,Plan B|off' ]"
run --layers "$W/layers.pdf" "$W/ly2.txt" "$W/ly-flip.pdf" "Plan A=off" "Plan B=on"
check "hides one, shows the other"   "[ \"\$(paste -sd, - < '$W/ly2.txt')\" = 'Plan A|off,Plan B|on' ]"
run --export png "$W/layers.pdf" "$W/ly1.png" 36; run --export png "$W/ly-flip.pdf" "$W/ly2.png" 36
check "drawn as set (before and after)" "python3 -c \"
from PIL import Image
def at(f,x,y):
    im=Image.open(f).convert('RGB');w,h=im.size;return im.getpixel((int(x/595*w),int((842-y)/842*h)))
assert at('$W/ly1-1.png',400,700)==(0,0,255) and at('$W/ly1-1.png',150,400)==(255,255,255)
assert at('$W/ly2-1.png',400,700)==(255,255,255) and at('$W/ly2-1.png',150,400)==(255,0,0)\""

echo "repair and Fast Web View"
for f in shifted noindex; do
  run --repair "$W/damaged-$f.pdf" "$W/rep-$f.pdf"; rc=$?
  check "repairs: $f (9 pages, readable)" "[ $rc -eq 0 ] && grep -q '^opened=1 fixed=1 pages=9 bad=0' '$W/rep-$f.pdf.txt' && [ \$(text '$W/rep-$f.pdf' | grep -c 'Book page') -eq 9 ]"
  if command -v pdftotext >/dev/null; then check "repairs: $f, clean to poppler" "! pdftotext '$W/rep-$f.pdf' - 2>&1 | grep -qi error"; fi
done
check "says what was wrong"          "grep -q 'cut short' '$W/rep-noindex.pdf.txt' && grep -q 'index of the file' '$W/rep-shifted.pdf.txt'"
check "keeps the bookmarks"          "python3 '$root/tests/outline_dump.py' '$W/rep-noindex.pdf' | grep -q '^9 Chapter One->1'"
run --repair "$W/book.pdf" "$W/rep-ok.pdf"
check "an intact file: nothing wrong" "grep -q '^opened=1 fixed=0 pages=9' '$W/rep-ok.pdf.txt'"
run --merge "$W/inc.pdf" keep "$W/book.pdf" "$W/appendix.pdf"
for f in book book-outlines rich search heavy inc; do
  run --linearize "$W/$f.pdf" "$W/web-$f.pdf"
  check "fast web view: $f (qpdf's check, looks the same)" "python3 -c \"
import sys,pikepdf,subprocess,hashlib
p=pikepdf.open('$W/web-$f.pdf');assert p.is_linearized and p.check_linearization() and not p.get_warnings(),p.get_warnings()
import shutil
img=lambda f: hashlib.md5(subprocess.run(['pdftoppm','-r','30','-gray',f],capture_output=True).stdout).hexdigest() if shutil.which('pdftoppm') else ''
assert len(p.pages)==len(pikepdf.open('$W/$f.pdf').pages) and img('$W/$f.pdf')==img('$W/web-$f.pdf')\""
done
check "bookmarks kept"               "[ \"\$(python3 '$root/tests/outline_dump.py' '$W/web-inc.pdf')\" = \"\$(python3 '$root/tests/outline_dump.py' '$W/inc.pdf')\" ]"

echo "undo history"
run --history "$W/book.pdf" "$W/hist.txt"
check "each step named"              "grep -q '^steps: Rotate pages; Insert a blank page; Reverse the page order; pages=10$' '$W/hist.txt'"
check "back to the start at once"    "grep -q '^back=1 pages=9 undo=0 redo=3 next=Rotate pages$' '$W/hist.txt'"
check "forward one step"             "grep -q '^forward=1 pages=9 undo=1 redo=2$' '$W/hist.txt'"

echo "accessibility check and fixes"
run --access "$W/access.pdf" "$W/acc.txt" "$W/acc-fixed.pdf"
before() { sed -n '1,/^--- fixed:/p' "$W/acc.txt"; }
after() { sed -n '/^--- after:/,$p' "$W/acc.txt"; }
check "finds the problems"           "before | grep -q '^title|failed|fixable|Only a placeholder' && before | grep -q '^lang|failed|fixable' && before | grep -q '^showtitle|failed|fixable' && before | grep -q '^links|failed|fixable' && before | grep -q '^fields|failed|fixable' && before | grep -q '^tabs|failed|fixable' && before | grep -q '^tagged|failed|' && before | grep -q '^text|failed|1 page is only a picture (page 2)'"
check "fixes what can be fixed"      "after | grep -q '^title|passed|.*Annual Safety Report' && after | grep -q '^lang|passed|Language: en-GB' && after | grep -q '^showtitle|passed' && after | grep -q '^links|passed' && after | grep -q '^fields|passed' && after | grep -q '^tabs|passed'"
check "and leaves the rest to a person" "after | grep -q '^tagged|failed|' && after | grep -q '^contrast|person|'"
check "written into the file (pikepdf)" "python3 -c \"
import pikepdf;p=pikepdf.open('$W/acc-fixed.pdf')
assert str(p.docinfo.Title)=='Annual Safety Report' and str(p.Root.Lang)=='en-GB' and p.Root.ViewerPreferences.DisplayDocTitle
assert [str(a.Contents) for pg in p.pages for a in pg.get('/Annots',[]) if a.Subtype=='/Link']==['Link to https://example.org/safety']
assert [str(f.TU) for f in p.Root.AcroForm.Fields]==['full name'] and p.pages[0].Tabs=='/S'\""
run --access "$W/tagged.pdf" "$W/acc2.txt"
check "a tagged document: tags pass, a picture without a description fails" "grep -q '^tagged|passed' '$W/acc2.txt' && grep -q '^title|passed|.*Search Samples' '$W/acc2.txt' && grep -q '^alt|failed|1 picture has no alternate text' '$W/acc2.txt'"

echo "comment threads and review"
run --review "$W/search.pdf" "$W/rev.txt" "$W/rev.pdf"
check "two comments found, all changes made" "grep -q '^threads=2$' '$W/rev.txt' && grep -q '^done=1111 ' '$W/rev.txt'"
check "the summary: replies in order, statuses" "grep -q 'Accepted:\*\* 1 .*Rejected:\*\* 1 .*No status:\*\* 0' '$W/rev.txt' && grep -A3 'Accepted (Asha)' '$W/rev.txt' | grep -q 'cat photo' && grep -q 'Asha.*: Agreed, please change it.' '$W/rev.txt' && grep -q 'Ravi.*: Done in version 2.' '$W/rev.txt' && grep -q 'Rejected (Ravi)' '$W/rev.txt'"
check "stored as the PDF standard has it (pikepdf)" "python3 -c \"
import pikepdf;p=pikepdf.open('$W/rev.pdf')
a=[x for pg in p.pages for x in pg.get('/Annots',[])]
top=[x for x in a if '/IRT' not in x]
rep=[x for x in a if '/IRT' in x and '/State' not in x]
st=[x for x in a if '/State' in x]
assert len(top)==2 and len(rep)==2 and len(st)==2
assert all(r.IRT.objgen==top[0].objgen and r.RT=='/R' for r in rep)
assert sorted(str(x.State) for x in st)==['Accepted','Rejected'] and all(str(x.StateModel)=='Review' for x in st)\""
run --review "$W/rev.pdf" "$W/rev2.txt"
check "read back from the saved file" "grep -q 'Comments:\*\* 2 (2 replies)' '$W/rev2.txt'"

echo "comments: replies to replies, resolved, filters, a reply deleted (all kept in the file)"
run --comments "$W/search.pdf" "$W/cm1.txt" "$W/cm1.pdf" "reply:1:Asha:Agreed, please change it." "reply:1:Ravi:Done in version 2." \
    "replyto:1:1:Meera:Only the caption." "resolve:1:Asha" "state:2:Rejected:Ravi" "reply:2:Ravi:Not needed."
check "every change made" "[ \$(grep -c ' ok$' '$W/cm1.txt') = 6 ] && ! grep -q ' failed$' '$W/cm1.txt'"
check "a reply to a reply joins the thread; resolved by whom" "grep -q '^comment 1 .* status=Resolved .*resolvedBy=Asha replies=Asha: Agreed, please change it.|Ravi: Done in version 2.|Meera: Only the caption.|$' '$W/cm1.txt' && grep -q '^comment 2 .* status=Rejected ' '$W/cm1.txt'"
check "who wrote, and the kinds" "grep -q '^authors=Asha;Meera;Ravi;$' '$W/cm1.txt' && grep -q '^kinds=Note;$' '$W/cm1.txt'"
check "resolved as the standard has it: a hidden note, state Marked (pikepdf)" "python3 -c \"
import pikepdf;p=pikepdf.open('$W/cm1.pdf')
a=[x for pg in p.pages for x in pg.get('/Annots',[])]
top=[x for x in a if '/IRT' not in x]
m=[x for x in a if str(x.get('/StateModel',''))=='Marked']
assert len(m)==1 and str(m[0].State)=='Marked' and m[0].IRT.objgen==top[0].objgen and int(m[0].F)&2
meera=[x for x in a if str(x.get('/T',''))=='Meera'][0]; asha=[x for x in a if str(x.get('/T',''))=='Asha' and '/State' not in x][0]
assert meera.IRT.objgen==asha.objgen\""
run --comments "$W/cm1.pdf" "$W/cm2.txt" - "filter:status=Resolved"
check "filter: only the resolved comment" "grep -c '^comment ' '$W/cm2.txt' | grep -qx 1 && grep -q '^comment 1 ' '$W/cm2.txt' && grep -q 'Showing:\*\* Resolved (1 of 2 comments)' '$W/cm2.txt'"
run --comments "$W/cm1.pdf" "$W/cm3.txt" - "filter:status=Open"
check "filter: only the open one" "grep -c '^comment ' '$W/cm3.txt' | grep -qx 1 && grep -q '^comment 2 ' '$W/cm3.txt'"
run --comments "$W/cm1.pdf" "$W/cm4.txt" - "filter:author=meera,text=CAT"
check "filter: by a reply's author, and words in the comment (case ignored)" "grep -c '^comment ' '$W/cm4.txt' | grep -qx 1 && grep -q '^comment 1 ' '$W/cm4.txt'"
run --comments "$W/cm1.pdf" "$W/cm5.txt" - "filter:page=2,status=Rejected"
check "filter: page and review status" "grep -c '^comment ' '$W/cm5.txt' | grep -qx 1 && grep -q '^comment 2 ' '$W/cm5.txt'"
run --comments "$W/cm1.pdf" "$W/cm6.txt" - "filter:text=nothing like this"
check "filter: nothing matches" "! grep -q '^comment ' '$W/cm6.txt' && grep -q 'No comment matches.' '$W/cm6.txt'"
run --comments "$W/cm1.pdf" "$W/cm7.txt" "$W/cm7.pdf" "unreply:1:1" "reopen:1:Ravi"
check "a reply deleted takes the replies to it along; reopened" "grep -q '^comment 1 .* status=Open .*replies=Ravi: Done in version 2.|$' '$W/cm7.txt'"
check "the deleted reply is gone from the page (pikepdf)" "python3 -c \"
import pikepdf;p=pikepdf.open('$W/cm7.pdf')
a=[x for pg in p.pages for x in pg.get('/Annots',[])]
assert not [x for x in a if str(x.get('/T','')) in ('Asha','Meera') and '/State' not in x]
assert [str(x.State) for x in a if str(x.get('/StateModel',''))=='Marked']==['Marked','Unmarked']\""

# comments made in the app itself: PDFium writes them inside the page's list, with no object of their own (nothing could
# point to them "in reply to", and the Comments window did not see them)
run --annottest "$W/rich.pdf" "$W/cm8.pdf"
run --comments "$W/cm8.pdf" "$W/cm8.txt" "$W/cm9.pdf" "reply:1:Asha:On the drawing" "resolve:3:Ravi"
check "comments made in the app are listed, replied to and resolved" "grep -q '^kinds=Drawing;Stamp;$' '$W/cm8.txt' && grep -q '^comment 1 .*kind=Drawing .*replies=Asha: On the drawing|$' '$W/cm8.txt' && grep -q '^comment 3 .*kind=Stamp .* status=Resolved .*resolvedBy=Ravi' '$W/cm8.txt'"
check "they become objects of their own, in the same order, nothing lost (pikepdf)" "python3 -c \"
import pikepdf
a=pikepdf.open('$W/cm8.pdf'); b=pikepdf.open('$W/cm9.pdf')
before=[str(x.Subtype) for pg in a.pages for x in pg.get('/Annots',[])]
after=[x for pg in b.pages for x in pg.get('/Annots',[])]
assert [str(x.Subtype) for x in after][:len(before)]==before and len(after)==len(before)+2
assert all(x.is_indirect for x in after)
top=[x for x in after if '/IRT' not in x]
assert [x for x in after if str(x.get('/Contents',''))=='On the drawing'][0].IRT.objgen==top[0].objgen\""

echo "booklet and poster printing: page order, turned and cropped pages, the poster put back together, comments printed"
python3 - "$W/ten.pdf" <<'PY2'
import sys, pikepdf
from reportlab.pdfgen import canvas
from reportlab.lib.pagesizes import A4
c = canvas.Canvas(sys.argv[1], pagesize=A4)
for i in range(1, 11):
    c.setFont("Helvetica-Bold", 60); c.drawString(200, 420, "P%02d" % i)
    c.setFont("Helvetica", 12); c.drawString(40, 800, "top-left %d" % i); c.drawString(440, 30, "bottom-right %d" % i)
    c.rect(20, 20, 555, 802)
    c.showPage()
c.save()
p = pikepdf.open(sys.argv[1], allow_overwriting_input=True)
p.pages[2].Rotate = 90
p.pages[4].CropBox = [100, 100, 495, 742]
p.save(sys.argv[1])
PY2
run --booklet "$W/ten.pdf" "$W/bk.pdf"
check "booklet: the order for 10 pages (two blank pages added)" "[ \"\$(tr '\n' '|' < '$W/bk.pdf.txt')\" = '- 1 2 - |10 3 4 9 |8 5 6 7 |' ]"
run --booklet "$W/ten.pdf" "$W/bk2.pdf" binding=right bundle=2 paper=Letter turnbacks=1
check "booklet: right to left, bundles of two sheets" "[ \"\$(tr '\n' '|' < '$W/bk2.pdf.txt')\" = '1 8 7 2 |3 6 5 4 |9 - - 10 |' ]"
check "booklet: each page on its half, as shown (pikepdf, pdfminer)" "python3 - '$W/bk.pdf' '$W/bk2.pdf' <<'PY2'
import sys, pikepdf
from pdfminer.high_level import extract_pages
from pdfminer.layout import LTTextContainer, LAParams
p = pikepdf.open(sys.argv[1])
assert len(p.pages) == 6
for pg in p.pages:
    w, h = float(pg.MediaBox[2]), float(pg.MediaBox[3])
    assert abs(w - 841.89) < 1 and abs(h - 595.28) < 1, (w, h)
want = [('', 'P01'), ('P02', ''), ('P10', 'P03'), ('P04', 'P09'), ('P08', 'P05'), ('P06', 'P07')]
names = ['P%02d' % k for k in range(1, 11)]
def texts(el):
    if isinstance(el, LTTextContainer): yield el
    elif hasattr(el, '__iter__'):
        for c in el: yield from texts(c)
for i, layout in enumerate(extract_pages(sys.argv[1], laparams=LAParams(all_texts=True))):   # (text inside the placed pages too)
    halves = ['', '']
    for el in texts(layout):
        t = el.get_text().strip().replace('\n', '')
        if t in names: halves[0 if (el.x0 + el.x1) / 2 < 421 else 1] += t
    assert tuple(halves) == want[i], (i, halves)
q = pikepdf.open(sys.argv[2])
assert abs(float(q.pages[0].MediaBox[2]) - 792) < 1 and [int(x.get('/Rotate', 0)) for x in q.pages] == [0, 180] * 3
PY2"
check "booklet: the turned page lies across its half, the cropped one keeps only its crop (pictures)" "run --export png '$W/bk.pdf' '$W/bk.png' 36 && python3 - '$W' <<'PY2'
import sys
from PIL import Image
W = sys.argv[1]
def box(im, x0, x1):
    g = im.convert('L').crop((x0, 0, x1, im.height)).point(lambda v: 255 if v < 128 else 0)
    return g.getbbox()
a = Image.open(W + '/bk-3.png'); w = a.width
bb = box(a, w // 2, w)   # page 3, turned: wider than tall
assert bb and (bb[2] - bb[0]) > (bb[3] - bb[1]) * 1.2, bb
c = Image.open(W + '/bk-5.png')
bb = box(c, w // 2, w)   # page 5, cropped: its frame is outside the crop, so only the big P05 shows
assert bb and (bb[3] - bb[1]) < c.height * 0.3, bb
PY2"
run --poster "$W/ten.pdf" "$W/po.pdf" page=1 scale=2 marks=0
check "poster: twice the size on A4 takes 8 sheets, paper turned (fewer than 9 upright)" "grep -q '^across=2 down=4 scale=2.000 landscape=1' '$W/po.pdf.txt'"
check "poster: the sheets put back together are the page at twice its size (pictures)" "run --export png '$W/po.pdf' '$W/po.png' 72 && run --export png '$W/ten.pdf' '$W/ten.png' 144 && python3 - '$W' <<'PY2'
import sys
from PIL import Image, ImageChops, ImageStat
W = sys.argv[1]
pw, ph, m, ov = 841.89, 595.28, 28.3465, 28.3465
cw, ch = pw - 2 * m, ph - 2 * m
sx, sy = cw - ov, ch - ov
across, down = 2, 4
gw, gh = across * sx + ov, down * sy + ov
full = Image.new('L', (int(gw) + 1, int(gh) + 1), 255)
for r in range(down):
    for c in range(across):
        t = Image.open('%s/po-%d.png' % (W, r * across + c + 1)).convert('L')
        full.paste(t.crop((round(m), round(m), round(m + cw), round(m + ch))), (round(c * sx), round(r * sy)))
src = Image.open(W + '/ten-1.png').convert('L')
gx, gy = (gw - src.width) / 2, (gh - src.height) / 2
part = full.crop((round(gx), round(gy), round(gx) + src.width, round(gy) + src.height))
diff = ImageStat.Stat(ImageChops.difference(part, src)).mean[0]
ink = sum(1 for v in part.getdata() if v < 128)
assert ink > 5000 and diff < 3, (ink, diff)
# the sheets outside the page stay white, and every margin is blank
for k in range(1, 9):
    t = Image.open('%s/po-%d.png' % (W, k)).convert('L')
    for b in [(0, 0, t.width, int(m) - 1), (0, t.height - int(m) + 1, t.width, t.height), (0, 0, int(m) - 1, t.height), (t.width - int(m) + 1, 0, t.width, t.height)]:
        assert t.crop(b).getextrema()[0] == 255, (k, b)
PY2"
run --poster "$W/ten.pdf" "$W/po2.pdf" page=3 across=3 paper=A4
check "poster: three sheets wide, with cut marks and each sheet's row and column" "grep -q '^across=3 down=2 ' '$W/po2.pdf.txt' && python3 - '$W/po2.pdf' <<'PY2'
import sys
from pdfminer.high_level import extract_text
t = extract_text(sys.argv[1])
assert 'Poster sheet 1 of 6: row 1, column 1' in t and 'Poster sheet 6 of 6: row 2, column 3' in t, t[:300]
assert 'overlap this one up to the grey marks' in t
PY2"
run --annottest "$W/ten.pdf" "$W/tena.pdf"
run --booklet "$W/tena.pdf" "$W/bka.pdf"
check "booklet: comments and drawings on the pages are printed too" "run --export png '$W/bka.pdf' '$W/bka.png' 36 && python3 - '$W/bka-1.png' <<'PY2'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGB'); w = im.width
red = sum(1 for (r, g, b) in im.crop((w // 2, 0, w, im.height)).getdata() if r > 150 and g < 90 and b < 90)
assert red > 20, red
PY2"

run --flatten "$W/tena.pdf" "$W/tenf.pdf"
check "flatten keeps the drawings made in the app (they had no appearance of their own)" "run --export png '$W/tenf.pdf' '$W/tenf.png' 36 && python3 - '$W/tenf-1.png' '$W/tenf.pdf' <<'PY2'
import sys, pikepdf
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGB')
red = sum(1 for (r, g, b) in im.getdata() if r > 150 and g < 90 and b < 90)
blue = sum(1 for (r, g, b) in im.getdata() if b > 150 and r < 90 and g < 120)
with pikepdf.open(sys.argv[2]) as p:
    left = len(p.pages[0].obj.get('/Annots', []))
assert red > 60 and blue > 150 and left == 0, (red, blue, left)
PY2"

echo "reading mode (phones and tablets): headings, paragraphs joined, lists, tables, pictures, columns, no page numbers"
python3 - "$W/reading.pdf" "$W/reading.png" <<'PY'
import sys
from reportlab.pdfgen import canvas
from reportlab.lib.pagesizes import A4
from PIL import Image
Image.new("RGB", (400, 240), (40, 120, 200)).save(sys.argv[2])
c = canvas.Canvas(sys.argv[1], pagesize=A4); W, H = A4
def para(x, y, lines, size=11, lead=14):
    for i, l in enumerate(lines): c.setFont("Helvetica", size); c.drawString(x, y - i * lead, l)
    return y - len(lines) * lead
c.setFont("Helvetica", 9); c.drawString(W - 120, H - 30, "Annual report 2026")
c.setFont("Helvetica-Bold", 22); c.drawString(72, H - 90, "Reading on a small screen")
y = para(72, H - 130, ["The first paragraph runs over three lines of text, so that the reading mode", "has to join them into one paragraph again, even where a word is bro-", "ken at the end of a line with a hyphen."])
c.setFont("Helvetica-Bold", 15); c.drawString(72, y - 20, "What it keeps")
y = para(72, y - 46, ["\u2022 Headings by their size", "\u2022 Bullet items, one by one", "\u2022 Tables, row by row"])
c.drawImage(sys.argv[2], 72, y - 200, 300, 180)
c.setFont("Helvetica", 10); c.setFillColorRGB(1, 1, 1); c.drawString(90, y - 60, "Label on the picture"); c.setFillColorRGB(0, 0, 0)
y = para(72, y - 225, ["A paragraph after the picture, which should come after it in the reading."])
for i, r in enumerate([("Region", "Sales", "Growth"), ("North", "1,200", "4 %"), ("South", "980", "7 %")]):
    for j, t in enumerate(r): c.setFont("Helvetica", 11); c.drawString(72 + j * 150, y - 30 - i * 16, t)
c.setFont("Helvetica", 9); c.drawCentredString(W / 2, 30, "1"); c.showPage()
c.setFont("Helvetica-Bold", 22); c.drawString(72, H - 90, "Two columns")
para(72, H - 130, ["The left column comes first. It", "has two paragraphs that fit in", "its width."])
para(72, H - 200, ["Its second paragraph is here."])
para(320, H - 130, ["The right column follows after", "the left one has ended."])
c.setFont("Helvetica", 9); c.drawCentredString(W / 2, 30, "Page 2 of 2"); c.showPage(); c.save()
PY
run --reading "$W/reading.pdf" "$W/reading.txt"
cat > "$W/reading_want.txt" <<'TXT'
== page 1
H1 Reading on a small screen
P The first paragraph runs over three lines of text, so that the reading mode has to join them into one paragraph again, even where a word is broken at the end of a line with a hyphen.
H2 What it keeps
B Headings by their size
B Bullet items, one by one
B Tables, row by row
F 72 382 372 562
P A paragraph after the picture, which should come after it in the reading.
T Region|Sales|Growth / North|1,200|4 % / South|980|7 %
== page 2
H1 Two columns
P The left column comes first. It has two paragraphs that fit in its width.
P Its second paragraph is here.
P The right column follows after the left one has ended.
TXT
check "the blocks in reading order: the running head, page numbers and the label on the picture left out" "diff '$W/reading_want.txt' '$W/reading.txt'"

echo "saving keeps compressed XMP metadata (PDFium drops its /Filter and keeps the compressed bytes)"
python3 - "$W/xmpz.pdf" <<'PY'
import sys, zlib
xmp = (b'<?xpacket begin="\xef\xbb\xbf" id="W5M0MpCehiHzreSzNTczkc9d"?><x:xmpmeta xmlns:x="adobe:ns:meta/"><rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">'
       b'<rdf:Description rdf:about="" xmlns:pdfaid="http://www.aiim.org/pdfa/ns/id/"><pdfaid:part>3</pdfaid:part><pdfaid:conformance>B</pdfaid:conformance></rdf:Description>'
       b'<rdf:Description rdf:about="" xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title><rdf:Alt><rdf:li xml:lang="x-default">Kept</rdf:li></rdf:Alt></dc:title></rdf:Description>'
       b'</rdf:RDF></x:xmpmeta><?xpacket end="w"?>')
z = zlib.compress(xmp)
objs = [b'<< /Type /Catalog /Pages 2 0 R /Metadata 4 0 R >>', b'<< /Type /Pages /Kids [3 0 R] /Count 1 >>',
        b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] >>',
        b'<< /Type /Metadata /Subtype /XML /Filter /FlateDecode /Length %d >>\nstream\n' % len(z) + z + b'\nendstream']
out = b'%PDF-1.7\n'; offs = []
for i, o in enumerate(objs): offs.append(len(out)); out += b'%d 0 obj\n' % (i + 1) + o + b'\nendobj\n'
x = len(out); out += b'xref\n0 %d\n0000000000 65535 f \n' % (len(objs) + 1) + b''.join(b'%010d 00000 n \n' % o for o in offs)
out += b'trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n' % (len(objs) + 1, x)
open(sys.argv[1], 'wb').write(out)
PY
run --resave "$W/xmpz.pdf" "$W/xmpz2.pdf"; run --resave "$W/xmpz2.pdf" "$W/xmpz3.pdf"
check "saved twice, the metadata still says PDF/A-3B and keeps its title (pikepdf)" "python3 -c \"
import pikepdf
for f in ['$W/xmpz2.pdf', '$W/xmpz3.pdf']:
    p = pikepdf.open(f); m = p.open_metadata()
    assert m.get('pdfaid:part') == '3' and m.get('dc:title') == 'Kept', (f, p.Root.Metadata.read_raw_bytes()[:20])
\""

echo "e-invoices (ZUGFeRD / Factur-X): read an ordinary invoice, make a Factur-X PDF/A-3 of it, read and check it"
embedded=$(python3 "$root/tests/make_invoice.py" "$W/inv.pdf")
run --invoice-guess "$W/inv.pdf" "$W/inv-form.txt"
check "the invoice read from the page: number, dates, both parties, VAT IDs, bank" "grep -qx 'Invoice number: 2024-017' '$W/inv-form.txt' && grep -qx 'Invoice date: 2024-03-05' '$W/inv-form.txt' && grep -qx 'Due date: 2024-04-04' '$W/inv-form.txt' && grep -qx 'Seller name: Nordlicht Design GmbH' '$W/inv-form.txt' && grep -qx 'Seller VAT ID: DE298765432' '$W/inv-form.txt' && grep -qx 'Buyer name: Brauerei Sonnenberg KG' '$W/inv-form.txt' && grep -qx 'Buyer city: München' '$W/inv-form.txt' && grep -qx 'Buyer VAT ID: DE811234567' '$W/inv-form.txt' && grep -qx 'IBAN: DE89370400440532013000' '$W/inv-form.txt'"
check "its three lines, hours as hours, and the sums" "[ \$(grep -c '^Line: ' '$W/inv-form.txt') -eq 3 ] && grep -qx 'Line: Etiketten-Gestaltung | 12 | HUR | 95.00 | 19 | S' '$W/inv-form.txt' && grep -q 'without VAT 2370.00, VAT 450.30, total 2820.30' '$W/inv-form.txt'"
if [ -n "$jpeg" ] || [ -n "$embedded" ]; then
  "$prog" --invoice-make "$W/inv.pdf" "$W/inv-form.txt" "$W/fx.pdf" </dev/null >/dev/null 2>&1; rc=$?
  check "made: the check found nothing wrong" "[ $rc -eq 0 ] && [ -s '$W/fx.pdf' ] && [ -s '$W/fx.pdf.xml' ]"
  check "a PDF/A-3 with factur-x.xml as its Alternative, listed in /AF, text/xml, Factur-X XMP (pikepdf)" "python3 -c \"
import pikepdf
p = pikepdf.open('$W/fx.pdf')
a = p.attachments; assert list(a) == ['factur-x.xml'], list(a)
fs = a['factur-x.xml'].obj; assert fs.AFRelationship == '/Alternative' and fs.EF.F.Subtype == '/text/xml'
assert any(x.objgen == fs.objgen for x in p.Root.AF)
m = p.open_metadata(); assert m.get('pdfaid:part') == '3'
x = p.Root.Metadata.read_bytes().decode('utf-8')
assert 'DocumentFileName>factur-x.xml<' in x and 'ConformanceLevel>EN 16931<' in x and 'urn:factur-x:pdfa:CrossIndustryDocument:invoice:1p0#' in x
d = a['factur-x.xml'].get_file().read_bytes(); assert b'urn:cen.eu:en16931:2017' in d and b'<ram:GrandTotalAmount>2820.30</ram:GrandTotalAmount>' in d
\""
  if python3 -c "import facturx" 2>/dev/null; then
    check "the XML meets the Factur-X EN 16931 schema (factur-x library)" "python3 -c \"import facturx;facturx.xml_check_xsd(open('$W/fx.pdf.xml','rb').read(),flavor='factur-x',level='en16931')\" 2>/dev/null"
  fi
  "$prog" --invoice "$W/fx.pdf" "$W/fx.txt" </dev/null >/dev/null 2>&1; rc=$?
  check "read back: nothing wrong, the sums checked" "[ $rc -eq 0 ] && grep -q '^== file factur-x.xml relationship=Alternative mime=text/xml af=1 pdfa=3' '$W/fx.txt' && ! grep -q '^ERROR' '$W/fx.txt' && grep -q '^OK BR-CO-15' '$W/fx.txt' && grep -q 'Invoice 2024-017' '$W/fx.txt'"
  sed 's|<ram:GrandTotalAmount>2820.30<|<ram:GrandTotalAmount>2830.30<|' "$W/fx.pdf.xml" > "$W/fx-bad.xml"
  "$prog" --invoice "$W/fx-bad.xml" "$W/fx-bad.txt" </dev/null >/dev/null 2>&1; rc=$?
  check "a wrong total is found (BR-CO-15)" "[ $rc -eq 5 ] && grep -q '^ERROR BR-CO-15' '$W/fx-bad.txt'"
  run --resave "$W/fx.pdf" "$W/fx2.pdf"
  "$prog" --invoice "$W/fx2.pdf" "$W/fx2.txt" </dev/null >/dev/null 2>&1; rc=$?
  check "saved again, still a Factur-X invoice" "[ $rc -eq 0 ] && grep -q '^== file factur-x.xml relationship=Alternative mime=text/xml af=1 pdfa=3B xmp=factur-x.xml|EN 16931' '$W/fx2.txt'"
fi
"$prog" --invoice "$W/inv.pdf" "$W/inv.txt" </dev/null >/dev/null 2>&1; rc=$?
check "an ordinary PDF has none" "[ $rc -eq 6 ]"
cat > "$W/ubl.xml" <<'XML'
<?xml version="1.0" encoding="UTF-8"?>
<Invoice xmlns="urn:oasis:names:specification:ubl:schema:xsd:Invoice-2" xmlns:cac="urn:oasis:names:specification:ubl:schema:xsd:CommonAggregateComponents-2" xmlns:cbc="urn:oasis:names:specification:ubl:schema:xsd:CommonBasicComponents-2">
<cbc:CustomizationID>urn:cen.eu:en16931:2017#compliant#urn:xeinkauf.de:kosit:xrechnung_3.0</cbc:CustomizationID>
<cbc:ID>R-77</cbc:ID><cbc:IssueDate>2024-06-01</cbc:IssueDate><cbc:DueDate>2024-06-30</cbc:DueDate><cbc:InvoiceTypeCode>380</cbc:InvoiceTypeCode>
<cbc:DocumentCurrencyCode>EUR</cbc:DocumentCurrencyCode><cbc:BuyerReference>04011000-12345-34</cbc:BuyerReference>
<cac:AccountingSupplierParty><cac:Party><cac:PostalAddress><cbc:StreetName>Lindenweg 4</cbc:StreetName><cbc:CityName>Köln</cbc:CityName><cbc:PostalZone>50667</cbc:PostalZone><cac:Country><cbc:IdentificationCode>DE</cbc:IdentificationCode></cac:Country></cac:PostalAddress>
<cac:PartyTaxScheme><cbc:CompanyID>DE123456789</cbc:CompanyID><cac:TaxScheme><cbc:ID>VAT</cbc:ID></cac:TaxScheme></cac:PartyTaxScheme>
<cac:PartyLegalEntity><cbc:RegistrationName>Kontor Ruhr GmbH</cbc:RegistrationName></cac:PartyLegalEntity></cac:Party></cac:AccountingSupplierParty>
<cac:AccountingCustomerParty><cac:Party><cac:PostalAddress><cbc:StreetName>Rathausplatz 1</cbc:StreetName><cbc:CityName>Bonn</cbc:CityName><cbc:PostalZone>53111</cbc:PostalZone><cac:Country><cbc:IdentificationCode>DE</cbc:IdentificationCode></cac:Country></cac:PostalAddress>
<cac:PartyLegalEntity><cbc:RegistrationName>Stadt Bonn</cbc:RegistrationName></cac:PartyLegalEntity></cac:Party></cac:AccountingCustomerParty>
<cac:PaymentMeans><cbc:PaymentMeansCode>58</cbc:PaymentMeansCode><cac:PayeeFinancialAccount><cbc:ID>DE02120300000000202051</cbc:ID></cac:PayeeFinancialAccount></cac:PaymentMeans>
<cac:TaxTotal><cbc:TaxAmount currencyID="EUR">38.00</cbc:TaxAmount><cac:TaxSubtotal><cbc:TaxableAmount currencyID="EUR">200.00</cbc:TaxableAmount><cbc:TaxAmount currencyID="EUR">38.00</cbc:TaxAmount><cac:TaxCategory><cbc:ID>S</cbc:ID><cbc:Percent>19</cbc:Percent><cac:TaxScheme><cbc:ID>VAT</cbc:ID></cac:TaxScheme></cac:TaxCategory></cac:TaxSubtotal></cac:TaxTotal>
<cac:LegalMonetaryTotal><cbc:LineExtensionAmount currencyID="EUR">200.00</cbc:LineExtensionAmount><cbc:TaxExclusiveAmount currencyID="EUR">200.00</cbc:TaxExclusiveAmount><cbc:TaxInclusiveAmount currencyID="EUR">238.00</cbc:TaxInclusiveAmount><cbc:PayableAmount currencyID="EUR">238.00</cbc:PayableAmount></cac:LegalMonetaryTotal>
<cac:InvoiceLine><cbc:ID>1</cbc:ID><cbc:InvoicedQuantity unitCode="HUR">2</cbc:InvoicedQuantity><cbc:LineExtensionAmount currencyID="EUR">200.00</cbc:LineExtensionAmount><cac:Item><cbc:Name>Beratung</cbc:Name><cac:ClassifiedTaxCategory><cbc:ID>S</cbc:ID><cbc:Percent>19</cbc:Percent><cac:TaxScheme><cbc:ID>VAT</cbc:ID></cac:TaxScheme></cac:ClassifiedTaxCategory></cac:Item><cac:Price><cbc:PriceAmount currencyID="EUR">100.00</cbc:PriceAmount></cac:Price></cac:InvoiceLine>
</Invoice>
XML
"$prog" --invoice "$W/ubl.xml" "$W/ubl.txt" </dev/null >/dev/null 2>&1; rc=$?
check "an XRechnung in UBL is read and adds up" "[ $rc -eq 0 ] && grep -q '^Profile: XRechnung 3.0' '$W/ubl.txt' && grep -q 'Kontor Ruhr GmbH' '$W/ubl.txt' && grep -q 'Beratung' '$W/ubl.txt' && ! grep -q '^ERROR' '$W/ubl.txt'"

echo "accessible PDFs (PDF/UA): tags made from the pages, a plan edited, the check"
uaembedded=$(python3 "$root/tests/make_ua_sample.py" "$W/ua.pdf")
run --ua-plan "$W/ua.pdf" "$W/ua-plan.txt"
check "the plan: title, headings, paragraphs, list items, a table, a figure; running heads and page numbers left out" "grep -qx 'Title: Annual Safety Report' '$W/ua-plan.txt' && grep -qx '#1 Heading 1: Annual Safety Report' '$W/ua-plan.txt' && grep -qx '#2 Heading 2: Summary' '$W/ua-plan.txt' && grep -qx '#5 List item: New lifting rules for the cranes' '$W/ua-plan.txt' && grep -qx '#7 Figure:' '$W/ua-plan.txt' && grep -q '^#10 Table: Quarter | Minor | Serious (5 rows)' '$W/ua-plan.txt' && ! grep -q 'Harbour Works\|^#.*Page [12]$' '$W/ua-plan.txt'"
"$prog" --ua-check "$W/ua.pdf" "$W/ua-check0.txt" </dev/null >/dev/null 2>&1; rc=$?
check "untagged: the check says it does not meet PDF/UA" "[ $rc -eq 5 ] && grep -q '^tagged|failed' '$W/ua-check0.txt' && grep -q '^ua-id|failed' '$W/ua-check0.txt' && grep -q '^content|failed' '$W/ua-check0.txt'"
"$prog" --ua-tag "$W/ua.pdf" auto "$W/ua-auto.pdf" "$W/ua-auto.txt" </dev/null >/dev/null 2>&1; rc=$?
"$prog" --ua-check "$W/ua-auto.pdf" "$W/ua-check1.txt" </dev/null >/dev/null 2>&1; rc2=$?
check "tagged as read: everything tagged, only the picture's description missing" "[ $rc -eq 0 ] && [ $rc2 -eq 5 ] && grep -q '^content|passed' '$W/ua-check1.txt' && grep -q '^alt|failed' '$W/ua-check1.txt' && [ \$(grep -c '|failed|' '$W/ua-check1.txt') -eq \$([ -n '$uaembedded' ] && echo 1 || echo 2) ] && grep -qx 'annotations 1' '$W/ua-auto.txt'"
python3 - "$W/ua-plan.txt" "$W/ua-edited.txt" <<'PY'
import sys
lines = open(sys.argv[1], encoding="utf-8").read().split("\n")
lines = [l.replace("#7 Figure:", "#7 Figure: A bar chart: incidents fell in each quarter") for l in lines]
lines = [l.replace("#2 Heading 2:", "#2 Heading 3:") for l in lines]            # a level skipped: put right when tagged
i9 = next(i for i, l in enumerate(lines) if l.startswith("#9 ")); i11 = next(i for i, l in enumerate(lines) if l.startswith("#11 "))
l11 = lines.pop(i11); lines.insert(i9, l11)                                          # the note before the table's heading
lines = [l for l in lines if not l.startswith("#8 ")]                               # the web address: not read
lines = [l.replace("Language: en-US", "Language: en-GB") for l in lines]
open(sys.argv[2], "w", encoding="utf-8").write("\n".join(lines))
PY
"$prog" --ua-tag "$W/ua.pdf" "$W/ua-edited.txt" "$W/ua-tagged.pdf" "$W/ua-tagged.txt" </dev/null >/dev/null 2>&1; rc=$?
"$prog" --ua-check "$W/ua-tagged.pdf" "$W/ua-check2.txt" "$W/ua-report.pdf" </dev/null >/dev/null 2>&1; rc2=$?
check "tagged after the edited plan: the check passes$([ -z "$uaembedded" ] && echo ' (but for the fonts, not embedded here)')" "[ $rc -eq 0 ] && grep -qx 'described 1' '$W/ua-tagged.txt' && grep -q '^alt|passed' '$W/ua-check2.txt' && grep -q '^headings|passed' '$W/ua-check2.txt' && if [ -n '$uaembedded' ]; then [ $rc2 -eq 0 ]; else [ \$(grep -c '|failed|' '$W/ua-check2.txt') -eq 1 ] && grep -q '^fonts|failed' '$W/ua-check2.txt'; fi && [ -s '$W/ua-report.pdf' ]"
check "the tags in the file (pikepdf): order, kinds, description, table headings, the link, parent tree, language, PDF/UA in the metadata" "python3 -c \"
import pikepdf
p = pikepdf.open('$W/ua-tagged.pdf')
r = p.Root; t = r.StructTreeRoot
assert r.MarkInfo.Marked == True and str(r.Lang) == 'en-GB' and r.ViewerPreferences.DisplayDocTitle == True
assert str(p.docinfo.Title) == 'Annual Safety Report'
m = p.open_metadata(); assert m.get('pdfuaid:part') == '1' and 'Annual Safety Report' in str(m.get('dc:title'))
kids = list(t.K.K)
kinds = [str(k.S) for k in kids]
assert kinds == ['/H1', '/H2', '/P', '/H2', '/L', '/Figure', '/Link', '/P', '/H2', '/Table'], kinds   # (the link's text is not read: the link alone)
assert str(kids[5].Alt) == 'A bar chart: incidents fell in each quarter' and '/BBox' in kids[5].A
rows = list(kids[9].K); assert len(rows) == 5 and all(str(c.S) == '/TH' and c.A.Scope == '/Column' for c in rows[0].K) and str(rows[1].K[0].S) == '/TD'
assert [str(x.S) for x in kids[4].K] == ['/LI', '/LI'] and str(kids[4].K[0].K.S) == '/LBody'
def links(e):
    if isinstance(e, pikepdf.Dictionary):
        if e.get('/S') == '/Link': yield e
        k = e.get('/K')
        for x in (k if isinstance(k, pikepdf.Array) else [k] if k is not None else []): yield from links(x)
ls = list(links(t.K)); assert len(ls) == 1 and [x for x in ls[0].K][0].Type == '/OBJR'
a = p.pages[0].Annots[0]; assert a.StructParent >= 2 and p.pages[0].Tabs == '/S' and p.pages[0].StructParents == 0 and p.pages[1].StructParents == 1
nums = list(t.ParentTree.Nums); assert nums[0] == 0 and len(nums[1]) > 5 and nums[2] == 1
c = p.pages[0].Contents.read_bytes(); assert b'/Artifact BMC' in c and b'/H1 <</MCID 0>> BDC' in c
\""
if python3 -c "import pypdfium2" 2>/dev/null; then
  check "the pages look as before (drawn by PDFium)" "python3 -c \"
import pypdfium2 as pdfium
from PIL import ImageChops
a, b = pdfium.PdfDocument('$W/ua.pdf'), pdfium.PdfDocument('$W/ua-tagged.pdf')
for i in range(len(a)):
    x = a[i].render(scale=1).to_pil().convert('L'); y = b[i].render(scale=1).to_pil().convert('L')
    d = ImageChops.difference(x, y).point(lambda v: 255 if v > 40 else 0)
    assert d.getbbox() is None or sum(d.histogram()[255:]) < x.size[0] * x.size[1] * 0.001, i
\""
fi
"$prog" --ua-plan "$W/ua-tagged.pdf" "$W/ua-plan2.txt" </dev/null >/dev/null 2>&1
check "opened again: the plan keeps the order, the kinds, the description and what was left out" "grep -qx '#7 Figure: A bar chart: incidents fell in each quarter' '$W/ua-plan2.txt' && grep -qx '#8 Decoration: More at https://example.org/safety' '$W/ua-plan2.txt' && grep -qx '#2 Heading 2: Summary' '$W/ua-plan2.txt' && [ \$(grep -n '^#11 ' '$W/ua-plan2.txt' | cut -d: -f1) -lt \$(grep -n '^#9 ' '$W/ua-plan2.txt' | cut -d: -f1) ] && grep -qx 'Language: en-GB' '$W/ua-plan2.txt'"
printf 'Title: Report\n#1 Headline: Annual Safety Report\n' > "$W/ua-bad.txt"
"$prog" --ua-tag "$W/ua.pdf" "$W/ua-bad.txt" "$W/ua-bad.pdf" </dev/null >/dev/null 2>"$W/ua-bad.err"; rc=$?
check "a plan with an unknown kind is refused, saying which line" "[ $rc -eq 5 ] && grep -q 'Line 2' '$W/ua-bad.err' && grep -q 'Headline' '$W/ua-bad.err' && [ ! -e '$W/ua-bad.pdf' ]"
printf 'Title: Report\n#1 Paragraph: a\n#1 Paragraph: b\n' > "$W/ua-bad.txt"
"$prog" --ua-tag "$W/ua.pdf" "$W/ua-bad.txt" "$W/ua-bad.pdf" </dev/null >/dev/null 2>"$W/ua-bad.err"; rc=$?
check "a part listed twice is refused" "[ $rc -eq 5 ] && grep -q 'listed twice' '$W/ua-bad.err'"
if [ -n "$embedded" ]; then
  "$prog" --ua-tag "$W/fx.pdf" auto "$W/fx-ua.pdf" </dev/null >/dev/null 2>&1; rc=$?
  "$prog" --invoice "$W/fx-ua.pdf" "$W/fx-ua.txt" </dev/null >/dev/null 2>&1; rc2=$?
  check "an e-invoice tagged: still PDF/A-3 with its Factur-X XML, PDF/UA named in its metadata with the schema PDF/A asks for" "[ $rc -eq 0 ] && [ $rc2 -eq 0 ] && python3 -c \"
import pikepdf
p = pikepdf.open('$W/fx-ua.pdf'); m = p.open_metadata()
assert m.get('pdfaid:part') == '3' and m.get('pdfuaid:part') == '1'
x = p.Root.Metadata.read_bytes().decode('utf-8'); assert x.count('http://www.aiim.org/pdfua/ns/id/</pdfaSchema:namespaceURI>') == 1 and 'factur-x.xml' in x
\""
fi
if [ -n "${FEATHER_VERAPDF:-}" ]; then
  check "veraPDF: PDF/UA-1$([ -z "$uaembedded" ] && echo ', all but the fonts')" "$FEATHER_VERAPDF --flavour ua1 --format xml '$W/ua-tagged.pdf' 2>/dev/null | python3 -c \"
import sys, re
s = sys.stdin.read(); bad = set(re.findall(r'clause=.([0-9.]+).[^>]*status=.failed', s))
assert bad <= ({'7.21.4.1'} if not '$uaembedded' else set()), bad
\""
fi

echo "read aloud: words on the page, sentences"
run --readaloud "$W/version1.pdf" "$W/ra.txt"
check "each word found on its page"  "grep -q '^Payment=1:Payment$' '$W/ra.txt' && grep -q '^Second=2:Second$' '$W/ra.txt' && grep -q '^Final=3:Final$' '$W/ra.txt'"
check "back, here, next sentence"     "grep -q '^back=The quick|here=Payment i|next=Second pa$' '$W/ra.txt'"

echo "form calculations and checks"
run --formcalc "$W/order.pdf" "$W/fc.txt" "$W/fc.pdf"
check "set and read back"            "grep -q '^set=1111111$' '$W/fc.txt' && grep -q '^calc total=Sum price tax$' '$W/fc.txt' && grep -q '^rule qty kind=2 dec=0 min=1 max=100$' '$W/fc.txt'"
check "the total worked out"         "grep -q '^total=118.59$' '$W/fc.txt'"
check "bad values found, good ones pass" "grep -q '^problem qty: Type a number from 1 to 100.$' '$W/fc.txt' && grep -q '^problem email:' '$W/fc.txt' && grep -q '^problem date: That day does not exist' '$W/fc.txt' && ! grep -q '^problem phone' '$W/fc.txt' && grep -q '^ok: |$' '$W/fc.txt'"
check "Acrobat's own scripts and order (pikepdf)" "python3 -c \"
import pikepdf;p=pikepdf.open('$W/fc.pdf');f={str(x.T):x for x in p.Root.AcroForm.Fields}
assert str(f['total'].AA.C.JS)=='AFSimple_Calculate(\\\"SUM\\\", new Array(\\\"price\\\", \\\"tax\\\"));'
assert str(f['qty'].AA.V.JS)=='AFRange_Validate(true, 1, true, 100);' and 'AFNumber_Keystroke(0' in str(f['qty'].AA.K.JS)
assert [str(x.T) for x in p.Root.AcroForm.CO]==['total']\""

echo "pen pressure"
run --pressureink "$W/order.pdf" "$W/pen.pdf"; run --export png "$W/pen.pdf" "$W/pen.png" 72
check "thin where light, thick where hard" "python3 -c \"
from PIL import Image
im=Image.open('$W/pen-1.png').convert('L');w,h=im.size
t=lambda x: sum(1 for yy in range(int(412/842*h),int(472/842*h)) if im.getpixel((int(x/595*w),yy))<128)
a,b,c=t(110),t(300),t(490);assert 2<=a<b<c and c>=12,(a,b,c)\""
check "the stroke kept for other readers (pikepdf)" "python3 -c \"
import pikepdf;p=pikepdf.open('$W/pen.pdf');a=[x for x in p.pages[0].Annots if x.Subtype=='/Ink'][0];assert len(a.InkList[0])==82 and '/AP' in a\""

echo "sensitive information"
run --sensitive "$W/sensitive.pdf" "$W/sens.txt"; rc=$?
check "lists without changing (exit code)" "[ $rc -eq 0 ] && grep -q '^found=10$' '$W/sens.txt'"
for want in "E-mail address|priya.sharma@example.co.in" "E-mail address|p_s+bills@mail.example.com" "Phone number|+91 98450 12345" \
            "Phone number|(080) 2345 6789" "Phone number|9876543210" "PAN|ABCPE1234F" "Bank account or IFSC|123456789012345" \
            "Bank account or IFSC|SBIN0001234"; do
  check "finds $want" "grep -qF '|$want' '$W/sens.txt'"; done
aad="$(cat "$W/sensitive-aadhaar.txt")"
check "finds the Aadhaar number (check digit valid)" "grep -qF 'Aadhaar number|${aad:0:4} ${aad:4:4} ${aad:8:4}' '$W/sens.txt'"
check "second page searched too"    "grep -qF '2|E-mail address|accounts@example.org' '$W/sens.txt'"
check "look-alikes left alone (dates, amounts, ISBN, wrong check digit, bad PAN)" "! grep -qE '2026-11|1,234|978-3|ABCDE1234F|localhost|[|]4521|[|]12345\$' '$W/sens.txt' && [ \$(grep -c 'Aadhaar' '$W/sens.txt') -eq 1 ]"
run --sensitive "$W/sensitive.pdf" "$W/sens2.txt" "$W/sens-red.pdf"; rc=$?
check "all redacted, none left in the file" "[ $rc -eq 0 ] && grep -q 'left=0' '$W/sens2.txt'"
check "redacted text gone (pdfminer)" "! text '$W/sens-red.pdf' | grep -qE 'priya|ABCPE|98450'"
run --sensitive "$W/sensitive2.pdf" "$W/sens3.txt"; rc=$?
card="$(cat "$W/sensitive2-card.txt")"; gstin="$(cat "$W/sensitive2-gstin.txt")"
for want in "s name|Priya Sharma" "s name|RAJESH KUMAR" "s name|Anand Rao" "s name|John Smith" "s name|A. K. Menon" \
            "Date of birth|12/03/1990" "Date of birth|5th March 1985" "Postal address|No. 12, 4th Cross, Indiranagar" \
            "Card number (credit or debit)|${card:0:4} ${card:4:4} ${card:8:4} ${card:12:4}" "|K1234567" "|ABC1234567" "|$gstin" \
            "|MH12 20110012345" "|KA 01 AB 1234" "|GB82 WEST 1234 5698 7654 32" "|123-45-6789" "IP address|192.168.1.20"; do
  check "finds $want" "grep -qF '$want' '$W/sens3.txt'"; done
check "the address takes its second line" "grep -A1 -F 'Postal address|No. 12' '$W/sens3.txt' | grep -qF 'Karnataka 560038'"
check "look-alikes left alone (title, wrong card check digit, dates, version, company and bank names, a city alone, codes)" \
  "[ \$(grep -c '' '$W/sens3.txt') -eq 19 ] && ! grep -qE '[|](Mr|Northwind|State Bank|Grace|Monday)|2026-11|10[.]0[.]|560001|AB12345678|ABCDE1234F|1,234' '$W/sens3.txt'"
check "the text is gone"            "! text '$W/red.pdf' | grep -q 'Quarterly'"

echo "forms"
python3 - "$W" <<'PY'
import sys
from reportlab.lib.pagesizes import A4
from reportlab.pdfgen import canvas
c=canvas.Canvas(sys.argv[1]+'/flat.pdf',pagesize=A4); c.setFont('Helvetica',12)
c.drawString(72,730,'Name: ____________________________'); c.drawString(72,690,'Email:'); c.line(120,688,380,688)
c.rect(72,640,10,10); c.drawString(90,641,'I agree'); c.save()
PY
run --formdetect "$W/flat.pdf" "$W/flat_f.pdf"
check "fields created"              "python3 -c \"import pikepdf;p=pikepdf.open('$W/flat_f.pdf');assert len(p.Root.AcroForm.Fields)==3\""
printf 'Name,Email,I agree\nAnna,a@x.org,yes\n' > "$W/people.csv"
run --formfill "$W/flat_f.pdf" "$W/people.csv" "$W/filled"
check "values filled in"            "python3 -c \"import pikepdf;p=pikepdf.open('$W/filled/row1.pdf');v={str(f.T):str(f.get('/V')) for f in p.Root.AcroForm.Fields};assert v['Name']=='Anna' and v['I agree']=='/Yes',v\""
run --formexport "$W/filled/row1.pdf" "$W/ans.csv"
check "answers exported"            "grep -q 'Anna' '$W/ans.csv'"
run --formtest "$W/rich.pdf" "$W/ft"
check "all kinds filled"            "grep -q 'size=Medium\[x\].*colour=Green when=25.10.2026 who=Ann agree=Yes\[x\]' '$W/ft.txt'"
check "reset clears them"           "grep -q '^reset: size=Off size=Off size=Off colour= when= who= agree=Off' '$W/ft.txt'"
check "flatten leaves no fields"    "grep -q 'fields after flatten: 0' '$W/ft.txt' && text '$W/ft-flat.pdf' | grep -q 'Medium'"

echo "visual compare"
run --visualdiff "$W/rich.pdf" "$W/red.pdf" "$W/vd.png" 1
check "overlay written"             "[ -s '$W/vd.png' ] && grep -q 'ok=1' '$W/vd.png.txt'"

echo "text and Markdown to PDF"
printf '# Shopping list\n\n- **Milk** and bread\n- Eggs\n\n| Item | Qty |\n|---|---|\n| Tea | 2 |\n' > "$W/list.md"
run --topdf "$W/list.md" "$W/list.pdf"
check "heading and table text"      "text '$W/list.pdf' | grep -q 'Shopping list' && text '$W/list.pdf' | grep -q 'Tea'"

echo "hidden data"
python3 -c "
import pikepdf
p=pikepdf.open('$W/rich.pdf'); p.docinfo['/Author']='Secret Person'
p.attachments['payroll.txt']=pikepdf.AttachedFileSpec(p,b'salaries')
p.save('$W/dirty.pdf')"
run --sanitize "$W/dirty.pdf" "$W/clean.pdf"
check "author and attachment gone"  "! grep -aq -e 'Secret Person' -e salaries '$W/clean.pdf' && python3 -c \"import pikepdf;assert len(pikepdf.open('$W/clean.pdf').attachments)==0\""
check "report written"              "[ -s '$W/clean.pdf.txt' ]"
check "text kept"                   "text '$W/clean.pdf' | grep -q 'Quarterly Report'"

echo "page tools"
python3 -c "
import pikepdf
p=pikepdf.open('$W/rich.pdf'); p.pages.append(p.pages[0]); p.save('$W/twice.pdf')"
run --pages "$W/twice.pdf" "$W/once.pdf" nodupes
check "duplicate page removed"      "[ \$(pages '$W/once.pdf') -eq 1 ]"
run --pages "$W/twice.pdf" "$W/hf.pdf" header
check "header and page numbers"     "text '$W/hf.pdf' | grep -q 'Page 2 of 2'"
run --pages "$W/twice.pdf" "$W/rev.pdf" reverse
check "reversed"                    "[ \$(pages '$W/rev.pdf') -eq 2 ]"

echo "picture tools"
python3 -c "
from PIL import Image, ImageDraw
im=Image.new('RGB',(300,300),'white'); d=ImageDraw.Draw(im); d.rectangle((20,20,280,280),fill='green'); im.save('$W/sq.png')"
run --pictest "$W/img.pdf" "$W/pt" "$W/sq.png"
check "all picture tools ran"       "[ \$(grep -c ' ok ' '$W/pt.txt') -eq 11 ]"
check "extracted picture"           "python3 -c \"from PIL import Image;assert Image.open('$W/pt-extract.png').size[0]>1000\""

if [ -n "$jpeg" ]; then
echo "PDF/A-2b copy"
python3 -c "
import pikepdf
p=pikepdf.open('$W/rich.pdf'); p.pages.append(p.pages[0])
link=p.make_indirect(pikepdf.Dictionary(Type=pikepdf.Name.Annot,Subtype=pikepdf.Name.Link,Rect=[72,700,300,720],Dest=[p.pages[1].obj,pikepdf.Name.Fit]))
p.pages[0].obj['/Annots']=pikepdf.Array([link])
p.attachments['a.txt']=pikepdf.AttachedFileSpec(p,b'x')
p.Root.OpenAction=pikepdf.Dictionary(S=pikepdf.Name.JavaScript,JS='app.alert(1)')
p.save('$W/arch.pdf')"
run --pdfa "$W/arch.pdf" "$W/arch-a.pdf"
check "converted"                   "grep -q '^ok=1' '$W/arch-a.pdf.txt'"
check "names PDF/A-2b, sRGB intent" "python3 -c \"
import pikepdf;p=pikepdf.open('$W/arch-a.pdf');m=p.Root.Metadata.read_bytes()
assert b'<pdfaid:part>2</pdfaid:part>' in m and b'<pdfaid:conformance>B</pdfaid:conformance>' in m
oi=p.Root.OutputIntents[0];assert oi.S=='/GTS_PDFA1' and oi.DestOutputProfile.N==3 and '/ID' in p.trailer\""
check "no script, attachment"       "python3 -c \"
import pikepdf;p=pikepdf.open('$W/arch-a.pdf');assert '/OpenAction' not in p.Root and len(p.attachments)==0\""
check "text still searchable"       "text '$W/arch-a.pdf' | grep -q 'Quarterly Report'"
fi

echo "search all PDFs in a folder"
mkdir -p "$W/lib/sub"; cp "$W/rich.pdf" "$W/lib/"; cp "$W/img.pdf" "$W/lib/sub/"
HOME="$W/home" run --search "$W/lib" "Quarterly" "$W/srch.txt"
check "finds the phrase"            "grep -q 'rich.pdf|1|' '$W/srch.txt'"
HOME="$W/home" run --search "$W/lib" "Quarterly" "$W/srch2.txt"
check "second search uses the saved index" "grep -q 'scanned=0' '$W/srch2.txt'"
HOME="$W/home" run --search "$W/lib" "Picture test" "$W/srch3.txt"
check "looks in subfolders"         "grep -q 'sub/img.pdf|1|' '$W/srch3.txt'"

echo "text recognition (OCR)"
"$prog" --ocr "$W/scan.pdf" "$W/scan_ocr.pdf" eng </dev/null >/dev/null 2>"$W/ocr.err"; rc=$?
if [ $rc -eq 5 ] && [ -n "${FEATHER_STRICT:-}" ]; then bad "OCR by command line (exit 5: $(cat "$W/ocr.err"))"; elif [ $rc -eq 5 ]; then echo "  skip OCR engine not in this build"; else
[ $rc -eq 0 ] || echo "  (exit code $rc: $(cat "$W/ocr.err"))"
check "words recognised"            "text '$W/scan_ocr.pdf' | tr -s ' \\n' ' ' | grep -qi 'supplier shall deliver'"; echo "  (the text found: $(text "$W/scan_ocr.pdf" | tr -s ' \n' ' ' | head -c 300))"
fi

echo "tables inside a form object (PDFs saved from Word on a Mac)"
python3 - "$W" <<'PY'
import sys
from reportlab.pdfgen import canvas
c=canvas.Canvas(sys.argv[1]+'/formtbl.pdf',pagesize=(595,842))
c.beginForm('Page')
rows=[("Course Code","1BMEL306","Semester","III"),("Credits","2","CIE Marks","50")]
xs=[60,230,380,500,560]; top=700; h=24
for i,r in enumerate(rows):
    for j,v in enumerate(r): c.setFont('Times-Roman',11); c.drawString(xs[j]+4, top-i*h-17, v)
for i in range(len(rows)+1): c.line(xs[0],top-i*h,xs[-1],top-i*h)
for x in xs: c.line(x,top,x,top-len(rows)*h)
c.endForm(); c.doForm('Page'); c.save()
PY
run --tableedit "$W/formtbl.pdf" "$W/formtbl_e.pdf" 1 300 690 cell 0 1 "1BMEL307"
check "the cell is changed"          "text '$W/formtbl_e.pdf' | grep -q '1BMEL307'"
check "the old text is gone, not drawn over" "! text '$W/formtbl_e.pdf' | grep -q '1BMEL306' && [ \$(text '$W/formtbl_e.pdf' | grep -o 'Course Code' | wc -l) -eq 1 ]"

echo "digital signatures"
if python3 - "$W" <<'PY' 2>/dev/null
import sys, datetime
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.hazmat.primitives.serialization import pkcs12
key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Check Signer")])
now = datetime.datetime.now(datetime.timezone.utc)
cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key()).serial_number(x509.random_serial_number())
        .not_valid_before(now - datetime.timedelta(days=1)).not_valid_after(now + datetime.timedelta(days=30)).sign(key, hashes.SHA256()))
enc = (serialization.PrivateFormat.PKCS12.encryption_builder().kdf_rounds(2048)
       .key_cert_algorithm(pkcs12.PBES.PBESv1SHA1And3KeyTripleDESCBC).hmac_hash(hashes.SHA1()).build(b"pw"))
open(sys.argv[1] + "/t.p12", "wb").write(pkcs12.serialize_key_and_certificates(b"Check Signer", key, cert, None, enc))
PY
then
  "$prog" --sign "$W/rich.pdf" "$W/signed.pdf" "$W/t.p12" pw - visible </dev/null >/dev/null 2>"$W/sign.err"; rc=$?
  if [ $rc -eq 5 ] && [ -n "${FEATHER_STRICT:-}" ]; then bad "signing by command line (exit 5: $(cat "$W/sign.err"))"; elif [ $rc -eq 5 ] && grep -q "not available" "$W/sign.err"; then echo "  skip signing not in this build"; else
  [ $rc -eq 0 ] || echo "  (exit code $rc: $(cat "$W/sign.err" "$W/signed.pdf.error.txt" 2>/dev/null))"
  check "signed copy written"         "[ -s '$W/signed.pdf' ]"
  run --checksig "$W/signed.pdf" "$W/sig.txt"
  check "own check: valid (signer not trusted here)" "grep -q '^VALID' '$W/sig.txt' && grep -q 'Check Signer' '$W/sig.txt'"
  python3 -c "import sys; w=sys.argv[1]; d=bytearray(open(w+'/signed.pdf','rb').read()); d[60]^=1; open(w+'/tampered.pdf','wb').write(d)" "$W"
  run --checksig "$W/tampered.pdf" "$W/sig2.txt"
  check "own check: tampering found"  "grep -q '^CHANGED' '$W/sig2.txt'"
  check "still opens (pikepdf), one signature field" "python3 -c \"import pikepdf;p=pikepdf.open('$W/signed.pdf');assert len(p.Root.AcroForm.Fields)==1\""
  fi
else echo "  skip no cryptography module"; fi

echo "batch: a whole folder"
mkdir -p "$W/bin/sub" "$W/bout"; cp "$W/rich.pdf" "$W/bin/"; cp "$W/rich.pdf" "$W/bin/sub/other.pdf"
printf '[batch]\ninput=%s\noutput=%s\nsubfolders=1\nwatermark=DRAFT\nuserPassword=open1\n' "$W/bin" "$W/bout" > "$W/preset.ini"
run --batch "$W/preset.ini"; rc=$?
check "both files done (subfolder kept)" "[ $rc -eq 0 ] && [ -s '$W/bout/rich.pdf' ] && [ -s '$W/bout/sub/other.pdf' ]"
check "watermark and password set"   "python3 -c \"import pikepdf;p=pikepdf.open('$W/bout/sub/other.pdf',password='open1');assert p.is_encrypted\" && python3 -c \"import sys;from pdfminer.high_level import extract_text;t=extract_text(sys.argv[1],password='open1');assert 'DRAFT' in t or 'AFT' in t\" '$W/bout/rich.pdf'"

echo "one font out of a collection file (edited text in fonts such as Helvetica on the Mac)"
ttc=""; for f in /System/Library/Fonts/Helvetica.ttc /usr/share/fonts/truetype/wqy/wqy-zenhei.ttc; do [ -f "$f" ] && { ttc="$f"; break; }; done
if [ -n "$ttc" ] && python3 -c "import fontTools" 2>/dev/null; then
  run --sfnttest "$ttc" 1 "$W/one.ttf"
  check "a font file of its own, checksums right (fontTools)" "python3 -c \"
from fontTools.ttLib import TTFont, TTCollection
f=TTFont('$W/one.ttf', checkChecksums=2); c=TTCollection('$ttc').fonts[1]
assert f['maxp'].numGlyphs==c['maxp'].numGlyphs and f['name'].getDebugName(4)==c['name'].getDebugName(4)\""
else echo "  skip no collection font or fontTools here"; fi

echo "numbered list items (editing a paragraph)"
python3 - "$W" <<'PY'
import sys
from reportlab.pdfgen import canvas
from reportlab.pdfbase.pdfmetrics import stringWidth
c=canvas.Canvas(sys.argv[1]+'/list.pdf',pagesize=(612,792))
items=[("2.",["Explain the types of controllers with their transfer functions and mention","their advantages."]),
       ("3.",["Explain proportional-plus-integral (PI) controller with its characteristics","and block diagram."]),
       ("4.",["Explain the proportional-derivative (PD) controller with its","characteristics and block diagram."])]
y=700; right=520
for num,lines in items:
    c.setFont('Times-Roman',14); c.drawString(72,y,num)
    for k,l in enumerate(lines):
        t=c.beginText(); t.setFont('Times-Roman',14); t.setTextOrigin(97,y)
        if k==0:   # justified: the spaces widened to reach the right edge
            gaps=l.count(' '); t.setWordSpace((right-97-stringWidth(l,'Times-Roman',14))/gaps)
        else: t.setWordSpace(0)
        t.textOut(l); c.drawText(t); y-=18.5
c.save()
PY
run --paratest "$W/list.pdf" "$W/list_e.pdf" "$W/list.txt" 200 667 append "Draw it neatly."
check "item 3 alone, both its lines"   "grep -q '^text=Explain proportional-plus-integral (PI) controller with its characteristics and block diagram.$' '$W/list.txt'"
check "justified, as it is set"        "grep -q 'align=3' '$W/list.txt'"
check "numbers and the other items kept" "text '$W/list_e.pdf' > '$W/list_e.txt'; grep -qE '^3\.( |$)' '$W/list_e.txt' && grep -q 'Explain proportional-plus-integral' '$W/list_e.txt' && grep -q 'their advantages.' '$W/list_e.txt' && grep -q 'Draw it neatly.' '$W/list_e.txt'"

echo "fonts and comment shapes"
run --fonts "$W/rich.pdf" "$W/fonts.txt"
check "lists the fonts, not embedded" "grep -q \$'^Helvetica\tType 1\tno' '$W/fonts.txt'"
run --annottest "$W/rich.pdf" "$W/shapes.pdf"
check "polygon, cloud and callout"  "python3 -c \"import pikepdf;p=pikepdf.open('$W/shapes.pdf');assert len(p.pages[0].Annots)==3\""

echo "page colours: blackboard (AMOLED black)"
python3 - "$W" <<'PY'
import sys
from reportlab.pdfgen import canvas
from reportlab.lib.utils import ImageReader
from PIL import Image
d=sys.argv[1]
im=Image.new("RGB",(100,100),(30,120,200)); im.save(d+"/bb_pic.png")
c=canvas.Canvas(d+"/bb.pdf",pagesize=(400,300))
c.setFillColorRGB(0,0,0); c.rect(20,240,80,30,fill=1,stroke=0)          # black "text" block
c.setFillColorRGB(0.85,0.1,0.1); c.rect(120,240,80,30,fill=1,stroke=0)  # red text
c.setFillColorRGB(1,1,0.5); c.rect(220,240,80,30,fill=1,stroke=0)       # a light yellow highlight
c.drawImage(ImageReader(d+"/bb_pic.png"),50,50,width=100,height=100)
c.save()
PY
run --pagecolours "$W/bb.pdf" "$W/bb_inv.ppm" blackboard
run --pagecolours "$W/bb.pdf" "$W/bb_orig.ppm" blackboard-original
pix() { python3 -c "from PIL import Image;print(*Image.open('$1').getpixel(($2,$3)))"; }   # at 2x: (x*2, (300-y)*2)
check "inverted: paper pure black"        "[ \"\$(pix $W/bb_inv.ppm 700 20)\" = '0 0 0' ]"
check "inverted: black text white"        "[ \"\$(pix $W/bb_inv.ppm 120 90)\" = '255 255 255' ]"
check "inverted: picture inverted"        "[ \"\$(pix $W/bb_inv.ppm 200 400)\" = '225 135 55' ]"
check "original: paper pure black"        "[ \"\$(pix $W/bb_orig.ppm 700 20)\" = '0 0 0' ]"
check "original: black text white"        "[ \"\$(pix $W/bb_orig.ppm 120 90)\" = '255 255 255' ]"
check "original: red stays red"           "python3 -c \"from PIL import Image;r,g,b=Image.open('$W/bb_orig.ppm').getpixel((320,90));assert r>200 and g<60 and b<60\""
check "original: picture as it is"        "[ \"\$(pix $W/bb_orig.ppm 200 400)\" = '30 120 200' ] && grep -q pictures=1 '$W/bb_orig.ppm.txt'"
check "original: highlight a dark tint"   "python3 -c \"from PIL import Image;r,g,b=Image.open('$W/bb_orig.ppm').getpixel((520,90));assert 100<r<160 and 100<g<160 and b<10\""

echo "LaTeX fonts: the style a paragraph is edited in"
python3 - "$W" <<'PY'
import sys, pikepdf
from reportlab.pdfgen import canvas
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
d=sys.argv[1]
import os
pairs=[('/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf','/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf'),
       ('/System/Library/Fonts/Supplemental/Times New Roman Bold.ttf','/System/Library/Fonts/Supplemental/Times New Roman.ttf'),
       ('C:/Windows/Fonts/timesbd.ttf','C:/Windows/Fonts/times.ttf')]
pair=next((p for p in pairs if os.path.exists(p[0]) and os.path.exists(p[1])), None)
if not pair: print('  skip no serif TrueType font here'); sys.exit(0)
pdfmetrics.registerFont(TTFont('SB',pair[0]))
pdfmetrics.registerFont(TTFont('SR',pair[1]))
c=canvas.Canvas(d+'/texraw.pdf',pagesize=(595,842))
c.setFont('SR',17); c.drawString(72,780,'2. Enumerate the limitations of both online and offline')
c.setFont('SB',17); c.drawString(72,735,'Module 5 (b)')
c.setFont('SR',17); c.drawString(72,700,'1. Define a material handling system.')
c.save()
p=pikepdf.open(d+'/texraw.pdf')   # the fonts named as pdfTeX names LaTeX's Times (bold "Medi"), with its font flags
for f in p.pages[0].Resources.Font.values():
    new=pikepdf.Name('/ABCDEF+NimbusRomNo9L-Medi' if 'Bold' in str(f.BaseFont) else '/GHIJKL+NimbusRomNo9L-Regu')
    for x in [f]+list(f.get('/DescendantFonts') or []):
        x.BaseFont=new
        if '/FontDescriptor' in x: x.FontDescriptor.FontName=new; x.FontDescriptor.Flags=4
p.save(d+'/tex.pdf')
PY
if [ -f "$W/tex.pdf" ]; then
run --paratest "$W/tex.pdf" "$W/tex_e.pdf" "$W/tex.txt" 120 740 append "Revised"   # (no leading "-": the Mac app takes "-word" for a setting)
check "a LaTeX bold heading is a bold serif" "grep -q 'style family=1 bold=1 italic=0 size=17.0 font=NimbusRomNo9L-Medi' '$W/tex.txt'"
run --paratest "$W/tex.pdf" "$W/tex_b.pdf" "$W/tex2.txt" 120 703 same
check "its body text a regular serif"      "grep -q 'style family=1 bold=0 italic=0' '$W/tex2.txt'"
check "a heading grows along its line, not onto a second" "python3 '$root/tests/engine/sameline.py' '$W/tex_e.pdf' Module Revised"
if ! python3 "$root/tests/engine/sameline.py" "$W/tex_e.pdf" Module Revised >/dev/null 2>&1; then   # what the Mac made of it
  echo "  -- the edit's report:"; sed 's/^/     /' "$W/tex.txt"
  python3 -c "
import pikepdf,sys
p=pikepdf.open('$W/tex_e.pdf'); pg=p.pages[0]
print('     fonts:', {str(k): str(v.get('/BaseFont')) for k,v in pg.Resources.Font.items()})
print('     content:', pg.Contents.read_bytes()[:1500] if not isinstance(pg.obj.Contents, pikepdf.Array) else b''.join(c.read_bytes() for c in pg.obj.Contents)[:1500])
from pdfminer.high_level import extract_pages
from pdfminer.layout import LTChar
def walk(o):
    if isinstance(o, LTChar): print('     char %r %s at %.1f,%.1f' % (o.get_text(), o.fontname, o.x0, o.y0))
    elif hasattr(o,'__iter__'):
        for x in o: walk(x)
for page in extract_pages('$W/tex_e.pdf'): walk(page)
" 2>&1 | head -80
fi
fi

echo "a bold label in a paragraph, a dash, two edits in a row"
python3 - "$W" <<'PY'
import sys
from reportlab.lib.pagesizes import A4
from reportlab.platypus import SimpleDocTemplate, Paragraph
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.enums import TA_JUSTIFY
st=ParagraphStyle('b',fontName='Helvetica',fontSize=9.5,leading=13,alignment=TA_JUSTIFY,spaceBefore=8)
SimpleDocTemplate(sys.argv[1]+'/label.pdf',pagesize=A4).build([
  Paragraph('<b>Implementation principle:</b> Feature backlog, not a mandate to implement everything at once. Prioritize correctness, file integrity, performance, and maintainability.',st),
  Paragraph('<b>License and cost controls:</b> Paid third-party licenses. Some integrations (cloud APIs, patented codecs, proprietary CAD formats, signing/notarization) can carry costs or restrictions. Do not promise these without verification. Free software can still incur developer distribution costs.',st),
  Paragraph('1. Multi-tab interface \u2014 Provide a discoverable, keyboard-accessible workflow with clear errors, consistent state, and appropriate platform-specific handling.',st)])
PY
run --paratest "$W/label.pdf" "$W/label1.pdf" "$W/label1.txt" 100 722 append "Reviewed yearly."
check "the paragraph is the whole paragraph, label and all, in its body style" "grep -q '^lines=3 ' '$W/label1.txt' && grep -q 'style family=0 bold=0' '$W/label1.txt' && grep -q '^text=License and cost controls: *Paid third-party' '$W/label1.txt'"
check "the bold label stays bold, the rest regular" "python3 -c \"
from pdfminer.high_level import extract_pages
from pdfminer.layout import LTChar
ch=[]
def w(o):
    if isinstance(o,LTChar): ch.append((o.get_text(),o.fontname,round(o.y0)))
    elif hasattr(o,'__iter__'):
        [w(x) for x in o]
[w(p) for p in extract_pages('$W/label1.pdf')]
line=[c for c in ch if c[2]==718]
bold=''.join(c[0] for c in line if 'Bold' in c[1]); reg=''.join(c[0] for c in line if 'Bold' not in c[1])
assert bold.replace(' ','')=='Licenseandcostcontrols:', bold
assert reg.replace(' ','').startswith('Paidthird-party'), reg
assert any('Reviewed' in ''.join(c[0] for c in ch if c[2]==y) for y in {c[2] for c in ch})
\""
run --paratest "$W/label1.pdf" "$W/label2.pdf" "$W/label2.txt" 100 675 append "Tested — done."
check "a second edit on the page: the item whole, a dash accepted" "grep -q '^lines=2 .*result=ok' '$W/label2.txt' && text '$W/label2.pdf' | grep -q 'Tested — done.'"

echo "edit mode: the outlined blocks"
run --blocks "$W/rich.pdf" "$W/blocks.txt"
check "every paragraph of the report outlined, as a click edits it" "grep -q 'pictures=0 text=15 same=15' '$W/blocks.txt' && grep -q '^text .* same Quarterly Report' '$W/blocks.txt'"
run --blocks "$W/bb.pdf" "$W/blocks2.txt"
check "the picture outlined"  "grep -q '^picture 50 50 150 150' '$W/blocks2.txt'"
python3 - "$W" <<'PY'
import sys
from reportlab.pdfgen import canvas
c=canvas.Canvas(sys.argv[1]+'/colours.pdf',pagesize=(400,300)); c.setFont('Helvetica',14)
for i,(col,t) in enumerate([((0,0,0),'Black line one'),((0,0,0),'Black line two'),((0.85,0.1,0.1),'Red line'),((0,0,0),'Black again')]):
    c.setFillColorRGB(*col); c.drawString(40,250-i*17,t)
c.save()
PY
run --blocks "$W/colours.pdf" "$W/blocks3.txt"
check "a line in another colour is a paragraph of its own" "grep -q 'text=3 same=3' '$W/blocks3.txt' && grep -q 'same Black line one Black line two' '$W/blocks3.txt'"

echo "convert to PDF (the right-click menu)"
mkdir -p "$W/conv"
python3 -c "from PIL import Image;Image.new('RGB',(1200,900),(200,50,50)).save('$W/conv/Photo.png')"
printf '# Notes\n\nSome text.\n' > "$W/conv/notes.md"; printf 'plain text\n' > "$W/conv/a.txt"; echo junk > "$W/conv/bad.png"; echo x > "$W/conv/doc.docx"
check "a picture, Markdown and text made into PDFs" "'$prog' --convert '$W/conv/Photo.png' '$W/conv/notes.md' '$W/conv/a.txt' </dev/null >/dev/null 2>&1 && [ -f '$W/conv/Photo.pdf' ] && [ -f '$W/conv/notes.pdf' ] && [ -f '$W/conv/a.pdf' ]"
check "the picture's page: no larger than A4's long side" "python3 -c \"import pikepdf;p=pikepdf.open('$W/conv/Photo.pdf');b=[float(x) for x in p.pages[0].MediaBox];assert b[2]==842 and abs(b[3]-631.5)<0.6\""
check "the Markdown's words in its PDF"   "text '$W/conv/notes.pdf' | grep -q 'Some text.'"
python3 -c "from PIL import Image;Image.new('RGB',(400,300),(30,120,200)).save('$W/conv/really-png.jpg',format='PNG')"
check "a PNG named .jpg: its picture, not a blank page" "'$prog' --convert '$W/conv/really-png.jpg' </dev/null >/dev/null 2>&1 && python3 -c \"import pikepdf;p=pikepdf.open('$W/conv/really-png.pdf');i=next(iter(p.pages[0].images.values()));assert '/DCTDecode' not in str(i.get('/Filter'))\""
check "an existing PDF is not replaced"   "'$prog' --convert '$W/conv/Photo.png' </dev/null >/dev/null 2>&1 && [ -f '$W/conv/Photo (2).pdf' ]"
check "a damaged picture, a Word file and a missing file refused" "! '$prog' --convert '$W/conv/bad.png' </dev/null >/dev/null 2>&1 && ! '$prog' --convert '$W/conv/doc.docx' </dev/null >/dev/null 2>&1 && ! '$prog' --convert '$W/conv/none.png' </dev/null >/dev/null 2>&1 && [ ! -f '$W/conv/bad.pdf' ] && [ ! -f '$W/conv/doc.pdf' ]"

echo "a page printed from a browser (gradient background, shadow, symbols in a Type3 font, a footer at the bottom)"
# fixtures/printed-slide.pdf: fixtures/printed-slide.html printed to PDF by Chromium. PDFium cannot write a pattern fill (the
# gradient became black); such objects become pictures of themselves. (Its Type3 arrows, which PDFium left out, are set as an
# ordinary font when the file opens.)
S="$here/fixtures/printed-slide.pdf"
run --paratest "$S" "$W/ps1.pdf" "$W/ps1.txt" 130 259 append "x"
run --paratest "$S" "$W/ps2.pdf" "$W/ps2.txt" 130 259 append "dimensioning drawings and many more words so that the line wraps here"
run --export png "$S" "$W/ps0.png" 40; run --export png "$W/ps1.pdf" "$W/ps1.png" 40; run --export png "$W/ps2.pdf" "$W/ps2.png" 40
check "a short edit made" "grep -q 'result=ok' '$W/ps1.txt'"
check "a longer one made too (the footer far below does not stop it)" "grep -q 'result=ok' '$W/ps2.txt'"
python3 - "$W" > "$W/ps.txt" 2>&1 <<'PY'
import sys, glob
import numpy as np
from PIL import Image
w = sys.argv[1]
def png(n): return np.array(Image.open(sorted(glob.glob(f'{w}/{n}*.png'))[0]).convert('RGB')).astype(int)
a, b, c = png('ps0'), png('ps1'), png('ps2')
H, W = a.shape[:2]
def soft(x):
    p = np.pad(x, ((1, 1), (1, 1), (0, 0)), mode='edge'); s = np.zeros(x.shape)
    for dy in range(3):
        for dx in range(3): s += p[dy:dy + x.shape[0], dx:dx + x.shape[1]]
    return s / 9
def differ(x, y):   # as the app compares: smoothed, and a pixel counts only if nothing next to it in the other is close
    x, y = soft(x), soft(y)
    def far(p, q):
        qp = np.pad(q, ((1, 1), (1, 1), (0, 0)), mode='edge'); best = np.full(p.shape[:2], 1e9)
        for dy in range(3):
            for dx in range(3): best = np.minimum(best, np.abs(p - qp[dy:dy + p.shape[0], dx:dx + p.shape[1]]).max(-1))
        return best > 28
    return far(x, y) | far(y, x)
def same(x, y, box):   # box: left, top, right, bottom in pixels
    l, t, r, bo = box
    return int(differ(x, y)[t:bo, l:r].sum()) <= 4
top = (0, 0, W, int(H * 0.40)); right = (int(W * 0.57), 0, W, H)   # above the list; the card
px = lambda im: tuple(int(v) for v in im[H // 2, W // 20])
print('background', px(a), px(b), px(c))
print('short-top', same(a, b, top), 'short-right', same(a, b, right))
print('long-top', same(a, c, top), 'long-right', same(a, c, right))
PY
check "the gradient background kept (not black)" "python3 -c \"import ast,sys;l=open('$W/ps.txt').readline().split(' ',1)[1];v=ast.literal_eval('['+l.replace(') (','),(')+']');sys.exit(0 if all(min(p)>150 for p in v) else 1)\""
check "the rest of the page, symbols and shadow, unchanged" "grep -q 'short-top True short-right True' '$W/ps.txt' && grep -q 'long-top True long-right True' '$W/ps.txt'"
python3 - "$W/ps2.pdf" > "$W/ps2pos.txt" 2>&1 <<'PY'
import sys
from pdfminer.high_level import extract_pages
from pdfminer.layout import LTTextLine, LTTextContainer, LTChar
lines = []
def walk(o):
    if isinstance(o, LTTextLine): lines.append((round(o.y0, 1), round(o.x0, 1), o.get_text().strip()))
    elif hasattr(o, '__iter__'):
        for c in o: walk(c)
for p in extract_pages(sys.argv[1]): walk(p)
for l in sorted(lines, reverse=True): print(l)
PY
check "the wrapped lines start under the text, not under the bullet" "python3 -c \"
import ast
L=[ast.literal_eval(l) for l in open('$W/ps2pos.txt') if l.startswith('(')]
first=[l for l in L if 'Revolve' in l[2]][0]; f=[l for l in L if 'Fillet' in l[2]][0]; nxt=[l for l in L if f[0] < l[0] < first[0]]
import sys; sys.exit(0 if nxt and all(abs(l[1]-(first[1]+8))<1.5 for l in nxt) else 1)\""
run --blocks "$W/ps1.pdf" "$W/ps1blocks.txt"
check "edit mode offers no new pictures (the drawings set as pictures stand for drawings)" "grep -q '^pictures=0 text=7' '$W/ps1blocks.txt'"
check "the next bullet moved down, the footer stayed" "python3 -c \"
import ast,sys
L=[ast.literal_eval(l) for l in open('$W/ps2pos.txt') if l.startswith('(')]
f=[l for l in L if 'Fillet' in l[2]][0]; m=[l for l in L if l[2]=='Module 2'][0]
sys.exit(0 if f[0] < 225 and abs(m[0]-8.0)<3 else 1)\""

echo "a page printed from a browser in fonts it could not embed (every letter in a Type 3 font, the page clipped to its margins)"
# type3_page.py writes it as Chrome does. PDFium writes no Type 3 text back, so every edit lost the page's words and was
# undone ("the picture could not be moved"): the fonts are set as ordinary ones (CFF) when the file opens. Moving a picture
# moved it out of the margins' clip, which stayed behind and cut it off. A word replaced in a table drew the table again
# over the rows not changed, hiding their words. The callout under the table has a box shadow drawn through a soft mask,
# which PDFium leaves where it was when it moves the box: pushed down by the longer table, the box came out with a grey
# band where its shadow's mask had been.
T="$W/t3.pdf"
python3 "$here/type3_page.py" "$T"
run --edit "$T" "$W/t3m.pdf" move 1 165 512 330 0
run --edit "$T" "$W/t3p.pdf" para 1 100 717 append "and a few more words"
run --edit "$T" "$W/t3g.pdf" find "destination" "destination, which every router on the way reads to choose the next network for it,"
run --edit "$T" "$W/t3s.pdf" find "Payload" "Payloads"
run --export png "$W/t3m.pdf" "$W/t3m.png" 50; run --export png "$W/t3g.pdf" "$W/t3g.png" 100; run --export png "$T" "$W/t3o.png" 100
check "a picture moved" "grep -q 'move ok picture' '$W/t3m.pdf.txt'"
check "a paragraph edited" "grep -q '^para ok' '$W/t3p.pdf.txt'"
check "a word in a table replaced, its row growing" "grep -q '^find 1' '$W/t3g.pdf.txt' && grep -q '^find 1' '$W/t3s.pdf.txt'"
python3 - "$W" > "$W/t3.txt" 2>&1 <<'PY'
import sys, glob
import numpy as np, pikepdf
from PIL import Image
from pdfminer.high_level import extract_text, extract_pages
from pdfminer.layout import LTTextLine
w = sys.argv[1]
flat = lambda f: ' '.join(extract_text(f).split())
words = ['Moving a picture', 'Text in Type 3 fonts, as a browser prints it.', 'Quick brown fox jumps over the lazy dog.', 'Part', 'Meaning',
         'The actual data being carried.']
print('moved-text', all(x in flat(f'{w}/t3m.pdf') for x in words))
p = flat(f'{w}/t3p.pdf'); print('edited-text', all(x in p for x in words) and 'and a few more words' in p)
im = np.array(Image.open(sorted(glob.glob(f'{w}/t3m*.png'))[0]).convert('RGB')).astype(int)   # 50 dpi
blue = lambda x, y: bool(np.abs(im[y, x] - [30, 120, 200]).max() < 30)
# the picture was 240x160 CSS pixels from (100,360); moved 330 points right it ends past the right margin (744 px)
print('picture', blue(int(560 * 50 / 72), int(330 * 50 / 72)), 'margin', blue(int(578 * 50 / 72), int(330 * 50 / 72)),
      'gone', not blue(int(165 * 50 / 72), int(330 * 50 / 72)))
lines = []
for page in extract_pages(f'{w}/t3g.pdf'):
    def walk(o):
        if isinstance(o, LTTextLine): lines.append((o.get_text().strip(), o.x0, o.y0, o.x1, o.y1))
        elif hasattr(o, '__iter__'):
            for c in o: walk(c)
    walk(page)
g = np.array(Image.open(sorted(glob.glob(f'{w}/t3g*.png'))[0]).convert('RGB')).astype(int)   # 100 dpi
H = g.shape[0]
def seen(name):   # the words are drawn: in their box, some pixels far from the cell's colour around them
    l = [x for x in lines if x[0].startswith(name)][0]
    s = 100 / 72
    box = g[int(H - l[4] * s):int(H - l[2] * s), int(l[1] * s):int(l[3] * s)]
    return bool((np.abs(box - box[0, 0]).max(-1) > 80).sum() > 20)
print('rows', seen('Part'), seen('Meaning'), seen('Payload'), seen('The actual'))
hd = [x for x in lines if x[0] == 'Header'][0]; inf = [x for x in lines if x[0].startswith('Information')][0]
print('label', abs(hd[2] - inf[2]) < 1)
kept = pikepdf.open(f'{w}/t3s.pdf')
ops = pikepdf.parse_content_stream(kept.pages[0])
print('own-lines', not any(str(op) in ('S', 's') for _, op in ops))
def blanks(f):   # spaces left where the old words were (each one read as a line of its own)
    n = []
    for page in extract_pages(f):
        def walk(o):
            if isinstance(o, LTTextLine) and not o.get_text().strip(): n.append(o)
            elif hasattr(o, '__iter__'):
                for c in o: walk(c)
        walk(page)
    return len(n)
print('spaces', blanks(f'{w}/t3p.pdf'), blanks(f'{w}/t3g.pdf'))
def top(f, start):
    for page in extract_pages(f):
        stack = [page]
        while stack:
            o = stack.pop()
            if isinstance(o, LTTextLine) and o.get_text().strip().startswith(start): return o.y1
            if hasattr(o, '__iter__'): stack.extend(o)
# the callout, shadow and all, where its text went (the best match a few pixels around it), against the page before
s = 100 / 72
dy = int(round((top(f'{w}/t3.pdf', 'Tip:') - top(f'{w}/t3g.pdf', 'Tip:')) * s))
o = np.array(Image.open(sorted(glob.glob(f'{w}/t3o*.png'))[0]).convert('L')).astype(int); gl = g.mean(-1)
r0, r1, c0, c1 = int(752 * .75 * s) - 3, int(814 * .75 * s) + 3, int(40 * .75 * s), int(750 * .75 * s)
d = min((np.abs(o[r0:r1, c0:c1] - gl[r0 + k:r1 + k, c0:c1]) for k in range(dy - 4, dy + 5)), key=lambda m: m.mean())
print('shadow', dy > 5 and d.mean() < 4 and d.mean(1).max() < 50, round(float(d.mean()), 2), int(d.mean(1).max()))
PY
check "the text kept (Type 3 letters written back), both subsets of the same font" "grep -q 'moved-text True' '$W/t3.txt' && grep -q 'edited-text True' '$W/t3.txt'"
check "the picture moved, out past the margin and not cut off there" "grep -q 'picture True margin True gone True' '$W/t3.txt'"
check "the rows not changed keep their words in sight" "grep -q 'rows True True True True' '$W/t3.txt'"
check "a label at the top of its row stays there as the row grows" "grep -q 'label True' '$W/t3.txt'"
check "a word replaced without the row growing keeps the table's own lines" "grep -q 'own-lines True' '$W/t3.txt'"
check "no spaces left behind where words were set again or moved from" "grep -q 'spaces 0 0' '$W/t3.txt'"
check "a box with a shadow (a soft mask), pushed down by the table, moves with its shadow" "grep -q 'shadow True' '$W/t3.txt'"

echo "== a page of pictures held in its content (inline images: 600 icons, a photo, a stencil mask in blue)"
# PDFium leaves inline images out when it writes a page: every change to such a page was undone (the check found more
# lost pictures than it could try), and a few were kept only as pictures of themselves. They are set again as ordinary
# pictures, the same pixels, before the page is written.
python3 - "$W/inl.pdf" <<'PY'
import sys, pikepdf
c = []
for i in range(600):   # icons of 4x4 pixels, 8 points apart, each its own colour
    x, y = 40 + (i % 30) * 17, 780 - (i // 30) * 17
    px = bytes([(i * 37) % 256, (i * 91) % 256, (i * 53) % 256]) * 16
    c.append('q 8 0 0 8 %d %d cm BI /W 4 /H 4 /CS /RGB /BPC 8 /F /AHx ID\n%s>\nEI Q' % (x, y, px.hex()))
photo = b''.join(bytes([200, 40 + 10 * x, 30 + 12 * y]) for y in range(16) for x in range(16))
c.append('q 160 0 0 120 60 200 cm BI /W 16 /H 16 /CS /RGB /BPC 8 /F /AHx ID\n%s>\nEI Q' % photo.hex())
c.append('q 0 0 1 rg 120 0 0 30 300 220 cm BI /W 8 /H 2 /IM true /F /AHx ID\nF00FF00F>\nEI Q')
c.append('BT /F1 14 Tf 60 150 Td (A page of small pictures.) Tj ET')
pdf = pikepdf.new(); pdf.add_blank_page(page_size=(595, 842))
pg = pdf.pages[0]
pg.obj.Contents = pdf.make_stream('\n'.join(c).encode())
pg.obj.Resources = pikepdf.Dictionary(Font=pikepdf.Dictionary(F1=pikepdf.Dictionary(Type=pikepdf.Name.Font, Subtype=pikepdf.Name.Type1, BaseFont=pikepdf.Name.Helvetica)))
pdf.save(sys.argv[1])
PY
FEATHER_TRACE_WRITE=1 "$prog" --edit "$W/inl.pdf" "$W/inlm.pdf" move 1 140 260 0 -180 </dev/null >/dev/null 2>"$W/inlm.trace"
run --edit "$W/inl.pdf" "$W/inlp.pdf" para 1 100 155 append "and more words"
run --export png "$W/inl.pdf" "$W/inl.png" 72; run --export png "$W/inlm.pdf" "$W/inlm.png" 72; run --export png "$W/inlp.pdf" "$W/inlp.png" 72
run --edit "$W/inl.pdf" "$W/inlx.pdf" move 1 140 260 0
check "a move with a number left out is refused (not a move of 0); a move down (-180) is read as a number" "grep -q 'move failed' '$W/inlx.pdf.txt' && grep -q 'moved by 1 0 0 1 0 -180' '$W/inlm.trace'"
check "a picture on the page moved, and a paragraph edited" "grep -q 'move ok picture' '$W/inlm.pdf.txt' && grep -q '^para ok' '$W/inlp.pdf.txt'"
python3 - "$W" > "$W/inl.txt" 2>&1 <<'PY'
import sys, glob
import numpy as np
from PIL import Image
w = sys.argv[1]
img = lambda n: np.array(Image.open(sorted(glob.glob(f'{w}/{n}-*.png'))[0]).convert('RGB')).astype(int)
a, m, p = img('inl'), img('inlm'), img('inlp')
H = a.shape[0]
icons = lambda x: x[H - 800:H - 440, 30:560]   # the icons' rows
photo = lambda x, y0: x[H - y0 - 115:H - y0 - 5, 65:215]
print('icons', np.abs(icons(a) - icons(m)).max() < 40, np.abs(icons(a) - icons(p)).max() < 40)
print('photo', np.abs(photo(a, 200) - photo(m, 20)).mean() < 3, (np.abs(photo(m, 200) - 255).max(-1) < 20).mean() > 0.95)
print('photo numbers', np.abs(photo(a, 200) - photo(m, 20)).mean(), (np.abs(photo(m, 200) - 255).max(-1) < 20).mean(), a.shape, m.shape)
mask = lambda x: x[H - 248:H - 222, 302:418]
blue = lambda x: ((x[..., 2] > 200) & (x[..., 0] < 60)).sum()
print('mask', abs(blue(mask(a)) - blue(mask(m))) <= 0.05 * blue(mask(a)), abs(blue(mask(a)) - blue(mask(p))) <= 0.05 * blue(mask(a)), blue(mask(a)) > 1000)
PY
check "the 600 icons are all kept, as they were" "grep -q 'icons True True' '$W/inl.txt'"
check "the photo moved whole, nothing left where it was" "grep -q 'photo True True' '$W/inl.txt'"
grep -q 'photo True True' "$W/inl.txt" || { cat "$W/inl.txt" "$W/inlm.trace"; cat "$W/inlm.pdf.txt"; python3 -c "
import sys, pikepdf
pdf = pikepdf.open(sys.argv[1]); pg = pdf.pages[0]; cm = None
for operands, op in pikepdf.parse_content_stream(pg):
    if str(op) == 'cm': cm = [round(float(x), 2) for x in operands]
    if str(op) == 'Do' and cm and abs(cm[0]) > 50: print('drawn', operands[0], cm)
    if str(op) == 'INLINE IMAGE' and cm and abs(cm[0]) > 50: print('inline', cm)
" "$W/inlm.pdf"; }
check "the stencil mask is kept, in its blue" "grep -q 'mask True True True' '$W/inl.txt'"

echo "== a new name for the file (a tab's Rename): names from the document, and the rename on disk"
python3 - "$W/inv.pdf" <<'PY'
import sys
from reportlab.pdfgen import canvas
c = canvas.Canvas(sys.argv[1], pagesize=(595, 842))
c.setTitle('Microsoft Word - Invoice 1043.docx')
c.setFont('Helvetica-Bold', 24); c.drawString(72, 760, 'Invoice 1043')
c.setFont('Helvetica', 11); c.drawString(72, 730, 'Issued on 15 December 2026 to Example Ltd.')
c.drawString(72, 712, 'Due: 12/01/2027 (either way round, so not taken)')
c.save()
PY
python3 - "$W/hdr.pdf" <<'PY'
import sys
from reportlab.pdfgen import canvas
c = canvas.Canvas(sys.argv[1], pagesize=(595, 842))
c.setFont('Helvetica', 9); c.drawString(40, 810, 'Annual Plant Report'); c.drawRightString(555, 810, '30 October 2026')
c.setFont('Helvetica', 11)
for i in range(12): c.drawString(72, 760 - 15 * i, 'Body text that runs on in lines of the same size, as a report does.')
c.save()
PY
"$prog" --names "$W/rich.pdf" "$W/names1.txt" </dev/null >/dev/null 2>&1
"$prog" --names "$W/inv.pdf" "$W/names2.txt" </dev/null >/dev/null 2>&1
check "the heading is suggested first" "head -1 '$W/names1.txt' | grep -qx 'Quarterly Report'"
"$prog" --names "$W/hdr.pdf" "$W/names3.txt" </dev/null >/dev/null 2>&1
check "a header's left part alone (not run into the date at its right)" "head -1 '$W/names3.txt' | grep -qx 'Annual Plant Report' && grep -qx 'Annual Plant Report 2026-10-30' '$W/names3.txt'"
check "the title without Word's words, and with the date written on the page" "head -1 '$W/names2.txt' | grep -qx 'Invoice 1043' && grep -qx 'Invoice 1043 2026-12-15' '$W/names2.txt' && [ \$(wc -l < '$W/names2.txt') -eq 2 ]"
mkdir -p "$W/ren" && cp "$W/rich.pdf" "$W/ren/a.pdf" && cp "$W/rich.pdf" "$W/ren/taken.pdf"
ren() { "$prog" --rename "$@" </dev/null 2>/dev/null; }
check "a name with characters no system allows is cleaned" "ren '$W/ren/a.pdf' ' Quarterly: Report/2026? ' | grep -q '^ok .*/Quarterly Report-2026.pdf$' && [ -f '$W/ren/Quarterly Report-2026.pdf' ] && [ ! -f '$W/ren/a.pdf' ]"
check "another file of that name is never replaced" "ren '$W/ren/Quarterly Report-2026.pdf' 'taken.pdf' | grep -q '^exists'; [ \$? -eq 0 ] && [ -f '$W/ren/taken.pdf' ] && [ -f '$W/ren/Quarterly Report-2026.pdf' ] && cmp -s '$W/ren/taken.pdf' '$W/rich.pdf'"
check "a name Windows keeps for devices gets a mark" "ren '$W/ren/taken.pdf' 'con' | grep -q '/con_.pdf$'"
check "the same name only in other letters' case is a rename" "ren '$W/ren/Quarterly Report-2026.pdf' 'quarterly report-2026' | grep -q '^ok ' && ls '$W/ren' | grep -qx 'quarterly report-2026.pdf'"
check "a name of nothing usable is refused" "ren '$W/ren/con_.pdf' ' ?? ' | grep -q '^invalid' && [ -f '$W/ren/con_.pdf' ]"

echo "== letter and word spacing (spaced out, justified, kerned, slanted and narrowed), tagged as Word tags a page"
# PDFium leaves letter and word spacing (Tc, Tw) out when it writes text. Such lines were split into pieces (one a letter
# for some files: text then read badly and edits worked on fragments); they are kept whole and their letters written
# where they were. Two lines share one tagged section (/P <</MCID 0>> BDC), as in a tagged Word file.
python3 - "$W/sp.pdf" <<'PY'
import sys, pikepdf
c = b'''/P <</MCID 0>> BDC
BT /F1 12 Tf 1 0 0 1 60 700 Tm 1.5 Tc (Letters spaced out evenly) Tj ET
BT /F1 12 Tf 1 0 0 1 60 680 Tm 0 Tc 6 Tw (Justified words with wide gaps here) Tj ET
EMC
/P <</MCID 1>> BDC
BT /F1 12 Tf 1 0 0 1 60 660 Tm 0.4 Tc 2 Tw [(Kerned) -300 (and spaced) 120 (out)] TJ ET
BT /F1 12 Tf 2 0 0.5 1.5 60 630 Tm 0.75 Tc 3 Tw 80 Tz (Narrowed and slanted) Tj ET
EMC
q 0 0 1 rg 60 500 80 80 re f Q
'''
pdf = pikepdf.new(); pdf.add_blank_page(page_size=(400, 800))
pg = pdf.pages[0]
pg.obj.Contents = pdf.make_stream(c)
pg.obj.Resources = pikepdf.Dictionary(Font=pikepdf.Dictionary(F1=pikepdf.Dictionary(Type=pikepdf.Name.Font, Subtype=pikepdf.Name.Type1, BaseFont=pikepdf.Name.Helvetica)))
pdf.save(sys.argv[1])
PY
# the square moved twice in one go: the second write starts from the letters as the first left them in memory
run --edit "$W/sp.pdf" "$W/spm.pdf" move 1 100 540 0 -100 move 1 100 440 50 0
python3 - "$W/sp.pdf" "$W/spm.pdf" > "$W/sp.txt" 2>&1 <<'PY'
import sys, pikepdf
from pdfminer.high_level import extract_pages
from pdfminer.layout import LTChar
def letters(f):
    out = []
    def walk(o):
        if isinstance(o, LTChar): out.append((o.get_text(), o.x0, o.y0))
        for c in getattr(o, '_objs', []) or []: walk(c)
    for p in extract_pages(f): walk(p)
    return sorted(out, key=lambda t: (-round(t[2]), t[1]))
a, b = letters(sys.argv[1]), letters(sys.argv[2])
worst = max(abs(x1 - x2) + abs(y1 - y2) for (_, x1, y1), (_, x2, y2) in zip(a, b)) if len(a) == len(b) else 99
print('letters', len(a) == len(b) and [t[0] for t in a] == [t[0] for t in b], worst < 0.05, round(worst, 4))
pdf = pikepdf.open(sys.argv[2])   # (kept: its page is read below)
shows = sum(1 for _, op in pikepdf.parse_content_stream(pdf.pages[0]) if str(op) in ('Tj', 'TJ', "'", '"'))
print('whole', shows)
PY
check "the square moved, twice" "grep -c 'move ok' '$W/spm.pdf.txt' | grep -q 2"
check "every letter of the spaced lines is where it was (within 0.05 pt)" "grep -q 'letters True True' '$W/sp.txt'"
check "each line is still one piece of text" "grep -q 'whole 4$' '$W/sp.txt'"
grep -q 'letters True True' "$W/sp.txt" && grep -q 'whole 4$' "$W/sp.txt" || cat "$W/sp.txt" "$W/spm.pdf.txt"

echo "== a question paper printed from Word (fonts named CIDFont+F1, a ruled table with justified cells and m³)"
qpmake() { python3 - "$@" <<'PY'
import sys, os, pikepdf
from reportlab.lib.pagesizes import A4
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.platypus import SimpleDocTemplate, Paragraph, Table, TableStyle, Spacer
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.enums import TA_JUSTIFY, TA_CENTER
from reportlab.lib import colors
for f in sys.argv[2:] + ['/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf', '/System/Library/Fonts/Supplemental/Arial.ttf', 'C:/Windows/Fonts/arial.ttf']:
    if os.path.exists(f): pdfmetrics.registerFont(TTFont('QS', f)); break
head = ParagraphStyle('h', fontName='QS', fontSize=14, alignment=TA_CENTER)
body = ParagraphStyle('b', fontName='QS', fontSize=11.5, leading=14, alignment=TA_JUSTIFY)
mid = ParagraphStyle('m', fontName='QS', fontSize=11.5, leading=14, alignment=TA_CENTER)
q1 = 'A 1:4 scale turbine model is tested under a head of 10m. The prototype is required to work under a head of 30m and to run at 425rpm. Estimate the speed if it uses 1.1m<super>3</super>/s of water at this speed and suggest the type of turbine'
q2 = 'Derive an expression for maximum blade efficiency for a single stage impulse turbine with the help of a velocity diagram drawn to scale'
rows = [[Paragraph('Sl. No.', mid), Paragraph('Question', mid), Paragraph('CO', mid), Paragraph('Marks', mid)],
        [Paragraph('1', mid), Paragraph(q1, body), Paragraph('CO1', mid), Paragraph('5', mid)],
        [Paragraph('2', mid), Paragraph(q2, body), Paragraph('CO3', mid), Paragraph('5', mid)]]
t = Table(rows, colWidths=[40, 300, 50, 60])
t.setStyle(TableStyle([('GRID', (0, 0), (-1, -1), 0.5, colors.black), ('VALIGN', (0, 0), (-1, -1), 'TOP')]))
doc = SimpleDocTemplate(sys.argv[1] + '.tmp', pagesize=A4, topMargin=60)
doc.build([Paragraph('DEPARTMENT OF MECHANICAL ENGINEERING', head), Spacer(1, 6), t, Spacer(1, 30), Paragraph('End of paper', mid)])
# as Microsoft Print to PDF names and describes its fonts: no name, "serif", stems that read as bold
p = pikepdf.open(sys.argv[1] + '.tmp')
for k, f in p.pages[0].Resources.Font.items():
    fd = f.get('/FontDescriptor')
    if fd is None and '/DescendantFonts' in f: fd = f.DescendantFonts[0].FontDescriptor
    if fd is None: continue   # a standard font reportlab adds
    f.BaseFont = pikepdf.Name('/CIDFont+F1'); fd.FontName = pikepdf.Name('/CIDFont+F1'); fd.Flags = 6; fd.StemV = 889
p.save(sys.argv[1])
PY
}
qpmake "$W/qp.pdf"
run --blocks "$W/qp.pdf" "$W/qpblocks.txt"
check "edit mode: no outline runs across a cell's line (question, CO and marks apart)" "! grep -E 'turbine.*CO1|^text [0-9 ]+ same 1 A 1:4' '$W/qpblocks.txt' && grep -q 'same A 1:4 scale' '$W/qpblocks.txt'"
qx="$(python3 -c "
b=[l for l in open('$W/qpblocks.txt') if 'same A 1:4' in l][0].split();print((float(b[1])+float(b[3]))/2, (float(b[2])+float(b[4]))/2)" 2>/dev/null)"
run --paratest "$W/qp.pdf" "$W/qp1.pdf" "$W/qp1.txt" $qx append "Also find the specific speed."
check "a click in a cell edits the whole cell, in its own font (Microsoft's CIDFont+F1 named from the font inside, not serif and bold)" "grep -q 'align=3' '$W/qp1.txt' && grep -q 'family=0 bold=0 italic=0' '$W/qp1.txt' && grep -Eq 'font=(LiberationSans|Arial)' '$W/qp1.txt' && grep -q 'text=A 1:4 scale.*1.1m³/s of water.*type of turbine$' '$W/qp1.txt'"
run --tables "$W/qp.pdf" "$W/qp0t.txt"
run --tables "$W/qp1.pdf" "$W/qp1t.txt"
check "the cell is set again justified, with m³ and the new words; the table still has its rows and columns" "grep -q '|A 1:4 scale.*1.1m³/s.*specific speed.<j>' '$W/qp1t.txt' && [ \"\$(grep -o 'rows [0-9]* cols [0-9]*' '$W/qp0t.txt')\" = \"\$(grep -o 'rows [0-9]* cols [0-9]*' '$W/qp1t.txt')\" ]"
# what the engine read, shown when either check above fails (fonts differ by system: Liberation Sans, Apple's Arial)
grep -q '<j>' "$W/qp1t.txt" && grep -q 'align=3' "$W/qp1.txt" || { echo "    the edit read:"; sed 's/^/      /' "$W/qp1.txt" | head -12
  echo "    the table before and after:"; grep -h -E '^table|rows|\|1<' "$W/qp0t.txt" "$W/qp1t.txt" | sed 's/^/      /'; }
check "the other row is not set again" "[ \"\$(grep '|2<' '$W/qp0t.txt')\" = \"\$(grep '|2<' '$W/qp1t.txt')\" ]"
hy="$(python3 -c "
b=[l for l in open('$W/qpblocks.txt') if 'DEPARTMENT' in l][0].split();print((float(b[1])+float(b[3]))/2, (float(b[2])+float(b[4]))/2)" 2>/dev/null)"
run --paratest "$W/qp.pdf" "$W/qp2.pdf" "$W/qp2.txt" $hy append "asd"
check "a heading a few letters longer stays on one line" "text '$W/qp2.pdf' | grep -q 'DEPARTMENT OF MECHANICAL ENGINEERING asd'"
run --paratest "$W/qp.pdf" "$W/qp3.pdf" "$W/qp3.txt" $hy append "AND AEROSPACE ENGINEERING AND MANUFACTURING TECHNOLOGY"
run --tables "$W/qp3.pdf" "$W/qp3t.txt"
check "a heading that wraps moves the whole table below it down (not only the part under the heading)" "[ \"\$(grep '^  |' '$W/qp0t.txt')\" = \"\$(grep '^  |' '$W/qp3t.txt')\" ] && python3 -c \"
import re,sys
a=[float(x) for x in re.search(r'table ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)', open('$W/qp0t.txt').read()).groups()]
b=[float(x) for x in re.search(r'table ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)', open('$W/qp3t.txt').read()).groups()]
d=a[1]-b[1]; sys.exit(0 if d > 5 and abs((a[3]-b[3])-d) < 0.5 and abs(a[0]-b[0]) < 0.5 else 1)\""

# The same cell in a font whose letters' ink sits off where they are set (as Apple's Arial's does, unlike Liberation
# Sans's): justified lines end together where they are set, not where their ink ends.
python3 - "$W/shifted.ttf" <<'PY'
import sys, os
from fontTools.ttLib import TTFont
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
src = next(f for f in ['/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf', '/System/Library/Fonts/Supplemental/Arial.ttf', 'C:/Windows/Fonts/arial.ttf'] if os.path.exists(f))
f = TTFont(src); gs = f.getGlyphSet(); glyf = f['glyf']; hmtx = f['hmtx']
for i, name in enumerate(f.getGlyphOrder()):
    g = glyf[name]
    if g.isComposite() or g.numberOfContours <= 0: continue
    dx = ((i * 37) % 9 - 4) * f['head'].unitsPerEm // 34   # up to 12% of an em either way; the advance kept
    pen = TTGlyphPen(gs); gs[name].draw(TransformPen(pen, (1, 0, 0, 1, dx, 0)))
    ng = pen.glyph(); ng.recalcBounds(glyf); glyf[name] = ng; hmtx[name] = (hmtx[name][0], ng.xMin)
f.save(sys.argv[1])
PY
qpmake "$W/qps.pdf" "$W/shifted.ttf"
run --tables "$W/qps.pdf" "$W/qpst.txt"
check "a justified cell is read as justified whatever its font's letters' side spacing" "grep -q '|A 1:4 scale.*type of turbine<j>' '$W/qpst.txt'"

# A journal page as iText leaves it: the title in a spot colour (a Pantone ink, which PDFium writes back as black), the
# banner a picture inside a form, an icon a drawing inside a form. Edits, moves and resizes must all be made.
python3 - "$W/spot.pdf" <<'PY'
import sys, zlib, pikepdf
from pikepdf import Name, Dictionary, Array
pdf = pikepdf.new()
func = Dictionary(FunctionType=2, Domain=[0, 1], C0=[0, 0, 0, 0], C1=[1, 0.3, 0, 0.2], N=1)
sep = Array([Name.Separation, Name('/PANTONE 3015 C'), Name.DeviceCMYK, func])
img = pikepdf.Stream(pdf, zlib.compress(bytes([30, 90, 160]) * (40 * 10)), Type=Name.XObject, Subtype=Name.Image, Width=40, Height=10,
                     ColorSpace=Name.DeviceRGB, BitsPerComponent=8, Filter=Name.FlateDecode)
banner = pikepdf.Stream(pdf, b"q 92 0 0 23 0 0 cm /R9 Do Q", Type=Name.XObject, Subtype=Name.Form, BBox=[0, 0, 92, 23],
                        Resources=Dictionary(XObject=Dictionary(R9=img)))
icon = pikepdf.Stream(pdf, b"0.6 0.8 0.2 rg 4 4 m 8 4 l 8 8 l 4 8 l f", Type=Name.XObject, Subtype=Name.Form, BBox=[0, 0, 12, 12])
font = Dictionary(Type=Name.Font, Subtype=Name.Type1, BaseFont=Name.Helvetica, Encoding=Name.WinAnsiEncoding)
body = (b"q 1 0 0 1 36 740 cm /Im3 Do Q "
        b"/CS0 cs 1 sc BT /F1 20 Tf 36 690 Td (Design of a Hopping Robot) Tj ET "
        b"0 g BT /F1 10 Tf 36 650 Td (Abstract: the wheel locomotion and the bounce movement.) Tj ET "
        b"q 1 0 0 1 300 600 cm /Im2 Do Q")
page = pdf.add_blank_page(page_size=(576, 783))
page.obj.Resources = Dictionary(Font=Dictionary(F1=font), ColorSpace=Dictionary(CS0=sep), XObject=Dictionary(Im3=banner, Im2=icon))
page.obj.Contents = pikepdf.Stream(pdf, body)
pdf.save(sys.argv[1])
PY
"$prog" --edit "$W/spot.pdf" "$W/spot1.pdf" para 1 100 653 same </dev/null >/dev/null 2>&1
check "a page with a spot-coloured title can be edited" "grep -q '^para ok' '$W/spot1.pdf.txt'"
run --export png "$W/spot1.pdf" "$W/spot1.png" 40
check "the spot-coloured title keeps its colour" "python3 -c \"
import glob;from PIL import Image;im=Image.open(sorted(glob.glob('$W/spot1*.png'))[0]).convert('RGB');w,h=im.size
px=[im.getpixel((x,y)) for x in range(w//16,w//2) for y in range(int(h*0.09),int(h*0.15))]
assert any(b>100 and r<80 for r,g,b in px)\""
"$prog" --edit "$W/spot.pdf" "$W/spot2.pdf" move 1 60 750 20 -10 </dev/null >/dev/null 2>&1
check "a picture inside a form is picked and moved" "grep -q '^move ok picture' '$W/spot2.pdf.txt'"
"$prog" --edit "$W/spot.pdf" "$W/spot3.pdf" scale 1 306 606 2 </dev/null >/dev/null 2>&1
check "a drawing inside a form is picked and resized" "grep -q '^scale ok shape' '$W/spot3.pdf.txt'"
"$prog" --edit "$W/spot.pdf" "$W/spot4.pdf" move 1 100 695 0 -8 </dev/null >/dev/null 2>&1
check "the spot-coloured title moves" "grep -q '^move ok paragraph' '$W/spot4.pdf.txt'"

# A page set by TeX (its text in Computer Modern): a new equation there is set in Latin Modern (the bundled fonts,
# embedded once), reads back as Latin Modern, and a page in other fonts still gets Times.
python3 - "$W/tex.pdf" <<'PY'
import sys, pikepdf
from pikepdf import Name, Dictionary
pdf = pikepdf.new()
page = pdf.add_blank_page(page_size=(595, 842))
cm = Dictionary(Type=Name.Font, Subtype=Name.Type1, BaseFont=Name('/CMR10'), Encoding=Name.WinAnsiEncoding)
page.obj.Resources = Dictionary(Font=Dictionary(F1=cm))
page.obj.Contents = pikepdf.Stream(pdf, b"BT /F1 10 Tf 72 760 Td (Bernoulli's equation along a streamline.) Tj ET")
pdf.save(sys.argv[1])
PY
"$prog" --edit "$W/tex.pdf" "$W/tex1.pdf" eqins 1 72 700 '\frac{p}{\rho g} + \frac{V^{2}}{2g} + z = H' eq 1 80 703 read </dev/null >/dev/null 2>&1
fonts() { python3 -c "
import sys,pikepdf
p=pikepdf.open(sys.argv[1]);seen=[]
for pg in p.pages:
    for n,f in (pg.obj.get('/Resources',{}).get('/Font',{}) or {}).items(): seen.append(str(f.get('/BaseFont','')))
print('\\n'.join(seen))" "$1"; }
check "an equation on a TeX page is set in Latin Modern" "fonts '$W/tex1.pdf' | grep -q FeatherLMMath-Italic && fonts '$W/tex1.pdf' | grep -q FeatherLMMath-Regular"
check "it reads back whole" "grep -q 'ours=1 .*src: .*frac{V^{2}}{2g} + z = H' '$W/tex1.pdf.txt'"
"$prog" --edit "$W/tex1.pdf" "$W/tex2.pdf" eq 1 80 703 set 'x^{2} + y^{2}' </dev/null >/dev/null 2>&1
check "edited again, still one copy of each font" "[ \$(fonts '$W/tex2.pdf' | grep -c FeatherLMMath-Italic) -eq 1 ]"
check "a page in other fonts gets Times" "[ -s '$W/rich.pdf' ] && ! fonts '$W/rich.pdf' | grep -q FeatherLMMath"

[ -n "${FEATHER_CLI_WORK:-}" ] || rm -rf "$work"
[ $fail -eq 0 ] && echo "ALL PASSED" || { echo "SOME FAILED"; exit 1; }
