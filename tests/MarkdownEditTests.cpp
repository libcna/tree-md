#include <gtest/gtest.h>

#include "treemd/core/MarkdownEdit.hpp"

using namespace treemd::core::edit;

namespace
{
    /// The text with the selection marked: "[" and "]" around it, or "|" for a caret alone.
    std::string shown(const std::string& text, int anchor, int caret)
    {
        std::string result = text;
        if (anchor == caret)
            return result.insert(static_cast<std::size_t>(caret), "|");
        result.insert(static_cast<std::size_t>(std::max(anchor, caret)), "]");
        result.insert(static_cast<std::size_t>(std::min(anchor, caret)), "[");
        return result;
    }

    /// Runs an edit on a text whose selection is marked in the same way and shows the result so.
    template <typename Edit>
    std::string run(std::string marked, Edit edit)
    {
        int start = 0, end = 0;
        if (const auto bar = marked.find('|'); bar != std::string::npos)
        {
            marked.erase(bar, 1);
            start = end = static_cast<int>(bar);
        }
        else
        {
            const auto open = marked.find('{');
            marked.erase(open, 1);
            const auto close = marked.find('}');
            marked.erase(close, 1);
            start = static_cast<int>(open);
            end = static_cast<int>(close);
        }
        const Change change = edit(marked, start, end);
        return shown(apply(marked, change), change.anchor, change.caret);
    }

    auto inlineMarker(std::string_view marker)
    {
        return [marker](const std::string& text, int start, int end) { return toggleInline(text, start, end, marker); };
    }
    auto lines(LineKind kind)
    {
        return [kind](const std::string& text, int start, int end) { return toggleLines(text, start, end, kind); };
    }
    auto heading(int level)
    {
        return [level](const std::string& text, int start, int end) { return toggleHeading(text, start, end, level); };
    }
}

TEST(MarkdownEdit, BoldWrapsAndUnwraps)
{
    EXPECT_EQ(run("a {word} b", inlineMarker("**")), "a **[word]** b");
    EXPECT_EQ(run("a **{word}** b", inlineMarker("**")), "a [word] b");
    EXPECT_EQ(run("a {**word**} b", inlineMarker("**")), "a [word] b");
    EXPECT_EQ(run("a { word }b", inlineMarker("**")), "a  **[word]** b") << "blanks stay outside";
    EXPECT_EQ(run("a | b", inlineMarker("**")), "a **|** b");
    EXPECT_EQ(run("a **|** b", inlineMarker("**")), "a | b");
    EXPECT_EQ(run("{- [ ] item}", inlineMarker("**")), "- [ ] **[item]**") << "the marker of a list stays outside too";
    EXPECT_EQ(run("{# Title}", inlineMarker("*")), "# *[Title]*");
    EXPECT_EQ(run("{žluťoučký}", inlineMarker("~~")), "~~[žluťoučký]~~");
}

TEST(MarkdownEdit, ItalicIsNotConfusedWithBold)
{
    EXPECT_EQ(run("{word}", inlineMarker("*")), "*[word]*");
    EXPECT_EQ(run("*{word}*", inlineMarker("*")), "[word]");
    EXPECT_EQ(run("**{word}**", inlineMarker("*")), "***[word]***") << "bold text becomes bold and italic";
    EXPECT_EQ(run("***{word}***", inlineMarker("*")), "**[word]**");
    EXPECT_EQ(run("`{code}`", inlineMarker("`")), "[code]");
}

TEST(MarkdownEdit, ListsToggleOnTheLinesOfTheSelection)
{
    EXPECT_EQ(run("one\nt|wo\nthree", lines(LineKind::Bullet)), "one\n- t|wo\nthree");
    EXPECT_EQ(run("one\n- t|wo\nthree", lines(LineKind::Bullet)), "one\nt|wo\nthree");
    EXPECT_EQ(run("{one\ntwo}\nthree", lines(LineKind::Numbered)), "[1. one\n2. two]\nthree");
    EXPECT_EQ(run("{1. one\n2. two}", lines(LineKind::Bullet)), "[- one\n- two]") << "one kind of list replaces another";
    EXPECT_EQ(run("{- one\n\n- two}", lines(LineKind::Task)), "[- [ ] one\n\n- [ ] two]") << "blank lines are left alone";
    EXPECT_EQ(run("- [x] do|ne", lines(LineKind::Task)), "do|ne");
    EXPECT_EQ(run("  - nest|ed", lines(LineKind::Numbered)), "  1. nest|ed") << "the indent stays";
    EXPECT_EQ(run("|", lines(LineKind::Bullet)), "- |");
    EXPECT_EQ(run("{one\n}two", lines(LineKind::Bullet)), "[- one]\ntwo") << "a selection that ends at the start of a line does not mean it";
}

TEST(MarkdownEdit, QuotesGoAroundWhatIsThere)
{
    EXPECT_EQ(run("- it|em", lines(LineKind::Quote)), "> - it|em");
    EXPECT_EQ(run("> - it|em", lines(LineKind::Quote)), "- it|em");
}

TEST(MarkdownEdit, Headings)
{
    EXPECT_EQ(run("Ti|tle", heading(2)), "## Ti|tle");
    EXPECT_EQ(run("## Ti|tle", heading(2)), "Ti|tle");
    EXPECT_EQ(run("## Ti|tle", heading(3)), "### Ti|tle");
    EXPECT_EQ(run("#| Title", heading(1)), "|Title") << "a caret inside of the marker goes to the text";
    EXPECT_EQ(run("### Ti|tle", heading(0)), "Ti|tle");
    EXPECT_EQ(run("- it|em", heading(1)), "- # it|em");
    EXPECT_EQ(headingLevel("text\n## Two\nend", 8), 2);
    EXPECT_EQ(headingLevel("text\n## Two\nend", 2), 0);
}

TEST(MarkdownEdit, LinksAndBlocks)
{
    EXPECT_EQ(run("see {this}", insertLink), "see [this]([url])");
    EXPECT_EQ(run("see |", insertLink), "see [[text]](url)");
    EXPECT_EQ(run("{https://example.org}", insertLink), "[|](https://example.org)");
    EXPECT_EQ(run("text|", insertRule), "text\n\n---\n|");
    EXPECT_EQ(run("a\n|\nb", insertRule), "a\n\n---\n|\nb");
    EXPECT_EQ(run("|", insertCodeBlock), "```\n|\n```\n");
    EXPECT_EQ(run("{int x;}", insertCodeBlock), "```|\nint x;\n```\n");
    EXPECT_EQ(run("|", insertTable), "| [Column 1] | Column 2 |\n| --- | --- |\n|  |  |\n");
}

TEST(MarkdownEdit, EnterContinuesALists)
{
    const auto enter = [](const std::string& text, int caret, int) {
        const auto change = continueList(text, caret);
        return change ? *change : Change{caret, caret, "\n", caret + 1, caret + 1};
    };
    EXPECT_EQ(run("- one|", enter), "- one\n- |");
    EXPECT_EQ(run("  * one|", enter), "  * one\n  * |");
    EXPECT_EQ(run("9. nine|", enter), "9. nine\n10. |");
    EXPECT_EQ(run("- [x] done|", enter), "- [x] done\n- [ ] |");
    EXPECT_EQ(run("> quote|", enter), "> quote\n> |");
    EXPECT_EQ(run("- on|e", enter), "- on\n- |e");
    EXPECT_EQ(run("- one\n- |", enter), "- one\n|") << "an empty item ends the list";
    EXPECT_EQ(run("plain|", enter), "plain\n|");
    EXPECT_EQ(run("|- one", enter), "\n|- one") << "before the marker nothing is continued";
}

TEST(MarkdownEdit, IndentMovesLines)
{
    const auto in = [](const std::string& text, int start, int end) { return indent(text, start, end, false); };
    const auto out = [](const std::string& text, int start, int end) { return indent(text, start, end, true); };
    EXPECT_EQ(run("- it|em", in), "    - it|em");
    EXPECT_EQ(run("    - it|em", out), "- it|em");
    EXPECT_EQ(run("pla|in", in), "pla    |in") << "outside of a list blanks are typed";
    EXPECT_EQ(run("{a\nb}", in), "[    a\n    b]");
    EXPECT_EQ(run("  {a\n\tb}", out), "[a\nb]");
}

TEST(MarkdownEdit, TasksAreChecked)
{
    const std::string text = "- [ ] open";
    const auto change = toggleTask(text, 3);
    ASSERT_TRUE(change.has_value());
    EXPECT_EQ(apply(text, *change), "- [x] open");
    EXPECT_EQ(apply("- [X] open", *toggleTask("- [X] open", 3)), "- [ ] open");
    EXPECT_FALSE(toggleTask(text, 4).has_value());
    EXPECT_FALSE(toggleTask(text, 100).has_value());
}
