#pragma once

#include <map>
#include <set>

#include "treemd/core/sheet/Sheets.hpp"
#include "treemd/ui/Ui.hpp"

class QListWidget;
class QMenu;
class QScrollBar;

namespace treemd::ui
{
    class CellField;

    /// The cells of a sheet with the letters above and the numbers at the left. It is painted, and only what is in sight
    /// is, so the size of a sheet does not matter. The heading and the columns that the user has fixed do not scroll.
    ///
    /// A row is as high as the cell with the most lines in it needs, up to MOST_LINES; a formula counts with its result.
    ///
    /// The user moves in the rows as they are shown: a line is the number of a row there, HEADING for the heading, 0 for the first
    /// one below it. Which row of the sheet that is tells rowOf().
    class SheetGrid : public QWidget
    {
    public:
        static constexpr int HEADING = -1;
        static constexpr int MOST_LINES = 8, MOST_HEADING_LINES = 4; ///< of a text that are shown

        /// What the grid asks of the page around it.
        struct Callbacks
        {
            /// The workbook was changed, or the last change was taken back.
            std::function<void()> changed;
            /// Another cell is the present one, or its text is being written.
            std::function<void()> moved;
            /// Fills the menu that opens over the cells.
            std::function<void(QMenu&)> fillMenu;
            /// The button in the heading of a column was clicked, for its filter and its order.
            std::function<void(int)> filter;
            /// Asks before the mouse or a key does something here. False while a text for the present cell is refused elsewhere.
            std::function<bool()> isFree;
        };

        SheetGrid(Host& host, core::sheet::Workbook& book, Callbacks callbacks);

        /// Shows a sheet, at the place where the user was in it.
        void show(int index);
        /// After a change of the workbook. The rows keep their places while cells are written, although they would be sorted or
        /// filtered otherwise now; they are arranged anew when rows, filters or the order change, or with @p anew.
        void refresh(bool anew = false);
        /// Other colours or sizes.
        void applySettings();
        [[nodiscard]] int index() const { return index_; }
        [[nodiscard]] const core::sheet::Sheet& sheet() const { return book_.sheet(index_); }

        /// @name The place of the user
        /// @{
        /// The present cell, in the sheet.
        [[nodiscard]] core::sheet::Place place() const { return {rowOf(cursor_.line), cursor_.column}; }
        [[nodiscard]] int rowOf(int line) const { return line < 0 || line >= lineCount() ? 0 : lines_[static_cast<std::size_t>(line)]; }
        [[nodiscard]] int lineCount() const { return static_cast<int>(lines_.size()); }
        /// Goes to a cell of the sheet and selects it.
        void go(const core::sheet::Place& place);
        /// While the user looks for something in the cells, the present one is marked as if the focus were here.
        void setFinding(bool isFinding);
        /// All cells that are selected, line by line.
        [[nodiscard]] std::vector<core::sheet::Place> selected() const;
        [[nodiscard]] std::set<int> selectedRows() const; ///< without the heading
        [[nodiscard]] std::set<int> selectedColumns() const;
        /// @}

        /// @name Writing
        /// @{
        /// Opens the field over the present cell, with its text, or with @p typed in its place.
        void edit(const std::optional<std::string>& typed = std::nullopt);
        /// The rows below the heading as they are shown.
        [[nodiscard]] const std::vector<int>& rows() const { return lines_; }
        [[nodiscard]] bool isEditing() const;
        /// Why the text in the field was refused; empty after it was changed.
        [[nodiscard]] const std::string& refusal() const { return refusal_; }
        /// Lets the user choose one of the values that the column takes, if it has a list of them.
        void openChoices();
        /// Stores what stands in the field. False if the cell cannot have it: the field stays open then.
        bool finishEdit();
        void cancelEdit();
        /// Writes a text into the present cell, as from the field above the grid.
        bool write(const std::string& text);
        /// What is being written, or the text of the present cell.
        [[nodiscard]] std::string text() const;
        /// @}

        void copy(bool cut);
        void paste();
        bool clear();
        void toggleStyle(int style);
        /// Writes the first of the selected cells of each column into those below it.
        void fillDown();
        void undo(bool forward);
        /// Does something with the workbook and shows what has come of it, or why it could not be done.
        bool attempt(const std::function<void()>& change);

        /// Where a cell is painted, in the coordinates of the grid; also for those that are out of sight.
        [[nodiscard]] QRectF boundsOf(int line, int column) const;
        /// "3 cells, sum 12".
        [[nodiscard]] std::string selectionText() const;

    protected:
        bool event(QEvent* event) override;
        /// For the field and the list, which are above the cells.
        bool eventFilter(QObject* watched, QEvent* event) override;
        void paintEvent(QPaintEvent* event) override;
        void resizeEvent(QResizeEvent* event) override;
        void keyPressEvent(QKeyEvent* event) override;
        void inputMethodEvent(QInputMethodEvent* event) override;
        [[nodiscard]] QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
        void mousePressEvent(QMouseEvent* event) override;
        void mouseDoubleClickEvent(QMouseEvent* event) override;
        void mouseMoveEvent(QMouseEvent* event) override;
        void mouseReleaseEvent(QMouseEvent* event) override;
        void wheelEvent(QWheelEvent* event) override;
        void contextMenuEvent(QContextMenuEvent* event) override;
        void focusInEvent(QFocusEvent* event) override;
        void focusOutEvent(QFocusEvent* event) override;
        /// Tab goes to the next cell.
        bool focusNextPrevChild(bool next) override { return !isVisible() && QWidget::focusNextPrevChild(next); }

    private:
        struct Spot
        {
            int line = 0, column = 0;
            friend bool operator==(const Spot&, const Spot&) = default;
        };
        struct Area
        {
            int top, left, bottom, right;
            [[nodiscard]] bool has(const Spot& spot) const { return spot.line >= top && spot.line <= bottom && spot.column >= left && spot.column <= right; }
        };
        struct Zone
        {
            enum class Kind
            {
                Nothing,
                Corner,
                Letters,
                Border, ///< between two letters: column is the one whose width it changes
                Numbers,
                Cells,
                Filter, ///< the button in the heading
                Choices ///< that beside the present cell, for a list
            };
            Kind kind = Kind::Nothing;
            Spot spot;
        };
        struct Colors
        {
            QColor back, text, line, heading, headingText, bar, barText, barChosen, chosen, cursor, frozen, wrong;
        };
        /// The place in each sheet, by its UUID.
        struct Position
        {
            Spot cursor, anchor;
            int left = 0, top = 0;
        };

        [[nodiscard]] Area area() const;
        [[nodiscard]] int columnWidth(int column) const;
        [[nodiscard]] int left(int column) const;
        [[nodiscard]] int top(int line) const;
        [[nodiscard]] QRect boxOf(int line, int column) const;
        /// The line at a distance from the top of the first one; the first or the last if there is none.
        [[nodiscard]] int lineAt(int distance) const;
        [[nodiscard]] int heightOf(int line) const { return line == HEADING ? headingHeight_ : tops_[static_cast<std::size_t>(line) + 1] - tops_[static_cast<std::size_t>(line)]; }
        /// What a row has with one line of text. The first line of a cell stands there, also if the row is higher.
        [[nodiscard]] int usualHeight(int line) const { return line == HEADING ? headingLine_ : lineHeight_; }
        [[nodiscard]] int frozenRight() const { return edges_[static_cast<std::size_t>(sheet().frozen)] + numbersWidth_; }
        /// How far the cells can be scrolled.
        [[nodiscard]] int mostAcross() const { return std::max(0, edges_.back() + numbersWidth_ - room_.width()); }
        [[nodiscard]] int mostDown() const { return std::max(0, tops_.back() + lettersHeight_ + headingHeight_ - room_.height()); }
        [[nodiscard]] Zone zoneAt(QPoint place) const;
        /// The nearest cell, also for a place outside.
        [[nodiscard]] Spot spotAt(QPoint place) const;
        void measure();
        void measureLines();
        /// Puts the scroll bars to the edges.
        void arrange();
        void updateBars();
        [[nodiscard]] QFont fontOf(int style, bool isHeading) const;
        [[nodiscard]] bool hasChoices() const;
        [[nodiscard]] QRect choicesButton() const;
        [[nodiscard]] QRect filterButton(int column) const;
        void closeChoices();
        void choose();
        void moveTo(Spot spot, bool extend);
        void select(Spot anchor, Spot cursor);
        void reveal(const Spot& spot);
        void scrollTo(int left, int top);
        void drawCells(QPainter& painter, const QRect& dirty, int firstLine, int lastLine, int firstColumn, int lastColumn);
        void drawCell(QPainter& painter, int line, int column);
        void drawFilterButton(QPainter& painter, int column);
        void placeEditor();
        void hideEditor();
        void pressed(const QMouseEvent& event, bool isDouble);
        void dragged(const QMouseEvent& event);
        void released(const QMouseEvent& event);
        /// What a key does in the cells; nothing if it is none of theirs.
        [[nodiscard]] std::function<void()> actionOf(const QKeyEvent& event);
        /// To the end of what is written, as in other spreadsheets.
        void jump(int byLine, int byColumn, bool extend);
        /// To the last cell of the line, or of the whole sheet, that has something.
        void goToEnd(bool ofSheet, bool extend);
        /// What a key does in the field over a cell; false if the field itself has to see to it.
        bool editorKey(const QKeyEvent& event);
        void fitColumn(int column);
        void showMenu(QPoint place);
        /// The line that is a page farther down or up.
        [[nodiscard]] int pageFrom(int line, bool isDown) const;

        Host& host_;
        core::sheet::Workbook& book_;
        Callbacks callbacks_;
        int index_ = 0;
        std::vector<int> lines_; ///< the rows that are shown, below the heading
        std::vector<int> edges_; ///< the left edge of each column and the right one of the last, from the edge of the numbers
        std::vector<int> tops_{0}; ///< the upper edge of each line and the lower one of the last, from that of the first
        std::map<std::string, Position> positions_;
        Spot cursor_{HEADING, 0}, anchor_{HEADING, 0}; ///< the selection is between them
        int scrollX_ = 0, scrollY_ = 0;
        QSize room_{1, 1}; ///< without the scroll bars
        int lettersHeight_ = 1, headingHeight_ = 1, numbersWidth_ = 1;
        int headingLine_ = 1, lineHeight_ = 1;  ///< the heights with one line of text
        int headingText_ = 1, textHeight_ = 1;  ///< what each further line of it adds
        std::optional<int> tabStart_; ///< the column in which the user has begun to go on with Tab
        Zone held_;                   ///< what the mouse was pressed on
        int heldX_ = 0;
        std::optional<std::pair<int, int>> resized_; ///< a column whose width is being changed, and that width
        bool isOverwriting_ = false;                 ///< the arrow keys leave the cell that is being written
        bool isFinishing_ = false;
        bool isFinding_ = false;
        Colors colors_;
        QScrollBar *across_, *down_;
        CellField* editor_;
        QListWidget* choices_;
        std::string refusal_;
        /// For what the lines were made.
        struct Arrangement
        {
            std::string uuid;
            int rows = 0;
            std::optional<core::sheet::Sort> sort;
            std::vector<std::optional<std::set<std::string>>> filters;
            friend bool operator==(const Arrangement&, const Arrangement&) = default;
        } arrangement_;
        QMenu* menu_;
    };
}
