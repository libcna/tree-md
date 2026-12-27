#include "ui/SheetPage.hpp"

#include <algorithm>

#include "core/SheetFormula.hpp"
#include "ui/SheetDialogs.hpp"

namespace treemd::ui
{
    namespace
    {
        std::shared_ptr<MenuItem> menuItem(const std::string& text, std::function<void()> action)
        {
            auto item = std::make_shared<MenuItem>(text);
            item->setMnemonicParsing(false);
            item->setOnAction(std::move(action));
            return item;
        }

        /// "ROUND(number; [digits])" for the innermost function in a formula whose bracket is still open.
        std::string openFunction(const std::string& text)
        {
            if (!sheet::isFormula(text))
                return {};
            std::vector<std::string> names;
            std::string name;
            bool isText = false;
            for (const char c : text)
            {
                if (c == '"')
                    isText = !isText;
                if (isText)
                    continue;
                if (c == '(')
                    names.push_back(foldCase(name));
                else if (c == ')' && !names.empty())
                    names.pop_back();
                (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ? name += c : name = {};
            }
            for (auto open = names.rbegin(); open != names.rend(); ++open)
                for (const auto& each : sheet::functionList())
                    if (foldCase(each.name) == *open)
                        return each.name + "(" + each.arguments + ")";
            return {};
        }

        std::string counted(std::size_t count, const std::string& what) { return count == 1 ? "the " + what : std::to_string(count) + " " + what + "s"; }
    }

    SheetPage::SheetPage(Host& host, Id treeId) : host_(host), book_(host.vault().store(), treeId)
    {
        getStyleClass().add("sheet-page");
        if (const auto tree = host.vault().store().tree(treeId))
            treeUuid_ = tree->uuid;
        grid_ = std::make_shared<SheetGrid>(host, book_, SheetGrid::Callbacks{[this] { refresh(); }, [this] { moved(); }, [this](ContextMenu& menu) { fillMenu(menu); }, [this](int column) { filter(column); }, [this] {
                                                                                                    if (finishLine())
                                                                                                        return true;
                                                                                                    line_->requestFocus(); // to be put right there
                                                                                                    return false;
                                                                                                }});
        auto make = std::make_shared<Button>("New sheet");
        make->setOnAction([this] { addSheet(); });
        auto none = std::make_shared<VBox>(10.0, styledLabel("This tree has no sheets.", "dim"), make);
        none->setAlignment(Pos::CENTER);
        empty_ = none;
        middle_ = std::make_shared<StackPane>(grid_, empty_);
        middle_->setMinSize(0, 0);
        setTop(std::make_shared<VBox>(buildTools(), buildLine()));
        charts_ = std::make_shared<SheetCharts>(host_, SheetCharts::Callbacks{[this] { editChart(); }, [this] { showCharts(false); }, [this](const std::string& uuid) { editChart(uuid); }, [this](const std::string& uuid) { removeChart(uuid); }});
        SplitPane::setResizableWithParent(*charts_, false);
        split_ = std::make_shared<SplitPane>(middle_);
        split_->getStyleClass().add("sheet-split");
        setCenter(split_);
        setBottom(buildTabs());
        addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            const bool isBack = event.getCode() == KeyCode::PAGE_UP;
            if (!event.isControlDown() || event.isShiftDown() || event.isAltDown() || (!isBack && event.getCode() != KeyCode::PAGE_DOWN))
                return;
            event.consume();
            if (const int next = sheetIndex() + (isBack ? -1 : 1); next >= 0 && next < book_.count())
            {
                showSheet(next);
                focusGrid();
            }
        });
        refresh();
    }

    std::string SheetPage::title() const
    {
        const auto tree = host_.vault().store().tree(treeId());
        return "Sheets of " + (tree ? tree->name : std::string("a tree"));
    }

    // --- the parts ----------------------------------------------------------------------------------------------------

    NodePtr SheetPage::buildTools()
    {
        const auto separator = [] {
            auto line = std::make_shared<Separator>(geometry::Orientation::VERTICAL);
            line->setPrefHeight(px(20));
            return line;
        };
        const auto style = [this](const std::string& text, const std::string& tip, const std::string& look, int which) {
            auto button = std::make_shared<ToggleButton>(text);
            button->getStyleClass().add("tool-button");
            button->setFocusTraversable(false);
            button->setTooltip(std::make_shared<Tooltip>(tip));
            button->setStyle(look);
            button->setOnAction([this, which] {
                grid_->toggleStyle(which);
                moved(); // the button has switched itself, whatever came of it
                focusGrid();
            });
            return button;
        };
        const auto tool = [this](const std::string& text, const std::string& tip, std::function<void()> action) {
            return toolButton(text, tip, [this, action = std::move(action)] {
                action();
                focusGrid();
            });
        };
        undo_ = tool("↶", "Take the last change back (Ctrl+Z)", [this] { if (finish()) grid_->undo(false); });
        redo_ = tool("↷", "Do it again (Ctrl+Y)", [this] { if (finish()) grid_->undo(true); });
        bold_ = style("B", "Bold: the whole cell (Ctrl+B)", "-fx-font-weight: bold;", sheet::BOLD);
        italic_ = style("I", "Italic: the whole cell (Ctrl+I)", "-fx-font-style: italic;", sheet::ITALIC);
        strikethrough_ = style("S", "Strikethrough: the whole cell (Ctrl+Shift+S)", "", sheet::STRIKETHROUGH);
        frozen_ = std::make_shared<MenuButton>("Fixed columns");
        frozen_->getStyleClass().add("tool-button");
        frozen_->setMnemonicParsing(false);
        frozen_->setFocusTraversable(false);
        frozen_->setTooltip(std::make_shared<Tooltip>("Columns at the left that stay in sight, as the heading does"));
        auto row = tool("+ Row", "Add a row at the end", [this] { addRows(1); });
        auto rows = tool("+ 10 rows", "Add 10 rows at the end", [this] { addRows(10); });
        auto column = tool("+ Column", "Add a column at the end", [this] { addColumns(1); });
        auto columns = tool("+ 10 columns", "Add 10 columns at the end", [this] { addColumns(10); });
        auto filters = tool("Filter…", "Choose which rows are shown by the values of this column, and sort them (Alt+Down in the heading)", [this] { filter(); });
        allRows_ = tool("Show all rows", "Without filters and in the order of the sheet", [this] { showAllRows(); });
        arrange_ = tool("Apply again", "Filter and sort by what the cells are now", [this] { arrange(); });
        auto rule = tool("Allowed values…", "Choose what may stand in this column", [this] { editRule(); });
        auto chart = tool("Chart…", "Draw the selected cells as a chart", [this] { editChart(); });
        chartsButton_ = std::make_shared<ToggleButton>("Charts");
        chartsButton_->getStyleClass().add("tool-button");
        chartsButton_->setFocusTraversable(false);
        chartsButton_->setTooltip(std::make_shared<Tooltip>("Show or hide the charts of the sheet"));
        chartsButton_->setOnAction([this] {
            showCharts(chartsButton_->isSelected());
            focusGrid();
        });
        forSheet_ = {bold_, italic_, strikethrough_, row, rows, column, columns, frozen_, filters, rule, chart};
        auto bar = std::make_shared<FlowPane>(1.0, 1.0);
        bar->getStyleClass().add("markdown-bar");
        bar->setAlignment(Pos::CENTER_LEFT);
        bar->getChildren().addAll(std::vector<NodePtr>{undo_, redo_, separator(), bold_, italic_, strikethrough_, separator(), row, rows, column, columns, separator(), frozen_, rule, separator(), filters, allRows_, arrange_, separator(), chart, chartsButton_});
        return bar;
    }

    NodePtr SheetPage::buildLine()
    {
        place_ = styledLabel("", "cell-place");
        place_->setAlignment(Pos::CENTER);
        place_->setMinWidth(px(64));
        line_ = std::make_shared<TextField>();
        line_->setPromptText("Text of the cell");
        HBox::setHgrow(line_, Priority::ALWAYS);
        line_->textProperty().addListener([this](const auto&, const std::string&, const std::string&) {
            if (refreshing_ || !line_->isFocused())
                return;
            isLineTyped_ = true;
            showHint();
            host_.pageChanged(); // the status line tells that something is not stored yet
        });
        line_->focusedProperty().addListener([this, alive = lifetime()](const auto&, const bool&, const bool& focused) {
            if (!alive.expired() && !focused)
                (void)finishLine();
        });
        line_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            const bool isEnter = event.getCode() == KeyCode::ENTER;
            if (!isEnter && event.getCode() != KeyCode::ESCAPE)
                return;
            event.consume();
            if (isEnter && !finishLine())
                return;
            isLineTyped_ = false;
            grid_->cancelEdit(); // and with it what was said about the text
            focusGrid();
        });
        hint_ = styledLabel("", "small");
        hint_->setMaxWidth(px(460));
        auto bar = std::make_shared<HBox>(6.0, place_, line_, hint_);
        bar->getStyleClass().add("cell-line");
        bar->setAlignment(Pos::CENTER_LEFT);
        forSheet_.push_back(bar);
        return bar;
    }

    NodePtr SheetPage::buildTabs()
    {
        tabs_ = std::make_shared<TabPane>();
        tabs_->setSide(geometry::Side::BOTTOM);
        tabs_->getStyleClass().add("sheet-tabs");
        tabs_->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        tabs_->setTabDragPolicy(TabPane::TabDragPolicy::REORDER);
        tabs_->setFocusTraversable(false);
        tabs_->getSelectionModel()->selectedIndexProperty().addListener([this](const auto&, const auto&, const auto&) {
            // Later: while a tab is dragged, the places change under it.
            if (!refreshing_)
                later([this] {
                    const int chosen = tabs_->getSelectionModel()->getSelectedIndex();
                    if (chosen >= 0 && chosen < tabs_->getTabs().size() && chosen != sheetIndex())
                        for (int i = 0; i < book_.count(); ++i)
                            if (book_.sheet(i).uuid == tabs_->getTabs().get(chosen)->getId() && i != sheetIndex())
                                showSheet(i);
                });
        });
        tabs_->addEventFilter(MouseEvent::MOUSE_RELEASED, [this](MouseEvent&) { later([this] { tabsMoved(); }); });
        tabs_->addEventHandler(MouseEvent::MOUSE_CLICKED, [this](MouseEvent& event) {
            if (event.getButton() == MouseButton::PRIMARY && event.getClickCount() == 2 && event.isStillSincePress())
                later([this] { renameSheet(); });
        });
        tabMenu_ = std::make_shared<ContextMenu>();
        tabMenu_->getItems().addAll(std::vector<MenuItemPtr>{
            menuItem("Rename…", [this] { renameSheet(); }), menuItem("Copy the sheet", [this] { copySheet(); }), std::make_shared<SeparatorMenuItem>(), menuItem("Move to the left", [this] { moveSheet(-1); }),
            menuItem("Move to the right", [this] { moveSheet(1); }), std::make_shared<SeparatorMenuItem>(), menuItem("Delete the sheet…", [this] { deleteSheet(); })});
        // The menu is for the sheet that was clicked.
        tabs_->addEventHandler(scene::input::ContextMenuEvent::CONTEXT_MENU_REQUESTED, [this](scene::input::ContextMenuEvent& event) {
            event.consume();
            for (const Node* node = dynamic_cast<const Node*>(event.getTarget()); node != nullptr && node != tabs_.get(); node = node->getParent())
                for (int i = 0; i < book_.count(); ++i)
                    if (node->getId() == book_.sheet(i).uuid)
                    {
                        if (i != sheetIndex())
                            showSheet(i);
                        if (i != sheetIndex())
                            return; // the text in a cell was refused
                        tabMenu_->show(*tabs_, event.getScreenX(), event.getScreenY());
                        return;
                    }
        });
        HBox::setHgrow(tabs_, Priority::ALWAYS);
        tabs_->setMinWidth(0);
        auto add = toolButton("+", "New sheet", [this] { addSheet(); });
        auto bar = std::make_shared<HBox>(2.0, add, tabs_);
        bar->getStyleClass().add("sheet-bar");
        bar->setAlignment(Pos::CENTER_LEFT);
        return bar;
    }

    // --- what is shown ------------------------------------------------------------------------------------------------

    void SheetPage::refresh()
    {
        const bool isEmpty = book_.count() == 0;
        empty_->setVisible(isEmpty);
        grid_->setVisible(!isEmpty);
        for (const auto& node : forSheet_)
            node->setDisable(isEmpty);
        undo_->setDisable(!book_.canUndo());
        redo_->setDisable(!book_.canRedo());
        if (isEmpty)
        {
            refreshTabs();
            refreshCharts();
            return moved();
        }
        if (sheetIndex() >= book_.count())
            grid_->show(book_.count() - 1);
        else
            grid_->refresh();
        refreshTabs();
        const auto& present = grid_->sheet();
        std::vector<MenuItemPtr> items{menuItem(present.frozen == 0 ? "● None" : "    None", [this] { freeze(0); })};
        for (int count = 1; count <= std::min(5, present.columnCount() - 1); ++count)
            items.push_back(menuItem((present.frozen == count ? "● " : "    ") + (count == 1 ? std::string("A") : "A to " + sheet::columnName(count - 1)), [this, count] { freeze(count); }));
        frozen_->getItems().setAll(items);
        const bool isArranged = present.sort || std::ranges::any_of(present.columns, [](const sheet::Column& column) { return column.filter.has_value(); });
        for (const auto& button : {allRows_, arrange_})
        {
            button->setVisible(isArranged);
            button->setManaged(isArranged);
        }
        refreshCharts();
        moved();
    }

    void SheetPage::refreshCharts()
    {
        const bool hasCharts = book_.count() > 0 && !grid_->sheet().charts.empty(), isShown = hasCharts && areChartsShown_;
        chartsButton_->setVisible(hasCharts);
        chartsButton_->setManaged(hasCharts);
        chartsButton_->setSelected(isShown);
        if (isShown)
            charts_->show(book_, sheetIndex(), grid_->rows());
        auto& items = split_->getItems();
        if (isShown == (items.size() > 1))
            return;
        if (isShown)
        {
            items.add(charts_);
            split_->setDividerPositions({0.6});
        }
        else
            items.remove(charts_);
    }

    void SheetPage::refreshTabs()
    {
        refreshing_ = true;
        std::vector<std::string> before, now;
        for (const auto& tab : tabs_->getTabs())
            before.push_back(tab->getId());
        for (const auto& each : book_.sheets())
            now.push_back(each->uuid);
        if (before != now)
        {
            // The tabs that stay are the same ones, so that they do not go and come again before the eyes of the user.
            auto& tabs = tabs_->getTabs();
            for (int i = tabs.size() - 1; i >= 0; --i)
                if (std::ranges::find(now, tabs.get(i)->getId()) == now.end())
                    tabs.remove(tabs.get(i));
            for (const auto& each : book_.sheets())
                if (std::ranges::find(before, each->uuid) == before.end())
                {
                    auto tab = std::make_shared<Tab>(each->name);
                    tab->setId(each->uuid);
                    tabs.add(tab);
                }
            std::vector<int> order;
            for (const auto& uuid : now)
                for (int i = 0; i < tabs.size(); ++i)
                    if (tabs.get(i)->getId() == uuid)
                        order.push_back(i);
            if (!std::ranges::is_sorted(order))
                tabs.permute(order);
        }
        for (int i = 0; i < book_.count(); ++i)
            tabs_->getTabs().get(i)->setText(book_.sheet(i).name);
        if (book_.count() > 0)
            tabs_->getSelectionModel()->select(sheetIndex());
        refreshing_ = false;
    }

    void SheetPage::moved()
    {
        if (!grid_)
            return; // it is being made
        if (book_.count() > 0)
        {
            place_->setText(sheet::placeName(grid_->place()));
            if (!isLineTyped_)
            {
                refreshing_ = true;
                line_->setText(grid_->text());
                refreshing_ = false;
            }
            const auto places = grid_->selected();
            const auto all = [&](int style) { return std::ranges::all_of(places, [&](const sheet::Place& place) { return (grid_->sheet().cell(place).style & style) != 0; }); };
            bold_->setSelected(all(sheet::BOLD));
            italic_->setSelected(all(sheet::ITALIC));
            strikethrough_->setSelected(all(sheet::STRIKETHROUGH));
            showHint();
        }
        host_.pageChanged();
    }

    void SheetPage::showHint()
    {
        const auto place = grid_->place();
        const std::string text = isLineTyped_ ? line_->getText() : grid_->text();
        const bool isTyping = isLineTyped_ || grid_->isEditing();
        std::string hint = grid_->refusal();
        bool isWrong = !hint.empty();
        if (!isWrong && !isTyping)
        {
            hint = sheet::problemOfFormula(text);
            if (hint.empty())
                hint = book_.problemAt(sheetIndex(), place);
            isWrong = !hint.empty();
        }
        if (hint.empty())
            hint = openFunction(isTyping ? text : std::string());
        if (hint.empty() && place.row > 0)
            if (const auto& rule = grid_->sheet().columns[static_cast<std::size_t>(place.column)].rule; !rule.isNone())
                hint = "Takes " + sheet::describe(rule) + (rule.allowsEmpty ? "" : ", not empty");
        hint_->setText(hint);
        hint_->setTooltip(hint.empty() ? nullptr : std::make_shared<Tooltip>(hint));
        hint_->getStyleClass().setAll(std::vector<std::string>{"label", "small", isWrong ? "error-text" : "dim"});
    }

    void SheetPage::applySettings()
    {
        place_->setMinWidth(px(64));
        grid_->applySettings();
    }

    void SheetPage::focusGrid()
    {
        if (book_.count() > 0 && !grid_->isEditing())
            grid_->requestFocus();
    }

    void SheetPage::showSheet(int index)
    {
        if (book_.count() == 0)
            return;
        if (!finish())
            return refreshTabs(); // the tab before is the selected one again
        grid_->show(index);
        refresh();
    }

    bool SheetPage::finishLine()
    {
        if (!isLineTyped_)
            return true;
        const std::string text = line_->getText();
        isLineTyped_ = false;
        if (grid_->write(text))
        {
            host_.pageChanged(); // also if it is the text that the cell has already
            return true;
        }
        // It stays there to be put right, wherever the user has gone.
        refreshing_ = true;
        line_->setText(text);
        refreshing_ = false;
        isLineTyped_ = true;
        showHint();
        host_.pageChanged();
        return false;
    }

    bool SheetPage::finish() { return book_.count() == 0 || (finishLine() && grid_->finishEdit()); }

    // --- sheets -------------------------------------------------------------------------------------------------------

    void SheetPage::addSheet()
    {
        if (!finish())
            return;
        int index = 0;
        if (grid_->attempt([&] { index = book_.addSheet(); }))
        {
            showSheet(index);
            focusGrid();
        }
    }

    void SheetPage::renameSheet()
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex();
        std::string name = book_.sheet(index).name;
        while (const auto wanted = dialogs::askText(host_, "Rename the sheet", "Name:", name))
        {
            name = *wanted;
            try
            {
                book_.renameSheet(index, name);
                break;
            }
            catch (const std::exception& problem)
            {
                dialogs::showError(host_, "The sheet cannot have this name.", problem.what());
            }
        }
        refresh();
        focusGrid();
    }

    void SheetPage::copySheet()
    {
        if (book_.count() == 0 || !finish())
            return;
        int index = 0;
        if (grid_->attempt([&] { index = book_.copySheet(sheetIndex()); }))
            showSheet(index);
    }

    void SheetPage::deleteSheet()
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex();
        if (book_.sheet(index).hasContent() && !dialogs::confirm(host_, "Delete the sheet '" + book_.sheet(index).name + "'?", "Everything in it goes with it. As long as this tab stays open, Ctrl+Z brings it back.", "Delete"))
            return;
        if (grid_->attempt([&] { book_.removeSheet(index); }))
            showSheet(std::min(index, book_.count() - 1));
    }

    void SheetPage::moveSheet(int by)
    {
        const int from = sheetIndex(), to = from + by;
        if (to < 0 || to >= book_.count() || !finish())
            return;
        if (grid_->attempt([&] { book_.moveSheet(from, to); }))
            showSheet(to);
    }

    void SheetPage::tabsMoved()
    {
        std::vector<std::string> before, now;
        for (const auto& each : book_.sheets())
            before.push_back(each->uuid);
        for (const auto& tab : tabs_->getTabs())
            now.push_back(tab->getId());
        if (before == now || before.size() != now.size())
            return;
        // One tab was dragged: the one that all others keep their order without.
        for (std::size_t from = 0; from < before.size(); ++from)
        {
            const auto to = static_cast<std::size_t>(std::ranges::find(now, before[from]) - now.begin());
            auto next = before;
            next.erase(next.begin() + static_cast<std::ptrdiff_t>(from));
            next.insert(next.begin() + static_cast<std::ptrdiff_t>(std::min(to, next.size())), before[from]);
            if (next != now)
                continue;
            if (finish() && grid_->attempt([&] { book_.moveSheet(static_cast<int>(from), static_cast<int>(to)); }))
                return showSheet(static_cast<int>(to));
            break;
        }
        refresh();
    }

    // --- rows and columns ---------------------------------------------------------------------------------------------

    void SheetPage::addRows(int count)
    {
        if (finish() && book_.count() > 0)
            grid_->attempt([&] { book_.insertRows(sheetIndex(), grid_->sheet().rowCount(), count); });
    }

    void SheetPage::addColumns(int count)
    {
        if (finish() && book_.count() > 0)
            grid_->attempt([&] { book_.insertColumns(sheetIndex(), grid_->sheet().columnCount(), count); });
    }

    void SheetPage::insertRows(bool behind)
    {
        if (book_.count() == 0 || !finish())
            return;
        const auto rows = grid_->selectedRows();
        const int at = rows.empty() ? 1 : behind ? *rows.rbegin() + 1 : *rows.begin();
        if (grid_->attempt([&] { book_.insertRows(sheetIndex(), at, std::max(1, static_cast<int>(rows.size()))); }))
            grid_->go({at, grid_->place().column}); // with a filter or an order they are at the end
    }

    void SheetPage::insertColumns(bool behind)
    {
        if (book_.count() == 0 || !finish())
            return;
        const auto columns = grid_->selectedColumns();
        grid_->attempt([&] { book_.insertColumns(sheetIndex(), behind ? *columns.rbegin() + 1 : *columns.begin(), static_cast<int>(columns.size())); });
    }

    void SheetPage::deleteRows()
    {
        if (book_.count() == 0 || !finish())
            return;
        const auto rows = grid_->selectedRows();
        if (rows.empty())
            return host_.showStatus("The heading cannot be deleted. Select rows below it.");
        removeWithCharts([&] { book_.removeRows(sheetIndex(), rows); });
    }

    void SheetPage::deleteColumns()
    {
        if (book_.count() > 0 && finish())
            removeWithCharts([&] { book_.removeColumns(sheetIndex(), grid_->selectedColumns()); });
    }

    void SheetPage::removeWithCharts(const std::function<void()>& change)
    {
        const std::size_t before = grid_->sheet().charts.size();
        if (grid_->attempt(change) && grid_->sheet().charts.size() < before)
            host_.showStatus("A chart had all its cells there and is gone, too. Ctrl+Z brings them back.");
    }

    void SheetPage::filter(std::optional<int> column)
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex(), which = column.value_or(grid_->place().column);
        const auto& present = book_.sheet(index);
        dialogs::FilterChoice choice{present.columns[static_cast<std::size_t>(which)].filter, std::nullopt};
        if (present.sort && present.sort->column == which)
            choice.isDescending = present.sort->isDescending;
        std::vector<dialogs::FilterValue> values;
        for (const auto& [text, rows] : sheet::valuesOf(book_, index, which))
            values.push_back({text, rows});
        const auto chosen = dialogs::chooseFilter(host_, present.nameOf(which), values, choice);
        if (chosen)
            grid_->attempt([&] {
                book_.together([&] {
                    book_.setFilter(index, which, chosen->shown);
                    if (chosen->isDescending)
                        book_.setSort(index, sheet::Sort{which, *chosen->isDescending});
                    else if (choice.isDescending)
                        book_.setSort(index, std::nullopt);
                });
            });
        focusGrid();
    }

    void SheetPage::showAllRows()
    {
        if (book_.count() > 0 && finish())
            grid_->attempt([&] {
                book_.together([&] {
                    book_.clearFilters(sheetIndex());
                    book_.setSort(sheetIndex(), std::nullopt);
                });
            });
    }

    void SheetPage::arrange()
    {
        if (book_.count() > 0 && finish())
            grid_->refresh(true);
        refreshCharts();
    }

    void SheetPage::editChart(const std::string& uuid)
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex();
        const auto& all = book_.sheet(index).charts;
        const auto present = std::ranges::find(all, uuid, &sheet::Chart::uuid);
        if (!uuid.empty() && present == all.end())
            return;
        const auto wanted = dialogs::editChart(host_, book_, index, grid_->rows(), uuid.empty() ? sheet::suggestedChart(book_, index, grid_->selectedColumns(), grid_->selectedRows()) : *present);
        if (wanted)
        {
            areChartsShown_ = true;
            grid_->attempt([&] { book_.saveChart(index, *wanted); });
        }
        focusGrid();
    }

    void SheetPage::removeChart(const std::string& uuid)
    {
        if (book_.count() > 0 && finish())
            grid_->attempt([&] { book_.removeChart(sheetIndex(), uuid); });
        focusGrid();
    }

    void SheetPage::showCharts(bool isShown)
    {
        areChartsShown_ = isShown;
        refreshCharts();
    }

    void SheetPage::editRule()
    {
        if (book_.count() == 0 || !finish())
            return;
        const int index = sheetIndex();
        const auto columns = grid_->selectedColumns();
        const int first = *columns.begin();
        const auto& present = book_.sheet(index);
        const auto rule = dialogs::editRule(host_, present.nameOf(first) + (columns.size() > 1 ? "' and " + std::to_string(columns.size() - 1) + " more to the right of '" + present.nameOf(first) : ""),
                                            present.columns[static_cast<std::size_t>(first)].rule);
        if (rule && grid_->attempt([&] {
                book_.together([&] {
                    for (const int column : columns)
                    {
                        sheet::Rule own = *rule;
                        if (own.kind == sheet::Rule::Kind::Custom)
                            own.first = sheet::movedText(own.first, {1, first}, {1, column});
                        book_.setRule(index, column, own);
                    }
                });
            }))
        {
            int wrong = 0;
            for (int row = 1; row < book_.sheet(index).rowCount(); ++row)
                for (const int column : columns)
                    wrong += book_.problemAt(index, {row, column}).empty() ? 0 : 1;
            if (wrong > 0)
                host_.showStatus(wrong == 1 ? "1 cell does not fit. It is marked." : std::to_string(wrong) + " cells do not fit. They are marked.");
        }
        focusGrid();
    }

    void SheetPage::freeze(int columns)
    {
        if (book_.count() > 0 && finish())
            grid_->attempt([&] { book_.setFrozen(sheetIndex(), columns); });
    }

    void SheetPage::fillMenu(ContextMenu& menu)
    {
        const auto separator = [] { return std::make_shared<SeparatorMenuItem>(); };
        const auto rows = grid_->selectedRows(), columns = grid_->selectedColumns();
        const std::size_t newRows = std::max<std::size_t>(1, rows.size());
        const auto many = [](std::size_t count, const std::string& what) { return count == 1 ? "Insert a " + what : "Insert " + std::to_string(count) + " " + what + "s"; };
        std::vector<MenuItemPtr> items{menuItem("Cut", [this] { grid_->copy(true); }),
                                       menuItem("Copy", [this] { grid_->copy(false); }),
                                       menuItem("Paste", [this] { grid_->paste(); }),
                                       menuItem("Fill down", [this] { grid_->fillDown(); }),
                                       menuItem("Clear", [this] { grid_->clear(); }),
                                       separator()};
        if (!rows.empty())
            items.push_back(menuItem(many(newRows, "row") + " above", [this] { insertRows(false); }));
        items.push_back(menuItem(many(newRows, "row") + " below", [this] { insertRows(true); }));
        if (!rows.empty())
            items.push_back(menuItem("Delete " + counted(rows.size(), "row"), [this] { deleteRows(); }));
        items.push_back(separator());
        items.push_back(menuItem(many(columns.size(), "column") + " to the left", [this] { insertColumns(false); }));
        items.push_back(menuItem(many(columns.size(), "column") + " to the right", [this] { insertColumns(true); }));
        items.push_back(menuItem("Delete " + counted(columns.size(), "column"), [this] { deleteColumns(); }));
        items.push_back(separator());
        items.push_back(menuItem("Filter and order…", [this] { filter(); }));
        items.push_back(menuItem("Allowed values…", [this] { editRule(); }));
        items.push_back(menuItem("Chart…", [this] { editChart(); }));
        if (const int last = *columns.rbegin(); last + 1 < grid_->sheet().columnCount())
            items.push_back(menuItem(last == 0 ? "Fix the column A" : "Fix the columns A to " + sheet::columnName(last), [this, last] { freeze(last + 1); }));
        if (grid_->sheet().frozen > 0)
            items.push_back(menuItem("Fix no column", [this] { freeze(0); }));
        menu.getItems().setAll(items);
    }
}
