#include <gtest/gtest.h>

#include "treemd/core/TableEdit.hpp"

using namespace treemd::core;
using treemd::core::edit::TableAction;

namespace
{
    /// Does an action at the "^" of a text; the selection is shown as "[...]", the caret alone as "^".
    std::string after(std::string text, TableAction action)
    {
        const auto caret = text.find('^');
        text.erase(caret, 1);
        const auto change = edit::editTable(text, static_cast<int>(caret), action);
        if (!change)
            return "no table";
        std::string result = edit::apply(text, *change);
        if (change->anchor == change->caret)
            return result.insert(static_cast<std::size_t>(change->caret), "^");
        result.insert(static_cast<std::size_t>(change->caret), "]");
        return result.insert(static_cast<std::size_t>(change->anchor), "[");
    }
}

TEST(TableEdit, ColumnsComeBelowEachOther)
{
    EXPECT_EQ(after("x\n\n|Name|N|\n|-|-:|\n|žluťoučký^|1|\n|a \\| b|200|\n\ny", TableAction::Align),
              "x\n\n| Name      |   N |\n| --------- | --: |\n| žluťoučký^ |   1 |\n| a \\| b    | 200 |\n\ny");
    EXPECT_EQ(after("a | b^\n--- | :---:\n1", TableAction::Align), "| a   |  b^  |\n| --- | :-: |\n1") << "the parser takes the last line for a row, but it has no bar";
}

TEST(TableEdit, TabGoesFromCellToCell)
{
    EXPECT_EQ(after("|^a|b|\n|---|---|\n|c|d|", TableAction::NextCell), "| a   | [b]   |\n| --- | --- |\n| c   | d   |");
    EXPECT_EQ(after("| a   | b^   |\n| --- | --- |\n| c   | d   |", TableAction::NextCell), "| a   | b   |\n| --- | --- |\n| [c]   | d   |") << "over the rule";
    EXPECT_EQ(after("| a   | b   |\n| --- | --- |\n| c   | d ^  |", TableAction::NextCell), "| a   | b   |\n| --- | --- |\n| c   | d   |\n| ^    |     |") << "a new row";
    EXPECT_EQ(after("| a   | b   |\n| --- | --- |\n| ^c   | d   |", TableAction::PreviousCell), "| a   | [b]   |\n| --- | --- |\n| c   | d   |");
    EXPECT_EQ(after("| ^a   | b   |\n| --- | --- |", TableAction::PreviousCell), "| [a]   | b   |\n| --- | --- |") << "there is nothing before the first one";
}

TEST(TableEdit, RowsAndColumnsComeAndGo)
{
    const std::string table = "| a   | b   |\n| --- | --- |\n| c^   | d   |\n| e   | f   |";
    EXPECT_EQ(after(table, TableAction::RowAbove), "| a   | b   |\n| --- | --- |\n| ^    |     |\n| c   | d   |\n| e   | f   |");
    EXPECT_EQ(after(table, TableAction::RowBelow), "| a   | b   |\n| --- | --- |\n| c   | d   |\n| ^    |     |\n| e   | f   |");
    EXPECT_EQ(after(table, TableAction::DeleteRow), "| a   | b   |\n| --- | --- |\n| e^   | f   |");
    EXPECT_EQ(after(table, TableAction::MoveRowDown), "| a   | b   |\n| --- | --- |\n| e   | f   |\n| c^   | d   |");
    EXPECT_EQ(after(table, TableAction::MoveRowUp), table) << "the head stays";
    EXPECT_EQ(after(table, TableAction::ColumnLeft), "|     | a   | b   |\n| --- | --- | --- |\n| ^    | c   | d   |\n|     | e   | f   |");
    EXPECT_EQ(after(table, TableAction::ColumnRight), "| a   |     | b   |\n| --- | --- | --- |\n| c   | ^    | d   |\n| e   |     | f   |");
    EXPECT_EQ(after(table, TableAction::DeleteColumn), "| b   |\n| --- |\n| d^   |\n| f   |");
    EXPECT_EQ(after(table, TableAction::MoveColumnRight), "| b   | a   |\n| --- | --- |\n| d   | c^   |\n| f   | e   |");
    EXPECT_EQ(after(table, TableAction::AlignRight), "|   a | b   |\n| --: | --- |\n|   c^ | d   |\n|   e | f   |");
    EXPECT_EQ(after("| a^ |\n| --- |", TableAction::DeleteColumn), "no table");
    EXPECT_EQ(after("| a^ |\n| --- |", TableAction::DeleteRow), "no table");
}

TEST(TableEdit, OnlyTablesAreTables)
{
    for (const char* text : {"a ^b", "", "a | b^\nc | d", "```\n| a^ | b |\n| - | - |\n| c | d |\n```", "| a | b |\n| - | - |\n| c | d |\n\n^after"})
    {
        std::string plain = text;
        auto caret = plain.find('^');
        if (caret == std::string::npos)
            caret = 0;
        else
            plain.erase(caret, 1);
        EXPECT_FALSE(edit::isInTable(plain, static_cast<int>(caret))) << text;
    }
    // Rows that are too long or too short lose nothing.
    EXPECT_EQ(after("|a^|\n|-|\n|b|more|\n", TableAction::Align), "| a^   |      |\n| --- | ---- |\n| b   | more |\n");
    // In a quotation and in a list what stands before the rows stays.
    EXPECT_EQ(after("> |a|b^|\n> |-|-|\n> |c|d|", TableAction::NextCell), "> | a   | b   |\n> | --- | --- |\n> | [c]   | d   |");
}

TEST(TableEdit, WhatStandsBelowATableIsNoPartOfIt)
{
    const std::string table = "|^a|b|\n|-|-|\n|c|d|\n", done = "| a   | [b]   |\n| --- | --- |\n| c   | d   |\n";
    for (const std::string below : {"> x | y", "# x | y", "- x | y", "1. x | y", "```\nx | y\n```", "> |x|y|\n> |-|-|", "---\nx | y"})
        EXPECT_EQ(after(table + below, TableAction::NextCell), done + below) << below;
    EXPECT_EQ(after("|a|b|\n|-|-|\n|c|d|\n> x^ | y", TableAction::NextCell), "no table");
    EXPECT_EQ(after("|a|b|\n|-|-|\n|c|d|\n# x^ | y", TableAction::Align), "no table");
    // Without a letter in the table the parser does not say where it is.
    EXPECT_EQ(after("|^||\n|-|-|\n> x | y", TableAction::Align), "| ^    |     |\n| --- | --- |\n> x | y");
    EXPECT_EQ(after("|^||\n|-|-|\n- x | y", TableAction::Align), "| ^    |     |\n| --- | --- |\n- x | y");
    // Out of a quotation.
    EXPECT_EQ(after("> |a^|b|\n> |-|-|\nx | y", TableAction::Align), "> | a^   | b   |\n> | --- | --- |\nx | y");
}

TEST(TableEdit, ATableMayBeginWithAnItemOfAList)
{
    EXPECT_EQ(after("- |a^|b|\n  |-|-|\n  |c|d|\n- x | y", TableAction::NextCell), "- | a   | [b]   |\n  | --- | --- |\n  | c   | d   |\n- x | y");
    EXPECT_EQ(after("12. |a|b|\n    |-|-|\n    |c^|d|", TableAction::RowBelow), "12. | a   | b   |\n    | --- | --- |\n    | c   | d   |\n    | ^    |     |");
}

TEST(TableEdit, AnEmptyTableInABlockOfCodeIsCode)
{
    for (const char* text : {"```\n|^||\n|-|-|\n|||\n```", "~~~\n|||\n|-|-|\n|^||\n~~~", "a\n\n    |^||\n    |-|-|\n", "- a\n\n  ```\n  |^||\n  |-|-|\n  ```", "<pre>\n|^||\n|-|-|\n</pre>"})
        for (const auto action : {TableAction::NextCell, TableAction::Align, TableAction::RowBelow})
            EXPECT_EQ(after(text, action), "no table") << text;
    // Outside of it an empty one is a table as before, also one of two.
    EXPECT_EQ(after("|^||\n|-|-|\n|||", TableAction::NextCell), "|     | ^    |\n| --- | --- |\n|     |     |");
    EXPECT_EQ(after("```\n|||\n|-|-|\n```\n\n|^||\n|-|-|", TableAction::Align), "```\n|||\n|-|-|\n```\n\n| ^    |     |\n| --- | --- |");
}
