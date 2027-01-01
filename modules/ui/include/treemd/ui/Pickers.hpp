// Fields for a date and for a colour, each with a pane below it to choose from.
#pragma once

#include <QLineEdit>

#include "treemd/ui/Ui.hpp"

namespace treemd::ui
{
    /// A date such as 2026-01-31, which is typed or chosen from a calendar. It may be empty.
    class DateField : public LineField
    {
    public:
        /// @p date is empty for none.
        explicit DateField(const std::string& date = {});
        /// The date as text, empty for none; nothing if what was typed is no date.
        [[nodiscard]] std::optional<std::string> date() const;
        void setDate(const std::string& date) { setText(qs(date)); }
        /// Shows the calendar. Alt+Down and F4 do so, too.
        void open();

    protected:
        void keyPressEvent(QKeyEvent* event) override;
        void resizeEvent(QResizeEvent* event) override;

    private:
        QWidget* button_;
    };

    /// A button that shows a colour, and lets the user choose another one.
    class ColorButton : public QPushButton
    {
    public:
        explicit ColorButton(const QColor& color);
        [[nodiscard]] QColor color() const { return color_; }
        void setColor(const QColor& color);
        [[nodiscard]] QSize sizeHint() const override;
        [[nodiscard]] QSize minimumSizeHint() const override { return sizeHint(); }

    protected:
        void paintEvent(QPaintEvent* event) override;

    private:
        void open();
        void makeColor();
        QColor color_;
        std::vector<QColor> own_; ///< that the user has made here; they are offered beside the others
    };
}
