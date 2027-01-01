#import "FPInvoice.h"
#import "FPViewer.h"

@interface FPInvoiceController () <UIDocumentPickerDelegate>
@end

@implementation FPInvoiceController {
    __weak FPViewer* _viewer;
    FPDoc _doc;
    NSString* _base;
    UILabel* _headline;
}

- (instancetype)initWithViewer:(FPViewer*)viewer {
    if ((self = [super initWithNibName:nil bundle:nil])) {
        _viewer = viewer;
        _doc = viewer.document;
        _shown = [FPEngine invoiceShow:_doc];
        NSString* t = viewer.title ?: @"Invoice";
        if ([t hasPrefix:@"• "]) t = [t substringFromIndex:2];
        _base = t.stringByDeletingPathExtension.length ? t.stringByDeletingPathExtension : @"Invoice";
    }
    return self;
}

- (BOOL)present { return _shown.count == 7 && [_shown[0] isEqualToString:@"1"]; }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.systemBackgroundColor;
    const BOOL present = [self present];
    self.title = present ? @"E-invoice" : @"Make an e-invoice";
    _headline = [[UILabel alloc] init];
    _headline.numberOfLines = 0;
    _headline.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    _headline.adjustsFontForContentSizeCategory = YES;
    _headline.text = _shown.count == 7 ? (present ? _shown[5] : [_shown[5] stringByAppendingString:
        @"\n\nBelow is what was read from the pages, one item a line as “Name: value”; each invoice line as "
        @"“Line: description | quantity | unit | price | VAT % | category”. Put right what is wrong and fill in what is missing."]) : @"";
    _textView = [[UITextView alloc] init];
    _textView.font = [UIFont monospacedSystemFontOfSize:13 weight:UIFontWeightRegular];
    _textView.editable = !present;
    _textView.autocorrectionType = UITextAutocorrectionTypeNo;
    _textView.autocapitalizationType = UITextAutocapitalizationTypeNone;
    _textView.smartQuotesType = UITextSmartQuotesTypeNo;
    _textView.smartDashesType = UITextSmartDashesTypeNo;
    _textView.text = present ? _shown[6] : [FPEngine invoiceDraft:_doc];
    _textView.layer.borderColor = UIColor.separatorColor.CGColor;
    _textView.layer.borderWidth = present ? 0 : 1;
    _textView.layer.cornerRadius = 6;
    for (UIView* v in @[ _headline, _textView ]) { v.translatesAutoresizingMaskIntoConstraints = NO; [self.view addSubview:v]; }
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [_headline.topAnchor constraintEqualToAnchor:g.topAnchor constant:12],
        [_headline.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:16],
        [_headline.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-16],
        [_textView.topAnchor constraintEqualToAnchor:_headline.bottomAnchor constant:10],
        [_textView.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:12],
        [_textView.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-12],
        [_textView.bottomAnchor constraintEqualToAnchor:self.view.keyboardLayoutGuide.topAnchor constant:-8],
    ]];
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:present ? @"Done" : @"Cancel" style:UIBarButtonItemStylePlain target:self action:@selector(close)];
    if (present) {
        UIBarButtonItem* report = [[UIBarButtonItem alloc] initWithTitle:@"Report" style:UIBarButtonItemStylePlain target:self action:@selector(reportTapped)];
        UIBarButtonItem* xml = [[UIBarButtonItem alloc] initWithTitle:@"Save XML" style:UIBarButtonItemStylePlain target:self action:@selector(saveXml)];
        self.navigationItem.rightBarButtonItems = @[ report, xml ];
    } else {
        self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"Make" style:UIBarButtonItemStyleDone target:self action:@selector(make)];
    }
}

- (void)reportTapped { [self openReport]; }

- (void)close { [self.presentingViewController dismissViewControllerAnimated:YES completion:nil]; }

- (void)tell:(NSString*)title message:(NSString*)message {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

- (NSString*)folder:(NSString*)name temporary:(BOOL)temporary {
    NSString* root = temporary ? NSTemporaryDirectory() : NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    NSString* dir = [root stringByAppendingPathComponent:name];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return dir;
}

- (BOOL)openReport {
    NSData* pdf = [FPEngine invoiceReport:_doc];
    if (!pdf) return NO;
    NSString* path = [[self folder:@"reports" temporary:YES] stringByAppendingPathComponent:[NSString stringWithFormat:@"E-invoice report - %@.pdf", _base]];
    if (![pdf writeToFile:path atomically:YES]) return NO;
    FPViewer* v = _viewer;
    [self.presentingViewController dismissViewControllerAnimated:YES completion:^{ [v openPath:path]; }];
    return YES;
}

- (void)saveXml {
    NSData* xml = [FPEngine invoiceXml:_doc];
    if (!xml) return;
    NSString* name = _shown.count == 7 && _shown[4].length ? _shown[4] : [_base stringByAppendingPathExtension:@"xml"];
    NSString* path = [[self folder:@"xml" temporary:YES] stringByAppendingPathComponent:name];
    if (![xml writeToFile:path atomically:YES]) { [self tell:@"Not saved" message:@"The XML could not be written."]; return; }
    UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForExportingURLs:@[ [NSURL fileURLWithPath:path] ] asCopy:YES];
    p.delegate = self;
    [self presentViewController:p animated:YES completion:nil];
}

- (void)make {
    NSString* wrong = [FPEngine invoiceFormProblems:_textView.text];
    if (wrong.length) { [self tell:@"Put these right first" message:wrong]; return; }
    NSString* error = nil;
    NSData* pdf = [FPEngine invoiceMake:_doc form:_textView.text error:&error];
    if (!pdf) { [self tell:@"Not made" message:[@"The e-invoice could not be made.\n\n" stringByAppendingString:error ?: @""]]; return; }
    NSString* path = [self save:pdf];
    if (!path) { [self tell:@"Not saved" message:@"The e-invoice could not be written."]; return; }
    FPViewer* v = _viewer;
    [self.presentingViewController dismissViewControllerAnimated:YES completion:^{ [v openPath:path]; }];
}

- (NSString*)save:(NSData*)pdf {
    // among the app's documents (Files > On My iPhone > Feather PDF), under a name not taken yet
    NSString* dir = [self folder:@"E-invoices" temporary:NO];
    NSString* path = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@ (e-invoice).pdf", _base]];
    for (int i = 2; [NSFileManager.defaultManager fileExistsAtPath:path]; ++i)
        path = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"%@ (e-invoice %d).pdf", _base, i]];
    return [pdf writeToFile:path atomically:YES] ? path : nil;
}

- (NSString*)makeNow {
    if ([FPEngine invoiceFormProblems:_textView.text].length) return nil;
    NSData* pdf = [FPEngine invoiceMake:_doc form:_textView.text error:nil];
    NSString* path = pdf ? [self save:pdf] : nil;
    if (!path) return nil;
    FPViewer* v = _viewer;
    [self.presentingViewController dismissViewControllerAnimated:NO completion:^{ [v openPath:path]; }];
    return path;
}

@end
