"""Creates the sample PDFs used by smoke.sh. Needs: pip install reportlab pillow"""
import sys, os, random, subprocess
from reportlab.lib.pagesizes import A4
from reportlab.pdfgen import canvas
from reportlab.platypus import SimpleDocTemplate, Paragraph, Spacer, Table, TableStyle, ListFlowable, ListItem
from reportlab.lib.styles import getSampleStyleSheet
from reportlab.lib import colors
from PIL import Image, ImageDraw, ImageFont

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
st = getSampleStyleSheet()

# sensitive information: real-shaped values to find and look-alikes that must be left alone
def verhoeff_digit(num):
    d = [[0,1,2,3,4,5,6,7,8,9],[1,2,3,4,0,6,7,8,9,5],[2,3,4,0,1,7,8,9,5,6],[3,4,0,1,2,8,9,5,6,7],[4,0,1,2,3,9,5,6,7,8],
         [5,9,8,7,6,0,4,3,2,1],[6,5,9,8,7,1,0,4,3,2],[7,6,5,9,8,2,1,0,4,3],[8,7,6,5,9,3,2,1,0,4],[9,8,7,6,5,4,3,2,1,0]]
    pp = [[0,1,2,3,4,5,6,7,8,9],[1,5,7,6,2,8,3,0,9,4],[5,8,0,3,7,9,6,1,4,2],[8,9,1,6,0,4,3,5,2,7],[9,4,5,3,1,2,6,8,7,0],
          [4,2,8,6,5,7,3,9,0,1],[2,7,9,3,8,0,6,4,1,5],[7,0,4,6,9,1,3,2,5,8]]
    inv = [0,4,3,2,1,5,6,7,8,9]
    c = 0
    for i, ch in enumerate(reversed(num)): c = d[c][pp[(i + 1) % 8][int(ch)]]
    return str(inv[c])
aad = "23456789012"; aad += verhoeff_digit(aad)            # valid check digit
bad_aad = aad[:-1] + str((int(aad[-1]) + 1) % 10)          # wrong check digit: not an Aadhaar number
c = canvas.Canvas(f"{out}/sensitive.pdf", pagesize=A4)
y = 800
for line in ["Customer record",
             "Email: priya.sharma@example.co.in, backup p_s+bills@mail.example.com",
             "Mobile: +91 98450 12345   Office: (080) 2345 6789   Alt: 9876543210",
             f"Aadhaar: {aad[:4]} {aad[4:8]} {aad[8:]}",
             "PAN: ABCPE1234F",
             "Bank account no. 123456789012345, IFSC SBIN0001234",
             "Not sensitive: invoice 2026-11-06, amount 1,234,567.89, version 2.16.0, ISBN 978-3-16-148410-0,",
             f"order 4521, count 12345, reference {bad_aad[:4]} {bad_aad[4:8]} {bad_aad[8:]}, code ABCDE1234F, user@localhost"]:
    c.drawString(60, y, line); y -= 22
c.showPage()
c.drawString(60, 800, "Second page: write to accounts@example.org")
c.save()
open(f"{out}/sensitive-aadhaar.txt", "w").write(aad)

# more sensitive information: names, addresses, dates of birth, card and ID numbers, IP addresses, and look-alikes
def luhn_digit(num):
    s = 0
    for i, ch in enumerate(reversed(num)):
        v = int(ch)
        if i % 2 == 0:
            v *= 2
            if v > 9: v -= 9
        s += v
    return str((10 - s % 10) % 10)
card = "453201511283036"; card += luhn_digit(card)
bad_card = card[:-1] + str((int(card[-1]) + 1) % 10)       # wrong check digit: not a card number
gcs = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
def gstin_of(body):
    sm = 0
    for i, ch in enumerate(body):
        p = gcs.index(ch) * (2 if i % 2 else 1); sm += p // 36 + p % 36
    return body + gcs[(36 - sm % 36) % 36]
gstin = gstin_of("29ABCPE1234F1Z")
c = canvas.Canvas(f"{out}/sensitive2.pdf", pagesize=A4)
y = 800
for line in ["Application form",
             "Name: Priya Sharma",
             "Father's name: RAJESH KUMAR",
             "Date of Birth: 12/03/1990",
             "Address: No. 12, 4th Cross, Indiranagar,",
             "Bengaluru, Karnataka 560038",
             f"Card: {card[:4]} {card[4:8]} {card[8:12]} {card[12:]}",
             f"Passport no. K1234567   Voter ID ABC1234567   GSTIN {gstin}",
             "Driving licence MH12 20110012345   Vehicle KA 01 AB 1234",
             "IBAN GB82 WEST 1234 5698 7654 32",
             "SSN 123-45-6789   Server 192.168.1.20",
             "Dear Mr. Anand Rao, thank you. Met John Smith and Dr. A. K. Menon.",
             "Born on 5th March 1985 in Pune.",
             f"Not sensitive: invoice 2026-11-06, number {bad_card[:4]} {bad_card[4:8]} {bad_card[8:12]} {bad_card[12:]}, build 10.0.19045",
             "Company name: Northwind Trading Ltd   Bank name: State Bank",
             "Meeting in Bengaluru 560001 on Monday. Product code AB12345678. Total 1,234,567.",
             "The Grace period ends in May. Order ABCDE1234F."]:
    c.drawString(60, y, line); y -= 22
c.save()
open(f"{out}/sensitive2-card.txt", "w").write(card)
open(f"{out}/sensitive2-gstin.txt", "w").write(gstin)

# search options: whole words, wildcards, comments
c = canvas.Canvas(f"{out}/search.pdf", pagesize=A4)
y = 800
for line in ["The cat sat. A category of concatenated Cats.",
             "Invoice INV-2041 and invoice inv-2042; the invoices were paid.",
             "Colour or color? Both spellings: colour, color, colours.",
             "A price of 5*3 dollars."]:
    c.drawString(60, y, line); y -= 22
c.textAnnotation("Please check the cat photo and the invoice total", Rect=(60, 600, 80, 620))
c.showPage()
c.drawString(60, 800, "Second page: one more cat and a catalogue.")
c.textAnnotation("Reviewer: the catalogue needs a colour index", Rect=(60, 700, 80, 720))
c.save()

# split, merge and two-sided scans: a book with chapters and sections (bookmarks), a short appendix, fronts and backs
c = canvas.Canvas(f"{out}/book.pdf", pagesize=A4)
chapters = {1: "Chapter One", 4: "Chapter Two", 7: "Chapter Three"}
for pg in range(1, 10):
    c.setFont("Helvetica", 28); c.drawString(72, 760, f"Book page {pg}")
    c.setFont("Helvetica", 10); c.drawString(72, 700, "x" * 40 * pg)
    c.bookmarkPage(f"p{pg}")
    if pg in chapters: c.addOutlineEntry(chapters[pg], f"p{pg}", level=0)
    if pg in (2, 5): c.addOutlineEntry(f"Section {pg}.1", f"p{pg}", level=1)
    c.showPage()
c.save()
c = canvas.Canvas(f"{out}/appendix.pdf", pagesize=A4)
for pg in (1, 2):
    c.drawString(72, 760, f"Appendix page {pg}"); c.bookmarkPage(f"a{pg}")
    if pg == 1: c.addOutlineEntry("Appendix A", "a1", level=0)
    c.showPage()
c.save()
for name, labels in (("fronts", ["Front 1", "Front 2", "Front 3"]), ("backs", ["Back 3", "Back 2", "Back 1"]),
                     ("duplex", ["Front 1", "Front 2", "Front 3", "Back 3", "Back 2", "Back 1"])):
    c = canvas.Canvas(f"{out}/{name}.pdf", pagesize=A4)
    for t in labels: c.setFont("Helvetica", 30); c.drawString(72, 760, t); c.showPage()
    c.save()
# a large picture per page (split by size)
c = canvas.Canvas(f"{out}/heavy.pdf", pagesize=A4)
for pg in range(6):
    Image.effect_noise((600, 600), 60 + pg).convert("RGB").save(f"{out}/noise{pg}.png")
    c.drawImage(f"{out}/noise{pg}.png", 50, 200, 450, 450); c.drawString(72, 780, f"Heavy page {pg + 1}"); c.showPage()
c.save()

# two versions of a document for the text comparison: a word replaced, a sentence added, one removed, and a line that
# moved to the previous page (not a change)
for name, pages in (("version1", [["Alpha beta gamma delta.", "The quick brown fox jumps over the lazy dog.", "Payment is due within thirty days."],
                                  ["Second page starts here with some words.", "Terms and conditions apply to every order."],
                                  ["Final page. Signed by the manager."]]),
                    ("version2", [["Alpha beta gamma delta.", "The quick red fox jumps over the lazy dog.", "Payment is due within thirty days.",
                                   "Second page starts here with some words."],
                                  ["Terms and conditions apply to every order.", "Late payments incur a fee of two percent."],
                                  ["Final page."]])):
    c = canvas.Canvas(f"{out}/{name}.pdf", pagesize=A4)
    for lines in pages:
        y = 780
        for line in lines: c.setFont("Helvetica", 14); c.drawString(72, y, line); y -= 24
        c.showPage()
    c.save()

# attachments and layers (optional content): a black box in "Plan A" (shown), a black box in "Plan B" (hidden)
try:
    import pikepdf
    pk = pikepdf.new()
    pk.add_blank_page(page_size=(595, 842))
    l1 = pk.make_indirect(pikepdf.Dictionary(Type=pikepdf.Name.OCG, Name=pikepdf.String("Plan A")))
    l2 = pk.make_indirect(pikepdf.Dictionary(Type=pikepdf.Name.OCG, Name=pikepdf.String("Plan B")))
    pk.Root.OCProperties = pikepdf.Dictionary(OCGs=[l1, l2], D=pikepdf.Dictionary(ON=[l1], OFF=[l2], Order=[l1, l2]))
    pg = pk.pages[0]
    pg.obj.Resources = pikepdf.Dictionary(Properties=pikepdf.Dictionary(L1=l1, L2=l2))
    pg.obj.Contents = pk.make_stream(b"0 0 0 rg 50 600 200 200 re f /OC /L1 BDC 0 0 1 rg 300 600 200 200 re f EMC /OC /L2 BDC 1 0 0 rg 50 300 200 200 re f EMC")
    pk.attachments["notes.txt"] = pikepdf.AttachedFileSpec(pk, b"Attached notes: 42")
    pk.save(f"{out}/layers.pdf")
    open(f"{out}/extra.csv", "w").write("a,b\n1,2\n")
except Exception:
    pass

# damaged files (repair): junk that moves every object away from where the index says, and a file cut off before its
# index; and the book with its bookmarks shown on opening (Fast Web View puts them with the first page)
b = open(f"{out}/book.pdf", "rb").read()
i = b.index(b"\n", 10) + 1
open(f"{out}/damaged-shifted.pdf", "wb").write(b[:i] + b"% junk inserted by a broken tool\n" * 3 + b[i:])
open(f"{out}/damaged-noindex.pdf", "wb").write(b[:b.rindex(b"xref")])
try:
    import pikepdf
    with pikepdf.open(f"{out}/book.pdf") as bk:
        bk.Root.PageMode = pikepdf.Name.UseOutlines
        bk.save(f"{out}/book-outlines.pdf")
except Exception:
    pass

# accessibility: no title or language, a web link, a form field, and a page that is only a picture
c = canvas.Canvas(f"{out}/access.pdf", pagesize=A4)
c.setFont("Helvetica-Bold", 24); c.drawString(72, 760, "Annual Safety Report")
c.setFont("Helvetica", 12); c.drawString(72, 720, "See our website for details.")
c.linkURL("https://example.org/safety", (72, 715, 260, 732))
c.drawString(72, 680, "Your name:")
c.acroForm.textfield(name="full_name", x=150, y=670, width=200, height=20)
c.showPage()
Image.new("RGB", (400, 300), "white").save(f"{out}/blank-scan.png")
c.drawImage(f"{out}/blank-scan.png", 72, 400, 400, 300)
c.showPage()
c.save()

# an order form for calculated fields and checks on what is typed
c = canvas.Canvas(f"{out}/order.pdf", pagesize=A4)
y = 760
for label, name in (("Quantity", "qty"), ("Price", "price"), ("Tax", "tax"), ("Total", "total"), ("E-mail", "email"), ("Date", "date"), ("Phone", "phone")):
    c.drawString(72, y + 5, label + ":")
    c.acroForm.textfield(name=name, x=180, y=y, width=200, height=20)
    y -= 40
c.save()

# a tagged document with a title and language, and one picture (a Figure) without alternate text
try:
    import pikepdf
    with pikepdf.open(f"{out}/search.pdf") as tg:
        tg.docinfo["/Title"] = "Search Samples"
        tg.Root.Lang = pikepdf.String("en-US")
        tg.Root.MarkInfo = pikepdf.Dictionary(Marked=True)
        fig = tg.make_indirect(pikepdf.Dictionary(Type=pikepdf.Name.StructElem, S=pikepdf.Name.Figure))
        par = tg.make_indirect(pikepdf.Dictionary(Type=pikepdf.Name.StructElem, S=pikepdf.Name.P))
        tg.Root.StructTreeRoot = tg.make_indirect(pikepdf.Dictionary(Type=pikepdf.Name.StructTreeRoot, K=[par, fig]))
        tg.save(f"{out}/tagged.pdf")
except Exception:
    pass

# a report with headings, a bullet list and a table (export test)
doc = SimpleDocTemplate(f"{out}/rich.pdf", pagesize=A4)
doc.build([Paragraph("Quarterly Report", st['Title']), Paragraph("1. Summary", st['Heading1']),
           Paragraph("A normal paragraph of body text that is long enough to wrap onto a second line when it is rendered.", st['BodyText']),
           Paragraph("2. Details", st['Heading2']),
           ListFlowable([ListItem(Paragraph("First point", st['BodyText'])), ListItem(Paragraph("Second point", st['BodyText']))], bulletType='bullet'),
           Spacer(1, 12),
           Table([["Item", "Qty", "Price"], ["Apples", "3", "1.50"], ["Pears", "12", "2,250.75"]],
                 style=TableStyle([('GRID', (0, 0), (-1, -1), 0.5, colors.grey)]), colWidths=[150, 100, 100])])

# a big picture (compress test)
random.seed(1)
im = Image.new("RGB", (3000, 2000)); d = ImageDraw.Draw(im)
for _ in range(400):
    x0, x1 = sorted((random.randint(0, 3000), random.randint(0, 3000))); y0, y1 = sorted((random.randint(0, 2000), random.randint(0, 2000)))
    d.ellipse([x0, y0, x1, y1], fill=tuple(random.randint(0, 255) for _ in range(3)))
im.save(f"{out}/big.png")
c = canvas.Canvas(f"{out}/img.pdf", pagesize=A4); c.drawString(72, 780, "Picture test"); c.drawImage(f"{out}/big.png", 72, 420, width=450, height=300); c.save()

# a scanned page, picture only (OCR test)
fonts = [f for f in ["/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
                     "/System/Library/Fonts/Supplemental/Arial.ttf", "/Library/Fonts/Arial.ttf"] if os.path.exists(f)]   # Linux, then the Mac
font = ImageFont.truetype(fonts[0], 54)
scan = Image.new("L", (2480, 3508), 255); d = ImageDraw.Draw(scan)
for i, line in enumerate(["This agreement is made between the parties on the first day of May.", "The supplier shall deliver 500 units of the product to the buyer."]):
    d.text((250, 400 + i * 110), line, font=font, fill=0)
scan.save(f"{out}/scan.png")
c = canvas.Canvas(f"{out}/scan.pdf", pagesize=A4); c.drawImage(f"{out}/scan.png", 0, 0, width=595.27, height=841.89); c.save()

# slides (PowerPoint export test): a centred title, a justified paragraph, a picture, a label set at an angle, a raised
# letter; then a scanned page with invisible recognised text over it
from reportlab.platypus import Frame
from reportlab.lib.enums import TA_JUSTIFY
from reportlab.lib.styles import ParagraphStyle
c = canvas.Canvas(f"{out}/slides.pdf", pagesize=A4)
c.setFillColorRGB(0.1, 0.2, 0.6); c.setFont("Helvetica-Bold", 28); c.drawCentredString(297.6, 770, "Feather Slides"); c.setFillColorRGB(0, 0, 0)
Frame(72, 560, 451, 150, leftPadding=0, rightPadding=0, topPadding=0, bottomPadding=0).addFromList([Paragraph(
    "Sales grew in every region this quarter, led by the northern stores, which opened two new branches and hired forty "
    "people. Costs stayed flat because the new warehouse replaced two older ones, and the delivery fleet now runs on "
    "electric vans. The board is asked to approve the plan for next year.",
    ParagraphStyle("j", fontName="Times-Roman", fontSize=11, leading=14, alignment=TA_JUSTIFY))], c)
photo = Image.new("RGB", (450, 300)); pp = photo.load()   # photograph-like: smooth colours and grain (written as JPEG)
for y in range(300):
    for x in range(450): pp[x, y] = ((x * 255) // 450, (y * 255) // 300, (x * y // 7 + random.randint(0, 40)) % 256)
photo.save(f"{out}/photo-like.png")
c.drawImage(f"{out}/photo-like.png", 300, 300, width=225, height=150)
c.saveState(); c.translate(560, 300); c.rotate(90); c.setFont("Helvetica", 9); c.drawString(0, 0, "Turned label"); c.restoreState()
c.setFont("Helvetica", 12); c.drawString(72, 250, "E = mc"); c.setFont("Helvetica", 8); c.drawString(72 + c.stringWidth("E = mc", "Helvetica", 12), 255, "2")
c.showPage()
c.drawImage(f"{out}/scan.png", 0, 0, width=595.27, height=841.89)
t = c.beginText(); t.setTextRenderMode(3); t.setFont("Helvetica", 12); t.setTextOrigin(90, 735)
t.textLine("This agreement is made between the parties on the first day of May."); c.drawText(t)
c.save()

# page turning (the wheel in Fit page): six pages, each with a band of its own colour across its top
c = canvas.Canvas(f"{out}/spreads.pdf", pagesize=A4)
for i, rgb in enumerate([(0.85, 0.1, 0.1), (0.1, 0.7, 0.1), (0.1, 0.2, 0.85), (0.95, 0.55, 0.0), (0.55, 0.1, 0.65), (0.0, 0.7, 0.75)]):
    c.setFillColorRGB(*rgb); c.rect(0, 642, 595.27, 200, fill=1, stroke=0)
    c.setFillColorRGB(0, 0, 0); c.setFont("Helvetica", 40); c.drawString(72, 500, f"Page {i + 1}")
    c.showPage()
c.save()

# blur out (Blur out test): a statement with a card number on a line of other words, a photograph and a label beside it
c = canvas.Canvas(f"{out}/blur.pdf", pagesize=A4)
c.setFont("Helvetica-Bold", 18); c.drawString(72, 770, "Account statement")
c.setFont("Helvetica", 12)
c.drawString(72, 730, "Customer: Asha Rao")
c.drawString(72, 710, "Card number 4111 1111 1111 1111 expires 09/29")
c.drawString(72, 690, "Balance carried forward: 12,400")
c.drawImage(f"{out}/photo-like.png", 72, 450, width=200, height=150)
c.drawString(300, 520, "Photo ID on file")
c.save()
# paragraphs in an embedded font: ragged, justified and serif (paragraph editing test), and one at the foot of a page
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.enums import TA_JUSTIFY
from reportlab.lib.styles import ParagraphStyle
sans = next((f for f in ["/usr/share/fonts/truetype/crosextra/Carlito-Regular.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"] if os.path.exists(f)), None)
serif = next((f for f in ["/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
                          "/System/Library/Fonts/Supplemental/Times New Roman.ttf"] if os.path.exists(f)), None)
pdfmetrics.registerFont(TTFont("BodySans", sans)); pdfmetrics.registerFont(TTFont("BodySerif", serif))
t = ("The quarterly maintenance review covers every pump, valve and compressor on the north site. "
     "Inspectors found that most equipment is in good condition, although two cooling pumps show early "
     "signs of bearing wear and should be replaced before the summer peak. The budget for this work was "
     "approved in March and the parts have already been ordered from the usual supplier.")
ps = ParagraphStyle("p", fontName="BodySans", fontSize=11, leading=13.4)
doc = SimpleDocTemplate(f"{out}/para.pdf", pagesize=A4, leftMargin=72, rightMargin=72, topMargin=72)
doc.build([Paragraph(t, ps), Spacer(1, 18), Paragraph(t, ParagraphStyle("j", parent=ps, alignment=TA_JUSTIFY)), Spacer(1, 18),
           Paragraph(t, ParagraphStyle("s", fontName="BodySerif", fontSize=12, leading=14.5))])
c = canvas.Canvas(f"{out}/foot.pdf", pagesize=A4); c.setFont("Helvetica", 12)
c.drawString(72, 60, "This paragraph sits at the very bottom of the page so that"); c.drawString(72, 45.6, "making it longer leaves no room for another line below it."); c.save()
# word spacing, letter spacing, kerning and rise on one page (other text must keep them when the page is edited)
import pikepdf
sp = pikepdf.new()
helv = sp.make_indirect(pikepdf.Dictionary(Type=pikepdf.Name.Font, Subtype=pikepdf.Name.Type1, BaseFont=pikepdf.Name.Helvetica, Encoding=pikepdf.Name.WinAnsiEncoding))
body = (b"BT /F1 12 Tf 72 760 Td (Edit this first line of text here.) Tj ET\n"
        b"BT /F1 12 Tf 72 700 Td [(AV) -800 (WA) -300 (To) 500 (Kerned)] TJ ET\n"
        b"BT /F1 12 Tf 72 680 Td 6 Tw (Word spaced line here) Tj ET\n"
        b"BT /F1 12 Tf 72 660 Td 2 Tc (Letter spaced) Tj ET\n"
        b"BT /F1 12 Tf 72 640 Td 5 Ts (Raised) Tj 0 Ts ( base) Tj ET\n")
sp.pages.append(pikepdf.Page(pikepdf.Dictionary(Type=pikepdf.Name.Page, MediaBox=[0, 0, 595, 842], Contents=sp.make_stream(body),
                                                Resources=pikepdf.Dictionary(Font=pikepdf.Dictionary(F1=helv)))))
sp.save(f"{out}/spacing.pdf")
print("samples written to", out)

# ---- tables (detection and editing tests) ----
# 1. ruled: a grid with a shaded, bold header, a cell merged across two columns and a total right-aligned
doc = SimpleDocTemplate(f"{out}/tbl_ruled.pdf", pagesize=A4)
doc.build([Paragraph("Ruled table", st['Heading1']),
           Table([["Item", "Qty", "Unit price", "Total"],
                  ["Electrodes E7018", "1,200", "0.45", "540.00"],
                  ["Shielding gas (cyl.)", "36", "42.00", "1,512.00"],
                  ["Grinding discs", "400", "1.10", "440.00"],
                  ["Grand total", "", "", "2,492.00"]],
                 colWidths=[180, 70, 90, 90],
                 style=TableStyle([('GRID', (0, 0), (-1, -1), 0.75, colors.black),
                                   ('BACKGROUND', (0, 0), (-1, 0), colors.HexColor("#1F3864")),
                                   ('TEXTCOLOR', (0, 0), (-1, 0), colors.white),
                                   ('FONTNAME', (0, 0), (-1, 0), 'Helvetica-Bold'),
                                   ('ALIGN', (1, 1), (-1, -1), 'RIGHT'),
                                   ('SPAN', (0, 4), (2, 4))])),
           Spacer(1, 12), Paragraph("Text after the table stays where it is.", st['BodyText'])])

# 2. rules only: a line above and below the header and one at the bottom (no vertical lines)
doc = SimpleDocTemplate(f"{out}/tbl_rules.pdf", pagesize=A4)
doc.build([Paragraph("Rules only", st['Heading1']),
           Table([["Month", "Hours", "Welds", "Rejects"], ["January", "412", "1,830", "12"], ["February", "398", "1,744", "9"],
                  ["March", "441", "1,902", "15"], ["April", "405", "1,795", "8"]],
                 colWidths=[120, 80, 80, 80],
                 style=TableStyle([('LINEABOVE', (0, 0), (-1, 0), 1, colors.black), ('LINEBELOW', (0, 0), (-1, 0), 0.5, colors.black),
                                   ('LINEBELOW', (0, -1), (-1, -1), 1, colors.black), ('ALIGN', (1, 0), (-1, -1), 'RIGHT')]))])

# 3. no lines: columns of text only
c = canvas.Canvas(f"{out}/tbl_plain.pdf", pagesize=A4)
c.setFont("Helvetica-Bold", 16); c.drawString(72, 780, "Plain columns")
rows = [("Code", "Description", "Stock", "Location"), ("A-101", "Hex bolt M8", "1,250", "Shelf 3"), ("A-102", "Hex nut M8", "2,400", "Shelf 3"),
        ("B-220", "Washer 8 mm", "3,100", "Shelf 4"), ("C-310", "Rivet 4 mm", "900", "Shelf 7")]
for i, r in enumerate(rows):
    c.setFont("Helvetica-Bold" if i == 0 else "Helvetica", 11)
    y = 740 - i * 18
    c.drawString(72, y, r[0]); c.drawString(150, y, r[1]); c.drawRightString(330, y, r[2]); c.drawString(360, y, r[3])
c.setFont("Helvetica", 11)
c.drawString(72, 600, "A paragraph below the table, which is not part of it and must not be taken in.")
c.save()

# 4. two columns of running text: not a table
c = canvas.Canvas(f"{out}/tbl_twocol.pdf", pagesize=A4)
c.setFont("Helvetica", 10)
words = ("Welding joins metals by melting them together and letting them cool so that they fuse into one piece of metal "
         "that is as strong as the parts it was made from when it is done well by a trained welder").split()
for col, x in enumerate((72, 320)):
    line, y = "", 780
    for w in words * 3:
        if c.stringWidth(line + " " + w, "Helvetica", 10) > 210:
            c.drawString(x, y, line); y -= 13; line = w
        else:
            line = (line + " " + w).strip()
c.save()

# 5. a scanned ruled table (a picture of tbl_ruled's grid with its words)
scanT = Image.new("L", (2480, 3508), 255); d = ImageDraw.Draw(scanT)
f2 = ImageFont.truetype(fonts[0], 44)
cols = [300, 1050, 1350, 1700, 2100]; rws = [500, 610, 720, 830]
for x in cols: d.line([(x, rws[0]), (x, rws[-1])], fill=0, width=4)
for y in rws: d.line([(cols[0], y), (cols[-1], y)], fill=0, width=4)
cells = [["Item", "Qty", "Price", "Total"], ["Bolts", "120", "0.40", "48.00"], ["Nuts", "300", "0.10", "30.00"]]
for r, row in enumerate(cells):
    for k, txt in enumerate(row):
        d.text((cols[k] + 20, rws[r] + 30), txt, font=f2, fill=0)
scanT.save(f"{out}/tbl_scan.png")
c = canvas.Canvas(f"{out}/tbl_scan.pdf", pagesize=A4); c.drawImage(f"{out}/tbl_scan.png", 0, 0, width=595.27, height=841.89); c.save()

# ---- headers and footers (Delete header and footer) ----
def logo(path):
    im = Image.new("RGB", (60, 60), (220, 50, 50)); dd = ImageDraw.Draw(im)
    dd.rectangle([18, 12, 26, 48], fill=(255, 255, 255)); dd.rectangle([18, 12, 44, 20], fill=(255, 255, 255)); dd.rectangle([18, 28, 38, 35], fill=(255, 255, 255))
    im.save(path)
logo(f"{out}/hf_logo.png")
body = ("Welding joins metals by melting them together and letting them cool so that they fuse into one piece. "
        "Inspection planning and distortion control matter for large structures such as draglines and shovels. ").split()

def body_text(c, page, top=748):
    y = top; line = f"Body text of page {page}:"
    for w in body * 4:
        if c.stringWidth(line + " " + w, "Helvetica", 11) > 440:
            c.drawString(70, y, line); y -= 15; line = w
        else:
            line = (line + " " + w).strip()
    c.drawString(70, y, line)

# 1. a report: logo, running title, date and a rule at the top; a rule and "Page n of 6" at the foot; body text that
#    starts inside the top strip (different on every page: it must stay); a link and bookmarks that must survive
c = canvas.Canvas(f"{out}/hf_basic.pdf", pagesize=A4)
for p in range(1, 7):
    c.drawImage(f"{out}/hf_logo.png", 50, 790, width=28, height=28)
    c.setFont("Helvetica", 10); c.drawString(90, 800, "Annual Plant Report 2026"); c.drawRightString(545, 800, "30 October 2026")
    c.setLineWidth(0.8); c.line(50, 782, 545, 782)
    c.setFont("Helvetica", 11); body_text(c, p)
    c.linkURL("https://example.com/p%d" % p, (70, 735, 300, 760))
    c.bookmarkPage("p%d" % p); c.addOutlineEntry("Page %d" % p, "p%d" % p)
    c.setLineWidth(0.5); c.line(50, 48, 545, 48)
    c.setFont("Helvetica", 9); c.drawCentredString(297.6, 30, "Page %d of 6" % p)
    c.showPage()
c.save()

# 2. a book: odd pages have the chapter on the right and the number bottom right, even pages the title on the left and
#    the number bottom left
c = canvas.Canvas(f"{out}/hf_oddeven.pdf", pagesize=A4)
for p in range(1, 7):
    c.setFont("Helvetica-Oblique", 9)
    if p % 2: c.drawRightString(545, 805, "Chapter 1: Getting started"); c.drawRightString(545, 28, str(p))
    else: c.drawString(50, 805, "Feather PDF Handbook"); c.drawString(50, 28, str(p))
    c.setFont("Helvetica", 11); body_text(c, p, 760)
    c.showPage()
c.save()

# 3. shared form XObjects: a letterhead form at the top of every page, and a whole-page template (a header line and a note
#    in the middle of the page) on every page; the page number is ordinary page content
c = canvas.Canvas(f"{out}/hf_xobject.pdf", pagesize=A4)
c.beginForm("letterhead"); c.setFont("Helvetica-Bold", 12); c.drawString(50, 805, "Shared Letterhead Ltd"); c.setLineWidth(1); c.line(50, 798, 545, 798); c.endForm()
c.beginForm("template"); c.setFont("Helvetica", 8); c.drawString(400, 820, "Template header line"); c.drawString(70, 420, "Template note in the body"); c.endForm()
for p in range(1, 5):
    c.doForm("letterhead"); c.doForm("template")
    c.setFont("Helvetica", 11); body_text(c, p, 740)
    c.setFont("Helvetica", 9); c.drawCentredString(297.6, 30, "- %d -" % p)
    c.showPage()
c.save()

# 4. scanned pages: a header and a page number drawn into each page's picture (smoke.sh recognises the text first)
fh = ImageFont.truetype(fonts[0], 40); fb = ImageFont.truetype(fonts[0], 44)
c = canvas.Canvas(f"{out}/hf_scan.pdf", pagesize=A4)
for p in range(1, 4):
    im = Image.new("L", (1654, 2339), 255); dd = ImageDraw.Draw(im)
    dd.text((140, 110), "ACME CONFIDENTIAL REPORT", font=fh, fill=0)
    dd.line([(140, 170), (1514, 170)], fill=0, width=3)
    for k, ln in enumerate(["Scanned body text on page %d with some words" % p, "that continue on a second line of the scan", "and a third line to make it a real page."]):
        dd.text((140, 420 + 70 * k), ln, font=fb, fill=0)
    dd.text((780, 2230), "Page %d" % p, font=fh, fill=0)
    im.save(f"{out}/hf_scan{p}.png")
    c.drawImage(f"{out}/hf_scan{p}.png", 0, 0, width=595.27, height=841.89); c.showPage()
c.save()

# 5. one page: nothing repeats, so nothing may be found
c = canvas.Canvas(f"{out}/hf_one.pdf", pagesize=A4)
c.setFont("Helvetica", 10); c.drawString(90, 800, "A title at the top"); c.setFont("Helvetica", 11); body_text(c, 1); c.drawCentredString(297.6, 30, "1")
c.save()

# 6. a document with two identical pages (1 and 5) among five: their title and closing lines are not a header or footer
c = canvas.Canvas(f"{out}/hf_dup.pdf", pagesize=A4)
for p in [1, 2, 3, 4, 1]:
    heads = {1: "Annual Plant Report 2026", 2: "Production figures", 3: "Maintenance work", 4: "Inspection results"}
    ends = {1: "Prepared by the plant office.", 2: "Figures are rounded.", 3: "See the appendix for the schedule.", 4: "Results checked in March."}
    c.setFont("Helvetica-Bold", 16); c.drawString(70, 770, heads[p])
    c.setFont("Helvetica", 11); body_text(c, p, 730)
    c.drawString(70, 60, ends[p])
    c.showPage()
c.save()

# 7. a Word document (header with three parts, footer "Page X of Y"), made into a PDF by LibreOffice when it is installed
try:
    import docx, shutil, subprocess
    from docx.oxml.ns import qn
    from docx.oxml import OxmlElement
    from docx.enum.text import WD_ALIGN_PARAGRAPH
    if shutil.which("soffice"):
        dd = docx.Document()
        sec = dd.sections[0]
        sec.header.paragraphs[0].text = "Quarterly Operations Review\tConfidential\t30 October 2026"
        def field(run, code):
            a = OxmlElement('w:fldChar'); a.set(qn('w:fldCharType'), 'begin')
            t = OxmlElement('w:instrText'); t.set(qn('xml:space'), 'preserve'); t.text = code
            b = OxmlElement('w:fldChar'); b.set(qn('w:fldCharType'), 'end')
            run._r.append(a); run._r.append(t); run._r.append(b)
        fp = sec.footer.paragraphs[0]; fp.alignment = WD_ALIGN_PARAGRAPH.CENTER
        fp.add_run("Page "); field(fp.add_run(), "PAGE"); fp.add_run(" of "); field(fp.add_run(), "NUMPAGES")
        random.seed(3)
        ws = "the plant output rose in the third quarter while maintenance costs fell steadily across all sites".split()
        for i in range(40): dd.add_paragraph(" ".join(random.choice(ws) for _ in range(60)).capitalize() + ".")
        dd.save(f"{out}/hf_word.docx")
        subprocess.run(["soffice", "--headless", "--convert-to", "pdf", "--outdir", out, f"{out}/hf_word.docx"], capture_output=True, timeout=180)
except Exception:
    pass

# 8. headings "Section 2" on page 2, "Section 3" on page 3...: large headings, not page numbers
c = canvas.Canvas(f"{out}/hf_section.pdf", pagesize=A4)
for p in range(1, 6):
    c.setFont("Helvetica-Bold", 16); c.drawString(70, 770, "Section %d" % p)
    c.setFont("Helvetica", 11); body_text(c, p, 730)
    c.showPage()
c.save()

# 9. a table on a page that is full below it: an edit that needs more room must still work (the text is set smaller)
c = canvas.Canvas(f"{out}/tbl_full.pdf", pagesize=A4)
c.setLineWidth(0.5)
xs = [70, 200, 520]; ys = [780, 762, 744, 726]
for x in xs: c.line(x, ys[-1], x, ys[0])
for y in ys: c.line(xs[0], y, xs[-1], y)
c.setFont("Helvetica", 11)
for r, (a, b) in enumerate([("Name", "Value"), ("Plant", "North site"), ("Shift", "Night")]):
    c.drawString(xs[0] + 4, ys[r] - 13, a); c.drawString(xs[1] + 4, ys[r] - 13, b)
y = 706
while y > 40:
    c.drawString(70, y, "Body text that fills the page down to its foot, so nothing below the table can move down."); y -= 14
c.save()

# 10. one drawing for the borders of two tables and a rule across the page (as Word and LibreOffice often draw them)
c = canvas.Canvas(f"{out}/tbl_sharedpath.pdf", pagesize=A4)
c.setLineWidth(0.6)
p = c.beginPath()
def grid(p, x0, x1, y0, rows, cols, h=18):
    for k in range(rows + 1): p.moveTo(x0, y0 - k * h); p.lineTo(x1, y0 - k * h)
    for k in range(cols + 1):
        x = x0 + (x1 - x0) * k / cols; p.moveTo(x, y0); p.lineTo(x, y0 - rows * h)
grid(p, 70, 400, 780, 3, 2)
grid(p, 70, 400, 640, 2, 3)
p.moveTo(70, 560); p.lineTo(525, 560)
c.drawPath(p, stroke=1, fill=0)
c.setFont("Helvetica", 11)
for r, row in enumerate([("Item", "Qty"), ("Bolts", "120"), ("Nuts", "300")]):
    for k, v in enumerate(row): c.drawString(74 + k * 165, 780 - r * 18 - 13, v)
for r, row in enumerate([("A", "B", "C"), ("1", "2", "3")]):
    for k, v in enumerate(row): c.drawString(74 + k * 110, 640 - r * 18 - 13, v)
c.drawString(70, 545, "Text under the rule.")
c.save()

# 11. an exam paper made in Word (LibreOffice): USN boxes, a letterhead with a framed note, a details table and a
#     question table with a thick yellow border round one question, all touching or close
try:
    import docx, shutil, subprocess
    from docx.shared import Pt, Cm
    from docx.enum.text import WD_ALIGN_PARAGRAPH
    from docx.enum.table import WD_TABLE_ALIGNMENT
    from docx.oxml.ns import qn
    from docx.oxml import OxmlElement
    if shutil.which("soffice"):
        im = Image.new("RGB", (240, 260), "white"); ImageDraw.Draw(im).polygon([(120, 10), (20, 200), (220, 200)], fill=(40, 70, 160)); im.save(f"{out}/qp_logo.png")
        dd = docx.Document(); dd.styles['Normal'].font.name = 'Calibri'; dd.styles['Normal'].font.size = Pt(12)
        sec = dd.sections[0]; sec.top_margin = Cm(1.5); sec.bottom_margin = Cm(1.5); sec.left_margin = Cm(2); sec.right_margin = Cm(2)
        def borders(cell, **kw):
            pr = cell._tc.get_or_add_tcPr(); b = OxmlElement('w:tcBorders')
            for edge in ('top', 'left', 'bottom', 'right'):
                e = OxmlElement('w:' + edge); e.set(qn('w:val'), kw.get(edge, kw.get('all', 'single'))); e.set(qn('w:sz'), str(kw.get('sz', 8))); e.set(qn('w:color'), kw.get('color', '000000')); b.append(e)
            pr.append(b)
        def put(cell, text, bold=False, size=12, align=None):
            p = cell.paragraphs[0]; r = p.add_run(text); r.bold = bold; r.font.size = Pt(size)
            if align is not None: p.alignment = align
        def widths(t, ws):
            t.autofit = False
            for row in t.rows:
                for cc, w in zip(row.cells, ws): cc.width = Cm(w)
            for gc, w in zip(t._tbl.tblGrid.findall(qn('w:gridCol')), ws): gc.set(qn('w:w'), str(int(w * 567)))
        p = dd.add_paragraph(); p.alignment = WD_ALIGN_PARAGRAPH.RIGHT; r = p.add_run("AIT/IQAC/Aca/2026-27/IA-QP"); r.bold = True; r.font.size = Pt(14)
        usn = dd.add_table(rows=1, cols=11); usn.alignment = WD_TABLE_ALIGNMENT.RIGHT; usn.style = 'Table Grid'; put(usn.cell(0, 0), "USN", True, 14)
        top = dd.add_table(rows=1, cols=3); c0, c1, c2 = top.rows[0].cells
        borders(c0, all='nil'); borders(c1, all='nil'); borders(c2)
        c0.paragraphs[0].add_run().add_picture(f"{out}/qp_logo.png", width=Cm(2.6))
        put(c1, "ACHARYA INSTITUTE OF TECHNOLOGY", True, 13, WD_ALIGN_PARAGRAPH.CENTER)
        q = c1.add_paragraph(); q.alignment = WD_ALIGN_PARAGRAPH.CENTER; rr = q.add_run("Bengaluru – 560107"); rr.bold = True; rr.font.size = Pt(13)
        put(c2, "For P cycle branches only", True, 18)
        t = dd.add_table(rows=4, cols=4); t.style = 'Table Grid'
        put(t.cell(0, 0).merge(t.cell(0, 3)), "INTERNAL ASSESSMENT – I [Academic Year: 2026-27]", True, 16, WD_ALIGN_PARAGRAPH.CENTER)
        for i, row in enumerate([("Course Name:", "Essentials of Computers", "Course Code:", "1BESC204E"), ("Semester/Section:", "", "Max Marks:", "25"), ("Date:", "", "Duration:", "60 mins")], 1):
            for j, v in enumerate(row): put(t.cell(i, j), v, j == 3, 14, WD_ALIGN_PARAGRAPH.RIGHT if j in (0, 2) else WD_ALIGN_PARAGRAPH.CENTER if j == 3 else None)
        dd.add_paragraph()
        qt = dd.add_table(rows=6, cols=5); qt.style = 'Table Grid'
        put(qt.cell(0, 0).merge(qt.cell(0, 4)), "Note: Answer ONE question from each OR pair", True, 14, WD_ALIGN_PARAGRAPH.CENTER)
        for j, h in enumerate(["Q. No.", "Questions", "CO", "RBT", "Marks"]): put(qt.cell(1, j), h, True, 14, WD_ALIGN_PARAGRAPH.CENTER)
        rws = [("1", "Explain how the CPU, main memory and input/output units cooperate while a computer executes a program."), None,
               ("2", "Explain signed integer representation using n‑bit two’s complement. Describe how the sign and value are obtained from a bit pattern."),
               ("3", "Explain the roles of memory addresses and read/write operations in storing and retrieving data from main memory.")]
        for k, qq in enumerate(rws, 2):
            if qq is None: put(qt.cell(k, 0).merge(qt.cell(k, 4)), "OR", True, 14, WD_ALIGN_PARAGRAPH.CENTER); continue
            put(qt.cell(k, 0), qq[0], True, 14, WD_ALIGN_PARAGRAPH.CENTER); put(qt.cell(k, 1), qq[1], False, 14)
            for j, v in ((2, "CO1"), (3, "L2"), (4, "5")): put(qt.cell(k, j), v, False, 14, WD_ALIGN_PARAGRAPH.CENTER)
        for cc in qt.rows[5].cells: borders(cc, sz=24, color='F0B400')
        widths(top, [3.4, 9.0, 4.6]); widths(t, [4.2, 5.0, 4.0, 3.8]); widths(qt, [1.4, 11.0, 1.4, 1.3, 1.9])
        dd.save(f"{out}/qp.docx")
        subprocess.run(["soffice", "--headless", "--convert-to", "pdf", "--outdir", out, f"{out}/qp.docx"], capture_output=True, timeout=180)
except Exception:
    pass

# an ordinary PDF invoice, for making and checking e-invoices
try:
    subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "make_invoice.py"), f"{out}/invoice.pdf"], capture_output=True, timeout=120)
except Exception:
    pass
