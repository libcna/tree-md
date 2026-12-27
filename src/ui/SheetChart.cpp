#include "ui/SheetChart.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>

#include <CNAUI/scene/chart/AreaChart.hpp>
#include <CNAUI/scene/chart/BarChart.hpp>
#include <CNAUI/scene/chart/CategoryAxis.hpp>
#include <CNAUI/scene/chart/LineChart.hpp>
#include <CNAUI/scene/chart/NumberAxis.hpp>
#include <CNAUI/scene/chart/PieChart.hpp>
#include <CNAUI/scene/chart/ScatterChart.hpp>
#include <CNAUI/scene/chart/StackedBarChart.hpp>
#include <CNAUI/scene/control/ComboBox.hpp>

#include "ui/Dialogs.hpp"

namespace treemd::ui
{
    namespace
    {
        namespace charts = cnaui::scene::chart;
        using sheet::Chart;
        using sheet::ChartData;
        using Kind = Chart::Kind;

        constexpr std::array<std::pair<Kind, const char*>, 6> KINDS{
            {{Kind::Bars, "Bars"}, {Kind::StackedBars, "Stacked bars"}, {Kind::Lines, "Lines"}, {Kind::Areas, "Areas"}, {Kind::Pie, "Pie"}, {Kind::Points, "Points"}}};
        constexpr std::size_t MOST_SYMBOLS = 100; ///< with more points in a line they would cover it

        void tell(const NodePtr& node, const std::string& text)
        {
            if (!node)
                return;
            auto tip = std::make_shared<Tooltip>(text);
            tip->setShowDelay(util::Duration::millis(100));
            Tooltip::install(*node, tip);
        }

        std::shared_ptr<charts::NumberAxis> numbers(bool hasZero, const std::string& label = {})
        {
            auto axis = std::make_shared<charts::NumberAxis>();
            axis->setForceZeroInRange(hasZero);
            axis->setMinorTickVisible(false);
            axis->setLabel(label);
            // As in the cells: a comma for thousands would look like the one of a decimal number.
            axis->setTickLabelFormatter(util::StringConverter<double>::of([](const double& number) { return sheet::numberText(number); }, [](const std::string&) { return 0.0; }));
            return axis;
        }

        /// Fills a chart with names along its x axis.
        void fill(charts::XYChart<std::string, double>& chart, const ChartData& data)
        {
            using Typed = charts::XYChart<std::string, double>;
            std::vector<Typed::SeriesPtr> all;
            for (const auto& each : data.series)
            {
                std::vector<Typed::DataPtr> points;
                for (std::size_t i = 0; i < each.values.size(); ++i)
                    if (each.values[i])
                        points.push_back(std::make_shared<Typed::Data>(data.labels[i], *each.values[i]));
                auto series = std::make_shared<Typed::Series>(each.name);
                series->getData().setAll(points);
                all.push_back(std::move(series));
            }
            chart.getData().setAll(all);
            for (const auto& series : all)
                for (const auto& point : series->getData())
                    tell(point->getNode(), trim(point->getXValue()) + "\n" + series->getName() + ": " + sheet::numberText(point->getYValue()));
        }

        std::string nameOf(const sheet::Sheet& sheet, int column) { return sheet::columnName(column) + ": " + sheet.nameOf(column); }
    }

    NodePtr chartOf(const Chart& chart, const ChartData& data)
    {
        std::shared_ptr<charts::Chart> result;
        const bool hasSymbols = data.labels.size() <= MOST_SYMBOLS;
        const auto names = [&] {
            auto axis = std::make_shared<charts::CategoryAxis>(data.labels);
            axis->setGapStartAndEnd(chart.kind == Kind::Bars || chart.kind == Kind::StackedBars);
            return axis;
        };
        const auto typed = [&](auto made) {
            made->setVerticalGridLinesVisible(false);
            made->setAlternativeRowFillVisible(false);
            fill(*made, data);
            result = made;
        };
        switch (chart.kind)
        {
        case Kind::Bars:
        {
            auto bars = std::make_shared<charts::BarChart<std::string, double>>(names(), numbers(true));
            bars->setBarGap(2);
            typed(bars);
            break;
        }
        case Kind::StackedBars: typed(std::make_shared<charts::StackedBarChart<std::string, double>>(names(), numbers(true))); break;
        case Kind::Lines:
        {
            auto lines = std::make_shared<charts::LineChart<std::string, double>>(names(), numbers(false));
            lines->setCreateSymbols(hasSymbols);
            typed(lines);
            break;
        }
        case Kind::Areas:
        {
            auto areas = std::make_shared<charts::AreaChart<std::string, double>>(names(), numbers(true));
            areas->setCreateSymbols(hasSymbols);
            typed(areas);
            break;
        }
        case Kind::Pie:
        {
            auto pie = std::make_shared<charts::PieChart>();
            double whole = 0;
            if (!data.series.empty())
                for (const auto& value : data.series.front().values)
                    whole += value.value_or(0);
            std::vector<charts::PieChart::DataPtr> parts;
            for (std::size_t i = 0; i < data.labels.size(); ++i)
            {
                const double value = data.series.front().values[i].value_or(0);
                char share[32];
                std::snprintf(share, sizeof share, " (%.0f %%)", value / whole * 100);
                parts.push_back(std::make_shared<charts::PieChart::Data>(trim(data.labels[i]) + share, value));
            }
            pie->getData().setAll(parts);
            for (const auto& part : parts)
                tell(part->getNode(), part->getName() + "\n" + sheet::numberText(part->getPieValue()));
            pie->setLabelsVisible(false); // beside a narrow pie there is no room for them
            result = pie;
            break;
        }
        case Kind::Points:
        {
            using Typed = charts::XYChart<double, double>;
            auto across = numbers(false, data.across);
            const auto shape = data.placesShape;
            const auto written = [shape](double place) { return sheet::Value::of(place, shape).shown(); };
            if (shape != sheet::Value::Shape::Plain)
                across->setTickLabelFormatter(util::StringConverter<double>::of([written](const double& place) { return written(place); }, [](const std::string&) { return 0.0; }));
            auto points = std::make_shared<charts::ScatterChart<double, double>>(across, numbers(false));
            std::vector<Typed::SeriesPtr> all;
            for (const auto& each : data.series)
            {
                auto series = std::make_shared<Typed::Series>(each.name);
                std::vector<Typed::DataPtr> list;
                for (std::size_t i = 0; i < each.values.size(); ++i)
                    if (each.values[i])
                        list.push_back(std::make_shared<Typed::Data>(data.places[i], *each.values[i]));
                series->getData().setAll(list);
                all.push_back(std::move(series));
            }
            points->setAlternativeRowFillVisible(false);
            points->getData().setAll(all);
            for (const auto& series : all)
                for (const auto& point : series->getData())
                    tell(point->getNode(), written(point->getXValue()) + "\n" + series->getName() + ": " + sheet::numberText(point->getYValue()));
            result = points;
            break;
        }
        }
        if (chart.kind != Kind::Pie)
            result->setLegendVisible(data.series.size() > 1);
        // Without a title of its own a chart of one column is called as the column.
        result->setTitle(!chart.title.empty() ? chart.title : data.series.size() == 1 ? data.series.front().name : std::string());
        result->getStyleClass().add("sheet-chart");
        result->setAnimated(false);
        result->setMinSize(0, 0);
        return result;
    }

    // --- the question -------------------------------------------------------------------------------------------------

    std::optional<Chart> dialogs::editChart(Host& host, const sheet::Workbook& book, int index, const std::vector<int>& rows, const Chart& present)
    {
        const auto& sheet = book.sheet(index);
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Chart");
        dialog.setHeaderText("What does the chart show?");
        dialog.setResizable(true);
        const ButtonType accept("OK", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});

        auto kind = std::make_shared<ComboBox<std::string>>();
        for (const auto& [which, name] : KINDS)
        {
            kind->getItems().add(name);
            if (which == present.kind)
                kind->setValue(name);
        }
        auto title = std::make_shared<TextField>(present.title);
        title->setPromptText("Title");
        auto labels = std::make_shared<ComboBox<std::string>>();
        labels->getItems().add("The numbers of the rows");
        for (int column = 0; column < sheet.columnCount(); ++column)
            labels->getItems().add(nameOf(sheet, column));
        labels->getSelectionModel()->select(present.labels + 1);
        auto first = std::make_shared<TextField>(std::to_string(present.firstRow + 1)), last = std::make_shared<TextField>(present.lastRow < 0 ? std::string() : std::to_string(present.lastRow + 1));
        first->setPrefColumnCount(5);
        last->setPrefColumnCount(5);
        last->setPromptText("end");
        auto range = std::make_shared<HBox>(6.0, first, std::make_shared<Label>("to"), last);
        range->setAlignment(Pos::CENTER_LEFT);
        auto columns = std::make_shared<VBox>(4.0);
        std::vector<std::shared_ptr<CheckBox>> boxes;
        for (int column = 0; column < sheet.columnCount(); ++column)
        {
            auto box = std::make_shared<CheckBox>(nameOf(sheet, column));
            box->setMnemonicParsing(false);
            box->setSelected(std::ranges::find(present.values, column) != present.values.end());
            columns->getChildren().add(box);
            boxes.push_back(std::move(box));
        }
        auto scroll = std::make_shared<ScrollPane>(columns);
        scroll->setFitToWidth(true);
        scroll->setPrefViewportHeight(px(190));
        scroll->getStyleClass().add("contents-scroll");
        VBox::setVgrow(scroll, Priority::ALWAYS);
        auto namesLabel = std::make_shared<Label>();
        auto form = std::make_shared<VBox>(8.0, kind, title, namesLabel, labels, std::make_shared<Label>("Columns with the numbers:"), scroll, std::make_shared<Label>("Rows:"), range);
        form->setPrefWidth(px(270));
        form->setMinWidth(px(230));
        auto preview = std::make_shared<StackPane>();
        preview->setPrefSize(px(480), px(340));
        preview->setMinSize(px(200), px(150));
        HBox::setHgrow(preview, Priority::ALWAYS);
        auto problem = styledLabel("", "error-text"), note = styledLabel("", "dim small");
        for (const auto& each : {problem, note})
            each->setWrapText(true);
        dialog.getDialogPane()->setContent(std::make_shared<VBox>(8.0, std::make_shared<HBox>(12.0, form, preview), note, problem));

        // The chart as it was asked for, or why it cannot be.
        const auto read = [&, uuid = present.uuid](std::string& wrong) {
            Chart chart;
            chart.uuid = uuid;
            chart.title = trim(title->getText());
            for (const auto& [which, name] : KINDS)
                if (kind->getValue() == name)
                    chart.kind = which;
            chart.labels = std::max(0, labels->getSelectionModel()->getSelectedIndex()) - 1;
            for (std::size_t i = 0; i < boxes.size(); ++i)
                if (boxes[i]->isSelected())
                    chart.values.push_back(static_cast<int>(i));
            const auto row = [&](const TextField& field, int otherwise) {
                const std::string text = trim(field.getText());
                int number = 0;
                if (text.empty())
                    return otherwise;
                const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
                if (error != std::errc() || end != text.data() + text.size() || number < 2 || number > sheet.rowCount())
                    wrong = "The rows are numbers from 2 to " + std::to_string(sheet.rowCount()) + ".";
                return number - 1;
            };
            chart.firstRow = row(*first, 1);
            chart.lastRow = row(*last, -1);
            if (wrong.empty() && chart.lastRow >= 0 && chart.lastRow < chart.firstRow)
                wrong = "The last row is in front of the first one.";
            if (wrong.empty() && chart.values.empty())
                wrong = "Choose a column with numbers.";
            if (wrong.empty() && chart.values.size() > static_cast<std::size_t>(sheet::MOST_SERIES))
                wrong = "A chart shows " + std::to_string(sheet::MOST_SERIES) + " columns at most.";
            return chart;
        };
        const auto show = [&] {
            std::string wrong;
            const Chart chart = read(wrong);
            namesLabel->setText(chart.kind == Kind::Points ? "Across (x):" : "Names:");
            problem->setText(wrong);
            note->setText("");
            preview->getChildren().clear();
            if (!wrong.empty())
                return;
            const auto data = sheet::dataOf(book, index, chart, rows);
            note->setText(data.note + (chart.kind == Kind::Pie && chart.values.size() > 1 ? (data.note.empty() ? "" : " ") + std::string("A pie shows the first of the columns.") : std::string()));
            if (!data.labels.empty())
                preview->getChildren().add(chartOf(chart, data));
        };
        for (const auto& box : {kind, labels})
            box->valueProperty().addListener([&show](const auto&, const std::string&, const std::string&) { show(); });
        for (const auto& field : {title, first, last})
            field->textProperty().addListener([&show](const auto&, const std::string&, const std::string&) { show(); });
        for (const auto& box : boxes)
            box->selectedProperty().addListener([&show](const auto&, const bool&, const bool&) { show(); });
        show();
        dialog.getDialogPane()->lookupButton(accept)->addEventFilter(event::ActionEvent::ACTION, [&](event::ActionEvent& event) {
            std::string wrong;
            (void)read(wrong);
            if (!wrong.empty())
                event.consume();
        });
        if (wait(dialog) != accept)
            return std::nullopt;
        std::string wrong;
        return read(wrong);
    }

    // --- at the side --------------------------------------------------------------------------------------------------

    SheetCharts::SheetCharts(Host& host, Callbacks callbacks) : host_(host), callbacks_(std::move(callbacks))
    {
        getStyleClass().add("sheet-charts");
        auto title = styledLabel("Charts", "sheet-charts-title");
        auto bar = std::make_shared<HBox>(4.0, title, spring(), toolButton("+ Chart", "Add a chart for the selected cells", [this] { callbacks_.add(); }), toolButton("✕", "Hide the charts", [this] { callbacks_.hide(); }));
        bar->setAlignment(Pos::CENTER_LEFT);
        bar->getStyleClass().add("sheet-charts-bar");
        setTop(bar);
        all_ = std::make_shared<VBox>(10.0);
        all_->setPadding(geometry::Insets(8));
        auto scroll = std::make_shared<ScrollPane>(all_);
        scroll->setFitToWidth(true);
        scroll->getStyleClass().add("contents-scroll");
        setCenter(scroll);
        setMinWidth(px(200));
        setPrefWidth(px(420));
    }

    void SheetCharts::show(const sheet::Workbook& book, int index, const std::vector<int>& rows)
    {
        const auto& charts = book.sheet(index).charts;
        std::vector<Shown> now;
        for (const auto& chart : charts)
        {
            auto data = sheet::dataOf(book, index, chart, rows);
            const auto before = std::ranges::find_if(shown_, [&](const Shown& each) { return each.chart == chart && each.data == data; });
            NodePtr node = before != shown_.end() ? before->node : boxOf(chart, data);
            now.push_back({chart, std::move(data), std::move(node)});
        }
        const bool isSame = std::ranges::equal(now, shown_, {}, &Shown::node, &Shown::node);
        shown_ = std::move(now);
        if (isSame)
            return;
        std::vector<NodePtr> nodes;
        for (const auto& each : shown_)
            nodes.push_back(each.node);
        all_->getChildren().setAll(nodes);
    }

    NodePtr SheetCharts::boxOf(const Chart& chart, const ChartData& data)
    {
        // Later, as the button goes with the chart that it changes.
        const auto button = [&](const std::string& text, const std::string& tip, const std::function<void(const std::string&)>& action) {
            return toolButton(text, tip, [this, action, uuid = chart.uuid] { later([action, uuid] { action(uuid); }); });
        };
        auto note = styledLabel(data.note, "dim small");
        note->setWrapText(true);
        HBox::setHgrow(note, Priority::ALWAYS);
        note->setMaxWidth(1e6);
        auto line = std::make_shared<HBox>(2.0, note, button("Edit…", "Change what the chart shows", callbacks_.edit), button("Delete", "Delete the chart; Ctrl+Z brings it back", callbacks_.remove));
        line->setAlignment(Pos::CENTER_LEFT);
        auto box = std::make_shared<VBox>(2.0, line);
        if (!data.labels.empty())
        {
            const auto node = std::dynamic_pointer_cast<Region>(chartOf(chart, data));
            node->setPrefHeight(px(chart.kind == Kind::Pie ? 300 : 270));
            node->setPrefWidth(px(300));
            box->getChildren().add(node);
        }
        box->getStyleClass().add("sheet-chart-box");
        return box;
    }
}
