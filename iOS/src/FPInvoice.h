// E-invoices on iPhone and iPad (ZUGFeRD / Factur-X, shared/einvoice), as on Windows, macOS and Android: the invoice
// inside a PDF shown in words and checked, its XML saved, a report opened in a tab; or, for an ordinary PDF invoice, a
// Factur-X PDF/A-3 made of it from the fields read on its pages, after they have been checked and corrected.
#import <UIKit/UIKit.h>
#import "FPEngine.h"

NS_ASSUME_NONNULL_BEGIN

@class FPViewer;

@interface FPInvoiceController : UIViewController
- (instancetype)initWithViewer:(FPViewer*)viewer;
/// What the engine found: {present, readable, errors, warnings, file, headline, text}.
@property(nonatomic, readonly) NSArray<NSString*>* shown;
/// The text shown (the invoice in words and the check) or, when making one, the form being edited.
@property(nonatomic, readonly) UITextView* textView;
/// Opens the report in a tab of its own.
- (BOOL)openReport;
/// Makes the e-invoice of the form as it is, saves it among the app's documents and opens it; the file, or nil.
- (nullable NSString*)makeNow;
@end

NS_ASSUME_NONNULL_END
