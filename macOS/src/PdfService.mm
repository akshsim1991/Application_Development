#import "PdfService.h"
#import <AppKit/AppKit.h>
#import "Trace.h"

static NSString* const kOffKey = @"pdfServiceOff";

static NSURL* serviceURL(void) {
    NSURL* lib = [NSFileManager.defaultManager URLsForDirectory:NSLibraryDirectory inDomains:NSUserDomainMask].firstObject;
    return [[lib URLByAppendingPathComponent:@"PDF Services" isDirectory:YES] URLByAppendingPathComponent:@"Open in Feather PDF"];
}

// Where the alias leads now (nil: no alias there, or it leads nowhere).
static NSURL* target(void) {
    NSURL* u = serviceURL();
    if (![NSFileManager.defaultManager fileExistsAtPath:u.path]) return nil;
    return [NSURL URLByResolvingAliasFileAtURL:u options:NSURLBookmarkResolutionWithoutUI error:nil];
}

static BOOL makeAlias(void) {
    NSURL* u = serviceURL();
    NSFileManager* fm = NSFileManager.defaultManager;
    [fm createDirectoryAtURL:u.URLByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
    [fm removeItemAtURL:u error:nil];
    NSError* e = nil;
    NSData* data = [NSBundle.mainBundle.bundleURL bookmarkDataWithOptions:NSURLBookmarkCreationSuitableForBookmarkFile includingResourceValuesForKeys:nil
                                                            relativeToURL:nil error:&e];
    BOOL ok = data && [NSURL writeBookmarkData:data toURL:u options:NSURLBookmarkCreationSuitableForBookmarkFile error:&e];
    if (!ok) FPTrace(@"pdf service: not made (%@)", e.localizedDescription);
    return ok;
}

BOOL FPPdfServiceOn(void) { return target() != nil; }

void FPKeepPdfService(void) {
    if ([NSUserDefaults.standardUserDefaults boolForKey:kOffKey]) return;
    NSURL* app = NSBundle.mainBundle.bundleURL.URLByResolvingSymlinksInPath.URLByStandardizingPath;
    // only a real install keeps it (not the copy a disk image or a build folder runs from)... except in the build check
    const BOOL installed = [app.path hasPrefix:@"/Applications/"] || [app.path hasPrefix:[NSHomeDirectory() stringByAppendingPathComponent:@"Applications/"]];
    if (!installed && !getenv("FEATHER_UI_CHECK")) return;
    NSURL* now = target().URLByResolvingSymlinksInPath.URLByStandardizingPath;
    if (now && [now.path isEqualToString:app.path]) { FPTrace(@"pdf service: already %@", now.path); return; }
    if (makeAlias()) FPTrace(@"pdf service: made, opens %@", target().path);
}

void FPSetPdfService(BOOL on) {
    [NSUserDefaults.standardUserDefaults setBool:!on forKey:kOffKey];
    if (on) makeAlias();
    else [NSFileManager.defaultManager removeItemAtURL:serviceURL() error:nil];
}
