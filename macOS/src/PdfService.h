#pragma once
// "Open in Feather PDF" in the PDF menu of every Print window on this Mac (Word, Excel, PowerPoint, Pages, Safari...):
// the Mac makes the PDF of what is printed and opens it here. Office for Mac has no add-ins that can start another app,
// so this is how its documents come to Feather PDF in one step (and the Finder's Convert to PDF, for files). It is an
// alias to the app in ~/Library/PDF Services, the Mac's own place for such entries; made when the app starts, unless it
// was turned off in Settings (key "pdfServiceOff").
#import <Foundation/Foundation.h>

/** Made (or pointed at this copy of the app again, when the app moved) unless turned off. */
void FPKeepPdfService(void);
/** Settings: on or off for this user. */
void FPSetPdfService(BOOL on);
BOOL FPPdfServiceOn(void);
