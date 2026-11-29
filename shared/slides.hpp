#pragma once
// PDF pages as PowerPoint slides (.pptx), made on the device. Each page becomes one slide of the page's shape:
//   text          text boxes that can be edited, with the page's fonts, sizes, styles and colours; lines that wrap on
//                 the page become paragraphs that wrap in PowerPoint, and centred or right-aligned lines stay so
//   pictures      pictures of their own that can be moved, resized, cropped or replaced
//   everything    else (lines, shapes, shading, text set at an angle) is the slide's background picture, so the
//                 slide looks like the page
// Scanned pages with recognised text keep the scan as a picture and the text as invisible text over it.
#include <string>
#include <vector>
#include "document.hpp"

namespace slides {

struct Result {
    std::wstring error;   // set when nothing could be made
    int slides = 0, textBoxes = 0, pictures = 0;
};

// The presentation (the bytes of a .pptx file); empty, with r.error set, when it could not be made.
std::string write(Document& d, const std::vector<int>& pages, Result& r);

} // namespace slides
