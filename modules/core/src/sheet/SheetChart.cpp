#include "treemd/core/sheet/SheetChart.hpp"

#include <algorithm>
#include <map>
#include <numeric>

namespace treemd::core::sheet
{
    namespace
    {
        /// So many rows are drawn; with more of them nothing could be told apart.
        std::size_t mostRows(Chart::Kind kind)
        {
            switch (kind)
            {
            case Chart::Kind::Bars:
            case Chart::Kind::StackedBars: return 200;
            case Chart::Kind::Pie: return MOST_ROWS; // the small ones are put together
            default: return 1'000;
            }
        }

        /// "x", "x ", "x" with two spaces and so on: a chart puts what has the same name at the same place.
        std::string made(const std::string& name, int number)
        {
            std::string result = name;
            for (; number > 0; number /= 2)
                result += number % 2 == 1 ? "\u00a0" : "\u2009";
            return result;
        }

        std::string counted(std::size_t count, const char* one, const char* more) { return std::to_string(count) + " " + (count == 1 ? one : more); }

        /// The seven largest parts, and all others as one.
        void putTogether(ChartData& data)
        {
            auto& values = data.series.front().values;
            if (values.size() <= static_cast<std::size_t>(MOST_SERIES))
                return;
            std::vector<std::size_t> order(values.size());
            std::iota(order.begin(), order.end(), std::size_t{0});
            std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return values[a].value_or(0) > values[b].value_or(0); });
            std::vector<std::size_t> kept(order.begin(), order.begin() + MOST_SERIES - 1);
            std::ranges::sort(kept); // they keep the order of the sheet
            std::vector<std::string> labels;
            std::vector<std::optional<double>> parts;
            for (const std::size_t each : kept)
            {
                labels.push_back(data.labels[each]);
                parts.push_back(values[each]);
            }
            double rest = 0;
            for (auto each = order.begin() + MOST_SERIES - 1; each != order.end(); ++each)
                rest += values[*each].value_or(0);
            labels.push_back("Others (" + std::to_string(order.size() - kept.size()) + ")");
            parts.emplace_back(rest);
            data.labels = std::move(labels);
            values = std::move(parts);
        }
    }

    ChartData dataOf(const Workbook& book, int index, const Chart& chart, const std::vector<int>& rows)
    {
        const Sheet& sheet = book.sheet(index);
        const bool isPoints = chart.kind == Chart::Kind::Points, isPie = chart.kind == Chart::Kind::Pie;
        ChartData data;
        for (const int column : chart.values)
        {
            data.series.push_back({sheet.nameOf(column), {}});
            if (isPie || data.series.size() == static_cast<std::size_t>(MOST_SERIES))
                break;
        }
        data.across = chart.labels < 0 ? std::string("Row") : sheet.nameOf(chart.labels);
        std::map<std::string, int> used;
        std::size_t left = 0, negative = 0, without = 0;
        const int last = chart.lastRow < 0 ? sheet.rowCount() - 1 : chart.lastRow;
        for (const int row : rows)
        {
            if (row < chart.firstRow || row > last)
                continue;
            std::vector<std::optional<double>> numbers;
            bool isError = false;
            for (std::size_t i = 0; i < data.series.size(); ++i)
            {
                const Value value = book.value(index, {row, chart.values[i]});
                numbers.push_back(value.isNumber() ? std::optional(value.number) : std::nullopt);
                isError = isError || value.isError();
            }
            if (std::ranges::none_of(numbers, [](const auto& number) { return number.has_value(); }))
            {
                without += isError ? 1 : 0;
                continue;
            }
            if (isPie && *numbers.front() <= 0)
            {
                negative += *numbers.front() < 0 ? 1 : 0;
                continue; // it is no part of a whole
            }
            const Value place = chart.labels < 0 ? Value::of(row + 1.0) : book.value(index, {row, chart.labels});
            if (isPoints && !place.isNumber())
            {
                ++without;
                continue;
            }
            if (data.labels.size() == mostRows(chart.kind))
            {
                ++left;
                continue;
            }
            const std::string name = chart.labels < 0 ? std::to_string(row + 1) : onOneLine(book.shown(index, {row, chart.labels}));
            data.labels.push_back(isPoints ? name : made(name, used[name]++));
            if (isPoints)
            {
                if (data.places.empty())
                    data.placesShape = place.shape;
                data.places.push_back(place.number);
            }
            for (std::size_t i = 0; i < numbers.size(); ++i)
                data.series[i].values.push_back(numbers[i]);
        }
        if (isPie && !data.series.empty())
            putTogether(data);
        const auto note = [&](const std::string& text) { data.note += (data.note.empty() ? "" : " ") + text; };
        if (data.labels.empty())
            note(isPoints ? "There are no rows with a number for both axes." : "There are no numbers in these cells.");
        if (left > 0)
            note("Only the first " + std::to_string(mostRows(chart.kind)) + " rows are drawn; " + std::to_string(left) + " more are not.");
        if (negative > 0)
            note(counted(negative, "negative number is", "negative numbers are") + " left out.");
        if (without > 0 && !data.labels.empty())
            note(counted(without, "row is", "rows are") + " left out: something in it is no number.");
        return data;
    }

    Chart suggestedChart(const Workbook& book, int index, const std::set<int>& columns, const std::set<int>& rows)
    {
        const Sheet& sheet = book.sheet(index);
        const bool isAll = columns.size() <= 1 && rows.size() <= 1;
        Chart chart;
        chart.labels = -1;
        int first = -1, last = -1;
        if (!isAll)
            for (const int row : rows)
                if (row > 0)
                {
                    first = first < 0 ? row : first;
                    last = row;
                }
        if (first > 0 && (first > 1 || last < sheet.rowCount() - 1))
        {
            chart.firstRow = first;
            chart.lastRow = last;
        }
        // Whether a column has numbers is told by its first cells.
        const auto hasNumbers = [&](int column) {
            int numbers = 0, others = 0;
            for (int row = chart.firstRow; row < sheet.rowCount() && (chart.lastRow < 0 || row <= chart.lastRow) && numbers + others < 50; ++row)
                if (const Value value = book.value(index, {row, column}); !value.isEmpty())
                    ++(value.isNumber() && (value.shape == Value::Shape::Plain || value.shape == Value::Shape::Percent) ? numbers : others);
            return numbers > others;
        };
        const auto isUsed = [&](int column) {
            for (int row = 1; row < sheet.rowCount(); ++row)
                if (!sheet.cell({row, column}).text.empty())
                    return true;
            return false;
        };
        for (int column = 0; column < sheet.columnCount(); ++column)
        {
            if ((!isAll && !columns.contains(column)) || !isUsed(column))
                continue;
            if (hasNumbers(column))
            {
                if (chart.values.size() < static_cast<std::size_t>(MOST_SERIES))
                    chart.values.push_back(column);
            }
            else if (chart.labels < 0)
                chart.labels = column;
        }
        // For one column with numbers the names are where they usually are.
        if (chart.labels < 0 && !chart.values.empty() && chart.values.front() > 0 && isUsed(0) && !hasNumbers(0))
            chart.labels = 0;
        return chart;
    }
}
