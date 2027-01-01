// The open documents, each in a tab (as in Feather PDF for Windows, macOS and Android): reading, finding, editing text,
// equations, annotating, page tools, saving. A sidebar shows the pages as thumbnails and the bookmarks; a tap on the
// page shows it alone, full screen (another tap brings the bars back).
#import <UIKit/UIKit.h>
#import "FPPagesView.h"

NS_ASSUME_NONNULL_BEGIN

@class FPCommentsController;
@class FPReadingController;
@class FPInvoiceController;
@class FPUaTagsController;

@interface FPViewer : UIViewController
/** Opens a document in a new tab (or shows its tab when it is open): a file from Files or another app. */
- (void)openURL:(NSURL*)url;
/** The build check: a file of the app's own, opened as it is (no security scope). */
- (void)openPath:(NSString*)path;
/** Recent, when the original cannot be reached: the copy kept when it was last opened (saving makes a new file). */
- (void)openKeptCopy:(NSString*)path name:(NSString*)name page:(int)page;
@property(nonatomic, readonly) NSInteger tabCount;
@property(nonatomic, readonly) NSInteger currentTab;
@property(nonatomic, readonly) FPDoc document;
@property(nonatomic, readonly) FPPagesView* pagesView;
@property(nonatomic, readonly) UIView* tabBarView;
@property(nonatomic, readonly) UIView* toolsView;
@property(nonatomic, readonly) UIView* sidebarView;
@property(nonatomic, readonly) BOOL fullScreen;
@property(nonatomic, readonly) NSInteger thumbnailsDrawn;
@property(nonatomic, copy, nullable) void (^opened)(void);   // the build check: called when a document has opened
- (void)switchToTab:(NSInteger)i;
- (void)closeTab:(NSInteger)i;
/** Rename File (a long press on the tab): asks for the new name, one made from the document or typed. */
- (void)renameTab:(NSInteger)i;
/** Renames the shown document's file to `name` in its folder; `done` gets nil, or why not (the build check). */
- (void)renameShownTo:(NSString*)name done:(void (^)(NSString* _Nullable problem))done;
/** Comments and review: the list of comments (nil when the document has none). */
- (nullable FPCommentsController*)showComments;
/** Reading mode: the text reflowed to the screen, at a size of the reader's choosing. */
- (nullable FPReadingController*)showReading;
/** E-invoice: the ZUGFeRD / Factur-X invoice inside shown and checked, or one made of an ordinary invoice. */
- (nullable FPInvoiceController*)showInvoice;
/** Accessibility tags (PDF/UA): the reading order, the kind of each part, picture descriptions; then the PDF/UA report. */
- (nullable FPUaTagsController*)showUaTags;
/** Print, Print as a Booklet, Print as a Poster: the sheets made by the engine, then the system's print window. */
typedef NS_ENUM(NSInteger, FPPrintKind) { FPPrintPlain = 0, FPPrintBooklet = 1, FPPrintPoster = 2 };
- (void)showPrintChoices;
/** The sheets to print (binding 0 left, 1 right; a poster's size: 0-3 are 2-5 sheets wide, 4-6 twice to four times). */
- (nullable NSData*)printSheets:(FPPrintKind)kind binding:(int)binding page:(int)page size:(int)size;
- (void)print:(FPPrintKind)kind binding:(int)binding page:(int)page size:(int)size;
@property(nonatomic, readonly, nullable) NSString* lastPrintJob;   // the build check
- (void)setSidebar:(BOOL)open;
- (void)setFullScreen:(BOOL)on;
- (void)chooseTool:(FPTool)t;
- (void)runSearch:(NSString*)text;
- (void)changedDocument;
- (nullable NSString*)editParagraphAt:(int)page point:(CGPoint)p appending:(NSString*)more;   // the build check's edit
// the desktop apps' tools: Blur out, Export, sensitive information and redaction, Scan to PDF
- (void)blurOut:(NSArray<FPArea*>*)areas what:(NSString*)what;
- (void)applyRedactionsAsking:(BOOL)ask;
/** Every page exported (to a folder of its own), then handed to Share, or to `then` (the build check). */
- (void)exportAs:(FPExport)format ext:(NSString*)ext then:(nullable void (^)(NSArray<NSURL*>* files))then;
- (void)scanWithCamera;
@property(nonatomic, readonly) BOOL busyNow;   // work going on in the background
@end

NS_ASSUME_NONNULL_END
