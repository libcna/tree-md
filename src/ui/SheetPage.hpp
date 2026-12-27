#pragma once

#include "ui/SheetChart.hpp"
#include "ui/SheetGrid.hpp"

namespace treemd::ui
{
    /// The sheets of a tree in a tab: a tool bar, the line with the text of the present cell, the cells, and the names of the
    /// sheets at the bottom. Everything is stored as soon as it is done.
    class SheetPage : public BorderPane, public Deferred
    {
    public:
        SheetPage(Host& host, Id treeId);

        [[nodiscard]] Id treeId() const { return book_.treeId(); }
        /// Of the tree: the number of one that is gone may be given to another tree.
        [[nodiscard]] const std::string& treeUuid() const { return treeUuid_; }
        /// "Sheets of Home".
        [[nodiscard]] std::string title() const;
        [[nodiscard]] sheet::Workbook& book() { return book_; }
        [[nodiscard]] const std::shared_ptr<SheetGrid>& grid() const { return grid_; }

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
        /// @}

    private:
        [[nodiscard]] NodePtr buildTools();
        [[nodiscard]] NodePtr buildLine();
        [[nodiscard]] NodePtr buildTabs();
        /// Something was changed: all parts show the present state.
        void refresh();
        void refreshTabs();
        void refreshCharts();
        /// Another cell is the present one.
        void moved();
        /// What is to be said about the present cell: what is wrong with it, or what it takes.
        void showHint();
        /// Takes over what was written in the line above the cells.
        bool finishLine();
        void tabsMoved();
        /// Removes rows or columns, and tells if a chart went with them.
        void removeWithCharts(const std::function<void()>& change);
        void fillMenu(ContextMenu& menu);

        Host& host_;
        std::string treeUuid_;
        sheet::Workbook book_;
        std::shared_ptr<SheetGrid> grid_;
        std::shared_ptr<StackPane> middle_;
        std::shared_ptr<SheetCharts> charts_;
        std::shared_ptr<SplitPane> split_;
        bool areChartsShown_ = true;
        NodePtr empty_; ///< in the place of the cells if there is no sheet
        std::shared_ptr<Label> place_, hint_;
        std::shared_ptr<TextField> line_;
        std::shared_ptr<ToggleButton> bold_, italic_, strikethrough_, chartsButton_;
        std::shared_ptr<Button> undo_, redo_, allRows_, arrange_;
        std::shared_ptr<MenuButton> frozen_;
        std::vector<NodePtr> forSheet_; ///< what is of no use without a sheet
        std::shared_ptr<TabPane> tabs_;
        std::shared_ptr<ContextMenu> tabMenu_;
        bool refreshing_ = false;
        bool isLineTyped_ = false; ///< the line has something that is not in the cell yet
    };
}
