// Scan to PDF with the camera: Apple's document camera (VisionKit) finds the paper's edges, straightens each page and
// lets the person retake or crop it; the pages become a new PDF, each the size of A4 paper, in Feather PDF's folder
// (Scans), made on the iPhone (shared/topdf.cpp). Nothing leaves the device.
#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface FPScan : NSObject
/** The document camera over `host`; `done` gets the new PDF on the main queue (nil: cancelled, or it failed and the
 *  person was told why). */
+ (void)scanFrom:(UIViewController*)host done:(void (^)(NSURL* _Nullable pdf))done;
/** The pages as a new PDF in Scans, made in the background; `done` on the main queue with it, or why not. */
+ (void)makePdf:(NSArray<UIImage*>*)pages done:(void (^)(NSURL* _Nullable pdf, NSString* _Nullable why))done;
@end

NS_ASSUME_NONNULL_END
