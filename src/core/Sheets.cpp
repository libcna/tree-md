#include "core/Sheets.hpp"

#include <algorithm>
#include <array>

#include "core/Util.hpp"

namespace treemd::sheet
{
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

        /// Each with a line end behind it, so that nothing at all and one empty value are not the same.
        std::string lines(const std::set<std::string>& values)
        {
            std::string text;
            for (const auto& value : values)
                text += value + "\n";
            return text;
        }
        std::set<std::string> linesOf(const std::string& text)
        {
            std::set<std::string> values;
            for (std::size_t from = 0, end; (end = text.find('\n', from)) != std::string::npos; from = end + 1)
                values.insert(text.substr(from, end - from));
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

        /// The text of a cell is one line.
        std::string cellText(const std::string& text)
        {
            if (text.size() > MOST_BYTES)
                throw ModelError("The text is too long for a cell. It can have " + std::to_string(MOST_BYTES) + " bytes.");
            std::string line;
            for (std::size_t i = 0; i < text.size(); ++i)
                if (text[i] == '\r' || text[i] == '\n' || text[i] == '\t')
                    line += i > 0 && text[i] == '\n' && text[i - 1] == '\r' ? "" : " ";
                else if (text[i] != '\0')
                    line += text[i];
            return line;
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
        case Kind::Custom: return isFormula(trim(rule.first)) ? "" : "The condition is a formula, which begins with '=', such as =B2>A2.";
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
        const std::string heading = trim(shownText(cell({0, column}).text));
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

    std::string movedText(const std::string& text, const Place& from, const Place& to)
    {
        (void)from;
        (void)to;
        return text;
    }

    Value Workbook::value(int index, const Place& place) const { return valueOf(sheet(index).cell(place).text); }
    std::string Workbook::shown(int index, const Place& place) const { return shownText(sheet(index).cell(place).text); }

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
                    insert.bindAll(id, static_cast<int>(i), column.width, treemd::sheet::nameOf(KINDS, column.rule.kind), treemd::sheet::nameOf(TESTS, column.rule.test), column.rule.first, column.rule.second, column.rule.allowsEmpty);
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
                                 treemd::sheet::nameOf(CHARTS, chart.kind), chart.title, chart.labels, numbers(chart.values), chart.firstRow, chart.lastRow);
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
        const std::string text = trim(cellText(name));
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
        replace(index, std::move(sheet));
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
        Book next = book_;
        next.erase(next.begin() + index);
        take(std::move(next));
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
        replace(index, std::move(sheet));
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
        replace(index, std::move(sheet));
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
        for (Chart& chart : sheet.charts)
        {
            while (rows.contains(chart.firstRow))
                ++chart.firstRow;
            chart.firstRow = std::clamp(without(chart.firstRow, rows), 1, static_cast<int>(kept.size()) - 1);
            if (chart.lastRow >= 0)
            {
                while (rows.contains(chart.lastRow))
                    --chart.lastRow;
                chart.lastRow = std::max(chart.firstRow, without(chart.lastRow, rows));
            }
        }
        sheet.rows = std::move(kept);
        replace(index, std::move(sheet));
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
        replace(index, std::move(sheet));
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
        replace(index, std::move(sheet));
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
        chart.title = trim(cellText(chart.title));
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
