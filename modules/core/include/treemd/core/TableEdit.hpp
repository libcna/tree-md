#pragma once

#include <optional>
#include <string_view>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/MarkdownEdit.hpp"

/// Editing the tables of a markdown text. Every change also writes the table anew with its columns below each other.
/// Positions are bytes, as in MarkdownEdit. Nothing is returned where the caret is in no table.
namespace treemd::core::edit
{
    enum class TableAction
    {
        Align,        ///< only puts the columns below each other
        NextCell,     ///< selects the next cell; behind the last one a row is added
        PreviousCell,
        RowAbove,
        RowBelow,
        DeleteRow,
        ColumnLeft,
        ColumnRight,
        DeleteColumn,
        MoveRowUp,
        MoveRowDown,
        MoveColumnLeft,
        MoveColumnRight,
        AlignLeft,
        AlignCenter,
        AlignRight
    };
    [[nodiscard]] bool isInTable(std::string_view text, int caret);
    [[nodiscard]] std::optional<Change> editTable(std::string_view text, int caret, TableAction action);
}
