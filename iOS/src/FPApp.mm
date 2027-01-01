// Feather PDF for iPhone and iPad: the app, its start screen (open a PDF, the recent documents) and its build check.
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "FPEngine.h"
#import "FPSettings.h"
#import "FPSettingsController.h"
#import "FPUpdater.h"
#import "FPViewer.h"
#import "FPComments.h"
#import "FPReading.h"
#import "FPInvoice.h"
#import "FPUaTags.h"
#import "FPPagesView.h"
#import "FPFiles.h"
#import "FPScan.h"
#include <cmath>

// ---------------------------------------------------------------------------------------------------------------
// The start screen

@interface FPStart : UIViewController <UITableViewDataSource, UITableViewDelegate, UIDocumentPickerDelegate>
@property(nonatomic, readonly) FPViewer* viewer;
- (void)openURL:(NSURL*)url;
- (FPFiles*)showFilesSearching:(nullable NSString*)text;
- (void)openRecent:(FPRecent*)r;
@end

@implementation FPStart {
    FPViewer* _viewer;
    UITableView* _list;
    NSArray<FPRecent*>* _recents;
    UILabel* _empty;
    NSString* _engineProblem;
}

- (FPViewer*)viewer { return _viewer; }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"Feather PDF";
    self.view.backgroundColor = UIColor.systemGroupedBackgroundColor;
    _viewer = [FPViewer new];
    UIBarButtonItem* gear = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"gear"] style:UIBarButtonItemStylePlain target:self action:@selector(settings)];
    gear.accessibilityLabel = @"Settings";
    UIBarButtonItem* about = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"info.circle"] style:UIBarButtonItemStylePlain target:self action:@selector(about)];
    about.accessibilityLabel = @"About Feather PDF";
    UIBarButtonItem* find = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"doc.text.magnifyingglass"] style:UIBarButtonItemStylePlain target:self action:@selector(showFiles)];
    find.accessibilityLabel = @"Search for PDF files on your iPhone";
    self.navigationItem.rightBarButtonItems = @[gear, find, about];   // (right to left: Search next to Settings)

    UIButtonConfiguration* c = [UIButtonConfiguration filledButtonConfiguration];
    c.title = @"Open a PDF";
    c.image = [UIImage systemImageNamed:@"doc.badge.plus"];
    c.imagePadding = 10;
    c.baseBackgroundColor = [UIColor colorWithRed:0.78 green:0.16 blue:0.16 alpha:1];
    c.cornerStyle = UIButtonConfigurationCornerStyleLarge;
    c.contentInsets = NSDirectionalEdgeInsetsMake(14, 20, 14, 20);
    UIButton* open = [UIButton buttonWithConfiguration:c primaryAction:[UIAction actionWithHandler:^(UIAction*) { [self pick]; }]];
    open.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:open];
    UIButtonConfiguration* fc = [UIButtonConfiguration tintedButtonConfiguration];
    fc.title = @"Search for PDF files on your iPhone";
    fc.image = [UIImage systemImageNamed:@"doc.text.magnifyingglass"];
    fc.imagePadding = 10;
    fc.cornerStyle = UIButtonConfigurationCornerStyleLarge;
    fc.contentInsets = NSDirectionalEdgeInsetsMake(12, 20, 12, 20);
    UIButton* files = [UIButton buttonWithConfiguration:fc primaryAction:[UIAction actionWithHandler:^(UIAction*) { [self showFiles]; }]];
    files.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:files];
    // Scan to PDF: Apple's document camera; the PDF is made on the iPhone and opened (FPScan)
    UIButtonConfiguration* sc = [UIButtonConfiguration tintedButtonConfiguration];
    sc.title = @"Scan with the camera";
    sc.image = [UIImage systemImageNamed:@"doc.viewfinder"];
    sc.imagePadding = 10;
    sc.cornerStyle = UIButtonConfigurationCornerStyleLarge;
    sc.contentInsets = NSDirectionalEdgeInsetsMake(12, 20, 12, 20);
    __weak FPStart* weakSelf = self;
    UIButton* scan = [UIButton buttonWithConfiguration:sc primaryAction:[UIAction actionWithHandler:^(UIAction*) {
        FPStart* me = weakSelf;
        if (me) [FPScan scanFrom:me done:^(NSURL* pdf) { if (pdf) [weakSelf openURL:pdf]; }];
    }]];
    scan.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:scan];

    _list = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStyleInsetGrouped];
    _list.dataSource = self; _list.delegate = self;
    _list.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_list];
    _empty = [UILabel new];
    _empty.text = @"Documents you open appear here.\n\nYou can also open a PDF from Files, Mail or Safari: Share, then Feather PDF.";
    _empty.numberOfLines = 0;
    _empty.textAlignment = NSTextAlignmentCenter;
    _empty.textColor = UIColor.secondaryLabelColor;
    _empty.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_empty];
    [NSLayoutConstraint activateConstraints:@[
        [open.topAnchor constraintEqualToAnchor:self.view.safeAreaLayoutGuide.topAnchor constant:16],
        [open.leadingAnchor constraintEqualToAnchor:self.view.readableContentGuide.leadingAnchor],
        [open.trailingAnchor constraintEqualToAnchor:self.view.readableContentGuide.trailingAnchor],
        [files.topAnchor constraintEqualToAnchor:open.bottomAnchor constant:10],
        [files.leadingAnchor constraintEqualToAnchor:self.view.readableContentGuide.leadingAnchor],
        [files.trailingAnchor constraintEqualToAnchor:self.view.readableContentGuide.trailingAnchor],
        [scan.topAnchor constraintEqualToAnchor:files.bottomAnchor constant:10],
        [scan.leadingAnchor constraintEqualToAnchor:self.view.readableContentGuide.leadingAnchor],
        [scan.trailingAnchor constraintEqualToAnchor:self.view.readableContentGuide.trailingAnchor],
        [_list.topAnchor constraintEqualToAnchor:scan.bottomAnchor constant:8],
        [_list.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor], [_list.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
        [_list.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
        [_empty.centerYAnchor constraintEqualToAnchor:self.view.centerYAnchor],
        [_empty.leadingAnchor constraintEqualToAnchor:self.view.readableContentGuide.leadingAnchor],
        [_empty.trailingAnchor constraintEqualToAnchor:self.view.readableContentGuide.trailingAnchor],
    ]];
    _engineProblem = [FPEngine start];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    _recents = FPRecent.list;
    _empty.hidden = _recents.count > 0;
    [_list reloadData];
    self.navigationController.navigationBar.prefersLargeTitles = YES;
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    if (_engineProblem) {
        UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Feather PDF cannot read documents" message:_engineProblem preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:a animated:YES completion:nil];
        _engineProblem = nil;
        return;
    }
    if (![NSProcessInfo.processInfo.arguments containsObject:@"--selftest"]) [FPUpdater checkOnOpen:self];
}

/** The PDF files on the iPhone: search, open, rename, move, duplicate, delete... */
- (FPFiles*)showFiles { return [self showFilesSearching:nil]; }

- (FPFiles*)showFilesSearching:(nullable NSString*)text {
    if (self.presentedViewController) [self dismissViewControllerAnimated:NO completion:nil];
    FPFiles* f = [[FPFiles alloc] initWithSearch:text];
    __weak FPStart* me = self;
    f.openFile = ^(NSURL* u) { [me openURL:u]; };
    self.navigationController.navigationBar.prefersLargeTitles = NO;
    [self.navigationController popToRootViewControllerAnimated:NO];
    [self.navigationController pushViewController:f animated:YES];
    return f;
}

- (void)settings {
    [self presentViewController:[[UINavigationController alloc] initWithRootViewController:[FPSettingsController new]] animated:YES completion:nil];
}

- (void)about {
    FPAboutController* a = [FPAboutController new];
    a.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone target:self action:@selector(closePresented)];
    [self presentViewController:[[UINavigationController alloc] initWithRootViewController:a] animated:YES completion:nil];
}
- (void)closePresented { [self dismissViewControllerAnimated:YES completion:nil]; }

- (void)pick {
    UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypePDF] asCopy:NO];
    p.allowsMultipleSelection = YES;
    p.delegate = self;
    [self presentViewController:p animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController*)c didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    for (NSURL* u in urls) [self openURL:u];
}

/** Shows the viewer (once) and opens the document in a tab there. */
- (void)showViewer {
    if (self.presentedViewController) [self dismissViewControllerAnimated:NO completion:nil];
    UINavigationController* n = self.navigationController;
    if (n.topViewController != _viewer) {
        n.navigationBar.prefersLargeTitles = NO;
        // over the PDF files list when opened from there (back, the house, returns to it); else from the start
        if ([n.viewControllers containsObject:_viewer]) [n popToViewController:_viewer animated:NO];
        else {
            if (![n.topViewController isKindOfClass:FPFiles.class]) [n popToRootViewControllerAnimated:NO];
            [n pushViewController:_viewer animated:YES];
        }
    }
}

- (void)openURL:(NSURL*)url {
    [self showViewer];
    [_viewer loadViewIfNeeded];
    [_viewer openURL:url];
}

- (void)openPath:(NSString*)path {
    [self showViewer];
    [_viewer loadViewIfNeeded];
    [_viewer openPath:path];
}

- (NSInteger)tableView:(UITableView*)t numberOfRowsInSection:(NSInteger)s { return _recents.count; }
- (NSString*)tableView:(UITableView*)t titleForHeaderInSection:(NSInteger)s { return _recents.count ? @"Recent" : nil; }

- (UITableViewCell*)tableView:(UITableView*)t cellForRowAtIndexPath:(NSIndexPath*)ip {
    UITableViewCell* c = [t dequeueReusableCellWithIdentifier:@"r"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"r"];
    FPRecent* r = _recents[ip.row];
    c.textLabel.text = r.name;
    NSString* when = [NSDateFormatter localizedStringFromDate:[NSDate dateWithTimeIntervalSince1970:r.time] dateStyle:NSDateFormatterMediumStyle timeStyle:NSDateFormatterShortStyle];
    c.detailTextLabel.text = r.page > 0 ? [NSString stringWithFormat:@"Page %d · %@", r.page + 1, when] : when;
    c.detailTextLabel.textColor = UIColor.secondaryLabelColor;
    c.imageView.image = [UIImage systemImageNamed:@"doc.richtext"];
    c.imageView.tintColor = [UIColor colorWithRed:0.78 green:0.16 blue:0.16 alpha:1];
    return c;
}

- (void)tableView:(UITableView*)t didSelectRowAtIndexPath:(NSIndexPath*)ip {
    [t deselectRowAtIndexPath:ip animated:YES];
    [self openRecent:_recents[ip.row]];
}

/** A recent document: the file where it is; when it cannot be reached, the copy kept when it was last read, or a
 *  search for it among the PDFs on the iPhone (it may have been moved or renamed). */
- (void)openRecent:(FPRecent*)r {
    NSString* why = nil;
    NSURL* u = [r resolve:&why];
    if (u) { [self openURL:u]; return; }
    NSString* kept = [r keptCopy];
    NSString* msg = [NSString stringWithFormat:@"%@%@", why.length ? [why stringByAppendingString:@"\n\n"] : @"",
                     kept ? @"Feather PDF kept a copy from when you last read it. Or find the file, if it was moved or renamed." : @"Find it, if it was moved or renamed."];
    UIAlertController* a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"%@ is not where it was", r.name] message:msg preferredStyle:UIAlertControllerStyleAlert];
    if (kept) [a addAction:[UIAlertAction actionWithTitle:@"Open the kept copy" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self showViewer];
        [self->_viewer loadViewIfNeeded];
        [self->_viewer openKeptCopy:kept name:r.name page:r.page];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Find it" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self showFilesSearching:r.name.stringByDeletingPathExtension]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Remove from the list" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        [FPRecent remove:r]; [self viewWillAppear:NO]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

- (UISwipeActionsConfiguration*)tableView:(UITableView*)t trailingSwipeActionsConfigurationForRowAtIndexPath:(NSIndexPath*)ip {
    FPRecent* r = _recents[ip.row];
    UIContextualAction* a = [UIContextualAction contextualActionWithStyle:UIContextualActionStyleDestructive title:@"Remove" handler:^(UIContextualAction*, UIView*, void (^done)(BOOL)) {
        [FPRecent remove:r]; [self viewWillAppear:NO]; done(YES); }];
    return [UISwipeActionsConfiguration configurationWithActions:@[a]];
}
@end

// ---------------------------------------------------------------------------------------------------------------
// The build check on a simulator (.github/workflows/ios.yml): opens Documents/in.pdf and goes through the screen as a
// person would (edit mode, a paragraph changed, a highlight, a note, a pen stroke, finding, night colours, undo and redo,
// tabs, the sidebar, full screen, saving; exporting as PowerPoint and pictures, blurring out words, a heading swept with
// the Blur tool and a chart, finding sensitive information and redacting it, Scan to PDF with a picture in place of the
// camera's), writing report.txt, pictures of the screen and saved.pdf, export.pptx, after.pdf and scan.pdf into
// Documents/selftest.

@interface FPSelfTest : NSObject
- (instancetype)initWithStart:(FPStart*)start window:(UIWindow*)window;
- (void)run;
@end

@implementation FPSelfTest {
    FPStart* _start;
    UIWindow* _window;
    NSString* _out;
    NSString* _in;
    NSMutableArray<NSString*>* _lines;
    NSMutableArray* _steps;   // pairs: name, block
    int _fails;
}

- (instancetype)initWithStart:(FPStart*)start window:(UIWindow*)window {
    if ((self = [super init])) {
        _start = start; _window = window;
        NSString* docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
        _in = [docs stringByAppendingPathComponent:@"in.pdf"];
        _out = [docs stringByAppendingPathComponent:@"selftest"];
        _lines = [NSMutableArray array];
        _steps = [NSMutableArray array];
    }
    return self;
}

- (void)check:(NSString*)what ok:(BOOL)ok {
    [_lines addObject:[(ok ? @"ok   " : @"FAIL ") stringByAppendingString:what]];
    if (!ok) _fails++;
    [self write];
}

- (void)note:(NSString*)what { [_lines addObject:[@"note " stringByAppendingString:what]]; }

- (void)write {
    [[_lines componentsJoinedByString:@"\n"] writeToFile:[_out stringByAppendingPathComponent:@"report.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

- (void)shot:(NSString*)name {
    UIGraphicsImageRendererFormat* f = [UIGraphicsImageRendererFormat defaultFormat];
    UIGraphicsImageRenderer* r = [[UIGraphicsImageRenderer alloc] initWithBounds:_window.bounds format:f];
    UIImage* img = [r imageWithActions:^(UIGraphicsImageRendererContext*) { [self->_window drawViewHierarchyInRect:self->_window.bounds afterScreenUpdates:YES]; }];
    [UIImagePNGRepresentation(img) writeToFile:[_out stringByAppendingPathComponent:[name stringByAppendingString:@".png"]] atomically:YES];
}

- (void)step:(NSString*)name do:(void (^)(void))block { [_steps addObject:@[name, [block copy]]]; }
/** A step run once `ready` says so (or after 30 seconds: it then checks what it finds). */
- (void)step:(NSString*)name when:(BOOL (^)(void))ready do:(void (^)(void))block { [_steps addObject:@[name, [block copy], [ready copy]]]; }

/** The steps one after another, each once the pages on screen are drawn (or after a few seconds). */
- (void)next:(NSUInteger)i waited:(double)waited {
    if (i >= _steps.count) { [self finish]; return; }
    FPViewer* v = _start.viewer;
    if ((v.busyNow || (v.document && !v.pagesView.settled)) && waited < (v.busyNow ? 30 : 8)) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.2 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self next:i waited:waited + 0.2]; });
        return;
    }
    if ([_steps[i] count] > 2 && waited < 30) {
        BOOL (^ready)(void) = _steps[i][2];
        if (!ready()) {
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.2 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self next:i waited:waited + 0.2]; });
            return;
        }
    }
    NSString* name = _steps[i][0];
    void (^block)(void) = _steps[i][1];
    @try { block(); } @catch (NSException* e) { [self check:[NSString stringWithFormat:@"%@ (crashed: %@)", name, e.reason] ok:NO]; }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.9 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self next:i + 1 waited:0]; });
}

- (void)finish {
    [_lines addObject:_fails ? [NSString stringWithFormat:@"%d FAILED", _fails] : @"ALL PASSED"];
    [_lines addObject:@"DONE"];
    [self write];
}

- (void)run {
    [NSFileManager.defaultManager removeItemAtPath:_out error:nil];
    [NSFileManager.defaultManager createDirectoryAtPath:_out withIntermediateDirectories:YES attributes:nil error:nil];
    [self write];
    [self shot:@"00-start"];
    FPViewer* v = _start.viewer;
    NSString* append = @"Edited on iPhone.";
    __block FPDoc doc = nullptr;
    __weak FPSelfTest* me = self;
    [self step:@"open" do:^{ [self->_start openPath:self->_in]; }];
    [self step:@"opened" do:^{
        doc = v.document;
        [me check:[NSString stringWithFormat:@"the document opened with %d pages", doc ? [FPEngine pageCount:doc] : 0] ok:doc && [FPEngine pageCount:doc] > 0];
        [me check:@"its pages are drawn" ok:v.pagesView.settled];
        [me check:[NSString stringWithFormat:@"the title shows the file's name (%@)", v.title] ok:[v.title hasSuffix:@"in.pdf"]];
        CGRect tools = [v.toolsView convertRect:v.toolsView.bounds toView:nil];
        CGRect pages = [v.pagesView convertRect:v.pagesView.bounds toView:nil];
        UIEdgeInsets safe = self->_window.safeAreaInsets;
        [me note:[NSString stringWithFormat:@"window %@, safe area top %.0f bottom %.0f, pages %@, tools %@", NSStringFromCGSize(self->_window.bounds.size),
                  safe.top, safe.bottom, NSStringFromCGRect(pages), NSStringFromCGRect(tools)]];
        [me check:@"the pages start below the status bar and the title bar" ok:CGRectGetMinY(pages) >= safe.top];
        [me check:@"the tools are below the pages, clear of the home indicator" ok:CGRectGetMinY(tools) >= CGRectGetMaxY(pages) - 1 && CGRectGetMaxY(tools) <= self->_window.bounds.size.height - safe.bottom + 1];
        [me shot:@"01-open"];
    }];
    [self step:@"edit mode" do:^{
        [v chooseTool:FPToolEditText];
        [me check:@"edit mode outlines the text" ok:[FPEngine editableBlocks:doc page:0].count > 0];
    }];
    [self step:@"edit mode picture" do:^{ [me shot:@"02-edit-mode"]; }];
    [self step:@"edit a paragraph" do:^{
        NSString* why = [v editParagraphAt:0 point:CGPointMake(100, 700) appending:append];
        [me check:[NSString stringWithFormat:@"a paragraph is changed (%@)", why ?: @"done"] ok:why == nil];
        [me check:@"the new words are in the document" ok:[FPEngine find:doc text:append].count > 0];
    }];
    [self step:@"edited picture" do:^{ [me shot:@"03-edited"]; }];
    [self step:@"highlight" do:^{
        NSArray* r = [FPEngine selectionRects:doc page:0 from:CGPointMake(72, 765) to:CGPointMake(250, 765)];
        [me check:@"text is selected for a highlight" ok:r.count > 0];
        [me check:@"the highlight is added" ok:[FPEngine addMarkup:doc page:0 kind:FPMarkupHighlight rects:r color:0xFFEB3B]];
        [me check:@"a note is added" ok:[FPEngine addNote:doc page:0 point:CGPointMake(400, 300) text:@"From the build check"]];
        [v changedDocument];
    }];
    [self step:@"draw" do:^{
        [v chooseTool:FPToolDraw];
        NSMutableArray* pts = [NSMutableArray array];
        for (int k = 0; k <= 12; ++k) [pts addObject:[NSValue valueWithCGPoint:CGPointMake(180 + k * 20, 420 + (k % 2 ? -20 : 20))]];
        [(id<FPPagesDelegate>)v pagesStroke:0 points:pts];
        NSString* kind = nil;
        const int i = [FPEngine annotAt:doc page:0 point:CGPointMake(300, 420) kind:&kind comment:nil];
        [me check:[NSString stringWithFormat:@"a pen stroke becomes a drawing on the page (%@)", kind ?: @"none"] ok:i >= 0 && [kind isEqualToString:@"drawing"]];
        [v chooseTool:FPToolRead];
    }];
    [self step:@"annotated picture" do:^{ [me shot:@"04-annotated"]; }];
    // ---- comments: replies (to a reply too), resolved, filters, as on the desktop apps and Android ----
    __block FPCommentsController* comments = nil;
    __block int noteObject = -1;
    [self step:@"comments" do:^{
        comments = [v showComments];
        [me check:[NSString stringWithFormat:@"the comments are listed (%lu of %d)", (unsigned long)comments.shown.count, comments.total]
               ok:comments && comments.shown.count == 3 && comments.total == 3];
        for (FPComment* c in comments.shown) if ([c.kind isEqualToString:@"Note"]) noteObject = c.object;
        [me check:@"the note is among them" ok:noteObject > 0];
        FPCommentsController.reviewer = @"Tester";
        [me check:@"a reply" ok:[FPEngine commentReply:doc object:noteObject author:@"Tester" text:@"Seen on iPhone"]];
        int replyObject = -1;
        for (FPComment* c in [FPEngine comments:doc filter:[[FPCommentFilter alloc] init] authors:nil kinds:nil total:nil])
            if (c.object == noteObject && c.replies.count == 1) replyObject = c.replies[0].object;
        [me check:@"a reply to the reply" ok:replyObject > 0 && [FPEngine commentReply:doc object:replyObject author:@"Asha" text:@"Thanks"]];
        [me check:@"resolved" ok:[FPEngine commentResolve:doc object:noteObject resolved:YES author:@"Tester"]];
        [v changedDocument];
        FPCommentsController.filter.status = 2;   // resolved
        [comments reload];
        [me check:[NSString stringWithFormat:@"filter resolved: the note alone (%lu)", (unsigned long)comments.shown.count]
               ok:comments.shown.count == 1 && comments.shown[0].object == noteObject && comments.shown[0].replies.count == 2 && comments.shown[0].resolved];
        FPCommentsController.filter.status = 1;   // open
        [comments reload];
        [me check:@"filter open: the highlight and the drawing" ok:comments.shown.count == 2];
        FPCommentsController.filter.status = 0;
        FPCommentsController.filter.words = @"iphone";
        [comments reload];
        [me check:@"filter by words in a reply" ok:comments.shown.count == 1];
        FPCommentsController.filter.words = @"";
        FPCommentsController.filter.author = @"Asha";
        [comments reload];
        [me check:@"filter by who replied" ok:comments.shown.count == 1];
        FPCommentsController.filter.author = @"";
        [comments reload];
        NSString* md = [FPEngine commentSummary:doc filter:FPCommentsController.filter];
        [me check:@"the review summary" ok:[md containsString:@"**Resolved:** 1"] && [md containsString:@"Seen on iPhone"]];
    }];
    [self step:@"comments picture" do:^{ [me shot:@"04-comments"]; }];
    [self step:@"a comment's thread" do:^{
        NSInteger row = -1;
        for (NSInteger i = 0; i < (NSInteger)comments.shown.count; ++i) if (comments.shown[(NSUInteger)i].object == noteObject) row = i;
        [comments openThreadAt:row];
    }];
    [self step:@"thread picture" do:^{
        [me shot:@"04-comments-thread"];
        [v dismissViewControllerAnimated:NO completion:nil];
        comments = nil;
    }];
    // ---- Apple Pencil: its pressure kept; once it has drawn, fingers and a resting hand move the pages ----
    [self step:@"draw with Apple Pencil" do:^{
        [v chooseTool:FPToolDraw];
        FPPagesView* pv = v.pagesView;
        const BOOL was = pv.pencilOnly;
        pv.pencilOnly = NO;
        [me check:@"without a Pencil: a finger draws, two fingers move the pages" ok:pv.drawingTakesFingers && pv.fingersToScroll == 2];
        pv.pencilOnly = YES;   // as after the Pencil's first touch (the Simulator has no Pencil)
        [me check:@"with a Pencil: only it draws; a finger or a resting hand moves the pages" ok:!pv.drawingTakesFingers && pv.fingersToScroll == 1];
        NSMutableArray* pts = [NSMutableArray array];
        NSMutableArray* pr = [NSMutableArray array];
        for (int k = 0; k <= 12; ++k) {
            [pts addObject:[NSValue valueWithCGPoint:[pv viewPointOf:CGPointMake(180 + k * 20, 560) page:0]]];
            [pr addObject:@(k <= 6 ? 0.1 + k * 0.15 : 1.0 - (k - 6) * 0.13)];
        }
        [pv endStroke:0 viewPoints:pts pressure:pr];
        NSString* kind = nil;
        const int i = [FPEngine annotAt:doc page:0 point:CGPointMake(300, 560) kind:&kind comment:nil];
        [me check:[NSString stringWithFormat:@"the Pencil's stroke with its pressure becomes a drawing (%@)", kind ?: @"none"] ok:i >= 0 && [kind isEqualToString:@"drawing"]];
        pv.pencilOnly = was;
        [v chooseTool:FPToolRead];
    }];
    // ---- reading mode: the text reflowed to the screen, at a size of the reader's choosing ----
    __block FPReadingController* reading = nil;
    [self step:@"reading mode" do:^{ reading = [v showReading]; }];
    [self step:@"reading mode read" when:^BOOL { return reading.loaded; } do:^{
        NSArray<FPReadingBlock*>* b = reading.blocks;
        BOOL edited = NO;
        for (FPReadingBlock* x in b) if ([x.text containsString:append]) edited = YES;
        [me check:[NSString stringWithFormat:@"the pages' text reflowed (%lu blocks)", (unsigned long)b.count] ok:reading.loaded && b.count >= 3];
        [me check:@"the edited paragraph is in it" ok:edited];
    }];
    [self step:@"reading picture" do:^{ [me shot:@"07-reading"]; }];
    [self step:@"larger text" do:^{
        const CGFloat was = reading.textSize;
        reading.textSize = was + 6;
        [me check:[NSString stringWithFormat:@"the text made larger (%.0f)", reading.textSize] ok:reading.textSize == was + 6];
    }];
    [self step:@"larger text picture" do:^{
        [me shot:@"07-reading-larger"];
        reading.textSize = reading.textSize - 6;
        [v dismissViewControllerAnimated:NO completion:nil];
        reading = nil;
    }];
    // ---- e-invoices: one made of an ordinary invoice, opened, then read back and checked ----
    NSString* invoice = [[_in stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"invoice.pdf"];
    if ([NSFileManager.defaultManager fileExistsAtPath:invoice]) {
        __block FPInvoiceController* inv = nil;
        __block NSInteger tabsBefore = 0;
        [self step:@"e-invoice: an ordinary invoice" do:^{ tabsBefore = v.tabCount; [v openPath:invoice]; }];
        [self step:@"e-invoice form" when:^BOOL { return v.tabCount == tabsBefore + 1 && v.document != NULL && v.document != doc; } do:^{
            inv = [v showInvoice];
            [me check:[NSString stringWithFormat:@"no e-invoice inside, the form offered (%@)", inv.shown.count > 5 ? inv.shown[5] : @""]
                   ok:inv.shown.count == 7 && [inv.shown[0] isEqualToString:@"0"]];
        }];
        [self step:@"e-invoice form read" when:^BOOL { return inv.isViewLoaded; } do:^{
            NSString* t = inv.textView.text;
            [me check:@"the invoice's fields and its three lines read" ok:[t containsString:@"Invoice number: 2024-017\n"] && [t componentsSeparatedByString:@"\nLine: "].count == 4];
            [me shot:@"08-einvoice-form"];
        }];
        [self step:@"e-invoice made" do:^{
            NSString* made = [inv makeNow];
            [me check:@"made and opened in a tab" ok:made != nil];
            if (made) [NSFileManager.defaultManager copyItemAtPath:made toPath:[self->_out stringByAppendingPathComponent:@"einvoice.pdf"] error:nil];
            inv = nil;
        }];
        [self step:@"e-invoice read back" when:^BOOL { return v.tabCount == tabsBefore + 2 && v.presentedViewController == nil && v.document != NULL; } do:^{
            inv = [v showInvoice];
            NSArray<NSString*>* s = inv.shown;
            [me check:[NSString stringWithFormat:@"an e-invoice inside, nothing wrong (%@)", s.count > 5 ? s[5] : @""]
                   ok:s.count == 7 && [s[0] isEqualToString:@"1"] && [s[1] isEqualToString:@"1"] && [s[2] isEqualToString:@"0"]];
        }];
        [self step:@"e-invoice picture" when:^BOOL { return inv.isViewLoaded; } do:^{
            [me shot:@"08-einvoice"];
            [v dismissViewControllerAnimated:NO completion:nil];
            inv = nil;
            [v closeTab:v.tabCount - 1];
            [v closeTab:v.tabCount - 1];
            [v switchToTab:0];
            [me check:@"back to the first document" ok:v.tabCount == tabsBefore && v.document == doc];
        }];
    }
    // ---- accessible PDFs (PDF/UA): the tags plan, a picture described, tagged, the report opened, the tagged file kept ----
    NSString* uaPath = [[_in stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"ua.pdf"];
    if ([NSFileManager.defaultManager fileExistsAtPath:uaPath]) {
        __block FPUaTagsController* ua = nil;
        __block NSInteger tabsBefore = 0;
        __block FPDoc uaDoc = NULL;
        [self step:@"pdf/ua: an untagged report" do:^{ tabsBefore = v.tabCount; [v openPath:uaPath]; }];
        [self step:@"pdf/ua plan" when:^BOOL { return v.tabCount == tabsBefore + 1 && v.document != NULL && v.document != doc; } do:^{
            uaDoc = v.document;
            ua = [v showUaTags];
            NSArray<NSString*>* p = ua.plan;
            [me check:[NSString stringWithFormat:@"its plan: 11 parts, a picture without a description, not PDF/UA (%@)", p.count == 6 ? [[p subarrayWithRange:NSMakeRange(1, 5)] componentsJoinedByString:@" "] : @""]
                   ok:p.count == 6 && [p[1] isEqualToString:@"11"] && [p[3] isEqualToString:@"1"] && [p[5] isEqualToString:@"0"] && [p[0] containsString:@"#7 Figure:\n"]];
        }];
        [self step:@"pdf/ua plan shown" when:^BOOL { return ua.isViewLoaded; } do:^{
            [me shot:@"09-pdfua-plan"];
            ua.textView.text = [ua.textView.text stringByReplacingOccurrencesOfString:@"#7 Figure:\n" withString:@"#7 Figure: A bar chart: incidents fell in each quarter\n"];
            const BOOL tagged = [ua tagNow];
            NSArray<NSString*>* r = ua.result;
            [me check:[NSString stringWithFormat:@"tagged: %@ parts, %@ picture (%@ described); still not met: %@", r.count == 8 ? r[2] : @"", r.count == 8 ? r[4] : @"",
                                                  r.count == 8 ? r[5] : @"", r.count == 8 ? r[7] : (r.count > 1 ? r[1] : @"")]
                   ok:tagged && r.count == 8 && [r[5] isEqualToString:@"1"] && [FPEngine isModified:uaDoc]];
            NSData* bytes = [FPEngine bytesToSave:uaDoc];
            if (bytes) [bytes writeToFile:[self->_out stringByAppendingPathComponent:@"ua-tagged.pdf"] atomically:YES];
        }];
        [self step:@"pdf/ua report" when:^BOOL { return v.tabCount == tabsBefore + 2 && v.presentedViewController == nil && v.document != NULL; } do:^{
            [me shot:@"09-pdfua-report"];
            [me check:@"the PDF/UA report opens in a tab" ok:v.document != uaDoc];
            ua = nil;
            [v closeTab:v.tabCount - 1];
            [FPEngine markSaved:uaDoc];
            [v closeTab:v.tabCount - 1];
            [v switchToTab:0];
            [me check:@"back to the first document" ok:v.tabCount == tabsBefore && v.document == doc];
        }];
    }
    [self step:@"find" do:^{
        [v runSearch:@"Edited"];
        [me check:[NSString stringWithFormat:@"finding shows the matches (%lu)", (unsigned long)v.pagesView.matches.count] ok:v.pagesView.matches.count > 0];
    }];
    [self step:@"found picture" do:^{ [me shot:@"05-found"]; }];
    [self step:@"night colours" do:^{ v.pagesView.colours = FPColoursNight; }];
    [self step:@"night picture" do:^{ [me shot:@"06-night"]; v.pagesView.colours = FPColoursNormal; }];
    [self step:@"undo and redo" do:^{
        [me check:@"undo" ok:[FPEngine undo:doc]];
        [me check:@"redo" ok:[FPEngine redo:doc]];
        [v changedDocument];
    }];
    [self step:@"tabs" do:^{
        [me check:@"one tab, shown in the tab strip" ok:v.tabCount == 1 && !v.tabBarView.hidden && v.tabBarView.bounds.size.height > 0];
        NSString* second = [self->_out stringByAppendingPathComponent:@"second.pdf"];
        [NSFileManager.defaultManager copyItemAtPath:self->_in toPath:second error:nil];
        [v openPath:second];
    }];
    [self step:@"a second tab" do:^{
        [me check:@"a second document opens in a second tab" ok:v.tabCount == 2 && v.currentTab == 1 && v.document != doc];
        [me shot:@"10-two-tabs"];
        [v switchToTab:0];
        [me check:@"the first tab shows its own document again" ok:v.currentTab == 0 && v.document == doc];
        [v closeTab:1];
        [me check:@"closing the second tab leaves the first" ok:v.tabCount == 1 && v.document == doc];
        [v setSidebar:YES];
    }];
    [self step:@"sidebar" do:^{ [me check:@"the sidebar is shown" ok:!v.sidebarView.hidden && v.sidebarView.bounds.size.width > 50]; }];
    [self step:@"sidebar thumbnails" do:^{
        [me check:[NSString stringWithFormat:@"page thumbnails are drawn (%ld)", (long)v.thumbnailsDrawn] ok:v.thumbnailsDrawn > 0];
        [me shot:@"11-sidebar"];
        [v setSidebar:NO];
        [v setFullScreen:YES];
    }];
    [self step:@"full screen" do:^{
        [me check:@"full screen: the title bar, tabs and tools are hidden" ok:v.fullScreen && v.navigationController.navigationBarHidden && v.tabBarView.hidden && v.toolsView.superview.hidden];
        [me shot:@"12-full-screen"];
        [v setFullScreen:NO];
        [me check:@"and shown again" ok:!v.fullScreen && !v.navigationController.navigationBarHidden && !v.tabBarView.hidden];
    }];
    [self step:@"save" do:^{
        NSData* bytes = [FPEngine bytesToSave:doc];
        [me check:@"the document is written" ok:bytes.length > 500];
        [bytes writeToFile:[self->_out stringByAppendingPathComponent:@"saved.pdf"] atomically:YES];
        [FPEngine markSaved:doc];
        [me check:@"then it is not modified" ok:![FPEngine isModified:doc]];
    }];
    // ---- printing: the sheets handed to the system's print window (saved here for the check to read), then the window ----
    [self step:@"print sheets" do:^{
        NSString* o = self->_out;
        NSData* b = [v printSheets:FPPrintBooklet binding:0 page:0 size:0];
        [me check:@"a booklet's sheets are made" ok:b.length > 500];
        [b writeToFile:[o stringByAppendingPathComponent:@"booklet.pdf"] atomically:YES];
        NSData* p = [v printSheets:FPPrintPoster binding:0 page:0 size:0];
        [me check:@"a poster's sheets are made" ok:p.length > 500];
        [p writeToFile:[o stringByAppendingPathComponent:@"poster.pdf"] atomically:YES];
        NSData* c = [v printSheets:FPPrintPlain binding:0 page:0 size:0];
        [me check:@"the pages as they print" ok:c.length > 500];
        [c writeToFile:[o stringByAppendingPathComponent:@"print.pdf"] atomically:YES];
    }];
    [self step:@"print window" do:^{ [v print:FPPrintBooklet binding:0 page:0 size:0]; }];
    [self step:@"print window picture" do:^{
        [me check:[NSString stringWithFormat:@"the print window is opened for the booklet (%@)", v.lastPrintJob] ok:[v.lastPrintJob hasSuffix:@"(booklet)"]];
        [me shot:@"09-print"];
        [UIPrintInteractionController.sharedPrintController dismissAnimated:NO];
    }];
    // ---- as on Windows, macOS and Android: export, Blur out, sensitive information and redaction, Scan to PDF ----
    __block NSArray<NSURL*>* exported = @[];
    [self step:@"export as PowerPoint" do:^{ [v exportAs:FPExportPowerPoint ext:@"pptx" then:^(NSArray<NSURL*>* f) { exported = f; }]; }];
    [self step:@"exported PowerPoint" do:^{
        NSURL* f = exported.firstObject;
        NSNumber* size = nil;
        [f getResourceValue:&size forKey:NSURLFileSizeKey error:nil];
        [me check:[NSString stringWithFormat:@"export as PowerPoint makes a .pptx (%@, %@ bytes)", f.lastPathComponent, size] ok:exported.count == 1 && [f.pathExtension isEqualToString:@"pptx"] && size.longLongValue > 3000];
        if (f) [NSFileManager.defaultManager copyItemAtURL:f toURL:[NSURL fileURLWithPath:[self->_out stringByAppendingPathComponent:@"export.pptx"]] error:nil];
        [v exportAs:FPExportJPEG ext:@"jpg" then:^(NSArray<NSURL*>* f2) { exported = f2; }];
    }];
    [self step:@"exported pictures" do:^{
        BOOL jpgs = exported.count == (NSUInteger)[FPEngine pageCount:doc];
        for (NSURL* u in exported) jpgs = jpgs && [u.pathExtension isEqualToString:@"jpg"];
        [me check:[NSString stringWithFormat:@"export as pictures: one JPEG for each page (%lu)", (unsigned long)exported.count] ok:jpgs];
    }];
    [self step:@"find and blur out" do:^{
        NSArray<FPArea*>* areas = [FPEngine blurFind:doc words:@"new shop"];
        [me check:[NSString stringWithFormat:@"the words to blur out are found (%lu)", (unsigned long)areas.count] ok:areas.count == 1];
        [v blurOut:areas what:@"new shop"];
    }];
    [self step:@"blurred words" do:^{
        [me check:@"the blurred words are gone from the text" ok:[FPEngine find:doc text:@"new shop"].count == 0];
        [me check:@"the rest of that line is still text" ok:[FPEngine find:doc text:@"opened in March"].count > 0];
        [v chooseTool:FPToolBlur];
        [(id<FPPagesDelegate>)v pagesSwept:0 from:CGPointMake(72, 765) to:CGPointMake(250, 765)];   // the heading, with the Blur tool
    }];
    [self step:@"blur tool" do:^{
        const NSUInteger left = [FPEngine find:doc text:@"Quarterly Report"].count;
        [me check:[NSString stringWithFormat:@"the heading swept with the Blur tool is blurred out (%lu left: the footer's)", (unsigned long)left] ok:left == 1];
        int kind = -1;
        FPArea* chart = [FPEngine objectAt:doc page:0 point:CGPointMake(110, 500) kind:&kind];
        [me check:[NSString stringWithFormat:@"a tap on the chart finds the drawing (kind %d)", kind] ok:chart != nil];
        if (chart) [v blurOut:@[[FPArea page:0 box:CGRectInset(chart.box, -0.5, -0.5)]] what:@"the chart"];
    }];
    [self step:@"blurred picture" do:^{
        [me shot:@"15-blurred"];
        [v chooseTool:FPToolRead];
        [me check:@"a text box with an e-mail address and a phone number is added"
               ok:[FPEngine addText:doc page:1 point:CGPointMake(72, 600) text:@"Write to asha.rao@example.com or call +91 98450 12345." size:12 color:0]];
        [v changedDocument];
    }];
    [self step:@"sensitive information" do:^{
        NSArray<NSString*>* found = [FPEngine findSensitive:doc];
        [me note:[@"found: " stringByAppendingString:[[found componentsJoinedByString:@" | "] stringByReplacingOccurrencesOfString:@"\t" withString:@" "]]];
        BOOL mail = NO, phone = NO;
        for (NSString* f in found) { mail = mail || [f containsString:@"asha.rao@example.com"]; phone = phone || [f containsString:@"98450"]; }
        [me check:@"the e-mail address is found" ok:mail];
        [me check:@"the phone number is found" ok:phone];
        const int n = [FPEngine markSensitive:doc chosen:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(0, found.count)]];
        [me check:[NSString stringWithFormat:@"each finding is marked (%d)", n] ok:n == (int)found.count];
        [v changedDocument];
        [v.pagesView goToPage:1];
    }];
    [self step:@"marked" do:^{
        [me check:[NSString stringWithFormat:@"the marks are shown on the page (%lu)", (unsigned long)v.pagesView.redactions.count] ok:v.pagesView.redactions.count >= 2];
        [me shot:@"16-marked"];
        [v applyRedactionsAsking:NO];
    }];
    [self step:@"redacted" do:^{
        [me check:@"redacted: the e-mail address is gone" ok:[FPEngine find:doc text:@"example.com"].count == 0];
        [me check:@"redacted: the phone number is gone" ok:[FPEngine find:doc text:@"98450"].count == 0];
        [me check:@"and the marks are cleared" ok:[FPEngine redactionMarks:doc].count == 0 && v.pagesView.redactions.count == 0];
        [me shot:@"17-redacted"];
        [[FPEngine bytesToSave:doc] writeToFile:[self->_out stringByAppendingPathComponent:@"after.pdf"] atomically:YES];
        // Scan to PDF, the document camera's pages given as pictures (the simulator has no camera): a page, a little dim
        UIGraphicsImageRendererFormat* f = [UIGraphicsImageRendererFormat defaultFormat];
        f.scale = 1; f.opaque = YES;
        UIImage* page = [[[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(1240, 1754) format:f] imageWithActions:^(UIGraphicsImageRendererContext* c) {
            [[UIColor colorWithRed:0.96 green:0.95 blue:0.93 alpha:1] setFill];
            UIRectFill(CGRectMake(0, 0, 1240, 1754));
            [@"Delivery note 4471" drawAtPoint:CGPointMake(110, 120) withAttributes:@{NSFontAttributeName: [UIFont boldSystemFontOfSize:60]}];
            [[UIColor colorWithWhite:0.3 alpha:1] setFill];
            for (int i = 0; i < 14; ++i) UIRectFill(CGRectMake(110, 280 + i * 90, 280 + (i * 67) % 700, 30));
        }];
        [FPScan makePdf:@[page] done:^(NSURL* pdf, NSString* why) {
            [me check:[NSString stringWithFormat:@"the scanned page is made a PDF (%@)", why ?: pdf.lastPathComponent] ok:pdf != nil];
            if (pdf) [v openURL:pdf];
        }];
    }];
    // (made and read in the background, then opened in a tab of its own)
    [self step:@"scan to PDF" when:^BOOL { return v.tabCount == 2 && v.document != doc && v.pagesView.settled; } do:^{
        FPDoc scan = v.document;
        const CGSize size = scan ? [FPEngine pageSize:scan page:0] : CGSizeZero;
        [me check:[NSString stringWithFormat:@"the scan opens in a new tab: one page (%d)", scan ? [FPEngine pageCount:scan] : 0] ok:v.tabCount == 2 && scan != doc && [FPEngine pageCount:scan] == 1];
        [me check:[NSString stringWithFormat:@"the page is the size of A4 (%@)", NSStringFromCGSize(size)] ok:std::fabs(size.height - 842) < 12 && std::fabs(size.width - 595) < 40];
        [me check:[NSString stringWithFormat:@"its name says it is a scan (%@)", v.title] ok:[v.title containsString:@"Scan "]];
        [[FPEngine bytesToSave:scan] writeToFile:[self->_out stringByAppendingPathComponent:@"scan.pdf"] atomically:YES];
        [me shot:@"18-scan"];
        if (v.tabCount == 2) [v closeTab:1];
    }];
    // ---- as on Windows, macOS and Android: a tab's Rename File, with a name made from the document ----
    NSString* renameMe = [_out stringByAppendingPathComponent:@"rename-me.pdf"];
    NSFileManager* fm = NSFileManager.defaultManager;
    [self step:@"rename a tab's file" when:^BOOL { return v.tabCount == 1; } do:^{
        [fm removeItemAtPath:renameMe error:nil];
        [fm copyItemAtPath:self->_in toPath:renameMe error:nil];
        [v openPath:renameMe];
    }];
    [self step:@"renamed" when:^BOOL { return v.tabCount == 2 && v.pagesView.settled; } do:^{
        NSArray<NSString*>* names = [FPEngine suggestedNames:v.document];
        [me check:[NSString stringWithFormat:@"names are made from the document (%@)", [names componentsJoinedByString:@" | "]] ok:names.count > 0];
        NSString* want = names.firstObject ?: @"Renamed";
        NSString* to = [self->_out stringByAppendingPathComponent:[want stringByAppendingString:@".pdf"]];
        [fm removeItemAtPath:to error:nil];
        __block NSString* problem = @"never answered";
        [v renameShownTo:want done:^(NSString* p) { problem = p; }];
        [me check:[NSString stringWithFormat:@"the file has the name picked, the tab and title follow (%@; %@)", v.title, problem ?: @"ok"]
               ok:!problem && [fm fileExistsAtPath:to] && ![fm fileExistsAtPath:renameMe] && [v.title isEqualToString:to.lastPathComponent] && v.tabCount == 2];
        [fm copyItemAtPath:self->_in toPath:renameMe error:nil];
        __block NSString* clash = nil;
        [v renameShownTo:@"rename-me" done:^(NSString* p) { clash = p; }];
        [me check:[NSString stringWithFormat:@"another file of that name is never replaced (%@)", clash ?: @"renamed"]
               ok:[clash containsString:@"already"] && [fm fileExistsAtPath:to] && [fm fileExistsAtPath:renameMe] && [v.title isEqualToString:to.lastPathComponent]];
        [v closeTab:1];
        [fm removeItemAtPath:to error:nil];
        [fm removeItemAtPath:renameMe error:nil];
    }];
    [self step:@"settings" do:^{
        UINavigationController* n = [[UINavigationController alloc] initWithRootViewController:[FPSettingsController new]];
        [v presentViewController:n animated:NO completion:nil];
    }];
    [self step:@"settings picture" do:^{
        [me shot:@"08-settings"];
        [v dismissViewControllerAnimated:NO completion:nil];
    }];
    // the PDF files on the iPhone: found in folders and sub-folders, searched, renamed, duplicated, moved, copied, deleted
    NSURL* lib = FPPlaces.library;
    NSURL* work = [lib URLByAppendingPathComponent:@"Work"];
    NSURL* sub = [work URLByAppendingPathComponent:@"Old"];
    __block FPFiles* files = nil;
    auto exists = ^BOOL(NSURL* u) { return [fm fileExistsAtPath:u.path]; };
    [self step:@"file manager" do:^{
        [fm createDirectoryAtURL:sub withIntermediateDirectories:YES attributes:nil error:nil];
        [fm copyItemAtPath:self->_in toPath:[work URLByAppendingPathComponent:@"Report A.pdf"].path error:nil];
        [fm copyItemAtPath:self->_in toPath:[sub URLByAppendingPathComponent:@"Budget B.pdf"].path error:nil];
        [@"not a PDF" writeToURL:[work URLByAppendingPathComponent:@"notes.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        files = [self->_start showFilesSearching:nil];
    }];
    [self step:@"files found" do:^{
        NSMutableSet* names = [NSMutableSet set];
        for (FPFileItem* it in files.found) [names addObject:it.name];
        [me note:[NSString stringWithFormat:@"found %@", [[names allObjects] componentsJoinedByString:@", "]]];
        [me check:@"the PDFs in folders and sub-folders are found" ok:[names containsObject:@"in.pdf"] && [names containsObject:@"Report A.pdf"] && [names containsObject:@"Budget B.pdf"]];
        [me check:@"only PDFs" ok:![names containsObject:@"notes.txt"]];
        [me shot:@"13-files"];
        [files setSearchText:@"budget"];
        [me check:[NSString stringWithFormat:@"searching by name (%lu shown)", (unsigned long)files.shown.count] ok:files.shown.count == 1 && [files.shown.firstObject.name isEqualToString:@"Budget B.pdf"]];
        [me shot:@"14-files-search"];
        [files setSearchText:@""];
    }];
    [self step:@"file operations" do:^{
        NSURL* a = [work URLByAppendingPathComponent:@"Report A.pdf"];
        NSURL* renamed = nil, *dup = nil, *moved = nil, *copied = nil;
        NSString* w = [FPFiles rename:a to:@"Report final" result:&renamed];
        [me check:[NSString stringWithFormat:@"rename (%@)", w ?: renamed.lastPathComponent] ok:!w && exists([work URLByAppendingPathComponent:@"Report final.pdf"]) && !exists(a)];
        w = [FPFiles duplicate:renamed result:&dup];
        [me check:[NSString stringWithFormat:@"duplicate (%@)", w ?: dup.lastPathComponent] ok:!w && [dup.lastPathComponent isEqualToString:@"Report final copy.pdf"] && exists(dup)];
        w = [FPFiles move:[sub URLByAppendingPathComponent:@"Budget B.pdf"] into:lib result:&moved];
        [me check:[NSString stringWithFormat:@"move into Feather PDF's folder (%@)", w ?: moved.path.lastPathComponent] ok:!w && exists([lib URLByAppendingPathComponent:@"Budget B.pdf"]) && !exists([sub URLByAppendingPathComponent:@"Budget B.pdf"])];
        w = [FPFiles makeCopy:moved into:work result:&copied];
        [me check:@"copy to a folder" ok:!w && exists([work URLByAppendingPathComponent:@"Budget B.pdf"]) && exists(moved)];
        w = [FPFiles remove:dup];
        [me check:@"delete" ok:!w && !exists(dup)];
        [files rescan];
    }];
    [self step:@"files again" do:^{
        NSMutableArray* names = [NSMutableArray array];
        for (FPFileItem* it in files.found) [names addObject:it.name];
        [me check:@"the list shows the changes" ok:[names containsObject:@"Report final.pdf"] && ![names containsObject:@"Report final copy.pdf"] && ![names containsObject:@"Report A.pdf"]];
    }];
    // Recent: opens the file again; follows a rename; a file deleted behind Feather PDF's back opens from the kept copy
    NSURL* recentFile = [work URLByAppendingPathComponent:@"Report final.pdf"];
    __block NSInteger tabsBefore = 0;
    [self step:@"recent: open" do:^{ tabsBefore = v.tabCount; files.openFile(recentFile); }];
    for (int k = 0; k < 4; ++k) [self step:@"recent: opening" do:^{}];   // (read in the background, then opened)
    [self step:@"recent: listed" do:^{
        [me note:[NSString stringWithFormat:@"tabs %ld -> %ld; recent %lu", (long)tabsBefore, (long)v.tabCount, (unsigned long)FPRecent.list.count]];
        for (FPRecent* e in FPRecent.list) {
            NSString* w = nil;
            NSURL* x = [e resolve:&w];
            [me note:[NSString stringWithFormat:@"recent %@: bookmark %lu bytes, kept %@, resolves to %@ (%@)", e.name, (unsigned long)e.bookmark.length,
                      e.keptName.length ? e.keptName : @"-", x.path ?: @"nothing", w ?: @""]];
        }
        FPRecent* r = FPRecent.list.firstObject;
        NSURL* u = [r resolve:nil];
        [me check:[NSString stringWithFormat:@"the document is in Recent and opens again (%@)", u.lastPathComponent ?: @"not reached"] ok:u && [u.lastPathComponent isEqualToString:@"Report final.pdf"]];
        NSURL* to = nil;
        [FPFiles rename:recentFile to:@"Report signed" result:&to];
        NSURL* again = [FPRecent.list.firstObject resolve:nil];
        [me check:[NSString stringWithFormat:@"renamed in the file manager, Recent follows it (%@)", again.lastPathComponent ?: @"lost"] ok:[again.lastPathComponent isEqualToString:@"Report signed.pdf"]];
        [fm removeItemAtURL:to error:nil];   // (as another app would)
        NSString* why = nil;
        FPRecent* gone = FPRecent.list.firstObject;
        [me check:@"deleted elsewhere: Recent says so" ok:[gone resolve:&why] == nil];
        [me check:@"and has the copy kept when it was read" ok:gone.keptCopy != nil];
        const NSInteger before = v.tabCount;
        [v openKeptCopy:gone.keptCopy ?: @"" name:gone.name page:0];
        [me check:@"the kept copy opens" ok:v.tabCount == before + 1];
    }];
    // a new version: downloaded and checked (its size and fingerprint); a damaged download is refused
    [self step:@"update download" do:^{
        NSString* fake = [lib.path stringByAppendingPathComponent:@"fake.ipa"];
        [[@"Feather PDF update" dataUsingEncoding:NSUTF8StringEncoding] writeToFile:fake atomically:YES];
        NSString* sha = @"62a9a8d9ac0f2a52dfa0aa0e0b8b13a95c3a6c0e8c0f0d0b3d45b5a8b0b0e4d2";   // (not its own: refused)
        [FPUpdater download:[NSURL fileURLWithPath:fake].absoluteString version:@"9.9.9" size:18 sha256:sha then:^(NSString* file, NSString* error) {
            [me check:[NSString stringWithFormat:@"a download that is not the published file is refused (%@)", error ?: @"accepted"] ok:file == nil && error != nil];
            [FPUpdater download:[NSURL fileURLWithPath:fake].absoluteString version:@"9.9.9" size:18 sha256:@"" then:^(NSString* file2, NSString* error2) {
                [me check:[NSString stringWithFormat:@"a good download is kept in Updates (%@)", error2 ?: file2.lastPathComponent]
                       ok:file2 && [NSFileManager.defaultManager fileExistsAtPath:file2] && [file2 containsString:@"/Updates/"]];
            }];
        }];
    }];
    [self step:@"update download done" do:^{}];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.6 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self next:0 waited:0]; });
}
@end

// ---------------------------------------------------------------------------------------------------------------
// The app

@interface FPAppDelegate : UIResponder <UIApplicationDelegate>
@property(nonatomic, strong) UIWindow* window;
@end

@implementation FPAppDelegate {
    FPStart* _start;
    NSMutableArray<NSURL*>* _pending;
    FPSelfTest* _test;
}

- (BOOL)application:(UIApplication*)app didFinishLaunchingWithOptions:(NSDictionary*)options {
    _pending = [NSMutableArray array];
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    _start = [FPStart new];
    UINavigationController* n = [[UINavigationController alloc] initWithRootViewController:_start];
    n.navigationBar.prefersLargeTitles = YES;
    self.window.rootViewController = n;
    self.window.tintColor = [UIColor colorWithRed:0.78 green:0.16 blue:0.16 alpha:1];
    [self.window makeKeyAndVisible];
    [FPSettings applyTheme];
    [FPPlaces activate];   // the folders chosen for searching: their permission, for the files found there
    if ([NSProcessInfo.processInfo.arguments containsObject:@"--selftest"]) {
        _test = [[FPSelfTest alloc] initWithStart:_start window:self.window];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self->_test run]; });
    }
    return YES;
}

/** A PDF from Files, Mail, Safari (Share, then Feather PDF) or "Open in". */
- (BOOL)application:(UIApplication*)app openURL:(NSURL*)url options:(NSDictionary<UIApplicationOpenURLOptionsKey, id>*)options {
    if (!url.isFileURL) return NO;
    [_start loadViewIfNeeded];
    // "Copy to Feather PDF" (not opened in place): iOS puts a copy in Documents/Inbox; it goes into Feather PDF's own
    // folder, where the file manager finds it (and Recent can open it again)
    NSString* inbox = [FPPlaces.library.path stringByAppendingPathComponent:@"Inbox"];
    if (![options[UIApplicationOpenURLOptionsOpenInPlaceKey] boolValue] && [url.URLByStandardizingPath.path hasPrefix:inbox]) {
        NSURL* to = nil;
        if (![FPFiles move:url into:FPPlaces.library result:&to] && to) url = to;
    }
    [_start openURL:url];
    return YES;
}

- (void)applicationDidBecomeActive:(UIApplication*)app {   // back in the app: a new version? (at most every 30 minutes)
    if ([NSProcessInfo.processInfo.arguments containsObject:@"--selftest"]) return;
    UIViewController* top = self.window.rootViewController;
    while (top.presentedViewController) top = top.presentedViewController;
    if ([top isKindOfClass:UINavigationController.class]) top = ((UINavigationController*)top).visibleViewController ?: top;
    [FPUpdater checkOnOpen:top];
}

@end

int main(int argc, char* argv[]) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(FPAppDelegate.class));
    }
}
