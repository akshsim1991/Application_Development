#import "Scanner.h"
#import <Quartz/Quartz.h>
#import <ImageCaptureCore/ImageCaptureCore.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "FPDocument.h"
#import "Form.h"
#import "Trace.h"
#include "document.hpp"
#include "ocr.hpp"
#include "platform.hpp"
#include "topdf.hpp"

@interface FPScanner () <IKDeviceBrowserViewDelegate, IKScannerDeviceViewDelegate, NSWindowDelegate>
@end

static FPScanner* gScanner;

// The resolution a picture file says it was made at (scanners write it); 0 when it does not say.
static double dpiOf(NSURL* url) {
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (!src) return 0;
    double dpi = 0;
    if (CFDictionaryRef props = CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr)) {
        NSNumber* n = ((__bridge NSDictionary*)props)[(__bridge NSString*)kCGImagePropertyDPIWidth];
        dpi = n.doubleValue;
        CFRelease(props);
    }
    CFRelease(src);
    return dpi == 72 ? 0 : dpi;   // (72 is what a file says when nobody said anything)
}

// The scanned pages as a new document; then the offer to recognise the text. YES when the document opened.
static BOOL makePdf(const std::vector<std::wstring>& files, const std::vector<double>& dpis, NSWindow* from) {
    Document doc;
    const topdf::Result r = topdf::fromScans(files, dpis, doc);
    if (!r.ok) { form::message(from, r.error, true); return NO; }
    std::vector<unsigned char> bytes;
    if (!doc.serialize(bytes)) { form::message(from, L"The new document could not be made.", true); return NO; }
    if (const char* save = getenv("FEATHER_SCAN_TEST_SAVE")) platform::writeFile(platform::wide(save), bytes);
    const size_t size = bytes.size();
    if (![FPDocument openNewWithBytes:std::move(bytes) name:@"Scan.pdf"]) { form::message(from, L"The new document could not be made.", true); return NO; }
    FPTrace(@"scan: %d pages made, %d left out, %zu bytes", r.pages, r.skipped, size);
    if (r.skipped) form::message(nil, std::to_wstring(r.skipped) + L" scanned page(s) could not be read and were left out.", true);
    std::wstring why;
    if (!getenv("FEATHER_UI_CHECK") && ocr::available(why))
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{
            form::ask(NSApp.keyWindow, L"Recognise the text on the scanned pages (OCR), so they can be searched, selected and copied? The pages look the same.",
                      L"Recognise", [](bool yes) { if (yes) [NSApp sendAction:NSSelectorFromString(@"recogniseText:") to:nil from:nil]; });
        });
    return YES;
}

@implementation FPScanner {
    IKDeviceBrowserView* _browser;
    IKScannerDeviceView* _scanner;
    NSTextField* _status;
    NSButton* _make;
    NSButton* _undo;
    NSMutableArray<NSURL*>* _pages;
    NSURL* _folder;
}

+ (void)show {
    if (const char* test = getenv("FEATHER_SCAN_TEST")) {   // the build check: pictures in place of a scanner
        std::vector<std::wstring> files;
        for (NSString* f in [[NSString stringWithUTF8String:test] componentsSeparatedByString:@";"])
            if (f.length) files.push_back(platform::wide(f.fileSystemRepresentation));
        const double dpi = getenv("FEATHER_SCAN_TEST_DPI") ? atof(getenv("FEATHER_SCAN_TEST_DPI")) : 150;
        makePdf(files, std::vector<double>(files.size(), dpi), nil);
        return;
    }
    if (!gScanner) gScanner = [[FPScanner alloc] init];
    [gScanner showWindow:nil];
    [gScanner.window makeKeyAndOrderFront:nil];
    FPTrace(@"scanner window: %@ visible %d", gScanner.window.title, gScanner.window.visible);
}

- (instancetype)init {
    NSWindow* w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 940, 620)
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable
                                                backing:NSBackingStoreBuffered defer:NO];
    w.title = @"Scan to PDF";
    w.minSize = NSMakeSize(720, 480);
    w.releasedWhenClosed = NO;
    if (!(self = [super initWithWindow:w])) return nil;
    w.delegate = self;
    [w center];
    _pages = [NSMutableArray array];
    NSView* c = w.contentView;
    const NSRect b = c.bounds;
    const CGFloat bar = 52, left = 240;

    _browser = [[IKDeviceBrowserView alloc] initWithFrame:NSMakeRect(0, bar, left, b.size.height - bar)];
    _browser.autoresizingMask = NSViewHeightSizable | NSViewMaxXMargin;
    _browser.delegate = self;
    _browser.displaysLocalScanners = YES;
    _browser.displaysNetworkScanners = YES;
    _browser.displaysLocalCameras = NO;
    _browser.displaysNetworkCameras = NO;
    _browser.mode = IKDeviceBrowserViewDisplayModeTable;
    [c addSubview:_browser];

    _scanner = [[IKScannerDeviceView alloc] initWithFrame:NSMakeRect(left, bar, b.size.width - left, b.size.height - bar)];
    _scanner.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    _scanner.delegate = self;
    _scanner.transferMode = IKScannerDeviceViewTransferModeFileBased;
    _scanner.documentName = @"Page";
    _scanner.displaysDownloadsDirectoryControl = NO;
    _scanner.displaysPostProcessApplicationControl = NO;
    _scanner.hasDisplayModeSimple = YES;
    _scanner.hasDisplayModeAdvanced = YES;
    _scanner.mode = IKScannerDeviceViewDisplayModeAdvanced;
    [self newFolder];
    [c addSubview:_scanner];

    _status = [NSTextField wrappingLabelWithString:@"Choose your scanner on the left, put the first page in it, then click Scan. Each scan becomes a page."];
    _status.frame = NSMakeRect(16, 8, b.size.width - 360, bar - 14);
    _status.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
    [c addSubview:_status];
    _undo = [NSButton buttonWithTitle:@"Remove Last Page" target:self action:@selector(removeLast:)];
    _undo.frame = NSMakeRect(b.size.width - 330, 12, 160, 30);
    _undo.autoresizingMask = NSViewMinXMargin | NSViewMaxYMargin;
    _undo.enabled = NO;
    [c addSubview:_undo];
    _make = [NSButton buttonWithTitle:@"Make PDF" target:self action:@selector(make:)];
    _make.frame = NSMakeRect(b.size.width - 160, 12, 144, 30);
    _make.autoresizingMask = NSViewMinXMargin | NSViewMaxYMargin;
    _make.keyEquivalent = @"\r";
    _make.enabled = NO;
    [c addSubview:_make];
    return self;
}

- (void)newFolder {
    NSString* dir = [NSTemporaryDirectory() stringByAppendingPathComponent:[@"FeatherPDF-scan-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions : @0700} error:nil];
    _folder = [NSURL fileURLWithPath:dir isDirectory:YES];
    _scanner.downloadsDirectory = _folder;
}

- (void)forgetPages {
    if (_folder) [NSFileManager.defaultManager removeItemAtURL:_folder error:nil];
    [_pages removeAllObjects];
    [self newFolder];
    [self update];
}

- (void)update {
    const NSUInteger n = _pages.count;
    _make.enabled = n > 0;
    _undo.enabled = n > 0;
    _status.stringValue = n == 0 ? @"Choose your scanner on the left, put the first page in it, then click Scan. Each scan becomes a page."
                                 : [NSString stringWithFormat:@"%lu page%@ scanned. Put the next page in the scanner and click Scan, or click Make PDF.",
                                                              (unsigned long)n, n == 1 ? @"" : @"s"];
}

- (void)removeLast:(id)sender {
    if (!_pages.count) return;
    [NSFileManager.defaultManager removeItemAtURL:_pages.lastObject error:nil];
    [_pages removeLastObject];
    [self update];
}

- (void)make:(id)sender {
    std::vector<std::wstring> files;
    std::vector<double> dpis;
    for (NSURL* u in _pages) {
        files.push_back(platform::wide(u.fileSystemRepresentation));
        double dpi = dpiOf(u);
        if (dpi <= 0) dpi = _scanner.scannerDevice.selectedFunctionalUnit.resolution;
        dpis.push_back(dpi);
    }
    if (files.empty()) return;
    if (makePdf(files, dpis, self.window)) {
        [self forgetPages];
        [self.window orderOut:nil];
    }
}

- (BOOL)windowShouldClose:(NSWindow*)sender {
    if (_pages.count == 0) return YES;
    form::ask(self.window, L"Close without making the PDF? The " + std::to_wstring(_pages.count) + L" scanned page(s) are thrown away.", L"Close", [self](bool yes) {
        if (!yes) return;
        [self forgetPages];
        [self.window orderOut:nil];
    });
    return NO;
}

- (void)windowWillClose:(NSNotification*)n { [self forgetPages]; }

// ---- the scanners ----

- (void)deviceBrowserView:(IKDeviceBrowserView*)view selectionDidChange:(ICDevice*)device {
    if ([device isKindOfClass:[ICScannerDevice class]]) {
        ((ICScannerDevice*)device).documentUTI = UTTypeJPEG.identifier;   // JPEG pages keep the PDF small
        _scanner.scannerDevice = (ICScannerDevice*)device;
        FPTrace(@"scanner chosen: %@", device.name);
    }
}

- (void)deviceBrowserView:(IKDeviceBrowserView*)view didEncounterError:(NSError*)error {
    _status.stringValue = [NSString stringWithFormat:@"The scanners could not be listed: %@", error.localizedDescription];
}

- (void)scannerDeviceView:(IKScannerDeviceView*)view didEncounterError:(NSError*)error {
    if (error) _status.stringValue = [NSString stringWithFormat:@"The scanner reports a problem: %@", error.localizedDescription];
}

- (void)scannerDeviceView:(IKScannerDeviceView*)view didScanToURL:(NSURL*)url error:(NSError*)error {
    if (error || !url) {
        _status.stringValue = [NSString stringWithFormat:@"The page could not be scanned%@", error ? [@": " stringByAppendingString:error.localizedDescription] : @"."];
        return;
    }
    [_pages addObject:url];
    [self update];
    FPTrace(@"scanned page %lu: %@", (unsigned long)_pages.count, url.lastPathComponent);
}

@end
