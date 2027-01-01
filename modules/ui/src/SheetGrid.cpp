#include "treemd/ui/SheetGrid.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyledItemDelegate>

#include "treemd/ui/CellField.hpp"
#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{
    namespace
    {
        using core::sheet::Cell;
        using core::sheet::Place;

        /// What was copied, with its formulas and styles, as long as the clipboard has the text of it.
        struct Copied
        {
            std::string mark; ///< stands on the clipboard with the text, until something else is copied anywhere
            std::vector<std::vector<Cell>> cells;
            std::vector<std::vector<Place>> places;
            bool isCut = false;
        };
        Copied& copied()
        {
            static Copied last;
            return last;
        }

        constexpr const char* CELLS_FORMAT = "application/x-tree-md-cells";
        constexpr int MOST_LETTERS = 400; ///< of a text that is too long for its cell; no cell is wide enough for more

        bool isArrow(int key) { return key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down; }
        bool isEnter(int key) { return key == Qt::Key_Return || key == Qt::Key_Enter; }
        bool isTab(int key) { return key == Qt::Key_Tab || key == Qt::Key_Backtab; }
        bool isModifier(int key)
        {
            return key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_AltGr || key == Qt::Key_Meta ||
                   key == Qt::Key_CapsLock || key == Qt::Key_NumLock;
        }

        /// What a key writes; empty if it does something else.
        QString typedText(const QKeyEvent& event)
        {
            const QString text = event.text();
            const auto modifiers = event.modifiers();
            // Both Ctrl and Alt is what AltGr gives on some systems.
            const bool isOrder = modifiers.testFlag(Qt::ControlModifier) != modifiers.testFlag(Qt::AltModifier) || modifiers.testFlag(Qt::MetaModifier);
            return isOrder || text.isEmpty() || text.front().unicode() < 0x20 || text.front().unicode() == 0x7F ? QString() : text;
        }

        void drawArrow(QPainter& painter, const QRect& box, bool isUp, const QColor& color)
        {
            const double half = box.width() * 0.26, height = half * (isUp ? -0.6 : 0.6);
            const QPointF middle = QRectF(box).center();
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawPolygon(QPolygonF{middle + QPointF(-half, -height), middle + QPointF(half, -height), middle + QPointF(0, height)});
        }
        /// The lines at the right side of a cell and below it.
        void drawEdges(QPainter& painter, const QRect& box, const QColor& color)
        {
            painter.fillRect(QRect(box.right(), box.top(), 1, box.height()), color);
            painter.fillRect(QRect(box.left(), box.bottom(), box.width(), 1), color);
        }
        void drawFrame(QPainter& painter, const QRectF& box, const QColor& color, double width)
        {
            painter.setPen(QPen(color, width, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(box);
        }

        /// A value of the list, with some room beside it.
        class ChoiceDelegate : public QStyledItemDelegate
        {
        public:
            using QStyledItemDelegate::QStyledItemDelegate;
            void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
            {
                QStyleOptionViewItem all = option;
                initStyleOption(&all, index);
                all.widget->style()->drawPrimitive(QStyle::PE_PanelItemViewItem, &all, painter, all.widget);
                const int edge = px(8);
                painter->setPen(all.state & QStyle::State_Selected ? theme().onAccent : theme().text);
                painter->setFont(all.font);
                painter->drawText(all.rect.adjusted(edge, 0, -edge, 0), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                                  all.fontMetrics.elidedText(all.text, Qt::ElideRight, all.rect.width() - 2 * edge));
            }
        };
    }

    SheetGrid::SheetGrid(Host& host, core::sheet::Workbook& book, Callbacks callbacks)
        : host_(host), book_(book), callbacks_(std::move(callbacks)), across_(new QScrollBar(Qt::Horizontal, this)), down_(new QScrollBar(Qt::Vertical, this)),
          editor_(new CellField(true, this)), choices_(new QListWidget(this)), menu_(new QMenu(this))
    {
        setClass(this, "sheet-grid");
        setFocusPolicy(Qt::TabFocus); // a click gives it the focus too, but only after the text that is being written was stored
        setMouseTracking(true);
        setAttribute(Qt::WA_InputMethodEnabled);
        setAttribute(Qt::WA_OpaquePaintEvent);

        for (QScrollBar* bar : {across_, down_})
        {
            bar->setFocusPolicy(Qt::NoFocus);
            bar->setContextMenuPolicy(Qt::NoContextMenu); // that of the cells comes there
            bar->setCursor(Qt::ArrowCursor);
            // A page is a little less than what is in sight, so that the user sees where it goes on.
            connect(bar, &QScrollBar::actionTriggered, this, [bar](int action) {
                if (action == QAbstractSlider::SliderPageStepAdd || action == QAbstractSlider::SliderPageStepSub)
                    bar->setSliderPosition(bar->value() + (action == QAbstractSlider::SliderPageStepAdd ? 1 : -1) * bar->pageStep() * 9 / 10);
            });
        }
        connect(across_, &QScrollBar::valueChanged, this, [this](int value) { scrollTo(value, scrollY_); });
        connect(down_, &QScrollBar::valueChanged, this, [this](int value) { scrollTo(scrollX_, value); });

        setClass(editor_, "cell-editor");
        editor_->hide();
        editor_->installEventFilter(this);
        connect(editor_, &QPlainTextEdit::textChanged, this, [this] {
            if (!isEditing())
                return;
            refusal_.clear();
            placeEditor();
            callbacks_.moved();
        });

        setClass(choices_, "cell-choices");
        choices_->hide();
        choices_->setItemDelegate(new ChoiceDelegate(choices_));
        choices_->setAlternatingRowColors(true);
        choices_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        choices_->installEventFilter(this);
        connect(choices_, &QListWidget::itemClicked, this, [this] { later(this, [this] { choose(); }); });
        applySettings();
    }

    // --- places -------------------------------------------------------------------------------------------------------

    void SheetGrid::applySettings()
    {
        colors_ = host_.settings().dark
                      ? Colors{"#1b1e23", "#dfe3e8", "#343a44", "#27486b", "#f0f5fb", "#262a31", "#98a1ad", "#3a4657", QColor(0x4a, 0x90, 0xe2, 61),
                               "#5a9ae0", "#6b7686", "#ff8a7a"}
                      : Colors{"#ffffff", "#1f2328", "#d8dce2", "#cfe0f5", "#12304f", "#f3f5f7", "#6b7280", "#dbe4f0", QColor(0x34, 0x78, 0xc0, 41),
                               "#1c5fb0", "#8a94a3", "#c62828"};
        lettersHeight_ = px(22);
        headingLine_ = px(32);
        lineHeight_ = px(25);
        if (index_ < book_.count())
            refresh();
        arrange();
    }

    QFont SheetGrid::fontOf(int style, bool isHeading) const
    {
        QFont made = font();
        made.setPixelSize(static_cast<int>(std::lround(letterSize() * (isHeading ? 1.2 : 1))));
        made.setBold(isHeading || (style & core::sheet::BOLD) != 0);
        made.setItalic((style & core::sheet::ITALIC) != 0);
        return made;
    }

    int SheetGrid::columnWidth(int column) const
    {
        return resized_ && resized_->first == column ? resized_->second : px(sheet().columns[static_cast<std::size_t>(column)].width);
    }

    void SheetGrid::measure()
    {
        edges_.assign(1, 0);
        for (int column = 0; column < sheet().columnCount(); ++column)
            edges_.push_back(edges_.back() + columnWidth(column));
        numbersWidth_ = std::max(px(34), QFontMetrics(fontOf(0, false)).horizontalAdvance(QString::number(sheet().rowCount())) + px(14));
    }

    void SheetGrid::measureLines()
    {
        textHeight_ = CellField::distanceOfLines(fontOf(core::sheet::PLAIN, false));
        headingText_ = CellField::distanceOfLines(fontOf(core::sheet::PLAIN, true));
        headingHeight_ = headingLine_ + (core::sheet::lineCounts(book_, index_, {0}, MOST_HEADING_LINES).front() - 1) * headingText_;
        tops_.assign(1, 0);
        for (const int count : core::sheet::lineCounts(book_, index_, lines_, MOST_LINES))
            tops_.push_back(tops_.back() + lineHeight_ + (count - 1) * textHeight_);
    }

    int SheetGrid::lineAt(int distance) const
    {
        return std::clamp(static_cast<int>(std::ranges::upper_bound(tops_, distance) - tops_.begin()) - 1, 0, std::max(0, lineCount() - 1));
    }

    int SheetGrid::left(int column) const { return numbersWidth_ + edges_[static_cast<std::size_t>(column)] - (column < sheet().frozen ? 0 : scrollX_); }
    int SheetGrid::top(int line) const { return line == HEADING ? lettersHeight_ : lettersHeight_ + headingHeight_ + tops_[static_cast<std::size_t>(line)] - scrollY_; }

    QRect SheetGrid::boxOf(int line, int column) const { return {left(column), top(line), columnWidth(column), heightOf(line)}; }
    QRectF SheetGrid::boundsOf(int line, int column) const { return boxOf(line, column); }

    SheetGrid::Spot SheetGrid::spotAt(QPoint place) const
    {
        Spot spot{HEADING, 0};
        if (place.y() >= lettersHeight_ + headingHeight_ && lineCount() > 0)
            spot.line = lineAt(place.y() - lettersHeight_ - headingHeight_ + scrollY_);
        const int inside = place.x() - numbersWidth_ + (place.x() < frozenRight() ? 0 : scrollX_);
        spot.column = std::clamp(static_cast<int>(std::ranges::upper_bound(edges_, inside) - edges_.begin()) - 1, 0, sheet().columnCount() - 1);
        return spot;
    }

    SheetGrid::Zone SheetGrid::zoneAt(QPoint place) const
    {
        using Kind = Zone::Kind;
        if (book_.count() == 0 || !QRect(QPoint(0, 0), room_).contains(place))
            return {};
        const int x = place.x(), y = place.y();
        const Spot spot = spotAt(place);
        if (hasChoices() && choicesButton().contains(place))
            return {Kind::Choices, cursor_};
        if (spot.line == HEADING && x >= numbersWidth_ && filterButton(spot.column).contains(place))
            return {Kind::Filter, spot};
        if (y < lettersHeight_)
        {
            if (x < numbersWidth_)
                return {Kind::Corner, spot};
            const int reach = px(4), right = left(spot.column) + columnWidth(spot.column);
            if (std::abs(x - right) <= reach)
                return {Kind::Border, spot};
            if (spot.column > 0 && x - left(spot.column) <= reach)
                return {Kind::Border, {spot.line, spot.column - 1}};
            return x <= right ? Zone{Kind::Letters, spot} : Zone{};
        }
        if (spot.line != HEADING && y >= top(spot.line) + heightOf(spot.line))
            return {}; // below the last row
        if (x < numbersWidth_)
            return {Kind::Numbers, spot};
        return x < left(spot.column) + columnWidth(spot.column) ? Zone{Kind::Cells, spot} : Zone{};
    }

    SheetGrid::Area SheetGrid::area() const
    {
        return {std::min(cursor_.line, anchor_.line), std::min(cursor_.column, anchor_.column), std::max(cursor_.line, anchor_.line),
                std::max(cursor_.column, anchor_.column)};
    }

    std::vector<Place> SheetGrid::selected() const
    {
        std::vector<Place> places;
        const Area all = area();
        for (int line = all.top; line <= all.bottom; ++line)
            for (int column = all.left; column <= all.right; ++column)
                places.push_back({rowOf(line), column});
        return places;
    }

    std::set<int> SheetGrid::selectedRows() const
    {
        std::set<int> found;
        const Area all = area();
        for (int line = std::max(0, all.top); line <= all.bottom; ++line)
            found.insert(rowOf(line));
        return found;
    }

    std::set<int> SheetGrid::selectedColumns() const
    {
        std::set<int> columns;
        const Area all = area();
        for (int column = all.left; column <= all.right; ++column)
            columns.insert(column);
        return columns;
    }

    void SheetGrid::show(int index)
    {
        if (index_ < book_.count())
            positions_[sheet().uuid] = {cursor_, anchor_, scrollX_, scrollY_};
        index_ = std::clamp(index, 0, std::max(0, book_.count() - 1));
        if (book_.count() == 0)
            return;
        const auto before = positions_.find(sheet().uuid);
        const Position position = before != positions_.end() ? before->second : Position{{HEADING, 0}, {HEADING, 0}, 0, 0};
        cursor_ = position.cursor;
        anchor_ = position.anchor;
        scrollX_ = position.left;
        scrollY_ = position.top;
        tabStart_.reset();
        refresh();
    }

    void SheetGrid::refresh(bool anew)
    {
        if (book_.count() == 0)
            return;
        Arrangement now{sheet().uuid, sheet().rowCount(), sheet().sort, {}};
        for (const auto& column : sheet().columns)
            now.filters.push_back(column.filter);
        if (anew || now != arrangement_)
        {
            // The user stays in the same row of the sheet, if it is still shown.
            const bool isSame = now.uuid == arrangement_.uuid && cursor_ == anchor_ && cursor_.line != HEADING && lines_.size() + 1 == static_cast<std::size_t>(now.rows);
            const int row = rowOf(cursor_.line);
            lines_ = core::sheet::shownRows(book_, index_);
            arrangement_ = std::move(now);
            if (const auto found = std::ranges::find(lines_, row); isSame && found != lines_.end())
                cursor_.line = anchor_.line = static_cast<int>(found - lines_.begin());
        }
        const auto inside = [this](Spot& spot) {
            spot.line = std::clamp(spot.line, HEADING, lineCount() - 1);
            spot.column = std::clamp(spot.column, 0, sheet().columnCount() - 1);
        };
        inside(cursor_);
        inside(anchor_);
        measure();
        measureLines();
        scrollTo(scrollX_, scrollY_);
        callbacks_.moved();
    }

    void SheetGrid::go(const Place& place)
    {
        const auto found = std::ranges::find(lines_, place.row);
        moveTo({place.row == 0 || found == lines_.end() ? HEADING : static_cast<int>(found - lines_.begin()), place.column}, false);
    }

    void SheetGrid::setFinding(bool isFinding)
    {
        isFinding_ = isFinding;
        update();
    }

    void SheetGrid::moveTo(Spot spot, bool extend)
    {
        spot.line = std::clamp(spot.line, HEADING, lineCount() - 1);
        spot.column = std::clamp(spot.column, 0, sheet().columnCount() - 1);
        refusal_.clear();
        reveal(spot);
        select(extend ? anchor_ : spot, spot);
    }

    void SheetGrid::select(Spot anchor, Spot cursor)
    {
        anchor_ = anchor;
        cursor_ = cursor;
        update();
        callbacks_.moved();
    }

    void SheetGrid::reveal(const Spot& spot)
    {
        int x = scrollX_, y = scrollY_;
        if (spot.column >= sheet().frozen)
        {
            const int from = edges_[static_cast<std::size_t>(spot.column)] - edges_[static_cast<std::size_t>(sheet().frozen)];
            const int to = from + columnWidth(spot.column), room = room_.width() - frozenRight();
            if (to - x > room)
                x = to - room;
            x = std::min(x, from);
        }
        if (spot.line != HEADING)
        {
            const int from = tops_[static_cast<std::size_t>(spot.line)], to = from + heightOf(spot.line), room = room_.height() - lettersHeight_ - headingHeight_;
            if (to - y > room)
                y = to - room;
            y = std::min(y, from);
        }
        if (x != scrollX_ || y != scrollY_)
            scrollTo(x, y);
    }

    void SheetGrid::scrollTo(int x, int y)
    {
        scrollX_ = std::clamp(x, 0, mostAcross());
        scrollY_ = std::clamp(y, 0, mostDown());
        updateBars();
        placeEditor();
        update();
    }

    void SheetGrid::updateBars()
    {
        const auto set = [](QScrollBar& bar, int value, int most, int visible) {
            const QSignalBlocker quiet(bar);
            bar.setRange(0, most);
            bar.setPageStep(std::max(1, visible));
            bar.setSingleStep(px(50));
            bar.setValue(value);
            bar.setEnabled(most > 0);
        };
        set(*across_, scrollX_, mostAcross(), room_.width() - numbersWidth_);
        set(*down_, scrollY_, mostDown(), room_.height() - lettersHeight_ - headingHeight_);
    }

    void SheetGrid::arrange()
    {
        const int bar = px(14);
        const QSize room(std::max(1, width() - bar), std::max(1, height() - bar));
        down_->setGeometry(room.width(), 0, bar, room.height());
        across_->setGeometry(0, room.height(), room.width(), bar);
        if (room == room_)
            return;
        room_ = room;
        if (!edges_.empty() && index_ < book_.count())
            scrollTo(scrollX_, scrollY_);
    }

    void SheetGrid::resizeEvent(QResizeEvent*) { arrange(); }

    // --- painting -----------------------------------------------------------------------------------------------------

    void SheetGrid::drawCell(QPainter& painter, int line, int column)
    {
        const Place place{rowOf(line), column};
        const Cell& cell = sheet().cell(place);
        const QRect box = boxOf(line, column);
        const bool isHeading = line == HEADING, isWrong = !isHeading && !book_.problemAt(index_, place).empty();
        if (!cell.text.empty() && !(isEditing() && cursor_ == Spot{line, column}))
        {
            const auto value = book_.value(index_, place);
            const int pad = px(6), further = isHeading ? headingText_ : textHeight_;
            QRect room = box.adjusted(pad, 0, isHeading ? -pad - px(16) : -pad, 0);
            room.setHeight(usualHeight(line));
            painter.setFont(fontOf(cell.style, isHeading));
            const QFontMetrics metrics = painter.fontMetrics();
            const std::string shown = value.isNumber() ? treemd::core::utils::trim(book_.shown(index_, place)) : book_.shown(index_, place);
            const bool isRight = value.isNumber() && !isHeading, isMiddle = (value.isError() || value.kind == core::sheet::Value::Kind::Boolean) && !isHeading;
            const QColor& usual = isHeading ? colors_.headingText : colors_.text;
            painter.setPen(!isHeading && (value.isError() || isWrong) ? colors_.wrong : usual);
            // As many lines as the row has room for.
            const int last = (box.height() - usualHeight(line)) / further;
            std::size_t from = 0;
            for (int i = 0; i <= last && from != std::string::npos; ++i, room.translate(0, further))
            {
                const std::size_t end = shown.find('\n', from);
                QString text = qs(std::string_view(shown).substr(from, end - from)).left(MOST_LETTERS);
                if (i == last && end != std::string::npos)
                    text += "…"; // it goes on below
                from = end == std::string::npos ? end : end + 1;
                if (!value.isNumber())
                    text = metrics.elidedText(text, Qt::ElideRight, room.width());
                else if (metrics.horizontalAdvance(text) > room.width())
                    text = "###"; // a part of a number would be another number
                painter.drawText(room, Qt::AlignVCenter | Qt::TextSingleLine | (isRight ? Qt::AlignRight : isMiddle ? Qt::AlignHCenter : Qt::AlignLeft), text);
                if ((cell.style & core::sheet::STRIKETHROUGH) != 0)
                {
                    const int wide = std::min(room.width(), metrics.horizontalAdvance(text));
                    const int begin = isRight ? room.right() + 1 - wide : isMiddle ? room.left() + (room.width() - wide) / 2 : room.left();
                    painter.fillRect(QRect(begin, room.top() + room.height() / 2, wide, std::max(1, px(1))), usual);
                }
            }
        }
        if (isHeading)
            drawFilterButton(painter, column);
        if (isWrong)
        {
            const double side = px(7);
            const QPointF corner(box.right() + 1, box.top());
            painter.setPen(Qt::NoPen);
            painter.setBrush(colors_.wrong);
            painter.drawPolygon(QPolygonF{corner - QPointF(side, 0), corner, corner + QPointF(0, side)});
        }
        drawEdges(painter, box, isHeading ? colors_.frozen : colors_.line);
    }

    QRect SheetGrid::filterButton(int column) const
    {
        const QRect box = boxOf(HEADING, column);
        const int side = std::min(px(16), std::max(0, box.width() - px(8)));
        return {box.right() + 1 - side - px(4), box.top() + (headingLine_ - side) / 2, side, side};
    }

    void SheetGrid::drawFilterButton(QPainter& painter, int column)
    {
        const QRect box = filterButton(column);
        const bool isFiltered = sheet().columns[static_cast<std::size_t>(column)].filter.has_value(), isSorted = sheet().sort && sheet().sort->column == column;
        if (isFiltered || isSorted)
        {
            painter.setPen(isFiltered ? QPen(Qt::NoPen) : QPen(colors_.cursor));
            painter.setBrush(isFiltered ? QBrush(colors_.cursor) : QBrush(Qt::NoBrush));
            painter.drawRoundedRect(isFiltered ? QRectF(box) : QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
        }
        drawArrow(painter, box, isSorted && !sheet().sort->isDescending, isFiltered ? colors_.back : isSorted ? colors_.cursor : colors_.barText);
    }

    void SheetGrid::drawCells(QPainter& painter, const QRect& dirty, int firstLine, int lastLine, int firstColumn, int lastColumn)
    {
        if (firstLine > lastLine || firstColumn > lastColumn)
            return;
        // What scrolls lies below what does not, so each part covers what was painted before.
        painter.fillRect(boxOf(firstLine, firstColumn).united(boxOf(lastLine, lastColumn)), firstLine == HEADING ? colors_.heading : colors_.back);
        const Area chosen = area();
        if (const int top = std::max(chosen.top, firstLine), bottom = std::min(chosen.bottom, lastLine), first = std::max(chosen.left, firstColumn),
            last = std::min(chosen.right, lastColumn);
            cursor_ != anchor_ && top <= bottom && first <= last)
            painter.fillRect(boxOf(top, first).united(boxOf(bottom, last)), colors_.chosen);
        for (int line = firstLine; line <= lastLine; ++line)
            for (int column = firstColumn; column <= lastColumn; ++column)
                if (boxOf(line, column).intersects(dirty))
                    drawCell(painter, line, column);
        if (cursor_.line >= firstLine && cursor_.line <= lastLine && cursor_.column >= firstColumn && cursor_.column <= lastColumn)
        {
            const QWidget* const focus = window()->focusWidget(); // also while a dialog is in front of it
            const bool isActive = isFinding_ || (focus != nullptr && (focus == this || isAncestorOf(focus)));
            drawFrame(painter, QRectF(boxOf(cursor_.line, cursor_.column)).adjusted(0.5, 0.5, -1.5, -1.5), isActive ? colors_.cursor : colors_.frozen, 2);
        }
    }

    void SheetGrid::paintEvent(QPaintEvent* event)
    {
        QPainter painter(this);
        painter.fillRect(rect(), theme().field); // seen where the two scroll bars would meet
        if (book_.count() == 0 || edges_.empty())
            return;
        const int width = room_.width(), height = room_.height();
        painter.setClipRect(0, 0, width, height);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(0, 0, width, height, colors_.bar);
        const int frozen = sheet().frozen, count = sheet().columnCount();
        const int firstLine = lineAt(scrollY_), lastLine = std::min(lineCount() - 1, lineAt(scrollY_ + height - lettersHeight_ - headingHeight_));
        int firstColumn = frozen;
        while (firstColumn < count && left(firstColumn) + columnWidth(firstColumn) <= frozenRight())
            ++firstColumn;
        int lastColumn = firstColumn - 1;
        while (lastColumn + 1 < count && left(lastColumn + 1) < width)
            ++lastColumn;
        const QRect dirty = event->rect();
        drawCells(painter, dirty, firstLine, lastLine, firstColumn, lastColumn);
        drawCells(painter, dirty, firstLine, lastLine, 0, frozen - 1);
        drawCells(painter, dirty, HEADING, HEADING, firstColumn, lastColumn);
        drawCells(painter, dirty, HEADING, HEADING, 0, frozen - 1);

        // The letters and the numbers.
        const Area chosen = area();
        const bool isArranged = sheet().sort || lineCount() + 1 < sheet().rowCount();
        painter.setFont(fontOf(0, false));
        const auto label = [&](const QString& text, const QRect& box, int line, bool isChosen, bool isOther = false) {
            painter.fillRect(box, isChosen ? colors_.barChosen : colors_.bar);
            drawEdges(painter, box, colors_.line);
            painter.setPen(isOther ? colors_.cursor : isChosen ? colors_.text : colors_.barText);
            painter.drawText(QRect(box.left(), box.top(), box.width(), line), Qt::AlignCenter | Qt::TextSingleLine, text); // beside the first line of the cells
        };
        for (int line = firstLine; line <= lastLine; ++line)
            label(QString::number(rowOf(line) + 1), QRect(0, top(line), numbersWidth_, heightOf(line)), lineHeight_, line >= chosen.top && line <= chosen.bottom,
                  isArranged); // the numbers of the sheet, in another order
        label("1", QRect(0, top(HEADING), numbersWidth_, headingHeight_), headingLine_, chosen.top == HEADING);
        const auto letters = [&](int column) {
            label(qs(core::sheet::columnName(column)), QRect(left(column), 0, columnWidth(column), lettersHeight_), lettersHeight_, column >= chosen.left && column <= chosen.right);
        };
        for (int column = firstColumn; column <= lastColumn; ++column)
            letters(column);
        for (int column = 0; column < frozen; ++column)
            letters(column);
        label("", QRect(0, 0, numbersWidth_, lettersHeight_), lettersHeight_, false);
        if (hasChoices())
        {
            const QRect box = choicesButton();
            painter.fillRect(box, colors_.bar);
            drawFrame(painter, QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), colors_.cursor, 1);
            drawArrow(painter, box, false, colors_.text);
        }
        if (frozen > 0)
        {
            const int bottom = std::min(height, lineCount() > 0 ? top(lineCount() - 1) + heightOf(lineCount() - 1) : lettersHeight_ + headingHeight_);
            painter.fillRect(QRect(frozenRight() - 1, 0, 2, bottom), colors_.frozen);
        }
        if (resized_)
            painter.fillRect(QRect(left(resized_->first) + resized_->second, 0, 1, height), colors_.cursor);
    }

    void SheetGrid::focusInEvent(QFocusEvent*) { update(); }
    void SheetGrid::focusOutEvent(QFocusEvent*) { update(); }

    // --- the mouse ----------------------------------------------------------------------------------------------------

    void SheetGrid::mousePressEvent(QMouseEvent* event) { pressed(*event, false); }
    void SheetGrid::mouseDoubleClickEvent(QMouseEvent* event) { pressed(*event, true); }
    void SheetGrid::mouseReleaseEvent(QMouseEvent* event) { released(*event); }
    void SheetGrid::mouseMoveEvent(QMouseEvent* event)
    {
        if (event->buttons() != Qt::NoButton)
            return dragged(*event);
        setCursor(zoneAt(event->position().toPoint()).kind == Zone::Kind::Border ? Qt::SizeHorCursor : Qt::ArrowCursor);
    }

    void SheetGrid::wheelEvent(QWheelEvent* event)
    {
        if (event->modifiers() & Qt::ControlModifier)
            return event->ignore(); // larger or smaller letters
        QPoint by = event->angleDelta();
        if (event->modifiers() & Qt::ShiftModifier && by.x() == 0)
            by = by.transposed();
        scrollTo(scrollX_ - by.x() * px(60) / 120, scrollY_ - by.y() * px(72) / 120);
        event->accept();
    }

    void SheetGrid::pressed(const QMouseEvent& event, bool isDouble)
    {
        using Kind = Zone::Kind;
        if (book_.count() == 0 || !finishEdit() || !callbacks_.isFree())
            return;
        choices_->hide();
        setFocus();
        const QPoint place = event.position().toPoint();
        const Zone zone = zoneAt(place);
        const bool isPrimary = event.button() == Qt::LeftButton, isShift = event.modifiers() & Qt::ShiftModifier;
        held_ = isPrimary ? zone : Zone{};
        tabStart_.reset();
        const int lastLine = lineCount() - 1, lastColumn = sheet().columnCount() - 1;
        // The menu is for what is selected, if the mouse is over it.
        if (event.button() == Qt::RightButton)
        {
            const Area all = area();
            const bool isRow = all.left == 0 && all.right == lastColumn, isColumn = all.top == HEADING && all.bottom == lastLine;
            if ((zone.kind == Kind::Cells && all.has(zone.spot)) || (zone.kind == Kind::Numbers && isRow && zone.spot.line >= all.top && zone.spot.line <= all.bottom) ||
                (zone.kind == Kind::Letters && isColumn && zone.spot.column >= all.left && zone.spot.column <= all.right))
                return;
        }
        switch (zone.kind)
        {
        case Kind::Nothing: return;
        case Kind::Filter:
        case Kind::Choices: return; // when the button of the mouse is released
        case Kind::Corner: return select({lastLine, lastColumn}, {HEADING, 0});
        case Kind::Border:
            if (!isPrimary)
                return;
            if (isDouble)
            {
                held_ = {};
                return fitColumn(zone.spot.column);
            }
            heldX_ = place.x();
            resized_ = {zone.spot.column, columnWidth(zone.spot.column)};
            return update();
        case Kind::Letters: return select({lastLine, isShift ? anchor_.column : zone.spot.column}, {HEADING, zone.spot.column});
        case Kind::Numbers: return select({isShift ? anchor_.line : zone.spot.line, lastColumn}, {zone.spot.line, 0});
        case Kind::Cells:
            if (isPrimary && isDouble)
            {
                held_ = {};
                return edit();
            }
            return moveTo(zone.spot, isShift);
        }
    }

    void SheetGrid::dragged(const QMouseEvent& event)
    {
        using Kind = Zone::Kind;
        const QPoint place = event.position().toPoint();
        if (resized_)
        {
            const int before = px(sheet().columns[static_cast<std::size_t>(resized_->first)].width);
            resized_->second = std::clamp(before + place.x() - heldX_, px(core::sheet::LEAST_WIDTH), px(core::sheet::MOST_WIDTH));
            measure();
            return update();
        }
        if (held_.kind != Kind::Cells && held_.kind != Kind::Letters && held_.kind != Kind::Numbers)
            return;
        Spot spot = spotAt(place);
        // Beyond the edge the cells come one after the other.
        const Area all = area();
        if (place.y() > room_.height() && held_.kind != Kind::Letters)
            spot.line = std::min(lineCount() - 1, std::max(all.bottom, spot.line) + 1);
        if (place.x() > room_.width() && held_.kind != Kind::Numbers)
            spot.column = std::min(sheet().columnCount() - 1, std::max(all.right, spot.column) + 1);
        if (place.x() < frozenRight() && held_.kind != Kind::Numbers && held_.spot.column >= sheet().frozen && scrollX_ > 0)
            spot.column = std::max(sheet().frozen, all.left - 1);
        if (place.y() < lettersHeight_ + headingHeight_ && held_.kind != Kind::Letters && held_.spot.line != HEADING && scrollY_ > 0)
            spot.line = std::max(0, all.top - 1);
        if (held_.kind == Kind::Letters)
            spot.line = cursor_.line;
        if (held_.kind == Kind::Numbers)
            spot.column = cursor_.column;
        if (spot == cursor_)
            return;
        const int column = cursor_.column;
        select(anchor_, spot);
        reveal({held_.kind == Kind::Letters ? HEADING : spot.line, held_.kind == Kind::Numbers ? column : spot.column});
    }

    void SheetGrid::released(const QMouseEvent& event)
    {
        const Zone held = std::exchange(held_, Zone{});
        if (held.kind == Zone::Kind::Filter || held.kind == Zone::Kind::Choices)
        {
            if (const Zone zone = zoneAt(event.position().toPoint()); zone.kind != held.kind || zone.spot != held.spot)
                return;
            return later(this, [this, held] { held.kind == Zone::Kind::Filter ? callbacks_.filter(held.spot.column) : openChoices(); });
        }
        if (!resized_)
            return;
        const auto [column, width] = *resized_;
        resized_.reset();
        if (width == px(sheet().columns[static_cast<std::size_t>(column)].width))
            return refresh();
        // With several whole columns selected all of them get the width.
        const Area all = area();
        const int wanted = static_cast<int>(std::lround(width / scaleFactor()));
        std::map<int, int> widths{{column, wanted}};
        if (all.top == HEADING && all.bottom == lineCount() - 1 && column >= all.left && column <= all.right)
            for (int each = all.left; each <= all.right; ++each)
                widths[each] = wanted;
        attempt([&] { book_.setWidths(index_, widths); });
    }

    void SheetGrid::fitColumn(int column)
    {
        constexpr int MOST = 3'000; // more rows are not looked at
        int width = px(core::sheet::LEAST_WIDTH);
        for (int line = HEADING; line < std::min(lineCount(), MOST); ++line)
        {
            const Place place{rowOf(line), column};
            if (const Cell& cell = sheet().cell(place); !cell.text.empty())
                for (const auto& text : treemd::core::utils::split(book_.shown(index_, place), '\n'))
                    width = std::max(width, QFontMetrics(fontOf(cell.style, line == HEADING)).horizontalAdvance(qs(text)) + px(14));
        }
        attempt([&] { book_.setWidths(index_, {{column, static_cast<int>(std::ceil(width / scaleFactor()))}}); });
    }

    void SheetGrid::contextMenuEvent(QContextMenuEvent* event)
    {
        event->accept();
        if (book_.count() > 0)
            showMenu(event->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(boxOf(cursor_.line, cursor_.column).bottomLeft() + QPoint(px(10), 1))
                                                                    : event->globalPos());
    }

    void SheetGrid::showMenu(QPoint place)
    {
        if (!finishEdit() || !callbacks_.isFree())
            return; // it would be for another cell than the one that was clicked
        menu_->clear();
        callbacks_.fillMenu(*menu_);
        menu_->popup(place);
    }

    // --- the keys -----------------------------------------------------------------------------------------------------

    bool SheetGrid::event(QEvent* event)
    {
        if (event->type() == QEvent::ShortcutOverride && !isEditing() && book_.count() > 0)
        {
            // The keys of the cells are theirs, also if the menu of the window has them too.
            const auto& key = static_cast<QKeyEvent&>(*event);
            if (!isModifier(key.key()) && (actionOf(key) || !typedText(key).isEmpty() || !callbacks_.isFree()))
            {
                event->accept();
                return true;
            }
        }
        return QWidget::event(event);
    }

    void SheetGrid::keyPressEvent(QKeyEvent* event)
    {
        if (isEditing() || isModifier(event->key()) || book_.count() == 0)
            return event->ignore();
        event->accept();
        const QString typed = typedText(*event);
        if (!callbacks_.isFree())
        {
            // The focus is in the line above now, where the text has to be put right.
            if (auto* line = dynamic_cast<CellField*>(QApplication::focusWidget()); line != nullptr && !typed.isEmpty())
                line->textCursor().insertText(typed);
            return;
        }
        if (const auto action = actionOf(*event))
            action();
        else if (!typed.isEmpty())
            edit(str(typed));
        else
            event->ignore();
    }

    int SheetGrid::pageFrom(int line, bool isDown) const
    {
        // A little less than what is in sight. The heading counts as a row above the first one.
        const int from = line == HEADING ? -lineHeight_ : tops_[static_cast<std::size_t>(line)], page = room_.height() - lettersHeight_ - headingHeight_ - lineHeight_;
        if (isDown)
            return std::max(line + 1, lineAt(from + page));
        const int to = static_cast<int>(std::ranges::lower_bound(tops_, from - page) - tops_.begin());
        return from - page < 0 ? HEADING : std::min(line - 1, to);
    }

    void SheetGrid::jump(int byLine, int byColumn, bool extend)
    {
        const auto isFull = [&](const Spot& spot) { return !sheet().cell({rowOf(spot.line), spot.column}).text.empty(); };
        const auto isInside = [&](const Spot& spot) {
            return spot.line >= HEADING && spot.line < lineCount() && spot.column >= 0 && spot.column < sheet().columnCount();
        };
        Spot to = cursor_, next{to.line + byLine, to.column + byColumn};
        const bool isAlong = isFull(to) && isInside(next) && isFull(next);
        for (; isInside(next); next = {next.line + byLine, next.column + byColumn})
        {
            if (isAlong && !isFull(next))
                break;
            to = next;
            if (!isAlong && isFull(next))
                break;
        }
        moveTo(to, extend);
    }

    void SheetGrid::goToEnd(bool ofSheet, bool extend)
    {
        const int first = ofSheet ? HEADING : cursor_.line, last = ofSheet ? lineCount() - 1 : cursor_.line;
        Spot to{first, 0};
        for (int line = first; line <= last; ++line)
            for (int column = 0; column < sheet().columnCount(); ++column)
                if (!sheet().cell({rowOf(line), column}).text.empty())
                    to = {line, std::max(to.column, column)};
        moveTo(to, extend);
    }

    std::function<void()> SheetGrid::actionOf(const QKeyEvent& event)
    {
        const int code = event.key();
        const bool shift = event.modifiers() & Qt::ShiftModifier, ctrl = event.modifiers() & Qt::ControlModifier;
        if (event.modifiers() & Qt::AltModifier)
        {
            if (code != Qt::Key_Down || ctrl || shift)
                return {};
            // In the heading for the filter, below it for the values of a list.
            return [this] { cursor_.line == HEADING ? later(this, [this] { callbacks_.filter(cursor_.column); }) : openChoices(); };
        }
        if (isArrow(code))
            return [this, code, ctrl, shift] {
                const int byLine = code == Qt::Key_Up ? -1 : code == Qt::Key_Down ? 1 : 0, byColumn = code == Qt::Key_Left ? -1 : code == Qt::Key_Right ? 1 : 0;
                tabStart_.reset();
                ctrl ? jump(byLine, byColumn, shift) : moveTo({cursor_.line + byLine, cursor_.column + byColumn}, shift);
            };
        if ((code == Qt::Key_PageUp || code == Qt::Key_PageDown) && !ctrl) // with Ctrl the page goes to another sheet
            return [this, code, shift] { moveTo({pageFrom(cursor_.line, code == Qt::Key_PageDown), cursor_.column}, shift); };
        if (code == Qt::Key_Home)
            return [this, ctrl, shift] { moveTo({ctrl ? HEADING : cursor_.line, 0}, shift); };
        if (code == Qt::Key_End)
            return [this, ctrl, shift] { goToEnd(ctrl, shift); };
        if (isEnter(code) && !ctrl)
            return [this, shift] {
                const auto start = std::exchange(tabStart_, std::nullopt);
                moveTo({cursor_.line + (shift ? -1 : 1), start.value_or(cursor_.column)}, false);
            };
        if (isTab(code) && !ctrl)
            return [this, shift] {
                if (!tabStart_)
                    tabStart_ = cursor_.column;
                moveTo({cursor_.line, cursor_.column + (shift ? -1 : 1)}, false);
            };
        if (code == Qt::Key_F2 && !shift && !ctrl)
            return [this] { edit(); };
        if ((code == Qt::Key_Delete || code == Qt::Key_Backspace) && !shift && !ctrl)
            return [this] { clear(); };
        if (!ctrl)
            return {};
        if (code == Qt::Key_Z || (code == Qt::Key_Y && !shift))
            return [this, isForward = code == Qt::Key_Y || shift] { undo(isForward); };
        if (shift)
            return code == Qt::Key_S ? std::function<void()>([this] { toggleStyle(core::sheet::STRIKETHROUGH); }) : nullptr;
        switch (code)
        {
        case Qt::Key_A: return [this] { select({lineCount() - 1, sheet().columnCount() - 1}, {HEADING, 0}); };
        case Qt::Key_C: return [this] { copy(false); };
        case Qt::Key_X: return [this] { copy(true); };
        case Qt::Key_V: return [this] { paste(); };
        case Qt::Key_B: return [this] { toggleStyle(core::sheet::BOLD); };
        case Qt::Key_I: return [this] { toggleStyle(core::sheet::ITALIC); };
        case Qt::Key_D: return [this] { fillDown(); };
        default: return {};
        }
    }

    // Letters that are put together of several keys come in this way.
    void SheetGrid::inputMethodEvent(QInputMethodEvent* event)
    {
        event->accept();
        if (!event->commitString().isEmpty() && !isEditing() && book_.count() > 0 && callbacks_.isFree())
            edit(str(event->commitString()));
    }

    QVariant SheetGrid::inputMethodQuery(Qt::InputMethodQuery query) const
    {
        if (query == Qt::ImCursorRectangle && book_.count() > 0 && !edges_.empty())
            return boxOf(cursor_.line, cursor_.column);
        return QWidget::inputMethodQuery(query);
    }

    bool SheetGrid::eventFilter(QObject* watched, QEvent* event)
    {
        const bool isKey = event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride;
        const auto* const key = isKey ? static_cast<QKeyEvent*>(event) : nullptr;
        if (watched == editor_)
        {
            if (event->type() == QEvent::KeyPress)
                return editorKey(*key);
            if (event->type() == QEvent::ShortcutOverride && key->key() == Qt::Key_F2 && !(key->modifiers() & Qt::AltModifier))
            {
                event->accept(); // else it would rename a note
                return true;
            }
            if (event->type() == QEvent::FocusOut && isEditing() && !isFinishing_)
            {
                const auto reason = static_cast<QFocusEvent*>(event)->reason();
                if (reason == Qt::PopupFocusReason || reason == Qt::MenuBarFocusReason)
                    return false; // it comes back
                // If the text cannot be stored, the field stays with it.
                if (finishEdit() && reason == Qt::ActiveWindowFocusReason)
                    setFocus(); // as soon as the window is the active one again
            }
        }
        else if (watched == choices_ && event->type() == QEvent::KeyPress)
        {
            const int code = key->key();
            if (isEnter(code) || code == Qt::Key_Escape || isTab(code))
            {
                isEnter(code) ? choose() : closeChoices();
                return true;
            }
            const bool isOfList = code == Qt::Key_Up || code == Qt::Key_Down || code == Qt::Key_Home || code == Qt::Key_End || code == Qt::Key_PageUp ||
                                  code == Qt::Key_PageDown || code == Qt::Key_Space;
            if (!isOfList || key->modifiers() & (Qt::AltModifier | Qt::ControlModifier))
            {
                event->ignore(); // it goes on to the cells
                return true;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

    // --- a list of values ---------------------------------------------------------------------------------------------

    bool SheetGrid::hasChoices() const
    {
        return cursor_.line >= 0 && cursor_ == anchor_ && !isEditing() &&
               sheet().columns[static_cast<std::size_t>(cursor_.column)].rule.kind == core::sheet::Rule::Kind::List;
    }

    QRect SheetGrid::choicesButton() const
    {
        const QRect box = boxOf(cursor_.line, cursor_.column);
        // What is scrolled below the heading or below the fixed columns has none.
        if (box.top() < lettersHeight_ + headingHeight_ || (cursor_.column >= sheet().frozen && box.right() + 1 < frozenRight()))
            return {};
        const int width = px(18);
        return {std::min(box.right() + 1, room_.width() - width), box.top(), width, lineHeight_};
    }

    void SheetGrid::openChoices()
    {
        if (!hasChoices())
            return host_.showStatus("The column has no list of values. 'Allowed values' in the menu Sheets makes one.");
        reveal(cursor_);
        const auto& rule = sheet().columns[static_cast<std::size_t>(cursor_.column)].rule;
        auto values = rule.choices();
        if (rule.allowsEmpty)
            values.emplace_back();
        const int high = px(25);
        choices_->clear();
        for (const auto& value : values)
            (new QListWidgetItem(qs(value), choices_))->setSizeHint(QSize(0, high));
        const QRect box = boxOf(cursor_.line, cursor_.column);
        const int width = std::max(box.width(), px(140)), wanted = std::min(static_cast<int>(values.size()), 8) * high + 4;
        const int below = room_.height() - box.bottom() - 1, above = box.top();
        const bool isBelow = below >= wanted || below >= above;
        const int height = std::min(wanted, std::max(px(27), isBelow ? below : above));
        choices_->setGeometry(std::max(0, std::min(box.left(), room_.width() - width)), isBelow ? box.bottom() + 1 : box.top() - height, width, height);
        choices_->show();
        choices_->raise();
        const std::string& present = sheet().cell(place()).text;
        const auto found = std::ranges::find(values, present);
        choices_->setCurrentRow(!present.empty() && found != values.end() ? static_cast<int>(found - values.begin()) : 0);
        choices_->setFocus();
    }

    void SheetGrid::closeChoices()
    {
        if (choices_->isHidden())
            return;
        setFocus();
        choices_->hide();
    }

    void SheetGrid::choose()
    {
        if (choices_->isHidden() || choices_->currentItem() == nullptr)
            return;
        const std::string value = str(choices_->currentItem()->text());
        closeChoices();
        (void)write(value);
    }

    // --- writing ------------------------------------------------------------------------------------------------------

    bool SheetGrid::isEditing() const { return !editor_->isHidden(); }

    void SheetGrid::placeEditor()
    {
        if (!isEditing())
            return;
        const QRect box = boxOf(cursor_.line, cursor_.column);
        const int most = std::max(box.width() + 1, room_.width() - box.left()), width = std::clamp(editor_->widestLine() + px(24), box.width() + 1, most);
        const int least = box.height() + 1, whole = editor_->heightFor(std::numeric_limits<int>::max()), height = std::clamp(whole, least, std::max(least, room_.height() - lettersHeight_));
        // Where there is no room below the cell, it grows upwards.
        const int up = std::clamp(box.top() - 1 + height - room_.height(), 0, height - least);
        editor_->setVerticalScrollBarPolicy(whole > height ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        editor_->setGeometry(box.left() - 1, box.top() - 1 - up, width, height);
    }

    void SheetGrid::edit(const std::optional<std::string>& typed)
    {
        if (book_.count() == 0)
            return;
        reveal(cursor_);
        isOverwriting_ = typed.has_value();
        refusal_.clear();
        choices_->hide();
        const Cell& cell = sheet().cell(place());
        editor_->setFont(fontOf(cell.style, cursor_.line == HEADING));
        editor_->setLine(usualHeight(cursor_.line) + 2, px(6) + 1); // where the cell has its text
        editor_->setText(typed.value_or(cell.text));
        editor_->show();
        editor_->raise();
        placeEditor();
        editor_->setFocus();
        editor_->goToEnd();
        update();
        callbacks_.moved();
    }

    bool SheetGrid::editorKey(const QKeyEvent& event)
    {
        const int code = event.key();
        const bool ctrl = event.modifiers() & Qt::ControlModifier, shift = event.modifiers() & Qt::ShiftModifier;
        if (event.modifiers() & Qt::AltModifier)
            return false;
        const auto leave = [&](int byLine, int byColumn, std::optional<int> column = std::nullopt) {
            if (!finishEdit())
                return;
            setFocus();
            moveTo({cursor_.line + byLine, column.value_or(cursor_.column) + byColumn}, false);
        };
        if (isEnter(code) && !ctrl)
            leave(shift ? -1 : 1, 0, std::exchange(tabStart_, std::nullopt));
        else if (isTab(code) && !ctrl)
        {
            if (!tabStart_)
                tabStart_ = cursor_.column;
            leave(0, shift ? -1 : 1);
        }
        else if (code == Qt::Key_Escape)
        {
            cancelEdit();
            setFocus();
        }
        else if (code == Qt::Key_F2)
            isOverwriting_ = false;
        else if (isArrow(code) && isOverwriting_ && !ctrl && !shift && editor_->blockCount() == 1)
            leave(code == Qt::Key_Up ? -1 : code == Qt::Key_Down ? 1 : 0, code == Qt::Key_Left ? -1 : code == Qt::Key_Right ? 1 : 0);
        else
            return false;
        return true;
    }

    std::string SheetGrid::text() const { return isEditing() ? editor_->text() : book_.count() > 0 ? sheet().cell(place()).text : std::string(); }

    void SheetGrid::hideEditor()
    {
        if (editor_->hasFocus())
            setFocus();
        editor_->hide();
    }

    bool SheetGrid::finishEdit()
    {
        if (!isEditing())
            return true;
        if (isFinishing_)
            return false;
        isFinishing_ = true;
        const bool isStored = write(editor_->text());
        if (isStored)
            hideEditor();
        isFinishing_ = false;
        update();
        callbacks_.moved();
        return isStored;
    }

    void SheetGrid::cancelEdit()
    {
        isFinishing_ = true;
        hideEditor();
        isFinishing_ = false;
        refusal_.clear();
        update();
        callbacks_.moved();
    }

    bool SheetGrid::write(const std::string& text)
    {
        if (text == sheet().cell(place()).text)
            return true;
        return attempt([&] { book_.change(index_, {{place(), text, std::nullopt}}); });
    }

    bool SheetGrid::attempt(const std::function<void()>& change)
    {
        refusal_.clear();
        try
        {
            change();
        }
        catch (const std::exception& problem)
        {
            refusal_ = problem.what();
            host_.showStatus(problem.what());
            refresh();
            return false;
        }
        callbacks_.changed();
        return true;
    }

    void SheetGrid::undo(bool forward)
    {
        int where = -1;
        if (!attempt([&] { where = forward ? book_.redo() : book_.undo(); }))
            return;
        if (where < 0)
            host_.showStatus(forward ? "There is nothing to be done again." : "There is nothing to be undone.");
        else if (where == index_)
            refresh(true);
        else
        {
            show(where);
            callbacks_.changed();
        }
    }

    void SheetGrid::toggleStyle(int style)
    {
        if (!finishEdit())
            return;
        // If one of the cells does not have it, all get it.
        const auto places = selected();
        const bool isOn = std::ranges::all_of(places, [&](const Place& place) { return (sheet().cell(place).style & style) != 0; });
        std::vector<core::sheet::Change> changes;
        for (const Place& place : places)
            changes.push_back({place, std::nullopt, isOn ? sheet().cell(place).style & ~style : sheet().cell(place).style | style});
        attempt([&] { book_.change(index_, changes); });
    }

    bool SheetGrid::clear()
    {
        std::vector<core::sheet::Change> changes;
        for (const Place& place : selected())
            if (!sheet().cell(place).text.empty())
                changes.push_back({place, std::string(), std::nullopt});
        return attempt([&] { book_.change(index_, changes); });
    }

    void SheetGrid::fillDown()
    {
        const Area all = area();
        if (all.top == all.bottom)
            return host_.showStatus("Select the cell to be repeated and those below it first.");
        std::vector<core::sheet::Change> changes;
        for (int column = all.left; column <= all.right; ++column)
        {
            const Place from{rowOf(all.top), column};
            for (int line = all.top + 1; line <= all.bottom; ++line)
                changes.push_back({{rowOf(line), column}, book_.textFor(index_, from, {rowOf(line), column}), sheet().cell(from).style});
        }
        attempt([&] { book_.change(index_, changes); });
    }

    void SheetGrid::copy(bool cut)
    {
        const Area all = area();
        Copied next;
        next.mark = treemd::core::utils::newUuid();
        std::vector<std::vector<std::string>> shown;
        for (int line = all.top; line <= all.bottom; ++line)
        {
            shown.emplace_back();
            auto& cells = next.cells.emplace_back();
            auto& places = next.places.emplace_back();
            for (int column = all.left; column <= all.right; ++column)
            {
                const Place place{rowOf(line), column};
                cells.push_back(sheet().cell(place));
                places.push_back(place);
                shown.back().push_back(book_.shown(index_, place));
            }
        }
        next.isCut = cut;
        auto* content = new QMimeData;
        content->setText(qs(core::sheet::textOfCells(shown)));
        content->setData(CELLS_FORMAT, QByteArray::fromStdString(next.mark));
        QApplication::clipboard()->setMimeData(content);
        const std::size_t count = next.cells.size() * next.cells.front().size();
        copied() = std::move(next);
        if (cut && !clear())
            return; // the status line tells why
        host_.showStatus(std::string(cut ? "Cut: " : "Copied: ") + std::to_string(count) + (count == 1 ? " cell." : " cells."));
    }

    void SheetGrid::paste()
    {
        const QMimeData* const content = QApplication::clipboard()->mimeData();
        const std::string text = content != nullptr ? textOf(*content) : std::string();
        const Copied& own = copied();
        const bool isOwn = content != nullptr && !own.cells.empty() && content->data(CELLS_FORMAT).toStdString() == own.mark;
        if (text.empty() && !isOwn)
            return host_.showStatus("The clipboard has no text.");
        const auto rows = isOwn ? std::vector<std::vector<std::string>>() : core::sheet::cellsOf(text);
        const std::size_t height = isOwn ? own.cells.size() : rows.size();
        std::size_t width = 0;
        if (isOwn)
            width = own.cells.front().size();
        else
            for (const auto& row : rows)
                width = std::max(width, row.size());
        if (height == 0 || width == 0)
            return;
        Area to = area();
        if (height > 1 || width > 1) // one cell goes into all that are selected
        {
            to.bottom = to.top + static_cast<int>(height) - 1;
            to.right = to.left + static_cast<int>(width) - 1;
        }
        const int moreRows = std::max(0, to.bottom - (lineCount() - 1)), moreColumns = std::max(0, to.right - (sheet().columnCount() - 1));
        if (moreRows > 0 || moreColumns > 0)
        {
            const auto words = [](int count, const char* what) { return std::to_string(count) + " more " + what + (count == 1 ? "" : "s"); };
            if (!dialogs::confirm(host_, "Make the sheet larger?",
                                  "What you paste needs " + (moreRows > 0 ? words(moreRows, "row") : "") + (moreRows > 0 && moreColumns > 0 ? " and " : "") +
                                      (moreColumns > 0 ? words(moreColumns, "column") : "") + ".",
                                  "Add and paste"))
                return;
        }
        attempt([&] {
            book_.together([&] {
                std::vector<int> lines = lines_;
                for (int i = 0; i < moreRows; ++i)
                    lines.push_back(sheet().rowCount() + i);
                if (moreRows > 0)
                    book_.insertRows(index_, sheet().rowCount(), moreRows);
                if (moreColumns > 0)
                    book_.insertColumns(index_, sheet().columnCount(), moreColumns);
                std::vector<core::sheet::Change> changes;
                for (int line = to.top; line <= to.bottom; ++line)
                    for (int column = to.left; column <= to.right; ++column)
                    {
                        const Place place{line == HEADING ? 0 : lines[static_cast<std::size_t>(line)], column};
                        const auto y = static_cast<std::size_t>(line - to.top) % height, x = static_cast<std::size_t>(column - to.left) % width;
                        if (isOwn)
                            changes.push_back({place, own.isCut ? own.cells[y][x].text : core::sheet::movedText(own.cells[y][x].text, own.places[y][x], place),
                                               own.cells[y][x].style});
                        else
                            changes.push_back({place, x < rows[y].size() ? rows[y][x] : std::string(), std::nullopt});
                    }
                book_.change(index_, changes);
            });
            anchor_ = {to.top, to.left};
            cursor_ = {to.bottom, to.right};
        });
    }

    std::string SheetGrid::selectionText() const
    {
        if (book_.count() == 0)
            return {};
        const std::string size = std::to_string(sheet().rowCount()) + " rows, " + std::to_string(sheet().columnCount()) + " columns";
        const Area all = area();
        const auto count = static_cast<long>(all.bottom - all.top + 1) * (all.right - all.left + 1);
        if (count == 1)
            return size;
        double sum = 0;
        int numbers = 0;
        core::sheet::Value::Shape shape = core::sheet::Value::Shape::Plain;
        for (int line = std::max(0, all.top); line <= all.bottom; ++line)
            for (int column = all.left; column <= all.right; ++column)
                if (const Place place{rowOf(line), column}; !sheet().cell(place).text.empty())
                    if (const auto value = book_.value(index_, place); value.isNumber())
                    {
                        sum += value.number;
                        shape = value.shape;
                        ++numbers;
                    }
        const bool isPlain = shape == core::sheet::Value::Shape::Plain || shape == core::sheet::Value::Shape::Percent; // nobody adds days
        return std::to_string(count) + " cells" +
               (numbers > 1 && isPlain ? ", sum " + core::sheet::numberText(sum) + ", average " + core::sheet::numberText(sum / numbers) : std::string());
    }
}
