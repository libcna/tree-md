#include "treemd/ui/Look.hpp"

#include <algorithm>
#include <cmath>

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QComboBox>
#include <QEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTabBar>
#include <QTreeView>

#include "treemd/ui/Theme.hpp"
#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    namespace
    {
        constexpr double RADIUS = 4;

        /// A length in the size of the letters, as an em of a style sheet.
        int em(double count) { return static_cast<int>(std::lround(count * letterSize())); }

        QColor markColor() { return theme().dark ? QColor("#e6e9ee") : derived(theme().text, 12); }

        void roundedBox(QPainter& painter, const QRect& box, const QColor& border, const QColor& fill, double radius = RADIUS)
        {
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(border, 1));
            painter.setBrush(fill);
            painter.drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), radius - 0.5, radius - 0.5);
            painter.restore();
        }

        QColor buttonColor(const QStyleOption& option, bool isDefault)
        {
            const Theme& t = theme();
            const QColor base = isDefault ? t.defaultButton : t.base;
            const bool isEnabled = option.state & QStyle::State_Enabled;
            QColor color = base;
            if (isEnabled && (option.state & QStyle::State_Sunken))
                color = derived(base, -9);
            else if (option.state & QStyle::State_On)
                color = derived(base, -16);
            else if (isEnabled && (option.state & QStyle::State_MouseOver))
                color = derived(base, 35);
            return isEnabled ? color : blended(color, t.background, 0.45);
        }

        bool hasFocusFrame(const QWidget* widget)
        {
            // The lists and trees are framed in the colour of the focus, and so are the panes that scroll; the preview only if it was
            // not clicked.
            return widget != nullptr && widget->hasFocus() && qobject_cast<const QAbstractScrollArea*>(widget) != nullptr && !widget->property("isClicked").toBool();
        }
        constexpr int BAR = 14; ///< the width of a scroll bar

        /// The tabs with notes have a line above them, see TabWidget.
        bool isNotesSide(const QWidget* tabs) { return tabs != nullptr && hasClass(tabs, "notes-side"); }
        /// The tabs of the panels are narrow, so that all of them are seen at the usual width.
        bool isNarrow(const QWidget* tabBar) { return tabBar != nullptr && tabBar->parentWidget() != nullptr && hasClass(tabBar->parentWidget(), "side-tabs"); }

        /// The wheel over a box to choose from scrolls the pane that it is in, and does not change what is chosen.
        class WheelFilter : public QObject
        {
        public:
            bool eventFilter(QObject*, QEvent* event) override
            {
                if (event->type() != QEvent::Wheel)
                    return false;
                event->ignore();
                return true;
            }
        };
    }

    namespace paint
    {
        void arrow(QPainter& painter, const QRectF& box, Arrow direction, const QColor& color, double size)
        {
            size *= scaleFactor();
            const QPointF c = box.center();
            const double half = size / 2, depth = size / 4;
            QPolygonF shape;
            switch (direction)
            {
            case Arrow::Up: shape << QPointF(c.x() - half, c.y() + depth) << QPointF(c.x() + half, c.y() + depth) << QPointF(c.x(), c.y() - depth); break;
            case Arrow::Down: shape << QPointF(c.x() - half, c.y() - depth) << QPointF(c.x() + half, c.y() - depth) << QPointF(c.x(), c.y() + depth); break;
            case Arrow::Left: shape << QPointF(c.x() + depth, c.y() - half) << QPointF(c.x() + depth, c.y() + half) << QPointF(c.x() - depth, c.y()); break;
            case Arrow::Right: shape << QPointF(c.x() - depth, c.y() - half) << QPointF(c.x() - depth, c.y() + half) << QPointF(c.x() + depth, c.y()); break;
            }
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawPolygon(shape);
            painter.restore();
        }

        void button(QPainter& painter, const QRect& box, const QStyleOption& option, bool isDefault)
        {
            const Theme& t = theme();
            const bool isEnabled = option.state & QStyle::State_Enabled;
            const bool isFocused = isEnabled && (option.state & QStyle::State_HasFocus);
            const QColor color = buttonColor(option, isDefault);
            roundedBox(painter, box, isFocused ? t.focus : isEnabled ? derived(color, -26) : blended(t.border, t.background, 0.45), color);
        }

        void field(QPainter& painter, const QRect& box, bool isFocused, bool isEnabled)
        {
            const Theme& t = theme();
            roundedBox(painter, box, isFocused ? t.focus : isEnabled ? t.boxBorder : blended(t.boxBorder, t.background, 0.45), t.field);
        }

        void check(QPainter& painter, const QRectF& box, const QColor& color)
        {
            // The sign is 11 wide and 9 high in its own measure.
            static const QPolygonF sign{QPointF(0, 5), QPointF(2, 3), QPointF(4, 5), QPointF(9, 0), QPointF(11, 2), QPointF(4, 9)};
            const double factor = std::min(box.width() / 11, box.height() / 9);
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.translate(box.center().x() - 5.5 * factor, box.center().y() - 4.5 * factor);
            painter.scale(factor, factor);
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawPolygon(sign);
            painter.restore();
        }

        void checkBox(QPainter& painter, const QRect& box, Qt::CheckState state, bool isFocused, bool isEnabled)
        {
            const Theme& t = theme();
            const QColor frame = isFocused ? t.focus : t.dark ? QColor("#7b8492") : t.border;
            QColor fill = state == Qt::Unchecked ? t.field : t.dark ? QColor("#e6e9ee") : t.accent;
            QColor sign = t.dark ? QColor("#1b1e23") : t.textOnAccent;
            painter.save();
            if (!isEnabled)
                painter.setOpacity(0.45);
            roundedBox(painter, box, frame, fill, 3);
            const QRectF inside = QRectF(box).adjusted(box.width() * 0.19, box.height() * 0.21, -box.width() * 0.19, -box.height() * 0.21);
            if (state == Qt::Checked)
                check(painter, inside, sign);
            else if (state == Qt::PartiallyChecked)
                painter.fillRect(QRectF(inside.left(), inside.center().y() - 1, inside.width(), 2), sign);
            painter.restore();
        }
    }

    Look::Look() : QProxyStyle(QStyleFactory::create("Fusion")) {}

    void Look::polish(QWidget* widget)
    {
        QProxyStyle::polish(widget);
        if (qobject_cast<QAbstractButton*>(widget) || qobject_cast<QComboBox*>(widget) || qobject_cast<QTabBar*>(widget) || qobject_cast<QScrollBar*>(widget) || widget->inherits("QAbstractSpinBox"))
            widget->setAttribute(Qt::WA_Hover);
        if (qobject_cast<QComboBox*>(widget) || widget->inherits("QAbstractSpinBox"))
        {
            static WheelFilter filter;
            widget->installEventFilter(&filter);
        }
        // With a style sheet Qt adds to the height of these without asking for it in sizeFromContents().
        if (widget->inherits("QAbstractSpinBox"))
            widget->setMaximumHeight(QFontMetrics(widget->font()).height() + 2 * em(0.333) + 1);
    }

    void Look::unpolish(QWidget* widget) { QProxyStyle::unpolish(widget); }

    void Look::drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const
    {
        const Theme& t = theme();
        switch (element)
        {
        case PE_PanelButtonCommand:
        {
            const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
            paint::button(*painter, option->rect, *option, button != nullptr && (button->features & QStyleOptionButton::DefaultButton));
            return;
        }
        case PE_FrameDefaultButton:
        case PE_FrameFocusRect: return; // the border tells it
        case PE_IndicatorCheckBox:
        case PE_IndicatorItemViewItemCheck:
            paint::checkBox(*painter, option->rect, option->state & State_On ? Qt::Checked : option->state & State_NoChange ? Qt::PartiallyChecked : Qt::Unchecked, option->state & State_HasFocus, option->state & State_Enabled);
            return;
        case PE_IndicatorRadioButton:
        {
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            if (!(option->state & State_Enabled))
                painter->setOpacity(0.45);
            const bool isOn = option->state & State_On;
            const QRectF box = QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5);
            painter->setPen(option->state & State_HasFocus ? t.focus : t.border);
            painter->setBrush(isOn ? t.accent : t.field);
            painter->drawEllipse(box);
            if (isOn)
            {
                painter->setPen(Qt::NoPen);
                painter->setBrush(t.textOnAccent);
                painter->drawEllipse(box.center(), box.width() * 0.25, box.width() * 0.25);
            }
            painter->restore();
            return;
        }
        case PE_PanelLineEdit:
        {
            const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
            if (frame != nullptr && frame->lineWidth > 0)
                paint::field(*painter, option->rect, (option->state & State_HasFocus) && !(option->state & State_ReadOnly && !widget), option->state & State_Enabled);
            else if (widget == nullptr || !widget->parentWidget() || !(widget->parentWidget()->inherits("QComboBox") || widget->parentWidget()->inherits("QAbstractSpinBox")))
                painter->fillRect(option->rect, option->palette.brush(QPalette::Base));
            return;
        }
        case PE_FrameLineEdit: return;
        case PE_FrameMenu:
        {
            // As areas: Qt lets nothing but the outermost point be painted, and a line would miss it at some scales of the screen.
            const QRect& all = option->rect;
            for (const QRect& side : {QRect(all.left(), all.top(), all.width(), 1), QRect(all.left(), all.bottom(), all.width(), 1), QRect(all.left(), all.top(), 1, all.height()), QRect(all.right(), all.top(), 1, all.height())})
                painter->fillRect(side, t.boxBorder);
            return;
        }
        case PE_Frame:
        case PE_FrameWindow:
        {
            painter->save();
            painter->setPen(hasFocusFrame(widget) ? t.focus : t.boxBorder);
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(option->rect.adjusted(0, 0, -1, -1));
            painter->restore();
            return;
        }
        case PE_PanelMenu: painter->fillRect(option->rect, t.field); return;
        case PE_IndicatorTabTearLeft:
        case PE_IndicatorTabTearRight:
        case PE_FrameTabBarBase:
        case PE_FrameTabWidget: return;
        case PE_PanelTipLabel: painter->fillRect(option->rect, QColor("#2d3640")); return;
        case PE_IndicatorTabClose:
        {
            const QColor color = option->state & State_MouseOver && option->state & State_Enabled ? QColor("#d0393b") : markColor();
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            const QPointF c = QRectF(option->rect).center();
            const double half = 3 * scaleFactor();
            painter->setPen(QPen(color, 1.5 * scaleFactor()));
            painter->drawLine(QPointF(c.x() - half, c.y() - half), QPointF(c.x() + half, c.y() + half));
            painter->drawLine(QPointF(c.x() - half, c.y() + half), QPointF(c.x() + half, c.y() - half));
            painter->restore();
            return;
        }
        case PE_IndicatorBranch:
            if (option->state & State_Children)
            {
                const bool isAccent = option->state & State_Selected && widget != nullptr && widget->hasFocus();
                paint::arrow(*painter, option->rect.adjusted(em(0.55), 0, em(0.55), 0), option->state & State_Open ? paint::Arrow::Down : paint::Arrow::Right, isAccent ? t.textOnAccent : t.dark ? QColor("#c9ced6") : derived(t.text, 30), 10);
            }
            return;
        case PE_IndicatorArrowDown: paint::arrow(*painter, option->rect, paint::Arrow::Down, markColor()); return;
        case PE_IndicatorArrowUp: paint::arrow(*painter, option->rect, paint::Arrow::Up, markColor()); return;
        case PE_IndicatorArrowLeft: paint::arrow(*painter, option->rect, paint::Arrow::Left, markColor()); return;
        case PE_IndicatorArrowRight: paint::arrow(*painter, option->rect, paint::Arrow::Right, markColor()); return;
        case PE_PanelItemViewRow: return;
        case PE_PanelItemViewItem:
        {
            const auto* item = qstyleoption_cast<const QStyleOptionViewItem*>(option);
            if (item == nullptr)
                break;
            const bool isFocused = widget != nullptr && widget->hasFocus();
            if (item->state & State_Selected)
                painter->fillRect(item->rect, isFocused ? t.accent : t.selectionUnfocused);
            else if (item->backgroundBrush.style() != Qt::NoBrush)
                painter->fillRect(item->rect, item->backgroundBrush);
            else if (item->features & QStyleOptionViewItem::Alternate)
                painter->fillRect(item->rect, t.fieldAlternate);
            return;
        }
        default: break;
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }

    void Look::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const
    {
        const Theme& t = theme();
        switch (element)
        {
        case CE_PushButtonBevel: proxy()->drawPrimitive(PE_PanelButtonCommand, option, painter, widget); return;
        case CE_TabBarTabShape:
            if (const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option))
            {
                const bool isSelected = tab->state & State_Selected, isHovered = tab->state & State_MouseOver && tab->state & State_Enabled;
                const bool isBelow = tab->shape == QTabBar::RoundedSouth || tab->shape == QTabBar::TriangularSouth;
                if (!isSelected && !isHovered)
                    return;
                const QRectF box = QRectF(tab->rect).adjusted(0.5, isBelow ? -4 : 0.5, -0.5, isBelow ? -0.5 : 4);
                painter->save();
                painter->setClipRect(tab->rect);
                painter->setRenderHint(QPainter::Antialiasing);
                painter->setPen(isSelected ? QPen(t.boxBorder) : QPen(Qt::NoPen));
                painter->setBrush(isSelected ? t.background : derived(t.background, -14));
                painter->drawRoundedRect(box, 3.5, 3.5);
                painter->restore();
            }
            return;
        case CE_TabBarTabLabel:
            if (const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option))
            {
                QStyleOptionTab plain = *tab;
                plain.state &= ~State_HasFocus;
                const QRect box = subElementRect(SE_TabBarTabText, &plain, widget);
                const bool isFocused = tab->state & State_HasFocus && tab->state & State_Selected;
                painter->save();
                painter->setPen(isFocused ? derived(t.focus, -15) : tab->state & State_Enabled ? t.text : blended(t.text, t.background, 0.45));
                painter->drawText(box, Qt::AlignCenter | Qt::TextShowMnemonic, tab->text);
                painter->restore();
            }
            return;
        case CE_MenuBarEmptyArea:
        case CE_MenuBarItem:
        {
            const QRect whole = widget != nullptr ? widget->rect() : option->rect;
            painter->fillRect(option->rect, derived(t.base, 20));
            painter->fillRect(QRect(option->rect.left(), whole.bottom(), option->rect.width(), 1), t.boxBorder);
            const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option);
            if (element == CE_MenuBarEmptyArea || item == nullptr)
                return;
            const bool isOpen = item->state & State_Sunken, isHovered = item->state & State_Selected;
            if (isOpen || isHovered)
                painter->fillRect(option->rect.adjusted(0, 0, 0, option->rect.bottom() == whole.bottom() ? -1 : 0), isOpen ? t.accent : derived(t.base, -6));
            painter->setPen(isOpen ? t.textOnAccent : item->state & State_Enabled ? t.text : blended(t.text, t.background, 0.45));
            painter->drawText(option->rect, Qt::AlignCenter | Qt::TextHideMnemonic | Qt::TextDontClip | Qt::TextSingleLine, item->text);
            return;
        }
        case CE_MenuItem:
            if (const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option))
            {
                const QRect box = item->rect;
                if (item->menuItemType == QStyleOptionMenuItem::Separator)
                {
                    painter->fillRect(QRect(box.left(), box.center().y(), box.width(), 1), t.boxBorder);
                    return;
                }
                const bool isEnabled = item->state & State_Enabled, isChosen = item->state & State_Selected && isEnabled;
                painter->save();
                painter->fillRect(box, isChosen ? t.accent : t.field);
                if (!isEnabled)
                    painter->setOpacity(0.45);
                const QColor color = isChosen ? t.textOnAccent : t.text;
                const int edge = em(0.45), sign = item->menuHasCheckableItems ? em(1.75) : edge;
                if (item->checkType != QStyleOptionMenuItem::NotCheckable && item->checked)
                {
                    const QRectF place(box.left() + edge, box.center().y() - em(0.3), em(0.8), em(0.65));
                    if (item->checkType == QStyleOptionMenuItem::Exclusive)
                    {
                        painter->setRenderHint(QPainter::Antialiasing);
                        painter->setPen(Qt::NoPen);
                        painter->setBrush(color);
                        painter->drawEllipse(place.center(), em(0.27), em(0.27));
                    }
                    else
                        paint::check(*painter, place, color);
                }
                int left = box.left() + sign;
                if (!item->icon.isNull())
                {
                    const int size = pixelMetric(PM_SmallIconSize, option, widget);
                    item->icon.paint(painter, QRect(left, box.top() + (box.height() - size) / 2, size, size));
                    left += size + em(0.4);
                }
                painter->setPen(color);
                painter->setFont(item->font);
                const auto tab = item->text.indexOf('\t');
                const QRect room(left, box.top(), box.right() - left - edge, box.height());
                painter->drawText(room, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextHideMnemonic | Qt::TextSingleLine, tab < 0 ? item->text : item->text.left(tab));
                if (tab >= 0)
                {
                    painter->setOpacity(painter->opacity() * 0.65);
                    painter->drawText(room.adjusted(0, 0, -em(0.35), 0), Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine, item->text.mid(tab + 1));
                }
                painter->restore();
                if (item->menuItemType == QStyleOptionMenuItem::SubMenu)
                    paint::arrow(*painter, QRectF(box.right() - em(1), box.top(), em(0.7), box.height()), paint::Arrow::Right, isEnabled ? color : blended(color, t.field, 0.45));
            }
            return;
        case CE_ProgressBarGroove: roundedBox(*painter, option->rect, t.boxBorder, derived(t.background, -6)); return;
        case CE_ProgressBarContents:
            if (const auto* bar = qstyleoption_cast<const QStyleOptionProgressBar*>(option))
            {
                const QRect room = bar->rect.adjusted(2, 2, -2, -2);
                const double part = bar->maximum > bar->minimum ? static_cast<double>(bar->progress - bar->minimum) / (bar->maximum - bar->minimum) : 0;
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing);
                painter->setPen(Qt::NoPen);
                painter->setBrush(t.accent);
                if (part > 0)
                    painter->drawRoundedRect(QRectF(room.left(), room.top(), std::max(4.0, room.width() * std::min(1.0, part)), room.height()), 3, 3);
                painter->restore();
            }
            return;
        case CE_ComboBoxLabel:
            if (const auto* box = qstyleoption_cast<const QStyleOptionComboBox*>(option); box != nullptr && !box->editable)
            {
                QRect room = subControlRect(CC_ComboBox, box, SC_ComboBoxEditField, widget);
                painter->save();
                if (!box->currentIcon.isNull())
                {
                    box->currentIcon.paint(painter, QRect(QPoint(room.left(), room.center().y() - box->iconSize.height() / 2 + 1), box->iconSize), Qt::AlignCenter, box->state & State_Enabled ? QIcon::Normal : QIcon::Disabled);
                    room.adjust(box->iconSize.width() + em(0.3), 0, 0, 0);
                }
                painter->setPen(box->palette.color(box->state & State_Enabled ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText));
                painter->drawText(room, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, painter->fontMetrics().elidedText(box->currentText, Qt::ElideRight, room.width()));
                painter->restore();
                return;
            }
            break;
        default: break;
        }
        QProxyStyle::drawControl(element, option, painter, widget);
    }

    void Look::drawComplexControl(ComplexControl control, const QStyleOptionComplex* option, QPainter* painter, const QWidget* widget) const
    {
        const Theme& t = theme();
        switch (control)
        {
        case CC_ComboBox:
            if (const auto* box = qstyleoption_cast<const QStyleOptionComboBox*>(option))
            {
                const bool isEnabled = box->state & State_Enabled, isFocused = box->state & State_HasFocus;
                if (box->editable)
                {
                    paint::field(*painter, box->rect, isFocused, isEnabled);
                    const QRect button = subControlRect(CC_ComboBox, box, SC_ComboBoxArrow, widget);
                    painter->fillRect(button.adjusted(0, 1, -2, -1), derived(t.base, box->state & State_MouseOver ? 35 : 0));
                    painter->fillRect(QRect(button.left(), box->rect.top() + 1, 1, box->rect.height() - 2), t.border);
                }
                else
                    paint::button(*painter, box->rect, *box);
                paint::arrow(*painter, subControlRect(CC_ComboBox, box, SC_ComboBoxArrow, widget), paint::Arrow::Down, isEnabled ? markColor() : blended(markColor(), t.background, 0.45));
            }
            return;
        case CC_SpinBox:
            if (const auto* box = qstyleoption_cast<const QStyleOptionSpinBox*>(option))
            {
                const bool isEnabled = box->state & State_Enabled;
                if (box->frame)
                    paint::field(*painter, box->rect, box->state & State_HasFocus, isEnabled);
                if (box->buttonSymbols == QAbstractSpinBox::NoButtons)
                    return;
                const QColor border = isEnabled ? t.border : blended(t.border, t.background, 0.45);
                for (const auto part : {SC_SpinBoxUp, SC_SpinBoxDown})
                {
                    const QRect place = subControlRect(CC_SpinBox, box, part, widget);
                    const bool isActive = box->activeSubControls & part && isEnabled;
                    painter->fillRect(place, derived(t.base, isActive ? box->state & State_Sunken ? -9 : 35 : 0));
                    painter->fillRect(QRect(place.left(), place.top(), 1, place.height()), border);
                    const bool isPossible = isEnabled && box->stepEnabled & (part == SC_SpinBoxUp ? QAbstractSpinBox::StepUpEnabled : QAbstractSpinBox::StepDownEnabled);
                    paint::arrow(*painter, place, part == SC_SpinBoxUp ? paint::Arrow::Up : paint::Arrow::Down, isPossible ? markColor() : blended(markColor(), t.base, 0.45), 7);
                }
                const QRect up = subControlRect(CC_SpinBox, box, SC_SpinBoxUp, widget);
                painter->fillRect(QRect(up.left(), up.bottom(), up.width(), 1), border);
            }
            return;
        case CC_ScrollBar:
            if (const auto* bar = qstyleoption_cast<const QStyleOptionSlider*>(option))
            {
                const QColor back = derived(t.background, -5);
                painter->fillRect(bar->rect, back);
                const bool isAcross = bar->orientation == Qt::Horizontal;
                for (const auto part : {SC_ScrollBarSubLine, SC_ScrollBarAddLine})
                {
                    const QRect place = subControlRect(CC_ScrollBar, bar, part, widget);
                    if (bar->activeSubControls & part && bar->state & State_MouseOver)
                        painter->fillRect(place, derived(t.background, -12));
                    const bool isFirst = part == SC_ScrollBarSubLine;
                    paint::arrow(*painter, place, isAcross ? isFirst ? paint::Arrow::Left : paint::Arrow::Right : isFirst ? paint::Arrow::Up : paint::Arrow::Down, derived(t.base, t.dark ? 36 : -36), 7);
                }
                const bool isHeld = bar->activeSubControls & SC_ScrollBarSlider && bar->state & State_Sunken, isHovered = bar->activeSubControls & SC_ScrollBarSlider && bar->state & State_MouseOver;
                const QRectF thumb = QRectF(subControlRect(CC_ScrollBar, bar, SC_ScrollBarSlider, widget)).adjusted(2, 2, -2, -2);
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing);
                painter->setPen(Qt::NoPen);
                painter->setBrush(isHeld ? t.accent : derived(t.base, (t.dark ? 1 : -1) * (isHovered ? 36 : 24)));
                const double radius = std::min(thumb.width(), thumb.height()) / 2;
                painter->drawRoundedRect(thumb, radius, radius);
                painter->restore();
            }
            return;
        default: break;
        }
        QProxyStyle::drawComplexControl(control, option, painter, widget);
    }

    QRect Look::subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget) const
    {
        switch (element)
        {
        case SE_LineEditContents:
            if (const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option); frame != nullptr && frame->lineWidth > 0)
                return option->rect.adjusted(em(0.583) - 2, 1, -em(0.583) + 2, -1); // QLineEdit itself leaves 2 at each side
            break;
        case SE_TabBarScrollLeftButton: return {option->rect.right() + 1, option->rect.top(), 0, 0};
        case SE_TabBarScrollRightButton: return {option->rect.right() + 1 - em(1.6), option->rect.top(), em(1.6), option->rect.height() - 1};
        case SE_TabWidgetTabBar:
            // The tabs begin a little from the edges and stand on the line below them.
            if (const auto* tabs = qstyleoption_cast<const QStyleOptionTabWidgetFrame*>(option))
            {
                const bool isBelow = tabs->shape == QTabBar::RoundedSouth;
                const QRect& all = tabs->rect;
                const QSize size = tabs->tabBarSize;
                const int above = isNotesSide(widget) ? 2 : 0;
                return {all.left() + em(0.417), isBelow ? all.bottom() + 1 - em(0.417) - size.height() : all.top() + above + em(0.417), std::min(size.width(), all.width() - 2 * em(0.417)), size.height()};
            }
            break;
        case SE_TabWidgetTabPane:
        case SE_TabWidgetTabContents:
            if (const auto* tabs = qstyleoption_cast<const QStyleOptionTabWidgetFrame*>(option))
            {
                const bool isBelow = tabs->shape == QTabBar::RoundedSouth;
                const int high = tabs->tabBarSize.height() > 0 ? tabs->tabBarSize.height() + em(0.417) + (isNotesSide(widget) ? 2 : 0) : 0;
                return tabs->rect.adjusted(0, isBelow ? 0 : high, 0, isBelow ? -high : 0);
            }
            break;
        default: break;
        }
        return QProxyStyle::subElementRect(element, option, widget);
    }

    QRect Look::subControlRect(ComplexControl control, const QStyleOptionComplex* option, SubControl part, const QWidget* widget) const
    {
        const QRect all = option->rect;
        if (control == CC_ComboBox)
        {
            const int arrow = em(0.5) + em(0.615) + em(0.667);
            switch (part)
            {
            case SC_ComboBoxFrame: return all;
            case SC_ComboBoxArrow: return visualRect(option->direction, all, QRect(all.right() - arrow + 1, all.top(), arrow, all.height()));
            case SC_ComboBoxEditField: return visualRect(option->direction, all, all.adjusted(em(0.667) - 2, 1, -arrow, -1));
            case SC_ComboBoxListBoxPopup: return all;
            default: break;
            }
        }
        if (control == CC_SpinBox)
        {
            const int width = em(1.92), middle = all.top() + all.height() / 2;
            switch (part)
            {
            case SC_SpinBoxUp: return QRect(all.right() - width, all.top() + 1, width, middle - all.top() - 1);
            case SC_SpinBoxDown: return QRect(all.right() - width, middle, width, all.bottom() - middle);
            case SC_SpinBoxEditField:
            {
                const auto* box = qstyleoption_cast<const QStyleOptionSpinBox*>(option);
                return all.adjusted(em(0.583) - 2, 1, box != nullptr && box->buttonSymbols == QAbstractSpinBox::NoButtons ? -2 : -width - 1, -1);
            }
            case SC_SpinBoxFrame: return all;
            default: break;
            }
        }
        if (control == CC_ScrollBar)
            if (const auto* bar = qstyleoption_cast<const QStyleOptionSlider*>(option))
            {
                const bool isAcross = bar->orientation == Qt::Horizontal;
                const int length = isAcross ? all.width() : all.height(), thick = isAcross ? all.height() : all.width();
                const int end = std::min(length / 2, static_cast<int>(BAR * scaleFactor()));
                const int groove = length - 2 * end;
                const auto range = static_cast<qint64>(bar->maximum) - bar->minimum;
                const int thumb = range > 0 ? std::clamp(static_cast<int>(static_cast<double>(groove) * bar->pageStep / static_cast<double>(range + bar->pageStep)), std::min(groove, 2 * BAR), groove) : groove;
                const int from = end + sliderPositionFromValue(bar->minimum, bar->maximum, bar->sliderPosition, groove - thumb, bar->upsideDown);
                const auto piece = [&](int start, int size) { return isAcross ? visualRect(option->direction, all, QRect(all.left() + start, all.top(), size, thick)) : QRect(all.left(), all.top() + start, thick, size); };
                switch (part)
                {
                case SC_ScrollBarSubLine: return piece(0, end);
                case SC_ScrollBarAddLine: return piece(length - end, end);
                case SC_ScrollBarGroove: return piece(end, groove);
                case SC_ScrollBarSubPage: return piece(end, from - end);
                case SC_ScrollBarAddPage: return piece(from + thumb, length - end - from - thumb);
                case SC_ScrollBarSlider: return piece(from, thumb);
                default: return {};
                }
            }
        return QProxyStyle::subControlRect(control, option, part, widget);
    }

    QSize Look::sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents, const QWidget* widget) const
    {
        const int line = option != nullptr ? option->fontMetrics.height() : contents.height();
        switch (type)
        {
        case CT_PushButton: return {contents.width() + 2 * em(0.667), std::max(contents.height(), line) + 2 * em(0.333) + 1};
        case CT_LineEdit: return {contents.width() + 2 * em(0.583) - 4, line + 2 * em(0.333) + 1};
        case CT_ComboBox: return {contents.width() + em(0.667) + em(0.5) + em(0.615) + em(0.667) + 2, line + 2 * em(0.333) + 1};
        case CT_SpinBox: return {contents.width() + em(1.92) + em(0.583), line + 2 * em(0.333) + 1};
        case CT_CheckBox:
        case CT_RadioButton: return {QProxyStyle::sizeFromContents(type, option, contents, widget).width(), std::max(line, pixelMetric(type == CT_CheckBox ? PM_IndicatorHeight : PM_ExclusiveIndicatorHeight, option, widget))};
        case CT_MenuBarItem: return {contents.width() + 2 * em(0.667), line + 2 * em(0.333) + 4};
        case CT_MenuItem:
            if (const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option))
            {
                if (item->menuItemType == QStyleOptionMenuItem::Separator)
                    return {contents.width(), 3};
                return {contents.width() + em(item->menuHasCheckableItems ? 1.75 : 0.45) + em(0.95) + (item->icon.isNull() ? 0 : em(1.6)), line + 2 * em(0.333) + 1};
            }
            break;
        case CT_TabBarTab: return {contents.width(), line + 2 * em(0.385) + 2};
        case CT_ItemViewItem:
        {
            QSize size = QProxyStyle::sizeFromContents(type, option, contents, widget);
            const bool isTree = qobject_cast<const QTreeView*>(widget) != nullptr;
            size.setHeight(std::max(size.height(), line + 2 * em(isTree ? 0.25 : 0.333)));
            return size;
        }
        default: break;
        }
        return QProxyStyle::sizeFromContents(type, option, contents, widget);
    }

    int Look::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const
    {
        switch (metric)
        {
        case PM_IndicatorWidth:
        case PM_IndicatorHeight: return em(1.38);
        case PM_ExclusiveIndicatorWidth:
        case PM_ExclusiveIndicatorHeight: return em(1.33);
        case PM_CheckBoxLabelSpacing:
        case PM_RadioButtonLabelSpacing: return em(0.667);
        case PM_ScrollBarExtent: return static_cast<int>(BAR * scaleFactor());
        case PM_ScrollView_ScrollBarSpacing:
        case PM_ScrollView_ScrollBarOverlap: return 0;
        case PM_DefaultFrameWidth: return 1;
        case PM_ButtonShiftHorizontal:
        case PM_ButtonShiftVertical:
        case PM_TabBarTabShiftHorizontal:
        case PM_TabBarTabShiftVertical:
        case PM_TabBarTabOverlap:
        case PM_TabBarBaseOverlap: return 0;
        case PM_TabBarTabHSpace: return 2 * (isNarrow(widget) ? px(3) : em(0.5));
        case PM_TabBarTabVSpace: return 2 * em(0.385);
        case PM_TabCloseIndicatorWidth:
        case PM_TabCloseIndicatorHeight: return em(1.15);
        case PM_MenuPanelWidth: return 1;
        case PM_MenuVMargin: return em(0.333);
        case PM_MenuHMargin: return 1;
        case PM_MenuBarHMargin: return em(0.5);
        case PM_MenuBarVMargin:
        case PM_MenuBarPanelWidth: return 0;
        case PM_MenuBarItemSpacing: return 2;
        case PM_SplitterWidth: return 6;
        case PM_TreeViewIndentation: return em(1);
        case PM_SmallIconSize: return em(1.23);
        case PM_ToolTipLabelFrameWidth: return em(0.4);
        case PM_MenuButtonIndicator: return em(1.2);
        case PM_TextCursorWidth: return 1;
        default: return QProxyStyle::pixelMetric(metric, option, widget);
        }
    }

    int Look::styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* result) const
    {
        switch (hint)
        {
        case SH_UnderlineShortcut: return 0;
        case SH_ComboBox_Popup: return 0; // a list below the box
        case SH_ScrollBar_LeftClickAbsolutePosition: return 0;
        case SH_ItemView_ActivateItemOnSingleClick: return 0;
        case SH_EtchDisabledText:
        case SH_DitherDisabledText: return 0;
        case SH_Menu_MouseTracking:
        case SH_MenuBar_MouseTracking: return 1;
        case SH_DialogButtonBox_ButtonsHaveIcons: return 0;
        case SH_ToolTipLabel_Opacity: return 255;
        case SH_ScrollView_FrameOnlyAroundContents: return 0;
        case SH_TabBar_ElideMode: return Qt::ElideNone;
        default: return QProxyStyle::styleHint(hint, option, widget, result);
        }
    }
}
