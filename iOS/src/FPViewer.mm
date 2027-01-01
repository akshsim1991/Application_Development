#import "FPScan.h"
#import "FPViewer.h"
#import "FPComments.h"
#import "FPReading.h"
#import "FPInvoice.h"
#import "FPUaTags.h"
#import "FPFiles.h"
#import "FPSettings.h"
#import "FPSheets.h"
#import "FPSettingsController.h"
#import <CommonCrypto/CommonDigest.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <algorithm>
#include <cmath>

/** A document open in a tab. */
@interface FPTab : NSObject
@property(nonatomic) FPDoc doc;
@property(nonatomic, strong, nullable) NSURL* url;   // where it came from (security scoped); nil: a file of the app's own
@property(nonatomic, copy) NSString* name;
@property(nonatomic, copy) NSString* localPath;      // the copy the engine reads
@property(nonatomic) int page;
@property(nonatomic) CGPoint offset;
@property(nonatomic) CGFloat zoom;
@end
@implementation FPTab
@end

// The findings of "Find sensitive information", each to tick or untick, then marked for redaction.
@interface FPChoiceList : UITableViewController
- (instancetype)initWithTitle:(NSString*)title rows:(NSArray<NSString*>*)rows details:(NSArray<NSString*>*)details action:(NSString*)action
                         done:(void (^)(NSIndexSet* chosen))done;
@end

@implementation FPChoiceList {
    NSArray<NSString*>* _rows;
    NSArray<NSString*>* _details;
    NSMutableIndexSet* _chosen;
    void (^_done)(NSIndexSet*);
}

- (instancetype)initWithTitle:(NSString*)title rows:(NSArray<NSString*>*)rows details:(NSArray<NSString*>*)details action:(NSString*)action
                         done:(void (^)(NSIndexSet*))done {
    if ((self = [super initWithStyle:UITableViewStyleInsetGrouped])) {
        self.title = title;
        _rows = rows; _details = details; _done = [done copy];
        _chosen = [NSMutableIndexSet indexSetWithIndexesInRange:NSMakeRange(0, rows.count)];
        self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemCancel target:self action:@selector(cancel)];
        self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:action style:UIBarButtonItemStyleDone target:self action:@selector(finish)];
    }
    return self;
}
- (void)cancel { [self dismissViewControllerAnimated:YES completion:nil]; }
- (void)finish {
    NSIndexSet* chosen = [_chosen copy];
    void (^done)(NSIndexSet*) = _done;
    [self dismissViewControllerAnimated:YES completion:^{ if (chosen.count) done(chosen); }];
}
- (NSInteger)tableView:(UITableView*)t numberOfRowsInSection:(NSInteger)s { return _rows.count; }
- (NSString*)tableView:(UITableView*)t titleForFooterInSection:(NSInteger)s {
    return @"The ticked ones are marked in dark boxes; Redact removes what is under the marks for good (those pages become pictures).";
}
- (UITableViewCell*)tableView:(UITableView*)t cellForRowAtIndexPath:(NSIndexPath*)ip {
    UITableViewCell* c = [t dequeueReusableCellWithIdentifier:@"row"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"row"];
    c.textLabel.text = _rows[ip.row];
    c.textLabel.numberOfLines = 2;
    c.detailTextLabel.text = _details[ip.row];
    c.detailTextLabel.textColor = UIColor.secondaryLabelColor;
    c.accessoryType = [_chosen containsIndex:ip.row] ? UITableViewCellAccessoryCheckmark : UITableViewCellAccessoryNone;
    return c;
}
- (void)tableView:(UITableView*)t didSelectRowAtIndexPath:(NSIndexPath*)ip {
    if ([_chosen containsIndex:ip.row]) [_chosen removeIndex:ip.row]; else [_chosen addIndex:ip.row];
    [t reloadRowsAtIndexPaths:@[ip] withRowAnimation:UITableViewRowAnimationNone];
    [t deselectRowAtIndexPath:ip animated:YES];
    self.navigationItem.rightBarButtonItem.enabled = _chosen.count > 0;
}
@end

@interface FPViewer () <FPPagesDelegate, UISearchBarDelegate, UITableViewDataSource, UITableViewDelegate, UIDocumentPickerDelegate>
@end

@implementation FPViewer {
    NSMutableArray<FPTab*>* _tabs;
    NSInteger _current;
    FPPagesView* _pages;
    UIStackView* _column;
    UIScrollView* _tabScroll;
    UIStackView* _tabStack;
    UIView* _searchRow;
    UISearchBar* _search;
    UILabel* _searchCount;
    UIScrollView* _toolScroll;
    NSMutableDictionary<NSNumber*, UIButton*>* _toolButtons;
    UILabel* _pageLabel;
    UIActivityIndicatorView* _busy;
    // sidebar
    UIView* _sidebar;
    UISegmentedControl* _sideTabs;
    UITableView* _thumbList;
    UITableView* _markList;
    NSArray<FPBookmark*>* _marks;
    NSCache<NSNumber*, UIImage*>* _thumbs;
    NSMutableSet<NSNumber*>* _thumbAsked;
    NSInteger _thumbsDrawn;
    dispatch_queue_t _thumbQueue;
    FPDoc _thumbDoc;
    NSArray<FPMatch*>* _matches;
    NSInteger _matchIndex;
    BOOL _fullScreen;
    BOOL _opening;
    NSMutableArray<NSURL*>* _waiting;
    NSInteger _working;   // background jobs going on (the busy circle)
}

- (instancetype)init {
    if ((self = [super init])) {
        _tabs = [NSMutableArray array];
        _current = -1;
        _toolButtons = [NSMutableDictionary dictionary];
        _thumbs = [NSCache new];
        _thumbs.countLimit = 80;
        _thumbAsked = [NSMutableSet set];
        _thumbQueue = dispatch_queue_create("thumbnails", DISPATCH_QUEUE_SERIAL);
        _waiting = [NSMutableArray array];
        _matches = @[];
    }
    return self;
}

- (FPDoc)document { return _current >= 0 ? _tabs[_current].doc : nullptr; }
- (NSInteger)tabCount { return _tabs.count; }
- (NSInteger)currentTab { return _current; }
- (FPPagesView*)pagesView { return _pages; }
- (UIView*)tabBarView { return _tabScroll; }
- (UIView*)toolsView { return _toolScroll; }
- (UIView*)sidebarView { return _sidebar; }
- (BOOL)fullScreen { return _fullScreen; }
- (NSInteger)thumbnailsDrawn { return _thumbsDrawn; }

// ---------------------------------------------------------------------------------------------------------------
// The screen

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithDynamicProvider:^UIColor*(UITraitCollection* t) {
        return t.userInterfaceStyle == UIUserInterfaceStyleDark ? [UIColor colorWithWhite:0.05 alpha:1] : [UIColor colorWithRed:0.81 green:0.85 blue:0.86 alpha:1];
    }];
    self.navigationItem.hidesBackButton = YES;
    self.navigationItem.largeTitleDisplayMode = UINavigationItemLargeTitleDisplayModeNever;   // (the start screen's large title stays there)
    UIBarButtonItem* home = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"house"] style:UIBarButtonItemStylePlain target:self action:@selector(leave)];
    home.accessibilityLabel = @"Recent documents";
    UIBarButtonItem* side = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"sidebar.left"] style:UIBarButtonItemStylePlain target:self action:@selector(toggleSidebar)];
    side.accessibilityLabel = @"Pages and bookmarks";
    self.navigationItem.leftBarButtonItems = @[home, side];

    _column = [[UIStackView alloc] init];
    _column.axis = UILayoutConstraintAxisVertical;
    _column.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_column];
    [NSLayoutConstraint activateConstraints:@[
        [_column.topAnchor constraintEqualToAnchor:self.view.safeAreaLayoutGuide.topAnchor],
        [_column.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
        [_column.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
        [_column.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
    ]];

    // the tabs: one for each open document
    _tabScroll = [[UIScrollView alloc] init];
    _tabScroll.showsHorizontalScrollIndicator = NO;
    _tabScroll.backgroundColor = FPSettings.barColour;
    _tabStack = [[UIStackView alloc] init];
    _tabStack.axis = UILayoutConstraintAxisHorizontal;
    _tabStack.spacing = 4;
    _tabStack.translatesAutoresizingMaskIntoConstraints = NO;
    [_tabScroll addSubview:_tabStack];
    [NSLayoutConstraint activateConstraints:@[
        [_tabStack.leadingAnchor constraintEqualToAnchor:_tabScroll.contentLayoutGuide.leadingAnchor constant:6],
        [_tabStack.trailingAnchor constraintEqualToAnchor:_tabScroll.contentLayoutGuide.trailingAnchor constant:-6],
        [_tabStack.topAnchor constraintEqualToAnchor:_tabScroll.contentLayoutGuide.topAnchor constant:4],
        [_tabStack.bottomAnchor constraintEqualToAnchor:_tabScroll.contentLayoutGuide.bottomAnchor],
        [_tabStack.heightAnchor constraintEqualToAnchor:_tabScroll.frameLayoutGuide.heightAnchor constant:-4],
        [_tabScroll.heightAnchor constraintEqualToConstant:42],
    ]];
    [_column addArrangedSubview:_tabScroll];

    // finding
    _searchRow = [[UIView alloc] init];
    _search = [[UISearchBar alloc] init];
    _search.placeholder = @"Find in document";
    _search.delegate = self;
    _search.searchBarStyle = UISearchBarStyleMinimal;
    _searchCount = [[UILabel alloc] init];
    _searchCount.font = [UIFont monospacedDigitSystemFontOfSize:14 weight:UIFontWeightRegular];
    UIButton* prev = [UIButton systemButtonWithImage:[UIImage systemImageNamed:@"chevron.up"] target:self action:@selector(previousMatch)];
    UIButton* next = [UIButton systemButtonWithImage:[UIImage systemImageNamed:@"chevron.down"] target:self action:@selector(nextMatch)];
    UIButton* done = [UIButton systemButtonWithImage:[UIImage systemImageNamed:@"xmark"] target:self action:@selector(closeSearch)];
    UIStackView* sr = [[UIStackView alloc] initWithArrangedSubviews:@[_search, _searchCount, prev, next, done]];
    sr.spacing = 6;
    sr.alignment = UIStackViewAlignmentCenter;
    sr.translatesAutoresizingMaskIntoConstraints = NO;
    [_searchRow addSubview:sr];
    [NSLayoutConstraint activateConstraints:@[
        [sr.leadingAnchor constraintEqualToAnchor:_searchRow.leadingAnchor constant:4], [sr.trailingAnchor constraintEqualToAnchor:_searchRow.trailingAnchor constant:-8],
        [sr.topAnchor constraintEqualToAnchor:_searchRow.topAnchor], [sr.bottomAnchor constraintEqualToAnchor:_searchRow.bottomAnchor],
        [_searchRow.heightAnchor constraintEqualToConstant:52],
    ]];
    _searchRow.backgroundColor = UIColor.secondarySystemBackgroundColor;
    _searchRow.hidden = YES;
    [_column addArrangedSubview:_searchRow];

    // the pages, with the page number, the sidebar and a spinner over them
    UIView* middle = [[UIView alloc] init];
    _pages = [[FPPagesView alloc] initWithFrame:CGRectZero];
    _pages.delegate = self;
    _pages.translatesAutoresizingMaskIntoConstraints = NO;
    [middle addSubview:_pages];
    _pageLabel = [[UILabel alloc] init];
    _pageLabel.textColor = UIColor.whiteColor;
    _pageLabel.font = [UIFont monospacedDigitSystemFontOfSize:13 weight:UIFontWeightMedium];
    _pageLabel.backgroundColor = [UIColor colorWithWhite:0 alpha:0.6];
    _pageLabel.layer.cornerRadius = 11;
    _pageLabel.clipsToBounds = YES;
    _pageLabel.textAlignment = NSTextAlignmentCenter;
    _pageLabel.userInteractionEnabled = YES;
    [_pageLabel addGestureRecognizer:[[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(askPage)]];
    _pageLabel.translatesAutoresizingMaskIntoConstraints = NO;
    [middle addSubview:_pageLabel];
    _busy = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleLarge];
    _busy.hidesWhenStopped = YES;
    _busy.translatesAutoresizingMaskIntoConstraints = NO;
    [middle addSubview:_busy];
    [self buildSidebarIn:middle];
    [NSLayoutConstraint activateConstraints:@[
        [_pages.topAnchor constraintEqualToAnchor:middle.topAnchor], [_pages.bottomAnchor constraintEqualToAnchor:middle.bottomAnchor],
        [_pages.leadingAnchor constraintEqualToAnchor:middle.leadingAnchor], [_pages.trailingAnchor constraintEqualToAnchor:middle.trailingAnchor],
        [_pageLabel.trailingAnchor constraintEqualToAnchor:middle.safeAreaLayoutGuide.trailingAnchor constant:-12],
        [_pageLabel.bottomAnchor constraintEqualToAnchor:middle.bottomAnchor constant:-12],
        [_pageLabel.heightAnchor constraintEqualToConstant:24], [_pageLabel.widthAnchor constraintGreaterThanOrEqualToConstant:64],
        [_busy.centerXAnchor constraintEqualToAnchor:middle.centerXAnchor], [_busy.centerYAnchor constraintEqualToAnchor:middle.centerYAnchor],
    ]];
    [_column addArrangedSubview:middle];

    // the tools
    _toolScroll = [[UIScrollView alloc] init];
    _toolScroll.showsHorizontalScrollIndicator = NO;
    _toolScroll.backgroundColor = UIColor.systemBackgroundColor;
    UIStackView* tools = [[UIStackView alloc] init];
    tools.spacing = 4;
    tools.translatesAutoresizingMaskIntoConstraints = NO;
    [_toolScroll addSubview:tools];
    NSArray* names = @[@"Read", @"Edit text", @"Add text", @"Highlight", @"Draw", @"Note", @"Erase", @"Blur"];   // (as FPTool)
    for (NSInteger i = 0; i < (NSInteger)names.count; ++i) {
        UIButton* b = [UIButton buttonWithType:UIButtonTypeSystem];
        [b setTitle:names[i] forState:UIControlStateNormal];
        b.titleLabel.font = [UIFont systemFontOfSize:16];
        b.contentEdgeInsets = UIEdgeInsetsMake(8, 12, 8, 12);
        b.tag = i;
        [b addTarget:self action:@selector(toolPressed:) forControlEvents:UIControlEventTouchUpInside];
        if (i == FPToolDraw) [b addGestureRecognizer:[[UILongPressGestureRecognizer alloc] initWithTarget:self action:@selector(choosePen:)]];
        _toolButtons[@(i)] = b;
        [tools addArrangedSubview:b];
    }
    [NSLayoutConstraint activateConstraints:@[
        [tools.leadingAnchor constraintEqualToAnchor:_toolScroll.contentLayoutGuide.leadingAnchor constant:6],
        [tools.trailingAnchor constraintEqualToAnchor:_toolScroll.contentLayoutGuide.trailingAnchor constant:-6],
        [tools.topAnchor constraintEqualToAnchor:_toolScroll.contentLayoutGuide.topAnchor],
        [tools.heightAnchor constraintEqualToConstant:48],
        [_toolScroll.heightAnchor constraintEqualToAnchor:tools.heightAnchor],
    ]];
    UIView* toolBox = [[UIView alloc] init];   // the tools, clear of the home indicator
    toolBox.backgroundColor = UIColor.systemBackgroundColor;
    _toolScroll.translatesAutoresizingMaskIntoConstraints = NO;
    [toolBox addSubview:_toolScroll];
    [NSLayoutConstraint activateConstraints:@[
        [_toolScroll.topAnchor constraintEqualToAnchor:toolBox.topAnchor],
        [_toolScroll.leadingAnchor constraintEqualToAnchor:toolBox.safeAreaLayoutGuide.leadingAnchor],
        [_toolScroll.trailingAnchor constraintEqualToAnchor:toolBox.safeAreaLayoutGuide.trailingAnchor],
        [_toolScroll.bottomAnchor constraintEqualToAnchor:toolBox.safeAreaLayoutGuide.bottomAnchor],
    ]];
    [_column addArrangedSubview:toolBox];
    [self chooseTool:FPToolRead];
    [self applySettings];
    [self updateMenus];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [self applySettings];
    self.navigationController.interactivePopGestureRecognizer.enabled = NO;   // (a swipe on the page moves the page)
}

- (void)viewWillDisappear:(BOOL)animated {
    [super viewWillDisappear:animated];
    self.navigationController.interactivePopGestureRecognizer.enabled = YES;
    UIApplication.sharedApplication.idleTimerDisabled = NO;
    [self keepPages];
}

- (void)applySettings {
    _pages.colours = FPSettings.pageColours;
    _pages.penColor = FPSettings.drawColour;
    _pages.penWidth = FPSettings.lineWidth;
    UIApplication.sharedApplication.idleTimerDisabled = FPSettings.keepScreenOn;
}

- (BOOL)prefersStatusBarHidden { return _fullScreen; }
- (BOOL)prefersHomeIndicatorAutoHidden { return _fullScreen; }

- (void)toolPressed:(UIButton*)b { [self chooseTool:(FPTool)b.tag]; }

- (void)chooseTool:(FPTool)t {
    if (t == FPToolDraw && _pages.tool == FPToolDraw) { [self choosePen:nil]; return; }
    _pages.tool = t;
    for (NSNumber* k in _toolButtons) {
        UIButton* b = _toolButtons[k];
        const BOOL on = k.integerValue == t;
        [b setTitleColor:on ? [UIColor colorWithRed:0.78 green:0.16 blue:0.16 alpha:1] : UIColor.labelColor forState:UIControlStateNormal];
        b.titleLabel.font = on ? [UIFont boldSystemFontOfSize:16] : [UIFont systemFontOfSize:16];
    }
}

- (void)choosePen:(UILongPressGestureRecognizer*)g {
    if (g && g.state != UIGestureRecognizerStateBegan) return;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Pen" message:nil preferredStyle:UIAlertControllerStyleActionSheet];
    NSArray* colours = FPSettings.colourNames;
    for (NSInteger i = 0; i < (NSInteger)colours.count; ++i)
        [a addAction:[UIAlertAction actionWithTitle:[@"Colour: " stringByAppendingString:colours[i]] style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
            FPSettings.drawIndex = i; [self applySettings]; [self chooseTool:FPToolDraw]; }]];
    NSArray* widths = FPSettings.widthNames;
    for (NSInteger i = 0; i < (NSInteger)widths.count; ++i)
        [a addAction:[UIAlertAction actionWithTitle:[@"Width: " stringByAppendingString:widths[i]] style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
            FPSettings.widthIndex = i; [self applySettings]; [self chooseTool:FPToolDraw]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [self present:a from:_toolButtons[@(FPToolDraw)]];
}

/** An alert or sheet, anchored on an iPad (where action sheets are popovers). */
- (void)present:(UIViewController*)vc from:(nullable UIView*)anchor {
    if (UIPopoverPresentationController* p = vc.popoverPresentationController) {
        p.sourceView = anchor ?: self.view;
        p.sourceRect = anchor ? anchor.bounds : CGRectMake(self.view.bounds.size.width / 2, self.view.bounds.size.height / 2, 1, 1);
    }
    [self presentViewController:vc animated:YES completion:nil];
}

- (void)tell:(NSString*)title message:(nullable NSString*)message {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

// ---------------------------------------------------------------------------------------------------------------
// Menus

// Comments and review (FPComments.mm): the comments with their replies, filtered; reply, resolve, a review status.
- (FPReadingController*)showReading {
    if (!self.document) return nil;
    FPReadingController* r = [[FPReadingController alloc] initWithViewer:self];
    UINavigationController* nav = [[UINavigationController alloc] initWithRootViewController:r];
    nav.modalPresentationStyle = UIModalPresentationFullScreen;
    [self presentViewController:nav animated:YES completion:nil];
    return r;
}

- (FPInvoiceController*)showInvoice {
    if (!self.document) return nil;
    FPInvoiceController* c = [[FPInvoiceController alloc] initWithViewer:self];
    UINavigationController* nav = [[UINavigationController alloc] initWithRootViewController:c];
    nav.modalPresentationStyle = UIModalPresentationPageSheet;
    [self presentViewController:nav animated:YES completion:nil];
    return c;
}

- (FPUaTagsController*)showUaTags {
    if (!self.document) return nil;
    FPUaTagsController* c = [[FPUaTagsController alloc] initWithViewer:self];
    UINavigationController* nav = [[UINavigationController alloc] initWithRootViewController:c];
    nav.modalPresentationStyle = UIModalPresentationPageSheet;
    [self presentViewController:nav animated:YES completion:nil];
    return c;
}

- (FPCommentsController*)showComments {
    FPDoc d = self.document;
    if (!d) return nil;
    int total = 0;
    [FPEngine comments:d filter:[[FPCommentFilter alloc] init] authors:nil kinds:nil total:&total];
    if (total == 0) {
        [self tell:@"Comments" message:@"This document has no comments yet. Add a note or a highlight first."];
        return nil;
    }
    FPCommentsController* c = [[FPCommentsController alloc] initWithViewer:self];
    UINavigationController* nav = [[UINavigationController alloc] initWithRootViewController:c];
    nav.modalPresentationStyle = UIModalPresentationPageSheet;
    [self presentViewController:nav animated:YES completion:nil];
    return c;
}

- (void)updateMenus {
    FPDoc d = self.document;
    FPTab* t = _current >= 0 ? _tabs[_current] : nil;
    self.title = t ? ([FPEngine isModified:d] ? [@"• " stringByAppendingString:t.name] : t.name) : @"Feather PDF";
    __weak FPViewer* me = self;
    UIAction* (^act)(NSString*, NSString*, void (^)(void)) = ^UIAction*(NSString* title, NSString* icon, void (^run)(void)) {
        UIAction* a = [UIAction actionWithTitle:title image:icon ? [UIImage systemImageNamed:icon] : nil identifier:nil handler:^(UIAction*) { run(); }];
        if (!d && ![title isEqualToString:@"Open another PDF…"] && ![title isEqualToString:@"Settings"] && ![title isEqualToString:@"Scan with the camera…"])
            a.attributes = UIMenuElementAttributesDisabled;
        return a;
    };
    NSMutableArray* colours = [NSMutableArray array];
    NSArray* names = @[@"Normal", @"Night (soft)", @"Dimmed (warm)", @"Blackboard (all inverted)", @"Blackboard (pictures as they are)"];
    for (NSInteger i = 0; i < (NSInteger)names.count; ++i) {
        UIAction* a = [UIAction actionWithTitle:names[i] image:nil identifier:nil handler:^(UIAction*) {
            FPSettings.pageColours = (FPColours)i; [me applySettings]; [me updateMenus]; }];
        if (FPSettings.pageColours == i) a.state = UIMenuElementStateOn;
        [colours addObject:a];
    }
    NSMutableArray* exports = [NSMutableArray array];
    NSArray* exportNames = @[@"PowerPoint slides (.pptx)", @"Word document (.docx)", @"Excel, the tables (.xlsx)", @"Text (.txt)", @"Markdown (.md)",
                             @"Pictures of the pages (PNG)", @"Pictures of the pages (JPEG)"];
    const FPExport exportKinds[] = {FPExportPowerPoint, FPExportWord, FPExportExcel, FPExportText, FPExportMarkdown, FPExportPNG, FPExportJPEG};
    NSArray* exportExts = @[@"pptx", @"docx", @"xlsx", @"txt", @"md", @"png", @"jpg"];
    for (NSUInteger i = 0; i < exportNames.count; ++i) {
        const FPExport k = exportKinds[i];
        NSString* ext = exportExts[i];
        [exports addObject:act(exportNames[i], nil, ^{ [me exportAs:k ext:ext then:nil]; })];
    }
    UIAction* redact = act(@"Redact the marked areas…", @"rectangle.fill", ^{ [me applyRedactionsAsking:YES]; });
    if (!d || [FPEngine redactionMarks:d].count == 0) redact.attributes = UIMenuElementAttributesDisabled;
    UIMenu* menu = [UIMenu menuWithTitle:@"" children:@[
        [UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:@[
            act(@"Save", @"square.and.arrow.down", ^{ [me save:nil]; }),
            act(@"Save a copy…", @"doc.on.doc", ^{ [me saveCopy]; }),
            act(@"Share…", @"square.and.arrow.up", ^{ [me share]; }),
            act(@"Print, booklet, poster…", @"printer", ^{ [me showPrintChoices]; }),
            [UIMenu menuWithTitle:@"Export as" image:[UIImage systemImageNamed:@"square.and.arrow.up.on.square"] identifier:nil options:0 children:exports],
        ]],
        [UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:@[
            act(@"Reading mode", @"text.justify.left", ^{ [me showReading]; }),
            act(@"Comments…", @"text.bubble", ^{ [me showComments]; }),
            act(@"E-invoice (ZUGFeRD / Factur-X)…", @"doc.text.magnifyingglass", ^{ [me showInvoice]; }),
            act(@"Accessibility tags (PDF/UA)…", @"accessibility", ^{ [me showUaTags]; }),
            act(@"Find and blur out…", @"eye.slash", ^{ [me findAndBlur]; }),
            act(@"Find sensitive information…", @"person.text.rectangle", ^{ [me findSensitive]; }),
            redact,
        ]],
        [UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:@[
            act(@"Redo", @"arrow.uturn.forward", ^{ [me redo]; }),
            act(@"Go to page…", @"arrow.right.doc.on.clipboard", ^{ [me askPage]; }),
            act(@"Pages", @"square.grid.2x2", ^{ [me setSidebar:YES]; [me showSidebarPage:0]; }),
            act(@"Bookmarks", @"bookmark", ^{ [me setSidebar:YES]; [me showSidebarPage:1]; }),
            [UIMenu menuWithTitle:@"Page colours" image:[UIImage systemImageNamed:@"circle.lefthalf.filled"] identifier:nil options:0 children:colours],
        ]],
        [UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:@[
            act(@"Turn this page", @"rotate.right", ^{ [me turnPage]; }),
            act(@"Delete this page…", @"trash", ^{ [me deletePage]; }),
        ]],
        [UIMenu menuWithTitle:@"" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:@[
            act(@"Open another PDF…", @"plus.rectangle.on.rectangle", ^{ [me pickDocument]; }),
            act(@"Scan with the camera…", @"doc.viewfinder", ^{ [me scanWithCamera]; }),
            act(@"Rename File\u2026", @"pencil", ^{ [me renameTab:me.currentTab]; }),
            act(@"Close this tab", @"xmark.rectangle", ^{ [me closeTab:me.currentTab]; }),
            act(@"Settings", @"gear", ^{ [me showSettings]; }),
        ]],
    ]];
    UIBarButtonItem* more = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"ellipsis.circle"] menu:menu];
    more.accessibilityLabel = @"More";
    UIBarButtonItem* undo = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"arrow.uturn.backward"] style:UIBarButtonItemStylePlain target:self action:@selector(undo)];
    undo.enabled = d && [FPEngine canUndo:d];
    undo.accessibilityLabel = @"Undo";
    UIBarButtonItem* find = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"magnifyingglass"] style:UIBarButtonItemStylePlain target:self action:@selector(openSearch)];
    find.enabled = d != nullptr;
    find.accessibilityLabel = @"Find";
    self.navigationItem.rightBarButtonItems = @[more, undo, find];
    [self refreshTabs];
}

- (void)showSettings {
    UINavigationController* n = [[UINavigationController alloc] initWithRootViewController:[FPSettingsController new]];
    [self presentViewController:n animated:YES completion:nil];
}

// ---------------------------------------------------------------------------------------------------------------
// Opening

- (void)openURL:(NSURL*)url {
    if (_opening) { [_waiting addObject:url]; return; }   // one at a time (several chosen at once)
    for (NSUInteger i = 0; i < _tabs.count; ++i)
        if (_tabs[i].url && [_tabs[i].url.URLByStandardizingPath isEqual:url.URLByStandardizingPath]) { [self switchToTab:i]; [self openNext]; return; }
    _opening = YES;
    [_busy startAnimating];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString* name = url.lastPathComponent ?: @"Document.pdf";
        NSString* copy = nil;
        NSString* failure = nil;
        const BOOL scoped = [url startAccessingSecurityScopedResource];
        // the bookmark that opens it again from Recent: made while the permission to read it is in force (one made
        // after stopAccessing... cannot reach the file later: "not there any more")
        NSData* mark = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil];
        __block NSData* data = nil;
        NSError* err = nil;
        [[NSFileCoordinator new] coordinateReadingItemAtURL:url options:NSFileCoordinatorReadingWithoutChanges error:&err byAccessor:^(NSURL* u) {
            data = [NSData dataWithContentsOfURL:u];
        }];
        if (scoped) [url stopAccessingSecurityScopedResource];
        if (data.length) {
            copy = [self cachePathFor:url.absoluteString];
            if (![data writeToFile:copy atomically:YES]) failure = @"The copy could not be written.";
        } else failure = err.localizedDescription ?: @"Feather PDF may not read it.";
        dispatch_async(dispatch_get_main_queue(), ^{
            [self->_busy stopAnimating];
            if (failure) {
                [self tell:@"The document could not be read" message:[failure stringByAppendingString:@"\n\nOpen it again from Files."]];
                [self openNext];
                return;
            }
            [self openCopy:copy url:url name:name password:@"" mark:mark];
        });
    });
}

- (void)openPath:(NSString*)path {
    [self openCopy:path url:nil name:path.lastPathComponent password:@"" mark:nil];
}

- (void)openKeptCopy:(NSString*)path name:(NSString*)name page:(int)page {
    [self openCopy:path url:nil name:name password:@"" mark:nil];
    if (page > 0 && _current >= 0) [_pages goToPage:page];
}

- (NSString*)cachePathFor:(NSString*)key {
    // in Caches (kept between launches, unless iOS needs the room): Recent opens it when the original is gone
    NSString* dir = [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"open"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    unsigned char h[CC_SHA256_DIGEST_LENGTH];
    NSData* k = [key dataUsingEncoding:NSUTF8StringEncoding];
    CC_SHA256(k.bytes, (CC_LONG)k.length, h);
    NSMutableString* s = [NSMutableString string];
    for (int i = 0; i < 8; ++i) [s appendFormat:@"%02x", h[i]];
    return [dir stringByAppendingPathComponent:[s stringByAppendingString:@".pdf"]];
}

- (void)openCopy:(NSString*)path url:(nullable NSURL*)url name:(NSString*)name password:(NSString*)password mark:(nullable NSData*)mark {
    int result = 0;
    FPDoc d = [FPEngine open:path password:password result:&result];
    if (!d) {
        if (result == 4 || result == 5) { [self askPasswordFor:path url:url name:name wrong:result == 5 mark:mark]; return; }
        [self tell:@"Feather PDF" message:[FPEngine describe:result name:name]];
        [self openNext];
        return;
    }
    [self keepPages];
    FPTab* t = [FPTab new];
    t.doc = d; t.url = url; t.name = name; t.localPath = path; t.zoom = 1;
    t.page = (url && FPSettings.restorePositions) ? [FPRecent pageForURL:url] : 0;
    if (url) [FPRecent add:url name:name bookmark:mark copy:path.lastPathComponent];
    [_tabs addObject:t];
    _current = _tabs.count - 1;
    [self closeSearch];
    [_pages setDocument:d page:t.page];
    [self sidebarDocumentChanged];
    [self updateMenus];
    if (self.opened) self.opened();
    [self openNext];
}

- (void)openNext {
    _opening = NO;
    if (_waiting.count) { NSURL* u = _waiting.firstObject; [_waiting removeObjectAtIndex:0]; [self openURL:u]; }
}

- (void)askPasswordFor:(NSString*)path url:(nullable NSURL*)url name:(NSString*)name wrong:(BOOL)wrong mark:(nullable NSData*)mark {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:wrong ? @"Wrong password" : @"This document is protected"
                                                               message:wrong ? @"Try again." : @"Type its password to open it." preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) { f.secureTextEntry = YES; f.placeholder = @"Password"; }];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) {
        [self openNext];
        if (self->_tabs.count == 0) [self.navigationController popViewControllerAnimated:YES];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Open" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self openCopy:path url:url name:name password:a.textFields.firstObject.text ?: @"" mark:mark];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)pickDocument {
    UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypePDF] asCopy:NO];
    p.allowsMultipleSelection = YES;
    p.delegate = self;
    [self presentViewController:p animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController*)c didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    if (c.documentPickerMode == UIDocumentPickerModeExportToService) { [self tell:@"Saved" message:nil]; return; }
    for (NSURL* u in urls) [self openURL:u];
}

// ---------------------------------------------------------------------------------------------------------------
// Tabs

/** The shown tab's place kept in it (before another is shown). */
- (void)keepPages {
    if (_current < 0 || _current >= (NSInteger)_tabs.count) return;
    FPTab* t = _tabs[_current];
    t.page = _pages.currentPage;
    t.offset = _pages.viewState;
    t.zoom = _pages.zoom;
    if (t.url) [FPRecent setPage:t.page forURL:t.url];
}

- (void)switchToTab:(NSInteger)i {
    if (i < 0 || i >= (NSInteger)_tabs.count || i == _current) return;
    [self keepPages];
    _current = i;
    FPTab* t = _tabs[i];
    [self closeSearch];
    [_pages setDocument:t.doc page:t.page];
    _pages.redactions = [FPEngine redactionMarks:t.doc];
    if (t.zoom > 1.001) {
        const CGPoint off = t.offset; const CGFloat z = t.zoom;
        dispatch_async(dispatch_get_main_queue(), ^{ [self->_pages restoreViewState:off zoom:z]; });
    }
    [self sidebarDocumentChanged];
    [self updateMenus];
}

- (void)closeTab:(NSInteger)i {
    if (i < 0 || i >= (NSInteger)_tabs.count) return;
    FPTab* t = _tabs[i];
    if ([FPEngine isModified:t.doc] && !self.opened) {
        if (i != _current) [self switchToTab:i];
        UIAlertController* a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Save the changes to %@?", t.name] message:nil preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"Save" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
            [self save:^{ [self dropTab:[self->_tabs indexOfObject:t]]; }]; }]];
        [a addAction:[UIAlertAction actionWithTitle:@"Don’t save" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
            [self dropTab:[self->_tabs indexOfObject:t]]; }]];
        [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
        [self presentViewController:a animated:YES completion:nil];
        return;
    }
    [self dropTab:i];
}

- (void)dropTab:(NSInteger)i {
    if (i < 0 || i >= (NSInteger)_tabs.count) return;
    if (i == _current) [self keepPages];
    FPTab* t = _tabs[i];
    [_tabs removeObjectAtIndex:i];
    [FPEngine close:t.doc];
    if (_tabs.count == 0) {
        _current = -1;
        [_pages setDocument:nullptr page:0];
        [self sidebarDocumentChanged];
        [self updateMenus];
        [self.navigationController popViewControllerAnimated:YES];
        return;
    }
    const NSInteger next = i < _current ? _current - 1 : MIN(i, (NSInteger)_tabs.count - 1);
    _current = -1;   // (the closed tab's place is not kept)
    FPTab* n = _tabs[next];
    _current = next;
    [self closeSearch];
    [_pages setDocument:n.doc page:n.page];
    [self sidebarDocumentChanged];
    [self updateMenus];
}

/** The tab strip: each document's name (a dot while it has unsaved changes), × to close it, and + to open another.
 *  A long press on a name shows what can be done with the tab (as the desktop apps' right-click): rename its file, close it. */
- (void)refreshTabs {
    for (UIView* v in _tabStack.arrangedSubviews) { [_tabStack removeArrangedSubview:v]; [v removeFromSuperview]; }
    for (NSUInteger i = 0; i < _tabs.count; ++i) {
        FPTab* t = _tabs[i];
        const BOOL on = (NSInteger)i == _current;
        UIView* cell = [[UIView alloc] init];
        cell.backgroundColor = on ? UIColor.systemBackgroundColor : UIColor.clearColor;
        cell.layer.cornerRadius = 8;
        cell.layer.maskedCorners = kCALayerMinXMinYCorner | kCALayerMaxXMinYCorner;
        UIButton* title = [UIButton buttonWithType:UIButtonTypeSystem];
        [title setTitle:[([FPEngine isModified:t.doc] ? @"• " : @"") stringByAppendingString:t.name] forState:UIControlStateNormal];
        title.titleLabel.lineBreakMode = NSLineBreakByTruncatingMiddle;
        title.titleLabel.font = on ? [UIFont boldSystemFontOfSize:14] : [UIFont systemFontOfSize:14];
        [title setTitleColor:on ? UIColor.labelColor : UIColor.whiteColor forState:UIControlStateNormal];
        title.tag = (NSInteger)i;
        [title addTarget:self action:@selector(tabPressed:) forControlEvents:UIControlEventTouchUpInside];
        title.accessibilityLabel = [NSString stringWithFormat:@"Tab %lu: %@", (unsigned long)i + 1, t.name];
        __weak FPViewer* me = self;
        const NSInteger index = (NSInteger)i;
        title.menu = [UIMenu menuWithTitle:t.name children:@[
            [UIAction actionWithTitle:@"Rename File\u2026" image:[UIImage systemImageNamed:@"pencil"] identifier:nil handler:^(UIAction*) { [me renameTab:index]; }],
            [UIAction actionWithTitle:@"Close Tab" image:[UIImage systemImageNamed:@"xmark"] identifier:nil handler:^(UIAction*) { [me closeTab:index]; }],
        ]];
        title.showsMenuAsPrimaryAction = NO;   // a tap shows the tab; a long press, the menu
        UIButton* close = [UIButton buttonWithType:UIButtonTypeSystem];
        [close setImage:[UIImage systemImageNamed:@"xmark" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:11 weight:UIImageSymbolWeightBold]] forState:UIControlStateNormal];
        close.tintColor = on ? UIColor.labelColor : UIColor.whiteColor;
        close.tag = (NSInteger)i;
        close.accessibilityLabel = [@"Close " stringByAppendingString:t.name];
        [close addTarget:self action:@selector(tabClosePressed:) forControlEvents:UIControlEventTouchUpInside];
        UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[title, close]];
        row.spacing = 4;
        row.translatesAutoresizingMaskIntoConstraints = NO;
        [cell addSubview:row];
        [NSLayoutConstraint activateConstraints:@[
            [row.leadingAnchor constraintEqualToAnchor:cell.leadingAnchor constant:12], [row.trailingAnchor constraintEqualToAnchor:cell.trailingAnchor constant:-6],
            [row.topAnchor constraintEqualToAnchor:cell.topAnchor], [row.bottomAnchor constraintEqualToAnchor:cell.bottomAnchor],
            [title.widthAnchor constraintLessThanOrEqualToConstant:190], [close.widthAnchor constraintEqualToConstant:28],
        ]];
        [_tabStack addArrangedSubview:cell];
    }
    UIButton* plus = [UIButton buttonWithType:UIButtonTypeSystem];
    [plus setImage:[UIImage systemImageNamed:@"plus"] forState:UIControlStateNormal];
    plus.tintColor = UIColor.whiteColor;
    plus.accessibilityLabel = @"Open another PDF";
    [plus addTarget:self action:@selector(pickDocument) forControlEvents:UIControlEventTouchUpInside];
    [plus.widthAnchor constraintEqualToConstant:40].active = YES;
    [_tabStack addArrangedSubview:plus];
}

- (void)tabPressed:(UIButton*)b { [self switchToTab:b.tag]; }

// ---------------------------------------------------------------------------------------------------------------
// Rename File: a name made from the document (its heading, its title, either with its date) or one typed. The tab stays,
// with its unsaved changes and its page; Recent follows the file. Another file is never replaced.

/** The tab's file, when there is one to rename: the file it came from, or one in Feather PDF's own folder (not a copy
 *  kept in the caches when the original could not be reached). */
- (nullable NSURL*)renameableFile:(FPTab*)t {
    if (t.url) return t.url;
    NSString* own = [[FPPlaces library].path.stringByStandardizingPath stringByAppendingString:@"/"];
    NSString* p = t.localPath.stringByStandardizingPath;
    return p && [p hasPrefix:own] ? [NSURL fileURLWithPath:p] : nil;
}

- (void)renameTab:(NSInteger)i {
    if (i < 0 || i >= (NSInteger)_tabs.count) return;
    [self switchToTab:i];
    [self askNewName:nil];
}

- (void)askNewName:(nullable NSString*)typed {
    if (_current < 0) return;
    FPTab* t = _tabs[_current];
    if (![self renameableFile:t]) {
        [self tell:@"Rename File" message:@"This is the copy Feather PDF kept (the file it came from could not be reached), so there is no file to rename. Use Save a copy\u2026 to keep it under a new name."];
        return;
    }
    NSArray<NSString*>* names = [FPEngine suggestedNames:t.doc];
    NSString* now = t.name.stringByDeletingPathExtension;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Rename File"
        message:[NSString stringWithFormat:@"A new name for \u201C%@\u201D in the same folder.%@", t.name,
                 names.count ? @" Type one, or choose a name made from the document." : @""] preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) {
        f.text = typed ?: names.firstObject ?: now;
        f.clearButtonMode = UITextFieldViewModeWhileEditing;
        f.autocapitalizationType = UITextAutocapitalizationTypeSentences;
    }];
    __weak FPViewer* me = self;
    __weak UIAlertController* wa = a;
    void (^rename)(NSString*) = ^(NSString* name) {
        [me renameShownTo:name done:^(NSString* problem) {
            if (!problem) return;
            UIAlertController* b = [UIAlertController alertControllerWithTitle:@"Not renamed" message:problem preferredStyle:UIAlertControllerStyleAlert];
            [b addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
            [b addAction:[UIAlertAction actionWithTitle:@"Another Name\u2026" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [me askNewName:name]; }]];
            [me presentViewController:b animated:YES completion:nil];
        }];
    };
    UIAlertAction* typedName = [UIAlertAction actionWithTitle:@"Rename" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        rename(wa.textFields.firstObject.text ?: @""); }];
    [a addAction:typedName];
    for (NSString* n in names)
        [a addAction:[UIAlertAction actionWithTitle:[@"Use \u201C" stringByAppendingFormat:@"%@\u201D", n] style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { rename(n); }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    a.preferredAction = typedName;
    [self presentViewController:a animated:YES completion:nil];
}

- (void)renameShownTo:(NSString*)typed done:(void (^)(NSString* _Nullable))done {
    if (_current < 0) { done(nil); return; }
    FPTab* t = _tabs[_current];
    NSURL* file = [self renameableFile:t];
    if (!file) { done(@"There is no file to rename: this is the copy Feather PDF kept."); return; }
    NSString* clean = [FPEngine cleanName:typed];
    if (!clean.length) { done(@"That name cannot be used for a file. Type another."); return; }
    const BOOL scoped = t.url && [t.url startAccessingSecurityScopedResource];
    NSURL* to = nil;
    NSString* problem = [FPFiles rename:file to:clean result:&to];   // (coordinated; never over another file; Recent follows)
    NSURL* kept = nil;
    if (!problem && to && t.url) {   // the new place as one that can be reached again (made while the permission is in force)
        NSData* b = [to bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil];
        BOOL stale = NO;
        if (b) kept = [NSURL URLByResolvingBookmarkData:b options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:nil];
    }
    if (scoped) [t.url stopAccessingSecurityScopedResource];
    if (problem) { done(problem); return; }
    if (to && ![to.path isEqualToString:file.path]) {
        if (t.url) t.url = kept ?: to;
        else t.localPath = to.path;
        t.name = to.lastPathComponent;
        [self updateMenus];
    }
    done(nil);
}
- (void)tabClosePressed:(UIButton*)b { [self closeTab:b.tag]; }

/** The house: back to the recent documents; each document with unsaved changes is asked about first. */
- (void)leave {
    [self keepPages];
    for (NSUInteger i = 0; i < _tabs.count; ++i)
        if ([FPEngine isModified:_tabs[i].doc] && !self.opened) {
            [self switchToTab:i];
            FPTab* t = _tabs[i];
            UIAlertController* a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Save the changes to %@?", t.name] message:nil preferredStyle:UIAlertControllerStyleAlert];
            [a addAction:[UIAlertAction actionWithTitle:@"Save" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
                [self save:^{ [self dropTab:[self->_tabs indexOfObject:t]]; if (self->_tabs.count) [self leave]; }]; }]];
            [a addAction:[UIAlertAction actionWithTitle:@"Don’t save" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
                [self dropTab:[self->_tabs indexOfObject:t]]; if (self->_tabs.count) [self leave]; }]];
            [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
            [self presentViewController:a animated:YES completion:nil];
            return;
        }
    while (_tabs.count) [self dropTab:_tabs.count - 1];
}

// ---------------------------------------------------------------------------------------------------------------
// The sidebar: the pages as thumbnails, and the bookmarks

- (void)buildSidebarIn:(UIView*)host {
    _sidebar = [[UIView alloc] init];
    _sidebar.backgroundColor = UIColor.systemBackgroundColor;
    _sidebar.layer.shadowColor = UIColor.blackColor.CGColor;
    _sidebar.layer.shadowOpacity = 0.25;
    _sidebar.layer.shadowRadius = 6;
    _sidebar.hidden = YES;
    _sidebar.translatesAutoresizingMaskIntoConstraints = NO;
    [host addSubview:_sidebar];
    _sideTabs = [[UISegmentedControl alloc] initWithItems:@[@"Pages", @"Bookmarks"]];
    _sideTabs.selectedSegmentIndex = 0;
    [_sideTabs addTarget:self action:@selector(sideTabChanged) forControlEvents:UIControlEventValueChanged];
    UIButton* close = [UIButton systemButtonWithImage:[UIImage systemImageNamed:@"xmark"] target:self action:@selector(closeSidebar)];
    close.accessibilityLabel = @"Close the sidebar";
    UIStackView* head = [[UIStackView alloc] initWithArrangedSubviews:@[_sideTabs, close]];
    head.spacing = 8;
    head.translatesAutoresizingMaskIntoConstraints = NO;
    [_sidebar addSubview:head];
    _thumbList = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStylePlain];
    _markList = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStylePlain];
    for (UITableView* t in @[_thumbList, _markList]) {
        t.dataSource = self; t.delegate = self;
        t.translatesAutoresizingMaskIntoConstraints = NO;
        [_sidebar addSubview:t];
        [NSLayoutConstraint activateConstraints:@[
            [t.topAnchor constraintEqualToAnchor:head.bottomAnchor constant:8], [t.bottomAnchor constraintEqualToAnchor:_sidebar.bottomAnchor],
            [t.leadingAnchor constraintEqualToAnchor:_sidebar.leadingAnchor], [t.trailingAnchor constraintEqualToAnchor:_sidebar.trailingAnchor],
        ]];
    }
    _thumbList.separatorStyle = UITableViewCellSeparatorStyleNone;
    _markList.hidden = YES;
    NSLayoutConstraint* w = [_sidebar.widthAnchor constraintEqualToAnchor:host.widthAnchor multiplier:0.78];
    w.priority = UILayoutPriorityDefaultHigh;
    [NSLayoutConstraint activateConstraints:@[
        [_sidebar.leadingAnchor constraintEqualToAnchor:host.leadingAnchor], [_sidebar.topAnchor constraintEqualToAnchor:host.topAnchor],
        [_sidebar.bottomAnchor constraintEqualToAnchor:host.bottomAnchor], w, [_sidebar.widthAnchor constraintLessThanOrEqualToConstant:300],
        [head.topAnchor constraintEqualToAnchor:_sidebar.topAnchor constant:8], [head.leadingAnchor constraintEqualToAnchor:_sidebar.safeAreaLayoutGuide.leadingAnchor constant:8],
        [head.trailingAnchor constraintEqualToAnchor:_sidebar.trailingAnchor constant:-8],
    ]];
}

- (BOOL)wide { return self.view.bounds.size.width >= 700; }
- (void)toggleSidebar { [self setSidebar:_sidebar.hidden]; }
- (void)closeSidebar { [self setSidebar:NO]; }
- (void)sideTabChanged { [self showSidebarPage:_sideTabs.selectedSegmentIndex]; }

- (void)showSidebarPage:(NSInteger)which {
    _sideTabs.selectedSegmentIndex = which;
    _thumbList.hidden = which != 0;
    _markList.hidden = which != 1;
}

- (void)setSidebar:(BOOL)open {
    if (open && _fullScreen) [self setFullScreen:NO];
    _sidebar.hidden = !open;
    FPSettings.sidebarOpen = open;
    if (open) {
        [_thumbList reloadData];
        if (_pages.pageCount > 0) [_thumbList scrollToRowAtIndexPath:[NSIndexPath indexPathForRow:MAX(0, _pages.currentPage) inSection:0] atScrollPosition:UITableViewScrollPositionMiddle animated:NO];
    }
}

- (void)sidebarDocumentChanged {
    [_thumbs removeAllObjects];
    [_thumbAsked removeAllObjects];
    _thumbDoc = self.document;
    _marks = _thumbDoc ? [FPEngine bookmarks:_thumbDoc] : @[];
    [_thumbList reloadData];
    [_markList reloadData];
    if (FPSettings.sidebarOpen && _thumbDoc && !_fullScreen) _sidebar.hidden = NO;
}

- (NSInteger)tableView:(UITableView*)t numberOfRowsInSection:(NSInteger)s {
    if (t == _thumbList) return _thumbDoc ? _pages.pageCount : 0;
    return MAX(1, (NSInteger)_marks.count);
}

- (CGFloat)thumbWidth { return MAX(80, _sidebar.bounds.size.width - 56); }

- (CGFloat)tableView:(UITableView*)t heightForRowAtIndexPath:(NSIndexPath*)ip {
    if (t != _thumbList) return 44;
    const CGSize s = [FPEngine pageSize:_thumbDoc page:(int)ip.row];
    return self.thumbWidth * s.height / MAX(1.0, s.width) + 34;
}

- (UITableViewCell*)tableView:(UITableView*)t cellForRowAtIndexPath:(NSIndexPath*)ip {
    if (t == _markList) {
        UITableViewCell* c = [t dequeueReusableCellWithIdentifier:@"mark"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"mark"];
        if (_marks.count == 0) { c.textLabel.text = @"This document has no bookmarks."; c.textLabel.textColor = UIColor.secondaryLabelColor; c.indentationLevel = 0; return c; }
        FPBookmark* m = _marks[ip.row];
        c.textLabel.text = m.title;
        c.textLabel.textColor = UIColor.labelColor;
        c.textLabel.numberOfLines = 2;
        c.indentationLevel = MIN(6, m.depth);
        return c;
    }
    UITableViewCell* c = [t dequeueReusableCellWithIdentifier:@"thumb"];
    UIImageView* img; UILabel* num;
    if (!c) {
        c = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"thumb"];
        img = [[UIImageView alloc] init]; img.tag = 1; img.backgroundColor = UIColor.whiteColor; img.layer.borderWidth = 1;
        num = [[UILabel alloc] init]; num.tag = 2; num.font = [UIFont systemFontOfSize:12]; num.textAlignment = NSTextAlignmentCenter;
        [c.contentView addSubview:img]; [c.contentView addSubview:num];
        c.selectionStyle = UITableViewCellSelectionStyleNone;
    }
    img = (UIImageView*)[c.contentView viewWithTag:1];
    num = (UILabel*)[c.contentView viewWithTag:2];
    const CGFloat w = self.thumbWidth;
    const CGSize s = [FPEngine pageSize:_thumbDoc page:(int)ip.row];
    const CGFloat h = w * s.height / MAX(1.0, s.width);
    img.frame = CGRectMake((t.bounds.size.width - w) / 2, 8, w, h);
    num.frame = CGRectMake(0, 10 + h, t.bounds.size.width, 18);
    num.text = [NSString stringWithFormat:@"%ld", (long)ip.row + 1];
    const BOOL here = ip.row == _pages.currentPage;
    img.layer.borderColor = (here ? [UIColor colorWithRed:0.78 green:0.16 blue:0.16 alpha:1] : [UIColor colorWithWhite:0.5 alpha:0.3]).CGColor;
    img.layer.borderWidth = here ? 3 : 1;
    UIImage* th = [_thumbs objectForKey:@(ip.row)];
    img.image = th;
    if (!th) [self askThumb:(int)ip.row size:CGSizeMake(w, h)];
    return c;
}

- (void)askThumb:(int)page size:(CGSize)size {
    if ([_thumbAsked containsObject:@(page)]) return;
    [_thumbAsked addObject:@(page)];
    FPDoc doc = _thumbDoc;
    const FPColours colours = FPSettings.pageColours;
    const CGFloat scale = UIScreen.mainScreen.scale;
    dispatch_async(_thumbQueue, ^{
        const CGSize px = CGSizeMake(std::round(size.width * scale), std::round(size.height * scale));
        CGImageRef img = [FPEngine render:doc page:page part:CGRectMake(0, 0, px.width, px.height) full:px colours:colours];
        UIImage* ui = img ? [UIImage imageWithCGImage:img scale:scale orientation:UIImageOrientationUp] : nil;
        if (img) CGImageRelease(img);
        dispatch_async(dispatch_get_main_queue(), ^{
            if (doc != self->_thumbDoc || !ui) return;
            [self->_thumbs setObject:ui forKey:@(page)];
            self->_thumbsDrawn++;
            NSIndexPath* ip = [NSIndexPath indexPathForRow:page inSection:0];
            if ([self->_thumbList.indexPathsForVisibleRows containsObject:ip]) [self->_thumbList reloadRowsAtIndexPaths:@[ip] withRowAnimation:UITableViewRowAnimationNone];
        });
    });
}

- (void)tableView:(UITableView*)t didSelectRowAtIndexPath:(NSIndexPath*)ip {
    [t deselectRowAtIndexPath:ip animated:NO];
    int page = -1;
    if (t == _thumbList) page = (int)ip.row;
    else if (ip.row < (NSInteger)_marks.count) page = _marks[ip.row].page;
    if (page < 0) return;
    [_pages goToPage:page];
    if (!self.wide) [self setSidebar:NO];
}

// ---------------------------------------------------------------------------------------------------------------
// Full screen: a tap on the page (reading) hides the bars, the tabs, the tools and the sidebar; another brings them back

- (void)setFullScreen:(BOOL)on {
    _fullScreen = on;
    [self.navigationController setNavigationBarHidden:on animated:YES];
    _tabScroll.hidden = on;
    _toolScroll.superview.hidden = on;
    if (on) _sidebar.hidden = YES;
    else if (FPSettings.sidebarOpen && self.document) _sidebar.hidden = NO;
    if (on) _searchRow.hidden = YES;
    [self setNeedsStatusBarAppearanceUpdate];
    [self setNeedsUpdateOfHomeIndicatorAutoHidden];
}

// ---------------------------------------------------------------------------------------------------------------
// What the pages report

- (void)pagesShowPage:(int)page of:(int)count {
    _pageLabel.text = count > 0 ? [NSString stringWithFormat:@"  %d / %d  ", page + 1, count] : @"";
    if (!_sidebar.hidden && count > 0) {
        [_thumbList reloadRowsAtIndexPaths:_thumbList.indexPathsForVisibleRows ?: @[] withRowAnimation:UITableViewRowAnimationNone];
        NSIndexPath* ip = [NSIndexPath indexPathForRow:page inSection:0];
        if (![_thumbList.indexPathsForVisibleRows containsObject:ip] && page < [_thumbList numberOfRowsInSection:0])
            [_thumbList scrollToRowAtIndexPath:ip atScrollPosition:UITableViewScrollPositionMiddle animated:NO];
    }
}

- (void)pagesTappedOutside { if (_pages.tool == FPToolRead) [self setFullScreen:!_fullScreen]; }

- (void)pagesTapped:(int)page at:(CGPoint)p {
    FPDoc d = self.document;
    if (!d) return;
    switch (_pages.tool) {
        case FPToolEditText: [self editAt:page point:p]; break;
        case FPToolAddText: [self addTextAt:page point:p]; break;
        case FPToolNote: [self addNoteAt:page point:p]; break;
        case FPToolErase: [self eraseAt:page point:p]; break;
        case FPToolBlur: [self blurObjectAt:page point:p]; break;
        default: if (![self showAnnotationAt:page point:p] && _pages.tool == FPToolRead) [self setFullScreen:!_fullScreen]; break;
    }
}

- (void)pagesSwept:(int)page from:(CGPoint)a to:(CGPoint)b {
    FPDoc d = self.document;
    NSArray* rects = [FPEngine selectionRects:d page:page from:a to:b];
    if (rects.count == 0) { [_pages clearSelection]; return; }
    if (_pages.tool == FPToolHighlight) {
        if ([FPEngine addMarkup:d page:page kind:FPMarkupHighlight rects:rects color:FPSettings.highlightColour]) [self changedDocument];
        return;
    }
    if (_pages.tool == FPToolBlur) { [self blurOut:[self areasOf:rects page:page] what:@"the selected text"]; return; }
    NSString* text = [FPEngine selectionText:d page:page from:a to:b];
    UIAlertController* s = [UIAlertController alertControllerWithTitle:nil message:text.length > 80 ? [[text substringToIndex:80] stringByAppendingString:@"…"] : text
                                                        preferredStyle:UIAlertControllerStyleActionSheet];
    [s addAction:[UIAlertAction actionWithTitle:@"Copy" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { UIPasteboard.generalPasteboard.string = text; [self->_pages clearSelection]; }]];
    NSArray* names = @[@"Highlight", @"Underline", @"Strike out"];
    const uint32_t colours[] = {FPSettings.highlightColour, 0x1E88E5, 0xE53935};
    for (int k = 0; k < 3; ++k) {
        const uint32_t c = colours[k];
        [s addAction:[UIAlertAction actionWithTitle:names[k] style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
            if ([FPEngine addMarkup:d page:page kind:(FPMarkup)k rects:rects color:c]) [self changedDocument];
            [self->_pages clearSelection]; }]];
    }
    [s addAction:[UIAlertAction actionWithTitle:@"Blur out" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self blurOut:[self areasOf:rects page:page] what:@"the selected text"]; }]];
    [s addAction:[UIAlertAction actionWithTitle:@"Mark to redact" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [FPEngine markRedaction:d areas:[self areasOf:rects page:page]];
        [self->_pages clearSelection];
        [self changedDocument];
        [self tell:@"Marked to redact" message:@"More > Redact the marked areas removes what is under the marks for good."]; }]];
    [s addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { [self->_pages clearSelection]; }]];
    [self present:s from:_pages];
}

- (void)pagesStroke:(int)page points:(NSArray<NSValue*>*)points {
    if ([FPEngine addInk:self.document page:page points:points color:FPSettings.drawColour width:FPSettings.lineWidth]) [self changedDocument];
}

- (void)pagesStroke:(int)page points:(NSArray<NSValue*>*)points pressure:(NSArray<NSNumber*>*)pressure {
    if ([FPEngine addPressureInk:self.document page:page points:points pressure:pressure color:FPSettings.drawColour width:FPSettings.lineWidth]) [self changedDocument];
}

- (void)pagesPencilFound {
    if ([NSProcessInfo.processInfo.arguments containsObject:@"--selftest"]) return;
    [self tell:@"Apple Pencil found" message:@"The Pencil draws, thinner where you press lightly. A finger, or your hand resting on the screen, now moves the pages."];
}

- (void)changedDocument {
    [_pages documentChanged];
    _pages.redactions = self.document ? [FPEngine redactionMarks:self.document] : @[];
    _matches = @[]; _pages.matches = @[]; _matchIndex = -1; _searchCount.text = @"";
    [self sidebarDocumentChanged];
    [self updateMenus];
}

// ---------------------------------------------------------------------------------------------------------------
// The tools

- (void)editAt:(int)page point:(CGPoint)p {
    FPDoc d = self.document;
    // an equation (Cambria Math, LaTeX's, or one made here) opens in the equation editor
    if ([self editEquationAt:page point:p any:NO]) return;
    FPParagraphInfo info{};
    NSString* text = [FPEngine paragraphAt:d page:page point:p info:&info];
    if (!text) { [self tell:@"There is no text here to change." message:nil]; return; }
    FPEditSheet* sheet = [[FPEditSheet alloc] initWithText:text info:info];
    __weak FPViewer* me = self;
    sheet.equation = ^{ if (![me editEquationAt:page point:p any:YES]) [me tell:@"That text could not be read as an equation." message:nil]; };
    sheet.apply = ^(NSString* t, double size, BOOL bold, BOOL italic) {
        NSString* why = [FPEngine replaceParagraph:d text:t family:info.family bold:bold italic:italic size:size color:info.color];
        if (!why) [me changedDocument]; else [me tell:@"Not changed" message:why];
    };
    [self presentViewController:[[UINavigationController alloc] initWithRootViewController:sheet] animated:YES completion:nil];
}

- (NSString*)editParagraphAt:(int)page point:(CGPoint)p appending:(NSString*)more {
    FPDoc d = self.document;
    FPParagraphInfo info{};
    NSString* text = [FPEngine paragraphAt:d page:page point:p info:&info];
    if (!text) return @"no paragraph";
    NSString* why = [FPEngine replaceParagraph:d text:[NSString stringWithFormat:@"%@ %@", text, more] family:info.family bold:info.bold italic:info.italic size:info.size color:info.color];
    if (!why) [self changedDocument];
    return why;
}

- (BOOL)editEquationAt:(int)page point:(CGPoint)p any:(BOOL)any {
    FPDoc d = self.document;
    double size = 12; BOOL uncertain = NO;
    NSString* source = [FPEngine equationAt:d page:page point:p any:any size:&size uncertain:&uncertain];
    if (!source) return NO;
    FPEquationSheet* sheet = [[FPEquationSheet alloc] initWithSource:source size:size existing:YES];
    sheet.title = uncertain ? @"Equation (check it)" : @"Equation editor";
    __weak FPViewer* me = self;
    sheet.done = ^(NSString* src, double sz, BOOL remove) {
        if (!remove && [src isEqualToString:source] && std::fabs(sz - size) < 0.05) return;
        NSString* why = [FPEngine replaceEquation:d source:remove ? @"" : src size:sz];
        if (!why) [me changedDocument]; else [me tell:@"Not changed" message:why];
    };
    [self presentViewController:[[UINavigationController alloc] initWithRootViewController:sheet] animated:YES completion:nil];
    return YES;
}

- (void)addTextAt:(int)page point:(CGPoint)p {
    FPDoc d = self.document;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Add text" message:nil preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) { f.placeholder = @"Text"; }];
    [a addAction:[UIAlertAction actionWithTitle:@"Equation…" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        FPEquationSheet* sheet = [[FPEquationSheet alloc] initWithSource:@"" size:12 existing:NO];
        sheet.title = @"Insert equation";
        sheet.done = ^(NSString* src, double sz, BOOL) {
            if (src.length == 0) return;
            NSString* why = [FPEngine insertEquation:d page:page point:p source:src size:sz];
            if (!why) [self changedDocument]; else [self tell:@"Not added" message:why];
        };
        [self presentViewController:[[UINavigationController alloc] initWithRootViewController:sheet] animated:YES completion:nil];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Add" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        NSString* t = a.textFields.firstObject.text ?: @"";
        if (t.length == 0) return;
        // in the drawing colour, as on Windows; yellow would not be read on white paper, so it is dark grey then
        const uint32_t colour = FPSettings.drawIndex == 0 ? 0x202020 : FPSettings.drawColour;
        if ([FPEngine addText:d page:page point:p text:t size:12 color:colour]) [self changedDocument];
        else [self tell:@"The text could not be added" message:@"Letters of Western languages only."];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)addNoteAt:(int)page point:(CGPoint)p {
    FPDoc d = self.document;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Add a note" message:nil preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) { f.placeholder = @"Note"; }];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Add" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        if ([FPEngine addNote:d page:page point:p text:a.textFields.firstObject.text ?: @""]) [self changedDocument];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)eraseAt:(int)page point:(CGPoint)p {
    FPDoc d = self.document;
    NSString* kind = nil;
    const int i = [FPEngine annotAt:d page:page point:p kind:&kind comment:nil];
    if (i < 0) { [self tell:@"Tap a highlight, drawing or note." message:nil]; return; }
    UIAlertController* a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Remove this %@?", kind ?: @"annotation"] message:nil preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Remove" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        if ([FPEngine removeAnnot:d page:page index:i]) [self changedDocument]; }]];
    [self presentViewController:a animated:YES completion:nil];
}

/** Reading: a tap on a note or a commented highlight shows its comment (YES); elsewhere nothing is shown (NO). */
- (BOOL)showAnnotationAt:(int)page point:(CGPoint)p {
    FPDoc d = self.document;
    NSString* kind = nil; NSString* comment = nil;
    const int i = [FPEngine annotAt:d page:page point:p kind:&kind comment:&comment];
    if (i < 0 || comment.length == 0) return NO;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:kind.capitalizedString ?: @"Note" message:nil preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) { f.text = comment; }];
    [a addAction:[UIAlertAction actionWithTitle:@"Close" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Remove" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        if ([FPEngine removeAnnot:d page:page index:i]) [self changedDocument]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Save" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        NSString* t = a.textFields.firstObject.text ?: @"";
        if (![t isEqualToString:comment] && [FPEngine setAnnotText:d page:page index:i text:t]) [self changedDocument]; }]];
    [self presentViewController:a animated:YES completion:nil];
    return YES;
}

// ---------------------------------------------------------------------------------------------------------------
// Blur out, sensitive information, redaction, export, scanning (the desktop apps' tools, the same engine)

- (BOOL)busyNow { return _working > 0; }

/** `work` off the screen's thread with the busy circle, then `done` with its result on it. */
- (void)inBackground:(id _Nullable (^)(void))work then:(void (^)(id _Nullable result))done {
    if (_working++ == 0) [_busy startAnimating];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        id r = work();
        dispatch_async(dispatch_get_main_queue(), ^{
            if (--self->_working == 0) [self->_busy stopAnimating];
            done(r);
        });
    });
}

/** Selected lines as areas, a little larger than the letters. */
- (NSArray<FPArea*>*)areasOf:(NSArray<NSValue*>*)rects page:(int)page {
    NSMutableArray* out = [NSMutableArray array];
    for (NSValue* v in rects) {
        const CGRect r = v.CGRectValue;
        const CGFloat pad = std::max<CGFloat>(1, r.size.height * 0.12);
        [out addObject:[FPArea page:page box:CGRectInset(r, -pad, -pad)]];
    }
    return out;
}

- (void)blurOut:(NSArray<FPArea*>*)areas what:(NSString*)what {
    FPDoc d = self.document;
    if (!d || areas.count == 0) return;
    [self inBackground:^id { return [FPEngine blurOut:d areas:areas]; } then:^(id why) {
        [self->_pages clearSelection];
        if (why) { [self tell:@"Blur out" message:why]; return; }
        if (d == self.document) [self changedDocument];
        [self toast:[NSString stringWithFormat:@"Blurred out %@. It is gone from the file once saved; Undo brings it back.", what]];
    }];
}

/** A short message over the page that goes by itself. */
- (void)toast:(NSString*)text {
    UILabel* l = [UILabel new];
    l.text = text;
    l.numberOfLines = 0;
    l.textAlignment = NSTextAlignmentCenter;
    l.font = [UIFont systemFontOfSize:15];
    l.textColor = UIColor.whiteColor;
    l.backgroundColor = [UIColor colorWithWhite:0.1 alpha:0.85];
    l.layer.cornerRadius = 10;
    l.clipsToBounds = YES;
    const CGFloat w = std::min<CGFloat>(self.view.bounds.size.width - 40, 420);
    const CGSize fit = [l sizeThatFits:CGSizeMake(w - 24, 400)];
    l.frame = CGRectMake((self.view.bounds.size.width - w) / 2, self.view.bounds.size.height - self.view.safeAreaInsets.bottom - fit.height - 100, w, fit.height + 20);
    [self.view addSubview:l];
    [UIView animateWithDuration:0.4 delay:3.5 options:0 animations:^{ l.alpha = 0; } completion:^(BOOL) { [l removeFromSuperview]; }];
}

/** The Blur tool's tap: the picture (or paragraph, table, drawing) there, blurred out after a yes. */
- (void)blurObjectAt:(int)page point:(CGPoint)p {
    int kind = 0;
    FPArea* a = [FPEngine objectAt:self.document page:page point:p kind:&kind];
    if (!a) { [self tell:@"Nothing to blur here" message:@"Tap a picture or a paragraph to blur it, or hold and drag over words."]; return; }
    NSString* what = @[@"the picture", @"the paragraph", @"the table", @"the drawing"][std::clamp(kind, 0, 3)];
    UIAlertController* c = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Blur out %@?", what]
        message:@"It is blurred on the page and what is under it is taken out of the file. Undo brings it back until you save." preferredStyle:UIAlertControllerStyleAlert];
    [c addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [c addAction:[UIAlertAction actionWithTitle:@"Blur out" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        [self blurOut:@[[FPArea page:page box:CGRectInset(a.box, -0.5, -0.5)]] what:what]; }]];
    [self presentViewController:c animated:YES completion:nil];
}

- (void)findAndBlur {
    FPDoc d = self.document;
    if (!d) return;
    UIAlertController* c = [UIAlertController alertControllerWithTitle:@"Find and blur out" message:@"Every place these words appear is blurred and taken out of the file."
                                                        preferredStyle:UIAlertControllerStyleAlert];
    [c addTextFieldWithConfigurationHandler:^(UITextField* f) { f.placeholder = @"Words to blur out"; }];
    [c addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [c addAction:[UIAlertAction actionWithTitle:@"Find" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        NSString* words = [c.textFields.firstObject.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if (words.length == 0) return;
        NSArray<FPArea*>* areas = [FPEngine blurFind:d words:words];
        if (areas.count == 0) { [self tell:[NSString stringWithFormat:@"\u201C%@\u201D is not in the document.", words] message:nil]; return; }
        UIAlertController* q = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Blur out %lu place%@?", (unsigned long)areas.count, areas.count == 1 ? @"" : @"s"]
                                                                   message:nil preferredStyle:UIAlertControllerStyleAlert];
        [q addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
        [q addAction:[UIAlertAction actionWithTitle:@"Blur out" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
            [self blurOut:areas what:[NSString stringWithFormat:@"\u201C%@\u201D", words]]; }]];
        [self presentViewController:q animated:YES completion:nil];
    }]];
    [self presentViewController:c animated:YES completion:nil];
}

/** E-mail addresses, phone numbers, ID and card numbers, names, addresses...: found, the chosen ones marked, then redacted. */
- (void)findSensitive {
    FPDoc d = self.document;
    if (!d) return;
    [self inBackground:^id { return [FPEngine findSensitive:d]; } then:^(id result) {
        NSArray<NSString*>* found = result;
        if (found.count == 0) { [self tell:@"Find sensitive information" message:@"Nothing sensitive was found in the text of this document."]; return; }
        NSMutableArray* rows = [NSMutableArray array];
        NSMutableArray* details = [NSMutableArray array];
        for (NSString* f in found) {
            NSArray* parts = [f componentsSeparatedByString:@"\t"];
            [rows addObject:parts.count > 2 ? parts[2] : f];
            [details addObject:[NSString stringWithFormat:@"%@, page %d", parts.count > 0 ? parts[0] : @"", (parts.count > 1 ? [parts[1] intValue] : 0) + 1]];
        }
        FPChoiceList* list = [[FPChoiceList alloc] initWithTitle:[NSString stringWithFormat:@"%lu found", (unsigned long)found.count] rows:rows details:details action:@"Mark"
                                                            done:^(NSIndexSet* chosen) {
            const int n = [FPEngine markSensitive:d chosen:chosen];
            [self changedDocument];
            UIAlertController* q = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"%d marked", n]
                message:@"They are marked in dark boxes. Redact them now? The text under the marks is removed for good; those pages become pictures." preferredStyle:UIAlertControllerStyleAlert];
            [q addAction:[UIAlertAction actionWithTitle:@"Later" style:UIAlertActionStyleCancel handler:nil]];
            [q addAction:[UIAlertAction actionWithTitle:@"Redact now" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) { [self applyRedactionsAsking:NO]; }]];
            [self presentViewController:q animated:YES completion:nil];
        }];
        [self presentViewController:[[UINavigationController alloc] initWithRootViewController:list] animated:YES completion:nil];
    }];
}

- (void)applyRedactionsAsking:(BOOL)ask {
    FPDoc d = self.document;
    const NSUInteger n = d ? [FPEngine redactionMarks:d].count : 0;
    if (n == 0) return;
    void (^go)(void) = ^{
        __block int pages = 0;
        [self inBackground:^id { return [FPEngine applyRedactions:d pages:&pages]; } then:^(id why) {
            if (why) { [self tell:@"Redact" message:why]; return; }
            if (d == self.document) [self changedDocument];
            [self toast:[NSString stringWithFormat:@"Redacted on %d page%@. Save to keep it; Undo brings it back until then.", pages, pages == 1 ? @"" : @"s"]];
        }];
    };
    if (!ask) { go(); return; }
    UIAlertController* q = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Redact %lu marked area%@?", (unsigned long)n, n == 1 ? @"" : @"s"]
        message:@"Everything under the marks is removed for good; those pages become pictures." preferredStyle:UIAlertControllerStyleAlert];
    [q addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [q addAction:[UIAlertAction actionWithTitle:@"Clear the marks" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [FPEngine clearRedactionMarks:d]; [self changedDocument]; }]];
    [q addAction:[UIAlertAction actionWithTitle:@"Redact" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) { go(); }]];
    [self presentViewController:q animated:YES completion:nil];
}

- (void)exportAs:(FPExport)format ext:(NSString*)ext then:(nullable void (^)(NSArray<NSURL*>*))then {
    if (_current < 0) return;
    FPDoc d = self.document;
    NSString* dir = [NSTemporaryDirectory() stringByAppendingPathComponent:@"export"];
    NSFileManager* fm = NSFileManager.defaultManager;
    [fm removeItemAtPath:dir error:nil];
    [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    NSString* base = [_tabs[_current].name stringByDeletingPathExtension];
    base = [[base componentsSeparatedByCharactersInSet:[NSCharacterSet characterSetWithCharactersInString:@"/\\:"]] componentsJoinedByString:@"_"];
    if (base.length == 0) base = @"Document";
    NSString* path = [dir stringByAppendingPathComponent:[base stringByAppendingPathExtension:ext]];
    [self inBackground:^id { return [FPEngine exportTo:d format:format path:path dpi:150]; } then:^(id why) {
        if (why) { [self tell:@"Export" message:why]; return; }
        NSMutableArray<NSURL*>* files = [NSMutableArray array];
        NSArray* names = [[fm contentsOfDirectoryAtPath:dir error:nil] sortedArrayUsingComparator:^NSComparisonResult(NSString* a, NSString* b) {
            if (a.length != b.length) return a.length < b.length ? NSOrderedAscending : NSOrderedDescending;   // page 2 before page 10
            return [a compare:b];
        }];
        for (NSString* n in names) [files addObject:[NSURL fileURLWithPath:[dir stringByAppendingPathComponent:n]]];
        if (then) { then(files); return; }
        if (files.count == 0) return;
        UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:files applicationActivities:nil];
        a.popoverPresentationController.barButtonItem = self.navigationItem.rightBarButtonItems.firstObject;
        [self presentViewController:a animated:YES completion:nil];
    }];
}

- (void)scanWithCamera {
    [FPScan scanFrom:self done:^(NSURL* pdf) { if (pdf) [self openURL:pdf]; }];
}

// ---------------------------------------------------------------------------------------------------------------
// Finding

- (void)openSearch { _searchRow.hidden = NO; [_search becomeFirstResponder]; }
- (void)closeSearch {
    _searchRow.hidden = YES;
    [_search resignFirstResponder];
    _matches = @[]; _pages.matches = @[]; _matchIndex = -1;
}
- (void)searchBarSearchButtonClicked:(UISearchBar*)b { [self runSearch:b.text ?: @""]; }

- (void)runSearch:(NSString*)text {
    FPDoc d = self.document;
    if (!d || text.length == 0) return;
    [_search resignFirstResponder];
    _matches = [FPEngine find:d text:text];
    _pages.matches = _matches;
    _matchIndex = -1;
    if (_matches.count == 0) { _searchCount.text = @"0"; return; }
    const int here = _pages.currentPage;
    NSInteger first = 0;
    for (NSUInteger k = 0; k < _matches.count; ++k) if (_matches[k].page >= here) { first = (NSInteger)k; break; }
    _matchIndex = first - 1;
    [self nextMatch];
}
- (void)nextMatch { [self stepMatch:1]; }
- (void)previousMatch { [self stepMatch:-1]; }
- (void)stepMatch:(NSInteger)d {
    const NSInteger n = _matches.count;
    if (n == 0) return;
    _matchIndex = ((_matchIndex + d) % n + n) % n;
    _searchCount.text = [NSString stringWithFormat:@"%ld / %ld", (long)_matchIndex + 1, (long)n];
    [_pages showMatch:_matchIndex];
}

// ---------------------------------------------------------------------------------------------------------------
// Pages, history

- (void)undo { if ([FPEngine undo:self.document]) [self changedDocument]; }
- (void)redo { if ([FPEngine redo:self.document]) [self changedDocument]; }
- (void)turnPage { if ([FPEngine rotatePage:self.document page:_pages.currentPage]) [self changedDocument]; }

- (void)deletePage {
    if (_pages.pageCount <= 1) { [self tell:@"A document needs at least one page." message:nil]; return; }
    const int p = _pages.currentPage;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Delete page %d?", p + 1] message:@"Undo brings it back." preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        if ([FPEngine deletePage:self.document page:p]) [self changedDocument]; }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)askPage {
    if (!self.document) return;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Go to page" message:nil preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) { f.keyboardType = UIKeyboardTypeNumberPad; f.placeholder = [NSString stringWithFormat:@"1 – %d", self->_pages.pageCount]; }];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Go" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self->_pages goToPage:a.textFields.firstObject.text.intValue - 1]; }]];
    [self presentViewController:a animated:YES completion:nil];
}

// ---------------------------------------------------------------------------------------------------------------
// Saving

/** Writes the document back where it came from (asks for a place when it cannot be written there). */
- (void)save:(nullable void (^)(void))then {
    if (_current < 0) return;
    FPTab* t = _tabs[_current];
    NSData* bytes = [FPEngine bytesToSave:t.doc];
    if (!bytes) { [self tell:@"The document could not be written." message:nil]; return; }
    if (!t.url) { [self saveCopy]; return; }
    const BOOL scoped = [t.url startAccessingSecurityScopedResource];
    __block BOOL ok = NO;
    NSError* err = nil;
    [[NSFileCoordinator new] coordinateWritingItemAtURL:t.url options:NSFileCoordinatorWritingForReplacing error:&err byAccessor:^(NSURL* u) {
        ok = [bytes writeToURL:u options:NSDataWritingAtomic error:nil];
    }];
    if (scoped) [t.url stopAccessingSecurityScopedResource];
    if (!ok) {
        UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Not saved here" message:@"This place does not let Feather PDF change the file. Save a copy instead?" preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
        [a addAction:[UIAlertAction actionWithTitle:@"Save a copy…" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [self saveCopy]; }]];
        [self presentViewController:a animated:YES completion:nil];
        return;
    }
    [FPEngine markSaved:t.doc];
    [self updateMenus];
    if (then) then();
}

- (nullable NSURL*)exportFile {
    if (_current < 0) return nil;
    FPTab* t = _tabs[_current];
    NSData* bytes = [FPEngine bytesToSave:t.doc];
    if (!bytes) return nil;
    NSString* dir = [NSTemporaryDirectory() stringByAppendingPathComponent:@"share"];
    [NSFileManager.defaultManager removeItemAtPath:dir error:nil];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    NSString* name = [t.name.lowercaseString hasSuffix:@".pdf"] ? t.name : [t.name stringByAppendingString:@".pdf"];
    NSString* path = [dir stringByAppendingPathComponent:name];
    return [bytes writeToFile:path atomically:YES] ? [NSURL fileURLWithPath:path] : nil;
}

- (void)saveCopy {
    NSURL* f = [self exportFile];
    if (!f) { [self tell:@"The document could not be written." message:nil]; return; }
    UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForExportingURLs:@[f] asCopy:YES];
    p.delegate = self;
    [self presentViewController:p animated:YES completion:nil];
}

// ---- printing: Print, Print as a Booklet, Print as a Poster (shared/impose), as on Windows and macOS ----

static NSArray<NSString*>* posterSizes() {
    return @[ @"2 sheets wide", @"3 sheets wide", @"4 sheets wide", @"5 sheets wide", @"Twice the size (200 %)", @"Three times (300 %)", @"Four times (400 %)" ];
}
static void posterArgs(int size, int& across, double& scale) {
    if (size <= 3) { across = size + 2; scale = 0; } else { across = 0; scale = size - 2; }
}
static CGSize localPaper() { return [FPEngine localPaper:NSLocale.currentLocale.countryCode ?: @""]; }

- (void)showPrintChoices {
    FPDoc d = self.document;
    if (!d) return;
    __weak FPViewer* me = self;
    const int page = std::max(0, _pages.currentPage), n = [FPEngine pageCount:d];
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Print" message:nil preferredStyle:UIAlertControllerStyleActionSheet];
    [a addAction:[UIAlertAction actionWithTitle:@"Print\u2026" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [me print:FPPrintPlain binding:0 page:0 size:0]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Print as a Booklet\u2026" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        NSString* m = [NSString stringWithFormat:@"All %d pages, two on each side of a sheet turned sideways. Print on both sides, flipping on the short edge, "
                                                 @"then fold the stack in the middle.%@", n, n % 4 ? @" Blank pages are added at the end." : @""];
        UIAlertController* b = [UIAlertController alertControllerWithTitle:@"Print as a Booklet" message:m preferredStyle:UIAlertControllerStyleAlert];
        [b addAction:[UIAlertAction actionWithTitle:@"Binding on the Left" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [me print:FPPrintBooklet binding:0 page:0 size:0]; }]];
        [b addAction:[UIAlertAction actionWithTitle:@"Binding on the Right" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [me print:FPPrintBooklet binding:1 page:0 size:0]; }]];
        [b addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
        [me presentViewController:b animated:YES completion:nil];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Print as a Poster\u2026" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        UIAlertController* b = [UIAlertController alertControllerWithTitle:@"Print as a Poster"
                                                                   message:[NSString stringWithFormat:@"Page %d made larger over several sheets, each with a margin to trim, "
                                                                                                      @"a strip that overlaps the next sheet, and cut marks.", page + 1]
                                                            preferredStyle:UIAlertControllerStyleActionSheet];
        NSArray<NSString*>* sizes = posterSizes();
        for (int i = 0; i < static_cast<int>(sizes.count); ++i) {
            int across; double scale;
            posterArgs(i, across, scale);
            NSArray<NSNumber*>* v = [FPEngine posterPlan:d page:page across:across scale:scale paper:localPaper()];
            NSString* t = [NSString stringWithFormat:@"%@: %d \u00D7 %d sheets, %d \u00D7 %d cm", sizes[i], v[0].intValue, v[1].intValue, v[3].intValue / 10, v[4].intValue / 10];
            [b addAction:[UIAlertAction actionWithTitle:t style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [me print:FPPrintPoster binding:0 page:page size:i]; }]];
        }
        [b addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
        b.popoverPresentationController.barButtonItem = me.navigationItem.rightBarButtonItems.firstObject;
        [me presentViewController:b animated:YES completion:nil];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    a.popoverPresentationController.barButtonItem = self.navigationItem.rightBarButtonItems.firstObject;
    [self presentViewController:a animated:YES completion:nil];
}

- (NSData*)printSheets:(FPPrintKind)kind binding:(int)binding page:(int)page size:(int)size {
    FPDoc d = self.document;
    if (!d) return nil;
    const CGSize paper = localPaper();
    if (kind == FPPrintBooklet) return [FPEngine booklet:d binding:binding paper:paper turnBacks:NO];
    if (kind == FPPrintPoster) {
        int across; double scale;
        posterArgs(size, across, scale);
        return [FPEngine poster:d page:page across:across scale:scale paper:paper];
    }
    return [FPEngine printCopy:d];
}

- (void)print:(FPPrintKind)kind binding:(int)binding page:(int)page size:(int)size {
    FPDoc d = self.document;
    if (!d) return;
    NSData* sheets = [self printSheets:kind binding:binding page:page size:size];
    if (!sheets) { [self tell:@"The sheets could not be made." message:nil]; return; }
    NSString* name = [(_current >= 0 ? _tabs[_current].name : @"Feather PDF") stringByDeletingPathExtension];
    UIPrintInfo* info = [UIPrintInfo printInfo];
    info.outputType = UIPrintInfoOutputGeneral;
    info.jobName = [name stringByAppendingString:kind == FPPrintBooklet ? @" (booklet)" : kind == FPPrintPoster ? @" (poster)" : @""];
    if (kind == FPPrintBooklet) { info.duplex = UIPrintInfoDuplexShortEdge; info.orientation = UIPrintInfoOrientationLandscape; }
    _lastPrintJob = info.jobName;
    UIPrintInteractionController* pc = UIPrintInteractionController.sharedPrintController;
    pc.printInfo = info;
    pc.printingItem = sheets;
    UIBarButtonItem* from = self.navigationItem.rightBarButtonItems.firstObject;
    if (UIDevice.currentDevice.userInterfaceIdiom != UIUserInterfaceIdiomPad) [pc presentAnimated:YES completionHandler:nil];
    else if (from) [pc presentFromBarButtonItem:from animated:YES completionHandler:nil];
    else [pc presentFromRect:CGRectMake(self.view.bounds.size.width - 60, 0, 1, 1) inView:self.view animated:YES completionHandler:nil];
}

- (void)share {
    NSURL* f = [self exportFile];
    if (!f) return;
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[f] applicationActivities:nil];
    a.popoverPresentationController.barButtonItem = self.navigationItem.rightBarButtonItems.firstObject;
    [self presentViewController:a animated:YES completion:nil];
}

@end
