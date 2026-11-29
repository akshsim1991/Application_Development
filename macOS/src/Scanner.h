#pragma once
// File > New PDF > From the Scanner: Apple's own scanner views (ImageKit, the ones Preview and Image Capture use). The
// scanners connected to this Mac and on the network are listed on the left; the one chosen shows its settings and a
// preview on the right (colour, resolution, the area; flatbed or feeder). Each scan is a page; Make PDF turns them into
// a new PDF at their real size (from the resolution they were scanned at) and offers to recognise the text. The pages
// stay on this Mac: a folder of the app's own, removed when the PDF is made or the window closed.
//
// For the build check, with no scanner: FEATHER_SCAN_TEST="a.png;b.png" makes those pictures the scanned pages
// (FEATHER_SCAN_TEST_DPI their resolution, else 150) and FEATHER_SCAN_TEST_SAVE where the new PDF is also saved.
#import <Cocoa/Cocoa.h>

@interface FPScanner : NSWindowController
+ (void)show;
@end
