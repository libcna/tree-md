#include <gtest/gtest.h>

#include "treemd/core/Markdown.hpp"

using namespace treemd::core::md;

TEST(Markdown, BlocksOfADocument)
{
    const Block document = parse("# Title\n\nA paragraph\nof two lines.\n\n---\n\n> quoted\n\n```cpp\nint x;\n```\n");
    ASSERT_EQ(document.children.size(), 5u);
    EXPECT_EQ(document.children[0].kind, BlockKind::Heading);
    EXPECT_EQ(document.children[0].level, 1);
    EXPECT_EQ(plainText(document.children[0].spans), "Title");
    EXPECT_EQ(document.children[1].kind, BlockKind::Paragraph);
    EXPECT_EQ(plainText(document.children[1].spans), "A paragraph of two lines.");
    EXPECT_EQ(document.children[2].kind, BlockKind::Rule);
    EXPECT_EQ(document.children[3].kind, BlockKind::Quote);
    ASSERT_EQ(document.children[3].children.size(), 1u);
    EXPECT_EQ(document.children[4].kind, BlockKind::CodeBlock);
    EXPECT_EQ(document.children[4].info, "cpp");
    EXPECT_EQ(document.children[4].text, "int x;");
}

TEST(Markdown, SpansOfAParagraph)
{
    const Block document = parse("plain **bold *both*** ~~gone~~ `code` [text](http://example.org \"tip\") &amp; &#x41;");
    ASSERT_EQ(document.children.size(), 1u);
    const auto& spans = document.children[0].spans;
    ASSERT_EQ(spans.size(), 9u);
    EXPECT_EQ(spans[0].text, "plain ");
    EXPECT_EQ(spans[1].kind, SpanKind::Strong);
    ASSERT_EQ(spans[1].children.size(), 2u);
    EXPECT_EQ(spans[1].children[1].kind, SpanKind::Emphasis);
    EXPECT_EQ(spans[3].kind, SpanKind::Strikethrough);
    EXPECT_EQ(spans[5].kind, SpanKind::Code);
    EXPECT_EQ(spans[5].text, "code");
    EXPECT_EQ(spans[7].kind, SpanKind::Link);
    EXPECT_EQ(spans[7].target, "http://example.org");
    EXPECT_EQ(spans[7].title, "tip");
    EXPECT_EQ(plainText(spans[7].children), "text");
    EXPECT_EQ(spans[8].text, " & A");
}

TEST(Markdown, ListsWithTasks)
{
    const std::string source = "- one\n- [ ] open\n- [x] done\n  1. nested\n";
    const Block document = parse(source);
    ASSERT_EQ(document.children.size(), 1u);
    const Block& list = document.children[0];
    EXPECT_EQ(list.kind, BlockKind::BulletList);
    ASSERT_EQ(list.children.size(), 3u);
    EXPECT_FALSE(list.children[0].task);
    ASSERT_EQ(list.children[0].children.size(), 1u);
    EXPECT_EQ(list.children[0].children[0].kind, BlockKind::Paragraph) << "the text of an item is a paragraph also in a tight list";
    EXPECT_TRUE(list.children[1].task);
    EXPECT_FALSE(list.children[1].checked);
    EXPECT_EQ(source[list.children[1].taskOffset], ' ');
    EXPECT_TRUE(list.children[2].checked);
    EXPECT_EQ(source[list.children[2].taskOffset], 'x');
    ASSERT_EQ(list.children[2].children.size(), 2u);
    EXPECT_EQ(list.children[2].children[1].kind, BlockKind::OrderedList);
}

TEST(Markdown, Tables)
{
    const Block document = parse("| Name | Count |\n| :--- | ---: |\n| a | 1 |\n| b | 2 |\n");
    ASSERT_EQ(document.children.size(), 1u);
    const Block& table = document.children[0];
    EXPECT_EQ(table.kind, BlockKind::Table);
    EXPECT_EQ(table.columns, 2u);
    ASSERT_EQ(table.children.size(), 3u);
    EXPECT_TRUE(table.children[0].header);
    EXPECT_FALSE(table.children[1].header);
    ASSERT_EQ(table.children[1].children.size(), 2u);
    EXPECT_EQ(table.children[1].children[0].align, Align::Left);
    EXPECT_EQ(table.children[1].children[1].align, Align::Right);
    EXPECT_EQ(plainText(table.children[2].children[1].spans), "2");
}

TEST(Markdown, LinksBetweenNotes)
{
    const Block document = parse("[[std::vector]] [[target|label]] ![[image.png]] `[[code]]`");
    const auto& spans = document.children.at(0).spans;
    ASSERT_GE(spans.size(), 6u);
    EXPECT_EQ(spans[0].kind, SpanKind::WikiLink);
    EXPECT_EQ(spans[0].target, "std::vector");
    EXPECT_EQ(plainText(spans[0].children), "std::vector");
    EXPECT_EQ(spans[2].target, "target");
    EXPECT_EQ(plainText(spans[2].children), "label");
    EXPECT_EQ(spans[3].text, " ") << "the mark of an embedded link is no text";
    EXPECT_TRUE(spans[4].embed);
    EXPECT_EQ(spans[4].target, "image.png");
    EXPECT_EQ(spans[6].kind, SpanKind::Code);
}

TEST(Markdown, SignsBehindABackslashEmbedNothing)
{
    const std::function<std::string(const std::vector<Span>&)> embedded = [&](const std::vector<Span>& spans) {
        std::string found;
        for (const auto& span : spans)
        {
            EXPECT_TRUE(span.literal.empty()) << "it is of no use to anybody else";
            found += (span.kind == SpanKind::WikiLink && span.embed ? span.target + ";" : "") + embedded(span.children);
        }
        return found;
    };
    const auto isText = [&](const std::string& source, const std::string& shown) {
        const Block document = parse(source);
        EXPECT_EQ(embedded(document.children.at(0).spans), "") << source;
        EXPECT_EQ(plainText(document.children.at(0).spans), shown) << source;
    };
    for (const char* source : {"!\\[[a]]", "![\\[a]]", "!\\[\\[a]]", "\\!\\[[a]]", "![[a\\]]", "![[a]\\]", "\\!\\[\\[a\\]\\]", "!&#91;[a]]"})
        isText(source, "![[a]]");
    isText("**x !\\[[a]]** ![b \\[](c)", "x ![[a]] b [");
    // Here such signs belong to the name or to the text around, or the backslash is a sign of the text itself.
    for (const auto& [source, targets] : std::vector<std::pair<std::string, std::string>>{{"\\\\![[a]]", "a;"}, {"!\\[[a]] ![[b]]", "b;"}, {"![[a]] !\\[[b]] ![[c]] !\\[[d]] ![[e]]", "a;c;e;"}, {"![[a\\_b]]", "a_b;"}, {"![[a\\]b]]", "a]b;"}, {"![[a\\]]]", "a];"}, {"![[a&#93;b]]", "a]b;"}, {"![[a|b \\] c]]", "a;"}})
        EXPECT_EQ(embedded(parse(source).children.at(0).spans), targets) << source;
    const Block table = parse("| x |\n|---|\n| !\\[[a]] ![[b]] |");
    EXPECT_EQ(embedded(table.children.at(0).children.at(1).children.at(0).spans), "b;");
}

TEST(Markdown, ImagesAndPlainAddresses)
{
    const Block document = parse("![a cat](attachment:cat.png) https://example.org vector<int> <b>bold</b>");
    const auto& spans = document.children.at(0).spans;
    EXPECT_EQ(spans[0].kind, SpanKind::Image);
    EXPECT_EQ(spans[0].target, "attachment:cat.png");
    EXPECT_EQ(plainText(spans[0].children), "a cat");
    EXPECT_EQ(spans[2].kind, SpanKind::Link);
    EXPECT_EQ(spans[2].target, "https://example.org");
    EXPECT_EQ(plainText(spans), "a cat https://example.org vector<int> bold");
}

TEST(Markdown, TablesInHtml)
{
    // What pandoc writes for a table; "~700" must not strike anything out.
    const Block document = parse("#### Colours\n\n<table>\n<thead>\n<tr class=\"header\">\n<th>Color</th>\n<th align=\"right\">Wave</th>\n</tr>\n</thead>\n<tbody>\n"
                                 "<tr class=\"odd\">\n<td>Red</td>\n<td>~700</td>\n</tr>\n<tr>\n<td>a &lt; <b>b</b> c</td>\n<td><p>~550</p></td>\n</tr>\n</tbody>\n</table>\n\n## After\n");
    ASSERT_EQ(document.children.size(), 3u);
    const Block& table = document.children[1];
    ASSERT_EQ(table.kind, BlockKind::Table);
    EXPECT_EQ(table.columns, 2u);
    ASSERT_EQ(table.children.size(), 3u);
    EXPECT_TRUE(table.children[0].header);
    ASSERT_EQ(table.children[0].children.size(), 2u);
    EXPECT_TRUE(table.children[0].children[0].header);
    EXPECT_EQ(table.children[0].children[1].align, Align::Right);
    EXPECT_FALSE(table.children[1].header);
    ASSERT_EQ(table.children[1].children[1].spans.size(), 1u);
    EXPECT_EQ(plainText(table.children[1].children[1].spans), "~700");
    EXPECT_EQ(plainText(table.children[2].children[0].spans), "a < b c");
    EXPECT_EQ(table.children[2].children[0].spans[1].kind, SpanKind::Strong);
    EXPECT_EQ(document.children[2].kind, BlockKind::Heading);
}

TEST(Markdown, OtherHtml)
{
    Block document = parse("one<br>two <a href=\"http://x.org\">link *a* </a> *x <b>y* z</b>\n");
    const auto& spans = document.children.at(0).spans;
    EXPECT_EQ(spans[1].kind, SpanKind::LineBreak);
    EXPECT_EQ(spans[3].kind, SpanKind::Link);
    EXPECT_EQ(spans[3].target, "http://x.org");
    EXPECT_EQ(plainText(spans), "one two link a  x y z") << "tags that cross each other lose no text";

    document = parse("<ul><li>a<li>b <i>c</i></ul><pre>x &lt; y\n  z</pre><!-- gone --><script>gone</script><p>End<hr>");
    ASSERT_EQ(document.children.size(), 4u);
    EXPECT_EQ(document.children[0].children.size(), 2u);
    EXPECT_EQ(document.children[1].text, "x < y\n  z");
    EXPECT_EQ(plainText(document.children[2].spans), "End");
    EXPECT_EQ(document.children[3].kind, BlockKind::Rule);

    for (const char* broken : {"<table><td>x", "<table>", "</table></td>", "<td>x</td>", "<li>x", "<a href=\"x", "<div><b>x\n\n</b>y", "<table><tr><td><table><tr><td>x</table>y</table>", "<"})
        EXPECT_NO_THROW((void)parse(broken)) << broken;
}

TEST(Markdown, LinksInTables)
{
    const Block document = parse("| A | B |\n| --- | --- |\n| [[Old\\|label]] | x |\n");
    const auto& row = document.children.at(0).children.at(1);
    ASSERT_EQ(row.children.size(), 2u);
    const auto& link = row.children[0].spans.at(0);
    EXPECT_EQ(link.kind, SpanKind::WikiLink);
    EXPECT_EQ(link.target, "Old");
    EXPECT_EQ(plainText(link.children), "label");
    EXPECT_EQ(parse("[[" + std::string(100, 'x') + "]]").children.at(0).spans.at(0).kind, SpanKind::WikiLink);
    EXPECT_EQ(parse("[[" + std::string(101, 'x') + "]]").children.at(0).spans.at(0).kind, SpanKind::Text);
}

TEST(Markdown, RawLinks)
{
    const Block document = parse("| A | B |\n| --- | --- |\n| [[[[||]]]] | `[[[[||]]]]` |\n\nSee *[[[[[]]]]]* and [[[[x\n\n    [[[[code]]]]\n");
    const auto& row = document.children.at(0).children.at(1);
    ASSERT_EQ(row.children.size(), 2u) << "the bars of the name part no cells";
    const auto& link = row.children[0].spans.at(0);
    EXPECT_EQ(link.kind, SpanKind::WikiLink);
    EXPECT_EQ(link.target, "[[||]]");
    EXPECT_EQ(plainText(link.children), "||");
    const auto& inItalics = document.children.at(1).spans.at(1).children.at(0);
    EXPECT_EQ(inItalics.kind, SpanKind::WikiLink);
    EXPECT_EQ(plainText(inItalics.children), "[]");
    EXPECT_EQ(plainText(document.children.at(1).spans), "See [] and [[[[x");
    EXPECT_EQ(document.children.at(2).text, "[[[[code]]]]");
}

TEST(Markdown, BracketsInAddressesAreNoRawLinks)
{
    const auto spans = parse("[a](https://example.org/[[[[value]]]]/b \"[[[[t]]]]\") ![p](</[[[[v|w]]]].png>) <https://example.org/[[[[c]]]]> [[[[||]]]] [r]\n\n[r]: /[[[[ref]]]]\n").children.at(0).spans;
    std::vector<std::string> targets;
    for (const auto& span : spans)
        if (span.kind != SpanKind::Text)
            targets.push_back(span.target + span.title);
    EXPECT_EQ(targets, (std::vector<std::string>{"https://example.org/[[[[value]]]]/b[[[[t]]]]", "/[[[[v|w]]]].png", "https://example.org/[[[[c]]]]", "[[||]]", "/[[[[ref]]]]"}));
    EXPECT_EQ(parse("```[[[[lang]]]]\nx\n```\n").children.at(0).info, "[[[[lang]]]]");
    EXPECT_EQ(parse("<a href=\"/[[[[v]]]]\">x</a>").children.at(0).spans.at(0).target, "/[[[[v]]]]");
}

TEST(Markdown, Outline)
{
    const auto headings = outline(parse("# One\ntext\n## Two *b*\n> ### Three\n"));
    ASSERT_EQ(headings.size(), 3u);
    EXPECT_EQ(headings[1].level, 2);
    EXPECT_EQ(headings[1].text, "Two b");
    EXPECT_EQ(headings[2].text, "Three");
}

TEST(Markdown, EmptyAndOddInput)
{
    EXPECT_TRUE(parse("").children.empty());
    EXPECT_NO_THROW((void)parse("*** ___ [[ ]] ![](  ) | | |\n|-|\n\x01\xff"));
}

TEST(MarkdownBlocks, KnowWhereTheyBegin)
{
    const std::string text = "# One\n\n- a\n- b\n\n<p>html</p>\n\n| x |\n| - |\n| y |\n";
    const auto document = treemd::core::md::parse(text);
    ASSERT_EQ(document.children.size(), 4u);
    EXPECT_EQ(document.children[0].place.offset, text.find("One"));
    EXPECT_EQ(document.children[1].place.offset, text.find("a\n"));
    EXPECT_EQ(document.children[2].place.offset, text.find("<p>"));
    EXPECT_EQ(document.children[3].place.offset, text.find("x |"));
    EXPECT_EQ(treemd::core::md::parse("\n\n" + text), document) << "the place does not make them different";
}

TEST(MarkdownOutline, KnowsWhereTheHeadingsAre)
{
    const std::string text = "# One\n\ntext\n\n> ## Two\n\n- a\n\n  ### Three\n\n```\n# no\n```\n\nFour\n====\n";
    const auto headings = treemd::core::md::outline(treemd::core::md::parse(text));
    ASSERT_EQ(headings.size(), 4u);
    const char* const names[] = {"One", "Two", "Three", "Four"};
    for (std::size_t i = 0; i < 4; ++i)
        EXPECT_EQ(headings[i].offset, text.find(names[i])) << names[i];
}

TEST(Headings, AreFoundAsLinksNameThem)
{
    const auto headings = outline(parse("# One\n\n## Same\n\n# Two\n\n## Same\n\n## C# `tips` [x]\n"));
    EXPECT_EQ(findHeading(headings, "one"), 0u);
    EXPECT_EQ(findHeading(headings, "same"), 1u);
    EXPECT_EQ(findHeading(headings, "Two#Same"), 3u);
    EXPECT_EQ(findHeading(headings, "C# tips x"), 4u);
    EXPECT_EQ(findHeading(headings, "Same#One"), std::nullopt);
    EXPECT_EQ(findHeading(headings, ""), std::nullopt);
    EXPECT_EQ(headingAnchors(headings), (std::vector<std::string>{"one", "same", "two", "same-1", "c-tips-x"}));
}
