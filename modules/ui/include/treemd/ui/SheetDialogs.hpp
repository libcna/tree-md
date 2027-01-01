#pragma once

#include "treemd/core/sheet/Sheets.hpp"
#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    /// Asks what may stand in a column, called @p column in the question.
    [[nodiscard]] std::optional<core::sheet::Rule> editRule(Host& host, const std::string& column, const core::sheet::Rule& present);

    /// A value of a column as the cells show it, and in how many rows it is.
    struct FilterValue
    {
        std::string text;
        int rows = 0;
    };
    struct FilterChoice
    {
        std::optional<std::set<std::string>> shown; ///< nothing: all rows
        /// Nothing: no order by this column.
        std::optional<bool> isDescending;
    };
    /// Lets the user choose which rows are shown by the values of a column, and whether they are sorted by it.
    [[nodiscard]] std::optional<FilterChoice> chooseFilter(Host& host, const std::string& column, const std::vector<FilterValue>& values, const FilterChoice& present);
}
