#pragma once
// E-invoices: ZUGFeRD 2 / Factur-X (and XRechnung, ZUGFeRD 1, UBL) invoice data kept as XML inside a PDF. It is read
// and shown in words, checked against the EN 16931 rules and the Factur-X container rules (PDF/A-3, the attached file,
// its metadata), and made from an ordinary PDF invoice: its fields are read from the page, the person checks them in a
// plain "Label: value" form, and a PDF/A-3 copy is written with factur-x.xml inside (EN 16931 profile). Everything is
// done on the device.
#include <string>
#include <vector>
#include "document.hpp"

namespace einvoice {

struct Party {
    std::wstring name, street, postcode, city, country;   // country: ISO 3166 two letters
    std::wstring vatId, taxNumber, registration, email;   // VAT ID (BT-31/48), tax number (BT-32), legal registration (BT-30/47)
};

struct Line {
    std::wstring id, name, unit = L"C62";   // unit: UN/ECE Recommendation 20 code (C62 one, HUR hour, DAY day...)
    double quantity = 1, price = -1, net = -1, rate = -1;   // -1: not known
    std::wstring category = L"S";           // VAT category: S standard, Z zero, E exempt, AE reverse charge, K, G, O, L, M
};

struct Tax {
    std::wstring category = L"S", reason;   // reason: why exempt (E, AE, K, G, O)
    double rate = 0, basis = 0, amount = 0;
};

constexpr double kNone = -1e300;   // an amount that is not in the invoice

struct Invoice {
    std::string syntax;                  // "CII" (ZUGFeRD 2, Factur-X, XRechnung), "CII-1" (ZUGFeRD 1), "UBL"
    std::wstring profile;                // the specification identifier (BT-24)
    std::wstring number, type = L"380", date, dueDate, deliveryDate;   // dates as YYYY-MM-DD
    std::wstring currency = L"EUR", terms, buyerReference, orderReference, note;
    Party seller, buyer;
    std::wstring means, iban, bic, accountName;   // means: UNTDID 4461 (58 SEPA transfer, 30 transfer, 48 card...)
    std::vector<Line> lines;
    std::vector<Tax> taxes;
    double lineTotal = kNone, allowances = kNone, charges = kNone, taxBasis = kNone, taxTotal = kNone;
    double grandTotal = kNone, prepaid = kNone, due = kNone, rounding = kNone;
};

// The profile's name in words: "EN 16931 (Factur-X, ZUGFeRD 2 Comfort)", "XRechnung 3.0", "BASIC WL"...
std::wstring profileName(const std::wstring& id);
// True for the profiles that carry no invoice lines (MINIMUM, BASIC WL).
bool headerOnly(const std::wstring& id);

// The e-invoice file attached to a PDF, and what its container says about it.
struct Found {
    bool present = false;
    int attachment = -1;                 // its index among the document's attached files
    std::wstring fileName;
    std::string xml;
    std::string relationship;            // its file specification's /AFRelationship (empty: none)
    std::string mime;                    // the embedded file's /Subtype ("text/xml")
    bool inAF = false;                   // listed in the document catalogue's /AF
    int pdfaPart = 0;                    // from the XMP metadata (0: not PDF/A)
    std::string pdfaConformance;
    std::wstring xmpFileName, xmpLevel, xmpType, xmpVersion;   // Factur-X (fx:) or ZUGFeRD (zf:) metadata
};

// False when the document holds no e-invoice (an attached factur-x.xml, zugferd-invoice.xml, xrechnung.xml, or any
// attached XML whose root is a CII or UBL invoice).
bool find(Document& d, Found& f);

// CII (D16B: ZUGFeRD 2, Factur-X, XRechnung CII), ZUGFeRD 1 and UBL 2.1 (Invoice, CreditNote).
bool parse(const std::string& xml, Invoice& inv, std::wstring& error);

enum class Level { Ok, Warning, Error };
struct Finding {
    Level level = Level::Ok;
    std::string rule;                    // "BR-CO-15", "PDF/A-3", ...
    std::wstring message;
};
// The EN 16931 rules an invoice can be checked against without the official tools (mandatory fields, sums, VAT
// breakdown, codes, dates, IBAN); with `container`, also the Factur-X / ZUGFeRD rules for the PDF.
std::vector<Finding> check(const Invoice& inv, const Found* container);
int errors(const std::vector<Finding>& f);
int warnings(const std::vector<Finding>& f);

// The invoice in words: plain text with its amounts lined up, for a window.
std::wstring describe(const Invoice& inv);
// The invoice and its check as Markdown (textpdf::build makes a readable PDF of it).
std::wstring report(const Invoice& inv, const std::vector<Finding>& findings, const std::wstring& name);

// ---- making one ----

// The fields read from an ordinary invoice's text (labels in English, German and French): number, dates, parties,
// VAT IDs, IBAN, the lines of its table, the totals. What could not be read is left empty for the person to fill in.
Invoice guess(Document& d);
// Lines' missing amounts, the VAT breakdown and the totals worked out from the lines (as EN 16931 wants them).
void complete(Invoice& inv);
// "Label: value" lines for a person to check and edit; fromForm reads them back (and completes the invoice).
std::wstring toForm(const Invoice& inv);
bool fromForm(const std::wstring& form, Invoice& inv, std::wstring& error);
// The invoice as CII XML, EN 16931 profile (Factur-X 1.0 / ZUGFeRD 2 "EN 16931").
std::string toXml(const Invoice& inv);
// A PDF/A-3 copy of `src` with the invoice inside as factur-x.xml, as Factur-X and ZUGFeRD 2 ask.
bool make(Document& src, const Invoice& inv, std::vector<unsigned char>& out, std::wstring& error);

// ---- What the apps show (the same on Windows, macOS, Android and iOS) ----
struct Shown {
    bool present = false;    // the PDF carries an e-invoice
    bool readable = false;   // and its XML could be read
    std::wstring fileName;   // the attached file's name
    std::wstring headline;   // one sentence: what it is and what the check found
    std::wstring text;       // the invoice in words, then the check, for a text view
    std::string xml;         // the XML, to save as a file of its own
    int errors = 0, warnings = 0;
};
Shown show(Document& d);
// The readable view and the check as a PDF, to open in a tab of its own.
bool reportPdf(Document& d, std::vector<unsigned char>& pdf);
// The form to edit before making an e-invoice of an ordinary PDF invoice: what could be read from its pages.
std::wstring draft(Document& d);
// What is wrong with an edited form, one problem a line (empty: it can be made); warnings alone do not stop it.
std::wstring formProblems(const std::wstring& form);
// Makes the Factur-X PDF/A-3 of `d` from the edited form; `error` says why not.
bool makeFromForm(Document& d, const std::wstring& form, std::vector<unsigned char>& pdf, std::wstring& error);

// Small helpers (also for the tests): an amount written as EN 16931 wants it ("1234.50"), and read back.
std::string amountText(double v, int decimals = 2);
bool readAmount(const std::string& s, double& v);

} // namespace einvoice
