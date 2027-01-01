#pragma once

#include <QProxyStyle>

namespace treemd::ui
{
    /// Paints the controls in the colours of theme(): buttons, fields, tabs, lists, menus and scroll bars. The rules of
    /// Theme.cpp, for widgets with a class, come on top of it.
    class Look : public QProxyStyle
    {
    public:
        Look();
        using QProxyStyle::polish;
        void polish(QWidget* widget) override;
        void unpolish(QWidget* widget) override;
        void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override;
        void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override;
        void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option, QPainter* painter, const QWidget* widget) const override;
        [[nodiscard]] QRect subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget) const override;
        [[nodiscard]] QRect subControlRect(ComplexControl control, const QStyleOptionComplex* option, SubControl part, const QWidget* widget) const override;
        [[nodiscard]] QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents, const QWidget* widget) const override;
        [[nodiscard]] int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override;
        [[nodiscard]] int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* result) const override;
    };

    /// Pieces that widgets with a painting of their own share with it.
    namespace paint
    {
        enum class Arrow
        {
            Up,
            Down,
            Left,
            Right
        };
        void arrow(QPainter& painter, const QRectF& box, Arrow direction, const QColor& color, double size = 10);
        /// The box of a button.
        void button(QPainter& painter, const QRect& box, const QStyleOption& option, bool isDefault = false);
        /// A box with a border, as of a field.
        void field(QPainter& painter, const QRect& box, bool isFocused, bool isEnabled = true);
        void check(QPainter& painter, const QRectF& box, const QColor& color);
        void checkBox(QPainter& painter, const QRect& box, Qt::CheckState state, bool isFocused, bool isEnabled);
    }
}
