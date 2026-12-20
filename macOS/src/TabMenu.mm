// Right-click on a tab, as on Windows: open the folder with the tab's file (Finder, the file selected), copy its path,
// rename the file, close it, close the others, move it to a window of its own. macOS draws the tabs itself and its tab menu cannot be
// added to, so a right-click on a tab shows this menu instead (with macOS's own items in it). When the tab under the
// pointer cannot be told, macOS's own menu shows as before. The File menu has the folder item too.
#import <Cocoa/Cocoa.h>
#import "WindowController.h"
#import "Trace.h"
#import "Settings.h"
#import "FPDocument.h"
#import "Form.h"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <algorithm>
#include "filename.hpp"
#include "platform.hpp"

// A menu item that runs a block (kept by the item).
@interface FPTabMenuAction : NSObject
@property(nonatomic, copy) void (^run)(void);
- (void)fire:(id)sender;
@end
@implementation FPTabMenuAction
- (void)fire:(id)sender { if (self.run) self.run(); }
@end

namespace {

// The tab bar's views are AppKit's own: found by their class names ("...TabBar...", "...TabButton..."), never relied on
// beyond telling which tab was clicked.
NSView* findView(NSView* v, NSString* part, int depth = 0) {
    if (!v || depth > 12) return nil;
    if ([NSStringFromClass([v class]) containsString:part] && !v.hidden) return v;
    for (NSView* s in v.subviews)
        if (NSView* f = findView(s, part, depth + 1)) return f;
    return nil;
}

void collectButtons(NSView* v, NSMutableArray<NSView*>* out, int depth = 0) {
    if (!v || depth > 6) return;
    NSString* c = NSStringFromClass([v class]);
    if ([c containsString:@"Tab"] && ([c containsString:@"Button"] || [c containsString:@"Item"]) && !v.hidden && v.frame.size.width > 30) {
        [out addObject:v];
        return;
    }
    for (NSView* s in v.subviews) collectButtons(s, out, depth + 1);
}

// The window whose tab is under the event, or nil.
NSWindow* tabWindowAt(NSEvent* e) {
    NSWindow* w = e.window;
    NSArray<NSWindow*>* tabs = w.tabbedWindows;
    if (!w || tabs.count < 1) return nil;
    NSView* frame = w.contentView.superview;
    NSView* bar = findView(frame, @"TabBar");
    if (!bar) return nil;
    const NSPoint inBar = [bar convertPoint:e.locationInWindow fromView:nil];
    if (!NSPointInRect(inBar, bar.bounds)) return nil;
    NSMutableArray<NSView*>* buttons = [NSMutableArray array];
    collectButtons(bar, buttons);
    [buttons sortUsingComparator:^NSComparisonResult(NSView* a, NSView* b) {
        const CGFloat ax = [a convertPoint:NSZeroPoint toView:nil].x, bx = [b convertPoint:NSZeroPoint toView:nil].x;
        return ax < bx ? NSOrderedAscending : ax > bx ? NSOrderedDescending : NSOrderedSame;
    }];
    NSInteger index = -1;
    if (buttons.count == tabs.count) {
        for (NSUInteger i = 0; i < buttons.count; ++i)
            if (NSPointInRect([buttons[i] convertPoint:e.locationInWindow fromView:nil], buttons[i].bounds)) { index = static_cast<NSInteger>(i); break; }
    } else {
        // the tabs share the bar's width equally
        const CGFloat each = bar.bounds.size.width / tabs.count;
        index = static_cast<NSInteger>(inBar.x / each);
    }
    if (index < 0 || index >= static_cast<NSInteger>(tabs.count)) return nil;
    return tabs[static_cast<NSUInteger>(index)];
}

void add(NSMenu* m, NSString* title, BOOL enabled, void (^run)(void)) {
    NSMenuItem* item = [m addItemWithTitle:title action:enabled ? @selector(fire:) : nil keyEquivalent:@""];
    FPTabMenuAction* a = [[FPTabMenuAction alloc] init];
    a.run = run;
    item.target = a;
    item.representedObject = a;
    item.enabled = enabled;
}

} // namespace

// ---- more windows: File > New Window, the setting "each in its own window", and a tab opened in a new window ----

static NSInteger g_ownPending = 0;   // documents still to open, each in a window of its own (File > New Window)
static NSInteger g_tabsPending = 0;  // documents still to open as tabs, whatever the setting (a workspace)
void FPForceTabs(NSInteger count) { g_tabsPending = std::max<NSInteger>(0, count); }
void FPOpenNextInOwnWindows(NSInteger count) { g_ownPending = std::max<NSInteger>(0, count); }

// Asked by each new document window: a window of its own (YES) or a tab of the window in front.
BOOL FPTakeOwnWindow() {
    if (g_tabsPending > 0) { --g_tabsPending; return NO; }
    if (g_ownPending > 0) { --g_ownPending; return YES; }
    return FPOwnWindows();
}

void FPShowFileInFolder(NSDocument* doc) {
    NSURL* url = doc.fileURL;
    if (url && [NSFileManager.defaultManager fileExistsAtPath:url.path]) [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[ url ]];
    else NSBeep();
}

// Gives the document's file a new name in its folder (never over another file). The window, its unsaved changes and its
// place stay; the recent list and the remembered reading place follow the file. Empty when renamed, else why not.
static std::wstring renameDocument(NSDocument* doc, const std::wstring& name, std::wstring& to) {
    NSURL* old = doc.fileURL;
    if (!old.isFileURL || !old.fileSystemRepresentation) return L"The file is not on this Mac's disk, so it cannot be renamed here.";
    const std::wstring from = platform::wide(old.fileSystemRepresentation);
    __block filename::Result r = filename::Result::Failed;
    __block std::wstring got;
    // coordinated, as macOS asks (the document itself is the presenter: it is told nothing, and is updated below)
    NSFileCoordinator* c = [[NSFileCoordinator alloc] initWithFilePresenter:doc];
    NSError* err = nil;
    [c coordinateWritingItemAtURL:old options:NSFileCoordinatorWritingForMoving error:&err byAccessor:^(NSURL* at) {
        r = filename::renameFile(platform::wide(at.fileSystemRepresentation), name, got);
        if (r == filename::Result::Ok) [c itemAtURL:at didMoveToURL:[NSURL fileURLWithPath:form::ns(got)]];
    }];
    to = got;
    if (err && r == filename::Result::Failed) return L"The file could not be renamed: " + form::ws(err.localizedDescription);
    const std::wstring file = got.substr(got.find_last_of(L'/') + 1);
    switch (r) {
        case filename::Result::Ok: break;
        case filename::Result::Same: return {};
        case filename::Result::Exists: return L"There is already a file called \u201C" + file + L"\u201D in that folder. Choose another name.";
        case filename::Result::Invalid: return L"That name cannot be used for a file. Type another.";
        case filename::Result::NoFile: return L"The file is no longer where it was opened from (it was moved or deleted), so it cannot be renamed. Use Save As to save it again.";
        default: return L"The file could not be renamed. Another app may be using it, or the folder may not allow changes.";
    }
    NSURL* now = [NSURL fileURLWithPath:form::ns(got)];
    [doc setFileURL:now];   // (FPDocument gives the engine the new path too)
    for (NSWindowController* w in doc.windowControllers) [w synchronizeWindowTitleWithDocumentName];
    // the recent list, in its order, with the new name in place of the old one
    NSDocumentController* dc = [NSDocumentController sharedDocumentController];
    NSArray<NSURL*>* recent = dc.recentDocumentURLs;
    BOOL listed = NO;
    for (NSURL* u in recent) listed = listed || [u.path isEqualToString:old.path] || [u.path isEqualToString:now.path];
    if (listed) {
        [dc clearRecentDocuments:nil];
        for (NSURL* u in recent.reverseObjectEnumerator) [dc noteNewRecentDocumentURL:[u.path isEqualToString:old.path] ? now : u];
    }
    // the place the file was being read at
    NSUserDefaults* ud = NSUserDefaults.standardUserDefaults;
    NSMutableDictionary* all = [[ud dictionaryForKey:@"positions"] mutableCopy];
    if (all[old.path]) {
        all[now.path] = all[old.path];
        [all removeObjectForKey:old.path];
        [ud setObject:all forKey:@"positions"];
        NSMutableArray* order = [[ud arrayForKey:@"positionsOrder"] mutableCopy] ?: [NSMutableArray array];
        const NSUInteger k = [order indexOfObject:old.path];
        if (k != NSNotFound) order[k] = now.path;
        [ud setObject:order forKey:@"positionsOrder"];
    }
    FPTrace(@"renamed %@ -> %@", old.lastPathComponent, now.lastPathComponent);
    return {};
}

// Rename File...: a name made from the document (its heading, its title, either with its date), or one typed.
static void renameFile(NSDocument* doc, NSWindow* window) {
    if (!doc.fileURL || !window) { NSBeep(); return; }
    std::vector<std::wstring> names;
    if ([doc isKindOfClass:[FPDocument class]] && ((FPDocument*)doc).pdf) names = filename::suggestions(*((FPDocument*)doc).pdf);
    std::wstring now = form::ws(doc.fileURL.lastPathComponent.stringByDeletingPathExtension);
    form::Fields f(2);
    f[0].kind = form::Field::Note;
    f[0].text = L"A new name for \u201C" + form::ws(doc.fileURL.lastPathComponent) + L"\u201D in the same folder. " +
                (names.empty() ? L"Type the name." : L"Pick a name made from the document (the arrow), or type your own.");
    f[1].label = L"New name:";
    f[1].text = names.empty() ? now : names[0];
    f[1].choices = names;
    __weak NSDocument* weakDoc = doc;
    form::show(window, L"Rename File", f, L"Rename", [weakDoc](const form::Fields& got) -> std::wstring {
        NSDocument* d = weakDoc;
        if (!d) return {};
        std::wstring to;
        return renameDocument(d, got[1].text, to);   // a reason keeps the form open, to try another name
    }, nullptr);
}

NSMenu* FPTabMenuFor(NSWindow* tab) {
    NSDocument* doc = tab.windowController.document;
    NSURL* url = doc.fileURL;
    const BOOL onDisk = url && [NSFileManager.defaultManager fileExistsAtPath:url.path];
    NSMenu* m = [[NSMenu alloc] initWithTitle:@"Tab"];
    m.autoenablesItems = NO;
    __weak NSWindow* weakTab = tab;
    __weak NSDocument* weakDoc = doc;
    add(m, @"Open Directory Having This File", onDisk, ^{ FPShowFileInFolder(weakDoc); });
    add(m, @"Copy the File's Path", url != nil, ^{
        [NSPasteboard.generalPasteboard clearContents];
        [NSPasteboard.generalPasteboard setString:weakDoc.fileURL.path ?: @"" forType:NSPasteboardTypeString];
    });
    add(m, @"Rename File\u2026", onDisk, ^{ renameFile(weakDoc, weakTab); });
    [m addItem:[NSMenuItem separatorItem]];
    add(m, @"Open in New Window", tab.tabbedWindows.count > 1, ^{ [weakTab moveTabToNewWindow:nil]; });
    [m addItem:[NSMenuItem separatorItem]];
    add(m, @"Close Tab", YES, ^{ [weakTab performClose:nil]; });
    add(m, @"Close Other Tabs", tab.tabbedWindows.count > 1, ^{
        for (NSWindow* w in [weakTab.tabbedWindows copy]) if (w != weakTab) [w performClose:nil];   // each asks about unsaved changes
    });
    return m;
}

@interface FPWindowController (TabMenu)
@end
@implementation FPWindowController (TabMenu)
- (IBAction)showFileInFolder:(id)sender { FPShowFileInFolder(self.document); }   // File > Open Directory Having This File
- (IBAction)uiTabMenu:(id)sender {   // the build check: the tab menu's items, written to the trace
    NSMutableArray* titles = [NSMutableArray array];
    for (NSMenuItem* i in FPTabMenuFor(self.window).itemArray) if (!i.separatorItem) [titles addObject:[NSString stringWithFormat:@"%@%@", i.title, i.enabled ? @"" : @" (greyed)"]];
    FPTrace(@"tab menu: %@", [titles componentsJoinedByString:@" | "]);
}
- (IBAction)uiRenameTab:(id)sender {   // the build check: Rename File... from the tab menu (FEATHER_UI_PRESS presses Rename)
    FPTrace(@"rename from %@", [(NSDocument*)self.document fileURL].lastPathComponent);
    for (NSMenuItem* i in FPTabMenuFor(self.window).itemArray)
        if ([i.title hasPrefix:@"Rename File"]) { [NSApp sendAction:i.action to:i.target from:i]; break; }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        FPDocument* d = self.document;
        FPTrace(@"after rename: file %@, title %@, engine path %s, edited %d", d.fileURL.lastPathComponent, self.window.title,
                d.pdf ? platform::utf8(d.pdf->path()).c_str() : "", d.isDocumentEdited);
    });
}
@end

void FPInstallTabMenu() {
    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskRightMouseDown | NSEventMaskLeftMouseDown handler:^NSEvent*(NSEvent* e) {
        if (e.type == NSEventTypeLeftMouseDown && !(e.modifierFlags & NSEventModifierFlagControl)) return e;   // ctrl-click is a right-click
        NSWindow* tab = tabWindowAt(e);
        if (!tab || ![tab.windowController isKindOfClass:[FPWindowController class]]) return e;
        [NSMenu popUpContextMenu:FPTabMenuFor(tab) withEvent:e forView:e.window.contentView.superview];
        return nil;   // instead of macOS's own tab menu
    }];
}
