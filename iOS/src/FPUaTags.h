// Accessible PDFs on iPhone and iPad (PDF/UA, shared/tagging), as on Windows, macOS and Android: the parts of the pages
// in reading order, one a line, to put in another order, to say what each part is and to describe the pictures; then the
// document tagged after them (one undo step) and the PDF/UA check opened as a report in a tab.
#import <UIKit/UIKit.h>
#import "FPEngine.h"

NS_ASSUME_NONNULL_BEGIN

@class FPViewer;

@interface FPUaTagsController : UIViewController
- (instancetype)initWithViewer:(FPViewer*)viewer;
/// What the engine found: {plan, parts, pictures, without a description, has tags, meets PDF/UA}.
@property(nonatomic, readonly) NSArray<NSString*>* plan;
/// The plan being edited.
@property(nonatomic, readonly) UITextView* textView;
/// What the last tagging gave: {"1", notes, parts, pages, pictures, described, annotations, still not met} or {"0", why}.
@property(nonatomic, readonly) NSArray<NSString*>* result;
/// Tags the document after the plan as it is, without asking; closes and opens the PDF/UA report in a tab. YES when tagged.
- (BOOL)tagNow;
@end

NS_ASSUME_NONNULL_END
