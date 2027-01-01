// The iPhone and iPad app's way into the shared engine (shared/), as com.featherpdf.engine.Engine is the Android app's
// (Android/app/src/main/cpp/bridge.cpp): the same calls, in Objective-C. Every call takes one lock: the engine and
// PDFium are used by one thread at a time (pages are drawn on background threads while the screen may edit).
// Page coordinates are PDF points with the origin at the bottom left, as the engine has them.
#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

typedef void* FPDoc;   // an open document (the engine's), or NULL

typedef NS_ENUM(int, FPColours) { FPColoursNormal = 0, FPColoursNight = 1, FPColoursDimmed = 2, FPColoursBlackboard = 3, FPColoursBlackboardOriginal = 4 };
typedef NS_ENUM(int, FPMarkup) { FPMarkupHighlight = 0, FPMarkupUnderline = 1, FPMarkupStrikeOut = 2 };

/** The paragraph under a point (paragraphAt): its style, as the editor starts from it. */
typedef struct {
    double size;
    BOOL bold, italic;
    int family;          // 0 sans, 1 serif, 2 mono
    uint32_t color;      // 0xRRGGBB
    int lines, align;
} FPParagraphInfo;

/** A match of Find: its page and box (page points). */
@interface FPMatch : NSObject
@property(nonatomic) int page;
@property(nonatomic) CGRect box;
@end

/** A part of a page to blur out or redact: its page and box (page points). */
/// Reading mode: one heading, paragraph, bullet item, table or picture of a page, in reading order.
typedef NS_ENUM(int, FPBlockKind) { FPBlockHeading = 0, FPBlockParagraph = 1, FPBlockBullet = 2, FPBlockTable = 3, FPBlockFigure = 4 };
@interface FPReadingBlock : NSObject
@property(nonatomic) FPBlockKind kind;
@property(nonatomic) int page;
@property(nonatomic) int level;                                   // a heading's: 1 (largest) to 4
@property(nonatomic) BOOL bold;
@property(nonatomic, copy) NSString* text;
@property(nonatomic, copy) NSArray<NSArray<NSString*>*>* rows;    // a table's cells
@property(nonatomic) CGRect box;                                  // page points: x left, y bottom
@end

@interface FPArea : NSObject
@property(nonatomic) int page;
@property(nonatomic) CGRect box;
+ (instancetype)page:(int)page box:(CGRect)box;
@end

/** What Export makes, every page: pictures of the pages, text, Markdown, a Word document, the tables as Excel or CSV,
 *  PowerPoint slides. */
typedef NS_ENUM(int, FPExport) { FPExportPNG = 0, FPExportJPEG = 1, FPExportText = 2, FPExportMarkdown = 3, FPExportWord = 4,
                                 FPExportExcel = 5, FPExportCSV = 6, FPExportPowerPoint = 7 };

/** A bookmark: how deep it is, its page (-1: none) and title. */
@interface FPBookmark : NSObject
@property(nonatomic) int depth, page;
@property(nonatomic, copy) NSString* title;
@end

/** A reply in a comment's thread. */
@interface FPCommentReply : NSObject
@property(nonatomic) int object;
@property(nonatomic, copy) NSString *author, *date, *text;
@end

/** A comment (note, highlight, drawing...) with its replies and status (shared/review.hpp). */
@interface FPComment : NSObject
@property(nonatomic) int object, page, state;   // state: 0 none, 1 Accepted, 2 Rejected, 3 Cancelled, 4 Completed
@property(nonatomic) BOOL resolved;
@property(nonatomic, copy) NSString *kind, *author, *date, *text, *quoted, *status, *stateBy, *resolvedBy;
@property(nonatomic, copy) NSArray<FPCommentReply*>* replies;
/** The thread as read: the comment, the text it marks, the replies, its status. */
@property(nonatomic, readonly) NSString* threadText;
@end

/** Which comments to show: status 0 all, 1 open, 2 resolved, 3 accepted, 4 rejected, 5 cancelled, 6 completed, 7 no
 *  review status; author, kind and words empty for any; page -1 for every page. */
@interface FPCommentFilter : NSObject
@property(nonatomic) int status, page;
@property(nonatomic, copy) NSString *author, *kind, *words;
+ (NSArray<NSString*>*)statusNames;
@end

@interface FPEngine : NSObject
/** Loads PDFium; nil when it is ready, else why not. */
+ (nullable NSString*)start;

+ (FPDoc _Nullable)open:(NSString*)path password:(NSString*)password result:(int*)result;   // result: 0 opened, 4 needs a password, 5 wrong
+ (NSString*)describe:(int)result name:(NSString*)name;
+ (void)close:(FPDoc)doc;
+ (int)pageCount:(FPDoc)doc;
+ (CGSize)pageSize:(FPDoc)doc page:(int)page;        // points, as shown (turned pages included)

/** Part `part` (pixels) of the page drawn `full` pixels large; nil when it could not be drawn. */
+ (nullable CGImageRef)render:(FPDoc)doc page:(int)page part:(CGRect)part full:(CGSize)full colours:(FPColours)colours CF_RETURNS_RETAINED;

/** A page point to a point of the page drawn `size` large (and back). */
+ (CGPoint)pageToView:(FPDoc)doc page:(int)page size:(CGSize)size point:(CGPoint)p;
+ (CGPoint)viewToPage:(FPDoc)doc page:(int)page size:(CGSize)size point:(CGPoint)p;

// ---- text
+ (NSArray<NSValue*>*)selectionRects:(FPDoc)doc page:(int)page from:(CGPoint)a to:(CGPoint)b;   // CGRect: x left, y bottom, width, height
+ (NSString*)selectionText:(FPDoc)doc page:(int)page from:(CGPoint)a to:(CGPoint)b;
+ (NSArray<NSValue*>*)editableBlocks:(FPDoc)doc page:(int)page;   // CGRect boxes of what edit mode outlines
+ (nullable NSString*)paragraphAt:(FPDoc)doc page:(int)page point:(CGPoint)p info:(FPParagraphInfo*)info;
+ (nullable NSString*)replaceParagraph:(FPDoc)doc text:(NSString*)text family:(int)family bold:(BOOL)bold italic:(BOOL)italic size:(double)size color:(uint32_t)color;
+ (BOOL)addText:(FPDoc)doc page:(int)page point:(CGPoint)p text:(NSString*)text size:(double)size color:(uint32_t)color;

// ---- equations
+ (nullable NSString*)equationAt:(FPDoc)doc page:(int)page point:(CGPoint)p any:(BOOL)any size:(double*)size uncertain:(BOOL*)uncertain;
+ (nullable NSString*)replaceEquation:(FPDoc)doc source:(NSString*)source size:(double)size;   // nil when done, else why not
+ (nullable NSString*)insertEquation:(FPDoc)doc page:(int)page point:(CGPoint)p source:(NSString*)source size:(double)size;
+ (nullable UIImage*)equationPreview:(NSString*)source size:(double)size scale:(double)scale error:(NSString* _Nullable * _Nullable)error;
+ (NSString*)scriptText:(NSString*)text kind:(int)kind;   // x² (1) and x₂ (-1), or plain again

// ---- annotations
+ (BOOL)addMarkup:(FPDoc)doc page:(int)page kind:(FPMarkup)kind rects:(NSArray<NSValue*>*)rects color:(uint32_t)color;
+ (BOOL)addInk:(FPDoc)doc page:(int)page points:(NSArray<NSValue*>*)points color:(uint32_t)color width:(double)width;
/// An Apple Pencil's stroke: thinner where it pressed lightly (pressure 0..1 at each point).
+ (BOOL)addPressureInk:(FPDoc)doc page:(int)page points:(NSArray<NSValue*>*)points pressure:(NSArray<NSNumber*>*)pressure color:(uint32_t)color width:(double)width;
+ (BOOL)addNote:(FPDoc)doc page:(int)page point:(CGPoint)p text:(NSString*)text;
+ (int)annotAt:(FPDoc)doc page:(int)page point:(CGPoint)p kind:(NSString* _Nullable * _Nullable)kind comment:(NSString* _Nullable * _Nullable)comment;
+ (BOOL)removeAnnot:(FPDoc)doc page:(int)page index:(int)index;
+ (BOOL)setAnnotText:(FPDoc)doc page:(int)page index:(int)index text:(NSString*)text;

// ---- finding, bookmarks, pages, history, saving
+ (NSArray<FPMatch*>*)find:(FPDoc)doc text:(NSString*)text;
+ (NSArray<FPBookmark*>*)bookmarks:(FPDoc)doc;
+ (BOOL)rotatePage:(FPDoc)doc page:(int)page;
+ (BOOL)deletePage:(FPDoc)doc page:(int)page;
+ (BOOL)undo:(FPDoc)doc;
+ (BOOL)redo:(FPDoc)doc;
+ (BOOL)canUndo:(FPDoc)doc;
+ (BOOL)canRedo:(FPDoc)doc;
+ (BOOL)isModified:(FPDoc)doc;
/** Names the file could be given (a tab's Rename File), best first, made from the document: its heading, its title, one
 *  with its date. Without ".pdf". */
+ (NSArray<NSString*>*)suggestedNames:(FPDoc)doc;
/** A typed name made one every system accepts (no / : and the like), without ".pdf"; empty when nothing is left. */
+ (NSString*)cleanName:(NSString*)name;
// ---- comments and review (shared/review.hpp): replies, resolved, review status, filters, all kept in the file
/** The comments the filter lets through; every author and kind there is, and how many comments in all. */
+ (NSArray<FPComment*>*)comments:(FPDoc)doc filter:(FPCommentFilter*)filter authors:(NSArray<NSString*>* _Nullable * _Nullable)authors
                           kinds:(NSArray<NSString*>* _Nullable * _Nullable)kinds total:(int* _Nullable)total;
/** A reply to a comment or to a reply (its object). One undo step, as each of these. */
+ (BOOL)commentReply:(FPDoc)doc object:(int)object author:(NSString*)author text:(NSString*)text;
+ (BOOL)commentResolve:(FPDoc)doc object:(int)object resolved:(BOOL)resolved author:(NSString*)author;
+ (BOOL)commentState:(FPDoc)doc object:(int)object state:(int)state author:(NSString*)author;
/** Deletes a reply, with the replies to it. */
+ (BOOL)commentRemoveReply:(FPDoc)doc object:(int)object;
/** The review summary (Markdown) of the comments the filter lets through. */
+ (NSString*)commentSummary:(FPDoc)doc filter:(FPCommentFilter*)filter;
+ (nullable NSData*)bytesToSave:(FPDoc)doc;

// ---- reading mode: the text reflowed to the screen's width (exporter::readingPage) ----
/// The body text's size (points), from the first pages: what makes a line a heading.
+ (double)readingBodySize:(FPDoc)doc;
/// A page's blocks in reading order; page numbers in the margins and words over pictures left out.
+ (NSArray<FPReadingBlock*>*)readingPage:(FPDoc)doc page:(int)page body:(double)body;

// ---- e-invoices (ZUGFeRD / Factur-X, shared/einvoice): the one inside shown and checked, or one made of an invoice ----
/// {present, readable, errors, warnings, the file's name, a one-sentence headline, the invoice in words and the check}
+ (NSArray<NSString*>*)invoiceShow:(FPDoc)doc;
+ (nullable NSData*)invoiceXml:(FPDoc)doc;
/// The invoice and its check as a PDF report.
+ (nullable NSData*)invoiceReport:(FPDoc)doc;
/// The form ("Name: value" lines) read from an ordinary invoice's pages, to check and correct before making one.
+ (NSString*)invoiceDraft:(FPDoc)doc;
/// What is wrong with an edited form, one problem a line; empty when it can be made.
+ (NSString*)invoiceFormProblems:(NSString*)form;
/// A Factur-X PDF/A-3 made of the document and the form, or nil with `error` saying why not.
+ (nullable NSData*)invoiceMake:(FPDoc)doc form:(NSString*)form error:(NSString* _Nullable * _Nullable)error;

// ---- accessible PDFs (PDF/UA, shared/tagging): the tags plan read from the pages, edited and applied; the check ----
/// {the tags plan as text, parts, pictures, pictures without a description, has tags ("1"), meets PDF/UA ("1")}
+ (NSArray<NSString*>*)uaPlan:(FPDoc)doc;
/// The kinds of part a plan line can name.
+ (NSString*)uaKinds;
/// Tags the document after the edited plan (one undo step): {"1", notes, parts, pages, pictures, described, annotations,
/// the rules still not met}, or {"0", why}.
+ (NSArray<NSString*>*)uaTag:(FPDoc)doc plan:(NSString*)plan;
/// The PDF/UA check as a PDF report.
+ (nullable NSData*)uaReport:(FPDoc)doc;

// ---- printing (shared/impose): the sheets handed to the system's print window ----
/// The pages as they print: comments, drawings and filled fields made part of them.
+ (nullable NSData*)printCopy:(FPDoc)doc;
/// A booklet's sheets: binding 0 left, 1 right; paper in points; turnBacks for printers that flip on the long edge.
+ (nullable NSData*)booklet:(FPDoc)doc binding:(int)binding paper:(CGSize)paper turnBacks:(BOOL)turnBacks;
/// A poster of a page: across > 0 sheets wide, else `scale` times the page's size.
+ (nullable NSData*)poster:(FPDoc)doc page:(int)page across:(int)across scale:(double)scale paper:(CGSize)paper;
/// How the poster comes out: {across, down, landscape 0/1, width mm, height mm}.
+ (NSArray<NSNumber*>*)posterPlan:(FPDoc)doc page:(int)page across:(int)across scale:(double)scale paper:(CGSize)paper;
/// The paper most used in a country (ISO code), in points.
+ (CGSize)localPaper:(NSString*)country;
+ (void)markSaved:(FPDoc)doc;

// ---- blur out, export, sensitive information, redaction, scanning (the desktop apps' tools, shared/blur.cpp,
// exporter.cpp, sensitive.cpp, redact.cpp, topdf.cpp)
/** Blurs the areas out for good: a blurred picture over each, what was under it taken out of the file (one undo
 *  step). Nil when done, else why not. */
+ (nullable NSString*)blurOut:(FPDoc)doc areas:(NSArray<FPArea*>*)areas;
/** Every place the words appear, as areas to blur. */
+ (NSArray<FPArea*>*)blurFind:(FPDoc)doc words:(NSString*)words;
/** The picture, paragraph, table or drawing at a point (kind: 0 picture, 1 paragraph, 2 table, 3 drawing); nil: none. */
+ (nullable FPArea*)objectAt:(FPDoc)doc page:(int)page point:(CGPoint)p kind:(int*)kind;
/** Every page exported to `path` (pictures: "<path without extension>-<page>.<ext>"). Nil when done, else why not. */
+ (nullable NSString*)exportTo:(FPDoc)doc format:(FPExport)format path:(NSString*)path dpi:(int)dpi;
/** E-mail addresses, phone numbers, ID, card and account numbers, names, addresses...: "kind<TAB>page<TAB>text" each. */
+ (NSArray<NSString*>*)findSensitive:(FPDoc)doc;
/** Marks the chosen findings (their numbers in the last findSensitive) for redaction; how many marks were added. */
+ (int)markSensitive:(FPDoc)doc chosen:(NSIndexSet*)chosen;
+ (void)markRedaction:(FPDoc)doc areas:(NSArray<FPArea*>*)areas;
+ (NSArray<FPArea*>*)redactionMarks:(FPDoc)doc;
+ (void)clearRedactionMarks:(FPDoc)doc;
/** Applies the marks for good (those pages become pictures with black boxes). Nil when done, else why not. */
+ (nullable NSString*)applyRedactions:(FPDoc)doc pages:(int* _Nullable)pages;
/** Pages photographed (pictures in order; dpi: each one's resolution, so the page comes out the size of the paper) as
 *  a new PDF at `path`. Nil when done, else why not. */
+ (nullable NSString*)scansToPdf:(NSArray<NSString*>*)files dpi:(NSArray<NSNumber*>*)dpi path:(NSString*)path;

+ (NSString*)aboutCredits;
+ (NSString*)feedbackAddress;
@end

NS_ASSUME_NONNULL_END
