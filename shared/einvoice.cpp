#include "einvoice.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwctype>
#include <functional>
#include <map>
#include <set>
#include "attach.hpp"
#include "exporter.hpp"
#include "flate.hpp"
#include "pdfa.hpp"
#include "pdfedit.hpp"
#include "platform.hpp"
#include "tables.hpp"
#include "textpdf.hpp"
#include "xmlread.hpp"

namespace einvoice {
namespace {

using xmlread::Node;

// Letters past ASCII count as letters whatever the C library's locale is (März, Straße, numéro).
bool alpha(wchar_t c) { return std::iswalpha(static_cast<wint_t>(c)) || (c >= 0xC0 && c != 0xD7 && c != 0xF7); }
bool alnum(wchar_t c) { return alpha(c) || (c >= L'0' && c <= L'9'); }

bool known(double v) { return v > kNone / 2; }
double round2(double v) { return std::round(v * 100.0) / 100.0; }
bool same(double a, double b, double slack = 0.005) { return std::fabs(a - b) <= slack; }

std::wstring W(const std::string& s) { return platform::wide(s); }
std::string U(const std::wstring& s) { return platform::utf8(s); }

std::wstring trim(std::wstring s) {
    size_t a = 0, b = s.size();
    while (a < b && (std::iswspace(s[a]) || s[a] == 0xA0)) ++a;
    while (b > a && (std::iswspace(s[b - 1]) || s[b - 1] == 0xA0)) --b;
    return s.substr(a, b - a);
}

std::wstring lower(std::wstring s) {
    for (auto& c : s) c = (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? static_cast<wchar_t>(c + 0x20) : static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring upper(std::wstring s) {
    for (auto& c : s) c = (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? static_cast<wchar_t>(c - 0x20) : static_cast<wchar_t>(std::towupper(c));
    return s;
}

// ---- amounts and dates, the same in every locale ----

std::wstring money(double v) { return known(v) ? W(amountText(v, 2)) : L"-"; }

std::wstring quantityText(double q) {
    std::string s = amountText(q, 4);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return W(s);
}

std::wstring rateText(double r) {
    std::string s = amountText(r, 2);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return W(s);
}

bool realDate(int y, int m, int d) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (y < 1900 || y > 2200 || m < 1 || m > 12 || d < 1) return false;
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return d <= days[m - 1] + (m == 2 && leap ? 1 : 0);
}

std::wstring isoDate(int y, int m, int d) {
    wchar_t b[16];
    swprintf(b, 16, L"%04d-%02d-%02d", y, m, d);
    return b;
}

// "20240305" (format 102) or "2024-03-05" -> "2024-03-05"; empty when it is neither.
std::wstring dateFrom(const std::wstring& t) {
    std::wstring digits;
    for (wchar_t c : t) if (std::iswdigit(c)) digits += c; else if (c != L'-') return L"";
    if (digits.size() != 8) return L"";
    const int y = std::stoi(digits.substr(0, 4)), m = std::stoi(digits.substr(4, 2)), d = std::stoi(digits.substr(6, 2));
    return realDate(y, m, d) ? isoDate(y, m, d) : L"";
}

std::string date102(const std::wstring& iso) {
    std::string s;
    for (wchar_t c : iso) if (std::iswdigit(c)) s += static_cast<char>(c);
    return s;
}

std::wstring dateWords(const std::wstring& iso) {
    static const wchar_t* months[] = {L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December"};
    if (iso.size() != 10) return iso.empty() ? L"-" : iso;
    const int m = std::stoi(iso.substr(5, 2));
    if (m < 1 || m > 12) return iso;
    return std::to_wstring(std::stoi(iso.substr(8, 2))) + L" " + months[m - 1] + L" " + iso.substr(0, 4);
}

// ---- codes ----

bool inList(const std::wstring& v, std::initializer_list<const wchar_t*> l) {
    for (const wchar_t* x : l) if (v == x) return true;
    return false;
}

const std::initializer_list<const wchar_t*> kCurrencies = {
    L"EUR", L"USD", L"GBP", L"CHF", L"INR", L"JPY", L"CNY", L"SEK", L"NOK", L"DKK", L"PLN", L"CZK", L"HUF", L"RON", L"BGN", L"HRK",
    L"ISK", L"TRY", L"CAD", L"AUD", L"NZD", L"SGD", L"HKD", L"ZAR", L"BRL", L"MXN", L"AED", L"SAR", L"KRW", L"RUB", L"UAH", L"ILS", L"THB",
    L"MYR", L"IDR", L"PHP", L"VND", L"EGP", L"NGN", L"KES", L"PKR", L"BDT", L"LKR", L"NPR", L"QAR", L"KWD", L"BHD", L"OMR", L"CLP", L"COP",
    L"PEN", L"ARS", L"TWD", L"MAD", L"TND", L"RSD", L"MKD", L"ALL", L"BAM", L"GEL", L"AMD", L"AZN", L"KZT", L"BYN", L"MDL"};

const std::initializer_list<const wchar_t*> kTypes = {L"380", L"381", L"383", L"384", L"386", L"389", L"751", L"875", L"876", L"877", L"261", L"262", L"295", L"326", L"396", L"780", L"81", L"82", L"84", L"102", L"218", L"219", L"331", L"382", L"385", L"387", L"388", L"390", L"393", L"394", L"395", L"456", L"457", L"527", L"532", L"553", L"575", L"623", L"633", L"935"};

const std::initializer_list<const wchar_t*> kCategories = {L"S", L"Z", L"E", L"AE", L"K", L"G", L"O", L"L", L"M"};

// The units invoices use most (UN/ECE Recommendation 20, with 21 for packages).
const std::initializer_list<const wchar_t*> kUnits = {
    L"C62", L"H87", L"EA", L"XPP", L"HUR", L"DAY", L"WEE", L"MON", L"ANN", L"MIN", L"SEC", L"KGM", L"GRM", L"TNE", L"MTR", L"KMT", L"CMT",
    L"MMT", L"MTK", L"MTQ", L"LTR", L"MLT", L"SET", L"PR", L"LS", L"XBX", L"XPK", L"XCT", L"XPA", L"XRO", L"XBG", L"XBO", L"XCR", L"XPX",
    L"KWH", L"MWH", L"NAR", L"NPR", L"P1", L"E48", L"QH", L"HAR", L"D64", L"XSA", L"XTU", L"ZZ", L"LM", L"KWT", L"TMS", L"IE", L"PCE"};

bool vatIdShape(const std::wstring& v) {
    if (v.size() < 4 || !std::iswupper(v[0]) || !std::iswupper(v[1])) return false;
    for (size_t i = 2; i < v.size(); ++i) if (!alnum(v[i]) && v[i] != L'+' && v[i] != L'*' && v[i] != L'.') return false;
    return true;
}

bool ibanValid(std::wstring iban) {
    iban.erase(std::remove(iban.begin(), iban.end(), L' '), iban.end());
    iban = upper(iban);
    if (iban.size() < 15 || iban.size() > 34 || !std::iswupper(iban[0]) || !std::iswupper(iban[1]) || !std::iswdigit(iban[2]) || !std::iswdigit(iban[3])) return false;
    const std::wstring r = iban.substr(4) + iban.substr(0, 4);
    int mod = 0;
    for (wchar_t c : r) {
        if (std::iswdigit(c)) mod = (mod * 10 + (c - L'0')) % 97;
        else if (c >= L'A' && c <= L'Z') { const int v = c - L'A' + 10; mod = (mod * 100 + v) % 97; }
        else return false;
    }
    return mod == 1;
}

bool bicShape(const std::wstring& b) {
    if (b.size() != 8 && b.size() != 11) return false;
    for (size_t i = 0; i < b.size(); ++i) if (i < 6 ? !std::iswupper(b[i]) : !alnum(b[i])) return false;
    return true;
}

// The SEPA countries (a transfer to their IBANs is a SEPA credit transfer, code 58).
bool sepa(const std::wstring& iban) {
    static const std::set<std::wstring> c = {L"AT", L"BE", L"BG", L"CH", L"CY", L"CZ", L"DE", L"DK", L"EE", L"ES", L"FI", L"FR", L"GB", L"GR",
                                             L"HR", L"HU", L"IE", L"IS", L"IT", L"LI", L"LT", L"LU", L"LV", L"MC", L"MT", L"NL", L"NO", L"PL",
                                             L"PT", L"RO", L"SE", L"SI", L"SK", L"SM", L"VA", L"AD", L"GI"};
    return iban.size() >= 2 && c.count(upper(iban.substr(0, 2)));
}

std::wstring categoryWords(const std::wstring& c) {
    if (c == L"S") return L"standard rate";
    if (c == L"Z") return L"zero rated";
    if (c == L"E") return L"exempt";
    if (c == L"AE") return L"reverse charge";
    if (c == L"K") return L"intra-EU supply";
    if (c == L"G") return L"export outside the EU";
    if (c == L"O") return L"not subject to VAT";
    if (c == L"L") return L"Canary Islands tax";
    if (c == L"M") return L"Ceuta and Melilla tax";
    return c;
}

std::wstring typeWords(const std::wstring& t) {
    if (t == L"380") return L"commercial invoice";
    if (t == L"381") return L"credit note";
    if (t == L"384") return L"corrected invoice";
    if (t == L"386") return L"prepayment invoice";
    if (t == L"389") return L"self-billed invoice";
    if (t == L"875") return L"partial construction invoice";
    if (t == L"876") return L"partial final construction invoice";
    if (t == L"877") return L"final construction invoice";
    if (t == L"751") return L"invoice information";
    if (t == L"326") return L"partial invoice";
    return L"document type " + t;
}

std::wstring unitWords(const std::wstring& u) {
    static const std::map<std::wstring, std::wstring> m = {
        {L"C62", L"unit"}, {L"H87", L"piece"}, {L"EA", L"each"}, {L"XPP", L"piece"}, {L"PCE", L"piece"}, {L"HUR", L"hour"}, {L"DAY", L"day"},
        {L"WEE", L"week"}, {L"MON", L"month"}, {L"ANN", L"year"}, {L"MIN", L"minute"}, {L"KGM", L"kg"}, {L"GRM", L"g"}, {L"TNE", L"tonne"},
        {L"MTR", L"m"}, {L"KMT", L"km"}, {L"MTK", L"m\u00B2"}, {L"MTQ", L"m\u00B3"}, {L"LTR", L"litre"}, {L"SET", L"set"}, {L"LS", L"lump sum"},
        {L"KWH", L"kWh"}, {L"PR", L"pair"}, {L"XBX", L"box"}};
    auto it = m.find(u);
    return it == m.end() ? u : it->second;
}

}  // namespace

// ---- amounts ----

std::string amountText(double v, int decimals) {
    if (!known(v)) return "";
    long long scale = 1;
    for (int i = 0; i < decimals; ++i) scale *= 10;
    long long n = std::llround(v * static_cast<double>(scale));
    const bool neg = n < 0;
    if (neg) n = -n;
    std::string s = std::to_string(n / scale);
    if (decimals > 0) {
        std::string f = std::to_string(n % scale);
        s += "." + std::string(static_cast<size_t>(decimals) - f.size(), '0') + f;
    }
    return (neg ? "-" : "") + s;
}

bool readAmount(const std::string& in, double& v) {
    size_t i = 0;
    while (i < in.size() && std::isspace(static_cast<unsigned char>(in[i]))) ++i;
    bool neg = false;
    if (i < in.size() && (in[i] == '-' || in[i] == '+')) neg = in[i++] == '-';
    double whole = 0, frac = 0, scale = 1;
    bool digits = false;
    while (i < in.size() && std::isdigit(static_cast<unsigned char>(in[i]))) { whole = whole * 10 + (in[i++] - '0'); digits = true; }
    if (i < in.size() && in[i] == '.') {
        ++i;
        while (i < in.size() && std::isdigit(static_cast<unsigned char>(in[i]))) { frac = frac * 10 + (in[i++] - '0'); scale *= 10; digits = true; }
    }
    while (i < in.size() && std::isspace(static_cast<unsigned char>(in[i]))) ++i;
    if (!digits || i != in.size()) return false;
    v = (whole + frac / scale) * (neg ? -1 : 1);
    return true;
}

// ---- profiles ----

std::wstring profileName(const std::wstring& id) {
    const std::wstring l = lower(id);
    if (l.empty()) return L"not stated";
    if (l.find(L"xrechnung") != std::wstring::npos) {
        const size_t v = l.find(L"xrechnung_");
        return L"XRechnung" + (v != std::wstring::npos ? L" " + id.substr(v + 10) : L"");
    }
    if (l.find(L"factur-x.eu:1p0:minimum") != std::wstring::npos) return L"MINIMUM (Factur-X, ZUGFeRD 2)";
    if (l.find(L"factur-x.eu:1p0:basicwl") != std::wstring::npos) return L"BASIC WL (Factur-X, ZUGFeRD 2)";
    if (l.find(L"factur-x.eu:1p0:basic") != std::wstring::npos) return L"BASIC (Factur-X, ZUGFeRD 2)";
    if (l.find(L"factur-x.eu:1p0:extended") != std::wstring::npos) return L"EXTENDED (Factur-X, ZUGFeRD 2)";
    if (l.find(L"urn:ferd:") != std::wstring::npos) {
        if (l.find(L"comfort") != std::wstring::npos) return L"ZUGFeRD 1 COMFORT";
        if (l.find(L"extended") != std::wstring::npos) return L"ZUGFeRD 1 EXTENDED";
        return L"ZUGFeRD 1 BASIC";
    }
    if (l.find(L"peppol") != std::wstring::npos) return L"Peppol BIS Billing 3";
    if (l == L"urn:cen.eu:en16931:2017") return L"EN 16931 (Factur-X, ZUGFeRD 2 \u201CEN 16931\u201D)";
    if (l.rfind(L"urn:cen.eu:en16931:2017", 0) == 0) return L"EN 16931 extension";
    return id;
}

bool headerOnly(const std::wstring& id) {
    const std::wstring l = lower(id);
    return l.find(L"1p0:minimum") != std::wstring::npos || l.find(L"1p0:basicwl") != std::wstring::npos;
}

// ---- reading the XML ----

namespace {

// The first element of that name anywhere inside `n` (depth first).
const Node* deep(const Node* n, const std::string& name) {
    if (!n) return nullptr;
    for (const auto& c : n->children) {
        if (c->name == name) return c.get();
        if (const Node* f = deep(c.get(), name)) return f;
    }
    return nullptr;
}

void deepAll(const Node* n, const std::string& name, std::vector<const Node*>& out) {
    if (!n) return;
    for (const auto& c : n->children) {
        if (c->name == name) out.push_back(c.get());
        else deepAll(c.get(), name, out);
    }
}

std::wstring text(const Node* n) { return n ? trim(W(n->trimmed())) : L""; }
std::wstring textIn(const Node* n, const std::string& path) { return n ? trim(W(n->textAt(path))) : L""; }

double amountOf(const Node* n) {
    double v;
    return n && readAmount(n->trimmed(), v) ? v : kNone;
}

std::wstring dateOf(const Node* n) {
    if (!n) return L"";
    const Node* s = deep(n, "DateTimeString");
    const std::wstring t = s ? text(s) : text(n);
    std::wstring d = dateFrom(t);
    if (d.empty() && t.size() >= 10) d = dateFrom(t.substr(0, 10));
    return d;
}

void ciiParty(const Node* p, Party& out) {
    if (!p) return;
    out.name = textIn(p, "Name");
    if (const Node* a = p->child("PostalTradeAddress")) {
        out.street = textIn(a, "LineOne");
        const std::wstring two = textIn(a, "LineTwo");
        if (!two.empty()) out.street += (out.street.empty() ? L"" : L", ") + two;
        out.postcode = textIn(a, "PostcodeCode");
        out.city = textIn(a, "CityName");
        out.country = textIn(a, "CountryID");
    }
    for (const Node* t : p->all("SpecifiedTaxRegistration")) {
        const Node* id = t->child("ID");
        if (!id) continue;
        const std::string scheme = id->attr("schemeID");
        if (scheme == "VA") out.vatId = text(id);
        else if (scheme == "FC") out.taxNumber = text(id);
    }
    out.registration = textIn(p, "SpecifiedLegalOrganization/ID");
    if (out.registration.empty()) out.registration = textIn(p, "ID");
    if (const Node* u = p->child("URIUniversalCommunication")) out.email = textIn(u, "URIID");
    if (out.email.empty()) out.email = textIn(p, "DefinedTradeContact/EmailURIUniversalCommunication/URIID");
}

bool parseCii(const Node& root, Invoice& inv) {
    inv.syntax = root.name == "CrossIndustryDocument" ? "CII-1" : "CII";
    inv.profile = W(root.textAt(root.name == "CrossIndustryDocument" ? "SpecifiedExchangedDocumentContext/GuidelineSpecifiedDocumentContextParameter/ID"
                                                                      : "ExchangedDocumentContext/GuidelineSpecifiedDocumentContextParameter/ID"));
    const Node* doc = root.child(root.name == "CrossIndustryDocument" ? "HeaderExchangedDocument" : "ExchangedDocument");
    if (doc) {
        inv.number = textIn(doc, "ID");
        inv.type = textIn(doc, "TypeCode");
        inv.date = dateOf(doc->child("IssueDateTime"));
        std::wstring notes;
        for (const Node* n : doc->all("IncludedNote")) {
            const std::wstring c = textIn(n, "Content");
            if (!c.empty()) notes += (notes.empty() ? L"" : L"\n") + c;
        }
        inv.note = notes;
    }
    const Node* tx = root.child(root.name == "CrossIndustryDocument" ? "SpecifiedSupplyChainTradeTransaction" : "SupplyChainTradeTransaction");
    if (!tx) return true;
    ciiParty(deep(tx, "SellerTradeParty"), inv.seller);
    ciiParty(deep(tx, "BuyerTradeParty"), inv.buyer);
    inv.buyerReference = text(deep(tx, "BuyerReference"));
    if (const Node* o = deep(tx, "BuyerOrderReferencedDocument")) inv.orderReference = textIn(o, "IssuerAssignedID");
    if (const Node* ev = deep(tx, "ActualDeliverySupplyChainEvent")) inv.deliveryDate = dateOf(ev);

    // the lines
    for (const Node* li : tx->all("IncludedSupplyChainTradeLineItem")) {
        Line l;
        l.id = text(deep(li, "LineID"));
        if (const Node* p = li->child("SpecifiedTradeProduct")) l.name = textIn(p, "Name");
        if (const Node* np = deep(li, "NetPriceProductTradePrice")) {
            l.price = amountOf(np->child("ChargeAmount"));
            double basis = amountOf(np->child("BasisQuantity"));
            if (known(l.price) && known(basis) && basis > 0) l.price /= basis;
        }
        if (const Node* q = deep(li, "BilledQuantity")) {
            l.quantity = amountOf(q);
            const std::string u = q->attr("unitCode");
            if (!u.empty()) l.unit = W(u);
        }
        if (const Node* t = deep(li, "ApplicableTradeTax")) {
            l.category = textIn(t, "CategoryCode");
            l.rate = amountOf(t->child(inv.syntax == "CII-1" ? "ApplicablePercent" : "RateApplicablePercent"));
            if (!known(l.rate)) l.rate = amountOf(t->child("ApplicablePercent"));
        }
        l.net = amountOf(deep(li, "LineTotalAmount"));
        if (!known(l.price)) l.price = -1;
        if (!known(l.net)) l.net = -1;
        if (!known(l.rate)) l.rate = -1;
        if (!known(l.quantity)) l.quantity = 0;
        inv.lines.push_back(l);
    }

    // settlement
    const Node* st = deep(tx, "ApplicableHeaderTradeSettlement");
    if (!st) st = deep(tx, "ApplicableSupplyChainTradeSettlement");
    if (!st) return true;
    inv.currency = textIn(st, "InvoiceCurrencyCode");
    if (const Node* pm = st->child("SpecifiedTradeSettlementPaymentMeans")) {
        inv.means = textIn(pm, "TypeCode");
        inv.iban = textIn(pm, "PayeePartyCreditorFinancialAccount/IBANID");
        if (inv.iban.empty()) inv.iban = textIn(pm, "PayeePartyCreditorFinancialAccount/ProprietaryID");
        inv.accountName = textIn(pm, "PayeePartyCreditorFinancialAccount/AccountName");
        inv.bic = textIn(pm, "PayeeSpecifiedCreditorFinancialInstitution/BICID");
    }
    for (const Node* t : st->all("ApplicableTradeTax")) {
        Tax x;
        x.amount = amountOf(t->child("CalculatedAmount"));
        x.basis = amountOf(t->child("BasisAmount"));
        x.category = textIn(t, "CategoryCode");
        x.rate = amountOf(t->child("RateApplicablePercent"));
        if (!known(x.rate)) x.rate = amountOf(t->child("ApplicablePercent"));
        x.reason = textIn(t, "ExemptionReason");
        if (x.reason.empty()) x.reason = textIn(t, "ExemptionReasonCode");
        inv.taxes.push_back(x);
    }
    if (const Node* pt = st->child("SpecifiedTradePaymentTerms")) {
        inv.terms = textIn(pt, "Description");
        inv.dueDate = dateOf(pt->child("DueDateDateTime"));
    }
    const Node* sum = st->child("SpecifiedTradeSettlementHeaderMonetarySummation");
    if (!sum) sum = st->child("SpecifiedTradeSettlementMonetarySummation");
    if (sum) {
        inv.lineTotal = amountOf(sum->child("LineTotalAmount"));
        inv.charges = amountOf(sum->child("ChargeTotalAmount"));
        inv.allowances = amountOf(sum->child("AllowanceTotalAmount"));
        inv.taxBasis = amountOf(sum->child("TaxBasisTotalAmount"));
        // the VAT total in the invoice's currency (a second one may be in the tax currency)
        for (const Node* t : sum->all("TaxTotalAmount")) {
            const std::string cur = t->attr("currencyID");
            if (!known(inv.taxTotal) || cur.empty() || W(cur) == inv.currency) inv.taxTotal = amountOf(t);
        }
        inv.rounding = amountOf(sum->child("RoundingAmount"));
        inv.grandTotal = amountOf(sum->child("GrandTotalAmount"));
        inv.prepaid = amountOf(sum->child("TotalPrepaidAmount"));
        inv.due = amountOf(sum->child("DuePayableAmount"));
    }
    return true;
}

void ublParty(const Node* p, Party& out) {
    if (!p) return;
    p = p->child("Party") ? p->child("Party") : p;
    out.name = textIn(p, "PartyLegalEntity/RegistrationName");
    if (out.name.empty()) out.name = textIn(p, "PartyName/Name");
    if (const Node* a = p->child("PostalAddress")) {
        out.street = textIn(a, "StreetName");
        const std::wstring more = textIn(a, "AdditionalStreetName");
        if (!more.empty()) out.street += (out.street.empty() ? L"" : L", ") + more;
        out.postcode = textIn(a, "PostalZone");
        out.city = textIn(a, "CityName");
        out.country = textIn(a, "Country/IdentificationCode");
    }
    for (const Node* t : p->all("PartyTaxScheme")) {
        const std::wstring id = textIn(t, "CompanyID"), scheme = textIn(t, "TaxScheme/ID");
        if (scheme == L"VAT" || out.vatId.empty()) { if (scheme == L"VAT") out.vatId = id; else out.taxNumber = id; }
    }
    out.registration = textIn(p, "PartyLegalEntity/CompanyID");
    out.email = textIn(p, "Contact/ElectronicMail");
}

bool parseUbl(const Node& root, Invoice& inv) {
    inv.syntax = "UBL";
    const bool credit = root.name == "CreditNote";
    inv.profile = textIn(&root, "CustomizationID");
    inv.number = textIn(&root, "ID");
    inv.date = dateFrom(textIn(&root, "IssueDate"));
    inv.dueDate = dateFrom(textIn(&root, "DueDate"));
    inv.type = textIn(&root, credit ? "CreditNoteTypeCode" : "InvoiceTypeCode");
    inv.currency = textIn(&root, "DocumentCurrencyCode");
    inv.buyerReference = textIn(&root, "BuyerReference");
    inv.orderReference = textIn(&root, "OrderReference/ID");
    inv.note = textIn(&root, "Note");
    ublParty(root.child("AccountingSupplierParty"), inv.seller);
    ublParty(root.child("AccountingCustomerParty"), inv.buyer);
    if (const Node* dl = root.child("Delivery")) inv.deliveryDate = dateFrom(textIn(dl, "ActualDeliveryDate"));
    if (const Node* pm = root.child("PaymentMeans")) {
        inv.means = textIn(pm, "PaymentMeansCode");
        inv.iban = textIn(pm, "PayeeFinancialAccount/ID");
        inv.accountName = textIn(pm, "PayeeFinancialAccount/Name");
        inv.bic = textIn(pm, "PayeeFinancialAccount/FinancialInstitutionBranch/ID");
        if (inv.dueDate.empty()) inv.dueDate = dateFrom(textIn(pm, "PaymentDueDate"));
    }
    inv.terms = textIn(&root, "PaymentTerms/Note");
    for (const Node* li : root.all(credit ? "CreditNoteLine" : "InvoiceLine")) {
        Line l;
        l.id = textIn(li, "ID");
        if (const Node* q = li->child(credit ? "CreditedQuantity" : "InvoicedQuantity")) {
            l.quantity = amountOf(q);
            const std::string u = q->attr("unitCode");
            if (!u.empty()) l.unit = W(u);
        }
        l.net = amountOf(li->child("LineExtensionAmount"));
        if (const Node* it = li->child("Item")) {
            l.name = textIn(it, "Name");
            if (const Node* c = it->child("ClassifiedTaxCategory")) { l.category = textIn(c, "ID"); l.rate = amountOf(c->child("Percent")); }
        }
        if (const Node* pr = li->child("Price")) {
            l.price = amountOf(pr->child("PriceAmount"));
            const double basis = amountOf(pr->child("BaseQuantity"));
            if (known(l.price) && known(basis) && basis > 0) l.price /= basis;
        }
        if (!known(l.price)) l.price = -1;
        if (!known(l.net)) l.net = -1;
        if (!known(l.rate)) l.rate = -1;
        if (!known(l.quantity)) l.quantity = 0;
        inv.lines.push_back(l);
    }
    for (const Node* tt : root.all("TaxTotal")) {
        const Node* amt = tt->child("TaxAmount");
        if (amt && (amt->attr("currencyID").empty() || W(amt->attr("currencyID")) == inv.currency)) inv.taxTotal = amountOf(amt);
        for (const Node* sub : tt->all("TaxSubtotal")) {
            Tax x;
            x.basis = amountOf(sub->child("TaxableAmount"));
            x.amount = amountOf(sub->child("TaxAmount"));
            if (const Node* c = sub->child("TaxCategory")) {
                x.category = textIn(c, "ID");
                x.rate = amountOf(c->child("Percent"));
                x.reason = textIn(c, "TaxExemptionReason");
                if (x.reason.empty()) x.reason = textIn(c, "TaxExemptionReasonCode");
            }
            if (!known(x.rate)) x.rate = 0;
            inv.taxes.push_back(x);
        }
    }
    if (const Node* m = root.child("LegalMonetaryTotal")) {
        inv.lineTotal = amountOf(m->child("LineExtensionAmount"));
        inv.taxBasis = amountOf(m->child("TaxExclusiveAmount"));
        inv.grandTotal = amountOf(m->child("TaxInclusiveAmount"));
        inv.allowances = amountOf(m->child("AllowanceTotalAmount"));
        inv.charges = amountOf(m->child("ChargeTotalAmount"));
        inv.prepaid = amountOf(m->child("PrepaidAmount"));
        inv.rounding = amountOf(m->child("PayableRoundingAmount"));
        inv.due = amountOf(m->child("PayableAmount"));
    }
    return true;
}

}  // namespace

bool parse(const std::string& xml, Invoice& inv, std::wstring& error) {
    inv = Invoice();
    std::string why;
    auto root = xmlread::parse(xml, why);
    if (!root) { error = L"The invoice data is not well-formed XML: " + W(why) + L"."; return false; }
    if (root->name == "CrossIndustryInvoice" || root->name == "CrossIndustryDocument") return parseCii(*root, inv);
    if (root->name == "Invoice" || root->name == "CreditNote") return parseUbl(*root, inv);
    error = L"This XML is not an invoice Feather PDF knows (its root is <" + W(root->name) + L">; CII and UBL invoices are read).";
    return false;
}

// ---- the PDF around it ----

namespace {

using pdfedit::File;

// The value of `key` in the dictionary itself, not in one nested inside it (/EF << /F ... /UF ... >> holds keys
// that the file specification also has).
bool topSpan(const std::string& d, const char* key, size_t& b, size_t& e) {
    const size_t start = d.find("<<");
    if (start == std::string::npos) return pdfedit::valueSpan(d, key, b, e);
    int dict = 0, arr = 0;
    const size_t kl = std::strlen(key);
    for (size_t i = start; i < d.size(); ++i) {
        const char c = d[i];
        if (c == '(') {   // a string: skipped
            int depth = 0;
            for (; i < d.size(); ++i) { if (d[i] == '\\') { ++i; continue; } if (d[i] == '(') ++depth; else if (d[i] == ')' && --depth == 0) break; }
            continue;
        }
        if (c == '<' && i + 1 < d.size() && d[i + 1] == '<') { ++dict; ++i; continue; }
        if (c == '>' && i + 1 < d.size() && d[i + 1] == '>') { if (--dict == 0) return false; ++i; continue; }
        if (c == '<') { const size_t z = d.find('>', i); if (z == std::string::npos) return false; i = z; continue; }
        if (c == '[') { ++arr; continue; }
        if (c == ']') { --arr; continue; }
        if (c == '/' && dict == 1 && arr == 0 && d.compare(i, kl, key) == 0 && (i + kl >= d.size() || !std::isalnum(static_cast<unsigned char>(d[i + kl])))) {
            std::string tail = d.substr(i);
            if (!pdfedit::valueSpan(tail, key, b, e)) return false;
            b += i; e += i;
            return true;
        }
        if (c == '/' && dict == 1 && arr == 0) {   // another key: skip its name so its value is what comes next
            ++i;
            while (i < d.size() && !std::isspace(static_cast<unsigned char>(d[i])) && !std::strchr("/[]<>()", d[i])) ++i;
            --i;
        }
    }
    return false;
}

int topRef(const std::string& d, const char* key) {
    size_t b, e;
    if (!topSpan(d, key, b, e)) return -1;
    const std::string v = d.substr(b, e - b);
    char* x = nullptr;
    const long n = std::strtol(v.c_str(), &x, 10);
    return x != v.c_str() && v.find('R') != std::string::npos ? static_cast<int>(n) : -1;
}

// PDF string and name tokens
std::string nameValue(const std::string& dict, const char* key) {
    size_t b, e;
    if (!topSpan(dict, key, b, e)) return "";
    std::string v = dict.substr(b, e - b);
    if (v.empty() || v[0] != '/') return "";
    v.erase(0, 1);
    std::string out;   // #xx escapes (text#2Fxml)
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '#' && i + 2 < v.size() + 0 && std::isxdigit(static_cast<unsigned char>(v[i + 1])) && std::isxdigit(static_cast<unsigned char>(v[i + 2]))) {
            out += static_cast<char>(std::stoi(v.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else out += v[i];
    }
    return out;
}

std::wstring stringValue(const std::string& dict, const char* key) {
    size_t b, e;
    if (!topSpan(dict, key, b, e)) return L"";
    return layers::decodeString(dict.substr(b, e - b));
}

// The value of `key`: an inline dictionary's text, or the object it refers to.
std::string dictValue(const File& f, const std::string& dict, const char* key) {
    size_t b, e;
    if (!topSpan(dict, key, b, e)) return "";
    std::string v = dict.substr(b, e - b);
    if (v.rfind("<<", 0) == 0) return v;
    const int r = topRef(dict, key);
    std::string body;
    return r >= 0 && f.object(r, body) ? body : "";
}

// Every "N G R" in an array's text
std::vector<int> refsIn(const std::string& a) {
    std::vector<int> out;
    size_t p = 0;
    while (p < a.size()) {
        if (!std::isdigit(static_cast<unsigned char>(a[p]))) { ++p; continue; }
        char* e = nullptr;
        const long n = std::strtol(a.c_str() + p, &e, 10);
        char* e2 = nullptr;
        std::strtol(e, &e2, 10);
        const char* r = e2;
        while (*r == ' ' || *r == '\n' || *r == '\r') ++r;
        if (e2 != e && *r == 'R') { out.push_back(static_cast<int>(n)); p = static_cast<size_t>(r - a.c_str()) + 1; }
        else p = static_cast<size_t>(e - a.c_str());
    }
    return out;
}

// The file specifications of the /EmbeddedFiles name tree
void namesTree(const File& f, const std::string& node, std::vector<int>& out, int depth) {
    if (depth > 16) return;
    size_t b, e;
    if (topSpan(node, "/Names", b, e)) {
        std::string arr = node.substr(b, e - b);
        if (arr.rfind("[", 0) != 0) {   // the array in its own object
            const int r = topRef(node, "/Names");
            std::string body;
            arr = r >= 0 && f.object(r, body) ? body : "";
        }
        // skip strings, so their bytes are not taken for references
        std::string plain;
        int paren = 0;
        for (size_t i = 0; i < arr.size(); ++i) {
            const char c = arr[i];
            if (paren) { if (c == '\\') ++i; else if (c == '(') ++paren; else if (c == ')') --paren; continue; }
            if (c == '(') { ++paren; plain += ' '; continue; }
            if (c == '<' && i + 1 < arr.size() && arr[i + 1] != '<') { const size_t z = arr.find('>', i); if (z == std::string::npos) break; i = z; plain += ' '; continue; }
            plain += c;
        }
        for (int r : refsIn(plain)) out.push_back(r);
    }
    if (topSpan(node, "/Kids", b, e))
        for (int k : refsIn(node.substr(b, e - b))) {
            std::string kid;
            if (f.object(k, kid)) namesTree(f, kid, out, depth + 1);
        }
}

std::string streamData(const std::string& body) {
    size_t s = body.find("stream");
    const size_t e = body.rfind("endstream");
    if (s == std::string::npos || e == std::string::npos || e < s) return "";
    s += 6;
    if (s < body.size() && body[s] == '\r') ++s;
    if (s < body.size() && body[s] == '\n') ++s;
    std::string data = body.substr(s, e - s);
    const std::string dict = body.substr(0, body.find("stream"));
    size_t lb, le;
    if (topSpan(dict, "/Length", lb, le)) {   // exactly its length, when it is written in the dictionary
        const std::string v = dict.substr(lb, le - lb);
        if (v.find('R') == std::string::npos) {
            const unsigned long n = std::strtoul(v.c_str(), nullptr, 10);
            if (n > 0 && n <= data.size()) data.resize(n);
        }
    }
    if (dict.find("/FlateDecode") != std::string::npos) {
        std::vector<unsigned char> out;
        // (what follows the compressed data, a line break, is not the data's fault: what was decoded counts)
        if (!flate::inflate(reinterpret_cast<const unsigned char*>(data.data()), data.size(), out) && out.empty()) return "";
        data.assign(out.begin(), out.end());
    }
    return data;
}

bool invoiceName(const std::wstring& name) {
    const std::wstring l = lower(name);
    return l == L"factur-x.xml" || l == L"zugferd-invoice.xml" || l == L"zugferd_invoice.xml" || l == L"xrechnung.xml" || l == L"order-x.xml";
}

// A property of the XMP metadata: an element <prefix:name> or an attribute prefix:name="..."
std::wstring xmpValue(const Node* n, const std::string& prefix, const std::string& name) {
    if (!n) return L"";
    for (const auto& kv : n->attrs) if (kv.first == prefix + ":" + name) return trim(W(kv.second));
    if (n->name == name && n->prefix == prefix) return trim(W(n->trimmed()));
    for (const auto& c : n->children) {
        const std::wstring v = xmpValue(c.get(), prefix, name);
        if (!v.empty()) return v;
    }
    return L"";
}

}  // namespace

bool find(Document& d, Found& f) {
    f = Found();
    const auto files = attach::list(d);
    int pick = -1;
    for (size_t i = 0; i < files.size() && pick < 0; ++i) if (invoiceName(files[i].name)) pick = static_cast<int>(i);
    std::vector<unsigned char> bytes;
    for (size_t i = 0; i < files.size() && pick < 0; ++i) {   // any attached XML that is an invoice
        if (lower(files[i].name).size() < 4 || lower(files[i].name).substr(lower(files[i].name).size() - 4) != L".xml" || files[i].size > (16u << 20)) continue;
        if (!attach::get(d, static_cast<int>(i), bytes)) continue;
        std::string why;
        auto root = xmlread::parse(std::string(bytes.begin(), bytes.end()), why);
        if (root && (root->name == "CrossIndustryInvoice" || root->name == "CrossIndustryDocument" || root->name == "Invoice" || root->name == "CreditNote")) pick = static_cast<int>(i);
    }
    if (pick < 0 || !attach::get(d, pick, bytes)) return false;
    f.present = true;
    f.attachment = pick;
    f.fileName = files[static_cast<size_t>(pick)].name;
    f.xml.assign(bytes.begin(), bytes.end());

    // the container: the file specification, the catalogue's /AF, the XMP metadata
    std::vector<unsigned char> pdf;
    if (!d.serialize(pdf)) return true;
    const std::string s(pdf.begin(), pdf.end());
    if (getenv("FP_DEBUG_INVOICE")) Document::writeFile(L"resaved.pdf", pdf);
    File file(s);
    if (!file.parseXref()) return true;
    const int root = topRef(file.trailer, "/Root");
    std::string cat;
    if (root < 0 || !file.object(root, cat)) return true;
    std::set<int> af;
    {
        size_t b, e;
        if (topSpan(cat, "/AF", b, e)) {
            std::string arr = cat.substr(b, e - b);
            if (arr.rfind("[", 0) != 0) { std::string body; const int r = topRef(cat, "/AF"); if (r >= 0 && file.object(r, body)) arr = body; }
            for (int r : refsIn(arr)) af.insert(r);
        }
    }
    const std::string names = dictValue(file, cat, "/Names");
    std::vector<int> specs;
    if (!names.empty()) {
        const std::string ef = dictValue(file, names, "/EmbeddedFiles");
        if (!ef.empty()) namesTree(file, ef, specs, 0);
    }
    for (int r : af) if (std::find(specs.begin(), specs.end(), r) == specs.end()) specs.push_back(r);
    for (int r : specs) {
        std::string spec;
        if (!file.object(r, spec)) continue;
        std::wstring n = stringValue(spec, "/UF");
        if (n.empty()) n = stringValue(spec, "/F");
        if (lower(n) != lower(f.fileName)) continue;
        f.relationship = nameValue(spec, "/AFRelationship");
        f.inAF = af.count(r) > 0;
        const std::string efd = dictValue(file, spec, "/EF");
        const int stream = efd.empty() ? -1 : (topRef(efd, "/F") >= 0 ? topRef(efd, "/F") : topRef(efd, "/UF"));
        std::string body;
        if (stream >= 0 && file.object(stream, body)) f.mime = nameValue(body.substr(0, body.find("stream")), "/Subtype");
        break;
    }
    const int meta = topRef(cat, "/Metadata");
    std::string mbody;
    if (meta >= 0 && file.object(meta, mbody)) {
        std::string xmp = streamData(mbody);
        if (getenv("FP_DEBUG_INVOICE")) { std::string h = mbody.substr(0, 160); for (auto& ch : h) if (ch < 32) ch = 46; fprintf(stderr, "meta %d body %zu xmp %zu [%s] [%s]\n", meta, mbody.size(), xmp.size(), h.c_str(), xmp.substr(0, 80).c_str()); }
        std::string why;
        // the XMP packet: from <x:xmpmeta (or <rdf:RDF) to its end
        size_t a = xmp.find("<x:xmpmeta");
        if (a == std::string::npos) a = xmp.find("<rdf:RDF");
        size_t z = xmp.rfind("</x:xmpmeta>");
        if (z != std::string::npos) z += 12; else { z = xmp.rfind("</rdf:RDF>"); if (z != std::string::npos) z += 10; }
        if (a != std::string::npos && z != std::string::npos && z > a) {
            auto x = xmlread::parse(xmp.substr(a, z - a), why);
            if (x) {
                const std::wstring part = xmpValue(x.get(), "pdfaid", "part");
                f.pdfaPart = part.empty() ? 0 : std::max(0, static_cast<int>(std::wcstol(part.c_str(), nullptr, 10)));
                f.pdfaConformance = U(xmpValue(x.get(), "pdfaid", "conformance"));
                for (const char* p : {"fx", "zf", "zugferd"}) {
                    if (!f.xmpFileName.empty()) break;
                    f.xmpFileName = xmpValue(x.get(), p, "DocumentFileName");
                    f.xmpLevel = xmpValue(x.get(), p, "ConformanceLevel");
                    f.xmpType = xmpValue(x.get(), p, "DocumentType");
                    f.xmpVersion = xmpValue(x.get(), p, "Version");
                }
            }
        }
    }
    return true;
}

// ---- checking ----

int errors(const std::vector<Finding>& f) { return static_cast<int>(std::count_if(f.begin(), f.end(), [](const Finding& x) { return x.level == Level::Error; })); }
int warnings(const std::vector<Finding>& f) { return static_cast<int>(std::count_if(f.begin(), f.end(), [](const Finding& x) { return x.level == Level::Warning; })); }

std::vector<Finding> check(const Invoice& inv, const Found* c) {
    std::vector<Finding> out;
    auto add = [&](Level l, const char* rule, const std::wstring& m) { out.push_back({l, rule, m}); };
    auto need = [&](bool ok, const char* rule, const std::wstring& what) {
        if (!ok) add(Level::Error, rule, what + L" is missing.");
    };
    const bool header = headerOnly(inv.profile);
    const bool cii1 = inv.syntax == "CII-1";

    // mandatory fields
    need(!inv.profile.empty(), "BR-01", L"The specification identifier (the profile)");
    need(!inv.number.empty(), "BR-02", L"The invoice number");
    need(!inv.date.empty(), "BR-03", L"The invoice date (as a real date)");
    need(!inv.type.empty(), "BR-04", L"The invoice type code");
    need(!inv.currency.empty(), "BR-05", L"The invoice currency");
    need(!inv.seller.name.empty(), "BR-06", L"The seller's name");
    need(!inv.buyer.name.empty(), "BR-07", L"The buyer's name");
    need(!inv.seller.country.empty(), "BR-09", L"The seller's country code");
    if (!header) need(!inv.buyer.country.empty(), "BR-11", L"The buyer's country code");
    if (!header) need(!inv.lines.empty(), "BR-16", L"At least one invoice line");
    if (!header) need(known(inv.lineTotal), "BR-12", L"The sum of the line amounts (line total)");
    need(known(inv.taxBasis), "BR-13", L"The invoice total without VAT (tax basis)");
    need(known(inv.grandTotal), "BR-14", L"The invoice total with VAT");
    need(known(inv.due), "BR-15", L"The amount due for payment");

    // codes and formats
    if (!inv.type.empty() && !inList(inv.type, kTypes)) add(Level::Error, "BR-CL-01", L"The invoice type code " + inv.type + L" is not in the UNTDID 1001 list.");
    if (!inv.currency.empty() && !inList(inv.currency, kCurrencies)) add(Level::Warning, "BR-CL-04", L"The currency " + inv.currency + L" is not a common ISO 4217 code.");
    for (const Party* p : {&inv.seller, &inv.buyer}) {
        const wchar_t* who = p == &inv.seller ? L"seller" : L"buyer";
        if (!p->country.empty() && (p->country.size() != 2 || !std::iswupper(p->country[0]) || !std::iswupper(p->country[1])))
            add(Level::Error, "BR-CL-14", std::wstring(L"The ") + who + L"'s country \u201C" + p->country + L"\u201D is not a two-letter code (DE, FR, IN...).");
        if (!p->vatId.empty() && !vatIdShape(p->vatId))
            add(Level::Error, "BR-CO-09", std::wstring(L"The ") + who + L"'s VAT ID \u201C" + p->vatId + L"\u201D does not start with its country's two letters.");
    }
    if (!inv.dueDate.empty() && !inv.date.empty() && inv.dueDate < inv.date) add(Level::Warning, "BT-9", L"The due date is before the invoice date.");

    // the lines
    double sum = 0;
    bool sumKnown = true;
    std::map<std::pair<std::wstring, long long>, double> byRate;   // VAT category and rate (hundredths) -> sum of line amounts
    for (size_t i = 0; i < inv.lines.size(); ++i) {
        const Line& l = inv.lines[i];
        const std::wstring at = L"Line " + (l.id.empty() ? std::to_wstring(i + 1) : l.id) + L": ";
        if (l.id.empty()) add(Level::Error, "BR-21", at + L"its line number is missing.");
        if (l.name.empty()) add(Level::Error, "BR-25", at + L"the item's name is missing.");
        if (l.unit.empty()) add(Level::Error, "BR-23", at + L"the unit of the quantity is missing.");
        else if (!inList(l.unit, kUnits)) add(Level::Warning, "BR-CL-23", at + L"the unit code " + l.unit + L" is not one invoices usually use (UN/ECE Recommendation 20).");
        if (l.price < 0 && l.price != -1) add(Level::Error, "BR-27", at + L"the item's net price is negative.");
        if (l.price == -1) add(Level::Error, "BR-26", at + L"the item's net price is missing.");
        if (l.net == -1) { add(Level::Error, "BR-24", at + L"the line's net amount is missing."); sumKnown = false; }
        if (l.category.empty()) add(Level::Error, "BR-CO-04", at + L"the VAT category is missing.");
        else if (!inList(l.category, kCategories)) add(Level::Error, "BR-CL-17", at + L"the VAT category " + l.category + L" is not one of S, Z, E, AE, K, G, O, L, M.");
        if (l.category == L"S" && !(l.rate > 0)) add(Level::Error, "BR-S-05", at + L"a standard-rated line needs a VAT rate above 0.");
        if ((l.category == L"Z" || l.category == L"E" || l.category == L"AE" || l.category == L"K" || l.category == L"G") && l.rate > 0)
            add(Level::Error, "BR-Z-05", at + L"a line of category " + l.category + L" has a VAT rate of 0.");
        if (l.net != -1 && l.price != -1 && l.quantity != 0 && !same(round2(l.quantity * l.price), l.net, 0.011))
            add(Level::Warning, "BR-LINE", at + L"quantity \u00D7 price (" + money(round2(l.quantity * l.price)) + L") is not its amount (" + money(l.net) + L").");
        if (l.net != -1) {
            sum += l.net;
            byRate[{l.category, std::llround((l.rate < 0 ? 0 : l.rate) * 100)}] += l.net;
        }
    }
    const double allowances = known(inv.allowances) ? inv.allowances : 0, charges = known(inv.charges) ? inv.charges : 0;
    if (!inv.lines.empty() && sumKnown && known(inv.lineTotal)) {
        if (same(round2(sum), inv.lineTotal)) add(Level::Ok, "BR-CO-10", L"The lines add up to the line total (" + money(inv.lineTotal) + L").");
        else add(Level::Error, "BR-CO-10", L"The lines add up to " + money(round2(sum)) + L", but the line total says " + money(inv.lineTotal) + L".");
    }
    if (known(inv.lineTotal) && known(inv.taxBasis)) {
        const double want = round2(inv.lineTotal - allowances + charges);
        if (same(want, inv.taxBasis)) add(Level::Ok, "BR-CO-13", L"The total without VAT is the lines less allowances plus charges (" + money(inv.taxBasis) + L").");
        else add(Level::Error, "BR-CO-13", L"The total without VAT should be " + money(want) + L" (lines less allowances plus charges), not " + money(inv.taxBasis) + L".");
    }
    // the VAT breakdown
    if (inv.taxes.empty() && !cii1) add(Level::Error, "BR-CO-18", L"The invoice has no VAT breakdown.");
    double vat = 0;
    for (const Tax& t : inv.taxes) {
        const std::wstring at = L"VAT " + t.category + L" " + rateText(t.rate) + L" %: ";
        if (!known(t.amount) || !known(t.basis)) { add(Level::Error, "BR-45", at + L"its basis or amount is missing."); continue; }
        vat += t.amount;
        const double want = round2(t.basis * t.rate / 100.0);
        if (!same(want, t.amount, 0.011)) add(Level::Error, "BR-CO-17", at + money(t.basis) + L" \u00D7 " + rateText(t.rate) + L" % is " + money(want) + L", not " + money(t.amount) + L".");
        if ((t.category == L"E" || t.category == L"AE" || t.category == L"K" || t.category == L"G" || t.category == L"O") && t.reason.empty())
            add(Level::Error, "BR-E-10", at + L"the reason for no VAT (" + categoryWords(t.category) + L") is missing.");
        if (!inv.lines.empty() && sumKnown && same(allowances, 0) && same(charges, 0)) {
            auto it = byRate.find({t.category, std::llround(t.rate * 100)});
            const double lines = it == byRate.end() ? 0 : round2(it->second);
            if (!same(lines, t.basis)) add(Level::Error, "BR-S-08", at + L"its basis is " + money(t.basis) + L", but the lines of that rate add up to " + money(lines) + L".");
        }
    }
    if (!inv.taxes.empty() && !inv.lines.empty() && sumKnown)
        for (const auto& kv : byRate) {
            bool listed = false;
            for (const Tax& t : inv.taxes) listed |= t.category == kv.first.first && std::llround(t.rate * 100) == kv.first.second;
            if (!listed) add(Level::Error, "BR-CO-18", L"Lines of VAT " + kv.first.first + L" " + rateText(kv.first.second / 100.0) + L" % have no line in the VAT breakdown.");
        }
    if (!inv.taxes.empty() && known(inv.taxTotal)) {
        if (same(round2(vat), inv.taxTotal)) add(Level::Ok, "BR-CO-14", L"The VAT breakdown adds up to the VAT total (" + money(inv.taxTotal) + L").");
        else add(Level::Error, "BR-CO-14", L"The VAT breakdown adds up to " + money(round2(vat)) + L", but the VAT total says " + money(inv.taxTotal) + L".");
    }
    if (known(inv.taxBasis) && known(inv.grandTotal)) {
        const double want = round2(inv.taxBasis + (known(inv.taxTotal) ? inv.taxTotal : 0));
        if (same(want, inv.grandTotal)) add(Level::Ok, "BR-CO-15", L"The total with VAT is the total without VAT plus VAT (" + money(inv.grandTotal) + L").");
        else add(Level::Error, "BR-CO-15", L"The total with VAT should be " + money(want) + L", not " + money(inv.grandTotal) + L".");
    }
    if (known(inv.grandTotal) && known(inv.due)) {
        const double want = round2(inv.grandTotal - (known(inv.prepaid) ? inv.prepaid : 0) + (known(inv.rounding) ? inv.rounding : 0));
        if (same(want, inv.due)) add(Level::Ok, "BR-CO-16", L"The amount due is the total less what was paid already (" + money(inv.due) + L").");
        else add(Level::Error, "BR-CO-16", L"The amount due should be " + money(want) + L", not " + money(inv.due) + L".");
    }
    // who and how
    bool standard = false, reverse = false;
    for (const Line& l : inv.lines) { standard |= l.category == L"S"; reverse |= l.category == L"AE" || l.category == L"K"; }
    for (const Tax& t : inv.taxes) { standard |= t.category == L"S"; reverse |= t.category == L"AE" || t.category == L"K"; }
    if (standard && inv.seller.vatId.empty() && inv.seller.taxNumber.empty()) add(Level::Error, "BR-S-02", L"Standard-rated VAT needs the seller's VAT ID or tax number.");
    if (reverse && (inv.seller.vatId.empty() || inv.buyer.vatId.empty())) add(Level::Error, "BR-AE-02", L"Reverse charge and intra-EU supplies need both the seller's and the buyer's VAT IDs.");
    if (!header && inv.seller.vatId.empty() && inv.seller.registration.empty()) add(Level::Error, "BR-CO-26", L"The seller needs a VAT ID or a legal registration number, so buyers can tell who sent it.");
    if (known(inv.due) && inv.due > 0 && inv.dueDate.empty() && inv.terms.empty()) add(Level::Error, "BR-CO-25", L"An amount is due, but there is neither a due date nor payment terms.");
    if (!inv.iban.empty()) {
        if (ibanValid(inv.iban)) add(Level::Ok, "IBAN", L"The IBAN " + inv.iban + L" is valid (its check digits match).");
        else add(Level::Error, "IBAN", L"The IBAN " + inv.iban + L" is not valid (its check digits do not match).");
    }
    if (!inv.bic.empty() && !bicShape(upper(inv.bic))) add(Level::Warning, "BIC", L"The BIC " + inv.bic + L" should be 8 or 11 letters and digits.");
    if ((inv.means == L"30" || inv.means == L"58") && inv.iban.empty()) add(Level::Error, "BR-61", L"Payment by transfer needs the account (IBAN) to pay into.");

    // the container
    if (c) {
        if (c->pdfaPart == 3) add(Level::Ok, "PDF/A-3", L"The PDF says it is PDF/A-3" + W(c->pdfaConformance.empty() ? "" : std::string(1, static_cast<char>(std::tolower(static_cast<unsigned char>(c->pdfaConformance[0]))))) + L", as Factur-X and ZUGFeRD 2 ask.");
        else if (c->pdfaPart) add(Level::Error, "PDF/A-3", L"The PDF says it is PDF/A-" + std::to_wstring(c->pdfaPart) + L"; Factur-X and ZUGFeRD 2 need PDF/A-3, the part that allows attached files.");
        else add(Level::Error, "PDF/A-3", L"The PDF is not PDF/A-3, which Factur-X and ZUGFeRD 2 need.");
        if (!invoiceName(c->fileName)) add(Level::Warning, "FX-NAME", L"The attached file is called \u201C" + c->fileName + L"\u201D; Factur-X and ZUGFeRD 2.1 call it factur-x.xml.");
        if (c->relationship.empty()) add(Level::Error, "FX-AFREL", L"The attached invoice has no relationship to the PDF (/AFRelationship); PDF/A-3 needs one.");
        else {
            if (c->relationship == "Data" || c->relationship == "Alternative" || c->relationship == "Source")
                add(Level::Ok, "FX-AFREL", L"The attached invoice is marked as the PDF's " + W(c->relationship) + L" (/AFRelationship).");
            else add(Level::Warning, "FX-AFREL", L"The attached invoice is marked /" + W(c->relationship) + L"; Factur-X and ZUGFeRD expect /Alternative, /Data or /Source.");
        }
        if (!c->inAF) add(Level::Error, "FX-AF", L"The attached invoice is not listed among the document's associated files (/AF), as PDF/A-3 wants.");
        if (!c->mime.empty() && c->mime != "text/xml" && c->mime != "application/xml") add(Level::Warning, "FX-MIME", L"The attached invoice's type is " + W(c->mime) + L", not text/xml.");
        if (c->mime.empty()) add(Level::Error, "FX-MIME", L"The attached invoice has no MIME type (/Subtype), which PDF/A-3 needs.");
        if (c->xmpFileName.empty()) add(Level::Error, "FX-XMP", L"The PDF's metadata does not name the invoice file (Factur-X/ZUGFeRD XMP properties are missing).");
        else if (lower(c->xmpFileName) != lower(c->fileName)) add(Level::Error, "FX-XMP", L"The metadata names \u201C" + c->xmpFileName + L"\u201D, but the attached file is \u201C" + c->fileName + L"\u201D.");
        else add(Level::Ok, "FX-XMP", L"The PDF's metadata names the invoice file and its profile (" + (c->xmpLevel.empty() ? L"no level" : c->xmpLevel) + L").");
        if (!c->xmpLevel.empty() && !inv.profile.empty()) {
            const std::wstring lv = upper(c->xmpLevel), p = upper(profileName(inv.profile));
            std::wstring key = lv;
            key.erase(std::remove(key.begin(), key.end(), L' '), key.end());
            std::wstring pk = p;
            pk.erase(std::remove(pk.begin(), pk.end(), L' '), pk.end());
            const bool comfort = key == L"COMFORT" && pk.find(L"EN16931") != std::wstring::npos;
            if (pk.find(key) == std::wstring::npos && !comfort) add(Level::Warning, "FX-LEVEL", L"The metadata says the profile is " + c->xmpLevel + L", the invoice says " + profileName(inv.profile) + L".");
        }
    }
    return out;
}

// ---- in words ----

std::wstring describe(const Invoice& inv) {
    std::wstring o;
    o += (inv.type == L"381" ? L"Credit note " : L"Invoice ") + (inv.number.empty() ? L"(no number)" : inv.number) + L", " + dateWords(inv.date);
    if (!inv.type.empty() && inv.type != L"380" && inv.type != L"381") o += L" (" + typeWords(inv.type) + L")";
    o += L"\nProfile: " + profileName(inv.profile) + L"\nAmounts in " + (inv.currency.empty() ? L"(no currency)" : inv.currency) + L"\n";
    auto party = [&](const wchar_t* title, const Party& p) {
        o += L"\n" + std::wstring(title) + L"\n";
        o += L"  " + (p.name.empty() ? L"(no name)" : p.name) + L"\n";
        if (!p.street.empty()) o += L"  " + p.street + L"\n";
        const std::wstring town = trim(p.postcode + L" " + p.city);
        if (!town.empty() || !p.country.empty()) o += L"  " + town + (p.country.empty() ? L"" : (town.empty() ? L"" : L", ") + p.country) + L"\n";
        if (!p.vatId.empty()) o += L"  VAT ID " + p.vatId + L"\n";
        if (!p.taxNumber.empty()) o += L"  Tax number " + p.taxNumber + L"\n";
        if (!p.registration.empty()) o += L"  Registration " + p.registration + L"\n";
        if (!p.email.empty()) o += L"  " + p.email + L"\n";
    };
    party(L"Seller", inv.seller);
    party(L"Buyer", inv.buyer);
    if (!inv.buyerReference.empty() || !inv.orderReference.empty() || !inv.deliveryDate.empty()) {
        o += L"\nReferences\n";
        if (!inv.buyerReference.empty()) o += L"  Buyer reference " + inv.buyerReference + L"\n";
        if (!inv.orderReference.empty()) o += L"  Order " + inv.orderReference + L"\n";
        if (!inv.deliveryDate.empty()) o += L"  Delivered " + dateWords(inv.deliveryDate) + L"\n";
    }
    if (!inv.lines.empty()) {
        o += L"\nLines\n";
        for (size_t i = 0; i < inv.lines.size(); ++i) {
            const Line& l = inv.lines[i];
            o += L"  " + (l.id.empty() ? std::to_wstring(i + 1) : l.id) + L"  " + (l.name.empty() ? L"(no name)" : l.name) + L"\n";
            o += L"       " + quantityText(l.quantity) + L" " + unitWords(l.unit) + L" \u00D7 " + (l.price == -1 ? L"-" : money(l.price)) + L" = " +
                 (l.net == -1 ? L"-" : money(l.net)) + L"    VAT " + l.category + (l.rate >= 0 ? L" " + rateText(l.rate) + L" %" : L"") + L"\n";
        }
    }
    if (!inv.taxes.empty()) {
        o += L"\nVAT\n";
        for (const Tax& t : inv.taxes)
            o += L"  " + t.category + L" " + rateText(t.rate) + L" % (" + categoryWords(t.category) + L") on " + money(t.basis) + L" = " + money(t.amount) +
                 (t.reason.empty() ? L"" : L" \u2014 " + t.reason) + L"\n";
    }
    o += L"\nTotals\n";
    auto row = [&](const wchar_t* label, double v, bool always = true) {
        if (!always && (!known(v) || same(v, 0))) return;
        std::wstring l = label;
        const std::wstring m = money(v);
        std::wstring pad(l.size() + m.size() < 34 ? 34 - l.size() - m.size() : 1, L' ');
        o += L"  " + l + pad + m + L"\n";
    };
    row(L"Lines", inv.lineTotal);
    row(L"Allowances", inv.allowances, false);
    row(L"Charges", inv.charges, false);
    row(L"Total without VAT", inv.taxBasis);
    row(L"VAT", inv.taxTotal);
    row(L"Total with VAT", inv.grandTotal);
    row(L"Paid already", inv.prepaid, false);
    row(L"Rounding", inv.rounding, false);
    row(L"Amount due", inv.due);
    if (!inv.dueDate.empty() || !inv.terms.empty() || !inv.iban.empty()) {
        o += L"\nPayment\n";
        if (!inv.dueDate.empty()) o += L"  Due by " + dateWords(inv.dueDate) + L"\n";
        if (!inv.terms.empty()) o += L"  " + inv.terms + L"\n";
        if (!inv.iban.empty()) o += L"  Transfer to IBAN " + inv.iban + (inv.bic.empty() ? L"" : L" (BIC " + inv.bic + L")") + (inv.accountName.empty() ? L"" : L", " + inv.accountName) + L"\n";
    }
    if (!inv.note.empty()) o += L"\nNote\n  " + inv.note + L"\n";
    return o;
}

std::wstring report(const Invoice& inv, const std::vector<Finding>& findings, const std::wstring& name) {
    std::wstring o = L"# E-invoice: " + name + L"\n\n";
    const int e = errors(findings), w = warnings(findings);
    o += e ? L"**The check found " + std::to_wstring(e) + L" error(s)" + (w ? L" and " + std::to_wstring(w) + L" warning(s)" : L"") + L".**\n\n"
           : w ? L"**The check found no errors and " + std::to_wstring(w) + L" warning(s).**\n\n" : L"**The check found no errors.**\n\n";
    o += L"## The invoice\n\n";
    const std::wstring text = describe(inv);
    size_t p = 0;
    while (p < text.size()) {   // every line kept as it is (a Markdown line break after each)
        size_t n = text.find(L'\n', p);
        if (n == std::wstring::npos) n = text.size();
        std::wstring line = text.substr(p, n - p);
        if (!line.empty() && line[0] != L' ' && p > 0) o += L"\n**" + line + L"**\n\n";
        else if (!line.empty()) o += L"    " + line + L"\n";
        p = n + 1;
    }
    o += L"\n## The check\n\n";
    for (const Finding& f : findings)
        o += std::wstring(f.level == Level::Ok ? L"- OK  " : f.level == Level::Warning ? L"- WARNING  " : L"- ERROR  ") + L"(" + W(f.rule) + L") " + f.message + L"\n";
    o += L"\nThese are the EN 16931 rules and Factur-X container rules Feather PDF checks on this device; the official "
         L"validators check more (every code list and every profile's own rules).\n";
    return o;
}

// ---- making one: reading an ordinary invoice ----

namespace {

struct TextLine {
    std::wstring text, low;
    std::vector<exporter::TextLine::Word> words;
    double x0, x1, top, bottom, size;
    int page;
};

// An amount as invoices print it: "1.234,56", "1,234.56", "1 234,56", "-12.50", "€ 12", "12.00 EUR"
bool moneyIn(std::wstring t, double& v) {
    std::wstring s;
    for (wchar_t c : t) if (std::iswdigit(c) || c == L'.' || c == L',' || c == L'-' || c == L'\u2212') s += c == L'\u2212' ? L'-' : c;
    else if (c == L' ' || c == 0xA0 || c == 0x202F || c == L'\'') { if (!s.empty() && std::iswdigit(s.back())) s += L'\''; }
    while (!s.empty() && (s.back() == L'\'' || s.back() == L'.' || s.back() == L',')) s.pop_back();
    if (s.empty()) return false;
    bool neg = false;
    if (s[0] == L'-') { neg = true; s.erase(0, 1); }
    if (s.find(L'-') != std::wstring::npos || s.empty() || !std::iswdigit(s[0])) return false;
    // the decimal separator: the last of '.' and ',' when two digits (or one) follow it
    const size_t dot = s.rfind(L'.'), comma = s.rfind(L',');
    size_t dec = std::wstring::npos;
    const size_t last = dot == std::wstring::npos ? comma : comma == std::wstring::npos ? dot : std::max(dot, comma);
    if (last != std::wstring::npos) {
        size_t after = 0;
        for (size_t i = last + 1; i < s.size() && std::iswdigit(s[i]); ++i) ++after;
        const bool both = dot != std::wstring::npos && comma != std::wstring::npos;
        if (both || after != 3) dec = last;
    }
    std::string n;
    for (size_t i = 0; i < s.size(); ++i) {
        if (std::iswdigit(s[i])) n += static_cast<char>(s[i]);
        else if (i == dec) n += '.';
    }
    if (!readAmount(n, v)) return false;
    if (neg) v = -v;
    return true;
}

// The amounts on a line, left to right (with where each ends)
std::vector<std::pair<double, double>> amountsOn(const TextLine& l) {
    std::vector<std::pair<double, double>> out;
    for (size_t i = 0; i < l.words.size(); ++i) {
        std::wstring w = l.words[i].text;
        double x1 = l.words[i].x1;
        // "1 234,56" printed as two words: join a group of three digits to the word before
        while (i + 1 < l.words.size() && l.words[i + 1].x0 - x1 < l.size * 0.6 && l.words[i + 1].text.size() >= 3 &&
               std::iswdigit(l.words[i + 1].text[0]) && std::all_of(w.begin(), w.end(), [](wchar_t c) { return std::iswdigit(c) || c == L'.' || c == L','; }) && w.size() <= 3) {
            w += L' ' + l.words[i + 1].text;
            x1 = l.words[++i].x1;
        }
        std::wstring core;
        for (wchar_t c : w) if (c != L'\u20AC' && c != L'$' && c != L'\u00A3' && c != L'\u20B9' && c != L'\u00A5' && c != L'(' && c != L')' && c != L'*') core += c;
        for (const wchar_t* code : {L"EUR", L"USD", L"GBP", L"CHF", L"INR", L"Rs.", L"Rs"}) {
            const size_t p = core.find(code);
            if (p != std::wstring::npos) core.erase(p, std::wcslen(code));
        }
        core = trim(core);
        if (core.empty() || !std::iswdigit(core.back()) || (!std::iswdigit(core[0]) && core[0] != L'-' && core[0] != L'\u2212')) continue;
        if (core.find(L'%') != std::wstring::npos) continue;
        bool shape = true;   // only digits and separators
        for (wchar_t c : core) if (!std::iswdigit(c) && c != L'.' && c != L',' && c != L'-' && c != L'\u2212' && c != L' ' && c != L'\'') shape = false;
        if (!shape) continue;
        double v;
        // a date (12.03.2024) or a long number (an ID) is not an amount
        int seps = 0;
        for (wchar_t c : core) seps += c == L'.' || c == L',';
        if (seps >= 2 && core.size() == 10 && dateFrom(core).empty() && core[2] == L'.' && core[5] == L'.') continue;
        if (moneyIn(core, v)) out.push_back({v, x1});
    }
    return out;
}

// A date in words or digits anywhere in `t`: 2024-03-05, 05.03.2024, 05/03/2024, 5 March 2024, March 5, 2024, 5. März 2024
std::wstring dateIn(const std::wstring& t, bool usFirst) {
    // digits
    for (size_t i = 0; i < t.size(); ++i) {
        if (!std::iswdigit(t[i]) || (i > 0 && std::iswdigit(t[i - 1]))) continue;
        int a = 0, la = 0;
        size_t j = i;
        while (j < t.size() && std::iswdigit(t[j]) && la < 4) { a = a * 10 + (t[j] - L'0'); ++j; ++la; }
        if (j >= t.size() || (t[j] != L'.' && t[j] != L'/' && t[j] != L'-')) continue;
        const wchar_t sep = t[j++];
        int b = 0, lb = 0;
        while (j < t.size() && std::iswdigit(t[j]) && lb < 2) { b = b * 10 + (t[j] - L'0'); ++j; ++lb; }
        if (!lb || j >= t.size() || t[j] != sep) continue;
        ++j;
        int c = 0, lc = 0;
        while (j < t.size() && std::iswdigit(t[j]) && lc < 4) { c = c * 10 + (t[j] - L'0'); ++j; ++lc; }
        if (j < t.size() && std::iswdigit(t[j])) continue;
        if (la == 4 && lc <= 2) { if (realDate(a, b, c)) return isoDate(a, b, c); continue; }
        if (lc == 2) c += 2000;
        else if (lc != 4) continue;
        int day = a, month = b;
        if (sep == L'/' && (usFirst || a > 12) && b <= 31 && !(a > 12)) { day = b; month = a; }
        if (sep == L'/' && a > 12) { day = a; month = b; }
        if (realDate(c, month, day)) return isoDate(c, month, day);
    }
    // words
    static const std::vector<std::pair<const wchar_t*, int>> months = {
        {L"january", 1}, {L"february", 2}, {L"march", 3}, {L"april", 4}, {L"may", 5}, {L"june", 6}, {L"july", 7}, {L"august", 8},
        {L"september", 9}, {L"october", 10}, {L"november", 11}, {L"december", 12}, {L"januar", 1}, {L"februar", 2}, {L"m\u00E4rz", 3},
        {L"mai", 5}, {L"juni", 6}, {L"juli", 7}, {L"oktober", 10}, {L"dezember", 12}, {L"janvier", 1}, {L"f\u00E9vrier", 2}, {L"mars", 3},
        {L"avril", 4}, {L"juin", 6}, {L"juillet", 7}, {L"ao\u00FBt", 8}, {L"septembre", 9}, {L"octobre", 10}, {L"novembre", 11},
        {L"d\u00E9cembre", 12}, {L"jan", 1}, {L"feb", 2}, {L"mar", 3}, {L"apr", 4}, {L"jun", 6}, {L"jul", 7}, {L"aug", 8}, {L"sep", 9},
        {L"sept", 9}, {L"oct", 10}, {L"nov", 11}, {L"dec", 12}};
    const std::wstring l = lower(t);
    for (const auto& m : months) {
        size_t p = 0;
        while ((p = l.find(m.first, p)) != std::wstring::npos) {
            const size_t e = p + std::wcslen(m.first);
            const bool wordStart = p == 0 || !alpha(l[p - 1]);
            const bool wordEnd = e >= l.size() || !alpha(l[e]) || l[e] == L'.';
            if (!wordStart || !wordEnd) { p = e; continue; }
            // day before: "5 March 2024", "5. März 2024"; or after: "March 5, 2024"
            int day = 0, year = 0;
            size_t q = p;
            while (q > 0 && (l[q - 1] == L' ' || l[q - 1] == L'.')) --q;
            size_t ds = q;
            while (ds > 0 && std::iswdigit(l[ds - 1])) --ds;
            if (ds < q && q - ds <= 2) day = std::stoi(l.substr(ds, q - ds));
            size_t r = e;
            while (r < l.size() && (l[r] == L' ' || l[r] == L'.' || l[r] == L',')) ++r;
            size_t rs = r;
            while (r < l.size() && std::iswdigit(l[r])) ++r;
            int n1 = rs < r && r - rs <= 4 ? std::stoi(l.substr(rs, r - rs)) : 0;
            if (!day && n1 >= 1 && n1 <= 31 && r - rs <= 2) {
                day = n1;
                while (r < l.size() && (l[r] == L' ' || l[r] == L',' || l[r] == L'.' || alpha(l[r]))) { if (alpha(l[r]) && (l.compare(r, 2, L"st") && l.compare(r, 2, L"nd") && l.compare(r, 2, L"rd") && l.compare(r, 2, L"th"))) break; ++r; }
                size_t ys = r;
                while (r < l.size() && std::iswdigit(l[r])) ++r;
                if (r - ys == 4) year = std::stoi(l.substr(ys, 4));
            } else if (r - rs == 4) year = n1;
            if (day && year && realDate(year, m.second, day)) return isoDate(year, m.second, day);
            p = e;
        }
    }
    return L"";
}

bool hasWord(const std::wstring& low, const wchar_t* w) {
    const size_t n = std::wcslen(w);
    size_t p = 0;
    while ((p = low.find(w, p)) != std::wstring::npos) {
        const bool a = p == 0 || !alnum(low[p - 1]);
        const bool b = p + n >= low.size() || !alnum(low[p + n]) || !alnum(w[n - 1]);
        if (a && b) return true;
        p += n;
    }
    return false;
}

// The label that starts the value on a line: where the label ends (-1: the line has none of them)
long labelEnd(const std::wstring& low, std::initializer_list<const wchar_t*> labels) {
    for (const wchar_t* l : labels) {
        const size_t n = std::wcslen(l);
        size_t p = 0;
        while ((p = low.find(l, p)) != std::wstring::npos) {
            const bool a = p == 0 || !alnum(low[p - 1]);
            const bool b = p + n >= low.size() || !alnum(low[p + n]) || !alnum(l[n - 1]);
            if (a && b) return static_cast<long>(p + n);
            p += n;
        }
    }
    return -1;
}

// What follows a label: on its line, else the next line below it
std::wstring valueAfter(const std::vector<TextLine>& lines, size_t i, long end) {
    std::wstring v = trim(lines[i].text.substr(static_cast<size_t>(end)));
    while (!v.empty() && (v[0] == L':' || v[0] == L'.' || v[0] == L'#' || v[0] == L'\u00B0' || v[0] == L'-' || v[0] == L' ')) v = trim(v.substr(1));
    const std::wstring lv = lower(v);
    for (const wchar_t* w : {L"no.", L"no", L"nr.", L"nr", L"number", L"n\u00B0", L"num\u00E9ro", L"nummer"})
        if (lv.rfind(w, 0) == 0 && (lv.size() == std::wcslen(w) || !alpha(lv[std::wcslen(w)]))) {
            v = trim(v.substr(std::wcslen(w)));
            while (!v.empty() && (v[0] == L':' || v[0] == L'.' || v[0] == L'#')) v = trim(v.substr(1));
            break;
        }
    if (!v.empty()) return v;
    // a value in the column below (a label over its value)
    for (size_t j = i + 1; j < lines.size() && j < i + 3; ++j)
        if (lines[j].page == lines[i].page && lines[i].bottom - lines[j].top < lines[i].size * 2.2) return trim(lines[j].text);
    return L"";
}

std::wstring firstToken(const std::wstring& v) {
    std::wstring t;
    for (wchar_t c : v) { if (std::iswspace(c) || c == 0xA0) break; t += c; }
    while (!t.empty() && (t.back() == L',' || t.back() == L';')) t.pop_back();
    return t;
}

std::wstring countryCode(const std::wstring& low) {
    static const std::vector<std::pair<const wchar_t*, const wchar_t*>> names = {
        {L"germany", L"DE"}, {L"deutschland", L"DE"}, {L"france", L"FR"}, {L"austria", L"AT"}, {L"\u00F6sterreich", L"AT"}, {L"switzerland", L"CH"},
        {L"schweiz", L"CH"}, {L"suisse", L"CH"}, {L"italy", L"IT"}, {L"italia", L"IT"}, {L"spain", L"ES"}, {L"espa\u00F1a", L"ES"}, {L"netherlands", L"NL"},
        {L"nederland", L"NL"}, {L"belgium", L"BE"}, {L"belgique", L"BE"}, {L"belgi\u00EB", L"BE"}, {L"luxembourg", L"LU"}, {L"united kingdom", L"GB"},
        {L"great britain", L"GB"}, {L"england", L"GB"}, {L"ireland", L"IE"}, {L"portugal", L"PT"}, {L"poland", L"PL"}, {L"polska", L"PL"},
        {L"denmark", L"DK"}, {L"danmark", L"DK"}, {L"sweden", L"SE"}, {L"sverige", L"SE"}, {L"norway", L"NO"}, {L"finland", L"FI"},
        {L"czech republic", L"CZ"}, {L"czechia", L"CZ"}, {L"india", L"IN"}, {L"united states", L"US"}, {L"usa", L"US"}, {L"canada", L"CA"},
        {L"australia", L"AU"}, {L"japan", L"JP"}, {L"china", L"CN"}, {L"singapore", L"SG"}, {L"united arab emirates", L"AE"}, {L"greece", L"GR"},
        {L"hungary", L"HU"}, {L"romania", L"RO"}, {L"croatia", L"HR"}, {L"slovenia", L"SI"}, {L"slovakia", L"SK"}, {L"estonia", L"EE"},
        {L"latvia", L"LV"}, {L"lithuania", L"LT"}, {L"bulgaria", L"BG"}, {L"malta", L"MT"}, {L"cyprus", L"CY"}};
    const std::wstring t = trim(low);
    for (const auto& n : names) if (t == n.first) return n.second;
    return L"";
}

// "12345 City", "F-75001 Paris", "City AB1 2CD", "City, ST 12345", "City - 560001": the postcode and the town
bool postcodeLine(const std::wstring& line, std::wstring& postcode, std::wstring& city) {
    const std::wstring t = trim(line);
    // a number first (DE, FR, AT, CH, IT, ES, NL "1234 AB")
    size_t i = 0;
    std::wstring prefix;
    if (t.size() > 3 && std::iswupper(t[0]) && (t[1] == L'-' || (std::iswupper(t[1]) && t[2] == L'-'))) { const size_t d = t.find(L'-'); prefix = t.substr(0, d + 1); i = d + 1; }
    size_t j = i;
    while (j < t.size() && std::iswdigit(t[j])) ++j;
    if (j - i >= 4 && j - i <= 5 && j < t.size() && t[j] == L' ') {
        size_t k = j + 1;
        std::wstring pc = t.substr(i, j - i);
        if (k + 2 < t.size() && std::iswupper(t[k]) && std::iswupper(t[k + 1]) && t[k + 2] == L' ' && j - i == 4) { pc += L" " + t.substr(k, 2); k += 3; }   // NL
        const std::wstring rest = trim(t.substr(k));
        if (!rest.empty() && alpha(rest[0])) { postcode = prefix + pc; city = rest; return true; }
    }
    // a number last: "Bengaluru 560001", "Bengaluru - 560 001", "Springfield, IL 62704", UK "London SW1A 1AA"
    size_t e = t.size();
    size_t s = e;
    while (s > 0 && (std::iswdigit(t[s - 1]) || t[s - 1] == L' ')) --s;
    std::wstring num;
    for (size_t q = s; q < e; ++q) if (std::iswdigit(t[q])) num += t[q];
    if (num.size() >= 5 && num.size() <= 6 && s > 0) {
        std::wstring head = trim(t.substr(0, s));
        while (!head.empty() && (head.back() == L'-' || head.back() == L',')) head = trim(head.substr(0, head.size() - 1));
        // "City, ST 12345": a state's two letters
        if (head.size() > 4 && std::iswupper(head[head.size() - 1]) && std::iswupper(head[head.size() - 2]) && head[head.size() - 3] == L' ') {
            city = trim(head.substr(0, head.size() - 3));
            while (!city.empty() && city.back() == L',') city.pop_back();
            postcode = head.substr(head.size() - 2) + L" " + num;
            return !city.empty();
        }
        if (!head.empty() && alpha(head[0])) { postcode = num; city = head; return true; }
    }
    // UK
    const size_t sp = t.rfind(L' ');
    if (sp != std::wstring::npos && sp > 3) {
        const std::wstring in = t.substr(sp + 1);
        const size_t sp2 = t.rfind(L' ', sp - 1);
        const std::wstring out = sp2 == std::wstring::npos ? L"" : t.substr(sp2 + 1, sp - sp2 - 1);
        auto ukIn = [](const std::wstring& x) { return x.size() == 3 && std::iswdigit(x[0]) && std::iswupper(x[1]) && std::iswupper(x[2]); };
        auto ukOut = [](const std::wstring& x) { return x.size() >= 2 && x.size() <= 4 && std::iswupper(x[0]) && std::iswdigit(x.back() == x[x.size() - 1] ? x[1] : x[1]) ; };
        if (ukIn(in) && ukOut(out) && sp2 != std::wstring::npos) {
            postcode = out + L" " + in;
            city = trim(t.substr(0, sp2));
            while (!city.empty() && city.back() == L',') city.pop_back();
            return !city.empty();
        }
    }
    return false;
}

// An address block's lines -> a party (name first, then street, postcode and town, country)
void addressInto(const std::vector<std::wstring>& block, Party& p) {
    if (block.empty()) return;
    p.name = trim(block[0]);
    for (size_t i = 1; i < block.size(); ++i) {
        const std::wstring l = trim(block[i]);
        std::wstring pc, city;
        const std::wstring cc = countryCode(lower(l));
        if (!cc.empty()) { p.country = cc; continue; }
        if (p.postcode.empty() && postcodeLine(l, pc, city)) {
            p.postcode = pc; p.city = city;
            if (pc.size() > 2 && pc[1] == L'-') p.country = pc.substr(0, 1) == L"D" ? L"DE" : pc.substr(0, 1) == L"F" ? L"FR" : pc.substr(0, 1) == L"A" ? L"AT" : p.country;
            continue;
        }
        if (p.street.empty() && p.postcode.empty()) p.street = l;
    }
}

bool stopLine(const std::wstring& low) {
    for (const wchar_t* w : {L"invoice", L"rechnung", L"facture", L"date", L"datum", L"vat", L"ust", L"tax", L"iban", L"phone", L"tel", L"fax",
                             L"e-mail", L"email", L"www.", L"http", L"customer no", L"kundennummer", L"page", L"seite", L"due", L"order", L"bestell"})
        if (low.find(w) != std::wstring::npos) return true;
    return false;
}

// The VAT IDs in a text: an EU country's two letters and 8 to 12 letters and digits (spaces allowed), with a digit in them
std::vector<std::wstring> vatIdsIn(const std::wstring& t) {
    static const std::set<std::wstring> eu = {L"AT", L"BE", L"BG", L"CY", L"CZ", L"DE", L"DK", L"EE", L"EL", L"ES", L"FI", L"FR", L"GB", L"HR",
                                              L"HU", L"IE", L"IT", L"LT", L"LU", L"LV", L"MT", L"NL", L"PL", L"PT", L"RO", L"SE", L"SI", L"SK",
                                              L"XI", L"CH", L"NO"};
    std::vector<std::wstring> out;
    for (size_t i = 0; i + 10 <= t.size(); ++i) {
        if (!std::iswupper(t[i]) || !std::iswupper(t[i + 1]) || (i > 0 && alnum(t[i - 1]))) continue;
        if (!eu.count(t.substr(i, 2))) continue;
        std::wstring id = t.substr(i, 2);
        size_t j = i + 2;
        int digits = 0;
        while (j < t.size() && (alnum(t[j]) || (t[j] == L' ' && j + 1 < t.size() && std::iswdigit(t[j + 1]) && id.size() < 14) || t[j] == L'-' || t[j] == L'.')) {
            if (alnum(t[j])) { id += t[j]; digits += std::iswdigit(t[j]) ? 1 : 0; }
            ++j;
        }
        int letters = 0;
        for (size_t k = 2; k < id.size(); ++k) letters += alpha(id[k]) ? 1 : 0;
        if (id.size() >= 10 && id.size() <= 15 && digits >= 8 && letters <= 2 && (std::iswdigit(id[2]) || (id[2] == L'U' && id.substr(0, 2) == L"AT") ||
                                                                              id.substr(0, 2) == L"FR" || id.substr(0, 2) == L"ES" || id.substr(0, 2) == L"IE")) { out.push_back(id); i = j; }
    }
    return out;
}

std::vector<std::wstring> ibansIn(const std::wstring& t) {
    std::vector<std::wstring> out;
    for (size_t i = 0; i + 15 <= t.size(); ++i) {
        if (!std::iswupper(t[i]) || !std::iswupper(t[i + 1]) || !std::iswdigit(t[i + 2]) || !std::iswdigit(t[i + 3]) || (i > 0 && alnum(t[i - 1]))) continue;
        std::wstring id;
        size_t j = i;
        while (j < t.size() && id.size() < 34 && (alnum(t[j]) || (t[j] == L' ' && j + 1 < t.size() && alnum(t[j + 1])))) {
            if (alnum(t[j])) id += t[j];
            ++j;
            // stop where a valid IBAN ends (a BIC or words may follow on the line)
            if (id.size() >= 15 && ibanValid(id) && (j >= t.size() || t[j] == L' ') && (j + 1 >= t.size() || !ibanValid(id + t[j + 1]))) break;
        }
        while (id.size() >= 15 && !ibanValid(id)) id.pop_back();
        if (id.size() >= 15 && ibanValid(id)) { out.push_back(id); i = j; }
    }
    return out;
}

std::wstring unitFrom(const std::wstring& u) {
    const std::wstring l = lower(trim(u));
    if (l.empty() || l == L"x" || l == L"pc" || l == L"pcs" || l == L"pc." || l == L"piece" || l == L"pieces" || l == L"stk" || l == L"stk." ||
        l == L"st\u00FCck" || l == L"st." || l == L"ea" || l == L"each" || l == L"unit" || l == L"units" || l == L"pce" || l == L"u" || l == L"nos" || l == L"no")
        return L"C62";
    if (l == L"h" || l == L"hr" || l == L"hrs" || l == L"hour" || l == L"hours" || l == L"std" || l == L"std." || l == L"stunde" || l == L"stunden" || l == L"heure" || l == L"heures") return L"HUR";
    if (l == L"day" || l == L"days" || l == L"tag" || l == L"tage" || l == L"jour" || l == L"jours" || l == L"d") return L"DAY";
    if (l == L"week" || l == L"weeks" || l == L"woche" || l == L"wochen") return L"WEE";
    if (l == L"month" || l == L"months" || l == L"monat" || l == L"monate" || l == L"mois") return L"MON";
    if (l == L"year" || l == L"years" || l == L"jahr" || l == L"jahre" || l == L"an" || l == L"ans") return L"ANN";
    if (l == L"min" || l == L"minute" || l == L"minutes") return L"MIN";
    if (l == L"kg") return L"KGM";
    if (l == L"g") return L"GRM";
    if (l == L"t") return L"TNE";
    if (l == L"m") return L"MTR";
    if (l == L"km") return L"KMT";
    if (l == L"m2" || l == L"m\u00B2" || l == L"sqm") return L"MTK";
    if (l == L"m3" || l == L"m\u00B3") return L"MTQ";
    if (l == L"l" || l == L"ltr" || l == L"litre" || l == L"liter") return L"LTR";
    if (l == L"set" || l == L"sets") return L"SET";
    if (l == L"pair" || l == L"pairs" || l == L"paar") return L"PR";
    if (l == L"kwh") return L"KWH";
    if (l == L"flat" || l == L"lump sum" || l == L"pauschal" || l == L"pausch." || l == L"psch." || l == L"forfait" || l == L"ls") return L"LS";
    if (l == L"box" || l == L"boxes" || l == L"karton") return L"XBX";
    const std::wstring up = upper(trim(u));
    if (inList(up, kUnits)) return up;
    return L"C62";
}

// What a header cell names
enum ColKind { CDesc, CQty, CUnit, CPrice, CAmount, CVat, CId, COther };

ColKind columnKind(const std::wstring& h) {
    auto is = [&](std::initializer_list<const wchar_t*> w) { for (const wchar_t* x : w) if (h.find(x) != std::wstring::npos) return true; return false; };
    if (is({L"unit price", L"price", L"rate", L"einzelpreis", L"e-preis", L"preis", L"prix", L"p.u.", L"stundensatz", L"tarif"})) return CPrice;
    if (is({L"description", L"item", L"article", L"service", L"product", L"particulars", L"details", L"bezeichnung", L"beschreibung", L"artikel",
            L"leistung", L"d\u00E9signation", L"libell\u00E9", L"prestation", L"designation"})) return CDesc;
    if (is({L"qty", L"quantity", L"menge", L"anzahl", L"qt\u00E9", L"quantit\u00E9", L"hours", L"stunden", L"units", L"qt."})) return CQty;
    if (is({L"unit", L"einheit", L"unit\u00E9", L"uom", L"me"}) && h.size() <= 8) return CUnit;
    if (is({L"vat", L"tax", L"mwst", L"ust", L"tva", L"gst"}) && !is({L"incl", L"total", L"amount", L"betrag"})) return CVat;
    if (is({L"amount", L"total", L"betrag", L"gesamt", L"summe", L"montant", L"net", L"netto"})) return CAmount;
    if (h == L"#" || h == L"pos" || h == L"pos." || h == L"no" || h == L"no." || h == L"nr" || h == L"nr." || h == L"position" || h == L"s.no" || h == L"sl") return CId;
    return COther;
}

std::vector<Line> itemsUnderHeader(const std::vector<TextLine>& lines, double rate, const std::wstring& category) {
    struct Col { ColKind kind; double x0, x1; };
    for (size_t h = 0; h < lines.size(); ++h) {
        const TextLine& hl = lines[h];
        if (hl.words.size() < 2) continue;
        // the header's cells: words close together make one ("Unit price", "Line total")
        std::vector<Col> cols;
        std::wstring cell;
        double c0 = 0, c1 = 0;
        auto flush = [&] { if (!cell.empty()) cols.push_back({columnKind(lower(trim(cell))), c0, c1}); cell.clear(); };
        for (size_t i = 0; i < hl.words.size(); ++i) {
            const auto& w = hl.words[i];
            if (!cell.empty() && w.x0 - c1 > hl.size * 0.9) flush();
            if (cell.empty()) { c0 = w.x0; cell = w.text; } else cell += L" " + w.text;
            c1 = w.x1;
        }
        flush();
        int desc = -1, amount = -1;
        for (size_t i = 0; i < cols.size(); ++i) {
            if (cols[i].kind == CDesc && desc < 0) desc = static_cast<int>(i);
            if (cols[i].kind == CAmount) amount = static_cast<int>(i);   // the rightmost
        }
        if (desc < 0 || amount < 0 || amount <= desc || cols.size() < 3) continue;
        std::vector<Line> items;
        double lastBottom = hl.bottom;
        for (size_t j = h + 1; j < lines.size() && j < h + 80; ++j) {
            const TextLine& l = lines[j];
            if (l.page != hl.page || l.top > hl.bottom + 1) break;
            if (lastBottom - l.top > l.size * 3.5 && !items.empty()) break;   // a wide gap: the table has ended
            const std::wstring& low = l.low;
            if (labelEnd(low, {L"total", L"subtotal", L"sub-total", L"summe", L"zwischensumme", L"gesamt", L"nettobetrag", L"net amount", L"netto",
                               L"total ht", L"montant ht", L"vat", L"mwst", L"ust", L"zzgl", L"plus vat", L"tva"}) >= 0 &&
                (labelEnd(low, {L"total", L"subtotal", L"summe", L"zwischensumme", L"nettobetrag", L"net amount", L"netto", L"zzgl", L"total ht"}) >= 0 || items.size()))
                break;
            // each word to the column it stands under
            std::vector<std::wstring> val(cols.size());
            for (const auto& w : l.words) {
                size_t best = 0;
                double bd = 1e9;
                const double c = (w.x0 + w.x1) / 2;
                for (size_t k = 0; k < cols.size(); ++k) {
                    double d = c >= cols[k].x0 && c <= cols[k].x1 ? 0 : std::min(std::fabs(c - cols[k].x0), std::fabs(c - cols[k].x1));
                    d = std::min({d, std::fabs(w.x1 - cols[k].x1), std::fabs(w.x0 - cols[k].x0)});
                    if (d < bd) { bd = d; best = k; }
                }
                // a description runs on to the right of its header: words before the next column stay in it
                if (static_cast<int>(best) != desc && desc + 1 < static_cast<int>(cols.size()) && w.x1 < cols[static_cast<size_t>(desc) + 1].x0 - 2 && w.x0 >= cols[static_cast<size_t>(desc)].x0 - 2)
                    best = static_cast<size_t>(desc);
                val[best] += (val[best].empty() ? L"" : L" ") + w.text;
            }
            lastBottom = l.bottom;
            TextLine probe{val[static_cast<size_t>(amount)], L"", {{val[static_cast<size_t>(amount)], 0, 1}}, 0, 1, 0, 0, 10, 0};
            const auto am = amountsOn(probe);
            const std::wstring d = trim(val[static_cast<size_t>(desc)]);
            if (am.empty()) {   // a description's next line
                bool others = false;
                for (size_t k = 0; k < cols.size(); ++k) if (static_cast<int>(k) != desc && !trim(val[k]).empty()) others = true;
                if (!d.empty() && !others && !items.empty() && items.back().name.size() < 200) items.back().name += L" " + d;
                continue;
            }
            if (d.empty()) continue;
            Line it;
            it.name = d;
            it.net = am.back().first;
            std::wstring qunit, punit;
            for (size_t k = 0; k < cols.size(); ++k) {
                const std::wstring v = trim(val[k]);
                if (v.empty()) continue;
                std::wstring num, word;
                for (wchar_t ch : v) { if (std::iswdigit(ch) || ch == L'.' || ch == L',' || ch == L'-') { if (word.empty() || num.empty()) num += ch; } else if (alpha(ch) || ch == L'\u00B2') word += ch; else if (!word.empty()) word += ch; }
                word = trim(word);
                double x;
                switch (cols[k].kind) {
                    case CQty: if (!num.empty() && moneyIn(num, x)) it.quantity = x; qunit = word; break;
                    case CUnit: it.unit = unitFrom(v); break;
                    case CPrice: {
                        TextLine pp{v, L"", {{v, 0, 1}}, 0, 1, 0, 0, 10, 0};
                        const auto pa = amountsOn(pp);
                        if (!pa.empty()) it.price = pa.back().first;
                        for (wchar_t ch : v) { if (alpha(ch) || ch == L'.') punit += ch; else break; }
                        break;
                    }
                    case CVat: if (!num.empty() && moneyIn(num, x) && x >= 0 && x <= 30) it.rate = x; break;
                    case CId: it.id = firstToken(v); break;
                    default: break;
                }
            }
            if (it.unit == L"C62" && (!qunit.empty() || !punit.empty())) it.unit = unitFrom(!qunit.empty() ? qunit : punit);
            if (it.rate < 0) it.rate = rate;
            it.category = it.rate > 0 ? L"S" : category;
            if (!it.id.empty() && !std::iswdigit(it.id[0])) it.id.clear();
            items.push_back(it);
        }
        if (!items.empty()) return items;
    }
    return {};
}

}  // namespace

void complete(Invoice& inv) {
    // the rate most lines have: for lines without one
    double mainRate = -1;
    std::map<long long, int> rates;
    for (const Line& l : inv.lines) if (l.rate >= 0) rates[std::llround(l.rate * 100)]++;
    for (const Tax& t : inv.taxes) if (rates.empty()) rates[std::llround(t.rate * 100)]++;
    int best = 0;
    for (const auto& kv : rates) if (kv.second > best) { best = kv.second; mainRate = kv.first / 100.0; }
    int n = 0;
    for (Line& l : inv.lines) {
        ++n;
        if (l.id.empty()) l.id = std::to_wstring(n);
        if (l.unit.empty()) l.unit = L"C62";
        if (l.quantity == 0 && l.net != -1 && l.price != -1 && l.price != 0) l.quantity = l.net / l.price;
        if (l.net == -1 && l.price != -1) l.net = round2(l.quantity * l.price);
        if (l.price == -1 && l.net != -1) l.price = l.quantity != 0 ? l.net / l.quantity : l.net;
        if (l.rate < 0) l.rate = mainRate < 0 ? 0 : mainRate;
        if (l.category.empty()) l.category = l.rate > 0 ? L"S" : L"Z";
        if (l.category == L"S" && l.rate == 0) l.category = L"Z";
        if (l.category != L"S" && l.category != L"L" && l.category != L"M" && l.rate > 0) l.category = L"S";
        l.net = round2(l.net);
    }
    // the VAT breakdown from the lines (reasons kept from before)
    std::map<std::pair<std::wstring, long long>, std::wstring> reasons;
    for (const Tax& t : inv.taxes) reasons[{t.category, std::llround(t.rate * 100)}] = t.reason;
    std::map<std::pair<std::wstring, long long>, double> basis;
    double sum = 0;
    for (const Line& l : inv.lines) { basis[{l.category, std::llround(l.rate * 100)}] += l.net; sum += l.net; }
    if (!inv.lines.empty()) {
        inv.taxes.clear();
        const double allowances = known(inv.allowances) ? inv.allowances : 0, charges = known(inv.charges) ? inv.charges : 0;
        for (const auto& kv : basis) {
            Tax t;
            t.category = kv.first.first;
            t.rate = kv.first.second / 100.0;
            t.basis = round2(kv.second + (basis.size() == 1 ? charges - allowances : 0));
            t.amount = round2(t.basis * t.rate / 100.0);
            auto r = reasons.find(kv.first);
            if (r != reasons.end()) t.reason = r->second;
            if (t.reason.empty()) {
                if (t.category == L"AE") t.reason = L"Reverse charge";
                else if (t.category == L"K") t.reason = L"Intra-Community supply";
                else if (t.category == L"G") t.reason = L"Export outside the EU";
                else if (t.category == L"O") t.reason = L"Not subject to VAT";
                else if (t.category == L"E") t.reason = L"Exempt from VAT";
            }
            inv.taxes.push_back(t);
        }
        inv.lineTotal = round2(sum);
    }
    if (!known(inv.allowances)) inv.allowances = 0;
    if (!known(inv.charges)) inv.charges = 0;
    if (known(inv.lineTotal)) inv.taxBasis = round2(inv.lineTotal - inv.allowances + inv.charges);
    double vat = 0;
    for (const Tax& t : inv.taxes) vat += t.amount;
    inv.taxTotal = round2(vat);
    if (known(inv.taxBasis)) inv.grandTotal = round2(inv.taxBasis + inv.taxTotal);
    if (!known(inv.prepaid)) inv.prepaid = 0;
    if (known(inv.grandTotal)) inv.due = round2(inv.grandTotal - inv.prepaid + (known(inv.rounding) ? inv.rounding : 0));
    if (inv.profile.empty()) inv.profile = L"urn:cen.eu:en16931:2017";
    if (inv.means.empty() && !inv.iban.empty()) inv.means = sepa(inv.iban) ? L"58" : L"30";
    inv.iban.erase(std::remove(inv.iban.begin(), inv.iban.end(), L' '), inv.iban.end());
    inv.iban = upper(inv.iban);
    inv.seller.vatId.erase(std::remove(inv.seller.vatId.begin(), inv.seller.vatId.end(), L' '), inv.seller.vatId.end());
    inv.buyer.vatId.erase(std::remove(inv.buyer.vatId.begin(), inv.buyer.vatId.end(), L' '), inv.buyer.vatId.end());
    if (inv.seller.country.empty() && inv.seller.vatId.size() > 2) inv.seller.country = inv.seller.vatId.substr(0, 2) == L"EL" ? L"GR" : inv.seller.vatId.substr(0, 2);
    if (inv.buyer.country.empty() && inv.buyer.vatId.size() > 2) inv.buyer.country = inv.buyer.vatId.substr(0, 2) == L"EL" ? L"GR" : inv.buyer.vatId.substr(0, 2);
}

Invoice guess(Document& d) {
    Invoice inv;
    inv.syntax = "CII";
    inv.profile = L"urn:cen.eu:en16931:2017";
    std::vector<TextLine> lines;
    const int pages = std::min(d.pageCount(), 6);
    for (int p = 0; p < pages; ++p)
        for (auto& l : exporter::textLines(d, p)) {
            const std::wstring t = trim(l.text);
            if (t.empty()) continue;
            lines.push_back({t, lower(t), l.words, l.x0, l.x1, l.top, l.bottom, l.size, p});
        }
    if (lines.empty()) return inv;
    std::wstring all;
    for (const auto& l : lines) all += l.text + L"\n";
    const std::wstring low = lower(all);

    // the currency: the one named most
    std::map<std::wstring, int> cur;
    for (const auto& c : std::vector<std::pair<const wchar_t*, const wchar_t*>>{{L"\u20AC", L"EUR"}, {L"EUR", L"EUR"}, {L"$", L"USD"}, {L"USD", L"USD"}, {L"\u00A3", L"GBP"},
                                                                                 {L"GBP", L"GBP"}, {L"CHF", L"CHF"}, {L"\u20B9", L"INR"}, {L"INR", L"INR"}, {L"Rs.", L"INR"},
                                                                                 {L"SEK", L"SEK"}, {L"DKK", L"DKK"}, {L"NOK", L"NOK"}, {L"PLN", L"PLN"}, {L"CZK", L"CZK"}}) {
        size_t p = 0;
        while ((p = all.find(c.first, p)) != std::wstring::npos) { cur[c.second]++; p += std::wcslen(c.first); }
    }
    int best = 0;
    for (const auto& kv : cur) if (kv.second > best) { best = kv.second; inv.currency = kv.first; }
    const bool us = inv.currency == L"USD";

    // number, dates, references
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::wstring& l = lines[i].low;
        long e;
        if (inv.number.empty() && (e = labelEnd(l, {L"invoice number", L"invoice no.", L"invoice no", L"invoice #", L"invoice nr", L"invoice id",
                                                     L"rechnungsnummer", L"rechnungs-nr.", L"rechnungs-nr", L"rechnung nr.", L"rechnung nr", L"rechnungsnr.",
                                                     L"num\u00E9ro de facture", L"n\u00B0 de facture", L"facture n\u00B0", L"facture no", L"bill no", L"inv. no",
                                                     L"invoice:"})) >= 0) {
            const std::wstring v = firstToken(valueAfter(lines, i, e));
            if (!v.empty() && std::any_of(v.begin(), v.end(), [](wchar_t c) { return std::iswdigit(c); })) inv.number = v;
        }
        if (inv.date.empty() && (e = labelEnd(l, {L"invoice date", L"date of issue", L"issue date", L"date of invoice", L"rechnungsdatum", L"date de facture",
                                                   L"date de la facture", L"invoice dt"})) >= 0)
            inv.date = dateIn(valueAfter(lines, i, e), us);
        if (inv.dueDate.empty() && (e = labelEnd(l, {L"due date", L"payment due", L"due by", L"pay by", L"payable by", L"f\u00E4lligkeitsdatum", L"f\u00E4llig am",
                                                      L"f\u00E4llig", L"zahlbar bis", L"zahlungsziel", L"date d'\u00E9ch\u00E9ance", L"\u00E9ch\u00E9ance"})) >= 0)
            inv.dueDate = dateIn(valueAfter(lines, i, e), us);
        if (inv.deliveryDate.empty() && (e = labelEnd(l, {L"delivery date", L"date of supply", L"service date", L"leistungsdatum", L"lieferdatum", L"date de livraison"})) >= 0)
            inv.deliveryDate = dateIn(valueAfter(lines, i, e), us);
        if (inv.orderReference.empty() && (e = labelEnd(l, {L"order number", L"order no.", L"order no", L"po number", L"po no.", L"purchase order", L"your order",
                                                             L"bestellnummer", L"ihre bestellung", L"bon de commande"})) >= 0)
            inv.orderReference = firstToken(valueAfter(lines, i, e));
        if (inv.buyerReference.empty() && (e = labelEnd(l, {L"buyer reference", L"leitweg-id", L"leitweg id", L"your reference", L"ihr zeichen", L"votre r\u00E9f\u00E9rence"})) >= 0)
            inv.buyerReference = firstToken(valueAfter(lines, i, e));
        if (inv.terms.empty() && (e = labelEnd(l, {L"payment terms", L"terms of payment", L"zahlungsbedingungen", L"conditions de paiement"})) >= 0) {
            inv.terms = valueAfter(lines, i, e);
            for (const wchar_t* stop : {L". ", L" iban", L" bank", L" bic"}) {
                const size_t k = lower(inv.terms).find(stop);
                if (k != std::wstring::npos && k > 2) inv.terms = trim(inv.terms.substr(0, k + (stop[0] == L'.' ? 1 : 0)));
            }
        }
        if (inv.terms.empty() && (hasWord(l, L"net 30") || hasWord(l, L"net 14") || l.find(L"within 30 days") != std::wstring::npos ||
                                  l.find(L"innerhalb von") != std::wstring::npos || l.find(L"payable within") != std::wstring::npos))
            inv.terms = lines[i].text;
    }
    if (inv.date.empty()) {   // the first date, if one is labelled "date"
        for (size_t i = 0; i < lines.size() && inv.date.empty(); ++i) {
            const long e = labelEnd(lines[i].low, {L"date", L"datum", L"dated"});
            if (e >= 0) inv.date = dateIn(valueAfter(lines, i, e), us);
        }
        for (size_t i = 0; i < lines.size() && inv.date.empty() && lines[i].page == 0; ++i) inv.date = dateIn(lines[i].text, us);
    }
    if (inv.number.empty())   // "Invoice 2024-017" as a heading
        for (size_t i = 0; i < lines.size() && inv.number.empty() && lines[i].page == 0; ++i) {
            const long e = labelEnd(lines[i].low, {L"invoice", L"rechnung", L"facture"});
            if (e < 0) continue;
            const std::wstring v = firstToken(trim(lines[i].text.substr(static_cast<size_t>(e))));
            if (v.size() >= 2 && std::any_of(v.begin(), v.end(), [](wchar_t c) { return std::iswdigit(c); }) && dateIn(v, us).empty()) inv.number = v;
        }

    // VAT IDs, tax number, IBAN, BIC, e-mail
    std::vector<std::wstring> vats;
    for (size_t i = 0; i < lines.size(); ++i) {
        for (const std::wstring& v : vatIdsIn(lines[i].text)) {
            if (std::find(vats.begin(), vats.end(), v) != vats.end() || ibanValid(v)) continue;
            vats.push_back(v);
            const std::wstring& l = lines[i].low;
            const bool buyer = l.find(L"your") != std::wstring::npos || l.find(L"ihre") != std::wstring::npos || l.find(L"customer") != std::wstring::npos ||
                               l.find(L"kunde") != std::wstring::npos || l.find(L"client") != std::wstring::npos || l.find(L"buyer") != std::wstring::npos ||
                               l.find(L"recipient") != std::wstring::npos || l.find(L"empf\u00E4nger") != std::wstring::npos;
            if (buyer && inv.buyer.vatId.empty()) inv.buyer.vatId = v;
            else if (!buyer && inv.seller.vatId.empty()) inv.seller.vatId = v;
            else if (inv.buyer.vatId.empty()) inv.buyer.vatId = v;
        }
        long e;
        if (inv.seller.taxNumber.empty() && (e = labelEnd(lines[i].low, {L"steuernummer", L"steuer-nr.", L"st.-nr.", L"st-nr.", L"tax number", L"tax no."})) >= 0) {
            const std::wstring v = firstToken(valueAfter(lines, i, e));
            if (std::count_if(v.begin(), v.end(), [](wchar_t c) { return std::iswdigit(c); }) >= 8) inv.seller.taxNumber = v;
        }
        if (inv.seller.registration.empty() && (e = labelEnd(lines[i].low, {L"hrb", L"hra", L"company number", L"company no.", L"company reg. no.", L"registration number",
                                                                               L"siret", L"siren", L"rcs", L"kvk", L"cin", L"handelsregister"})) >= 0) {
            std::wstring v = valueAfter(lines, i, e);
            const size_t cut = v.find_first_of(L"\u00B7|,;\u2022");
            if (cut != std::wstring::npos) v = trim(v.substr(0, cut));
            std::wstring digits;
            for (wchar_t ch : v) { if (std::iswdigit(ch)) digits += ch; else if (ch != L' ') break; }
            const std::wstring label = upper(trim(lines[i].text.substr(0, static_cast<size_t>(e))));
            const bool hr = label.size() >= 3 && (label.substr(label.size() - 3) == L"HRB" || label.substr(label.size() - 3) == L"HRA");
            if (digits.size() >= 4) inv.seller.registration = hr ? label.substr(label.size() - 3) + L" " + digits : digits;
        }
        if (inv.bic.empty() && (e = labelEnd(lines[i].low, {L"bic", L"swift", L"swift/bic", L"bic/swift"})) >= 0) {
            const std::wstring v = upper(firstToken(valueAfter(lines, i, e)));
            if (bicShape(v)) inv.bic = v;
        }
        if (inv.seller.email.empty()) {
            const size_t at = lines[i].text.find(L'@');
            if (at != std::wstring::npos && at > 0) {
                size_t a = at, z = at;
                while (a > 0 && !std::iswspace(lines[i].text[a - 1]) && lines[i].text[a - 1] != L':' && lines[i].text[a - 1] != L'|') --a;
                while (z < lines[i].text.size() && !std::iswspace(lines[i].text[z]) && lines[i].text[z] != L'|') ++z;
                std::wstring mail = lines[i].text.substr(a, z - a);
                while (!mail.empty() && (mail.back() == L'.' || mail.back() == L',')) mail.pop_back();
                if (mail.find(L'.', mail.find(L'@')) != std::wstring::npos) inv.seller.email = mail;
            }
        }
    }
    for (const std::wstring& ib : ibansIn(all)) { inv.iban = ib; break; }
    if (!inv.iban.empty() && inv.bic.empty())
        for (const auto& l : lines) {
            const size_t p = l.text.find(inv.iban.substr(0, 4));
            if (p == std::wstring::npos) continue;
            for (size_t i = 0; i + 8 <= l.text.size(); ++i) {
                if (i > 0 && alnum(l.text[i - 1])) continue;
                size_t j = i;
                while (j < l.text.size() && alnum(l.text[j])) ++j;
                const std::wstring w = upper(l.text.substr(i, j - i));
                if (bicShape(w) && !std::iswdigit(w[4]) && w.substr(4, 2) == inv.iban.substr(0, 2)) { inv.bic = w; break; }
                i = j;
            }
        }

    // the parties: the buyer after a label, or the address block in the window; the seller from the letterhead or the sender line
    std::vector<std::wstring> buyerBlock, sellerBlock;
    for (size_t i = 0; i < lines.size() && buyerBlock.empty(); ++i) {
        if (lines[i].page != 0) break;
        const long e = labelEnd(lines[i].low, {L"bill to", L"billed to", L"invoice to", L"invoiced to", L"sold to", L"customer:", L"to:", L"rechnungsempf\u00E4nger",
                                               L"rechnungsadresse", L"kunde:", L"factur\u00E9 \u00E0", L"adresse de facturation", L"client :", L"client:"});
        if (e < 0 || e > 30) continue;
        std::wstring first = trim(lines[i].text.substr(static_cast<size_t>(e)));
        while (!first.empty() && first[0] == L':') first = trim(first.substr(1));
        if (!first.empty()) buyerBlock.push_back(first);
        for (size_t j = i + 1; j < lines.size() && buyerBlock.size() < 6; ++j) {
            if (lines[j].page != lines[i].page || lines[j - 1].bottom - lines[j].top > lines[j].size * 1.2) break;
            if (std::fabs(lines[j].x0 - lines[i].x0) > 40 && std::fabs(lines[j].x0 - (lines[i].x0 + 40)) > 80) continue;
            if (stopLine(lines[j].low) && buyerBlock.size() >= 2) break;
            buyerBlock.push_back(lines[j].text);
        }
    }
    double pageTop = 0;
    for (const auto& l : lines) if (l.page == 0) pageTop = std::max(pageTop, l.top);
    if (buyerBlock.empty()) {
        // an address block at the left, in the upper half: 3 to 6 lines ending with a postcode line (the letter window)
        for (size_t i = 0; i < lines.size() && buyerBlock.empty(); ++i) {
            if (lines[i].page != 0 || lines[i].x0 > 300) continue;
            std::wstring pc, city;
            if (!postcodeLine(lines[i].text, pc, city)) continue;
            size_t a = i;
            while (a > 0 && lines[a - 1].page == 0 && lines[a - 1].bottom - lines[a].top < lines[a].size * 1.0 && std::fabs(lines[a - 1].x0 - lines[i].x0) < 8 && i - a < 4 &&
                   lines[a - 1].size <= lines[i].size * 1.3)
                --a;
            if (i - a < 1) continue;
            // a small sender line just above the window is the seller's, not the buyer's
            if (lines[a].size < lines[i].size * 0.85 && (lines[a].text.find(L'\u00B7') != std::wstring::npos || lines[a].text.find(L'|') != std::wstring::npos ||
                                                          lines[a].text.find(L" - ") != std::wstring::npos || lines[a].text.find(L", ") != std::wstring::npos)) ++a;
            if (i - a < 1) continue;
            if (lines[a].top > pageTop - 60) continue;   // the letterhead, not the window
            for (size_t k = a; k <= i; ++k) buyerBlock.push_back(lines[k].text);
            if (i + 1 < lines.size() && !countryCode(lines[i + 1].low).empty()) buyerBlock.push_back(lines[i + 1].text);
        }
    }
    addressInto(buyerBlock, inv.buyer);

    // the seller: a sender line ("Name · Street 1 · 12345 Town") or the letterhead's lines at the top
    for (const auto& l : lines) {
        if (l.page != 0) break;
        for (const wchar_t* sep : {L" \u00B7 ", L" | ", L" \u2022 ", L" - ", L", "}) {
            std::vector<std::wstring> parts;
            size_t p = 0, q;
            while ((q = l.text.find(sep, p)) != std::wstring::npos) { parts.push_back(trim(l.text.substr(p, q - p))); p = q + std::wcslen(sep); }
            parts.push_back(trim(l.text.substr(p)));
            if (parts.size() < 3 || parts.size() > 5) continue;
            std::wstring pc, city;
            bool postal = false;
            for (const auto& x : parts) postal |= postcodeLine(x, pc, city);
            if (!postal || (buyerBlock.size() && parts[0] == trim(buyerBlock[0]))) continue;
            sellerBlock = parts;
            break;
        }
        if (!sellerBlock.empty()) break;
    }
    if (sellerBlock.empty()) {
        // the largest text at the top of the first page, and the address lines near it
        size_t head = lines.size();
        double big = 0;
        for (size_t i = 0; i < lines.size() && lines[i].page == 0; ++i) {
            if (lines[i].top < pageTop - 200) continue;
            const std::wstring& l = lines[i].low;
            if (l == L"invoice" || l == L"rechnung" || l == L"facture" || l == L"tax invoice" || l.rfind(L"invoice ", 0) == 0 || l.rfind(L"rechnung ", 0) == 0 ||
                l.rfind(L"facture ", 0) == 0 || l.rfind(L"invoice:", 0) == 0) continue;
            if (std::find(buyerBlock.begin(), buyerBlock.end(), lines[i].text) != buyerBlock.end()) continue;
            if (lines[i].size > big + 0.5) { big = lines[i].size; head = i; }
        }
        if (head < lines.size()) {
            sellerBlock.push_back(lines[head].text);
            for (size_t j = 0; j < lines.size() && sellerBlock.size() < 5; ++j) {
                if (j == head || lines[j].page != 0 || std::fabs(lines[j].top - lines[head].top) > 80 || lines[j].top > lines[head].top) continue;
                if (std::find(buyerBlock.begin(), buyerBlock.end(), lines[j].text) != buyerBlock.end() || stopLine(lines[j].low)) continue;
                if (std::fabs(lines[j].x0 - lines[head].x0) > 30 && std::fabs(lines[j].x1 - lines[head].x1) > 30) continue;
                sellerBlock.push_back(lines[j].text);
            }
        }
    }
    addressInto(sellerBlock, inv.seller);
    // a postcode line of the seller's in the footer, when the letterhead had none
    if (inv.seller.postcode.empty() && !inv.seller.name.empty()) {
        for (const auto& l : lines) {
            if (l.low.find(lower(inv.seller.name)) == std::wstring::npos || l.top > 160) continue;
            std::vector<std::wstring> parts;
            size_t p = 0, q;
            while ((q = l.text.find_first_of(L"\u00B7|,\u2022", p)) != std::wstring::npos) { parts.push_back(trim(l.text.substr(p, q - p))); p = q + 1; }
            parts.push_back(trim(l.text.substr(p)));
            Party x;
            addressInto(parts, x);
            if (!x.postcode.empty()) { inv.seller.street = x.street; inv.seller.postcode = x.postcode; inv.seller.city = x.city; if (!x.country.empty()) inv.seller.country = x.country; break; }
        }
    }

    // an address without a country line: most invoices go to a buyer in the seller's own country
    if (inv.buyer.country.empty() && !inv.buyer.postcode.empty() && inv.buyer.vatId.empty()) inv.buyer.country = inv.seller.country.empty() && inv.seller.vatId.size() > 2 ? inv.seller.vatId.substr(0, 2) : inv.seller.country;

    // the totals: the last amount on a labelled line
    double net = kNone, vat = kNone, gross = kNone, rate = -1;
    bool reverse = false, exempt = false;
    std::wstring exemptWhy;
    for (const auto& l : lines) {
        const std::wstring& s = l.low;
        if (s.find(L"reverse charge") != std::wstring::npos || s.find(L"steuerschuldnerschaft") != std::wstring::npos || s.find(L"autoliquidation") != std::wstring::npos) reverse = true;
        if (s.find(L"\u00A7 19") != std::wstring::npos || s.find(L"\u00A719") != std::wstring::npos || s.find(L"kleinunternehmer") != std::wstring::npos ||
            s.find(L"exempt from vat") != std::wstring::npos || s.find(L"vat exempt") != std::wstring::npos || s.find(L"steuerfrei") != std::wstring::npos ||
            s.find(L"exon\u00E9r") != std::wstring::npos || s.find(L"art. 293 b") != std::wstring::npos) { exempt = true; if (exemptWhy.empty()) exemptWhy = l.text; }
        const auto am = amountsOn(l);
        if (am.empty()) continue;
        const double v = am.back().first;
        auto has = [&](std::initializer_list<const wchar_t*> w) { for (const wchar_t* x : w) if (s.find(x) != std::wstring::npos) return true; return false; };
        // a rate on the line: "19 %", "19%", "VAT 19"
        double lineRate = -1;
        const size_t pct = s.find(L'%');
        if (pct != std::wstring::npos) {
            size_t a = pct;
            while (a > 0 && (s[a - 1] == L' ')) --a;
            size_t b = a;
            while (b > 0 && (std::iswdigit(s[b - 1]) || s[b - 1] == L'.' || s[b - 1] == L',')) --b;
            double r;
            if (b < a && moneyIn(s.substr(b, a - b), r) && r >= 0 && r <= 30) lineRate = r;
        }
        if (has({L"amount due", L"total due", L"balance due", L"grand total", L"total amount", L"invoice total", L"total payable", L"amount payable",
                 L"total (incl", L"total incl", L"gesamtbetrag", L"rechnungsbetrag", L"endbetrag", L"bruttobetrag", L"zu zahlen", L"gesamtsumme",
                 L"total ttc", L"montant ttc", L"net \u00E0 payer", L"total \u00E0 payer", L"brutto"})) gross = v;
        else if (has({L"subtotal", L"sub-total", L"sub total", L"net amount", L"total net", L"net total", L"total excl", L"total (excl", L"total before tax",
                      L"nettobetrag", L"summe netto", L"zwischensumme", L"gesamt netto", L"netto", L"total ht", L"montant ht"})) net = v;
        else if (has({L"vat", L"tax", L"mwst", L"ust", L"umsatzsteuer", L"mehrwertsteuer", L"tva", L"gst"}) && !has({L"vat id", L"vat no", L"vat reg", L"ust-id", L"ustid", L"tax id", L"tax number", L"tax no", L"n\u00B0 tva", L"tva intra"})) {
            if (am.size() >= 2 && lineRate < 0) { /* "VAT 19 % on 100.00: 19.00" -> the last */ }
            vat = known(vat) && !same(vat, v) && am.size() == 1 ? vat + v : v;
            if (lineRate >= 0) rate = lineRate;
        } else if (!known(gross) && labelEnd(s, {L"total", L"summe", L"gesamt", L"montant"}) >= 0 && labelEnd(s, {L"total", L"summe", L"gesamt", L"montant"}) < 12) gross = v;
    }
    if (known(net) && known(gross) && !known(vat)) vat = round2(gross - net);
    if (known(net) && known(vat) && !known(gross)) gross = round2(net + vat);
    if (known(gross) && known(vat) && !known(net)) net = round2(gross - vat);
    if (!known(net) && known(gross) && (exempt || reverse)) net = gross;
    if (rate < 0 && known(net) && known(vat) && net > 0) {
        const double r = vat / net * 100.0;
        for (double k : {0.0, 2.1, 2.5, 3.7, 5.0, 5.5, 7.0, 8.0, 8.1, 10.0, 12.0, 13.0, 15.0, 16.0, 17.0, 18.0, 19.0, 20.0, 21.0, 22.0, 23.0, 24.0, 25.0, 26.0, 27.0, 28.0})
            if (std::fabs(r - k) < 0.15) { rate = k; break; }
        if (rate < 0) rate = std::round(r * 10) / 10;
    }
    if (rate < 0) rate = known(vat) && vat == 0 ? 0 : -1;
    const std::wstring category = reverse ? L"AE" : exempt ? L"E" : rate > 0 ? L"S" : L"Z";

    // the lines: under a header row that names a description and an amount, each word in the column it stands under
    inv.lines = itemsUnderHeader(lines, rate, category);
    struct Col { int desc = -1, qty = -1, unit = -1, price = -1, amount = -1, vat = -1; };
    for (int p = 0; p < pages && inv.lines.empty(); ++p) {
        for (const tables::Table& t : tables::detect(d, p)) {
            const int cols = static_cast<int>(t.colX.size()) - 1, rows = static_cast<int>(t.rowY.size()) - 1;
            if (cols < 2 || rows < 2) continue;
            int headerRow = -1;
            Col c;
            for (int r = 0; r < std::min(rows, 3) && headerRow < 0; ++r) {
                Col k;
                for (int col = 0; col < cols; ++col) {
                    const std::wstring h = lower(trim(t.cells[static_cast<size_t>(r * cols + col)].text));
                    auto is = [&](std::initializer_list<const wchar_t*> w) { for (const wchar_t* x : w) if (h.find(x) != std::wstring::npos) return true; return false; };
                    if (k.desc < 0 && is({L"description", L"item", L"article", L"service", L"product", L"particulars", L"bezeichnung", L"beschreibung", L"artikel",
                                         L"leistung", L"position", L"d\u00E9signation", L"libell\u00E9", L"prestation"})) k.desc = col;
                    else if (k.price < 0 && is({L"unit price", L"price", L"rate", L"einzelpreis", L"e-preis", L"preis", L"prix", L"p.u.", L"stundensatz"})) k.price = col;
                    else if (k.qty < 0 && is({L"qty", L"quantity", L"menge", L"anzahl", L"qt\u00E9", L"quantit\u00E9", L"hours", L"stunden", L"std", L"units"})) k.qty = col;
                    else if (k.unit < 0 && is({L"unit", L"einheit", L"unit\u00E9", L"uom"})) k.unit = col;
                    else if (k.vat < 0 && is({L"vat", L"tax", L"mwst", L"ust", L"tva"}) && !is({L"incl", L"total"})) k.vat = col;
                    else if (is({L"amount", L"total", L"line total", L"betrag", L"gesamt", L"summe", L"montant", L"net"})) k.amount = col;
                }
                if (k.desc >= 0 && k.amount >= 0) { headerRow = r; c = k; }
            }
            if (headerRow < 0) continue;
            for (int r = headerRow + 1; r < rows; ++r) {
                auto cell = [&](int col) { return col < 0 ? std::wstring() : trim(t.cells[static_cast<size_t>(r * cols + col)].text); };
                const std::wstring desc = cell(c.desc);
                const std::wstring dl = lower(desc);
                if (labelEnd(dl, {L"total", L"subtotal", L"summe", L"zwischensumme", L"gesamt", L"vat", L"mwst", L"net", L"netto"}) == 0) break;
                double amount;
                std::wstring at = cell(c.amount);
                TextLine probe{at, lower(at), {{at, 0, 1}}, 0, 1, 0, 0, 10, 0};
                const auto am = amountsOn(probe);
                if (am.empty() || desc.empty()) continue;
                amount = am.back().first;
                Line l;
                l.name = desc;
                std::replace(l.name.begin(), l.name.end(), L'\n', L' ');
                double q;
                const std::wstring qs = cell(c.qty);
                std::wstring qnum, qunit;
                for (wchar_t ch : qs) { if (std::iswdigit(ch) || ch == L'.' || ch == L',') { if (qunit.empty()) qnum += ch; } else if (alpha(ch) || ch == L'\u00B2') qunit += ch; }
                l.quantity = !qnum.empty() && moneyIn(qnum, q) ? q : 1;
                const std::wstring ps = cell(c.price);
                std::wstring punit;   // columns set close together come as one: "Stk 850,00" (unit and price)
                for (wchar_t ch : ps) { if (alpha(ch) || ch == L'.' || ch == L'\u00B2') punit += ch; else break; }
                l.unit = unitFrom(c.unit >= 0 ? cell(c.unit) : !qunit.empty() ? qunit : punit);
                TextLine pprobe{ps, lower(ps), {{ps, 0, 1}}, 0, 1, 0, 0, 10, 0};
                const auto pa = amountsOn(pprobe);
                l.price = pa.empty() ? -1 : pa.back().first;
                l.net = amount;
                if (c.vat >= 0) {
                    const std::wstring vs = cell(c.vat);
                    std::wstring num;
                    for (wchar_t ch : vs) if (std::iswdigit(ch) || ch == L'.' || ch == L',') num += ch; else if (!num.empty()) break;
                    double r;
                    if (!num.empty() && moneyIn(num, r) && r <= 30) l.rate = r;
                }
                if (l.rate < 0) l.rate = rate;
                l.category = l.rate > 0 ? L"S" : category;
                inv.lines.push_back(l);
            }
            if (!inv.lines.empty()) break;
        }
    }
    // lines that do not add up to the net total are not trusted: one line for the whole amount instead
    double sum = 0;
    for (const Line& l : inv.lines) sum += l.net;
    if (!inv.lines.empty() && known(net) && !same(round2(sum), net, 0.011)) inv.lines.clear();
    if (inv.lines.empty() && known(net)) {
        Line l;
        l.name = inv.number.empty() ? L"As invoiced" : L"As invoiced (invoice " + inv.number + L")";
        l.quantity = 1;
        l.price = net;
        l.net = net;
        l.rate = rate < 0 ? 0 : rate;
        l.category = category;
        inv.lines.push_back(l);
    }
    if (exempt || reverse) {
        Tax t;
        t.category = category;
        t.rate = 0;
        t.reason = reverse ? L"Reverse charge" : exemptWhy.size() < 120 ? trim(exemptWhy) : L"Exempt from VAT";
        inv.taxes.push_back(t);
    }
    complete(inv);
    return inv;
}

// ---- the form ----

std::wstring toForm(const Invoice& inv) {
    std::wstring o;
    o += L"# E-invoice (Factur-X / ZUGFeRD 2, profile EN 16931). Check every value; lines starting with # are notes.\n";
    o += L"# Dates as YYYY-MM-DD, amounts with a point for decimals, countries as two letters (DE, FR, IN...).\n\n";
    auto f = [&](const wchar_t* label, const std::wstring& v) { o += std::wstring(label) + L": " + v + L"\n"; };
    f(L"Invoice number", inv.number);
    f(L"Invoice date", inv.date);
    f(L"Type code", inv.type.empty() ? L"380" : inv.type);
    f(L"Currency", inv.currency);
    f(L"Due date", inv.dueDate);
    f(L"Payment terms", inv.terms);
    f(L"Delivery date", inv.deliveryDate);
    f(L"Buyer reference", inv.buyerReference);
    f(L"Order number", inv.orderReference);
    o += L"\n";
    auto party = [&](const wchar_t* who, const Party& p) {
        const std::wstring w = who;
        f((w + L" name").c_str(), p.name);
        f((w + L" street").c_str(), p.street);
        f((w + L" postcode").c_str(), p.postcode);
        f((w + L" city").c_str(), p.city);
        f((w + L" country").c_str(), p.country);
        f((w + L" VAT ID").c_str(), p.vatId);
        if (w == L"Seller") {
            f(L"Seller tax number", p.taxNumber);
            f(L"Seller registration number", p.registration);
            f(L"Seller e-mail", p.email);
        }
        o += L"\n";
    };
    party(L"Seller", inv.seller);
    party(L"Buyer", inv.buyer);
    f(L"IBAN", inv.iban);
    f(L"BIC", inv.bic);
    f(L"Account holder", inv.accountName);
    o += L"\n# Lines: description | quantity | unit | net unit price | VAT % | VAT category (S standard, Z zero, E exempt, AE reverse charge)\n";
    for (const Line& l : inv.lines)
        o += L"Line: " + l.name + L" | " + quantityText(l.quantity) + L" | " + l.unit + L" | " + (l.price == -1 ? L"" : W(amountText(l.price, l.price == round2(l.price) ? 2 : 4))) +
             L" | " + (l.rate < 0 ? L"" : rateText(l.rate)) + L" | " + l.category + L"\n";
    if (inv.lines.empty()) o += L"Line:  | 1 | C62 |  |  | S\n";
    o += L"\n";
    f(L"Paid already", W(amountText(known(inv.prepaid) ? inv.prepaid : 0)));
    std::wstring reason;
    for (const Tax& t : inv.taxes) if (!t.reason.empty()) { reason = t.reason; break; }
    f(L"VAT exemption reason", reason);
    f(L"Note", inv.note);
    o += L"\n# Worked out from the lines: without VAT " + money(inv.taxBasis) + L", VAT " + money(inv.taxTotal) + L", total " + money(inv.grandTotal) +
         L", due " + money(inv.due) + L" " + inv.currency + L"\n";
    return o;
}

bool fromForm(const std::wstring& form, Invoice& inv, std::wstring& error) {
    Invoice out;
    out.syntax = "CII";
    out.profile = L"urn:cen.eu:en16931:2017";
    std::wstring reason;
    size_t p = 0;
    int row = 0;
    while (p <= form.size()) {
        size_t n = form.find(L'\n', p);
        if (n == std::wstring::npos) n = form.size();
        std::wstring line = form.substr(p, n - p);
        p = n + 1;
        ++row;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        const std::wstring t = trim(line);
        if (t.empty() || t[0] == L'#') { if (n == form.size()) break; continue; }
        const size_t colon = t.find(L':');
        if (colon == std::wstring::npos) { error = L"Line " + std::to_wstring(row) + L" has no \u201CLabel:\u201D: " + t; return false; }
        const std::wstring key = lower(trim(t.substr(0, colon))), v = trim(t.substr(colon + 1));
        auto date = [&](std::wstring& into) {
            if (v.empty()) { into.clear(); return true; }
            into = dateFrom(v);
            if (into.empty()) into = dateIn(v, false);
            if (into.empty()) { error = L"\u201C" + v + L"\u201D (" + trim(t.substr(0, colon)) + L") is not a date; write it as YYYY-MM-DD."; return false; }
            return true;
        };
        if (key == L"invoice number") out.number = v;
        else if (key == L"invoice date") { if (!date(out.date)) return false; }
        else if (key == L"type code") out.type = v.empty() ? L"380" : v;
        else if (key == L"currency") out.currency = upper(v);
        else if (key == L"due date") { if (!date(out.dueDate)) return false; }
        else if (key == L"payment terms") out.terms = v;
        else if (key == L"delivery date") { if (!date(out.deliveryDate)) return false; }
        else if (key == L"buyer reference") out.buyerReference = v;
        else if (key == L"order number") out.orderReference = v;
        else if (key == L"iban") out.iban = v;
        else if (key == L"bic") out.bic = upper(v);
        else if (key == L"account holder") out.accountName = v;
        else if (key == L"note") out.note = v;
        else if (key == L"vat exemption reason") reason = v;
        else if (key == L"paid already") {
            double a = 0;
            if (!v.empty() && !moneyIn(v, a)) { error = L"\u201C" + v + L"\u201D (Paid already) is not an amount."; return false; }
            out.prepaid = a;
        } else if (key.rfind(L"seller ", 0) == 0 || key.rfind(L"buyer ", 0) == 0) {
            Party& x = key[0] == L's' ? out.seller : out.buyer;
            const std::wstring what = key.substr(key.find(L' ') + 1);
            if (what == L"name") x.name = v;
            else if (what == L"street") x.street = v;
            else if (what == L"postcode") x.postcode = v;
            else if (what == L"city") x.city = v;
            else if (what == L"country") { x.country = upper(v); if (x.country.size() != 2) { const std::wstring cc = countryCode(lower(v)); if (!cc.empty()) x.country = cc; } }
            else if (what == L"vat id") x.vatId = upper(v);
            else if (what == L"tax number") x.taxNumber = v;
            else if (what == L"registration number") x.registration = v;
            else if (what == L"e-mail" || what == L"email") x.email = v;
            else { error = L"Line " + std::to_wstring(row) + L": \u201C" + trim(t.substr(0, colon)) + L"\u201D is not a field of the form."; return false; }
        } else if (key == L"line") {
            std::vector<std::wstring> f;
            size_t a = 0, b;
            while ((b = v.find(L'|', a)) != std::wstring::npos) { f.push_back(trim(v.substr(a, b - a))); a = b + 1; }
            f.push_back(trim(v.substr(a)));
            if (f.empty() || f[0].empty()) { if (f.size() <= 1 || std::all_of(f.begin() + 1, f.end(), [](const std::wstring& x) { return x.empty() || x == L"1" || x == L"C62" || x == L"S"; })) continue; }
            Line l;
            l.name = f[0];
            double x;
            if (f.size() > 1 && !f[1].empty()) { if (!moneyIn(f[1], x)) { error = L"Line \u201C" + l.name + L"\u201D: the quantity \u201C" + f[1] + L"\u201D is not a number."; return false; } l.quantity = x; }
            if (f.size() > 2) l.unit = unitFrom(f[2]);
            if (f.size() > 3 && !f[3].empty()) { if (!moneyIn(f[3], x)) { error = L"Line \u201C" + l.name + L"\u201D: the price \u201C" + f[3] + L"\u201D is not an amount."; return false; } l.price = x; }
            if (f.size() > 4 && !f[4].empty()) {
                std::wstring r = f[4];
                r.erase(std::remove(r.begin(), r.end(), L'%'), r.end());
                if (!moneyIn(trim(r), x) || x < 0 || x > 100) { error = L"Line \u201C" + l.name + L"\u201D: the VAT rate \u201C" + f[4] + L"\u201D is not a percentage."; return false; }
                l.rate = x;
            }
            l.category = f.size() > 5 && !f[5].empty() ? upper(f[5]) : (l.rate > 0 ? L"S" : L"Z");
            if (l.price == -1) { error = L"Line \u201C" + l.name + L"\u201D has no net unit price."; return false; }
            out.lines.push_back(l);
        } else { error = L"Line " + std::to_wstring(row) + L": \u201C" + trim(t.substr(0, colon)) + L"\u201D is not a field of the form."; return false; }
        if (n == form.size()) break;
    }
    for (const Line& l : out.lines)
        if (l.category != L"S" && l.category != L"Z" && !reason.empty()) { Tax t; t.category = l.category; t.rate = l.rate < 0 ? 0 : l.rate; t.reason = reason; out.taxes.push_back(t); }
    complete(out);
    inv = out;
    return true;
}

// ---- writing CII ----

namespace {

std::string esc(const std::wstring& t) { return xmlread::escape(U(t)); }

void el(std::string& o, int depth, const char* tag, const std::wstring& v) {
    if (v.empty()) return;
    o += std::string(static_cast<size_t>(depth) * 2, ' ') + "<" + tag + ">" + esc(v) + "</" + tag + ">\n";
}

void elRaw(std::string& o, int depth, const std::string& tag, const std::string& attrs, const std::string& v) {
    const size_t sp = tag.find(' ');
    const std::string name = sp == std::string::npos ? tag : tag.substr(0, sp);
    o += std::string(static_cast<size_t>(depth) * 2, ' ') + "<" + tag + attrs + ">" + v + "</" + name + ">\n";
}

void open(std::string& o, int depth, const char* tag) { o += std::string(static_cast<size_t>(depth) * 2, ' ') + "<" + tag + ">\n"; }
void close(std::string& o, int depth, const char* tag) { o += std::string(static_cast<size_t>(depth) * 2, ' ') + "</" + tag + ">\n"; }

void dateEl(std::string& o, int depth, const char* tag, const std::wstring& iso) {
    if (iso.empty()) return;
    open(o, depth, tag);
    elRaw(o, depth + 1, "udt:DateTimeString", " format=\"102\"", date102(iso));
    close(o, depth, tag);
}

void partyXml(std::string& o, int depth, const char* tag, const Party& p, bool seller) {
    open(o, depth, tag);
    el(o, depth + 1, "ram:Name", p.name);
    if (seller && !p.registration.empty()) {
        open(o, depth + 1, "ram:SpecifiedLegalOrganization");
        el(o, depth + 2, "ram:ID", p.registration);
        close(o, depth + 1, "ram:SpecifiedLegalOrganization");
    }
    if (!p.street.empty() || !p.postcode.empty() || !p.city.empty() || !p.country.empty()) {
        open(o, depth + 1, "ram:PostalTradeAddress");
        el(o, depth + 2, "ram:PostcodeCode", p.postcode);
        el(o, depth + 2, "ram:LineOne", p.street);
        el(o, depth + 2, "ram:CityName", p.city);
        el(o, depth + 2, "ram:CountryID", p.country);
        close(o, depth + 1, "ram:PostalTradeAddress");
    }
    if (!p.email.empty()) {
        open(o, depth + 1, "ram:URIUniversalCommunication");
        elRaw(o, depth + 2, "ram:URIID", " schemeID=\"EM\"", esc(p.email));
        close(o, depth + 1, "ram:URIUniversalCommunication");
    }
    if (!p.vatId.empty()) {
        open(o, depth + 1, "ram:SpecifiedTaxRegistration");
        elRaw(o, depth + 2, "ram:ID", " schemeID=\"VA\"", esc(p.vatId));
        close(o, depth + 1, "ram:SpecifiedTaxRegistration");
    }
    if (seller && !p.taxNumber.empty()) {
        open(o, depth + 1, "ram:SpecifiedTaxRegistration");
        elRaw(o, depth + 2, "ram:ID", " schemeID=\"FC\"", esc(p.taxNumber));
        close(o, depth + 1, "ram:SpecifiedTaxRegistration");
    }
    close(o, depth, tag);
}

std::string rateXml(double r) { return amountText(r, 2); }

}  // namespace

std::string toXml(const Invoice& src) {
    Invoice inv = src;
    if (inv.profile.empty()) inv.profile = L"urn:cen.eu:en16931:2017";
    std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    o += "<rsm:CrossIndustryInvoice xmlns:rsm=\"urn:un:unece:uncefact:data:standard:CrossIndustryInvoice:100\""
         " xmlns:qdt=\"urn:un:unece:uncefact:data:standard:QualifiedDataType:100\""
         " xmlns:ram=\"urn:un:unece:uncefact:data:standard:ReusableAggregateBusinessInformationEntity:100\""
         " xmlns:udt=\"urn:un:unece:uncefact:data:standard:UnqualifiedDataType:100\">\n";
    open(o, 1, "rsm:ExchangedDocumentContext");
    open(o, 2, "ram:GuidelineSpecifiedDocumentContextParameter");
    el(o, 3, "ram:ID", inv.profile);
    close(o, 2, "ram:GuidelineSpecifiedDocumentContextParameter");
    close(o, 1, "rsm:ExchangedDocumentContext");
    open(o, 1, "rsm:ExchangedDocument");
    el(o, 2, "ram:ID", inv.number);
    el(o, 2, "ram:TypeCode", inv.type.empty() ? L"380" : inv.type);
    dateEl(o, 2, "ram:IssueDateTime", inv.date);
    if (!inv.note.empty()) {
        open(o, 2, "ram:IncludedNote");
        el(o, 3, "ram:Content", inv.note);
        close(o, 2, "ram:IncludedNote");
    }
    close(o, 1, "rsm:ExchangedDocument");
    open(o, 1, "rsm:SupplyChainTradeTransaction");
    for (size_t i = 0; i < inv.lines.size(); ++i) {
        const Line& l = inv.lines[i];
        open(o, 2, "ram:IncludedSupplyChainTradeLineItem");
        open(o, 3, "ram:AssociatedDocumentLineDocument");
        el(o, 4, "ram:LineID", l.id.empty() ? std::to_wstring(i + 1) : l.id);
        close(o, 3, "ram:AssociatedDocumentLineDocument");
        open(o, 3, "ram:SpecifiedTradeProduct");
        el(o, 4, "ram:Name", l.name);
        close(o, 3, "ram:SpecifiedTradeProduct");
        open(o, 3, "ram:SpecifiedLineTradeAgreement");
        open(o, 4, "ram:NetPriceProductTradePrice");
        elRaw(o, 5, "ram:ChargeAmount", "", amountText(l.price, std::fabs(l.price * 100 - std::round(l.price * 100)) > 1e-6 ? 4 : 2));
        close(o, 4, "ram:NetPriceProductTradePrice");
        close(o, 3, "ram:SpecifiedLineTradeAgreement");
        open(o, 3, "ram:SpecifiedLineTradeDelivery");
        elRaw(o, 4, "ram:BilledQuantity", " unitCode=\"" + esc(l.unit) + "\"", amountText(l.quantity, 4));
        close(o, 3, "ram:SpecifiedLineTradeDelivery");
        open(o, 3, "ram:SpecifiedLineTradeSettlement");
        open(o, 4, "ram:ApplicableTradeTax");
        elRaw(o, 5, "ram:TypeCode", "", "VAT");
        el(o, 5, "ram:CategoryCode", l.category);
        if (l.category != L"O") elRaw(o, 5, "ram:RateApplicablePercent", "", rateXml(l.rate < 0 ? 0 : l.rate));
        close(o, 4, "ram:ApplicableTradeTax");
        open(o, 4, "ram:SpecifiedTradeSettlementLineMonetarySummation");
        elRaw(o, 5, "ram:LineTotalAmount", "", amountText(l.net));
        close(o, 4, "ram:SpecifiedTradeSettlementLineMonetarySummation");
        close(o, 3, "ram:SpecifiedLineTradeSettlement");
        close(o, 2, "ram:IncludedSupplyChainTradeLineItem");
    }
    open(o, 2, "ram:ApplicableHeaderTradeAgreement");
    el(o, 3, "ram:BuyerReference", inv.buyerReference);
    partyXml(o, 3, "ram:SellerTradeParty", inv.seller, true);
    partyXml(o, 3, "ram:BuyerTradeParty", inv.buyer, false);
    if (!inv.orderReference.empty()) {
        open(o, 3, "ram:BuyerOrderReferencedDocument");
        el(o, 4, "ram:IssuerAssignedID", inv.orderReference);
        close(o, 3, "ram:BuyerOrderReferencedDocument");
    }
    close(o, 2, "ram:ApplicableHeaderTradeAgreement");
    open(o, 2, "ram:ApplicableHeaderTradeDelivery");
    if (!inv.deliveryDate.empty()) {
        open(o, 3, "ram:ActualDeliverySupplyChainEvent");
        dateEl(o, 4, "ram:OccurrenceDateTime", inv.deliveryDate);
        close(o, 3, "ram:ActualDeliverySupplyChainEvent");
    }
    close(o, 2, "ram:ApplicableHeaderTradeDelivery");
    open(o, 2, "ram:ApplicableHeaderTradeSettlement");
    el(o, 3, "ram:InvoiceCurrencyCode", inv.currency);
    if (!inv.iban.empty()) {
        open(o, 3, "ram:SpecifiedTradeSettlementPaymentMeans");
        el(o, 4, "ram:TypeCode", inv.means.empty() ? (sepa(inv.iban) ? L"58" : L"30") : inv.means);
        open(o, 4, "ram:PayeePartyCreditorFinancialAccount");
        el(o, 5, "ram:IBANID", inv.iban);
        el(o, 5, "ram:AccountName", inv.accountName);
        close(o, 4, "ram:PayeePartyCreditorFinancialAccount");
        if (!inv.bic.empty()) {
            open(o, 4, "ram:PayeeSpecifiedCreditorFinancialInstitution");
            el(o, 5, "ram:BICID", inv.bic);
            close(o, 4, "ram:PayeeSpecifiedCreditorFinancialInstitution");
        }
        close(o, 3, "ram:SpecifiedTradeSettlementPaymentMeans");
    }
    for (const Tax& t : inv.taxes) {
        open(o, 3, "ram:ApplicableTradeTax");
        elRaw(o, 4, "ram:CalculatedAmount", "", amountText(t.amount));
        elRaw(o, 4, "ram:TypeCode", "", "VAT");
        if (t.category != L"S" && t.category != L"Z" && t.category != L"L" && t.category != L"M") el(o, 4, "ram:ExemptionReason", t.reason);
        elRaw(o, 4, "ram:BasisAmount", "", amountText(t.basis));
        el(o, 4, "ram:CategoryCode", t.category);
        if (t.category != L"O") elRaw(o, 4, "ram:RateApplicablePercent", "", rateXml(t.rate));
        close(o, 3, "ram:ApplicableTradeTax");
    }
    if (!inv.terms.empty() || !inv.dueDate.empty()) {
        open(o, 3, "ram:SpecifiedTradePaymentTerms");
        el(o, 4, "ram:Description", inv.terms);
        dateEl(o, 4, "ram:DueDateDateTime", inv.dueDate);
        close(o, 3, "ram:SpecifiedTradePaymentTerms");
    }
    open(o, 3, "ram:SpecifiedTradeSettlementHeaderMonetarySummation");
    elRaw(o, 4, "ram:LineTotalAmount", "", amountText(known(inv.lineTotal) ? inv.lineTotal : 0));
    elRaw(o, 4, "ram:ChargeTotalAmount", "", amountText(known(inv.charges) ? inv.charges : 0));
    elRaw(o, 4, "ram:AllowanceTotalAmount", "", amountText(known(inv.allowances) ? inv.allowances : 0));
    elRaw(o, 4, "ram:TaxBasisTotalAmount", "", amountText(known(inv.taxBasis) ? inv.taxBasis : 0));
    elRaw(o, 4, "ram:TaxTotalAmount", " currencyID=\"" + esc(inv.currency) + "\"", amountText(known(inv.taxTotal) ? inv.taxTotal : 0));
    elRaw(o, 4, "ram:GrandTotalAmount", "", amountText(known(inv.grandTotal) ? inv.grandTotal : 0));
    elRaw(o, 4, "ram:TotalPrepaidAmount", "", amountText(known(inv.prepaid) ? inv.prepaid : 0));
    elRaw(o, 4, "ram:DuePayableAmount", "", amountText(known(inv.due) ? inv.due : 0));
    close(o, 3, "ram:SpecifiedTradeSettlementHeaderMonetarySummation");
    close(o, 2, "ram:ApplicableHeaderTradeSettlement");
    close(o, 1, "rsm:SupplyChainTradeTransaction");
    o += "</rsm:CrossIndustryInvoice>\n";
    return o;
}

bool make(Document& src, const Invoice& invIn, std::vector<unsigned char>& out, std::wstring& error) {
    Invoice inv = invIn;
    complete(inv);
    pdfa::Embed e;
    e.name = L"factur-x.xml";
    e.data = toXml(inv);
    e.mime = "text/xml";
    e.relationship = "Alternative";
    e.description = L"Factur-X/ZUGFeRD invoice";
    e.xmp =
        "<rdf:Description rdf:about=\"\" xmlns:fx=\"urn:factur-x:pdfa:CrossIndustryDocument:invoice:1p0#\">\n"
        "<fx:DocumentType>INVOICE</fx:DocumentType>\n<fx:DocumentFileName>factur-x.xml</fx:DocumentFileName>\n"
        "<fx:Version>1.0</fx:Version>\n<fx:ConformanceLevel>EN 16931</fx:ConformanceLevel>\n</rdf:Description>\n"
        "<rdf:Description rdf:about=\"\" xmlns:pdfaExtension=\"http://www.aiim.org/pdfa/ns/extension/\""
        " xmlns:pdfaSchema=\"http://www.aiim.org/pdfa/ns/schema#\" xmlns:pdfaProperty=\"http://www.aiim.org/pdfa/ns/property#\">\n"
        "<pdfaExtension:schemas><rdf:Bag><rdf:li rdf:parseType=\"Resource\">\n"
        "<pdfaSchema:schema>Factur-X PDFA Extension Schema</pdfaSchema:schema>\n"
        "<pdfaSchema:namespaceURI>urn:factur-x:pdfa:CrossIndustryDocument:invoice:1p0#</pdfaSchema:namespaceURI>\n"
        "<pdfaSchema:prefix>fx</pdfaSchema:prefix>\n<pdfaSchema:property><rdf:Seq>\n"
        "<rdf:li rdf:parseType=\"Resource\"><pdfaProperty:name>DocumentFileName</pdfaProperty:name><pdfaProperty:valueType>Text</pdfaProperty:valueType>"
        "<pdfaProperty:category>external</pdfaProperty:category><pdfaProperty:description>The name of the embedded XML invoice file</pdfaProperty:description></rdf:li>\n"
        "<rdf:li rdf:parseType=\"Resource\"><pdfaProperty:name>DocumentType</pdfaProperty:name><pdfaProperty:valueType>Text</pdfaProperty:valueType>"
        "<pdfaProperty:category>external</pdfaProperty:category><pdfaProperty:description>INVOICE</pdfaProperty:description></rdf:li>\n"
        "<rdf:li rdf:parseType=\"Resource\"><pdfaProperty:name>Version</pdfaProperty:name><pdfaProperty:valueType>Text</pdfaProperty:valueType>"
        "<pdfaProperty:category>external</pdfaProperty:category><pdfaProperty:description>The version of the Factur-X XML schema</pdfaProperty:description></rdf:li>\n"
        "<rdf:li rdf:parseType=\"Resource\"><pdfaProperty:name>ConformanceLevel</pdfaProperty:name><pdfaProperty:valueType>Text</pdfaProperty:valueType>"
        "<pdfaProperty:category>external</pdfaProperty:category><pdfaProperty:description>The conformance level of the embedded Factur-X data</pdfaProperty:description></rdf:li>\n"
        "</rdf:Seq></pdfaSchema:property>\n</rdf:li></rdf:Bag></pdfaExtension:schemas>\n</rdf:Description>\n";
    if (e.data.empty()) { error = L"The invoice could not be written."; return false; }
    pdfa::Result r;
    return pdfa::convert(src, false, out, r, error, &e);
}

namespace {

std::wstring checkText(const std::vector<Finding>& f) {
    std::wstring err, warn, ok;
    for (const Finding& x : f) {
        std::wstring line = L"  \u2022 " + x.message + L" (" + W(x.rule) + L")\n";
        (x.level == Level::Error ? err : x.level == Level::Warning ? warn : ok) += line;
    }
    std::wstring t;
    if (!err.empty()) t += L"Problems (the invoice is not valid until these are put right):\n" + err + L"\n";
    if (!warn.empty()) t += L"Warnings:\n" + warn + L"\n";
    if (!ok.empty()) t += L"Checked and correct:\n" + ok;
    return t;
}

std::wstring count(int n, const wchar_t* one, const wchar_t* many) { return std::to_wstring(n) + L" " + (n == 1 ? one : many); }

}  // namespace

Shown show(Document& d) {
    Shown s;
    Found found;
    if (!find(d, found)) {
        s.headline = L"This PDF has no e-invoice inside. If it is an invoice, Make an e-invoice turns it into a Factur-X / ZUGFeRD one.";
        return s;
    }
    s.present = true;
    s.fileName = found.fileName;
    s.xml = found.xml;
    Invoice inv;
    std::wstring err;
    std::vector<Finding> f;
    if (parse(found.xml, inv, err)) {
        s.readable = true;
        f = check(inv, &found);
    } else f.push_back({Level::Error, "XML", err});
    s.errors = errors(f);
    s.warnings = warnings(f);
    const std::wstring what = s.readable ? L"an e-invoice: " + profileName(inv.profile) : L"an e-invoice file (" + found.fileName + L") that cannot be read";
    s.headline = L"This PDF carries " + what + L". " +
                 (s.errors ? L"The check found " + count(s.errors, L"problem", L"problems") + (s.warnings ? L" and " + count(s.warnings, L"warning", L"warnings") : L"") + L"."
                  : s.warnings ? L"The check found no problems, and " + count(s.warnings, L"warning", L"warnings") + L"."
                               : L"The check found no problems.");
    s.text = (s.readable ? describe(inv) + L"\n" : L"") + checkText(f);
    return s;
}

bool reportPdf(Document& d, std::vector<unsigned char>& pdf) {
    Found found;
    if (!find(d, found)) return false;
    Invoice inv;
    std::wstring err;
    std::vector<Finding> f;
    if (parse(found.xml, inv, err)) f = check(inv, &found);
    else f.push_back({Level::Error, "XML", err});
    return textpdf::build(report(inv, f, d.title()), true, pdf).ok;
}

std::wstring draft(Document& d) { return toForm(guess(d)); }

std::wstring formProblems(const std::wstring& form) {
    Invoice inv;
    std::wstring err;
    if (!fromForm(form, inv, err)) return err;
    std::wstring t;
    for (const Finding& x : check(inv, nullptr))
        if (x.level == Level::Error) t += L"\u2022 " + x.message + L"\n";
    return t;
}

bool makeFromForm(Document& d, const std::wstring& form, std::vector<unsigned char>& pdf, std::wstring& error) {
    Invoice inv;
    if (!fromForm(form, inv, error)) return false;
    const std::wstring p = formProblems(form);
    if (!p.empty()) { error = p; return false; }
    return make(d, inv, pdf, error);
}

}  // namespace einvoice
