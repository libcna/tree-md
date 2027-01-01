#include "treemd/ui/Widgets.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <QHelpEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QStyleOption>
#include <QStylePainter>
#include <QTabBar>
#include <QTextLayout>
#include <QToolTip>

#include "treemd/ui/Look.hpp"

namespace treemd::ui
{
    // --- FlowLayout ---------------------------------------------------------------------------------------------------

    FlowLayout::FlowLayout(QWidget* parent, int spacing, std::optional<int> lineSpacing) : QLayout(parent), spacing_(spacing), lineSpacing_(lineSpacing.value_or(spacing)) { setContentsMargins(0, 0, 0, 0); }
    FlowLayout::~FlowLayout()
    {
        while (QLayoutItem* item = takeAt(0))
            delete item;
    }

    void FlowLayout::setGeometry(const QRect& rect)
    {
        QLayout::setGeometry(rect);
        arrange(rect, false);
    }

    QSize FlowLayout::minimumSize() const
    {
        QSize size;
        for (const QLayoutItem* item : items_)
            size = size.expandedTo(item->minimumSize());
        const QMargins margins = contentsMargins();
        return size + QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
    }

    int FlowLayout::arrange(const QRect& rect, bool isTest) const
    {
        const QRect room = rect.marginsRemoved(contentsMargins());
        int x = room.x(), y = room.y(), line = 0;
        // The widgets of a line get their places when its height is known: they stand in its middle, if
        // they have no alignment. Those without a height of their own fill it.
        std::vector<std::pair<QLayoutItem*, QRect>> placed;
        const auto endLine = [&] {
            for (const auto& [item, box] : placed)
                if (!isTest)
                    item->setGeometry(box.height() <= 0 || (item->alignment() & Qt::AlignVertical_Mask) ? QRect(box.x(), y, box.width(), line) : box.translated(0, (line - box.height()) / 2));
            placed.clear();
        };
        for (QLayoutItem* item : items_)
        {
            if (item->isEmpty())
                continue;
            const QSize size = item->sizeHint().boundedTo(QSize(std::max(room.width(), item->minimumSize().width()), QWIDGETSIZE_MAX));
            if (x > room.x() && x + size.width() > room.right() + 1)
            {
                endLine();
                x = room.x();
                y += line + lineSpacing_;
                line = 0;
            }
            placed.emplace_back(item, QRect(QPoint(x, y), size));
            x += size.width() + spacing_;
            line = std::max(line, size.height());
        }
        endLine();
        return y + line - rect.y() + contentsMargins().bottom();
    }

    // --- Splitter -----------------------------------------------------------------------------------------------------

    namespace
    {
        class Handle : public QSplitterHandle
        {
        public:
            Handle(Qt::Orientation orientation, QSplitter* parent) : QSplitterHandle(orientation, parent) { setAttribute(Qt::WA_Hover); }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                const Theme& t = theme();
                const bool isUpright = orientation() == Qt::Horizontal;
                QPainter painter(this);
                painter.fillRect(rect(), t.boxBorder);
                painter.fillRect(isUpright ? rect().adjusted(1, 0, -1, 0) : rect().adjusted(0, 1, 0, -1), derived(t.background, -4));
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(Qt::NoPen);
                painter.setBrush(underMouse() ? t.accent : derived(t.boxBorder, -15));
                const QSizeF size = isUpright ? QSizeF(2, 20) : QSizeF(20, 2);
                painter.drawRoundedRect(QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size), 1, 1);
            }
        };
    }

    Splitter::Splitter(Qt::Orientation orientation) : QSplitter(orientation)
    {
        setHandleWidth(6);
        setChildrenCollapsible(false);
        // A pane that is shown gets its size in several steps. Only then the parts keep what they have.
        settled_.setSingleShot(true);
        QObject::connect(&settled_, &QTimer::timeout, this, [this] { wanted_.reset(); });
        QObject::connect(this, &QSplitter::splitterMoved, this, [this] { wanted_.reset(); });
    }
    QSplitterHandle* Splitter::createHandle() { return new Handle(orientation(), this); }
    void Splitter::setDivider(double part)
    {
        wanted_ = part;
        place();
    }
    double Splitter::divider() const
    {
        const auto all = sizes();
        int whole = 0;
        for (const int size : all)
            whole += size;
        return whole > 0 && all.size() > 1 && !wanted_ ? static_cast<double>(all.front()) / whole : wanted_.value_or(0.5);
    }
    void Splitter::place()
    {
        const int whole = (orientation() == Qt::Horizontal ? width() : height()) - handleWidth();
        if (!wanted_ || !isVisible() || count() != 2 || whole <= 0)
            return;
        const int first = static_cast<int>(std::lround(*wanted_ * whole));
        setSizes({first, whole - first});
        settled_.start(0);
    }
    void Splitter::resizeEvent(QResizeEvent* event)
    {
        QSplitter::resizeEvent(event);
        place();
    }
    void Splitter::showEvent(QShowEvent* event)
    {
        QSplitter::showEvent(event);
        place();
    }

    // --- TabWidget ----------------------------------------------------------------------------------------------------

    TabWidget::TabWidget(QWidget* parent) : QTabWidget(parent)
    {
        setDocumentMode(false);
        setUsesScrollButtons(true);
        tabBar()->setDrawBase(false);
        tabBar()->setExpanding(false);
        tabBar()->setElideMode(Qt::ElideNone);
        tabBar()->installEventFilter(this);
        // The two buttons by which Qt scrolls the tabs: Look leaves no room for the one, and the other one shows a list.
        listButton_ = tabBar()->findChild<QToolButton*>("ScrollRightButton");
        if (listButton_ != nullptr)
            listButton_->installEventFilter(this);
    }

    void TabWidget::showList(QPoint screen)
    {
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (int i = 0; i < count(); ++i)
        {
            QAction* const item = menu->addAction(tabText(i));
            item->setCheckable(true);
            item->setChecked(i == currentIndex());
            connect(item, &QAction::triggered, this, [this, tab = QPointer(widget(i))] {
                if (tab)
                    setCurrentWidget(tab);
            });
        }
        menu->popup(screen);
    }

    bool TabWidget::eventFilter(QObject* watched, QEvent* event)
    {
        if (watched == listButton_ && listButton_ != nullptr)
            switch (event->type())
            {
            case QEvent::Paint:
            {
                QPainter painter(listButton_);
                paint::arrow(painter, listButton_->rect(), paint::Arrow::Down, theme().text, 10);
                return true;
            }
            case QEvent::EnabledChange: listButton_->setEnabled(true); return true; // Qt turns it off at the last tab
            case QEvent::MouseButtonDblClick:
            case QEvent::MouseButtonRelease: return true;
            case QEvent::MouseButtonPress: showList(listButton_->mapToGlobal(QPoint(0, listButton_->height()))); return true;
            default: return false;
            }
        if (watched != tabBar() || event->type() != QEvent::MouseButtonPress || !onMiddleClick_)
            return QTabWidget::eventFilter(watched, event);
        const auto& mouse = static_cast<QMouseEvent&>(*event);
        const int index = tabBar()->tabAt(mouse.position().toPoint());
        if (mouse.button() != Qt::MiddleButton || index < 0)
            return false;
        onMiddleClick_(index);
        return true;
    }

    void TabWidget::paintEvent(QPaintEvent*)
    {
        const Theme& t = theme();
        QPainter painter(this);
        painter.fillRect(rect(), t.background);
        const bool isBelow = tabPosition() == QTabWidget::South;
        if (!tabBar()->isVisible())
            return;
        const int high = isBelow ? height() - tabBar()->y() : tabBar()->geometry().bottom() + 1;
        const QRect bar(0, isBelow ? height() - high : 0, width(), high);
        painter.fillRect(bar, derived(t.background, -7));
        painter.fillRect(QRect(0, isBelow ? bar.top() : bar.bottom(), width(), 1), t.boxBorder);
        if (hasClass(this, "notes-side")) // the side of the window that is used now has a line above it
            painter.fillRect(0, 0, width(), 2, hasClass(this, "active-side") ? t.link : t.background);
    }

    // --- MenuButton ---------------------------------------------------------------------------------------------------

    namespace
    {
        /// The room that a tool button has around it besides that of the menu button.
        QSize edgeOf(const QWidget* button) { return hasClass(button, "tool-button") ? QSize(px(7) + 1, px(3) + 1) : QSize(0, 0); }
    }

    MenuButton::MenuButton(const std::string& text) : QPushButton(plain(text)) { setAutoDefault(false); }

    QSize MenuButton::sizeHint() const
    {
        const QFontMetrics metrics(font());
        const double em = letterSize();
        const QSize edge = edgeOf(this);
        return {metrics.horizontalAdvance(text().replace("&&", "&")) + static_cast<int>(em * (0.667 * 3 + 0.615)) + 2 * edge.width(), metrics.height() + 2 * static_cast<int>(std::lround(em * 0.333)) + 1 + 2 * edge.height()};
    }
    QSize MenuButton::minimumSizeHint() const { return {static_cast<int>(letterSize() * 4), sizeHint().height()}; }

    void MenuButton::paintEvent(QPaintEvent*)
    {
        QPainter painter(this);
        QStyleOptionButton option;
        initStyleOption(&option);
        const Theme& t = theme();
        if (hasClass(this, "tool-button"))
        {
            if (option.state & (QStyle::State_Sunken | QStyle::State_MouseOver) && isEnabled())
            {
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(Qt::NoPen);
                painter.setBrush(option.state & QStyle::State_Sunken ? t.pressed : t.hover);
                painter.drawRoundedRect(rect(), 3, 3);
            }
        }
        else
            paint::button(painter, rect(), option);
        const double em = letterSize();
        const int edge = static_cast<int>(em * 0.667), arrow = static_cast<int>(em * 0.615), around = edgeOf(this).width();
        const QRect room = rect().adjusted(around + edge, 0, -around - 2 * edge - arrow, 0);
        const QColor color = isEnabled() ? t.text : blended(t.text, t.background, 0.45);
        painter.setPen(color);
        painter.drawText(room, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, fontMetrics().elidedText(text().replace("&&", "&"), Qt::ElideRight, room.width()));
        paint::arrow(painter, QRectF(width() - around - edge - arrow, 0, arrow, height()), paint::Arrow::Down, color);
    }

    // --- RowList ------------------------------------------------------------------------------------------------------

    RowList::RowList(const std::string& placeholder) : placeholder_(qs(placeholder))
    {
        setItemDelegate(new RowDelegate(this));
        setAlternatingRowColors(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setResizeMode(QListView::Adjust);
        setUniformItemSizes(false);
    }
    void RowList::setPlaceholder(const std::string& text)
    {
        placeholder_ = qs(text);
        viewport()->update();
    }
    QListWidgetItem* RowList::add(const Row& row, const QVariant& value)
    {
        auto* item = new QListWidgetItem;
        item->setData(DATA, value);
        addItem(item);
        change(count() - 1, row);
        return item;
    }
    void RowList::change(int index, const Row& row)
    {
        QString text;
        if (!row.lines.empty())
            for (const auto& run : row.lines.front())
                text += qs(run.text);
        item(index)->setData(Qt::DisplayRole, text);
        item(index)->setData(ROW, QVariant::fromValue(row));
    }
    const Row& RowList::rowOf(const QModelIndex& index)
    {
        static thread_local Row row;
        row = index.data(ROW).value<Row>();
        return row;
    }
    namespace
    {
        /// How high a row is that has one line, or none.
        int lowestRow() { return static_cast<int>(letterSize() * 1.7); }
    }

    void RowList::paintEvent(QPaintEvent* event)
    {
        QListWidget::paintEvent(event);
        QPainter painter(viewport());
        if (count() > 0 || placeholder_.isEmpty())
        {
            // The stripes go on below the last row.
            int y = count() > 0 ? visualItemRect(item(count() - 1)).bottom() + 1 : 0;
            for (int i = count(); y < viewport()->height(); ++i, y += lowestRow())
                if (i % 2 == 1)
                    painter.fillRect(0, y, viewport()->width(), lowestRow(), theme().fieldAlternate);
            return;
        }
        painter.setPen(theme().dim);
        painter.drawText(viewport()->rect().adjusted(8, 0, -8, 0), Qt::AlignCenter | Qt::TextWordWrap, placeholder_);
    }

    namespace
    {
        QFont fontOf(const Run& run, const QFont& usual)
        {
            QFont font = usual;
            if (run.look == Run::Look::Bold || run.look == Run::Look::SoftBold)
                font.setBold(true);
            if (run.look == Run::Look::Small || run.look == Run::Look::Path)
                font.setPixelSize(px(11));
            return font;
        }
        int heightOf(const std::vector<Run>& line, const QFont& usual)
        {
            int high = 0;
            for (const auto& run : line)
                high = std::max(high, QFontMetrics(fontOf(run, usual)).height());
            return high;
        }
    }

    namespace
    {
        /// The small text of a row in lines of this width, with its bold words. How high it is; it is painted if there is a painter.
        int layOut(const std::vector<Run>& snippet, const QFont& usual, int width, QPainter* painter = nullptr, QPoint place = {}, const QColor& color = {})
        {
            if (snippet.empty() || width <= 0)
                return 0;
            QString text;
            QList<QTextLayout::FormatRange> formats;
            for (const auto& run : snippet)
            {
                const QString piece = qs(run.text);
                if (run.look == Run::Look::SoftBold)
                {
                    QTextCharFormat bold;
                    bold.setFontWeight(QFont::Bold);
                    formats.append({static_cast<int>(text.size()), static_cast<int>(piece.size()), bold});
                }
                text += piece;
            }
            QFont font = usual;
            font.setPixelSize(px(11));
            QTextLayout layout(text, font);
            layout.setFormats(formats);
            double y = 0;
            layout.beginLayout();
            for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine())
            {
                line.setLineWidth(width);
                line.setPosition({0, y});
                y += line.height();
            }
            layout.endLayout();
            if (painter != nullptr)
            {
                painter->setPen(color);
                layout.draw(painter, place);
            }
            return static_cast<int>(std::ceil(y));
        }
        int edgeOfRows() { return static_cast<int>(std::lround(letterSize() * 0.583)); }
    }

    std::string textOfCut(const Row& row, const QFont& font, int width)
    {
        const auto wide = [&](const Run& run) { return QFontMetrics(fontOf(run, font)).horizontalAdvance(qs(run.text)); };
        bool isCut = false;
        std::vector<std::string> lines;
        for (const auto& line : row.lines)
        {
            int room = width - 2 * edgeOfRows();
            if (lines.empty() && !row.end.empty())
                room -= wide({row.end, Run::Look::Small}) + edgeOfRows();
            std::string text;
            for (const auto& run : line)
            {
                room -= wide(run);
                text += run.text;
            }
            isCut = isCut || room < 0;
            lines.push_back(text);
        }
        return isCut ? core::utils::join(lines, "\n") : std::string();
    }

    bool RowList::viewportEvent(QEvent* event)
    {
        if (event->type() != QEvent::ToolTip)
            return QListWidget::viewportEvent(event);
        const auto* const help = static_cast<QHelpEvent*>(event);
        const QModelIndex index = indexAt(help->pos());
        const std::string text = index.isValid() ? textOfCut(rowOf(index), font(), viewport()->width()) : std::string();
        // It goes away when the pointer leaves the row.
        QToolTip::showText(help->globalPos(), tipOf(text), viewport(), index.isValid() ? visualRect(index) : QRect());
        return true;
    }

    void RowList::resizeEvent(QResizeEvent* event)
    {
        QListWidget::resizeEvent(event);
        if (event->oldSize().width() != event->size().width())
            scheduleDelayedItemsLayout(); // the small texts are broken anew
    }

    QSize RowDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
    {
        int high = 0;
        const Row row = RowList::rowOf(index);
        for (const auto& line : row.lines)
            high += heightOf(line, option.font) + 1;
        if (const auto* view = qobject_cast<const QAbstractItemView*>(option.widget); view != nullptr && !row.snippet.empty())
            high += layOut(row.snippet, option.font, view->viewport()->width() - 2 * edgeOfRows()) + 1;
        const int edge = static_cast<int>(std::lround(letterSize() * 0.25));
        return {0, std::max(high - 1 + 2 * edge, lowestRow())};
    }

    void RowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
    {
        const Theme& t = theme();
        const Row row = RowList::rowOf(index);
        const bool isSelected = option.state & QStyle::State_Selected, isFocused = option.widget != nullptr && option.widget->hasFocus(), isAccent = isSelected && isFocused;
        painter->save();
        painter->fillRect(option.rect, isAccent ? t.accent : isSelected ? t.selectionUnfocused : index.row() % 2 == 1 ? t.fieldAlternate : t.field);
        if (!(option.state & QStyle::State_Enabled))
            painter->setOpacity(0.45);
        const int edge = edgeOfRows();
        int high = row.snippet.empty() ? -1 : layOut(row.snippet, option.font, option.rect.width() - 2 * edge);
        for (const auto& line : row.lines)
            high += heightOf(line, option.font) + 1;
        int y = option.rect.top() + (option.rect.height() - high) / 2;
        for (std::size_t i = 0; i < row.lines.size(); ++i)
        {
            const int lineHeight = heightOf(row.lines[i], option.font);
            int x = option.rect.left() + edge, right = option.rect.right() - edge;
            if (i == 0 && !row.end.empty())
            {
                const Run end{row.end, Run::Look::Small};
                painter->setFont(fontOf(end, option.font));
                painter->setPen(isAccent ? t.onAccent : t.dim);
                const int wide = painter->fontMetrics().horizontalAdvance(qs(row.end));
                painter->drawText(QRect(right - wide, y, wide + 1, lineHeight), Qt::AlignVCenter | Qt::AlignRight | Qt::TextSingleLine, qs(row.end));
                right -= wide + edge;
            }
            for (const auto& run : row.lines[i])
            {
                if (x >= right)
                    break;
                painter->setFont(fontOf(run, option.font));
                const bool isDim = run.look == Run::Look::Dim || run.look == Run::Look::Small || run.look == Run::Look::Path, isSoft = run.look == Run::Look::Soft || run.look == Run::Look::SoftBold;
                painter->setPen(isAccent ? isDim ? t.onAccent : t.textOnAccent : isDim ? t.dim : isSoft ? t.soft : t.text);
                const QString text = painter->fontMetrics().elidedText(qs(run.text), run.look == Run::Look::Path ? Qt::ElideMiddle : Qt::ElideRight, right - x);
                painter->drawText(QRect(x, y, right - x + 1, lineHeight), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, text);
                x += painter->fontMetrics().horizontalAdvance(text);
            }
            y += lineHeight + 1;
        }
        if (!row.snippet.empty())
            layOut(row.snippet, option.font, option.rect.width() - 2 * edge, painter, {option.rect.left() + edge, y}, isAccent ? t.onAccent : t.soft);
        painter->restore();
    }

    std::vector<Run> snippetRuns(const std::string& snippet)
    {
        std::vector<Run> runs;
        std::string piece;
        bool isBold = false;
        const auto end = [&] {
            if (!piece.empty())
                runs.push_back({piece, isBold ? Run::Look::SoftBold : Run::Look::Soft});
            piece.clear();
        };
        for (const char c : snippet)
        {
            if (c == '\x01' || c == '\x02')
            {
                end();
                isBold = c == '\x01';
            }
            else
                piece += c == '\n' || c == '\t' || c == '\r' ? ' ' : c;
        }
        end();
        return runs;
    }

    // --- texts that are cut ---------------------------------------------------------------------------------------------

    namespace
    {
        class CutLabel : public QLabel
        {
        public:
            [[nodiscard]] QSize minimumSizeHint() const override { return {0, sizeHint().height()}; }

        protected:
            void paintEvent(QPaintEvent* event) override
            {
                const QRect room = contentsRect();
                const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, room.width());
                if (shown == text())
                {
                    QLabel::paintEvent(event);
                    return;
                }
                QPainter painter(this);
                drawFrame(&painter);
                style()->drawItemText(&painter, room, Qt::AlignLeft | Qt::AlignVCenter, palette(), isEnabled(), shown, foregroundRole());
            }
        };

        class LinkButton : public QPushButton
        {
        public:
            using QPushButton::QPushButton;
            [[nodiscard]] QSize minimumSizeHint() const override { return {0, sizeHint().height()}; }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                QStylePainter painter(this);
                QStyleOptionButton option;
                initStyleOption(&option);
                const int edges = sizeHint().width() - fontMetrics().size(Qt::TextShowMnemonic, text()).width();
                option.text = fontMetrics().elidedText(text(), Qt::ElideRight, width() - edges, Qt::TextShowMnemonic);
                painter.drawControl(QStyle::CE_PushButton, option);
            }
        };
    }

    QLabel* cutLabel(const std::string& text, const std::string& names)
    {
        auto* made = new CutLabel;
        made->setIndent(0); // as in label()
        made->setTextFormat(Qt::PlainText);
        made->setText(qs(text));
        setClass(made, names);
        return made;
    }

    QPushButton* linkButton(const std::string& text, std::function<void()> action)
    {
        auto* made = new LinkButton(plain(text));
        made->setAutoDefault(false);
        made->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        made->setCursor(Qt::PointingHandCursor);
        setClass(made, "link-button");
        if (action)
            QObject::connect(made, &QPushButton::clicked, made, [action = std::move(action)] { action(); });
        return made;
    }

    // --- TextArea and Spinner -------------------------------------------------------------------------------------------

    TextArea::TextArea(const std::string& prompt, bool isMonospaced)
    {
        setPlaceholderText(qs(prompt));
        if (isMonospaced)
            setClass(this, "monospace");
        const double em = letterSize();
        document()->setDocumentMargin(std::lround(em * 0.25));
        const int edge = static_cast<int>(std::lround(em * 0.583) - std::lround(em * 0.25));
        setViewportMargins(edge, 0, 0, 0);
        viewport()->setAutoFillBackground(false); // the box is painted below it
    }

    bool TextArea::event(QEvent* event)
    {
        if (event->type() != QEvent::Paint)
            return QPlainTextEdit::event(event);
        QPainter painter(this);
        paint::field(painter, rect(), hasFocus(), isEnabled());
        return true;
    }

    Spinner::Spinner(int size)
    {
        setFixedSize(size, size);
        timer_.setInterval(33);
        QObject::connect(&timer_, &QTimer::timeout, this, [this] { update(); });
    }

    void Spinner::showEvent(QShowEvent* event)
    {
        QWidget::showEvent(event);
        since_.start();
        timer_.start();
    }

    void Spinner::hideEvent(QHideEvent* event)
    {
        QWidget::hideEvent(event);
        timer_.stop();
    }

    void Spinner::paintEvent(QPaintEvent*)
    {
        // The ring turns once in 3.9 seconds against the clock, while the brightest dot moves on every tenth of a second.
        constexpr int DOTS = 12;
        constexpr double SIZE = 52, RADIUS = 22.5, DOT = 3.5;
        const double seconds = since_.isValid() ? static_cast<double>(since_.elapsed()) / 1000 : 0;
        const int brightest = (DOTS - static_cast<int>(seconds * 10) % DOTS) % DOTS;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme().accent);
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(width() / SIZE, height() / SIZE);
        painter.rotate(-seconds * 360 / 3.9);
        for (int i = 0; i < DOTS; ++i)
        {
            painter.setOpacity(1 - (i - brightest + DOTS) % DOTS * 0.8 / (DOTS - 1));
            const double angle = (i + 1) * std::numbers::pi / 6;
            painter.drawEllipse(QPointF(RADIUS * std::cos(angle), -RADIUS * std::sin(angle)), DOT, DOT);
        }
    }

    ScrollColumn::ScrollColumn(QWidget* content, const std::string& names)
    {
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFocusPolicy(Qt::NoFocus);
        if (!names.empty())
            setClass(content, names);
        setWidget(content);
    }

    bool ScrollColumn::eventFilter(QObject* watched, QEvent* event)
    {
        if (watched == widget() && event->type() == QEvent::LayoutRequest)
            updateBar();
        return QScrollArea::eventFilter(watched, event);
    }

    void ScrollColumn::resizeEvent(QResizeEvent* event)
    {
        updateBar();
        QScrollArea::resizeEvent(event);
    }

    void ScrollColumn::updateBar()
    {
        const QSize room = contentsRect().size();
        const int high = widget()->hasHeightForWidth() ? widget()->heightForWidth(room.width()) : widget()->sizeHint().height();
        setVerticalScrollBarPolicy(high <= room.height() ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAlwaysOn);
    }
}
