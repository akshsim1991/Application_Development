// The pages of a document, one under another: scrolled with a finger, zoomed with two (or a double tap). Each page is
// drawn in tiles at the zoom shown (sharp at any zoom); over it, an overlay shows search matches, the text being
// selected, edit mode's outlines and the stroke being drawn. The tools (selecting, highlighting, drawing) take one
// finger; two fingers still move and zoom. As Android/.../DocumentView.kt.
#import <UIKit/UIKit.h>
#import "FPEngine.h"

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, FPTool) { FPToolRead, FPToolEditText, FPToolAddText, FPToolHighlight, FPToolDraw, FPToolNote, FPToolErase,
                                     FPToolBlur };   // Blur: hold and drag over words, or tap a picture

@protocol FPPagesDelegate <NSObject>
- (void)pagesTapped:(int)page at:(CGPoint)point;              // page point
- (void)pagesTappedOutside;                                   // beside the pages
- (void)pagesSwept:(int)page from:(CGPoint)a to:(CGPoint)b;   // text selected (Read: a long press) or swept (Highlight)
- (void)pagesStroke:(int)page points:(NSArray<NSValue*>*)points;   // a pen stroke, page points
@optional
/** An Apple Pencil's stroke: page points and the pressure at each (0..1). */
- (void)pagesStroke:(int)page points:(NSArray<NSValue*>*)points pressure:(NSArray<NSNumber*>*)pressure;
/** An Apple Pencil touched the page for the first time: from now on only it draws. */
- (void)pagesPencilFound;
@required
- (void)pagesShowPage:(int)page of:(int)count;
@end

@interface FPPagesView : UIView
@property(nonatomic, weak) id<FPPagesDelegate> delegate;
@property(nonatomic) FPTool tool;
@property(nonatomic) FPColours colours;
@property(nonatomic) uint32_t penColor;      // 0xRRGGBB
@property(nonatomic) double penWidth;        // points
@property(nonatomic, readonly) FPDoc doc;
@property(nonatomic, readonly) int pageCount;
@property(nonatomic, readonly) int currentPage;
@property(nonatomic, readonly) BOOL settled;   // every page on screen has been drawn
@property(nonatomic, copy) NSArray<FPMatch*>* matches;
@property(nonatomic) NSInteger currentMatch;
@property(nonatomic, copy) NSArray<FPArea*>* redactions;   // the areas marked to redact, shown in dark boxes

- (void)setDocument:(FPDoc _Nullable)doc page:(int)page;
- (void)documentChanged;                 // an edit, undo, a page turned or deleted
- (void)goToPage:(int)page;
- (void)showMatch:(NSInteger)i;
- (void)clearSelection;
- (CGPoint)viewState;                     // zoom and scroll position, kept for a tab
- (void)restoreViewState:(CGPoint)state zoom:(CGFloat)zoom;
@property(nonatomic, readonly) CGFloat zoom;
/** Only an Apple Pencil draws (once one has, or when Settings > Apple Pencil > Only Draw with Apple Pencil is on): a
 *  finger or a hand resting on the screen then moves the pages instead. */
@property(nonatomic) BOOL pencilOnly;
/** The stroke being drawn, in a page's view points, ended as a touch would end it (the build check: the Simulator has
 *  no Pencil). `pressure` nil for a finger. */
- (void)endStroke:(int)page viewPoints:(NSArray<NSValue*>*)points pressure:(nullable NSArray<NSNumber*>*)pressure;
/** The build check: which touches the drawing takes, and how many fingers move the pages. */
@property(nonatomic, readonly) BOOL drawingTakesFingers;
@property(nonatomic, readonly) NSUInteger fingersToScroll;
/** A page point in the page's view points (the build check's strokes). */
- (CGPoint)viewPointOf:(CGPoint)pagePoint page:(int)page;
@end

NS_ASSUME_NONNULL_END
