#pragma once
// Saving a copy as PDF/A-2b (for long-term archiving): every font embedded, an sRGB output intent, XMP metadata
// that names the standard, and nothing PDF/A forbids (scripts, attachments, encryption, unprinted comments).
#include <string>
#include <vector>
#include "document.hpp"

namespace pdfa {

struct Result {
    int pages = 0;
    int fontsReplaced = 0;     // text set again in an embedded font (Arial, Times New Roman or Courier New)
    int picturePages = 0;      // pages kept as a picture with invisible, searchable text
    std::vector<std::wstring> notes;
};

// A file kept inside the copy, which makes it PDF/A-3 (the part that allows attached files): an e-invoice's XML.
struct Embed {
    std::wstring name;            // "factur-x.xml"
    std::string data;
    std::string mime = "text/xml";
    std::string relationship = "Alternative";   // /AFRelationship: Data, Source, Alternative, Supplement
    std::wstring description;
    std::string xmp;              // rdf:Description elements added to the metadata (with their PDF/A extension schema)
};

// allPictures: every page becomes a picture with invisible text (looks exactly the same everywhere, larger file).
// Otherwise a page only becomes a picture when its fonts cannot be embedded. With `embed`, PDF/A-3b with that file.
bool convert(Document& src, bool allPictures, std::vector<unsigned char>& out, Result& r, std::wstring& error, const Embed* embed = nullptr);

// A small sRGB ICC profile (version 2) for the output intent.
std::string srgbProfile();

} // namespace pdfa
