#include "treemd/ui/Pickers.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QDate>
#include <QGridLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QSlider>
#include <QStyleOption>
#include <QVBoxLayout>

#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Look.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui
{
    namespace
    {
        int em(double count) { return static_cast<int>(std::lround(count * letterSize())); }

        /// Shows a pane below a widget, or above it if there is no room.
        void showBelow(QWidget* pane, const QWidget* widget)
        {
            pane->adjustSize();
            const QRect room = widget->screen()->availableGeometry();
            QPoint at = widget->mapToGlobal(QPoint(0, widget->height()));
            if (at.y() + pane->height() > room.bottom())
                at = widget->mapToGlobal(QPoint(0, -pane->height()));
            at.setX(std::clamp(at.x(), room.left(), std::max(room.left(), room.right() - pane->width())));
            at.setY(std::max(at.y(), room.top()));
            pane->move(at);
            pane->show();
            pane->setFocus();
        }

        // --- dates ----------------------------------------------------------------------------------------------------

        /// A month, with arrows that lead to others.
        class MonthPane : public QWidget
        {
        public:
            MonthPane(QWidget* parent, const QDate& chosen, std::function<void(const QDate&)> choose)
                : QWidget(parent, Qt::Popup), chosen_(chosen), marked_(chosen.isValid() ? chosen : QDate::currentDate()), choose_(std::move(choose))
            {
                setAttribute(Qt::WA_DeleteOnClose);
                setMouseTracking(true);
                small_ = font();
                small_.setPixelSize(std::max(6, em(0.85)));
            }
            [[nodiscard]] QSize sizeHint() const override { return {2 * edge() + 7 * cell().width() + 6, grid().top() + 6 * (cell().height() + 1) + edge()}; }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                static constexpr std::array months{"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
                static constexpr std::array days{"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
                const Theme& t = theme();
                QPainter painter(this);
                painter.fillRect(rect(), t.boxBorder);
                painter.fillRect(rect().adjusted(1, 1, -1, -1), t.field);
                painter.fillRect(QRect(1, 1, width() - 2, bar() - 1), t.base);
                painter.setPen(t.text);
                painter.drawText(arrow(0).united(arrow(1)), Qt::AlignCenter, months[static_cast<std::size_t>(marked_.month() - 1)]);
                painter.drawText(arrow(2).united(arrow(3)), Qt::AlignCenter, QString::number(marked_.year()));
                for (int i = 0; i < 4; ++i)
                {
                    if (arrow(i).contains(pointer_))
                        painter.fillRect(arrow(i), derived(t.base, -10));
                    paint::arrow(painter, arrow(i), i % 2 == 0 ? paint::Arrow::Left : paint::Arrow::Right, t.text);
                }
                painter.setFont(small_);
                painter.setPen(derived(t.text, 40));
                for (int i = 0; i < 7; ++i)
                    painter.drawText(QRect(box(i).left(), bar() + edge(), cell().width(), QFontMetrics(small_).height() + 2 * em(0.25)), Qt::AlignCenter, days[static_cast<std::size_t>(i)]);
                painter.setFont(font());
                for (int i = 0; i < 42; ++i)
                {
                    const QDate day = first().addDays(i);
                    const bool isChosen = day == chosen_;
                    painter.setOpacity(day.month() == marked_.month() ? 1 : 0.5);
                    painter.fillRect(box(i), isChosen ? t.accent : box(i).contains(pointer_) ? derived(t.accent, 75) : t.field);
                    if (day == marked_ || day == QDate::currentDate())
                    {
                        painter.setPen(day == marked_ ? t.focus : t.boxBorder);
                        painter.drawRect(box(i).adjusted(0, 0, -1, -1));
                    }
                    painter.setPen(isChosen ? t.textOnAccent : box(i).contains(pointer_) ? QColor("#1f2933") : t.text);
                    painter.drawText(box(i), Qt::AlignCenter, QString::number(day.day()));
                }
            }
            void mouseMoveEvent(QMouseEvent* event) override
            {
                pointer_ = event->position().toPoint();
                update();
            }
            void mouseReleaseEvent(QMouseEvent* event) override
            {
                const QPoint at = event->position().toPoint();
                static constexpr std::array steps{-1, 1, -12, 12};
                for (int i = 0; i < 4; ++i)
                    if (arrow(i).contains(at))
                        mark(marked_.addMonths(steps[static_cast<std::size_t>(i)]));
                if (event->button() != Qt::LeftButton)
                    return;
                for (int i = 0; i < 42; ++i)
                    if (box(i).contains(at))
                    {
                        take(first().addDays(i));
                        return;
                    }
            }
            void keyPressEvent(QKeyEvent* event) override
            {
                const int year = event->modifiers() & Qt::ControlModifier ? 12 : 1;
                switch (event->key())
                {
                case Qt::Key_Left: mark(marked_.addDays(-1)); break;
                case Qt::Key_Right: mark(marked_.addDays(1)); break;
                case Qt::Key_Up: mark(marked_.addDays(-7)); break;
                case Qt::Key_Down: mark(marked_.addDays(7)); break;
                case Qt::Key_PageUp: mark(marked_.addMonths(-year)); break;
                case Qt::Key_PageDown: mark(marked_.addMonths(year)); break;
                case Qt::Key_Home: mark(QDate::currentDate()); break;
                case Qt::Key_Return:
                case Qt::Key_Enter:
                case Qt::Key_Space: take(marked_); break;
                case Qt::Key_F4: close(); break;
                default: QWidget::keyPressEvent(event);
                }
            }

        private:
            void mark(const QDate& day)
            {
                marked_ = day;
                update();
            }
            void take(const QDate& day)
            {
                const auto choose = choose_;
                close();
                choose(day);
            }
            /// The Monday that the sheet begins with.
            [[nodiscard]] QDate first() const
            {
                const QDate begin(marked_.year(), marked_.month(), 1);
                return begin.addDays(1 - begin.dayOfWeek());
            }
            [[nodiscard]] int edge() const { return em(0.25) + 1; }
            [[nodiscard]] QSize cell() const { return {std::max(em(2.5), fontMetrics().horizontalAdvance("00") + 2 * em(0.583)), fontMetrics().height() + 2 * em(0.333)}; }
            [[nodiscard]] int bar() const { return fontMetrics().height() + 2 * em(0.5) + 2 * em(0.25); }
            /// The place of the days.
            [[nodiscard]] QRect grid() const { return {edge(), bar() + edge() + QFontMetrics(small_).height() + 2 * em(0.25) + 1, 7 * cell().width() + 6, 6 * cell().height() + 5}; }
            [[nodiscard]] QRect box(int index) const { return {QPoint(grid().left() + index % 7 * (cell().width() + 1), grid().top() + index / 7 * (cell().height() + 1)), cell()}; }
            /// The arrows: a month back and on, a year back and on.
            [[nodiscard]] QRect arrow(int index) const
            {
                const int size = bar() - 2 * em(0.5), top = em(0.5), left = em(0.5), right = width() - em(0.5);
                switch (index)
                {
                case 0: return {left, top, size, size};
                case 1: return {left + 2 * size + px(80), top, size, size};
                case 2: return {right - 2 * size - fontMetrics().horizontalAdvance("00000"), top, size, size};
                default: return {right - size, top, size, size};
                }
            }

            QDate chosen_, marked_; ///< the latter is what the keys move
            std::function<void(const QDate&)> choose_;
            QFont small_;
            QPoint pointer_{-1, -1};
        };

        /// The part of a DateField that opens the calendar.
        class CalendarButton : public QWidget
        {
        public:
            explicit CalendarButton(DateField& field) : QWidget(&field), field_(field)
            {
                setAttribute(Qt::WA_Hover);
                setCursor(Qt::ArrowCursor);
            }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                const Theme& t = theme();
                QPainter painter(this);
                if (!isEnabled())
                    painter.setOpacity(0.45);
                painter.fillRect(rect(), derived(t.base, underMouse() ? 35 : 0));
                painter.fillRect(QRect(0, 0, 1, height()), t.border);
                // The sign is 10 wide and 10 high in its own measure: a sheet with two rings.
                const double factor = em(0.75) / 10.0;
                painter.setRenderHint(QPainter::Antialiasing);
                painter.translate((width() + 1 - 10 * factor) / 2, (height() - 10 * factor) / 2);
                painter.scale(factor, factor);
                for (const QRectF& piece : {QRectF(0, 2, 10, 2), QRectF(0, 9, 10, 1), QRectF(0, 4, 1, 5), QRectF(9, 4, 1, 5), QRectF(2, 0, 1, 2), QRectF(7, 0, 1, 2)})
                    painter.fillRect(piece, t.text);
            }
            void mousePressEvent(QMouseEvent* event) override
            {
                if (event->button() == Qt::LeftButton)
                    field_.open();
            }

        private:
            DateField& field_;
        };
    }

    DateField::DateField(const std::string& date) : LineField(qs(date)), button_(new CalendarButton(*this))
    {
        setClass(this, "date-picker");
        // What was typed is written in the usual way when the field is left.
        connect(this, &QLineEdit::editingFinished, this, [this] {
            if (const auto typed = this->date(); typed && qs(*typed) != text())
                setDate(*typed);
        });
    }

    std::optional<std::string> DateField::date() const
    {
        const QString typed = text().trimmed();
        if (typed.isEmpty())
            return std::string();
        const QDate day = QDate::fromString(typed, "yyyy-M-d");
        return day.isValid() ? std::optional(str(day.toString("yyyy-MM-dd"))) : std::nullopt;
    }

    void DateField::open()
    {
        setFocus();
        const auto now = date();
        showBelow(new MonthPane(this, now ? QDate::fromString(qs(*now), "yyyy-MM-dd") : QDate(), [this](const QDate& day) { setText(day.toString("yyyy-MM-dd")); }), this);
    }

    void DateField::keyPressEvent(QKeyEvent* event)
    {
        if (event->key() == Qt::Key_F4 || (event->key() == Qt::Key_Down && event->modifiers() & Qt::AltModifier))
            open();
        else
            QLineEdit::keyPressEvent(event);
    }

    void DateField::resizeEvent(QResizeEvent* event)
    {
        QLineEdit::resizeEvent(event);
        const int wide = em(0.75) + 2 * em(0.667);
        button_->setGeometry(width() - wide - 1, 1, wide, height() - 2);
        setTextMargins(0, 0, wide, 0);
    }

    // --- colours --------------------------------------------------------------------------------------------------------

    namespace
    {
        /// The name of a colour, if it has one of these, or its red, green and blue.
        QString nameOf(const QColor& color)
        {
            static const std::vector<QString> names{"Cyan", "Black", "Blue", "Dark Blue", "Dark Cyan", "Dark Gray", "Dark Green", "Dark Magenta", "Dark Red", "Magenta", "Gray", "Green", "Light Blue", "Light Cyan", "Light Gray",
                                                    "Light Green", "Light Yellow", "Lime", "Maroon", "Medium Blue", "Navy", "Olive", "Orange", "Pink", "Purple", "Red", "Teal", "White", "Yellow"};
            const auto found = std::ranges::find_if(names, [&](QString name) { return QColor(name.remove(' ').toLower()).rgb() == color.rgb(); });
            return found != names.end() ? *found : color.name();
        }

        constexpr int COLUMNS = 12;

        /// A row of greys, then tints and shades of twelve hues.
        std::vector<QColor> usualColors()
        {
            std::vector<QColor> colors;
            for (int i = 0; i < COLUMNS; ++i)
            {
                const int grey = static_cast<int>(std::lround(255 * (1 - i / (COLUMNS - 1.0))));
                colors.emplace_back(grey, grey, grey);
            }
            constexpr std::pair<float, float> tones[] = {{0.15f, 1.f}, {0.3f, 1.f}, {0.5f, 1.f}, {0.75f, 1.f}, {1.f, 1.f}, {1.f, 0.85f}, {1.f, 0.7f}, {1.f, 0.5f}, {1.f, 0.3f}}; // saturation, brightness
            for (const auto& [saturation, brightness] : tones)
                for (int i = 0; i < COLUMNS; ++i)
                    colors.push_back(QColor(QColor::fromHsvF(static_cast<float>(i) / COLUMNS, saturation, brightness).rgb()));
            return colors;
        }

        /// The squares to choose a colour from.
        class Palette : public QWidget
        {
        public:
            Palette(std::vector<QColor> colors, const QColor& present) : colors_(std::move(colors))
            {
                const auto found = std::ranges::find(colors_, present.rgb(), &QColor::rgb);
                marked_ = found != colors_.end() ? static_cast<int>(found - colors_.begin()) : -1;
                const int rows = (static_cast<int>(colors_.size()) + COLUMNS - 1) / COLUMNS;
                setFixedSize(COLUMNS * SIZE + 4, rows * SIZE + 4);
                setMouseTracking(true);
                setFocusPolicy(Qt::StrongFocus);
            }
            /// What is done with the colour that is chosen.
            void setChoose(std::function<void(const QColor&)> choose) { choose_ = std::move(choose); }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                const Theme& t = theme();
                QPainter painter(this);
                const auto draw = [&](int index, bool isMarked) {
                    if (isMarked)
                    {
                        painter.fillRect(box(index).adjusted(-2, -2, 2, 2), t.focus);
                        painter.fillRect(box(index).adjusted(-1, -1, 1, 1), t.field);
                    }
                    painter.fillRect(box(index), t.boxBorder);
                    painter.fillRect(box(index).adjusted(1, 1, -1, -1), colors_[static_cast<std::size_t>(index)]);
                };
                for (int i = 0; i < static_cast<int>(colors_.size()); ++i)
                    draw(i, false);
                for (const int index : {marked_, hovered_})
                    if (index >= 0)
                        draw(index, true);
            }
            void mouseMoveEvent(QMouseEvent* event) override
            {
                hovered_ = at(event->position().toPoint());
                update();
            }
            void leaveEvent(QEvent*) override
            {
                hovered_ = -1;
                update();
            }
            void mouseReleaseEvent(QMouseEvent* event) override
            {
                if (const int index = at(event->position().toPoint()); index >= 0 && event->button() == Qt::LeftButton)
                    choose_(colors_[static_cast<std::size_t>(index)]);
            }
            void keyPressEvent(QKeyEvent* event) override
            {
                int next = marked_;
                switch (event->key())
                {
                case Qt::Key_Left: next -= 1; break;
                case Qt::Key_Right: next += 1; break;
                case Qt::Key_Up: next -= COLUMNS; break;
                case Qt::Key_Down: next += COLUMNS; break;
                case Qt::Key_Return:
                case Qt::Key_Enter:
                case Qt::Key_Space:
                    if (marked_ >= 0)
                        choose_(colors_[static_cast<std::size_t>(marked_)]);
                    return;
                default: QWidget::keyPressEvent(event); return;
                }
                if (marked_ < 0)
                    next = 0;
                if (next >= 0 && next < static_cast<int>(colors_.size()))
                    marked_ = next;
                update();
            }

        private:
            static constexpr int SIZE = 15;
            [[nodiscard]] static QRect box(int index) { return {2 + index % COLUMNS * SIZE, 2 + index / COLUMNS * SIZE, SIZE, SIZE}; }
            [[nodiscard]] int at(const QPoint& point) const
            {
                for (int i = 0; i < static_cast<int>(colors_.size()); ++i)
                    if (box(i).contains(point))
                        return i;
                return -1;
            }
            std::vector<QColor> colors_;
            std::function<void(const QColor&)> choose_;
            int marked_ = -1, hovered_ = -1;
        };

        class Line : public QWidget
        {
        public:
            Line() { setFixedHeight(1); }

        protected:
            void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(rect(), theme().boxBorder); }
        };

        class PalettePane : public QWidget
        {
        public:
            PalettePane(QWidget* parent, Palette* palette, QWidget* below) : QWidget(parent, Qt::Popup)
            {
                setAttribute(Qt::WA_DeleteOnClose);
                auto* all = new QVBoxLayout(this);
                all->setContentsMargins(em(0.833), em(0.833), em(0.833), em(0.833));
                all->setSpacing(em(0.5));
                all->addWidget(palette);
                all->addWidget(new Line);
                all->addWidget(below, 0, Qt::AlignLeft);
                setFocusProxy(palette);
            }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                QPainter painter(this);
                painter.fillRect(rect(), theme().boxBorder);
                painter.fillRect(rect().adjusted(1, 1, -1, -1), theme().field);
            }
        };

        class Sample : public QWidget
        {
        public:
            explicit Sample(const QColor& color) : color_(color) { setFixedSize(px(110), px(26)); }
            void show(const QColor& color)
            {
                color_ = color;
                update();
            }

        protected:
            void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(rect(), color_); }

        private:
            QColor color_;
        };
    }

    ColorButton::ColorButton(const QColor& color) : color_(color)
    {
        setClass(this, "color-picker");
        setAutoDefault(false);
        setText(nameOf(color));
        connect(this, &QPushButton::clicked, this, [this] { open(); });
    }

    void ColorButton::setColor(const QColor& color)
    {
        color_ = color;
        setText(nameOf(color));
    }

    QSize ColorButton::sizeHint() const { return {2 * em(0.667) + 13 + 4 + fontMetrics().horizontalAdvance("Dark Magenta") + em(1.36), fontMetrics().height() + 2 * em(0.333) + 1}; }

    void ColorButton::paintEvent(QPaintEvent*)
    {
        QPainter painter(this);
        QStyleOptionButton option;
        initStyleOption(&option);
        paint::button(painter, rect(), option);
        const QRect square(em(0.667), (height() - 13) / 2, 13, 13);
        painter.fillRect(square, theme().boxBorder);
        painter.fillRect(QRectF(square).adjusted(0.5, 0.5, -0.5, -0.5), color_);
        painter.setPen(theme().text);
        painter.drawText(rect().adjusted(square.right() + 5, 0, -em(1.36), 0), Qt::AlignLeft | Qt::AlignVCenter, text());
        paint::arrow(painter, QRectF(width() - em(0.667) - em(0.615), 0, em(0.615), height()), paint::Arrow::Down, theme().text);
    }

    void ColorButton::open()
    {
        std::vector<QColor> colors = usualColors();
        colors.insert(colors.end(), own_.begin(), own_.end());
        auto* palette = new Palette(std::move(colors), color_);
        auto* custom = linkButton("Custom Color...");
        custom->setFocusPolicy(Qt::NoFocus);
        auto* pane = new PalettePane(this, palette, custom);
        palette->setChoose([this, pane](const QColor& color) {
            pane->close();
            setColor(color);
        });
        connect(custom, &QPushButton::clicked, this, [this, pane] {
            pane->close();
            later(this, [this] { makeColor(); });
        });
        showBelow(pane, this);
    }

    /// Makes a colour with sliders or from its text.
    void ColorButton::makeColor()
    {
        dialogs::Box dialog(dialogs::owner(this), "Custom Color", "");
        dialog.addCancel();
        auto* accept = dialog.addButton("OK", dialogs::Box::Place::Accept);
        auto* content = new QWidget;
        auto* grid = new QGridLayout(content);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(10);
        grid->setVerticalSpacing(8);
        std::array<QSlider*, 3> sliders{};
        static constexpr std::array names{"Hue", "Saturation", "Brightness"};
        for (int i = 0; i < 3; ++i)
        {
            auto* slider = sliders[static_cast<std::size_t>(i)] = new QSlider(Qt::Horizontal);
            slider->setRange(0, i == 0 ? 359 : 100);
            slider->setMinimumWidth(px(220));
            grid->addWidget(label(names[static_cast<std::size_t>(i)]), i, 0);
            grid->addWidget(slider, i, 1);
        }
        auto* field = new LineField;
        grid->addWidget(label("Web"), 3, 0);
        grid->addWidget(field, 3, 1);
        auto* after = new Sample(color_);
        grid->addWidget(row(0, {new Sample(color_), after, spring()}), 4, 1);

        QColor made = color_;
        const auto take = [&made, after, field](const QColor& color) {
            made = color;
            after->show(color);
            field->setText(color.name());
        };
        const auto show = [&](const QColor& color) {
            const int values[] = {std::max(0, color.hsvHue()), static_cast<int>(std::lround(color.hsvSaturationF() * 100)), static_cast<int>(std::lround(color.valueF() * 100))};
            for (std::size_t i = 0; i < 3; ++i)
            {
                const QSignalBlocker quiet(sliders[i]);
                sliders[i]->setValue(values[i]);
            }
            take(color);
        };
        show(color_);
        for (auto* slider : sliders)
            connect(slider, &QSlider::valueChanged, &dialog, [&] { take(QColor::fromHsvF(static_cast<float>(sliders[0]->value()) / 360.f, static_cast<float>(sliders[1]->value()) / 100.f, static_cast<float>(sliders[2]->value()) / 100.f)); });
        connect(field, &QLineEdit::editingFinished, &dialog, [&, field] {
            const QColor typed(field->text().trimmed());
            show(typed.isValid() ? QColor(typed.rgb()) : made);
        });
        dialog.setContent(content);
        if (dialog.wait() != accept)
            return;
        if (std::ranges::find(own_, made.rgb(), &QColor::rgb) == own_.end())
            own_.push_back(made);
        setColor(made);
    }
}
