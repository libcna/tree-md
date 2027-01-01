#include "treemd/ui/CellField.hpp"

#include <algorithm>
#include <cmath>

#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QTextBlock>

#include "treemd/core/sheet/Sheets.hpp"
#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/Look.hpp"
#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    namespace
    {
        bool isNewLine(const QKeyEvent& event)
        {
            const auto modifiers = event.modifiers() & ~Qt::KeypadModifier;
            return (event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter) && (modifiers == Qt::AltModifier || modifiers == Qt::ControlModifier);
        }
    }

    CellField::CellField(bool isInCell, QWidget* parent) : isInCell_(isInCell)
    {
        setParent(parent);
        setFrameShape(NoFrame); // it is painted here
        setLineWrapMode(NoWrap);
        setTabChangesFocus(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        document()->setDocumentMargin(0);
        viewport()->setAutoFillBackground(false); // the box is painted below it
    }

    int CellField::distanceOfLines(const QFont& font)
    {
        const QFontMetricsF metrics(font);
        return static_cast<int>(std::ceil(metrics.ascent() + metrics.descent()));
    }

    void CellField::setLine(int height, int left)
    {
        lineHeight_ = height;
        const int room = std::max(0, height - distanceOfLines(font())), top = (room + 1) / 2;
        // A little less below the text than there is room for, else the last line would count as one that is cut.
        setViewportMargins(left, top, 2, std::max(1, room - top - 2));
    }

    int CellField::heightFor(int most) const
    {
        double more = 0;
        int count = 0;
        for (QTextBlock block = document()->firstBlock(); block.isValid() && count < most; block = block.next(), ++count)
            more += blockBoundingRect(block).height();
        return std::max(lineHeight_, lineHeight_ + static_cast<int>(std::ceil(more)) - distanceOfLines(font()));
    }

    int CellField::widestLine() const
    {
        int widest = 0;
        for (QTextBlock block = document()->firstBlock(); block.isValid(); block = block.next())
            widest = std::max(widest, fontMetrics().horizontalAdvance(block.text()));
        return widest;
    }

    bool CellField::event(QEvent* event)
    {
        if (event->type() == QEvent::ShortcutOverride && isNewLine(static_cast<QKeyEvent&>(*event)))
        {
            event->accept();
            return true;
        }
        if (event->type() != QEvent::Paint)
            return PlainField::event(event);
        QPainter painter(this);
        if (!isInCell_)
        {
            paint::field(painter, rect(), hasFocus(), isEnabled());
            return true;
        }
        painter.fillRect(rect(), theme().focus);
        painter.fillRect(rect().adjusted(1, 1, -1, -1), theme().field);
        return true;
    }

    void CellField::keyPressEvent(QKeyEvent* event)
    {
        if (!isNewLine(*event))
            return PlainField::keyPressEvent(event);
        event->accept();
        textCursor().insertBlock();
        ensureCursorVisible();
    }

    void CellField::insertFromMimeData(const QMimeData* source)
    {
        std::string text = textOf(*source);
        if (const auto rows = core::sheet::cellsOf(text); rows.size() == 1 && rows.front().size() == 1 && rows.front().front().find('\n') != std::string::npos)
            text = rows.front().front();
        else if (text.ends_with('\n'))
            text.erase(text.size() - (text.ends_with("\r\n") ? 2 : 1));
        QMimeData plain;
        plain.setText(qs(text));
        PlainField::insertFromMimeData(&plain);
    }
}
