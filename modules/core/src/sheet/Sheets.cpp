#include "treemd/core/sheet/Sheets.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "treemd/core/sheet/SheetEvaluation.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::sheet
{
    using namespace treemd::core::utils;
    namespace
    {
        using Kind = Rule::Kind;
        using Test = Rule::Test;

        /// What stands in the database for each of them; never changed any more.
        template <typename E, std::size_t N>
        using Names = std::array<std::pair<E, const char*>, N>;
        constexpr Names<Kind, 8> KINDS{{{Kind::Any, "any"}, {Kind::Integer, "integer"}, {Kind::Decimal, "decimal"}, {Kind::Date, "date"}, {Kind::Time, "time"}, {Kind::List, "list"}, {Kind::Length, "length"}, {Kind::Custom, "custom"}}};
        constexpr Names<Test, 9> TESTS{{{Test::None, "none"}, {Test::Between, "between"}, {Test::NotBetween, "not-between"}, {Test::Equal, "equal"}, {Test::NotEqual, "not-equal"}, {Test::Greater, "greater"}, {Test::Less, "less"}, {Test::AtLeast, "at-least"}, {Test::AtMost, "at-most"}}};
        constexpr Names<Chart::Kind, 6> CHARTS{{{Chart::Kind::Bars, "bars"}, {Chart::Kind::StackedBars, "stacked-bars"}, {Chart::Kind::Lines, "lines"}, {Chart::Kind::Areas, "areas"}, {Chart::Kind::Pie, "pie"}, {Chart::Kind::Points, "points"}}};

        template <typename E, std::size_t N>
        const char* nameOf(const Names<E, N>& names, E which)
        {
            return std::ranges::find(names, which, &std::pair<E, const char*>::first)->second;
        }
        template <typename E, std::size_t N>
        E named(const Names<E, N>& names, const std::string& name)
        {
            const auto found = std::ranges::find_if(names, [&](const auto& each) { return each.second == name; });
            return found != names.end() ? found->first : names.front().first;
        }

        /// Each with a line end behind it, so that nothing at all and one empty value are not the same. Line ends in a value are
        /// written as "\r", which no cell has.
        std::string lines(const std::set<std::string>& values)
        {
            std::string text;
            for (std::string value : values)
            {
                std::ranges::replace(value, '\n', '\r');
                text += value + "\n";
            }
            return text;
        }
        std::set<std::string> linesOf(const std::string& text)
        {
            std::set<std::string> values;
            for (std::size_t from = 0, end; (end = text.find('\n', from)) != std::string::npos; from = end + 1)
            {
                std::string value = text.substr(from, end - from);
                std::ranges::replace(value, '\r', '\n');
                values.insert(std::move(value));
            }
            return values;
        }

        std::string numbers(const std::vector<int>& values)
        {
            std::vector<std::string> parts;
            for (const int value : values)
                parts.push_back(std::to_string(value));
            return join(parts, ",");
        }
        std::vector<int> numbersOf(const std::string& text, int most)
        {
            std::vector<int> values;
            for (const auto& part : split(text, ','))
                if (!part.empty() && part.size() < 6 && part.find_first_not_of("0123456789") == std::string::npos && std::stoi(part) < most)
                    values.push_back(std::stoi(part));
            return values;
        }

        /// The text of a cell may have several lines, with "\n" between them whatever the system, but no tabulators.
        std::string cellText(const std::string& text)
        {
            if (text.size() > MOST_BYTES)
                throw ModelError("The text is too long for a cell. It can have " + std::to_string(MOST_BYTES) + " bytes.");
            std::string result;
            for (std::size_t i = 0; i < text.size(); ++i)
                if (text[i] == '\r' || text[i] == '\n')
                    result += i > 0 && text[i] == '\n' && text[i - 1] == '\r' ? "" : "\n";
                else if (text[i] != '\0')
                    result += text[i] == '\t' ? ' ' : text[i];
            return result;
        }

        RowPtr shared(Row row)
        {
            while (!row.empty() && row.back().isEmpty())
                row.pop_back();
            return row.empty() ? nullptr : std::make_shared<const Row>(std::move(row));
        }

        void requireRoom(int count, int more, int most, const char* what)
        {
            if (more < 1)
                throw ModelError(std::string("There are no ") + what + " to be added.");
            if (count + more > most)
                throw ModelError(std::string("A sheet can have ") + std::to_string(most) + " " + what + ", and this one has " + std::to_string(count) + ".");
        }

        /// Where a row or a column is after others were removed; -1 if it is one of them.
        int without(int index, const std::set<int>& removed)
        {
            if (removed.contains(index))
                return -1;
            return index - static_cast<int>(std::distance(removed.begin(), removed.lower_bound(index)));
        }

        const Cell NO_CELL;
    }

    // --- the model ----------------------------------------------------------------------------------------------------

    std::vector<std::string> Rule::choices() const
    {
        std::vector<std::string> result;
        for (const auto& line : split(first, '\n'))
            if (const std::string choice = trim(line); !choice.empty() && std::ranges::find(result, choice) == result.end())
                result.push_back(choice);
        return result;
    }

    std::string problemOf(const Rule& rule)
    {
        const auto bound = [&](const std::string& text) -> std::string {
            const Value value = valueOf(trim(text));
            using Shape = Value::Shape;
            switch (rule.kind)
            {
            case Kind::Date:
                return value.isNumber() && (value.shape == Shape::Day || value.shape == Shape::Moment) ? "" : "'" + text + "' is no day. Write it as 2026-12-31 or 31.12.2026.";
            case Kind::Time: return value.isNumber() && value.shape == Shape::Time ? "" : "'" + text + "' is no time. Write it as 18:05.";
            case Kind::Length:
                return value.isNumber() && value.number >= 0 && value.number == static_cast<double>(static_cast<long long>(value.number)) ? "" : "'" + text + "' is no number of characters.";
            default: return value.isNumber() ? "" : "'" + text + "' is no number.";
            }
        };
        switch (rule.kind)
        {
        case Kind::Any: return {};
        case Kind::List: return rule.choices().empty() ? "The list needs at least one value." : "";
        case Kind::Custom: return isFormula(rule.first) ? problemOfFormula(rule.first) : "The condition is a formula, which begins with '=', such as =B2>A2.";
        default: break;
        }
        if (rule.test == Test::None)
            return {};
        if (const std::string problem = bound(rule.first); !problem.empty())
            return problem;
        return rule.test == Test::Between || rule.test == Test::NotBetween ? bound(rule.second) : std::string();
    }

    std::string describe(const Rule& rule)
    {
        std::string text;
        switch (rule.kind)
        {
        case Kind::Any: return "anything";
        case Kind::Integer: text = "a whole number"; break;
        case Kind::Decimal: text = "a number"; break;
        case Kind::Date: text = "a day"; break;
        case Kind::Time: text = "a time"; break;
        case Kind::Length: text = "a text with a number of characters"; break;
        case Kind::List:
        {
            const auto choices = rule.choices();
            for (std::size_t i = 0; i < choices.size() && i < 8; ++i)
                text += (i > 0 ? ", " : "") + choices[i];
            return "one of: " + text + (choices.size() > 8 ? ", …" : "");
        }
        case Kind::Custom: return "what fits the condition " + rule.first;
        }
        switch (rule.test)
        {
        case Test::None: return rule.kind == Kind::Length ? "a text" : text;
        case Test::Between: return text + " between " + rule.first + " and " + rule.second;
        case Test::NotBetween: return text + " not between " + rule.first + " and " + rule.second;
        case Test::Equal: return text + " equal to " + rule.first;
        case Test::NotEqual: return text + " other than " + rule.first;
        case Test::Greater: return text + " greater than " + rule.first;
        case Test::Less: return text + " less than " + rule.first;
        case Test::AtLeast: return text + " of at least " + rule.first;
        case Test::AtMost: return text + " of at most " + rule.first;
        }
        return text;
    }

    const Cell& Sheet::cell(const Place& place) const
    {
        if (place.row < 0 || place.row >= rowCount() || place.column < 0)
            return NO_CELL;
        const auto& row = rows[static_cast<std::size_t>(place.row)];
        return row && place.column < static_cast<int>(row->size()) ? (*row)[static_cast<std::size_t>(place.column)] : NO_CELL;
    }

    bool Sheet::hasContent() const
    {
        return !charts.empty() || std::ranges::any_of(rows, [](const RowPtr& row) { return row && std::ranges::any_of(*row, [](const Cell& cell) { return !cell.text.empty(); }); });
    }

    std::string Sheet::nameOf(int column) const
    {
        const std::string heading = trim(onOneLine(shownText(cell({0, column}).text)));
        return heading.empty() ? columnName(column) : heading;
    }

    std::vector<std::vector<std::string>> cellsOf(std::string_view text)
    {
        std::vector<std::vector<std::string>> rows{{""}};
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            std::string& cell = rows.back().back();
            const char c = text[i];
            if (c == '"' && cell.empty() && (i == 0 || text[i - 1] == '\t' || text[i - 1] == '\n'))
            {
                // Only if it ends right before the next cell; else the marks belong to the text.
                std::string inside;
                std::size_t at = i + 1;
                bool isClosed = false;
                for (; at < text.size() && !isClosed; ++at)
                    if (text[at] != '"')
                        inside += text[at];
                    else if (at + 1 < text.size() && text[at + 1] == '"')
                        inside += text[at++];
                    else
                        isClosed = true;
                if (isClosed && (at == text.size() || text[at] == '\t' || text[at] == '\n' || text[at] == '\r'))
                {
                    cell = inside;
                    i = at - 1;
                    continue;
                }
            }
            if (c == '\t')
                rows.back().emplace_back();
            else if (c == '\n')
                rows.push_back({""});
            else if (c != '\r')
                cell += c;
        }
        if (rows.size() > 1 && rows.back() == std::vector<std::string>{""})
            rows.pop_back(); // the end of the last line
        return rows;
    }

    std::string textOfCells(const std::vector<std::vector<std::string>>& rows)
    {
        std::string text;
        for (const auto& row : rows)
        {
            for (const auto& cell : row)
            {
                text += &cell == &row.front() ? "" : "\t";
                // As it is, unless it would be read as something else.
                if (!cell.starts_with('"') && cell.find_first_of("\t\r\n") == std::string::npos)
                {
                    text += cell;
                    continue;
                }
                text += '"';
                for (const char c : cell)
                    text += c == '"' ? std::string("\"\"") : std::string(1, c);
                text += '"';
            }
            text += &row == &rows.back() ? "" : "\n";
        }
        return text;
    }

    std::string movedText(const std::string& text, const Place& from, const Place& to)
    {
        const int rows = to.row - from.row, columns = to.column - from.column;
        return withReferences(text, [&](Reference& reference) {
            const auto move = [&](Reference::Point& point) {
                point.row += point.isRowFixed || reference.isColumns ? 0 : rows;
                point.column += point.isColumnFixed ? 0 : columns;
                return point.row >= 0 && point.row < MOST_ROWS && point.column >= 0 && point.column < MOST_COLUMNS;
            };
            const bool isFromThere = move(reference.from), isToThere = move(reference.to);
            return isFromThere && isToThere;
        });
    }

    // --- values -------------------------------------------------------------------------------------------------------

    namespace
    {
        bool isRowEmpty(const Sheet& sheet, int row)
        {
            const auto& cells = sheet.rows[static_cast<std::size_t>(row)];
            return !cells || std::ranges::all_of(*cells, [](const Cell& cell) { return cell.text.empty(); });
        }
        std::string shownBy(Calculator& calculator, int index, const Place& place)
        {
            const std::string& text = calculator.book()[static_cast<std::size_t>(index)]->cell(place).text;
            return isFormula(text) ? calculator.value(index, place).shown() : shownText(text);
        }

        bool passes(Test test, const Value& value, const Value& first, const Value& second)
        {
            switch (test)
            {
            case Test::None: return true;
            case Test::Between: return compare(value, std::min(first, second, [](const Value& a, const Value& b) { return a.number < b.number; })) >= 0 &&
                                       compare(value, std::max(first, second, [](const Value& a, const Value& b) { return a.number < b.number; })) <= 0;
            case Test::NotBetween: return !passes(Test::Between, value, first, second);
            case Test::Equal: return compare(value, first) == 0;
            case Test::NotEqual: return compare(value, first) != 0;
            case Test::Greater: return compare(value, first) > 0;
            case Test::Less: return compare(value, first) < 0;
            case Test::AtLeast: return compare(value, first) >= 0;
            case Test::AtMost: return compare(value, first) <= 0;
            }
            return true;
        }

        bool isAllowed(Calculator& calculator, int index, const Place& place, const Rule& rule)
        {
            using Shape = Value::Shape;
            const Value value = calculator.value(index, place);
            const bool isPlain = value.isNumber() && (value.shape == Shape::Plain || value.shape == Shape::Percent);
            const auto test = [&](const Value& what) { return passes(rule.test, what, valueOf(rule.first), valueOf(rule.second)); };
            switch (rule.kind)
            {
            case Kind::Any: return true;
            case Kind::Integer: return isPlain && nearlyEqual(value.number, std::round(value.number)) && test(value);
            case Kind::Decimal: return isPlain && test(value);
            case Kind::Date: return value.isNumber() && (value.shape == Shape::Day || value.shape == Shape::Moment) && test(value);
            case Kind::Time: return value.isNumber() && value.shape == Shape::Time && test(value);
            case Kind::Length: return test(Value::of(static_cast<double>(countCharacters(shownBy(calculator, index, place)))));
            case Kind::List:
            {
                const std::string shown = foldCase(trim(shownBy(calculator, index, place)));
                return std::ranges::any_of(rule.choices(), [&](const std::string& choice) {
                    const Value wanted = valueOf(choice);
                    return foldCase(choice) == shown || (wanted.isNumber() && value.isNumber() && nearlyEqual(wanted.number, value.number));
                });
            }
            case Kind::Custom:
            {
                const Value result = calculator.evaluate(movedText(rule.first, {1, place.column}, place), index, place);
                return (result.isNumber() || result.kind == Value::Kind::Boolean) && result.number != 0;
            }
            }
            return true;
        }

        std::string problemOf(Calculator& calculator, int index, const Place& place)
        {
            const Sheet& sheet = *calculator.book()[static_cast<std::size_t>(index)];
            if (place.row < 1 || place.row >= sheet.rowCount() || place.column < 0 || place.column >= sheet.columnCount())
                return {};
            const Rule& rule = sheet.columns[static_cast<std::size_t>(place.column)].rule;
            const std::string& text = sheet.cell(place).text;
            if (rule.isNone())
                return {};
            if (text.empty())
                return rule.allowsEmpty || isRowEmpty(sheet, place.row) ? "" : "The column '" + sheet.nameOf(place.column) + "' has no empty cells.";
            if (isAllowed(calculator, index, place, rule))
                return {};
            return "'" + onOneLine(shownBy(calculator, index, place)) + "' does not fit. The column '" + sheet.nameOf(place.column) + "' takes " + describe(rule) + ".";
        }
    }

    Calculator& Workbook::calculator() const
    {
        if (!calculator_ || calculator_->book() != book_)
            calculator_ = std::make_unique<Calculator>(book_);
        return *calculator_;
    }
    Workbook::~Workbook() = default;

    Value Workbook::value(int index, const Place& place) const { return calculator().value(index, place); }
    std::string Workbook::shown(int index, const Place& place) const { return shownBy(calculator(), index, place); }
    std::string Workbook::problemAt(int index, const Place& place) const { return problemOf(calculator(), index, place); }

    std::vector<int> shownRows(const Workbook& book, int index)
    {
        const Sheet& sheet = book.sheet(index);
        std::vector<int> rows, empty;
        for (int row = 1; row < sheet.rowCount(); ++row)
        {
            if (isRowEmpty(sheet, row))
            {
                empty.push_back(row);
                continue;
            }
            bool isShown = true;
            for (int column = 0; column < sheet.columnCount() && isShown; ++column)
                if (const auto& filter = sheet.columns[static_cast<std::size_t>(column)].filter)
                    isShown = filter->contains(book.shown(index, {row, column}));
            if (isShown)
                rows.push_back(row);
        }
        if (sheet.sort)
        {
            std::vector<std::pair<Value, int>> values;
            for (const int row : rows)
                values.emplace_back(book.value(index, {row, sheet.sort->column}), row);
            std::ranges::stable_sort(values, [isDescending = sheet.sort->isDescending](const auto& a, const auto& b) {
                if (a.first.isEmpty() || b.first.isEmpty())
                    return !a.first.isEmpty(); // empty ones last, whatever the order
                const int order = compareForOrder(a.first, b.first);
                return isDescending ? order > 0 : order < 0;
            });
            std::ranges::transform(values, rows.begin(), [](const auto& each) { return each.second; });
            rows.insert(rows.end(), empty.begin(), empty.end());
        }
        else if (std::ranges::any_of(sheet.columns, [](const Column& column) { return column.filter.has_value(); }))
            rows.insert(rows.end(), empty.begin(), empty.end());
        else
        {
            rows.insert(rows.end(), empty.begin(), empty.end());
            std::ranges::sort(rows); // the sheet as it is
        }
        return rows;
    }

    std::vector<std::pair<std::string, int>> valuesOf(const Workbook& book, int index, int column)
    {
        const Sheet& sheet = book.sheet(index);
        std::map<std::string, std::pair<Value, int>> found;
        for (int row = 1; row < sheet.rowCount(); ++row)
            if (!isRowEmpty(sheet, row))
            {
                auto& [value, count] = found[book.shown(index, {row, column})];
                value = book.value(index, {row, column});
                ++count;
            }
        std::vector<std::pair<std::string, std::pair<Value, int>>> all(found.begin(), found.end());
        std::ranges::stable_sort(all, [](const auto& a, const auto& b) { return compareForOrder(a.second.first, b.second.first) < 0; });
        std::vector<std::pair<std::string, int>> result;
        for (const auto& [text, each] : all)
            result.emplace_back(text, each.second);
        return result;
    }

    std::vector<int> lineCounts(const Workbook& book, int index, const std::vector<int>& rows, int most)
    {
        const Sheet& sheet = book.sheet(index);
        // A formula has a result of several lines only if there are some that it could have them from.
        std::optional<bool> areThere;
        const auto mayHave = [&] {
            if (!areThere)
                areThere = std::ranges::any_of(book.sheets(), [](const SheetPtr& each) {
                    return std::ranges::any_of(each->rows, [](const RowPtr& row) { return row && std::ranges::any_of(*row, [](const Cell& cell) { return cell.text.find('\n') != std::string::npos; }); });
                });
            return *areThere;
        };
        std::vector<int> counts;
        counts.reserve(rows.size());
        for (const int row : rows)
        {
            std::ptrdiff_t count = 1;
            if (const RowPtr& cells = sheet.rows[static_cast<std::size_t>(row)])
                for (std::size_t i = 0; i < cells->size() && count < most; ++i)
                {
                    const std::string& text = (*cells)[i].text;
                    if (isFormula(text) ? !mayHave() || !mayBeText(text) : text.find('\n') == std::string::npos)
                        continue;
                    if (const Place place{row, static_cast<int>(i)}; !book.value(index, place).isNumber())
                        count = std::max(count, 1 + std::ranges::count(book.shown(index, place), '\n'));
                }
            counts.push_back(static_cast<int>(std::min<std::ptrdiff_t>(count, most)));
        }
        return counts;
    }

    std::vector<Place> cellsWith(const Workbook& book, int index, const std::vector<int>& rows, const std::string& wanted)
    {
        std::vector<Place> found;
        const std::string key = searchKey(onOneLine(wanted));
        if (key.empty())
            return found;
        const Sheet& sheet = book.sheet(index);
        for (const int row : rows)
            for (int column = 0; column < sheet.columnCount(); ++column)
                if (const Place place{row, column}; !sheet.cell(place).text.empty() && searchKey(onOneLine(book.shown(index, place))).find(key) != std::string::npos)
                    found.push_back(place);
        return found;
    }

    // --- the database -------------------------------------------------------------------------------------------------

    Workbook::Workbook(Store& store, Id treeId) : store_(store), treeId_(treeId)
    {
        Database& database = store_.database();
        auto sheets = database.query("SELECT id, uuid, name, row_count, frozen_columns, sort_column, sort_descending FROM sheet WHERE tree_id = ? ORDER BY position, id", treeId);
        while (sheets.step())
        {
            const Id id = sheets.integer(0);
            Sheet sheet;
            sheet.uuid = sheets.text(1);
            sheet.name = sheets.text(2);
            sheet.rows.resize(static_cast<std::size_t>(std::clamp(sheets.number(3), 2, MOST_ROWS)));
            sheet.frozen = sheets.number(4);
            auto columns = database.query("SELECT width, rule_kind, rule_test, rule_first, rule_second, allow_empty, filter FROM sheet_column WHERE sheet_id = ? ORDER BY position", id);
            while (columns.step() && sheet.columnCount() < MOST_COLUMNS)
            {
                Column column;
                column.width = std::clamp(columns.number(0), LEAST_WIDTH, MOST_WIDTH);
                column.rule = {named(KINDS, columns.text(1)), named(TESTS, columns.text(2)), columns.text(3), columns.text(4), columns.flag(5)};
                if (!columns.isNull(6))
                    column.filter = linesOf(columns.text(6));
                sheet.columns.push_back(std::move(column));
            }
            if (sheet.columns.empty())
                sheet.columns.resize(1);
            sheet.frozen = std::clamp(sheet.frozen, 0, sheet.columnCount());
            if (const auto by = sheets.optionalInteger(5); by && *by >= 0 && *by < sheet.columnCount())
                sheet.sort = Sort{static_cast<int>(*by), sheets.flag(6)};
            std::vector<Row> rows(sheet.rows.size());
            auto cells = database.query("SELECT row, col, text, style FROM sheet_cell WHERE sheet_id = ? ORDER BY row, col", id);
            while (cells.step())
            {
                const int row = cells.number(0), column = cells.number(1);
                if (row < 0 || row >= sheet.rowCount() || column < 0 || column >= sheet.columnCount())
                    continue;
                auto& into = rows[static_cast<std::size_t>(row)];
                into.resize(std::max(into.size(), static_cast<std::size_t>(column) + 1));
                into[static_cast<std::size_t>(column)] = {cells.text(2), cells.number(3)};
            }
            for (std::size_t i = 0; i < rows.size(); ++i)
                sheet.rows[i] = shared(std::move(rows[i]));
            auto charts = database.query("SELECT uuid, kind, title, label_column, value_columns, first_row, last_row FROM sheet_chart WHERE sheet_id = ? ORDER BY position, id", id);
            while (charts.step())
            {
                Chart chart;
                chart.uuid = charts.text(0);
                chart.kind = named(CHARTS, charts.text(1));
                chart.title = charts.text(2);
                chart.labels = std::clamp(charts.number(3), -1, sheet.columnCount() - 1);
                chart.values = numbersOf(charts.text(4), sheet.columnCount());
                chart.firstRow = std::clamp(charts.number(5), 1, sheet.rowCount() - 1);
                chart.lastRow = std::clamp(charts.number(6), -1, sheet.rowCount() - 1);
                sheet.charts.push_back(std::move(chart));
            }
            book_.push_back(std::make_shared<const Sheet>(std::move(sheet)));
        }
    }

    void Workbook::store(const Book& before, const Book& after)
    {
        Database& database = store_.database();
        Transaction transaction(database);
        const auto in = [](const Book& book, const std::string& uuid) -> SheetPtr {
            const auto found = std::ranges::find_if(book, [&](const SheetPtr& each) { return each->uuid == uuid; });
            return found != book.end() ? *found : nullptr;
        };
        for (const auto& sheet : before)
            if (!in(after, sheet->uuid))
                database.run("DELETE FROM sheet WHERE uuid = ?", sheet->uuid);
        for (std::size_t position = 0; position < after.size(); ++position)
        {
            const Sheet& sheet = *after[position];
            const SheetPtr old = in(before, sheet.uuid);
            const std::optional<std::int64_t> by = sheet.sort ? std::optional<std::int64_t>(sheet.sort->column) : std::nullopt;
            if (!old)
                database.run("INSERT INTO sheet(uuid, tree_id, name, position, row_count, frozen_columns, sort_column, sort_descending, created_at, updated_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", sheet.uuid, treeId_, sheet.name,
                             static_cast<int>(position), sheet.rowCount(), sheet.frozen, by, sheet.sort && sheet.sort->isDescending, nowMillis(), nowMillis());
            else if (old.get() == &sheet)
            {
                database.run("UPDATE sheet SET position = ? WHERE uuid = ? AND position != ?", static_cast<int>(position), sheet.uuid, static_cast<int>(position));
                continue;
            }
            else
                database.run("UPDATE sheet SET name = ?, position = ?, row_count = ?, frozen_columns = ?, sort_column = ?, sort_descending = ?, updated_at = ? WHERE uuid = ?", sheet.name, static_cast<int>(position), sheet.rowCount(),
                             sheet.frozen, by, sheet.sort && sheet.sort->isDescending, nowMillis(), sheet.uuid);
            auto row = database.query("SELECT id FROM sheet WHERE uuid = ?", sheet.uuid);
            if (!row.step())
                throw ModelError("The sheet does not exist any more.");
            const Id id = row.integer(0);
            if (!old || old->columns != sheet.columns)
            {
                database.run("DELETE FROM sheet_column WHERE sheet_id = ?", id);
                for (std::size_t i = 0; i < sheet.columns.size(); ++i)
                {
                    const Column& column = sheet.columns[i];
                    auto insert = database.prepare("INSERT INTO sheet_column(sheet_id, position, width, rule_kind, rule_test, rule_first, rule_second, allow_empty, filter) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
                    insert.bindAll(id, static_cast<int>(i), column.width, treemd::core::sheet::nameOf(KINDS, column.rule.kind), treemd::core::sheet::nameOf(TESTS, column.rule.test), column.rule.first, column.rule.second, column.rule.allowsEmpty);
                    if (column.filter)
                        insert.bind(9, lines(*column.filter));
                    else
                        insert.bind(9, nullptr);
                    insert.run();
                }
            }
            // Rows that both states share have not changed.
            auto remove = database.prepare("DELETE FROM sheet_cell WHERE sheet_id = ? AND row = ?");
            auto insert = database.prepare("INSERT INTO sheet_cell(sheet_id, row, col, text, style) VALUES (?, ?, ?, ?, ?)");
            const std::size_t most = std::max(sheet.rows.size(), old ? old->rows.size() : 0);
            for (std::size_t i = 0; i < most; ++i)
            {
                const RowPtr was = old && i < old->rows.size() ? old->rows[i] : nullptr, is = i < sheet.rows.size() ? sheet.rows[i] : nullptr;
                if (was == is)
                    continue;
                if (was)
                {
                    remove.reset();
                    remove.bindAll(id, static_cast<int>(i)).run();
                }
                if (is)
                    for (std::size_t column = 0; column < is->size(); ++column)
                        if (const Cell& cell = (*is)[column]; !cell.isEmpty())
                        {
                            insert.reset();
                            insert.bindAll(id, static_cast<int>(i), static_cast<int>(column), cell.text, cell.style).run();
                        }
            }
            if (!old || old->charts != sheet.charts)
            {
                database.run("DELETE FROM sheet_chart WHERE sheet_id = ?", id);
                for (std::size_t i = 0; i < sheet.charts.size(); ++i)
                {
                    const Chart& chart = sheet.charts[i];
                    database.run("INSERT INTO sheet_chart(uuid, sheet_id, position, kind, title, label_column, value_columns, first_row, last_row) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)", chart.uuid, id, static_cast<int>(i),
                                 treemd::core::sheet::nameOf(CHARTS, chart.kind), chart.title, chart.labels, numbers(chart.values), chart.firstRow, chart.lastRow);
                }
            }
        }
        transaction.commit();
    }

    int sheetsWithContent(Store& store, Id treeId)
    {
        auto row = store.database().query("SELECT count(*) FROM sheet s WHERE s.tree_id = ? AND (EXISTS (SELECT 1 FROM sheet_cell c WHERE c.sheet_id = s.id AND c.text != '') OR EXISTS (SELECT 1 FROM sheet_chart h WHERE h.sheet_id = s.id))", treeId);
        return row.step() ? row.number(0) : 0;
    }

    // --- changes ------------------------------------------------------------------------------------------------------

    void Workbook::take(Book next)
    {
        store(book_, next); // if this fails, everything stays as it is
        if (isTogether_)
        {
            book_ = std::move(next);
            return;
        }
        undone_.push_back(std::exchange(book_, std::move(next)));
        if (undone_.size() > MOST_STEPS)
            undone_.erase(undone_.begin());
        redone_.clear();
    }

    void Workbook::together(const std::function<void()>& changes)
    {
        if (isTogether_)
            return changes();
        Book before = book_;
        Transaction transaction(store_.database());
        isTogether_ = true;
        try
        {
            changes();
            transaction.commit();
            isTogether_ = false;
        }
        catch (...)
        {
            isTogether_ = false;
            book_ = std::move(before);
            throw;
        }
        if (book_ == before)
            return;
        undone_.push_back(std::move(before));
        if (undone_.size() > MOST_STEPS)
            undone_.erase(undone_.begin());
        redone_.clear();
    }

    void Workbook::replace(int index, Sheet sheet)
    {
        Book next = book_;
        next.at(static_cast<std::size_t>(index)) = std::make_shared<const Sheet>(std::move(sheet));
        take(std::move(next));
    }

    void Workbook::replace(int index, Sheet sheet, const std::function<bool(Reference&, bool)>& change)
    {
        const std::string name = foldCase(this->sheet(index).name);
        Book next = book_;
        next.at(static_cast<std::size_t>(index)) = std::make_shared<const Sheet>(std::move(sheet));
        for (std::size_t i = 0; i < next.size(); ++i)
        {
            const auto adapted = [&](const std::string& text, bool isRule) {
                return withReferences(text, [&](Reference& reference) {
                    const bool isMeant = reference.sheet.empty() ? static_cast<int>(i) == index : foldCase(reference.sheet) == name;
                    return !isMeant || change(reference, isRule);
                });
            };
            Sheet copy = *next[i];
            bool isChanged = false;
            for (RowPtr& row : copy.rows)
            {
                if (!row || std::ranges::none_of(*row, [](const Cell& cell) { return isFormula(cell.text); }))
                    continue;
                Row cells = *row;
                for (Cell& cell : cells)
                    cell.text = adapted(cell.text, false);
                if (cells == *row)
                    continue;
                row = shared(std::move(cells));
                isChanged = true;
            }
            for (Column& column : copy.columns)
                if (column.rule.kind == Kind::Custom)
                    if (std::string text = adapted(column.rule.first, true); text != column.rule.first)
                    {
                        column.rule.first = std::move(text);
                        isChanged = true;
                    }
            if (isChanged)
                next[i] = std::make_shared<const Sheet>(std::move(copy));
        }
        take(std::move(next));
    }

    namespace
    {
        /// For a formula after rows or columns were added: @p which is the row or the column of a point.
        auto added(int Reference::Point::*which, bool Reference::Point::*isFixed, int before, int count)
        {
            const bool isRow = which == &Reference::Point::row;
            return [=](Reference& reference, bool isRule) {
                if (isRow && reference.isColumns)
                    return true;
                for (Reference::Point* const point : {&reference.from, &reference.to})
                    if (point->*which >= before && !(isRow && isRule && !(point->*isFixed)))
                        point->*which += count;
                return true;
            };
        }
        /// After they were removed. Of a range the rest stays, as long as there is one.
        auto removed(int Reference::Point::*which, bool Reference::Point::*isFixed, const std::set<int>& gone)
        {
            const bool isRow = which == &Reference::Point::row;
            return [=](Reference& reference, bool isRule) {
                if (isRow && (reference.isColumns || (isRule && !(reference.from.*isFixed))))
                    return true;
                auto *first = &reference.from, *last = &reference.to;
                if (first->*which > last->*which)
                    std::swap(first, last);
                while (gone.contains(first->*which) && first->*which <= last->*which)
                    ++(first->*which);
                while (gone.contains(last->*which) && last->*which >= first->*which)
                    --(last->*which);
                if (first->*which > last->*which)
                    return false;
                first->*which = without(first->*which, gone);
                last->*which = without(last->*which, gone);
                return true;
            };
        }
    }

    Sheet Workbook::copyOf(int index) const
    {
        if (index < 0 || index >= count())
            throw ModelError("The sheet does not exist any more.");
        return sheet(index);
    }

    int Workbook::step(std::vector<Book>& from, std::vector<Book>& to)
    {
        if (from.empty())
            return -1;
        store(book_, from.back());
        to.push_back(std::exchange(book_, std::move(from.back())));
        from.pop_back();
        const Book& before = to.back();
        for (std::size_t i = 0; i < book_.size(); ++i)
            if (i >= before.size() || before[i] != book_[i])
                return static_cast<int>(i);
        return std::max(0, count() - 1);
    }
    int Workbook::undo() { return step(undone_, redone_); }
    int Workbook::redo() { return step(redone_, undone_); }

    std::string Workbook::checkedName(const std::string& name, int except) const
    {
        const std::string text = trim(onOneLine(cellText(name)));
        if (text.empty())
            throw ModelError("A sheet needs a name.");
        if (countCharacters(text) > 60)
            throw ModelError("The name of a sheet can have 60 characters.");
        if (text.find('\'') != std::string::npos)
            throw ModelError("The name of a sheet cannot have a ', which stands around such names in formulas.");
        for (int i = 0; i < count(); ++i)
            if (i != except && foldCase(sheet(i).name) == foldCase(text))
                throw ModelError("There is a sheet '" + sheet(i).name + "' already.");
        return text;
    }

    std::string Workbook::freeName(const std::string& wanted) const
    {
        const auto isFree = [this](const std::string& name) { return std::ranges::none_of(book_, [&](const SheetPtr& each) { return foldCase(each->name) == foldCase(name); }); };
        for (int number = wanted == "Sheet" ? 1 : 2;; ++number)
            if (const std::string name = wanted + " " + std::to_string(number); isFree(name))
                return name;
    }

    int Workbook::addSheet(const std::string& name)
    {
        Sheet sheet;
        sheet.uuid = newUuid();
        sheet.name = name.empty() ? freeName("Sheet") : checkedName(name, -1);
        sheet.columns.resize(NEW_COLUMNS);
        sheet.rows.resize(NEW_ROWS);
        Book next = book_;
        next.push_back(std::make_shared<const Sheet>(std::move(sheet)));
        take(std::move(next));
        return count() - 1;
    }

    void Workbook::renameSheet(int index, const std::string& name)
    {
        Sheet sheet = copyOf(index);
        const std::string text = checkedName(name, index);
        if (text == sheet.name)
            return;
        sheet.name = text;
        replace(index, std::move(sheet), [&](Reference& reference, bool) {
            if (!reference.sheet.empty())
                reference.sheet = text;
            return true;
        });
    }

    void Workbook::moveSheet(int from, int to)
    {
        (void)copyOf(from);
        to = std::clamp(to, 0, count() - 1);
        if (from == to)
            return;
        Book next = book_;
        const SheetPtr moved = next[static_cast<std::size_t>(from)];
        next.erase(next.begin() + from);
        next.insert(next.begin() + to, moved);
        take(std::move(next));
    }

    int Workbook::copySheet(int index)
    {
        Sheet sheet = copyOf(index);
        sheet.uuid = newUuid();
        std::string base = sheet.name;
        while (countCharacters(base) > 50)
            base.pop_back();
        sheet.name = freeName(base);
        for (Chart& chart : sheet.charts)
            chart.uuid = newUuid();
        Book next = book_;
        next.insert(next.begin() + index + 1, std::make_shared<const Sheet>(std::move(sheet)));
        take(std::move(next));
        return index + 1;
    }

    void Workbook::removeSheet(int index)
    {
        (void)copyOf(index);
        together([&] {
            replace(index, copyOf(index), [](Reference& reference, bool) { return reference.sheet.empty(); });
            Book next = book_;
            next.erase(next.begin() + index);
            take(std::move(next));
        });
    }

    void Workbook::change(int index, const std::vector<Change>& changes)
    {
        Sheet sheet = copyOf(index);
        std::map<int, Row> rows; // that are touched
        bool isChanged = false;
        for (const Change& change : changes)
        {
            const auto [row, column] = change.place;
            if (row < 0 || row >= sheet.rowCount() || column < 0 || column >= sheet.columnCount())
                throw ModelError("The sheet has no cell " + placeName(change.place) + ".");
            auto found = rows.find(row);
            if (found == rows.end())
                found = rows.emplace(row, sheet.rows[static_cast<std::size_t>(row)] ? *sheet.rows[static_cast<std::size_t>(row)] : Row()).first;
            Row& cells = found->second;
            if (static_cast<int>(cells.size()) <= column)
                cells.resize(static_cast<std::size_t>(column) + 1);
            Cell& cell = cells[static_cast<std::size_t>(column)];
            const Cell before = cell;
            if (change.text)
                cell.text = cellText(*change.text);
            if (change.style)
                cell.style = *change.style & (BOLD | ITALIC | STRIKETHROUGH);
            isChanged = isChanged || cell != before;
        }
        if (!isChanged)
            return;
        for (auto& [row, cells] : rows)
            sheet.rows[static_cast<std::size_t>(row)] = shared(std::move(cells));
        // What the user writes has to fit its column. What does not fit since the rule was made, or since another cell has
        // changed, is only marked.
        Book next = book_;
        next.at(static_cast<std::size_t>(index)) = std::make_shared<const Sheet>(std::move(sheet));
        const auto& columns = next[static_cast<std::size_t>(index)]->columns;
        if (std::ranges::any_of(changes, [&](const Change& change) { return change.text && !columns[static_cast<std::size_t>(change.place.column)].rule.isNone(); }))
        {
            Calculator calculator(next);
            for (const Change& change : changes)
                if (change.text && cellText(*change.text) != this->sheet(index).cell(change.place).text)
                    if (const std::string problem = problemOf(calculator, index, change.place); !problem.empty())
                        throw ModelError(placeName(change.place) + ": " + problem);
        }
        take(std::move(next));
    }

    void Workbook::insertRows(int index, int before, int count)
    {
        Sheet sheet = copyOf(index);
        requireRoom(sheet.rowCount(), count, MOST_ROWS, "rows");
        if (before < 1 || before > sheet.rowCount())
            throw ModelError("No row can stand above the heading.");
        sheet.rows.insert(sheet.rows.begin() + before, static_cast<std::size_t>(count), nullptr);
        for (Chart& chart : sheet.charts)
        {
            if (chart.firstRow >= before && chart.firstRow > 1)
                chart.firstRow += count;
            if (chart.lastRow >= before)
                chart.lastRow += count;
        }
        replace(index, std::move(sheet), added(&Reference::Point::row, &Reference::Point::isRowFixed, before, count));
    }

    void Workbook::removeRows(int index, const std::set<int>& rows)
    {
        Sheet sheet = copyOf(index);
        if (rows.empty())
            return;
        if (rows.contains(0))
            throw ModelError("The first row is the heading. It cannot be deleted, only emptied.");
        if (*rows.begin() < 0 || *rows.rbegin() >= sheet.rowCount())
            throw ModelError("The sheet does not have these rows.");
        if (static_cast<int>(rows.size()) >= sheet.rowCount() - 1)
            throw ModelError("One row below the heading has to stay.");
        std::vector<RowPtr> kept;
        for (int i = 0; i < sheet.rowCount(); ++i)
            if (!rows.contains(i))
                kept.push_back(sheet.rows[static_cast<std::size_t>(i)]);
        // A chart whose rows are all gone goes with them; it would show others else.
        std::erase_if(sheet.charts, [&](Chart& chart) {
            int first = chart.firstRow, last = chart.lastRow < 0 ? sheet.rowCount() - 1 : chart.lastRow;
            while (first <= last && rows.contains(first))
                ++first;
            while (last >= first && rows.contains(last))
                --last;
            if (first > last)
                return true;
            chart.firstRow = without(first, rows);
            chart.lastRow = chart.lastRow < 0 ? -1 : without(last, rows);
            return false;
        });
        sheet.rows = std::move(kept);
        replace(index, std::move(sheet), removed(&Reference::Point::row, &Reference::Point::isRowFixed, rows));
    }

    void Workbook::insertColumns(int index, int before, int count)
    {
        Sheet sheet = copyOf(index);
        requireRoom(sheet.columnCount(), count, MOST_COLUMNS, "columns");
        if (before < 0 || before > sheet.columnCount())
            throw ModelError("The sheet does not have this column.");
        sheet.columns.insert(sheet.columns.begin() + before, static_cast<std::size_t>(count), Column());
        for (RowPtr& row : sheet.rows)
            if (row && static_cast<int>(row->size()) > before)
            {
                Row cells = *row;
                cells.insert(cells.begin() + before, static_cast<std::size_t>(count), Cell());
                row = shared(std::move(cells));
            }
        const auto moved = [&](int column) { return column >= before ? column + count : column; };
        if (before < sheet.frozen)
            sheet.frozen += count;
        if (sheet.sort)
            sheet.sort->column = moved(sheet.sort->column);
        for (Chart& chart : sheet.charts)
        {
            chart.labels = moved(chart.labels);
            std::ranges::transform(chart.values, chart.values.begin(), moved);
        }
        replace(index, std::move(sheet), added(&Reference::Point::column, &Reference::Point::isColumnFixed, before, count));
    }

    void Workbook::removeColumns(int index, const std::set<int>& columns)
    {
        Sheet sheet = copyOf(index);
        if (columns.empty())
            return;
        if (*columns.begin() < 0 || *columns.rbegin() >= sheet.columnCount())
            throw ModelError("The sheet does not have these columns.");
        if (static_cast<int>(columns.size()) >= sheet.columnCount())
            throw ModelError("One column has to stay.");
        const auto reduced = [&columns](const auto& all) {
            std::remove_cvref_t<decltype(all)> kept;
            for (std::size_t i = 0; i < all.size(); ++i)
                if (!columns.contains(static_cast<int>(i)))
                    kept.push_back(all[i]);
            return kept;
        };
        sheet.columns = reduced(sheet.columns);
        for (RowPtr& row : sheet.rows)
            if (row && static_cast<int>(row->size()) > *columns.begin())
                row = shared(reduced(*row));
        sheet.frozen -= static_cast<int>(std::distance(columns.begin(), columns.lower_bound(sheet.frozen)));
        if (sheet.sort)
        {
            sheet.sort->column = without(sheet.sort->column, columns);
            if (sheet.sort->column < 0)
                sheet.sort.reset();
        }
        for (Chart& chart : sheet.charts)
        {
            chart.labels = chart.labels < 0 ? -1 : without(chart.labels, columns);
            for (int& column : chart.values)
                column = without(column, columns);
            std::erase(chart.values, -1);
        }
        std::erase_if(sheet.charts, [](const Chart& chart) { return chart.values.empty(); });
        replace(index, std::move(sheet), removed(&Reference::Point::column, &Reference::Point::isColumnFixed, columns));
    }

    void Workbook::setWidths(int index, const std::map<int, int>& widths)
    {
        Sheet sheet = copyOf(index);
        for (const auto& [column, width] : widths)
            sheet.columns.at(static_cast<std::size_t>(column)).width = std::clamp(width, LEAST_WIDTH, MOST_WIDTH);
        if (sheet.columns != this->sheet(index).columns)
            replace(index, std::move(sheet));
    }

    void Workbook::setRule(int index, int column, const Rule& rule)
    {
        if (const std::string problem = problemOf(rule); !problem.empty())
            throw ModelError(problem);
        Sheet sheet = copyOf(index);
        Rule& present = sheet.columns.at(static_cast<std::size_t>(column)).rule;
        if (present == rule)
            return;
        present = rule;
        replace(index, std::move(sheet));
    }

    void Workbook::setFilter(int index, int column, const std::optional<std::set<std::string>>& shown)
    {
        Sheet sheet = copyOf(index);
        auto& present = sheet.columns.at(static_cast<std::size_t>(column)).filter;
        if (present == shown)
            return;
        present = shown;
        replace(index, std::move(sheet));
    }

    void Workbook::clearFilters(int index)
    {
        Sheet sheet = copyOf(index);
        for (Column& column : sheet.columns)
            column.filter.reset();
        if (sheet.columns != this->sheet(index).columns)
            replace(index, std::move(sheet));
    }

    void Workbook::setSort(int index, const std::optional<Sort>& sort)
    {
        Sheet sheet = copyOf(index);
        if (sheet.sort == sort)
            return;
        if (sort && (sort->column < 0 || sort->column >= sheet.columnCount()))
            throw ModelError("The sheet does not have this column.");
        sheet.sort = sort;
        replace(index, std::move(sheet));
    }

    void Workbook::setFrozen(int index, int columns)
    {
        Sheet sheet = copyOf(index);
        columns = std::clamp(columns, 0, sheet.columnCount());
        if (sheet.frozen == columns)
            return;
        sheet.frozen = columns;
        replace(index, std::move(sheet));
    }

    void Workbook::saveChart(int index, Chart chart)
    {
        Sheet sheet = copyOf(index);
        if (chart.values.empty())
            throw ModelError("A chart needs a column with numbers.");
        if (std::ranges::any_of(chart.values, [&](int column) { return column < 0 || column >= sheet.columnCount(); }) || chart.labels >= sheet.columnCount())
            throw ModelError("The sheet does not have this column.");
        if (chart.firstRow < 1 || chart.firstRow >= sheet.rowCount() || (chart.lastRow >= 0 && (chart.lastRow < chart.firstRow || chart.lastRow >= sheet.rowCount())))
            throw ModelError("The sheet does not have these rows. The first one of a chart is the row 2 or a later one.");
        chart.title = trim(onOneLine(cellText(chart.title)));
        const auto found = std::ranges::find(sheet.charts, chart.uuid, &Chart::uuid);
        if (found != sheet.charts.end())
        {
            if (*found == chart)
                return;
            *found = std::move(chart);
        }
        else
        {
            if (chart.uuid.empty())
                chart.uuid = newUuid();
            sheet.charts.push_back(std::move(chart));
        }
        replace(index, std::move(sheet));
    }

    void Workbook::removeChart(int index, const std::string& uuid)
    {
        Sheet sheet = copyOf(index);
        if (std::erase_if(sheet.charts, [&](const Chart& chart) { return chart.uuid == uuid; }) > 0)
            replace(index, std::move(sheet));
    }
}
