#import "FPReading.h"
#import "FPViewer.h"
#import "FPPagesView.h"
#include <algorithm>
#include <cmath>

// A page's start: a small "Page N" line.
static const FPBlockKind kPageStart = static_cast<FPBlockKind>(-1);

@implementation FPReadingController {
    __weak FPViewer* _viewer;
    FPDoc _doc;
    NSMutableArray<FPReadingBlock*>* _items;
    NSCache<NSString*, UIImage*>* _pictures;
    dispatch_queue_t _queue;
    int _generation;
    int _startPage;
    BOOL _jumped;
    BOOL _night;
}

- (instancetype)initWithViewer:(FPViewer*)viewer {
    if ((self = [super initWithStyle:UITableViewStylePlain])) {
        _viewer = viewer;
        _doc = viewer.document;
        _items = [NSMutableArray array];
        _pictures = [[NSCache alloc] init];
        _pictures.countLimit = 24;
        _queue = dispatch_queue_create("reading", DISPATCH_QUEUE_SERIAL);
        _startPage = std::max(0, viewer.pagesView.currentPage);
        const FPColours c = viewer.pagesView.colours;
        _night = c == FPColoursNight || c == FPColoursBlackboard || c == FPColoursBlackboardOriginal;
        const double kept = [NSUserDefaults.standardUserDefaults doubleForKey:@"readingSize"];
        _textSize = kept > 0 ? kept : 19;
        self.title = [NSString stringWithFormat:@"Page %d", _startPage + 1];
        [self load];
    }
    return self;
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    if (!_jumped) [self add:@[] last:_loaded generation:_generation];   // (read before it was on screen)
}

- (NSArray<FPReadingBlock*>*)blocks {
    return [_items filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(FPReadingBlock* b, NSDictionary*) { return b.kind != kPageStart; }]];
}

- (UIColor*)ink { return _night ? [UIColor colorWithWhite:0.91 alpha:1] : [UIColor colorWithWhite:0.13 alpha:1]; }
- (UIColor*)paper { return _night ? [UIColor colorWithWhite:0.07 alpha:1] : [UIColor colorWithRed:0.984 green:0.98 blue:0.969 alpha:1]; }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.tableView.separatorStyle = UITableViewCellSeparatorStyleNone;
    self.tableView.rowHeight = UITableViewAutomaticDimension;
    self.tableView.estimatedRowHeight = 80;
    self.tableView.backgroundColor = [self paper];
    self.tableView.contentInset = UIEdgeInsetsMake(8, 0, 40, 0);
    self.tableView.allowsSelection = NO;
    if (_night) self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone target:self action:@selector(done)];
    UIBarButtonItem* smaller = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"textformat.size.smaller"] style:UIBarButtonItemStylePlain target:self action:@selector(smaller)];
    UIBarButtonItem* larger = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"textformat.size.larger"] style:UIBarButtonItemStylePlain target:self action:@selector(larger)];
    smaller.accessibilityLabel = @"Smaller text";
    larger.accessibilityLabel = @"Larger text";
    self.navigationItem.rightBarButtonItems = @[ larger, smaller ];
}

// The pages read one after another away from the screen, shown as they come; the list opens at the current page.
- (void)load {
    FPDoc d = _doc;
    const int gen = ++_generation, pages = d ? [FPEngine pageCount:d] : 0, start = _startPage;
    __weak FPReadingController* me = self;
    dispatch_async(_queue, ^{
        const double body = [FPEngine readingBodySize:d];
        NSMutableArray* batch = [NSMutableArray array];
        for (int p = 0; p < pages; ++p) {
            FPReadingController* s = me;
            if (!s || s->_generation != gen) return;
            FPReadingBlock* mark = [[FPReadingBlock alloc] init];
            mark.kind = kPageStart; mark.page = p; mark.text = @"";
            [batch addObject:mark];
            [batch addObjectsFromArray:[FPEngine readingPage:d page:p body:body]];
            const BOOL last = p == pages - 1;
            if (last || batch.count > 60 || p == start) {
                NSArray* add = batch;
                batch = [NSMutableArray array];
                dispatch_async(dispatch_get_main_queue(), ^{ [me add:add last:last generation:gen]; });
            }
        }
        if (pages == 0) dispatch_async(dispatch_get_main_queue(), ^{ [me add:@[] last:YES generation:gen]; });
    });
}

- (void)add:(NSArray<FPReadingBlock*>*)add last:(BOOL)last generation:(int)gen {
    if (gen != _generation) return;
    [_items addObjectsFromArray:add];
    if (self.isViewLoaded) [self.tableView reloadData];
    if (!_jumped && self.isViewLoaded) {
        const NSUInteger at = [_items indexOfObjectPassingTest:^BOOL(FPReadingBlock* b, NSUInteger, BOOL*) { return b.kind == kPageStart && b.page == self->_startPage; }];
        if (at != NSNotFound) {
            _jumped = YES;
            [self.tableView scrollToRowAtIndexPath:[NSIndexPath indexPathForRow:(NSInteger)at inSection:0] atScrollPosition:UITableViewScrollPositionTop animated:NO];
        }
    }
    if (last) _loaded = YES;
}

- (int)pageShown {
    NSIndexPath* top = self.isViewLoaded ? self.tableView.indexPathsForVisibleRows.firstObject : nil;
    return top && top.row < (NSInteger)_items.count ? _items[(NSUInteger)top.row].page : _startPage;
}

- (void)scrollViewDidScroll:(UIScrollView*)s {
    if (_doc) self.title = [NSString stringWithFormat:@"Page %d of %d", self.pageShown + 1, [FPEngine pageCount:_doc]];
}

- (void)done {
    const int page = self.pageShown;
    _generation++;
    FPViewer* v = _viewer;
    [self.presentingViewController dismissViewControllerAnimated:YES completion:^{ [v.pagesView goToPage:page]; }];
}

- (void)setTextSize:(CGFloat)s {
    _textSize = std::clamp<CGFloat>(s, 12, 40);
    [NSUserDefaults.standardUserDefaults setDouble:_textSize forKey:@"readingSize"];
    if (!self.isViewLoaded) return;
    NSIndexPath* top = self.tableView.indexPathsForVisibleRows.firstObject;
    [self.tableView reloadData];
    if (top && top.row < (NSInteger)_items.count) [self.tableView scrollToRowAtIndexPath:top atScrollPosition:UITableViewScrollPositionTop animated:NO];
}
- (void)smaller { self.textSize = _textSize - 2; }
- (void)larger { self.textSize = _textSize + 2; }

// ---- the rows: text, a table, a picture, a page's start

- (NSInteger)tableView:(UITableView*)t numberOfRowsInSection:(NSInteger)s { return (NSInteger)_items.count; }

- (UITableViewCell*)tableView:(UITableView*)t cellForRowAtIndexPath:(NSIndexPath*)ip {
    FPReadingBlock* b = _items[(NSUInteger)ip.row];
    NSString* kind = b.kind == FPBlockFigure ? @"figure" : @"text";
    UITableViewCell* c = [t dequeueReusableCellWithIdentifier:kind];
    if (!c) {
        c = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:kind];
        c.backgroundColor = UIColor.clearColor;
        c.selectionStyle = UITableViewCellSelectionStyleNone;
        if (b.kind == FPBlockFigure) {
            UIImageView* iv = [[UIImageView alloc] init];
            iv.tag = 7;
            iv.contentMode = UIViewContentModeScaleAspectFit;
            iv.translatesAutoresizingMaskIntoConstraints = NO;
            [c.contentView addSubview:iv];
            NSLayoutConstraint* h = [iv.heightAnchor constraintEqualToConstant:120];
            h.priority = UILayoutPriorityDefaultHigh;
            h.identifier = @"height";
            [NSLayoutConstraint activateConstraints:@[
                [iv.leadingAnchor constraintEqualToAnchor:c.contentView.layoutMarginsGuide.leadingAnchor],
                [iv.trailingAnchor constraintEqualToAnchor:c.contentView.layoutMarginsGuide.trailingAnchor],
                [iv.topAnchor constraintEqualToAnchor:c.contentView.topAnchor constant:8],
                [iv.bottomAnchor constraintEqualToAnchor:c.contentView.bottomAnchor constant:-8], h,
            ]];
        } else {
            c.textLabel.numberOfLines = 0;
            c.textLabel.lineBreakMode = NSLineBreakByWordWrapping;
        }
    }
    if (b.kind == FPBlockFigure) [self showFigure:b in:c];
    else [self showText:b in:c];
    return c;
}

- (void)showText:(FPReadingBlock*)b in:(UITableViewCell*)c {
    UIFont* font;
    NSString* text = b.text;
    CGFloat before = 6, indent = 0;
    UIAccessibilityTraits traits = UIAccessibilityTraitStaticText;
    if (b.kind == kPageStart) {
        font = [UIFont systemFontOfSize:12];
        text = [NSString stringWithFormat:@"Page %d", b.page + 1];
        before = 18;
    } else if (b.kind == FPBlockHeading) {
        const CGFloat k = b.level == 1 ? 1.6 : b.level == 2 ? 1.35 : b.level == 3 ? 1.18 : 1.05;
        font = [UIFont boldSystemFontOfSize:_textSize * k];
        before = 16;
        traits |= UIAccessibilityTraitHeader;
    } else if (b.kind == FPBlockTable) {
        // a table: one line a row, its cells set apart
        NSMutableArray* lines = [NSMutableArray array];
        for (NSArray<NSString*>* row in b.rows) [lines addObject:[row componentsJoinedByString:@"   \u2502   "]];
        text = [lines componentsJoinedByString:@"\n"];
        font = [UIFont monospacedDigitSystemFontOfSize:_textSize * 0.85 weight:UIFontWeightRegular];
        before = 10;
    } else {
        UIFontDescriptor* serif = [[UIFont systemFontOfSize:_textSize].fontDescriptor fontDescriptorWithDesign:UIFontDescriptorSystemDesignSerif];
        font = serif ? [UIFont fontWithDescriptor:serif size:_textSize] : [UIFont systemFontOfSize:_textSize];
        if (b.bold) font = [UIFont fontWithDescriptor:[font.fontDescriptor fontDescriptorWithSymbolicTraits:UIFontDescriptorTraitBold] ?: font.fontDescriptor size:_textSize];
        if (b.kind == FPBlockBullet) { text = [@"\u2022  " stringByAppendingString:b.text]; indent = 14; before = 2; }
    }
    NSMutableParagraphStyle* ps = [[NSMutableParagraphStyle alloc] init];
    ps.lineHeightMultiple = b.kind == kPageStart ? 1 : 1.3;
    ps.paragraphSpacingBefore = before;
    ps.headIndent = indent;
    ps.firstLineHeadIndent = b.kind == FPBlockBullet ? 0 : indent;
    if (b.kind == FPBlockBullet) ps.headIndent = 24;
    UIColor* colour = b.kind == kPageStart ? UIColor.secondaryLabelColor : [self ink];
    c.textLabel.attributedText = [[NSAttributedString alloc] initWithString:text ?: @"" attributes:@{NSFontAttributeName : font, NSParagraphStyleAttributeName : ps, NSForegroundColorAttributeName : colour}];
    c.textLabel.accessibilityTraits = traits;
}

// A picture: that part of the page, drawn at the list's width (away from the screen, kept for a while).
- (void)showFigure:(FPReadingBlock*)b in:(UITableViewCell*)c {
    UIImageView* iv = [c.contentView viewWithTag:7];
    const CGFloat width = std::max<CGFloat>(40, self.tableView.bounds.size.width - c.contentView.layoutMargins.left - c.contentView.layoutMargins.right);
    const CGSize page = [FPEngine pageSize:_doc page:b.page];
    const CGPoint a = [FPEngine pageToView:_doc page:b.page size:page point:CGPointMake(CGRectGetMinX(b.box), CGRectGetMinY(b.box))];
    const CGPoint z = [FPEngine pageToView:_doc page:b.page size:page point:CGPointMake(CGRectGetMaxX(b.box), CGRectGetMaxY(b.box))];
    const CGRect shown = CGRectMake(std::min(a.x, z.x), std::min(a.y, z.y), std::fabs(z.x - a.x), std::fabs(z.y - a.y));
    if (shown.size.width < 1 || shown.size.height < 1) return;
    const CGFloat height = std::min<CGFloat>(width * shown.size.height / shown.size.width, 900);
    for (NSLayoutConstraint* k in iv.constraints) if ([k.identifier isEqualToString:@"height"]) k.constant = height;
    iv.accessibilityLabel = [NSString stringWithFormat:@"Picture on page %d", b.page + 1];
    iv.isAccessibilityElement = YES;
    NSString* key = [NSString stringWithFormat:@"%d %@ %.0f", b.page, NSStringFromCGRect(b.box), width];
    iv.accessibilityIdentifier = key;
    UIImage* have = [_pictures objectForKey:key];
    iv.image = have;
    if (have) return;
    FPDoc d = _doc;
    const CGFloat scale = UIScreen.mainScreen.scale, k = width * scale / shown.size.width;
    const CGRect part = CGRectMake(shown.origin.x * k, shown.origin.y * k, shown.size.width * k, shown.size.height * k);
    const CGSize full = CGSizeMake(page.width * k, page.height * k);
    __weak FPReadingController* me = self;
    dispatch_async(_queue, ^{
        CGImageRef img = [FPEngine render:d page:b.page part:part full:full colours:FPColoursNormal];   // pictures keep their colours
        if (!img) return;
        UIImage* ui = [UIImage imageWithCGImage:img scale:scale orientation:UIImageOrientationUp];
        CGImageRelease(img);
        dispatch_async(dispatch_get_main_queue(), ^{
            FPReadingController* s = me;
            if (!s) return;
            [s->_pictures setObject:ui forKey:key];
            if ([iv.accessibilityIdentifier isEqualToString:key]) iv.image = ui;
        });
    });
}

@end
