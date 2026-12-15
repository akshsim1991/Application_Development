# Writes a page as Chrome (Skia) prints one when it cannot embed a font: every letter in a Type 3 font whose glyphs are
# filled outlines (d1), glyph space upside down, the page drawn in CSS pixels under a flipped scale, everything clipped to
# the page's margins, and the same font in several subsets that share one name. On it: a heading, a paragraph, a line in
# the second subset of the paragraph's font, a picture, a table with a coloured header row and a shaded last row, and a
# callout with a box shadow (a soft mask) under the table.
# The letters are the outlines of Bitstream Vera (shipped with reportlab).
# Usage: type3_page.py OUT.pdf          Needs reportlab, fontTools and pikepdf.
import os, sys, zlib
import pikepdf, reportlab
from fontTools.ttLib import TTFont
from fontTools.pens.basePen import BasePen
from fontTools.pens.boundsPen import BoundsPen

FONTS = os.path.join(os.path.dirname(reportlab.__file__), 'fonts')


class Outline(BasePen):   # a glyph as PDF path operators, y turned down as Skia writes it
    def __init__(self, gs):
        super().__init__(gs)
        self.ops = []
    def _moveTo(self, p): self.ops.append('%g %g m' % (p[0], -p[1]))
    def _lineTo(self, p): self.ops.append('%g %g l' % (p[0], -p[1]))
    def _curveToOne(self, a, b, c): self.ops.append('%g %g %g %g %g %g c' % (a[0], -a[1], b[0], -b[1], c[0], -c[1]))
    def _closePath(self): self.ops.append('h')


class Subset:   # one Type 3 font: the letters it was given, numbered from 1
    def __init__(self, file, name):
        self.tt = TTFont(os.path.join(FONTS, file))
        self.name, self.cmap, self.upm = name, self.tt.getBestCmap(), self.tt['head'].unitsPerEm
        self.codes = {}
    def code(self, ch):
        if ch not in self.codes: self.codes[ch] = len(self.codes) + 1
        return self.codes[ch]
    def advance(self, ch): return self.tt['hmtx'][self.cmap[ord(ch)]][0]
    def show(self, text, size, x, y):   # a run of text as Skia writes it: each letter placed after the one before
        out = ['BT', '/%s %g Tf' % (self.res, size), '1 0 0 -1 %g %g Tm' % (x, y)]
        step = 0
        for ch in text:
            out.append(('%g 0 Td ' % step if step else '') + '<%02X> Tj' % self.code(ch))
            step = self.advance(ch) * size / self.upm
        out.append('ET')
        return '\n'.join(out)
    def build(self, pdf):
        gs = self.tt.getGlyphSet()
        procs, diffs, widths, cmap = pikepdf.Dictionary(), [1], [], []
        for ch, code in sorted(self.codes.items(), key=lambda kv: kv[1]):
            g = self.cmap[ord(ch)]
            gname = 'g%X' % self.tt.getGlyphID(g)
            pen = Outline(gs)
            gs[g].draw(pen)
            bp = BoundsPen(gs); gs[g].draw(bp)
            l, b, r, t = bp.bounds or (0, 0, 0, 0)
            body = '%d 0 %g %g %g %g d1\n' % (self.advance(ch), l, -t, r, -b) + ('\n'.join(pen.ops) + '\nf\n' if pen.ops else '')
            procs[pikepdf.Name('/' + gname)] = pdf.make_stream(body.encode())
            diffs.append(pikepdf.Name('/' + gname))
            widths.append(self.advance(ch))
            cmap.append('<%02X> <%04X>' % (code, ord(ch)))
        tounicode = ('/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) '
                     '/Supplement 0 >> def\n/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n1 begincodespacerange\n<00> <FF>\n'
                     'endcodespacerange\n%d beginbfchar\n%s\nendbfchar\nendcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n'
                     % (len(cmap), '\n'.join(cmap)))
        head = self.tt['head']
        return pdf.make_indirect(pikepdf.Dictionary(
            Type=pikepdf.Name.Font, Subtype=pikepdf.Name.Type3, BaseFont=pikepdf.Name('/' + self.name),
            FontMatrix=[1.0 / self.upm, 0, 0, -1.0 / self.upm, 0, 0], FontBBox=[head.xMin, -head.yMax, head.xMax, -head.yMin],
            CharProcs=procs, Encoding=pikepdf.Dictionary(Type=pikepdf.Name.Encoding, Differences=diffs),
            FirstChar=1, LastChar=len(widths), Widths=widths, Resources=pikepdf.Dictionary(),
            ToUnicode=pdf.make_stream(tounicode.encode()),
            FontDescriptor=pikepdf.Dictionary(Type=pikepdf.Name.FontDescriptor, FontName=pikepdf.Name('/' + self.name), Flags=4,
                                              ItalicAngle=0, FontFamily=pikepdf.String('Bitstream Vera Sans'), FontWeight=400,
                                              FontStretch=pikepdf.Name.Normal, StemV=80, CapHeight=-1493, XHeight=1120)))


def main(out):
    bold = Subset('VeraBd.ttf', 'AAAAAA+BitstreamVeraSans-Bold'); bold.res = 'F1'
    body = Subset('Vera.ttf', 'BAAAAA+BitstreamVeraSans-Roman'); body.res = 'F2'
    other = Subset('Vera.ttf', 'BAAAAA+BitstreamVeraSans-Roman'); other.res = 'F3'   # the same font, another subset
    navy, ink, line, shade = '.1176 .2275 .5412', '.1176 .1608 .2314', '.7961 .8353 .8824', '.9725 .9804 .9882'
    c = ['.75 0 0 -.75 0 841.92 cm',
         'q 0 0 794 1123 re W n 1 1 1 rg 0 0 794 1123 re f Q',
         'q 50 50 694 1023 re W n',   # the page's margins
         ink + ' rg', bold.show('Moving a picture', 28, 68, 110),
         body.show('Text in Type 3 fonts, as a browser prints it.', 16, 68, 160),
         body.show('Each letter is a small drawing of itself.', 16, 68, 182),
         other.show('Quick brown fox jumps over the lazy dog.', 16, 68, 240),
         'q 240 0 0 -160 100 520 cm /X1 Do Q']
    # the table: cells filled, lines drawn as thin filled boxes, as Chrome draws a CSS table
    cols, rows = [68, 168, 726], [600, 633, 684, 720]
    c.append(navy + ' rg')
    c += ['%g %g %g %g re f' % (cols[k], rows[0], cols[k + 1] - cols[k], rows[1] - rows[0]) for k in range(2)]
    c.append(shade + ' rg')
    c += ['%g %g %g %g re f' % (cols[k], rows[2], cols[k + 1] - cols[k], rows[3] - rows[2]) for k in range(2)]
    c.append(line + ' rg')
    for y in rows: c.append('%g %g %g 1 re f' % (cols[0], y, cols[-1] - cols[0] + 1))
    for x in cols: c.append('%g %g 1 %g re f' % (x, rows[0], rows[-1] - rows[0]))
    c += ['1 1 1 rg', bold.show('Part', 13, 76, 621), bold.show('Meaning', 13, 176, 621),
          ink + ' rg', bold.show('Header', 13, 76, 654), body.show('Information about the packet, including its', 13, 176, 654),
          body.show('destination address.', 13, 176, 671),
          bold.show('Payload', 13, 76, 706), body.show('The actual data being carried.', 13, 176, 706)]
    # a callout under the table with a box shadow, as Skia draws one: outside the box (an even-odd clip), black at 40%
    # through a soft mask that is the shadow's blurred shape
    c += ['q', '0 0 794 1123 re 68 760 658 40 re W* n', '0 0 0 rg /GS1 gs', '58 752 678 62 re f', 'Q',
          '1 1 1 rg 68 760 658 40 re f', '.0863 .6392 .2902 rg 68 760 4 40 re f',
          ink + ' rg', body.show('Tip: shadows move with their box.', 13, 84, 785)]
    c.append('Q')
    pdf = pikepdf.new()
    pdf.add_blank_page(page_size=(595.2, 841.92))
    page = pdf.pages[0]
    picture = pdf.make_stream(zlib.compress(bytes([30, 120, 200]) * (60 * 40)), Type=pikepdf.Name.XObject, Subtype=pikepdf.Name.Image,
                              Width=60, Height=40, ColorSpace=pikepdf.Name.DeviceRGB, BitsPerComponent=8, Filter=pikepdf.Name.FlateDecode)
    page.obj.Contents = pdf.make_stream(zlib.compress('\n'.join(c).encode()), Filter=pikepdf.Name.FlateDecode)
    # the shadow's shape: white where it is dark, softened at its edges, a little below the box
    shape = pdf.make_stream(b'.35 g 61 757 672 52 re f .7 g 64 760 666 46 re f 1 g 67 763 660 40 re f', Type=pikepdf.Name.XObject,
                            Subtype=pikepdf.Name.Form, BBox=[0, 0, 794, 1123],
                            Group=pikepdf.Dictionary(S=pikepdf.Name.Transparency, CS=pikepdf.Name.DeviceGray))
    shadow = pikepdf.Dictionary(Type=pikepdf.Name.ExtGState, ca=0.4,
                                SMask=pikepdf.Dictionary(Type=pikepdf.Name.Mask, S=pikepdf.Name.Luminosity, G=shape))
    page.obj.Resources = pikepdf.Dictionary(
        Font=pikepdf.Dictionary(F1=bold.build(pdf), F2=body.build(pdf), F3=other.build(pdf)),
        XObject=pikepdf.Dictionary(X1=picture), ExtGState=pikepdf.Dictionary(GS1=shadow))
    pdf.docinfo['/Creator'] = 'Chromium'
    pdf.docinfo['/Producer'] = 'Skia/PDF (as tests/engine/type3_page.py writes it)'
    pdf.save(out)


if __name__ == '__main__':
    main(sys.argv[1])
