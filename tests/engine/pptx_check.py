# Checks the PowerPoint file made from tests/make_samples.py's slides.pdf (--export pptx) with python-pptx.
# Usage: pptx_check.py FILE.pptx opens|title|paragraph|picture|background|raised|scan|all   (exit code 0: as it should be)
import sys, zipfile
from pptx import Presentation
from pptx.enum.text import PP_ALIGN
path, what = sys.argv[1], sys.argv[2]
if what == "all":
    import subprocess
    sys.exit(max(subprocess.call([sys.executable, __file__, path, w]) for w in ("opens", "title", "paragraph", "picture", "background", "raised", "scan")))
p = Presentation(path)
s1, s2 = p.slides[0], p.slides[1]
boxes = [sh for sh in s1.shapes if sh.has_text_frame]
pics = [sh for sh in s1.shapes if sh.shape_type == 13]
def box(t): return next(b for b in boxes if t in b.text_frame.text)
x1 = zipfile.ZipFile(path).read("ppt/slides/slide1.xml").decode()
x2 = zipfile.ZipFile(path).read("ppt/slides/slide2.xml").decode()
if what == "opens": assert len(p.slides) == 2 and abs(p.slide_width - 595.28 * 12700) < 20000 and abs(p.slide_height - 841.89 * 12700) < 20000
if what == "title":
    r = box("Feather Slides").text_frame.paragraphs[0].runs[0]
    assert r.font.bold and abs(r.font.size.pt - 28) < 0.1 and r.font.name == "Arial" and str(r.font.color.rgb) == "1A3399"
    b = box("Feather Slides"); assert abs((b.left + b.width / 2) / 12700 - 297.6) < 3 and abs(b.top / 12700 - 46) < 6
if what == "paragraph":
    b = box("Sales grew"); tf = b.text_frame
    assert tf.word_wrap and len(tf.paragraphs) == 1 and tf.paragraphs[0].alignment == PP_ALIGN.JUSTIFY
    assert "approve the plan for next year." in tf.text and tf.paragraphs[0].runs[0].font.name == "Times New Roman"
    assert abs(b.left / 12700 - 72) < 1 and b.width / 12700 < 470
if what == "picture":
    assert len(pics) == 1 and abs(pics[0].left / 12700 - 300) < 3 and abs(pics[0].width / 12700 - 225) < 3 and pics[0].image.size[0] >= 400
if what == "background": assert "<p:bg>" in x1 and not any("Turned" in b.text_frame.text for b in boxes)
if what == "raised": assert 'baseline="' in x1 and box("E = mc").text_frame.text.replace(" ", "") == "E=mc2"
if what == "scan":
    t = [sh for sh in s2.shapes if sh.has_text_frame]
    assert any("first day of May" in b.text_frame.text for b in t) and '<a:alpha val="0"/>' in x2
    pic = [sh for sh in s2.shapes if sh.shape_type == 13]; assert len(pic) == 1 and pic[0].width / 12700 > 590
