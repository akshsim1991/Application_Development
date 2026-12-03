#import "FPScan.h"
#import <VisionKit/VisionKit.h>
#include <algorithm>
#include <cmath>
#import "FPEngine.h"
#import "FPFiles.h"

@interface FPScanCamera : NSObject <VNDocumentCameraViewControllerDelegate>
@property(nonatomic, copy) void (^done)(NSURL* _Nullable);
@property(nonatomic, weak) UIViewController* host;
@end

static FPScanCamera* g_camera;   // kept while the camera is shown (the controller holds its delegate weakly)

@implementation FPScanCamera

- (void)finish:(nullable NSURL*)pdf {
    void (^done)(NSURL*) = self.done;
    g_camera = nil;
    if (done) done(pdf);
}

- (void)documentCameraViewController:(VNDocumentCameraViewController*)c didFinishWithScan:(VNDocumentCameraScan*)scan {
    NSMutableArray<UIImage*>* pages = [NSMutableArray array];
    for (NSUInteger i = 0; i < scan.pageCount; ++i) [pages addObject:[scan imageOfPageAtIndex:i]];
    UIViewController* host = self.host;
    [c dismissViewControllerAnimated:YES completion:^{
        if (pages.count == 0) { [self finish:nil]; return; }
        [FPScan makePdf:pages done:^(NSURL* pdf, NSString* why) {
            if (!pdf && host) {
                UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Scan to PDF" message:why preferredStyle:UIAlertControllerStyleAlert];
                [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
                [host presentViewController:a animated:YES completion:nil];
            }
            [self finish:pdf];
        }];
    }];
}

- (void)documentCameraViewControllerDidCancel:(VNDocumentCameraViewController*)c {
    [c dismissViewControllerAnimated:YES completion:^{ [self finish:nil]; }];
}

- (void)documentCameraViewController:(VNDocumentCameraViewController*)c didFailWithError:(NSError*)error {
    UIViewController* host = self.host;
    [c dismissViewControllerAnimated:YES completion:^{
        if (host) {
            UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Scan to PDF" message:error.localizedDescription ?: @"The camera stopped."
                                                                preferredStyle:UIAlertControllerStyleAlert];
            [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
            [host presentViewController:a animated:YES completion:nil];
        }
        [self finish:nil];
    }];
}

@end

@implementation FPScan

+ (void)scanFrom:(UIViewController*)host done:(void (^)(NSURL*))done {
    if (!VNDocumentCameraViewController.isSupported) {
        UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Scan to PDF" message:@"This device has no camera that can scan documents."
                                                            preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [host presentViewController:a animated:YES completion:nil];
        done(nil);
        return;
    }
    g_camera = [FPScanCamera new];
    g_camera.done = done;
    g_camera.host = host;
    VNDocumentCameraViewController* c = [VNDocumentCameraViewController new];
    c.delegate = g_camera;
    [host presentViewController:c animated:YES completion:nil];
}

+ (void)makePdf:(NSArray<UIImage*>*)pages done:(void (^)(NSURL*, NSString*))done {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSFileManager* fm = NSFileManager.defaultManager;
        NSString* tmp = [NSTemporaryDirectory() stringByAppendingPathComponent:@"scan-pages"];
        [fm removeItemAtPath:tmp error:nil];
        [fm createDirectoryAtPath:tmp withIntermediateDirectories:YES attributes:nil error:nil];
        NSMutableArray<NSString*>* files = [NSMutableArray array];
        NSMutableArray<NSNumber*>* dpi = [NSMutableArray array];
        for (NSUInteger i = 0; i < pages.count; ++i) {
            @autoreleasepool {
                UIImage* img = pages[i];
                CGSize px = CGSizeMake(img.size.width * img.scale, img.size.height * img.scale);
                // the picture upright in its pixels (the engine reads them as they are stored); at most 2480 a side
                const CGFloat shrink = std::min<CGFloat>(1, 2480 / std::max<CGFloat>(1, std::max(px.width, px.height)));
                if (img.imageOrientation != UIImageOrientationUp || shrink < 1) {
                    px = CGSizeMake(std::max<CGFloat>(1, std::floor(px.width * shrink)), std::max<CGFloat>(1, std::floor(px.height * shrink)));
                    UIGraphicsImageRendererFormat* f = [UIGraphicsImageRendererFormat defaultFormat];
                    f.scale = 1; f.opaque = YES;
                    img = [[[UIGraphicsImageRenderer alloc] initWithSize:px format:f] imageWithActions:^(UIGraphicsImageRendererContext*) {
                        [img drawInRect:CGRectMake(0, 0, px.width, px.height)];
                    }];
                }
                NSData* jpeg = UIImageJPEGRepresentation(img, 0.85);
                NSString* path = [tmp stringByAppendingPathComponent:[NSString stringWithFormat:@"page-%lu.jpg", (unsigned long)i + 1]];
                if (!jpeg || ![jpeg writeToFile:path atomically:YES]) continue;
                [files addObject:path];
                [dpi addObject:@(std::max(px.width, px.height) / 11.69)];   // each page the size of A4: its long side 11.69 inches
            }
        }
        NSURL* dir = [FPPlaces.library URLByAppendingPathComponent:@"Scans"];
        [fm createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil];
        NSDateFormatter* df = [NSDateFormatter new];
        df.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        df.dateFormat = @"yyyy-MM-dd HH.mm";
        NSString* base = [@"Scan " stringByAppendingString:[df stringFromDate:[NSDate date]]];
        NSURL* out = [dir URLByAppendingPathComponent:[base stringByAppendingString:@".pdf"]];
        for (int k = 2; [fm fileExistsAtPath:out.path]; ++k) out = [dir URLByAppendingPathComponent:[NSString stringWithFormat:@"%@ (%d).pdf", base, k]];
        NSString* why = files.count ? [FPEngine scansToPdf:files dpi:dpi path:out.path] : @"The pages could not be kept.";
        [fm removeItemAtPath:tmp error:nil];
        dispatch_async(dispatch_get_main_queue(), ^{ done(why ? nil : out, why); });
    });
}

@end
