#include "treemd/ui/SheetChart.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numbers>
#include <numeric>

#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui
{
    namespace
    {
        using treemd::core::sheet::Chart;
        using treemd::core::sheet::ChartData;
        using Kind = Chart::Kind;
        using namespace treemd::core::utils;

        constexpr std::array<std::pair<Kind, const char*>, 6> KINDS{
            {{Kind::Bars, "Bars"}, {Kind::StackedBars, "Stacked bars"}, {Kind::Lines, "Lines"}, {Kind::Areas, "Areas"}, {Kind::Pie, "Pie"}, {Kind::Points, "Points"}}};
        constexpr std::size_t MOST_SYMBOLS = 100; ///< with more points in a line they would cover it
        constexpr double TICK = 8, TICK_GAP = 3;  ///< the marks of an axis, and between them and their labels
        constexpr double LETTERS = 0.833;         ///< the size of the labels of an axis, to that of the others
        constexpr double MARGIN = 5;              ///< at both ends of an axis with names
        constexpr double BAR_GAP = 2, NAME_GAP = 10; ///< between the bars of a name, and between those of two names

        std::string nameOf(const core::sheet::Sheet& sheet, int column) { return core::sheet::columnName(column) + ": " + sheet.nameOf(column); }

        QColor colorOf(std::size_t series) { return theme().chart[series % theme().chart.size()]; }

        QFont fontOf(const QFont& usual, double size, bool isBold = false)
        {
            QFont font = usual;
            font.setPixelSize(std::max(6, static_cast<int>(std::lround(letterSize() * size))));
            font.setBold(isBold);
            return font;
        }

        /// One of the two axes: where its marks and its values are, in lengths from its left or its upper end.
        struct Axis
        {
            std::vector<double> marks;
            std::vector<QString> labels;
            double widest = 0;     ///< of the labels
            bool isTurned = false; ///< the labels are written from the top to the bottom, as they are too wide
            std::function<double(double)> placeOf;
            std::optional<double> zero;

            void measure(const QFontMetricsF& letters)
            {
                for (const auto& each : labels)
                    widest = std::max(widest, letters.horizontalAdvance(each));
            }
        };

        /// The least of 1, 2.5 and 5 times a power of ten that is not below a value.
        double niceUnit(double atLeast)
        {
            const double power = std::pow(10, std::floor(std::log10(atLeast)));
            for (const double step : {1.0, 2.5, 5.0})
                if (step * power >= atLeast * (1 - 1e-9))
                    return step * power;
            return 10 * power;
        }

        /// An axis for these values. It begins and ends at a mark, and has as many marks as there is room for their labels.
        Axis numberAxis(const std::vector<double>& values, bool hasZero, bool isUpright, double length, const QFontMetricsF& letters,
                        const std::function<std::string(double)>& textOf)
        {
            const auto [first, last] = std::ranges::minmax_element(values);
            double least = values.empty() ? 0 : *first, most = values.empty() ? 100 : *last;
            if (hasZero)
                least = std::min(least, 0.0), most = std::max(most, 0.0);
            // A little air around the values, but not beyond zero.
            const double air = 0.01 * (most == least ? std::abs(least) : most - least);
            const double low = least >= 0 ? std::max(0.0, least - air) : least - air, high = most <= 0 ? std::min(0.0, most + air) : most + air;
            Axis axis;
            double lower = low, upper = high;
            if (high > low)
            {
                const double mostMarks = std::max(2.0, std::floor(length / (2 * letterSize() * LETTERS)));
                for (double unit = niceUnit((high - low) / 20);; unit = niceUnit(unit * 1.01))
                {
                    lower = std::floor(low / unit + 1e-9) * unit + 0.0;
                    const auto count = static_cast<int>(std::lround(std::ceil(high / unit - 1e-9) - lower / unit));
                    upper = lower + count * unit;
                    if (count > 20 || std::ceil((high - low) / unit - 1e-9) > mostMarks)
                        continue;
                    axis.marks.clear();
                    axis.labels.clear();
                    double wide = 0, firstWide = 0;
                    for (int i = 0; i <= count; ++i)
                    {
                        axis.marks.push_back(std::abs(lower + i * unit) < unit * 1e-9 ? 0 : lower + i * unit);
                        axis.labels.push_back(qs(textOf(axis.marks.back())));
                        const double size = isUpright ? letters.height() : letters.horizontalAdvance(axis.labels.back());
                        firstWide = i == 0 ? size : firstWide;
                        wide = std::max(wide, size);
                    }
                    if (count <= 1 || (count - 1) * (firstWide / 2 + 6 + wide / 2) <= length)
                        break;
                }
            }
            else
            {
                axis.marks = {low};
                axis.labels = {qs(textOf(low))};
            }
            axis.placeOf = [=](double value) {
                const double from = upper > lower ? (value - lower) / (upper - lower) * length : 0;
                return isUpright ? length - from : from;
            };
            if (lower <= 0 && upper >= 0)
                axis.zero = axis.placeOf(0);
            for (double& mark : axis.marks)
                mark = axis.placeOf(mark);
            axis.measure(letters);
            return axis;
        }

        /// An axis with a name for each number from 0 on, at the middle of its room.
        Axis nameAxis(const std::vector<std::string>& names, bool isInside, double length, const QFontMetricsF& letters)
        {
            Axis axis;
            const double room = std::max(0.0, length - 2 * MARGIN) / static_cast<double>(std::max<std::size_t>(1, names.size() - (isInside || names.empty() ? 0 : 1)));
            axis.placeOf = [=](double number) { return MARGIN + (number + (isInside ? 0.5 : 0)) * room; };
            for (std::size_t i = 0; i < names.size(); ++i)
            {
                axis.marks.push_back(axis.placeOf(static_cast<double>(i)));
                axis.labels.push_back(qs(names[i]));
            }
            axis.measure(letters);
            axis.isTurned = axis.widest > room;
            return axis;
        }

        /// Which labels are written: every so many if there is no room for all, and none that would touch the first or the last one.
        std::vector<bool> written(const Axis& axis, bool isUpright, double length, const QFontMetricsF& letters)
        {
            const std::size_t count = axis.labels.size();
            std::vector<double> sizes;
            for (const auto& each : axis.labels)
                sizes.push_back(isUpright || axis.isTurned ? letters.height() : letters.horizontalAdvance(each));
            std::vector<bool> result(count, true);
            if (count == 0)
                return result;
            if (const double widest = std::round(*std::ranges::max_element(sizes)); length < std::accumulate(sizes.begin(), sizes.end(), 0.0))
            {
                const auto every = static_cast<std::size_t>(static_cast<double>(count) * widest / length) + 1;
                for (std::size_t i = 0; i < count; ++i)
                    result[i] = i % every == 0;
            }
            else if (count > 2)
            {
                const auto touch = [&](std::size_t a, std::size_t b) { return std::abs(axis.marks[b] - axis.marks[a]) - (sizes[a] + sizes[b]) / 2 < 3; };
                if (touch(0, 1))
                    result[1] = false;
                if (touch(count - 2, count - 1))
                    result[count - 2] = false;
            }
            return result;
        }
    }

    // --- ChartView ----------------------------------------------------------------------------------------------------

    ChartView::ChartView(Chart chart, ChartData numbers) : chart_(std::move(chart)), numbers_(std::move(numbers))
    {
        setClass(this, "sheet-chart");
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        telling_.setSingleShot(true);
        telling_.setInterval(100);
        connect(&telling_, &QTimer::timeout, this, [this] { QToolTip::showText(mouse_, told_, this); });
    }

    std::string ChartView::title() const { return !chart_.title.empty() ? chart_.title : numbers_.series.size() == 1 ? numbers_.series.front().name : std::string(); }

    QSize ChartView::sizeHint() const { return {px(300), px(chart_.kind == Kind::Pie ? 300 : 270)}; }

    void ChartView::mouseMoveEvent(QMouseEvent* event)
    {
        QString text;
        for (const auto& mark : marks_) // the last one is above the others
            if (mark.place.contains(event->position()))
                text = mark.text;
        mouse_ = event->globalPosition().toPoint();
        if (text == told_)
            return;
        told_ = text;
        QToolTip::hideText();
        text.isEmpty() ? telling_.stop() : telling_.start();
    }

    void ChartView::leaveEvent(QEvent*)
    {
        told_.clear();
        telling_.stop();
    }

    QString ChartView::textOf(std::size_t series, std::size_t point) const
    {
        const std::string where = chart_.kind == Kind::Points ? core::sheet::Value::of(numbers_.places[point], numbers_.placesShape).shown() : treemd::core::utils::trim(numbers_.labels[point]);
        return qs(where + "\n" + numbers_.series[series].name + ": " + core::sheet::numberText(*numbers_.series[series].values[point]));
    }

    void ChartView::paintEvent(QPaintEvent*)
    {
        marks_.clear();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const double edge = px(2), inside = px(4);
        QRectF room = QRectF(rect()).adjusted(edge, edge, -edge, -edge);
        if (const std::string text = title(); !text.empty())
        {
            painter.setFont(fontOf(font(), 1.1, true));
            painter.setPen(theme().text);
            const QFontMetricsF letters(painter.font());
            painter.drawText(QRectF(room.left(), room.top(), room.width(), letters.height()), Qt::AlignCenter | Qt::TextSingleLine,
                             letters.elidedText(qs(text), Qt::ElideRight, room.width()));
            room.setTop(room.top() + std::ceil(letters.height()));
        }
        if (chart_.kind == Kind::Pie || numbers_.series.size() > 1)
            drawLegend(painter, room);
        room.adjust(inside, inside, -inside, -inside);
        if (room.width() <= 0 || room.height() <= 0)
            return;
        chart_.kind == Kind::Pie ? drawPie(painter, room) : drawPlot(painter, room);
    }

    namespace
    {
        /// The names of the slices, with how much of the whole each one is.
        std::vector<std::string> slicesOf(const ChartData& data)
        {
            double whole = 0;
            const auto& values = data.series.front().values;
            for (const auto& value : values)
                whole += value.value_or(0);
            std::vector<std::string> names;
            for (std::size_t i = 0; i < data.labels.size(); ++i)
            {
                char share[32];
                std::snprintf(share, sizeof share, " (%.0f %%)", values[i].value_or(0) / whole * 100);
                names.push_back(trim(data.labels[i]) + share);
            }
            return names;
        }
    }

    void ChartView::drawLegend(QPainter& painter, QRectF& room) const
    {
        std::vector<std::string> names;
        if (chart_.kind == Kind::Pie)
            names = slicesOf(numbers_);
        else
            for (const auto& each : numbers_.series)
                names.push_back(each.name);
        const bool isBox = chart_.kind == Kind::Bars || chart_.kind == Kind::StackedBars || chart_.kind == Kind::Pie;
        const double symbol = isBox ? 16 : chart_.kind == Kind::Areas ? 12 : 10;
        constexpr double PADDING = 6, GAP = 5, TEXT_GAP = 4;
        painter.setFont(fontOf(font(), 1));
        const QFontMetricsF letters(painter.font());
        // All have the room of the largest one.
        double wide = 0;
        for (const auto& name : names)
            wide = std::max(wide, std::ceil(symbol + TEXT_GAP + letters.horizontalAdvance(qs(name))));
        const double most = room.width() - 2 * PADDING, high = std::ceil(std::max(symbol, letters.height()));
        wide = std::min(wide, most);
        if (names.empty() || most <= 0)
            return;
        const int count = static_cast<int>(names.size()), columns = std::clamp(static_cast<int>((most + GAP) / (wide + GAP)), 1, count),
                  lines = (count + columns - 1) / columns;
        const double height = std::min(room.height(), 2 * PADDING + lines * (high + GAP) - GAP);
        const double left = room.left() + (room.width() - columns * (wide + GAP) + GAP) / 2, top = room.bottom() - height + PADDING;
        room.setBottom(room.bottom() - height);
        for (int i = 0; i < count; ++i)
        {
            const QRectF box(left + i % columns * (wide + GAP), top + i / columns * (high + GAP), wide, high);
            const QRectF sign(box.left(), box.top() + (high - symbol) / 2, symbol, symbol);
            painter.setPen(Qt::NoPen);
            painter.setBrush(colorOf(static_cast<std::size_t>(i)));
            const double round = chart_.kind == Kind::Pie || !isBox ? chart_.kind == Kind::Areas ? 3 : 5 : 0;
            painter.drawRoundedRect(sign, round, round);
            if (chart_.kind == Kind::Lines || chart_.kind == Kind::Areas)
            {
                const double line = chart_.kind == Kind::Lines ? 2 : 1;
                painter.setBrush(theme().field);
                painter.drawRoundedRect(sign.adjusted(line, line, -line, -line), round - line, round - line);
            }
            painter.setPen(theme().text);
            const QRectF text = box.adjusted(symbol + TEXT_GAP, 0, 1, 0);
            painter.drawText(text, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                             letters.elidedText(qs(names[static_cast<std::size_t>(i)]), Qt::ElideRight, text.width()));
        }
    }

    void ChartView::drawPie(QPainter& painter, const QRectF& room)
    {
        const auto names = slicesOf(numbers_);
        const auto& values = numbers_.series.front().values;
        double whole = 0;
        for (const auto& value : values)
            whole += std::max(0.0, value.value_or(0));
        if (whole <= 0)
            return;
        const double radius = std::min(room.width(), room.height()) / 2;
        const QRectF circle(room.center() - QPointF(radius, radius), QSizeF(2 * radius, 2 * radius));
        double angle = 0; // from the right side, as the hands of a clock go
        for (std::size_t i = 0; i < names.size(); ++i)
        {
            const double value = values[i].value_or(0), turn = -360 * std::max(0.0, value) / whole;
            if (turn == 0)
                continue;
            QPainterPath slice;
            if (turn > -360)
            {
                slice.moveTo(circle.center());
                slice.arcTo(circle, angle, turn);
                slice.closeSubpath();
            }
            else
                slice.addEllipse(circle);
            angle += turn;
            painter.setPen(QPen(theme().background, 1));
            painter.setBrush(colorOf(i));
            painter.drawPath(slice);
            marks_.push_back({slice, qs(names[i] + "\n" + core::sheet::numberText(value))});
        }
    }

    void ChartView::drawPoint(QPainter& painter, const QPointF& place, std::size_t series, const QString& text)
    {
        const double radius = chart_.kind == Kind::Areas ? 3 : 5, line = chart_.kind == Kind::Areas ? 1 : 2;
        painter.setPen(Qt::NoPen);
        painter.setBrush(colorOf(series));
        painter.drawEllipse(place, radius, radius);
        if (chart_.kind != Kind::Points)
        {
            painter.setBrush(theme().field);
            painter.drawEllipse(place, radius - line, radius - line);
        }
        QPainterPath around;
        around.addEllipse(place, radius, radius);
        marks_.push_back({around, text});
    }

    void ChartView::drawPlot(QPainter& painter, const QRectF& room)
    {
        const Theme& t = theme();
        const bool isPoints = chart_.kind == Kind::Points, isStacked = chart_.kind == Kind::StackedBars, isBars = chart_.kind == Kind::Bars || isStacked;
        const QFont small = fontOf(font(), LETTERS);
        const QFontMetricsF letters(small), usual(fontOf(font(), 1));

        // What the bars of a name stand on, for each series: those below zero hang one below the other.
        const std::size_t count = numbers_.labels.size();
        std::vector<std::vector<double>> grounds(numbers_.series.size(), std::vector<double>(count, 0));
        std::vector<double> values, above(count, 0), below(count, 0);
        for (std::size_t s = 0; s < numbers_.series.size(); ++s)
            for (std::size_t i = 0; i < count; ++i)
                if (const auto& value = numbers_.series[s].values[i]; value && isStacked)
                {
                    double& sum = (*value < 0 ? below : above)[i];
                    grounds[s][i] = sum;
                    values.push_back(sum += *value);
                }
                else if (value)
                    values.push_back(*value);

        const auto upright = [&](double length) {
            return numberAxis(values, isBars || chart_.kind == Kind::Areas, true, length, letters, [](double value) { return core::sheet::numberText(value); });
        };
        const auto across = [&](double length) {
            if (!isPoints)
                return nameAxis(numbers_.labels, isBars, length, letters);
            std::vector<double> places; // of the points that are drawn
            for (std::size_t i = 0; i < count; ++i)
                if (std::ranges::any_of(numbers_.series, [i](const auto& series) { return series.values[i].has_value(); }))
                    places.push_back(numbers_.places[i]);
            return numberAxis(places, false, false, length, letters, [shape = numbers_.placesShape](double place) {
                return shape == core::sheet::Value::Shape::Plain ? core::sheet::numberText(place) : core::sheet::Value::of(place, shape).shown();
            });
        };
        // The size of one axis depends on the length of the other.
        const double nameHeight = isPoints && !numbers_.across.empty() ? usual.height() + 4 : 0;
        double leftWidth = 0, bottomHeight = 0;
        for (int i = 0; i < 2; ++i)
        {
            leftWidth = std::min(room.width(), std::ceil(TICK + TICK_GAP + upright(std::max(1.0, room.height() - bottomHeight)).widest));
            const Axis axis = across(std::max(1.0, room.width() - leftWidth));
            bottomHeight = std::min(room.height(), std::ceil(TICK + TICK_GAP + (axis.isTurned ? axis.widest : letters.height()) + nameHeight));
        }
        const QRectF plot = QRectF(room.left() + leftWidth, room.top(), room.width() - leftWidth, room.height() - bottomHeight).toAlignedRect();
        if (plot.width() <= 0 || plot.height() <= 0)
            return;
        const Axis x = across(plot.width()), y = upright(plot.height());

        painter.save();
        painter.translate(plot.topLeft());
        const double width = plot.width(), height = plot.height();
        const auto line = [&](double fromX, double fromY, double toX, double toY, const QColor& color) {
            painter.fillRect(QRectF(QPointF(std::floor(fromX), std::floor(fromY)), QPointF(std::floor(toX), std::floor(toY))), color);
        };
        const auto lineAcross = [&](double at, const QColor& color) { line(0, at, width, at + 1, color); };
        const auto lineUpright = [&](double at, const QColor& color) { line(at, 0, at + 1, height, color); };
        painter.fillRect(QRectF(0, 0, width, height), t.field);
        for (const double mark : y.marks)
            if (mark > 0.5 && mark < height - 0.5)
                lineAcross(mark, t.line);
        if (isPoints)
            for (const double mark : x.marks)
                if (mark > 0.5 && mark < width - 0.5)
                    lineUpright(mark, t.line);
        if (y.zero)
            lineAcross(*y.zero, derived(t.text, 30));
        if (isPoints && x.zero)
            lineUpright(*x.zero, derived(t.text, 30));

        // What is drawn ends at the axes.
        painter.save();
        painter.setClipRect(QRectF(0, 0, width + 1, height + 1));
        const auto seriesCount = static_cast<double>(numbers_.series.size());
        const double nameRoom = count > 0 ? x.placeOf(1) - x.placeOf(0) : 0;
        const double thick = std::max(1.0, isStacked ? nameRoom - NAME_GAP : (nameRoom - NAME_GAP - BAR_GAP) / seriesCount - BAR_GAP);
        const double all = isStacked ? thick : seriesCount * thick + (seriesCount - 1) * BAR_GAP;
        const bool hasSymbols = isPoints || count <= MOST_SYMBOLS;
        for (std::size_t s = 0; s < numbers_.series.size(); ++s)
        {
            QPolygonF points;
            std::vector<std::size_t> numbers;
            for (std::size_t i = 0; i < count; ++i)
            {
                const auto& value = numbers_.series[s].values[i];
                if (!value)
                    continue;
                const double middle = x.placeOf(isPoints ? numbers_.places[i] : static_cast<double>(i));
                if (isBars)
                {
                    const double from = y.placeOf(grounds[s][i]), to = y.placeOf(grounds[s][i] + *value);
                    const QRectF bar(middle - all / 2 + (isStacked ? 0 : static_cast<double>(s) * (thick + BAR_GAP)), std::min(from, to), thick, std::abs(from - to));
                    painter.fillRect(bar, colorOf(s));
                    QPainterPath around;
                    around.addRect(bar);
                    marks_.push_back({around, textOf(s, i)});
                    continue;
                }
                points.append(QPointF(middle, y.placeOf(*value)));
                numbers.push_back(i);
            }
            if (points.isEmpty())
                continue;
            if (chart_.kind == Kind::Areas)
            {
                QPolygonF area = points;
                area.append(QPointF(points.back().x(), y.placeOf(0)));
                area.append(QPointF(points.front().x(), y.placeOf(0)));
                painter.setPen(Qt::NoPen);
                painter.setBrush(t.area[s % t.area.size()]);
                painter.drawPolygon(area);
            }
            if (!isPoints)
            {
                painter.setPen(QPen(colorOf(s), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                painter.drawPolyline(points);
            }
            if (hasSymbols)
                for (qsizetype i = 0; i < points.size(); ++i)
                    drawPoint(painter, points[i], s, textOf(s, numbers[static_cast<std::size_t>(i)]));
        }
        painter.restore();

        // The axes.
        const QColor edge = derived(t.background, -20);
        painter.setFont(small);
        line(-1, 0, 0, height + 1, edge);
        line(0, height, width, height + 1, edge);
        const auto atLeft = written(y, true, height, letters), atBottom = written(x, false, width, letters);
        for (std::size_t i = 0; i < y.marks.size(); ++i)
        {
            const double at = y.marks[i];
            line(-TICK, at, 0, at + 1, edge);
            painter.setPen(derived(t.text, 20));
            if (atLeft[i])
                painter.drawText(QRectF(-leftWidth, at - letters.height() / 2, leftWidth - TICK - TICK_GAP, letters.height()),
                                 Qt::AlignRight | Qt::AlignVCenter | Qt::TextDontClip, y.labels[i]);
        }
        for (std::size_t i = 0; i < x.marks.size(); ++i)
        {
            const double at = x.marks[i], from = height + TICK + TICK_GAP;
            line(at, height, at + 1, height + TICK, edge);
            if (!atBottom[i])
                continue;
            painter.setPen(derived(t.text, 20));
            if (!x.isTurned)
            {
                const double wide = letters.horizontalAdvance(x.labels[i]) + 2;
                // The first and the last one may be wider than what is left beside the axis.
                const double left = std::max(-plot.left(), std::min(at - wide / 2, this->width() - plot.left() - wide));
                painter.drawText(QRectF(left, from, wide, letters.height()), Qt::AlignCenter | Qt::TextDontClip, x.labels[i]);
                continue;
            }
            painter.save();
            painter.translate(at, from);
            painter.rotate(90);
            painter.drawText(QRectF(0, -letters.height() / 2, x.widest, letters.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, x.labels[i]);
            painter.restore();
        }
        if (nameHeight > 0)
        {
            painter.setFont(fontOf(font(), 1));
            painter.setPen(t.text);
            painter.drawText(QRectF(0, height + bottomHeight - nameHeight, width, nameHeight), Qt::AlignCenter | Qt::TextSingleLine, qs(numbers_.across));
        }
        painter.restore();
        for (auto& mark : marks_)
            mark.place.translate(plot.topLeft());
    }

    QWidget* chartOf(const Chart& chart, const ChartData& data) { return new ChartView(chart, data); }

    // --- the question -------------------------------------------------------------------------------------------------

    std::optional<Chart> dialogs::editChart(Host& host, const sheet::Workbook& book, int index, const std::vector<int>& rows, const Chart& present)
    {
        const auto& sheet = book.sheet(index);
        Box dialog(owner(host), "Chart", "What does the chart show?");
        dialog.addCancel();
        auto* accept = dialog.addButton("OK", Box::Place::Accept);

        auto* kind = new QComboBox;
        for (const auto& [which, name] : KINDS)
            kind->addItem(name, static_cast<int>(which));
        kind->setCurrentIndex(kind->findData(static_cast<int>(present.kind)));
        auto* title = new LineField(qs(present.title));
        title->setPlaceholderText("Title");
        auto* labels = new QComboBox;
        labels->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); // a long heading does not make the dialog wider
        labels->addItem("The numbers of the rows");
        for (int each = 0; each < sheet.columnCount(); ++each)
            labels->addItem(qs(nameOf(sheet, each)));
        labels->setCurrentIndex(present.labels + 1);
        auto *first = new LineField(QString::number(present.firstRow + 1)), *last = new LineField(present.lastRow < 0 ? QString() : QString::number(present.lastRow + 1));
        last->setPlaceholderText("end");
        for (QLineEdit* each : {first, last})
            each->setFixedWidth(each->fontMetrics().horizontalAdvance('W') * 5 + px(15));
        std::vector<QCheckBox*> boxes;
        auto* columns = ui::column(4, {});
        for (int each = 0; each < sheet.columnCount(); ++each)
        {
            auto* box = new QCheckBox;
            box->setText(plain(str(box->fontMetrics().elidedText(qs(nameOf(sheet, each)), Qt::ElideRight, px(270) - px(48))))); // beside the box and the scroll bar
            boxes.push_back(box);
            boxes.back()->setChecked(std::ranges::find(present.values, each) != present.values.end());
            columns->layout()->addWidget(boxes.back());
        }
        static_cast<QBoxLayout*>(columns->layout())->addStretch(1);
        auto* scroll = new Sized<ScrollColumn>(QSize(px(250), px(190)), columns, "side-bar");
        auto* namesLabel = label("");
        auto* form = ui::column(8, {row(0, {kind, spring()}), title, namesLabel, labels, label("Columns with the numbers:"), scroll, label("Rows:"),
                                    row(6, {first, label("to"), last, spring()})});
        static_cast<QBoxLayout*>(form->layout())->setStretchFactor(scroll, 1);
        form->setFixedWidth(px(270));
        auto* preview = new Sized<QWidget>(QSize(px(480), px(340)));
        auto* shown = new QVBoxLayout(preview);
        shown->setContentsMargins(0, 0, 0, 0);
        preview->setMinimumSize(px(200), px(150));
        auto* both = row(12, {form, preview});
        static_cast<QBoxLayout*>(both->layout())->setStretchFactor(preview, 1);
        auto *problem = wrappedLabel("", "error-text"), *note = wrappedLabel("", "dim small");
        auto* content = ui::column(8, {both, note, problem});
        static_cast<QBoxLayout*>(content->layout())->setStretchFactor(both, 1);
        dialog.setContent(content);

        // The chart as it was asked for, or why it cannot be.
        const auto read = [&](std::string& wrong) {
            Chart chart;
            chart.uuid = present.uuid;
            chart.title = trim(str(title->text()));
            chart.kind = static_cast<Kind>(kind->currentData().toInt());
            chart.labels = std::max(0, labels->currentIndex()) - 1;
            for (std::size_t i = 0; i < boxes.size(); ++i)
                if (boxes[i]->isChecked())
                    chart.values.push_back(static_cast<int>(i));
            const auto numberIn = [&](const QLineEdit* field, int otherwise) {
                const std::string text = trim(str(field->text()));
                int number = 0;
                if (text.empty())
                    return otherwise;
                const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
                if (error != std::errc() || end != text.data() + text.size() || number < 2 || number > sheet.rowCount())
                    wrong = "The rows are numbers from 2 to " + std::to_string(sheet.rowCount()) + ".";
                return number - 1;
            };
            chart.firstRow = numberIn(first, 1);
            chart.lastRow = numberIn(last, -1);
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
            problem->setText(qs(wrong));
            note->clear();
            clear(shown);
            if (!wrong.empty())
                return;
            const auto data = sheet::dataOf(book, index, chart, rows);
            std::string said = data.note;
            if (chart.kind == Kind::Pie && chart.values.size() > 1)
                said += (said.empty() ? "" : " ") + std::string("A pie shows the first of the columns.");
            note->setText(qs(said));
            if (!data.labels.empty())
                shown->addWidget(chartOf(chart, data));
        };
        for (const QComboBox* each : {kind, labels})
            QObject::connect(each, &QComboBox::currentIndexChanged, preview, show);
        for (const QLineEdit* each : {title, first, last})
            QObject::connect(each, &QLineEdit::textChanged, preview, show);
        for (const QCheckBox* each : boxes)
            QObject::connect(each, &QCheckBox::toggled, preview, show);
        show();
        dialog.setCheck([&](QPushButton* button) {
            std::string wrong;
            (void)read(wrong);
            return button != accept || wrong.empty();
        });
        if (dialog.wait() != accept)
            return std::nullopt;
        std::string wrong;
        return read(wrong);
    }

    // --- at the side --------------------------------------------------------------------------------------------------

    SheetCharts::SheetCharts(Host& host, Callbacks callbacks) : host_(host), callbacks_(std::move(callbacks))
    {
        setClass(this, "sheet-charts");
        bar_ = row(4, {styledLabel("Charts", "sheet-charts-title"), spring(),
                       toolButton("+ Chart", "Add a chart for the selected cells", [this] { callbacks_.add(); }),
                       toolButton("✕", "Hide the charts", [this] { callbacks_.hide(); })});
        setClass(bar_, "sheet-charts-bar");
        bar_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        auto* content = new QFrame;
        all_ = new QVBoxLayout(content);
        all_->setContentsMargins(8, 8, 8, 8);
        all_->setSpacing(10);
        all_->addStretch(1);
        auto* both = new QVBoxLayout(this);
        both->setContentsMargins(0, 0, 0, 0);
        both->setSpacing(0);
        both->addWidget(bar_);
        both->addWidget(new ScrollColumn(content, "side-bar"), 1);
        applySettings();
    }

    void SheetCharts::applySettings()
    {
        bar_->layout()->setContentsMargins(px(10), px(3), px(6), px(3));
        setMinimumWidth(px(200));
        for (const auto& each : shown_)
            measure(*each.box);
    }

    void SheetCharts::measure(QWidget& box)
    {
        const int edge = px(6) - 1; // and the line around it
        box.layout()->setContentsMargins(edge, edge, edge, edge);
        for (auto* chart : box.findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (hasClass(chart, "sheet-chart"))
                chart->setFixedHeight(chart->sizeHint().height());
    }

    void SheetCharts::show(const core::sheet::Workbook& book, int index, const std::vector<int>& rows)
    {
        std::vector<Shown> now;
        for (const auto& chart : book.sheet(index).charts)
        {
            auto numbers = core::sheet::dataOf(book, index, chart, rows);
            const auto before = std::ranges::find_if(shown_, [&](const Shown& each) { return each.chart == chart && each.numbers == numbers; });
            QWidget* const box = before != shown_.end() ? before->box : boxOf(chart, numbers);
            now.push_back({chart, std::move(numbers), box});
        }
        if (std::ranges::equal(now, shown_, {}, &Shown::box, &Shown::box))
            return;
        for (const auto& each : shown_)
        {
            all_->removeWidget(each.box);
            if (std::ranges::find(now, each.box, &Shown::box) == now.end())
            {
                each.box->hide();
                each.box->deleteLater();
            }
        }
        shown_ = std::move(now);
        for (std::size_t i = 0; i < shown_.size(); ++i)
            all_->insertWidget(static_cast<int>(i), shown_[i].box);
    }

    QWidget* SheetCharts::boxOf(const Chart& chart, const ChartData& numbers)
    {
        // Later, as the button goes with the chart that it changes.
        const auto button = [&](const std::string& text, const std::string& tip, const std::function<void(const std::string&)>& action) {
            return toolButton(text, tip, [this, action, uuid = chart.uuid] { later(this, [action, uuid] { action(uuid); }); });
        };
        auto* note = wrappedLabel(numbers.note, "dim small");
        auto* line = row(2, {note, button("Edit…", "Change what the chart shows", callbacks_.edit),
                             button("Delete", "Delete the chart; Ctrl+Z brings it back", callbacks_.remove)});
        static_cast<QBoxLayout*>(line->layout())->setStretchFactor(note, 1);
        auto* box = column(2, {line, numbers.labels.empty() ? nullptr : chartOf(chart, numbers)});
        setClass(box, "sheet-chart-box");
        measure(*box);
        return box;
    }
}
