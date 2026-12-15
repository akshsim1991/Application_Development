// Type 3 fonts of filled outlines rebuilt as Type 1 fonts with an embedded CFF program (see type3font.hpp).
//
// The file is read with a small object reader of its own (PDFium has no way to read a font's dictionaries or a letter's
// drawing). Each letter's drawing is followed through its path operators, and the filled outlines are written as a Type 2
// charstring in 1/1000 of the text size, through the font's matrix: a letter is the same shape in the same place. The
// encoding (the codes and the letter names), the widths and the ToUnicode map are kept, so the text reads the same, and
// the codes in the pages stay as they are. A font is kept as it is when any letter draws anything but filled outlines
// (a picture, a stroke, a colour of its own), fills by the even-odd rule, or fills twice.
#include "type3font.hpp"
#include "flate.hpp"
#include "pdfedit.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>

namespace type3font {
namespace {

// FEATHER_TRACE_T3=1: why each Type 3 font was or was not rebuilt (to standard error)
bool traced() { static const bool on = std::getenv("FEATHER_TRACE_T3") != nullptr; return on; }
void trace(int font, const std::string& what) { if (traced()) std::fprintf(stderr, "type3 %d: %s\n", font, what.c_str()); }

// ---- reading PDF objects ----

struct Obj {
    enum Type { Null, Bool, Num, Str, Name, Arr, Dict, Ref, Op } type = Null;
    double num = 0;
    bool isInt = false;
    std::string s;                    // a string's bytes, a name without its slash, an operator
    std::vector<Obj> items;           // an array's items, a dictionary's values
    std::vector<std::string> keys;    // a dictionary's keys
    int ref = 0, gen = 0;
    const Obj* get(const char* k) const {
        if (type != Dict) return nullptr;
        for (size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == k) return &items[i];
        return nullptr;
    }
};

bool isWs(unsigned char c) { return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32; }
bool isDelim(unsigned char c) {
    return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}
int hexVal(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// A PDF number ("12", "-.5", "+3.25"; no exponents in PDF), read by hand: strtod follows the user's number settings,
// where a decimal comma would end "0.5" at the point.
double number(const std::string& t) {
    size_t i = 0;
    bool neg = false;
    while (i < t.size() && (t[i] == '+' || t[i] == '-')) { if (t[i] == '-') neg = !neg; ++i; }
    double v = 0, scale = 0;
    for (; i < t.size(); ++i) {
        const char c = t[i];
        if (c == '.') { if (scale > 0) break; scale = 1; continue; }
        if (c < '0' || c > '9') break;
        if (scale > 0) { scale /= 10; v += (c - '0') * scale; }
        else v = v * 10 + (c - '0');
    }
    return neg ? -v : v;
}

class Lexer {
public:
    Lexer(const char* b, const char* e) : p_(b), e_(e) {}
    const char* pos() const { return p_; }
    void skip() {
        while (p_ < e_) {
            if (isWs(static_cast<unsigned char>(*p_))) ++p_;
            else if (*p_ == '%') { while (p_ < e_ && *p_ != '\n' && *p_ != '\r') ++p_; }
            else break;
        }
    }
    bool atEnd() { skip(); return p_ >= e_; }
    // One object. With `refs`, "N G R" is read as a reference. A bare word is an operator (or true, false, null).
    bool parse(Obj& o, bool refs, int depth = 0) {
        o = Obj{};
        skip();
        if (p_ >= e_ || depth > 64) return false;
        const unsigned char c = static_cast<unsigned char>(*p_);
        if (c == '/') {
            ++p_;
            o.type = Obj::Name;
            while (p_ < e_ && !isWs(static_cast<unsigned char>(*p_)) && !isDelim(static_cast<unsigned char>(*p_))) {
                if (*p_ == '#' && e_ - p_ > 2 && hexVal(static_cast<unsigned char>(p_[1])) >= 0 && hexVal(static_cast<unsigned char>(p_[2])) >= 0) {
                    o.s += static_cast<char>(hexVal(static_cast<unsigned char>(p_[1])) * 16 + hexVal(static_cast<unsigned char>(p_[2])));
                    p_ += 3;
                } else {
                    o.s += *p_++;
                }
            }
            return true;
        }
        if (c == '(') return literal(o);
        if (c == '<') {
            if (e_ - p_ > 1 && p_[1] == '<') return dict(o, refs, depth);
            ++p_;
            o.type = Obj::Str;
            int hi = -1;
            while (p_ < e_ && *p_ != '>') {
                const int v = hexVal(static_cast<unsigned char>(*p_++));
                if (v < 0) continue;
                if (hi < 0) hi = v; else { o.s += static_cast<char>(hi * 16 + v); hi = -1; }
            }
            if (hi >= 0) o.s += static_cast<char>(hi * 16);
            if (p_ < e_) ++p_;
            return true;
        }
        if (c == '[') {
            ++p_;
            o.type = Obj::Arr;
            for (;;) {
                skip();
                if (p_ >= e_) return false;
                if (*p_ == ']') { ++p_; return true; }
                Obj it;
                if (!parse(it, refs, depth + 1)) return false;
                o.items.push_back(std::move(it));
            }
        }
        if (c == ']' || c == '>' || c == ')' || c == '{' || c == '}') return false;
        if (c == '+' || c == '-' || c == '.' || (c >= '0' && c <= '9')) {
            const char* b = p_;
            while (p_ < e_ && (*p_ == '+' || *p_ == '-' || *p_ == '.' || (*p_ >= '0' && *p_ <= '9'))) ++p_;
            const std::string t(b, p_);
            o.type = Obj::Num;
            o.num = number(t);
            o.isInt = t.find('.') == std::string::npos;
            if (refs && o.isInt && o.num >= 0) {   // "N G R"?
                const char* save = p_;
                skip();
                const char* g = p_;
                while (p_ < e_ && *p_ >= '0' && *p_ <= '9') ++p_;
                if (p_ > g) {
                    const std::string gs(g, p_);
                    skip();
                    if (p_ < e_ && *p_ == 'R' && (p_ + 1 >= e_ || isWs(static_cast<unsigned char>(p_[1])) || isDelim(static_cast<unsigned char>(p_[1])))) {
                        ++p_;
                        o.type = Obj::Ref;
                        o.ref = static_cast<int>(o.num);
                        o.gen = std::atoi(gs.c_str());
                        return true;
                    }
                }
                p_ = save;
            }
            return true;
        }
        const char* b = p_;
        while (p_ < e_ && !isWs(static_cast<unsigned char>(*p_)) && !isDelim(static_cast<unsigned char>(*p_))) ++p_;
        if (p_ == b) return false;
        o.s.assign(b, p_);
        if (o.s == "true" || o.s == "false") { o.type = Obj::Bool; o.num = o.s == "true"; o.s.clear(); }
        else if (o.s == "null") { o.type = Obj::Null; o.s.clear(); }
        else o.type = Obj::Op;
        return true;
    }

private:
    bool literal(Obj& o) {
        ++p_;
        o.type = Obj::Str;
        int depth = 1;
        while (p_ < e_) {
            const char ch = *p_++;
            if (ch == '\\') {
                if (p_ >= e_) break;
                const char n = *p_++;
                switch (n) {
                    case 'n': o.s += '\n'; break;
                    case 'r': o.s += '\r'; break;
                    case 't': o.s += '\t'; break;
                    case 'b': o.s += '\b'; break;
                    case 'f': o.s += '\f'; break;
                    case '\r': if (p_ < e_ && *p_ == '\n') ++p_; break;
                    case '\n': break;
                    default:
                        if (n >= '0' && n <= '7') {
                            int v = n - '0';
                            for (int k = 0; k < 2 && p_ < e_ && *p_ >= '0' && *p_ <= '7'; ++k) v = v * 8 + (*p_++ - '0');
                            o.s += static_cast<char>(v);
                        } else {
                            o.s += n;
                        }
                }
            } else if (ch == '(') {
                ++depth;
                o.s += ch;
            } else if (ch == ')') {
                if (--depth == 0) return true;
                o.s += ch;
            } else {
                o.s += ch;
            }
        }
        return false;
    }
    bool dict(Obj& o, bool refs, int depth) {
        p_ += 2;
        o.type = Obj::Dict;
        for (;;) {
            skip();
            if (p_ >= e_) return false;
            if (e_ - p_ > 1 && p_[0] == '>' && p_[1] == '>') { p_ += 2; return true; }
            Obj k, v;
            if (!parse(k, false, depth + 1) || k.type != Obj::Name) return false;
            if (!parse(v, refs, depth + 1)) return false;
            o.keys.push_back(k.s);
            o.items.push_back(std::move(v));
        }
    }
    const char* p_;
    const char* e_;
};

class Pdf {
public:
    explicit Pdf(const std::string& s) : s_(s), f_(s) {}
    bool open() { return f_.parseXref(); }
    const pdfedit::File& file() const { return f_; }
    const std::string& bytes() const { return s_; }
    // The object `num`; for a stream, its raw data too. `gen` is its generation number.
    bool load(int num, Obj& o, std::string* data = nullptr, int* gen = nullptr, int depth = 0) const {
        auto it = f_.offsets.find(num);
        if (it == f_.offsets.end() || it->second >= s_.size() || depth > 4) return false;
        const char* end = s_.data() + s_.size();
        Lexer lx(s_.data() + it->second, end);
        Obj n1, n2, kw;
        if (!lx.parse(n1, false) || n1.type != Obj::Num || static_cast<int>(n1.num) != num) return false;
        if (!lx.parse(n2, false) || n2.type != Obj::Num) return false;
        if (!lx.parse(kw, false) || kw.type != Obj::Op || kw.s != "obj") return false;
        if (gen) *gen = static_cast<int>(n2.num);
        if (!lx.parse(o, true)) return false;
        if (!data) return true;
        lx.skip();
        const char* p = lx.pos();
        if (o.type != Obj::Dict || end - p < 6 || std::memcmp(p, "stream", 6) != 0) return false;
        p += 6;
        if (p < end && *p == '\r') ++p;
        if (p < end && *p == '\n') ++p;
        const size_t start = static_cast<size_t>(p - s_.data());
        long long len = -1;
        if (const Obj* L = o.get("Length")) {
            if (L->type == Obj::Num) len = static_cast<long long>(L->num);
            else if (L->type == Obj::Ref) { Obj lo; if (load(L->ref, lo, nullptr, nullptr, depth + 1) && lo.type == Obj::Num) len = static_cast<long long>(lo.num); }
        }
        auto endsRight = [&](long long n) {
            if (n < 0 || start + static_cast<size_t>(n) > s_.size()) return false;
            size_t q = start + static_cast<size_t>(n);
            while (q < s_.size() && isWs(static_cast<unsigned char>(s_[q]))) ++q;
            return s_.compare(q, 9, "endstream") == 0;
        };
        if (!endsRight(len)) {   // a wrong /Length: up to "endstream"
            const size_t es = s_.find("endstream", start);
            if (es == std::string::npos) return false;
            size_t e = es;
            if (e > start && s_[e - 1] == '\n') --e;
            if (e > start && s_[e - 1] == '\r') --e;
            len = static_cast<long long>(e - start);
        }
        data->assign(s_, start, static_cast<size_t>(len));
        return true;
    }
    Obj resolve(const Obj* o) const {
        if (!o) return Obj{};
        if (o->type != Obj::Ref) return *o;
        Obj r;
        if (!load(o->ref, r)) return Obj{};
        return r;
    }

private:
    const std::string& s_;
    pdfedit::File f_;
};

// A stream's data decoded: only FlateDecode (without a predictor), or no filter.
bool decoded(const Pdf& pdf, const Obj& dict, const std::string& raw, std::string& out) {
    const Obj filter = pdf.resolve(dict.get("Filter"));
    auto isFlate = [](const Obj& o) { return o.type == Obj::Name && (o.s == "FlateDecode" || o.s == "Fl"); };
    bool flate = false;
    if (filter.type == Obj::Name) { if (!isFlate(filter)) return false; flate = true; }
    else if (filter.type == Obj::Arr) { if (filter.items.size() > 1 || (filter.items.size() == 1 && !isFlate(filter.items[0]))) return false; flate = !filter.items.empty(); }
    else if (filter.type != Obj::Null) return false;
    Obj parms = pdf.resolve(dict.get("DecodeParms"));
    if (parms.type == Obj::Arr && parms.items.size() == 1) parms = pdf.resolve(&parms.items[0]);
    if (parms.type == Obj::Dict) {
        const Obj* pr = parms.get("Predictor");
        if (pr && pr->type == Obj::Num && pr->num > 1) return false;
    }
    if (!flate) { out = raw; return true; }
    std::vector<unsigned char> v;
    if (!flate::inflate(reinterpret_cast<const unsigned char*>(raw.data()), raw.size(), v, size_t(8) << 20)) return false;
    out.assign(v.begin(), v.end());
    return true;
}

// ---- writing PDF objects ----

// (by hand, not printf: a decimal comma in the user's number settings would make "0,5", which a PDF reads as two numbers)
std::string fmt(double v) {
    if (std::fabs(v) < 1e-9) return "0";
    if (std::fabs(v - std::round(v)) < 1e-9 && std::fabs(v) < 1e15) return std::to_string(static_cast<long long>(std::llround(v)));
    if (!(std::fabs(v) < 1e14)) return "0";   // nothing a font has; and no NaN in a PDF
    const long long t = std::llround(std::fabs(v) * 10000);
    std::string s = (v < 0 ? "-" : "") + std::to_string(t / 10000) + "." + std::to_string(10000 + t % 10000).substr(1);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::string nameText(const std::string& n) {
    std::string out = "/";
    for (unsigned char c : n) {
        if (c < 0x21 || c > 0x7E || c == '#' || isDelim(c)) {
            char b[4];
            std::snprintf(b, sizeof b, "#%02X", c);
            out += b;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

std::string write(const Obj& o) {
    switch (o.type) {
        case Obj::Null: return "null";
        case Obj::Bool: return o.num != 0 ? "true" : "false";
        case Obj::Num: return fmt(o.num);
        case Obj::Name: return nameText(o.s);
        case Obj::Ref: return std::to_string(o.ref) + " " + std::to_string(o.gen) + " R";
        case Obj::Op: return o.s;
        case Obj::Str: {
            std::string h = "<";
            char b[3];
            for (unsigned char c : o.s) { std::snprintf(b, sizeof b, "%02X", c); h += b; }
            return h + ">";
        }
        case Obj::Arr: {
            std::string a = "[";
            for (size_t i = 0; i < o.items.size(); ++i) a += (i ? " " : "") + write(o.items[i]);
            return a + "]";
        }
        case Obj::Dict: {
            std::string d = "<<";
            for (size_t i = 0; i < o.keys.size(); ++i) d += nameText(o.keys[i]) + " " + write(o.items[i]) + " ";
            return d + ">>";
        }
    }
    return "null";
}

// ---- a letter's drawing followed to its outlines ----

struct Pt { double x = 0, y = 0; };
struct Seg { char op; Pt p[3]; };   // 'M' move, 'L' line, 'C' curve

struct Glyph {
    std::vector<Seg> segs;   // in 1/1000 of the text size
    double width = 0;        // the same
};

// The outlines of a letter drawn by `content`, through the font matrix `fm`. False when the drawing is not just filled
// outlines (see the top of this file).
bool interpret(const std::string& content, const double fm[6], Glyph& g, std::string& why) {
    auto bad = [&](const std::string& w) { why = w; return false; };
    Lexer lx(content.data(), content.data() + content.size());
    std::vector<double> nums;
    int others = 0;   // operands that are not numbers
    std::array<double, 6> m{1, 0, 0, 1, 0, 0};
    std::vector<std::array<double, 6>> saved;
    std::vector<Seg> path;
    Pt cur, start;    // user space
    bool haveCur = false, closed = false, coloured = false;
    int fills = 0;
    auto T = [&](double x, double y) {
        const double gx = x * m[0] + y * m[2] + m[4], gy = x * m[1] + y * m[3] + m[5];
        return Pt{(gx * fm[0] + gy * fm[2] + fm[4]) * 1000, (gx * fm[1] + gy * fm[3] + fm[5]) * 1000};
    };
    auto moveTo = [&](double x, double y) {
        path.push_back({'M', {T(x, y), {}, {}}});
        cur = start = Pt{x, y};
        haveCur = true;
        closed = false;
    };
    auto ensureOpen = [&] {   // a segment right after a closed subpath starts a new one where that began
        if (!haveCur) return false;
        if (closed) moveTo(start.x, start.y);
        return true;
    };
    while (!lx.atEnd()) {
        Obj t;
        if (!lx.parse(t, false)) return bad("unreadable");
        if (t.type == Obj::Num) { nums.push_back(t.num); continue; }
        if (t.type != Obj::Op) { ++others; continue; }
        const std::string& op = t.s;
        auto n = [&](size_t k) { return nums.size() == k && others == 0; };
        if (op == "d0") {
            if (!n(2)) return bad("d0 operands");
            g.width = nums[0];
            coloured = true;
        } else if (op == "d1") {
            if (!n(6)) return bad("d1 operands");
            g.width = nums[0];
        } else if (op == "q") {
            saved.push_back(m);
        } else if (op == "Q") {
            if (saved.empty()) return bad("Q without q");
            m = saved.back();
            saved.pop_back();
        } else if (op == "cm") {
            if (!n(6)) return bad("cm operands");
            const double* a = nums.data();
            const std::array<double, 6> r{a[0] * m[0] + a[1] * m[2], a[0] * m[1] + a[1] * m[3], a[2] * m[0] + a[3] * m[2],
                                          a[2] * m[1] + a[3] * m[3], a[4] * m[0] + a[5] * m[2] + m[4], a[4] * m[1] + a[5] * m[3] + m[5]};
            m = r;
        } else if (op == "m") {
            if (!n(2)) return bad("m operands");
            moveTo(nums[0], nums[1]);
        } else if (op == "l") {
            if (!n(2) || !ensureOpen()) return bad("l");
            path.push_back({'L', {T(nums[0], nums[1]), {}, {}}});
            cur = Pt{nums[0], nums[1]};
        } else if (op == "c" || op == "v" || op == "y") {
            const bool full = op == "c";
            if (!n(full ? 6 : 4) || !ensureOpen()) return bad(op);
            Pt c1, c2, e;
            if (full) { c1 = {nums[0], nums[1]}; c2 = {nums[2], nums[3]}; e = {nums[4], nums[5]}; }
            else if (op == "v") { c1 = cur; c2 = {nums[0], nums[1]}; e = {nums[2], nums[3]}; }
            else { c1 = {nums[0], nums[1]}; c2 = {nums[2], nums[3]}; e = c2; }
            path.push_back({'C', {T(c1.x, c1.y), T(c2.x, c2.y), T(e.x, e.y)}});
            cur = e;
        } else if (op == "h") {
            if (haveCur) { closed = true; cur = start; }
        } else if (op == "re") {
            if (!n(4)) return bad("re operands");
            const double x = nums[0], y = nums[1], w = nums[2], h = nums[3];
            moveTo(x, y);
            path.push_back({'L', {T(x + w, y), {}, {}}});
            path.push_back({'L', {T(x + w, y + h), {}, {}}});
            path.push_back({'L', {T(x, y + h), {}, {}}});
            closed = true;
        } else if (op == "f" || op == "F") {
            ++fills;
            g.segs.insert(g.segs.end(), path.begin(), path.end());
            path.clear();
            haveCur = closed = false;
        } else if (op == "n") {
            path.clear();
            haveCur = closed = false;
        } else if (op == "w" || op == "J" || op == "j" || op == "M" || op == "d" || op == "ri" || op == "i" || op == "BMC" ||
                   op == "BDC" || op == "EMC" || op == "MP" || op == "DP") {
            // (line styles only matter to strokes; marked content draws nothing)
        } else if (op == "g" || op == "G" || op == "rg" || op == "RG" || op == "k" || op == "K" || op == "cs" || op == "CS" ||
                   op == "sc" || op == "scn" || op == "SC" || op == "SCN") {
            if (coloured) return bad("colour in a d0 glyph: " + op);   // a letter with colours of its own
        } else {
            return bad("operator " + op);   // strokes, even-odd fills, clips, pictures, text, shadings, states
        }
        nums.clear();
        others = 0;
    }
    if (fills > 1) return bad(std::to_string(fills) + " fills");
    g.width = g.width * fm[0] * 1000;
    return true;
}

// ---- the CFF font program ----

void csNum(std::string& o, double v) {
    const double r = std::round(v);
    if (std::fabs(v - r) < 1e-7 && std::fabs(r) <= 32767) {
        const int i = static_cast<int>(r);
        if (i >= -107 && i <= 107) { o += static_cast<char>(i + 139); return; }
        if (i >= 108 && i <= 1131) { const int k = i - 108; o += static_cast<char>((k >> 8) + 247); o += static_cast<char>(k & 0xFF); return; }
        if (i >= -1131 && i <= -108) { const int k = -i - 108; o += static_cast<char>((k >> 8) + 251); o += static_cast<char>(k & 0xFF); return; }
        o += static_cast<char>(28);
        o += static_cast<char>((i >> 8) & 0xFF);
        o += static_cast<char>(i & 0xFF);
        return;
    }
    const int32_t f = static_cast<int32_t>(std::lround(v * 65536.0));   // 16.16 fixed
    o += static_cast<char>(255);
    for (int k = 3; k >= 0; --k) o += static_cast<char>((static_cast<uint32_t>(f) >> (8 * k)) & 0xFF);
}

std::string charstring(const Glyph& g) {
    auto q = [](double v) { return std::round(v * 256) / 256; };   // (deltas of these are exact in 16.16)
    std::string o;
    double cx = 0, cy = 0;
    bool first = true;
    auto width = [&] { if (first) { csNum(o, q(g.width)); first = false; } };
    for (const Seg& s : g.segs) {
        if (s.op == 'M') {
            width();
            const double x = q(s.p[0].x), y = q(s.p[0].y);
            csNum(o, x - cx); csNum(o, y - cy);
            o += static_cast<char>(21);   // rmoveto
            cx = x; cy = y;
        } else if (s.op == 'L') {
            const double x = q(s.p[0].x), y = q(s.p[0].y);
            csNum(o, x - cx); csNum(o, y - cy);
            o += static_cast<char>(5);    // rlineto
            cx = x; cy = y;
        } else {
            for (int k = 0; k < 3; ++k) {
                const double x = q(s.p[k].x), y = q(s.p[k].y);
                csNum(o, x - cx); csNum(o, y - cy);
                cx = x; cy = y;
            }
            o += static_cast<char>(8);    // rrcurveto
        }
    }
    width();
    o += static_cast<char>(14);           // endchar
    return o;
}

void dictInt(std::string& o, long v) {
    if (v >= -107 && v <= 107) { o += static_cast<char>(v + 139); return; }
    if (v >= 108 && v <= 1131) { const long k = v - 108; o += static_cast<char>((k >> 8) + 247); o += static_cast<char>(k & 0xFF); return; }
    if (v >= -1131 && v <= -108) { const long k = -v - 108; o += static_cast<char>((k >> 8) + 251); o += static_cast<char>(k & 0xFF); return; }
    if (v >= -32768 && v <= 32767) { o += static_cast<char>(28); o += static_cast<char>((v >> 8) & 0xFF); o += static_cast<char>(v & 0xFF); return; }
    o += static_cast<char>(29);
    for (int k = 3; k >= 0; --k) o += static_cast<char>((static_cast<uint32_t>(v) >> (8 * k)) & 0xFF);
}

void dictInt32(std::string& o, long v) {   // always five bytes, so offsets can be filled in later
    o += static_cast<char>(29);
    for (int k = 3; k >= 0; --k) o += static_cast<char>((static_cast<uint32_t>(v) >> (8 * k)) & 0xFF);
}

std::string cffIndex(const std::vector<std::string>& items) {
    std::string o;
    o += static_cast<char>((items.size() >> 8) & 0xFF);
    o += static_cast<char>(items.size() & 0xFF);
    if (items.empty()) return o;
    size_t total = 1;
    for (const auto& it : items) total += it.size();
    const int offSize = total <= 0xFF ? 1 : total <= 0xFFFF ? 2 : total <= 0xFFFFFF ? 3 : 4;
    o += static_cast<char>(offSize);
    auto put = [&](size_t v) { for (int k = offSize - 1; k >= 0; --k) o += static_cast<char>((v >> (8 * k)) & 0xFF); };
    size_t off = 1;
    put(off);
    for (const auto& it : items) { off += it.size(); put(off); }
    for (const auto& it : items) o += it;
    return o;
}

struct Program {
    std::string name;                        // the PostScript name
    std::vector<std::string> glyphNames;     // glyph 1, 2, ... (glyph 0 is .notdef)
    std::vector<std::string> charstrings;    // glyph 0, 1, 2, ...
    std::vector<std::vector<int>> codes;     // the codes of glyph 1, 2, ...
    long bbox[4] = {0, 0, 0, 0};
};

std::string cff(const Program& p) {
    const std::string header("\x01\x00\x04\x04", 4);
    const std::string names = cffIndex({p.name});
    std::vector<std::string> strings(p.glyphNames.begin(), p.glyphNames.end());   // SID 391 on
    const std::string stringIdx = cffIndex(strings);
    const std::string gsubrs = cffIndex({});
    std::string charset(1, '\0');   // format 0
    for (size_t i = 0; i < p.glyphNames.size(); ++i) {
        const unsigned sid = static_cast<unsigned>(391 + i);
        charset += static_cast<char>(sid >> 8);
        charset += static_cast<char>(sid & 0xFF);
    }
    std::string encoding;   // format 0: a code for each glyph; more codes of a glyph as supplements
    std::vector<std::pair<int, unsigned>> extra;
    std::string firstCodes;
    for (size_t i = 0; i < p.codes.size(); ++i) {
        firstCodes += static_cast<char>(p.codes[i][0]);
        for (size_t k = 1; k < p.codes[i].size(); ++k) extra.push_back({p.codes[i][k], static_cast<unsigned>(391 + i)});
    }
    encoding += static_cast<char>(extra.empty() ? 0 : 0x80);
    encoding += static_cast<char>(p.codes.size());
    encoding += firstCodes;
    if (!extra.empty()) {
        encoding += static_cast<char>(extra.size());
        for (auto& e : extra) { encoding += static_cast<char>(e.first); encoding += static_cast<char>(e.second >> 8); encoding += static_cast<char>(e.second & 0xFF); }
    }
    const std::string charStrings = cffIndex(p.charstrings);
    std::string priv;
    dictInt(priv, 0); priv += static_cast<char>(20);   // defaultWidthX
    dictInt(priv, 0); priv += static_cast<char>(21);   // nominalWidthX
    auto topDict = [&](long charsetOff, long encodingOff, long charStringsOff, long privOff) {
        std::string t;
        for (long v : p.bbox) dictInt(t, v);
        t += static_cast<char>(5);                                  // FontBBox
        dictInt32(t, charsetOff); t += static_cast<char>(15);       // charset
        dictInt32(t, encodingOff); t += static_cast<char>(16);      // Encoding
        dictInt32(t, charStringsOff); t += static_cast<char>(17);   // CharStrings
        dictInt32(t, static_cast<long>(priv.size())); dictInt32(t, privOff); t += static_cast<char>(18);   // Private
        return t;
    };
    const size_t topSize = cffIndex({topDict(0, 0, 0, 0)}).size();
    const long charsetOff = static_cast<long>(header.size() + names.size() + topSize + stringIdx.size() + gsubrs.size());
    const long encodingOff = charsetOff + static_cast<long>(charset.size());
    const long charStringsOff = encodingOff + static_cast<long>(encoding.size());
    const long privOff = charStringsOff + static_cast<long>(charStrings.size());
    const std::string top = cffIndex({topDict(charsetOff, encodingOff, charStringsOff, privOff)});
    return header + names + top + stringIdx + gsubrs + charset + encoding + charStrings + priv;
}

// "AAAAAA+Name" -> "Name"; letters a PostScript name may hold
std::string baseName(std::string n) {
    if (n.size() > 7 && n[6] == '+') {
        bool tag = true;
        for (int i = 0; i < 6; ++i) if (n[i] < 'A' || n[i] > 'Z') tag = false;
        if (tag) n = n.substr(7);
    }
    std::string out;
    for (unsigned char c : n) out += (std::isalnum(c) || c == '-' || c == '_' || c == '.') ? static_cast<char>(c) : '_';
    if (out.empty()) out = "Type3";
    return out.substr(0, 60);
}

struct Rebuilt { std::string font, descriptor, file; };

// One Type 3 font (object `num`) rebuilt; its new descriptor and font program get the numbers `descNum` and `fileNum`.
bool rebuild(const Pdf& pdf, int num, const Obj& font, int descNum, int fileNum, Rebuilt& out) {
    auto no = [&](const std::string& w) { trace(num, w); return false; };
    const Obj fmo = pdf.resolve(font.get("FontMatrix"));
    if (fmo.type != Obj::Arr || fmo.items.size() != 6) return no("FontMatrix");
    double fm[6];
    for (int i = 0; i < 6; ++i) {
        const Obj v = pdf.resolve(&fmo.items[static_cast<size_t>(i)]);
        if (v.type != Obj::Num) return no("FontMatrix");
        fm[i] = v.num;
    }
    // the advance must run along the baseline, forwards: a Type 1 font has no other
    if (fm[0] <= 0 || std::fabs(fm[1]) > 1e-9 || std::fabs(fm[3]) < 1e-12) return no("FontMatrix " + fmt(fm[0]) + " " + fmt(fm[1]) + " " + fmt(fm[2]) + " " + fmt(fm[3]));
    const Obj* encEntry = font.get("Encoding");
    const Obj enc = pdf.resolve(encEntry);
    if (enc.type != Obj::Dict || enc.get("BaseEncoding")) return no(enc.type != Obj::Dict ? "Encoding not a dictionary" : "BaseEncoding");
    const Obj diffs = pdf.resolve(enc.get("Differences"));
    if (diffs.type != Obj::Arr) return no("no Differences");
    std::map<int, std::string> codeName;
    int code = 0;
    for (const Obj& it0 : diffs.items) {
        const Obj it = pdf.resolve(&it0);
        if (it.type == Obj::Num) code = static_cast<int>(it.num);
        else if (it.type == Obj::Name) { if (code >= 0 && code <= 255) codeName[code] = it.s; ++code; }
        else return no("Differences entry");
    }
    const Obj procs = pdf.resolve(font.get("CharProcs"));
    if (procs.type != Obj::Dict) return no("CharProcs");

    Program prog;
    std::map<std::string, size_t> glyphOf;   // name -> glyph number
    for (auto& [c, nm] : codeName) {
        if (nm == ".notdef" || !procs.get(nm.c_str())) continue;
        auto it = glyphOf.find(nm);
        if (it == glyphOf.end()) {
            glyphOf[nm] = prog.glyphNames.size() + 1;
            prog.glyphNames.push_back(nm);
            prog.codes.push_back({c});
        } else {
            prog.codes[it->second - 1].push_back(c);
        }
    }
    if (prog.glyphNames.empty() || prog.glyphNames.size() > 255) return no(std::to_string(prog.glyphNames.size()) + " glyphs");

    double L = 1e9, B = 1e9, R = -1e9, T = -1e9;
    auto glyphOfProc = [&](const Obj* ref, std::string& cs, const std::string& glyphName) {
        Obj dict;
        std::string raw, data;
        if (!ref || ref->type != Obj::Ref || !pdf.load(ref->ref, dict, &raw) || !decoded(pdf, dict, raw, data))
            return no("glyph " + glyphName + ": stream");
        Glyph g;
        std::string why;
        if (!interpret(data, fm, g, why)) return no("glyph " + glyphName + ": " + why);
        // a charstring number holds at most 32767, and it moves from point to point: glyphs drawn in units much larger than
        // a thousandth of the text size (a font matrix of [1 0 0 1 0 0], say) cannot be written
        constexpr double kMax = 16000;
        if (std::fabs(g.width) > kMax) return no("glyph " + glyphName + ": too wide for a charstring");
        for (const Seg& s : g.segs)
            for (int k = 0; k < (s.op == 'C' ? 3 : 1); ++k)
                if (!(std::fabs(s.p[k].x) <= kMax && std::fabs(s.p[k].y) <= kMax)) return no("glyph " + glyphName + ": too large for a charstring");
        for (const Seg& s : g.segs)
            for (int k = 0; k < (s.op == 'C' ? 3 : 1); ++k) {
                L = std::min(L, s.p[k].x); R = std::max(R, s.p[k].x);
                B = std::min(B, s.p[k].y); T = std::max(T, s.p[k].y);
            }
        cs = charstring(g);
        return true;
    };
    prog.charstrings.resize(prog.glyphNames.size() + 1);
    if (const Obj* nd = procs.get(".notdef"); !nd || !glyphOfProc(nd, prog.charstrings[0], ".notdef")) {
        prog.charstrings[0].clear();
        csNum(prog.charstrings[0], 0);
        prog.charstrings[0] += static_cast<char>(14);
    }
    for (size_t i = 0; i < prog.glyphNames.size(); ++i)
        if (!glyphOfProc(procs.get(prog.glyphNames[i].c_str()), prog.charstrings[i + 1], prog.glyphNames[i])) return false;
    if (L > R) { L = B = R = T = 0; }
    prog.bbox[0] = static_cast<long>(std::floor(L)); prog.bbox[1] = static_cast<long>(std::floor(B));
    prog.bbox[2] = static_cast<long>(std::ceil(R)); prog.bbox[3] = static_cast<long>(std::ceil(T));

    // widths, in 1/1000 of the text size
    const Obj first = pdf.resolve(font.get("FirstChar")), last = pdf.resolve(font.get("LastChar"));
    const Obj widths = pdf.resolve(font.get("Widths"));
    if (first.type != Obj::Num || last.type != Obj::Num || widths.type != Obj::Arr) return no("FirstChar/LastChar/Widths");
    std::string w = "[";
    for (size_t i = 0; i < widths.items.size(); ++i) {
        const Obj v = pdf.resolve(&widths.items[i]);
        if (v.type != Obj::Num) return no("Widths entry");
        w += (i ? " " : "") + fmt(v.num * fm[0] * 1000);
    }
    w += "]";

    // the name: the descriptor's (without its subset tag), with a tag of this font's own. Fonts that were subsets of one
    // font must not share a name: PDFium finds the font of a text it writes by its name, and leaves out a subset tag of six
    // letters ("ABCDEF+"), so the tag is not six letters long.
    const Obj desc = pdf.resolve(font.get("FontDescriptor"));
    std::string base;
    if (desc.type == Obj::Dict) { const Obj fnm = pdf.resolve(desc.get("FontName")); if (fnm.type == Obj::Name) base = fnm.s; }
    if (base.empty()) { const Obj fnm = pdf.resolve(font.get("Name")); if (fnm.type == Obj::Name) base = fnm.s; }
    prog.name = "FP" + std::to_string(num) + "+" + baseName(base);

    auto descNum0 = [&](const char* key, double dflt) {
        if (desc.type != Obj::Dict) return dflt;
        const Obj v = pdf.resolve(desc.get(key));
        return v.type == Obj::Num ? v.num : dflt;
    };
    const double ys = std::fabs(fm[3]) * 1000, xs = std::fabs(fm[0]) * 1000;
    long flags = static_cast<long>(descNum0("Flags", 4));
    flags = (flags & ~32L) | 4L;   // symbolic: its letters have names of their own
    std::string d = "<< /Type /FontDescriptor /FontName " + nameText(prog.name) + " /Flags " + std::to_string(flags) +
                    " /FontBBox [" + std::to_string(prog.bbox[0]) + " " + std::to_string(prog.bbox[1]) + " " +
                    std::to_string(prog.bbox[2]) + " " + std::to_string(prog.bbox[3]) + "]" +
                    " /ItalicAngle " + fmt(descNum0("ItalicAngle", 0)) + " /Ascent " + std::to_string(prog.bbox[3]) +
                    " /Descent " + std::to_string(std::min(0L, prog.bbox[1])) +
                    " /CapHeight " + fmt(std::fabs(descNum0("CapHeight", prog.bbox[3] / ys)) * ys) +
                    " /StemV " + fmt(desc.type == Obj::Dict && desc.get("StemV") ? std::fabs(descNum0("StemV", 80)) * xs : 80);
    if (desc.type == Obj::Dict && desc.get("XHeight")) d += " /XHeight " + fmt(std::fabs(descNum0("XHeight", 0)) * ys);
    if (desc.type == Obj::Dict)
        for (const char* k : {"FontFamily", "FontStretch", "FontWeight"})
            if (const Obj* v = desc.get(k)) d += std::string(" /") + k + " " + write(*v);
    d += " /FontFile3 " + std::to_string(fileNum) + " 0 R >>";
    out.descriptor = d;

    const std::string program = cff(prog);
    out.file = "<< /Subtype /Type1C /Length " + std::to_string(program.size()) + " >>\nstream\n" + program + "\nendstream";

    std::string f = "<< /Type /Font /Subtype /Type1 /BaseFont " + nameText(prog.name) + " /FirstChar " + fmt(first.num) +
                    " /LastChar " + fmt(last.num) + " /Widths " + w + " /Encoding " + write(*encEntry) +
                    " /FontDescriptor " + std::to_string(descNum) + " 0 R";
    if (const Obj* tu = font.get("ToUnicode")) f += " /ToUnicode " + write(*tu);
    f += " >>";
    out.font = f;
    trace(num, "rebuilt as " + prog.name);
    return true;
}

bool contains(const std::vector<unsigned char>& v, const char* what, size_t from = 0, size_t to = std::string::npos) {
    const size_t n = std::strlen(what);
    to = std::min(to, v.size());
    if (from >= to || to - from < n) return false;
    return std::search(v.begin() + static_cast<std::ptrdiff_t>(from), v.begin() + static_cast<std::ptrdiff_t>(to), what, what + n) !=
           v.begin() + static_cast<std::ptrdiff_t>(to);
}

size_t findIn(const std::vector<unsigned char>& v, const char* what, size_t from) {
    const size_t n = std::strlen(what);
    if (from >= v.size()) return std::string::npos;
    auto it = std::search(v.begin() + static_cast<std::ptrdiff_t>(from), v.end(), what, what + n);
    return it == v.end() ? std::string::npos : static_cast<size_t>(it - v.begin());
}

} // namespace

bool mayHave(const std::vector<unsigned char>& pdf) {
    if (contains(pdf, "/Type3")) return true;
    // fonts kept in compressed object streams: each one inflated and looked into
    size_t p = 0;
    while ((p = findIn(pdf, "/ObjStm", p)) != std::string::npos) {
        size_t st = findIn(pdf, "stream", p);
        if (st == std::string::npos) break;
        // the dictionary: from the "obj" before it to the stream
        size_t b = p > 400 ? p - 400 : 0;
        const std::string head(pdf.begin() + static_cast<std::ptrdiff_t>(b), pdf.begin() + static_cast<std::ptrdiff_t>(st));
        const size_t ob = head.rfind("obj");
        const std::string dict = ob == std::string::npos ? head : head.substr(ob);
        long long len = -1;
        size_t lp = dict.find("/Length");
        if (lp != std::string::npos) {
            const char* q = dict.c_str() + lp + 7;
            char* e = nullptr;
            len = std::strtoll(q, &e, 10);
            while (*e == ' ') ++e;
            if (std::isdigit(static_cast<unsigned char>(*e))) return true;   // its length is an object of its own: not looked into
        }
        size_t ds = st + 6;
        if (ds < pdf.size() && pdf[ds] == '\r') ++ds;
        if (ds < pdf.size() && pdf[ds] == '\n') ++ds;
        if (len <= 0 || ds + static_cast<size_t>(len) > pdf.size()) return true;
        std::vector<unsigned char> objs;
        if (!flate::inflate(pdf.data() + ds, static_cast<size_t>(len), objs, size_t(32) << 20)) return true;
        if (contains(objs, "/Type3")) return true;
        p = ds + static_cast<size_t>(len);
    }
    return false;
}

bool plainFile(const std::vector<unsigned char>& pdf) {
    if (contains(pdf, "/ObjStm")) return false;
    const std::string s(pdf.begin(), pdf.end());
    pdfedit::File f(s);
    if (!f.parseXref()) return false;
    for (const char* k : {"/Prev", "/Encrypt", "/XRefStm"})
        if (f.trailer.find(k) != std::string::npos) return false;
    return true;
}

bool convert(const std::vector<unsigned char>& in, std::vector<unsigned char>& out, int* converted) {
    if (converted) *converted = 0;
    const std::string s(in.begin(), in.end());
    Pdf pdf(s);
    if (!pdf.open()) return false;
    // the objects that hold "/Type3": the fonts to look at
    std::vector<std::pair<size_t, int>> byOffset;
    for (const auto& kv : pdf.file().offsets) byOffset.push_back({kv.second, kv.first});
    std::sort(byOffset.begin(), byOffset.end());
    std::set<int> candidates;
    for (size_t p = 0; (p = s.find("/Type3", p)) != std::string::npos; p += 6) {
        auto it = std::upper_bound(byOffset.begin(), byOffset.end(), std::make_pair(p, INT32_MAX));
        if (it != byOffset.begin()) candidates.insert(std::prev(it)->second);
    }
    std::map<int, std::string> write;
    int next = pdf.file().size, n = 0;
    for (int num : candidates) {
        Obj font;
        int gen = 0;
        if (!pdf.load(num, font, nullptr, &gen) || gen != 0 || font.type != Obj::Dict) continue;
        const Obj* st = font.get("Subtype");
        if (!st || st->type != Obj::Name || st->s != "Type3") continue;
        Rebuilt r;
        if (!rebuild(pdf, num, font, next, next + 1, r)) continue;
        write[num] = r.font;
        write[next] = r.descriptor;
        write[next + 1] = r.file;
        next += 2;
        ++n;
    }
    if (n == 0) return false;
    out = pdfedit::appendIncremental(s, pdf.file(), write, next);
    if (converted) *converted = n;
    return true;
}

} // namespace type3font
