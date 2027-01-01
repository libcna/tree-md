#pragma once

#include "treemd/ui/SheetChart.hpp"
#include "treemd/ui/SheetGrid.hpp"

class QTabBar;

namespace treemd::ui
{
    class CellField;
    class MenuButton;
    class Splitter;

    /// The sheets of a tree in a tab: a tool bar, the line with the text of the present cell, the cells, and the names of the
    /// sheets at the bottom. Everything is stored as soon as it is done.
    class SheetPage : public QWidget
    {
    public:
        SheetPage(Host& host, Id treeId);

        [[nodiscard]] Id treeId() const { return book_.treeId(); }
        /// Of the tree: the number of one that is gone may be given to another tree.
        [[nodiscard]] const std::string& treeUuid() const { return treeUuid_; }
        /// "Sheets of Home".
        [[nodiscard]] std::string title() const;
        [[nodiscard]] core::sheet::Workbook& book() { return book_; }
        [[nodiscard]] SheetGrid* grid() const { return grid_; }

        void showSheet(int index);
        [[nodiscard]] int sheetIndex() const { return grid_->index(); }
        void focusGrid();
        /// Stores what is being written. False if it cannot be; the status line tells why then.
        bool finish();
        void applySettings();
        /// A text is being written that is not stored yet.
        [[nodiscard]] bool isWriting() const { return isLineTyped_ || grid_->isEditing(); }
        /// For the status line.
        [[nodiscard]] std::string countsText() const { return book_.count() == 0 ? std::string() : grid_->selectionText(); }

        /// @name What the menus and the tool bar do
        /// @{
        void addSheet();
        void renameSheet();
        void copySheet();
        void deleteSheet();
        void moveSheet(int by);
        /// Adds rows at the end of the sheet, or in front of or behind those that are selected.
        void addRows(int count);
        void addColumns(int count);
        void insertRows(bool behind);
        void insertColumns(bool behind);
        void deleteRows();
        void deleteColumns();
        /// Asks by the values of a column which rows are shown, and in which order; the present column without a number.
        void filter(std::optional<int> column = std::nullopt);
        /// Shows all rows, in the order of the sheet.
        void showAllRows();
        /// Filters and sorts by what the cells are now.
        void arrange();
        /// Asks what the selected columns take.
        void editRule();
        /// Asks for a new chart, for what is selected, or for changes of the one with this UUID.
        void editChart(const std::string& uuid = {});
        void removeChart(const std::string& uuid);
        /// The charts of the sheet at the side; they are shown from the start if there are some.
        void showCharts(bool isShown);
        /// So many columns at the left do not scroll.
        void freeze(int columns);
        /// Opens the line that looks for a text in the cells of the present sheet.
        void showFind();
        /// @}

    protected:
        /// For the line with the text and the names of the sheets.
        bool eventFilter(QObject* watched, QEvent* event) override;
        void keyPressEvent(QKeyEvent* event) override;

    private:
        [[nodiscard]] QFrame* buildTools();
        [[nodiscard]] QFrame* buildLine();
        [[nodiscard]] QWidget* buildFindBar();
        [[nodiscard]] QFrame* buildTabs();
        /// Something was changed: all parts show the present state.
        void refresh();
        void refreshTabs();
        void refreshCharts();
        /// Another cell is the present one.
        void moved();
        /// What is to be said about the present cell: what is wrong with it, or what it takes.
        void showHint();
        void placeLine();
        /// Takes over what was written in the line above the cells.
        bool finishLine();
        /// The sheet that a tab stands for; -1 if there is none any more.
        [[nodiscard]] int sheetOf(int tab) const;
        /// The selected tab was dragged to this place, or only clicked.
        void tabMoved(int to);
        void showTabMenu(QPoint place);
        /// Removes rows or columns, and tells if a chart went with them.
        void removeWithCharts(const std::function<void()>& change);
        void closeFind();
        /// Goes to the next cell that shows the text, or to the one before, in the order in which the rows are shown.
        void find(bool forward);
        void fillMenu(QMenu& menu);
        void fillFrozenMenu();

        Host& host_;
        std::string treeUuid_;
        core::sheet::Workbook book_;
        SheetGrid* grid_ = nullptr;
        bool isLineTyped_ = false; ///< the line has something that is not in the cell yet
        QWidget* empty_ = nullptr; ///< in the place of the cells if there is no sheet
        SheetCharts* charts_ = nullptr;
        Splitter* split_ = nullptr;
        bool areChartsShown_ = true;
        QFrame *tools_ = nullptr, *lineBar_ = nullptr, *tabsBar_ = nullptr;
        QLabel *place_ = nullptr, *hint_ = nullptr;
        QWidget* lineRoom_ = nullptr; ///< where the line lies
        CellField* line_ = nullptr;   ///< above the cells; it grows over them while a text of several lines is written there
        QWidget* findBar_ = nullptr;
        QLineEdit* findField_ = nullptr;
        QLabel* findStatus_ = nullptr;
        std::string soughtLast_; ///< the present cell counts, too, when the user begins to look for something else
        QPushButton *undo_ = nullptr, *redo_ = nullptr, *bold_ = nullptr, *italic_ = nullptr, *strikethrough_ = nullptr;
        QPushButton *allRows_ = nullptr, *arrange_ = nullptr, *chartsButton_ = nullptr;
        MenuButton* frozen_ = nullptr;
        std::vector<QWidget*> forSheet_; ///< what is of no use without a sheet
        QTabBar* tabs_ = nullptr;        ///< the data of each is the UUID of its sheet
        QMenu* tabMenu_ = nullptr;
        /// A tab that the mouse has pressed: where it was, and the place of the mouse.
        struct Held
        {
            int x;
            QRect box;
        };
        std::optional<Held> held_;
        bool refreshing_ = false;
    };
}
