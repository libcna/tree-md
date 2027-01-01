#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Tables of other programs: the text of a CSV file, and what a spreadsheet puts on the clipboard.
namespace treemd::core::table
{
    using Rows = std::vector<std::vector<std::string>>;

    /// Reads CSV. The separator is the one that fits: a tabulator, a semicolon, a comma or a bar. Cells in quotation marks may
    /// have separators and line ends. All rows get the same number of cells, and empty rows at the end go.
    [[nodiscard]] Rows readCsv(std::string_view text);
    /// The cells of a text that is surely a table: several lines, all with the same number of tabulators.
    [[nodiscard]] std::optional<Rows> ofTabs(std::string_view text);
    /// Cells of plain text for toMarkdown(): what has a meaning in markdown is shown as it is.
    [[nodiscard]] Rows literal(Rows rows);
    /// A table of markdown whose first row is its head and whose columns are below each other; empty without cells.
    [[nodiscard]] std::string toMarkdown(const Rows& rows);
    /// The text of a file as UTF-8: that has a mark of UTF-8 or UTF-16 at its beginning, is UTF-8, or else, as from older
    /// programs, Windows-1250.
    [[nodiscard]] std::string decoded(std::string_view bytes);
}
