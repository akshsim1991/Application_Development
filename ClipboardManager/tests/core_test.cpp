// Unit tests for src/core.cpp. Build and run natively: tests/run.sh
#include "../src/core.h"
#include <cstdio>
#include <cstdlib>
#include <ctime>
using namespace core;

static int fails = 0, total = 0;
#define CHECK(c) do { total++; if (!(c)) { fails++; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    // transforms
    CHECK(Apply(Xf::Upper, L"abc Def") == L"ABC DEF");
    CHECK(Apply(Xf::Lower, L"ABC Def") == L"abc def");
    CHECK(Apply(Xf::Title, L"hello wORLD it's me") == L"Hello World It's Me");
    CHECK(Apply(Xf::Sentence, L"hELLO there. how ARE you") == L"Hello there. How are you");
    CHECK(Apply(Xf::Trim, L"\n  a  \r\n b \n\n") == L"a\r\nb");
    CHECK(Apply(Xf::OneLine, L"a\r\n  b\n\n c") == L"a b c");
    CHECK(Apply(Xf::SortLines, L"b\nA\nc") == L"A\r\nb\r\nc");
    CHECK(Apply(Xf::UniqueLines, L"a\nb\na\nc\nb") == L"a\r\nb\r\nc");
    CHECK(Apply(Xf::ReverseLines, L"1\n2\n3") == L"3\r\n2\r\n1");
    CHECK(Apply(Xf::NumberLines, L"x\ny") == L"1. x\r\n2. y");
    CHECK(Join({L"a", L"b", L"c"}, L", ") == L"a, b, c");
    CHECK(SplitLines(L"a\r\nb\nc\rd").size() == 4);
    CHECK(SplitLines(L"").empty());

    // smart types
    CHECK(Detect(L"https://example.com/a?b=1") == ST_LINK);
    CHECK(Detect(L"www.example.com") == ST_LINK);
    CHECK(Detect(L"https://example.com is nice") == ST_NONE);
    CHECK(Detect(L"someone@example.com") == ST_EMAIL);
    CHECK(Detect(L"not an@email") == ST_NONE);
    CHECK(Detect(L"a@b.c") == ST_NONE);
    CHECK(Detect(L"+91 98765 43210") == ST_PHONE);
    CHECK(Detect(L"(555) 123-4567") == ST_PHONE);
    CHECK(Detect(L"12345") == ST_NONE);
    CHECK(Detect(L"#ff8800") == ST_COLOUR);
    CHECK(Detect(L"#abc") == ST_COLOUR);
    CHECK(Detect(L"#abcd1") == ST_NONE);
    CHECK(Detect(L"rgb(1, 2, 3)") == ST_COLOUR);
    CHECK(Detect(L"C:\\Users\\me\\file.txt") == ST_PATH);
    CHECK(Detect(L"\\\\server\\share\\x") == ST_PATH);
    CHECK(Detect(L"{\"a\": [1, 2, {\"b\": \"c}\"}]}") == ST_JSON);
    CHECK(Detect(L"{ unbalanced") == ST_NONE);
    CHECK(Detect(L"[1, 2, 3]") == ST_JSON);
    CHECK(Detect(L"just some words") == ST_NONE);

    // sensitive
    std::wstring why;
    CHECK(Sensitive(L"4111 1111 1111 1111", &why) && why == L"card number");
    CHECK(Sensitive(L"4111-1111-1111-1111"));
    CHECK(!Sensitive(L"4111 1111 1111 1112"));
    CHECK(!Sensitive(L"0000000000000000"));
    CHECK(Sensitive(L"-----BEGIN RSA PRIVATE KEY-----\nabc\n-----END RSA PRIVATE KEY-----"));
    CHECK(Sensitive(L"password = hunter2hunter2"));
    CHECK(Sensitive(L"api_key: \"abcdef123456\""));
    CHECK(!Sensitive(L"password"));
    CHECK(Sensitive(L"ghp_abcdefghijklmnopqrstuvwxyz0123456789"));
    CHECK(Sensitive(L"AKIAABCDEFGHIJKLMNOP"));
    CHECK(Sensitive(L"sk-abcdefghijklmnopqrstuvwx"));
    CHECK(Sensitive(L"eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJzdWIiOiIxMjM0NTY3ODkwIn0.abcdefghijk"));
    CHECK(Sensitive(L"Tr0ub4dor&3x", &why) && why == L"password");
    CHECK(!Sensitive(L"Hello world, this is fine"));
    CHECK(!Sensitive(L"https://Example.com/Path1!"));
    CHECK(!Sensitive(L"someone@Example.com1"));
    CHECK(!Sensitive(L"C:\\Users\\Me\\File1.txt"));
    CHECK(!Sensitive(L"just a note"));
    CHECK(Luhn(L"4532015112830366"));

    // hashing, utf8, escapes
    CHECK(HashText(L"abc") == HashText(L"abc"));
    CHECK(HashText(L"abc") != HashText(L"abd"));
    std::wstring u = L"h\u00e9llo \u0928\u092e\u0938\u094d\u0924\u0947 \u20ac";
    CHECK(FromUtf8(ToUtf8(u)) == u);
    CHECK(FromUtf8("\xEF\xBB\xBF" "abc") == L"abc");
    CHECK(FromUtf8("ab\xE2\x82") .size() >= 2);   // truncated sequence does not crash
    std::wstring e = L"a\tb\nc\\d\re";
    CHECK(UnescapeField(EscapeField(e)) == e);
    CHECK(EscapeField(e).find(L'\t') == std::wstring::npos && EscapeField(e).find(L'\n') == std::wstring::npos);
    CHECK(SplitTabs(L"a\t\tb").size() == 3);
    CHECK(ParseHex(HexId(0x1234abcdULL)) == 0x1234abcdULL);
    CHECK(HexId(255) == L"00000000000000ff");
    CHECK(OneLinePreview(L"  a \r\n  b\t\tc  ", 100) == L"a b c");
    CHECK(OneLinePreview(L"abcdefgh", 3) == L"abc");

    // updates: SHA-256 (known vectors), version order, latest.json
    CHECK(Sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(Sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(CompareVersions("2.1.10", "2.1.9") > 0);
    CHECK(CompareVersions("2.1.0", "2.1") == 0);
    CHECK(CompareVersions("2.0.9", "2.1.0") < 0);
    CHECK(CompareVersions("3", "2.9.9") > 0);
    Latest lt;
    CHECK(ParseLatest("{\"version\":\"2.2.0\",\"date\":\"1 Dec 2026\",\"notes\":\"Faster \\u2014 better\\nline 2\",\"windows\":{\"url\":\"https://x/y.exe\",\"sha256\":\"ab12\",\"size\":12345}}", lt));
    CHECK(lt.version == "2.2.0" && lt.url == "https://x/y.exe" && lt.sha256 == "ab12" && lt.size == 12345 && lt.notes.find(L'\u2014') != std::wstring::npos);
    CHECK(!ParseLatest("not json", lt));
    CHECK(!ParseLatest("{\"date\":\"x\"}", lt));

    // developer tools and pipelines
    CHECK(Apply(Xf::BlankLines, L"a\n\n\n\nb\n   \n\nc\n\n") == L"a\r\n\r\nb\r\n\r\nc");
    CHECK(Apply(Xf::Base64Enc, L"Hello, World!") == L"SGVsbG8sIFdvcmxkIQ==");
    CHECK(Apply(Xf::Base64Enc, L"ab") == L"YWI=");
    CHECK(Apply(Xf::Base64Dec, L"SGVsbG8sIFdvcmxkIQ==") == L"Hello, World!");
    CHECK(Apply(Xf::Base64Dec, L"not base64!") == L"not base64!");
    CHECK(Apply(Xf::JsonFormat, L"{\"a\":1,\"b\":[1,2],\"c\":{}}") == L"{\r\n  \"a\": 1,\r\n  \"b\": [\r\n    1,\r\n    2\r\n  ],\r\n  \"c\": {}\r\n}");
    CHECK(Apply(Xf::JsonMin, L"{ \"a\" : 1 ,\n \"b\": \"x y\" }") == L"{\"a\":1,\"b\":\"x y\"}");
    CHECK(Apply(Xf::JsonFormat, L"{broken") == L"{broken");
    CHECK(Apply(Xf::XmlFormat, L"<a><b>t</b><c/><d><e>1</e></d></a>") == L"<a>\r\n  <b>t</b>\r\n  <c/>\r\n  <d>\r\n    <e>1</e>\r\n  </d>\r\n</a>");
    CHECK(Apply(Xf::XmlFormat, L"<a><b></a>") == L"<a><b></a>");
    CHECK(Apply(Xf::SqlFormat, L"select a, b from t where x = 1 order by a") == L"SELECT a, b\r\nFROM t\r\nWHERE x = 1\r\nORDER BY a");
    CHECK(Apply(Xf::SlashesFwd, L"C:\\a\\b") == L"C:/a/b");
    CHECK(Apply(Xf::SlashesBack, L"C:/a/b") == L"C:\\a\\b");
    CHECK(Apply(Xf::Sha256, L"abc") == L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(Apply(Xf::UrlEncode, L"a b&c=d/\u00e9") == L"a%20b%26c%3Dd%2F%C3%A9");
    CHECK(Apply(Xf::UrlDecode, L"a%20b%26c%3Dd%2F%C3%A9+x") == L"a b&c=d/\u00e9 x");
    CHECK(FindReplace(L"Foo foo FOO", L"foo", L"x", false) == L"x x x");
    CHECK(FindReplace(L"Foo foo FOO", L"foo", L"x", true) == L"Foo x FOO");
    std::wstring pout, perr;
    CHECK(RunPipeline(L"trim | find:cat=>dog | upper", L"  the cat sat  ", pout, perr) && pout == L"THE DOG SAT");
    CHECK(!RunPipeline(L"trim | nonsense", L"x", pout, perr) && perr.find(L"nonsense") != std::wstring::npos);
    CHECK(ExpandTemplate(L"Date {date} {time} {iso} {weekday} {month} {year}", 2026, 11, 3, 9, 5, 0, 2) == L"Date 03/11/2026 09:05 2026-11-03 Tuesday November 2026");
    CHECK(LineDiff(L"a\nb\nc", L"a\nc\nd") == L"  a\r\n- b\r\n  c\r\n+ d\r\n");
    CHECK(InspectUnicode(L"A\t\u20ac").find(L"U+20AC") != std::wstring::npos && InspectUnicode(L"A").find(L"U+0041  A") == 0);
    CHECK(FormatTable(L"name,qty\napple,3\nfig,12").find(L"apple") != std::wstring::npos && FormatTable(L"just text").empty());
    CHECK(FormatTable(L"a\tb\n1\t2").find(L"\u2502") != std::wstring::npos);
    CHECK(MaskSensitive(L"mail me at john@example.com or 9876543210").find(L"john@") == std::wstring::npos && MaskSensitive(L"hello world") == L"hello world");

    // search queries
    Query q = ParseQuery(L"invoice \"exact phrase\" ~colour app:Chrome type:link date:7d tag:Work", 1000000, 900000);
    CHECK(q.words.size() == 1 && q.words[0] == L"invoice" && q.phrases.size() == 1 && q.phrases[0] == L"exact phrase" && q.fuzzy.size() == 1 && q.fuzzy[0] == L"colour");
    CHECK(q.app == L"chrome" && q.type == L"link" && q.tag == L"work" && q.fromTime == 1000000 - 7 * 86400);
    Query q2 = ParseQuery(L"date:today", 1000000, 900000);
    CHECK(q2.fromTime == 900000 && q2.words.empty());
    Query q3 = ParseQuery(L"re:^foo.*bar$", 0, 0);
    CHECK(q3.regex == L"^foo.*bar$");
    CHECK(RegexSearch(L"fo+\\s*bar", L"xx FOOO  bar yy") && !RegexSearch(L"fo+\\s*bar", L"nothing") && !RegexSearch(L"([unclosed", L"x"));
    CHECK(FuzzyContains(L"the quick brown fox", L"quikc"));
    CHECK(FuzzyContains(L"the quick brown fox", L"quik") && FuzzyContains(L"the quick brown fox", L"quicck") && FuzzyContains(L"colour", L"color") && !FuzzyContains(L"hello", L"zzzzz"));

    // hotkeys
    CHECK(HotkeyPack(HKM_CTRL | HKM_SHIFT, 'V') == ((6 << 16) | 'V') && HotkeyMods(HotkeyPack(HKM_CTRL | HKM_SHIFT, 'V')) == 6 && HotkeyVk(HotkeyPack(2, 'V')) == 'V');
    CHECK(HotkeyName(HotkeyPack(HKM_CTRL | HKM_SHIFT, 'V')) == L"Ctrl+Shift+V" && HotkeyName(HotkeyPack(HKM_CTRL | HKM_ALT, '7')) == L"Ctrl+Alt+7");
    CHECK(HotkeyName(HotkeyPack(HKM_WIN | HKM_ALT, 0x70)) == L"Alt+Win+F1" && HotkeyName(0) == L"None" && HotkeyName(HotkeyPack(HKM_CTRL | HKM_ALT, 0xBF)) == L"Ctrl+Alt+/");
    std::wstring hwhy;
    CHECK(HotkeyAllowed(HotkeyPack(HKM_CTRL | HKM_SHIFT, 'V')) && HotkeyAllowed(HotkeyPack(HKM_CTRL | HKM_ALT, 'P')) && HotkeyAllowed(0));
    CHECK(HotkeyAllowed(HotkeyPack(HKM_CTRL, 0x7A)) && HotkeyAllowed(HotkeyPack(HKM_WIN, 'Q')));
    CHECK(!HotkeyAllowed(HotkeyPack(0, 'V'), &hwhy) && !hwhy.empty());
    CHECK(!HotkeyAllowed(HotkeyPack(HKM_CTRL, 'V')) && !HotkeyAllowed(HotkeyPack(HKM_CTRL, 'C')) && !HotkeyAllowed(HotkeyPack(HKM_ALT, 'F')) && !HotkeyAllowed(HotkeyPack(HKM_SHIFT, 'A')));
    CHECK(!HotkeyAllowed(HotkeyPack(HKM_ALT, 0x73)) && !HotkeyAllowed(HotkeyPack(HKM_CTRL | HKM_ALT, 0x2E)) && !HotkeyAllowed(HotkeyPack(HKM_WIN, 'L')) && !HotkeyAllowed(HotkeyPack(HKM_CTRL, 0x11)));

    // regex tester, code detection
    std::vector<RegexHit> rh;
    std::wstring rerr;
    CHECK(RegexMatches(L"\\d+", L"a12 b345 c6", 10, rh, rerr) && rh.size() == 3 && rh[1].start == 5 && rh[1].len == 3);
    CHECK(RegexMatches(L"\\d+", L"1 2 3 4 5", 2, rh, rerr) && rh.size() == 2);
    CHECK(!RegexMatches(L"([unclosed", L"x", 5, rh, rerr) && !rerr.empty());
    CHECK(RegexMatches(L"x*", L"abc", 5, rh, rerr) && rh.empty());
    CHECK(LooksLikeCode(L"function f(a) {\n  return a + 1;\n}\n"));
    CHECK(LooksLikeCode(L"def main():\n    print('x')\n    return 0\n"));
    CHECK(!LooksLikeCode(L"Dear Sam,\nThank you for the meeting.\nBest wishes\n"));
    CHECK(!LooksLikeCode(L"short"));

    CHECK(PathLooksCloudSynced(L"C:\\Users\\me\\OneDrive\\Backups\\x.cmbackup") && PathLooksCloudSynced(L"C:\\Users\\me\\OneDrive - Contoso\\a") && PathLooksCloudSynced(L"D:/Dropbox/a") && PathLooksCloudSynced(L"G:\\My Drive\\a"));
    CHECK(!PathLooksCloudSynced(L"C:\\Backups\\clip") && !PathLooksCloudSynced(L"D:\\Data\\Documents\\x.cmbackup") && !PathLooksCloudSynced(L"C:\\boxes\\a"));

    // tags, named lines, rules, similar items, timeline
    CHECK(TagList(L" Work, home ,work,, Home ").size() == 2 && TagHas(L"Work, Home", L"home") && !TagHas(L"Work, Home", L"hom"));
    CHECK(TagAdd(L"Work", L"Home") == L"Work, Home" && TagAdd(L"Work, Home", L"work") == L"Work, Home" && TagAdd(L"", L"  ") == L"" && TagAdd(L"a", L"x,y") == L"a, xy");
    CHECK(TagRemove(L"Work, Home, Fun", L"home") == L"Work, Fun" && TagRemove(L"Work", L"work") == L"" && CleanTag(L"a,b\nc") == L"abc");
    auto nl = ParseNamedLines(L"# comment\nClean = trim | upper\n\n Bad line\nTwo=a = b\n= noname\nEmpty =\n");
    CHECK(nl.size() == 2 && nl[0].first == L"Clean" && nl[0].second == L"trim | upper" && nl[1].first == L"Two" && nl[1].second == L"a = b");
    std::vector<std::wstring> probs;
    auto rules = ParseRules(L"app:outlook => tag:Mail, favorite\ntype:link app:chrome => expire:3600\nno arrow here\nbad => nonsense\napp:x => tag:,\n# c\ntype:email => pin, skip", &probs);
    CHECK(rules.size() == 3 && probs.size() == 3);
    CHECK(rules[0].query == L"app:outlook" && rules[0].actions.size() == 2 && rules[0].actions[0].kind == RuleAction::Tag && rules[0].actions[0].arg == L"Mail" && rules[0].actions[1].kind == RuleAction::Favorite);
    CHECK(rules[1].actions[0].kind == RuleAction::Expire && rules[1].actions[0].number == 3600 && rules[2].actions[1].kind == RuleAction::Skip);
    CHECK(NormalizeForSimilar(L"  Hello,   WORLD!! ") == L"hello world" && NormalizeForSimilar(L"Hello world") == NormalizeForSimilar(L"hello, world."));
    CHECK(NormalizeForSimilar(L"a-b") == L"a b" && NormalizeForSimilar(L"") == L"");
#ifdef __linux__
    setenv("TZ", "UTC", 1);
    tzset();
    std::vector<long long> tm = {1700000000, 1700000100, 1700086400 + 5, 1699900000};      // 2023-11-14 22:13 (x2), 2023-11-15 22:13, 2023-11-13 18:26
    auto days = DayHistogram(tm, 10);
    CHECK(days.size() == 3 && days[0].day == 15 && days[0].count == 1 && days[1].day == 14 && days[1].count == 2 && days[2].day == 13);
    CHECK(DayHistogram(tm, 2).size() == 2);
#endif

    // 3.2: hashes (expected values made by Python's hashlib / zlib)
    CHECK(Md5Hex("abc") == "900150983cd24fb0d6963f7d28e17f72" && Sha1Hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d" && Sha512Hex("abc") == "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f" && Crc32Hex("abc") == "352441c2");
    CHECK(Md5Hex("") == "d41d8cd98f00b204e9800998ecf8427e" && Sha1Hex("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709" && Sha512Hex("") == "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e" && Crc32Hex("") == "00000000");
    CHECK(Md5Hex("Hello, World!") == "65a8e27d8879283831b664bd8b7f0ad4" && Sha1Hex("Hello, World!") == "0a0a9f2a6772942557ab5355d76af442f8f65e01" && Sha512Hex("Hello, World!") == "374d794a95cdcfd8b35993185fef9ba368f160d8daf432d08ba9f1ed1e5abe6cc69291e0fa2fe0006a52570ef18c19def4e617c33ce52ef0a6e5fbe318cb0387" && Crc32Hex("Hello, World!") == "ec4ac3d0");
    CHECK(Md5Hex(std::string(1000, 'x')) == "398533d48111e9f664b1f64cb10c4b63" && Sha1Hex(std::string(1000, 'x')) == "c3efa690fa3fdd2e2526853eed670538ea127638" && Sha512Hex(std::string(1000, 'x')) == "ae13575c5d98bfa689617bb19f0f55efdd52b39397fd620bcd1fbc03fda979e6b69bfba24698176eafe766d31c48b70273b03198064323082e04cc4eb9126310");
    CHECK(Apply(Xf::Md5, L"abc") == L"900150983cd24fb0d6963f7d28e17f72" && Apply(Xf::Crc32, L"abc") == L"352441c2");

    // syntax colours and Markdown
    {
        CHECK(DetectLang(L"{\"a\": [1, 2]}") == Lang::Json && DetectLang(L"<a><b/></a>") == Lang::Xml && DetectLang(L"SELECT a FROM t WHERE x = 1") == Lang::Sql);
        CHECK(DetectLang(L"# Title\n\n- one\n- two\n\nSome **bold** text") == Lang::Markdown && DetectLang(L"just a sentence here") == Lang::None);
        CHECK(DetectLang(L"function f(a) {\n  return a + 1;\n}\n") == Lang::Code);
        std::wstring js = L"{\"name\": \"x\", \"n\": 12, \"ok\": true}";
        auto spans = Highlight(js, Lang::Json);
        bool key = false, str = false, num = false, kw = false;
        for (auto& s : spans) { std::wstring w = js.substr(s.start, s.len); if (s.kind == Tok::Attr && w == L"\"name\"") key = true; if (s.kind == Tok::String && w == L"\"x\"") str = true; if (s.kind == Tok::Number && w == L"12") num = true; if (s.kind == Tok::Keyword && w == L"true") kw = true; }
        CHECK(key && str && num && kw);
        std::wstring sql = L"select name, 5 from t -- note";
        bool sk = false, sn = false, sc = false;
        for (auto& s : Highlight(sql, Lang::Sql)) { std::wstring w = sql.substr(s.start, s.len); if (s.kind == Tok::Keyword && w == L"select") sk = true; if (s.kind == Tok::Number && w == L"5") sn = true; if (s.kind == Tok::Comment && w == L"-- note") sc = true; }
        CHECK(sk && sn && sc);
        std::wstring xml = L"<a id=\"1\"><!-- c --></a>";
        bool xt = false, xa = false, xs = false, xc = false;
        for (auto& s : Highlight(xml, Lang::Xml)) { std::wstring w = xml.substr(s.start, s.len); if (s.kind == Tok::Tag && w == L"<a") xt = true; if (s.kind == Tok::Attr && w == L"id") xa = true; if (s.kind == Tok::String && w == L"\"1\"") xs = true; if (s.kind == Tok::Comment) xc = true; }
        CHECK(xt && xa && xs && xc);
        CHECK(Highlight(L"x", Lang::None).empty() && Highlight(std::wstring(50000, L'1'), Lang::Json, 100).size() <= 1);
        Rendered md = RenderMarkdown(L"# Title\nSome **bold** and *it* and `code` and [link](http://x.y).\n- item one\n> quoted\n```\nint x;\n```\n");
        CHECK(md.text == L"Title\nSome bold and it and code and link.\n\u2022 item one\n\u258E quoted\nint x;\n");
        bool h1 = false, b1 = false, i1 = false, c1 = false, l1 = false, bu = false, q1 = false, cb = false;
        for (auto& s : md.spans) {
            std::wstring w = md.text.substr(s.start, s.len);
            if (s.kind == Tok::Heading && w == L"Title" && s.level == 1) h1 = true;
            if (s.kind == Tok::Bold && w == L"bold") b1 = true;
            if (s.kind == Tok::Italic && w == L"it") i1 = true;
            if (s.kind == Tok::Code && w == L"code") c1 = true;
            if (s.kind == Tok::Link && w == L"link") l1 = true;
            if (s.kind == Tok::Bullet) bu = true;
            if (s.kind == Tok::Quote) q1 = true;
            if (s.kind == Tok::Code && w == L"int x;") cb = true;
        }
        CHECK(h1 && b1 && i1 && c1 && l1 && bu && q1 && cb);
        CHECK(RenderMarkdown(L"escaped \\*star\\* and snake_case_word").text == L"escaped *star* and snake_case_word");
    }
    // macros, key names, profiles, bindings
    {
        std::vector<std::wstring> pr;
        auto steps = ParseMacro(L"item:123 | key:Tab | text:Hello\\, \\| world\\n | wait:250 | newest:2 | fav:1 | slot:3 | plain | key:F5 | bogus | key:Nope | slot:12", &pr);
        CHECK(steps.size() == 9 && pr.size() == 3);
        CHECK(steps[0].kind == MacroStep::Item && steps[0].number == 123 && steps[1].kind == MacroStep::Key && steps[1].number == 0x09);
        CHECK(steps[2].kind == MacroStep::Text && steps[2].arg == L"Hello, | world\n" && steps[3].kind == MacroStep::Wait && steps[3].number == 250);
        CHECK(steps[4].number == 2 && steps[5].kind == MacroStep::Fav && steps[6].kind == MacroStep::Slot && steps[7].kind == MacroStep::Plain && steps[8].number == 0x74);
        CHECK(VkFromKeyName(L"Enter") == 0x0D && VkFromKeyName(L"f12") == 0x7B && VkFromKeyName(L"a") == 'A' && VkFromKeyName(L"9") == '9' && VkFromKeyName(L"zzz") == 0);
        PasteProfile p1 = ProfileFor(L"notepad.exe = plain\nexcel.exe = pipeline:Clean paste | delay:300 | after:Tab\n*.exe = delay:50", L"Excel.exe");
        CHECK(p1.matched && !p1.plain && p1.pipeline == L"Clean paste" && p1.delayMs == 300 && p1.afterVk == 0x09);
        CHECK(ProfileFor(L"notepad = plain", L"notepad.exe").plain && ProfileFor(L"*.exe = delay:50", L"anything.exe").delayMs == 50);
        CHECK(!ProfileFor(L"notepad.exe = plain", L"word.exe").matched && !ProfileFor(L"a = plain", L"").matched);
        CHECK(ParseHotkeyName(L"Ctrl+Shift+J") == HotkeyPack(HKM_CTRL | HKM_SHIFT, 'J') && ParseHotkeyName(L"alt+f5") == HotkeyPack(HKM_ALT, 0x74) && ParseHotkeyName(L"Ctrl+/") == HotkeyPack(HKM_CTRL, 0xBF));
        CHECK(ParseHotkeyName(L"Ctrl+Shift") == 0 && ParseHotkeyName(L"Foo+J") == 0 && ParseHotkeyName(L"") == 0);
        for (int k : {HotkeyPack(HKM_CTRL | HKM_ALT, 'P'), HotkeyPack(HKM_SHIFT, 0x7A), HotkeyPack(HKM_CTRL | HKM_SHIFT, 0xBC), HotkeyPack(HKM_ALT, 0x25)}) CHECK(ParseHotkeyName(HotkeyName(k)) == k);
        std::vector<std::wstring> bp;
        auto bs = ParseBindings(L"Ctrl+Shift+J = pipeline:Clean paste\nF6 = favorite\nJ = nope\nbad line\nCtrl+K = ", &bp);
        CHECK(bs.size() == 2 && bp.size() == 3 && bs[0].command == L"pipeline:Clean paste" && HotkeyVk(bs[1].packed) == 0x75);
    }
    // exports and backup generations
    {
        std::vector<ExportRow> rows = {{L"2026-12-21 08:00", L"text", L"chrome.exe", L"a, b", L"He said \"hi\",\nbye"}, {L"2026-12-21 09:00", L"link", L"", L"", L"x\ty\\z"}};
        CHECK(ExportCsv(rows) == L"time,kind,source,tags,text\r\n2026-12-21 08:00,text,chrome.exe,\"a, b\",\"He said \"\"hi\"\",\nbye\"\r\n2026-12-21 09:00,link,,,x\ty\\z\r\n");
        std::wstring js = ExportJson(rows);
        CHECK(js.find(L"\"text\": \"He said \\\"hi\\\",\\nbye\"") != std::wstring::npos && js.find(L"x\\ty\\\\z") != std::wstring::npos && js.front() == L'[' && ExportJson({}) == L"[\r\n]\r\n");
        std::vector<std::wstring> names = {L"FeatherClipboardManager-backup-20261221-083000.cmbackup", L"FeatherClipboardManager-backup-20261219-010000.cmbackup", L"FeatherClipboardManager-backup-20261220-120000.cmbackup",
                                           L"FeatherClipboardManager-backup-20261101-000000.cmbackup", L"notes.txt", L"FeatherClipboardManager-backup-2026.cmbackup"};
        auto del = GenerationsToDelete(names, 2);
        CHECK(del.size() == 2 && del[0] == L"FeatherClipboardManager-backup-20261219-010000.cmbackup" && del[1] == L"FeatherClipboardManager-backup-20261101-000000.cmbackup");
        CHECK(GenerationsToDelete(names, 10).empty() && IsBackupName(names[0]) && !IsBackupName(L"notes.txt") && !IsBackupName(names[5]));
    }

    std::printf("%d checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
