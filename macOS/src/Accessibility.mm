// Tools > Accessibility: Check and Fix, as on Windows: what screen readers, keyboards and magnifiers need, what is
// missing, and the fixes that need no person (title, language, the title shown, tab order, links, field tooltips).
// Tools > Accessibility: Tags (PDF/UA): what each part of the pages is, the reading order, picture descriptions, and the
// PDF/UA check.
#import <Cocoa/Cocoa.h>
#import "WindowController.h"
#import "FPDocument.h"
#import "Form.h"
#import "Trace.h"
#include <algorithm>
#include "access.hpp"
#include "platform.hpp"
#include "textpdf.hpp"

using form::Field;
using form::Fields;
using form::ns;

@interface FPWindowController (Accessibility)
- (IBAction)uaTags:(id)sender;
@end

@implementation FPWindowController (Accessibility)

- (IBAction)accessibilityCheck:(id)sender {
    Document* d = self.pdf;
    if (!d) return;
    const auto items = a11y::check(*d);
    int failed = 0, person = 0, fixable = 0;
    std::wstring summary, title;
    for (const auto& i : items) {
        if (i.id == "title" && i.result == a11y::Result::Passed && i.detail.size() > 2) title = i.detail.substr(1, i.detail.size() - 2);
        if (i.result == a11y::Result::Passed) continue;
        (i.result == a11y::Result::Failed ? failed : person)++;
        fixable += i.fixable;
        summary += (i.result == a11y::Result::Failed ? L"✗ " : L"? ") + i.rule + L"\n    " + i.detail + (i.fixable ? L" (Fix puts this right.)" : L"") + L"\n\n";
    }
    FPTrace(@"access: %d checks, %d failed, %d for a person, %d fixable", static_cast<int>(items.size()), failed, person, fixable);
    summary = std::to_wstring(items.size() - static_cast<size_t>(failed + person)) + L" of " + std::to_wstring(items.size()) + L" checks passed; " +
              std::to_wstring(failed) + L" not met, " + std::to_wstring(person) + L" for a person to check.\n\n" + summary;
    if (title.empty()) title = a11y::suggestedTitle(*d);
    static const std::vector<std::pair<std::wstring, std::wstring>> langs = {
        {L"English (United States)", L"en-US"}, {L"English (United Kingdom)", L"en-GB"}, {L"English (India)", L"en-IN"}, {L"Hindi", L"hi-IN"},
        {L"Kannada", L"kn-IN"}, {L"Tamil", L"ta-IN"}, {L"Telugu", L"te-IN"}, {L"Malayalam", L"ml-IN"}, {L"Marathi", L"mr-IN"}, {L"Bengali", L"bn-IN"},
        {L"Gujarati", L"gu-IN"}, {L"French", L"fr-FR"}, {L"German", L"de-DE"}, {L"Spanish", L"es-ES"}, {L"Portuguese", L"pt-BR"}, {L"Chinese", L"zh-CN"},
        {L"Japanese", L"ja-JP"}, {L"Arabic", L"ar"}};
    std::vector<std::wstring> names;
    int choice = 0;
    NSString* mine = [NSLocale.currentLocale.localeIdentifier stringByReplacingOccurrencesOfString:@"_" withString:@"-"];
    for (size_t i = 0; i < langs.size(); ++i) {
        names.push_back(langs[i].first);
        if ([ns(langs[i].second) caseInsensitiveCompare:mine] == NSOrderedSame) choice = static_cast<int>(i);
    }
    Fields f(6);
    f[0] = {Field::Note, L"", {}, summary};
    f[1] = {Field::Text, L"Title:", {}, title};
    f[2] = {Field::Choice, L"Language of the text:", names, L"", choice};
    f[3] = {Field::Check, L"Fix what can be fixed now (title, language, tab order, links, field tooltips)"};
    f[3].checked = fixable > 0;
    f[4] = {Field::Check, L"Open the full report"};
    f[5] = {Field::Check, L"Then tag it for screen readers (PDF/UA): reading order, the kind of each part, picture descriptions"};
    __weak FPWindowController* weak = self;
    form::show(self.window, L"Accessibility check", f, L"OK", nullptr, [weak, d](const Fields& v) {
        const bool fix = v[3].checked, report = v[4].checked, tags = v[5].checked;   // read now: the answers go with the form
        a11y::FixOptions o;
        o.titleText = v[1].text;
        o.language = langs[static_cast<size_t>(std::clamp(v[2].choice, 0, static_cast<int>(langs.size()) - 1))].second;
        dispatch_async(dispatch_get_main_queue(), ^{
            FPWindowController* me = weak;
            if (!me) return;
            std::wstring msg;
            if (fix) {
                const auto done = a11y::fix(*d, o);
                if (!done.empty()) [me afterChange];
                for (const auto& line : done) msg += L"• " + line + L"\n";
                int still = 0;
                for (const auto& i : a11y::check(*d)) still += i.result == a11y::Result::Failed;
                FPTrace(@"access: fixed %d, still failed %d", static_cast<int>(done.size()), still);
            }
            if (report) {
                std::vector<unsigned char> pdf;
                if (textpdf::build(a11y::report(a11y::check(*d), d->title()), true, pdf).ok)
                    [FPDocument openNewWithBytes:std::move(pdf) name:ns(L"Accessibility report - " + d->title())];
            }
            if (!msg.empty()) form::message(me.window, L"Fixed:\n" + msg + L"\nSave the document to keep the changes; Undo takes them back.",
                                            false, tags ? std::function<void()>([weak] { [weak uaTags:nil]; }) : nullptr);
            else if (tags) [me uaTags:nil];
        });
    });
}

static std::wstring counted(int n, const wchar_t* one, const wchar_t* many) { return std::to_wstring(n) + L" " + (n == 1 ? one : many); }

- (IBAction)uaTags:(id)sender {
    Document* d = self.pdf;
    if (!d) return;
    if (d->isProtected()) { form::message(self.window, L"A password-protected document cannot be tagged. Remove the password first.", true); return; }
    auto plan = std::make_shared<a11y::TagPlan>(a11y::planTags(*d));
    const std::vector<a11y::Item> before = a11y::checkUA(*d);
    int pictures = 0, undescribed = 0;
    for (const auto& t : plan->tags)
        if (t.kind == a11y::Tag::Figure) { ++pictures; undescribed += t.alt.empty(); }
    FPTrace(@"uatags: %d parts, %d pictures, %d without a description, tagged %d, meets %d", static_cast<int>(plan->tags.size()), pictures, undescribed,
            plan->tagged, a11y::meetsUA(before));
    if (plan->tags.empty()) { form::message(self.window, L"These pages hold no text or pictures to tag. A scanned page needs its text recognised first (Tools > Recognize Text)."); return; }
    std::wstring text = a11y::planText(*plan);
    if (const char* describe = getenv("FEATHER_UI_UA_DESCRIBE")) {   // the build check: each picture described, as a person would
        const std::wstring w = platform::wide(describe);
        for (size_t at = 0; (at = text.find(L" Figure:\n", at)) != std::wstring::npos; at += 9 + w.size()) text.insert(at + 8, L" " + w);
    }
    std::wstring intro = a11y::meetsUA(before) ? L"This file meets PDF/UA already. " : L"This file does not meet PDF/UA yet. ";
    intro += std::wstring(plan->tagged ? L"It has tags; the plan below follows them where they match the pages, and tagging replaces them. " : L"It has no tags. ") +
             L"Screen readers read the parts below in this order, one a line:\n"
             L"• Move a line to change the reading order; take a line out for something not to be read (it becomes decoration).\n"
             L"• The word before the colon says what the part is: " + std::wstring(a11y::planKinds()) + L".\n"
             L"• A picture's description goes after \"Figure:\" (what the picture shows, in a sentence). Decorative pictures: write Decoration instead of Figure.";
    if (pictures) intro += L"\n\n" + counted(pictures, L"picture", L"pictures") + L", " + (undescribed ? counted(undescribed, L"without a description", L"without descriptions") : L"all described") + L".";
    Fields f(3);
    f[0] = {Field::Note, L"", {}, intro};
    f[1] = {Field::Lines, L"", {}, text};
    f[2] = {Field::Check, L"Open the PDF/UA check report afterwards"};
    f[2].checked = true;
    __weak FPWindowController* weak = self;
    form::show(self.window, L"Tags for accessibility (PDF/UA)", f, L"Tag",
        [plan](const Fields& v) {
            a11y::TagPlan p = *plan;
            std::wstring problem;
            return a11y::readPlan(v[1].text, p, problem) ? std::wstring() : problem;
        },
        [weak, d, plan](const Fields& v) {
            const std::wstring edited = v[1].text;
            const bool report = v[2].checked;
            dispatch_async(dispatch_get_main_queue(), ^{
                FPWindowController* me = weak;
                if (!me) return;
                a11y::TagPlan p = *plan;
                std::wstring problem, err;
                if (!a11y::readPlan(edited, p, problem)) return;   // (the form checked it)
                a11y::TagResult r;
                if (!a11y::applyTags(*d, p, r, err)) {
                    FPTrace(@"uatags: not tagged");
                    form::message(me.window, L"The document could not be tagged.\n\n" + err, true);
                    return;
                }
                [me afterChange];
                const std::vector<a11y::Item> after = a11y::checkUA(*d);
                int failed = 0;
                std::wstring left;
                for (const auto& i : after)
                    if (i.result == a11y::Result::Failed) { ++failed; left += L"• " + i.rule + L": " + i.detail + L"\n"; }
                FPTrace(@"uatags: tagged %d parts on %d pages, %d pictures (%d described), %d annotations; still failed %d", r.elements, r.pages, r.figures,
                        r.described, r.annotations, failed);
                if (const char* to = getenv("FEATHER_UI_UA_TO")) {   // the build check: the tagged document as it would be saved
                    std::vector<unsigned char> bytes;
                    if (d->serialize(bytes) && Document::writeFile(platform::wide(to), bytes) == SaveResult::Ok) FPTrace(@"uatags: saved");
                }
                if (report) {
                    std::vector<unsigned char> pdf;
                    if (textpdf::build(a11y::reportUA(after, d->title()), true, pdf).ok) {
                        FPTrace(@"uatags: report %zu bytes", pdf.size());
                        [FPDocument openNewWithBytes:std::move(pdf) name:ns(L"PDF/UA report - " + d->title())];
                    }
                }
                std::wstring msg = L"Tagged: " + counted(r.elements, L"part", L"parts") + L" on " + counted(r.pages, L"page", L"pages");
                if (r.figures) msg += L", " + counted(r.figures, L"picture", L"pictures") + L" (" + std::to_wstring(r.described) + L" described)";
                if (r.annotations) msg += L", " + counted(r.annotations, L"link or comment", L"links and comments");
                msg += L".\n";
                for (const auto& n : r.notes) msg += L"• " + n + L"\n";
                msg += failed ? L"\nStill not met for PDF/UA:\n" + left : L"\nThe file now meets PDF/UA (what only a person can judge aside: read it once with VoiceOver).\n";
                msg += L"\nSave the document to keep the tags; Undo takes them back.";
                if (!getenv("FEATHER_UI_UA_TO")) form::message(me.window, msg, failed > 0);
            });
        });
}

@end
