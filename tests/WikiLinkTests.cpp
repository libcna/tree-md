#include <gtest/gtest.h>

#include "core/WikiLink.hpp"

using namespace treemd;

TEST(WikiLinks, AreFoundWithTargetAndLabel)
{
    const std::string text = "See [[std::vector]] and [[ Some note | shown ]] here.";
    const auto links = scanWikiLinks(text);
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
    const auto links = scanWikiLinks("[[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11|vector]] [[0B9F6C1E-5A52-4D0E-9A53-0C1F5A2E7D11]]");
    ASSERT_EQ(links.size(), 2u);
    EXPECT_TRUE(links[0].byUuid());
    EXPECT_EQ(links[0].label, "vector");
    EXPECT_TRUE(links[1].byUuid());
}

TEST(WikiLinks, AreNotFoundInCode)
{
    EXPECT_TRUE(scanWikiLinks("`[[in a span]]` and ``[[in ` another]]``").empty());
    EXPECT_TRUE(scanWikiLinks("```cpp\nauto x = a[[0]];\n[[fenced]]\n```\n").empty());
    EXPECT_TRUE(scanWikiLinks("~~~\n[[fenced]]\n").empty()) << "a fence that is never closed runs to the end";
    EXPECT_EQ(scanWikiLinks("```\ncode\n```\n[[after]]").size(), 1u);
    EXPECT_EQ(scanWikiLinks("a ` lonely backtick and [[a link]]").size(), 1u);
    EXPECT_TRUE(scanWikiLinks("\\[[escaped]]").empty());
}

TEST(WikiLinks, NeedATargetOnOneLine)
{
    EXPECT_TRUE(scanWikiLinks("[[]] [[ ]] [[|label]]").empty());
    EXPECT_TRUE(scanWikiLinks("[[first\nsecond]]").empty());
    EXPECT_TRUE(scanWikiLinks("[[never closed").empty());
    const auto links = scanWikiLinks("[[a [[b]]");
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links[0].target, "b");
}

TEST(WikiLinks, WithAMarkEmbedTheirTarget)
{
    const auto links = scanWikiLinks("![[diagram.png]] and [[note]]!");
    ASSERT_EQ(links.size(), 2u);
    EXPECT_TRUE(links[0].embed);
    EXPECT_EQ(links[0].begin, 0u);
    EXPECT_FALSE(links[1].embed);
}

TEST(WikiLinks, AreWrittenAndRetargeted)
{
    EXPECT_EQ(formatWikiLink("a"), "[[a]]");
    EXPECT_EQ(formatWikiLink("a", "b"), "[[a|b]]");
    EXPECT_EQ(formatWikiLink("a", "a"), "[[a]]");
    EXPECT_TRUE(isLinkableTitle("std::vector<T>"));
    EXPECT_FALSE(isLinkableTitle("a|b"));
    EXPECT_FALSE(isLinkableTitle("a]b"));
    EXPECT_FALSE(isLinkableTitle(" "));
    EXPECT_FALSE(isLinkableTitle("0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11"));

    std::string text = "[[Old]], [[old|label]], `[[Old]]`, ![[Old]], [[Older]]";
    EXPECT_EQ(retargetWikiLinks(text, "Old", "New name"), 2);
    EXPECT_EQ(text, "[[New name]], [[New name|label]], `[[Old]]`, ![[Old]], [[Older]]");
}

TEST(WikiLinks, InTablesHaveAnEscapedBar)
{
    std::string text = "| [[Old\\|label]] | [[Old]] |";
    const auto links = scanWikiLinks(text);
    ASSERT_EQ(links.size(), 2u);
    EXPECT_EQ(links[0].target, "Old");
    EXPECT_EQ(links[0].label, "label");
    EXPECT_EQ(retargetWikiLinks(text, "old", "New"), 2);
    EXPECT_EQ(text, "| [[New\\|label]] | [[New]] |");
}

TEST(WikiLinks, HaveTheLongestTargetOfTheParser)
{
    EXPECT_EQ(scanWikiLinks("[[" + std::string(100, 'x') + "]]").size(), 1u);
    EXPECT_TRUE(scanWikiLinks("[[" + std::string(101, 'x') + "]]").empty());
}
