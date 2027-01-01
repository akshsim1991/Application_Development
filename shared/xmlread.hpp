#pragma once
// A small XML reader for the files the app reads (e-invoices, XMP metadata): elements, attributes, text and CDATA.
// No DTD is read and no entity but the five predefined ones and character references is expanded, so a file cannot
// make it fetch or grow anything.
#include <memory>
#include <string>
#include <vector>

namespace xmlread {

struct Node {
    std::string name;     // local name, without its prefix
    std::string prefix;   // "rsm" in <rsm:CrossIndustryInvoice>
    std::vector<std::pair<std::string, std::string>> attrs;   // as written (qualified names), values decoded
    std::string text;     // the text directly inside it (UTF-8), CDATA included
    std::vector<std::unique_ptr<Node>> children;

    const Node* child(const std::string& local) const;                 // the first child of that name
    std::vector<const Node*> all(const std::string& local) const;      // every child of that name
    // A path of local names: "SellerTradeParty/PostalTradeAddress/CityName"; nullptr when a step is missing.
    const Node* at(const std::string& path) const;
    std::string textAt(const std::string& path) const;                 // trimmed; empty when missing
    std::string attr(const std::string& localName) const;              // by local name ("schemeID")
    std::string trimmed() const;
};

// nullptr when the bytes are not well-formed XML (the reason in `error`). Limited to 16 MB and 256 levels.
std::unique_ptr<Node> parse(const std::string& xml, std::string& error);

// Text for an XML document: & < > " ' escaped.
std::string escape(const std::string& utf8);

} // namespace xmlread
