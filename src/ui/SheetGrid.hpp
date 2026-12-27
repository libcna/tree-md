#pragma once

#include <CNAUI/scene/canvas/Canvas.hpp>
#include <CNAUI/scene/control/ScrollBar.hpp>

#include <map>
#include <unordered_map>

#include "core/Sheets.hpp"
#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// The cells of a sheet with the letters above and the numbers at the left. It is painted on a canvas and only what is in sight
    /// is, so the size of a sheet does not matter. The heading and the columns that the user has fixed do not scroll.
    ///
    /// The user moves in the rows as they are shown: a line is the number of a row there, HEADING for the heading, 0 for the first
    /// one below it. Which row of the sheet that is tells rowOf().
    class SheetGrid : public Pane, public Deferred
    {
    public:
        static constexpr int HEADING = -1;

        /// What the grid asks of the page around it.
        struct Callbacks
        {
            /// The workbook was changed, or the last change was taken back.
            std::function<void()> changed;
            /// Another cell is the present one, or its text is being written.
            std::function<void()> moved;
            /// Fills the menu that opens over the cells.
            std::function<void(ContextMenu&)> fillMenu;
            /// The button in the heading of a column was clicked, for its filter and its order.
            std::function<void(int)> filter;
            /// Asks before the mouse or a key does something here. False while a text for the present cell is refused elsewhere.
            std::function<bool()> isFree;
        };

        SheetGrid(Host& host, sheet::Workbook& book, Callbacks callbacks);

        /// Shows a sheet, at the place where the user was in it.
        void show(int index);
        /// After a change of the workbook. The rows keep their places while cells are written, although they would be sorted or
        /// filtered otherwise now; they are arranged anew when rows, filters or the order change, or with @p anew.
        void refresh(bool anew = false);
        /// Other colours or sizes.
        void applySettings();
        [[nodiscard]] int index() const { return index_; }
        [[nodiscard]] const sheet::Sheet& sheet() const { return book_.sheet(index_); }

        /// @name The place of the user
        /// @{
        /// The present cell, in the sheet.
        [[nodiscard]] sheet::Place place() const { return {rowOf(cursor_.line), cursor_.column}; }
        [[nodiscard]] int rowOf(int line) const { return line < 0 || line >= lineCount() ? 0 : lines_[static_cast<std::size_t>(line)]; }
        [[nodiscard]] int lineCount() const { return static_cast<int>(lines_.size()); }
        /// Goes to a cell of the sheet and selects it.
        void go(const sheet::Place& place);
        /// All cells that are selected, line by line.
        [[nodiscard]] std::vector<sheet::Place> selected() const;
        [[nodiscard]] std::set<int> selectedRows() const; ///< without the heading
        [[nodiscard]] std::set<int> selectedColumns() const;
        /// @}

        /// @name Writing
        /// @{
        /// Opens the field over the present cell, with its text, or with @p typed in its place.
        void edit(const std::optional<std::string>& typed = std::nullopt);
        /// The rows below the heading as they are shown.
        [[nodiscard]] const std::vector<int>& rows() const { return lines_; }
        [[nodiscard]] bool isEditing() const { return editor_->isVisible(); }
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
        [[nodiscard]] geometry::Bounds boundsOf(int line, int column) const;
        /// "3 cells, sum 12".
        [[nodiscard]] std::string selectionText() const;

        [[nodiscard]] std::optional<geometry::Bounds> textInputArea() const override;

    protected:
        void layoutChildren() override;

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
            Color back, text, line, heading, headingText, bar, barText, barChosen, chosen, cursor, frozen, wrong;
        };
        /// The place in each sheet, by its UUID.
        struct Position
        {
            Spot cursor, anchor;
            double left = 0, top = 0;
        };

        [[nodiscard]] Area area() const;
        [[nodiscard]] double columnWidth(int column) const;
        [[nodiscard]] double left(int column) const;
        [[nodiscard]] double top(int line) const;
        [[nodiscard]] double frozenRight() const { return edges_[static_cast<std::size_t>(sheet().frozen)] + numbersWidth_; }
        [[nodiscard]] Zone zoneAt(double x, double y) const;
        /// The nearest cell, also for a place outside.
        [[nodiscard]] Spot spotAt(double x, double y) const;
        void measure();
        [[nodiscard]] bool hasChoices() const;
        [[nodiscard]] geometry::Bounds choicesButton() const;
        [[nodiscard]] geometry::Bounds filterButton(int column) const;
        void drawFilterButton(int column);
        void drawArrow(const geometry::Bounds& box, bool isUp, const Color& color);
        void closeChoices();
        void choose();
        void moveTo(Spot spot, bool extend);
        void reveal(const Spot& spot);
        void scrollTo(double left, double top);
        void updateBars();
        void draw();
        void drawCells(int firstLine, int lastLine, int firstColumn, int lastColumn);
        void drawCell(int line, int column);
        [[nodiscard]] std::string fitting(const std::string& text, const Font& font, double width, bool isNumber);
        void placeEditor();
        void pressed(MouseEvent& event);
        void dragged(MouseEvent& event);
        void released(MouseEvent& event);
        void keyPressed(KeyEvent& event);
        void editorKey(KeyEvent& event);
        void fitColumn(int column);
        void showMenu(double screenX, double screenY);
        [[nodiscard]] int pageLines() const;

        Host& host_;
        sheet::Workbook& book_;
        Callbacks callbacks_;
        int index_ = 0;
        std::vector<int> lines_;    ///< the rows that are shown, below the heading
        std::vector<double> edges_; ///< the left edge of each column and the right one of the last, from the edge of the numbers
        std::map<std::string, Position> positions_;
        Spot cursor_{HEADING, 0}, anchor_{HEADING, 0}; ///< the selection is between them
        double scrollX_ = 0, scrollY_ = 0;
        double lettersHeight_ = 0, headingHeight_ = 0, lineHeight_ = 0, numbersWidth_ = 0;
        std::optional<int> tabStart_; ///< the column in which the user has begun to go on with Tab
        Zone held_;                   ///< what the mouse was pressed on
        double heldX_ = 0;
        std::optional<std::pair<int, double>> resized_; ///< a column whose width is being changed, and that width
        bool isOverwriting_ = false;                    ///< the arrow keys leave the cell that is being written
        bool isFinishing_ = false;
        Colors colors_;
        std::shared_ptr<scene::canvas::Canvas> canvas_;
        std::shared_ptr<ScrollBar> across_, down_;
        std::shared_ptr<TextField> editor_;
        std::shared_ptr<ListView<std::string>> choices_;
        std::string refusal_;
        /// For what the lines were made.
        struct Arrangement
        {
            std::string uuid;
            int rows = 0;
            std::optional<sheet::Sort> sort;
            std::vector<std::optional<std::set<std::string>>> filters;
            friend bool operator==(const Arrangement&, const Arrangement&) = default;
        } arrangement_;
        std::shared_ptr<ContextMenu> menu_;
        std::unordered_map<std::string, std::string> fitted_; ///< texts that are cut off, by width, font and text
    };
}
