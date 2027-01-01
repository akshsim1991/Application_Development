#import "FPComments.h"
#import "FPViewer.h"
#import "FPPagesView.h"

// ---- one comment: its thread and what can be done with it

@interface FPCommentThreadController : UIViewController
- (instancetype)initWithList:(FPCommentsController*)list viewer:(FPViewer*)viewer comment:(FPComment*)c;
@end

@implementation FPCommentThreadController {
    __weak FPCommentsController* _list;
    __weak FPViewer* _viewer;
    FPComment* _c;
    UITextView* _text;
}

- (instancetype)initWithList:(FPCommentsController*)list viewer:(FPViewer*)viewer comment:(FPComment*)c {
    if ((self = [super initWithNibName:nil bundle:nil])) { _list = list; _viewer = viewer; _c = c; }
    return self;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.systemBackgroundColor;
    _text = [[UITextView alloc] initWithFrame:self.view.bounds];
    _text.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _text.editable = NO;
    _text.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    _text.adjustsFontForContentSizeCategory = YES;
    _text.textContainerInset = UIEdgeInsetsMake(16, 12, 16, 12);
    [self.view addSubview:_text];
    self.navigationController.toolbarHidden = NO;
    [self show];
}

- (void)viewWillDisappear:(BOOL)animated {
    [super viewWillDisappear:animated];
    self.navigationController.toolbarHidden = YES;
}

// The comment as it is now (after a change), whatever the filter lets through.
- (void)refresh {
    FPCommentFilter* all = [[FPCommentFilter alloc] init];
    for (FPComment* c in [FPEngine comments:_viewer.document filter:all authors:nil kinds:nil total:nil])
        if (c.object == _c.object) _c = c;
    [self show];
    [_list reload];
}

- (void)show {
    self.title = [NSString stringWithFormat:@"%@, page %d", _c.kind, _c.page + 1];
    _text.text = _c.threadText;
    __weak FPCommentThreadController* me = self;
    NSMutableArray* actions = [NSMutableArray array];
    for (NSUInteger i = 0; i < _c.replies.count; ++i) {
        FPCommentReply* r = _c.replies[i];
        [actions addObject:[UIAction actionWithTitle:[NSString stringWithFormat:@"Reply to %@’s Reply…", r.author.length ? r.author : @"a"] image:[UIImage systemImageNamed:@"arrowshape.turn.up.left.2"]
                                          identifier:nil handler:^(UIAction*) { [me askReplyTo:r.object who:r.author]; }]];
    }
    [actions addObject:[UIAction actionWithTitle:_c.resolved ? @"Reopen" : @"Mark Resolved" image:[UIImage systemImageNamed:_c.resolved ? @"arrow.uturn.backward.circle" : @"checkmark.circle"]
                                      identifier:nil handler:^(UIAction*) { [me resolve]; }]];
    NSArray* names = @[@"Accepted", @"Rejected", @"Completed", @"Cancelled", @"Clear the Review Status"];
    const int values[] = {1, 2, 4, 3, 0};
    NSMutableArray* states = [NSMutableArray array];
    for (NSUInteger i = 0; i < names.count; ++i) {
        const int v = values[i];
        UIAction* a = [UIAction actionWithTitle:names[i] image:nil identifier:nil handler:^(UIAction*) { [me setState:v]; }];
        if (v != 0 && _c.state == v) a.state = UIMenuElementStateOn;
        if (v == 0 && _c.state == 0) a.attributes = UIMenuElementAttributesDisabled;
        [states addObject:a];
    }
    [actions addObject:[UIMenu menuWithTitle:@"Review Status" image:[UIImage systemImageNamed:@"flag"] identifier:nil options:0 children:states]];
    if (_c.replies.count) {
        NSMutableArray* dels = [NSMutableArray array];
        for (FPCommentReply* r in _c.replies) {
            NSString* t = [NSString stringWithFormat:@"%@: %@", r.author.length ? r.author : @"Reply", r.text.length > 40 ? [[r.text substringToIndex:40] stringByAppendingString:@"…"] : r.text];
            UIAction* a = [UIAction actionWithTitle:t image:nil identifier:nil handler:^(UIAction*) { [me confirmDelete:r]; }];
            a.attributes = UIMenuElementAttributesDestructive;
            [dels addObject:a];
        }
        [actions addObject:[UIMenu menuWithTitle:@"Delete a Reply" image:[UIImage systemImageNamed:@"trash"] identifier:nil options:0 children:dels]];
    }
    [actions addObject:[UIAction actionWithTitle:[NSString stringWithFormat:@"Go to Page %d", _c.page + 1] image:[UIImage systemImageNamed:@"arrow.right.doc.on.clipboard"]
                                      identifier:nil handler:^(UIAction*) { [me goToPage]; }]];
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"ellipsis.circle"] menu:[UIMenu menuWithTitle:@"" children:actions]];
    UIBarButtonItem* reply = [[UIBarButtonItem alloc] initWithTitle:@"Reply" style:UIBarButtonItemStyleDone target:self action:@selector(replyTapped)];
    UIBarButtonItem* resolve = [[UIBarButtonItem alloc] initWithTitle:_c.resolved ? @"Reopen" : @"Mark Resolved" style:UIBarButtonItemStylePlain target:self action:@selector(resolve)];
    self.toolbarItems = @[ resolve, [UIBarButtonItem flexibleSpaceItem], reply ];
}

- (void)changed:(BOOL)ok {
    if (!ok) {
        UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Comments" message:@"That could not be saved in this document." preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:a animated:YES completion:nil];
        return;
    }
    [_viewer changedDocument];
    [self refresh];
}

- (void)replyTapped { [self askReplyTo:_c.object who:nil]; }

- (void)askReplyTo:(int)object who:(nullable NSString*)who {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:who ? [NSString stringWithFormat:@"Reply to %@", who.length ? who : @"the reply"] : @"Reply"
                                                               message:nil preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) { f.placeholder = @"Your reply"; f.autocapitalizationType = UITextAutocapitalizationTypeSentences; }];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) { f.placeholder = @"Your name"; f.text = [FPCommentsController reviewer]; }];
    __weak FPCommentThreadController* me = self;
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Reply" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        NSString* text = [a.textFields[0].text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        NSString* name = [a.textFields[1].text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if (!text.length) return;
        if (name.length) [FPCommentsController setReviewer:name];
        [me replyTo:object text:text];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)replyTo:(int)object text:(NSString*)text {
    [self changed:[FPEngine commentReply:_viewer.document object:object author:[FPCommentsController reviewer] text:text]];
}

- (void)resolve { [self changed:[FPEngine commentResolve:_viewer.document object:_c.object resolved:!_c.resolved author:[FPCommentsController reviewer]]]; }

- (void)setState:(int)s { [self changed:[FPEngine commentState:_viewer.document object:_c.object state:s author:[FPCommentsController reviewer]]]; }

- (void)confirmDelete:(FPCommentReply*)r {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Delete this reply?" message:[r.text stringByAppendingString:@"\n\nReplies to it are deleted too."]
                                                        preferredStyle:UIAlertControllerStyleAlert];
    __weak FPCommentThreadController* me = self;
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        FPCommentThreadController* m = me;
        if (m) [m changed:[FPEngine commentRemoveReply:m->_viewer.document object:r.object]];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)goToPage {
    FPViewer* v = _viewer;
    const int page = _c.page;
    [self.navigationController dismissViewControllerAnimated:YES completion:^{ [v.pagesView goToPage:page]; }];
}

@end

// ---- the list

@interface FPCommentsController () <UISearchResultsUpdating>
@end

@implementation FPCommentsController {
    __weak FPViewer* _viewer;
    NSArray<FPComment*>* _shown;
    NSArray<NSString*>* _authors;
    NSArray<NSString*>* _kinds;
    int _total;
}

+ (FPCommentFilter*)filter {
    static FPCommentFilter* f;
    if (!f) f = [[FPCommentFilter alloc] init];
    return f;
}

+ (NSString*)reviewer {
    NSString* n = [NSUserDefaults.standardUserDefaults stringForKey:@"reviewerName"];
    return n.length ? n : @"Reviewer";
}

+ (void)setReviewer:(NSString*)name { if (name.length) [NSUserDefaults.standardUserDefaults setObject:name forKey:@"reviewerName"]; }

- (instancetype)initWithViewer:(FPViewer*)viewer {
    if ((self = [super initWithStyle:UITableViewStyleInsetGrouped])) { _viewer = viewer; _shown = @[]; [self reload]; }
    return self;
}

- (NSArray<FPComment*>*)shown { return _shown; }
- (int)total { return _total; }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"Comments";
    UISearchController* search = [[UISearchController alloc] initWithSearchResultsController:nil];
    search.searchResultsUpdater = self;
    search.obscuresBackgroundDuringPresentation = NO;
    search.searchBar.placeholder = @"Words in a comment or a reply";
    search.searchBar.text = FPCommentsController.filter.words;
    self.navigationItem.searchController = search;
    self.navigationItem.hidesSearchBarWhenScrolling = NO;
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone target:self action:@selector(done)];
    [self reload];
}

- (void)done { [self dismissViewControllerAnimated:YES completion:nil]; }

- (void)updateSearchResultsForSearchController:(UISearchController*)sc {
    NSString* w = sc.searchBar.text ?: @"";
    if ([w isEqualToString:FPCommentsController.filter.words]) return;
    FPCommentsController.filter.words = w;
    [self reload];
}

- (void)reload {
    NSArray<NSString*>* authors = nil;
    NSArray<NSString*>* kinds = nil;
    int total = 0;
    FPCommentFilter* f = FPCommentsController.filter;
    _shown = [FPEngine comments:_viewer.document filter:f authors:&authors kinds:&kinds total:&total];
    _authors = authors ?: @[];
    _kinds = kinds ?: @[];
    _total = total;
    BOOL reset = NO;
    if (f.author.length && ![_authors containsObject:f.author]) { f.author = @""; reset = YES; }
    if (f.kind.length && ![_kinds containsObject:f.kind]) { f.kind = @""; reset = YES; }
    if (reset) _shown = [FPEngine comments:_viewer.document filter:f authors:nil kinds:nil total:nil];
    if (!self.isViewLoaded) return;   // (read when made, so the list is known before it is on screen)
    [self.tableView reloadData];
    [self updateFilterMenu];
}

- (void)updateFilterMenu {
    __weak FPCommentsController* me = self;
    FPCommentFilter* f = FPCommentsController.filter;
    UIMenu* (^choices)(NSString*, NSArray<NSString*>*, NSInteger, void (^)(NSInteger)) = ^UIMenu*(NSString* title, NSArray<NSString*>* items, NSInteger sel, void (^pick)(NSInteger)) {
        NSMutableArray* acts = [NSMutableArray array];
        for (NSInteger i = 0; i < (NSInteger)items.count; ++i) {
            UIAction* a = [UIAction actionWithTitle:items[i] image:nil identifier:nil handler:^(UIAction*) { pick(i); [me reload]; }];
            if (i == sel) a.state = UIMenuElementStateOn;
            [acts addObject:a];
        }
        return [UIMenu menuWithTitle:title image:nil identifier:nil options:0 children:acts];
    };
    NSMutableArray* pages = [NSMutableArray arrayWithObject:@"Every Page"];
    NSMutableArray<NSNumber*>* pageNumbers = [NSMutableArray array];
    for (FPComment* c in [FPEngine comments:_viewer.document filter:[[FPCommentFilter alloc] init] authors:nil kinds:nil total:nil])
        if (![pageNumbers containsObject:@(c.page)]) { [pageNumbers addObject:@(c.page)]; [pages addObject:[NSString stringWithFormat:@"Page %d", c.page + 1]]; }
    NSArray* authors = [@[@"Everyone"] arrayByAddingObjectsFromArray:_authors];
    NSArray* kinds = [@[@"Every Kind"] arrayByAddingObjectsFromArray:_kinds];
    NSArray* authorList = _authors, *kindList = _kinds;
    UIMenu* menu = [UIMenu menuWithTitle:@"Show" children:@[
        choices(@"Status", [FPCommentFilter statusNames], f.status, ^(NSInteger i) { f.status = (int)i; }),
        choices(@"Author", authors, f.author.length ? (NSInteger)[authorList indexOfObject:f.author] + 1 : 0, ^(NSInteger i) { f.author = i > 0 ? authorList[i - 1] : @""; }),
        choices(@"Kind", kinds, f.kind.length ? (NSInteger)[kindList indexOfObject:f.kind] + 1 : 0, ^(NSInteger i) { f.kind = i > 0 ? kindList[i - 1] : @""; }),
        choices(@"Page", pages, f.page >= 0 ? (NSInteger)[pageNumbers indexOfObject:@(f.page)] + 1 : 0, ^(NSInteger i) { f.page = i > 0 ? pageNumbers[i - 1].intValue : -1; }),
        [UIAction actionWithTitle:@"Show Every Comment" image:[UIImage systemImageNamed:@"line.3.horizontal.decrease.circle"] identifier:nil handler:^(UIAction*) {
            f.status = 0; f.author = @""; f.kind = @""; f.page = -1; [me reload]; }],
        [UIAction actionWithTitle:@"Review Summary" image:[UIImage systemImageNamed:@"doc.text"] identifier:nil handler:^(UIAction*) { [me showSummary]; }],
    ]];
    const BOOL filtered = f.status || f.author.length || f.kind.length || f.page >= 0;
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:filtered ? @"line.3.horizontal.decrease.circle.fill" : @"line.3.horizontal.decrease.circle"] menu:menu];
    self.navigationItem.rightBarButtonItem.accessibilityLabel = @"Filter";
}

- (void)showSummary {
    NSString* md = [FPEngine commentSummary:_viewer.document filter:FPCommentsController.filter];
    UIActivityViewController* share = [[UIActivityViewController alloc] initWithActivityItems:@[ md ] applicationActivities:nil];
    share.popoverPresentationController.barButtonItem = self.navigationItem.rightBarButtonItem;
    [self presentViewController:share animated:YES completion:nil];
}

- (NSString*)tableView:(UITableView*)tv titleForHeaderInSection:(NSInteger)s {
    return [NSString stringWithFormat:@"%lu of %d comment%@", (unsigned long)_shown.count, _total, _total == 1 ? @"" : @"s"];
}

- (NSInteger)tableView:(UITableView*)tv numberOfRowsInSection:(NSInteger)s { return (NSInteger)_shown.count; }

- (UITableViewCell*)tableView:(UITableView*)tv cellForRowAtIndexPath:(NSIndexPath*)ip {
    UITableViewCell* cell = [tv dequeueReusableCellWithIdentifier:@"c"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"c"];
    FPComment* c = _shown[(NSUInteger)ip.row];
    NSString* replies = c.replies.count ? [NSString stringWithFormat:@" · %lu repl%@", (unsigned long)c.replies.count, c.replies.count == 1 ? @"y" : @"ies"] : @"";
    cell.textLabel.text = [NSString stringWithFormat:@"Page %d · %@%@ · %@%@", c.page + 1, c.kind, c.author.length ? [@" · " stringByAppendingString:c.author] : @"", c.status, replies];
    cell.textLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    NSString* body = c.text.length ? c.text : c.quoted;
    cell.detailTextLabel.text = [body stringByReplacingOccurrencesOfString:@"\n" withString:@" "];
    cell.detailTextLabel.numberOfLines = 2;
    cell.imageView.image = [UIImage systemImageNamed:c.resolved ? @"checkmark.circle.fill" : @"text.bubble"];
    cell.imageView.tintColor = c.resolved ? UIColor.systemGreenColor : UIColor.systemBlueColor;
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    return cell;
}

- (void)tableView:(UITableView*)tv didSelectRowAtIndexPath:(NSIndexPath*)ip {
    [tv deselectRowAtIndexPath:ip animated:YES];
    [self openThreadAt:ip.row];
}

- (void)openThreadAt:(NSInteger)row {
    FPViewer* v = _viewer;
    if (!v || row < 0 || row >= (NSInteger)_shown.count) return;
    [self.navigationController pushViewController:[[FPCommentThreadController alloc] initWithList:self viewer:v comment:_shown[(NSUInteger)row]] animated:NO];
}

@end
