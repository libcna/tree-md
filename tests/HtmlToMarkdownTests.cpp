#include <gtest/gtest.h>

#include <cstdio>

#include "treemd/core/HtmlToMarkdown.hpp"
#include "treemd/core/Markdown.hpp"
#include "treemd/core/TableText.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace std::string_literals;

namespace
{
    std::string made(std::string_view page) { return html::toMarkdown(page).value_or("(plain)"); }
}

TEST(HtmlToMarkdown, TheBlocksOfAPage)
{
    EXPECT_EQ(made("<meta charset='utf-8'><h2 id=x>Title <a href=\"https://a.org/x?y=1&amp;z=2\">here</a></h2><p>One <b>two </b>three<br>four</p>\n<p>Next&nbsp;&euro;</p><hr>"),
              "## Title [here](https://a.org/x?y=1&z=2)\n\nOne **two** three  \nfour\n\nNext\u00A0\u20AC\n\n---");
    EXPECT_EQ(made("<ul><li>a<ul><li>b</li><li>c</li></ul></li><li><p>d</p></li></ul>"), "- a\n    - b\n    - c\n- d");
    EXPECT_EQ(made("<ol start=3><li>a<li>b</ol>"), "3. a\n4. b");
    EXPECT_EQ(made("<ul><li>a</li><ul><li>b</li></ul></ul>"), "- a\n    - b") << "as Google Docs and Word write it";
    EXPECT_EQ(made("<ul><li><p>a</p><p>b</p></li><li>c</li></ul>"), "- a\n\n    b\n\n- c");
    EXPECT_EQ(made("<ul><li><input type=checkbox checked> done</li><li><input type=checkbox> open</li></ul>"), "- [x] done\n- [ ] open");
    EXPECT_EQ(made("<blockquote><p>a</p><p>b</p></blockquote>"), "> a\n>\n> b");
    EXPECT_EQ(made("<p>x</p><pre><code class=\"language-cpp\">if (a &lt; b)\n    *p = 1;\n</code></pre>"), "x\n\n```cpp\nif (a < b)\n    *p = 1;\n```");
    EXPECT_EQ(made("<p>x</p><div class=\"highlight-source-python\"><pre><span>a</span> = 1</pre></div>"), "x\n\n```python\na = 1\n```");
    EXPECT_EQ(made("<p>Call <code>a|`b`</code></p>"), "Call `` a|`b` ``");
    EXPECT_EQ(made("<p><img src=\"https://a.org/p (1).png\" alt=\"a [b]\"><img src=\"data:image/png;base64,AAAA\"></p>"), "![a \\[b\\]](https://a.org/p%20%281%29.png)");
    EXPECT_EQ(made("<p>a<script>alert('<b>x</b>')</script><style>p{}</style><!-- <b>no</b> --><span style='display:none'>hidden</span> <i>b</i></p>"), "a *b*");
}

TEST(HtmlToMarkdown, StylesOfLetters)
{
    EXPECT_EQ(made("<b style=\"font-weight:normal;\" id=\"docs-internal-guid-1\"><p><span style=\"font-weight:400\">a </span><span style=\"font-weight:700\">b</span><span style=\"font-style:italic\"> c</span></p></b>"), "a **b** *c*");
    EXPECT_EQ(made("<p><strong><b>a</b></strong> <s>b</s> <em></em>c</p>"), "**a** ~~b~~ c");
    EXPECT_EQ(made("<h1><b>Bold</b></h1>"), "# Bold");
    EXPECT_EQ(made("<a href='javascript:alert(1)'><b>x</b></a><a href='#here'>y</a>"), "**x**y") << "no address that means nothing elsewhere";
}

TEST(HtmlToMarkdown, TablesOfASpreadsheet)
{
    // As Excel hands it over: the mark of the fragment is inside of the table.
    EXPECT_EQ(made("<html xmlns:o=\"x\"><head><style><!-- td {color:black} --></style></head><body><table border=0><!--StartFragment--><col width=64><tr height=20><td class=xl65>Name</td><td>Price</td></tr><tr><td>a|b</td><td align=right>1,5</td></tr>"
                   "<!--EndFragment--></table></body></html>"),
              "| Name | Price |\n| ---- | ----- |\n| a\\|b | 1,5   |");
    const auto merged = md::parse(made("<table><tr><th colspan=2>AB</th><th>C</th></tr><tr><td rowspan=2>1</td><td>2</td><td>3</td></tr><tr><td>4</td><td><p>5</p><p>6</p></td></tr></table>")).children;
    ASSERT_EQ(merged.size(), 1u);
    ASSERT_EQ(merged[0].children.size(), 3u);
    EXPECT_EQ(merged[0].columns, 3u);
    EXPECT_EQ(md::plainText(merged[0].children[2].children[1].spans), "4") << "below a cell that goes over two rows";
    EXPECT_EQ(made("<table><tr><td><h2>Only for the look</h2><p>Text</p></td><td><p>Side</p></td></tr></table>"), "## Only for the look\n\nText\n\nSide");
}

TEST(HtmlToMarkdown, WhatIsPlainStaysPlain)
{
    EXPECT_FALSE(html::toMarkdown("<meta charset='utf-8'><span>only words</span>"));
    EXPECT_FALSE(html::toMarkdown("<div>one</div><div>two * three</div>"));
    EXPECT_FALSE(html::toMarkdown(""));
    EXPECT_FALSE(html::toMarkdown("<html><body><pre># A text file\n- shown by a browser</pre></body></html>"));
    // Visual Studio Code.
    EXPECT_FALSE(html::toMarkdown("<meta charset='utf-8'><div style=\"color: #ccc;font-family: 'Droid Sans Mono', monospace;white-space: pre;\"><div><span style=\"color: #569cd6;font-weight: bold;\">int</span><span> a;</span></div></div>"));
}

TEST(HtmlToMarkdown, LettersKeepTheirMeaning)
{
    for (const std::string text : {"1. no list", "# no heading", "- no item", "a * b * c", "a_b_c _d_", "[x](y)", "<b>", "&amp;", "`code`", "~~no~~", "> no quotation", "back\\slash", "+ plus", "===", "2) two", "C:\\*.txt", "a < b && c"})
    {
        const auto parsed = md::parse(html::literal(text, true));
        ASSERT_EQ(parsed.children.size(), 1u) << text;
        EXPECT_EQ(parsed.children[0].kind, md::BlockKind::Paragraph) << text;
        EXPECT_EQ(md::plainText(parsed.children[0].spans), text);
        ASSERT_FALSE(parsed.children[0].spans.empty());
        for (const auto& span : parsed.children[0].spans)
            EXPECT_EQ(span.kind, md::SpanKind::Text) << text;
    }
    EXPECT_EQ(html::literal("snake_case 1.5 a-b (c)", true), "snake_case 1.5 a-b (c)") << "not more than needed";
}

TEST(HtmlToMarkdown, BrokenPagesDoNoHarm)
{
    std::string deep;
    for (int i = 0; i < 50'000; ++i)
        deep += "<div><b>";
    (void)html::toMarkdown(deep + "x");
    for (const std::string& page : {"<"s, "<a"s, "<a href=\"x"s, "</b>"s, "<table><tr><td>"s, "&;&#xFFFFFFFF;&#0;"s, "<!--"s, "<script>"s, "<td>x</td><p>"s, "a\0b"s, "<b>\xFF\xFE</b>"s, "<ul></ul><ol><ul>"s})
        (void)html::toMarkdown(page);
    const std::string whole = "<table><tr><td style='a:b'>&lt;<b>x</b><td><ul><li>y</ul></table><pre>z</pre>";
    for (std::size_t length = 0; length < whole.size(); ++length)
        (void)html::toMarkdown(std::string(whole.data(), length));
}

TEST(HtmlToMarkdown, TheClipboardOfWindows)
{
    const std::string head = "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:0000000152\r\nStartFragment:0000000124\r\nEndFragment:0000000132\r\n";
    const std::string page = "<html><body><b>x</b></body></html>";
    const std::string whole = "Version:0.9\r\nStartHTML:0000000055\r\nEndHTML:0000000089\r\n" + page;
    ASSERT_EQ(whole.find("<html>"), 55u);
    EXPECT_EQ(html::pageOfWindows(whole), page);
    EXPECT_EQ(html::pageOfWindows("Version:1.0\r\nStartHTML:-1\r\nEndHTML:-1\r\nStartFragment:0000000089\r\nEndFragment:0000000097\r\n<b>x</b>"), "<b>x</b>");
    EXPECT_EQ(html::pageOfWindows("nothing"), "");
    EXPECT_EQ(html::pageOfWindows(head.substr(0, 40)), "");
}

namespace
{
    /// "HTML Format" of a page in which "|" stands before and behind what was selected.
    std::string selectedIn(std::string page)
    {
        const auto begin = page.find('|');
        page.erase(begin, 1);
        const auto end = page.find('|');
        page.erase(end, 1);
        char head[200];
        const auto write = [&](std::size_t length) {
            return static_cast<std::size_t>(std::snprintf(head, sizeof head, "Version:0.9\r\nStartHTML:%010zu\r\nEndHTML:%010zu\r\nStartFragment:%010zu\r\nEndFragment:%010zu\r\n", length, length + page.size(), length + begin, length + end));
        };
        write(write(0));
        return head + page;
    }
    std::string pasted(const std::string& page) { return html::toMarkdown(html::pageOfWindows(selectedIn(page))).value_or("(plain)"); }
}

TEST(HtmlToMarkdown, OnlyWhatWasSelectedInWindows)
{
    EXPECT_EQ(html::pageOfWindows(selectedIn("<html><body><p>a</p>|<p><b>b</b></p>|<p>c</p></body></html>")), "<p><b>b</b></p>");
    EXPECT_EQ(pasted("<html><body><p>a</p><!--StartFragment-->|<p><b>b</b> x</p>|<!--EndFragment--><p>c</p></body></html>"), "**b** x");
    EXPECT_EQ(pasted("<html><body><p>a <b>x|y</b></p><p>b</p><p>c|d</p></body></html>"), "**y**\n\nb\n\nc") << "from the middle of one to the middle of another";
    EXPECT_EQ(pasted("<html><body><h1>a |word| b</h1></body></html>"), "(plain)") << "a word of a heading is no heading";
    EXPECT_EQ(pasted("<table><tr><td>a |word| b</td></tr></table>"), "(plain)");
    EXPECT_EQ(html::pageOfWindows(selectedIn("<p>a</p>||<p>b</p>")), "");
}

TEST(HtmlToMarkdown, ASelectionKeepsWhatHoldsForItsLetters)
{
    EXPECT_EQ(pasted("<body><p>a <b>x |bold| y</b> b</p></body>"), "**bold**");
    EXPECT_EQ(pasted("<body><p>a <em>x |slanted| y</em> <s>z</s></p></body>"), "*slanted*");
    EXPECT_EQ(pasted("<body><p>a <span style='font-weight:700'>x |bold| y</span></p></body>"), "**bold**");
    EXPECT_EQ(pasted("<body><p>a <a href='https://example.com/x'>see |this| page</a> b</p></body>"), "[this](https://example.com/x)");
    EXPECT_EQ(pasted("<body><p>a <code>f(|a_b|)</code> b</p></body>"), "`a_b`");
    EXPECT_EQ(pasted("<body><h2><a href='https://example.com/'><i>see |this| page</i></a></h2></body>"), "[*this*](https://example.com/)") << "all of them, but no heading";
    EXPECT_EQ(pasted("<body><ul><li><b>x |one| y</b></li></ul></body>"), "**one**") << "and no item";
    EXPECT_EQ(pasted("<body><p>a <b>x |y</b> and z| b</p></body>"), "**y** and z");
    EXPECT_EQ(pasted("<body><p>a |x <b>y| z</b> b</p></body>"), "x **y**");
    EXPECT_EQ(pasted("<body><p><b>a</b> <i>b</i> |word| <a href='https://example.com/'>c</a></p></body>"), "(plain)") << "what ends before it does not count";
}

TEST(HtmlToMarkdown, ASelectionKeepsItsListOrTable)
{
    EXPECT_EQ(pasted("<body><ul><li>a</li>|<li>b</li><li>c</li>|<li>d</li></ul></body>"), "- b\n- c");
    EXPECT_EQ(pasted("<body><ul><li>a|b</li><li>c</li>|<li>d</li></ul></body>"), "- b\n- c");
    EXPECT_EQ(pasted("<body><ul><li>o<ul><li>a</li>|<li>b</li>|</ul></li></ul></body>"), "- b") << "the inner one only";
    EXPECT_EQ(pasted("<table><tbody><tr><td>a</td><td>b</td></tr>|<tr><td>1</td><td>2</td></tr><tr><td>3</td><td>4</td></tr>|</tbody></table>"), html::toMarkdown("<table><tr><td>1</td><td>2</td></tr><tr><td>3</td><td>4</td></tr></table>").value_or(""));
    EXPECT_EQ(pasted("<table border=0>|<tr><td>1</td><td>2</td></tr>|</table>"), html::toMarkdown("<table><tr><td>1</td><td>2</td></tr></table>").value_or("")) << "as Excel writes it";
    EXPECT_EQ(html::pageOfWindows(selectedIn("<body><p>x</p><pre class='c'>a\n|b\n  c|\nd</pre></body>")), "<pre class='c'>b\n  c") << "blanks count in it";
}

TEST(TableText, WhatIsATableInAPlainText)
{
    EXPECT_TRUE(table::ofTabs("a\tb\n1\t2\n"));
    EXPECT_FALSE(table::ofTabs("a\tb\n")) << "one line may be anything";
    EXPECT_FALSE(table::ofTabs("\ta\n\tb\n")) << "indented";
    EXPECT_FALSE(table::ofTabs("a\tb\nc\n"));
    EXPECT_FALSE(table::ofTabs("a, b\nc, d\n"));
}

TEST(TableText, CsvOfSeveralPrograms)
{
    using Rows = table::Rows;
    EXPECT_EQ(table::readCsv("a,b\r\n1,\"x, \"\"y\"\"\nz\"\r\n"), (Rows{{"a", "b"}, {"1", "x, \"y\"\nz"}}));
    EXPECT_EQ(table::readCsv("name;price\nbread;32,50\nmilk;21,90"), (Rows{{"name", "price"}, {"bread", "32,50"}, {"milk", "21,90"}})) << "the comma is in the numbers";
    EXPECT_EQ(table::readCsv("a\tb\tc\n1\t\t3\n"), (Rows{{"a", "b", "c"}, {"1", "", "3"}}));
    EXPECT_EQ(table::readCsv("a,b,c\n1\n"), (Rows{{"a", "b", "c"}, {"1", "", ""}}));
    EXPECT_EQ(table::readCsv("only\none"), (Rows{{"only"}, {"one"}}));
    EXPECT_TRUE(table::readCsv("").empty());
    EXPECT_TRUE(table::readCsv("\n\n").empty());
    EXPECT_EQ(table::toMarkdown({{"a", "b"}, {"1"}}), "| a   | b   |\n| --- | --- |\n| 1   |     |\n");
    EXPECT_EQ(table::toMarkdown({}), "");
}

TEST(TableText, LettersOfOldPrograms)
{
    EXPECT_EQ(table::decoded("\xEF\xBB\xBF\u017Elu\u0165"), "\u017Elu\u0165");
    EXPECT_EQ(table::decoded("\xFF\xFE\x7E\x01l\0"s), "\u017El");
    EXPECT_EQ(table::decoded("\xFE\xFF\x01\x7E\0l"s), "\u017El");
    EXPECT_EQ(table::decoded("\x9Elu\x9Dou\xE8k\xFD"), "\u017Elu\u0165ou\u010Dk\u00FD") << "Windows-1250";
    EXPECT_EQ(table::decoded("\u017Elu\u0165"), "\u017Elu\u0165");
}
