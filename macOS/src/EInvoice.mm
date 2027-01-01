// File > E-invoice (ZUGFeRD / Factur-X), as on Windows: the invoice inside a PDF shown in words and checked (EN 16931 rules,
// sums, IBAN, the PDF/A-3 container), its XML saved, a report opened; or, for an ordinary PDF invoice, a Factur-X one made
// of it from what was read on its pages, after the person has checked and corrected the fields.
#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "WindowController.h"
#import "FPDocument.h"
#import "Form.h"
#import "Trace.h"
#include <algorithm>
#include "einvoice.hpp"
#include "platform.hpp"

using form::Field;
using form::Fields;
using form::ns;

@interface FPWindowController (EInvoice)
@end

@implementation FPWindowController (EInvoice)

static std::wstring baseName(Document* d) {
    std::wstring base = d->title();
    if (base.find_last_of(L'.') != std::wstring::npos) base.resize(base.find_last_of(L'.'));
    return base;
}

- (IBAction)showEInvoice:(id)sender {
    Document* d = self.pdf;
    if (!d) return;
    const einvoice::Shown v = einvoice::show(*d);
    FPTrace(@"einvoice: present %d readable %d errors %d warnings %d", v.present, v.readable, v.errors, v.warnings);
    __weak FPWindowController* weak = self;
    if (v.present) {
        Fields f(4);
        f[0] = {Field::Note, L"", {}, v.headline};
        f[1] = {Field::Note, L"", {}, v.text};
        f[2] = {Field::Check, L"Save the invoice's XML as a file of its own"};
        f[3] = {Field::Check, L"Open the invoice and the check as a report"};
        f[3].checked = getenv("FEATHER_UI_EINVOICE_REPORT") != nullptr;   // (the build check)
        auto xml = std::make_shared<std::string>(v.xml);
        const std::wstring name = v.fileName.empty() ? baseName(d) + L".xml" : v.fileName;
        form::show(self.window, L"E-invoice", f, L"OK", nullptr, [weak, d, xml, name](const Fields& a) {
            const bool save = a[2].checked, report = a[3].checked;
            dispatch_async(dispatch_get_main_queue(), ^{
                FPWindowController* me = weak;
                if (!me) return;
                if (report) {
                    std::vector<unsigned char> pdf;
                    if (einvoice::reportPdf(*d, pdf)) {
                        FPTrace(@"einvoice: report %zu bytes", pdf.size());
                        [FPDocument openNewWithBytes:std::move(pdf) name:ns(L"E-invoice report - " + d->title())];
                    }
                }
                if (!save) return;
                NSSavePanel* p = [NSSavePanel savePanel];
                p.nameFieldStringValue = ns(name);
                p.allowedContentTypes = @[ UTTypeXML ];
                p.title = @"Save the e-invoice XML as";
                [p beginSheetModalForWindow:me.window completionHandler:^(NSModalResponse r) {
                    if (r != NSModalResponseOK) return;
                    if (Document::writeFile(platform::wide(p.URL.fileSystemRepresentation), std::vector<unsigned char>(xml->begin(), xml->end())) != SaveResult::Ok)
                        form::message(me.window, L"The XML could not be saved there.", true);
                }];
            });
        });
        return;
    }
    const std::wstring draft = einvoice::draft(*d);
    int lines = 0;
    for (size_t at = 0; (at = draft.find(L"\nLine: ", at)) != std::wstring::npos; ++at) ++lines;
    FPTrace(@"einvoice: draft with %d lines", lines);
    Fields f(2);
    f[0] = {Field::Note, L"", {}, L"This PDF has no e-invoice inside. Feather PDF can make a Factur-X / ZUGFeRD one of it (EN 16931): a PDF/A-3 copy "
                                      L"with the invoice's data attached as XML, which accounting software reads.\n\nBelow is what was read from the pages, "
                                      L"one item a line as \"Name: value\"; each invoice line as \"Line: description | quantity | unit | price | VAT % | category\". "
                                      L"Put right what is wrong and fill in what is missing; Make checks the invoice first."};
    f[1] = {Field::Lines, L"", {}, draft};
    const std::wstring suggested = baseName(d) + L" (e-invoice).pdf";
    form::show(self.window, L"Make an e-invoice (Factur-X / ZUGFeRD)", f, L"Make…",
        [](const Fields& v) {
            const std::wstring p = einvoice::formProblems(v[1].text);
            return p.empty() ? std::wstring() : L"The e-invoice cannot be made yet. Put these right first:\n" + p;
        },
        [weak, d, suggested](const Fields& v) {
            const std::wstring text = v[1].text;
            dispatch_async(dispatch_get_main_queue(), ^{
                FPWindowController* me = weak;
                if (!me) return;
                auto out = std::make_shared<std::vector<unsigned char>>();
                std::wstring err;
                if (!einvoice::makeFromForm(*d, text, *out, err)) {
                    FPTrace(@"einvoice: not made");
                    form::message(me.window, L"The e-invoice could not be made.\n\n" + err, true);
                    return;
                }
                FPTrace(@"einvoice: made %zu bytes", out->size());
                auto write = [me, out](const std::wstring& path) {
                    if (Document::writeFile(path, *out) != SaveResult::Ok) { form::message(me.window, L"The e-invoice could not be saved there.", true); return; }
                    FPTrace(@"einvoice: saved");
                    [NSDocumentController.sharedDocumentController openDocumentWithContentsOfURL:[NSURL fileURLWithPath:ns(path)] display:YES
                                                                               completionHandler:^(NSDocument*, BOOL, NSError*) {}];
                };
                if (const char* to = getenv("FEATHER_UI_EINVOICE_TO")) { write(platform::wide(to)); return; }   // the build check
                NSSavePanel* p = [NSSavePanel savePanel];
                p.nameFieldStringValue = ns(suggested);
                p.allowedContentTypes = @[ UTTypePDF ];
                p.title = @"Save the e-invoice as";
                [p beginSheetModalForWindow:me.window completionHandler:^(NSModalResponse r) {
                    if (r == NSModalResponseOK) write(platform::wide(p.URL.fileSystemRepresentation));
                }];
            });
        });
}

@end
