#import "FPUaTags.h"
#import "FPViewer.h"

@implementation FPUaTagsController {
    __weak FPViewer* _viewer;
    FPDoc _doc;
    NSString* _base;
}

- (instancetype)initWithViewer:(FPViewer*)viewer {
    if ((self = [super initWithNibName:nil bundle:nil])) {
        _viewer = viewer;
        _doc = viewer.document;
        _plan = [FPEngine uaPlan:_doc];
        _result = @[];
        NSString* t = viewer.title ?: @"Document";
        if ([t hasPrefix:@"• "]) t = [t substringFromIndex:2];
        _base = t.stringByDeletingPathExtension.length ? t.stringByDeletingPathExtension : @"Document";
    }
    return self;
}

static NSString* counted(NSInteger n, NSString* one, NSString* many) { return [NSString stringWithFormat:@"%ld %@", (long)n, n == 1 ? one : many]; }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.systemBackgroundColor;
    self.title = @"Tags for accessibility";
    const BOOL ok = _plan.count == 6;
    NSMutableString* intro = [NSMutableString string];
    if (ok) {
        [intro appendString:[_plan[5] isEqualToString:@"1"] ? @"This file meets PDF/UA already. " : @"This file does not meet PDF/UA yet. "];
        [intro appendString:[_plan[4] isEqualToString:@"1"] ? @"It has tags; the plan below follows them where they match the pages, and tagging replaces them. " : @"It has no tags. "];
        [intro appendFormat:@"Screen readers read the parts below in this order, one a line. Move a line to change the order; take a line out for "
                            @"something not to be read. The word before the colon says what the part is (%@). A picture's description goes after “Figure:”.",
                            [FPEngine uaKinds]];
        const NSInteger pictures = _plan[2].integerValue, undescribed = _plan[3].integerValue;
        if (pictures)
            [intro appendFormat:@"\n\n%@, %@.", counted(pictures, @"picture", @"pictures"),
                                undescribed ? counted(undescribed, @"without a description", @"without descriptions") : @"all described"];
    }
    UILabel* headline = [[UILabel alloc] init];
    headline.numberOfLines = 0;
    headline.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    headline.adjustsFontForContentSizeCategory = YES;
    headline.text = ok && _plan[1].integerValue == 0 ? @"These pages hold no text or pictures to tag. A scanned page needs its text recognised first." : intro;
    _textView = [[UITextView alloc] init];
    _textView.font = [UIFont monospacedSystemFontOfSize:13 weight:UIFontWeightRegular];
    _textView.autocorrectionType = UITextAutocorrectionTypeNo;
    _textView.smartQuotesType = UITextSmartQuotesTypeNo;
    _textView.smartDashesType = UITextSmartDashesTypeNo;
    _textView.text = ok ? _plan[0] : @"";
    _textView.layer.borderColor = UIColor.separatorColor.CGColor;
    _textView.layer.borderWidth = 1;
    _textView.layer.cornerRadius = 6;
    for (UIView* v in @[ headline, _textView ]) { v.translatesAutoresizingMaskIntoConstraints = NO; [self.view addSubview:v]; }
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [headline.topAnchor constraintEqualToAnchor:g.topAnchor constant:12],
        [headline.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:16],
        [headline.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-16],
        [_textView.topAnchor constraintEqualToAnchor:headline.bottomAnchor constant:10],
        [_textView.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:12],
        [_textView.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-12],
        [_textView.bottomAnchor constraintEqualToAnchor:self.view.keyboardLayoutGuide.topAnchor constant:-8],
    ]];
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"Cancel" style:UIBarButtonItemStylePlain target:self action:@selector(close)];
    UIBarButtonItem* tag = [[UIBarButtonItem alloc] initWithTitle:@"Tag" style:UIBarButtonItemStyleDone target:self action:@selector(tagTapped)];
    tag.enabled = ok && _plan[1].integerValue > 0;
    self.navigationItem.rightBarButtonItem = tag;
}

- (void)close { [self.presentingViewController dismissViewControllerAnimated:YES completion:nil]; }

- (void)tell:(NSString*)title message:(NSString*)message on:(UIViewController*)vc {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [vc presentViewController:a animated:YES completion:nil];
}

- (BOOL)tag {
    _result = [FPEngine uaTag:_doc plan:_textView.text];
    if (![_result.firstObject isEqualToString:@"1"]) return NO;
    [_viewer changedDocument];
    return YES;
}

- (NSString*)reportPath {
    NSData* pdf = [FPEngine uaReport:_doc];
    if (!pdf) return nil;
    NSString* dir = [NSTemporaryDirectory() stringByAppendingPathComponent:@"reports"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    NSString* path = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"PDF-UA report - %@.pdf", _base]];
    return [pdf writeToFile:path atomically:YES] ? path : nil;
}

- (NSString*)summary {
    NSArray<NSString*>* r = _result;
    NSMutableString* m = [NSMutableString stringWithFormat:@"Tagged: %@ on %@", counted(r[2].integerValue, @"part", @"parts"), counted(r[3].integerValue, @"page", @"pages")];
    if (r[4].integerValue) [m appendFormat:@", %@ (%@ described)", counted(r[4].integerValue, @"picture", @"pictures"), r[5]];
    [m appendString:@".\n"];
    for (NSString* n in [r[1] componentsSeparatedByString:@"\n"]) if (n.length) [m appendFormat:@"• %@\n", n];
    NSString* left = [r[7] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (left.length) [m appendFormat:@"\nStill not met for PDF/UA:\n%@\n", left];
    else [m appendString:@"\nThe file now meets PDF/UA (what only a person can judge aside: listen to it once with VoiceOver).\n"];
    [m appendString:@"\nSave the document to keep the tags."];
    return m;
}

- (void)tagTapped {
    if (![self tag]) {   // a line that cannot be read: the plan stays open to put it right
        [self tell:@"Not tagged" message:_result.count > 1 ? _result[1] : @"The document could not be tagged." on:self];
        return;
    }
    NSString* report = [self reportPath], *summary = [self summary];
    FPViewer* v = _viewer;
    [self.presentingViewController dismissViewControllerAnimated:YES completion:^{
        if (report) [v openPath:report];
        [self tell:@"Tags for accessibility" message:summary on:v];
    }];
}

- (BOOL)tagNow {
    if (![self tag]) return NO;
    NSString* report = [self reportPath];
    FPViewer* v = _viewer;
    [self.presentingViewController dismissViewControllerAnimated:NO completion:^{ if (report) [v openPath:report]; }];
    return YES;
}

@end
