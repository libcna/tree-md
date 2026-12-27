#include "ui/Ui.hpp"

#include <QApplication>
#include <QBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>

namespace treemd::ui
{
    QString plain(std::string_view text) { return qs(text).replace('&', "&&"); }

    std::size_t byteOf(QStringView text, qsizetype place)
    {
        std::size_t bytes = 0;
        for (qsizetype i = 0; i < std::min(place, text.size()); ++i)
        {
            const char16_t c = text[i].unicode();
            bytes += c < 0x80 ? 1 : c < 0x800 ? 2 : QChar::isSurrogate(c) ? 2 : 3; // each half of a pair counts for two of the four
        }
        return bytes;
    }

    qsizetype placeOf(std::string_view text, std::size_t byte)
    {
        qsizetype place = 0;
        for (std::size_t i = 0; i < std::min(byte, text.size()); ++i)
        {
            const auto c = static_cast<unsigned char>(text[i]);
            if ((c & 0xC0) != 0x80)
                place += c >= 0xF0 ? 2 : 1;
        }
        return place;
    }

    void setLetterSize(QWidget* widget, int size)
    {
        const QString rule = QString("font-size: %1px").arg(px(size));
        if (widget->styleSheet() != rule)
            widget->setStyleSheet(rule);
    }

    void setClass(QWidget* widget, const std::string& names)
    {
        const QString wanted = qs(names);
        if (widget->property("class").toString() == wanted)
            return;
        const bool wasPolished = widget->testAttribute(Qt::WA_WState_Polished);
        widget->setProperty("class", wanted);
        if (wasPolished)
        {
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
            widget->update();
        }
    }

    bool hasClass(const QWidget* widget, const std::string& name) { return widget->property("class").toString().split(' ').contains(qs(name)); }

    void setTip(QWidget* widget, const std::string& text)
    {
        // Rich text is broken into lines, plain text is not.
        widget->setToolTip(text.empty() ? QString() : text.size() > 60 ? "<qt>" + qs(text).toHtmlEscaped().replace('\n', "<br>") + "</qt>" : qs(text));
    }

    QPushButton* button(const std::string& text, std::function<void()> action)
    {
        auto* made = new QPushButton(plain(text));
        made->setAutoDefault(false);
        if (action)
            QObject::connect(made, &QPushButton::clicked, made, [action = std::move(action)] { action(); });
        return made;
    }

    QPushButton* toolButton(const std::string& text, const std::string& tooltip, std::function<void()> action)
    {
        auto* made = button(text, std::move(action));
        setClass(made, "tool-button");
        made->setFocusPolicy(Qt::NoFocus);
        setTip(made, tooltip);
        return made;
    }

    QLabel* label(const std::string& text)
    {
        auto* made = new QLabel;
        made->setIndent(0); // else a label with a padding of the style sheet has some room more
        made->setTextFormat(Qt::PlainText);
        made->setText(qs(text));
        return made;
    }

    QLabel* styledLabel(const std::string& text, const std::string& names)
    {
        auto* made = label(text);
        setClass(made, names);
        return made;
    }

    QLabel* wrappedLabel(const std::string& text, const std::string& names)
    {
        auto* made = styledLabel(text, names);
        made->setWordWrap(true);
        return made;
    }

    namespace
    {
        class Spring : public QWidget
        {
        public:
            Spring()
            {
                setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred); // a line with it does not grow in height
                setAttribute(Qt::WA_TransparentForMouseEvents);
            }
            [[nodiscard]] QSize sizeHint() const override { return {0, 0}; }
        };

        class Separator : public QWidget
        {
        public:
            Separator()
            {
                setFixedWidth(7);
                setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
            }

        protected:
            void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(QRect(3, 0, 1, height()), theme().boxBorder); }
        };

        class LockIcon : public QWidget
        {
        public:
            LockIcon()
            {
                setFixedSize(px(8), px(11));
                setAttribute(Qt::WA_TransparentForMouseEvents);
            }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                QPainter painter(this);
                drawLock(painter, rect(), theme().lock);
            }
        };

        QFrame* box(QBoxLayout::Direction direction, int spacing, std::initializer_list<QWidget*> widgets)
        {
            auto* frame = new QFrame;
            auto* layout = new QBoxLayout(direction, frame);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(spacing);
            for (QWidget* widget : widgets)
                if (widget != nullptr)
                {
                    if (direction == QBoxLayout::TopToBottom && dynamic_cast<Spring*>(widget) != nullptr)
                        widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
                    layout->addWidget(widget);
                }
            return frame;
        }

        class KeyFilter : public QObject
        {
        public:
            KeyFilter(QWidget* widget, std::function<bool(QKeyEvent&)> handler) : QObject(widget), handler_(std::move(handler)) { widget->installEventFilter(this); }
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() != QEvent::KeyPress)
                    return false;
                return handler_(static_cast<QKeyEvent&>(*event));
            }

        private:
            std::function<bool(QKeyEvent&)> handler_;
        };

        /// Lives in the thread of the user interface; what is asked of it from another thread is done there.
        QObject* home() { return qApp; }
    }

    QWidget* spring() { return new Spring; }
    QWidget* separator() { return new Separator; }
    QWidget* lockIcon() { return new LockIcon; }
    QFrame* row(int spacing, std::initializer_list<QWidget*> widgets) { return box(QBoxLayout::LeftToRight, spacing, widgets); }
    QFrame* column(int spacing, std::initializer_list<QWidget*> widgets) { return box(QBoxLayout::TopToBottom, spacing, widgets); }

    void drawLock(QPainter& painter, const QRectF& box, const QColor& color)
    {
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        path.addRect(1, 5, 8, 6);
        QPainterPath bow;
        bow.moveTo(2.7, 5);
        bow.lineTo(2.7, 3.5);
        bow.arcTo(2.7, 0.9, 4.6, 5, 180, -180);
        bow.lineTo(7.3, 5);
        const double factor = std::min(box.width() / 8, box.height() / 11);
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(box.center().x() - 5 * factor, box.center().y() - 5.5 * factor);
        painter.scale(factor, factor);
        painter.fillPath(path, color);
        painter.setPen(QPen(color, 1.4));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(bow);
        painter.restore();
    }

    void clear(QLayout* layout)
    {
        while (QLayoutItem* item = layout->takeAt(0))
        {
            if (QWidget* widget = item->widget())
            {
                widget->hide();
                widget->deleteLater();
            }
            else if (QLayout* inner = item->layout())
                clear(inner);
            delete item;
        }
    }

    void later(QObject* context, std::function<void()> action) { QTimer::singleShot(0, context, std::move(action)); }
    void post(std::function<void()> action) { QMetaObject::invokeMethod(home(), std::move(action), Qt::QueuedConnection); }
    void filterKeys(QWidget* widget, std::function<bool(QKeyEvent&)> handler) { new KeyFilter(widget, std::move(handler)); }
}
