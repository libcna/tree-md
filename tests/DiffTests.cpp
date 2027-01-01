#include <gtest/gtest.h>

#include <chrono>

#include "treemd/core/Diff.hpp"

using namespace treemd::core;

namespace
{
    std::string shown(std::string_view before, std::string_view after)
    {
        std::string text;
        for (const auto& line : diffLines(before, after))
            text += (line.kind == DiffLine::Kind::Same ? " " : line.kind == DiffLine::Kind::Added ? "+" : "-") + line.text + "|";
        return text;
    }
}

TEST(Diff, TellsLinesApart)
{
    EXPECT_EQ(shown("a\nb\nc", "a\nb\nc"), " a| b| c|");
    EXPECT_EQ(shown("a\nb\nc", "a\nx\nc"), " a|-b|+x| c|");
    EXPECT_EQ(shown("a\nb\nc\nd", "b\nc\ne\nd"), "-a| b| c|+e| d|");
    EXPECT_EQ(shown("", "a"), "+a|");
    EXPECT_EQ(shown("a", ""), "-a|");
    EXPECT_EQ(shown("", ""), "");
    EXPECT_EQ(shown("a\na\na", "a\na"), " a| a|-a|");
}

TEST(Diff, LongTextsDoNotTakeForever)
{
    std::string a, b;
    for (int i = 0; i < 20000; ++i)
    {
        a += "old " + std::to_string(i) + "\n";
        b += "new " + std::to_string(i) + "\n";
    }
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(diffLines(a, b).size(), 40001u);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(5));
}
