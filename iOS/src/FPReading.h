// Reading mode on iPhone and iPad: the document's text reflowed to the screen's width, at a size of the reader's
// choosing (headings, paragraphs, lists, tables and pictures in reading order, from exporter::readingPage). As
// Android/.../Reading.kt.
#import <UIKit/UIKit.h>
#import "FPEngine.h"

NS_ASSUME_NONNULL_BEGIN

@class FPViewer;

@interface FPReadingController : UITableViewController
- (instancetype)initWithViewer:(FPViewer*)viewer;
@property(nonatomic, readonly) NSArray<FPReadingBlock*>* blocks;   // read so far
@property(nonatomic, readonly) BOOL loaded;                        // every page read
@property(nonatomic) CGFloat textSize;                             // points; kept for next time
@property(nonatomic, readonly) int pageShown;
@end

NS_ASSUME_NONNULL_END
