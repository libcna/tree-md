#pragma once

#include <QPainterPath>

#include "treemd/core/sheet/SheetChart.hpp"
#include "treemd/ui/Ui.hpp"

class QVBoxLayout;

namespace treemd::ui
{
    /// Paints a chart, and tells what a bar, a point or a slice stands for while the mouse is over it.
    class ChartView : public QWidget
    {
    public:
        ChartView(core::sheet::Chart chart, core::sheet::ChartData numbers);
        [[nodiscard]] const core::sheet::Chart& chart() const { return chart_; }
        [[nodiscard]] const core::sheet::ChartData& numbers() const { return numbers_; }
        /// Without a title of its own a chart of one column is called as the column.
        [[nodiscard]] std::string title() const;
        [[nodiscard]] QSize sizeHint() const override;

    protected:
        void paintEvent(QPaintEvent* event) override;
        void mouseMoveEvent(QMouseEvent* event) override;
        void leaveEvent(QEvent* event) override;

    private:
        /// A place that tells something.
        struct Mark
        {
            QPainterPath place;
            QString text;
        };
        /// At the bottom, which gets lower by it.
        void drawLegend(QPainter& painter, QRectF& room) const;
        void drawPie(QPainter& painter, const QRectF& room);
        void drawPlot(QPainter& painter, const QRectF& room);
        void drawPoint(QPainter& painter, const QPointF& place, std::size_t series, const QString& text);
        [[nodiscard]] QString textOf(std::size_t series, std::size_t point) const;

        core::sheet::Chart chart_;
        core::sheet::ChartData numbers_;
        std::vector<Mark> marks_; ///< as it was painted last
        QString told_;            ///< what the mouse is over
        QPoint mouse_;
        QTimer telling_;
    };

    /// A chart with these numbers, ready to be shown.
    [[nodiscard]] QWidget* chartOf(const core::sheet::Chart& chart, const core::sheet::ChartData& data);

    namespace dialogs
    {
        /// Asks what a chart of a sheet shows; what it would look like is shown at once. @p rows are the ones shown in the sheet.
        [[nodiscard]] std::optional<core::sheet::Chart> editChart(Host& host, const core::sheet::Workbook& book, int index, const std::vector<int>& rows, const core::sheet::Chart& present);
    }

    /// The charts of a sheet below each other, at the side of the cells.
    class SheetCharts : public QFrame
    {
    public:
        struct Callbacks
        {
            std::function<void()> add, hide;
            std::function<void(const std::string&)> edit, remove; ///< with the UUID of the chart
        };
        SheetCharts(Host& host, Callbacks callbacks);
        /// Shows the charts of a sheet as its cells are now. What has not changed stays as it is.
        void show(const core::sheet::Workbook& book, int index, const std::vector<int>& rows);
        /// The size of the interface has changed.
        void applySettings();

    private:
        struct Shown
        {
            core::sheet::Chart chart;
            core::sheet::ChartData numbers;
            QWidget* box = nullptr;
        };
        [[nodiscard]] QWidget* boxOf(const core::sheet::Chart& chart, const core::sheet::ChartData& numbers);
        static void measure(QWidget& box);

        Host& host_;
        Callbacks callbacks_;
        std::vector<Shown> shown_;
        QFrame* bar_ = nullptr;
        QVBoxLayout* all_ = nullptr;
    };
}
