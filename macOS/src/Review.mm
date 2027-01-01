// Comments and review (Tools menu), as on Windows (Windows/src/commentsdlg.cpp): every comment with its replies, filtered
// by status, author, kind, page or words; reply (to the comment or to a reply), mark resolved or reopen, a review status
// (Accepted, Rejected, Completed, Cancelled), delete a reply, and the review summary. Each change is made in the document
// at once (one undo step), kept in the file when it is saved.
#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <objc/runtime.h>
#import "WindowController.h"
#import "PageView.h"
#import "FPDocument.h"
#import "Form.h"
#import "Trace.h"
#include <algorithm>
#include "platform.hpp"
#include "review.hpp"
#include "textpdf.hpp"

using form::ns;
using form::ws;

@interface NSControl (FeatherRun)
- (void)featherRun:(id)sender;   // (TableSheet.mm) runs the block attached to the control as "act"
@end

namespace {
std::wstring oneLine(std::wstring s, size_t max) {
    for (auto& c : s) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    if (s.size() > max) s = s.substr(0, max) + L"…";
    return s;
}
std::wstring threadText(const review::Thread& t) {
    std::wstring s = t.kind + (t.author.empty() ? L"" : L" by " + t.author) + (t.date.empty() ? L"" : L", " + t.date) + L" — page " + std::to_wstring(t.page + 1) + L"\n";
    if (!t.quoted.empty()) s += L"“" + t.quoted + L"”\n";
    if (!t.text.empty()) s += t.text + L"\n";
    for (const auto& r : t.replies) s += L"\n    " + (r.author.empty() ? std::wstring(L"Reply") : r.author) + (r.date.empty() ? L"" : L" (" + r.date + L")") + L": " + r.text;
    if (!t.replies.empty()) s += L"\n";
    s += L"\n";
    if (t.state != review::State::None) s += std::wstring(L"Review status: ") + review::stateName(t.state) + (t.stateBy.empty() ? L"" : L", set by " + t.stateBy) + L"\n";
    s += t.resolved ? L"Resolved" + (t.resolvedBy.empty() ? std::wstring() : L" by " + t.resolvedBy) : std::wstring(L"Open (not resolved)");
    return s;
}
review::Filter g_filter;   // kept while the app runs, as the sheet was left
}

@interface FPCommentsSheet : NSObject <NSTableViewDataSource, NSTableViewDelegate>
@property(nonatomic, weak) FPWindowController* owner;
@property(nonatomic) Document* doc;
@property(nonatomic, strong) NSPanel* panel;
@property(nonatomic, strong) NSTableView* table;
@property(nonatomic, strong) NSTextView* thread;
@property(nonatomic, strong) NSPopUpButton *status, *author, *kind, *page, *replyTo;
@property(nonatomic, strong) NSSearchField* find;
@property(nonatomic, strong) NSTextField *count, *reply, *name;
@property(nonatomic, strong) NSButton *send, *resolve, *gotoPage;
@property(nonatomic, strong) NSPopUpButton *reviewState, *deleteReply, *summary;
@end

@implementation FPCommentsSheet {
    std::vector<review::Thread> _all;
    std::vector<std::wstring> _authors, _kinds;
    std::vector<int> _pages, _shown;
    int _selected;
    BOOL _filling;
}

- (const review::Thread*)current {
    return _selected >= 0 && _selected < static_cast<int>(_all.size()) ? &_all[static_cast<size_t>(_selected)] : nullptr;
}

- (NSInteger)numberOfRowsInTableView:(NSTableView*)t { return static_cast<NSInteger>(_shown.size()); }

- (id)tableView:(NSTableView*)t objectValueForTableColumn:(NSTableColumn*)col row:(NSInteger)row {
    if (row < 0 || row >= static_cast<NSInteger>(_shown.size())) return @"";
    const review::Thread& th = _all[static_cast<size_t>(_shown[static_cast<size_t>(row)])];
    NSString* c = col.identifier;
    if ([c isEqualToString:@"page"]) return [NSString stringWithFormat:@"%d", th.page + 1];
    if ([c isEqualToString:@"kind"]) return ns(th.kind);
    if ([c isEqualToString:@"author"]) return ns(th.author);
    if ([c isEqualToString:@"status"]) return ns(review::statusText(th));
    if ([c isEqualToString:@"replies"]) return [NSString stringWithFormat:@"%zu", th.replies.size()];
    return ns(oneLine(!th.text.empty() ? th.text : th.quoted, 160));
}

- (void)tableViewSelectionDidChange:(NSNotification*)n {
    if (_filling) return;
    const NSInteger r = self.table.selectedRow;
    _selected = r >= 0 && r < static_cast<NSInteger>(_shown.size()) ? _shown[static_cast<size_t>(r)] : -1;
    [self updateDetail];
}

- (void)updateDetail {
    const review::Thread* t = [self current];
    self.thread.string = t ? ns(threadText(*t)) : @"";
    [self.replyTo removeAllItems];
    [self.replyTo addItemWithTitle:@"the comment"];
    if (t)
        for (const auto& r : t->replies) [self.replyTo addItemWithTitle:ns((r.author.empty() ? std::wstring(L"a reply") : r.author + L"’s reply") + L": " + oneLine(r.text, 40))];
    [self.deleteReply removeAllItems];
    [self.deleteReply addItemWithTitle:@"Delete a Reply…"];
    if (t) for (const auto& r : t->replies) [self.deleteReply addItemWithTitle:ns((r.author.empty() ? std::wstring(L"Reply") : r.author) + L": " + oneLine(r.text, 60))];
    for (NSControl* c in @[ self.replyTo, self.reply, self.send, self.resolve, self.reviewState, self.gotoPage ]) c.enabled = t != nullptr;
    self.deleteReply.enabled = t && !t->replies.empty();
    self.resolve.title = t && t->resolved ? @"Reopen" : @"Mark Resolved";
}

- (void)fillList {
    _filling = YES;
    _shown.clear();
    for (size_t i = 0; i < _all.size(); ++i) if (review::matches(_all[i], g_filter)) _shown.push_back(static_cast<int>(i));
    auto it = std::find(_shown.begin(), _shown.end(), _selected);
    if (it == _shown.end()) _selected = _shown.empty() ? -1 : _shown[0];
    [self.table reloadData];
    const auto at = std::find(_shown.begin(), _shown.end(), _selected);
    if (at != _shown.end()) {
        const NSInteger row = at - _shown.begin();
        [self.table selectRowIndexes:[NSIndexSet indexSetWithIndex:static_cast<NSUInteger>(row)] byExtendingSelection:NO];
        [self.table scrollRowToVisible:row];
    } else [self.table deselectAll:nil];
    self.count.stringValue = [NSString stringWithFormat:@"%zu of %zu %@", _shown.size(), _all.size(), _all.size() == 1 ? @"comment" : @"comments"];
    _filling = NO;
    [self updateDetail];
}

- (void)reload {
    _all = review::threads(*self.doc);
    _authors = review::authors(_all);
    _kinds = review::kinds(_all);
    _pages.clear();
    for (const auto& t : _all) if (_pages.empty() || _pages.back() != t.page) _pages.push_back(t.page);
    _filling = YES;
    [self.status removeAllItems];
    for (int i = 0; i < review::kStatusCount; ++i) [self.status addItemWithTitle:ns(review::statusName(static_cast<review::Filter::Status>(i)))];
    [self.status selectItemAtIndex:static_cast<NSInteger>(g_filter.status)];
    [self.author removeAllItems];
    [self.author addItemWithTitle:@"Everyone"];
    NSInteger sel = 0;
    for (const auto& a : _authors) { [self.author addItemWithTitle:ns(a)]; if (!g_filter.author.empty() && a == g_filter.author) sel = self.author.numberOfItems - 1; }
    if (sel == 0) g_filter.author.clear();
    [self.author selectItemAtIndex:sel];
    [self.kind removeAllItems];
    [self.kind addItemWithTitle:@"Every Kind"];
    sel = 0;
    for (const auto& k : _kinds) { [self.kind addItemWithTitle:ns(k)]; if (k == g_filter.kind) sel = self.kind.numberOfItems - 1; }
    if (sel == 0) g_filter.kind.clear();
    [self.kind selectItemAtIndex:sel];
    [self.page removeAllItems];
    [self.page addItemWithTitle:@"Every Page"];
    sel = 0;
    for (int p : _pages) { [self.page addItemWithTitle:[NSString stringWithFormat:@"Page %d", p + 1]]; if (p == g_filter.page) sel = self.page.numberOfItems - 1; }
    if (sel == 0) g_filter.page = -1;
    [self.page selectItemAtIndex:sel];
    _filling = NO;
    [self fillList];
}

- (void)readFilter {
    g_filter.status = static_cast<review::Filter::Status>(std::max<NSInteger>(0, self.status.indexOfSelectedItem));
    const NSInteger a = self.author.indexOfSelectedItem, k = self.kind.indexOfSelectedItem, p = self.page.indexOfSelectedItem;
    g_filter.author = a > 0 && a <= static_cast<NSInteger>(_authors.size()) ? _authors[static_cast<size_t>(a - 1)] : L"";
    g_filter.kind = k > 0 && k <= static_cast<NSInteger>(_kinds.size()) ? _kinds[static_cast<size_t>(k - 1)] : L"";
    g_filter.page = p > 0 && p <= static_cast<NSInteger>(_pages.size()) ? _pages[static_cast<size_t>(p - 1)] : -1;
    g_filter.text = ws(self.find.stringValue);
}

- (void)filterChanged:(id)sender {
    if (_filling) return;
    [self readFilter];
    [self fillList];
}

- (std::wstring)who {
    std::wstring n = ws(self.name.stringValue);
    while (!n.empty() && n.back() == L' ') n.pop_back();
    if (n.empty()) n = platform::wide(NSFullUserName().UTF8String ?: "Reviewer");
    [[NSUserDefaults standardUserDefaults] setObject:ns(n) forKey:@"reviewerName"];
    return n;
}

- (BOOL)changed:(bool)ok {
    if (!ok) { NSBeep(); FPTrace(@"review: a change failed"); return NO; }
    [self.owner afterChange];
    [self reload];
    return YES;
}

- (void)sendReply:(id)sender {
    const review::Thread* t = [self current];
    if (!t) return;
    std::wstring text = ws(self.reply.stringValue);
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\n')) text.pop_back();
    if (text.empty()) { [self.panel makeFirstResponder:self.reply]; return; }
    const NSInteger to = self.replyTo.indexOfSelectedItem;
    const int object = to > 0 && to <= static_cast<NSInteger>(t->replies.size()) ? t->replies[static_cast<size_t>(to - 1)].object : t->object;
    if ([self changed:review::reply(*self.doc, object, [self who], text)]) self.reply.stringValue = @"";
}

- (void)toggleResolved:(id)sender {
    const review::Thread* t = [self current];
    if (t) [self changed:review::setResolved(*self.doc, t->object, !t->resolved, [self who])];
}

- (void)setReviewState:(id)sender {
    const review::Thread* t = [self current];
    const NSInteger i = self.reviewState.indexOfSelectedItem;   // 0 is the title
    static const review::State st[] = {review::State::Accepted, review::State::Rejected, review::State::Completed, review::State::Cancelled, review::State::None};
    if (t && i >= 1 && i <= 5) [self changed:review::setState(*self.doc, t->object, st[i - 1], [self who])];
}

- (void)removeReply:(id)sender {
    const review::Thread* t = [self current];
    const NSInteger i = self.deleteReply.indexOfSelectedItem;
    if (!t || i < 1 || i > static_cast<NSInteger>(t->replies.size())) return;
    const review::Reply r = t->replies[static_cast<size_t>(i - 1)];
    NSAlert* a = [[NSAlert alloc] init];
    a.messageText = ns(L"Delete this reply" + (r.author.empty() ? std::wstring() : L" by " + r.author) + L"?");
    a.informativeText = ns(oneLine(r.text, 200) + L"\n\nReplies to it are deleted too.");
    [a addButtonWithTitle:@"Delete"];
    [a addButtonWithTitle:@"Cancel"];
    [a beginSheetModalForWindow:self.panel completionHandler:^(NSModalResponse resp) {
        if (resp == NSAlertFirstButtonReturn) [self changed:review::removeReply(*self.doc, r.object)];
    }];
}

- (void)goToPage:(id)sender {
    if (const review::Thread* t = [self current]) [self.owner.pageView showPage:t->page];
}

- (void)showSummary:(id)sender {
    const NSInteger i = self.summary.indexOfSelectedItem;
    if (i < 1) return;
    [self who];
    Document* d = self.doc;
    FPWindowController* me = self.owner;
    const std::wstring md = review::summary(*d, g_filter);
    [me.window endSheet:self.panel];
    dispatch_async(dispatch_get_main_queue(), ^{
        if (i == 1) {
            std::vector<unsigned char> pdf;
            if (textpdf::build(md, true, pdf).ok) [FPDocument openNewWithBytes:std::move(pdf) name:ns(L"Review summary - " + d->title())];
            return;
        }
        NSSavePanel* p = [NSSavePanel savePanel];
        std::wstring base = d->title();
        if (base.find_last_of(L'.') != std::wstring::npos) base.resize(base.find_last_of(L'.'));
        p.nameFieldStringValue = ns(base + L" (review).md");
        [p beginSheetModalForWindow:me.window completionHandler:^(NSModalResponse r) {
            if (r != NSModalResponseOK) return;
            const std::string u = platform::utf8(md);
            Document::writeFile(platform::wide(p.URL.fileSystemRepresentation), std::vector<unsigned char>(u.begin(), u.end()));
        }];
    });
}

- (void)done:(id)sender {
    [self who];
    [self.owner.window endSheet:self.panel];
}

// What the build check does with the sheet (FEATHER_UI_REVIEW="reply text"): a reply to the first comment, the comment
// marked resolved, then the filters; each step written to the trace.
- (void)uiScript:(NSString*)replyText {
    auto trace = [self](NSString* what) {
        const review::Thread* t = [self current];
        FPTrace(@"review: %@: shows %zu of %zu, chosen has %d replies, %s", what, self->_shown.size(), self->_all.size(), t ? static_cast<int>(t->replies.size()) : -1,
                t ? platform::utf8(review::statusText(*t)).c_str() : "none");
    };
    trace(@"opened");
    self.reply.stringValue = replyText;
    [self sendReply:nil];
    const review::Thread* t = [self current];
    FPTrace(@"review: reply ok %d, first comment has %d replies", t && !t->replies.empty(), t ? static_cast<int>(t->replies.size()) : 0);
    [self toggleResolved:nil];
    trace(@"resolved");
    [self.status selectItemAtIndex:static_cast<NSInteger>(review::Filter::Status::Open)];
    [self filterChanged:nil];
    trace(@"filter Open");
    [self.status selectItemAtIndex:static_cast<NSInteger>(review::Filter::Status::Resolved)];
    [self filterChanged:nil];
    trace(@"filter Resolved");
    [self.status selectItemAtIndex:0];
    self.find.stringValue = @"nothing like this";
    [self filterChanged:nil];
    trace(@"filter words");
    self.find.stringValue = @"";
    [self filterChanged:nil];
    trace(@"filter cleared");
}

- (void)showOn:(FPWindowController*)owner {
    self.owner = owner;
    _selected = -1;
    NSPanel* panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 860, 640) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskResizable | NSWindowStyleMaskDocModalWindow
                                                  backing:NSBackingStoreBuffered defer:NO];
    panel.title = @"Comments and Review";
    panel.minSize = NSMakeSize(720, 520);
    self.panel = panel;
    NSView* root = panel.contentView;
    auto popup = [&](SEL action) {
        NSPopUpButton* p = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
        p.target = self;
        p.action = action;
        return p;
    };
    self.status = popup(@selector(filterChanged:));
    self.author = popup(@selector(filterChanged:));
    self.kind = popup(@selector(filterChanged:));
    self.page = popup(@selector(filterChanged:));
    self.find = [[NSSearchField alloc] initWithFrame:NSZeroRect];
    self.find.placeholderString = @"Words in a comment or a reply";
    self.find.target = self;
    self.find.action = @selector(filterChanged:);
    self.find.sendsSearchStringImmediately = YES;
    self.find.stringValue = ns(g_filter.text);
    self.count = [NSTextField labelWithString:@""];
    self.count.alignment = NSTextAlignmentRight;
    NSStackView* filters = [NSStackView stackViewWithViews:@[ [NSTextField labelWithString:@"Show:"], self.status, [NSTextField labelWithString:@"By:"], self.author,
                                                              [NSTextField labelWithString:@"Kind:"], self.kind, [NSTextField labelWithString:@"Page:"], self.page ]];
    NSStackView* findRow = [NSStackView stackViewWithViews:@[ [NSTextField labelWithString:@"Find:"], self.find, self.count ]];

    NSTableView* tv = [[NSTableView alloc] initWithFrame:NSZeroRect];
    struct C { NSString* ident; NSString* title; CGFloat w; };
    for (const C& c : {C{@"page", @"Page", 44}, C{@"kind", @"Kind", 90}, C{@"author", @"Author", 110}, C{@"status", @"Status", 90}, C{@"text", @"Comment", 360}, C{@"replies", @"Replies", 56}}) {
        NSTableColumn* col = [[NSTableColumn alloc] initWithIdentifier:c.ident];
        col.title = c.title;
        col.width = c.w;
        col.editable = NO;
        [tv addTableColumn:col];
    }
    tv.dataSource = self;
    tv.delegate = self;
    tv.usesAlternatingRowBackgroundColors = YES;
    tv.allowsEmptySelection = YES;
    tv.target = self;
    tv.doubleAction = @selector(goToPage:);
    self.table = tv;
    NSScrollView* listScroll = [[NSScrollView alloc] initWithFrame:NSZeroRect];
    listScroll.documentView = tv;
    listScroll.hasVerticalScroller = YES;

    NSScrollView* threadScroll = [NSTextView scrollableTextView];
    self.thread = (NSTextView*)threadScroll.documentView;
    self.thread.editable = NO;
    self.thread.font = [NSFont systemFontOfSize:NSFont.systemFontSize];

    self.replyTo = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    self.name = [NSTextField textFieldWithString:[[NSUserDefaults standardUserDefaults] stringForKey:@"reviewerName"] ?: (NSFullUserName() ?: @"")];
    [self.name.widthAnchor constraintGreaterThanOrEqualToConstant:160].active = YES;
    NSStackView* toRow = [NSStackView stackViewWithViews:@[ [NSTextField labelWithString:@"Reply to:"], self.replyTo, [[NSView alloc] init],
                                                            [NSTextField labelWithString:@"Your name:"], self.name ]];
    self.reply = [NSTextField textFieldWithString:@""];
    self.reply.placeholderString = @"Type a reply";
    self.reply.target = self;
    self.reply.action = @selector(sendReply:);   // Return sends it
    self.send = [NSButton buttonWithTitle:@"Reply" target:self action:@selector(sendReply:)];
    NSStackView* replyRow = [NSStackView stackViewWithViews:@[ self.reply, self.send ]];

    self.resolve = [NSButton buttonWithTitle:@"Mark Resolved" target:self action:@selector(toggleResolved:)];
    self.reviewState = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:YES];
    [self.reviewState addItemsWithTitles:@[ @"Review Status", @"Accepted", @"Rejected", @"Completed", @"Cancelled", @"Clear the Review Status" ]];
    self.reviewState.target = self;
    self.reviewState.action = @selector(setReviewState:);
    self.deleteReply = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:YES];
    self.deleteReply.target = self;
    self.deleteReply.action = @selector(removeReply:);
    self.gotoPage = [NSButton buttonWithTitle:@"Go to Page" target:self action:@selector(goToPage:)];
    self.summary = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:YES];
    [self.summary addItemsWithTitles:@[ @"Summary", @"Open the Summary", @"Save the Summary as a File…" ]];
    self.summary.target = self;
    self.summary.action = @selector(showSummary:);
    NSButton* done = [NSButton buttonWithTitle:@"Done" target:self action:@selector(done:)];
    done.keyEquivalent = @"\033";   // (not Return: Return in the reply box sends the reply)
    NSStackView* bottom = [NSStackView stackViewWithViews:@[ self.resolve, self.reviewState, self.deleteReply, self.gotoPage, self.summary, [[NSView alloc] init], done ]];

    for (NSView* v in @[ filters, findRow, listScroll, threadScroll, toRow, replyRow, bottom ]) { v.translatesAutoresizingMaskIntoConstraints = NO; [root addSubview:v]; }
    NSMutableArray* cs = [NSMutableArray array];
    NSView* above = nil;
    for (NSView* v in @[ filters, findRow, listScroll, threadScroll, toRow, replyRow, bottom ]) {
        [cs addObject:[v.leadingAnchor constraintEqualToAnchor:root.leadingAnchor constant:16]];
        [cs addObject:[v.trailingAnchor constraintEqualToAnchor:root.trailingAnchor constant:-16]];
        [cs addObject:above ? [v.topAnchor constraintEqualToAnchor:above.bottomAnchor constant:10] : [v.topAnchor constraintEqualToAnchor:root.topAnchor constant:14]];
        above = v;
    }
    [cs addObject:[bottom.bottomAnchor constraintEqualToAnchor:root.bottomAnchor constant:-14]];
    [cs addObject:[listScroll.heightAnchor constraintGreaterThanOrEqualToConstant:200]];
    [cs addObject:[threadScroll.heightAnchor constraintEqualToConstant:150]];
    [NSLayoutConstraint activateConstraints:cs];
    filters.distribution = NSStackViewDistributionFill;

    [self reload];
    objc_setAssociatedObject(panel, "sheet", self, OBJC_ASSOCIATION_RETAIN);
    [owner.window beginSheet:panel completionHandler:^(NSModalResponse r) {}];
    if (const char* t = getenv("FEATHER_UI_REVIEW")) {   // the build check
        NSString* text = [NSString stringWithUTF8String:t];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{ [self uiScript:text]; });
    }
}

@end

@interface FPWindowController (Review)
@end

@implementation FPWindowController (Review)

- (IBAction)reviewComments:(id)sender {
    Document* d = self.pdf;
    if (!d) return;
    const auto all = review::threads(*d);
    FPTrace(@"review: %d comments", static_cast<int>(all.size()));
    if (all.empty()) { form::message(self.window, L"This document has no comments yet. Add one with a note, or highlight some text."); return; }
    FPCommentsSheet* s = [[FPCommentsSheet alloc] init];
    s.doc = d;
    [s showOn:self];
}

@end
