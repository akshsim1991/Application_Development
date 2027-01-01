// Comments and review, as the desktop apps' Comments window: every comment with its replies, filtered by status, author,
// kind, page or words; a comment's thread with Reply (to it or to a reply), Mark Resolved / Reopen, a review status,
// Delete a Reply and Go to Page. Each change is made in the document at once (Undo takes it back) and kept in the file
// when it is saved.
#import <UIKit/UIKit.h>
#import "FPEngine.h"

NS_ASSUME_NONNULL_BEGIN

@class FPViewer;

@interface FPCommentsController : UITableViewController
- (instancetype)initWithViewer:(FPViewer*)viewer;
/** The filter, kept while the app runs. */
@property(class, nonatomic, readonly) FPCommentFilter* filter;
@property(nonatomic, readonly) NSArray<FPComment*>* shown;
@property(nonatomic, readonly) int total;
/** The list read again (after a change, or the filter changed). */
- (void)reload;
/** Shows the thread of a comment in the list (the build check's picture). */
- (void)openThreadAt:(NSInteger)row;
/** The reviewer's name, as last typed. */
@property(class, nonatomic, copy) NSString* reviewer;
@end

NS_ASSUME_NONNULL_END
