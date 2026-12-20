#pragma once
// Writing a page's content stream again after its objects were changed, without moving any letter.
#include "pdfium_api.hpp"
#include <vector>

class Document;

namespace contentgen {

// Like FPDFPage_GenerateContent, but text keeps its spacing. PDFium leaves out word and letter spacing (Tw, Tc) when it
// writes text: justified and spaced-out lines elsewhere on the page would shift. A text object with spacing is kept whole
// and written with its letters' positions (as kerning in a TJ array), so it reads as before; one whose spacing cannot be
// told apart from its kerning is split into pieces that each start exactly where their first letter is. Objects that
// cannot be split faithfully (ligatures, letters without a Unicode value, clipped text) are left as they are.
bool generate(FPDF_DOCUMENT doc, FPDF_PAGE page);

// The same, checked: PDFium cannot write every kind of content back (a fill with a pattern - most gradients - becomes
// black; text in a Type3 font, often symbols and emoji, is left out). The page is drawn as it is held in memory, written,
// read back from a copy and drawn again; where they differ, each object PDFium could not write is set as a picture of
// itself, drawn at the same place and depth, and the page is written and checked again. False when the written page still
// does not look as it should (the caller puts the document back).
bool generate(Document& d, FPDF_PAGE page);

// Whether `o` is a picture generate() made of a drawing PDFium could not write (marked FeatherDrawing): it stands for that
// drawing, so it is not offered as a picture to move or describe, and does not make a page look scanned.
bool drawnAsPicture(FPDF_PAGEOBJECT o);

// Only the splitting, without writing the content. Object indices taken after this stay valid through generate(), as
// there is then nothing left to split. True when objects were split (indices taken before are then stale).
// With `plainText`, objects are split at kerning too: for text that is about to be set again as a plain string.
bool prepare(FPDF_DOCUMENT doc, FPDF_PAGE page, bool plainText = false);
// The same for a document's page, as generate() does it: text with letter and word spacing is kept whole where its
// spacing can be written back, and only split where it cannot.
bool prepare(Document& d, FPDF_PAGE page);

// Moves (or scales, turns) an object of the page together with the area it is clipped to, so that what is seen of it
// moves: FPDFPageObj_Transform leaves the clip where it was, and an object moved out of it was cut off or vanished (pages
// Chrome writes clip everything to the page's margins; a cropped picture is a picture clipped to the part shown).
void move(FPDF_PAGEOBJECT o, double a, double b, double c, double d, double e, double f);

// Moves objects of the page (all by the same transform), checked: PDFium moves neither a soft mask set in the graphics
// state (a browser's box shadow) nor a pattern with the object, so what is seen of it would be cut away or left behind.
// Drawn alone before and after, objects whose look does not follow are found and set as pictures of themselves where
// they are (same place and depth), and the pictures are moved instead. `objs` is updated to the pictures.
void moveAll(FPDF_DOCUMENT doc, FPDF_PAGE page, std::vector<FPDF_PAGEOBJECT>& objs, double a, double b, double c, double d, double e, double f);

} // namespace contentgen
