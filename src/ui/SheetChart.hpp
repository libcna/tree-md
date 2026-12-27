#pragma once

#include "core/SheetChart.hpp"
#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// A chart with these numbers, ready to be shown.
    [[nodiscard]] NodePtr chartOf(const sheet::Chart& chart, const sheet::ChartData& data);

    namespace dialogs
    {
        /// Asks what a chart of a sheet shows; what it would look like is shown at once. @p rows are the ones shown in the sheet.
        [[nodiscard]] std::optional<sheet::Chart> editChart(Host& host, const sheet::Workbook& book, int index, const std::vector<int>& rows, const sheet::Chart& present);
    }

    /// The charts of a sheet below each other, at the side of the cells.
    class SheetCharts : public BorderPane, public Deferred
    {
    public:
        struct Callbacks
        {
            std::function<void()> add, hide;
            std::function<void(const std::string&)> edit, remove; ///< with the UUID of the chart
        };
        SheetCharts(Host& host, Callbacks callbacks);
        /// Shows the charts of a sheet as its cells are now. What has not changed stays as it is.
        void show(const sheet::Workbook& book, int index, const std::vector<int>& rows);

    private:
        struct Shown
        {
            sheet::Chart chart;
            sheet::ChartData data;
            NodePtr node;
        };
        [[nodiscard]] NodePtr boxOf(const sheet::Chart& chart, const sheet::ChartData& data);

        Host& host_;
        Callbacks callbacks_;
        std::vector<Shown> shown_;
        std::shared_ptr<VBox> all_;
    };
}
