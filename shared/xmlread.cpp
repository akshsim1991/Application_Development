#include "xmlread.hpp"
#include <cstdlib>
#include <cctype>
#include <cstring>

namespace xmlread {
namespace {

void appendUtf8(std::string& s, unsigned long c) {
    if (c < 0x80) s += static_cast<char>(c);
    else if (c < 0x800) { s += static_cast<char>(0xC0 | (c >> 6)); s += static_cast<char>(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { s += static_cast<char>(0xE0 | (c >> 12)); s += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); s += static_cast<char>(0x80 | (c & 0x3F)); }
    else { s += static_cast<char>(0xF0 | (c >> 18)); s += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); s += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); s += static_cast<char>(0x80 | (c & 0x3F)); }
}

// Text with its references decoded; false on an unknown entity.
bool decode(const std::string& in, size_t a, size_t b, std::string& out) {
    for (size_t i = a; i < b; ++i) {
        if (in[i] != '&') { out += in[i]; continue; }
        const size_t semi = in.find(';', i);
        if (semi == std::string::npos || semi >= b || semi - i > 12) return false;
        const std::string e = in.substr(i + 1, semi - i - 1);
        if (e == "amp") out += '&';
        else if (e == "lt") out += '<';
        else if (e == "gt") out += '>';
        else if (e == "quot") out += '"';
        else if (e == "apos") out += '\'';
        else if (e.size() > 1 && e[0] == '#') {
            const unsigned long c = e[1] == 'x' || e[1] == 'X' ? std::strtoul(e.c_str() + 2, nullptr, 16) : std::strtoul(e.c_str() + 1, nullptr, 10);
            if (c == 0 || c > 0x10FFFF) return false;
            appendUtf8(out, c);
        } else return false;
        i = semi;
    }
    return true;
}

bool nameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == ':' || c == '_' || c == '-' || c == '.' || (static_cast<unsigned char>(c) >= 0x80); }

struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string error;
    explicit Parser(const std::string& x) : s(x) {}

    bool fail(const char* why) { error = std::string(why) + " (at byte " + std::to_string(i) + ")"; return false; }
    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i; }
    bool starts(const char* t) const { return s.compare(i, std::strlen(t), t) == 0; }

    // Comments, processing instructions and a DOCTYPE (skipped: its entities are not read).
    bool misc() {
        for (;;) {
            ws();
            if (starts("<!--")) { const size_t e = s.find("-->", i + 4); if (e == std::string::npos) return fail("a comment is not closed"); i = e + 3; }
            else if (starts("<?")) { const size_t e = s.find("?>", i + 2); if (e == std::string::npos) return fail("a processing instruction is not closed"); i = e + 2; }
            else if (starts("<!DOCTYPE")) {
                int depth = 0;
                for (; i < s.size(); ++i) { if (s[i] == '[') ++depth; else if (s[i] == ']') --depth; else if (s[i] == '>' && depth <= 0) break; }
                if (i >= s.size()) return fail("a DOCTYPE is not closed");
                ++i;
            } else return true;
        }
    }

    bool name(std::string& out) {
        const size_t a = i;
        while (i < s.size() && nameChar(s[i])) ++i;
        if (i == a) return fail("a name was expected");
        out = s.substr(a, i - a);
        return true;
    }

    bool element(Node& n, int depth) {
        if (depth > 256) return fail("the elements are nested too deeply");
        if (i >= s.size() || s[i] != '<') return fail("an element was expected");
        ++i;
        std::string q;
        if (!name(q)) return false;
        const size_t colon = q.find(':');
        n.prefix = colon == std::string::npos ? "" : q.substr(0, colon);
        n.name = colon == std::string::npos ? q : q.substr(colon + 1);
        for (;;) {
            ws();
            if (i >= s.size()) return fail("an element is not closed");
            if (s[i] == '/') { if (i + 1 >= s.size() || s[i + 1] != '>') return fail("'>' was expected"); i += 2; return true; }
            if (s[i] == '>') { ++i; break; }
            std::string an;
            if (!name(an)) return false;
            ws();
            if (i >= s.size() || s[i] != '=') return fail("'=' was expected");
            ++i; ws();
            if (i >= s.size() || (s[i] != '"' && s[i] != '\'')) return fail("a quoted value was expected");
            const char quote = s[i++];
            const size_t e = s.find(quote, i);
            if (e == std::string::npos) return fail("a value is not closed");
            std::string v;
            if (!decode(s, i, e, v)) return fail("an unknown entity");
            n.attrs.push_back({an, v});
            i = e + 1;
        }
        // content
        for (;;) {
            if (i >= s.size()) return fail("an element is not closed");
            if (starts("</")) {
                i += 2;
                std::string end;
                if (!name(end)) return false;
                if (end != q) return fail("the closing tag does not match");
                ws();
                if (i >= s.size() || s[i] != '>') return fail("'>' was expected");
                ++i;
                return true;
            }
            if (starts("<!--")) { const size_t e = s.find("-->", i + 4); if (e == std::string::npos) return fail("a comment is not closed"); i = e + 3; continue; }
            if (starts("<![CDATA[")) { const size_t e = s.find("]]>", i + 9); if (e == std::string::npos) return fail("a CDATA section is not closed"); n.text.append(s, i + 9, e - i - 9); i = e + 3; continue; }
            if (starts("<?")) { const size_t e = s.find("?>", i + 2); if (e == std::string::npos) return fail("a processing instruction is not closed"); i = e + 2; continue; }
            if (s[i] == '<') {
                auto c = std::make_unique<Node>();
                if (!element(*c, depth + 1)) return false;
                n.children.push_back(std::move(c));
                continue;
            }
            const size_t e = s.find('<', i);
            if (e == std::string::npos) return fail("an element is not closed");
            if (!decode(s, i, e, n.text)) return fail("an unknown entity");
            i = e;
        }
    }
};

} // namespace

const Node* Node::child(const std::string& local) const {
    for (const auto& c : children) if (c->name == local) return c.get();
    return nullptr;
}

std::vector<const Node*> Node::all(const std::string& local) const {
    std::vector<const Node*> out;
    for (const auto& c : children) if (c->name == local) out.push_back(c.get());
    return out;
}

const Node* Node::at(const std::string& path) const {
    const Node* n = this;
    size_t a = 0;
    while (n && a <= path.size()) {
        const size_t b = path.find('/', a);
        n = n->child(path.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return n;
}

std::string Node::trimmed() const {
    size_t a = 0, b = text.size();
    while (a < b && std::strchr(" \t\r\n", text[a])) ++a;
    while (b > a && std::strchr(" \t\r\n", text[b - 1])) --b;
    return text.substr(a, b - a);
}

std::string Node::textAt(const std::string& path) const {
    const Node* n = at(path);
    return n ? n->trimmed() : std::string();
}

std::string Node::attr(const std::string& localName) const {
    for (const auto& kv : attrs) {
        const size_t c = kv.first.find(':');
        if ((c == std::string::npos ? kv.first : kv.first.substr(c + 1)) == localName) return kv.second;
    }
    return {};
}

std::unique_ptr<Node> parse(const std::string& xml, std::string& error) {
    if (xml.size() > 16u * 1024 * 1024) { error = "the file is too large"; return nullptr; }
    Parser p(xml);
    if (xml.compare(0, 3, "\xEF\xBB\xBF") == 0) p.i = 3;   // a UTF-8 byte order mark
    auto root = std::make_unique<Node>();
    if (!p.misc() || !p.element(*root, 0) || !p.misc()) { error = p.error; return nullptr; }
    if (p.i < xml.size()) { error = "there is more after the document's end"; return nullptr; }
    return root;
}

std::string escape(const std::string& t) {
    std::string o;
    for (char c : t) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            case '\'': o += "&apos;"; break;
            default: o += c;
        }
    }
    return o;
}

} // namespace xmlread
