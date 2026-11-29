#pragma once
// Blur out: parts of pages made unreadable for good, the rest of the page left as it is (its text still text).
// For each area: a strongly blurred picture of it is put on top, and what was under it is taken out of the file, so
// removing the picture shows nothing: text whose letters fall in the area is removed (a text object partly in it is
// redrawn as a picture of its letters outside the area); pictures, drawings and groups wholly inside are removed, and
// those partly inside are redrawn as pictures with that part blurred (except large background shapes and frames,
// which carry no content of their own). Comments and form fields over the area are not changed.
#include <string>
#include <vector>
#include "document.hpp"

namespace blur {

struct Area { int page; double left, bottom, right, top; };   // page coordinates (points, origin bottom-left)

struct Result {
    int areas = 0;           // areas blurred
    int textRemoved = 0;     // text objects taken out
    int redrawn = 0;         // objects partly in an area, redrawn as pictures
    int removed = 0;         // other objects wholly in an area, taken out
    std::wstring error;      // set when nothing was done
};

// Blurs the areas (one undo step). Areas smaller than 2 points a side are left out.
Result apply(Document& d, const std::vector<Area>& areas);

// The areas covering every occurrence of `query` (whole document), a little larger than the letters.
std::vector<Area> findText(Document& d, const std::wstring& query, bool matchCase);

} // namespace blur
