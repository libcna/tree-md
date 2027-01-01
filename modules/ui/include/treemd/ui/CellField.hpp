#pragma once

#include "treemd/ui/EditorText.hpp"

namespace treemd::ui
{
    /// The field for the text of a cell, which may have several lines. Alt or Ctrl with Enter begins a new one; Enter alone is
    /// for whoever has the field, as is Tab.
    class CellField : public PlainField
    {
    public:
        /// With @p isInCell it lies over a cell and has its edges, else it looks as other fields do.
        explicit CellField(bool isInCell, QWidget* parent = nullptr);

        [[nodiscard]] std::string text() const { return textOf(*this); }
        void setText(const std::string& text) { ui::setText(*this, text); }
        void goToEnd() { moveCursor(QTextCursor::End); }

        /// How far the lines of a text are from each other in the field, so that a cell can show them in the same way.
        [[nodiscard]] static int distanceOfLines(const QFont& font);
        /// The field is so high with one line, which stands in the middle then, and the text begins @p left from its edge.
        void setLine(int height, int left);
        /// How high it is with its text, but with @p most lines at most.
        [[nodiscard]] int heightFor(int most) const;
        [[nodiscard]] int widestLine() const;

    protected:
        bool event(QEvent* event) override;
        void keyPressEvent(QKeyEvent* event) override;
        /// One cell of another spreadsheet is pasted without the marks around it and the line end behind it.
        void insertFromMimeData(const QMimeData* source) override;

    private:
        bool isInCell_;
        int lineHeight_ = 1;
    };
}
