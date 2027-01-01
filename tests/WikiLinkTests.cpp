#include <gtest/gtest.h>

#include <functional>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

using namespace treemd::core;

TEST(WikiLinks, AreFoundWithTargetAndLabel)
{
    const std::string text = "See [[std::vector]] and [[ Some note | shown ]] here.";
    const auto links = treemd::core::scanWikiLinks(text);
    ASSERT_EQ(links.size(), 2u);
    EXPECT_EQ(links[0].target, "std::vector");
    EXPECT_TRUE(links[0].label.empty());
    EXPECT_EQ(text.substr(links[0].begin, links[0].end - links[0].begin), "[[std::vector]]");
    EXPECT_EQ(links[1].target, "Some note");
    EXPECT_EQ(links[1].label, "shown");
    EXPECT_EQ(links[1].text(), "shown");
    EXPECT_FALSE(links[1].byUuid());
}

TEST(WikiLinks, MayNameANoteByItsUuid)
{
    const auto links = treemd::core::scanWikiLinks("[[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11|vector]] [[0B9F6C1E-5A52-4D0E-9A53-0C1F5A2E7D11]]");
    ASSERT_EQ(links.size(), 2u);
    EXPECT_TRUE(links[0].byUuid());
    EXPECT_EQ(links[0].label, "vector");
    EXPECT_TRUE(links[1].byUuid());
}

TEST(WikiLinks, AreNotFoundInCode)
{
    EXPECT_TRUE(treemd::core::scanWikiLinks("`[[in a span]]` and ``[[in ` another]]``").empty());
    EXPECT_TRUE(treemd::core::scanWikiLinks("```cpp\nauto x = a[[0]];\n[[fenced]]\n```\n").empty());
    EXPECT_TRUE(treemd::core::scanWikiLinks("~~~\n[[fenced]]\n").empty()) << "a fence that is never closed runs to the end";
    EXPECT_EQ(treemd::core::scanWikiLinks("```\ncode\n```\n[[after]]").size(), 1u);
    EXPECT_EQ(treemd::core::scanWikiLinks("a ` lonely backtick and [[a link]]").size(), 1u);
    EXPECT_TRUE(treemd::core::scanWikiLinks("\\[[escaped]]").empty());
}

TEST(WikiLinks, NeedATargetOnOneLine)
{
    EXPECT_TRUE(treemd::core::scanWikiLinks("[[]] [[ ]] [[|label]]").empty());
    EXPECT_TRUE(treemd::core::scanWikiLinks("[[first\nsecond]]").empty());
    EXPECT_TRUE(treemd::core::scanWikiLinks("[[never closed").empty());
    const auto links = treemd::core::scanWikiLinks("[[a [[b]]");
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links[0].target, "b");
}

TEST(WikiLinks, ShowTheirTargetInPlaceBehindAMark)
{
    const std::string text = "![[diagram.png]] and [[note]]! ![[Note#Part|300]] `![[code]]` ![[a_b_c]] ![[*x*]] ![[]]\n\n| ![[cell\\|label]] | [[x]] |\n|---|---|\n";
    std::string found;
    for (const auto& link :treemd::core::scanWikiLinks(text))
    {
        found += (link.embed ? "!" : "") + link.target + (link.label.empty() ? "" : "|" + link.label) + ";";
        EXPECT_EQ(text.substr(link.begin, 2), "[[");
        EXPECT_EQ(text.substr(link.end - 2, 2), "]]");
        EXPECT_EQ(link.embed, link.begin > 0 && text[link.begin - 1] == '!');
    }
    EXPECT_EQ(found, "!diagram.png;note;!Note#Part|300;!a_b_c;!cell|label;x;");
}

TEST(WikiLinks, TellFilesFromNotes)
{
    const std::string uuid = "0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11";
    for (const std::string& each : {std::string("a.png"), std::string("my report.PDF"), std::string("a.tar.gz"), std::string("x.mp3"), uuid + "/README"})
        EXPECT_TRUE(treemd::core::looksLikeFile(each)) << each;
    for (const std::string& each : {std::string("Shopping"), std::string("Issue 1.2"), std::string("Mr. Brown"), std::string(".png"), std::string("End."), std::string("std::vector"), uuid, std::string("a.png#x")})
        EXPECT_FALSE(treemd::core::looksLikeFile(each)) << each;
    EXPECT_EQ(treemd::core::readFileOfNote(treemd::core::fileOfNote(uuid, "a b.png")), std::pair(uuid, std::string("a b.png")));
    EXPECT_FALSE(treemd::core::readFileOfNote("a/b.png"));
}

TEST(WikiLinks, AreWrittenAndRetargeted)
{
    EXPECT_EQ(treemd::core::formatWikiLink("a"), "[[a]]");
    EXPECT_EQ(treemd::core::formatWikiLink("a", "b"), "[[a|b]]");
    EXPECT_EQ(treemd::core::formatWikiLink("a", "a"), "[[a]]");
    EXPECT_TRUE(treemd::core::isLinkableTitle("std::vector<T>"));
    EXPECT_FALSE(treemd::core::isLinkableTitle("a|b"));
    EXPECT_FALSE(treemd::core::isLinkableTitle("a]b"));
    EXPECT_FALSE(treemd::core::isLinkableTitle(" "));
    EXPECT_FALSE(treemd::core::isLinkableTitle("0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11"));

    std::string text = "[[Old]], [[old|label]], `[[Old]]`, ![[Old]], [[Older]]";
    EXPECT_EQ(treemd::core::retargetWikiLinks(text, "Old", "New name"), 3);
    EXPECT_EQ(text, "[[New name]], [[New name|label]], `[[Old]]`, ![[New name]], [[Older]]");
}

TEST(WikiLinks, HaveTheTargetThatIsShown)
{
    // A list of targets as they are found, and as the parser shows them.
    const std::function<std::string(const std::vector<treemd::core::md::Span>&)> inSpans = [&](const std::vector<treemd::core::md::Span>& spans) {
        std::string found;
        for (const auto& span : spans)
            found += (span.kind == treemd::core::md::SpanKind::WikiLink ? (span.embed ? "!" : "") + treemd::core::utils::trim(span.target) + ";" : "") + inSpans(span.children);
        return found;
    };
    const std::function<std::string(const treemd::core::md::Block&)> inBlock = [&](const treemd::core::md::Block& block) {
        std::string found = inSpans(block.spans);
        for (const auto& child : block.children)
            found += inBlock(child);
        return found;
    };
    for (const std::string text : {"[[a\\_b]]", "![[a\\_b]]", "[[A&amp;B]]", "![[A&amp;B|c&amp;d]]", "![[&#381;ito]]", "[[a[1]]] x", "[[a\\]b]]", "[[a\\]]] x", "[[a]]] x", "![[a]]] x", "[[a\\\\|b]]", "![[ a  b ]]", "![[_x_]]", "![[*x*]]", "![[a*b]] ![[c*d]]",
                                   "![[www.a.org]]", "![[https://a.org]]", "![[a@b.org]]", "![[&foo;x]]", "**![[a]]** _![[b_c]]_", "![[a **b** c]]", "[x ![[a]] y](z)", "![[a]](b)", "![[a]][[b]]![[c]]", "`![[a]]` ![[b]]", "![[]] ![[a]] ![[ |x]] ![[b]]", "![[a ![[b]]", "!\\[[a]] ![[b]]", "![\\[a]]", "![[a\\]] b]]", "![[a\\]]] x", "![[a\\\\]] x", "![[a&#93;b]] [[c]]", "| a |\n|---|\n| ![[a\\_b\\|c]] [[d\\_e\\|f]] |"})
    {
        std::string found;
        for (const auto& link : treemd::core::scanWikiLinks(text))
        {
            found += (link.embed ? "!" : "") + link.target + ";";
            EXPECT_EQ(text.substr(link.begin, 2) + text.substr(link.end - 2, 2), "[[]]") << text;
        }
        EXPECT_EQ(found, inBlock(treemd::core::md::parse(text))) << text;
    }
    EXPECT_EQ(treemd::core::scanWikiLinks("![[]] ![[a]] ![[ |x]] ![[b]] ![[c ![[d]]").size(), 3u) << "those that are none hide no others";
    std::string embedded = "!\\[[a]] ![[a\\]]] ![[a]]";
    EXPECT_EQ(treemd::core::retargetWikiLinks(embedded, "a", "b") + treemd::core::retargetWikiLinks(embedded, "a]", "c"), 2);
    EXPECT_EQ(embedded, "!\\[[a]] ![[c]] ![[b]]") << "what is shown as text stays";
    std::string text = "[[a[1]]] [[a\\]]]";
    EXPECT_EQ(treemd::core::retargetWikiLinks(text, "a[1]", "b") + treemd::core::retargetWikiLinks(text, "a]", "c"), 2);
    EXPECT_EQ(text, "[[b]] [[c]]");
    EXPECT_TRUE(treemd::core::isReadInPlace("a_b & c") && treemd::core::isReadInPlace("a", "b c"));
    EXPECT_FALSE(treemd::core::isReadInPlace("a", "*b*"));
    for (const char* target : {"_x_", "*x*", "a&amp;b", "a\\_b", "www.a.org"})
        EXPECT_FALSE(treemd::core::isReadInPlace(target)) << target;
}

TEST(WikiLinks, InTablesHaveAnEscapedBar)
{
    std::string text = "| [[Old\\|label]] | [[Old]] |";
    const auto links = treemd::core::scanWikiLinks(text);
    ASSERT_EQ(links.size(), 2u);
    EXPECT_EQ(links[0].target, "Old");
    EXPECT_EQ(links[0].label, "label");
    EXPECT_EQ(treemd::core::retargetWikiLinks(text, "old", "New"), 2);
    EXPECT_EQ(text, "| [[New\\|label]] | [[New]] |");
}

TEST(WikiLinks, HaveTheLongestTargetOfTheParser)
{
    EXPECT_EQ(treemd::core::scanWikiLinks("[[" + std::string(100, 'x') + "]]").size(), 1u);
    EXPECT_TRUE(treemd::core::scanWikiLinks("[[" + std::string(101, 'x') + "]]").empty());
}

TEST(WikiLinks, MayNameAHeading)
{
    using Readings = std::vector<treemd::core::LinkReading>;
    const std::string uuid = "0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11";
    EXPECT_EQ(treemd::core::linkReadings("Note"), (Readings{{"Note", ""}}));
    EXPECT_EQ(treemd::core::linkReadings(" Note#One two "), (Readings{{"Note#One two", ""}, {"Note", "One two"}}));
    EXPECT_EQ(treemd::core::linkReadings("a#b#c"), (Readings{{"a#b#c", ""}, {"a#b", "c"}, {"a", "b#c"}})) << "the longest name first";
    EXPECT_EQ(treemd::core::linkReadings("#One"), (Readings{{"#One", ""}, {"", "One"}})) << "in the same note";
    EXPECT_EQ(treemd::core::linkReadings(uuid + "#One#Two"), (Readings{{uuid, "One#Two"}}));
    EXPECT_EQ(treemd::core::linkReadings("C##Intro"), (Readings{{"C##Intro", ""}, {"C#", "Intro"}}));
    for (const std::string name : {"C#", "Issue #12", "C# basics", "a#", "#", "##", ""})
        EXPECT_EQ(treemd::core::linkReadings(name), (Readings{{name, ""}})) << name;
    EXPECT_TRUE(treemd::core::scanWikiLinks("[[" + uuid + "#One]]").at(0).byUuid());
    EXPECT_EQ(treemd::core::linkableHeading("## The [list] a|b  \\ end "), "The list a b end");
    EXPECT_EQ(treemd::core::linkTarget("a", "b"), "a#b");
    EXPECT_EQ(treemd::core::linkTarget("a", ""), "a");
}

TEST(RawLinks, HaveNothingButAName)
{
    const auto names = [](const std::string& text) {
        std::vector<std::string> result;
        for (const auto& link : treemd::core::scanWikiLinks(text))
            result.push_back(treemd::core::isRawTarget(link.target) ? treemd::core::nameInRaw(link.target) : "plain " + link.target);
        return result;
    };
    using Names = std::vector<std::string>;
    EXPECT_EQ(names("[[[[[]]]]] [[[[||]]]] [[[[|]]]] [[[[std::map::operator[]]]]]"), (Names{"[]", "||", "|", "std::map::operator[]"}));
    EXPECT_EQ(names("[[[[ a|b#c ]]]], [[plain]]"), (Names{"a|b#c", "plain plain"}));
    EXPECT_EQ(names("[[[[[[x]]]]]]"), (Names{"[[x]]"}));
    EXPECT_EQ(names("[[[[ open [[[[||]]]]"), (Names{"||"}));
    EXPECT_EQ(names("`[[[[||]]]]` and\n\n```\n[[[[||]]]]\n```\n"), Names());
    EXPECT_EQ(names("[[[[]]]] [[[[ ]]]] [[[[a\nb]]]]"), Names());
    EXPECT_EQ(names("[[[[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11]]]]"), (Names{"plain 0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11"})) << "no identifier in a raw link";
    EXPECT_EQ(names("[[[[" + std::string(96, 'x') + "]]]]").size(), 1u);
    EXPECT_EQ(names("[[[[" + std::string(97, 'x') + "]]]]"), (Names{"plain " + std::string(97, 'x')}));
    const std::string text = "Žluť [[[[[]]]]].";
    const auto link = treemd::core::scanWikiLinks(text).at(0);
    EXPECT_EQ(text.substr(link.begin, link.end - link.begin), "[[[[[]]]]]");
    EXPECT_EQ(link.text(), "[]");
    EXPECT_FALSE(link.byUuid());
    EXPECT_EQ(treemd::core::linkReadings(link.target), (std::vector<treemd::core::LinkReading>{{"[]", ""}}));
    EXPECT_EQ(treemd::core::linkReadings(treemd::core::rawTarget("a#b")), (std::vector<treemd::core::LinkReading>{{"a#b", ""}})) << "and no heading";
}

TEST(RawLinks, AreWrittenOnlyWhereTheyAreNeeded)
{
    for (const std::string name : {"std::vector", "#include", "# (stringizing operator)", "*", "&", "~", "'", "C#", "<iostream>", "<=>", "{}", "a \\ b"})
        EXPECT_EQ(treemd::core::targetOfName(name), name);
    for (const std::string name : {"[]", "|", "||", "[", "]", "std::map::operator[]", "a\\"})
    {
        EXPECT_EQ(treemd::core::targetOfName(name), treemd::core::rawTarget(name));
        const auto links = treemd::core::scanWikiLinks("| x | " + treemd::core::formatWikiLink(treemd::core::targetOfName(name)) + " |");
        ASSERT_EQ(links.size(), 1u) << name;
        EXPECT_EQ(treemd::core::nameInRaw(links[0].target), name);
    }
    EXPECT_EQ(treemd::core::targetOfName("0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11"), "");
    EXPECT_EQ(treemd::core::targetOfName("a]]]]b"), "");
    EXPECT_EQ(treemd::core::targetOfName(""), "");
    std::string text = "[[Or]], `[[Or]]`";
    EXPECT_EQ(treemd::core::retargetWikiLinks(text, "or", treemd::core::rawTarget("||")), 1);
    EXPECT_EQ(text, "[[[[||]]]], `[[Or]]`");
    EXPECT_EQ(treemd::core::retargetWikiLinks(text, treemd::core::rawTarget("||"), "Or"), 1);
    EXPECT_EQ(text, "[[Or]], `[[Or]]`");
}
