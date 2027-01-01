#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "treemd/core/sheet/SheetValue.hpp"
#include "treemd/core/Store.hpp"

/// The sheets of a tree: tables with columns A, B, C and rows 1, 2, 3, as the sheets of one file of a spreadsheet.
namespace treemd::core::sheet
{
    /// How a whole cell is written; parts of its text have no style of their own.
    enum Style : int
    {
        PLAIN = 0,
        BOLD = 1,
        ITALIC = 2,
        STRIKETHROUGH = 4
    };

    struct Cell
    {
        std::string text; ///< as the user has written it, also in several lines; a formula begins with "="
        int style = PLAIN;
        [[nodiscard]] bool isEmpty() const { return text.empty() && style == PLAIN; }
        friend bool operator==(const Cell&, const Cell&) = default;
    };
    using Row = std::vector<Cell>; ///< as long as it has cells; those behind are empty
    /// Rows are never changed but exchanged, so states of a sheet share them; nullptr is an empty one.
    using RowPtr = std::shared_ptr<const Row>;

    /// What may stand in a column below the heading.
    struct Rule
    {
        enum class Kind
        {
            Any,
            Integer,
            Decimal,
            Date,
            Time,
            List,   ///< one of the lines of first
            Length, ///< of the text
            Custom  ///< the formula in first, written for the row 2, is true
        };
        enum class Test
        {
            None, ///< any one of the kind
            Between,
            NotBetween,
            Equal,
            NotEqual,
            Greater,
            Less,
            AtLeast,
            AtMost
        };
        Kind kind = Kind::Any;
        Test test = Test::None;
        std::string first, second;
        bool allowsEmpty = true;
        [[nodiscard]] bool isNone() const { return kind == Kind::Any && allowsEmpty; }
        /// The lines of a list.
        [[nodiscard]] std::vector<std::string> choices() const;
        friend bool operator==(const Rule&, const Rule&) = default;
    };
    /// What is wrong with a rule itself, as a sentence for the user; empty if it can be used.
    [[nodiscard]] std::string problemOf(const Rule& rule);
    /// "a whole number between 1 and 10".
    [[nodiscard]] std::string describe(const Rule& rule);

    inline constexpr int USUAL_WIDTH = 110, LEAST_WIDTH = 24, MOST_WIDTH = 1200;

    struct Column
    {
        int width = USUAL_WIDTH;
        Rule rule;
        /// What the cells of the rows that are shown may have, as they show it; nothing if all rows are.
        std::optional<std::set<std::string>> filter;
        friend bool operator==(const Column&, const Column&) = default;
    };

    /// By which column the rows are shown. Their places in the sheet stay as they are.
    struct Sort
    {
        int column = 0;
        bool isDescending = false;
        friend bool operator==(const Sort&, const Sort&) = default;
    };

    struct Chart
    {
        enum class Kind
        {
            Bars,
            StackedBars,
            Lines,
            Areas,
            Pie,
            Points
        };
        std::string uuid;
        Kind kind = Kind::Bars;
        std::string title;
        int labels = 0;          ///< the column with the names, or with the x of points; -1: the numbers of the rows
        std::vector<int> values; ///< the columns that are drawn
        int firstRow = 1, lastRow = -1; ///< -1: to the end of the sheet
        friend bool operator==(const Chart&, const Chart&) = default;
    };

    struct Sheet
    {
        std::string uuid, name;
        std::vector<Column> columns;
        std::vector<RowPtr> rows; ///< the first one is the heading
        int frozen = 0;           ///< so many columns at the left stay in sight
        std::optional<Sort> sort;
        std::vector<Chart> charts;

        [[nodiscard]] int rowCount() const { return static_cast<int>(rows.size()); }
        [[nodiscard]] int columnCount() const { return static_cast<int>(columns.size()); }
        [[nodiscard]] const Cell& cell(const Place& place) const;
        [[nodiscard]] bool hasContent() const;
        /// The text of the heading of a column on one line, or its letters if there is none.
        [[nodiscard]] std::string nameOf(int column) const;
    };
    using SheetPtr = std::shared_ptr<const Sheet>;
    using Book = std::vector<SheetPtr>;

    /// The cells of a text from the clipboard: lines, with a tabulator between two cells. A cell in quotation marks may have both.
    [[nodiscard]] std::vector<std::vector<std::string>> cellsOf(std::string_view text);
    /// The other way round, for the clipboard: cellsOf() and other spreadsheets read the same cells from it.
    [[nodiscard]] std::string textOfCells(const std::vector<std::vector<std::string>>& rows);
    /// The text of a cell that is written into another cell of the sheet: the references of a formula move along.
    [[nodiscard]] std::string movedText(const std::string& text, const Place& from, const Place& to);

    /// The new text or style of a cell.
    struct Change
    {
        Place place;
        std::optional<std::string> text;
        std::optional<int> style;
    };

    class Calculator;
    struct Reference;

    /// The sheets of one tree and what the user does with them. Every change is stored at once and can be undone as long as the
    /// workbook is there. All functions that change something throw ModelError if it cannot be, and nothing is changed then.
    class Workbook
    {
    public:
        ~Workbook();
        Workbook(const Workbook&) = delete;
        Workbook& operator=(const Workbook&) = delete;

        static constexpr int NEW_ROWS = 10, NEW_COLUMNS = 10;
        static constexpr std::size_t MOST_STEPS = 200; ///< that can be undone

        Workbook(Store& store, Id treeId);

        [[nodiscard]] Id treeId() const { return treeId_; }
        [[nodiscard]] const Book& sheets() const { return book_; }
        [[nodiscard]] int count() const { return static_cast<int>(book_.size()); }
        [[nodiscard]] const Sheet& sheet(int index) const { return *book_.at(static_cast<std::size_t>(index)); }

        /// @name Sheets
        /// @{
        /// An empty one behind the others; its index. Without a name it is "Sheet 1" or the next number.
        int addSheet(const std::string& name = {});
        void renameSheet(int index, const std::string& name);
        void moveSheet(int from, int to);
        /// A copy behind it; its index.
        int copySheet(int index);
        void removeSheet(int index);
        /// @}

        /// @name Cells, rows and columns
        /// @{
        /// Texts that their columns do not take are refused, as those that leave a cell empty which must not be.
        void change(int index, const std::vector<Change>& changes);
        void insertRows(int index, int before, int count);
        /// The heading cannot be removed, and one row below it stays.
        void removeRows(int index, const std::set<int>& rows);
        void insertColumns(int index, int before, int count);
        void removeColumns(int index, const std::set<int>& columns);
        /// @}

        /// @name What belongs to a column or to the whole sheet
        /// @{
        void setWidths(int index, const std::map<int, int>& widths);
        void setRule(int index, int column, const Rule& rule);
        void setFilter(int index, int column, const std::optional<std::set<std::string>>& shown);
        void clearFilters(int index);
        void setSort(int index, const std::optional<Sort>& sort);
        void setFrozen(int index, int columns);
        /// Adds a chart, or changes the one with its UUID.
        void saveChart(int index, Chart chart);
        void removeChart(int index, const std::string& uuid);
        /// @}

        /// What a cell is worth, and what it shows.
        [[nodiscard]] Value value(int index, const Place& place) const;
        [[nodiscard]] std::string shown(int index, const Place& place) const;
        /// The text of one cell as it is written into another one; see movedText().
        [[nodiscard]] std::string textFor(int index, const Place& from, const Place& to) const { return movedText(sheet(index).cell(from).text, from, to); }

        /// Why a cell does not fit what is allowed in its column, as a sentence; empty if it does. A cell that has to be filled
        /// counts only if something else is in its row.
        [[nodiscard]] std::string problemAt(int index, const Place& place) const;

        /// Does several changes, all or none. They are undone at once.
        void together(const std::function<void()>& changes);
        [[nodiscard]] bool canUndo() const { return !undone_.empty(); }
        [[nodiscard]] bool canRedo() const { return !redone_.empty(); }
        /// Takes the last change back. The sheet that it was in, or -1 if there is nothing to be undone.
        int undo();
        int redo();

    private:
        [[nodiscard]] Sheet copyOf(int index) const;
        [[nodiscard]] std::string freeName(const std::string& wanted) const;
        [[nodiscard]] std::string checkedName(const std::string& name, int except) const;
        /// Stores the next state and makes it the present one.
        void take(Book next);
        void replace(int index, Sheet sheet);
        /// The same, and the references to cells of the sheet in all formulas are changed, too. For a formula in a rule @p change
        /// gets true: its rows count from the row 2, whatever rows come and go.
        void replace(int index, Sheet sheet, const std::function<bool(Reference&, bool)>& change);
        [[nodiscard]] Calculator& calculator() const;
        void store(const Book& before, const Book& after);
        int step(std::vector<Book>& from, std::vector<Book>& to);

        Store& store_;
        Id treeId_;
        Book book_;
        std::vector<Book> undone_, redone_;
        mutable std::unique_ptr<Calculator> calculator_; ///< of the present state
        bool isTogether_ = false; ///< the changes belong to one step
    };

    /// The rows below the heading as the filters and the order show them. Empty rows are always there, at the end.
    [[nodiscard]] std::vector<int> shownRows(const Workbook& book, int index);
    /// What the cells of a column show, each value once and in order, and in how many rows it is. Empty rows do not count.
    [[nodiscard]] std::vector<std::pair<std::string, int>> valuesOf(const Workbook& book, int index, int column);

    /// How many lines each of @p rows shows: those of the cell that has the most of them, but not more than @p most.
    [[nodiscard]] std::vector<int> lineCounts(const Workbook& book, int index, const std::vector<int>& rows, int most);
    /// The cells of @p rows that show a text or have it as a part, row by row. Capitals and diacritics make no difference, and a
    /// line end is a blank.
    [[nodiscard]] std::vector<Place> cellsWith(const Workbook& book, int index, const std::vector<int>& rows, const std::string& wanted);

    /// How many sheets a tree has with something in them.
    [[nodiscard]] int sheetsWithContent(Store& store, Id treeId);
}
