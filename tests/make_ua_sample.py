#!/usr/bin/env python3
# An untagged report for the PDF/UA checks: python3 make_ua_sample.py out.pdf
# Two pages with a running head, a title, headings, a paragraph, bullet points, a table, a picture and a link.
# Prints "yes" when its fonts are embedded (PDF/UA wants them embedded: the check can then pass in full).
import sys, os
from reportlab.pdfgen import canvas
from reportlab.lib.pagesizes import A4
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from PIL import Image, ImageDraw

R, B = "Helvetica", "Helvetica-Bold"
for reg, bold in [("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"),
                  ("/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/Supplemental/Arial Bold.ttf"),
                  ("C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/arialbd.ttf")]:
    if os.path.exists(reg) and os.path.exists(bold):
        pdfmetrics.registerFont(TTFont("R", reg)); pdfmetrics.registerFont(TTFont("B", bold)); R, B = "R", "B"; break

out = sys.argv[1]
pic = out + ".png"
im = Image.new("RGB", (400, 240), (235, 240, 250)); dr = ImageDraw.Draw(im)
for i, h in enumerate([80, 140, 110, 190]): dr.rectangle([40 + i * 85, 220 - h, 100 + i * 85, 220], fill=(40, 90, 170))
im.save(pic)

c = canvas.Canvas(out, pagesize=A4); W, H = A4
c.setTitle("(anonymous)")
def head(page):
    c.setFont(R, 8); c.drawString(50, H - 30, "Harbour Works Ltd - Annual Safety Report"); c.drawRightString(W - 50, 30, f"Page {page}")
head(1)
c.setFont(B, 22); c.drawString(50, H - 90, "Annual Safety Report")
c.setFont(B, 15); c.drawString(50, H - 130, "Summary")
c.setFont(R, 11)
for i, t in enumerate(["The year had no serious accidents. Minor incidents fell by a third,",
                       "mostly thanks to the new lifting rules introduced in March."]):
    c.drawString(50, H - 152 - i * 14, t)
c.setFont(B, 15); c.drawString(50, H - 210, "What changed")
c.setFont(R, 11)
for i, t in enumerate(["New lifting rules for the cranes", "Weekly checks of the harnesses"]):
    c.drawString(60, H - 232 - i * 16, "\u2022  " + t)
c.drawImage(pic, 50, H - 520, width=300, height=180)
c.setFont(R, 11); c.drawString(50, H - 545, "More at https://example.org/safety")
c.linkURL("https://example.org/safety", (100, H - 549, 260, H - 535), relative=0)
c.showPage()
head(2)
c.setFont(B, 15); c.drawString(50, H - 90, "Incidents by quarter")
c.setFont(B, 11)
for x, t in [(50, "Quarter"), (200, "Minor"), (320, "Serious")]: c.drawString(x, H - 120, t)
c.setFont(R, 11)
for k, (q, a, b) in enumerate([("Q1", "12", "0"), ("Q2", "9", "0"), ("Q3", "7", "0"), ("Q4", "6", "0")]):
    for x, t in [(50, q), (200, a), (320, b)]: c.drawString(x, H - 138 - k * 16, t)
c.setFont(R, 11); c.drawString(50, H - 240, "The figures come from the site logs.")
c.showPage(); c.save()
os.remove(pic)
print("yes" if R == "R" else "")
