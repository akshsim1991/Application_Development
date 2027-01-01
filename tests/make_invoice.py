#!/usr/bin/env python3
# An ordinary (German) PDF invoice for the e-invoice checks: python3 make_invoice.py out.pdf
# Prints "yes" when its fonts are embedded (a PDF/A copy then needs no JPEG pictures of its pages).
import sys, os
from reportlab.pdfgen import canvas
from reportlab.lib.pagesizes import A4
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
R, B = "Helvetica", "Helvetica-Bold"
for reg, bold in [("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"),
                  ("/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/Supplemental/Arial Bold.ttf"),
                  ("C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/arialbd.ttf")]:
    if os.path.exists(reg) and os.path.exists(bold):   # embedded fonts: the Linux check cannot turn pages into (JPEG) pictures for PDF/A
        pdfmetrics.registerFont(TTFont("R", reg)); pdfmetrics.registerFont(TTFont("B", bold)); R, B = "R", "B"; break
c = canvas.Canvas(sys.argv[1], pagesize=A4); W, H = A4
c.setFont(B, 16); c.drawString(50, H - 60, "Nordlicht Design GmbH")
c.setFont(R, 8); c.drawString(50, H - 130, "Nordlicht Design GmbH \u00b7 Hafenstra\u00dfe 12 \u00b7 20457 Hamburg")
c.setFont(R, 10)
for i, t in enumerate(["Brauerei Sonnenberg KG", "Am Markt 3", "80331 M\u00fcnchen"]): c.drawString(50, H - 145 - i * 13, t)
for i, (a, b) in enumerate([("Rechnungsnummer:", "2024-017"), ("Rechnungsdatum:", "05.03.2024"), ("Leistungsdatum:", "29.02.2024"), ("F\u00e4llig am:", "04.04.2024"), ("Ihre USt-IdNr.:", "DE811234567")]):
    c.drawString(340, H - 145 - i * 13, a); c.drawString(450, H - 145 - i * 13, b)
c.setFont(B, 14); c.drawString(50, H - 240, "Rechnung")
y = H - 280; c.setFont(B, 10)
c.drawString(50, y, "Pos."); c.drawString(85, y, "Beschreibung"); c.drawRightString(330, y, "Menge"); c.drawString(345, y, "Einheit"); c.drawRightString(470, y, "Einzelpreis"); c.drawRightString(545, y, "Betrag")
c.setFont(R, 10)
for pos, d, q, u, p, a in [("1", "Logo-Entwurf, drei Varianten", "1", "Stk", "850,00", "850,00"), ("2", "Etiketten-Gestaltung", "12", "Std", "95,00", "1.140,00"), ("3", "Druckdaten und Abstimmung", "4", "Std", "95,00", "380,00")]:
    y -= 16; c.drawString(50, y, pos); c.drawString(85, y, d); c.drawRightString(330, y, q); c.drawString(345, y, u); c.drawRightString(470, y, p + " \u20ac"); c.drawRightString(545, y, a + " \u20ac")
y -= 30
for lab, v in [("Nettobetrag", "2.370,00 \u20ac"), ("zzgl. 19 % USt.", "450,30 \u20ac"), ("Rechnungsbetrag", "2.820,30 \u20ac")]:
    c.drawString(360, y, lab); c.drawRightString(545, y, v); y -= 14
c.setFont(R, 8)
c.drawString(50, 90, "Nordlicht Design GmbH \u00b7 Hafenstra\u00dfe 12 \u00b7 20457 Hamburg \u00b7 USt-IdNr. DE298765432 \u00b7 Steuernummer 48/123/45678 \u00b7 HRB 123456")
c.drawString(50, 78, "IBAN DE89 3704 0044 0532 0130 00 \u00b7 BIC COBADEFFXXX \u00b7 info@nordlicht-design.example")
c.showPage(); c.save()
print("yes" if R == "R" else "")
