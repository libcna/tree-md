#include "treemd/ui/Ui.hpp"

#include <limits>

#include <QApplication>
#include <QBoxLayout>
#include <QComboBox>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QTextDocument>
#include <QUrl>

namespace treemd::ui
{
    namespace
    {
        constexpr char16_t BROKEN = 0xDC00; ///< and a byte from 0x80 on that is no UTF-8
        constexpr bool isBroken(char16_t c) { return c >= BROKEN + 0x80 && c <= BROKEN + 0xFF; }

        /// How many bytes the letter has that begins there; 0 if it is no UTF-8.
        int validLength(std::string_view text, std::size_t at)
        {
            const auto first = static_cast<unsigned char>(text[at]);
            if (first < 0x80)
                return 1;
            const int length = core::utils::utf8Length(text, at);
            if (length == 1)
                return 0;
            // Neither a longer form than needed, nor half of a pair, nor beyond the last letter that there can be.
            const auto second = static_cast<unsigned char>(text[at + 1]);
            const bool isWrong = first < 0xC2 || (first == 0xE0 && second < 0xA0) || (first == 0xED && second >= 0xA0) || (first == 0xF0 && second < 0x90) || first > 0xF4 || (first == 0xF4 && second >= 0x90);
            return isWrong ? 0 : length;
        }

        void appendValid(QString& to, std::string_view text)
        {
            static constexpr std::string_view MARK = "\uFEFF";
            for (; text.starts_with(MARK); text.remove_prefix(MARK.size())) // Qt would leave it out at the beginning
                to += QChar(QChar::ByteOrderMark);
            to += QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
        }
    }

    QString qs(std::string_view text)
    {
        QString result;
        if (QByteArrayView(text.data(), static_cast<qsizetype>(text.size())).isValidUtf8())
        {
            appendValid(result, text);
            return result;
        }
        std::size_t done = 0;
        for (std::size_t at = 0; at < text.size();)
            if (const int length = validLength(text, at); length > 0)
                at += static_cast<std::size_t>(length);
            else
            {
                appendValid(result, text.substr(done, at - done));
                result += QChar(static_cast<char16_t>(BROKEN + static_cast<unsigned char>(text[at])));
                done = ++at;
            }
        appendValid(result, text.substr(done));
        return result;
    }

    std::string str(const QString& text)
    {
        if (text.isValidUtf16())
            return text.toStdString();
        std::string result;
        qsizetype done = 0;
        for (qsizetype at = 0; at < text.size(); ++at)
            if (isBroken(text[at].unicode()) && (at == 0 || !text[at - 1].isHighSurrogate()))
            {
                result += text.mid(done, at - done).toStdString() + static_cast<char>(text[at].unicode() - BROKEN);
                done = at + 1;
            }
        return result + text.mid(done).toStdString();
    }

    QUrl urlOf(const std::string& address)
    {
        if (!std::filesystem::path(address).is_absolute())
            return QUrl(qs(address));
#if defined(_WIN32)
        return QUrl::fromLocalFile(qs(address));
#else
        return QUrl::fromEncoded("file://" + QByteArray::fromStdString(address).toPercentEncoding("/"));
#endif
    }

    QString plain(std::string_view text) { return qs(text).replace('&', "&&"); }

    std::size_t byteOf(QStringView text, qsizetype place)
    {
        std::size_t bytes = 0;
        bool isPair = false; // the unit before is the first half of one
        for (qsizetype i = 0; i < std::min(place, text.size()); ++i)
        {
            const char16_t c = text[i].unicode();
            if (isPair)
            {
                bytes += 2; // each half counts for two of the four bytes
                isPair = false;
                continue;
            }
            isPair = QChar::isHighSurrogate(c) && i + 1 < text.size() && text[i + 1].isLowSurrogate();
            bytes += c < 0x80 || isBroken(c) ? 1 : c < 0x800 || isPair ? 2 : 3;
        }
        return bytes;
    }

    qsizetype placeOf(std::string_view text, std::size_t byte)
    {
        qsizetype place = 0;
        for (std::size_t at = 0; at < std::min(byte, text.size());)
        {
            const Letter letter = letterAt(text, at);
            at += static_cast<std::size_t>(letter.bytes);
            place += letter.units;
        }
        return place;
    }

    Letter letterAt(std::string_view text, std::size_t byte)
    {
        const int length = validLength(text, byte);
        return {std::max(1, length), length == 4 ? 2 : 1};
    }

    LineField::LineField(const QString& text, QWidget* parent) : QLineEdit(parent)
    {
        setMaxLength(std::numeric_limits<int>::max());
        setText(text);
    }

    ColumnField::ColumnField(int columns, const std::string& text) : LineField(qs(text)), columns_(columns)
    {
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        setAcceptDrops(false); // files are for the page
    }
    QSize ColumnField::sizeHint() const
    {
        const QSize usual = QLineEdit::sizeHint(); // seventeen small letters and the edges
        return {usual.width() + columns_ * fontMetrics().horizontalAdvance('W') - 17 * fontMetrics().horizontalAdvance('x'), usual.height()};
    }

    void makeWritable(QComboBox& box)
    {
        box.setEditable(true);
        box.lineEdit()->setMaxLength(std::numeric_limits<int>::max());
        box.setInsertPolicy(QComboBox::NoInsert);
        box.setCompleter(nullptr);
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

    QString tipOf(const std::string& text)
    {
        // Rich text is broken into lines, plain text is not. A short one may look like HTML, too.
        return text.empty() ? QString() : text.size() > 60 || Qt::mightBeRichText(qs(text)) ? "<qt>" + qs(text).toHtmlEscaped().replace('\n', "<br>") + "</qt>" : qs(text);
    }
    void setTip(QWidget* widget, const std::string& text) { widget->setToolTip(tipOf(text)); }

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
