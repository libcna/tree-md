#include "core/TableEdit.hpp"

#include <algorithm>
#include <vector>

#include "core/Util.hpp"

namespace treemd::edit
{
    namespace
    {
        using Row = std::vector<std::string>;

        struct Table
        {
            std::size_t begin = 0, end = 0; ///< in the text; the end is before the last line break
            std::string indent;             ///< what stands before every row, such as the blanks in a list
            std::vector<md::Align> aligns;
            std::vector<Row> rows; ///< the first one is the head
            std::size_t row = 0, column = 0; ///< where the caret is
        };

        std::pair<std::size_t, std::size_t> lineAt(std::string_view text, std::size_t at)
        {
            const auto before = at == 0 ? std::string_view::npos : text.rfind('\n', at - 1);
            return {before == std::string_view::npos ? 0 : before + 1, std::min(text.find('\n', at), text.size())};
        }

        /// How long the blanks and the marks of quotations are that stand before a row.
        std::size_t indentOf(std::string_view line) { return std::min(line.find_first_not_of(" \t>"), line.size()); }

        /// The places of the "|" that part cells: those behind a backslash do not.
        std::vector<std::size_t> bars(std::string_view line)
        {
            std::vector<std::size_t> places;
            for (std::size_t i = 0; i < line.size(); ++i)
                if (line[i] == '\\')
                    ++i;
                else if (line[i] == '|')
                    places.push_back(i);
            return places;
        }

        Row cells(std::string_view line)
        {
            Row result;
            std::size_t from = 0;
            const std::string trimmed = trim(line);
            const auto places = bars(trimmed);
            for (const std::size_t place : places)
            {
                if (place != 0)
                    result.push_back(trim(std::string_view(trimmed).substr(from, place - from)));
                from = place + 1;
            }
            if (from < trimmed.size())
                result.push_back(trim(std::string_view(trimmed).substr(from)));
            return result;
        }

        /// "| --- | :-: |": one or more "-" in every cell, with ":" at the ends.
        std::optional<std::vector<md::Align>> rule(std::string_view line)
        {
            if (line.find('-') == std::string_view::npos || line.find('|') == std::string_view::npos)
                return std::nullopt;
            std::vector<md::Align> result;
            for (const auto& cell : cells(line))
            {
                const bool left = !cell.empty() && cell.front() == ':', right = cell.size() > 1 && cell.back() == ':';
                const std::string middle = cell.substr(left ? 1 : 0, cell.size() - (left ? 1 : 0) - (right ? 1 : 0));
                if (middle.empty() || middle.find_first_not_of('-') != std::string::npos)
                    return std::nullopt;
                result.push_back(left && right ? md::Align::Center : left ? md::Align::Left : right ? md::Align::Right : md::Align::Default);
            }
            return result.empty() ? std::nullopt : std::optional(result);
        }

        std::optional<Table> tableAt(std::string_view text, int caret)
        {
            const std::size_t at = std::min(static_cast<std::size_t>(std::max(0, caret)), text.size());
            const auto isRow = [&](std::pair<std::size_t, std::size_t> line) { return !bars(text.substr(line.first, line.second - line.first)).empty(); };
            auto line = lineAt(text, at);
            if (!isRow(line))
                return std::nullopt;
            std::vector<std::pair<std::size_t, std::size_t>> lines{line};
            while (lines.front().first > 0)
            {
                const auto above = lineAt(text, lines.front().first - 1);
                if (!isRow(above))
                    break;
                lines.insert(lines.begin(), above);
            }
            while (lines.back().second < text.size())
            {
                const auto below = lineAt(text, lines.back().second + 1);
                if (!isRow(below))
                    break;
                lines.push_back(below);
            }
            // The rule is the second line of the table; lines with "|" may stand before the head.
            std::size_t head = lines.size();
            std::optional<std::vector<md::Align>> aligns;
            for (std::size_t i = 1; i < lines.size() && !aligns; ++i)
            {
                const std::string_view content = text.substr(lines[i].first, lines[i].second - lines[i].first);
                if ((aligns = rule(content.substr(indentOf(content)))))
                    head = i - 1;
            }
            if (!aligns || lines[head].first > at)
                return std::nullopt;
            // What looks like a table in a block of code is none: the parser knows.
            const auto hasTable = [&](const auto& self, const md::Block& block) -> bool {
                if (block.kind == md::BlockKind::Table && block.place.offset != md::SourcePlace::UNKNOWN && block.place.offset >= lines[head].first && block.place.offset <= lines.back().second)
                    return true;
                return std::ranges::any_of(block.children, [&](const md::Block& child) { return self(self, child); });
            };
            Table table;
            table.begin = lines[head].first;
            table.end = lines.back().second;
            const std::string_view first = text.substr(table.begin, table.end - table.begin);
            table.indent = first.substr(0, indentOf(first));
            bool empty = true; // a table without letters has no known place
            for (std::size_t i = head; i < lines.size(); ++i)
            {
                std::string_view content = text.substr(lines[i].first, lines[i].second - lines[i].first);
                const std::size_t indent = indentOf(content);
                content.remove_prefix(indent);
                const bool isRule = i == head + 1;
                if (at >= lines[i].first && at <= lines[i].second)
                {
                    table.row = isRule ? 0 : table.rows.size();
                    std::size_t passed = 0;
                    const std::size_t inLine = at - lines[i].first;
                    for (const std::size_t bar : bars(content))
                        passed += bar + indent < inLine;
                    const bool leading = !content.empty() && content.front() == '|';
                    table.column = passed == 0 || !leading ? passed : passed - 1;
                }
                if (isRule)
                    continue;
                table.rows.push_back(cells(content));
                for (const auto& cell : table.rows.back())
                    empty = empty && cell.empty();
            }
            if (!empty && !hasTable(hasTable, md::parse(text)))
                return std::nullopt;
            table.aligns = *aligns;
            // As many cells in every row as the head has; the parser drops those beyond, but no text may be lost here.
            std::size_t columns = table.aligns.size();
            for (const auto& row : table.rows)
                columns = std::max(columns, row.size());
            table.aligns.resize(columns, md::Align::Default);
            for (auto& row : table.rows)
                row.resize(columns);
            table.column = std::min(table.column, columns - 1);
            return table;
        }

        Change write(std::string_view text, const Table& table, bool selectCell)
        {
            std::vector<std::size_t> widths(table.aligns.size(), 3);
            for (const auto& row : table.rows)
                for (std::size_t i = 0; i < row.size(); ++i)
                    widths[i] = std::max(widths[i], static_cast<std::size_t>(countCharacters(row[i])));
            std::string result;
            int anchor = 0, caret = 0;
            for (std::size_t r = 0; r < table.rows.size(); ++r)
            {
                result += (r == 0 ? "" : "\n") + table.indent + "|";
                for (std::size_t i = 0; i < widths.size(); ++i)
                {
                    const std::string& cell = table.rows[r][i];
                    const std::size_t room = widths[i] - static_cast<std::size_t>(countCharacters(cell));
                    const std::size_t left = table.aligns[i] == md::Align::Right ? room : table.aligns[i] == md::Align::Center ? room / 2 : 0;
                    result += " " + std::string(left, ' ');
                    if (r == table.row && i == table.column)
                    {
                        anchor = static_cast<int>(result.size());
                        caret = anchor + static_cast<int>(cell.size());
                    }
                    result += cell + std::string(room - left, ' ') + " |";
                }
                if (r != 0)
                    continue;
                result += "\n" + table.indent + "|";
                for (std::size_t i = 0; i < widths.size(); ++i)
                {
                    std::string line(widths[i], '-');
                    if (table.aligns[i] == md::Align::Left || table.aligns[i] == md::Align::Center)
                        line.front() = ':';
                    if (table.aligns[i] == md::Align::Right || table.aligns[i] == md::Align::Center)
                        line.back() = ':';
                    result += " " + line + " |";
                }
            }
            const int begin = static_cast<int>(table.begin);
            // A table that is as it should be is not written, so that there is nothing to undo.
            if (text.substr(table.begin, table.end - table.begin) == result)
                return {begin, begin, "", begin + (selectCell ? anchor : caret), begin + caret};
            return {begin, static_cast<int>(table.end), std::move(result), begin + (selectCell ? anchor : caret), begin + caret};
        }
    }

    bool isInTable(std::string_view text, int caret) { return tableAt(text, caret).has_value(); }

    std::optional<Change> editTable(std::string_view text, int caret, TableAction action)
    {
        auto found = tableAt(text, caret);
        if (!found)
            return std::nullopt;
        Table& table = *found;
        auto& rows = table.rows;
        const std::size_t columns = table.aligns.size();
        const auto at = [](std::size_t place) { return static_cast<std::ptrdiff_t>(place); };
        const auto insertRow = [&](std::size_t place) {
            rows.insert(rows.begin() + at(place), Row(columns));
            table.row = place;
        };
        const auto insertColumn = [&](std::size_t place) {
            table.aligns.insert(table.aligns.begin() + at(place), md::Align::Default);
            for (auto& row : rows)
                row.insert(row.begin() + at(place), std::string());
            table.column = place;
        };
        const auto swapColumns = [&](std::size_t other) {
            std::swap(table.aligns[table.column], table.aligns[other]);
            for (auto& row : rows)
                std::swap(row[table.column], row[other]);
            table.column = other;
        };
        const auto swapRows = [&](std::size_t other) {
            std::swap(rows[table.row], rows[other]);
            table.row = other;
        };
        bool select = false;
        switch (action)
        {
        case TableAction::Align: break;
        case TableAction::NextCell:
            select = true;
            if (++table.column < columns)
                break;
            table.column = 0;
            if (++table.row == rows.size())
                insertRow(rows.size());
            break;
        case TableAction::PreviousCell:
            select = true;
            if (table.column > 0)
                --table.column;
            else if (table.row > 0)
            {
                --table.row;
                table.column = columns - 1;
            }
            break;
        case TableAction::RowAbove: insertRow(std::max<std::size_t>(1, table.row)); break; // nothing stands above the head
        case TableAction::RowBelow: insertRow(table.row + 1); break;
        case TableAction::DeleteRow:
            if (table.row == 0)
                return std::nullopt; // no table without a head
            rows.erase(rows.begin() + at(table.row));
            table.row = std::min(table.row, rows.size() - 1);
            break;
        case TableAction::ColumnLeft: insertColumn(table.column); break;
        case TableAction::ColumnRight: insertColumn(table.column + 1); break;
        case TableAction::DeleteColumn:
            if (columns == 1)
                return std::nullopt;
            table.aligns.erase(table.aligns.begin() + at(table.column));
            for (auto& row : rows)
                row.erase(row.begin() + at(table.column));
            table.column = std::min(table.column, columns - 2);
            break;
        case TableAction::MoveRowUp:
            if (table.row > 1)
                swapRows(table.row - 1);
            break;
        case TableAction::MoveRowDown:
            if (table.row > 0 && table.row + 1 < rows.size())
                swapRows(table.row + 1);
            break;
        case TableAction::MoveColumnLeft:
            if (table.column > 0)
                swapColumns(table.column - 1);
            break;
        case TableAction::MoveColumnRight:
            if (table.column + 1 < columns)
                swapColumns(table.column + 1);
            break;
        case TableAction::AlignLeft: table.aligns[table.column] = md::Align::Left; break;
        case TableAction::AlignCenter: table.aligns[table.column] = md::Align::Center; break;
        case TableAction::AlignRight: table.aligns[table.column] = md::Align::Right; break;
        }
        return write(text, table, select);
    }
}
