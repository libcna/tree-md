#pragma once

#include "treemd/core/sheet/Sheets.hpp"

/// What the charts of a sheet draw, taken from its cells.
namespace treemd::core::sheet
{
    /// More columns are not drawn: there are eight colours that can be told from each other.
    inline constexpr int MOST_SERIES = 8;

    /// The numbers of a chart.
    struct ChartData
    {
        struct Series
        {
            std::string name;
            std::vector<std::optional<double>> values; ///< one for each label; nothing where the cell has no number
            friend bool operator==(const Series&, const Series&) = default;
        };
        std::vector<std::string> labels; ///< each one once; what is equal in the sheet differs by spaces at the end
        std::string across;              ///< what the names or the x of points are: the heading of their column
        std::vector<double> places;      ///< the x of points, one for each label
        Value::Shape placesShape = Value::Shape::Plain;
        std::vector<Series> series;
        /// What the reader of the chart has to know: that rows were left out, or why there is nothing to be seen.
        std::string note;
        friend bool operator==(const ChartData&, const ChartData&) = default;
    };

    /// What a chart draws now. @p rows are those that are shown, in their order: a chart follows the filters and the order.
    [[nodiscard]] ChartData dataOf(const Workbook& book, int index, const Chart& chart, const std::vector<int>& rows);

    /// A chart for what is selected: the columns with numbers are drawn, the first one without them has the names. With one cell
    /// selected it is for the whole sheet.
    [[nodiscard]] Chart suggestedChart(const Workbook& book, int index, const std::set<int>& columns, const std::set<int>& rows);
}
